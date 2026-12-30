# Engine architecture

The engine is a growing portable C90 runtime with a Deceptus game layer and
separate hardware backends. Its interfaces are not a frozen general-purpose
engine ABI. GBA is the first complete-game target; the SNES opening exercises
shared code under a very different compiler and resource budget.

## Code boundaries

| Area | Responsibility |
| --- | --- |
| `include/deceptus/engine.h` and component headers | Reusable simulation state, collision, entities, mechanisms, animation and event contracts |
| `include/deceptus/game.h`, `campaign.h`, `adventure.h`, `enemies.h` | Game controller, campaign, story/inventory and enemy contracts |
| `src/engine/world.c` | Grid collision, dynamic blockers, one-way floors and body clearance |
| `src/engine/entities.c`, `events.c` | Bounded entity allocation and transient event queues |
| `src/game/enemies.c`, `enemies/` | Deceptus enemy behaviors, projectile rules and source-script dispatch |
| `src/engine/player/playerwater.c` | Source atmosphere water detection, swim motion and source-frame timing |
| `src/engine/player/playerrope.c` | Airborne rope grab, attachment, swing control and release/grace state |
| `src/engine/mechanisms/`, `logic.c` | Original-named mechanism modules, bounded state/queues and compiled actions |
| `src/game/adventure.c` | Inventory transactions, interaction conditions, dialogue/menu modes, portals and room state |
| `src/game/deceptus.c`, `campaign.c` | Player/game rules and the curated preview campaign |
| `src/game/weapons/playersword.c` | Source sword timing, hit bounds and supported blob damage |
| `src/game/player/playeranimation.c` | Shared source sword pose and frame selection for every backend |
| `src/game/items/itemheadtorch.c` | Game-owned headtorch equipment rules |
| `src/platform/gba/` | Registers, input, DMA, tile residency, OAM, menus, UI and cartridge startup |
| `src/platform/snes/` | SNES/PVSnesLib world cache, OBJ staging, input and opening frontend |
| `src/platform/smd/` | SGDK POC video/input, tile layout and private C header adapters |
| `src/platform/amiga/` | OCS bitplanes, blitter, copper, input and system takeover/restoration |
| `src/platform/dos/` | VGA 256-colour drawing, keyboard, timer, room loading and Sound Blaster audio (DJGPP) |
| `src/platform/host/` | Native preview bridge |
| `tools/` | Offline authoritative-content import, conversion, compilation and verification |

Console registers and SDK headers belong only in platform code. There is no
runtime SFML, Lua interpreter, heap allocation or floating-point simulation.
The GBA uses a small freestanding runtime rather than a host C library.
Public C functions use the `deceptus` prefix and camelCase; constants use
`DECEPTUS_`, types use CamelCase, and headers live in
`include/deceptus/`. Names of external emulator protocols retain their upstream API.
Newer interfaces such as `include/arith.h` use neutral names without the project
prefix.

## Platform folders

Each `src/platform/<platform>/` keeps its entry points (`main.c`, `opening.c`) and
`platform_arith.h` at the top, and the rest by concern:

- `system/`: start-up, runtime support, interrupts, input, coprocessors (SA-1).
- `video/`: background, sprites, user interface and their caches.
- `audio/`: song and cue playback, mixers and sound drivers.
- `mechanisms/`: a platform's own presentation of one mechanism, named like the
  shared file it belongs to (the SNES storm next to `src/game/thunderstorm.c`).

A platform has only the folders it needs. Includes between them are relative to
the including file.

## Platform specializations

Shared code is the reference behaviour on every platform and never names a CPU
or console. A platform specializes it without `#if` blocks in shared files, in
two ways:

- **Arithmetic primitives** (`include/arith.h`): `arithSquareU16`,
  `arithMulS16`, `arithMulU16`, `arithDivS32U16` and `arithRootU32`, each with an exact
  contract and a portable reference in `src/engine/arith.c`. A platform that
  defines `PLATFORM_ARITH` provides `platform_arith.h` in its own source folder,
  which its build puts on the include path: the Amiga and the Mega Drive share
  the 68000 one in `src/platform/m68k`, which maps them to inline `mulu`, `muls`
  and `divs` where those are exact, the SNES maps them to 65816 routines in
  `engine_math.asm`. Other platforms use the reference.
