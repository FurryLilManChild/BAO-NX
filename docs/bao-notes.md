# bao-nx: Batman: Arkham Origins notes

The port's findings, decisions and game-specific fixes, newest knowledge kept current. The progress log
(`docs/progress-log.md`) has the order of events.

Base: renut_nx_ultimate_base at commit c6a1beaa (2026-12-13), copied as files (no history) on 2026-12-15. The porting
prompt named f4ee8fea; the base checkout at C:\renut-ultimate\base is c6a1beaa, so that is what this port starts from.

## The game's files

Disc images (XGD3, title 57520828, both version 0.0.0.3):

| Disc | Files | What |
| --- | --- | --- |
| 1 (media 1E1F12E7, "1 of 2") | 2,838 files, 8.38 GB | `default.xex` (launcher, 3.7 MB image), `SP.xex` (the single-player game, 22.1 MB image, entry 0x82DA0DE0), `BmGame/CookedXenon` (2,495 Unreal Engine 3 packages), `BmGame/Movies` (CRI `.usm`, the upgrade videos), `$SystemUpdate` |
| 2 (media 7F06EB44, "2 of 2") | 816 files, 6.06 GB | its own `default.xex`, `MP.xex` (multiplayer, 24.0 MB image), `ExpansionInstaller.xex` (base 0x92000000), 587 cooked packages for MP, and four content packages under `Content/0000000000000000/57520828/FFFFFFFF` |

Disc 2's four content packages (STFS, content type 00000002, read with `tools/stfs_extract.py --list`) are the German,
Spanish, French and Italian voice packs ("<Language> Language Data", each a `SINGLEPLAYER\AudioPack\<LANG>` tree, 0.5 to
1.0 GB). ExpansionInstaller.xex installs them to the hard disk as downloadable content. So:

- **The single-player game needs disc 1 only** (plus the title update). Disc 2 is multiplayer and the four extra
  voice languages. English play reads nothing from disc 2.
