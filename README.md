<h1 align=center>bao-nx</h1>

<p align=center>Batman: Arkham Origins for the Nintendo Switch: a native port of the Xbox 360 game.</p>

The game's Xbox 360 code is recompiled to native Switch code with the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk),
and its Direct3D calls are drawn with the Renut renderer on deko3d. The port is built on ChanseyIsTheBest's
[renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) (its README is kept as
[docs/BASE_README.md](docs/BASE_README.md)).

## Playing it

Use the web installer: **https://furrylilmanchild.github.io/BAO-NX-Installer/** (source:
[BAO-NX-Installer](https://github.com/FurryLilManChild/BAO-NX-Installer)). It makes the whole Switch package from your
own copy of the game (disc 1 and title update 4, and your DLC if you have it), in your browser. The player's guide, with
the settings and the known issues, is [docs/release/README.md](docs/release/README.md); this release's notes are
[docs/release/RELEASE_NOTES_0.5.0.md](docs/release/RELEASE_NOTES_0.5.0.md).

Current release: **0.5.0 Beta**. Only part of the game has been played on this port so far. Multiplayer is not included.

## Building

You need your own copy of the game: this repository holds no game files and no code generated from a game. The build is
the base's: [docs/building.md](docs/building.md) (Windows with LLVM clang and the VS Build Tools for the PC build;
devkitA64, libnx and deko3d from [devkitPro](https://devkitpro.org) for the Switch; Python). Batman: Arkham Origins' own
notes are [docs/bao-notes.md](docs/bao-notes.md) and [docs/progress-log.md](docs/progress-log.md). The release NRO is
built with `-DBANJO_RENUT_RELEASE_SHADERS=ON` (no game shader inside) and `BAO_TEST_ROWS` off; the installer makes the
shaders from the player's files.

| Folder | Contents |
| --- | --- |
| `app/` | The game layer (hooks, the port menu, Batman's fixes) and the Renut renderer, the shader translator, plume |
| `sdk/` | The ReXGlue SDK with the Horizon layer and the code generator changes |
| `tools/` | Code generation steps, build and test scripts, shader tools, the Unreal Engine 3 shader index |
| `natives/` | The base's collection of hand-written natives from other ports (reference code) |
| `pgo-inplace/` | The PGO profile (counts of which code ran; no game code or data) |
| `docs/` | The documentation ([docs/README.md](docs/README.md) is the base's index) |

## Credits

- **ChanseyIsTheBest**: renut_nx_ultimate_base, renut-nx (banjo-nx), sa2-nx, katamari-nx, bejeweled3-nx and the other
  ports it gathers; the web installer.
- **[Tom Clay](https://github.com/rexglue/rexglue-sdk)**: the ReXGlue SDK, built on the work of the
  **[Xenia](https://xenia.jp)** team.
- **reNut and [masterspike52](https://github.com/masterspike52/reNut)**: reNut's Direct3D-level renderer (used with its
  author's permission).
- **[StevensND](https://github.com/StevensND)**: nfsmw-nx (the Switch layer of the SDK and much of the method) and Gears-NX,
  the Unreal Engine 3 port this one learned most from.
- **[BanhMi93P](https://github.com/BanhMi93P/asura-nx)**: asura-nx, the Unreal Engine 3 render target fixes. **XMOW-nx** by ramonDias07: UE3 notes.
- **[nebadasSwifty](https://github.com/nebadasSwifty/masseffect-nx)**: masseffect-nx.
- **[hedge-dev](https://github.com/hedge-dev/XenosRecomp)**: XenosRecomp; **[plume](https://github.com/renderbag/plume)**;
  **[deko3d](https://github.com/devkitPro/deko3d)** and **[uam](https://github.com/devkitPro/uam)** by fincs;
  **[devkitPro](https://devkitpro.org)** and **[switchbrew](https://github.com/switchbrew/libnx)**.
- NetherSX2_nx, battd_nx and the zuma port, for ideas and methods.
- The full list of ports and libraries is in [docs/ultimate-fixes.md](docs/ultimate-fixes.md),
  [docs/BASE_README.md](docs/BASE_README.md) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Legal

Batman: Arkham Origins is a trademark of its owners (DC Comics and Warner Bros. Entertainment). Not affiliated with or
endorsed by DC Comics, Warner Bros., Microsoft or Nintendo. This repository contains no game files and no code generated
from a game; users must provide their own legally obtained copy. Running homebrew requires custom firmware, which
violates Nintendo's terms of service and can get a console banned.

Source code is provided under the GPL-3.0 License (see [LICENSE](LICENSE)). The SDK keeps its BSD-3-Clause license (see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
