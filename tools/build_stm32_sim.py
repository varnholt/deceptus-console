"""Build the Windows simulation of the STM32 board port.

Compiles the portable STM32 runtime, renderer and preview assets together with
src/platform/stm32/stm32_sim_win32.c, using clang-cl and the Windows SDK.
Output: build/stm32_sim/stm32_sim.exe.

The executable runs the same 800x480 RGB565 frame buffer path as the board.
Run it without arguments for a window (arrows, Z/Space, P, R, Escape), or use
--frames N --out file.bmp to write one frame to a bitmap.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from build_stm32 import GENERATED, PORTABLE_SOURCES, STM32_GENERATED, ensure_assets  # noqa: E402

OUTPUT = ROOT / "build" / "stm32_sim"
SIM_SOURCE = "src/platform/stm32/stm32_sim_win32.c"


def find_clang_cl(argument: str | None) -> Path:
    if argument:
        candidate = Path(argument)
        if candidate.is_file():
            return candidate
        raise SystemExit(f"clang-cl not found at {candidate}")
    found = shutil.which("clang-cl")
    if found:
        return Path(found)
    for candidate in Path("C:/Program Files/LLVM/bin/clang-cl.exe"), Path("C:/build_utils/llvm/bin/clang-cl.exe"):
        if candidate.is_file():
            return candidate
    raise SystemExit("clang-cl not found; pass --clang-cl or add LLVM to PATH")


def find_windows_sdk(argument: str | None) -> tuple[Path, str]:
    roots = [Path(argument)] if argument else [Path("C:/Program Files (x86)/Windows Kits/10")]
    for root in roots:
        include_dir = root / "Include"
        if not include_dir.is_dir():
            continue
        for version in sorted(include_dir.iterdir(), reverse=True):
            if (root / "Lib" / version.name / "ucrt" / "x64" / "ucrt.lib").is_file():
                return root, version.name
    raise SystemExit("Windows SDK not found; pass --sdk or install the Windows 10/11 SDK")


def find_msvc() -> Path:
    roots = [Path("C:/Program Files/Microsoft Visual Studio"), Path("C:/Program Files (x86)/Microsoft Visual Studio")]
    for root in roots:
        for header in root.glob("*/**/VC/Tools/MSVC/*/include/vcruntime.h"):
            return header.parents[1]
    raise SystemExit("MSVC headers not found; install the Visual Studio C++ build tools")


def build(clang_cl: Path, sdk: Path, sdk_version: str) -> None:
    ensure_assets()
    msvc = find_msvc()
    include_dirs = [
        ROOT / "include",
        ROOT / "src" / "platform" / "stm32",
        STM32_GENERATED,
        sdk / "Include" / sdk_version / "ucrt",
        sdk / "Include" / sdk_version / "um",
        sdk / "Include" / sdk_version / "shared",
        msvc / "include",
    ]
    environment = dict(os.environ)
    environment["INCLUDE"] = ";".join(str(path) for path in include_dirs)
    environment["LIB"] = ";".join(
        str(path)
        for path in (
            sdk / "Lib" / sdk_version / "ucrt" / "x64",
            sdk / "Lib" / sdk_version / "um" / "x64",
            msvc / "lib" / "x64",
        )
    )

    object_dir = OUTPUT / "obj"
    object_dir.mkdir(parents=True, exist_ok=True)
    sources = [*PORTABLE_SOURCES, SIM_SOURCE]
    objects: list[str] = []

    def run(command: list[str]) -> None:
        print("> " + subprocess.list2cmdline(command), flush=True)
        if subprocess.call(command, cwd=ROOT, env=environment) != 0:
            raise SystemExit(f"command failed: {command[0]}")

    for relative in sources:
        obj = object_dir / (relative.replace("/", "_").replace(".c", ".obj"))
        run([str(clang_cl), "/nologo", "/TC", "/O2", "/W3", "/DDECEPTUS_STM32_SIMULATION", "/c", str(ROOT / relative), f"/Fo{obj}"])
        objects.append(str(obj))
    run([str(clang_cl), "/nologo", f"/Fe{OUTPUT / 'stm32_sim.exe'}", *objects, "gdi32.lib", "user32.lib"])
    print(f"simulation: {OUTPUT / 'stm32_sim.exe'}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clang-cl", help="clang-cl executable (default: find in PATH or LLVM)")
    parser.add_argument("--sdk", help="Windows SDK Include folder, for example C:/Program Files (x86)/Windows Kits/10")
    arguments = parser.parse_args()
    sdk_root, sdk_version = find_windows_sdk(arguments.sdk)
    build(find_clang_cl(arguments.clang_cl), sdk_root, sdk_version)


if __name__ == "__main__":
    main()
