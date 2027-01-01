"""Game speed per room on every system, in one run: python tools/speed_report.py --system all

Builds each system's opening with SPEED_REPORT (include/deceptus/speedreport.h): the game plays the
opening route itself, one route input per simulation tick, at the build's normal pacing, and counts
per room the ticks it ran, the ticks the pacing limit dropped, the pictures and their display
frames. The emulators run headless, muted and as fast as they can (their emulated time is what
counts); the systems run in parallel. Game speed is ticks run / (ticks run + ticks dropped).

The route must end in the same state as the pacing-locked route verifiers: every checkpoint is
compared in the game, and a run that misses one is reported as failed. --locked builds one tick per
picture (DECEPTUS_PACING_LOCKED), which must give 100% everywhere.
"""
import argparse
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import speed_route  # noqa: E402

ROOT = speed_route.ROOT
SYSTEMS = ('gba', 'snes', 'smd', 'a500', 'a1200', 'dos')
# the route platform, the tick rate the route is played at, and the display rate.
PLATFORM = {'gba': 'gba', 'snes': 'snes', 'smd': 'smd', 'a500': 'amiga', 'a1200': 'amiga', 'dos': 'dos'}
DISPLAY_HZ = {'gba': 59.73, 'snes': 60.1, 'smd': 59.92, 'a500': 50.0, 'a1200': 50.0, 'dos': 70.0}
ROUTE_TICK_HZ = 60
CORES = {'gba': ('mgba/mgba_libretro.dll', {'mgba_use_bios': 'OFF', 'mgba_frameskip': '0'}),
         'snes': ('snes9x/snes9x_libretro.dll', {'snes9x_block_invalid_vram_access': 'enabled'}),
         'smd': ('genesis_plus_gx/genesis_plus_gx_libretro.dll', {})}
KICKSTARTS = {'a500': Path('D:/games/emulation/amiga/kickstart_1_3.rom'),
              'a1200': Path('D:/games/emulation/amiga/kickstart_3_1_a1200.rom')}
ROOM_NAMES = {0: 'Cell', 1: 'Lower Cells', 2: 'Crossroads', 3: 'Upper Cells', 4: 'Cellar', 5: "Guards' Office",
              6: 'Main Hall', 7: 'Altar', 8: 'Clockwork Antechamber', 9: 'Loop', 10: 'Sewers', 11: "Fool's Ledge",
              12: 'Mines Antechamber', 13: 'Sealed Cells', 14: 'Flooded Chamber', 15: 'Rift Engine',
              18: 'Reading Room', 19: 'Skull Room', 20: 'Cannon Fodder', 21: 'Graveyard', 22: 'Mausoleum',
              23: 'Old Graves', 24: 'Owl Shrine', 25: 'Crypt'}
MARKER = (0x5350, 0x4452)
HEADER_WORDS = 11
ROOMS = 32
ROOM_WORDS = 5
REPORT_WORDS = HEADER_WORDS + ROOMS * ROOM_WORDS
FINAL_ROOM = 7
LIBRETRO_FRAME_LIMIT = 200000
AMIGA_TIMEOUT = 5400
DOS_TIMEOUT = 1800
# DOSBox-X's "486DX 33MHz" setting, as tools/verify_dos.py uses.
DOS_CYCLES = 12010


def folder_for(system, locked):
    return ROOT / 'build/speed-report' / (system + ('-locked' if locked else ''))


def config():
    from deceptus import amiga_sdk, data_folder, llvm_tools, load_config, pvsneslib, sgdk
    settings = load_config()
    return dict(data=data_folder(settings).resolve(), llvm=llvm_tools(settings), pvsneslib=pvsneslib(settings),
                sgdk=sgdk(settings), amiga_sdk=amiga_sdk(settings))


