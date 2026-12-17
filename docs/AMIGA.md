# Amiga 500 backend

The Amiga backend runs the existing one-room catacombs scene with the shared
portable C simulation. The default launcher retains this verified prototype. An experimental
26-room opening is available as a separate scene; its complete workflow and
performance are still being verified.

## Run

On Windows x64, from the repository root:

```powershell
python run_amiga.py
```

The launcher prepares a project-local Python environment when needed, downloads
and verifies the pinned 200 MB compiler/emulator bundle, builds a missing
executable and starts WinUAE. Use `--build` to rebuild or `--prepare` to prepare
everything without opening the emulator.

Cursor keys move; Z or right Ctrl jumps. Z uses the Amiga keyboard directly.
WinUAE starts with input captured; F12 opens its settings.
A joystick in Amiga port 2 uses left/right and the fire button. Hold both mouse
buttons to exit and restore the operating system. A focus click keeps the game
running.

The default firmware is WinUAE's built-in AROS replacement. To use your own
Kickstart 1.3 ROM:

```powershell
python run_amiga.py --kickstart C:/path/to/kick13.rom
```

`python deceptus.py play amiga --kickstart C:/path/to/kick13.rom` does the same
for the opening.

The configured machine has 512 KiB Chip RAM and a 512 KiB slow-RAM expansion.
Under AROS that machine shows only a grey screen: the opening does not start.
Without a Kickstart ROM the launcher therefore adds 1 MiB of fast RAM, with
which the opening starts under AROS. With Kickstart 1.3 the opening starts on
the stock machine, and no fast RAM is added. `--slowmem 0` selects an
unexpanded machine. A 512 KiB machine with original Kickstart has not been
verified.

## Experimental opening

```powershell
python run_amiga.py --scene tutorial --build
```

Subsequent launches can omit `--build`. `--scene prototype` selects the original
single room. The executables and assets live separately under `build/amiga/`
and `build/amiga-native-opening/`.

The opening uses the shared game controller for portals, dialogue, inventory,
headtorch, ruby/altar progression and sword behavior. Hardware code loads the
requested room and presents its source frames. Up interacts, Return confirms,
Tab opens inventory, Space attacks and Esc pauses or returns from a menu.
Cursor keys and Z/right Ctrl retain movement and jump controls. The source font
is rendered at its authored size. Audio, persistent saves and complete source
cutscene fidelity remain unfinished.

Room graphics are disk-backed files on WinUAE's mounted filesystem. This is an
AmigaDOS executable, not a bootable floppy image. Both normal and sword body
variants are prepared offline; only the currently used variant is resident.
Fixed buffers divide resources between CPU-accessible and Chip RAM, alongside
two scrolling display buffers. `build/amiga-native-opening/build.json` records exact
static sizes; the OS, loader and largest free block in each bank must also fit.
`tools/build_amiga_opening.py` checks the tutorial's room banks (288 KiB Chip, 228 KiB other)
against the memory a stock Kickstart 1.3 A500 leaves next to the program's static sections
(measured in WinUAE) and fails the build when either would leave less than 4 KiB.
That measurement boots from a host folder, which costs no filesystem buffers. The
packaged hard disk image (`tools/amiga_hdf.py`) therefore carries a Rigid Disk
Block whose partition asks for five buffers: mounted without one, WinUAE gives
the ROM filesystem 50 buffers, about 27 KiB of slow RAM, and the room data bank
no longer fits.
The prototype's measured frame rate below does not establish opening performance.
The opening title has now been
verified under cycle-exact WinUAE with the same 512 KiB Chip + 512 KiB slow RAM
configuration and built-in AROS. Its static footprint is approximately 702 KiB,
including approximately 474 KiB of Chip RAM. A local normal-input replay now passes all 56 opening checkpoints through the
rubies, crypt return, altar and sword acquisition/attack under accelerated
68000 emulation with the same RAM budget. This verifies progression/resource
loading, not cycle-exact performance or complete source cutscene fidelity.
Action-scene frame rates remain under verification.

