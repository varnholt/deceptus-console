"""Build the MS-DOS opening with DJGPP and put it together as a folder a DOS machine can run.

build/dos/package/ (and the same as build/dos/deceptus-dos.zip) holds DECEPTUS.EXE, CWSDPMI.EXE (the DPMI host DJGPP programs need on plain DOS),
the room files (ROOMS\\, GFX\\) and a README. --route builds the route check's replay variant
(src/platform/dos/route.h) into build/dos-route/ instead.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess

from assets import ROOT
from bootstrap_dos import ensure_compiler, ensure_cwsdpmi
import dos_assets
import speed_route

SOURCES = (
    'src/engine/player/playerwater.c', 'src/engine/player/playerrope.c',
    'src/engine/mechanisms/grabrope.c', 'src/engine/mechanisms/grabropemotion.c', 'src/engine/mechanisms/moveablebox.c',
    'src/engine/mechanisms/crusher.c', 'src/engine/mechanisms/floorspikes.c', 'src/engine/mechanisms/spikeball.c',
    'src/engine/mechanisms/checkpointclock.c', 'src/engine/mechanisms/extra.c', 'src/engine/animation.c',
    'src/engine/world.c', 'src/engine/entities.c', 'src/engine/events.c', 'src/engine/mechanisms.c',
    'src/engine/logic.c', 'src/engine/pacing.c', 'src/engine/renderblend.c', 'src/engine/arith.c',
    'src/engine/compression.c', 'src/game/enemies.c', 'src/game/deceptus.c', 'src/game/adventure.c',
    'src/game/thunderstorm.c', 'src/game/soundcue.c', 'src/game/music.c', 'src/game/mechanismparts.c',
    'src/game/appearance.c', 'src/game/ropelink.c', 'src/game/roomcontent.c', 'src/game/weapons/playersword.c',
    'src/game/player/playeranimation.c', 'src/game/items/itemheadtorch.c',
    'src/platform/dos/main.c', 'src/platform/dos/rooms.c',
    'src/platform/dos/system/clock.c', 'src/platform/dos/system/keyboard.c', 'src/platform/dos/system/vga.c',
    'src/platform/dos/video/renderer.c', 'src/platform/dos/video/roomgfx.c', 'src/platform/dos/video/scenery.c',
    'src/platform/dos/video/ui.c',
)
ROUTE_SOURCES = ('src/platform/dos/route.c',)
AUDIO_FOLDER = ROOT / 'src/platform/dos/audio'
PACKAGE_README = """DECEPTUS - the opening, MS-DOS version

Needs: a 486 or better, 4 MB of memory, a VGA card, MS-DOS 5 or later.
Sound: a Sound Blaster (set by the BLASTER variable), or none.

Start: DECEPTUS.EXE (CWSDPMI.EXE must stay in the same folder).

Keys: cursor keys or W A S D move, Ctrl or Z jumps, Up interacts,
Space swings the sword, Tab opens the inventory, Esc pauses,
Return confirms. F10 quits to DOS.
"""


def compile_audio(data, generated):
    """The Sound Blaster backend's sources when it is in the tree, else the silent backend."""
    if (AUDIO_FOLDER).is_dir() and (ROOT / 'tools/dos_audio.py').is_file():
        import dos_audio
        return [Path(source) for source in dos_audio.compile_audio(data, generated)]
    return [ROOT / 'src/platform/dos/silent.c']


def validate_assets(data, generated):
    report = json.loads((generated / 'assets.json').read_text())
    if (report['converter_sha256'] != dos_assets.converter_identity()
            or len(report['rooms']) != 26):
        raise ValueError('DOS assets are stale or partial; rebuild without --reuse-assets')
    for room in report['rooms']:
        path = generated / 'gfx' / f"room{room['room']:02d}.gfx"
        if hashlib.sha256(path.read_bytes()).hexdigest() != room['sha256']:
            raise ValueError(f'DOS room graphics changed: {path}')
    return report


def write_limits(generated):
    """dos_limits.h: the largest room graphics file and room size, so the program reserves that memory
    once instead of allocating per room."""
    largest_file = largest_cells = 0
    for path in sorted((generated / 'gfx').glob('room*.gfx')):
        header = path.read_bytes()[:64]
        columns, rows = struct.unpack_from('<2H', header, 8)
        largest_file = max(largest_file, path.stat().st_size)
        largest_cells = max(largest_cells, columns * rows)
    (generated / 'dos_limits.h').write_text('\n'.join([
        '#ifndef DOS_LIMITS_H', '#define DOS_LIMITS_H',
        f'#define DOS_ROOM_GRAPHICS_BYTES {largest_file}UL',
        f'#define DOS_ROOM_CELLS {largest_cells}UL', '#endif']) + '\n')