- **Platform content limits** in the platform's tooling, such as re-timed
  animation clips on the Amiga or the SNES grab rope cap
  (`SNES_ROPE_SEGMENTS`). These change behaviour on purpose, so the platform's
  reference changes with them: its native replay is built from the same
  converted content, and the route may replace individual steps for that
  platform (`platform_steps` in `opening-route.json`). A limit stays with its
  platform; other targets export their own content.

Each specialization is checked against the reference: the primitives by tests
that compare them with the `*Reference` functions over broad input ranges (on
the SNES a test build runs this comparison on the console), and every platform
by its tick-exact route replay.

Game-specific story callbacks, inventory rules, equipment choices and enemy
behaviors belong in `src/game/` or the imported game content. The engine library
contains reusable simulation services and links independently of the game
library. Backends translate game presentation into hardware operations; they do
not decide when rubies are acquired, when the ground collapses or when a sword
becomes available.

`src/game/enemies.c` includes its private enemy modules as one translation unit,
matching the mechanism build pattern. Compile that entry rather than its private
fragments separately. This preserves existing compiler optimization and bounded
runtime behavior while making ownership explicit.

Enemies that only walk or float (rats, blobs, orbs) rest while they are more than
384 pixels across or 288 pixels up or down from the player: farther than the
largest console screen (320 x 224) can show, wherever the camera stands. The area
is the same on every console, so where an enemy is never depends on the screen
size. Shooters (cannons, arrow traps, frogs) keep their rhythm everywhere, and
their projectiles fly on wherever they are. This deviates from the source, which
updates every enemy in the room; a 16-bit CPU cannot afford that in the bigger
rooms.

## Streamed room content

`DeceptusAdventureInitWithRoomProvider` accepts a caller-owned room loader. The
adventure chooses the destination using its content-defined portals; a platform
loader only supplies that room's resources. Cartridge builds retain the existing
static room tables and `deceptusAdventureInit` entry point. A streamed campaign
may omit its static room-pointer table. Returned room storage, including its
collision bytes and referenced arrays, must remain valid until the next load.
A failed load halts the adventure with a content error before arrival placement.
Restarting the adventure retains the provider and its context.

`tools/room_content.py` exports `DRM1` files from the same lossless collision grid
used by `world_export.py`. `src/game/roomcontent.c` decodes explicit big-endian
fields into caller-owned arrays; it never casts file bytes to C structures.
It validates the exact file length, dimensions, capacities and target/path
ranges. Ordinary mechanism/enemy initialization still checks semantic content.
The collision grid points into the resident file bytes instead of a second copy.
Enemy definitions keep this codec in the game library, independent of the engine.

The opening needs at most 16,522 bytes for one simulation file, 16 mechanisms,
12 target links, five enemies and six path points. These are measured content
requirements, not new global engine limits. Local checks compare all 26 decoded
rooms to the static definitions and replay the entire opening with one reusable
room slot; newly created verification artifacts remain outside version control.

## Shared game presentation

