# Sync with the ultimate base

LAST: the base commit this port is at. The next sync takes LAST..NEWEST (docs/syncing-a-port-prompt.md).

LAST = 65840983 (2026-12-18)

## 2026-12-18: c6a1beaa -> 65840983

20 commits, base ports 758-960 and 971-973 (as the commit titles list them): the memory predictor's trail and run-ahead,
game-code batches 4, 5 and 8 (codegen and post-codegen edits), ReXGlue v0.15.0's fixes, the unhooked Direct3D check,
pgr3-nx's render thread and GPU rounds, the tiled-frame resolves, the natives library (PGR3, PGR4, Katamari's SDK
natives), LSFG's GPU work cut, MAKO Scaler, uam patches 15-19, the composite hook keys, Katamari's draw-thread host code,
the Hydro Thunder and Space Marine ports, and port 950's fix.

How it was taken: tools/ult_range_merge.py (new here): one three-way merge per file over the whole range (ours = this
port, ancestor = c6a1beaa, theirs = 65840983), with ult_port_sync.py's skip list and HAND list. The base's own
ult_port_sync.py --range applies commit by commit and its dry run gave 79 files with conflicts (out/ult_port_sync.txt);
one merge per file gave 4 (out/ult_range_merge.txt): 209 merged clean, 261 copied (new in the base), 5 HAND, 651
skipped (docs, Katamari's own files, dist, pgo).

### Conflicts and how they were resolved

| File | Resolution |
|---|---|
| app/CMakeLists.txt | bao-nx's AUTHOR and VERSION kept; the rest the base's |
| app/src/renut_engine/gpu/render/draw.cpp | both include blocks: the base's `rex/filesystem.h` and bao-nx's `bao_sync_view_skip` declarations |
| tools/switch_shaders.ps1 | the base's `$py` / `-PcBuild` form (port 918), with this PC's Python 3.13 as an extra fallback |
| sdk/src/input/switch/switch_input_driver.cpp | the base's port 934 form (rex/input/switch/combo_also.h), bao-nx's `last_poll_ns` slot field kept |

### HAND files (this port's own Direct3D layout, XDK 2.0.21250)

d3d_native.h, d3d_native_state.cpp, hooks/device.cpp, hooks/resource.cpp and hooks/shader.cpp three-way merged by hand.
Only hooks/resource.cpp conflicted: the base's new raw AddRef / Release hooks (port 717 form, AddRefAtBase and
ReleaseAtBase) placed at Batman's addresses, sub_82A68208 and sub_82A68280 (the reference count at +4 in both, as
Batman's). The base's auto front buffer (port 951) uses D3DDevice_CreateTexture, already hooked here (sub_82A6E190).
No other new guest address in the range outside skipped files: Katamari's addresses only in the new
app/src/cpu/hot/sdk/katamari_sdk_*_natives.h (not included, below) and in comments.

### Base files taken whole

