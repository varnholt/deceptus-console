"""Install the pinned project-local MS-DOS tools: the DJGPP cross compiler, CWSDPMI and DOSBox-X.

DJGPP builds 32-bit protected-mode DOS programs with gcc. CWSDPMI is the free DPMI host such a
program needs on plain DOS; it ships next to the game. DOSBox-X runs the game for the checks.
"""

import argparse
import hashlib
import json
import platform
import shutil
import tarfile
import urllib.request

from bootstrap import ROOT, extract

TOOLS = ROOT / '.tools'
DJGPP_VERSION = 'v3.4'
DJGPP = {
    'windows': ('djgpp-mingw-gcc1220-standalone.zip',
                '6f88b531d216f4d92668c960b5cde9a829b5611e06d2c3e431041e33f01c1a52'),
    'linux': ('djgpp-linux64-gcc1220.tar.bz2',
              '8464f17017d6ab1b2bb2df4ed82357b5bf692e6e2b7fee37e315638f3d505f00'),
}
DJGPP_URL = f'https://github.com/andrewwutw/build-djgpp/releases/download/{DJGPP_VERSION}/'
CWSDPMI = ('csdpmi7b.zip', 'deacda0488e1cdd7c4a9f32fab45662b34c0ed6b2d7d4d13bc07041b62004a8c',
           'http://www.delorie.com/pub/djgpp/current/v2misc/csdpmi7b.zip')
DOSBOX_VERSION = '2026.12.01'
DOSBOX = (f'dosbox-x-vsbuild-win64-{DOSBOX_VERSION}-portable.zip',
          '631ec7d088e60695bedf567b02d586fc0d8217b6b144588a3992064200141ab6',
          f'https://github.com/joncampbell123/dosbox-x/releases/download/dosbox-x-v{DOSBOX_VERSION}/'
          f'dosbox-x-vsbuild-win64-{DOSBOX_VERSION}-portable.zip')


def download(name, url, checksum):
    """The archive in .tools, fetched once and checked against its pinned checksum."""
    archive = TOOLS / name
    TOOLS.mkdir(parents=True, exist_ok=True)
    if not archive.is_file():
        print(f'Downloading {name}...', flush=True)
        partial = archive.with_suffix(archive.suffix + '.part')
        urllib.request.urlretrieve(url, partial)
        partial.replace(archive)
    if checksum:
        with archive.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()
        if digest != checksum:
            raise RuntimeError(f'checksum mismatch: {archive}')
    return archive


def record(key, **values):
    manifest = TOOLS / 'downloads.json'
    records = json.loads(manifest.read_text()) if manifest.exists() else {}
    records[key] = values
    manifest.write_text(json.dumps(records, indent=2) + '\n')


def host():
    system = platform.system()
    if system == 'Windows' and platform.machine().lower() in ('amd64', 'x86_64'):
        return 'windows'
    if system == 'Linux' and platform.machine().lower() in ('amd64', 'x86_64'):
        return 'linux'
    raise SystemExit('automatic DOS setup supports Windows x64 and Linux x64')


def ensure_compiler():
    """The folder holding i586-pc-msdosdjgpp-gcc."""
    folder = TOOLS / 'djgpp'
    exe = '.exe' if host() == 'windows' else ''
    compiler = folder / 'bin' / f'i586-pc-msdosdjgpp-gcc{exe}'
    if compiler.is_file():
        return compiler.parent
    name, checksum = DJGPP[host()]
    archive = download(name, DJGPP_URL + name, checksum)
    staging = TOOLS / 'djgpp-staging'
    shutil.rmtree(staging, ignore_errors=True)
    if name.endswith('.zip'):
        extract(archive, staging)
    else:
        with tarfile.open(archive) as packed:
            packed.extractall(staging, filter='data')
    # the archives hold one top folder, djgpp/.
    top = next(path for path in staging.iterdir() if path.is_dir())
    shutil.rmtree(folder, ignore_errors=True)
    top.replace(folder)
    shutil.rmtree(staging, ignore_errors=True)
    if not compiler.is_file():
        raise RuntimeError('DJGPP archive is missing the compiler')
    record('djgpp', version=DJGPP_VERSION, archive=name)
    return compiler.parent


def ensure_cwsdpmi():
    """CWSDPMI.EXE, the DPMI host shipped with the game."""
    folder = TOOLS / 'cwsdpmi'
    host_program = folder / 'bin' / 'CWSDPMI.EXE'
    if host_program.is_file():
        return host_program
    name, checksum, url = CWSDPMI
    extract(download(name, url, checksum), folder)
    if not host_program.is_file():
        raise RuntimeError('CWSDPMI archive is missing bin/CWSDPMI.EXE')
    record('cwsdpmi', archive=name, sha256=checksum)
    return host_program


def ensure_dosbox():
    """dosbox-x.exe, for the emulator checks (Windows only)."""
    folder = TOOLS / 'dosbox-x'
    program = next(folder.rglob('dosbox-x.exe'), None) if folder.is_dir() else None
    if program:
        return program
    if host() != 'windows':
        raise SystemExit('the DOSBox-X checks run on Windows x64')
    name, checksum, url = DOSBOX
    extract(download(name, url, checksum), folder)
    program = next(folder.rglob('dosbox-x.exe'), None)
    if not program:
        raise RuntimeError('DOSBox-X archive is missing dosbox-x.exe')
    record('dosbox-x', version=DOSBOX_VERSION, archive=name, sha256=checksum)
    return program


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--emulator', action='store_true', help='also install DOSBox-X')
    args = parser.parse_args()
    print(ensure_compiler())
    print(ensure_cwsdpmi())
    if args.emulator:
        print(ensure_dosbox())


if __name__ == '__main__':
    main()
