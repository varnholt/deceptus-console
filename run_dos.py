"""Play the MS-DOS opening in DOSBox-X, set up as a 486DX at 33 MHz with a Sound Blaster 16."""
import argparse
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / 'tools'))
from bootstrap_dos import ensure_dosbox
from build_dos import build

PACKAGE = ROOT / 'build/dos/package'
CYCLES_486DX_33 = 12010


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, default=ROOT / 'assets/game/data')
    parser.add_argument('--build', action='store_true', help='rebuild before playing')
    parser.add_argument('--prepare', action='store_true', help='build and set up DOSBox-X without starting it')
    args = parser.parse_args()
    if args.build or not (PACKAGE / 'DECEPTUS.EXE').is_file():
        build(args.data, ROOT / 'build/dos')
    program = ensure_dosbox()
    config = ROOT / 'build/dos/play.conf'
    config.write_text('\n'.join([
        '[dosbox]', 'machine=svga_s3', 'memsize=4', 'quit warning=false',
        '[cpu]', 'core=normal', 'cputype=486', f'cycles=fixed {CYCLES_486DX_33}',
        '[video]', 'vmemdelay=-1',
        '[sblaster]', 'sbtype=sb16', 'sbbase=220', 'irq=7', 'dma=1', 'hdma=5',
        '[autoexec]', f'mount c "{PACKAGE}"', 'c:', 'DECEPTUS.EXE', 'exit']) + '\n')
    if args.prepare:
        print(f'DOS package ready in {PACKAGE}; DOSBox-X settings in {config}')
        return 0
    return subprocess.call([str(program), '-fastlaunch', '-nopromptfolder', '-conf', str(config)], cwd=str(program.parent))


if __name__ == '__main__':
    raise SystemExit(main())