def build(system, locked, settings, log, reuse_assets=False):
    """Builds the measurement variant of one system into its own folder; returns the program path."""
    folder = folder_for(system, locked)
    folder.mkdir(parents=True, exist_ok=True)
    route = folder / 'speed_route.c'
    speed_route.write_route(PLATFORM[system], route, ROUTE_TICK_HZ)
    environment = dict(os.environ, SPEED_REPORT=str(route))
    environment.pop('DECEPTUS_PACING_LOCKED', None)
    if locked:
        environment['DECEPTUS_PACING_LOCKED'] = '1'
    data = str(settings['data'])
    python = [sys.executable]
    if system == 'gba':
        clang, linker, objcopy = settings['llvm']
        command = [*python, ROOT / 'tools/build_gba.py', '--scene', 'tutorial', '--data', data, '--output-dir', folder,
                   '--clang', clang, '--linker', linker, '--objcopy', objcopy]
        program = folder / 'deceptus-tutorial.gba'
    elif system == 'snes':
        command = [*python, ROOT / 'tools/build_snes.py', '--scene', 'tutorial', '--data', data, '--sdk',
                   settings['pvsneslib'], '--cartridge', 'sa1', '--output-dir', folder]
        program = folder / 'deceptus-tutorial.sfc'
    elif system == 'smd':
        command = [*python, ROOT / 'tools/build_smd.py', '--scene', 'tutorial', '--data', data, '--sdk', settings['sgdk'],
                   '--output-dir', folder, '--clang', settings['llvm'][0]]
        program = folder / 'deceptus-tutorial.bin'
    elif system in ('a500', 'a1200'):
        command = [*python, ROOT / 'tools/build_amiga.py', '--sdk', settings['amiga_sdk'], '--data', data,
                   '--output-dir', folder, '--machine', system, '--tick-hz', str(ROUTE_TICK_HZ)]
        program = folder / 'deceptus-amiga.exe'
    else:
        command = [*python, ROOT / 'tools/build_dos.py', '--data', data, '--output-dir', folder]
        program = folder / 'package/DECEPTUS.EXE'
    if reuse_assets:
        # the build scripts check that the converted assets still match their sources and converters.
        command.append('--reuse-room-assets' if system == 'gba' else '--reuse-assets')
    with open(log, 'w') as output:
        result = subprocess.run(list(map(str, command)), cwd=ROOT, env=environment, stdout=output,
                                stderr=subprocess.STDOUT)
    if result.returncode or not program.is_file():
        raise RuntimeError(f'{system}: build failed, see {log}')
    return program


def decode(payload, offset, order):
    words = struct.unpack_from(order + f'{REPORT_WORDS}H', payload, offset)
    header = words[:HEADER_WORDS]
    rooms = {}
    for room in range(ROOMS):
        ticks, dropped, pictures, frames, worst = words[HEADER_WORDS + room * ROOM_WORDS:
                                                        HEADER_WORDS + (room + 1) * ROOM_WORDS]
        if ticks or pictures:
            rooms[room] = dict(ticks=ticks, dropped=dropped, pictures=pictures, frames=frames, worst=worst)
    return dict(finished=header[2], checkpoints=header[3], failed_checkpoint=header[4], final_room=header[5],
                step=header[6], rooms=rooms)


def find_report(payload):
    """The report in a memory or file image, in either byte order; None when it is not there."""
    for order in ('<', '>'):
        offset = payload.find(struct.pack(order + '2H', *MARKER))
        while offset >= 0:
            if offset % 2 == 0 and offset + REPORT_WORDS * 2 <= len(payload):
                return decode(payload, offset, order)
            offset = payload.find(struct.pack(order + '2H', *MARKER), offset + 1)
    return None


