# bao-nx optimisation audit (2026-12-17)

Every optimisation the reference Xbox 360 ports made, its measured gain there, and its status here. Made because
test 10 went to PGO before this list was done (the order now: everything the other ports did first, UE3 ones
above all; PGO + LTO last, since any code change after training wastes the profile).

Sources: four read-only surveys of the ports' docs, tomls, CMake files and commit histories: Gears-NX and gears2-nx;
XMOW-nx, LP3-nx, deadpool-nx, dmc_devil-nx, sleeping-dogs-nx, blacklight_reswitch; masseffect-nx (nebadasSwifty),
mk9-nx (Thorhax), singularity-nx (panalexeu), dishonored-nx, Bourne-NX (zhtipu), Transformers WfC (Aspirata), DOTM,
ROTF, mw3-nx; FNV-NX, F-Cry3-NX, fnxf_xiii, GTA IV, asura-nx, bejeweled3-nx, nfsmw-nx (deko3d branch); the base's
and renut-nx's docs. Status checked here by hand against app/bao_switch_defaults.toml, the test toml, the cvar
defaults in the code and app/out/switch/CMakeCache.txt (not taken from the surveys).

Corrections the surveys made: Gears-NX's gears_hand_* keys and hot lists are Katamari's (its own lists are empty);
gears2-nx, XMOW-nx and singularity-nx are not on Renut (their ideas carry over, their code does not); Blacklight is
Prototype and Sleeping Dogs is United Front's engine (not UE3); ME2A-NX is Madagascar.

Status: DONE (on here) / TODO (exact, to do) / CHECK (applies only if Batman does it: read the game first) /
USER (changes the picture or gameplay: a toggle, off by default) / NO (measured no gain or harm
elsewhere, or does not apply, with the reason).

## Already in

| Item | Gain elsewhere | Here |
|---|---|---|
| Real occlusion queries (D3DQuery_Issue sub_82A729D8, renut_occlusion_real) | Gears 23 -> 26-27 fps | DONE (test 3), live row |
| Register diet (non_volatile_as_local, elide_lr_stores, non_argument_as_local + audits) | Gears 26-27 -> 28.8-29.2; masseffect -10 % main | DONE |
| Base codegen keys (cr/ctr/xer/reserved locals, skip_msr, fp keys, div_inline...) | masseffect -3.4 % | DONE |
| Post-codegen: cold traps, float loads, ro constants, NEON shuffles/VMX helpers, vec byteswap, guest CAS, hot layout, narrow loop barrier, lazy log10 | pch_no_volatile +15-20 % (masseffect) | DONE (CMake ON) |
| Plain store cards (BLUR_CARD_VIEWS_ONLY OFF) | Gears game thread 43-48 -> 37-38 % | DONE (build flag) |
| Full shader cache, every generic variant, prepared at start | Gears 0 draws waited | DONE (test 5) |
| Background compile share 50 | Gears 27.5 -> 29.9 at the cell | DONE (defaults 50) |
| Four-core mode, system core 1 | asura, blacklight "much slower" without | DONE (process cores 4, mask 0xF) |
| Code and data on 2 MB blocks | about 5 % | DONE (code defaults) |
| deko3d zcull, depth compression, barrier merge/lean, draw resolves, push constants | per-draw GPU | DONE |
| Lock-free bindings, render queue, records; mutant release lock-free; event address wait; heap used bitmap | Blur 27.1 -> 30.6 etc. | DONE (code defaults) |
| Handheld GPU 460.8 MHz (banjo_gpu_boost), apm on its own thread, pipeline list read whole | start-up 1.5 s | DONE |
| UE3 SystemSettings live rows (AO, motion blur, DOF, bloom, shafts, distortion, half-res effects, shadows) | XMOW distortion -5.5 ms; Singularity LightEnvironmentShadows +2-3 fps | DONE as rows; defaults are the game's |
| 3D at 540 with HUD at 720 | Gears menu/cutscenes | DONE (test 10 toml) |

## TODO: exact, CPU and system

