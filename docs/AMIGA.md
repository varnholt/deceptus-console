# Amiga backend

The Amiga runs the whole 26-room opening with the shared C game code. There are two
builds of it, one per machine:

| | Amiga 500 | Amiga 1200 |
| --- | --- | --- |
| CPU and chips | 7.09 MHz 68000, OCS | 68020, AGA (the build uses OCS features only) |
| Memory | 512 KiB Chip + 512 KiB slow RAM | 2 MiB Chip RAM |
| Kickstart | 1.3 | 3.1 |
| Game ticks per second | 25 | 50 |
| Display frames per picture (PAL) | 2 | 1 |
| Display pages | 2 | 3 |
| Route speed (cycle-exact WinUAE) | about 24.8 of 25 pictures per second | about 49.7 of 50 |

Both builds keep the game speed: game time is fixed, and a late picture is caught up with
extra ticks, never by slowing the game down
([simulation timing](ARCHITECTURE.md#simulation-timing)).

A small one-room prototype from the start of the port is still built with
`--scene prototype`; see [Prototype](#prototype).

## Run

On Windows x64, from the repository root:

```powershell
python deceptus.py play amiga --kickstart C:/path/to/kick13.rom
```

This prepares the Python environment, downloads the pinned compiler and emulator bundle
(about 200 MB), builds a missing A500 executable and starts WinUAE. `--build` rebuilds
first. The executable is an AmigaDOS program on a mounted host folder, not a boot disk.

Without a Kickstart ROM, WinUAE uses its built-in AROS replacement. The stock A500 does not
start the opening under AROS (it shows a grey screen), so the launcher then adds 1 MiB of
fast RAM. With Kickstart 1.3 no fast RAM is added.

Controls: cursor keys move, Z or right Ctrl jumps, Up interacts, Return confirms, Tab opens
the inventory, Space attacks and Esc pauses or goes back. A joystick in port 2 works for
moving and jumping. Hold both mouse buttons to quit back to the system.

## Build

```powershell
python tools/bootstrap_amiga.py
python tools/build_amiga.py --scene tutorial --machine a500
python tools/build_amiga.py --scene tutorial --machine a1200 --output-dir build/amiga-a1200
python tools/amiga_package.py --machine a500
```

- The converter reads `assets/generated/gba/` (dialogue pages, message box inputs), so
  build the GBA tutorial first (`python deceptus.py build gba`). A GBA build of another
  scene replaces those files.
- The output goes to `build/amiga-native-opening/` unless `--output-dir` is given.
  `build.json` records the static sizes and the executable hash.
- `--reuse-assets` keeps the converted room files when only code changed. It refuses
  assets made for the other machine or by an older converter.
- `tools/amiga_package.py` writes a hard disk image (`Deceptus-Amiga.hdf`, boots on
  Kickstart 1.3 or later) and a zip with a WinUAE starter and a readme. Pass the machine
  the build was made for.
- `AMIGA_PERFCOUNT=1` in the environment builds per-picture timing counters
  (`src/platform/amiga/system/perfcount.h`) for reading from a debugger. Normal builds
  leave them out.
- `DECEPTUS_PACING_LOCKED=1` builds one tick per picture, for tick-exact replays.

The toolchain is
[Bartman's Amiga toolchain bundle 1.8.2](https://github.com/BartmanAbyss/vscode-amiga-debug/releases/tag/1.8.2)
(GCC 15.1, elf2hunk, WinUAE). Its notices stay in the downloaded bundle.

There is no Amiga route verifier in the repository yet (`deceptus.py verify amiga` says
so). Route replays, picture hashes and speed measurements are done with local WinUAE
harnesses.

## Memory on the A500

The A500 build is limited by memory more than by speed.

- Display pages and room banks are allocated at startup. The room banks get 288 KiB of
  Chip RAM and 228 KiB of other memory.
- `check_native_budget` in `tools/build_amiga_opening.py` checks every room against those
  banks, and `check_startup_memory` checks that a stock Kickstart 1.3 A500 keeps at least
  4 KiB free in each bank next to the program (measured in WinUAE). The build fails
  otherwise.
- Every byte of program code comes out of the room data bank. Code that runs once per room,
  per page turn or per line is therefore compiled for size (`ROOM_CODE`, `BOX_CODE`,
  `LOADING_CODE`, `LINE_CODE`, `KEPT_BOB_CODE` in `opening_renderer.h`, and the per-file
  flags in `tools/build_amiga.py`). `__attribute__((cold))` cannot be used: the split
  `.text.unlikely` parts make the program fail at startup.
- The packaged hard disk image asks for five filesystem buffers. Without that, the ROM
  filesystem takes about 27 KiB of slow RAM and the room data bank no longer fits.
- After #142: Chip 5,936 bytes free, other memory 5,160 bytes free (4,096 needed).

## Renderer

`src/platform/amiga/video/opening_streamed.c` draws the opening; the files beside it each
handle one part, and `opening_renderer.h` holds what they share. Their link order in
`tools/build_amiga_opening.py` matters: without a linker plugin, the link-time optimizer
places code by it, and a different order changed the per-picture code by about 1.5 KB. In short:

- **Scroll surface.** A ring of 23 x 15 cells (16 x 16 pixels) per page, four bitplanes,
  interleaved. Scrolling paints only the cells that come into view (`scrollsurface.c`).
  The view is 320 x 224.
- **Cells.** Room graphics come as `AT06` tile archives (`tilearchive.c`): 8 x 8 colour
  and mask tiles in banks of 32, stored raw or LZ4. A 16 x 16 cell is composed once from
  four tiles and kept in a Chip RAM cache, so a repaint is one blit. The A500 composes
  the cells its next scroll paint needs while it waits for the page swap.
- **Room image (A1200 only).** The A1200 keeps the open room's whole static scenery in
  Chip RAM (`roomimage.c`) and scrolls by copying stretches of a row with one blit. The
  A500 has no memory for it.
- **Bobs.** Enemies, mechanisms and items are blitter objects. Frames are packed as word
  LZ (`tools/amiga_word_lz.py`, `system/wordlz.c`), unpacked into a frame arena once and
  mirrored there while still compact. Bobs that did not change stay on the page instead
  of being restored and drawn again ("kept bobs"). `bobrequest.S` is the 68000 version of
  the per-bob request.
- **Player.** The player is three attached hardware sprite pairs (48 pixels wide). The
  foreground and objects in front of him are cut out of the sprite data. Left-facing
  frames are mirrored into a small cache (`playersprite.c`; the per-picture steps stay in
  the renderer, where they are inlined).
- **Ropes.** Both machines draw the grab rope as one straight line
  (`mechanisms/rigidrope.c`) with 20-pixel links. `video/ropecache.c` keeps a rope's
  pieces while the rope does not move.
- **Message box.** Dialogue pages are shown from their own bitplane region, which the
  copper switches to on the box rows (`messagebox.c`). Its memory is lent by the bob frame
  arena while a box is open.
- **Interface.** Room titles and prompts are rendered once into one-plane bands and
  blitted each picture (`opening_ui.c`, `roomlabel.c`).
- **Pictures.** Each picture is planned for the display frame two frames (A500) or one
  frame (A1200) after the previous one. A late picture restarts that rhythm. NTSC
  machines show the picture at line 0x1c and blend positions between ticks
  (`include/deceptus/renderblend.h`).

### Where the A500 is still late

On the A500 the budget is about 625 scan lines per picture. Over the route about 74 of
about 7,640 pictures are late (three display frames or more). They come in short chains
of heavy pictures, mostly in:

- the rope room (22): working out and drawing the rope pieces;
- room 19;
- scroll paint when a new area comes into view, especially in vertical scrolls.

There is no single hot spot left. Ideas that were measured without gain are described in
the pull requests #133 to #142.

## Message box

Dialogue and notifications use the GBA message box, built offline from
`assets/game/data/game/messagebox.psd` by `tools/amiga_message_box.py`.

- **Files.** Each room with dialogue gets `assets/area<room>/messagebox.amb`: its frame
  templates (LZ4, interleaved planes, with their own palettes) and one-bit text masks
  per page, 1.2 to 4.6 KB. The room loader reads it with the room.
- **Memory.** A shown box needs about 34,000 bytes of Chip RAM. It is lent by the end of
  the frame arena while a box shows, and returned afterwards. Nothing is allocated at
  startup. The world stands still during a dialogue, so the smaller arena costs nothing.
- **Display.** The copper shows the box from its own bitplane region on screen rows
  134 to 215, with its own colours, and with the playfield in front of the hardware
  sprites, so the box covers the player. The scroll surface and the bobs never touch it.
- **Margins.** The rows and columns around the box show colour 0 where the GBA shows the
  room. Showing the room there would mean copying room pixels into the region every
  picture.
- **Page turns.** A new page is prepared over several pictures and copied in after the
  vertical blank, top row first, so no picture shows a half-written box. The game keeps
  drawing pictures while a box waits for input (#137).

## Room files

The converter writes, per room and body variant (normal and sword):

| File | Content |
| --- | --- |
| `.atg` | `AT06` tile archive: colour and foreground maps, tile quads, banks |
| `.ant` | `AA03` catalogue of animated cells |
| `.ans` | `AN04` frame table |
| `.asb` | blitter frames (word LZ) |
| `.ahs` | hardware sprite frames of the player, swim, rope and headtorch, unpacked |
| `.amb` | message box |

`tools/amiga_opening_assets.py` makes the intermediate `AG03` archives;
`tools/amiga_native_assets.py` and `tools/amiga_room_tiles.py` turn them into the files
above. `src/platform/amiga/video/tilearchive.c` checks every size, map entry and bank
boundary before the renderer uses an archive.

Colours: four bitplanes, 16 colours per room, fitted with Oklab distance and no
dithering. Artwork keeps its original pixel size.

## Prototype

`--scene prototype` builds the first one-room test (`src/platform/amiga/main.c`,
`video/video.c`, `video/graphics.c`) into `build/amiga/`. `run_amiga.py` starts it
when no `--scene tutorial` is given, and the CMake target `amiga_poc` builds it. It has
no menus, audio or streaming. Its history and measurements are in the repository history.

## Source layout

| Path | Content |
| --- | --- |
| `src/platform/amiga/opening.c` | main loop: ticks, pacing, music, drawing |
| `src/platform/amiga/system/` | system takeover and restore, input, keyboard, LZ4 and word LZ unpackers |
| `src/platform/amiga/video/` | renderer, room loading, tile archives, interface, rope cache |
| `src/platform/amiga/audio/` | Paula driver and the 68000 song player (`song.S`) |
| `src/platform/amiga/mechanisms/` | the straight rope |
| `src/platform/m68k/` | 68000 arithmetic shared with the Mega Drive |