def run_libretro(system, program):
    from emulator import Emulator

    class Descriptor(ctypes.Structure):
        _fields_ = [('flags', ctypes.c_uint64), ('ptr', ctypes.c_void_p), ('offset', ctypes.c_size_t),
                    ('start', ctypes.c_size_t), ('select', ctypes.c_size_t), ('disconnect', ctypes.c_size_t),
                    ('len', ctypes.c_size_t), ('addrspace', ctypes.c_char_p)]

    class MemoryMap(ctypes.Structure):
        _fields_ = [('descriptors', ctypes.POINTER(Descriptor)), ('num_descriptors', ctypes.c_uint)]

    class Headless(Emulator):
        """no picture conversion: only the game's own counters matter. keeps the core's memory map, as
        some cores (mGBA) give only part of the work RAM as system RAM."""
        regions = []

        def environment(self, command, data):
            if command & 0xFFFF == 36:  # set memory maps
                memory_map = ctypes.cast(data, ctypes.POINTER(MemoryMap))[0]
                self.regions = [(memory_map.descriptors[index].ptr, memory_map.descriptors[index].len)
                                for index in range(memory_map.num_descriptors)
                                if memory_map.descriptors[index].ptr and memory_map.descriptors[index].len]
                return True
            return super().environment(command, data)

        def video(self, data, width, height, pitch):
            self.video_frames += 1

    core, options = CORES[system]
    emulator = Headless(ROOT / '.tools' / core, program, options)
    emulator.core.retro_get_memory_data.restype = ctypes.c_void_p
    frames = 0
    try:
        if system == 'smd':
            # six-button pad, as tools/benchmark_smd_opening.py sets it.
            emulator.core.retro_set_controller_port_device(0, 513)
        while frames < LIBRETRO_FRAME_LIMIT:
            emulator.run(600)
            frames += 600
            regions = [(emulator.core.retro_get_memory_data(memory), emulator.core.retro_get_memory_size(memory))
                       for memory in (2, 0)] + emulator.regions
            for pointer, size in regions:
                if not size or not pointer or size > 1 << 24:
                    continue
                report = find_report(ctypes.string_at(pointer, size))
                if report and report['finished']:
                    report['emulator'] = emulator.version
                    report['emulated_frames'] = frames
                    return report
        raise RuntimeError(f'{system}: the route did not end within {LIBRETRO_FRAME_LIMIT} display frames')
    finally:
        emulator.close()


class HiddenDesktop:
    """Starts programs on a desktop that is never shown: no window, no taskbar entry, no focus or
    mouse capture."""
    NAME = 'speed-report-hidden'

    def __init__(self):
        self.user32 = ctypes.WinDLL('user32', use_last_error=True)
        self.kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
        self.user32.CreateDesktopW.restype = wintypes.HANDLE
        self.user32.CreateDesktopW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, ctypes.c_void_p, wintypes.DWORD,
                                               wintypes.DWORD, ctypes.c_void_p]
        self.desktop = self.user32.CreateDesktopW(self.NAME, None, None, 0, 0x10000000, None)
        if not self.desktop:
            raise OSError(ctypes.get_last_error(), 'CreateDesktopW failed')

    def start(self, arguments, folder):
        class StartupInfo(ctypes.Structure):
            _fields_ = [('cb', wintypes.DWORD), ('lpReserved', wintypes.LPWSTR), ('lpDesktop', wintypes.LPWSTR),
                        ('lpTitle', wintypes.LPWSTR), ('dwX', wintypes.DWORD), ('dwY', wintypes.DWORD),
                        ('dwXSize', wintypes.DWORD), ('dwYSize', wintypes.DWORD), ('dwXCountChars', wintypes.DWORD),
                        ('dwYCountChars', wintypes.DWORD), ('dwFillAttribute', wintypes.DWORD),
                        ('dwFlags', wintypes.DWORD), ('wShowWindow', wintypes.WORD), ('cbReserved2', wintypes.WORD),
                        ('lpReserved2', ctypes.c_void_p), ('hStdInput', wintypes.HANDLE),
                        ('hStdOutput', wintypes.HANDLE), ('hStdError', wintypes.HANDLE)]

        class ProcessInformation(ctypes.Structure):
            _fields_ = [('hProcess', wintypes.HANDLE), ('hThread', wintypes.HANDLE),
                        ('dwProcessId', wintypes.DWORD), ('dwThreadId', wintypes.DWORD)]

        startup = StartupInfo()
        startup.cb = ctypes.sizeof(startup)
        startup.lpDesktop = self.NAME
        info = ProcessInformation()
        command = ctypes.create_unicode_buffer(subprocess.list2cmdline(list(map(str, arguments))))
        if not self.kernel32.CreateProcessW(None, command, None, None, False, 0x200, None, str(folder),
                                            ctypes.byref(startup), ctypes.byref(info)):
            raise OSError(ctypes.get_last_error(), 'CreateProcessW failed')
        return info

    def screenshot(self, path):
        """saves what the started program's window shows, to see why it did not finish."""
        from PIL import Image
        gdi32 = ctypes.WinDLL('gdi32')
        windows = []
        callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)(
            lambda window, _: windows.append(window) or True)
        self.user32.EnumDesktopWindows.argtypes = [wintypes.HANDLE, type(callback), wintypes.LPARAM]
        self.user32.EnumDesktopWindows(self.desktop, callback, 0)
        for window in windows:
            rectangle = wintypes.RECT()
            self.user32.GetClientRect(window, ctypes.byref(rectangle))
            width, height = rectangle.right, rectangle.bottom
            if not self.user32.IsWindowVisible(window) or width < 64 or height < 64:
                continue
            screen = self.user32.GetDC(window)
            memory = gdi32.CreateCompatibleDC(screen)
            bitmap = gdi32.CreateCompatibleBitmap(screen, width, height)
            gdi32.SelectObject(memory, bitmap)
            self.user32.PrintWindow(window, memory, 3)
            header = struct.pack('<IiiHHIIiiII', 40, width, -height, 1, 32, 0, 0, 0, 0, 0, 0)
            pixels = ctypes.create_string_buffer(width * height * 4)
            gdi32.GetDIBits(memory, bitmap, 0, height, pixels, ctypes.create_string_buffer(header, 44), 0)
            Image.frombuffer('RGBA', (width, height), pixels, 'raw', 'BGRA', 0, 1).convert('RGB').save(path)
            gdi32.DeleteObject(bitmap)
            gdi32.DeleteDC(memory)
            self.user32.ReleaseDC(window, screen)
            return

    def stop(self, info):
        """ends only the process this started."""
        self.kernel32.TerminateProcess(info.hProcess, 1)
        self.kernel32.WaitForSingleObject(info.hProcess, 5000)
        self.kernel32.CloseHandle(info.hProcess)
        self.kernel32.CloseHandle(info.hThread)


