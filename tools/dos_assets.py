"""Convert the 26-room opening for the MS-DOS port: VGA 256 colours, one file per room.

Each room gets one graphics file (GFX/ROOMnn.GFX) with its own 256-colour palette, its 8x8 tiles in
one byte per pixel, the background and foreground maps, the animated cells and every sprite frame the
room can show. The simulation data is the shared room format (ROOMS/ROOMnn.DRM). Artwork keeps its
size and pixel grid; colours are only fitted where a room has more than the palette holds.
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

import numpy as np
from PIL import Image

from amiga_opening_assets import room_families, variant_resources
from amiga_palette import _palette_space
import storm_sky
from assets import ROOT
from gba_assets import sword_frames
from room_content import compile_rooms
from snes_tutorial_assets import ensure_original_imports, source_clips
from source_sprites import source_sprites, sprite_families
from tick_rate import clip_timing


TICK_HZ = 60
# palette entry 0 is black and the key for "nothing here" in tiles and sprites; 255 is the interface
# white. the room's colours take the entries in between.
UI_BLACK, UI_WHITE = 0, 255
ROOM_COLOURS = 254
# at most this many entries keep the thunderstorm's sky apart, so a flash lights only the sky.
SKY_COLOURS = 48
# the headtorch beam lights what lies under it: one table per strength of its light.
LIGHT_LEVELS = 4
HEADTORCH_BEAM = 'HEADTORCH_BEAM'
MAGIC = b'DG01'


def vga(rgb):
    """8-bit RGB to the VGA DAC's 6 bits per channel, and back to 8 bits for comparisons."""
    six = (np.asarray(rgb, dtype=np.int64) * 63 + 127) // 255
    return six, six * 255 // 63


class ColourSamples:
    """Visible colours of a room and how many pixels show each (sprites weighted down)."""

    def __init__(self):
        self.counts = {}

    def add(self, rgb, weight=1.0):
        rgb = np.asarray(rgb).reshape(-1, 3)
        if not len(rgb):
            return
        _, quantized = vga(rgb)
        colours, counts = np.unique(quantized, axis=0, return_counts=True)
        for colour, count in zip(map(tuple, colours), counts):
            self.counts[colour] = self.counts.get(colour, 0.0) + count * weight

    def arrays(self):
        colours = np.array(list(self.counts), dtype=np.int64).reshape(-1, 3)
        weights = np.array([self.counts[tuple(colour)] for colour in colours], dtype=np.float64)
        return colours, weights


def fit_colours(colours, weights, count):
    """At most `count` of the colours: all of them when they fit, else weighted k-means in Oklab whose
    centres snap to the nearest real colour, so no invented colour appears."""
    if len(colours) <= count:
        return colours
    space = _palette_space(colours)
    selected = [int(np.argmax(weights))]
    nearest = ((space - space[selected[0]]) ** 2).sum(axis=1)
    for _ in range(count - 1):
        selected.append(int(np.argmax(nearest * weights)))
        nearest = np.minimum(nearest, ((space - space[selected[-1]]) ** 2).sum(axis=1))
    centres = space[selected]
    for _ in range(12):
        distances = ((space[:, None] - centres[None]) ** 2).sum(axis=2)
        assignment = distances.argmin(axis=1)
        moved = centres.copy()
        for slot in range(count):
            members = assignment == slot
            if members.any():
                mean = np.average(space[members], axis=0, weights=weights[members])
                member_indices = np.nonzero(members)[0]
                closest = member_indices[((space[members] - mean) ** 2).sum(axis=1).argmin()]
                moved[slot] = space[closest]
        if np.allclose(moved, centres):
            break
        centres = moved
    chosen = [int(((space - centre) ** 2).sum(axis=1).argmin()) for centre in centres]
    return colours[sorted(set(chosen))]