| # | Item (key / where) | Gain elsewhere | Here |
|---|---|---|---|
| C1 | Guest synchronisation fast paths: kernel_critsec_direct_futex, kernel_handle_lookup_striped, thread_mutant_acquire_fast, kernel_critsec_spin 256-1024 | Sleeping Dogs' round 22.6 -> 31.4 fps (+39 %); MK9 spin +0.7 fps; Tekken 0.7 -> 0.09 ms | all off. Small here: test 9's profile has about 5 contended ObjectTable lookups a second (Sleeping Dogs 1,594) and about 40 critical-section host waits; the UE3 rendering thread XT@822AE270 runs 95 % busy, 11 % in the kernel. Start-time keys (kInitOnly): toml, exact. In test 11 (55812f73): the first three on, spin left at 0 (the cores are nearly full) |
| C2 | Guest global-lock spin (fc3_guest_lock_spin=256, a try-lock loop before the mutex) | Far Cry 3 +44 % (threads were 30-50 % in pthread_mutex_lock) | global_lock_spin=48 exists; measure lock time in the profile first |
| C3 | Native memcpy / memset (the game's XDK CRT memcpy mapped to the SDK's native) | Gears 2.5 % game thread; Bourne 4.9-5.8 %; masseffect noise | not mapped: find Batman's memcpy/memset addresses |
| C4 | D3D waits and query spins sleep (UE3 render thread polling GPU-done and GetData) | Singularity render-thread wait 15 -> 2 %; masseffect CPU 286 -> 264 % | CHECK test 9's profile for spin samples |
| C5 | UE3 appSleep under 1 ms as a real 250 us sleep (FRenderCommandFence::Wait) | Bourne: main thread was 97.6 % in the wait loop (PC) | TODO: find appSleep |
| C6 | UE3 AsyncIO busy-spin removed (asura sub_828CB638 + critical-section backoff) | asura (no number) | CHECK |
| C7 | XAudio limiter lazy log10, XMA kick without lock (audio_xma_kick_without_lock), pump pairs | +5.9 % (Blur), +3.5 % | lazy log10 ON; kick_without_lock and pump_pairs off |
| C8 | Wwise DSP natives (sub_82D76B30 already found), XAudio mixer to core 3 | masseffect DSP about -3 core-ms; Gears core-3 idle 56 -> 43 % | TODO (pending since test 8) |
| C9 | Native LZX (XMemDecompress) for streamed packages | gears2 5-7 % of a core while streaming; deadpool | TODO if Batman's packages are LZX (CHECK) |
| C10 | UE3 natives from a console profile: nav fix-up (Gears), TMap/FName find, bone matrices (gears2, masseffect), material uniform replay (XMOW 14.7 % of render thread), SetShaderParameter (XMOW 4.35 %), SetShaderConstantF copy (MK9, Bourne 3.7 %) | 1-15 % each | TODO from a profile: hot lists are EMPTY here |
| C11 | Hot-function cycle (bejeweled3): localized copies, changed-only write-backs, inlined callees, hand natives | bejeweled main 21-25 -> 16-18.5 ms; Sleeping Dogs 759 copies | PART: 4 library natives listed 2026-12-22 (not measured); copies TODO |
| C12 | PhysX one substep a frame + NEON solver (deadpool, asura) | deadpool (no number); Bourne solver 29 % of its thread | CHECK Batman's PhysX (gameplay change for the substep: USER) |
| C13 | Measuring costs off in measuring runs: log_level info (Gears 45 ms per 10 s), switch_perf_count_calls, banjo_renut_draw_counts (0.24 us a draw), stack sampler (gears2 ~8 %), GPU profile | real fps | test tomls run all of them: a "measure" toml with them off |
| C14 | heap free bitmap / AllocRange skip | MK9 load frame 880 -> 350 ms; masseffect frames over 100 ms 39 -> 4 | CHECK (heap_free_bitmap not found here) |

## TODO: exact, GPU and renderer

