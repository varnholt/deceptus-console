# Current status

Updated 1 January 2027.

## Targets

| Target | Opening | Speed | Audio |
| --- | --- | --- | --- |
| GBA | All 26 rooms, route passes | 59.6 pictures per second; 100.0% game speed over the route, every room at 100.0% except Cannon Fodder (99.9%) | Music and sound effects |
| Amiga 500 | All 26 rooms | about 24.8 of 25 pictures per second over the route | Music and sound effects |
| Amiga 1200 | All 26 rooms | about 49.7 of 50 over the route | Music and sound effects |
| SNES (SA-1 cartridge) | All 26 rooms, route passes | 28.0 pictures per second; 98.9% game speed over the route; slowest rooms Altar 96.5%, Guards' Office 96.5%, Sewers 96.6%, Mausoleum 96.8%, Crypt 97.3% | Music and sound effects |
| Mega Drive | All 26 rooms, route passes | about 43 pictures and 60 ticks per second in the first room (full game speed); 97.1% game speed over the whole route | Music and sound effects |
| MS-DOS (486DX/33, VGA) | All 26 rooms, route passes | 35 of 35 pictures per second in every room on the route, no late picture (DOSBox-X as a 486DX/33) | Sound Blaster music and sound cues; silent without a card |
| Native host | Shared simulation, small preview, engine and converter tests | | |

"Route passes" means the 56-checkpoint normal-input route from New Game to the sword
attack replays tick for tick against the native C simulation (`python deceptus.py verify
gba`, `snes`, `smd`, `dos`; the DOS check runs in DOSBox-X on Windows only). The Amiga route is replayed with local WinUAE harnesses only; there
is no Amiga verifier in the repository yet. The GBA and SNES speed figures come from `python tools/speed_report.py` (2 January 2027). The
Mega Drive figures are measured in the README clips
(`tools/capture_showcase.py`, December 26; the Mega Drive clip December 30). The Mega Drive's whole-route
figure is the real game speed that `python tools/speed_report.py --system smd` measures over the route
at the cartridge's own pacing, leaving out the black picture of each room load ([Mega Drive](MEGA_DRIVE.md)).

All five catch up a late picture with extra ticks (up to two on the GBA, three on the SNES,
the Mega Drive and the A1200, four on the A500 and MS-DOS). In busy rooms a Mega Drive picture
still often takes longer than three display frames, so there it plays slower than real time
([Mega Drive](MEGA_DRIVE.md#where-a-presentation-goes-room-by-room)).

More detail per platform: [GBA](../GBA.md), [SNES](SNES.md), [Mega Drive](MEGA_DRIVE.md),
[Amiga](AMIGA.md), [MS-DOS](DOS.md).

## Milestone

All five platforms share one milestone: the opening, from the prison cells to the sword,
playable and smooth. Smooth means a steady 30 pictures per second, 25 on a 50 Hz display,
or better, measured as the share of late pictures per room; the worst room decides
(see AGENTS.md).

- GBA: done.
- Amiga 500: nearly there. About 74 of 7,640 pictures on the route are late, mostly in
  the rope room (22), room 19 and scroll paint
  ([details](AMIGA.md#where-the-a500-is-still-late)).
- Amiga 1200: done.
- SNES: 98.9% game speed over the route on the SA-1 cartridge; the busiest rooms still drop ticks (#13).
  In Altar, refreshing the animated background areas costs about 3.4 points: a step of the largest
  one brings about 75 new patterns. Consecutive patterns take consecutive slots where they can and go
  up in one transfer per run; the rest of the cost is releasing and loading the changed cells. In Mausoleum the rope
  pieces (working them out and drawing them) cost about 3 points. Sewers streams its background
  with freed slots that keep their pattern until they are reused. The sprite update never runs
  past the end of vblank, and background and sprites change in the same picture. In about 600 pictures a cell at the
  screen edge shows a wrong pattern, 1 to 3 pixels wide, for one picture: an accepted trade for
  keeping sprites and background together. The route check needs a cartridge built with `DECEPTUS_PACING_LOCKED=1`.
- Mega Drive: below target; busy rooms still take more than three display frames per picture (#12).
- MS-DOS: done in DOSBox-X as a 486DX/33 (35 pictures a second, no late picture); not tried on a real PC.

The engine stays reusable. Story progression, inventory, equipment rules, enemy
behaviour and level callbacks live in the game layer (`src/game/`) or in the imported
content. Backends draw, play sound and read input; they do not decide progression.

## Opening content

The opening has 26 rooms: The Cell, Lower Cells, Crossroads, Upper Cells, The Cellar,
Guards' Office, Main Hall, Altar of the Blind Owl, Clockwork Antechamber, The Loop, The
Sewers, Fool's Ledge, Mines Antechamber, Sealed Cells, Flooded Chamber, Rift Engine,
Syphon, Scriptorium, Reading Room, Skull Room, Cannon Fodder, Graveyard, Mausoleum, Old
Graves, Owl Shrine and Crypt. The source content is bundled in `assets/game/` with its
provenance in `assets/game/SOURCE.json`.

What works:

- Menus (New Game, Options, Quit), pause, controls, inventory and quit confirmation.
- Dialogue and notifications with paged source text; the original message box artwork on
  the GBA and the Amiga.
- The key, locker and lever handle, levers and linked mechanisms, room state kept when
  coming back.
- Reading Room solar seal, Fool's Ledge headtorch, dark Sealed Cells, graveyard owl
  rubies, sinkhole and crypt return, the altar and the sword.
- Sword attacks, rats, blobs, arrow traps, cannons, orbs and the blue frog.
- Swimming, water tint and splash, wind, grab ropes, the moveable box, floor spikes,
  spike balls, the crusher and checkpoint clocks.
- Music per room and music zones, and the original sound effects, on the four consoles; MS-DOS gets them with its Sound Blaster backend.
- The thunderstorm sky in the graveyard.

Known differences from the original:

- Timed lever camera sequences and some cutscenes are simplified to immediate changes.
- The monk only idles and leaves; he does not fade.
- The headtorch turns on by itself when picked up.
- Message boxes on the SNES and the Mega Drive are plain boxes with the source font (#11).

## Remaining work

1. Bring the SNES and the Mega Drive to the smoothness target (#12, #13).
2. Close the last late pictures on the A500.
3. An Amiga route verifier in the repository, and CI builds for all four systems (#17).
4. The remaining opening presentation: lever camera sequences, monk, graveyard ghosts,
   sinkhole effects.
5. Message box artwork on the SNES and the Mega Drive (#11).
6. Save games.
7. Content beyond the opening: more enemies and mechanisms (see
   [PORTING_BACKLOG.md](PORTING_BACKLOG.md)), and the authoring workflow (#8, #9, #10).
8. Tests on real hardware. None of the builds has run on a real machine yet.

The roadmap issue is #19.
