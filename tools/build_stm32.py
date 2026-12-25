"""Build the STM32F769I-DISCO firmware for the STM32 backend.

The board port in src/platform/stm32/boards/stm32f769i_disco carries a
CubeMX-style project (Core/Inc, Core/Src, startup file and linker script).
This script drives arm-none-eabi-gcc directly, like tools/build_gba.py does
for the GBA build, and uses the STM32CubeF7 HAL, BSP and CMSIS sources from
.tools/STM32CubeF7.  Output: build/stm32/deceptus-stm32.elf, .bin and .hex.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / ".tools"
BUILD = ROOT / "build" / "stm32"
BOARD = ROOT / "src" / "platform" / "stm32" / "boards" / "stm32f769i_disco"
CUBE_PROJECT = BOARD / "cube"
GENERATED = ROOT / "assets" / "generated"
STM32_GENERATED = GENERATED / "stm32"
DATA = ROOT / "assets" / "game" / "data"

PORTABLE_SOURCES = (
    "src/engine/animation.c",
    "src/engine/arith.c",
    "src/engine/compression.c",
    "src/engine/entities.c",
    "src/engine/events.c",
    "src/engine/logic.c",
    "src/engine/mechanisms.c",
    "src/engine/mechanisms/checkpointclock.c",
    "src/engine/mechanisms/crusher.c",
    "src/engine/mechanisms/floorspikes.c",
    "src/engine/mechanisms/grabrope.c",
    "src/engine/mechanisms/grabropemotion.c",
    "src/engine/mechanisms/moveablebox.c",
    "src/engine/mechanisms/spikeball.c",
    "src/engine/pacing.c",
    "src/engine/renderblend.c",
    "src/engine/player/playerrope.c",
    "src/engine/player/playerwater.c",
    "src/engine/world.c",
    "src/game/adventure.c",
    "src/game/appearance.c",
    "src/game/campaign.c",
    "src/game/deceptus.c",
    "src/game/enemies.c",
    "src/game/items/itemheadtorch.c",
    "src/game/mechanismparts.c",
    "src/game/player/playeranimation.c",
    "src/game/roomcontent.c",
    "src/game/ropelink.c",
    "src/game/soundcue.c",
    "src/game/music.c",
    "src/game/thunderstorm.c",
    "src/game/weapons/playersword.c",
    "src/platform/stm32/stm32_opening.c",
    "assets/generated/stm32/opening_assets.c",
    "assets/generated/stm32/opening_content.c",
    "assets/generated/stm32/gba_stubs.c",
)

BOARD_SOURCES = (
    "src/platform/stm32/boards/stm32f769i_disco/stm32f769i_disco_board.c",
    "src/platform/stm32/boards/stm32f769i_disco/cube/Core/Src/main.c",
    "src/platform/stm32/boards/stm32f769i_disco/cube/Core/Src/stm32f7xx_it.c",
    "src/platform/stm32/boards/stm32f769i_disco/cube/Core/Src/system_stm32f7xx.c",
)

HAL_SOURCES = (
    "stm32f7xx_hal.c",
    "stm32f7xx_hal_cortex.c",
    "stm32f7xx_hal_dma.c",
    "stm32f7xx_hal_dma_ex.c",
    "stm32f7xx_hal_dma2d.c",
    "stm32f7xx_hal_dsi.c",
    "stm32f7xx_hal_flash.c",
    "stm32f7xx_hal_flash_ex.c",
    "stm32f7xx_hal_gpio.c",
    "stm32f7xx_hal_i2c.c",
    "stm32f7xx_hal_i2c_ex.c",
    "stm32f7xx_hal_ltdc.c",
    "stm32f7xx_hal_ltdc_ex.c",
    "stm32f7xx_hal_pwr.c",
    "stm32f7xx_hal_qspi.c",
    "stm32f7xx_hal_pwr_ex.c",
    "stm32f7xx_hal_rcc.c",
    "stm32f7xx_hal_rcc_ex.c",
    "stm32f7xx_hal_sdram.c",
    "stm32f7xx_hal_sram.c",
    "stm32f7xx_ll_fmc.c",
)

BSP_SOURCES = (
    "Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery.c",
    "Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery_lcd.c",
    "Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery_qspi.c",
    "Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery_sdram.c",
    "Drivers/BSP/STM32F769I-Discovery/stm32f769i_discovery_ts.c",
    "Drivers/BSP/Components/ft6x06/ft6x06.c",
    "Drivers/BSP/Components/nt35510/nt35510.c",
    "Drivers/BSP/Components/otm8009a/otm8009a.c",
)

STARTUP = "src/platform/stm32/boards/stm32f769i_disco/cube/startup_stm32f769xx.s"
LINKER_SCRIPT = "src/platform/stm32/boards/stm32f769i_disco/cube/STM32F769NIHX_FLASH.ld"

CPU_FLAGS = ["-mcpu=cortex-m7", "-mthumb", "-mfpu=fpv5-d16", "-mfloat-abi=hard"]
CUBE_DEFINES = ["-DSTM32F769xx", "-DUSE_HAL_DRIVER", "-DUSE_STM32F769I_DISCO", "-DDATA_IN_ExtSDRAM"]


def run(command, cwd=ROOT):
    command = [str(part) for part in command]
    print("> " + subprocess.list2cmdline(command), flush=True)
    return subprocess.call(command, cwd=cwd)


def find_gcc(argument: str | None) -> Path:
    if argument:
        candidate = Path(argument)
        if candidate.is_dir():
            candidate = candidate / "arm-none-eabi-gcc.exe"
        if candidate.is_file():
            return candidate
        raise SystemExit(f"arm-none-eabi-gcc not found at {candidate}")
    for candidate in sorted(TOOLS.glob("*arm-none-eabi-gcc*/bin/arm-none-eabi-gcc*")):
        if candidate.is_file():
            return candidate
    found = shutil.which("arm-none-eabi-gcc")
    if found:
        return Path(found)
    raise SystemExit("arm-none-eabi-gcc not found; pass --gcc or install it in .tools/")


def ensure_assets() -> None:
    if not (GENERATED / "room.c").is_file() or not (GENERATED / "room-preview.png").is_file():
        if run([sys.executable, ROOT / "tools" / "assets.py", "--import-data", DATA]) != 0:
            raise SystemExit("asset conversion failed")
    opening_assets = STM32_GENERATED / "opening_assets.c"
    opening_script = ROOT / "tools" / "stm32_opening_assets.py"
    gba_room = GENERATED / "gba" / "room.c"
    if (
        not opening_assets.is_file()
        or opening_assets.stat().st_mtime < opening_script.stat().st_mtime
        or (gba_room.is_file() and opening_assets.stat().st_mtime < gba_room.stat().st_mtime)
    ):
        if run([sys.executable, str(opening_script)]) != 0:
            raise SystemExit("STM32 opening asset conversion failed")


def compile_source(gcc: Path, source: Path, target: Path, flags: list[str], includes: list[Path]) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    command = [gcc, *CPU_FLAGS, *flags, *[f"-I{include}" for include in includes], "-c", source, "-o", target]
    if run(command) != 0:
        raise SystemExit(f"compile failed: {source}")


def build(gcc: Path, cube: Path, output: Path) -> None:
    if not cube.is_dir():
        raise SystemExit(f"STM32CubeF7 not found at {cube}; pass --cube or fetch it into .tools/STM32CubeF7")
    ensure_assets()

    object_dir = output / "obj"
    if object_dir.exists():
        shutil.rmtree(object_dir)
    object_dir.mkdir(parents=True)

    portable_includes = [ROOT / "include", ROOT / "src" / "platform" / "stm32", STM32_GENERATED]
    portable_flags = ["-std=gnu90", "-O2", "-g3", "-Wall", "-Wextra", "-pedantic", "-Werror",
                      "-ffunction-sections", "-fdata-sections", "-fno-common"]

    cube_includes = [
        CUBE_PROJECT / "Core" / "Inc",
        ROOT / "include",
        ROOT / "src" / "platform" / "stm32",
        STM32_GENERATED,
        cube / "Drivers" / "CMSIS" / "Include",
        cube / "Drivers" / "CMSIS" / "Core" / "Include",
        cube / "Drivers" / "CMSIS" / "Device" / "ST" / "STM32F7xx" / "Include",
        cube / "Drivers" / "STM32F7xx_HAL_Driver" / "Inc",
        cube / "Drivers" / "BSP" / "STM32F769I-Discovery",
    ]
    cube_flags = ["-O2", "-g3", "-Wall", *CUBE_DEFINES,
                  "-ffunction-sections", "-fdata-sections", "-fno-common"]

    objects: list[Path] = []
    for relative in PORTABLE_SOURCES:
        source = ROOT / relative
        target = object_dir / relative.replace("/", "_").replace(".c", ".o")
        compile_source(gcc, source, target, portable_flags, portable_includes)
        objects.append(target)
    for relative in BOARD_SOURCES:
        source = ROOT / relative
        if relative.endswith("_board.c"):
            target = object_dir / "stm32f769i_disco_board.o"
            compile_source(gcc, source, target, cube_flags, cube_includes)
        else:
            target = object_dir / source.name.replace(".c", ".o")
            compile_source(gcc, source, target, cube_flags, cube_includes)
        objects.append(target)
    for name in HAL_SOURCES:
        source = cube / "Drivers" / "STM32F7xx_HAL_Driver" / "Src" / name
        target = object_dir / f"hal_{name.replace('.c', '.o')}"
        compile_source(gcc, source, target, cube_flags, cube_includes)
        objects.append(target)
    for relative in BSP_SOURCES:
        source = cube / relative
        target = object_dir / f"bsp_{source.stem}.o"
        compile_source(gcc, source, target, cube_flags, cube_includes)
        objects.append(target)

    startup_object = object_dir / "startup_stm32f769xx.o"
    if run([gcc, *CPU_FLAGS, *CUBE_DEFINES, "-c", ROOT / STARTUP, "-o", startup_object]) != 0:
        raise SystemExit("startup assembly failed")
    objects.append(startup_object)

    elf = output / "deceptus-stm32.elf"
    map_file = output / "deceptus-stm32.map"
    link_command = [
        gcc, *CPU_FLAGS, "-T", ROOT / LINKER_SCRIPT, "-Wl,--gc-sections", "-Wl,--no-warn-rwx-segments",
        f"-Wl,-Map={map_file}", "-specs=nano.specs", "-specs=nosys.specs", "-o", elf, *objects, "-lc", "-lm",
    ]
    if run(link_command) != 0:
        raise SystemExit("link failed")

    suffix = ".exe" if gcc.suffix.lower() == ".exe" else ""
    objcopy = gcc.parent / f"arm-none-eabi-objcopy{suffix}"
    size = gcc.parent / f"arm-none-eabi-size{suffix}"
    if run([objcopy, "-O", "binary", elf, output / "deceptus-stm32.bin"]) != 0:
        raise SystemExit("binary conversion failed")
    if run([objcopy, "-O", "ihex", elf, output / "deceptus-stm32.hex"]) != 0:
        raise SystemExit("hex conversion failed")
    run([size, elf])
    print(f"firmware: {output / 'deceptus-stm32.bin'}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gcc", help="arm-none-eabi-gcc executable or its bin directory")
    parser.add_argument("--cube", type=Path, default=TOOLS / "STM32CubeF7",
                        help="STM32CubeF7 checkout with HAL, BSP and CMSIS (default: .tools/STM32CubeF7)")
    parser.add_argument("--output-dir", type=Path, default=BUILD,
                        help="object and firmware folder (default: build/stm32)")
    arguments = parser.parse_args()
    build(find_gcc(arguments.gcc), arguments.cube.resolve(), arguments.output_dir.resolve())


if __name__ == "__main__":
    main()
