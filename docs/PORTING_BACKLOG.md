# Remaining port work

Source inventory checked on 14 November 2026 (mechanism list updated December 2026) against the three levels in
`deceptus_engine/data/config/levels.json`: catacombs, intro and graveyard. They
contain 979 objects, 145 room rectangles and 66 enemy placements. Unconfigured
test maps are excluded. Counts below describe source content, not verified
complete support for every placement or variant.

## Mechanisms

Native components now cover subsets of collapsing platforms (44 placements),
on/off blocks (30), spike blocks (12), sensors (12), blocking rectangles (6),
checkpoints (6), levers (6), damage rectangles (3), destructible barriers (2),
doors (1), grab ropes (1), and the 48px moveable box with its box colliders (Flooded
Chamber; the box moves in pixel steps instead of a Box2D body and does not slide on
after a push), and the crypt's crusher pointing down on a chain (the blade kills on contact;
the solid block above it is left out, so it cannot be stood on, and there is no camera shake),
and the spike balls of the opening rooms (a fixed-point pendulum fitted to the source's Box2D
chain swings the ball, which kills on contact; the ball is drawn from 17 turned images and the
chain as straight links instead of a spline; balls with non-default properties are not imported), and the checkpoint clocks (the source's
activation and ticking animations; the activation glow is reduced to the opaque pixels and,
on GBA, 40 colours; clocks may stand at their rectangle or one tile above it; no tick sounds yet), and the
two heart extras of rooms 6 and 14 (extras with `health_max_add`: the source's 24-frame heart loop, taken on
touch with the item pickup sound, gone for good once taken; taking one refills health, but the consoles keep
their fixed maximum health of 100 instead of the source's quarter hearts, so the maximum it adds is not applied).
Wind has 15 placements but only a subset of its
force/presentation behavior is ported. Selected water, dialogue, pickup, shader
and lighting features also exist; these do not establish family-wide parity.

| Remaining source content | Count | Main dependency |
| --- | ---: | --- |
| Moving platforms | 4 | Source polylines, cosine timing, passenger carry and crush handling |
| Moveable objects / enemy walls | 1 / 6 | Boxes of other sizes or textures, saved box positions; enemy-only walls |
| Button rectangles | 3 | Contact state, linked actions and original script callbacks |
| Crushers / spike balls / bubble cubes | 2 / 4 / 3 | Crushers pointing up or sideways or without a chain, a standable crusher block; spike balls with their own chain, push or spline properties; bubble cube motion and damage |
| Gateways / level transitions | 1 / 2 | Complete room/level graph, progression conditions and persistence |
| Dialogues / extras / treasure chests | 41 / 6 / 3 | Complete source interactions, callbacks and inventory transactions |
| Water surfaces / emitters | 9 / 14 | Source links, disturbance events and water gameplay beyond baked presentation |
| Sound emitters | 4 | Spatial looping, gain curves and playback ownership |
| Ropes with light / static lights / shader quads | 31 / 295 / 49 | Target-specific lighting/effects; selected approximations are insufficient |
| Dust / fireflies / smoke / weather | 37 / 26 / 32 / 6 | Bounded effect pools, weather state and source parameters |
| Interaction help / controller help / info overlays | 38 / 2 / 1 | Source action prompts, input mapping and reusable menu/UI state |

Object counts omit tile mechanisms. Catacombs additionally has **8 interval-spike,
8 trap-spike and 49 toggle-spike nonempty cells**. The source makes one Spikes
instance per cell (spikes.cpp `load`), and so does the port: every cell inside a
room crop becomes a floor-spike mechanism with the source's default timing (cells
have no properties). The intro rooms hold 10 toggled, 8 interval and 4 trap cells;
the rest lie outside them. No configured placements were found for conveyors, fans,
lasers, rotating blades, ordinary ropes, water-damage rectangles, skill gates,
zoom rectangles or death blocks. Their source classes still require deliberate
future support rather than successful empty backends.

The ten still-unported placed enemy scripts account for 23 placements. Existing
families also retain explicit limitations, including source blob variants and
three orb placements with no intersecting source contour. See
[Sealed Cells](SEALED_ENEMIES.md). Full-game persistence must handle 145 source
rooms; the current bounded opening room cache is not that implementation.

## Menus and audio

Music and sound effects play on all four platforms: the consoles play tracked modules in
place of the original's recorded tracks, with the original's room tracks and music zones,
and the original sound files as cues ([music](ARCHITECTURE.md#music),
[sound effects](ARCHITECTURE.md#sound-effects)). Still missing:

- Ambience and the four spatial sound emitters (looping, gain over distance).
- Crossfades and the other music transitions of the source `MusicPlayer`; the consoles
  switch tracks directly.
- Audio settings: master, music and effect volume in the options menu.
- Source pause, resume and in-game menu sounds.

The source menus also include file screens and the in-game Map and Archives pages. Keep
menu navigation and named actions in shared code and drawing in the platforms.

## Suggested implementation order

1. The spike cells outside the intro rooms, the four moving platforms, buttons and
   collision categories; verify carrying, underside contact and damage against source
   placements.
2. Moveable boxes of other sizes, crushers pointing up or sideways, spike balls with their
   own properties and bubble cubes, each with the original mechanism's own state machine.
3. Interaction and transition callbacks and compact persistent state keyed by source ids,
   then the room graph beyond the opening.
4. Ambience, sound emitters, weather, light and effect families, with measured target
   budgets and reviewed adaptations.

Evidence: original mechanism deserializer constants and configured TMX files;
`src/game/audio/`, `src/game/ingamemenu/`, `src/menus/`, `playeraudio.cpp`,
`level-catacombs/level.lua`, `config/footsteps.json`; current portable headers and
backend code. Repeat the route checks of all four platforms for shared changes.
