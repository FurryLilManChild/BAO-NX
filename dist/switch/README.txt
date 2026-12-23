bao-nx: Batman: Arkham Origins (Xbox 360, title 57520828, single player) on the Nintendo Switch
==================================================================================================

A ReXGlue static recompilation of the game's own PowerPC code, built from the renut-nx ultimate base: its SDK fork,
its post-codegen CPU passes and reNut's Direct3D-level renderer on plume's deko3d back end (no NVK, no PM4 ring, no
EDRAM model). Your own game files are needed; nothing of the game is in this package except the recompiled code and
compiled shader code.

Credits: reNut's renderer by masterspike52 (its author permits its reuse in these ports), the renut-nx ultimate base
and the ports whose fixes it carries (its README, THIRD_PARTY_NOTICES.md and docs/ultimate-fixes.md), renut-nx,
sa2-nx, NetherSX2_nx (MIT), battd_nx, the bejeweled3-nx and zuma ports. GPL-3.0 where the sources are.

SD card layout
--------------
sdmc:/switch/bao-nx/bao-nx.nro         the program (start it through title takeover: hold R while opening a game)
sdmc:/switch/bao-nx/bao-nx.toml        settings, the only toml the NRO reads
sdmc:/switch/bao-nx/game_root/         your extracted disc 1: SP.xex, SP.xexp, default.xex, BmGame/ ...
sdmc:/switch/bao-nx/update/            your extracted title update 4 (the contents of its disc001 folder)
sdmc:/switch/bao-nx/deko3d_shaders.bin the prebuilt shader cache (when the package has one)
sdmc:/switch/bao-nx/logs/              written by the program: send these back after a test

No file of the game is over 4 GB, so a FAT32 card holds it as it is.

The tomls
---------
The settings are compiled into the NRO (app/bao_switch_defaults.toml), and it reads one file over them: bao-nx.toml.
A toml under any other name does nothing, so to use one of the files in configs/, copy it over bao-nx.toml.
  configs/renut.toml        the shipped settings (no 10 s report)
  configs/renut_play.toml   play with the diagnostics off (the 10 s frame-rate report stays)
  configs/renut_ab.toml     an in-run A/B on the do-nothing control target, 30 s halves (measures the session's noise)
The picture is the game's own by default (pixel-identical); anything that changes it is a separate setting.
