# Mega Drive opening and prototype

The experimental Mega Drive cartridge now runs the same 26-room opening as GBA
and SNES. The normal-input emulator route passes all 56 checkpoints through the
key and lever handle, solar seal, headtorch, graveyard rubies, Crypt return,
altar ruby use, sword acquisition and attack. It finishes with 29 health and
zero deaths, matching native progression and damage. This establishes the
opening workflow; later game content, sound and persistent saves remain unfinished.

Performance remains below target. The verified full replay used 70,675 display
frames for 17,884 simulation ticks, approximately 15.2 simulation updates/s at
NTSC timing, including loading and rendering. The retained one-room proof of concept has a
separate verified 600-updates/600-display-frames result; its 60 Hz measurement
does not describe the opening.

## Build and run

```powershell
python tools/bootstrap_smd.py --emulator
python tools/build_smd.py --scene tutorial
$env:DECEPTUS_PACING_LOCKED = "1"; python tools/build_smd.py --scene tutorial --output-dir build/smd-verify
python tools/verify_smd_opening.py --rom build/smd-verify/deceptus-tutorial.bin --assets-dir assets/generated/smd-opening
Remove-Item Env:DECEPTUS_PACING_LOCKED
python run_smd.py
```

`run_smd.py` selects the opening explicitly. Use `--scene prototype` for the
small, faster test. `--prepare` performs setup without opening a window;
`--build` rebuilds the selected scene. `--rom`, `--core`, `--sdk` and `--data`
select existing inputs. Existing cartridges do not require downloading a
compiler. The `.bin` cartridge also works in another Mega Drive emulator.
The project player uses Genesis Plus GX with a six-button controller.

The build setup currently targets Windows x64. SGDK 2.11 is pinned by archive
hash in `bootstrap_smd.py`; extraction uses 7-Zip or `py7zr`. SDK tools,
converted artwork and ROMs are ignored outputs.

| Keyboard | Opening action |
| --- | --- |
| Arrows | Move; Up interacts, Down bends |
| Z / Space | B: jump |
| X | C: jump or go back |
| C | A: sword attack |
| Q | X: confirm |
| E | Z: go back |
| Tab | Mode: inventory |
| Enter | Start: pause/menu |

The prototype retains its older controls, including R to restart.

## Original artwork and cartridge resources

The converter reads original RGB artwork and lossless collision/mechanism
imports from bundled `assets/game/data/` by default. Portable opening C declarations are prepared
from those imports. It never reads colour-reduced GBA or SNES pixels.
Every pixel keeps its authored size and position; no resampling or dithering is
used. The native bitmap font retains every ink pixel, cropping only the common
transparent top/bottom rows into two 8px tile rows.

Two RGB333 palette banks serve background and foreground tiles. Actor artwork
shares bank 2: black, thirteen fitted source colours and a reserved UI white.
Other mechanisms and enemies share bank 3 with fifteen opaque colours. These
palettes remain stable across animation frames. This palette reduction is a
visible console adaptation, separate from the lossless import.

The 26-room library includes 1,065 logical sprite frames, original trim offsets,
whole-piece occupancy and exact 8x8 quadrant masks. Sprite pieces retain the
Mega Drive's column-major tile order. A bounded cache streams original-size
background/foreground graphics, while sprite cache slots and scanline budgets
report explicit errors rather than silently discarding artwork.

The converted graphics occupy 3,551,778 bytes, including random-access RLE
offsets, inside a flat 4 MiB cartridge budget. A block's start is a 32-bit base
per group of up to 256 blocks plus a 16-bit offset within the group, which
halves the offset tables against plain 32-bit offsets. Raw source-derived target
binaries are retained beside compressed output for validation. Each 32-byte
world tile or 128-byte sprite piece is an independent byte-RLE block; map and
animation rows use four-byte cell-tuple RLE. The backend can read one cell
without decompressing a whole room. All 93,795 compressed blocks were checked
against their raw equivalents. Code, metadata and alignment consume additional
ROM space and are checked by the final linker/build.

The world cache has 1,152 logical slots. All static viewports and 285,137
individual animation/view cases were audited; simultaneous animation bounds
were also checked. The highest measured requirement is 1,085 patterns in the
Sewers. This covers tile capacity, not frame rate or hardware validation.

## Verification and profiling

The opening owns its bounded, direct presentation transfers and skips SGDK's
unused DMA queue allocation. It also skips SGDK's default font, which the
interface never uses: `VDP_init` unpacked it through a temporary heap buffer of
about 3 KB, nearly all the heap the static data leaves, so start-up failed as
soon as the static data grew by a few dozen bytes. The build compiles the SDK
translation units that make these calls (`sys.c`, `vdp.c`) separately without
LTO, so the linker wrappers for `DMA_init` and `VDP_loadFont` remain effective;
inlined or cloned calls would bypass them. The SDK files themselves remain
unchanged; actual cartridge startup is part of the opening replay.

`verify_smd_opening.py` compares the same ordinary inputs against desktop C and
the actual cartridge, including positions, inventory, flags, projectiles and
damage. It does not patch emulator RAM. Reports and screenshots are written to
`artifacts/smd-opening-check`. `--assets-dir` must point to the generated
metadata used for that cartridge.

```powershell
python tools/benchmark_smd_opening.py
```

The benchmark compiles separate stationary fixtures and uses 3,000 warm-up plus
1,200 sampled display frames. After sprite scanline-range optimization, measurements were:

| Scene | Simulation updates/s | Largest sampled work buckets |
| --- | ---: | --- |
| Cell | 49.7 | Sprite preparation 14.33% |
| Crypt | 19.55 | Sprite preparation 64.75% |
| Loop | 26.1 | Sprite preparation 41.83%; gameplay 7.92% |
| Altar | 16.75 | Background preparation 34.17%; sprites 19%; background commit 18.67% |

Remaining samples include VBlank waits and other work. These are display-boundary
phase samples from instrumented, warmed fixtures, not cycle-accurate profiles
or whole-route performance. The fixtures use compiled setup, leave production
sources and cartridges unchanged, and report their own ROM hashes and errors
in `artifacts/smd-benchmark`. The measured range-optimized results above are
retained in `artifacts/smd-benchmark-ranges`.

### Sprite and background preparation pass

A later pass removed per-presentation work without changing what is drawn or
simulated. Each request now indexes its resident pieces once instead of walking
its slot list for every piece, whole 16x16 pieces are written to the sprite
cache inline instead of through two seven-argument calls, and the fast budget
check only scans the lines sprites touched. The background hash deletes by
backward shift, so scrolling no longer leaves tombstones that forced a rehash
of every resident slot. An animated clip that steps to its next frame compares
both frames' rows side by side and only refreshes cells whose data changed,
and a refreshed cell whose pattern and attributes are already in the map keeps
its slot. The debug packet samples the heap's free size on room load instead
of walking the heap for every packet; the word keeps its meaning and position.

