# Building and testing

## Prerequisites

This checkout includes game content in `assets/game/data/`; no neighboring
engine checkout is required. Install
the pinned packages in `requirements.txt`: Pillow, NumPy and luaparser. NumPy
2.3.4 requires Python 3.11 or newer; Python 3.13 is the verified interpreter.
The source engine itself does not need to compile for asset conversion.

GBA requires LLVM's ARM-capable Clang, LLD and llvm-objcopy. Native tests require
CMake and a desktop C compiler. SNES additionally requires PVSnesLib, installed
by the project bootstrap or selected with `--sdk`.

```powershell
python -m pip install -r requirements.txt
python tools/bootstrap.py --target gba --emulator
python tools/build_gba.py --scene tutorial
```

For the verified Windows tool locations:

```powershell
python tools/build_gba.py --scene tutorial --clang C:/build_utils/llvm/bin/clang.exe --linker C:/build_utils/llvm/bin/ld.lld.exe --objcopy C:/build_utils/llvm/bin/llvm-objcopy.exe
```

The Mega Drive build requires SGDK, installed by the project bootstrap or
selected with `--sdk`, and Clang on the build machine: the build runs the song
player there and stores the opening's music as the outputs it plays
(`tools/song_streams.py`, see [MEGA_DRIVE.md](MEGA_DRIVE.md)). Clang is taken
from the path; pass `--clang` to select another one, as for the GBA:

```powershell
python tools/build_smd.py --scene tutorial --clang C:/build_utils/llvm/bin/clang.exe
```

`tools/build_consoles.py`, `tools/speed_report.py` and `deceptus.py` pass their
Clang (`--clang`, or `llvm_bin` in `deceptus.local.json`) on to the Mega Drive build.

Pass `--data D:/other/deceptus_engine/data` to select another source checkout.
The tutorial build generates twenty-six rooms, UI resources, water clips and
native definitions before compiling the freestanding C engine and GBA backend.
It produces `build/gba/deceptus-tutorial.gba`, the latest-build alias
`deceptus.gba`, ELF symbols, a linker map and `build.json` with ROM size/hash.
A later scene build replaces the alias and generated resources; numbered
playtest copies remain unchanged.

## Command line

`deceptus.py` in the repository root wraps the tools below with the opening as default
on every platform:

```powershell
python deceptus.py doctor                 # check packages, LLVM, SDKs and emulator cores
python deceptus.py play gba               # gba, snes, smd, amiga or dos; --build rebuilds first
python deceptus.py build gba smd          # or --all; Amiga and DOS build after the others
python deceptus.py verify gba             # gba, snes, smd or dos
```

`doctor` names each missing piece and the bootstrap command that installs it, and exits
non-zero until everything is present. `play` calls the `run_<target>.py` launcher
(`--scene` selects another scene, `--prepare` builds without opening a window); the
Amiga has only the opening. `build` runs
`tools/build_consoles.py` for GBA, SNES and Mega Drive, then `tools/build_amiga.py`
and `tools/amiga_package.py` for the Amiga, then `tools/build_dos.py` for MS-DOS.
`verify` builds a cartridge with `DECEPTUS_PACING_LOCKED=1` into `build/<target>-verify/`,
leaving the normal build alone, and runs that target's route verifier
(`verify_opening.py`, `emulator.py`, `verify_smd_opening.py` or `verify_dos.py`). There is no Amiga
route verifier in the repository yet.

Tool locations that differ per machine go in an optional `deceptus.local.json` next to
`deceptus.py`; git ignores it. Every key is optional:

```json
{
  "llvm_bin": "C:/build_utils/llvm/bin",
  "pvsneslib": "D:/sdk/pvsneslib",
  "sgdk": "D:/sdk/sgdk",
  "amiga_sdk": "D:/sdk/amiga-debug/extension/bin/win32",
  "data": "D:/other/deceptus_engine/data"
}
```

Without it, LLVM comes from `PATH`, the SDKs from `.tools/` (PVSnesLib also from
`PVSNESLIB_HOME`) and game data from `assets/game/data/`.

Content that the converters cannot translate fails with the Tiled file, room, layer and
object, followed by what to change, for example:

```text
level-catacombs/catacombs.tmx: object 113 "lever_spike_06" (layer levers, room ct-the_loop): target 'ct-spike-block-01' is outside the supported crop
  fix: correct the target_id/target_ids property, or move the target into the room
```

## Play

The root launchers handle missing emulator cores and cartridges:

```powershell
python run_gba.py
python run_snes.py
python run_smd.py
python run_gba.py --build
python run_snes.py --prepare
```

The Mega Drive launcher defaults to the opening cartridge,
`build/smd/deceptus-tutorial.bin`. Use `python run_smd.py --scene prototype`
for the separate one-room [proof of concept](MEGA_DRIVE.md).
The selected scene is forwarded when `--build` is used; `--rom PATH` plays an
existing cartridge with the selected scene's controller setup.

They cache cores in `.tools/` and do not download SDKs merely to play an existing
ROM. Missing Python dependencies use `.venv`, without changing global packages.
`--rom PATH` selects an existing cartridge, `--core PATH` selects an installed
native libretro core, and `--data PATH` selects original content for a build.
GBA defaults to the tutorial; `--scene tonight` selects the older preview.
Automatic core downloads currently require Windows x64 Python. On other hosts,
provide a matching native core and a Python installation with Tk support.

```powershell
python tools/play.py --backend gba --rom build/gba/deceptus-tutorial.gba
```

The project player uses its downloaded mGBA libretro core. `--core PATH` selects
another native core. Standalone mGBA can open the same ROM. Use an integer window
scale and disable smoothing to preserve the artwork's pixel grid. No external
BIOS is distributed. The project player plays the cartridge's sound when PyAudio
is installed (`python -m pip install pyaudio`); without it, it runs silent.

## Formatting

C sources and headers follow `.clang-format`, the style `deceptus_engine` uses (Allman braces,
three-space indent, 140 columns); `CMakeLists.txt` follows `.cmake-format.yaml`. Format before a
commit; the original game sources under `assets/game` and generated files are left alone.

```powershell
git ls-files '*.c' '*.h' | Select-String -NotMatch '^assets/' | ForEach-Object { clang-format -i $_ }
python -m pip install cmakelang
python -m cmakelang.format -c .cmake-format.yaml -i CMakeLists.txt
```

## Native and conversion checks

```powershell
cmake -S . -B build/host
cmake --build build/host --config Debug
ctest --test-dir build/host -C Debug --output-on-failure
python -m unittest discover -s tests -p test_*.py
```

CMake's `-DDECEPTUS_DATA_DIR=PATH` changes the source data folder. The native
preview uses the small SNES-oriented scene; it does not display the full GBA
adventure. Tests cover engine collision, mechanisms, source callbacks, enemy
schedules, adventure interactions, animation, target graphics and pixel fonts.
Some generated-resource checks skip when their inputs have not been built.
Build the tutorial before claiming its conversion checks have run.

Where available, `LUA_REFERENCE_SOURCE_DIR` supplies the original Lua sources
for differential tests; a system Lua 5.4 installation is also supported. Without
either, expected-state checks run but do not
establish equivalence against actual Lua execution.

## Real GBA scene checks

After building `--scene tutorial`:

```powershell
python tools/verify_tutorial.py --clang C:/build_utils/llvm/bin/clang.exe --linker C:/build_utils/llvm/bin/ld.lld.exe --objcopy C:/build_utils/llvm/bin/llvm-objcopy.exe
```

This builds controlled-start integration fixtures from the same game and assets.
It checks dialogue, menu navigation, rotation cadence, underwater visibility and
the Crossroads/Fool's Ledge return connection. It restores production build
outputs afterward. Reports and screenshots go to `artifacts/tutorial-check/`.
It deliberately does not claim to play the entire tutorial with normal input.

The separate normal-input route starts at New Game and checks progression
against both native C and the production ROM:

```powershell
$env:DECEPTUS_PACING_LOCKED = "1"; python tools/build_gba.py --scene tutorial
python tools/gba_emulator.py --scene tutorial
Remove-Item Env:DECEPTUS_PACING_LOCKED; python tools/build_gba.py --scene tutorial
```

`python deceptus.py verify gba` does the same into `build/gba-verify/` and leaves the
normal cartridge untouched; `verify snes` and `verify smd` cover the commands below.

