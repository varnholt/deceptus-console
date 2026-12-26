"""Replay the opening route on the MS-DOS build in DOSBox-X and check every checkpoint.

The route check's build (build_dos.py --route) reads the route's inputs from ROUTE.BIN, one tick per
picture, and writes the game's state at each checkpoint (ROUTE.LOG), a screenshot per checkpoint and
how long each room's pictures took to draw (TIMING.LOG). DOSBox-X runs it without a window or sound,
emulating a 486DX at 33 MHz (DOSBox-X's own figure of about 12,010 instructions per millisecond), so
the timings estimate that machine.
"""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import time

from PIL import Image

from assets import ROOT
from bootstrap_dos import ensure_dosbox
from verify_opening import ROUTE, check, route_steps

# DOSBox-X's "486DX 33MHz" setting.
CYCLES_486DX_33 = 12010
FIELDS = ('room', 'x', 'y', 'mode', 'flags', 'health', 'deaths', 'content_error', 'has_sword', 'ticks', 'page')
# a picture later than two 70 Hz display frames breaks the even 35 pictures a second.
LATE_MICROSECONDS = 28536


def write_route(route, folder):
    steps = route_steps(route, 'dos')
    payload = struct.pack('<I', len(steps)) + b''.join(struct.pack('<HH', ticks, buttons) for ticks, buttons in steps)
    checkpoints = sorted(point['step'] for point in route['checkpoints'])
    payload += struct.pack('<I', len(checkpoints)) + b''.join(struct.pack('<I', step) for step in checkpoints)
    (folder / 'ROUTE.BIN').write_bytes(payload)


def dosbox_config(folder, cycles):
    lines = ['[sdl]', 'autolock=false', 'showmenu=false',
             '[dosbox]', 'machine=svga_s3', 'memsize=4', 'quit warning=false',
             '[cpu]', 'core=normal', 'cputype=486', f'cycles=fixed {cycles}' if cycles else 'cycles=max',
             '[video]', 'vmemdelay=-1',
             '[mixer]', 'nosound=true',
             '[sblaster]', 'sbtype=none',
             '[speaker]', 'pcspeaker=false',
             '[autoexec]', f'mount c "{folder}"', 'c:', 'DECEPTUS.EXE > RUN.TXT', 'exit']
    config = folder / 'dosbox-x.conf'
    config.write_text('\n'.join(lines) + '\n')
    return config