Measured on the same machine and emulator (Genesis Plus GX 1.7.4), default
pacing, `python tools/benchmark_smd_opening.py` (3,000 warm-up, 1,200 sampled
frames) and `python tools/capture_showcase.py smd` on the real route. CPU load
is the mean `SYS_getCPULoad` value per published packet, in percent of a frame:

| Scene | Updates/s before | Updates/s after | CPU load before | CPU load after |
| --- | ---: | ---: | ---: | ---: |
| Cell | 49.7 | 54.4 | 96.3 | 81.5 |
| Loop | 27.75 | 28.25 | 174.9 | 160.4 |
| Crypt | 24.2 | 27.2 | 214.8 | 186.3 |
| Altar | 16.85 | 23.2 | 302.0 | 223.0 |
| Route steps 127-134 (Main Hall to Altar) | 14.2 | 16.1 | | |
| Route steps 27-52 (Crossroads) | 14.6 | 16.8 | | |

The tick-locked cartridge (`DECEPTUS_PACING_LOCKED=1`) still passes all 56
checkpoints of `tools/verify_smd_opening.py`. The heap word in the packet is
72 bytes lower than before because the new caches live in work RAM.

The sampled phase buckets alias with the VBlank wait, so they show where the
CPU tends to be at a display boundary rather than how long each phase takes;
comparing `SYS_getCPULoad` and timing sections with the V counter gave a more
reliable picture. On the walk, background preparation is still the largest
cost (about two of the four display frames per presentation), mostly scroll
column and row loads and animated clips whose cells genuinely change; keeping
recently released clip patterns resident would avoid their re-decode and
upload. A per-row cursor for run-length cell lookups, and building with `-O2`
(15.2 route updates/s) or `-Os` (14.1), did not pay off; `-O3` stays.

### Resident background patterns and the sprite piece cost

A second pass followed the two leads above.

Background patterns whose last cell is released now stay in VRAM and in the
pattern hash. Their slots go to the back of a free ring and a pattern is only
evicted when its slot is taken again, so an animated clip that cycles back to a
frame, or a scroll that returns, finds its patterns resident instead of decoding
and uploading them again. Keeping up to all 1,151 slots hashed exposed the old
hash home (`pattern ^ pattern >> 5`): pattern numbers come in runs, and the runs
formed probe clusters long enough to make the Altar four times slower. A
Fibonacci hash (`pattern * 40503 >> 5`) keeps probes short. A clip cell that
changed with a frame step is taken from the row reader that found the change,
instead of resolving the cell again with a walk from the start of its run-length
row; a clip overlapped by a later enabled clip keeps the full lookup, because the
later clip wins there.

The sprite piece cost was measured by timing sections with the V counter
(`vtimer * 262` plus the remapped line), calibrated against a 10,000-cycle
`dbra` loop that read back as 10,100 to 10,600 cycles. In the Crypt fixture the
request emitter took about 100,000 cycles per presentation for 48 objects and 11
requests. No single step dominated: partial pieces cost about 1,800 cycles each
through `smdObjQuads` and one or two `smdObjPiece` calls with seven stacked
arguments; building and clearing the per-request link index about 700 cycles
per request; the hardware entries of whole pieces were cheap. The rest was loop
bookkeeping: byte counters re-extended for every index, globals re-read per
piece, and values spilled to the stack because the exact-budget path, slot
misses and the split path were all inlined into one loop. The fast-budget
emitter now has its own loop with word counters and a local object count,
enters the line budget once per row of whole pieces, and splits partial pieces
inline (`smdObjSplit`, covered by `tests/test_smd_sprite_runtime.py`). The
exact-budget pass, `smdObjQuads` and `smdObjSlotFor` stay out of line. The
emitter dropped to about 76,000 cycles in the Crypt. A fit over the Crypt and
Loop fixtures still puts the cost at roughly 1,000 cycles per piece plus 2,600
per request, and the shared appearance visit adds 7,000 to 25,000 cycles per
presentation; further gains need a different data layout, such as per-frame
lists of opaque pieces from the converter, rather than tuning this loop.

Same machine, emulator and commands as above; the walk is
`python tools/capture_showcase.py smd --first-step 127 --last-step 134`, the
first room is `--route docs/media/showcase-route.json --first-step 2
--last-step 5`:

| Scene | Updates/s before | Updates/s after | CPU load before | CPU load after |
| --- | ---: | ---: | ---: | ---: |
| Cell | 54.4 | 54.55 | 81.5 | 78.9 |
| Loop | 28.25 | 28.35 | 160.4 | 151.5 |
| Crypt | 27.2 | 28.3 | 186.3 | 165.4 |
| Altar | 23.2 | 25.75 | 223.0 | 185.7 |
| Route steps 127-134 (Main Hall to Altar), presentations/s | 16.1 | 22.3 | | |
| First room, route steps 2-5, presentations/s | 32.8 | 34.1 | | |

The tick-locked cartridge still passes all 56 checkpoints of
`python deceptus.py verify smd`.

Tried and dropped: clearing only the touched lines of the sprite line budget
instead of the whole 676-byte union made no measurable difference; replacing
the global read-modify-writes of whole pieces alone, without the loop split,
saved almost nothing, which is what pointed at loop bookkeeping instead. In the
stationary fixtures the Loop and Cell are now bound by the shared appearance
visit and by commit and preload overhead of 10,000 to 15,000 cycles each that
is present even when nothing is uploaded; that fixed cost is the next thing to
measure.

A third pass measured that fixed cost. Most of it was bookkeeping that scanned
every entry to find nothing. Testing one background map row by its dirty bit
(`1U << (row & 15)` on a word picked by `row >> 4`) took about 150 cycles,
and both the DMA byte count at the end of `smdBackgroundPrepare` and
`smdBackgroundCommit` tested all 64 rows of the two planes, so each spent close
to 10,000 cycles on a still screen. Both now walk only the set bits of the
dirty words. `smdSpritesMeasure` and `smdSpritesPreload` each scanned the 64
sprite slots for pending tiles (about 4,500 cycles each). A count of pending
slots now replaces the measure scan and lets the preload stop as soon as nothing
is left. The `held = used` copy in `smdSpritesCommit` handles four slots per
pass. In the Cell, background prepare dropped from 11,200 to 2,400 cycles,
background commit from about 13,600 to well under one V-counter line, and
sprite commit from 6,200 to 4,200. The Cell's remaining preload cost of about
10,000 cycles is real work: one presentation in five uploads two to ten sprite
pieces that were evicted from the 64-slot cache. Same commands as above:

| Scene | Updates/s before | Updates/s after | CPU load before | CPU load after |
| --- | ---: | ---: | ---: | ---: |
| Cell | 54.55 | 57.45 | 78.9 | 56.8 |
| Loop | 28.35 | 28.5 | 151.5 | 130.2 |
| Crypt | 28.3 | 28.35 | 165.4 | 138.4 |
| Altar | 25.75 | 26.5 | 185.7 | 163.1 |
| First room, route steps 2-5, presentations/s | 34.1 | 36.4 | | |

`python deceptus.py verify smd` still verifies the whole route.

### Game speed

The simulation runs at 60 ticks per second on every target; a presentation that
takes longer than a display frame catches up with up to three ticks
(`SMD_PACING_MAX_TICKS`, as on the SNES and the Amiga). The cartridge used one,
so the game ran at its frame rate: 29.9 ticks/s at 29.9 presentations/s in the
first room (route steps 2-5). With three it runs 37.1 ticks/s at 22.4
presentations/s. Catching up cannot reach full speed while a presentation takes
two or three display frames; the measurements below show where they go.

### Where a presentation goes, room by room

Timing every part of the loop with the V counter (as above, `vtimer * 262` plus
the remapped line, summed per room on the tick-locked route) showed that a tick
costs about 45 scan lines on average, a sixth of a display frame, not a whole
one. Most rooms spend 400 to 840 lines per presentation: background preparation
135 to 420 (loading the cells a scroll brings in), sprite preparation 50 to 200,
the transfers after vblank 100 to 270, and the tick 40 to 160. Room 22 was the
exception at about 2,000 lines: its 22-node grab rope cost 1,100 lines per tick
and its rope pieces another 350 in sprite preparation.

Two causes in the tick were plain waste. gcc compiles even a 16x16 product into
a call to `__mulsi3` and a division into `__divsi3`, so the shared engine now
uses the 68000 primitives in `src/platform/m68k/platform_arith.h` (`mulu`,
`muls`, `divs`, shared with the Amiga), including `arithMulU16` for the cell
lookup. And room 22's rope never went to sleep, because its box collider counted
as a moving solid; box colliders only stop moveable boxes, so the rope now sleeps
when nobody holds it. Together: tick time over the route -25%, room 22's tick
1,111 to 607 lines, route 56,972 to 54,152 display frames.

A cell load cost about 3,400 cycles: half fetching the cell (walking its
run-length row from the start, past the clips), half storing it in the pattern
cache. A new window row is now read in one pass over its run-length row
(`loadRow`); rows a clip covers keep the per-cell lookup, and cells are stored
in the same order, so the cache state is unchanged. Route: 53,068 to 50,325
display frames.

Room 22's grab rope is capped at six segments, as on the Amiga
(`SMD_ROPE_SEGMENTS` in `tools/smd_opening_assets.py`, the same mechanism as the
SNES's three): every segment costs the rope solve two square roots, a division
and collision checks per tick. The route replays unchanged with the shorter
chain; route 50,325 to 48,669 display frames.

Twelve segments later replaced the six (on the Amiga too): a rope with fewer
than twelve nodes never comes to rest. Its long links keep a 1/16 px rounding
cycle going, so it never counts as settled and runs its full solve every tick for
good. Twelve nodes rest within seconds of being let go and then cost nothing.

A scroll column was still loaded cell by cell, each walking its run-length row
from the start. Each window row now keeps a cursor at the left and at the right
edge column (`SmdRowCursor`), so the next column is one step on; a column left of
the cursor's run starts it again. `loadRow` also reads the rows a clip touches,
and rows that reach past the room's edge, in one pass, taking only the covered
cells through the clip lookup. `smdDecodeBlock` copies with plain pointer loops
and checks bounds once per run; sprite piece uploads after vblank fell by about
a third. Background tile uploads did not: their cost is the number of new tiles
a scroll brings in, and uploading them with CPU writes instead of one DMA each
changed nothing. The background state (resident patterns and both plane maps)
is identical at every one of the route's 18,244 pictures, and the decoder gives
the same bytes for all 90,719 blocks of the generated data. Route (with the
music added since) 53,275 to 51,136 display frames.

### Scroll loads, tile unpacking and the sprite line budget

Timing every stage on the tick-locked route showed a scroll column costing about 580 scan
lines, about 10 lines (4,900 cycles) per cell, although finding the cell and its pattern is
little work. The time went into bookkeeping per cell: the column's checks repeated for every
cell, a call per cell for the pattern cache and the release, and 32-bit address arithmetic
around each. A new edge column (`loadEdgeColumn`) now makes the checks once, reads a cell
that lies in the cursor's run in place and finds a resident pattern with an inline probe
(`acquireCell`); a new row steps over whole runs to the window instead of one cell at a
time and marks its dirty range once; the leaving column and row clear their map entries in
one loop each. Cells are stored and released in the same order as before.

Unpacking a 32-byte background tile took about 4,100 cycles, a 128-byte sprite piece about
7,500: gcc's loop spent its time on per-run bookkeeping. The byte runs are now unpacked by a
68000 loop (`unpackByteRuns` in `graphics_io.c`) at about 22 cycles per byte. It gives the same
bytes as the C loop for all 89,632 tile and sprite piece blocks of the opening.

The sprite line budget walked every line the sprites cover, up to about 9,000 cycles. A scene
with at most 20 objects and 40 slivers in all cannot exceed the per-line limits, so the walk now
only runs for busier scenes.

Busy scan lines per picture over the route (one display frame is 262 lines; 1 tick per picture):

| Stage | Before | After |
| --- | ---: | ---: |
| Background preparation | 175 | 106 |
| Sprite preparation | 131 | 118 |
| Background commit | 68 | 50 |
| Sprite piece uploads | 35 | 24 |
| Game tick | 54 | 53 |

Display frames per picture on the tick-locked route, by room (fewer is faster; 3 or less keeps
full game speed with three catch-up ticks):

| Room | Before | After |
| --- | ---: | ---: |
| 0 Cell | 1.57 | 1.34 |
| 1 Lower Cells | 2.06 | 1.74 |
| 2 Crossroads | 2.34 | 1.86 |
| 3 Upper Cells | 1.82 | 1.48 |
| 4 Cellar | 1.90 | 1.63 |
| 5 Guards' Office | 1.75 | 1.51 |
| 6 Main Hall | 2.35 | 1.98 |
| 7 Altar | 3.53 | 2.96 |
| 8 Clockwork Antechamber | 2.84 | 2.24 |
| 9 Loop | 2.76 | 2.18 |
| 10 Sewers | 2.97 | 2.47 |
| 11 Fool's Ledge | 2.29 | 1.78 |
| 13 Sealed Cells | 2.44 | 2.01 |
| 14 Flooded Chamber | 2.32 | 1.83 |
| 15 Rift Engine | 1.89 | 1.43 |
| 18 Reading Room | 2.05 | 1.55 |
| 19 Skull Room | 2.45 | 2.09 |
| 20 Cannon Fodder | 2.64 | 2.12 |
| 21 Graveyard | 1.93 | 1.62 |
| 22 Mausoleum | 2.83 | 2.53 |
| 23 Old Graves | 1.94 | 1.56 |
| 24 Owl Shrine | 2.29 | 1.82 |
| 25 Crypt | 2.57 | 2.32 |

The whole tick-locked route took 38,115 display frames instead of 47,377. On the ordinary
cartridge the first room (README clip, route steps 2-5) runs 57.6 ticks and 37.7 pictures per
second (96% game speed), up from 49.6 and 27.0. The Altar (its animated background), the
Mausoleum (its rope and rope sprites), the Sewers and the Crypt remain the slowest rooms.

For every one of the route's 18,241 simulation states the untorn picture and the background
state (resident patterns, both plane maps, the hardware sprite table) are the same as before.

### The song player

The song is stepped in a line interrupt once a display frame, and it took about 26 scan lines
of every frame in the rooms that play music (rooms 0 to 20): 16 in the C song player, 8 in
turning its output into the Z80 driver's requests, mostly a 32-bit library division per channel,
and 2 in copying them. That time lands in whichever stage runs at that line. The Mega Drive now
builds the Amiga's 68000 song player (`src/platform/m68k/audio/song.S`, which leaves every field
of the player as `song.c` does) and divides with the 68000's own instruction (`arithDivU32U16`).
The interrupt now takes about 19 lines a frame. After 9,000 frames of the song the player's state
is the same as with the C player, and the route's pictures and game states are unchanged.

