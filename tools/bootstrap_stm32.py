"""Install the pinned project-local STM32 tools: the Arm GNU compiler and ST's drivers for the board.

The compiler is the xPack build of arm-none-eabi-gcc. The drivers are the parts of STM32CubeF7 1.18.0
the STM32F769I-DISCO build needs: the HAL, the CMSIS device and core headers, the board support
package with its display, touch and flash components, and the BSP's fonts. They are fetched from
ST's GitHub repositories at the commits STM32CubeF7 1.18.0 pins, so nothing of ST's is kept in this
repository. Everything goes to .tools/; nothing is installed system-wide.
"""

import argparse
from pathlib import Path
import platform
import shutil
import tarfile
import urllib.request

from bootstrap import ROOT, extract
from bootstrap_dos import download, record

TOOLS = ROOT / '.tools'
GCC_VERSION = '15.2.1-1.1'
GCC = {
    'windows': (f'xpack-arm-none-eabi-gcc-{GCC_VERSION}-win32-x64.zip',
                'bae6a3d1667697ce750c3b13d6d26d80973ecedc2cc87bf04869e83447fd93ea'),
    'linux': (f'xpack-arm-none-eabi-gcc-{GCC_VERSION}-linux-x64.tar.gz',
              'da6a49ad4003944b823c6c93702a8787c922ab34bd7e918ec0eaf6933a9b1ff6'),
}
GCC_URL = f'https://github.com/xpack-dev-tools/arm-none-eabi-gcc-xpack/releases/download/v{GCC_VERSION}/'

CUBE_VERSION = '1.18.0'
CUBE_FOLDER = TOOLS / f'stm32cubef7-{CUBE_VERSION}'
CUBE_COMMIT = '74d649d03110a90e3d3db3d7cdfeae5eaa2ca380'
# (repository, commit, folder in the STM32CubeF7 tree): the submodules STM32CubeF7 1.18.0 pins.
CUBE_PARTS = (
    ('stm32f7xx_hal_driver', 'e87904585ac637409e7697a1992d3ff7a7c13586', 'Drivers/STM32F7xx_HAL_Driver'),
    ('cmsis_device_f7', '52e4aad017cd5daa760cb5803f96dfa77a0d6d85', 'Drivers/CMSIS/Device/ST/STM32F7xx'),
    ('32f769idiscovery-bsp', '5d85091bdc55f20ce9476de4a3cec0817146b733', 'Drivers/BSP/STM32F769I-Discovery'),
    ('stm32-bsp-common', '1e18c5afdf1f5971a35c8e2f88b6a21e5568ed92', 'Drivers/BSP/Components/Common'),
    ('stm32-adv7533', 'd772ea912c4f1250491adf7f4a4b1646f3c7c012', 'Drivers/BSP/Components/adv7533'),
    ('stm32-ft6x06', 'ecea1f270d6298121622413373737689eed2201e', 'Drivers/BSP/Components/ft6x06'),
    ('stm32-mx25l512', 'ed9292d3da964759f9ab61a8dace7e3b2ca833e0', 'Drivers/BSP/Components/mx25l512'),
    ('stm32-nt35510', '28c54d41d6cf2ace41a27f432b629919ba9eae92', 'Drivers/BSP/Components/nt35510'),
    ('stm32-otm8009a', 'd8caa51709b6beabc28ff40268c513c74bad11f1', 'Drivers/BSP/Components/otm8009a'),
)
# single files of the STM32CubeF7 repository itself.
CUBE_FILES = (
    'Drivers/CMSIS/Core/Include/cmsis_compiler.h', 'Drivers/CMSIS/Core/Include/cmsis_gcc.h',
    'Drivers/CMSIS/Core/Include/cmsis_version.h', 'Drivers/CMSIS/Core/Include/core_cm7.h',
    'Drivers/CMSIS/Core/Include/mpu_armv7.h', 'Utilities/Fonts/fonts.h', 'Utilities/Fonts/font8.c',
    'Utilities/Fonts/font12.c', 'Utilities/Fonts/font16.c', 'Utilities/Fonts/font20.c', 'Utilities/Fonts/font24.c',
)


def host():
    machine = platform.machine().lower()
    if platform.system() == 'Windows' and machine in ('amd64', 'x86_64'):
        return 'windows'
    if platform.system() == 'Linux' and machine in ('amd64', 'x86_64'):
        return 'linux'
    raise SystemExit('automatic STM32 setup supports Windows x64 and Linux x64')


def ensure_compiler():
    """The path of arm-none-eabi-gcc."""
    exe = '.exe' if host() == 'windows' else ''
    folder = TOOLS / f'xpack-arm-none-eabi-gcc-{GCC_VERSION}'
    compiler = folder / 'bin' / f'arm-none-eabi-gcc{exe}'
    if compiler.is_file():
        return compiler
    name, checksum = GCC[host()]
    archive = download(name, GCC_URL + name, checksum)
    if name.endswith('.zip'):
        extract(archive, TOOLS)
    else:
        with tarfile.open(archive) as packed:
            packed.extractall(TOOLS, filter='tar')
    if not compiler.is_file():
        raise RuntimeError(f'{name} is missing {compiler.relative_to(TOOLS)}')
    record('arm-none-eabi-gcc', version=GCC_VERSION, archive=name, sha256=checksum)
    return compiler


def fetch_part(repository, commit, folder):
    """One ST repository at its pinned commit, unpacked into its place in the STM32CubeF7 tree."""
    target = CUBE_FOLDER / folder
    if target.is_dir():
        return
    archive = download(f'{repository}-{commit[:12]}.tar.gz',
                       f'https://github.com/STMicroelectronics/{repository}/archive/{commit}.tar.gz', None)
    staging = TOOLS / 'stm32-staging'
    shutil.rmtree(staging, ignore_errors=True)
    with tarfile.open(archive) as packed:
        packed.extractall(staging, filter='data')
    top = next(path for path in staging.iterdir() if path.is_dir())
    target.parent.mkdir(parents=True, exist_ok=True)
    top.replace(target)
    shutil.rmtree(staging, ignore_errors=True)
    archive.unlink()


def ensure_drivers():
    """The STM32CubeF7 folder holding the parts the board build compiles."""
    for repository, commit, folder in CUBE_PARTS:
        fetch_part(repository, commit, folder)
    for name in CUBE_FILES:
        target = CUBE_FOLDER / name
        if not target.is_file():
            target.parent.mkdir(parents=True, exist_ok=True)
            print(f'Downloading {name}...', flush=True)
            urllib.request.urlretrieve(
                f'https://raw.githubusercontent.com/STMicroelectronics/STM32CubeF7/{CUBE_COMMIT}/{name}', target)
    record('stm32cubef7', version=CUBE_VERSION, commit=CUBE_COMMIT,
           parts={repository: commit for repository, commit, _ in CUBE_PARTS})
    return CUBE_FOLDER


def main():
    argparse.ArgumentParser(description=__doc__).parse_args()
    print(ensure_compiler())
    print(ensure_drivers())


if __name__ == '__main__':
    main()
