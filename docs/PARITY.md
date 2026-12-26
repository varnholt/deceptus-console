# Original-game parity and documentation

The target is the original Deceptus game workflow on GBA, SNES, Mega Drive and
Amiga, with reusable engine services kept separate from game rules. A buildable
backend or passing scripted route does not establish feature parity. DOS and
STM32 remain later targets.

## Equivalent progress across supported platforms

GBA, SNES, Mega Drive and Amiga share one milestone sequence. Complete each
playable slice on all four before advancing new game content. Reusable engine
services and shared game rules provide the same behavior; backends provide the
required controls, presentation and platform resources. Platform optimizations
are catch-up work for that common milestone, not separate feature roadmaps.

Equivalent progress includes gameplay timing, usable performance, presentation
and documentation, not just reaching identical quest flags in a slow replay.
Hardware representations may differ while retaining the authored behavior and
pixel grid. Record unavoidable differences explicitly; do not mark an unverified
or missing capability complete by treating it as a platform exception.
The recorded differences, per console and with their reasons, are collected in
[how each console fits the original](FITTING.md).

Record the build/content identity and scope of every backend check. Refresh all
four route checks when shared runtime, game rules or authoritative content
changes. A backend-only change must be verified on that backend; prior results
for other targets apply only while their tested dependencies remain unchanged.

The following is the recorded baseline, not a claim that the current milestone
is complete. Traversal passes are normal-input logical checks; performance and
source fidelity require separate evidence.

| Check | GBA | SNES | Mega Drive | Amiga |
| --- | --- | --- | --- | --- |
| Scripted opening progression through sword acquisition/attack | Passed | Passed | Passed | Passed, local WinUAE replay |
| Whole-opening real-time playability | Smooth | Below target outside the first room | Below target | A500 about 24.8 of 25 fps over the route, A1200 49.7 of 50 (local route measurements) |
| Complete original cutscenes/effects/presentation | Partial | Partial | Partial | Partial |
| Sound effects and music playback | Tracked music, source effects | Tracked music, source effects | Tracked music, source effects | Tracked music, source effects |
| Persistent save storage | Missing | Missing | Missing | Missing |
| Full original-game workflow beyond the curated opening | Incomplete | Incomplete | Incomplete | Incomplete |
| Physical-hardware verification | Not established | Not established | Not established | Not established |

First close the SNES and Mega Drive playability gaps and establish comparable
opening-wide timing/visual evidence on all four. Then advance source-fidelity
and audio slices across all four together. Each slice includes its platform
instructions and authoring/API documentation. Current evidence and conditions
live in the linked platform guides and [status](STATUS.md).

DOS and STM32 are future targets. An initial implementation remains a prototype
until it reaches the shared milestone and passes the same acceptance criteria;
it is not described as an equally supported backend while still catching up.

## What counts as complete

For each feature, record the original asset, object property or script behavior;
its engine service and game-owned rule; and each backend's presentation and
input behavior. Check authored timing, interruptions, room changes, restart and
failure cases as well as the successful path. Preserve the original pixel grid.
Document approximations and unsupported settings explicitly.

Verification must distinguish logical traversal, visual fidelity, real-time
performance, RAM-bank loading and physical-hardware testing. An accelerated
emulator proves neither target speed nor hardware compatibility. New harnesses
and captures stay local under `build/`; publish the source changes and the
reproducible verification commands/results, rather than throwaway fixtures.

## Feature and guide coverage

The original repo's `doc/readme.md` is the reference index. The source topics
below refer to that repo's `doc/` tree; they are comparison references, not
additional checkout dependencies for normal builds.

| Original topic | C-port guide | Current boundary / remaining work |
| --- | --- | --- |
| Building and running | [Build setup](BUILDING.md), [README](../README.md), platform guides below | Four active backends; all opening performance claims need platform-specific evidence |
| `level_design/designing_a_level.md` | [Content pipeline](CONTENT_PIPELINE.md) | Original Tiled inputs are imported; the C collision grid and bounded exports differ from desktop physics; a complete authoring walkthrough is still needed |
| `level_design/mechanisms.md`, `mechanism_editor.md`, `mechanism_lasers/readme.md` | [Porting backlog](PORTING_BACKLOG.md), [Architecture](ARCHITECTURE.md) | Selected mechanisms/settings only; full property-by-property authoring reference and editor parity remain open |
| `level_design/enemies.md`, `lua_interface/readme.md` | [Enemy coverage](SEALED_ENEMIES.md), [Projectiles](PROJECTILES.md) | Native translations of selected behaviors; arbitrary Lua APIs/scripts are not supported |
| `level_scripts/readme.md` | [Opening bindings](CONTENT_PIPELINE.md#opening-progression-bindings), [Status](STATUS.md) | Opening rules are compiled into the game layer; a full script-operation compatibility reference remains open |
| `cutscene_system/readme.md` | [Status](STATUS.md), [Porting backlog](PORTING_BACKLOG.md) | Complete action sequencing, timed camera/control locks and source cutscene fidelity remain unfinished |
| `game_physics/readme.md` | [Architecture](ARCHITECTURE.md), [Ropes](ROPE.md), [Sword](SWORD.md) | Fixed-point C services replace desktop physics; additional abilities, dynamic bodies and collision fidelity need verification |
| `level_design/visual_effects.md`, `level_design/advanced_topics.md` | [Content pipeline](CONTENT_PIPELINE.md), platform guides | Native-size artwork retained; lighting, weather, particles and shaders have gaps or bounded approximations |
| `development_hotkeys.md` | [Controls](../README.md#controls), platform guides | Game controls documented; desktop editor/debug hotkeys are not portable runtime features |
| Audio and music behavior in source code / level scripts | [Architecture](ARCHITECTURE.md#music) | Tracked music and source sound cues on all four platforms; no crossfades, ambience or volume settings yet |
| Saving and later-game workflow | [Status](STATUS.md), [Porting backlog](PORTING_BACKLOG.md) | Persistent storage and complete later-level progression remain unfinished |

Platform instructions: [GBA/build setup](BUILDING.md), [SNES](SNES.md),
[Mega Drive](MEGA_DRIVE.md), [Amiga](AMIGA.md).

## Documentation delivered with a feature

Update the relevant guide in the same change as the runtime or converter:

- State the purpose, original behavior, supported properties and concrete usage.
- Explain public API ownership, capacities, lifetime and failure behavior.
- Give build/run commands and input mappings, including platform differences.
- Describe content conversion, formats and memory/performance constraints.
- Record verification conditions, results and known deviations from the original.

Keep the README as the entry point, architecture as the ownership/dependency
reference, content guides as the authoring/conversion reference, and status and
backlog as the honest account of missing behavior. The table above tracks guide
coverage as well as runtime gaps; it does not claim that either has reached the
original repo's completeness.
