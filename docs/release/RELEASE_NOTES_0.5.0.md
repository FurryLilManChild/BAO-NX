# bao-nx 0.5.0 Beta

> **You need title update 4 as well as disc 1.** The installer asks for both. The page makes about 50,000 shaders from your
> files, which takes one to several hours; closing it does not lose the work.

The first release of Batman: Arkham Origins (single player) for the Nintendo Switch. It is a beta: only part of the game has been
played on this port so far, and the known issues below are real.

## Highlights

- The whole single-player game, recompiled to native Switch code (ReXGlue), drawn with the Renut renderer on deko3d.
- The game's DLC packages are read as they are: Cold, Cold Heart, Initiation, the challenge and skin packs.
- Set up for speed: 960x540 in handheld with the HUD and text at 720, 720p docked, and lighter shadows and effects. The Xbox
  360's own picture is in the port menu. The port menu ((+) and (-) together) has the resolution, the game's effects one
  by one, anti-aliasing, the clocks (with sys-clk), an FPS counter, rumble and button remapping.
- A web installer that makes the package from your own disc, title update and DLC, shaders included: the release carries
  no game data.
- Shaders compiled ahead: the installer compiles every shader variant recorded in play, and many more predicted for places
  the tests have not reached.
- Compiled from a recorded play session (PGO) with link-time optimisation.

## Known issues

- Memory use can grow over a long session. In one 36-minute test, with frame generation on for part of it, it had almost
  reached the limit; in the latest one, about as long with frame generation off, it levelled out with over 300 MB to spare.
  The cause is not known yet, so save often, and restart the game if you play for hours.
- Earlier test builds crashed now and then at random moments, and the cause was never proven. Please send the `logs` folder
  if it happens to you.
- At stock clocks the busiest parts of the open city ran at 15 to 25 fps in testing, at 960x540 with lighter effects.
- The sound can now and then crackle in busy scenes.
- Shaders no recorded play met still compile the first time they appear (a stutter, once each).
- Multiplayer is not included; only English has been tested.
- The installer has only been tested with disc 1 as an extracted folder, not with an `.iso`.

See README.md for the install steps and the settings that make it faster.