- `default.xex` (disc 1) links D3D9, XGRAPHC and MDISC (the multi-disc library) and imports 20 XAM calls: it is the
  launcher that shows the start screen and starts `SP.xex` (or disc 2's `MP.xex`). The port generates code for
  **SP.xex** and the runtime starts it directly (`RenutApp::OnLoadXexImage`, app/src/renut_app.h): the launcher is not
  needed. If SP.xex turns out to read launch data from the launcher (XamLoaderGetLaunchData), that is answered in the
  SDK. Multiplayer (MP.xex, its servers long closed) is not a target.
- The voice packs, if wanted, go in as DLC (the base's `dlc_install.cpp` installs packages from the `dlc` folder);
  English needs none of them.

Executables (XEX import / static library headers, `scratch/xex_libs.py`):

| | XDK | Notes |
| --- | --- | --- |
| SP.xex | 2.0.21250 (XAPILIB 2.0.21250.6), **D3D9LTCG**, XAUDIO2, XMCORE, XMP, XWMAD, D3DX9, LIBCMT 2.0.11886 (VS 2010 compiler 16.0.11886) | imports xboxkrnl 338, xam 268 |
| MP.xex | the same, plus XHV2 (voice), X3DAUDL, XAPOFX | |
| default.xex (launcher) | 2.0.21250, D3D9 (not LTCG), MDISC | |

D3D9LTCG means Direct3D was linked with link-time code generation: constant arguments of D3D functions can be dropped
and wrappers inlined (as Sonic 4 Episode I, Asura's Wrath and N+ found). Every Renut hook's argument registers get
checked against the generated code before Renut is turned on (tools/arg_regs_compare.py). Pac-Man CE DX's title update
is the same XDK build (2.0.21250 QFE 6); the base has no signature table for 2.0.21250.

## Title update 4 and the DLC

Title update v4 (`tu00000001_00000000`, STFS, 15 MB, "Batman Arkham Origins Title Update", content 000B0000), extracted
to C:\BAO-nx\update\tu4:

- `disc001/SP.xexp` (1.66 MB) patches **SP.xex** (0.0.0.3 -> 0.0.4.3, built 2014-03-07); `disc001/default.xexp` the
  launcher. `disc002/MP.xexp`, `default.xexp` and `ExpansionInstaller.xexp` are disc 2's.
- `disc001/SINGLEPLAYER/BmGame/COOKEDXENON`: four replaced packages (BatEntry, fonts_kr, Frontend, OpenWorld__Wind)
  and WBID text: the game reads them from `update:\SINGLEPLAYER\BmGame\...`, so the update folder the runtime mounts is
  `update\tu4\disc001`.
- `disc002/MULTIPLAYER`: MP's delta files (`.delta`, `.patched_size`): multiplayer only.

The code generator loads SP.xex through the runtime, which applies a sibling `SP.xexp` (the log: "XEX patch applied
successfully: base version: 0.0.0.3, new version: 0.0.4.3"). So the game folder holds `SP.xexp` beside `SP.xex`
(copied there from the update; also `default.xexp`). The generated code is the updated game's.

DLC (eleven packages, one folder each in C:\BAO-nx\dlc, all extracted cleanly): Cold, Cold Heart (1.9 GB, 896 files),
Initiation (341 MB), the Deathstroke challenge pack (188 MB), and small unlock packages (Black Mask challenge pack,
Season Pass, the skin packs, 1st Appearance Batman). The runtime installs packages as they come from the `dlc` folder
(content type 2), so the player gives the package files, not the extracted trees.

DLC on the Switch (2026-12-17, readied for test 9; no code change): the original packages are in
C:\BAO-nx\assets\DLC, twelve LIVE packages (the Season Pass Skin Pack is the twelfth), all title 57520828, type 2,
2.56 GB together, the largest Cold, Cold Heart at 2,002,841,600 bytes (under FAT32's 4 GB). The base's
dlc_install.cpp (renut_app.h OnPostSetup) registers every package under `dlc/` (subfolders searched, so the
<name>/57520828/00000002/<file> layout can stay) and writes only its header; ContentManager lists them for xuid 0
(test 6's log: the game lists type 2 for its profile and for 0000000000000000) and mounts each read only when opened
(rr6-nx's in-place reads, base port 265). deadpool_dlc_enabled is on. License: SP.xex calls XamContentGetLicenseMask
twice (sub_8279BCB8: returns at once when the call succeeds; sub_82800858: passes only "the call succeeded" to
sub_8279A588), never reading the mask's bits, so license_mask = 0 hides nothing. The DLC's shaders were in the
shader scan (below). Not run yet: the first start's log should say "DLC: 12 package(s) read in place".

## Code generation

First generation 2026-12-15 (rexglue.exe built from this tree with LLVM 20.1.8 and the VS 2022 Build Tools; see
"This PC" below): the patched image is 0x82000000 + 0x1530000; 59,927 functions in 240 units, 250 MB of C++, 39 s.

- First run stopped on five unresolved tail branches (four targets), each a function reached only by a tail `b` that
  starts right after its neighbour's terminator: 0x82BDBB58, 0x82E698D0, 0x82EC02E0, 0x82EAA9D8, declared in
  `app/config/renut_funcs.toml` with their evidence.
- Options: the base's set that needs no per-game audit (cr / ctr / xer / reserved as locals, skip_msr, the fp mode
  options, fp copy pairs and forwarding, div / fcti inline, dcbt_prefetch, rotate_word_shifts). The register "diet"
  keys (`non_volatile_as_local`, `non_argument_as_local`, `elide_lr_stores`) are OFF for the first generation: each
  needs this game's audit (`tools/read_before_write.py`, `tools/non_argument_audit.py`) on code generated without them.
- setjmp 0x82D95580 and longjmp 0x82D95260 (renut_config.toml, with their evidence).
- built_ptr_scan: 9 code addresses built in code that no function started at, all callbacks, registered in
  `app/overrides.toml` with their evidence (0x82396288, 0x82794408, 0x8282AD60, 0x82AE41D8, 0x82BB8938, 0x82C7F538,
  0x82E5DFB8, 0x82E5DFE8, 0x82F12730). The second generation (with them): 59,935 functions.

After the second generation and the full post_codegen.py (2,723 s): built_ptr_scan 0 candidates (60,232 functions
registered). Calling convention: `cc_entry_census.py` "none". `cc_exit_census.py`: 7 indirect call sites with a
read of an EXIT_DEAD register, 22 reads in 5 forms (`cc_exit_reads.py`): vpkuhus128 / vpkuwus128 into v49, v50,
v56, v57 at 0x8248EA38 (pack instructions: the result does not depend on the old destination, so value-independent)
and `add r10,r10,rN` at 0x8235F658 (two paths from its indirect calls; not yet read through: open). It matters only to
the machine copies' liveness, and this port has none yet; settle it (or generate with SASRT_REG_LIVENESS_EXIT_ABI=0)
before the first copies.

## Direct3D map (Renut's hooks)

SP.xex's Direct3D is XDK 2.0.21250 with LTCG, the block at 0x82A65000..0x82A82000. Nearest reference with its hooks
checked: S4ep2-XBLA-nx (XDK 2.0.20871, LTCG; read-only, C:\S4ep2-XBLA-nx). Work files in `out/hookmap/`.

- Signatures: S4ep2's 304 hook functions as struct-mask signatures (`s4ep2_sigs.json`) found in SP.xex
  (`find_s4ep2.txt`): 270 once, 2 twice (SetGammaRamp / SetPWLGamma, read by hand), 32 not found.
- State tables: render 0x83286B48, sampler 0x83287008 (12-byte records {getter, setter, default}): 208 state hooks
  agree with the signatures, 14 are placed by the table alone (`state_check.txt`).
- The rest by link order (`tools/bao_d3d_fuzzy.py`, `fuzzy.txt`) and read by hand: ClearF 82A6F800, DrawIndexedVertices
  82A71460, D3D::SetViewport 82A69360, Resolve 82A78100, InitializeApiState 82A7DA30, InitializePresentationParameters
  82A7DD10, Direct3D_CreateDevice 82A72240, UnsetAll 82A72418, SetGammaRamp 82A6C260 (the game passes 3 x 256 words,
  0x827A346C), SetPWLGamma 82A6C330 (D3D's init sets the default, 0x82A7DFAC), XGRegisterPixelShader 82A6FF68,
  XGRegisterVertexShader 82A70160.
- Argument registers (`tools/arg_regs_compare.py` against S4ep2's tree, `argregs.txt`): 272 of 275 pairs read the same.
  The LTCG forms that differ, with adapters: CreateDevice takes only the presentation parameters (r3) and writes the
  device to 0x834147C4 (`BAO_CreateDevice_hook`, device.cpp); DrawIndexedVertices (device, primitive, start, count), the
  base vertex always 0 (`BAO_DrawIndexedVertices_hook`, draw.cpp); Resolve (device, flags, rect, dest, point, level,
  colour r9, Z f1, stencil at the caller's r1+84; the slice dropped: a raw hook, draw.cpp). BeginTiling (device, flags,
  count, rects, Z; colour and stencil 0) and EndTiling (device only) stay unhooked, as in S4ep2 and the base.
- No Direct3D Present: the game's flip (Unreal Engine 3, 0x827A0E08) calls SynchronizeToPresentationInterval
  82A79478, Resolve into its own front buffer [0x834147B8], then Swap 82A7A1C0 (device, front buffer, parameters), all
  hooked. Present stays unhooked.
- Bound: 292 hooks and 1 raw hook, every address in the D3D block, none twice. Unhooked (no place found: inlined by LTCG
  or not in this build): InsertCallback, AddRef, Acquire / ReleaseThreadOwnership, Release, CDevice_Uninitialize,
  BeginRingManual, DrawIndexedTessellatedVertices, Clear, Present, the VB / IB locks, LockResource,
  LineTexture_LockRect, ArrayTexture_UnlockRect, ConstantBuffer_Unlock, CreateVertexBuffer, CreateIndexBuffer,
  SetTexture_Inline, SetStreamSource, SetVertexDeclaration, D3DDevice_SetViewport (the pointer form: D3D::SetViewport
  is hooked), Set VS / PS ConstantB, Create Vertex / Pixel Shader and CreateVertexDeclaration (inlined: the
  XGRegister functions are hooked).
- Device layout: the base's d3d.h is Katamari's (XDK 2.0.5632). Field votes over the 275 pairs (`dev_votes.txt`):
  224 of the device offsets voted keep S4ep2's values (+0), and the rest are not device fields (globals). So the
  layout is S4ep2's, carried in by name (`kDevice*`, d3d_native_state's offsets, d3d_native.h's `off::`) and in the
  inline offsets (every base line whose S4ep2 counterpart differs only in numbers), each marked "bao-nx". Checked
  in SP.xex's own code: alloc 0x6080 (CreateDevice clears li r5,0x6080), behaviour flags +0x5F48, thread +0x2B08,
  title process +0x2B0C, side buffer +0x42F0 (stw +17136), the qword at +0x2B00 from 0x832A1648 (0x...5302 = 21250),
  depth target +0x3220 (Resolve), viewport +0x32E0 (D3D::SetViewport's stores).
- Guest data addresses: caps 0x821C5E00 and the format table 0x821C5B68 (the same bytes as S4ep2's), VdGlobalDevice's
  import slot 0x82000820 (D3DResource_Destroy 82A679D8 loads it where S4ep2's loads 0x830), HiZ owner 0x83415A98
  (D3DResource_Destroy stores 0 there), XPhysicalAlloc 0x82DB3A78's no-large-pages flag 0x83393904.
- guest/widescreen.cpp's 11 raw hooks are Katamari's game code: unhooked.

### Hooks added 2026-12-15 (evening)

| Function | Address | Note |
|---|---|---|
| D3DQuery_GetData | sub_82A72C88 | RENUT_D3DQUERY_GETDATA_HOOK; Blur's query layout. Unhooked, the render thread spun at 82A72CDC |
| XGRegisterPixelShader | sub_82A6FF68 | without it every draw had pixel shader hash 0 |
| D3DDevice_Resolve (LTCG) | sub_82A78100 | r8 is DestSliceOrFace (level fixed at 0), r9 the clear colour, ClearStencil at r1+84 |

New hooks need `python -I tools/direct_calls.py --redo` before the PC build, or callers keep calling the original.

## What was taken out of the base (Katamari's game layer)

- `app/renut_config.toml`'s lists (non_argument_as_local_keep's ~6,400 addresses, setjmp / longjmp), `app/overrides.toml`
  (its function boundaries, indirect calls, switch tables), `app/config/renut_funcs.toml`.
- `app/src/cpu/hot`: hand.txt, localized.txt, localized_bulk.txt emptied (header only); prefetch_ahead.txt and
  silent_stores.txt deleted. `app/config/hot_edges.txt`, `hot_functions.txt` deleted. `app/indirect_promotions.txt`,
  `app/indirect_no_cache.txt` emptied. `pgo/`, `pgo-inplace/` emptied.
- `app/src/cpu/katamari_wmv_ffmpeg.cpp` (Katamari's WMV movie hooks at its addresses) and `katamari_stage_diag.cpp`
  out of the build and deleted; `tools/make_katamari_tomls.py`, `dist/switch/katamari-nx`, the icon deleted.
- Renut's D3D hooks (`KATAMARI_RENUT_HOOKS`, app/cmake/banjo_renut_gpu.cmake) were OFF until rebound to SP.xex (the
  Direct3D map above).

## Shaders (test 5 on)

- Source: tools/dmc_ue3_shader_scan.cpp (base port 508) over disc 1 and the title update (NOT the DLC: 7,512 more, found 2026-12-21): 44,221 containers
  in out/shader_dump/raw, copied into out/renut_shader_dump. Runtime captures go there too; never build the package
  from captures alone (test 4's freezes).
- The console's saved shaders (sdmc:/switch/bao-nx/shader_capture: each one the package lacked, and every draw with it
  dropped) go into out/renut_shader_dump with every package: `py -3 tools/bao_shader_capture_check.py <its copy>` must
  say PASS. Test 14's black Deathstroke and Bruce Wayne were 388 of them, saved since test 5 and never added (fixed for
  test 15: translated alone, about 90 s, and merged into the release table and package; out/shader_add_test15).
- The package is beside the NRO (deko3d_glsl.bin, 125 MB, BANJO_RENUT_RELEASE_SHADERS ON, tools/build_switch.bat
  RELEASE_SHADERS=ON); it is game data: never committed or shared.
- Full rebuild of the shader side: renut_shader_cache_gen 41 min, switch_shaders.ps1 2 h 39 min, the variant cache
  about 25 min after 12 min of reading the GLSL. Python 3.14's zstd for the dictionary tools: PYTHONPATH=out/py_shim.
- deko3d_prepare.txt holds the variants recorded runs drew, not every default version: those load when first needed.

## This PC

The base's scripts name VS 18 Build Tools, MSYS2 clang 22 and Python 3.14. This PC has the VS 2022 Build Tools (MSVC
14.44), LLVM 20.1.8 (C:\Program Files\LLVM) and Python 3.13 (3.11 is first on PATH and cannot run the base's tools: they
use 3.12 f-strings). `tools/pc_env.bat`, `cfg_host.bat` and `build_host.bat` are this port's versions for it.
