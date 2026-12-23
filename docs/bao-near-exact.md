# bao-nx: the not-exact census (step 7)

Every switch below is off in this port until its census on Batman: Arkham Origins' own gameplay is clean. A switch
that can change the picture stays an option even when its census is clean. Numbers come from the PC build's
runtime census (`banjo_diag_runtime_census`, the "[census]" lines every 10 s) on a run in gameplay, not menus.

## Status

No census run yet: the first PC build is in progress (2026-12-15). Every row is "not measured", and every switch
stays off. The Switch build ships with the base's defaults for these (all off), so it is exact.

## Code generation facts already known (2026-12-15)

| Check | Result | Source |
| --- | --- | --- |
| built_ptr_scan | 0 candidates (60,232 functions registered) | tools/built_ptr_scan.py |
| cc_entry_census | none (no pointer-reached function reads v0 or v32-v63 on entry) | tools/cc_entry_census.py |
| cc_exit_census | 7 indirect call sites, 22 reads in 5 forms: v49/v50/v56/v57 into vpkuhus128 / vpkuwus128 at 0x8248EA38, `add r10,r10,rN` at 0x8235F658 | tools/cc_exit_census.py, cc_exit_reads.py |
| r1_preserve | 18,949 of 59,935 functions proven to keep r1; 7 setjmp / longjmp | post_codegen.py log |

## Census table

| Switch | What it changes | Census (counts per window) | Verdict |
| --- | --- | --- | --- |
| BLUR_NEAR_EXACT #1 | signalling NaNs at float copy stores | not measured | off |
| BLUR_NEAR_EXACT #2 | NaNs into float-to-integer conversions | not measured | off |
| BLUR_NEAR_EXACT #17 | divisions by zero, INT_MIN / -1 | not measured | off |
| BLUR_NEAR_EXACT #5 | integer compares copying XER[SO] | not measured | off |
| BLUR_NEAR_EXACT #41 | float compares with a NaN | not measured | off |
| BLUR_NEAR_EXACT #42 | vector max/min lanes that differ | not measured | off |
| BLUR_NX_R1_ASSUME | every function taken as keeping r1 | not measured (needs the guard build's r1 mirror) | off |
| BLUR_LOCALIZE_ABI_TRUST | non-volatile reloads after real calls left out | 7 setjmp / longjmp functions exist: needs the guard race | off |
| BLUR_FPCR_ONE_MODE (CG-13) | scalar denormals flushed on the Switch | not measured (tools/cg13_census.ps1) | base default (on in the Switch build) until the census says otherwise |
| float copies' flush | denormal singles through float copies | not measured | off |
| relaxed singles | single operations with a non-single input | not measured | off |