def wait_for_file(path, timeout, what, ended=None):
    """the report file's bytes; ended is a file the emulated system writes when the program has exited."""
    started = time.time()
    while time.time() - started < timeout:
        time.sleep(2)
        if path.exists() and path.stat().st_size >= REPORT_WORDS * 2:
            time.sleep(1)
            return path.read_bytes()
        if ended and ended.exists():
            raise RuntimeError(f'{what}: the program ended without a report')
    raise RuntimeError(f'{what}: no report after {timeout} s')


def amiga_config(system, folder, settings):
    """A cycle-exact PAL machine at warp speed, never capturing the mouse. Paula runs its interrupts
    (the game times its music with them) but plays nothing."""
    drive = folder / 'drive'
    (drive / 's').mkdir(parents=True, exist_ok=True)
    script = b'Build:deceptus-amiga.exe\n'
    if system == 'a1200':
        # Kickstart 3.1's shell has FailAt and Echo built in (1.3's has not): the file tells a program that
        # ended without a report from one that still runs.
        script = b'FailAt 1000\n' + script + b'Echo >Build:ended.txt "ended"\n'
    (drive / 's/startup-sequence').write_bytes(script)
    # the machine first: a quickstart line resets every setting before it.
    if system == 'a500':
        # 1 MiB of slow RAM instead of 512 KiB: the 60 Hz content and the route do not fit a stock A500.
        # slow RAM sits on the chip bus, so the speed is the same.
        values = dict(quickstart='a500,1', cpu_model='68000', chipmem_size=1, bogomem_size=4)
    else:
        values = dict(quickstart='a1200,1', cpu_model='68020', cpu_multiplier=4, chipset='aga', chipmem_size=4,
                      bogomem_size=0, cpu_24bit_addressing='false')
    values.update(use_gui='no', kickstart_rom_file=str(KICKSTARTS[system]), ntsc='false', boot_rom_uae='automatic',
                  cpu_cycle_exact='true', cpu_memory_cycle_exact='true', blitter_cycle_exact='true',
                  sound_output='interrupts', joyport0='mouse', joyport1='kbd2', fastmem_size=0,
                  filesystem=f'rw,dh0:{drive}', filesystem2=f'rw,DH1:Build:{folder},-128')
    lines = [f'{key}={value}' for key, value in values.items()]
    lines += ['win32.start_not_captured=yes', 'win32.start_minimized=true', 'win32.minimize_inactive=false',
              'win32.iconified_pause=false', 'win32.iconified_nosound=true', 'win32.active_not_captured_pause=false',
              'win32.inactive_pause=false', 'input.config=0', 'warp=true']
    path = folder / 'speed-report.uae'
    path.write_text('\n'.join(lines) + '\n')
    return path