### Tile writes and repeated clip rows

A new background tile or sprite piece went to video memory with one DMA each, and setting up a
DMA cost about 800 cycles, more than the 68000 needs to write the tile's eight long words to the
data port itself. `smdWriteTiles` (in `graphics_io.c`) now writes them directly. An animated
background clip that steps also skips a row whose encoded bytes repeat the previous frame. The
Altar, whose two clips change every picture and send about ten new tiles each time, gains most:
2.89 to 2.77 display frames per picture.

Estimated game speed per room, from the measured cost of every picture of the tick-locked route
(at most three catch-up ticks per picture), before the work of December 30 and now:

| Room | Before | Now |
| --- | ---: | ---: |
| 0 Cell | 98.9% | 100.0% |
| 1 Lower Cells | 92.0% | 99.2% |
| 2 Crossroads | 86.4% | 98.6% |
| 3 Upper Cells | 98.0% | 100.0% |
| 4 Cellar | 96.1% | 100.0% |
| 5 Guards' Office | 97.6% | 99.5% |
| 6 Main Hall | 85.1% | 95.4% |
| 7 Altar | 70.1% | 88.4% |
| 8 Clockwork Antechamber | 80.3% | 97.3% |
| 9 Loop | 82.7% | 97.3% |
| 10 Sewers | 78.9% | 92.3% |
| 11 Fool's Ledge | 87.8% | 99.0% |
| 13 Sealed Cells | 85.8% | 98.0% |
| 14 Flooded Chamber | 86.5% | 97.4% |
| 15 Rift Engine | 96.4% | 100.0% |
| 18 Reading Room | 94.2% | 100.0% |
| 19 Skull Room | 88.0% | 98.3% |
| 20 Cannon Fodder | 83.3% | 96.4% |
| 21 Graveyard | 98.2% | 100.0% |
| 22 Mausoleum | 70.0% | 76.4% |
| 23 Old Graves | 95.7% | 99.9% |
| 24 Owl Shrine | 91.5% | 99.9% |
| 25 Crypt | 83.1% | 92.1% |

The "Now" column includes the fixed tile slots, the tile cache hash, the kept rope pieces, the
lighter music interrupt and the player frames from ROM described in the next sections. The first picture after a room load is left
out of the estimate: it redraws the whole background while the screen is black (up to 20 display
frames), and the game does not catch up on that time. Over the whole route the estimate went from
about 85% to about 95%. The first room (README clip, `tools/capture_showcase.py smd --route
docs/media/showcase-route.json`) runs 59.8 ticks and 43.5 pictures per second on the real
cartridge, up from 58.8 and 39.7. The same build played with normal input, leaving out the black
room loads, gives 99.2% game speed in the first room, 97.2% in the Lower Cells and 86.8% in the
Crossroads (96.7%, 95.0% and 84.1% before). Played that way the route goes wrong in the
Crossroads: its catch-up ticks put the player a few pixels off, and he takes the door back to the
first room, so the whole route can only be measured tick-locked. The Mausoleum (its rope and rope sprites), the
Altar, the Sewers and the Crypt remain the slowest rooms.

A 68000 loop for placing a sprite's whole pieces was tried and left out: those pieces were already
cheap in C, and the route did not get faster.

### Fixed tile slots for the Altar's waterfall

The Altar's 3 by 12 cell clip changes about 18 of its 36 tiles every picture, and almost every new
tile was a pattern the cache had already thrown out, so each one was hashed, given a slot and
unpacked from the room's packed patterns. The converter now picks clips like this one (at least 16
changed cells per step, at most 64 cells, at most 32 KB of tiles) and stores their tiles unpacked
in ROM with a table of which tile each cell shows in each frame (`fixed_clip_tiles` in
`tools/smd_opening_assets.py`). On the Mega Drive each cell of such a clip gets a pattern number of
its own, so it keeps one video memory slot, and a step only rewrites the changed tiles from ROM
(`refreshFixedClipRow` and `clipTile` in `background.c`). The map entry only changes when the
cell's flip or palette does. The Altar went from 2.77 to 2.49 display frames per picture; the
pictures are the same.

Only the Altar has such a clip. The long water surfaces in the Main Hall and the Sewers change
80 to 115 cells per step, but with a slot per cell they would need more slots than video memory
has (sharing slots between cells with the same tile sequence saves only about a third). The
Altar's 16 by 16 clip has 64 KB of tiles, more than the ROM has left (about 62 KB).

### A sparser tile cache hash

