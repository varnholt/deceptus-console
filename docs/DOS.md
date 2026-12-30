# MS-DOS backend

The PC version runs the whole 26-room opening with the shared C game code, as a 32-bit
DOS program. It is meant for a 1990s PC:

| | Target |
| --- | --- |
| CPU | 486DX at 33 MHz or faster |
| Memory | 4 MB |
| Graphics | VGA, 320 x 200 in 256 colours (mode 13h) |
| Sound | Sound Blaster (found from the BLASTER variable), or silent |
| System | MS-DOS 5 or later; CWSDPMI.EXE ships next to the game |
| Game ticks per second | 60, in real time |
| Pictures per second | 35 (every second frame of the 70 Hz VGA display) |
| Route speed (DOSBox-X as a 486DX/33) | 35 of 35 pictures per second in every room; no late picture |

Like every other port, the game keeps its speed: game time is fixed, and a late picture is
caught up with extra ticks, never by slowing the game down
([simulation timing](ARCHITECTURE.md#simulation-timing)).

## Run

On Windows x64, from the repository root:

```powershell
python deceptus.py play dos
```

This downloads the pinned DJGPP compiler, CWSDPMI and DOSBox-X into `.tools/` (about
250 MB), builds a missing package and starts DOSBox-X set up as a 486DX/33 with a Sound
Blaster 16. `--build` rebuilds first.

On a real PC or another emulator, copy the folder `build/dos/package/` and start
`DECEPTUS.EXE`. The folder holds the program, CWSDPMI.EXE, the room files (`ROOMS\`,
`GFX\`) and a short README.

Keys: cursor keys or W A S D move, Ctrl or Z jumps, Up interacts, Space swings the sword,
Tab opens the inventory, Esc pauses or goes back, Return confirms. F10 quits to DOS.

## Build

```powershell
python tools/bootstrap_dos.py --emulator
python tools/build_dos.py
python deceptus.py build dos      # the same
```

- The converter (`tools/dos_assets.py`) writes into `build/dos/assets/`: one simulation
  file and one graphics file per room, plus the shared C tables (dialogue, sprite
  families, room names, font). A preview PNG per room shows the fitted colours.
- It reads the converted opening in `assets/generated/gba/` and rebuilds it when it is
  missing or stale, so no GBA build is needed first.
- `--reuse-assets` keeps the converted rooms when only code changed. It refuses rooms
  made by an older converter.
- The output is `build/dos/package/`, the same folder as `build/dos/deceptus-dos.zip`, and
  `build/dos/build.json` (program size, room file sizes).
- GitHub Actions builds the package on Linux on every pull request
  (`.github/workflows/build-dos.yml`) and offers it as a download.

The STM32 port ([STM32.md](STM32.md)) draws with the same renderer
(`src/platform/dos/video/`) and reads the same room files, packed into one image.

The Sound Blaster backend lives in `src/platform/dos/audio/`. When that folder and
`tools/dos_audio.py` are present, the build compiles them; otherwise it builds the silent
backend `src/platform/dos/silent.c`. The game talks to either through three calls in
`src/platform/dos/sound.h`:

- `soundOpen` finds and starts the card; it returns 0 when the game stays silent.
- `soundUpdate` runs once per picture, after the game ticks: it plays the queued sound
  cues, empties the queue and follows the game's music track.
- `soundClose` stops the card before the program ends.

## Route check

```powershell
python deceptus.py verify dos
```

This builds a replay variant into `build/dos-verify/` and runs it in DOSBox-X: without a
window, without sound and without taking the mouse. The replay reads the 56-checkpoint
opening route from a file instead of the keyboard, one game tick per picture, and writes
the game state and a screenshot at every checkpoint. The script compares the states with
the same expectations the other consoles meet (`tests/fixtures/opening-route.json`).

It also records how long every picture took to draw, per room, at the 486DX/33 setting
(DOSBox-X's own "486DX 33 MHz" figure, 12,010 instructions per millisecond, with slow
video memory turned on). `--cycles 0` runs DOSBox-X at full speed for a quick
correctness check (about 3 minutes instead of about the same; DOSBox-X keeps up either way).

The other route checks run in libretro cores; DOSBox-X runs on Windows only here, so this
check is local and not part of CI.

## How it draws

Each picture is drawn whole into a 320 x 200 buffer in ordinary memory, then copied to
the screen during the vertical blank. The order is:

1. the scenery: background and foreground cells (8 x 8 pixels, one byte per pixel) are
   put together once into a window of 336 x 216 pixels that wraps round in both directions.
   When the camera moves, only the row or column of cells that comes into view is added;
   when an animation (water, torches, the ward ring) changes frame, only its cells are.
   The picture starts as a plain copy of this window;
2. sprites, back to front, mirrored in software for the left side. The headtorch beam
   brightens what is under it through light tables (see [fitting](FITTING.md#effects));
3. the foreground cells again, but only where a sprite was drawn, so it stays in front;
4. the interface: room name, prompt, dialogue box and menus as black boxes with the
   original's pixel font, then the inventory icon.

The first version drew every cell of both layers each picture and took about 40 ms per
picture on the 486DX/33 (about 25 pictures per second). Keeping the scenery in the window
brought it to about 8 ms, with exactly the same pictures (`src/platform/dos/video/scenery.c`).

The thunderstorm only rewrites the sky's palette entries in the VGA colour registers, so
it costs nothing per pixel.

Where the time goes over the route, per picture on average: scenery copy and new cells
3.2 ms, sprites 2.1 ms, the copy to the screen 1.7 ms, interface 0.8 ms, foreground over
sprites 0.5 ms, game tick 0.6 ms.

## Memory

A room is loaded when the player enters it: its simulation file (up to 17 KB) and its
graphics file (400 KB to 1 MB). Both go into buffers reserved once at the size of the
largest room. DJGPP's memory allocator rounds every block up to a power of two and does not
merge freed blocks, so allocating per room ran a 4 MB machine down to about 100 KB free
after a few rooms. Everything else stays in memory from the start.

| | Size |
| --- | --- |
| Program (DECEPTUS.EXE) | 309 KB |
| Largest room graphics file (The Flooded Chamber) | 999 KB |
| Room graphics buffer, reserved once at the size of the largest room | 999 KB |
| Most memory in use over the route, as the DPMI host reports it | 2,044 of 2,608 KB |

A 4 MB machine leaves about 2.6 MB to the program, so about 560 KB stay free. The whole
package is about 18 MB on disk.

## Speed per room

Measured with `python deceptus.py verify dos` in DOSBox-X set up as a 486DX/33. "Draw
time" is the average time per picture for one tick, drawing and the copy to the screen.
A picture later than two display frames (28.5 ms) breaks the even 35 per second.

| Room | Pictures on the route | Draw time, average | Slowest picture | Late pictures |
| --- | ---: | ---: | ---: | ---: |
| 0 The Cell | 120 | 7.1 ms | 7.9 ms | 0 |
| 1 Lower Cells | 820 | 10.1 ms | 18.0 ms | 0 |
| 2 Crossroads | 1992 | 8.4 ms | 13.9 ms | 0 |
| 3 Upper Cells | 1096 | 7.8 ms | 13.4 ms | 0 |
| 4 The Cellar | 651 | 8.2 ms | 13.5 ms | 0 |
| 5 Guards' Office | 166 | 8.4 ms | 13.0 ms | 0 |
| 6 Main Hall | 634 | 7.8 ms | 13.1 ms | 0 |
| 7 Altar Of The Blind Owl | 829 | 9.6 ms | 17.4 ms | 0 |
| 8 Clockwork Antechamber | 528 | 8.7 ms | 12.6 ms | 0 |
| 9 The Loop | 921 | 8.6 ms | 12.5 ms | 0 |
| 10 The Sewers | 1129 | 8.9 ms | 16.3 ms | 0 |
| 11 Fool's Ledge | 298 | 8.0 ms | 13.2 ms | 0 |
| 13 The Sealed Cells | 979 | 9.2 ms | 17.0 ms | 0 |
| 14 The Flooded Chamber | 646 | 8.7 ms | 14.1 ms | 0 |
| 15 The Rift Engine | 275 | 7.0 ms | 10.9 ms | 0 |
| 18 Reading Room | 229 | 7.2 ms | 11.9 ms | 0 |
| 19 Skull Room | 708 | 8.9 ms | 13.6 ms | 0 |
| 20 Cannon Fodder | 1984 | 7.8 ms | 14.8 ms | 0 |
| 21 The Graveyard | 1141 | 8.0 ms | 13.1 ms | 0 |
| 22 The Mausoleum | 1026 | 9.5 ms | 14.2 ms | 0 |
| 23 The Old Graves | 709 | 8.2 ms | 12.2 ms | 0 |
| 24 The Owl Shrine | 710 | 8.0 ms | 12.8 ms | 0 |
| 25 The Crypt | 682 | 11.3 ms | 19.0 ms | 0 |

Rooms 12, 16 and 17 (Mines Antechamber, Syphon, Scriptorium) are not on the route. Room
loads are left out: the picture that loads a room reads about 1 MB from disk.

The play build runs about 1.7 ticks per picture instead of one; a tick costs well under a
millisecond on this machine, so the play build is close to these figures.

## Decisions

- **Mode 13h with one back buffer, not Mode X.** The view is redrawn whole each picture,
  so a linear 320 x 200 buffer is the simplest and fastest to draw into. Mode X would allow
  page flipping, but drawing into four planes costs more than the one copy saves.
- **320 x 200 view.** The other consoles show 224 rows; VGA's 256-colour mode has 200.
  The camera stays locked on the player; the interface boxes moved up to fit (24 rows for
  the dialogue box and the prompt, 12 for the menus).
- **35 pictures per second.** Every second frame of the 70 Hz display gives an even
  rhythm. Pictures are drawn for the moment they show, between two game ticks
  (`include/deceptus/renderblend.h`), so movement stays smooth.
- **Plain message box.** As on the SNES and Mega Drive, dialogue shows in a black box with
  the original font instead of the original box artwork.
- **Shared rope.** The PC has the processor time for the shared rope chain at its full
  length, like the GBA.
- **Timing from the PC's timer.** DJGPP's `uclock` reads the timer chip directly; no
  timer interrupt is installed. The keyboard has its own interrupt handler so held keys
  and several keys at once work.
- **Near pointers.** The program reaches video memory through DJGPP's near pointers, the
  fastest way in protected mode.

## Sound

Music and sound cues play through a Sound Blaster. The game plays the same songs and the same cues
as the other consoles, at the same speed.

### Cards

| Card | DSP version | Output |
| --- | --- | --- |
| Sound Blaster 16 | 4.x | 16-bit mono, on the 16-bit DMA channel (H) |
| Sound Blaster Pro, SB 2.0 | 3.x, 2.x | 8-bit mono, on the 8-bit DMA channel (D) |
| Sound Blaster 1.x | 1.x | silent: it has no auto-init DMA |

- **Finding the card:** the game reads the `BLASTER` variable, for example
  `SET BLASTER=A220 I7 D1 H5 T6`: base port, interrupt, 8-bit and 16-bit DMA channels. IRQ 2
  is taken as IRQ 9, as the PC wires it. A card on IRQ 8 to 15 works too.
- **No card:** without `BLASTER`, or when the card does not answer its reset, the game runs
  silent. Every wait for the card gives up after about 65,000 port reads, so a missing or
  misconfigured card never hangs the game.
- **At exit:** the card is stopped and its interrupt, interrupt mask and DOS memory are given
  back, also when the program ends through `exit()`.

### How it plays

- **Rate:** 16,129 samples a second, the Sound Blaster rate of time constant 194. The SB16 is given
  the same rate, so every card plays everything at one rate. The GBA mixes at 10,512 Hz; the
  higher rate keeps more of the songs' highs.
- **Buffer:** two blocks of 256 samples (15.9 ms each) in DOS memory, played over and over by
  auto-init DMA. The buffer never crosses a 64 KB page, which DMA cannot cross.
- **Interrupt:** the card interrupts after each block. The handler acknowledges the card and the
  interrupt controller, enables interrupts again, and mixes the block just played. So the game's
  timer and keyboard interrupts never wait for the mixing, and the music keeps time while a room
  loads or a picture is late. A cue starts at most two blocks (32 ms) after the game asks for it.
- **Memory:** the handler reaches the mixer, the song player and the song and cue data, so the
  whole program image is locked in memory when the card starts.
- **Mixer** (`src/platform/dos/audio/mixer.c`): the shared song player (`src/audio/song.c`)
  steps the song once per block. Each song channel and two cue voices step through their samples
  in 1/4096 sample steps. A sample value times a volume comes from a 33 KB table, which the 486
  reads faster than it multiplies. Each voice is mixed in runs that end where its sample ends, so
  the inner loop has no end check.

### Cost on a 486DX/33

Measured with DOSBox at its 486DX/33 setting (13,400 cycles, normal core), mixing 10 seconds of
audio with the game's compiler flags:

| | 16-bit (SB16) | 8-bit (SB Pro, SB 2.0) |
| --- | --- | --- |
| Song only | 4.6% of the CPU | 4.9% |
| Song and two cues all the time | 6.4% | 6.8% |

Lowering `MIXER_TIME_CONSTANT` to 165 (10,989 Hz) would cut this by about a third.

### Files

| File | Content |
| --- | --- |
| `src/platform/dos/audio/soundblaster.c` | `BLASTER`, DSP, DMA and interrupt handling |
| `src/platform/dos/audio/mixer.c` | voices, song stepping, mixing |
| `src/platform/dos/audio/sound.c` | the game's side (`sound.h`): cues and music track |
| `tools/dos_audio.py` | the cues at the mixer's rate, and the shared songs |
| `tests/dos_mixer_tests.c` | host test: cues, cue voices, pitch, 8-bit against 16-bit loudness |

## Not done yet

- Not tested on a real 486; only in DOSBox-X.
- No joystick or gamepad.
- No settings file yet (for example to choose keys).
