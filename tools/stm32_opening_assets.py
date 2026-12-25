"""Pack the 26-room opening for the STM32 backend as one QSPI image.

The GBA tutorial builder already converts the shared opening content into
240x160 4bpp background tiles, cell maps, 8bpp sprite frames and UI images.
This script reuses that output and concatenates the graphics into a single
binary image (flashed to the board's QSPI flash, memory mapped at 0x90000000)
plus C tables with blob offsets and the room definitions adapted from the GBA
generated C files.

Outputs in assets/generated/stm32:
  opening.bin           QSPI image (all graphics, palettes, maps and UI)
  opening_assets.h/.c   data layout, per-room metadata, room content tables
  gba_assets.h          type/constant header used by the generated room C
  gba_stubs.c           empty symbols referenced by the generated room C
  gba_sword_resources.h, gba_headtorch_resources.h, gba_rope_resources.h
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
GBA = ROOT / "assets" / "generated" / "gba"
OUTPUT = ROOT / "assets" / "generated" / "stm32"
AREA_COUNT = 26


def parse_define(text: str, name: str) -> int:
    match = re.search(rf"#define\s+{name}\s+(\d+)", text)
    if match is None:
        raise ValueError(f"missing #define {name}")
    return int(match.group(1))


def ensure_tutorial_assets(data: Path) -> None:
    if not (GBA / "room.c").is_file():
        subprocess.check_call([sys.executable, str(ROOT / "tools" / "tutorial_assets.py"), "--data", str(data)])


def first_constants(gba_header: str) -> list[str]:
    lines = []
    for line in gba_header.splitlines():
        if re.match(r"#define\s+GBA_\w+_FIRST\b", line) or re.match(
            r"#define\s+GBA_(MECHANISM_FRAME_COUNT|ACTOR_FRAME_BYTES|ACTOR_FRAME_COUNT)\b", line
        ):
            lines.append(line.strip())
    return lines


def stage_titles(room_source: str) -> list[str]:
    titles = []
    for line in room_source.splitlines():
        if not line.startswith("    {&deceptus_area"):
            continue
        values = re.findall(r'"([^"]*)"', line)
        if len(values) < 4:
            raise ValueError("unexpected gba_stages entry")
        titles.append(values[0])
    if len(titles) != AREA_COUNT:
        raise ValueError(f"expected {AREA_COUNT} stages, got {len(titles)}")
    return titles


def c_string(value: str) -> str:
    return json.dumps(value, ensure_ascii=True)


class Blob:
    def __init__(self) -> None:
        self.data = bytearray()

    def add(self, payload: bytes, align: int = 4) -> int:
        while len(self.data) % align:
            self.data.append(0)
        offset = len(self.data)
        self.data.extend(payload)
        return offset


def build(data: Path, output: Path) -> dict:
    ensure_tutorial_assets(data)
    room_source = (GBA / "room.c").read_text()
    titles = stage_titles(room_source)
    budget = json.loads((GBA / "budget.json").read_text())
    gba_header = (GBA / "gba_assets.h").read_text()
    area0_header = (GBA / "area0" / "gba_assets.h").read_text()
    constants = first_constants(area0_header)

    output.mkdir(parents=True, exist_ok=True)
    blob = Blob()

    shared_files = {
        "actors": "area0/actors.bin",
        "actors_palette": "area0/actors.pal",
        "mechanisms": "area0/mechanisms.bin",
        "mechanisms_palette": "area0/mechanisms.pal",
        "mechanisms_table": "area0/mechanisms.tbl",
        "ui": "ui.bin",
        "font": "font.bin",
        "menu_texture": "menu-texture.bin",
        "menu_palette": "menu-texture.pal",
        "menu_map": "menu-map.bin",
        "menu_sine": "menu-sine.bin",
    }
    shared_offsets = {}
    shared_sizes = {}
    for name, relative in shared_files.items():
        payload = (GBA / relative).read_bytes()
        shared_offsets[name] = blob.add(payload)
        shared_sizes[name] = len(payload)

    areas = []
    animation_lines = []
    storm_definitions = []
    animation_total = 0
    for index in range(AREA_COUNT):
        folder = GBA / f"area{index}"
        header = (folder / "gba_assets.h").read_text()
        columns = parse_define(header, "GBA_ROOM_COLUMNS")
        rows = parse_define(header, "GBA_ROOM_ROWS")
        pattern_count = parse_define(header, "GBA_PATTERN_COUNT")
        palette_offset = blob.add((folder / "background.pal").read_bytes())
        patterns_offset = blob.add((folder / "stream-patterns.bin").read_bytes())
        cells_offset = blob.add((folder / "stream-cells.bin").read_bytes())
        foreground_offset = blob.add((folder / "foreground-cells.bin").read_bytes())
        animation_cells_data = (folder / "animation-cells.bin").read_bytes()
        animation_durations_data = (folder / "animation-durations.bin").read_bytes()
        animation_cells_offset = blob.add(animation_cells_data)
        animation_durations_offset = blob.add(animation_durations_data)

        animations = json.loads((folder / "animations.json").read_text())
        animation_first = animation_total
        for clip in animations:
            left, top, width, height = clip["bounds"]
            durations = clip.get("frame_durations") or []
            duration_flag = len(durations) * 2
            animation_lines.append(
                "   {"
                + ", ".join(
                    str(value)
                    for value in (
                        left // 8,
                        top // 8,
                        width // 8,
                        height // 8,
                        clip["frame_count"],
                        clip["frame_ticks"],
                        animation_cells_offset + clip["cell_offset"],
                        animation_durations_offset + clip.get("duration_offset", 0),
                        clip.get("required_flags", 0),
                        clip.get("forbidden_flags", 0),
                        clip.get("plane", 0),
                        duration_flag,
                    )
                )
                + "},"
            )
        animation_total += len(animations)

        storm = budget["stages"][index]["background_fidelity"].get("storm_entries", [])
        storm_name = "0"
        if storm:
            storm_name = f"stm32_storm_entries_{index}"
            storm_definitions.append(
                f"static const DeceptusU8 {storm_name}[{len(storm)}] = {{" + ",".join(str(v) for v in storm) + "};"
            )
        areas.append(
            dict(
                columns=columns,
                rows=rows,
                pattern_count=pattern_count,
                palette_offset=palette_offset,
                patterns_offset=patterns_offset,
                cells_offset=cells_offset,
                foreground_offset=foreground_offset,
                animation_cells_offset=animation_cells_offset,
                animation_durations_offset=animation_durations_offset,
                animation_cells_bytes=len(animation_cells_data),
                animation_durations_bytes=len(animation_durations_data),
                animation_first=animation_first,
                animation_count=len(animations),
                storm=storm_name,
                storm_count=len(storm),
            )
        )

    while len(blob.data) % 4:
        blob.data.append(0)
    (output / "opening.bin").write_bytes(bytes(blob.data))

    area_lines = []
    for area in areas:
        area_lines.append(
            "   {"
            + ", ".join(
                str(value)
                for value in (
                    area["palette_offset"],
                    area["patterns_offset"],
                    area["cells_offset"],
                    area["foreground_offset"],
                    area["animation_cells_offset"],
                    area["animation_durations_offset"],
                    area["animation_cells_bytes"],
                    area["animation_durations_bytes"],
                    area["columns"],
                    area["rows"],
                    area["pattern_count"],
                    area["animation_count"],
                    area["storm_count"],
                    area["animation_first"],
                )
            )
            + f", {area['storm'] if area['storm'] != '0' else '0'}"
            + "},"
        )

    resources_block = room_source.split("const GbaUiResource gba_ui_resources[] = {", 1)[1].split("};", 1)[0]
    ui_resources = len([line for line in resources_block.splitlines() if line.strip().startswith("{")])
    ui_presentations = parse_define(gba_header, "GBA_UI_PRESENTATIONS")

    (output / "opening_assets.h").write_text(
        "#ifndef DECEPTUS_STM32_OPENING_ASSETS_H\n"
        "#define DECEPTUS_STM32_OPENING_ASSETS_H\n"
        '#include "deceptus/types.h"\n\n'
        f"#define DECEPTUS_STM32_AREA_COUNT {AREA_COUNT}\n"
        f"#define DECEPTUS_STM32_UI_PRESENTATIONS {ui_presentations}\n"
        f"#define DECEPTUS_STM32_UI_RESOURCE_COUNT {ui_resources}\n\n"
        "typedef struct Stm32OpeningAnimation\n"
        "{\n"
        "   DeceptusU16 left, top, columns, rows;\n"
        "   DeceptusU16 frames, frame_ticks;\n"
        "   DeceptusU32 cells_offset, durations_offset;\n"
        "   DeceptusU16 required_flags, forbidden_flags;\n"
        "   DeceptusU8 plane;\n"
        "   DeceptusU8 duration_bytes;\n"
        "} Stm32OpeningAnimation;\n\n"
        "typedef struct Stm32OpeningArea\n"
        "{\n"
        "   DeceptusU32 palette_offset, patterns_offset, cells_offset, foreground_offset;\n"
        "   DeceptusU32 animation_cells_offset, animation_durations_offset;\n"
        "   DeceptusU32 animation_cells_bytes, animation_durations_bytes;\n"
        "   DeceptusU16 columns, rows, pattern_count;\n"
        "   DeceptusU8 animation_count, storm_count;\n"
        "   DeceptusU16 animation_first;\n"
        "   const DeceptusU8 *storm_entries;\n"
        "} Stm32OpeningArea;\n\n"
        "typedef struct Stm32OpeningData\n"
        "{\n"
        "   DeceptusU32 actors_offset, actors_palette_offset, actors_size;\n"
        "   DeceptusU32 mechanisms_offset, mechanisms_palette_offset, mechanisms_table_offset;\n"
        "   DeceptusU32 ui_offset, ui_size, font_offset, font_size;\n"
        "   DeceptusU32 menu_texture_offset, menu_palette_offset, menu_map_offset, menu_sine_offset;\n"
        "   DeceptusU32 total_bytes;\n"
        "   const Stm32OpeningArea *areas;\n"
        "   const Stm32OpeningAnimation *animations;\n"
        "} Stm32OpeningData;\n\n"
        "extern const Stm32OpeningData deceptusStm32OpeningData;\n"
        "extern const Stm32OpeningAnimation deceptusStm32OpeningAnimations[];\n\n"
        "#endif\n"
    )

    (output / "opening_assets.c").write_text(
        '#include "opening_assets.h"\n\n'
        + "\n".join(storm_definitions)
        + "\n\n"
        + "const Stm32OpeningAnimation deceptusStm32OpeningAnimations[] = {\n"
        + "\n".join(animation_lines)
        + ("\n" if animation_lines else "")
        + "};\n\n"
        + "static const Stm32OpeningArea stm32_opening_areas[] = {\n"
        + "\n".join(area_lines)
        + "\n};\n\n"
        + "const Stm32OpeningData deceptusStm32OpeningData = {\n"
        + f"   {shared_offsets['actors']}, {shared_offsets['actors_palette']}, {shared_sizes['actors']},\n"
        + f"   {shared_offsets['mechanisms']}, {shared_offsets['mechanisms_palette']}, {shared_offsets['mechanisms_table']},\n"
        + f"   {shared_offsets['ui']}, {shared_sizes['ui']}, {shared_offsets['font']}, {shared_sizes['font']},\n"
        + f"   {shared_offsets['menu_texture']}, {shared_offsets['menu_palette']}, {shared_offsets['menu_map']}, {shared_offsets['menu_sine']},\n"
        + f"   {len(blob.data)},\n"
        + "   stm32_opening_areas, deceptusStm32OpeningAnimations\n"
        + "};\n"
    )

    content = room_source.replace("gba_tutorial_definition", "stm32_tutorial_definition")
    (output / "opening_content.c").write_text(content)

    defined = set()
    for line in room_source.splitlines():
        if line.lstrip().startswith("extern"):
            continue
        for match in re.finditer(r"\bconst\s+[A-Za-z0-9_ ]+?\b(\w+)\s*\[", line):
            defined.add(match.group(1))
    extern_symbols = set()
    for match in re.finditer(r"extern\s+const\s+DeceptusU8\s+([^;]+);", room_source):
        for name in match.group(1).split(","):
            extern_symbols.add(name.strip().split("[")[0].strip())
    stub_lines = ['#include "deceptus/types.h"']
    for name in sorted(extern_symbols - defined):
        stub_lines.append(f"const DeceptusU8 {name}[4] = {{0, 0, 0, 0}};")

    (output / "gba_stubs.c").write_text("\n".join(stub_lines) + "\n")

    structs = """#ifndef GBA_ASSETS_H