def compile_program(compiler_folder, output, sources, generated, defines):
    """Compile each source and link DECEPTUS.EXE; returns the program's path."""
    exe = '.exe' if os.name == 'nt' else ''
    gcc = compiler_folder / f'i586-pc-msdosdjgpp-gcc{exe}'
    objects_dir = output / 'obj'
    objects_dir.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    environment['PATH'] = str(compiler_folder) + os.pathsep + environment['PATH']
    flags = ['-march=i486', '-O2', '-fomit-frame-pointer', '-std=gnu99', '-Wall', '-Wextra', '-Wno-unused-parameter',
             '-I' + str(ROOT / 'include'), '-I' + str(generated), '-I' + str(ROOT / 'src/platform/dos'),
             *('-D' + define for define in defines)]
    objects = []
    for source in sources:
        name = Path(source).relative_to(ROOT if Path(source).is_relative_to(ROOT) else Path(source).parent)
        target = objects_dir / (str(name).replace('\\', '_').replace('/', '_') + '.o')
        subprocess.run([str(gcc), *flags, '-c', str(source), '-o', str(target)], check=True, env=environment)
        objects.append(target)
    program = output / 'DECEPTUS.EXE'
    subprocess.run([str(gcc), '-o', str(program), *map(str, objects), '-lm'], check=True, env=environment)
    return program


def package(program, generated, folder):
    """The folder a DOS machine runs: the program, its DPMI host, the room files and a README."""
    shutil.rmtree(folder, ignore_errors=True)
    (folder / 'ROOMS').mkdir(parents=True)
    (folder / 'GFX').mkdir()
    shutil.copy2(program, folder / 'DECEPTUS.EXE')
    shutil.copy2(ensure_cwsdpmi(), folder / 'CWSDPMI.EXE')
    for index in range(26):
        shutil.copy2(generated / 'rooms' / f'room{index:02d}.drm', folder / 'ROOMS' / f'ROOM{index:02d}.DRM')
        shutil.copy2(generated / 'gfx' / f'room{index:02d}.gfx', folder / 'GFX' / f'ROOM{index:02d}.GFX')
    (folder / 'README.TXT').write_bytes(PACKAGE_README.replace('\n', '\r\n').encode('ascii'))
    shutil.make_archive(str(folder.parent / 'deceptus-dos'), 'zip', folder)
    return folder


def build(data, output, reuse_assets=False, route=False):
    data, output = Path(data).resolve(), Path(output).resolve()
    generated = ROOT / 'build/dos/assets'
    if reuse_assets:
        report = validate_assets(data, generated)
    else:
        report = dos_assets.compile_opening(data, generated)
    write_limits(generated)
    compiler_folder = ensure_compiler()
    sources = [ROOT / name for name in SOURCES] + [generated / 'dos_content.c'] + compile_audio(data, generated)
    defines = ['DECEPTUS_TICK_HZ=60']
    if route:
        sources += [ROOT / name for name in ROUTE_SOURCES]
        # the replay runs one tick per picture (include/deceptus/pacing.h).
        defines += ['DOS_ROUTE', 'DECEPTUS_PACING_LOCKED']
    if os.environ.get('DECEPTUS_PACING_LOCKED') == '1' and not route:
        # one tick per presentation (include/deceptus/pacing.h).
        defines.append('DECEPTUS_PACING_LOCKED')
    if speed_route.enabled():
        # game speed measurement on the opening route (tools/speed_report.py).
        sources += speed_route.extra_sources()
        defines += ['SPEED_REPORT']
    output.mkdir(parents=True, exist_ok=True)
    program = compile_program(compiler_folder, output, sources, generated, defines)
    folder = package(program, generated, output / 'package')
    total = sum(path.stat().st_size for path in folder.rglob('*') if path.is_file())
    largest = max(room['bytes'] for room in report['rooms'])
    build_report = dict(scope='26-room MS-DOS opening', route_replay=route, program_bytes=program.stat().st_size,
                        package_bytes=total, largest_room_file=largest, rooms=report['rooms'])
    (output / 'build.json').write_text(json.dumps(build_report, indent=2) + '\n')
    print(f'DOS: {program.stat().st_size} byte program, largest room file {largest} bytes, package {total} bytes in {folder}')
    return folder


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, default=ROOT / 'assets/game/data')
    parser.add_argument('--output-dir', type=Path)
    parser.add_argument('--reuse-assets', action='store_true')
    parser.add_argument('--route', action='store_true', help='build the route check replay variant')
    args = parser.parse_args()
    output = args.output_dir or ROOT / ('build/dos-route' if args.route else 'build/dos')
    build(args.data, output, args.reuse_assets, args.route)


if __name__ == '__main__':
    main()
