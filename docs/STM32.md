# STM32 backend

The STM32 version runs the whole 26-room opening on ST's STM32F769I-DISCO board. It is a
prototype: it builds and its simulator replays the opening route, but it has not been
tried on a real board yet.

| | Target |
| --- | --- |
| Board | STM32F769I-DISCO (32F769IDISCOVERY) |
| CPU | Cortex-M7 at 200 MHz |
| Memory | 512 KB internal RAM, 16 MB SDRAM (frame buffers) |
| Storage | 2 MB internal flash (program), 64 MB QSPI flash (rooms, about 17 MB) |
| Display | 800 x 480 panel; the 320 x 200 picture at twice the size, black border |
| Input | touch zones on the panel, the blue user button |
| Sound | none yet |
| Game ticks per second | 60, in real time |
| Pictures per second | one per panel refresh (about 60) is the aim; not measured yet |

## How it fits in

The port reuses the MS-DOS port's rooms and drawing. The STM32 has enough memory and speed
to draw a whole 256-colour picture in software each frame, which is exactly what the DOS
renderer does, so there is no second renderer:

- `tools/build_stm32.py` converts the rooms with the DOS converter (`tools/dos_assets.py`)
  and packs the 26 room files into one room image, `build/stm32/rooms.bin`.
- `src/platform/dos/video/` draws the picture: scenery, sprites, foreground, interface.
- `src/platform/stm32/main.c` is the main loop. It works like the DOS one: real-time 60 Hz
  game ticks, catch-up ticks for late pictures, pictures drawn between ticks for the moment
  they show. The camera is the shared one.
- `src/platform/stm32/rooms.c` hands the game a room straight out of the room image,
  without copying it.
- `src/platform/stm32/board.h` is what the loop needs from the machine. Two
  implementations: `disco/board.c` for the board and `sim/board.c` for a window on
  Windows.

On the board, the panel shows an 8-bit layer whose colours come from the display
controller's colour table. So the picture keeps the DOS palette indices, and a
thunderstorm flash only rewrites the table. Each picture is doubled into the hidden one of
two frame buffers in the SDRAM, which the controller takes over at its next vertical blank.

## Controls

On the board, the panel has invisible touch zones (`src/platform/stm32/touch.c`):

| Panel area | Button |
| --- | --- |
| left 30%, top half | up (left half), down (right half) |
| left 30%, bottom half | left (left half), right (right half) |
| right 30%, top half | pause (left half), jump and back (right half) |
| right 30%, bottom half | sword (left half), jump and confirm (right half) |
| middle, top 30% | inventory |

The blue user button jumps and confirms.

In the simulator: the DOS keys (cursor keys or W A S D move, Ctrl or Z jumps, Up interacts,
Space swings the sword, Tab opens the inventory, Esc pauses or goes back, Return confirms),
and a mouse click stands in for a touch.

The menus show the DOS key names, for example "PRESS F10" on the exit page.

## Build

```powershell
python tools/bootstrap_stm32.py          # compiler and ST drivers into .tools/
python tools/build_stm32.py --simulator  # firmware and simulator
python tools/verify_stm32.py             # route replay on the simulator
```

- `bootstrap_stm32.py` downloads the pinned xPack arm-none-eabi-gcc and the parts of
  STM32CubeF7 1.18.0 the build needs (HAL, CMSIS, the board support package for the
  display, SDRAM, QSPI flash and touch). They come from ST's GitHub repositories at the
  commits STM32CubeF7 1.18.0 pins. None of ST's files are kept in this repository.
- `build_stm32.py` writes `build/stm32/firmware/firmware.elf` and `firmware.hex`. They
  hold the program for the internal flash and the room image for the QSPI flash.
- `--simulator` (Windows with LLVM clang) also builds `build/stm32/simulator/simulator.exe`
  with `rooms.bin` next to it, and the route variant in `build/stm32/simulator-route/`.
- `--reuse-assets` keeps the converted rooms when only code changed (converting takes
  about eight minutes). `--no-firmware` builds only the simulator.
- GitHub Actions builds the firmware and the simulator and replays the route on every
  pull request (`.github/workflows/build-stm32.yml`).

## Flash the board

STM32CubeProgrammer writes both flashes in one go. It needs the board's external loader for
the QSPI flash, which ships with STM32CubeProgrammer:

```powershell
STM32_Programmer_CLI -c port=SWD -el "<CubeProgrammer>/bin/ExternalLoader/MX25L512G_STM32F769I-DISCO.stldr" -w build/stm32/firmware/firmware.hex -v -rst
```

## Route check

`tools/verify_stm32.py` runs the route variant of the simulator. It has no window and runs
one game tick per picture as fast as the PC draws. It replays the same 56-checkpoint route
as the DOS port and checks the same expectations (`tests/fixtures/opening-route.json`).
`--shots folder` saves the checkpoint screenshots.

## Not done yet

- Tested on a real board: display start-up, the colour table, the buffer swap, touch, the
  QSPI image and the speed have only been built, not run.
- Sound: the board has an audio codec; there is no backend for it.
- Saving.
- Menu texts name keyboard keys.
