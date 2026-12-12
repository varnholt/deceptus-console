"""Package a native Amiga build (A500 or A1200) for sharing.

Outputs, from one build:
  Deceptus-Amiga.hdf  one bootable hard disk image (OFS, boots on Kickstart 1.3 or later): write it
                      to a CF card or mount it in an emulator.
  Deceptus-Amiga.zip  the image plus a Windows starter that writes a WinUAE configuration for
                      wherever it is unpacked, and a readme. The user supplies their Kickstart ROM.
"""

import argparse
from pathlib import Path
import shutil
import zipfile

from amiga_hdf import write_hdf
from bootstrap import ROOT

# files the streamed renderer reads per room variant (rooms.c, loadTileGraphics and room content).
ROOM_FILES = ('.ans', '.atg', '.ant', '.asb', '.ahs', '.amb')
VOLUME = 'Deceptus'

STARTER = r'''@echo off
rem Writes deceptus.uae for this folder and opens it in WinUAE (a stock {machine}, PAL).
setlocal
set "HERE=%~dp0"
set "KICKSTART=%~1"
if "%KICKSTART%"=="" if exist "%HERE%kickstart.txt" set /p KICKSTART=<"%HERE%kickstart.txt"
if "%KICKSTART%"=="" set /p "KICKSTART=Path to your {kickstart} ROM: "
if not exist "%KICKSTART%" (
  echo Kickstart ROM not found: %KICKSTART%
  pause
  exit /b 1
)
> "%HERE%kickstart.txt" echo %KICKSTART%
> "%HERE%deceptus.uae" (
  echo config_description=Deceptus - {machine}
  echo use_gui=no
  echo kickstart_rom_file=%KICKSTART%
{hardware}  echo fastmem_size=0
  echo ntsc=false
  echo boot_rom_uae=automatic
  echo gfx_width_windowed=752
  echo gfx_height_windowed=574
  echo gfx_resolution=hires
  echo gfx_linemode=double
  echo sound_output=exact
  echo joyport0=mouse
  echo joyport1=kbd2
  echo hardfile2=rw,DH0:%HERE%Deceptus-Amiga.hdf,0,0,0,512,0,,uae0
  echo win32.start_not_captured=no
  echo input.config=0
)
if not "%WINUAE%"=="" (
  start "" "%WINUAE%" -f "%HERE%deceptus.uae"
) else (
  start "" "%HERE%deceptus.uae"
)
'''

README = '''Deceptus - {machine}
{underline}

{requirements}
The game is one hard disk image, Deceptus-Amiga.hdf (about 13 MB: too large for floppies).

Real Amiga
  Write Deceptus-Amiga.hdf to a CF card or hard drive with your usual tools, or copy
  the files from it (mount it in an emulator) onto an existing drive. To start it from a Shell:
      cd DH0:                  (the drive or folder that holds deceptus-amiga.exe)
      deceptus-amiga.exe
  The image also boots by itself. Some hard drive controllers keep drivers and buffers in
  memory; if the game reports that it needs more memory, boot without extra resident programs.

WinUAE
  Double-click start.bat. It asks once for your {kickstart} ROM file, remembers it, writes
  deceptus.uae next to itself and opens it. If .uae files do not open WinUAE, load deceptus.uae
  in WinUAE (Configurations > Load) and press Start, or set WINUAE to the path of winuae.exe
  before running start.bat. Other emulators: mount the image as a hard disk with a Rigid Disk
  Block (512-byte blocks, geometry read from the disk) and boot from it.

Controls
  Cursor keys move, Z or right Ctrl jumps, Up interacts, Space attacks, Tab opens the
  inventory, Esc pauses, Return accepts. Hold both mouse buttons to quit.

This is a work-in-progress build.
'''


# per machine: its name, the Kickstart the starter asks for, the readme's requirements and the
# WinUAE hardware lines (cycle exact, so the emulator runs as fast as the real machine).
MACHINES = {
    'a500': dict(machine='Amiga 500', kickstart='Kickstart 1.3',
                 requirements='A stock Amiga 500: 512K Chip RAM + 512K slow (trapdoor) RAM, or 1 MB Chip, '
                              'Kickstart 1.3 or\nlater, PAL.',
                 hardware=('quickstart=a500,1', 'cpu_model=68000', 'cpu_cycle_exact=true',
                           'cpu_memory_cycle_exact=true', 'blitter_cycle_exact=true', 'chipmem_size=1',
                           'bogomem_size=2')),
    'a1200': dict(machine='Amiga 1200', kickstart='Kickstart 3.1 (A1200)',
                  requirements='A stock Amiga 1200: 68020, 2 MB Chip RAM, no fast RAM needed, Kickstart 3.x, '
                               'PAL.\nIt needs a 68020 or better and does not start on an A500.',
                  hardware=('quickstart=a1200,1', 'cpu_model=68020', 'cpu_cycle_exact=true',
                            'cpu_memory_cycle_exact=true', 'cpu_multiplier=4', 'blitter_cycle_exact=true', 'chipset=aga',
                            'chipmem_size=4', 'bogomem_size=0', 'cpu_24bit_addressing=false')),
}


def machine_texts(machine):
    """The starter and readme for one machine."""
    spec = MACHINES[machine]
    hardware = ''.join(f'  echo {line}\n' for line in spec['hardware'])
    starter = STARTER.replace('{machine}', spec['machine']).replace('{kickstart}', spec['kickstart'])
    starter = starter.replace('{hardware}', hardware)
    title = 'Deceptus - ' + spec['machine']
    readme = README.replace('{machine}', spec['machine']).replace('{underline}', '=' * len(title))
    readme = readme.replace('{requirements}', spec['requirements']).replace('{kickstart}', spec['kickstart'])
    return starter, readme


def game_files(build):
    """The program, a boot script and the room data the game reads, as image paths."""
    build = Path(build)
    files = {'deceptus-amiga.exe': (build / 'deceptus-amiga.exe').read_bytes(),
             # booting starts the game with the volume root as its current directory.
             's/startup-sequence': b'deceptus-amiga.exe\n'}
    assets = build / 'assets'
    for area in sorted(assets.glob('area*')):
        for path in sorted(area.iterdir()):
            if path.suffix in ROOM_FILES:
                files[f'assets/{area.name}/{path.name}'] = path.read_bytes()
    for path in sorted((assets / 'rooms').glob('room*.drm')):
        files[f'assets/rooms/{path.name}'] = path.read_bytes()
    return files


def package(build, output, machine='a500'):
    output = Path(output)
    if output.exists():
        shutil.rmtree(output)
    output.mkdir(parents=True)
    image = output / 'Deceptus-Amiga.hdf'
    write_hdf(image, game_files(build), VOLUME)
    starter, readme = machine_texts(machine)
    for name, text in (('start.bat', starter), ('README.txt', readme)):
        (output / name).write_bytes(text.replace('\n', '\r\n').encode('ascii'))
    archive = output.with_suffix('.zip')
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as bundle:
        for path in sorted(output.iterdir()):
            bundle.write(path, Path('Deceptus-Amiga') / path.name)
    return image, archive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=ROOT / 'build/amiga-native-opening')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/amiga-package/Deceptus-Amiga')
    parser.add_argument('--machine', choices=sorted(MACHINES), default='a500',
                        help='the machine the build was made for (build_amiga.py --machine)')
    args = parser.parse_args()
    for path in package(args.build, args.output, args.machine):
        print(path)


if __name__ == '__main__':
    main()
