"""Replay the opening route on the STM32 simulator and check every checkpoint.

The STM32 port runs the MS-DOS port's rooms, so it replays the MS-DOS route (verify_dos.py) and must
reach the same states. The route variant of the simulator (build_stm32.py --simulator) has no window:
it reads ROUTE.BIN, runs one tick per picture as fast as the PC draws, and writes ROUTE.LOG, a
screenshot per checkpoint and TIMING.LOG. The timings are the PC's, not the board's.
"""

import argparse
import json
from pathlib import Path
import shutil
import subprocess

from PIL import Image

from assets import ROOT
from verify_dos import read_states, write_route
from verify_opening import ROUTE, check


def verify(program, route_path=ROUTE, shots=None, timeout=600):
    route = json.loads(Path(route_path).read_text())
    folder = Path(program).resolve().parent / 'run'
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir()
    write_route(route, folder)
    subprocess.run([str(Path(program).resolve())], cwd=folder, timeout=timeout,
                   creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    if not (folder / 'ROUTE.LOG').is_file():
        raise AssertionError('the simulator wrote no ROUTE.LOG')
    states, status = read_states(folder)
    failures, checkpoints = [], []
    for number, point in enumerate(sorted(route['checkpoints'], key=lambda point: point['step'])):
        state = states.get(point['step'])
        if state is None:
            failures.append(f"{point['name']}: not reached")
            continue
        try:
            check(state, point['expected'], point['name'])
        except AssertionError as error:
            failures.append(f"{point['name']}: {error}")
        checkpoints.append(dict(name=point['name'], **state))
        shot = folder / f'SHOT{number:03d}.BMP'
        if shots and shot.is_file():
            Path(shots).mkdir(parents=True, exist_ok=True)
            Image.open(shot).save(Path(shots) / f"{number:02d}-{point['name']}.png")
    if status != 'DONE':
        failures.append(f'route replay ended with {status}')
    return dict(scope=route['scope'], status=status, checkpoints=checkpoints, failures=failures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--route', type=Path, default=ROUTE, help='route file (default: the opening route)')
    parser.add_argument('--program', type=Path, default=ROOT / 'build/stm32/simulator-route/simulator.exe')
    parser.add_argument('--shots', type=Path, help='save each checkpoint screenshot here as PNG')
    args = parser.parse_args()
    report = verify(args.program, route_path=args.route, shots=args.shots)
    print(f"{len(report['checkpoints'])} checkpoints; status {report['status']}")
    if report['failures']:
        raise SystemExit('STM32 route check failed:\n  ' + '\n  '.join(report['failures']))


if __name__ == '__main__':
    main()