The background tile cache finds a pattern's video memory slot through a hash table. It held 2048
entries of pattern and slot side by side for up to 1408 slots, so it was more than two thirds
full: a lookup of a resident pattern walked about two entries, a pattern that was not resident
about six, and removing an evicted pattern shifted a long run of entries back. The table now holds
only slot numbers (a slot's pattern is already in `resident`), so the same 8 KB give 4096
entries, a third full. A pattern the scroll loader already found missing goes straight to a free
slot instead of being searched for again (`acquireMissing` in `background.c`). Background
preparation went from about 103 to 90 scan lines per picture over the route, and every scrolling
room gained one to two points. RAM has about 4 KB left, so the table cannot grow further.

### Kept rope pieces

Drawing a grab rope finds a point along it for every piece, about 2,000 cycles per piece, and the
Mausoleum's rope has about 15 pieces. In close to half of the pictures where it shows, the rope
hangs still. The Mega Drive now keeps the pieces of the last rope it drew together with the rope
points they came from (`smdRopeSprites` in `opening_sprites.h`); while the points are unchanged it
reuses them and only moves them with the camera. The Mausoleum went from 2.47 to 2.38 display
frames per picture with the same pictures. Its game speed does not change: the late pictures are
the ones where the rope swings, and those still pay for the rope's motion (about 135 scan lines a
tick) and for finding every piece. Finding the pieces by stepping along each link, as the SNES
does, saved only 15%, because most pieces start a new link and need their divisions anyway.

### A lighter music interrupt

Once a frame the music interrupt steps the song and then works out what each of the four sound
channels plays. It divided every channel's frequency into a playback step and scaled its volume
every frame, and it stopped the sound CPU every frame to copy the result over. Each channel now
keeps the last frequency and volume and what they gave, and the sound CPU is only stopped when a
channel's request changed (`applySong` and `audioLine` in `audio/audio.c`). The interrupt's own
work outside the song player went from about 5.2 to 4.4 scan lines a frame. The song player itself
takes about 9 lines a frame: about 5 for working out the four channels' output, 2 for reading new
rows and 1.5 for effects. It is shared with the Amiga, so it stays as it is for now.

### Player frames from ROM and faster unpacking

Every sprite piece that is not yet in video memory is unpacked from ROM and sent during the
vertical blank. The player's 26 basic frames make up half or more of those pieces in every room,
so they are now also kept unpacked in ROM (20 KB, `smd_sprite_raw` from
`tools/smd_opening_assets.py`) and sent with a plain copy. The unpacker (`unpackByteRuns` in
`video/graphics_io.c`) also fills long repeated runs four bytes at a time; most of a sprite piece
is transparent, about 110 of its 128 bytes are such runs. Over the route the display frames per
picture went from 1.87 to 1.81 with the same pictures.

The other sprites cannot all be kept unpacked: they would need about 1.4 MB more ROM. The Crypt's
nine collapsing platforms alone have about 640 different pieces (82 KB), more than the ROM has
left (about 42 KB after the player frames).
Part of them is kept unpacked since; see "Crumbling platform frames from ROM" below.

### Where the game tick goes

The game's own work per picture is 40 to 80 scan lines in most rooms (the Mausoleum's rope makes
it 140). Timed per part: the player's movement and collision take 17 to 20 lines a picture in
every room, of which sideways movement is about half; mechanisms take up to 26 (the Crypt's
collapsing platforms) and enemies up to 27 (Cannon Fodder). No single part stands out: each
mechanism or enemy costs a few hundred cycles a tick, spread over overlap tests, timers and
collision. This code is shared with the other four systems, so it stays as it is until one part
clearly pays for a change.

### Scroll loads in assembler

A real profile of the route (stage timers in a local speed-report build) showed that in every slow
room most of a picture goes to the background, not to the mechanisms: preparing it takes 250 to 650
scan lines a picture and sending it 100 to 330, against 50 to 120 for the game tick. Nearly all of
the preparation is scrolling. Each step of the window loads a new column or row of cells on both
planes, about 350 lines a step, and a moving camera makes one or two steps a picture. The compiled
C spent about 1,000 cycles a cell, most of it moving values between registers and the stack.

The two loops that load a new column and a new row now run in 68000 assembler
(`video/scroll_cells.S`). They look each cell's pattern up in the tile cache exactly as before, and
the rare cases (a row reader that has to walk its row, a pattern that is not in video memory, an
animated cell) call the same C code, so the cache picks the same slots and the pictures are the
same (0 differences over the 18,241 pictures of the tick-locked route).

Real game speed (`python tools/speed_report.py --system smd`), before and after:

| Room | Before | After |
| --- | ---: | ---: |
| 2 Crossroads | 84.0% | 87.2% |
| 6 Main Hall | 81.7% | 82.8% |
| 7 Altar | 76.1% | 77.2% |
| 8 Clockwork Antechamber | 76.4% | 81.9% |
| 9 Loop | 78.8% | 82.5% |
| 10 Sewers | 70.3% | 72.9% |
| 11 Fool's Ledge | 85.2% | 87.2% |
| 13 Sealed Cells | 83.4% | 86.5% |
| 14 Flooded Chamber | 85.7% | 89.2% |
| 19 Skull Room | 89.9% | 92.0% |
| 20 Cannon Fodder | 80.1% | 83.7% |
| 22 Mausoleum | 69.3% | 70.8% |
| 24 Owl Shrine | 87.1% | 89.8% |
| 25 Crypt | 81.9% | 83.9% |
| Whole route | 84.2% | 86.5% |

### Ticks while waiting for the vertical blank

A picture can only be sent to video memory in the vertical blank, so once it is prepared the 68000
waited for the blank: 110 to 160 scan lines a picture on average in the slow rooms, and a whole
display frame when the preparation ended just after a blank had begun. The game ticks of the next
picture do not touch video memory, so they now run in that wait (`runAheadTicks` in `opening.c`):
as many as the pacing gives the next picture for certain (one more display frame than this
picture has taken so far, at most three), and only while the longest recent tick fits before the
blank with 24 lines to spare. The next picture then runs only the ticks still owed. The game keeps
real time: no tick runs before the pacing owes it to the next picture. A room change that a tick
ahead starts waits until the current picture has been sent, and the new room's first picture
follows as before.

Tick-locked builds keep one tick per picture (their route replay changes the buttons between
ticks), so the locked pictures are unchanged (0 differences over 18,241 pictures). The speed
report replays the route's buttons tick by tick with the ticks ahead running and reaches all 56
checkpoints with the expected rooms, health, inventory and flags.

Real game speed (`python tools/speed_report.py --system smd`), after the assembler scroll loads
and after this change:

| Room | Before | After |
| --- | ---: | ---: |
| 2 Crossroads | 87.2% | 89.6% |
| 6 Main Hall | 82.8% | 85.4% |
| 7 Altar | 77.2% | 78.9% |
| 8 Clockwork Antechamber | 81.9% | 85.6% |
| 9 Loop | 82.5% | 86.0% |
| 10 Sewers | 72.9% | 76.4% |
| 11 Fool's Ledge | 87.2% | 88.7% |
| 13 Sealed Cells | 86.5% | 89.2% |
| 14 Flooded Chamber | 89.2% | 91.0% |
| 19 Skull Room | 92.0% | 93.4% |
| 20 Cannon Fodder | 83.7% | 87.0% |
| 22 Mausoleum | 70.8% | 71.1% |
| 24 Owl Shrine | 89.8% | 92.0% |
| 25 Crypt | 83.9% | 87.3% |
| Whole route | 86.5% | 88.6% |

The Mausoleum gains least: its rope makes a tick cost about 130 lines, which rarely fits.

### Unpacking straight into video memory

Background tiles and sprite pieces are stored as byte runs. Each one was unpacked into a buffer in
RAM and then copied to video memory, about 8.7 scan lines per background tile. They are now
unpacked straight to the video data port, a word at a time (`smdUnpackTiles` in
`video/graphics_io.c`), with the same checks on the runs; the two RAM buffers are gone. Pictures
unchanged (0 differences over 18,241 pictures); the route went from 88.6% to 89.2% real game speed
(`python tools/speed_report.py --system smd`), with every slow room up by 0.5 to 1.2 points.

### Rope solve in assembler

While the Mausoleum's rope swings, its solve ran about 1,300 cycles per link, twice per tick, and
measuring the rope took a square root per link more. Most of that was the square root. The solve and
the measure now run in 68000 assembler (`src/platform/m68k/grabrope_solve.S`, switched on with
`PLATFORM_GRAB_ROPE_SOLVE` in `tools/build_smd.py`; the other systems keep the C). The root starts
from the link's length at the last measure, since a link changes little from one tick to the next.
A guess more than a few steps off first takes one Newton step, then the root steps to the exact
result by adding odd numbers to the square. Guesses still too far off and values outside 16-bit
products go to the same C helpers as before, so the results stay exact: on the cartridge, every
solve along the route and 3,000 random ropes gave the same positions and lengths as the C version.
Pictures unchanged (0 differences over 18,241 pictures). The Mausoleum went from 71.1% to 81.0% real
game speed, the route from 89.2% to 90.0%.

### Rope pieces in one pass

While the rope swings, its pieces are found again for every picture. The shared drawing finds each
point along the rope with a walk, a product and a division per coordinate, about 2,000 cycles per
point. The Amiga already found the same pieces in one pass along the rope. That pass now lives in
`src/platform/m68k/ropepieces.c` and both 68000 systems use it; the Mega Drive keeps the pieces in
world pixels, so they no longer need the camera they were found for. Pictures unchanged (0
differences over 18,241 pictures), the Amiga still completes the route. The Mausoleum went from
81.0% to 82.0%, the route from 90.0% to 90.1%.

### Changed clip cells listed by the converter

When an animated clip steps to its next frame, the Mega Drive compared both frames row by row,
reading every cell of both, about 3,500 cycles per row. The Altar pays this every picture: its
3x12 clip changes about 18 of its 36 cells per step, its 9x9 clip about 4 of 81. The converter now
lists, for every frame, the cells that differ from the frame before (`clip_changes` in
`tools/smd_opening_assets.py`), and `refreshChangedCells` in `video/background.c` visits only those.
The lists cost about 6 KB of ROM (34 KB left). Only small lists are kept: the wide water clips of the
Main Hall and the Sewers change a fifth of their cells per step, and lists for them gained nothing
measurable for another 14 KB. Pictures unchanged (0 differences over 18,241 pictures). The Altar went
from 79.6% to 82.3%, the route from 90.1% to 90.2%.

### Room tiles packed by rows

The slow pictures are the ones where a scroll brings in a burst of new background tiles: a late
picture in the Altar unpacks about 40. Each tile took about 5 scan lines to unpack from its byte
runs, one step per byte. The converter now packs room tiles by rows instead (`Writer.tile_rows` in
`tools/smd_opening_assets.py`): a 16-bit word tells, for each of the tile's 8 rows, whether it
repeats the row above, is empty, or follows as 4 new bytes. Unpacking is one test and one long
move per row (`unpackTileRowsToPort` in `video/graphics_io.c`). The packing is also smaller: the
room tiles take about 89 KB less ROM, so about 124 KB of the 4 MB cartridge are now free. Sprite
pieces keep their byte runs, which suit their long transparent stretches. Pictures unchanged (0
differences over 18,241 pictures). Every room got faster; the slow ones (`python
tools/speed_report.py --system smd`):

| Room | Before | After |
| --- | ---: | ---: |
| 6 Main Hall | 86.5% | 89.8% |
| 7 Altar | 82.3% | 84.3% |
| 8 Clockwork Antechamber | 86.2% | 89.5% |
| 9 Loop | 86.7% | 90.5% |
| 10 Sewers | 77.4% | 80.0% |
| 20 Cannon Fodder | 88.2% | 90.1% |
| 22 Mausoleum | 81.9% | 83.5% |
| 25 Crypt | 87.5% | 88.6% |
| Whole route | 90.2% | 92.1% |

Loading the tiles of the next column or row ahead of the camera while a picture waits for the blank
was tried first and dropped: that waiting time already runs the next picture's first ticks, so the
prefetch only took over about a tenth of the misses and the route got slower (89.7%).

### Clip columns and rows in segments

A new column or row that an animated clip touches was loaded cell by cell in C, about ten times
slower than the assembler loops for the other cells. In the Sewers, two columns in five cross a
water clip. Now only the clip's own cells take the per-cell path; the cells above, below or beside
the clip still go through the assembler loops (`loadEdgeColumn` and `loadRow` in
`video/background.c`). The cells are still loaded in the same order, so the cache hands out the same
slots. Pictures unchanged (0 differences over 18,241 pictures).

| Room | Before | After |
| --- | ---: | ---: |
| 6 Main Hall | 89.8% | 90.7% |
| 7 Altar | 84.3% | 86.0% |
| 10 Sewers | 80.0% | 83.4% |
| Whole route | 92.1% | 92.5% |

### Free tile slots taken in assembler