#define GBA_ASSETS_H
#include "deceptus/types.h"
#include "deceptus/engine.h"
#include "deceptus/adventure.h"
typedef struct GbaBackgroundAnimation
{
   DeceptusU16 left, top, columns, rows, frames, frame_ticks;
   const DeceptusU8 *cells;
   DeceptusU16 required_flags, forbidden_flags;
   const DeceptusU16 *durations;
   DeceptusU8 plane;
} GbaBackgroundAnimation;
typedef struct GbaMechanismResource
{
   DeceptusU32 offset;
   DeceptusU32 palette_offset;
   DeceptusU16 bytes;
   DeceptusU8 columns, rows, palette_first, palette_count;
   DeceptusU16 reserved;
} GbaMechanismResource;
typedef struct GbaStage
{
   const DeceptusRoom *room;
   const DeceptusU8 *palette, *patterns, *cells;
   DeceptusU16 pattern_count;
   const char *title, *instruction, *hint1, *hint2;
   const GbaBackgroundAnimation *animations;
   DeceptusU8 animation_count;
   const DeceptusU8 *foreground_cells;
   const DeceptusU8 *storm_entries;
   DeceptusU8 storm_count;
} GbaStage;
typedef struct GbaUiResource
{
   DeceptusU32 graphics, palette, map;
   DeceptusU16 patterns;
   DeceptusU8 columns, rows;
} GbaUiResource;
typedef struct GbaUiPresentation
{
   const DeceptusInteraction *action;
   DeceptusU16 page_first, cue_first, cue_count;
   DeceptusI16 x, y;
} GbaUiPresentation;
"""
    structs += "\n".join(constants) + "\n"
    structs += f"#define GBA_UI_PRESENTATIONS {ui_presentations}\n"
    structs += f"#define DECEPTUS_STM32_UI_RESOURCE_COUNT {ui_resources}\n"
    structs += """extern const GbaStage gba_stages[];
