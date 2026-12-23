# bao-nx progress log

Newest first. Each entry: what was done, what broke, the cause, the fix, with the evidence.

## 2026-12-23, session 3: test 21's logs (37eef2d5); 0.5.0 Beta built (8c5a45ee), not run yet

- Test 21, about 37 minutes of play: no crash. Stand-ins at most 6.7 % of pipeline binds in a 10 s window and gone within
  10-20 s (test 20's ship: 16-23 % in every window). Mostly 25-30 fps in the last ten minutes at 1020 / 768 MHz, 20-23 in
  the heavy stretches.
- Memory: heap taken 1,796 -> 1,943 at most -> 1,899 MB, never handed out over 300 MB at the end. Test 20 in about the same
  time: 1,839 -> 2,431 and 83 MB left. Test 20 had frame generation on for part of it, test 21 never: a suspect, NOT proven.
- What broke: bao_heap_snapshot_every never ran. BAO_TEST_ROWS is defined for the target renut only, memory_report.cpp is in
  banjo_renut_gpu, so its default was 0. Still to fix for the next test build; "bao_heap_snapshot_every = 10" in bao-nx.toml
  turns it on in any build.
- Of the 1,149 variants test 21 needed that no list had, 588 (51 %) were among the 63,083 predicted ones.
- Release defaults: handheld 960x540 and the lighter effects (app/bao_switch.toml); clocks stock.
- The installer now compiles 21,953 recorded variants and 109,499 more (stand-ins with their vertex layouts, predicted ones:
  tools/deko3d_variant_cache.py --export-all). Only the recorded ones are prepared at each start.
- Final NRO: PGO + LTO, BAO_TEST_ROWS=OFF, 92,750,616 bytes, sha256 f0fbe2a3...d89c; service check vs abe86985 PASS;
  fixed_ctx_check 61,400 functions, 0; no recorder. Profile check: memory_report.cpp lost its profile (diagnostics only),
  0 to 3 functions changed in the six others looked at. Package: out/2026-12-23_beta050.

## 2026-12-23, session 2: test 21 (built overnight; not run anywhere yet)

- Stand-ins measured with test 20's own counters: 0 % of pipeline binds in the 10 s windows looked at before the ship, 16-23 %
  in every whole window there. How much of the ship's slowness that explains is for test 21 to show.
- bao_draw_compiles_turn (on): compiles for pipelines already drawing run one after another with short rests (a quarter of
  the last compile); urgent ones take turns with them, and the prebuild worker no longer waits out each one.
  sasrt_compile_threads_core = -1: any core with room, core 3 included. Both have test rows (next start).
- bao_heap_snapshot_every (10 in test builds: every 5 minutes; 0 otherwise): every heap block in use counted by size and, for
  small objects, by class; the biggest and the fastest growing go to the log. The owner of the growth is still NOT known.
- A frame capture is refused with under 256 MB of heap room.
- Predicted variants (scripts in out/test21_prep): of the pixel stages later tests needed, 88-94 % used constants another
  shader already had. Each shader gets those of shaders with the same constants, ranked by how often its kind is drawn.
  Exam from test 14's and 17's lists: the best 60,000 hold 57 % of the pixel stages needed later, 10,000 vertex stages hold
  28 %. (The ranking was tuned on the same exams.) 63,083 new variants compiled, 0 failed; not in deko3d_prepare.txt.
- What broke: (1) the first link: a setting declared in an anonymous namespace, and _end, which libnx does not define.
  (2) The first NRO had lost its profile for 98 functions of plume_deko3d.cpp, 56 of pipeline.cpp and 8 of textures.cpp: GCC
  finds a function by name and line, and the edits moved the lines. tools/pgo_keep_lines.py writes #line directives after the
  changed hunks (3, 1 and 0 now: the functions really changed). The build log says nothing about such a loss: run
  tools/pgo_profile_check.py on every file with added lines.
- Final NRO from 37eef2d5: 92,754,712 bytes, sha256 ed7672b9...9048; service check vs abe86985 PASS; fixed_ctx_check 61,400
  functions, 0. Package: out/2026-12-23_test21 (178,886 variants, 0 of the console's own missing).

## 2026-12-23, session 1: test 20's logs (abe86985); shader files for a retest, no build

- The crash (00:13:14): std::bad_alloc in S4CaptureCompleteLocked, 1.6 s after "menu shortcut: frame capture (L3 + R3)".
  Heap room 1.1 MB. The capture is off by default (s4ep2_frame_capture, s4ep2_capture_combo), so not in a release.
- Memory still filled over that session (36 minutes): heap taken 1,839 -> 2,431 MB, never handed out 644 -> 83 MB; guest
  memory only +12 MB. The owner is NOT known (half-minute steps follow neither pipelines, targets nor guest memory: r 0.33
  at most). A longer session could run out without a capture. Next build: the heap walk and the allocations by owner.
- The cargo ship, CPU 1785 / GPU 768: 16-21 fps, GPU 37-43 ms a frame, main pass 24-31 ms (1,300-1,700 draws), SyncColorView
  4 ms. On entry 79 shader stages got the generic stand-in; 103 waited in all and only 2 were swapped in the next minute. The
  uam thread (core 2, 81 % busy) took only the prebuild's urgent compiles (64 of 0.7 s): urgent ones always go first
  (ssasr_gpu_round_urgent), so the draws' queued ones starved. Likely, not proven, the reason the GPU was that slow: the ship
  is also a heavy scene. Late occlusion answers were looked at and are not the reason (about 20-100 queries a frame there).
- Speed: 147 busy windows (700 draws or more) at 1785/768: median 29.0 fps, 6 % under 25. At CPU 1020 only 10, with the GPU
  at 614 and not 461 as in test 18: no fair comparison of PGO + LTO at stock yet.
- out/2026-12-23_test20b: the console's cache (561 new) plus the 131 its list still lacked: 115,803 variants, none lost or
  changed; deko3d_prepare.txt 20,804 lines. The release's variants.txt is to be made from this one.
- For the next build (not written yet): the draws' compiles take turns with the urgent ones; the uam thread on core 3 (46 % idle
  in the ship); a capture refused when memory is short; predicted variants for places nobody has played.

## 2026-12-22, session 11: getting release 0.5.0 ready (sources and installer; no NRO built)

- 456 shaders no package of ours had: tools/dmc_ue3_shader_scan.cpp gave up on 7 packages (Bank_A1_Static 279,
  GothCorp_A2_Anim 117, SteelMill_A1 24, MadHatter_A4 23, MadHatter_A5 8, GothamBridge_B2 3, JokerDream_S3 2). Cause:
  libmspack's lzxd.c skips a pad byte after a stored block of odd size and XMemCompress writes none. With that line changed
  no block fails and the total is 52,603 (52,147 before). None of the 456 is in any of 262 saved logs and lists, so they
  explain nothing seen so far. The installer has them; the test packages (up to test 20) do not.
- tools/bao_ue3_shader_index.cpp and tools/bao_shader_records.py: where every shader sits in the player's files, by
  position and hash (no game data), for the installer.
- Found while writing the player's settings: keys that only the SD card's bao-nx.toml had are now in
  app/bao_switch_defaults.toml: banjo_renut_smaa_after_ps (without it the resolution rows do nothing), anti-aliasing Off,
  ssasr_renut_host50_always_compare (test 14's 13 blocks) with learn_chunks 8, the audio thread's core and priority, the
  three guest lock fast paths, dynamic resolution off. Compared key by key with the settings.toml of test 17's captures;
  what still differs is the test tools and the picture options chosen on the test console. A new player's NRO would have run without them.
- Port menu: the rows' defaults for MSAA, docked resolution, dynamic resolution and anti-aliasing are the built-in ones.
  The test rounds' twelve rows show only with BAO_TEST_ROWS=ON (CMake; off). Checked with -fsyntax-only both ways.
- An independent check found the five-block list above (test 11's) in my first version, and the installer's failure
  handling: a dead worker, a full disk, a second tab or one bad shader stopped or hung the page. Fixed in both.
- Version 0.5.0 in app/CMakeLists.txt (proposed). Logs on in the player's toml, as MUA2's release.
- Installer (its own repository): the shader step makes one shader at a time and keeps finished ones in the browser, so a
  closed page goes on. Tested with 141 shaders: Node (disc folder, update package, 12 DLC packages) and headless Chrome
  (closed at 35 %, opened again: 46 kept, 72 made), both packages byte for byte right. About 0.65 s of one thread a shader
  here, so about 9.5 thread hours for all. Not tested: all shaders in one run, an .iso (none on this PC), the console.
- The page's GLSL against the PC build's, 60 shaders: 1 the same, 59 with the same three statements written inline.

## 2026-12-22, session 10: test 20, PGO + LTO, packaged (not run yet)

- Built in app/out/switch-pgo-use (BANJO_PGO=use, LTO, 3 jobs; every other option as the recording build's), 16:10 to 16:44,
  exit 0. app and SDK sources as 30ecde24, stamp abe86985. NRO 92,603,160 bytes (test 18: 85,119,768).
- pgo_profile_check.py: textures, draw, queued, renut_recomp.115 and .151: 2,727 functions, 0 not in the profile, 0 changed.
  Service check PASS; fixed_ctx_check 61,398 functions, 0 problems; no gcov symbol left.
- Shader cache: 115,111 variants, 212,952,355 bytes; 0 missing from test 18's and 19's shipped and console caches. Prepare
  list: 19,859 lines (19,575 in test 19).
- To judge on the console: frame rate against test 18's slow windows (20 to 25 fps), draws that waited for a compile (17 in
  test 18, 7 in test 19), Rendering thread Shared against First.
- Folder: out/2026-12-22_test20. Code generation is allowed again; the next change of generated code needs a new recording
  for its own functions' counts.

## 2026-12-22, session 9: test 19's recording is in and merged; ready for the PGO + LTO build (not started)

- renut_034.log, build 30ecde24e5: 15:22 to 15:37 with two breaks at HOME, about 10 minutes of play at stock clocks, no error line,
  no crash. banjo_pgo_2.stream: 679 of 679 objects carry the recording build's stamps; banjo_pgo_1.stream: 0 of 676 (an
  older build's, left out). Merged alone into pgo-inplace/: 679 .gcda files, no mismatch.
- No app/ or sdk/ source and no generated file changed since the recording build. app/out/switch and switch-pgo-gen differ
  only in the PGO and LTO options, paths and the time stamp. Until the build: no code generation, no post_codegen
  (tools/pgo_cold_copies.py would read the new profile and change the code under it).
- A second, unseen exam of session 8's shader cache: 7 draws waited (2.9 s in all), 6 of their 7 stand-ins are in it.
  97 variants were compiled on the console; they and the session's layouts are being merged (out/test20_prep).

## 2026-12-22, session 8: the stand-in shaders compiled for the whole game (cache only; not on the console yet)

- tools/deko3d_variant_cache.py --layout-cross (every vertex shader's stand-in x every recorded layout) and --checkpoint
  (abe86985). Exam with data up to test 17: 17 of test 18's 17 draw waits. 261 of 2,616 vertex shaders have no layout yet.
- Compiled on the PC with --generic --shipped-only and the layouts of tests 16-18: 48,358 new, 0 failed, about 15 min of
  compiling with 8 jobs (session 7's "near 3 h" was wrong). Checked: 114,738 variants, none of the 66,380 before lost or
  changed, none of the console's test 18 cache missing, test 18's 113 keys all in.
- out/test20_prep/deko3d_shaders.bin: 212,324,688 bytes, sha256 a0c99190... (117,008,233 before).
- deko3d_prepare.txt stays without the stand-ins: the console prepares every line of it before the game (19,243 in 24 s).
  Never --export-variants with --generic; --layout-cross refuses it. The final merge: the normal lists with the export
  first, then this cache as --merge with the recording session's lists and layouts.

## 2026-12-22, session 7: shaders without playing the whole game; studied, nothing changed

- The archives are covered: 52,147 shaders from disc, title update and DLC (base port 508's scanner); 1,541 shaders the console
  ever saved, 0 missing (bao_shader_capture_check.py). What the console still compiles are variants (state, vertex layout).
- Test 18's session as the exam, data up to test 17 only (113 new cache keys; 83 of the compiles named in the logs):
  - All 17 "a draw waits" compiles (4.56 s) are vertex shaders' stand-ins: only their raw vertex input constants (1430+) are
    set (pgr3_gpu_raw_vertex_inputs). Crossing every vertex shader with the 93 vertex layouts recorded gives the exact keys
    of 17 of 17 (334 tried). For all 2,616 vertex shaders: about 43,000 variants; 8 % have no recorded layout that feeds them.
  - deko3d_variant_cache.py --generic alone: 0 of 113, but 8,931 keys the merged cache lacks (likely the DLC's shaders').
  - deko3d_variant_predict.py (base port 509): 42 of 113 at score 0.1 (about 228,000 variants), 48 at most (about 600,000). Only
    2,042 of 49,531 pixel shaders have been drawn so far, a small sample for it.
- The other compiles are made by the prebuild thread while the draw uses its stand-in: no wait, the same picture.
- Proposal: a --layout-cross option for the cache tool (stand-ins for every vertex shader and layout) plus --generic: about
  52,000 to compile, near 3 h of PC time at the rate of test 5's 44,247 (2 h 39 min), about 90 MB more on the card.
- The scripts of the exam: out/logs/ (layouts.py, layout_keys.py, pscore.py, what.py, run.py).

## 2026-12-22, session 6: test 19, the PGO recording build (30ecde24), packaged; not run yet

- The recording build. Folder app/out/switch-pgo-gen (test 10's), brought to
  app/out/switch's 163 options first (it still had the CAS and fence fixes ON); only PGO, LTO and paths differ now.
- Code generation 0 errors, 35 prefetch rules in (test 18 had 35 too; its notes said 39, the length of the list). The four
  natives are in place for the first time. 1,222 steps, exit 0, 40 minutes, 22 of them the 512 LTO partitions (3 jobs).
- Checks: service check vs 30b0d929 PASS; fixed_ctx_check 60,176 functions, 0; gcov_info section present; cache 66,380
  variants, 0 missing from test 18's shipped and console caches. Package out/2026-12-22_test19_recording, NRO 9c5aa086...
- UNTIL THE FINAL BUILD: no change to app/ or sdk/ sources, no code generation, no post_codegen (its steps read
  pgo-inplace and would change the code under the profile). Then: tools/pgo_merge.py <pgo folder> pgo-inplace
  --gen-build <this ELF> (test 10b's stream may still be in the card's pgo folder: take this session's only).

## 2026-12-22, session 5: what is left before PGO + LTO (for test 19; nothing built, nothing measured on the console)

- CORRECTION to session 4: the occlusion queries are not 7.9 ms of a slow frame. Stacks of UE3's render thread (tests 17 and
  18, sampling on): any query function on the stack in 6.8 % of its samples (boxes sub_82623808 3.4 %, answers sub_827A3888
  3.2 %), about 2.6 ms a frame. The regression's figure was mostly the busy places themselves. 705f4435 already cuts part of it.
- That thread is ready to run but without a core 6 % of the time (24 slow windows: 100 less CPU less samples waiting in the
  kernel; 4-12 %), about 3 ms a frame. All game threads take 10 ms turns at 0x3B on cores 0-2, which are 74-82 % busy.
- New live menu row "Rendering thread" (bao_render_thread_first, default Shared): First = priority 0x3A, pinned to core 0,
  set by the thread itself at its Swap (src/bao_render_thread.cpp). Upper limit about 6 %; blur-nx got nothing from raised
  threads with its four cores full. To watch: audio gaps, the main thread. The three files compile with the Switch flags.
- Nothing else open in the audit is large for this thread in slow windows: the GPU (23.5 ms) and Renut's thread (21.3) are not
  the limit, main-thread and audio rows free core time only, tuned copies are a guess of 1-3 %. memcpy and memset are 1.6 %.
- So PGO + LTO is next (2026-12-22: nothing else significant is left; not built yet).

## 2026-12-22, session 4: the plan looked at again for one large gain; proposal, nothing built

- Slow windows (49 of tests 17 and 18, under about 24 fps): frame 48.2 ms, 1,051 draws, 168 occlusion queries; Renut's
  render thread 21.3 ms, GPU 23.5. In none is either over 33 ms: UE3's render thread (37-40 ms CPU a frame) is the limit.
- What it does when it does not run (tests 17 and 18, stacks): 4.1 % asleep in the game's own Delay (sub_82DA9E80), 2.6 %
  waiting for Renut's queue (QueueFrame). The rest is other threads on the same cores (328 of 400 % busy).
- Frame time over 107 windows = 20.9 ms + 2.00 per 100 other draws + 4.68 per 100 queries (95 %: 3.5 to 6.1; R2 0.74). In the
  slow windows that would be 7.9 ms for the queries. A correlation: places with many queries may be costly for other reasons.
- Proposal: (1) PGO + LTO moved up from last: SASRT's render thread 30.9 -> 24.6 ms, game thread 29.8 -> 24.6, fps +9.2 %
  (docs/hand-and-machine-optimising-guide.md). (2) Before it, the queries' path on the render thread, as code changes make a
  profile stale. PGO comes last.

## 2026-12-22, session 3: test 18's logs (30b0d929): the memory predictor shows no measurable gain; no crash

- Two sessions at 1020/460.8, 960x540: renut_032 (3 min 25 s, CPU sampling on), renut_033 (5 min 35 s, off). No new crash
  record (rex_crash.log is test 17's, byte for byte), no new shader capture.
- Open city (windows with over 15,000 occlusion answers and 300 draws), each 10 s:
  test 17 on 25.4 fps at 790 draws; test 18 on 21.0 fps at 1,095 draws; test 18 off 22.2 fps at 926 draws. More draws, so not
  comparable as they stand. By draw range test 18 is 5 % faster to 17 % slower, on 1 to 3 windows each.
- UE3's render thread, CPU a frame: test 17 38.4 ms (1,016 draws) and 40.6 (1,107); test 18 38.0 (1,095) and 37.4 (926). The
  functions with rules hold 13.8 +- 1.7 % of its samples, 14.7 +- 1.1 % before. No gain or loss can be told: these comparisons
  cannot see less than about 8 %, and the model said 6.4 %.
- CPU sampling off: no visible gain, so the sampler was not what held test 17 back.
- 94 shader variants compiled on the console at the end of renut_033 (avg 395 ms), none before its last minutes but 6:
  merge deko3d_shaders.bin and pipeline_list.bin into the next cache.
- For test 19: changes this small need an in-run A/B at one spot (both halves in the same place), not free roaming.
- No builds while the PC is busy with other work.

## 2026-12-22, session 2: the cost of a draw on UE3's render thread (for test 19; not built, not measured)

- Test 17's profile of that thread (3,081 samples): 72-76 % game code, flat; our renderer 23.7 %, of which CaptureDelta 5.0 %
  (left as it is) and the occlusion queries 3.0 %. Shader constant writers 2.0 %, the C runtime's memset and memcpy 0.55 % each
  (memset also about 1 % of the main and audio threads).
- Occlusion queries: the GPU's reports are in uncached memory, six reads an answer, and the game reads each query about four
  times (115,000 answers for 28,071 pairs in a window). Now the first answer is kept (g_occlusion_memo, cleared at BEGIN), a
  pair not in yet costs one read instead of up to two. state.cpp compiled with the Switch build's own flags: no warning.
- hand.txt was empty since the port was set up, so banjo_hand_memcpy / memset / constants (on) had nothing to act on. The four
  that tools/natives_find.py finds word for word are listed now: 82D935C0, 82D92110, 82A6FDB8, 82A6FE90. The copy tool puts
  them in place (trial folder). Original against native, random inputs with overlaps, 4 seeds: 952,000 calls, 0 differences
  in memory, r1 and r3 (scratch registers not compared). NOT yet run in the game.
- Expected: about 2-4 % of that thread (a guess from the shares above). The game code generation has to run again.
- Next: tuned copies of the hottest functions (out/logs/bulk_render.txt), which need the guard's check in a PC build.

## 2026-12-22, session 1: test 17's logs (3350f876): no crash; the 20-25 fps stretches are UE3's render thread

- Four sessions (renut_028-031, 19 min 21 s, 3 min 12 s, 3 min 22 s, 4 min 33 s), stock 1020/460.8, 960x540, no crash
  record. "bao late copies" is 0 in every line, also with the fence wait off: session 9's cause is still not shown.
- 20-25 fps windows of the long session: frame 43.8 ms, Renut's render thread 19.4, GPU 23.4, 804 draws. Limit: UE3's
  own rendering thread (XT@822AE270) at 80-94 % of a core; main thread 52-72 %, Wwise 48-62 %. Frame time over 96 busy
  windows = 20.0 ms + 2.33 ms per 100 draws (r 0.78).
- That thread: 76 % game code, 24 % ours (CaptureDelta 5.0 %, no "changed with no mark"). 528 functions sampled; the
  top 10 hold 22 %, the top 50 52 %, the top 200 84 %. No hot-function work exists here yet: localized lists empty
  (audit C10/C11). The stack sampler (1 ms, pauses the threads) and the GPU profile were on in the test.
- Occlusion queries answer in time in the slow windows (about 95 % of the answers 0 samples).
- Shaders: shader capture check PASS, no dropped draws in the captures. Capture frame_04_0468s: a thug without a torso.
- Next (hot functions of UE3's rendering thread): plan changed, nothing built yet.
  - Its hottest instructions mostly stand at or just behind a load (71 % by a loose test, so an upper bound): waits for
    memory, which machine copies do not remove. docs/memory-predictor.md is made for that (Katamari's main thread -28 %,
    PGR4's about -2 % for its rules alone). Batman has no rules yet (docs/ultimate-sync.md, "Steps left"): they need a
    recording from a PC build with RENUT_MISS_CENSUS=ON (PC builds only for a real need).
  - Machine copies: tools/switch_hot_bulk.py finds 256 functions with 6 samples or more (491 with 3). They come after
    the rules, and need the guard's check first. SASRT's gained 2-4 % CPU.
  - CaptureDelta: already tuned by several ports; read, nothing found to take out.
  - The recorder was built (a worktree of its own, C:/BAO-nx/census_pc; RENUT_MISS_CENSUS=ON) and
    driven by input_live_file. Three trial recordings, outdoors at Blackgate (the PC's save), about 1,900 draws a frame.
    Model at the normal clocks (--memory 200, docs/game-code-ideas.md batch 5): the render thread (thread 7 there) waits
    36-39 % of its time, thread 6 37-42 %, the thread with the audio code 9-11 %.
  - One round (--top 60 --least 0.0005): 21 rules, on the recording the search did not see render thread -5.5 %, thread
    6 -1.2 %, lines from the memory +5 %. The trail alone (652 loads): render thread +1.4 %, memory lines +108 %: not for
    this game's render thread. Model only, not on the console; the open city still has to be recorded (console save).
  - The open city (a console save, North Gotham: a rooftop corner, a high ledge, the street by the theater):
    the render thread waits 34-41 % of its time in the model. The full search (3 rounds, --earlier 40, 36 minutes):
    39 rules, on the recording the search did not see render thread -6.4 %, the audio thread -0.3 %, lines from the memory
    +2 %. Installed: app/src/cpu/hot/prefetch_ahead.txt, silent_stores.txt (32 stores). The tools' four tests PASS (with
    the installed LLVM's clang++); the 24 changed files compile with the Switch compiler. They need a code generation
    and post_codegen before the build. Not on the console yet.
  - Test 18 built from 30b0d929 (code generated again: 38 minutes; 261 steps, 17 minutes, exit 0) and packaged in
    out/2026-12-22_test18. Checks PASS; 5,592 prefetches in the NRO (5,541 before), the same 301 hooked functions, cache
    66,030 variants. Two sessions asked for: CPU sampling on (against test 17), then off (the true frame rate).
  - Copies for the render thread alone: 40 functions, 34 % of that thread's samples in test 17
    (out/logs/bulk_render.txt); not installed, they need the guard's check first.
  - Port menu row "CPU sampling" (switch_profile_stacks): off for true frame rates, on for a profile. Syntax-checked only.

## 2026-12-21, session 9: test 16 crashed; strict atomics were not the cause; late texture copies suspected

- Test 16 (0a1e14fd, renut_027, strict atomics confirmed on in the log): memory fault after 9 min 26 s, in sub_8290FC00
  again (test 15's function). Session 8's atomics theory did not hold; it was reported as the cause without proof.
- The bad block comes from the game's cold storage: sub_827AC770 moves blocks unused for 30 ticks (animation data; script
  bytecode through sub_827ACAC8) into the unused bytes of its textures, sub_827AC5E0 copies them back. An animation block
  came back holding what looks like script bytecode.
- The game moves texture memory with memexport copies (sub_827AA570 to sub_827ACFA8) and takes them as done at the D3D
  fence (sub_827AB018, sub_827AAFC0). Renut completes the fence at once and writes the results back a frame or more
  later. The logs of tests 14-16 list page-aligned 8-128 KB export windows. fnxf_xiii had the same fault (port 170).
  Strong evidence, NOT proven: no log yet shows a stored block being overwritten.
- For test 17: banjo_fence_waits_exports on (menu row "GPU memory copies"), and a 10 s log count of late copies that go
  over the CPU's writes ("bao late copies"). Syntax-checked only.
- Missing ground and black characters (capture 410 s: 62 draws dropped): 593 shaders of the Initiation DLC. The scan of
  2026-12-15 never read /c/BAO-nx/dlc (out/shader_dump/dirs.txt), against what bao-notes said. All DLC scanned now: 7,512
  shaders missing from the package, all 593 among them; translated and packaged for test 17
  (52,147 in all, 0 failed; out/shader_add_test16).
- Test 17 built from 3350f876 and packaged (C:/BAO-nx/out/2026-12-21_test17); all checks pass, not yet on the console.

## 2026-12-21, session 8: test 15's crash solved from the logs; test 16 prepared (not built)

- Test 15 (a2ac7083, renut_026, challenge level, 7.5 min): memory fault in sub_8290FC00 reading guest 0x50434183. Its
  caller sub_8290FCF0 took a data block at 0x493C2000 (through sub_8290D980's handle lookup) and added the block's first
  word as an offset; the dump's bytes there are live UE3 script bytecode (JumpIfNot at +0, fixed-up object pointers).
  The script dump fired (0 frames running, the 256-call ring logged). 0 dropped draws all session (the shader fix holds).
- The same class as every memory fault since test 6 (c5eb47c7, 09663052, 17e160cb, a2ac7083): one block of UE3 memory
  with two owners, found later at a random place.
- Ruled out with the data: the SDK critical sections (sequentially consistent atomics); the heap's page bitmap (port
  474, tested equal); CRT copy natives and hand natives (none bound in this port); the interlocked rewrite (idea 207):
  all 695 adds and 77 sets checked against their original instructions, 0 differences; Deadpool's async read race
  (FArchiveAsync's counter wait is sub_8279AF80, counters at +232/+236; with pgr3_io_async_min_kb 0 the read and its
  completion routine sub_8279AF18 run on the waiting thread); Deadpool's two I/O fixes (already on).
- The cause: 727 of the game's 903 lwarx/stwcx. operations have no lwsync or sync next to them (the 360's Interlocked
  functions carry no barrier; its in-order cores never reordered around them). The build ran them as relaxed ldxr/stxr
  with split fences (RENUT_GUEST_CAS_FIXED / RENUT_GUEST_FENCES_FIXED on), so on the A57 a reference count's drop or a
  free list's update can pass the writes before it: an object freed and reused while another thread still writes it.
  deadpool-nx and dmc_devil-nx (UE3) turned the same two keys off as their "UE3 ARM64 safety defaults".
- Test 16 (not built; needs the green light, and Cap360-nx's PGO build was running at 3:50 PM): bao_strict_atomics (on;
  port menu "Guest atomics" Strict / Fast, next start): the compare-and-swap, and now the interlocked adds and sets too
  (sdk/include/rex/ppc/interlocked.h read g_rex_guest_cas_seq_cst; before, only REX_GUEST_CAS did), as ldaxr/stlxr with
  a compiler barrier, and full fences. CMake options RENUT_GUEST_CAS_FIXED / RENUT_GUEST_FENCES_FIXED off (also in
  out/logs/run_build_switch_test16.bat; the cache holds ON). A start-up line logs "[bao] guest atomics: strict|fast".
  Whole game code recompiles. Forms checked with devkitA64 (each has its ldxr/stxr and ldaxr/stlxr path).

## 2026-12-21, session 8: test 14 results, test 15 (a2ac7083)

- Test 14 (renut_025.log, 17e160cb2a): red characters fixed. The marked compare held all session (no "changed with no
  mark"). Story at stock: 26-45 fps, GPU 17-25 ms in the heaviest windows, one 84 ms render-thread hitch. Audio queue
  9-11 nearly all session, 0 drops. Challenge level: no crash.
- Black Deathstroke and Bruce Wayne (captures frame_01_0370s, frame_02_0374s against Batman's frame_03_0382s): their
  body meshes drew in the depth prepass (vs B411E813) but their colour draws were dropped, 19 and 15 a frame, all
  kDropHostShader; the clear colour showed through the depth. Cause: 388 pixel shaders the console saved to
  shader_capture since test 5 were never added to out/renut_shader_dump (my miss); the log dropped 700-7,000 draws
  every 10 s for it. Fix: the 388 translated alone (88 s), merged into the release table (count changed, no existing
  line) and the package (44,635; old records identical); tools/bao_shader_capture_check.py PASS against all 948.
- Story crash at 13:53:49 (random, not tied to the spot): memory fault in sub_82267B08 under
  ProcessInternal, reading 0x142D0144 out of bytecode at 0x47157048 (FFrame Code 0x4715704D): the interpreter out of
  step with its stream. The bad-call dump never fired; 744f0cff adds a fault observer (xmemory.cpp, no header) and
  dumps the innermost three functions' bytecode.
- Test 15: 8 steps, exit 0; service check PASS; fixed_ctx_check clean; cache 64,928 (44 new), superset of the
  console's and the shipped test 14 caches; deko3d_glsl.bin shipped (107 MB). Package: out/2026-12-21_test15.

## 2026-12-21, session 7: test 14 (17e160cb; f4f682d7 the same source)

- Plan: the challenge LUT fix (91efd44f), one-file captures (3169762c), the script crash dump,
  Wwise's priority, next-start menu rows, the marked compare kept on, both test 13 console lists in the cache.
- Script crash dump (bao_script_crash_dump, on): per-thread ring of 256 script calls and the running frames; the SDK
  calls SetBadCallObserver's function before a bad-call stop, which logs each running frame (names, Code, the opcode
  byte before it, GNatives[op] at 0x833AAFE0 and whether it is a registered function, the bytes around). A GNatives
  census at the first script call.
- UE3's render thread (test 13 story profile, thread XT@822AE270: host 26.3 %, CaptureDelta 2.2, Lines64DifferMask
  1.9, memcpy 1.9, SetTexture 1.5, OcclusionSamples 1.5, QueuePrefetchedPlain 1.4, QueueDraw 1.3): every session from
  test 9 to the challenge check lost the marked compare about a minute in ("changed with no mark": 0x480-0x540 and
  0x3280 in tests 9-10, 0x580 in all four test 13 sessions), so each draw compared the whole device. The toml now lists
  every texture fetch chunk (0x480-0x6C0) and texture pointer chunk (0x3240-0x32C0) in
  ssasr_renut_host50_always_compare, plus ssasr_renut_host50_learn_chunks = 8. The rest of the host share is spread thin
  (no single exact cut found this round).
- Audio: the profiler's audio counters were already live (test 13: 39 of 42 windows non-zero); my earlier "always 0"
  was a misreading. switch_thread_priorities = "AK::EventManage=0x3A" (one above the guest's 0x3B); audio log on.
- Port menu rows, next start: Raw vertex inputs, Script check, Audio buffer log, Audio engine core, Audio engine
  priority (default choice = the code default; choosing it removes the line).
- Build: 502 steps (func.h, included by all generated code, carried the observer declaration), exit 0. My edit script
  wrote LF into four files; bc521348 / f4f682d7 put each file's own endings back (mtimes kept, no rebuild).
- Cache: 5 lists (3 with raw inputs), --merge the challenge check's console cache: 64,837 variants (840 compiled, 0
  failed), prepare list 18,170. Superset of both console caches and test 13's shipped one (0 missing). Service check vs
  05ffa293 PASS; fixed_ctx_check clean. Package: out/2026-12-21_test14, NRO sha256 4bb9ec2e...ea44.

## 2026-12-21, session 6: the challenge check (test 13 build 05ffa293, one toml)

Sessions renut_023 (08:43-08:48, two captures at 110.9 s and 119.5 s, then the AO, light shafts and half-res rows set
back, then Shadows to Game) and renut_024 (08:48-08:50, Shadows Game, set back to Lower). Stock clocks, 960x540
(scale code 4). Neither session reached the challenge-level crash; the script check tripped only on its known start-up
false positives (Result 0000FFFF in functions that return nothing), 251,197 trips counted in 023.

Red characters, found: the colour-grading LUT. The final post-process draw (639) samples a 16x16x16 3D LUT in slot 4,
built from 16 resolves of 16x16 tiles of a 512x16 target (BBCA0C70, tiles 32 pixels apart) into its slices. The target
took the scene's 0.75x scale (384x12, LUT 12x12x16). In the strip each 12-pixel tile's first pixel is the previous
cell: R 255 where 0 belongs and the previous slice's blue (images 266-267). The LUT sent "no red" to full red, so dark
areas turned red. The HDR scene before it (images 218, 233) is correct; the red first appears in the tonemap's output
(image 288: R mean 0.21, G 0.13, B 0.13). Fix (graphics_options.cpp, SurfaceRenderScale): the existing 1x rule for
tall LUT strips (asura_renut_stacked_resolve_alias, on in BAO) also takes the wide shape (height <= 32, width >= 256).
In all 13 captures on hand the only target of that shape is this LUT. At 1x scale (boosted clocks, 720p) there is no
offset, which fits the red showing only at stock.

Audio (audio_switch_buffer_log, first data): in 023 the output queue reached 0 three times and 3 or fewer ten times
(missing256 up to 12); in 024 twice. The fill gaps stayed under 28 ms. The dry spells sit at the level start and loads
and one hitch at 08:45:59 (that window's 1 % low was 1.66 fps). The producer runs at real time with no surplus, so a
stall drains the queue. Not yet tied to what the crackle sounded like.

Captures: each capture held 500+ small files and the copy off the SD card was very slow; the writer now packs a capture
into one capture.pack (3169762c, test 14).

## 2026-12-21, session 5: test 13's logs (05ffa293)

- Runs: renut_021 (story, 22:37-22:45, ended without a crash record) and renut_022 (challenge mode, 22:45-22:53).
  Both stamped 05ffa29308. Shader prep: 17,022 variants in 20.4-21.6 s, 0 compiled on the console.
- Story, stock 1020/460.8, 960x540: 31-37 fps (test 12 at its spot: 27.7-32.4); boosted 1785/768: 43.7-47.9 (test 12:
  40.0-41.5). The spot may differ, so approximate. Later heavier scenes at stock: 15-27 fps.
- Shader waits: story 149 compiles, 25 draws waited 5.95 s (test 12: 86 draws, 21.95 s); challenge 83 compiles, 14
  draws waited 3.58 s (an area no run had visited).
- Wwise: AK::EventManager preferred core 3, mask 0xF, 48-63 % of a core (rex_profile.prev.log); core 3 still
  58.6-61.2 % idle. Audio by ear: not yet reported.
- Challenge mode: the character select screen drew characters solid red (seen in photos; no log line explains it;
  theory: the raw vertex input unpack of a packed normal format, not proven). Then 27 s into a challenge level
  (22:52:50 load), "[bad call] target 00000000 lr 00000000 ctr 00000000" and InvalidFunctionTrap on the game thread;
  rex_crash.log's 05ffa29308 entry: InvalidFunctionTrap called from sub_82262C70 (UObject::ProcessInternal), under
  ProcessEvent (sub_82262E28) and the script chain of tests 5 and 6. Third crash in this subsystem; this one is the
  interpreter's own GNatives[*Code++] call (most likely: a null native for the opcode read), where test 5 was
  EX_LocalVariable's null property. bao_script_check was off; its ring is dumped only when a check trips, not at a
  fatal, so this crash left no script names.

## 2026-12-20, session 4: test 13 (05ffa293)

- Plan (the fourth core added, since it may be used where it brings
  significant performance gains): the shader cache rebuilt with test 12's raw-input layouts, the level readback's
  flush cut to its bytes, Wwise's thread preferring core 3 (switch_thread_cores = "AK::EventManage=0xF@3"; test 12:
  core 3 47 % idle), and Depth of field fixed to the game's own (no menu row, +68 never written; the key kept and
  ignored).
- Dropped after reading them: native Wwise mixing. sub_82D73078 is a 4-line feedback delay network, a serial
  recurrence per sample with the delay lines' own read positions; exact output keeps the recompiled code's
  double-rounded fused multiply-adds (REX_FMADDS_KNOWN), so NEON leaves little. sub_82D76B30 (609 instructions,
  fsel clamps over delay lines) is the same kind.
- Build: 6 steps, exit 0. Cache (tools/deko3d_variant_cache.py under Python 3.13 with out/py_shim for
  compression.zstd; three lists, --raw-inputs test 12's, --merge test 12's console cache, no --prune so no entry is
  lost): 63,530 variants (61,394 kept + 2,136 compiled), 0 failed; prepare list 17,022 (2,258 with constants 1430+).
  Service check vs 0e212c60 PASS; fixed_ctx_check clean. Package: out/2026-12-20_test13, NRO sha256 788dfe10...07a5.

## 2026-12-20, session 4: test 12's logs (0e212c60)

- renut_020.log, 18:57-19:04 (7 minutes), one spot in the open city with the camera moving, no crash. The
  rex_crash.log in the folder is from e86b629a (test 5 or 6), not this run. renut_019.log (test 11, 55812f73) sat about
  1.5 hours before the game, then 30 s of menu: no gameplay windows, so it cannot be compared.
- Shader stalls: 737 uam compiles on the console (avg 314 ms), and draws waited for 86 of them (21.95 s in all; 38 at
  18:58, 13 at 18:59, 35 at 19:00, none after). Test 9 had 486 compiles and 0 waits. Every waited compile is a vertex
  run-time variant with constants 1430+: the sync's pgr3_gpu_raw_vertex_inputs (default on, same bits). The shipped
  cache could not hold them: tools/deko3d_variant_cache.py takes those constants only from a pipeline list recorded by
  a build with raw inputs (--raw-inputs), and test 12's run is the first one. A waited compile also asks for
  FastLoad boost, which holds the GPU at 76.8 MHz (the 18:58:46 window: 17.6 fps). The uam thread took 37-53 % of core 2
  through the run. Fix: test 12's console pipeline_list.bin into --raw-inputs, and its deko3d_shaders.bin (111,958,501
  bytes, 737 added) merged.
- Depth of field: the shipped toml has carried bao_ue3_depth_of_field = "Off" (code default "Game"). Playing showed
  that Off takes away the game's atmosphere (winter haze, colour filters), so it is on by default. The log shows
  that Off also takes away the composite 438454D9A9F4731B (test 10's listing): every DoF Off write is followed by
  "Render resolution 1280x720", every Game write by 960x540. So with Off the 3D ran at 720 and test 10's 540 3D /
  720 HUD never applied (tests 10 to 12 until the setting was changed). Same spot, approximate: at stock 1020/460.8, DoF
  Game 27.7-32.4 fps against Off 25.5-27.6; at 1785/768, Game 40.0-41.5 against Off 34.9-37.0.
- Against test 9 (rex_profile.prev.log of 0966305263; other spots, approximate), gameplay windows (UE3's render thread
  40 % or more), median ms of CPU a frame. At 1785/768, test 9 (61 windows) against test 12 (6): 29.2 against 38.1
  fps; UE3's render thread 24.6 against 21.2; game thread 18.7 against 14.9; Renut's render thread 15.4 against 10.4;
  Wwise 12.3 against 8.0. Test 9 has no window at 1020/460.8 (its GPU stayed at 768).

## 2026-12-18 / 19, session 4: base sync c6a1beaa -> 65840983

- The ultimate base moved 20 commits (base ports 758-960 and 971-973) past bao-nx's last sync (c6a1beaa). Synced in one pass on branch
  sync-base-65840983 by tools/ult_range_merge.py (new): one three-way merge per file over the whole range. 209 merged
  clean, 261 copied (the port had never changed them), 4 conflicts and 5 Direct3D-layout files merged by hand, 651
  skipped (Katamari's and other games' trees). Details, the keys and the steps left: docs/ultimate-sync.md.
- Conflicts: app/CMakeLists.txt (kept the game's author and version), draw.cpp (both include blocks),
  tools/switch_shaders.ps1 (the base's form plus the Python 3.13 fallback), switch_input_driver.cpp (the base's
  ComboAlso plus our last_poll_ns). The base's new AddRefAtBase / ReleaseAtBase raw hooks went in at Batman's
  sub_82A68208 / sub_82A68280 (hooks/resource.cpp).
- RENUT_KATAMARI_SDK_NATIVES is OFF (Katamari's own functions); Katamari's new picture-changing toml lines not taken.
- Regenerated: rexglue, codegen + post-codegen (115 steps; the first try hit a MemoryError at step 86 while another
  project's build held the PC's memory, the rerun was clean), XenosRecomp, PC uam, the shader package (44,247, 0
  failed), and the DKSH cache (deko3d_shaders_sync.bin, 60,657 variants, 109 MB; deko3d_variants_sync.txt, 15,152).
- Checks: 77 of 83 Python tests pass, 3 are Katamari's, 2 are the base's own stale checks, build_stamp_test needs
  cmake on the PATH; all 37 C++ and 3 CMake tests pass. Switch compile check: 86 of the 96 changed sources pass, the
  rest not compiled for the Switch or needing build-generated headers; it caught input_menu_combo_also defined twice
  in switch_input_driver.cpp (merge error, fixed).
- Test 12 (0e212c60, normal build, release shaders, no PGO / LTO; 1,222 steps; test 11's toml unchanged): the sync
  alone. Ships the new deko3d_glsl.bin, deko3d_shaders.bin (60,657) and deko3d_prepare.txt (15,152). Service check vs
  09663052 PASS; fixed_ctx_check on the ELF clean (59,915 functions). The link's new warning "section .data type
  changed to PROGBITS" is RENUT_HOT_DATA moving 713 busy variables (some .bss) to the front of .data, as
  tools/hot_data_ld.py says. Package: out/2026-12-19_test12, NRO sha256 493a29d7...4a00.

## 2026-12-17 / 18, session 3: test 10 / 10b (PGO training), the optimisation audit, test 11 (55812f73)

- Test 10 (42bc61ab, PGO instrumented): a pcv fatal at start, from extra clkrst service sessions added without
  checking the code that already held them. Fixed in dc15c402 (test 10b). tools/bao_service_check.py now runs before
  every package: it lists system-service calls added since the last console-tested commit.
- Test 10b (dc15c402): renut_017.log, about 4 minutes, no crash; the clock line works. PGO + LTO is parked until every
  reference-port optimisation is in and measured on the console (out/2026-12-17_test10b_pgo/PARKED_DO_NOT_RUN.txt).
- docs/bao-optimisation-audit.md (9b4a4873, fe6da95e): every reference port's optimisations against bao-nx. Batman
  draws no depth prepass (all 9 captures: 6-24 depth-only draws a frame, no EQUAL-test base pass), so G3 is out. Lock
  contention is small (about 5 ObjectTable contentions a second, about 40 critical-section waits). Test 9's profile of
  UE3's rendering thread (windows at 60 % CPU or more, 7238 samples): 75 % game code, 25 % host; host top: CaptureDelta
  2.35 %, Lines64DifferMask 2.04 %, memcpy 1.69 %, SetTexture 1.53 %, QueueDraw 1.23 %, OcclusionSamples 1.02 %.
- The marked compare (ssasr_renut_host50 #2) turned itself off about a minute into every test 9 run: "device chunk ...
  changed with no mark" for 0x480, 0x4C0, 0x500, 0x540 (texture fetch constants) and 0x3280 (texture pointers).
- Test 11 (55812f73, normal build, release shaders, no PGO / LTO; service check vs 09663052 PASS):
  ssasr_renut_host50_always_compare = those five; kernel_critsec_direct_futex, kernel_handle_lookup_striped,
  thread_mutant_acquire_fast = true; a 10 s "occlusion GPU time" line from the queries' own report timestamps (decides
  whether the query boxes' cost is worth cutting). The toml also carries test 10's composite listing (3D at 540, HUD
  at 720, AA Off). Package: out/2026-12-17_test11, NRO sha256 d973ae07...b1f.

## 2026-12-17, session 2: test 9's logs (0966305263) and three captures

- renut_013.log, 08:58-09:06 (9 minutes), no crash. DLC: 12 packages read in place (the folders from assets\DLC), all
  mounted as DLC0-DLC11 (their missing AudioPack folders are the game's probes).
- 540 applied: GPU profile lines say "draws 960x540" throughout, no 1280x720 line (no 720/540 A/B in this run). Main pass
  median 13.0 ms a frame against 18.5 and 22.2 in test 8's two runs at 720 (other scenes: rough). Gameplay held 30.0 fps
  from 09:01:50 to 09:05:40 with the GPU at 15-20 ms; the heaviest window drew 424 draws in 36 ms of main pass. The
  clocks of the run are not in the log.
- Composite: draw 417 / 702 / 179 of the three captures, pixel shader 438454D9A9F4731B (vs B984A3246BF22F95), reads the
  resolve of the uber pass 8617E9D60D04E30D's output and is the last full-screen pass into the final target before the
  HUD. test10_prep toml: banjo_renut_smaa_after_ps = it, asura_renut_scale_without_composite_list = false, and
  renut_aa_handheld / _docked = Off (SMAA was the setting but never ran: no composite; listing one turns it on).
- Black wall (captures 2 and 3): the main pass draws the wall (capture 2 image 324/330); it is exactly 0 by image 357
  (capture 2) and between images 154 and 162 (capture 3). The draws between that both captures share: F6D053EA86CEE1BA
  (a fog sphere: its output is 1 + fog, it cannot make 0), CCE08B3DC44D63C8 (multiply blend, soft particles: texture x
  vertex colour.rgb x vertex colour.a + c3; a zero vertex colour gives 0 over the particles' quads, and the black area has
  straight edges not the wall's), and three over-blend shaders (D48B7DDF3C883E10, 5670C7EE47E01646, A60F4342CA5DF451).
  CCE08B3D's stream is at physical 0F1CE5A8 (2808 bytes) in all three captures; the capture did not keep it ("not
  committed": its page check looked the address up in the virtual heap, while AddressPtr reads it as physical). Fixed
  in draw.cpp (S4DumpGuestLocked): the physical heap for an address below 0x20000000. Not proven: the next capture of a
  black area keeps the particle vertices.
- Corrections (the run was on stock clocks throughout, and did switch to 720): the switch is in the log, 09:01:00
  to 09:01:19 ("Render resolution 1280x720"); my first reading searched only the commonest lines. Side by side: 09:01:14
  at 720, main pass 20.8 ms for 379 draws a frame; 09:01:34 at 540, 21.3 ms for 363. The main pass does not get cheaper
  at 540 here: it costs by draws (about 55 us each), not pixels. Clocks: rex/rex_profile.log has them (1785/768 for the
  first minute, then 1020/460.8); the main log did not.
- Fixes: a "[clocks] CPU .. GPU .. memory .. (port menu: ..)" line before every 10 s fps line (bao::ClockLine, clkrst);
  the game menu's write line names each key and value; tools/bao_read_log.py prints the run as one timeline (every 10 s
  window, main pass size / ms / draws, clocks, menu writes, resolution changes, captures), read first from now on.
- PGO + LTO: the instrumented build was stopped at its link to take these, and started again.

## 2026-12-17, session 2: port menu clock rows (after test 9)

- The CPU and GPU clocks can now be set in the port menu, without
  leaving the game for the sys-clk overlay. Two live rows, CPU clock (System, 1020, 1224, 1428, 1581, 1785) and GPU
  clock (System, 307.2 to 768), keys bao_cpu_clock and bao_gpu_clock (src/bao_clocks.cpp).
- How: the SDK already opens the clock sysmodule (sdk/src/ui/switch_sysclk.cpp, for Reverse-NX docked clocks) and
  uses its override command 8, what its own overlay sends when a slider moves. New SetManual / ReleaseOverride there;
  while a manual clock is set, the Reverse-NX follower leaves that module alone. One lock for the menu's thread and
  the follower's.
- Release: at a clean exit (the SDK's destructor), and a marker file clock_override.txt next to the NRO makes the
  next start release clocks a crash left set (the switch-port-base rule for overrides).
- Checked: -fsyntax-only with the Switch compiler on switch_sysclk.cpp, main.cpp, game_menu.cpp, bao_clocks.cpp, all
  clean. Not built: goes into test 10.
- PGO + LTO: to start once test 9's logs and a gameplay capture (Batman's composite shader, for
  the sharp HUD) are in.

## 2026-12-17, session 2: test 8's logs (build stamp d217a346e3+changes = c959fc00's tree)

- 58 minutes, no crash. The script check tripped 12 times, every one on a Result address for functions that return
  nothing (0000FFFF and the like): its "Result writable" check is wrong for those, not a fault. Off in test 9.
- DLC: none read. The SD's dlc folder held the extracted files (1,147, from C:\BAO-nx\dlc), not the twelve packages
  of C:\BAO-nx\assets\DLC; the loader skips every non-package file.
- The resolution: every run since the internal-resolution rows drew the 3D at 1280x720 ("x1 scale", the profile's
  "draws 1280x720"), although the log says "handheld fixed 540". LatchResolutionScaleLocked applies the render height
  only on frames that drew a pixel shader of banjo_renut_smaa_after_ps, whose default is Banjo-Kazooie's composite
  (981A6A58F2ABFA42); Batman never draws it. Test 9's toml: the list empty and
  asura_renut_scale_without_composite_list = true (the height on every frame, HUD included) until a capture names
  Batman's composite.
- Where the time goes (rex_profile.log, 40 windows at stock 1020/460.8, 26 at 1785/768):
  - At stock, heavy scenes 18 fps: the UE3 rendering thread (XT@822AE270#833) at 99 % of a core, 72 % of it game
    code (flat: the top function 4 %), 22 % the renderer's D3D side (CaptureDelta, Lines64DifferMask, QueueDraw,
    OcclusionSamples). The game thread waits on it (56 % waiting). CPU total 282 % of the three game cores.
  - GPU at 720: 27-48 ms a frame in heavy windows, 27 ms of it the main 1280x720 pass (375 draws a frame), 5.5 ms
    SyncColorView. 540 lines is 56 % of the pixels.
  - Wwise (AK::EventManager) 30-39 % of a core, 38 % of that in sub_82D76B30 (scalar float DSP: fabs / fsel clamps
    over delay lines; a NEON hand native is possible).
  - uam: 251 compiles in 58 minutes (avg 571 ms), about 4 % of a core averaged.
- draw.cpp: the memexport 10 s line names a burst's windows (base, size, count; bursts of 1,000 or more export draws),
  for test 7's freezes.

## 2026-12-17, session 2: test 7's logs (6f36d647)

- Two runs (00:50-01:01, then 01:01-01:41, restarted after changing UE3 rows). No crash, no "[bao script]" or "[FATAL]"
  line; the EX_True crash of test 6 did not come back in 51 minutes (not proof it is gone).
- Freeze watcher (logs/rex/banjo_profiler.log): four freezes, all recovered: 4.0, 13.7, 5.2 and 8.2 s. In each the
  game threads wait on the renderer and the renut render thread is busy in PrepareMemExportLocked (memcpy) and
  CompleteMemExportsLocked / WaitForExportsLocked (symbolized with test 7's ELF).
- Every freeze lines up with a burst of memory-export draws in the 10 s lines: 01:11:38 14676 draws, 4.5 GB of seeds
  copied from guest memory, 13633 readback groups, the render thread waiting 2.5 s in 13603 drains, one frame 9.1 s;
  01:25:20 5649 draws, 1.5 GB; 01:38:58 8239 draws, 3.0 GB (with the run's one memory emergency); 01:40:18 2384
  draws, 0.5 GB. Normal 10 s windows: 30-1400 export draws and 0.3-14 MB. Each burst draw seeds about 310 KB and the
  GPU changes about 6 KB of it (01:11: 90 MB changed, 4448 MB kept as seeded); no window was written in place.
- Not known yet: what the game draws in a burst, and whether each draw writes a slice at its own offset inside one
  large stream (which would allow seeding only that slice). Next: a diagnostic of the burst windows (base, size,
  shader, vertex count, the span of words the GPU changed).
- Occlusion A/B ran in run 2 (off 01:03:21, on 01:04:09); which one flickered is not in the log.
- [input]: run 2 reused 355 of 854 pad reads in a 10 s window; run 1 almost none.

## 2026-12-17, session 1: test 8 (c959fc00)

- The Deadpool/DmC memory-ordering match is a guess, not evidence (their commit names
  no crash; the base calls relaxed CAS exact with no isync, and SP.xex has none). So test 8 is a diagnostic, without
  the ordering change: bao_script_check.cpp hooks ProcessInternal (sub_82262C70) for indirect calls (FFrame dispatch,
  ProcessEvent): bytecode copied at first run and compared later, Code inside the Script array, Result writable, a
  ring of 256 calls dumped with names (GNames found by its "None" entry) when a check trips and once 60 s in.
- GPU (test 6, prison): 23-35 ms a frame; main 720p draws 11-19 ms, SyncColorView 5-10 ms (8-15 a frame), resolves 2-6.
  Rows bao_sync_view_skip (asura-nx's asura_sync_view_skip_overwrite, with its shader list replaced by the draw's own
  state: <= 6 vertices, full viewport and scissor, every channel, no blend, depth, stencil, alpha test or kill; the
  vertices covering the screen is not checked) and bao_shadow_dirty_rect (the base's port 304 key made live, with an
  epoch so boxes from before a change are never used). GPU profile lines name both and close early on a change.
- Logging: bao_switch_defaults.toml has log_file_writer = false with log_level off; the test tomls log at info, the
  pairing the base warns against (every line written by the game's own threads). Test 8's toml turns the writer on.
- I edited draw.cpp while the failed first build's other jobs were still running (against this project's rule); the file
  had already failed and nothing else includes it. The rebuild was clean.
- DLC: not worked in yet (no run loaded a package). Planned for test 9.

## 2026-12-17, session 1, morning: the other ports' answers; UE3 rows live

- How many other ports were read: the first read checked only the base's ultimate-fixes.md by a
  few words. Now read: the base's docs, renut-nx's docs, every port on this PC, and on GitHub dishonored-nx,
  dmc_devil-nx, deadpool-nx, asura-nx, Gears-NX, LP3-nx, XMOW-nx, gears2-nx, masseffect-nx, mk9-nx, singularity-nx,
  Bourne-NX and the two Transformers ports, plus the base's own HEAD. No port records this exact crash.
- The match: deadpool-nx v1.0.1 (25a2e309, "Crash, memory-ordering & IO safety fixes"), taken by dmc_devil-nx as "Deadpool's
  proven UE3 ARM64 safety defaults" (DMC-08, ab7a047d): blur_guest_cas_relaxed = false, blur_guest_fences_split = false,
  deadpool_acquire_async_read = true (its FArchiveAsync::Serialize native polling the precache counters with acquire
  loads: "prevents reading stale decompressed streaming buffers on AArch64"). Here both blur_guest_* are on and compiled
  in (RENUT_GUEST_CAS_FIXED / RENUT_GUEST_FENCES_FIXED ON in CMakeCache): the toml keys are not read. Stale streamed
  package data fits a bad property pointer in bytecode minutes into play.
- Checked here and fine: dcbz clears the whole 128-byte line; stack_forward.py has deadpool's branch reset; no fibers;
  2 processor-number reads; no localized copies (G.E.C.K.'s tail-call r1 bug and MUA's copy-tool bugs need copies).
- UE3 rows (6940b170, then this): AO, motion blur, DOF, bloom, light shafts, distortion and half-res effects written
  live into GSystemSettings 0x834330A0 (offsets from sub_8236EC38's {name, &field} table; render copy at +1208.. from
  sub_8236E880), LP3-nx's design (lp3_bench_impl.h: the game's value kept, its own rewrites adopted). Shadows stay
  at the next start: XMOW-nx 0.1.22 crashed changing DynamicShadows live (UE3 freed guest heap on its render thread).
  Not built yet.

## 2026-12-17, session 1: the night's crash logs (runs 006 and 007, test 6's NRO)

- Both runs carry the stamp c5eb47c757 (test 6), not test 5. Run 006: 20:51 to 21:02, with 6.4 min of no log (20:54:52 to 21:01:15, suspended), so about 5 min of play.
- Memory: no leak. Guest memory 602 to 616 MB, heap 750 to 918 MB never handed out at every end. Run 007's GPU region grew 408 to 560 MB in 3.5 min (textures 1115 to 2561) while a new area loaded at 15 to 17 fps; that is level streaming, with 750 MB still free.
- Run 006 crash: memory fault in sub_82250F58 (a native that writes 1 to its result pointer) through guest 0x7011ECD7, an unaligned address just past the thread's guest stack. Callers sub_82262C70, sub_82262E28, sub_82263160, sub_8224D470: the same UE3 script interpreter chain as test 5's null call in sub_8224DAA8. Two crashes, one subsystem: corrupt script frame or result pointers.
- Run 007: game frames stop after 21:08:26 (last GPU profile: 592 frames of present only); the log ends at 21:08:40 with no crash record. A freeze; test 7's freeze watcher (3 s) records this case.
- Input: the 2 ms reuse is in neither build; nothing ties input to these.
- The interpreter read (static, no build). sub_82262C70 is ProcessInternal: steps GNatives[*Code++] with a scratch
  result at r1+96 until EX_Return (0x04), then runs the return expression into the caller's Result (r27 = r5 at entry).
  sub_82250F58 is EX_True (`*Result = 1`): test 6 died returning true into Result 0x7011ECD7. sub_8224DAA8 is
  EX_LocalVariable (Property = *(UProperty**)Code; GPropAddr = Locals + Property->Offset (lhz 54); then
  Property vtable+200 with Result): test 5 read a null Property from the bytecode. sub_82262E28 is ProcessEvent
  (Function: +88 flags, +92 iNative, +96 ParmsSize, +98 ReturnValueOffset, +104 Func; Locals by alloca through the
  probe 0x82D96194). FFrame (sub_82267830): +8 Node, +12 Object, +16 Code, +20 Locals; Code from Node+56 (Script
  TArray). Both crashes: a bad property pointer out of the bytecode (0x7011ECD7 fits Locals near the stack top plus a
  garbage u16 Offset; it is in the guard pages above the game thread's stack, top 0x70110000).
- Ruled out by reading: the r1-local pass in ProcessEvent's alloca (r1l synced after `stwux`, the probe kept whole);
  barriers (lwsync kept); the per-site indirect call cache (one 64-bit word, never torn); the hand memcpy / memset
  (no hot copies in this port: the lists are empty); Banjo's address modules (thread_slots, townsfolk, StopNSwap,
  widescreen, cvar_menu: not compiled; no midasm hooks); the D3D hooks (mapped by signature, state tables and link
  order, above). Not ruled out: a stray write over the bytecode, a Code pointer moved wrong by a rarely run opcode
  (a miscompiled handler), a dangling frame.
- Next (needs a build): a script check in a ProcessInternal hook: each function's bytecode copied at its first run
  and compared at later runs (the first change logged with offsets and bytes), Result checked against committed
  memory, and a ring of the last script calls dumped when either trips.


## 2026-12-16, session 1, late evening: test 5's performance read; input reads reused, UE3 effect rows

- Test 5 at stock clocks (CPU 1020, GPU 460.8 handheld): 19-32 fps, GPU 30-41 ms a frame, render thread 8-28 ms;
  the game thread waited on Swap's frames-ahead limit 89 ms a second: GPU-bound, with test 4's lighter UE3 settings
  already on. GPU by pass (35 ms frame): main 1280x720 colour+depth 24.2 ms (478 draws), SyncColorView 4.0 ms
  (asura_renut_view_sync_32bpp, a correctness fix), resolves 2.2, shadow depth 1.3.
- CPU (rex_profile.log by function): XT@822AE270 (the game's render thread, QueueDraw) 83 %, about a quarter in the
  SDK's input path (FindSlot polled HID on every XamInputGetState; Batman's sub_827B0A20 asks for 4 pads, twice
  each); AK::EventManager 52 % (sub_82D76B30, 609 instructions of real mixing work, not a spin); main thread 57 %
  flat; uam compiles 74 % in the background; spdlog SD writes on the render thread at log_level info.
- input_poll_reuse_us (2000): FindSlot answers a pad read under 2 ms old with that read (HID samples every 5-8 ms);
  a 10 s "[input]" line counts reads and reuses.
- The menu already had the handheld resolution (960x540-1280x720) and dynamic resolution rows. Added eight UE3 rows
  (bao_ue3_shadows Game/Lower/Off, ambient occlusion, motion blur, depth of field, bloom, light shafts and flares,
  distortion, half-resolution effects), "Game" by default, applied at the next start after bao_ue3_system_settings'
  own keys.
- Two more crashes at different spots, a freeze then a crash after about 10 minutes; a leak? The logs on
  hand hold about 4 minutes of play each: heap and guest memory flat after loading (guest 602-604 MB, 856 MB never
  handed out); renut_001's 80 minutes hold a 75-minute suspend. Not proven either way; the next logs' 60 s memory
  lines over 10+ minutes decide. The input reuse is in no build that was tested.
- Test 7 (6f36d647, 7 steps): NRO 84,984,600 bytes, sha256 8e959258...; packaged as
  C:\BAO-nx\out\2026-12-16_2125_test7 with the UE3 string as rows and banjo_stall_watch_seconds = 3.

## 2026-12-16, session 1, evening: test 5 on the console; port menu on + and -, FPS counter, live occlusion row

- Test 5 (renut_005.log, 19:50-19:54): the big freezes at area changes were gone. 40 uam compiles in the
  last 10 s (avg 596 ms, in the background, 41 stages on their generic variant meanwhile). The shader_capture folder
  still holds test 4's 560 files.
- Prison room (Prison_B1 loaded 19:52:59): characters flickered in and out, then a crash at 19:54:44:
  "[bad call] target 00000000", InvalidFunctionTrap from sub_8224DAA8 (bao-nx.elf, image+0x2adf02c). sub_8224DAA8 is
  a UE3 script-interpreter step: it reads a property pointer from the bytecode (Stack.Code), stores it and its
  address (0x82416018 / +24624), then calls its virtual at +200 to copy the value. The pointer read was 0, so the
  vtable read was 0 and the call went to address 0. A null property in running bytecode: freed or overwritten script
  data. Cause not known yet; the thread was the main game thread.
- Flicker suspect: renut_occlusion_real (on since test 3). In the prison about 73 % of answered queries said 0
  samples (74,141 of 100,835). XMOW-nx turned real queries off because its hero vanished (bao-performance-plan.md item
  1 named this check). Not proven: the next test flips it live at the same spot.
- Memory at the crash: heap 856 MB never handed out; the GPU region 468 MB, full but nothing refused or unplaced.
- Port menu: + and - together open it too (MUA2-nx 057e37b2's input_menu_combo_also, one pressed alone
  reaches the game 80 ms late), and an "FPS counter" row (MUA-nx 055cc1f1: frame rate against the cap, frame time,
  slowest frame of the last second; off by default). Diagnostic switches are menu rows now rather than
  one toml a test: renut_occlusion_real is now live (SetRealOcclusionLive, d3d/hooks/state.cpp; off drops unended
  queries and clears the render thread's open query) with a "Real occlusion queries" row.
- Test 6 (c5eb47c7, 19 steps; the first try from Bash never ran and left the old log, run again through
  Start-Process): NRO 84,960,024 bytes, sha256 c7ee0bde...; the new strings and the stamp checked in the ELF.
  Packaged as C:\BAO-nx\out\2026-12-16_2035_test6 (NRO and test 5's toml only; the SD keeps its shader files).

## 2026-12-16, session 1, afternoon: test 4's freezes, then test 5 with every shader of the game

- Test 4 (three runs, then a profiled run): massive stutter and frozen frames at area changes in the
  prologue, under 90 s in. The TOML keys of the first three runs sat after [input_p2], so the UE3 settings never
  applied (my mistake; fixed in the configs, and the earlier "GPU 40.9 -> 22.1 ms" compared different scenes).
- The profiled run (renut_004, rex_profile.log): the worst freezes were 540 CaptureMissingShader SD file creates,
  about 30 ms each on the loader thread (bursts of 70, 216 and 254; frames up to 3.1 s, 16 s in all), for 560 shaders
  missing from the package (19 vs, 541 ps, all valid containers). Smaller 0.7-1.7 s hitches came before them (the
  game's loading); AK::EventManager (Wwise) used 55-67 % of a core in sub_82DAA068 (not looked at yet).
- The cause: the package held only the 6,726 shaders seen in PC runs; the base's scanner (port 508,
  tools/dmc_ue3_shader_scan.cpp) had found 44,221 on 2026-12-15 (out/shader_dump/raw), and all 560 were among them.
  e86b629a: captures already saved are listed once and never written again.
- Test 5, the whole set: the scan copied into out/renut_shader_dump (44,247 with 26 PC-only captures; 7 min 40 s on
  this disk). PC table (renut_shader_cache_gen only): 41 min, 44,247 entries, 18 MB of source. tools/switch_shaders.ps1:
  2 h 39 min, 44,247 compiled by uam, 0 failed, none hung; early alpha copied 284, little 137 (as the PC). Package:
  1,355 MB of GLSL -> 125 MB (deko3d_glsl.bin), too big for the NRO: BANJO_RENUT_RELEASE_SHADERS ON (the base's
  release layout, the package beside the NRO read whole at start; the table without SPIR-V, made with
  renut_release_shaders.strip_spirv instead of re-packing), tools/build_switch.bat RELEASE_SHADERS=ON (6ce5f688).
- DKSH cache (base ports 509-510): out/py_shim/compression/zstd.py gives the tools Python 3.14's compression.zstd on
  the zstandard package (no 3.14 here); frames checked: content size, dictionary id, identical after unpacking.
  Dictionary trained on the console's 10,006 variants (4.98x). deko3d_variant_cache.py --generic over the PC's and the
  console's lists, merged with the console's cache: 45,253 variants (35,247 compiled, 0 failed), 79 MB as version 2;
  every console variant kept byte-identical. Start-up list: the lists' 4,124 plus test 4's 9,647, 10,474 (6,137
  shaders), each key checked in the cache (all 45,253 at start would not fit the GPU code region: 432 of 464 MB used).
- NRO (6ce5f688, 8 steps): 84.9 MB (110.5 with the package built in). Packaged as
  C:\BAO-nx\out\2026-12-16_1805_test5 (NRO sha256 18832d85...), with test 4's diagnostic toml so the runs compare.

## 2026-12-16, session 1, night: tests 2-4 (Switch), the performance plan, the overnight build

- Test 2 (on the console): in game. No logs (the package's bao-nx.toml left log_level "off"); its
  pipeline_list.bin and deko3d_shaders.bin merged: 9,695 variants (7,500 before).
- docs/bao-performance-plan.md: seven Switch ports of 360 games read (Gears-NX the reference: UE3, this base, 30 fps
  at stock clocks).
- Test 3 (8b098b4f): real occlusion queries, D3DQuery_Issue sub_82A729D8 hooked (port 395's form: device +0, type +4,
  blocks +148, BEGIN 0x2), renut_occlusion_real on. Built after the MUA-nx build, 37 s (four files).
- Test 4 (9be183dc + 2ec23efb), an overnight build:
  - Register diet on: non_argument_audit.py without the options (out/audit/gen): ENTRY 295 / RET 6 (218 save /
    restore helpers, 83 kept); with them (out/audit/gen2): HANDOVER 0 after keeping the setjmp callers sub_82C96188
    / sub_82CAA698; read_before_write.py: only setjmp, its callers and self-cancelling forms after
    share_registers on 0x8292E580 / 0x82A71F84 (pointer-sweep pieces) and v29 kept (sub_82E27E98 reads it). No D3DX
    compiler in the image (Gears' boot failure). Codegen 45 s, post_codegen 34 min.
  - Plain store cards (BLUR_CARD_VIEWS_ONLY OFF; CMAKE_EXTRA only applies to a new folder, so the folder was
    reconfigured: a full rebuild, 1,150 steps, 15 min). banjo_deko3d_background_compile_share 50 (Gears).
  - bao_ue3_system_settings (off): a rewritten copy of Coalesced_INT.bin served through SetHostFileOverride; the
    format's read and write checked byte-identical on the disc's file (2,151,194 bytes). Untested on the console:
    whether the game accepts a changed copy.
  - NRO 127.8 -> 110.5 MB. Packaged as C:\BAO-nx\out\2026-12-16_0051_test4 (NRO sha256 a61a5d9e...), test 3 kept
    as the fallback.

## 2026-12-15, session 1, late evening: in game on Renut (PC)

- The frame capture reads images back on the PC's D3D12 now (it was deko3d-only; depth skipped) and its reader writes
  PNGs without Pillow (it needs numpy and zstandard). Its first PC images showed every target at its
  clear value and the depth pre-pass writing nothing: no draw had a vertex layout. The colour-grading hunt before it was
  on the wrong pass.
- Batman binds vertex shaders through D3DVertexShader_Bind (sub_82A7CD10, shader r3, declaration r4, strides r5, pixel
  shader r6: Asura's form, xdk-notes.md) from game code, with declarations it builds itself (CreateVertexDeclaration is
  inlined). Hooked; the hook reads such a declaration from the guest object (port 624's form). The declarations have no
  D3DDECL_END: the count at +24 decides (also in port 624's draw-time read). The 3D menu scene drew.
- asura-nx's UE3 switches (base ports 297-299, 303: 7e3 view sync, clears through aliases, the stacked LUT resolve,
  opaque null texels, SetTexture(NULL)) took the menu from washed grey to the reference's look; on in
  bao_switch_defaults.toml, passed on the PC's command line.
- BeginIndexedVertices (sub_82A70B08, asura-nx's form: ppIndexData r10, ppVertexData sp+84), called from game code with
  the end inline, was unhooked: its draws went to the XDK's ring. Hooked with the base's body: the menu's selection bar,
  text panel and button icons draw; the Story menu matches the emulated GPU's.
- hook_bypass_check.py: 326 hooked addresses, 0 bypassed.
- In game: New Game, the intro cutscene, then Batman under control ("Walk"), 330 s, no crash, 22-30 fps on the PC.
  Gameplay is missing about 386,000 draws per log period for no host shader: 2,569 shaders captured in that run (2,421
  ps, 148 vs) go into the next build. RENUT_VERTEX_INPUTS_POSITION5_7 = 1 (port 306): a declaration of POSITION0-7.
- Rebuilt with the 2,569 gameplay shaders (6,726 in all) and POSITION5-7: the DXC location error is gone; gameplay at
  300 s draws every draw (DRAWS NOT DRAWN none, no shader missing), 21-30 fps, and matches the emulated GPU's picture
  at the same spot (snow as streaks, solid walls; without the emulator's own cyan blotches). PC done: on to test 2.
- Unhooked and noted: 82A718D8 (4 arguments, after DrawIndexedVertices in link order; likely DrawTessellatedVertices,
  one caller, type 18); the base has no hook for it.
- Lesson: the base's xdk-notes named the inline declarations, Bind's form, Resolve's slice and the UE3
  switches. Read the base and the ports of the same XDK and engine first.

## 2026-12-15, session 1, evening: the hang fixed, the white picture narrowed down

- Correction to the entry below: BeginTiling was never reached because new hooks need
  `tools/direct_calls.py --redo` before the build (the build reruns post_codegen only after a regeneration). With it
  run, Batman calls no tiling in these scenes at all; the stop was not tiling.
- The stop: `tools/pc_thread_stacks.py` showed the render thread spinning in D3DQuery_GetData (sub_82A72C88, the
  type-9 branch at 82A72CDC). Hooked with RENUT_D3DQUERY_GETDATA_HOOK: the game runs at 30 fps for whole runs,
  reaches COMBATTRAINING_SF and the Story menu by the input script.
- Every draw had pixel shader hash 0: XGRegisterPixelShader is sub_82A6FF68 here (it lays out 40 bytes, 7 / 1 /
  0xFFFF0000 at +20, as kPixelShaderContainer 0x28 expects). Hooked; 3191 more shaders captured: 4158, 1 missing.
- The picture is right through the logo (about 30 s), then pure white (some frames pure black) from the menu on.
  - The SDK's emulated GPU (`--banjo_renderer=emulated --gpu_plugin=xenos`) draws the same run correctly: the Story
    menu over the 3D Gotham street. So the game, input and PC build are right; the fault is Renut's.
  - Ruled out: vertex data ("vfetch 0 bytes" is normal, S4ep2's log shows the same), the menu shader's constants
    (sane: gamma 1/2.2 in c8), the fetch exponent adjust (applied; the warning only counts binds), the scan-out
    gamma (off). `banjo_renut_diag_show_texture` never showed a texture: its lookup failed and it fell back to the
    frame, so the earlier "every texture is flat" reading was wrong.
  - The tonemap (ps 4F6253FED83AE73B, into BBCA0270) samples t4 = BBCA0BF0 with tfetch3D: UE3's 16x16x16
    colour-grading LUT, made each frame from 16 tiles of a 512x16 strip (BBCA0C70, R16G16B16A16_UNORM), one resolve
    per tile. Resolve sub_82A78100's r8 is DestSliceOrFace, not the level (LTCG fixed the level at 0; the body passes
    r8 as the slice with level 0, 82A782D0, and for a 3D destination puts r8 & 7 in the copy's slice bits,
    82A784A8). Logged raw: r8 = 0..15 for the 16 tiles. Fixed; the picture is still white, so another step fails.
  - Renut takes BBCA0BF0 as stacked (a 2D array; the volume branch never runs, the 2D-only readback fires for slice
    0 only); tfetch3D of a stacked texture goes through tfetchStacked, which should work. Not yet proven which pass
    goes wrong.
- Frame capture crash fixed: a draw's record copied kDeviceAllocSize (0x6080) from the draw's 0x3320-byte device
  snapshot. Capture 65 s in the menu: 267 draws, 37 resolves, scanned-out picture, no crash. On the PC it has no pass
  images, and tools/frame_capture_read.py needs numpy and zstandard (not installed).
- The fixed capture (65 s, menu) confirms the slice fix: resolves 11-26 put the strip's tiles into slices 0-15 of
  BBCA0BF0 (stacked, 16x16x16, host format 11), and the tonemap (draw 257) binds it through the 3D table (slot 22,
  stacked bits) with its other inputs on real host textures (HDR scene 4478F900, bloom 4478FBC0 / 4478FD00, depth
  4478F700). The bindings are as meant; the values in one of those inputs are the next thing to see.
- Next: put the LUT and the tonemap's output on screen or in the capture (PC images, or a stdlib reader with
  zstd.exe), find the first pass that differs from the emulated GPU's run, fix it, then gameplay, then test 2.

## 2026-12-15, session 1, late afternoon: boot 2-4, the first Switch build, test 1

- 14 of the 195 entries were import thunks (0x01/0x02 ordinal words, mtctr r11, bctr): the generator registers
  them as imports, so they had no body and leaf_dead_stores.py stopped on one. Taken out (190 left); regenerated.
- Boot 2: no fatal, 30 fps, the logo movie (BAC_LOGO.USM) draws, but black: 393 shaders not in the cache. Captured
  shaders into out/renut_shader_dump (467 -> 859); the rebuild took 73 s.
- Boot 3 / hang1: about 25 s in, right after the game's first 3D work (a 1280x720 7e3 HDR target, a 512x512 shadow
  depth target and its first resolve), UE3's rendering thread stops; the game thread waits on its render command
  fence forever (sub_82800448: Wait(100) in a loop at 0x82800614; prototype_kernel_wait_census). Sound keeps
  playing. Not found yet. Ruled out: the fence hooks (D3D_CDevice_BlockOnFence, IsFencePending, BlockUntilIdle all
  hooked), BeginTiling / EndTiling (hooked now for Batman's LTCG forms, sub_82A77458 / sub_82A777B0, and never
  called before the stall: boot 4). lldb cannot run here (missing DLL), so no host backtrace yet.
- Switch: tools/switch_shaders.ps1 156 s; tools/build_switch.bat with NVK_SDK=out/nvk_standin and
  -DREX_SWITCH_OPUS=OFF (no switch-libopus here; this port has no Opus media): 1,293 steps, 1,118 s, 0 errors.
  renut.nro 97.3 MB. Packaged as C:\BAO-nx\out\2026-12-15_1653_test1 (commit 0ba5a8ce, NRO sha256 602bb728...).
- Ryujinx: not possible (homebrew NROs need a non-public fork; tests run on the console).

## 2026-12-15, session 1, afternoon: the first PC build and boot

- Full codegen plus post_codegen.py: 2,723 s, exit 0. built_ptr_scan 0, cc_entry_census none, cc_exit_census 7 sites
  (docs/bao-near-exact.md).
- PC build (Renut on): four stops, each fixed. dxc-bin's binaries are gitignored and the base has none: copied the
  Microsoft-signed dxc.exe / dxcompiler.dll / dxil.dll / dxcompiler.lib from this PC's S4ep2-XBLA-nx out/dxc-bin.
  out/glslang/StandAlone/glslangValidator.exe (11.0.0, the SDK's glslang) the same way. queued.cpp's
  kDeltaReadChunks.count 39 -> 42 (S4ep2's layout, snapshot 0x3320). draw.h kDeviceOwnDeclarationBegin 0x2F98 ->
  0x3118 (S4ep2's renderer has no such constant, so the offset passes missed it). Two Katamari guest calls left in
  the hooks: GetCurrentThreadId sub_824C1C10 -> sub_82DA8CC8, XMemFree sub_824CAB98 -> sub_82DB4B20. The build reran
  post_codegen as its own step (38 min): run tools/codegen.ps1 alone before a build, never both.
- Boot 1 (120 s): the game reads the disc and the update, Renut creates the device, loads GlobalShaderCache (one
  vertex shader captured), then "Call to invalid or unregistered function at guest address 0x82DCE9D0": a vtable slot
  pointing right after a bctr thunk (sub_82DCE9BC) that the generator ran into the next function. A sweep of the whole
  image found 406 such points; 195 kept (data or other functions point at them), switch cases and 21 exception-table
  funclets left out. All in app/overrides.toml; regenerating.
- Deko3d tools: SPIRV-Cross from this PC's VulkanSDK 1.4.363 (spirv-cross.exe), uam 1.1.0 built from
  app/thirdparty/uam with MSYS2 MinGW g++ (devkitPro's MSYS2 has no clang64). No Mesa SDK here: out/nvk_standin
  (the VulkanSDK's Vulkan headers, no driver: the Switch build links its stubs, REXGLUE_SWITCH_NVK off).

## 2026-12-15, session 1 (from 12:58 Eastern)

- Read the base's README, building.md, xdk-notes.md and the porting prompt. The base checkout is c6a1beaa (the prompt
  named f4ee8fea); this port starts from c6a1beaa.
- Extracted both discs (tools/extract_iso.py, about 2 minutes), the title update and the eleven DLC packages
  (tools/stfs_extract.py). Findings in docs/bao-notes.md: SP.xex is the game, disc 2 is multiplayer and four voice
  packs, the update patches SP.xex 0.0.0.3 -> 0.0.4.3. XDK 2.0.21250 with D3D9LTCG.
- bao-nx made from `git archive` of the base (24,796 files), first commit the untouched base.
- This PC's toolchain differs from the base's scripts (VS 2022 Build Tools, LLVM 20.1.8, Python 3.13): tools/pc_env.bat,
  cfg_host.bat, build_host.bat rewritten for it. The host SDK (rexglue.exe) configured in 139 s and built in about
  3 minutes, 0 errors.
- Katamari's game layer taken out (docs/bao-notes.md lists every file). Renut's D3D hooks default off.
- Code generation of SP.xex with SP.xexp: the first run stopped on 5 unresolved tail branches (4 functions declared in
  app/config/renut_funcs.toml); the second wrote 59,927 functions, 250 MB, in 39 s.
- tools/built_ptr_scan.py: 9 code addresses built in code with no function; all nine are callbacks (each starts after
  a terminator and reads r3 as an argument): registered in app/overrides.toml (they need the next generation).
- Renut hook map, first pass: S4ep2-XBLA-nx (Sonic 4 Episode II, XDK 2.0.20871, D3D9LTCG, its hooks console-tested)
  is on this PC. `xdk_sigmatch.py hooks` made a 304-entry table from its bound hooks (named through their "Katamari
  sub_X" notes); `find` placed 270 of them in SP.xex exactly once, 2 twice (SetGammaRamp / SetPWLGamma), 32 not found.
  tools/bao_d3d_fuzzy.py (new: the link-order window and an opcode-sequence score) gives leads of 0.88-1.00 for most of
  the 32 (out/hookmap/fuzzy.txt). Shaders are registered by XGRegisterVertexShader / XGRegisterPixelShader (found);
  CreateVertexShader, CreatePixelShader and CreateVertexDeclaration are not functions in this game (LTCG).
- Code generation again with the 9 callbacks (59,935 functions), then post_codegen.py in full (about 106 steps).
- Renut hooks rebound (docs/bao-notes.md, "Direct3D map"): 292 hooks and 1 raw hook at SP.xex's functions, 31 base
  hooks unhooked with the reason; argument registers checked against S4ep2's tree (272 of 275 the same; the three that
  differ, CreateDevice, DrawIndexedVertices and Resolve, have adapters). No D3D Present in this game: Unreal Engine 3's
  flip at 0x827A0E08 calls SynchronizeToPresentationInterval, Resolve and Swap, which are hooked.
- Device layout: the base's d3d.h is Katamari's (XDK 2.0.5632); the field votes over the paired functions say SP.xex
  keeps S4ep2's (XDK 2.0.20871) layout, carried in (68 named constants and 88 inline offsets, each marked bao-nx) and
  checked against SP.xex's own stores. Guest data addresses found by content and by the paired code.
- KATAMARI_RENUT_HOOKS on. guest/widescreen.cpp's 11 Katamari game hooks unhooked.
- Switch tomls: app/bao_switch_defaults.toml and app/bao_switch.toml (the base's without Katamari's keys; MSAA 1 and
  720p docked, the game's own picture), the player's file is bao-nx.toml, the NRO path /switch/bao-nx/bao-nx.nro.
- tools/bao_run_ryujinx.ps1: the base's emulator run pointed at this PC's EmuDeck Ryujinx and C:\ryu-data\bao.
- Shaders: dmc_devil-nx's UE3 scanner (tools/dmc_ue3_shader_scan.cpp, built with LLVM 20.1.8) over disc 1's
  CookedXenon, the title update's, the DLC's and the executable image: over 40,000 unique containers.
