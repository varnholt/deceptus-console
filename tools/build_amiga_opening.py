"""Build the experimental 26-room Amiga opening without replacing the prototype."""

import hashlib
import json
from pathlib import Path
import struct

from amiga_opening_assets import (MACHINE_TICK_HZ, RESOURCE_CHIP_BYTES, RESOURCE_NORMAL_BYTES, amiga_recipes,
                                  compile_opening, converter_identity, write_common)
from amiga_native_assets import prepare_native_assets
from amiga_room_tiles import COLOR_TILE_BYTES, MASK_TILE_BYTES, TILES_PER_BANK
from assets import ROOT
from build_amiga import MACHINE_CPUS, SOURCES, build_program
from room_content import compile_rooms
from snes_tutorial_assets import ensure_original_imports
from amiga_message_box import compile_message_boxes


# both machines' rope is a straight line (src/platform/amiga/mechanisms/rigidrope.c): the A500 runs
# out of time for the engine's solved chain, the A1200 at 50 pictures a second. it is drawn with
# longer pieces, 20px instead of 8px, so a rope takes fewer blits.
MACHINE_ROPE_LINK_LENGTH = {'a500': 20, 'a1200': 20}

OPENING_SOURCES = (
    'src/engine/compression.c', 'src/game/adventure.c', 'src/game/thunderstorm.c', 'src/game/soundcue.c', 'src/game/music.c', 'src/game/mechanismparts.c', 'src/game/appearance.c', 'src/game/ropelink.c',
    'src/game/roomcontent.c', 'src/game/weapons/playersword.c',
    'src/game/player/playeranimation.c', 'src/game/items/itemheadtorch.c',
    'src/platform/amiga/video/rooms.c', 'src/platform/amiga/video/graphics.c',
    'src/platform/amiga/video/tilearchive.c', 'src/platform/amiga/system/lz4.c',
    'src/platform/amiga/opening.c', 'src/platform/amiga/video/opening_streamed.c',
    'src/platform/amiga/video/opening_ui.c', 'src/platform/amiga/video/roomlabel.c',
    'src/platform/amiga/video/scrollsurface.c', 'src/platform/amiga/video/ropecache.c',
)


# Paula reads samples from chip RAM, a word at a time.
CHIP_SAMPLES = ' __attribute__((section(".MEMF_CHIP"), aligned(2)))'
# the cues play at Paula's clock over CUE_PERIOD (src/platform/amiga/audio/audio.c).
PAULA_CLOCK = 3546895
CUE_PERIOD = 443


def compile_audio(data, generated):
    """The songs and the sound cues' samples, in chip RAM; returns the C sources to build."""
    import music_assets
    import sound_assets
    music_assets.compile_music(generated, CHIP_SAMPLES)
    header = ['#ifndef AMIGA_SOUNDS_H', '#define AMIGA_SOUNDS_H', '#include "deceptus/soundcue.h"',
              'extern const SoundEffect amiga_sounds[SOUND_CUE_COUNT];', '#endif']
    newline = chr(10)
    (generated / 'amiga_sounds.h').write_text(newline.join(header) + newline)
    bank = sound_assets.compile_bank(data, PAULA_CLOCK / CUE_PERIOD, 'amiga_sounds', CHIP_SAMPLES)
    (generated / 'amiga_sounds.c').write_text(newline.join(['#include "amiga_sounds.h"', *bank]) + newline)
    # gcc keeps const and writable data apart: the chip section holds writable buffers, so its samples
    # are declared writable too.
    for name in ('songs.c', 'amiga_sounds.c'):
        lines = (generated / name).read_text().split(newline)
        lines = [line.replace('static const DeceptusI8 ', 'static DeceptusI8 ', 1) if '.MEMF_CHIP' in line else line for line in lines]
        (generated / name).write_text(newline.join(lines))
    return [ROOT / 'src/audio/song.c', ROOT / 'src/platform/amiga/audio/audio.c', generated / 'songs.c', generated / 'amiga_sounds.c']


def validate_assets(data, generated):
    from campaign_assets import asset_identity

    report = json.loads((generated / 'assets.json').read_text())
    if (report['source_identity'] != asset_identity(data)
            or report['converter_sha256'] != converter_identity()
            or len(report['rooms']) != 26):
        raise ValueError('Amiga opening assets are stale or partial; rebuild without --reuse-assets')
    for room in report['rooms']:
        for variant in (room, room['sword']):
            for extension, key in (('.agp', 'sha256'), ('.asp', 'sprites_sha256')):
                path = generated / f"area{room['room']}" / (variant['basename'] + extension)
                if hashlib.sha256(path.read_bytes()).hexdigest() != variant[key]:
                    raise ValueError(f'Amiga opening graphics changed: {path}')
    return report


