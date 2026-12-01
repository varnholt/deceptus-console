"""Adopt a newer original: report what to port, import its content, check all four consoles.

Checks the requested deceptus_engine revision (origin/master by default; fetch it first) out into a
temporary worktree, so the checkout's own branch and local changes play no part, then:

1. writes the porting report (tools/port_report.py) to build/port-report.md;
2. imports the content into assets/game (tools/import_game_content.py);
3. runs the route verifiers of the GBA, SNES and Mega Drive (deceptus.py verify) and builds the Amiga
   image, which has no route verifier yet but still has to convert the content and fit in memory.

The imported content is left uncommitted for review. Exits non-zero when a check fails.
"""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

from import_game_content import import_content
from port_report import report

ROOT = Path(__file__).resolve().parents[1]
REPORT = ROOT / 'build/port-report.md'
CHECKS = {'gba': 'verify', 'snes': 'verify', 'smd': 'verify', 'amiga': 'build'}


def check(target):
    result = subprocess.run([sys.executable, str(ROOT / 'deceptus.py'), CHECKS[target], target], cwd=ROOT)
    return result.returncode == 0


def refresh(source, until):
    # missing toolchains would otherwise only show as four failed checks after the import.
    if subprocess.run([sys.executable, str(ROOT / 'deceptus.py'), 'doctor'], cwd=ROOT).returncode != 0:
        print('toolchains incomplete: see the doctor report above (python tools/bootstrap.py)')
        return False
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(report(source, until) + '\n', encoding='utf-8')
    print(f'Porting report: {REPORT}', flush=True)
    with tempfile.TemporaryDirectory() as folder:
        checkout = Path(folder) / 'original'
        subprocess.run(['git', '-C', str(source), 'worktree', 'add', '--detach', str(checkout), until], check=True)
        try:
            import_content(checkout)
        finally:
            subprocess.run(['git', '-C', str(source), 'worktree', 'remove', '--force', str(checkout)], check=True)
    results = {target: check(target) for target in CHECKS}
    for target, passed in results.items():
        print(f'{target} {CHECKS[target]}: {"passed" if passed else "FAILED"}')
    return all(results.values())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('source', type=Path, help='original deceptus_engine checkout')
    parser.add_argument('--until', default='origin/master', help='original revision to adopt (default origin/master)')
    arguments = parser.parse_args()
    sys.exit(0 if refresh(arguments.source.resolve(), arguments.until) else 1)