def run_amiga(system, program, settings):
    folder = program.parent
    report_file = folder / 'speed-report.bin'
    report_file.unlink(missing_ok=True)
    (folder / 'ended.txt').unlink(missing_ok=True)
    for kickstart in KICKSTARTS.values():
        if not kickstart.is_file():
            raise RuntimeError(f'{system}: Kickstart ROM {kickstart} missing')
    emulator = Path(settings['amiga_sdk']) / 'winuae-gdb.exe'
    desktop = HiddenDesktop()
    process = desktop.start([emulator, '-f', amiga_config(system, folder, settings)], folder)
    try:
        payload = wait_for_file(report_file, AMIGA_TIMEOUT, system, folder / 'ended.txt')
    except RuntimeError:
        desktop.screenshot(folder / 'failure.png')
        raise
    finally:
        desktop.stop(process)
    report = find_report(payload)
    if not report:
        raise RuntimeError(f'{system}: the report file has no report')
    report['emulator'] = 'WinUAE (cycle-exact, warp)'
    return report


def run_dos(program):
    from bootstrap_dos import ensure_dosbox
    folder = program.parent
    report_file = folder / 'SPEED.BIN'
    report_file.unlink(missing_ok=True)
    lines = ['[sdl]', 'autolock=false', 'showmenu=false',
             '[dosbox]', 'machine=svga_s3', 'memsize=4', 'quit warning=false',
             '[cpu]', 'core=normal', 'cputype=486', f'cycles=fixed {DOS_CYCLES}',
             '[video]', 'vmemdelay=-1', '[mixer]', 'nosound=true', '[sblaster]', 'sbtype=none',
             '[speaker]', 'pcspeaker=false',
             '[autoexec]', f'mount c "{folder}"', 'c:', 'DECEPTUS.EXE > RUN.TXT', 'exit']
    config_path = folder / 'speed-report.conf'
    config_path.write_text('\n'.join(lines) + '\n')
    dosbox = ensure_dosbox()
    desktop = HiddenDesktop()
    process = desktop.start([dosbox, '-silent', '-fastlaunch', '-nopromptfolder', '-conf', config_path], dosbox.parent)
    try:
        payload = wait_for_file(report_file, DOS_TIMEOUT, 'dos')
    except RuntimeError:
        desktop.screenshot(folder / 'failure.png')
        raise
    finally:
        desktop.stop(process)
    report = find_report(payload)
    if not report:
        raise RuntimeError('dos: the report file has no report')
    report['emulator'] = f'DOSBox-X, 486DX 33 MHz ({DOS_CYCLES} cycles), real time'
    return report


def measure(system, locked, settings):
    """Runs one built system and writes its report.json."""
    folder = folder_for(system, locked)
    program = {'gba': 'deceptus-tutorial.gba', 'snes': 'deceptus-tutorial.sfc', 'smd': 'deceptus-tutorial.bin',
               'a500': 'deceptus-amiga.exe', 'a1200': 'deceptus-amiga.exe', 'dos': 'package/DECEPTUS.EXE'}[system]
    program = folder / program
    started = time.time()
    if system in CORES:
        report = run_libretro(system, program)
    elif system in ('a500', 'a1200'):
        report = run_amiga(system, program, settings)
    else:
        report = run_dos(program)
    report.update(system=system, locked=locked, seconds=round(time.time() - started),
                  display_hz=DISPLAY_HZ[system], route_ticks=speed_route.write_route(PLATFORM[system],
                                                                                      folder / 'speed_route.c'))
    problems = []
    if report['failed_checkpoint']:
        problems.append(f"checkpoint {report['failed_checkpoint'] - 1} did not match")
    if report['final_room'] != FINAL_ROOM:
        problems.append(f"ended in room {report['final_room']}, not {FINAL_ROOM}")
    report['problems'] = problems
    (folder / 'report.json').write_text(json.dumps(report, indent=1) + '\n')
    return report


def percent(ticks, dropped):
    return 100.0 * ticks / (ticks + dropped) if ticks + dropped else 100.0


def summary(report):
    rooms = report['rooms'].values()
    ticks = sum(room['ticks'] for room in rooms)
    dropped = sum(room['dropped'] for room in rooms)
    pictures = sum(room['pictures'] for room in rooms)
    frames = sum(room['frames'] for room in rooms)
    measured = {int(room): values for room, values in report['rooms'].items() if values['pictures']}
    worst_room = min(measured, key=lambda room: percent(measured[room]['ticks'], measured[room]['dropped']))
    return dict(speed=percent(ticks, dropped), pictures_per_second=pictures * report['display_hz'] / frames if frames else 0,
                worst_room=worst_room, worst_speed=percent(measured[worst_room]['ticks'], measured[worst_room]['dropped']))