The route is recorded in simulation ticks, so the checked cartridge runs one tick
per presentation; normal builds catch up after a late frame (see
[simulation timing](ARCHITECTURE.md#simulation-timing)).

This does not inject player positions, inventory, flags or emulator memory.
Its recorded checkpoints and scope live in `tests/fixtures/opening-route.json`;
reports and screenshots go to `artifacts/opening-check/`. Room loading may consume
display frames without a simulation tick, so the verifier holds ordinary inputs
until the matching native simulation tick is reached.

The older preview has its own complete curated input route:

```powershell
python tools/build_gba.py --scene tonight
python tools/gba_emulator.py --scene tonight
python tools/package_preview.py --build
```

Standalone `lever`, `platforms` and `water` scenes have dedicated emulator checks.
Use `python tools/gba_emulator.py --scene water` after building that scene.
Generated resources are scene-specific, so rebuild before switching tests.

## SNES regression check

```powershell
python tools/bootstrap.py --target snes --emulator
python tools/build_snes.py --scene prototype
python tools/emulator.py
```

This verifies the retained prototype's movement, jump, pause, checkpoint and
portal route in Snes9x. It does not run the GBA tutorial. GBA, SNES and desktop
share C engine code, so shared simulation changes need both console checks.

The opening adventure has a separate banked SNES build:

```powershell
python tools/build_snes.py --scene tutorial --rooms 26 --rom-mib 8
```

It uses the shared adventure rules and converts the original artwork directly
to Mode 1 backgrounds and 4bpp sprites at native size. The generated cartridge
is `build/snes/deceptus-tutorial.sfc`. `--rooms 2 --rom-mib 4` builds the smaller
initial-room integration case; entering a room without converted graphics fails
explicitly. `--reuse-assets` requires matching source and converter identities.
`--assets-dir PATH` selects an isolated tutorial conversion directory. See
[SNES.md](SNES.md) for the video layout and current verification limits.

The normal-input route check replays the opening tick for tick, so it checks a
cartridge built with one simulation tick per presentation:

```powershell
$env:DECEPTUS_PACING_LOCKED = "1"; python tools/build_snes.py --output-dir build/snes-verify
python tools/emulator.py --rom build/snes-verify/deceptus-tutorial.sfc
Remove-Item Env:DECEPTUS_PACING_LOCKED
```

## Parallel console builds

```powershell
python tools/build_consoles.py
```

This prepares the original opening imports and common metadata once. Mega Drive
simulation metadata and target graphics are prepared in separate directories
before the workers start. The GBA, SNES and Mega Drive tutorial builders then
run concurrently; GBA validates prepared imports and Mega Drive reuses its
prepared graphics. Each converter reads the authoritative original data.
Logs are separate in `build/consoles/gba.log`, `build/consoles/snes.log` and
`build/consoles/smd.log`; `build/consoles/build.json` records each result
and successful cartridge hashes. A failed target makes the command fail even if
the other targets succeed. Pass `--targets gba`, `--targets snes` or
`--targets smd` to select one, and `--data`, `--sdk` (SNES), `--smd-sdk`,
`--clang`, `--linker`, `--objcopy` to select local inputs and tools.
Do not launch another build of these targets into the same checkout
while this command runs.

CMake exposes `console_roms` for the same parallel command and `snes_rom` for
the SNES builder. Build success does not replace the emulator checks
above. The cartridges share simulation code and use separate video/input
backends. The parallel command selects the opening tutorial. SNES and Mega Drive
opening performance remains experimental and below display rate; the smaller
standalone regressions remain available through `build_snes.py --scene prototype`
and `build_smd.py --scene prototype`.

## Amiga builds

```powershell
python tools/bootstrap_amiga.py
python deceptus.py build gba                       # the Amiga converter reads its generated pages
python tools/build_amiga.py --machine a500
python tools/build_amiga.py --machine a1200 --output-dir build/amiga-a1200
python tools/amiga_package.py --machine a500       # hard disk image and zip in build/amiga-package/
```

The A500 build also checks that every room and the program fit the memory of a stock
Kickstart 1.3 A500 and fails if not. `--reuse-assets` skips the room conversion when only
code changed. There is no Amiga route verifier in the repository; see
[AMIGA.md](AMIGA.md#build) for the build switches and what is checked locally.

## MS-DOS builds

```powershell
python tools/bootstrap_dos.py --emulator         # DJGPP, CWSDPMI and DOSBox-X
python tools/build_dos.py                         # package in build/dos/package/
python deceptus.py verify dos                     # route replay in a hidden DOSBox-X
```

See [DOS.md](DOS.md) for the package, the route check and the measured speed.

## Game speed on every system

```powershell
python tools/speed_report.py --system all          # or e.g. --system smd,a500
```

One command measures the real game speed per room on the GBA, SNES (SA-1), Mega Drive, A500,
A1200 and MS-DOS. It builds each system with `SPEED_REPORT` (into `build/speed-report/<system>`),
runs the emulators at the same time, hidden and muted, and prints one table: per room the game
speed (ticks run / ticks due) and the slowest picture in display frames, then per system the
whole route, the pictures per second and the worst room. Each system's numbers are also in
`build/speed-report/<system>/report.json`.

- The game plays the opening route itself: every simulation tick takes the route's input for that
  tick. The pacing stays as shipped, so a slow picture runs catch-up ticks and drops what is over
  its limit, and the player still walks the same path. The route verifiers cannot do this: they
  feed input from outside, once per display frame, and need pacing-locked builds.
- The route's 56 checkpoints are compared in the game. A run that misses one is reported as
  route lost, not measured.
- The first two pictures after a room load are left out: the load and its full redraw, which the
  game does not make up for either (the SNES commits the redraw with its second picture).
- The libretro cores (mGBA, Snes9x, Genesis Plus GX) run as fast as they can; the whole route takes
  seconds. WinUAE runs cycle-exact at warp speed on a hidden desktop (2 to 4 minutes), with the
  Kickstart ROMs from `D:/games/emulation/amiga`. DOSBox-X runs a 486DX 33 MHz in real time
  (about 6 minutes).
- The Amiga builds run 60 game ticks a second here instead of 25 (A500) or 50 (A1200): the route
  replays exactly only at 60. Their renderers and frames per picture stay as shipped, and the catch-up
  limit is the same in real time, but the game does more ticks per second than the shipping build. The
  A500 gets 1 MiB of slow RAM for the larger content.
- `--locked` builds one tick per picture: every room must then show 100%. `--skip-build` measures
  the previous builds again; `--reuse-assets` keeps the converted assets of the previous build.
- Without `SPEED_REPORT` none of this is compiled in; normal builds are unchanged.

## Packaging

`tools/package_preview.py` verifies and packages the curated four-area preview.
The current numbered tutorial builds are local intermediate snapshots containing
the ROM, controls, build hash and source content notices. They are not a retail
release process. Do not accidentally package a controlled-start test fixture
as the playable game. Build folders, downloaded SDKs, original imports and ROMs
are all excluded from version control.

## GitHub Actions

The `.github/workflows/build-dos.yml` workflow builds the MS-DOS package on Ubuntu with
the Linux DJGPP compiler and offers it as a `deceptus-dos-<commit>` download.

The `.github/workflows/build-gba.yml` workflow builds on Ubuntu 24.04 with LLVM,
Python 3.13 and system Lua 5.4 for the source-reference tests. It runs on pushes
to `main`, pull requests and manual **workflow_dispatch** runs.

CI checks out this repository only and uses its bundled content. The engine and
content therefore change atomically in one commit. `assets/game/SOURCE.json`
records the original source revision and copied file hashes; `SOURCE_REVISION`
is provenance, not a request to download a second repository.

To download a cartridge: open the repository's **Actions** tab, select a
successful **Build GBA** run, then download its `deceptus-gba-<commit>` artifact.
The ZIP contains `Deceptus.gba`, controls, content notices and `BUILD.json` with
both source revisions and the ROM hash. Artifacts are retained for fourteen days.
Failed runs retain available diagnostics for seven days.

CI runs native, Lua-reference and conversion checks. Local mGBA/Snes9x integration
checks remain separate; a successful build action is not a full-game or hardware
verification claim. Downloaded SDKs and generated artwork stay out of Git.