| # | Item | Gain elsewhere | Here |
|---|---|---|---|
| G1 | The main pass's 55 us of GPU a draw (same at 540 and 720) | Banjo 9-15 us, NFS:MW 10-15, Gears about 15, LP3 27 | OPEN. Lead: the occlusion queries. 200-290 of each capture's draws are query boxes (depth test, no writes), each query two SamplesPassed reports (state.cpp:611, dkCmdBufReportCounter). Test 7 run 2: queries off 01:03:22-01:04:09, main pass 11-15 ms at 640-1590 draws a frame; on again, 13-22 ms at 315-850. One short switch while moving: needs a static A/B. Test 11 (55812f73) logs the GPU time inside the queries every 10 s ("occlusion GPU time"), from their own report timestamps; no cheaper report mechanism exists (ReportCounter only flushes pending barriers) |
| G2 | Shader register spills: XenosRecomp RENUT_CUBE_REGISTERS, RENUT_REORDER_UNGUARD/CHAINS (ports 475/498/501) | PGR3 0.4 -> 30 fps; GPU 30.4 -> 26.0 ms | CHECK the package was built with them; register and local-memory counts of the heaviest pixel shaders |
| G3 | UE3 depth prepass skipped in the game (RenderDPGPrePass hook) | masseffect 20-26 -> 27-30 fps (430 of 2,300 draws); XMOW +1 fps; mw3 35-42 % of wide-scene draws | NO: Batman draws none. All 9 captures (test 9 and before): 6-24 depth-only draws a frame at scene size, no EQUAL-test base pass; the base pass writes its own depth |
| G4 | VS output pruning, texture-sign folding, VS constant folding (UE3 MaxBoneInfluences) | masseffect scene 66 -> 36.6 ms, 21.1 -> 16.0 ms, 15.8 -> 12 ms | CHECK which the base's shader passes already do |
| G5 | Early-Z specialised variants instead of late-Z generic | LP3 base pass 22.7 -> 7.5 ms | test 9: under 2 % of draws generic: small here |
| G6 | Late-frame immediate flip (present threshold) | masseffect heavy windows 25.8 -> 27.7 fps | CHECK the base's pacing key |
| G7 | Batched cache flush for occlusion reports; early GPU submits | WfC 14.8 -> 15.7, 12.4 -> 17.5 fps | CHECK against port 395's form |
| G8 | Predicated tiling off (GUseTilingMode=0) | every UE3 port (correctness, fewer passes) | CHECK what Batman does |
| G9 | Lossless compression on the RGBA16F 7e3 targets | WfC GPU 47.0 -> 44.0 ms | CHECK |
| G10 | Hardware sRGB decode | DmC shaders 56 -> 35 GPR | CHECK |
| G11 | UE3-safety keys: banjo_async_present, banjo_renut_stream_redeem, banjo_deko3d_native_16bit, blur_small_alloc_mb on here | deadpool and DmC turned them off for UE3 (pacing spikes, vertex safety, black 16-bit textures, UE3's own allocator) | CHECK: the black wall and model bugs could be these |
| G12 | Tiled cache (sasrt_gpu_tiled_cache) | slower in 4 ports, faster in tw2de; asura ships it on | one A/B by fps |

## USER: picture or gameplay changes (off by default)

renut_format_7e3_rg11b10 (Gears cell 30.9 -> 28.0 ms); fused fp10 resolve (Gears -0.7 ms); lower-resolution
cutscenes (UE3 cinematic flag; Gears 18-24 -> 30); shadow map sizes, character/environment split (DmC); half-res lens
flares (LP3 -6.5 to -8.5 ms); particle and skeletal LOD bias; size-based small-object cull (masseffect, Bourne);
DynamicLightEnvironment every 2nd frame; GC interval 60 s; PhysX one substep; FSR1 upscale; dynamic resolution.

## NO: measured no gain or harm

masseffect: memcpy native noise, 13 more natives, args_in_registers on top of the diet, function order, real
occlusion slower (it kept fake); Gears: swap thread priority 0x3A spins, store cards fully off; base: vblank display
sync -15-18 %, shadow sort, replay look-ahead, kick submit -2.3 %, floating command stage, a stale PGO profile -9 %,
tiled cache (most games), gpr cap; ssasr_submit_worker and the lock-free queue froze Blacklight; ring thread on an
exclusive core (nfsmw worse); per-game prefetch only from a miss trace.

## Order (after this audit, PGO last)

1. Measuring toml (C13), then a console profile of a repeatable challenge: CPU stacks and GPU passes.
2. G1/G2/G11 (the per-draw GPU cost and the UE3-safety keys), C1/C7 (lock and audio keys: config only).
3. C3/C4/C5/C6/G3/G8 (UE3 hooks found by address), C8/C9.
4. C10/C11 from the profile.
5. USER items as rows in the port menu.
6. PGO + LTO, trained on the finished code.
