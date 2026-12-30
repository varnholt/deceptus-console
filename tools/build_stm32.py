"""Build the STM32F769I-DISCO opening, and its simulator for Windows.

The STM32 port runs the MS-DOS port's room files and software renderer (src/platform/dos/video/)
with its own main loop and board layer (src/platform/stm32/). This script

- converts the rooms like tools/build_dos.py does, and packs the 26 room files into one room image,
  build/stm32/rooms.bin;
- builds build/stm32/firmware/firmware.elf (and .hex) with arm-none-eabi-gcc and ST's drivers from
  tools/bootstrap_stm32.py. The room image is linked into the board's QSPI flash, so the one file
  holds everything; STM32CubeProgrammer flashes it with the board's external flash loader;
- with --simulator (Windows, clang), builds build/stm32/simulator/simulator.exe, the same game in an
  800 x 480 window, and build/stm32/simulator-route/simulator.exe, the route check's replay for
  tools/verify_stm32.py.
"""

import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess

from assets import ROOT
from bootstrap_stm32 import ensure_compiler, ensure_drivers
import build_dos
import dos_assets

GENERATED = ROOT / 'build/stm32/assets'
# the game and the MS-DOS port's renderer; the STM32 port brings its own main loop and room provider.
GAME_SOURCES = tuple(name for name in build_dos.SOURCES if not name.startswith('src/platform/dos/')) + (
    'src/platform/dos/video/renderer.c', 'src/platform/dos/video/roomgfx.c', 'src/platform/dos/video/scenery.c',
    'src/platform/dos/video/ui.c',
    'src/platform/stm32/main.c', 'src/platform/stm32/rooms.c', 'src/platform/stm32/touch.c',
)
BOARD_SOURCE = 'src/platform/stm32/disco/board.c'
LINKER_SCRIPT = ROOT / 'src/platform/stm32/disco/flash.ld'
SIMULATOR_SOURCE = 'src/platform/stm32/sim/board.c'
ROUTE_SOURCE = 'src/platform/dos/route.c'
HAL_SOURCES = (
    'stm32f7xx_hal.c', 'stm32f7xx_hal_cortex.c', 'stm32f7xx_hal_dma.c', 'stm32f7xx_hal_dma2d.c', 'stm32f7xx_hal_dsi.c',
    'stm32f7xx_hal_gpio.c', 'stm32f7xx_hal_i2c.c', 'stm32f7xx_hal_i2c_ex.c', 'stm32f7xx_hal_ltdc.c',
    'stm32f7xx_hal_ltdc_ex.c', 'stm32f7xx_hal_pwr.c', 'stm32f7xx_hal_pwr_ex.c', 'stm32f7xx_hal_qspi.c',
    'stm32f7xx_hal_rcc.c', 'stm32f7xx_hal_rcc_ex.c', 'stm32f7xx_hal_sdram.c', 'stm32f7xx_ll_fmc.c',
)
BSP_SOURCES = (
    'Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery.c',
    'Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery_lcd.c',
    'Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery_qspi.c',
    'Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery_sdram.c',
    'Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery_ts.c',
    'Drivers/BSP/Components/adv7533/adv7533.c',
    'Drivers/BSP/Components/ft6x06/ft6x06.c',
    'Drivers/BSP/Components/nt35510/nt35510.c',
    'Drivers/BSP/Components/otm8009a/otm8009a.c',
    'Drivers/CMSIS/Device/ST/STM32F7xx/Source/Templates/system_stm32f7xx.c',
    'Drivers/CMSIS/Device/ST/STM32F7xx/Source/Templates/gcc/startup_stm32f769xx.s',
)
CPU_FLAGS = ['-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16', '-mfloat-abi=hard']
WARNINGS = ['-Wall', '-Wextra', '-Wno-unused-parameter']
IMAGE_ENTRY = struct.Struct('<4I')


def write_room_image(generated):
    """rooms.bin (src/platform/stm32/rooms.c): "RI01", the room count, per room the offset and size of
    its simulation and graphics files, then the files, each on a 4-byte boundary."""
    rooms = [(generated / 'rooms' / f'room{index:02d}.drm', generated / 'gfx' / f'room{index:02d}.gfx')
             for index in range(26)]
    header = bytearray(b'RI01' + struct.pack('<I', len(rooms)))
    body = bytearray()
    offset = len(header) + IMAGE_ENTRY.size * len(rooms)
    for simulation, graphics in rooms:
        entry = []
        for path in (simulation, graphics):
            data = path.read_bytes()
            entry += [offset + len(body), len(data)]
            body += data + bytes(-len(data) % 4)
        header += IMAGE_ENTRY.pack(*entry)
    image = generated.parent / 'rooms.bin'
    image.write_bytes(bytes(header) + bytes(body))
    return image


def prepare_assets(data, reuse_assets):
    if reuse_assets:
        build_dos.validate_assets(data, GENERATED)
    else:
        dos_assets.compile_opening(data, GENERATED)
    build_dos.write_limits(GENERATED)
    return write_room_image(GENERATED)


def compile_all(compiler, flags, sources, objects_dir, extension='.o'):
    objects_dir.mkdir(parents=True, exist_ok=True)
    objects = []
    for source in sources:
        source = Path(source)
        name = source.relative_to(ROOT) if source.is_relative_to(ROOT) else Path(source.name)
        target = objects_dir / (str(name).replace('\\', '_').replace('/', '_') + extension)
        subprocess.run([str(compiler), *flags, '-c', str(source), '-o', str(target)], check=True)
        objects.append(target)
    return objects