class RoomPalette:
    """The room's 256 entries; sky pixels of a thunderstorm room map only to the sky's own entries."""

    def __init__(self, rest, sky):
        palette = np.zeros((256, 3), dtype=np.int64)
        palette[UI_WHITE] = (255, 255, 255)
        self.rest_slots = np.arange(1, 1 + len(rest))
        self.sky_slots = np.arange(1 + len(rest), 1 + len(rest) + len(sky))
        if len(rest) + len(sky) > ROOM_COLOURS:
            raise ValueError('room palette overflow')
        palette[self.rest_slots] = rest
        palette[self.sky_slots] = sky
        self.colours = palette
        self.rest_space = _palette_space(rest)
        self.sky_space = _palette_space(sky) if len(sky) else None

    def map(self, rgb, sky=None):
        """Palette indices for an (..., 3) RGB array; sky: same-shaped bool array, or None."""
        shape = rgb.shape[:-1]
        _, quantized = vga(rgb.reshape(-1, 3))
        colours, inverse = np.unique(quantized, axis=0, return_inverse=True)
        inverse = inverse.ravel()
        space = _palette_space(colours)
        rest = self.rest_slots[((space[:, None] - self.rest_space[None]) ** 2).sum(axis=2).argmin(axis=1)]
        result = rest[inverse]
        if sky is not None and self.sky_space is not None:
            sky_index = self.sky_slots[((space[:, None] - self.sky_space[None]) ** 2).sum(axis=2).argmin(axis=1)]
            result = np.where(sky.ravel(), sky_index[inverse], result)
        return result.reshape(shape).astype(np.uint8)

    def nearest(self, rgb):
        """The nearest room entry (never the sky's) to each colour of an (n, 3) array."""
        space = _palette_space(np.asarray(rgb, dtype=np.float64))
        return self.rest_slots[((space[:, None] - self.rest_space[None]) ** 2).sum(axis=2).argmin(axis=1)]


class Archive:
    def __init__(self):
        self.data = bytearray()

    def append(self, payload):
        while len(self.data) % 4:
            self.data.append(0)
        offset = len(self.data)
        self.data.extend(payload)
        return offset


def room_resources(families, source, recipe):
    """Every sprite resource the room shows with or without the sword."""
    selected = room_families(source, recipe, False) | room_families(source, recipe, True)
    resources = set()
    for sword in (False, True):
        names = room_families(source, recipe, sword)
        for family in families:
            if family['name'] in names:
                resources.update(variant_resources(family, sword))
    return sorted(resources), selected


def beam_resources(families):
    family = next(family for family in families if family['name'] == HEADTORCH_BEAM)
    return set(range(family['first'], family['first'] + family['count']))


