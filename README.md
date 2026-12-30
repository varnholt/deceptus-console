# Deceptus Console

**A C90 platformer engine for the Game Boy Advance, Super Nintendo, Mega Drive, Amiga 500 and MS-DOS,
with the modern content workflow of the [Deceptus engine](https://github.com/varnholt/deceptus_engine).**

[![Build GBA](https://github.com/varnholt/deceptus-console/actions/workflows/build-gba.yml/badge.svg)](https://github.com/varnholt/deceptus-console/actions/workflows/build-gba.yml)
[![Build DOS](https://github.com/varnholt/deceptus-console/actions/workflows/build-dos.yml/badge.svg)](https://github.com/varnholt/deceptus-console/actions/workflows/build-dos.yml)

Levels are drawn in Tiled and artwork stays at its original pixel size. One portable C engine
runs the game rules on every machine, and Python converters turn the same source content into
cartridges and disk images. The Deceptus opening, 26 rooms from the prison cells to the sword, is
the reference game: it plays through on all five systems.

| Game Boy Advance | Super Nintendo (SA-1) | Mega Drive |
| :---: | :---: | :---: |
| ![GBA](docs/media/gba.gif) | ![SNES](docs/media/snes.gif) | ![Mega Drive](docs/media/mega-drive.gif) |
| 53 fps, full game speed | 30 fps, full game speed | 43 fps, full game speed (busier rooms being optimised) |

| Amiga 500 | MS-DOS (486DX/33) |
| :---: | :---: |
| ![Amiga 500](docs/media/amiga.gif) | ![MS-DOS](docs/media/dos.gif) |
| 25 fps, full game speed | 35 fps, full game speed |

The clips are real-time recordings of the same start of a New Game in the first room, made in
the emulators' own frame output, not by filming a window: mGBA for the Game Boy Advance, Snes9x
for the SNES SA-1 cartridge, Genesis Plus GX for the Mega Drive, PUAE (the libretro build of
WinUAE) running cycle-exact for the Amiga (stock A500, Kickstart 1.3, 512 KiB Chip + 512 KiB
slow RAM) and DOSBox-X set up as a 486DX/33 with VGA for MS-DOS. The input is
[`docs/media/showcase-route.json`](docs/media/showcase-route.json). Frame rates and game speed are
measured in the clips. The SNES holds every picture for two display frames on purpose, for an
even rhythm ([SNES](docs/SNES.md#even-picture-rhythm)); the Mega Drive is the one system still
below full game speed ([status](docs/STATUS.md)).

## Why this engine

- **Author once, ship to five machines.** Rooms, collision, mechanisms, enemies and dialogue come
  from the same Tiled maps and Lua-described rules as the desktop engine. Converters keep every
  pixel and choose per-platform encodings (tiles, bitplanes, sprites) automatically.
- **Plain, portable C90 game code.** Fixed-point simulation at 60 ticks per second with bounded
  queues and no allocation, shared by every backend. Platform code only draws, reads input and
  streams memory.
- **Platform specialisations stay in platform tooling.** When a machine needs a cheaper version
  of something, the platform converter derives it from the shared source, so changing the game in
  one place still reaches every target. Example: the Amiga holds frames of the sword's shield
  ring that other systems animate every frame.
- **Verified, not assumed.** Every backend replays the same 56-checkpoint normal-input route
  against the native C simulation, and documentation records measured frame rates and memory.
- **Builds from one checkout.** Launchers fetch emulators and SDKs; GitHub Actions builds a GBA
  cartridge and a DOS package on every push.

## Platforms

| System | Hardware target | Opening |
| --- | --- | --- |
| Game Boy Advance | 16.78 MHz ARM7, 288 KiB RAM | Complete route, full speed |
| Amiga 500 | 7.09 MHz 68000, OCS, 512 KiB Chip + 512 KiB slow RAM, Kickstart 1.3 | Complete route, about 24.8 of 25 fps over all rooms (an A1200 build runs 49.7 of 50) |
| Mega Drive | 7.67 MHz 68000, 64 KiB RAM, 4 MiB cartridge | Complete route, being optimised |
| Super Nintendo | 3.58 MHz 65816, 128 KiB RAM, 8 MiB ExHiROM | Complete route, being optimised |
| MS-DOS | 486DX/33, 4 MB, VGA 256 colours, Sound Blaster | Complete route, 35 of 35 fps in every room (DOSBox-X as a 486DX/33) |

Every backend catches up a late frame with extra simulation ticks
([simulation timing](docs/ARCHITECTURE.md#simulation-timing)); the Mega Drive is still too slow for full
speed in busy rooms. All five systems play tracked music ([music](docs/ARCHITECTURE.md#music)) and the original's sound effects
([sound effects](docs/ARCHITECTURE.md#sound-effects)); MS-DOS plays them through a Sound Blaster
([MS-DOS](docs/DOS.md#sound)). Save games and the game beyond the opening are not
implemented yet; see [status](docs/STATUS.md) and [parity with the original](docs/PARITY.md).

## Quick start

On Windows x64 with Python 3.13 (and LLVM for GBA builds), from the repository root:

```powershell
python -m pip install -r requirements.txt
python deceptus.py doctor        # lists anything missing and the command that installs it
python deceptus.py play gba      # or snes, smd, amiga, dos
```

`play` downloads a missing emulator and SDK into `.tools/`, builds a missing cartridge and opens
the opening on every platform. `--build` rebuilds first. `python deceptus.py build --all` builds
every target and `python deceptus.py verify gba` replays the opening route; see
[building and testing](docs/BUILDING.md#command-line). The older `run_gba.py`, `run_snes.py`,
`run_smd.py` and `run_amiga.py` launchers still work. The cartridges also run in standalone emulators;
physical hardware has not been verified yet. Details, prerequisites and the
verification commands are in [building and testing](docs/BUILDING.md).

## Controls

| Project player keyboard | GBA input | Tutorial action |
| --- | --- | --- |
| Left / Right | D-pad | Move |
| Z / Space | A | Jump; confirm a dialogue or menu item |
| X | B | Jump during play; go back in menus |
| Up | Up | Interact |
| Down | Down | Bend down; crawling requires its separate skill |
| Down + Z | Down + A | Drop through a one-way floor |
| Enter | Start | Open pause menu; confirm a menu selection |
| Tab / R | Select | Inventory |
| C / Q / E | L / R | Swing the acquired sword |

Use Up/Down to browse owned inventory items. Up at the matching object uses a
key, seal or the rubies. Sword attacks require a fresh shoulder-button press.

The older four-area preview and SNES prototype use Select to restart instead
of opening inventory. A wall jump needs a fresh jump press while touching a wall.
State is held in RAM. Closing the emulator loses progression; save storage is not
implemented yet.

## Current development build

The tutorial uses the original Deceptum bitmap font at its authored 13px size.
Large headings are exact 2x pixel copies, not newly rasterized 24px glyphs.
The opening also includes:

- Original ground-patrol blob, including its animated movement, contact damage and stomp death.
- Basic swimming using source atmosphere tiles, original swim sprites and a delayed A-button ascent.
- Original animated shrine column and a one-shot splash only when falling into water.
- Small water-exit hop, underwater colour tint and the original upward wind/wetsuit warning.
- New Game, Options and Quit; pause, controls, inventory and quit confirmation.
- Native-size dialogue windows, paged source text and animated interaction cues.
- The key, locker, lever handle and missing-handle rules, plus persistent flags
  and mechanism state when returning to a room.
- The Reading Room solar seal, Fool's Ledge headtorch chest, dark Sealed Cells,
  graveyard owl rubies, sinkhole/crypt return and delayed sword-cage release.
- Equipped sword artwork and basic source-timed attacks against supported blobs.
- Original room entrance rectangles, including Crossroads to Fool's Ledge and Main Hall to Mines Antechamber.
- Original one-way floor decoration and player occlusion by foreground artwork.
- Streamed room graphics and offline baked water surfaces; the player remains
  visible underwater. Complete water/progression fidelity remains unfinished.

See [current status](docs/STATUS.md) for verified coverage and open work. Imported
rooms and working isolated actions do not establish a complete playable route.

## Documentation

| Guide | Contents |
| --- | --- |
| [Building and testing](docs/BUILDING.md) | Prerequisites, builds, emulator checks, CI artifacts |
| [Architecture](docs/ARCHITECTURE.md) | Engine, game and backend boundaries; simulation timing; memory ownership |
| [Content pipeline](docs/CONTENT_PIPELINE.md) | From Tiled maps and source artwork to per-platform resources |
| [Status](docs/STATUS.md) | What works, what was measured, what remains |
| [Parity with the original](docs/PARITY.md) | Feature and documentation coverage against the Deceptus engine |
| [How each console fits the original](docs/FITTING.md) | What each console shows or plays differently from the original, and why |
| Platform guides | [GBA](GBA.md), [SNES](docs/SNES.md), [Mega Drive](docs/MEGA_DRIVE.md), [Amiga 500](docs/AMIGA.md), [MS-DOS](docs/DOS.md) |
| Mechanics | [Ropes](docs/ROPE.md), [sword](docs/SWORD.md), [projectiles](docs/PROJECTILES.md), [enemies](docs/SEALED_ENEMIES.md) |
| [Porting notes](PORTING.md) | Source inventory and the full-game strategy |

## Recording the clips

```powershell
python tools/capture_showcase.py gba --route docs/media/showcase-route.json --first-step 2 --last-step 5 --output docs/media/gba.gif
```

`capture_showcase.py` plays a route on an ordinary build and keeps every second display frame, so
each clip shows the platform's real frame rate; use `smd` or `snes` for the other cartridges
(the SNES clip comes from the SA-1 cartridge: `--rom` with a `build_snes.py --cartridge sa1` build).
`showcase_route.py` can derive a natural walk from the verification route for other rooms. The
Amiga clip is recorded under cycle-exact WinUAE.

## Ownership

Original code in this repository is covered by [LICENSE](LICENSE). Deceptus
content retains the terms in [the bundled data notice](assets/game/data/LICENSE.md)
and [game-content terms](assets/game/LICENSES/GAME-CONTENT.txt); artwork remains
credited to dstar. Dependencies
retain their upstream terms. Generated ROMs contain game content and are not
covered solely by this repository's code license.