A late picture in the Main Hall needs about 40 tiles the cache does not hold. For each, the cache
takes the oldest free slot, removes that slot's old tile from the hash (moving later entries back
into the gap), finds the new tile's place in the hash and owes the tile an upload. The compiled C
spent most of its time converting 16-bit slot numbers into addresses. This now runs in 68000
assembler (`acquireMissing` in `video/scroll_cells.S`), called straight from the scroll loops and,
through `smdTileAcquireMissing`, from `video/background.c`. The assembler finds the cache's fields
through offsets that the build takes from the compiler (`video/backgroundlayout.c`, the same way
`songlayout.c` serves the Amiga's song player), so a change to the structure in `video/background_work.h`
cannot leave it reading the wrong field. It takes the same slots in the same order. Pictures
unchanged (0 differences over 18,241 pictures).

| Room | Before | After |
| --- | ---: | ---: |
| 6 Main Hall | 90.7% | 91.5% |
| 7 Altar | 86.0% | 87.6% |
| 9 Loop | 90.3% | 91.8% |
| 10 Sewers | 83.4% | 86.1% |
| 11 Fool's Ledge | 93.1% | 95.5% |
| 20 Cannon Fodder | 89.9% | 91.1% |
| Whole route | 92.5% | 93.5% |

### Room tiles sent in assembler

Even packed by rows, a room tile still cost about 1,000 cycles to send: the call, its checks, the
video address worked out with long shifts, and two lookups of where the tile's data starts. Skipping
the sending altogether (a test only, with wrong pictures) would have made the route 2.7 points
faster, so it was still one of the largest costs of the slow pictures. The commit now sends all room
tiles of the upload list in one assembler loop (`smdUploadRoomTiles` in `video/tile_upload.S`),
with its values in registers and the 8 rows unrolled, about 450 cycles a tile. The clips' tiles,
which come from elsewhere, are left at the front of the list for the C loop in `video/background.c`;
a full reload still goes through that loop too. Pictures unchanged (0 differences over 18,241
pictures).

| Room | Before | After |
| --- | ---: | ---: |
| 6 Main Hall | 91.5% | 95.2% |
| 7 Altar | 87.6% | 90.4% |
| 9 Loop | 91.8% | 94.9% |
| 10 Sewers | 86.1% | 89.0% |
| 20 Cannon Fodder | 91.1% | 92.8% |
| 22 Mausoleum | 84.4% | 85.9% |
| Whole route | 93.5% | 95.2% |

### Rope links as one sprite request

Switching the Mausoleum's rope sprites off (a test only) made that room 8.5 points faster: 4.8 for
sending the links and 3.7 for finding them. The rope's 30 links each went through the general
sprite path as a request of its own, with its emitter call, its request and its pass over the
resource's pieces. The kept links are now added as one request for the whole run (`smdRopeLinksAdd`
and `smdObjEmitRopeLinks` in `video/opening_sprites.h`). Each link is still one 16x16 piece with the
same slot, the same place in the sprite list and the same line budget, links off screen are left
out as before, and a run too long for the new table, or the exact-budget pass, takes the old path.
Pictures unchanged (0 differences over 18,241 pictures). The Mausoleum went from 85.9% to 87.1%;
other rooms stay within measurement noise.

### Sprite pieces packed by rows

Switching off the sending of new sprite pieces to video memory (a test only) made the Crypt 6.8
points faster and Cannon Fodder 2.9: their enemies bring new animation frames all the time, and each
16x16 piece was unpacked from byte runs, one step per byte. Sprite pieces now use the same row
codes as the room tiles (`Writer.tile_rows` in `tools/smd_opening_assets.py`, four tiles to a
piece; `unpackTileRowsToPort` in `video/graphics_io.c` runs on to the end of the piece). They take
about 18 KB more ROM than the byte runs did, which leaves about 106 KB free. Pictures unchanged (0
differences over 18,241 pictures).

| Room | Before | After |
| --- | ---: | ---: |
| 6 Main Hall | 95.2% | 95.9% |
| 20 Cannon Fodder | 92.8% | 93.6% |
| 25 Crypt | 89.3% | 91.6% |
| Whole route | 95.2% | 95.5% |

### The song read from a traced stream

Running the song player took about 9.6 scan lines of every frame; switching it off (a test only)
made the route 0.9 points faster. The Mega Drive no longer runs the player. The build runs the
shared player (`src/audio/song.c`) on the build machine, tick by tick, until its whole state
repeats, and writes what its four outputs (sample start, frequency, volume) and the tempo do on
each tick as a byte stream (`tools/song_streams.py`, with `tools/song_trace.c`; it needs `clang`,
as the GBA build does). The first pass through the song mostly plays the same ticks as the loop
that follows, so it points into the loop for those runs. The line interrupt now only reads the
changes of the ticks due (`audio/songstream.c`). The rest of the interrupt is unchanged, and the
Amiga keeps its 68000 player.

The outputs are the player's, tick for tick: the build plays the stream back against the trace
over the first pass and two loops and stops if a tick differs, and on the cartridge a test build
ran the 68000 player (`song.S`, which the Mega Drive used until now) and the stream side by side
for 24,000 ticks, the first pass and almost four loops, with no difference in any output. So the
sound chip gets the same requests every frame. The stream takes about 38 KB of ROM (about 77 KB
stay free) and the player's state in RAM shrinks from the full player to a few pointers and the
four outputs. Pictures unchanged (0 differences over 18,241 pictures).

| Room | Before | After |
| --- | ---: | ---: |
| 2 Crossroads | 97.1% | 97.8% |
| 6 Main Hall | 95.2% | 95.8% |
| 7 Altar | 89.5% | 91.1% |
| 8 Clockwork Antechamber | 93.0% | 95.3% |
| 9 Loop | 95.2% | 96.2% |
| 10 Sewers | 89.3% | 90.8% |
| 20 Cannon Fodder | 93.4% | 94.8% |
| Whole route | 95.4% | 96.1% |

### Map rows written by the 68000

Each changed row of a background map went to video memory with its own DMA. Setting one up, with
the sound CPU's bus hand-over around it, costs about as much as the 68000 writing a whole window
row itself, and a stepping clip changes many short rows. The rows are now written straight to the
data port (`smdWriteWords` in `video/graphics_io.c`, from `smdBackgroundCommit`), two cells to a
write; the one column per plane keeps its DMA. Pictures unchanged (0 differences over 18,241
pictures). A small gain: the Altar went from 91.1% to 91.9%, the Main Hall from 95.8% to 95.6%
within noise, and the route from 96.1% to 96.2%.

### Rope pieces found in assembler