def pack_room(data, recipe, source, images, records, families, output):
    image = Image.open(source / 'catacombs.png').convert('RGB')
    foreground = Image.open(source / 'foreground.png').convert('RGBA')
    if image.width % 8 or image.height % 8 or foreground.size != image.size:
        raise ValueError(f"{recipe['title']}: room size {image.size} is not whole 8x8 cells")
    clips = source_clips(data, recipe, image)
    resources, selected = room_resources(families, source, recipe)
    beams = beam_resources(families)
    sky = np.asarray(Image.open(source / storm_sky.MASK)) >= 128
    room_rgb = np.asarray(image)
    front = np.asarray(foreground)
    # colour samples: everything that can show, sprites weighted as a quarter of the room's area.
    rest, sky_samples = ColourSamples(), ColourSamples()
    rest.add(room_rgb[~sky])
    sky_samples.add(room_rgb[sky])
    rest.add(front[:, :, :3][front[:, :, 3] >= 128])
    for clip in clips:
        x, y, width, height = clip['bounds']
        for frame in clip['frames']:
            rgba = np.asarray(frame.convert('RGBA'))
            visible = (rgba[:, :, 3] >= 128) if clip.get('plane', 0) else np.ones(rgba.shape[:2], dtype=bool)
            if not clip.get('plane', 0):
                clip_sky = sky[y:y + height, x:x + width]
                sky_samples.add(rgba[:, :, :3][visible & clip_sky])
                visible = visible & ~clip_sky
            rest.add(rgba[:, :, :3][visible])
    sprite_pixels = []
    for index in resources:
        if index in beams:
            continue
        rgba = np.asarray(images[index].convert('RGBA'))
        sprite_pixels.append(rgba[:, :, :3][rgba[:, :, 3] >= 128])
    sprite_pixels = np.concatenate(sprite_pixels) if sprite_pixels else np.zeros((0, 3))
    rest.add(sprite_pixels, 0.25 * room_rgb.shape[0] * room_rgb.shape[1] / max(1, len(sprite_pixels)))
    sky_colours, sky_weights = sky_samples.arrays()
    sky_fit = fit_colours(sky_colours, sky_weights, SKY_COLOURS) if len(sky_colours) else np.zeros((0, 3), dtype=np.int64)
    rest_colours, rest_weights = rest.arrays()
    rest_fit = fit_colours(rest_colours, rest_weights, ROOM_COLOURS - len(sky_fit))
    palette = RoomPalette(rest_fit, sky_fit)
    exact = len(rest_colours) <= len(rest_fit) and len(sky_colours) <= len(sky_fit)

    archive = Archive()
    archive.append(bytes(64))  # header, written last
    six, _ = vga(palette.colours)
    palette_offset = archive.append(bytes(six.astype(np.uint8).flatten()))
    storm_offset = archive.append(bytes(palette.sky_slots.astype(np.uint8)))
    # the beam's light: the original adds its colour to what lies under it (headtorch_assets.py stores
    # that added light as the pixel's colour). one table per strength, each adding a share of the
    # brightest beam pixel's light to every palette entry.
    beam_rgb = [np.asarray(images[index].convert('RGBA')) for index in sorted(beams)]
    lit = np.concatenate([rgba[:, :, :3][rgba[:, :, 3] > 0] for rgba in beam_rgb]) if beam_rgb else np.zeros((0, 3))
    beam_light = lit[lit.max(axis=1).argmax()].astype(np.float64) if len(lit) else np.array([255.0, 230.0, 160.0])
    tables = []
    for level in range(1, LIGHT_LEVELS + 1):
        blended = np.minimum(255.0, palette.colours + beam_light * level / LIGHT_LEVELS)
        tables.append(bytes(palette.nearest(blended).astype(np.uint8)))
    light_offset = archive.append(b''.join(tables))

    tiles, lookup = [bytes(64)], {bytes(64): 0}

    def cells(indices):
        height, width = indices.shape
        blocks = indices.reshape(height // 8, 8, width // 8, 8).transpose(0, 2, 1, 3).reshape(-1, 64)
        result = np.zeros(len(blocks), dtype=np.uint16)
        for position, block in enumerate(blocks):
            key = block.tobytes()
            number = lookup.get(key)
            if number is None:
                number = lookup[key] = len(tiles)
                tiles.append(key)
            result[position] = number
        return result.reshape(height // 8, width // 8)

    background = palette.map(room_rgb, sky)
    front_indices = np.where(front[:, :, 3] >= 128, palette.map(front[:, :, :3]), 0).astype(np.uint8)
    background_cells = cells(background)
    foreground_cells = cells(front_indices)
    clip_entries = []
    for clip in clips:
        x, y, width, height = clip['bounds']
        plane = clip.get('plane', 0)
        frames = []
        for frame in clip['frames']:
            rgba = np.asarray(frame.convert('RGBA'))
            if plane:
                indices = np.where(rgba[:, :, 3] >= 128, palette.map(rgba[:, :, :3]), 0).astype(np.uint8)
            else:
                indices = palette.map(rgba[:, :, :3], sky[y:y + height, x:x + width])
            frames.append(cells(indices))
        map_offset = archive.append(np.concatenate(frames).astype('<u2').tobytes())
        frame_ticks, durations = clip_timing(clip, TICK_HZ)
        duration_offset = archive.append(struct.pack(f'<{len(durations)}H', *durations)) if durations else 0
        clip_entries.append(struct.pack('<4h4H2B2xII', *clip['bounds'], clip['frame_count'], frame_ticks,
                                        clip.get('required_flags', 0), clip.get('forbidden_flags', 0),
                                        plane, 0, duration_offset, map_offset))
    clip_offset = archive.append(b''.join(clip_entries))
    background_offset = archive.append(background_cells.astype('<u2').tobytes())
    foreground_offset = archive.append(foreground_cells.astype('<u2').tobytes())
    tile_offset = archive.append(b''.join(tiles))
    opaque_offset = archive.append(bytes(int(all(tile)) for tile in tiles))

    # sprites: trimmed to their visible pixels, 0 where nothing shows.
    entries = [bytes(16)] * len(images)
    pixel_blocks = bytearray()
    unique = {}
    for index in resources:
        original = images[index].convert('RGBA')
        bounds = original.getchannel('A').getbbox()
        if not bounds:
            continue
        trimmed = np.asarray(original.crop(bounds))
        visible = trimmed[:, :, 3] >= (1 if index in beams else 128)
        if index in beams:
            strength = trimmed[:, :, :3].max(axis=2).astype(np.float64) / max(1.0, float(beam_light.max()))
            level = np.clip(np.ceil(strength * LIGHT_LEVELS), 1, LIGHT_LEVELS).astype(np.int64)
            pixels = np.where(visible, level, 0).astype(np.uint8)
        else:
            pixels = np.where(visible, palette.map(trimmed[:, :, :3]), 0).astype(np.uint8)
        raw = pixels.tobytes()
        if raw not in unique:
            unique[raw] = len(pixel_blocks)
            pixel_blocks.extend(raw)
        trim_x, trim_y = records[index].get('trim_offset', [0, 0])
        entries[index] = struct.pack('<2H3h2BI', pixels.shape[1], pixels.shape[0], trim_x + bounds[0],
                                     trim_x + original.width - bounds[2], trim_y + bounds[1],
                                     int(index in beams), 0, unique[raw])
    sprite_table = archive.append(b''.join(entries))
    sprite_pixels_offset = archive.append(bytes(pixel_blocks))
    struct.pack_into('<4s8H11I', archive.data, 0, MAGIC, image.width, image.height,
                     image.width // 8, image.height // 8, len(tiles), len(images), len(clips), len(palette.sky_slots),
                     palette_offset, storm_offset, light_offset, tile_offset, opaque_offset, background_offset,
                     foreground_offset, clip_offset, sprite_table, sprite_pixels_offset, len(archive.data))
    payload = bytes(archive.data)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(payload)
    preview = Image.fromarray(background)
    preview.putpalette(palette.colours.astype(np.uint8).flatten().tolist())
    return dict(title=recipe['title'], bytes=len(payload), tiles=len(tiles), sprites=len(unique),
                sprite_bytes=len(pixel_blocks), clips=len(clips), colours=int(len(rest_fit) + len(sky_fit)),
                exact_colours=bool(exact), source_colours=int(len(rest_colours) + len(sky_colours)),
                families=sorted(selected), sha256=hashlib.sha256(payload).hexdigest()), preview


def converter_identity():
    names = ('dos_assets.py', 'amiga_palette.py', 'room_content.py', 'storm_sky.py', 'source_sprites.py',
             'pixel_font.py', 'amiga_opening_assets.py')
    return hashlib.sha256(b''.join((ROOT / 'tools' / name).read_bytes() for name in names)).hexdigest()


def write_common(data, output, recipes, simulation, families):
    """dos_content.h/.c: the adventure's bindings, the appearance tables, room titles and the font."""
    from pixel_font import NativePixelFont

    limits = simulation['capacities']
    header = ['#ifndef DOS_CONTENT_H', '#define DOS_CONTENT_H', '#include "deceptus/appearance.h"',
              '#define DOS_ROOMS ' + str(len(recipes)),
              '#define DOS_ROOM_BYTES ' + str(limits['bytes']),
              '#define DOS_ROOM_MECHANISMS ' + str(limits['mechanisms']),
              '#define DOS_ROOM_TARGETS ' + str(limits['targets']),
              '#define DOS_ROOM_ENEMIES ' + str(limits['enemies']),
              '#define DOS_ROOM_PATHS ' + str(limits['paths']),
              '#define DOS_FONT_ROWS 18',
              'extern const DeceptusAdventureDef dos_tutorial_definition;',
              'extern const DeceptusAppearanceDef dos_appearance_definition;',
              'extern const DeceptusU16 dos_sprite_families[DECEPTUS_SPRITE_FAMILY_COUNT];',
              'extern const char *const dos_room_titles[DOS_ROOMS];',
              'extern const DeceptusU16 dos_font[95][DOS_FONT_ROWS];',
              'extern const DeceptusU8 dos_font_advances[95];', '#endif']
    (output / 'dos_content.h').write_text('\n'.join(header) + '\n')
    source = (ROOT / 'assets/generated/gba/room.c').read_text()
    first = source.index('static const char *const tutorial_pages_0_0')
    last = source.index('const GbaUiResource gba_ui_resources', first)
    bindings = source[first:last].replace('gba_campaign_definition', 'dos_campaign_definition')
    bindings = bindings.replace('gba_tutorial_definition', 'dos_tutorial_definition')
    lines = ['#include "dos_content.h"',
             'static const DeceptusCampaignDef dos_campaign_definition = {0,0,' + str(len(recipes)) + '};',
             bindings]
    sword_frames(data, output, TICK_HZ, 'dos')
    lines.append('#include "dos_sword_resources.h"')
    headtorch = (ROOT / 'assets/generated/gba/area0/gba_headtorch_resources.h').read_text()
    headtorch = headtorch.replace('GBA_', 'DOS_').replace('gba_', 'dos_').replace('Gba', 'Dos')
    (output / 'dos_headtorch_resources.h').write_text(headtorch)
    lines.append('#include "dos_headtorch_resources.h"')
    lines.extend([
        'const DeceptusAppearanceDef dos_appearance_definition = {',
        '   {dos_sword_clips, dos_sword_durations, sizeof(dos_sword_durations),',
        '    sizeof(dos_sword_clips)/sizeof(dos_sword_clips[0])},',
        '   dos_headtorch_normal, dos_headtorch_swim, DOS_HEADTORCH_ROPE_SHOWN ? dos_headtorch_rope : 0,',
        '   dos_headtorch_sword, dos_headtorch_lamp_offsets, 0};',
        'const DeceptusU16 dos_sprite_families[DECEPTUS_SPRITE_FAMILY_COUNT] = {'
        + ','.join(str(family['first']) for family in families) + '};',
        'const char *const dos_room_titles[DOS_ROOMS] = {'
        + ','.join(json.dumps(recipe['title']) for recipe, _ in recipes) + '};'])
    font = NativePixelFont(data / 'fonts')
    glyphs, advances = [], []
    for code in range(32, 127):
        visible = np.asarray(font.glyph(chr(code)).getchannel('A')) >= 128
        rows = [sum(int(bit) << (15 - x) for x, bit in enumerate(row[:16])) for row in visible[:18]]
        glyphs.append(rows + [0] * (18 - len(rows)))
        advances.append(round(font.metrics.getlength(chr(code))))
    lines.append('const DeceptusU16 dos_font[95][DOS_FONT_ROWS] = {')
    lines.extend('   {' + ','.join(map(str, glyph)) + '},' for glyph in glyphs)
    lines.extend(['};', 'const DeceptusU8 dos_font_advances[95] = {' + ','.join(map(str, advances)) + '};'])
    (output / 'dos_content.c').write_text('\n'.join(lines) + '\n')


def compile_opening(data, output, room_indices=None):
    """Room simulation files, room graphics files and the shared C tables into output."""
    data, output = Path(data).resolve(), Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    recipes, identity = ensure_original_imports(data)
    simulation = compile_rooms([(dict(recipe, tick_hz=TICK_HZ), source) for recipe, source in recipes],
                               output / 'rooms')
    images, records = source_sprites(data, output)
    families = sprite_families(len(images))
    reports = []
    for index in (range(len(recipes)) if room_indices is None else room_indices):
        recipe, source = recipes[index]
        report, preview = pack_room(data, recipe, source, images, records, families,
                                    output / 'gfx' / f'room{index:02d}.gfx')
        preview.save(output / 'gfx' / f'room{index:02d}-preview.png')
        reports.append(dict(room=index, **report))
        print(f"DOS room {index}: {report['bytes']} bytes, {report['tiles']} tiles, {report['sprites']} sprites, "
              f"{report['colours']} colours{' (exact)' if report['exact_colours'] else ''}", flush=True)
    write_common(data, output, recipes, simulation, families)
    report = dict(source_identity=identity, converter_sha256=converter_identity(), format=MAGIC.decode(),
                  tick_hz=TICK_HZ, resources=len(images), families=families,
                  simulation=simulation['capacities'], rooms=reports)
    (output / 'assets.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, default=ROOT / 'assets/game/data')
    parser.add_argument('--output-dir', type=Path, default=ROOT / 'build/dos/assets')
    parser.add_argument('--rooms', type=int, nargs='+')
    args = parser.parse_args()
    compile_opening(args.data, args.output_dir, args.rooms)


if __name__ == '__main__':
    main()