The opening uses the shared [simulation timing](ARCHITECTURE.md#simulation-timing)
with up to three ticks per presentation, so the game keeps its 60 Hz speed down to
20 presented frames per second (the previous loop allowed two vertical blanks, 25).
Diagnostic slot 11 counts ticks dropped by that limit. With this change the room
tour measured 31.9 frame-weighted fps against 32.1 before, within its noise.

Pictures follow an even rhythm: each is planned for a display frame two frames
after the previous one (25 per second on PAL, 30 on NTSC), the renderer puts a
page up no earlier than that frame and reports the frame it actually went up
at, and a late picture restarts the rhythm. Every picture shows the camera and
entities blended between the last two ticks for that moment
(`include/deceptus/renderblend.h`), and the camera follows the blended player so
the player does not wobble against the scene. NTSC machines show the picture at
line 0x1c and use their own Paula clock and vertical blank rate. In the cannon
room (20) running jumps on PAL, pictures whose shown game time strays more than
half a tick from an even pace fell from 181 of 312 to 71 of 247; the rest are
late pictures where cannon frames are decoded again. The main loop,
`roomcontent.c` and `renderblend.c` are compiled for size so the room data bank
still fits next to the program.

## Earlier renderer

The opening first ran on a renderer that composed 8x8 tiles on the CPU, with adaptive
scrolling windows, a native background bitmap (`.abg`), compressed raster blocks
(`.acr`), static composites (`.acp`, `.acb`) and native clip frames (`.aco`). It never
reached a playable frame rate in the difficult rooms and was replaced by the streamed
renderer (`opening_streamed.c`), which is the only one built now. Its code, file formats
and measurements are in the repository history.

## Opening sprite resources

`tools/amiga_opening_assets.py` emits `AG03` world archives (`.agp`) and
compressed sprite blocks (`.asp`). They are build inputs only: `tools/amiga_native_assets.py`
turns them into the `AN03` frame tables (`.ans`), blitter frames (`.asb`) and hardware
sprite frames (`.ahs`) the game reads, and the game reads no other archive version. The
player's hardware sprite frames (player, swim, rope, headtorch) are stored uncompressed in
the order sprite DMA shows them, loaded into Chip RAM with the room and shown in place when
facing right; left-facing frames are mirrored once into a small cache. lz4 gained nothing on
them, so the stored size is unchanged. A blitter frame without a visible pixel (an
arrow trap's muzzle between shots) is marked empty in its record, and the renderer
skips it instead of saving, blitting and restoring nothing. Rebuild assets after a format/converter
change; `--reuse-assets` rejects stale converter identities and altered files.

The 48-byte big-endian header retains room dimensions/counts and the palette,
tile, row-map, clip and sprite-table offsets. Sprite descriptors are now 28
bytes: resource ID (`u16`), normal/flip X trim and Y trim (`i16` each), width and
height (`u16` each), then normal offset/length and mirrored offset/length (`u32`
each). A zero mirrored length requests runtime fallback. Both orientations use
independent LZ4 blocks, five planar colour planes and one mask plane, with
word-aligned rows and a trailing guard word for shifted blits. Identical blocks
share storage. Dimensions, trimming, transparent padding and pixels are retained.

Conversion adds mirrored blocks in resource order while they fit. It aims to
leave 24 KiB of resource-bank headroom beyond the largest decoded sprite;
rooms whose base data already exceeds that target retain their smaller budget.
Missing offline mirrors do not omit sprites or change gameplay.

The streamed renderer keeps decoded frames as they are stored, without the
blitter's zero shift word: the colour rows unpack (word LZ) straight into their
arena slot, and the blitter only repeats each mask row once per plane. A bob blit
reads one word past each row (modulo -2) and clears it with the last-word mask;
where the mask is clear the background stays, whatever that pixel word holds.
Without the zero word a frame takes a third less arena (half for a 16-pixel
frame), so more of a room's frames stay decoded and fewer are unpacked during
play. A left-facing frame is mirrored while it is still compact (five rows per
line instead of eight, a word at a time). The arena finds a frame through a small
hash of its offset before searching all entries, and a bob's background save
runs while the CPU sets up its draw. Frames too tall for one blit are decoded on
the CPU into the same layout.

The streamed renderer's hardware-sprite player mirrors a left-facing frame while
decoding it into the sprite frame cache. After the mirror, the row's padding
(row width minus frame width) is at the left. The pixels are not shifted back:
the sprite is placed further left by the padding instead, and the head torch drawn
into it likewise. Each channel word is then two mirrored bytes, with no bit shifts.
Shifting the pixels in whole bytes used to matter: frames 8 or more pixels narrower
than their row (the 22 and 23 pixel frames of the run cycle) decoded as empty rows,
and the player vanished for those frames when walking left. Placing the sprite by
the padding keeps those frames whole by construction. A left-facing frame
first costs about 90 lines to unpack and used to cost up to 200 more to mirror.
Such a frame is unpacked about once every ten pictures, and that spike shows as a
late picture. The frame cache function is built with `-O2`: `-O3` unrolled it to
5 KB, and every byte of program comes out of the memory the room data needs.

The player sprite takes about 114 lines a picture over the whole route (136
before). Two more changes went into that besides the mirror. The frame cache checks
the two frames it found last (the player's and the head torch's) before searching
all entries. Hiding the player behind the static foreground skips each 16-pixel
column whose two map cells have no foreground. What remains, in lines a picture
over the route: unpacking new frames about 20, copying them into the sprite
channels about 21, drawing the head torch about 24 (about 50 in the rooms where it
is worn), and the foreground and object cut-outs about 35.

The grab ropes are drawn through the appearance definition's `rope_sprites` hook
(`video/ropecache.c`). It keeps each rope's pieces from the last picture, in world
pixels, together with the rope's points and link lengths, and hands them out again
while those are unchanged. A rope that moved is worked out by the shared drawing
exactly as before, so the pieces are always the shared ones. Working out a rope's
30 or so pieces cost about 120 lines per picture. In the mausoleum (room 22) the
object list drops from 305 to 176 lines per picture, and the room from 11.8 to
13.6 pictures per second. Drawing the pieces still costs about 150 lines there.
The shared piece walk (`src/game/ropelink.c`) and the cache are built with `-O2`:
they run only when a rope moved, and `-O3` unrolled them by about 1.3 KB of
startup memory. The cache costs about 1.5 KB, 1.1 KB of it the kept pieces.

## Verified prototype scope

### Interleaved renderer starting point

The one-room prototype now stores the background, both display buffers, actor
pixels and actor masks in scanline-interleaved order: five plane rows for each
image row. Copper plane pointers start one row apart; the display modulo skips
the other four plane rows. Actor drawing and background restoration each issue
one blit across all five planes, replacing five separate blits. Actor masks are
repeated per plane so the cookie-cut operation can run without CPU intervention.
The palette and simulation timing are unchanged.

On the PAL cycle-exact 512 KiB Chip / 512 KiB slow-RAM configuration, a short
movement sample recorded 151 presentations in 151 video frames and 181 simulation
ticks. This establishes 50 presentations/s for that sample, not a worst-case
frame-time guarantee or a full-opening result. Interactive feedback described
the prototype as almost smooth. All 52 actor orientations and their masks match
the converted previews; the interleaved background also reconstructs exactly.
The saved-background build uses 377,152 bytes of Chip RAM and 425,188 static bytes. Replicated
masks cost 59,904 more bytes than the earlier single-plane masks.

`tools/amiga_tiles.py` also exports a deduplicated native 16x16 tile dictionary
and row-major map through the prototype converter. Each five-plane tile is 160
bytes, ordered by scanline, plane, then big-endian word. Map entries are
big-endian 16-bit tile ids. `native-tiles.bin` and `native-map.bin` contain 394
tiles and 448 cells for this room, totalling 63,936 bytes. Reconstruction matches
all 114,688 indexed source pixels. The prototype initializes both display buffers by blitting these tiles.
Its full-room source bitmap has been removed. Four bounded BOB slots per buffer
retain the pixels beneath each actor; restoring in reverse drawing order also
handles overlapping actors. Camera movement still uses full-room display storage,
so exposed-strip streaming remains the next runtime step.

### Full-opening native tile assets

Every room/body variant exports an `AT06` `.atg` archive through
`tools/amiga_room_tiles.py`. Static background and foreground are flattened
offline; foreground coverage remains in a separate deduplicated mask dictionary.
Animation frames go into a separate `AA03` catalogue.

The 50-byte big-endian header is `4s9H7I`: magic, original pixel width/height,
map columns/rows, colour/mask tile counts, colour quad, mask quad and masked
cell counts, then byte offsets of the colour map, foreground map, colour quad
table, mask quad table, masked cell table, colour-bank offset table and
mask-bank offset table. A quad lists the four 8x8 tile ids of a 16x16 cell,
top-left first; mask quad 0 is the empty quad. A masked cell is a (colour quad,
mask quad) pair; masked cell 0 means nothing to draw. The colour map holds one
colour quad number per map cell, the foreground map one masked cell number (the
cell's static foreground), and each `AA03` animation frame one masked cell
number per cell. A foreground or animation number with bit 15 set names a
colour quad whose mask covers the whole cell: the renderer draws it as a plain
cell (one blit source instead of three) and paints nothing under it. The
renderer caches composed cells by these numbers, with one table read per lookup
and no hashing.

Each dictionary is partitioned into independent banks of up to 32 tiles,
stored as LZ4 or raw; each offset table contains bank-count + 1 big-endian
32-bit offsets, relative to the shared payload after the mask table. The
colour stream starts at zero; the mask stream starts at the end of the colour
stream. A partial final bank contains only its remaining tiles.

The A1200 runs the game at 50 ticks a second and draws a picture for every PAL
frame; the A500 runs 25 ticks and shows each picture for two frames. The build
takes the rate per machine (`MACHINE_TICK_HZ` in `tools/amiga_opening_assets.py`,
`AMIGA_FRAMES_PER_PICTURE`), and the animation repaint budget is per display
frame. Both machines use the straight rope (`mechanisms/rigidrope.c`).

The A1200 keeps the open room's whole static scenery as one picture in Chip RAM
(`src/platform/amiga/video/roomimage.c`), laid out like the display pages. It is
filled cell by cell at the room's first draw, while the screen is black, and
scrolling then copies whole stretches of a cell row with one blit instead of
composing and blitting each cell. The build sizes it for the largest room
(`AMIGA_ROOM_IMAGE_BYTES`); the A500 has no memory for it and composes cells.
While a picture waits for the page swap, the A500 composes the cells its
scroll paint will need, then the cells the next two pictures add if the
camera keeps moving as it just did, so a jump finds most new cells cached.

Colour tiles hold 8 scanlines with one byte per plane (four planes); mask tiles
hold 8 one-plane scanlines. `src/platform/amiga/video/tilearchive.c` validates
dimensions, layout, every map and quad id and every bank boundary before
exposing the archive.

A local host check ran the actual C decoder over all 4,533 banks in all 52
variants, reconstructed every static pixel and mask bit, checked output guards
and rejected short output buffers, invalid banks/cells, malformed archive
headers/maps/offsets and truncated files. Both the converter and runtime reader
build for the Amiga target. This does not yet establish a cycle-exact render
performance result.

The largest package is now 321,770 bytes, down from 501,280 bytes for the raw
AT01 layout. All 52 packages total 6,319,772 bytes. The largest combination of
native tiles, existing compressed sprites and compact metadata is 544,689 bytes
(room 14, sword variant), exceeding the current 448 KiB resource banks before
BOB/animation/staging reservations. Do not make the full packages resident and
claim that the memory budget is solved. Native sprite/animation storage and
resource placement must be designed together before full-opening integration.
The native conversion also emits `.ans` sprite metadata and `.asb`
compressed sprite blocks. These retain one canonical orientation per frame and
deduplicate identical referenced blocks through `tools/asset_resources.py`.
The existing C sprite decoder can restore the other orientation using its mirror
operation. All sprites, both orientations and all trim offsets in all 52 variants
match the original archives through the actual C decoder. The derived archives
remove 2,281,930 duplicate sprite bytes across the opening. The worst room/body set remains 544,689 bytes because its source sprite archive
already has no removable orientation copies. This step is not a solution to that
room's memory budget. The per-variant `native_static_sprite_bytes` value in
`native-layers.json` records the combined derived footprint without animations,
BOB backgrounds or staging memory.

The additional Z jump binding is present in both scenes. Lost held-arrow input
was reported to recover on release/repress; its cause remains unverified. The
input investigation is deferred at the user's request in favor of full-game
renderer work. Captured startup and the Z alternative are not a confirmed fix.

### Earlier prototype verification

Cycle-exact WinUAE checks used a PAL 68000 machine, OCS graphics, 512 KiB Chip
RAM, 512 KiB slow RAM and no fast RAM. A local scripted-input replay verified
movement in both directions, jumping, camera movement, sprite masking and
returning to the AROS shell after exit. No physical Amiga has been tested.

During the movement replay, 151 video frames contained 151 presentations and
181 simulation updates: nominally 50 presented frames/s and 59.93 simulation
updates/s. The simulation uses elapsed vertical blanks to preserve its 60 Hz
timing independently of presentation. Catch-up is bounded to five video frames;
the diagnostic block records any excess delay.

The first build occupies approximately 356 KiB of static memory, including
311 KiB of Chip RAM, before operating-system, stack and loader overhead.
`build/amiga/build.json` records the exact sizes for each build. These figures
and frame rates describe this single room, not the full opening or later content.

The display uses a 320x224 viewport over the 512x224 imported room. Artwork
retains its original pixel size. Five OCS bitplanes provide 32 palette slots;
conversion fits a shared RGB444 palette using perceptual Oklab distance with
a source-RGB fidelity term, without
resampling or dithering. Actor colours are weighted across the complete animation
sheet, and transparency uses its own mask instead of spending a colour slot.
The current room uses 27 background colours, compared with 15 in the first
prototype. Against the original room, RGB error fell from 10.77 to 6.07 RMSE
and Oklab error from 0.02510 to 0.01452, approximately 44% and 42% lower. Exact per-build
measurements are recorded in the asset report. Emulator captures confirmed pixel-exact background
scrolling against the converted preview, including non-word-aligned positions.

The prototype has no opening menus, audio, disk streaming or persistent saves.
The imported layers are flattened as in the existing one-room console prototype.
The synthetic patrol and portal are disabled; the original player is the only
rendered actor.

## Message box

The native opening shows dialogue and notifications in the GBA message box,
built offline from `assets/game/data/game/messagebox.psd` (window frame,
`yes_xbox_1`, `next_page`, the map object `01_background_color` fill and the
source font) by `tools/amiga_message_box.py`. Each room with dialogue pages gets
its own `assets/area<room>/messagebox.amb`: that room's frame templates (LZ4,
interleaved planes, exactly the region the copper shows, with their RGB444
palettes) and one-bit text masks per page, 1.2 to 4.6 KB. The executable holds
only the file sizes (`amiga_box_room_bytes`). `build.json` records the files
under `message_boxes`, and `tools/amiga_package.py` copies them into the HDF.

- **Loading.** `loadTileGraphics` reads the room's file after its graphics,
  while the screen is blank for the room load anyway, into the non-chip
  scratch after the sprites, or into Chip scratch when a room fills the other
  bank (room 18 with the sword). `check_native_budget` accounts for it. A
  room without a file, or a file that disagrees with the shared page counts,
  shows the plain box.
- **Decode memory.** A shown box needs 34,000 bytes of Chip RAM: the region
  (13,776), the decoded template (13,776), the composed text rows (5,208) and
  the text mask (1,240). They are lent by the end of the decoded sprite arena,
  which is 58 to 72 KB in every room, when a dialogue opens, and returned once
  neither copper list shows the box. The world stands still during a dialogue,
  so the smaller arena decodes almost nothing again. Nothing of the box is
  allocated at startup.
- **Separate region.** The copper shows the region on screen rows 134-215 at
  x=8. The scroll surface, the dirty cells and the bobs never touch it, and it
  is written once per page, not per frame.
- **Priority by copper split.** At row 134 the copper switches the bitplane
  pointers and modulos to the region and sets BPLCON1=0 and BPLCON2=0
  (playfield in front of the sprites, so the box covers the hardware-sprite
  player). At row 216 it restores the room pointers (including the scroll-ring
  wrap), modulos, fine scroll and BPLCON2=0x0024. The copper lists hold 272
  words, the most a list with the box needs.
- **Palette split.** COLOR01-15 get the box's own colours on two empty region
  rows above the frame, and the room palette comes back on transparent rows
  below it. The box keeps its original colours without taking entries from the
  room palette, which uses all 16. COLOR00 stays the room's colour 0.
- **Margins.** The region replaces the room's fetch for whole lines, so its
  margins (columns 0-7 and 312-319, the empty rows 134-135 and 212-215) show
  colour 0 where the GBA shows the room. Showing the room there would mean
  copying room pixels at the current fine scroll into the region every frame,
  and the palette loads need empty rows anyway: 15 colour moves plus the
  pointer moves take about a scan line, during which the colours are mixed.
- **Page turns.** The new page's text mask is decoded and combined with the
  template's text rows first. After the vertical blank only plain copies run,
  top row first, ahead of the beam: 5,208 bytes for a page turn, and for a
  template change the whole 13,776 bytes plus the 15 box colours patched into
  the shown copper list. No presentation shows an empty or half-written box
  (checked frame by frame in a cycle-exact capture).
- **Memory on Kickstart 1.3 with 512K Chip and 512K slow RAM.** The room data
  bank comes to 259,400 bytes (259,184 before the box) and the Chip bank to
  323,312 (323,376). To keep the room data bank, code that runs once per room
  or per page turn is compiled for size (`ROOM_CODE`, `BOX_CODE` in
  `opening_streamed.c`, `system.c` with `-Os`). `__attribute__((cold))` is not
  usable with this toolchain: the split `.text.unlikely` parts make the
  executable fail at startup.

## Implementation and build

- `src/platform/amiga/` owns OCS registers, copper lists, double buffering,
  masked blitter operations, joystick input and AmigaOS takeover/restoration.
- `tools/amiga_assets.py` starts from the lossless content importer and exports
  native bitplanes and masks. Shared gameplay and the bundled source snapshot
  are unchanged.
- `tools/build_amiga.py` produces `build/amiga/deceptus-amiga.exe`, an AmigaDOS
  Hunk executable, plus its ELF, map, converted previews and memory report.
- `tools/bootstrap_amiga.py` installs the pinned SDK locally. The implementation
  uses [Bartman's Amiga toolchain bundle 1.8.2](https://github.com/BartmanAbyss/vscode-amiga-debug/releases/tag/1.8.2),
  including its GCC 15.1.0, arithmetic support, elf2hunk and WinUAE. Their notices
  remain in the downloaded bundle.

For an explicit build:

```powershell
python tools/bootstrap_amiga.py
python tools/build_amiga.py
```

CMake also exposes an optional `amiga_poc` target after SDK setup. The normal
host, GBA, SNES and Mega Drive builds do not require the Amiga toolchain.

New verification harnesses, captures and generated files remain local under
`build/`; they are not part of the source publication.