Finding where the Mausoleum rope's pieces go cost about 3.7 points in that room whenever the rope
moved (measured by running the search with its result thrown away). Taking the two divisions per
point out in a test gained only 0.8 of that: on the 68000 one 16-bit divide is about as cheap as a
reciprocal multiply with its correction, so replacing it does not pay. The rest was the compiled
C's 32-bit index and sign work and a call per piece to find its image. The search now runs in 68000
assembler (`src/platform/m68k/ropepieces_find.S`), with the point, the node walk and the piece in
registers, and reads each piece's image from a table of the short directions, filled once from
`ropeLinkAngle` (`ropePiecesInit` in `ropepieces.c`). A point whose numbers leave the 16-bit divide
hands the rope to the C, which stays as the reference. The Amiga keeps the C.

The pieces are the same: on the route, all 100 searches gave the C's pieces, and 3,000 random ropes
(long and zero links, steep and reversed links, short last pieces, the C fallback) matched piece for
piece. Pictures unchanged (0 differences over 18,241 pictures). The Mausoleum went from 87.1% to
89.0%, the route from 96.2% to 96.4%.

## Sprite frames placed from a kept shape

Turning the sprite requests into hardware sprites cost 8.6 points in the Crypt and 5.5 in the
Sewers. For every request, each 16x16 piece of the frame was looked up in the tile slots, tested
against the screen edges and written as one or two hardware sprites. Between pictures most
requests show a frame that was just shown, only at another position.

The last eight frames placed (by frame and flip) now keep their hardware sprites relative to the
request's position, with their rows for the sprite-per-line budget. A request of a kept frame
copies them with its position added. At a screen edge, the sprites the piece loop would skip are
left out and the rest enter the budget one by one. A frame is kept only when it was placed wholly
on screen, and it is dropped as soon as one of its tile slots is given to another piece, so the
kept sprites always point at the right tiles. On the route, most requests are
placed this way (`smdObjEmitRequestShaped` in `src/platform/smd/video/opening_sprites.h`).

Work memory is nearly full: the library's heap and the stack live in what the game leaves free, and
a first version with 16 larger shapes left no room and the cartridge did not start. The shapes
therefore store offsets as bytes and take 736 bytes; about 650 bytes stay free.

Keeping sent frames longer in video memory does not help. The Crypt's frames need about 270 pieces
over the room, more than three times the 80 sprite slots, so most frames cannot stay. Reusing the
slot shown longest ago instead of the next free one made the Crypt drop from 91.4% to 81.1%:
animations that cycle through more frames than fit lose each frame just before it comes back.
Loading a room's frames at room start does not fit either.

Pictures unchanged (0 differences over 18,241 pictures).

| Room | Before | After |
| --- | ---: | ---: |
| 6 Main Hall | 95.6% | 96.4% |
| 7 Altar | 91.9% | 92.1% |
| 8 Clockwork Antechamber | 95.7% | 96.0% |
| 9 Loop | 96.4% | 97.3% |
| 10 Sewers | 90.9% | 92.7% |
| 13 Sealed Cells | 97.6% | 98.5% |
| 20 Cannon Fodder | 95.0% | 95.8% |
| 22 Mausoleum | 89.0% | 90.0% |
| 25 Crypt | 91.4% | 92.4% |
| Whole route | 96.4% | 96.9% |

### Crumbling platform frames from ROM

In the Crypt, about two thirds of the sprite pieces sent to video memory belong to the crumbling
platforms. Their 152 frames share almost no pieces, so nearly every piece they show is sent anew
and had to be unpacked first. Switching these uploads off made the Crypt 3.6 points faster, and
sending them with a plain copy instead of unpacking 2.4 points.

The converter (`compile_sprites` in `tools/smd_opening_assets.py`) now keeps the platform's first
frames unpacked, up to 40 KB of pieces (`UNPACKED_COLLAPSE_BYTES`, 69 of the 152 frames). Each
piece is stored once: `smd_sprite_raw_map` gives the place of each of a frame's pieces in
`smd_sprite_raw`, which also removes repeated pieces from the player's frames. Frames kept
unpacked no longer carry a packed copy, so the ROM grows by only about 7 KB (about 62 KB left).
The other frames are unpacked as before. A frame is sent by copy when `smd_sprite_raw_pieces` has
a place for it (`smdSpritesPreload` in `video/opening_sprites.h`).

These 69 frames already give the whole gain measured with every platform piece sent by copy.
Pictures unchanged (0 differences over 18,241 pictures), no extra RAM.

| Room | Before | After |
| --- | ---: | ---: |
| 25 Crypt | 92.5% | 94.9% |
| Whole route | 96.8% | 96.9% |

A larger background tile cache was measured again per room, with the sprite slots the Altar and the
Sewers never use at once (at most 31 of 80 in a picture): 64 or 128 more tiles changed these rooms by
less than half a point (Altar 92.1 to 91.8, Sewers 92.6 to 93.0), so the split stays as it is.

### Rope lengths measured once per picture

In the Mausoleum's slow pictures (over 3 frames), the swinging ropes' game ticks took about 250
scan lines: the solve 176, moving the nodes 32 and measuring the rope 33. The measure works out each
node's distance along the rope, one square root per link, after every tick. Only drawing the rope
reads those distances, and a picture runs two to four ticks.

With the 68000 solve (`PLATFORM_GRAB_ROPE_SOLVE`), a tick now only marks a moved rope's lengths as
owed (`lengths_owed` in include/deceptus/grabrope.h). `grabRopesMeasureOwed`
(src/engine/mechanisms/grabropemotion.c) measures them once before the picture is drawn
(src/platform/smd/opening.c). The positions, and so the game, do not depend on the lengths. The
other ports are unchanged.

Pictures unchanged (0 differences over 18,241 pictures), no extra RAM.

| Room | Before | After |
| --- | ---: | ---: |
| 22 Mausoleum | 90.2% | 91.2% |
| Whole route | 96.9% | 97.1% |

The rope's sprites already go straight to the sprite list as one request (see "Rope links as one
sprite request" above), the idea the SNES took over in its #212. In slow pictures the rope has
moved, so its pieces must be found again each time; keeping pieces for more ropes would not help.

## Retained small prototype

```powershell
python tools/build_smd.py --scene prototype
python tools/verify_smd.py
python run_smd.py --scene prototype
```

The POC imports the original 512x224 catacombs crop, shown at 1:1 in a 320x224
view. It preloads 1,644 of 1,664 logical tile slots using three background
palettes and one actor palette. `verify_smd.py` compares every observed update
against desktop C for movement, collision, jumps, scrolling, pause, restart and
checkpoint/portal return. Its idle sample records 600 simulation updates over
600 NTSC display frames, and all 1,010 post-boot display frames in the test have
one game-loop update. This smaller result remains distinct from the opening.