def print_table(reports):
    systems = [system for system in SYSTEMS if system in reports]
    rooms = sorted({int(room) for report in reports.values() for room in report['rooms']})
    print('\nGame speed per room (ticks run / ticks due), worst picture in display frames')
    print(f"{'room':<26}" + ''.join(f'{system:>14}' for system in systems))
    for room in rooms:
        cells = []
        for system in systems:
            values = reports[system]['rooms'].get(room) or reports[system]['rooms'].get(str(room))
            cells.append(f"{percent(values['ticks'], values['dropped']):6.1f}% ({values['worst']:>3})" if values and values['pictures']
                         else ' ' * 14)
        print(f"{str(room) + ' ' + ROOM_NAMES.get(room, ''):<26}" + ''.join(f'{cell:>14}' for cell in cells))
    print()
    print(f"{'whole route':<26}" + ''.join(f"{summary(reports[system])['speed']:13.1f}%" for system in systems))
    print(f"{'pictures per second':<26}" + ''.join(f"{summary(reports[system])['pictures_per_second']:14.1f}" for system in systems))
    print(f"{'worst room':<26}" + ''.join(f"{summary(reports[system])['worst_room']:>7} {summary(reports[system])['worst_speed']:5.1f}%"
                                          for system in systems))
    for system in systems:
        report = reports[system]
        state = 'route complete' if not report['problems'] else 'ROUTE LOST: ' + '; '.join(report['problems'])
        print(f"{system}: {state}, {report['checkpoints']} checkpoints, {report['seconds']} s, {report['emulator']}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--system', default='all', help='all, or a comma-separated list of ' + ', '.join(SYSTEMS))
    parser.add_argument('--locked', action='store_true', help='one tick per picture: every room must show 100%%')
    parser.add_argument('--skip-build', action='store_true', help='measure the builds of a previous run')
    parser.add_argument('--reuse-assets', action='store_true', help='keep the converted assets of a previous build')
    parser.add_argument('--measure-only', help=argparse.SUPPRESS)
    args = parser.parse_args()
    settings = config()
    if args.measure_only:
        measure(args.measure_only, args.locked, settings)
        return 0
    systems = SYSTEMS if args.system == 'all' else tuple(args.system.split(','))
    unknown = [system for system in systems if system not in SYSTEMS]
    if unknown:
        parser.error(f'unknown systems {unknown}')
    failed = {}
    if not args.skip_build:
        # one at a time: the builds share assets/generated (the Amiga's converter reads the GBA's).
        for system in sorted(systems, key=SYSTEMS.index):
            log = folder_for(system, args.locked) / 'build.log'
            log.parent.mkdir(parents=True, exist_ok=True)
            print(f'{system}: building', flush=True)
            try:
                build(system, args.locked, settings, log, args.reuse_assets)
            except RuntimeError as error:
                failed[system] = str(error)
    running = {}
    for system in systems:
        if system in failed:
            continue
        folder = folder_for(system, args.locked)
        (folder / 'report.json').unlink(missing_ok=True)
        log = open(folder / 'measure.log', 'w')
        command = [sys.executable, __file__, '--measure-only', system] + (['--locked'] if args.locked else [])
        running[system] = (subprocess.Popen(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT), log)
        print(f'{system}: measuring', flush=True)
    reports = {}
    for system, (process, log) in running.items():
        process.wait()
        log.close()
        report_path = folder_for(system, args.locked) / 'report.json'
        if process.returncode or not report_path.is_file():
            failed[system] = f"measurement failed, see {folder_for(system, args.locked) / 'measure.log'}"
            continue
        report = json.loads(report_path.read_text())
        report['rooms'] = {int(room): values for room, values in report['rooms'].items()}
        reports[system] = report
    if reports:
        print_table(reports)
    for system, reason in failed.items():
        print(f'{system}: {reason}')
    return 1 if failed or any(report['problems'] for report in reports.values()) else 0


if __name__ == '__main__':
    sys.exit(main())