def build_firmware(image, output):
    """firmware.elf and firmware.hex: the program in the internal flash, the room image in the QSPI flash."""
    gcc = ensure_compiler()
    cube = ensure_drivers()
    output.mkdir(parents=True, exist_ok=True)
    configuration = output / 'include'
    configuration.mkdir(exist_ok=True)
    # ST's template configuration enables every HAL module; the build compiles only the ones it uses.
    shutil.copyfile(cube / 'Drivers/STM32F7xx_HAL_Driver/Inc/stm32f7xx_hal_conf_template.h',
                    configuration / 'stm32f7xx_hal_conf.h')
    rooms = output / 'rooms.s'
    rooms.write_text('\n'.join([
        '.section .rooms,"a"', '.balign 4', '.global room_image', 'room_image:',
        f'.incbin "{image.as_posix()}"', '.global room_image_end', 'room_image_end:']) + '\n')
    includes = [ROOT / 'include', GENERATED, ROOT / 'src/platform/stm32', ROOT / 'src/platform/dos', configuration,
                cube / 'Drivers/CMSIS/Core/Include', cube / 'Drivers/CMSIS/Device/ST/STM32F7xx/Include',
                cube / 'Drivers/STM32F7xx_HAL_Driver/Inc', cube / 'Drivers/BSP/STM32F769I-Discovery']
    common = [*CPU_FLAGS, '-O2', '-g', '-ffunction-sections', '-fdata-sections', '-DSTM32F769xx', '-DUSE_HAL_DRIVER',
              '-DDECEPTUS_TICK_HZ=60', *('-I' + str(path) for path in includes)]
    objects = compile_all(gcc, [*common, '-std=gnu99', *WARNINGS, '-Werror'],
                          [ROOT / name for name in (*GAME_SOURCES, BOARD_SOURCE)] + [GENERATED / 'dos_content.c'],
                          output / 'obj')
    vendor = [cube / 'Drivers/STM32F7xx_HAL_Driver/Src' / name for name in HAL_SOURCES] + [cube / name for name in BSP_SOURCES]
    objects += compile_all(gcc, [*common, '-w'], vendor + [rooms], output / 'obj')
    elf = output / 'firmware.elf'
    subprocess.run([str(gcc), *CPU_FLAGS, '-T', str(LINKER_SCRIPT), '-Wl,--gc-sections', '-Wl,--no-warn-rwx-segments',
                    f'-Wl,-Map={output / "firmware.map"}', '--specs=nano.specs', '--specs=nosys.specs', '-o', str(elf),
                    *map(str, objects), '-lm'], check=True)
    tools = gcc.parent
    suffix = gcc.suffix
    subprocess.run([str(tools / f'arm-none-eabi-objcopy{suffix}'), '-O', 'ihex', str(elf), str(output / 'firmware.hex')],
                   check=True)
    sizes = subprocess.run([str(tools / f'arm-none-eabi-size{suffix}'), '-A', str(elf)], check=True, capture_output=True,
                           text=True).stdout
    print(sizes)
    return elf, sizes


def build_simulator(image, output, route):
    """simulator.exe with rooms.bin next to it."""
    clang = shutil.which('clang')
    if os.name != 'nt' or not clang:
        raise SystemExit('the simulator builds on Windows with clang (LLVM)')
    output.mkdir(parents=True, exist_ok=True)
    flags = ['-O2', '-std=gnu99', *WARNINGS, '-Wno-unused-function', '-D_CRT_SECURE_NO_WARNINGS', '-DDECEPTUS_TICK_HZ=60',
             *('-I' + str(path) for path in (ROOT / 'include', GENERATED, ROOT / 'src/platform/stm32',
                                              ROOT / 'src/platform/dos'))]
    sources = [ROOT / name for name in (*GAME_SOURCES, SIMULATOR_SOURCE)] + [GENERATED / 'dos_content.c']
    if route:
        # the replay runs one tick per picture (include/deceptus/pacing.h).
        flags += ['-DDOS_ROUTE', '-DDECEPTUS_PACING_LOCKED']
        sources.append(ROOT / ROUTE_SOURCE)
    objects = compile_all(clang, flags, sources, output / 'obj', '.obj')
    program = output / 'simulator.exe'
    subsystem = [] if route else ['-Wl,/subsystem:windows', '-Wl,/entry:mainCRTStartup']
    subprocess.run([clang, '-o', str(program), *map(str, objects), '-luser32', '-lgdi32', *subsystem], check=True)
    shutil.copy2(image, output / 'rooms.bin')
    return program


def build(data, output, reuse_assets=False, simulator=False, firmware=True):
    data, output = Path(data).resolve(), Path(output).resolve()
    image = prepare_assets(data, reuse_assets)
    report = dict(scope='26-room STM32F769I-DISCO opening', room_image_bytes=image.stat().st_size)
    if firmware:
        elf, sizes = build_firmware(image, output / 'firmware')
        report['firmware_sections'] = sizes
        print(f'STM32: {elf}, room image {image.stat().st_size} bytes')
    if simulator:
        for route, folder in ((False, 'simulator'), (True, 'simulator-route')):
            print(f'STM32 simulator: {build_simulator(image, output / folder, route)}')
    (output / 'build.json').write_text(json.dumps(report, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--data', type=Path, default=ROOT / 'assets/game/data')
    parser.add_argument('--output-dir', type=Path, default=ROOT / 'build/stm32')
    parser.add_argument('--reuse-assets', action='store_true', help='keep the converted rooms of the last build')
    parser.add_argument('--simulator', action='store_true', help='also build the Windows simulator')
    parser.add_argument('--no-firmware', action='store_true', help='skip the board firmware')
    args = parser.parse_args()
    build(args.data, args.output_dir, args.reuse_assets, args.simulator, not args.no_firmware)


if __name__ == '__main__':
    main()