def run_dosbox(folder, cycles, timeout):
    """Runs the package's DECEPTUS.EXE in DOSBox-X without a window; returns the exit time in seconds."""
    program = ensure_dosbox()
    config = dosbox_config(folder, cycles)
    started = time.monotonic()
    process = subprocess.Popen([str(program), '-silent', '-fastlaunch', '-nopromptfolder', '-conf', str(config)],
                               cwd=str(program.parent), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise AssertionError(f'DOSBox-X did not finish within {timeout} s')
    return time.monotonic() - started


def read_states(folder):
    lines = (folder / 'ROUTE.LOG').read_text().split('\n')
    states, status = {}, None
    for line in filter(None, lines):
        values = line.split()
        if values[0] in ('DONE', 'FAILED', 'STOPPED'):
            status = values[0]
            continue
        numbers = list(map(int, values))
        state = dict(zip(FIELDS, numbers[1:12]))
        state['inventory'] = numbers[12:19]
        states[numbers[0]] = state
    return states, status


def read_timing(folder, titles):
    rooms, memory = [], {}
    for line in filter(None, (folder / 'TIMING.LOG').read_text().split('\n')):
        if line.startswith('parts'):
            totals = list(map(int, line.split()[1:]))
            memory['parts_ms'] = dict(zip(('ticks', 'background', 'sprites', 'foreground', 'interface', 'present'),
                                          (round(total / 1000) for total in totals)))
            continue
        if line.startswith('memory'):
            total, least_free = map(int, line.split()[1:])
            memory.update(total_bytes=total, least_free_bytes=least_free, most_used_bytes=total - least_free)
            continue
        room, pictures, late, total, longest = map(int, line.split())
        rooms.append(dict(room=room, title=titles[room], pictures=pictures, late=late,
                          late_share=round(late / pictures, 4), average_ms=round(total / pictures / 1000, 2),
                          longest_ms=round(longest / 1000, 2),
                          pictures_per_second=round(min(35.0, 1e6 * pictures / total), 1) if total else 35.0))
    return rooms, memory


def verify(package, route_path=ROUTE, cycles=CYCLES_486DX_33, shots=None, timeout=3600):
    route = json.loads(Path(route_path).read_text())
    folder = Path(package).resolve()
    for name in ('ROUTE.LOG', 'TIMING.LOG', 'RUN.TXT'):
        (folder / name).unlink(missing_ok=True)
    for shot in folder.glob('SHOT*.BMP'):
        shot.unlink()
    write_route(route, folder)
    seconds = run_dosbox(folder, cycles, timeout)
    if not (folder / 'ROUTE.LOG').is_file():
        output = (folder / 'RUN.TXT').read_text(errors='replace') if (folder / 'RUN.TXT').is_file() else ''
        raise AssertionError('the DOS build wrote no ROUTE.LOG: ' + output.strip())
    states, status = read_states(folder)
    report = dict(scope=route['scope'], route_sha256=hashlib.sha256(Path(route_path).read_bytes()).hexdigest(),
                  cycles=cycles, seconds=round(seconds, 1), status=status, checkpoints=[])
    failures = []
    ordered = sorted(route['checkpoints'], key=lambda point: point['step'])
    for number, point in enumerate(ordered):
        state = states.get(point['step'])
        if state is None:
            failures.append(f"{point['name']}: not reached")
            continue
        try:
            check(state, point['expected'], point['name'])
        except AssertionError as error:
            failures.append(f"{point['name']}: {error}")
        report['checkpoints'].append(dict(name=point['name'], **state))
        if shots:
            shot = folder / f'SHOT{number:03d}.BMP'
            if shot.is_file():
                Path(shots).mkdir(parents=True, exist_ok=True)
                Image.open(shot).save(Path(shots) / f"{number:02d}-{point['name']}.png")
    titles = {}
    for index in range(26):
        titles[index] = str(index)
    content = ROOT / 'build/dos/assets/assets.json'
    if content.is_file():
        titles.update({room['room']: room['title'] for room in json.loads(content.read_text())['rooms']})
    report['rooms'], report['memory'] = read_timing(folder, titles) if (folder / 'TIMING.LOG').is_file() else ([], {})
    report['failures'] = failures
    if status != 'DONE':
        failures.append(f'route replay ended with {status}')
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--route', type=Path, default=ROUTE, help='route file (default: the opening route)')
    parser.add_argument('--package', type=Path, default=ROOT / 'build/dos-route/package')
    parser.add_argument('--build', action='store_true', help='build the route check variant first')
    parser.add_argument('--cycles', type=int, default=CYCLES_486DX_33, help='0 runs DOSBox-X as fast as it can')
    parser.add_argument('--shots', type=Path, help='save each checkpoint screenshot here as PNG')
    parser.add_argument('--report', type=Path, default=ROOT / 'build/dos-route/verify.json')
    args = parser.parse_args()
    if args.build:
        from build_dos import build
        build(ROOT / 'assets/game/data', args.package.parent, reuse_assets=False, route=True)
    report = verify(args.package, route_path=args.route, cycles=args.cycles, shots=args.shots)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, indent=2) + '\n')
    for room in report['rooms']:
        print(f"room {room['room']:2d} {room['title'][:28]:28s} {room['pictures']:6d} pictures, "
              f"{room['average_ms']:6.2f} ms average, {room['late_share'] * 100:5.1f}% late, "
              f"about {room['pictures_per_second']:4.1f} pictures/s")
    if report['memory']:
        print('time per part (ms):', report['memory'].get('parts_ms'))
        print(f"memory: at most {report['memory']['most_used_bytes'] // 1024} KiB of "
              f"{report['memory']['total_bytes'] // 1024} KiB in use")
    print(f"{len(report['checkpoints'])} checkpoints in {report['seconds']} s; status {report['status']}")
    if report['failures']:
        raise SystemExit('DOS route check failed:\n  ' + '\n  '.join(report['failures']))
    print('DOS route check passed')


if __name__ == '__main__':
    main()