# mirrors amigaOpeningVideoReset: one decoded sprite frame, four banks of each dictionary and
# 8 KiB of saved bob backgrounds are the least Chip scratch the streamed renderer starts with.
MIN_SAVED_BYTES = 8 * 1024
# two cached gameplay ui text bands of 24 rows x 20 words (UI_MASK_BYTES in opening_streamed.c).
UI_MASK_BYTES = 2 * 24 * 20 * 2
# Chip RAM for hardware sprite frames: the room's resident frames plus the cache of mirrored and
# composed frames, which keeps at least its minimum (SPRITE_FRAME_BYTES, MIN_SPRITE_CACHE_WORDS).
SPRITE_FRAME_BYTES = 32 * 1024
MIN_SPRITE_CACHE_BYTES = 8 * 1024
# 16 sets each of plain and masked cells: pixels, keys and recent bytes (PLAIN/MASKED_SET_BYTES).
CELL_MINIMUM_BYTES = 16 * ((64 * 4 + 16 + 2 + 4) + (64 * 8 + 32 + 2))
FIXED_CHIP_BYTES = UI_MASK_BYTES + CELL_MINIMUM_BYTES


def sprite_cache_bytes(hardware_bytes):
    """The mirrored and composed frame cache beside the room's resident hardware frames."""
    return max(SPRITE_FRAME_BYTES - _align(hardware_bytes), MIN_SPRITE_CACHE_BYTES)


def _align(value):
    return (value + 3) & ~3


def native_chip_scratch(folder, basename):
    """Chip and non-chip scratch left after loadTileGraphics places this room variant and the
    renderer takes its sprite frame cache."""
    atlas = (folder / (basename + '.atg')).stat().st_size
    metadata = (folder / (basename + '.ans')).read_bytes()
    sprites = (folder / (basename + '.asb')).stat().st_size
    animations = (folder / (basename + '.ant')).stat().st_size
    hardware = (folder / (basename + '.ahs')).stat().st_size
    sprites_at = _align(_align(_align(len(metadata)) + atlas) + animations)
    if sprites_at > RESOURCE_NORMAL_BYTES:
        return None, None
    available = RESOURCE_NORMAL_BYTES - sprites_at
    split = sprites
    if sprites > available:
        table = struct.unpack_from('>I', metadata, 40)[0]
        split = 0
        for index in range(struct.unpack_from('>H', metadata, 10)[0]):
            offset, size = struct.unpack_from('>2I', metadata, table + index * 28 + 12)
            if split < offset + size <= available:
                split = offset + size
    # the hardware frames lie first in Chip RAM, the spilled sprite tail after them.
    chip_scratch = RESOURCE_CHIP_BYTES - _align(hardware) - _align(sprites - split) - sprite_cache_bytes(hardware)
    return chip_scratch, RESOURCE_NORMAL_BYTES - _align(sprites_at + split)


def check_native_budget(generated, report, box_bytes=None):
    """Fail the build for any room the streamed renderer could not enter.

    box_bytes: per room, the message box file loadTileGraphics places after the graphics."""
    sprite_frame = max(variant['max_sprite_bytes'] for room in report['rooms']
                       for variant in (room, room['sword'])) // 6 * 10
    caches = 4 * TILES_PER_BANK * (COLOR_TILE_BYTES + MASK_TILE_BYTES)
    budget, failures = [], []
    for room in report['rooms']:
        for variant in (room, room['sword']):
            scratch, normal = native_chip_scratch(generated / f"area{room['room']}", variant['basename'])
            # the room's message box file follows: non-chip scratch first, else Chip (rooms.c).
            boxes = _align((box_bytes or {}).get(room['room'], 0))
            if boxes and normal is not None and scratch is not None:
                if normal >= boxes:
                    normal -= boxes
                else:
                    scratch -= boxes
            # dictionary caches use non-chip scratch when it holds the minimum, else Chip.
            minimum = sprite_frame + MIN_SAVED_BYTES + FIXED_CHIP_BYTES + (caches if normal is None or normal < caches else 0)
            budget.append(dict(room=room['room'], variant=variant['basename'], chip_scratch=scratch, normal_scratch=normal))
            if scratch is None or scratch < minimum:
                failures.append(f"area{room['room']}/{variant['basename']}: {scratch} < {minimum} bytes")
    minimum = sprite_frame + MIN_SAVED_BYTES + FIXED_CHIP_BYTES
    if failures:
        raise ValueError('rooms exceed the A500 streamed-renderer memory budget:\n  ' + '\n  '.join(failures))
    return dict(minimum_chip_scratch=minimum, rooms=budget)


