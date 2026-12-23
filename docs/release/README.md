# Batman: Arkham Origins for Nintendo Switch (bao-nx) 0.5.0 Beta

A homebrew port of the Xbox 360 game Batman: Arkham Origins (the single-player game) to the Nintendo Switch, made with
ReXGlue static recompilation and the Renut renderer on deko3d (the renut_nx_ultimate_base).

**This is a beta.** Only part of the game has been played on this port so far; see the known issues below before you start.

No game files are included. You need your own copy of the Xbox 360 game. The web installer makes the whole Switch
package from it on your own computer, in your browser, including the game's shaders.

## What you need

- A Switch that runs custom firmware (Atmosphere).
- Your own Xbox 360 copy of Batman: Arkham Origins: **disc 1**, as an `.iso` or the folder it was extracted to (with
  `SP.xex`, `default.xex`, `BmGame/` and `Textures/`). Disc 2 is the multiplayer game, which this port does not include.
- The game's **title update 4**, as its Xbox 360 package or extracted. It is required: the port runs the updated game.
- Optional: the game's downloadable content (Cold, Cold Heart, Initiation, the challenge and skin packs) as the
  Xbox 360 packages you own.
- About 9 GB free on the SD card, or about 12 GB with all the DLC. The same again on the computer for the download.
- A desktop computer with Chrome or Edge, and time: the game has about 50,000 shaders and the page makes them all, which
  takes one to several hours depending on the computer. If you close the page, it goes on where it was the next time.

## Install

1. Open the installer page (https://furrylilmanchild.github.io/BAO-NX-Installer/) and choose your disc image or game
   folder, the title update, and your DLC packages if you have them.
2. Let it check your copy and build the package. It makes the shaders from your files, then saves a zip.
3. Unzip it to the root of your SD card. You get `switch/bao-nx/` with `bao-nx.nro`, the shader files, `game_root/` (the
   game's files), `update/` and `dlc/`.
4. Recommended: make a home-menu forwarder for `switch/bao-nx/bao-nx.nro` with Sphaira (its **Address Space** set to
   **39-bit**) and start the game from it.
5. Or start it from the Homebrew Menu through title takeover (hold R while opening any installed game, then choose
   bao-nx). Starting it from the Album gives the game too little memory.

At every start the game prepares its shaders ("Preparing shaders: N of M", under a minute). The settings file is
`switch/bao-nx/bao-nx.toml`.

The game writes logs to `switch/bao-nx/logs/` (one file per start). Please include that folder when you report a
problem. You can delete it any time. To turn logging off, set `log_level = "off"` and `log_file_writer = false` in
`bao-nx.toml`.

## Performance

At the Switch's stock clocks the frame rate is not a steady 30. In test sessions with the default settings it was around
30 in lighter scenes and between 15 and 25 in the busiest parts of the open city.

The defaults are chosen for speed: in handheld the 3D is drawn at 960x540 (the HUD and text stay at 720; docked is 720p),
and in both modes **Shadows** is Lower, **Ambient occlusion**, **Motion blur** and **Light shafts and flares** are Off and
**Half-resolution effects** is On. For the Xbox 360's own picture, set those rows to "Game" and **Fixed handheld
resolution** to 1280x720 in the port menu; it is slower.

If you use sys-clk, raising **CPU clock** in the port menu helps in the busy parts (the processor is usually what holds the
frame rate back there).

## The port menu

Press (+) and (-) together in game to open it (or A+B+X+Y+L+R); (+) closes it. Most changes apply at once, resolution and
MSAA when the menu closes, and a few at the next start (the row says so).

- **Framerate cap** and **FPS counter** (off by default).
- **Resolution** for handheld and docked, fixed or dynamic, anti-aliasing (SMAA or FXAA, off by default) and the upscaler.
- The game's own effects: **Shadows** (at the next start), **Ambient occlusion**, **Motion blur**, **Bloom**, **Light
  shafts and flares**, **Distortion**, **Half-resolution effects**. "Game" is the Xbox 360's picture.
- **CPU clock** and **GPU clock**: set through sys-clk while the game runs, and released when it closes. They need sys-clk;
  "System" leaves the clocks alone.
- **Frame generation (LSFG)**, off by default. It needs the shader cache made from your own copy of Lossless Scaling's
  `Lossless.dll`, in `sdmc:/config/lsfg/Cache/Deko3D/`. This package does not include it, and it has hardly been tested
  with this game.
- Rumble, button layout and remapping, Joy-Con sideways play, the menu's colour, font and background.

## Known issues

- Memory use can grow over a long session. In one 36-minute test, with frame generation on for part of it, it had almost
  reached the limit; in the latest one, about as long with frame generation off, it levelled out with over 300 MB to spare.
  The cause is not known yet, so save often, and restart the game if you play for hours.
- Earlier test builds crashed now and then at random moments, and the cause was never proven. Please send the `logs` folder
  if it happens to you.
- The frame rate drops to the low 20s and below in the busiest parts of the city at stock clocks (see Performance).
- The sound can now and then crackle in busy scenes.
- Only English has been tested, and only disc 1 from an extracted folder: reading it from an `.iso` in the installer has not
  been tested with this game. The installer knows one release of the game; another one is refused with a message.
- Shaders the recorded play never met are compiled the first time they appear: a stutter, once each, more often in places
  the tests have not reached.
- If the game crashes while one of the menu's clock rows is set, the clock stays until the next start of the game or of
  the console.
- Only part of the game has been played on this port so far: please report problems further in.
- Multiplayer (disc 2) is not included, and only English has been tested.

## Credits and licences

The recompiler (ReXGlue), the SDK and the Switch layer, the Renut renderer (reNut by masterspike52, through banjo-nx,
sa2-nx and the renut_nx_ultimate_base by ChanseyIsTheBest), the Unreal Engine 3 fixes of asura-nx and Gears-NX, the shader
translator (XenosRecomp by hedge-dev), plume, uam and deko3d (devkitPro), and the web installer
(renut_nx_ultimate_installer). `LICENSES.txt` in the package lists every part and its licence; the source is at
https://github.com/FurryLilManChild/BAO-NX.

Batman: Arkham Origins is a trademark of its owners (DC Comics and Warner Bros. Entertainment). This project is not
affiliated with or endorsed by DC Comics, Warner Bros., Microsoft or Nintendo. Running homebrew requires custom
firmware, which violates Nintendo's terms of service and can get a console banned.