extern const struct DeceptusAdventureDef stm32_tutorial_definition;
extern const GbaUiResource gba_ui_resources[];
extern const GbaUiPresentation gba_ui_presentations[];
extern const DeceptusU16 gba_menu_main[];
extern const DeceptusU16 gba_menu_pause[];
extern const DeceptusU16 gba_menu_options[];
extern const DeceptusU16 gba_menu_confirm[];
extern const DeceptusU16 gba_menu_controls[];
extern const DeceptusU16 gba_menu_exit[];
extern const DeceptusU16 gba_menu_inventory[];
#endif
"""
    (output / "gba_assets.h").write_text(structs)

    for header in ("gba_sword_resources.h", "gba_headtorch_resources.h", "gba_rope_resources.h"):
        shutil.copyfile(GBA / "area0" / header, output / header)

    report = {
        "areas": len(areas),
        "animations": animation_total,
        "blob_bytes": len(blob.data),
        "blob_sha256": hashlib.sha256(bytes(blob.data)).hexdigest(),
        "titles": titles,
    }
    (output / "opening_report.json").write_text(json.dumps(report, indent=2) + "\n")
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=ROOT / "assets" / "game" / "data")
    parser.add_argument("--output", type=Path, default=OUTPUT)
    arguments = parser.parse_args()
    report = build(arguments.data, arguments.output)
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