# the largest Chip and other blocks free on a stock A500 (512 KiB Chip, 512 KiB slow RAM, Kickstart
# 1.3) when the program allocates its room banks, plus the program's own static sections: measured
# in WinUAE on 2026-11-27, where a build with 48,732 bytes of Chip and 219,628 bytes of other static
# sections had 301,024 bytes of Chip and 242,392 bytes of other memory free at that point.
STARTUP_CHIP_FREE = 349756
STARTUP_OTHER_FREE = 462020
# what the room banks must leave of either, for the program's later allocations and growth.
STARTUP_MARGIN = 4096


def check_startup_memory(program):
    """Fail the build when the room banks would not fit next to the program on a stock A500."""
    chip = STARTUP_CHIP_FREE - program['chip_bytes'] - RESOURCE_CHIP_BYTES
    other = STARTUP_OTHER_FREE - (program['static_bytes'] - program['chip_bytes']) - RESOURCE_NORMAL_BYTES
    if chip < STARTUP_MARGIN or other < STARTUP_MARGIN:
        raise ValueError(f'the A500 cannot start the program: {chip} bytes of Chip and {other} bytes of other '
                         f'memory would remain after the room banks, {STARTUP_MARGIN} needed')
    print(f'A500 startup memory left after the room banks: Chip {chip}, other {other}')


def build_opening(sdk, data, output, reuse_assets=False, machine='a500'):
    data, output = Path(data).resolve(), Path(output).resolve()
    generated = output / 'assets'
    rope_link_length = MACHINE_ROPE_LINK_LENGTH.get(machine)
    tick_hz = MACHINE_TICK_HZ[machine]
    if reuse_assets:
        report = validate_assets(data, generated)
        if report.get('rope_link_length') != rope_link_length or report.get('tick_hz', 25) != tick_hz:
            raise ValueError('Amiga opening assets were built for another machine; rebuild without --reuse-assets')
        recipes, _ = ensure_original_imports(data, refresh_metadata=True)
        simulation = compile_rooms(amiga_recipes(recipes, tick_hz), generated / 'rooms')
        write_common(data, generated, recipes, simulation, report['families'],
                     max(variant['max_sprite_bytes'] for room in report['rooms'] for variant in (room, room['sword'])),
                     max(room['clips'] for room in report['rooms']), tick_hz)
    else:
        report = compile_opening(data, generated, rope_link_length=rope_link_length, tick_hz=tick_hz)
    prepare_native_assets(generated, report)
    message_boxes = compile_message_boxes(data, ROOT / 'assets/generated/gba', generated)
    budget = check_native_budget(generated, report, message_boxes['room_bytes'])
    # partition only at independent sprite-block boundaries; no frame-time allocation.
    for room in report['rooms']:
        for variant in (room, room['sword']):
            if (variant['world_bytes'] >= RESOURCE_CHIP_BYTES
                    or variant['bytes'] + variant['max_sprite_bytes'] > RESOURCE_NORMAL_BYTES + RESOURCE_CHIP_BYTES):
                raise ValueError(f"room {room['room']} exceeds the bounded Amiga resource banks")
    sources = [ROOT / name for name in SOURCES
               if name not in ('src/platform/amiga/main.c', 'src/platform/amiga/video/video.c')]
    if rope_link_length:
        # the rope is one rigid line instead of the engine's solved chain.
        sources = [ROOT / 'src/platform/amiga/mechanisms/rigidrope.c'
                   if source == ROOT / 'src/engine/mechanisms/grabropemotion.c' else source for source in sources]
    sources.extend(ROOT / name for name in OPENING_SOURCES)
    if machine != 'a500':
        # the room's whole scenery in Chip RAM: the A500 has no memory for it.
        sources.append(ROOT / 'src/platform/amiga/video/roomimage.c')
    sources.append(generated / 'opening_content.c')
    sources.append(generated / 'amiga_native_assets.c')
    sources += compile_audio(data, generated)
    sources.append(generated / 'amiga_message_box.c')
    build_report = dict(scope='experimental streamed 26-room Amiga opening',
                        full_game=False, pixel_scale=1, dithering=False,
                        resource_normal_bytes=RESOURCE_NORMAL_BYTES, resource_chip_bytes=RESOURCE_CHIP_BYTES,
                        graphics=report, native_budget=budget, message_boxes=message_boxes)
    build_report['machine'] = machine
    # one tick per picture: PAL shows 50 frames a second.
    defines = [f'DECEPTUS_TICK_HZ={tick_hz}', f'AMIGA_FRAMES_PER_PICTURE={50 // tick_hz}']
    if machine == 'a500':
        # the A500 shows less of some content (never a smaller screen) to keep its pace.
        defines.append('AMIGA_A500')
    if rope_link_length:
        defines.append(f'ROPE_LINK_LENGTH={rope_link_length}')
    build_program(sdk, output, sources, build_report, generated, tuple(defines), MACHINE_CPUS[machine])
    if machine == 'a500':
        # the A1200 has 2 MiB of Chip RAM: only the A500's memory is tight.
        check_startup_memory(json.loads((output / 'build.json').read_text()))
