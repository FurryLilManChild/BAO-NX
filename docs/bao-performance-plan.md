# bao-nx performance plan (2026-12-15)

What the Switch ports of other large Xbox 360 games did, and what Batman: Arkham Origins takes from each. Read before
test 2's results came back; the console's own numbers decide the order once they are in ("the console decides").

Sources: StevensND/Gears-NX docs/gears-notes.md (Unreal Engine 3, this base, 30 fps at stock clocks: the closest
reference by far), CypherNoodle/FNV-NX, plv890/F-Cry3-NX, recomp-nx/fnxf_xiii,
kabba536/Grand-Theft-Auto-IV-Native-Port-Nintendo-Switch, lemasterxar5/blacklight_reswitch (UE3),
ramonDias07/XMOW-nx (UE3), and the base's docs/off-by-default.md.

## Where Batman stands

| Lever | Batman now | Reference |
|---|---|---|
| Occlusion queries | GetData hooked (sub_82A72C88), every query answers "1000 samples": UE3 culls nothing | Gears: 92 % of draws behind a query; real queries 23 -> 26-27 fps |
| D3DQuery_Issue | not hooked; found: sub_82A729D8 (BEGIN flag 0x2 test, type 9 checks, the 0xFFFFFEED sentinel, ZPASS events) | the base's RENUT_D3DQUERY_ISSUE_HOOK (port 395) |
| Register diet (non_volatile_as_local, non_argument_as_local, elide_lr_stores) | off (app/renut_config.toml) | Gears 26-27 -> 28.8-29.2 fps; FFXIII about 18 % fewer instructions; XMOW part of 28.9 -> 29.8 |
| PGO + LTO | not yet | Gears render thread 16 -> 9.4-10.9 ms; base: +9.2 % fps; a stale profile costs 9 % |
| Store cards | views-only (BLUR_CARD_VIEWS_ONLY ON) | Gears: plain cards, game thread 43-48 -> 37-38 % |
| Shader cache | 7,500 variants shipped, prepared at start | Gears: 30,161 with every generic variant, 0 draws waited |
| UE3 SystemSettings | the 360's own (Coalesced_INT.bin) | nobody has written them at run time: new ground |
| Dynamic resolution | off; 720 fixed | Gears' user refused it; FNV on by default (540-720 handheld); Blacklight off by default |
| 7e3 targets as 11:11:10 | off | Gears: on (not exact), cell 30.9 -> 28.0 ms GPU |
| Logging | off | Gears: "info" cost 45 ms of the game thread every 10 s |

## First targets, in order

Exact (no picture change, on by default once the console confirms):

1. **Real occlusion queries.** Hook D3DQuery_Issue (sub_82A729D8) with RENUT_D3DQUERY_ISSUE_HOOK, check that the query
   object's offsets of XDK 2.0.21250 match AnswerOcclusionQuery's (Blur's XDK; Gears' 2.0.3529 had to change them),
   renut_occlusion_real on. An open city behind walls and buildings should gain at least what Gears' corridors did.
   Watch: XMOW turned them off because its depth was wrong and the hero vanished; Batman's depth matches the
   reference on the PC (play3), so check a character next to a wall in the capture.
2. **The register diet**, Gears' procedure: non_argument_audit.py on a codegen without the options, read_before_write.py
   with them, share_registers for real fragments, setjmp 0x82D95580 / longjmp 0x82D95260 already known. Gears' trap:
   UE3 compiles a D3DX shader at boot and the diet broke the D3DX compiler; its functions were excluded. Check
   Batman's image for D3DXCompileShader first.
3. **Plain store cards** (BLUR_CARD_VIEWS_ONLY OFF): Gears' measured follow-up to the cards' A/B.
4. **Shader cache with every generic variant** (`--generic` over the PC's and the console's lists, merged), as Gears:
   no draw ever waits, a new area draws the generic and compiles the specialised one in the background.
   Test 4 had it only for the 6,726 shaders PC runs had seen; test 5 (2026-12-16) for all 44,247 the base's scanner
   finds in the game's files (progress-log.md).
5. **Console profile, then UE3's hot spots.** Gears found its slow frames in UE3's cross-level navigation fix-up as a
   streamed level came in (made native, exact, 10-15 %); Batman streams a whole city. memcpy as the host's (Gears'
   gears_native_memcpy). Only from a console profile.
6. **PGO + LTO**: next since 2026-12-22 (once nothing else significant is left; progress-log.md session
   5). Retrain after every change to the code above.

Picture changes (each a toggle in bao-nx.toml, off by default):

7. **UE3's own SystemSettings, written into the engine at run time** (Coalesced's file may carry a hash check, as Mass
   Effect's does, so not by editing the file). Batman's keys, from Coalesced_INT.bin's [SystemSettings]:
   DynamicShadows, LightEnvironmentShadows, MaxShadowResolution (512), MaxWholeSceneDominantShadowResolution (1344),
   AmbientOcclusion (HBAO), MotionBlur, DepthOfField, Bloom, bAllowLightShafts, Distortion, LensFlares, FogVolumes,
   bAllowDownsampledTranslucency (half-resolution particles and smoke), DetailMode, SkeletalMeshLODBias,
   ParticleLODBias, ScreenPercentage with UpscaleScreenPercentage (UE3's own scaler, its UI at full resolution), the
   TEXTUREGROUP sizes. GTA IV's port shipped this kind of profile (density, draw distance, shadow cascades, reflection
   intervals, motion blur off); Blacklight a crowd density. The first step is finding GSystemSettings in memory.
8. **Lower 3D resolution with the HUD at full resolution**: Gears' cutscenes at 522 lines (UE3's cinematic flag in the
   PlayerController) and menus at 540 with their text at 720; FNV's dynamic 540-720 with FSR1; GTA IV 960x540 + FSR1;
   FFXIII 1024x576. The base has banjo_renut_dynamic_resolution and the bicubic present.
9. **renut_format_7e3_rg11b10** (scene targets at half the bytes; no alpha) and Gears' shadow map sizes, measured on
   Batman's own scenes.

Clocks: Gears holds 30 at stock with the official 460.8 MHz handheld GPU mode (banjo_gpu_boost, on here); Far Cry 3
and GTA IV need an overclock. Frame generation (FNV, Blacklight: LSFG) needs the player's own Lossless.dll.

## Measured as no help elsewhere (skip)

- sasrt_gpu_skip_inert_draws (Blacklight: 0 draws skipped, render-thread cost only); banjo_renut_shadow_sort
  (+1.1 ms); thread priority and core keys (FNV 23.47 vs 23.84 fps); vblank display sync (-15-18 %);
  ssasr_submit_worker and the lock-free queue (Blacklight: freezes); gears_swap_thread_priority (Gears: spins).
- Far Cry 3 and GTA IV: lower resolution "gives little" when one CPU thread records the draws. Batman's first console
  profile says which side limits it before any picture change is chosen.
- deadpool-nx (UE3) keeps banjo_renut_stream_redeem off for vertex safety: check before turning it on.