The base's reference docs and notices this port had not changed (equal to c6a1beaa's but for line endings) are taken at
65840983: README.md, THIRD_PARTY_NOTICES.md (MAKO Scaler's notice: its code came in with the range), docs/README.md,
building.md, changelog.md, game-code-ideas.md, katamari-notes.md, memory-predictor.md, off-by-default.md,
porting-a-360-game-prompt.md, rebasing-a-port-prompt.md, shader-variant-predictor.md, ultimate-fixes.md, xdk-notes.md,
and the new syncing-a-port-prompt.md.

### Keys

- RENUT_KATAMARI_SDK_NATIVES: OFF here (on in the base). Katamari's addresses; Batman's hand.txt lists none. Batman's
  own set would come from tools/natives_find.py and port_natives.py.
- RENUT_HOT_OPT_ROOTS: left ON, harmless: its include is guarded by `__has_include("hot/banjo_hot_opt.inc")` and this port
  has no such file (the base's is Katamari's list, skip-listed).
- banjo_xma_frame_cache = false (Katamari's line) taken out of app/bao_switch_defaults.toml, as the porting prompt says:
  the base's default (on, exact) applies.
- Katamari's new toml lines (banjo_renut_smaa_after_ps, banjo_renut_composite_after_ps, banjo_renut_ui_follow_ps) are
  Katamari's shader hashes and change the picture: not taken.
- No key turned on in this game's toml by this sync.

### Regenerated and rebuilt

- rexglue (tools/build_host.bat rexglue): 276 steps, exit 0.
- Codegen and post-codegen (tools/codegen.ps1, tools/post_codegen.py): exit 0, all 115 steps; no
  "WARNING unhooked_d3d_check" in the codegen log. The first run stopped at step 86 (store_cards.py, MemoryError while
  another project's build used the PC's memory; it truncated one unit); the rerun was clean.
- XenosRecomp (the PC build's translator only: ninja -C app/out/pc/xenos_recomp/build XenosRecomp): 3 steps, exit 0.
- PC uam (ninja -C out/deko3d_tools/uam-build uam_tool, MSYS2 MinGW): 13 steps, exit 0 (uam 1.1.0, patches to 19).
- Shader package (tools/switch_shaders.ps1, tools/renut_release_shaders.py): 44,247 shaders compiled (2,078 vertex,
  42,169 pixel), 0 failed; 1,118 MB of GLSL to a 102,784 KB deko3d_glsl.bin; release layout exit 0.
- DKSH cache (tools/deko3d_variant_cache.py over the PC's and the console's pipeline lists, merged with the console's
  cache, then --prune to the new package, --dksh-level 19 against a dictionary retrained on the new variants (4.58x);
  --export-variants without --generic): deko3d_shaders_sync.bin, 60,657 variants, version 2, 108,642,905 bytes;
  deko3d_variants_sync.txt, the 15,152 variants the pipeline lists used, every key checked against the cache. The
  cache's keys are fnv1a64 hashes of each variant's GLSL, so variants whose text the sync changed are misses, not wrong
  shaders; the console compiles those it meets and the next merge picks them up.

### Checks

- Python tests: 83 run. 77 pass (some only with LLVM clang in place of devkitPro's MSYS2 clang64, or with Python
  3.13 for numpy). Three test Katamari's tree and do not apply here (localize_batch1, port_natives,
  katamari_composite_hook). Two fail on the base's own stale checks, the base's copies identical to ours:
  resolve_clears_held (looks for 'h.args[i]', which a later JoinClear loop in FlushHeldClears now also holds;
  queued.cpp is the base's except the game's two XDK layout lines) and pgr3_gpu_round's first check (its stand-in Stream
  lacks the 'used' field port 899 added; its other five checks pass). build_stamp_test needs cmake on the PATH and was
  not run here.
- uam_final_check (first 5,000 pixel shaders): as shipped no overwrites; with the guards taken away 302 overwritten and
  all 302 caught. uam_pgr3_gpu_round (5,000 shaders): 4,967 the same, 0 differ, 33 the checker cannot run; all OK.
  Both are a sample of the 44,247.
- C++ tests: all 37 pass. CMake tests (hot_ld_by_name, peers_tew_914, peers_tew_919): pass.
- No conflict markers in the 499 changed files.
- Switch compile check (aarch64-none-elf-g++ -fsyntax-only with the Switch build's own flags, the stale precompiled
  header left out) over the 96 changed app and sdk sources: 86 pass. Not covered: smaa.cpp and ui_scale.cpp (they
  include host-shader headers only a build generates), XenosRecomp's shader_recompiler.cpp and the six sdk/src/codegen
  files (PC tools, built above), fiber_posix.cpp (Linux and macOS only). The check found one merge error, fixed:
  switch_input_driver.cpp defined input_menu_combo_also twice (the base's port 934 copy and the port's older one).

### Steps left

- Console (needs a Switch build): the synced build against test 11 on the game's own scenes
  (tools/console_scenes.py); tools/fixed_ctx_check.py after the Switch build; the console's pipeline list and cache
  merged after the run.
- Per game, as the base's prompts now ask: the memory predictor's trail and run-ahead rules (a miss-census PC
  recording), Batman's own SDK natives (natives_find.py / port_natives.py), the RENUT_PIN_HOT_CODE list, a
  RENUT_LATE_FORMS_CHECK run, the fourth core (switch_thread_cores).