`src/game/appearance.c` visits original-source sprite appearances for the player,
equipment, enemies, mechanisms and grab ropes. It owns pose/attachment choices
and emits logical family/frame coordinates. Backends map those families to their
converted graphics, cull offscreen requests and enforce their existing bounded
hardware queues. The visitor adds no intermediate frame buffer or heap storage.
Sprites emitted earlier are drawn in front of later ones. Mechanisms the source
draws above the player's depth (z over 20, `MECHANISM_IN_FRONT`: levers, wooden
planks, crushers, spike balls, spike layers) are emitted before the player and the
rest after him; the GBA renderer keeps the same order. The Amiga player is one
hardware sprite in front of the whole playfield, so its renderer clears his pixels
under the static foreground tile masks and under the masks of the bobs emitted
before him. Grab ropes are emitted as pieces between points along the rope, the
knot piece from the anchor and then 8px links, each picked from 17 pre-turned
images by its direction (`src/game/ropelink.c`, no trigonometry).
A rope wholly off screen emits nothing. Ropes start hanging at rest (each link
stretched by half the room's gravity per node below it), so an untouched rope
settles within a few ticks instead of bouncing for seconds after the room loads.
While the inventory is open the visitor emits only the selected item's picture
(`itemicon.h`, from the source `inventory_items.png`). The Mega Drive gives it the
sprite priority bit, the SNES clears its menu layer's priority under it and turns
the room's layers off while the menu is open, and the Amiga draws it after the
menu. The GBA keeps its pre-rendered inventory screens.
SNES and Mega Drive consume this path; it is also available to the Amiga opening.
GBA still has its existing renderer, with shared sword pose and equipment rules.

## Mechanism source correspondence

Keep the original engine's vocabulary and recognizable file names when porting.
The reusable C versions live under `src/engine/mechanisms/`; their original C++
counterparts live under `deceptus_engine/src/game/mechanisms/`.

| Original file | C module | Responsibility |
| --- | --- | --- |
| `gamemechanism.cpp` | `gamemechanism.c` | Binding/validation, source-id lookup, event queue, enable requests, update coordination |
| `lever.cpp` | `lever.c` | Handle restriction, animation/cooldown, linked-target transaction |
| `onoffblock.cpp` | `onoffblock.c` | Initial visibility/collision state, inversion and collision query |
| `spikeblock.cpp` | `spikeblock.c` | Initial frame and damaging animation frames |
| `collapsingplatform.cpp` | `collapsingplatform.c` | Foot contact, collapse, respawn and collision |
| `checkpoint.cpp` | `checkpoint.c` | One-shot reached notification |
| `checkpoint.cpp` (clock) | `checkpointclock.c` | Clock image: waiting, activation once reached, ticking loop; hidden and raised clocks |
| `sensorrect.cpp` | `sensorrect.c` | Enter/leave notifications |
| `damagerect.cpp` | `damagerect.c` | Contact damage notification |
| `blockingrect.cpp` | `blockingrect.c` | Common dynamic-solid query for supported blocker families |
| `door.cpp` | `door.c` | Reusable-key opening, source frame timing, cooldown and collision |
| `destructibleblockingrect.cpp` | `destructibleblockingrect.c` | Sword damage, destruction animation and persistent removed blockers |
| `extra.cpp` (health extras) | `extra.c` | Heart animation loop, taken on touch, taken state saved with the room |
| `rope.cpp`, `grabrope.cpp` | `grabrope.c` | Bounded chain constraints, static/dynamic collision, cached arc lengths and render-point queries |

`switchanimation.c` holds the shared on/off/spike animation queue implementation.
Its frame rules come from the original families, not a new visual design.
The mapping describes responsibility, not a claim that every feature of each
original C++ class has been ported.

`src/engine/mechanisms.c` is a small unity-build entry that includes the private
modules. Build this entry, not the individual implementation files as separate
objects. This intentionally preserves static cross-family inlining, the existing
GBA IWRAM placement and the SNES compiler's optimization scope. CMake lists the
private modules as header-only sources for IDE navigation. The public API stays
in `include/deceptus/mechanisms.h`; no virtual dispatch, heap objects or additional
per-instance state are introduced by the source split. Mechanism definitions
are immutable imported data; mutable instances live in the caller-owned
`DeceptusMechanismSet`. Source ids link levers, interactions and saved room
state to those instances. Collision queries and logical visual state are shared;
the backend selects console graphics without implementing mechanism rules.

Binding also builds a fixed spatial index for solid mechanism candidates. Two
arrays of 32 bitsets cover 64px columns and rows; a query intersects their masks
before checking the original collision rules. Enabled, timed and destroyed
states remain live checks. Unusual or out-of-range rectangles conservatively
retain all relevant candidates. The index belongs to the caller-owned set and
allocates no memory; changing definition bounds or kinds requires reinitializing
the set. This optimization serves every backend and contains no story rules.

Binding and timing configuration also list the mechanisms the per-tick update has
work for, in index order: kinds with a tick of their own or a reaction to the
player, and anything carrying an interval or animation timing. The rest would only
record whether the player overlaps them, which only checkpoints and sensors read.
A switch whose only work is its animation is passed while it is settled. A mask of
the kinds a room holds lets the clock, crusher and floor-spike ticks return at once
in rooms without them. Both lists change no behaviour; they spare the 16-bit CPUs
a visit per mechanism and tick.

Spikes rest whenever they can. A run of consecutive spike blocks is one list entry,
and floor spikes keep the index range of their tiles. Each family also keeps the
rectangle it covers (floor spikes: the part that hurts). While no spike of a family
animates, waits for a queued switch or runs an interval timer, and the player is
outside that rectangle, the family costs one rectangle test per tick. A switch sets
them moving again; the next tick that finds them all resting lets them rest.

Use matching source basenames for future enemy ports, such as `blob_2.c` for
`blob_2.lua`. Keep source object ids, properties and state meanings. The C90,
fixed-point and fixed-capacity constraints can change representation, but should
not obscure the original engine concepts.

## Simulation and memory

Positions are signed 12.4 fixed point in room-local coordinates. Large authored
world coordinates are converted to a room origin plus local position; rooms
must remain below 2048px per axis. Collision uses an 8px grid and bounded dynamic
rectangles instead of Box2D. Slopes and many complex physical mechanisms still
need explicit treatment.

### Simulation timing

The simulation states its rates in real time (milliseconds, sub-pixels per
second, sub-pixels per second squared) and each platform builds it for one tick
rate, `DECEPTUS_TICK_HZ` in `deceptus/tickrate.h`: 60 unless the build sets it,
25 on the A500 and 50 on the A1200. The content tools convert the room data for the same rate
(`docs/CONTENT_PIPELINE.md`); at 60 Hz every value is the one the simulation was
tuned with. The game speed is independent of how fast a backend draws.
`deceptus/pacing.h` turns the display frames that passed
since the previous presentation into the number of ticks to run, also on 50 Hz
PAL displays (1.2 ticks per frame on average). It is the console counterpart of
the original engine's fixed time step (`FixedTimeStep` in `src/game/physics`).

```c
deceptusPacingInit(&pacing, 60, 2);             /* display rate, most ticks per presentation */
ticks = deceptusPacingTicks(&pacing, frames);   /* display frames since the last presentation */
while (ticks)
{
   --ticks;
   if (deceptusAdventureTick(&adventure, buttons))
   {
      /* room changed: load it, deceptusPacingReset, count the load as one frame */
      break;
   }
}
```

Time beyond the per-presentation limit is discarded rather than banked, and a
room load is not made up for. Below `60 / max_ticks` presentations per second
the game slows down instead. Each backend sets the limit for its renderer: every
extra tick is extra camera travel for the next presentation to stream, and a
limit set too high pushes incremental background streaming into heavier updates
until every presentation hits the limit. Catching up only pays where a tick is
cheap next to a presentation. Under Genesis Plus GX, walking in the first room
with a limit of five dropped the Mega Drive from 26-38 to 2.5-3.5 presentations
per second. A limit of two still helped there (20-37 presentations, 37-59 ticks
per second), but in the Crossroads it fell from 14.6 to 6.0 presentations and
from 14.6 to 11.9 ticks per second, and the SNES dropped to 2.2 presentations
per second. Both ran one tick per presentation until their renderers became
faster; their opening builds now catch up with up to three ticks, and the
SNES holds every picture for two display frames so the rhythm stays even.

| Backend | Display frames from | Limit |
| --- | --- | ---: |
| GBA | timer 2 at F/64, 4389 counts per frame | 2 |
| SNES | `snes_vblank_count`, 50 or 60 Hz from `snes_50hz` | 3 (prototype 1) |
| Mega Drive | SGDK `vtimer`, 50 or 60 Hz from `IS_PAL_SYSTEM` | 3 (prototype 1) |
| Amiga | vertical blank count, 50 Hz PAL or 60 Hz NTSC per machine | 4 on the A500 (in 25 Hz ticks), 3 on the A1200 |

On a 50 Hz display a presentation every two frames covers 2.4 ticks, so drawn at
the latest tick the scene moves two ticks on some presentations and three on
others: the camera stutters although the game keeps its speed.
`deceptus/renderblend.h` draws between ticks instead. Before every tick the
backend captures the camera and entity positions; around drawing,
`renderBlendBegin` moves them to the moment the picture goes up
(`pacingTickFraction`), and `renderBlendEnd` restores the tick's own values bit
for bit, so the simulation never sees a drawn position. The Amiga uses it
together with an even picture rhythm (see [AMIGA.md](AMIGA.md)); displays whose
frames fall on tick boundaries gain nothing from it.

Input is sampled once per presentation and applied to all of its ticks; button
edges are detected against the previous tick, so a press still fires once. The
emulator route verifiers replay ordinary inputs tick for tick and need one tick
per presentation: build the cartridge they check with `DECEPTUS_PACING_LOCKED=1`
in the environment, which every build script passes on as
`-DDECEPTUS_PACING_LOCKED`.

Callers own all state. Entity, projectile, mechanism, event and draw queues have
fixed capacities. Content generation rejects unsupported features and resource
limits instead of inventing successful behavior. `deceptus_engine.content_error`
exposes runtime resource failures for debugging.

Crouching uses an 18px body instead of the standing 30px body and checks headroom
before standing. Crawling remains a separate skill. One-way drop-through has a
short bounded collision exemption. These rules are shared C; imported native
player frames supply the presentation.

## Adventure state

`deceptus_adventure` wraps the campaign/engine and stores inventory counts,
progression flags, active dialogue/page, menu selection, portal cooldown and
per-room mechanism snapshots. Current capacities are thirty-two rooms (twenty-six imported) and sixteen
inventory slots, including reserved item zero. Progression is in-memory only.

Interactions refer to source identities and bounded rectangles. Required and
forbidden flags select available actions. Item consumption, item grant and
handle installation are validated before committing the transaction. Fitting
a handle consumes the interaction input so it cannot also operate the lever on
the same press.

Persistent source bindings reapply the headtorch tunnel, released sword cage and
graveyard sinkhole state when entering a room. Ruby insertion consumes the gems
immediately; a bounded 27-tick timer releases the linked cage rectangles. Leaving
and returning during this delay preserves its remaining time. Sword ownership
persists across rooms; its animation and enemy damage state reset with the room.

Horizontal portals use the original authored entrance rectangles and arrival
positions. An exit stays shut while a closed wall or door stands in it: cutting
the map into rooms can put an exit inside a wall such as the dark tunnel's.
Room changes save and restore mechanism state and keep inventory and
flags. They do not preserve every enemy, projectile or arbitrary Lua global.
Dialogue and menu modes stop the normal adventure simulation. The title's
background has a separate presentation clock so it can keep rotating.

## Music

The consoles play tracked modules in place of the original's recorded tracks
(`assets/music`, public domain or CC0; the README there lists them).
`tools/music_assets.py` maps each original track to a module and converts it with
`tools/song_assets.py` into `assets/generated/music/songs.c`: XM patterns keep their
own cell packing, samples become signed 8-bit with ping-pong loops unrolled, and
instruments keep their key maps and volume envelopes. Console songs have at most
four channels, the Amiga's Paula hardware channels.

The shared player (`include/deceptus/song.h`, `src/audio/song.c`) follows
FastTracker 2's tick rules with linear frequencies and its effect memories, and
leaves out panning: the consoles play in mono. It only decides what each channel
plays after a tick (sample, start offset, frequency in 1/256 Hz, volume); a
platform turns that into sound. `songAdvance` steps the song for one display frame
at the display's real rate, so a platform calls it from a timer or scanline
interrupt and the music keeps time however long the game takes for a frame.
The converter interpolates each volume envelope once, into a curve of one value
per tick up to its last point (`SongEnvelope.curve`), so the player looks the value
up instead of dividing on every tick; it rejects envelopes whose ticks do not
ascend below 32768. Only a point left behind by another instrument's envelope still
needs the division, with the `arith.h` primitives. The player looks a channel's
frequency up only when its period changes, and the Amiga driver keeps each
channel's Paula period until the song changes its frequency.

The Amiga builds the player from `src/platform/amiga/audio/song.S`, a 68000
assembler version of `song.c` that leaves every field of the player as the C does;
`song.c` stays the reference. FastTracker 2's constants and tables
(`src/audio/songrules.h`) and the frequency table (`src/audio/songfrequencies.h`)
are plain `#define` lists both include, and `tools/build_amiga_opening.py` writes
the structure offsets the assembler uses (`songlayout.h`) from
`src/platform/amiga/audio/songlayout.c`, as the compiler lays out `song.h`.
Unlike a tracker, the player never stops: past the last order, or where the last order
jumps to itself to hold a fading ending, the song starts over at its restart order
with its starting volume and tempo.

Which track plays follows the original (`include/deceptus/music.h`,
`src/game/music.c`): the title and the pause menus play the menu track, a level its
default track, and entering a level's music zone switches to the zone's track for
good. After a death the level starts again with the zone's track only when the last
checkpoint reached is one of the zone's, as the original's `trackForCheckpoint`
decides. `tools/level_music.py` reads the zones from the level scripts'
`music_zones.configure` calls without running them; a level without one, the
graveyard, is silent. The platform follows `DeceptusAdventure.music.track` and
starts a new track from its beginning, without the original's one-second crossfade.

The GBA mixes four voices into Direct Sound A at 10,512 Hz, exactly 176 samples
per 280,896-cycle frame, from a VCOUNT interrupt at line 100, outside the vblank
the video commit needs. DMA 1 feeds the FIFO from two frame buffers; the inner
loop (`src/platform/gba/audio/mixer.s`) runs as ARM code from IWRAM and adds 16 samples
at a time into an IWRAM chunk. It costs about 20 of the frame's 228 scan lines.
Compared with libopenmpt rendering the same module, the GBA's recorded output
follows its loudness (correlation 0.98) and has the same dominant pitch in 83% of
50 ms windows; the rest is the 8-bit, 10.5 kHz output.

## Sound effects

The game asks for sounds through cues (`include/deceptus/soundcue.h`), one per
sound file of the original: the jump lift-off and landing, footsteps, hurt, the
checkpoint's spawn sound, item pick-ups, lever inserts and message boxes. After
each simulation tick the adventure queues the cues of the engine's events
(`src/game/soundcue.c`), and an action queues its own, since the engine clears its
events when the next tick starts. Footsteps alternate feet and sound on the
room's surface, stone or grass, as `level.json` and `config/footsteps.json` give
it. The platform plays and empties the queue once per frame.

`tools/sound_assets.py` maps each cue to its file and volume (the footsteps'
volumes are `footsteps.json`'s) and converts a platform's bank: decoded with the
`soundfile` package, mixed to mono, resampled to the platform's rate, signed
8-bit, with the trailing silence trimmed. The GBA plays cues on two more voices of
its mixer at its own 10,512 Hz, a new cue taking the voice started longest ago.

The SNES plays both on its SPC700 with PVSnesLib's snesmod, which runs the song
by itself, so it keeps time like the others. snesmod reads Impulse Tracker
modules: `tools/it_writer.py` writes each song as IT (instrument mode, with the
XM key maps, volume envelopes and fadeout; effects mapped to their IT
counterparts) and the cues as a module of one sample each at 8 kHz, the first
module of the soundbank, whose samples snesmod loads as its effects. `smconv`
packs them into a soundbank in ROM bank 40, which both cartridges map at
`$e8` and keep for it. libopenmpt renders the IT conversion like the XM
(loudness correlation 0.985); recorded from the SNES, the music follows it
with a correlation of 0.86 at the same pitch, the rest being snesmod's BRR
samples at 32 kHz. snesmod adds 0.16% to the SNES route's display frames.

The Amiga plays the song on Paula's four channels from its vertical blank
interrupt (`src/platform/amiga/audio/audio.c`), at the PAL rate of 49.92 Hz. Song and
cue samples sit in chip RAM. A channel restarts over three blanks, as Paula needs:
its DMA stops while the start registers are written, starts on the next blank, and
the blank after that writes the loop, or a silent word, for Paula to repeat. Cues
play at 8 kHz (period 443) on the fourth channel, which the song gets back when the
cue ends. While a room loads the system owns the machine; the music plays on: an
exec interrupt server steps the song then, and the hand-overs between the game and
the system leave the audio channels' DMA running.

The Mega Drive has no sample channels with a pitch of their own, and pre-rendering
every note a song plays would not fit the cartridge (some 700 KB for the stand-in
song). So its Z80 runs a small mixer of its own (`src/platform/smd/audio/audio_driver.s80`,
assembled with SGDK's sjasm by `tools/build_smd.py`) that plays four channels of
signed 8-bit samples at any pitch through the YM2612's DAC. It mixes each channel
in passes of 64 samples into a 256-byte ring, so that one switch of the Z80's bank
window serves a whole pass; the converters pad every sample with the values such a
pass may read past its end. YM2612 timer A paces the DAC at 5,327 Hz (NTSC), which
the mixing loops poll every four samples. A horizontal interrupt at line 150 steps
the song once a frame (`src/platform/smd/audio/audio.c`) and copies the channels'
changed fields into the driver's table in one short hold of the Z80 bus, since the
Z80 and the DAC stop while the 68000 holds it. The Z80 also stops when it reads
the cartridge while the 68000's DMA owns the bus, so the game announces its video
transfers before each vertical blank, and the Z80's vertical blank interrupt then
only plays the ring until they are done. Cues play at the DAC's rate on the fourth
channel, which the song gets back when the cue ends. Recorded from Genesis Plus
GX and compared with libopenmpt below 2.6 kHz, the music follows the loudness
with a correlation of 0.94, has the same dominant pitch in 77% of 50 ms windows,
and its pitch lies within 0.25%.

## Rendering


The engine emits logical frame/draw information. Platform code translates it
into hardware objects and palette/tile references. Source sprite sizes remain
unchanged; a smaller display reveals less of the room.

The GBA tutorial uses separate background and foreground planes around the
player, plus a UI plane. A reference-counted tile cache adds/removes only the
incoming/outgoing rows and columns during ordinary scrolling. Dirty animated
rectangles update separately. Initial loads or large camera jumps rebuild the
visible window. See `GBA.md` for address ranges and target constraints.

UI is baked offline from the original PSD layers and bitmap font. Small text
uses the authored 13px bitmap; headings use integer nearest-neighbour copies.
The title uses an affine hardware background and sine lookup table, not a
software 3D renderer. Water spring motion is also baked offline and played as
bounded tile clips.

## Adding another backend

Keep gameplay rules and source identities in shared code, then implement the
new platform's input, graphics/resource layout, audio and save adapters. Reuse
the lossless source import, not another console's reduced palettes or tiles.
The MS-DOS port draws its 256-colour picture in software; the STM32 port reuses that
renderer and the DOS rooms with its own main loop and board layer ([STM32](STM32.md)).

## Water and blob behavior

Water cells are imported from the original atmosphere layer's physics tile ids,
then stored as a separate bit in the existing collision grid. The player water
module uses source horizontal/vertical speed limits and the 500ms stroke delay.
Holding A raises the player after that delay. Gravity, acceleration and the
surface-exit impulse are fixed-point approximations rather than Box2D-equivalent
forces. Entry splashes, bubbles, full progression gating and complete original
water behavior remain incomplete.

Swim artwork uses the original full 72x48 frames for both directions rather
than cropping or mirroring the other direction. The GBA packs these separately
from the standing player's metasprites. Their colours remain exact RGB555 within
a distinct OBJ palette reservation.

`src/game/enemies/blob_2.c` maps directly to `blob_2.lua`. Normal patrol uses the
source idle/walk animation cycles, pulsed movement, contact damage and stomp
lifecycle. Ground-patrol sprite transitions are compared against execution of
the original Lua with identical position inputs. Jumping and ceiling-drop
variants are reported as unsupported rather than being approximated as patrols.

`src/game/enemies/insect.c` (header `include/deceptus/insect.h`) maps to
`insect.lua`: a wall insect roams its rectangle, walking one of eight directions
for a random time and resting in between. No opening room places an insect, so
this is shared behaviour only. It is its own source file, built and tested on the
host but not listed in any console build, so it costs no console memory. Its
phases, directions, positions and frames are compared with the original Lua.
`tools/enemies.py` checks insect placements, their properties and the colour
option (`insect.png` or `insect-blue.png`) and reports them as unsupported:
sprites, the enemy dispatch in `enemies.c` and contact damage are not added.

`src/game/enemies/angler.c` (header `include/deceptus/angler.h`) maps to
`angler.lua`, the anglerfish boss of the flooded atrium, which lies outside the
opening, so this too is shared behaviour only, built and tested on the host and
listed in no console build. It holds the fight: the states and their timing, which
attack comes next and from which pool, the path of the fish's centre, how visible
it is, the lure as its only weak spot (`anglerStrike` tells a counting hit from a
clank), its bites, the bubbles and the whirl that warn of each attack, and the
fight's start and end, on which the level switches to the fight's own music and
back. Its sprites and lure light, the orbs it spits, the pass through the back of
the pool, the bones' fall and the drop are left to a console presentation.
`tests/angler_tests.c` plays a whole fight against the original Lua and compares
states, ticks, hits, bites, events, bubbles, path and visibility. `tools/enemies.py` checks the placement's pools and
drop and reports it as unsupported.

`mechanisms/wind.c` maps the source wind direction to a bounded player-force
event. `player/playerwater.c` owns swim motion, exit impulse and the fixed-state
one-shot splash. Delayed adventure notifications advance independently of the
simulation, so the wetsuit warning does not freeze the upward water blocker.
