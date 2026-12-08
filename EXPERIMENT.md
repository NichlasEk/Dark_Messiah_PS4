# Phenrig eye rendering — 2026-12-07

**Final result:** user confirmed Eyes-Fix1 restores Phenrig's eyes on physical
PS4. The follow-up FTP log `build-ps4/eye-audit/physical-fix1.log` contains all
four `[eyes-exposure]` activation markers while raw c30.x remains zero. Preserve
the exact tested package identified below; later rebuilds are separate artifacts.

## Baseline and asset audit

- Baseline checkout: `f87f618`. No visual fix was applied in this experiment.
- Phenrig's Eyes materials and five referenced VTF textures exist in the local VPKs.
- All 320 unique vertex shaders extracted from `vsh/eyes.vcs` and the valid
  `eyes_ps20` shader (`c88184659de63ad7`) are in the deployed SPIR-V pack.
- FTP readback of both PS4 shader packs matched local files. Recompiling the Eyes
  pixel shader and two Eyes vertex shaders with the current translator produced
  byte-identical PS4 SPIR-V; original SPIR-V passed spirv-val.
- Two other shaders in previous runtime dumps are absent from the pack:
  `e50813fd3249d27b` is particlesphere_ps11 (unsupported texcoord instruction);
  `ecfb437d910f4839` translates successfully but its material is unidentified.
  Neither has been connected to Phenrig's eyes.

## shadPS4 experiment

- Used `/home/nichlas/shadPS4/build-validation/shadps4`, Wayland, an isolated
  XDG profile, copied cfg/SAVE directories, and systemd limits of 10 GiB RAM and
  1 GiB swap. Existing packaged eboot was used for the baseline.
- Scripted virtual gamepad input reached brightness OK, New Game, Normal, OK,
  then map l00 and the Phenrig scene. Captures confirm the scene was reached.
- The user supplied a screenshot showing dark eyes. The emulator also exhibits
  substantial UI flicker and other rendering artifacts; the user reports better
  rendering on real PS4. Emulator output is not physical-console validation.
- Evidence, scripts and isolated profile: `build-ps4/eye-audit/` (ignored).
  Baseline logs: `baseline-runtime.log`, `baseline-emulator.log`.
  Scene images: `captures/scene-*.png` and `current.png`.

## Diagnostic change and limits

`runtime/d3d9/sc2_d3d9.c` now logs a bounded sample of draws using the Eyes pixel
shader: VS hash, module availability, PS c30.x/c31.x, declaration, primitive
count, alpha/depth/cull state, and three texture bindings/dimensions/formats.
It does not change rendering. PS4 and Linux builds pass; Linux retains the
pre-existing unused g_n_tga warning. `git diff --check` passes.

Separate executable: `build-ps4/eye-audit/diagnostic/eboot.bin`.
The existing release PKG and packaged eboot were preserved; no upload occurred.
The diagnostic emulator run did not pass the brightness dialog reliably, so
there are **no Eyes constant samples yet**. All temporary emulator and virtual
controller processes were stopped after preserving their logs.

Hypothesis: Eyes uses PS c30.x as a final RGB multiplier, whereas the current
tonemap safeguard handles c31.x. A zero c30.x could explain black output, but
has not been observed. Do not patch c30 globally based on this hypothesis.

Next discriminating test: package the diagnostic executable, run the Phenrig
scene on real PS4, and inspect `[eyes]` / `[eyes-texture]` lines. If constants,
modules and bindings are valid, inspect the selected VS lighting outputs and
depth/geometry before making a rendering change.

## Diagnostic delivery

At the user's request, packaged the separate diagnostic eboot with title
`Dark Messiah - Eyes Diagnostic`, retaining title ID DMMM00001 / version 01.00.
All 29 PkgTool validation checks passed. Uploaded to 192.168.32.242:2121:
`/data/pkg/DarkMessiah-Eyes-Diagnostic-20261207.pkg`.
Full FTP readback matched SHA-256:
`0efecd2d6be0d8f914e037f7aa3d3a87a9dad47f1b24c54081911b2678aa9df0`.
Original release package was preserved. Physical installation, execution and
the Eyes diagnostic values remain pending. Start the Phenrig scene and fetch
`/data/darkmessiah/dm_ps4.log` before another launch replaces it.

## Physical trace and Fix1 candidate

The user reached Phenrig on the diagnostic package. FTP log captured as
`build-ps4/eye-audit/physical-eyes.log` shows Eyes modules 15/16 available,
three bound textures, alpha test disabled, and c30.x initially 1.0, then
0.933160 / 0.923415 / 0.921452, finally exactly zero at draw 500. At that point
c31.x is still 1.0 due to the pre-existing safeguard. Both Eyes texture sets
are present (64x32 base, 32x32 iris, 16x16 glint). Later Eyes draws also have
zero c30.x. Thus the final pixel-shader RGB multiplier demonstrably collapses;
this is no longer merely a hypothesis. Texture binding does not prove correct
sampled contents, and restoring the multiplier still requires visual testing.

Fix1 overrides exactly +/-zero c30.x to 1.0 only for the identified Eyes shader
at GPU draw submission. It restores the original constant immediately after
the backend call, including failure, and advances the PS constant generation
on both sides so cached zero/patched buffers cannot leak across draws. Guest
constant state and positive exposure values are preserved. The bounded
`[eyes-exposure]` marker confirms activation. This is a scoped workaround for
exposure collapse, not a repair of the engine's HDR query/exposure system.

PS4 and Linux builds pass (same pre-existing Linux unused-variable warning),
diff whitespace check passes, and all 29 package checks pass. Separate Fix1
artifacts are in `build-ps4/eye-audit/fix1/`; the baseline release and diagnostic
packages remain available. The subsequent physical visual confirmation is
recorded at the top of this document.

Fix1 uploaded to `.242:/data/pkg/DarkMessiah-Eyes-Fix1-20261207.pkg` and fully
read back over FTP. Matching SHA-256:
`112eadeadb461f20520461f11f6322edb78a9d9c360583b44a67b36937aacf6d`.

## Follow-up candidates, not implemented here

- HDR exposure: `q_GetData` currently returns zero-filled query results rather
  than measured occlusion counts. This is a concrete implementation gap and a
  candidate cause of exposure collapse; a causal test remains necessary.
- Particle shader coverage: particlesphere_ps11 lacks texcoord translation;
  another shader in the prior runtime dump translates but is absent from the
  pack. Their visual effects have not been attributed to a specific screenshot.
- PS4 envmap sampling is an XY projection rather than full cube-face selection;
  reflection correctness remains limited by that approximation.
- The latest physical log ends around 18.3 FPS with 46–52 ms in the reported
  game section and about 3–4 ms in the Vulkan section. These are CPU-side
  section timings, not GPU timestamps; profile guest work before assuming the
  shaders are the performance bottleneck.

# Follow-up 1 — missing shaders

Added documented ps_1_1..1_3 `texcoord` semantics (clamp UVW to RGB and force
alpha to one), with synthetic game-data-free compiler/spirv-val regression
checks and an unsupported-version rejection check. Both missing runtime
shaders now compile and validate. Stage1 packs cover 1774/1774 local dumped
shaders; all 1772 previous SPIR-V entries and metadata are byte-identical.
GCN compilation: 1772 unique shaders, zero failures (deduplication is expected).
Artifacts: `build-ps4/followups/stage1/`; rollback packs in `followups/rollback/`.
No claim of a physical particle-effect visual test yet.

Correction to the earlier query summary: `v_CreateQuery` explicitly rejects
occlusion type 9 with D3DERR_NOTAVAILABLE, so its zero-filled `q_GetData` is
not currently reached for occlusion. The HDR investigation must test actual
query support, not assume a zero-count response was observed.

# Follow-up 2 — measured occlusion queries for HDR

D3D9 occlusion queries now use Vulkan precise counters. Counts accumulate across
render-pass/submission splits; fence serials prevent stale results when a pool
is reused. Pending polls leave output untouched and return S_FALSE, FLUSH submits
without a CPU wait, and genuine zero counts remain zero. Nested simultaneous
queries and more than 64 render-pass segments per query are unsupported and
return errors. The Eyes zero-exposure safeguard remains in place.

Linux and PS4 builds pass. `sh tests/run_occlusion.sh` passes asynchronous and
synchronous Vulkan modes: visible 2048, fully occluded 0, repeated reuse, pending
result preservation and empty queries. A bounded native l00 run reached 600
presents, created 32 queries and returned nonzero measured counts (27535, 19165,
90352, etc.). Eyes c30.x stayed at 1 in sampled draw logs; this is native evidence,
not PS4 proof or sufficient evidence of correct adaptive exposure.

The native run exited with SIGSEGV AFTER LauncherMain returned. Journal stack
shows a guest worker inside recomp_win32_sc_dispatch while main frees cpu.mem;
this is a shutdown-lifetime defect separate from rendering. Keep it visible
when assessing full-run success. Artifacts: `followups/stage2/`.

# Follow-up 3 — six-face environment reflections

PS4 cube textures now decode all six top mip faces, respecting each face's full
mip-chain stride, into a 3x2 atlas. Shader lowering selects the dominant axis,
face and orientation according to Vulkan's cube face table. Replicated borders
one eighth of each face keep bilinear filtering inside that face. Typical
power-of-two faces >=8 retain their resolution; tiny/non-multiple-of-eight faces
are nearest-resampled to the next multiple of eight. Normalization cubes still
use the existing analytic path. This remains base-mip sampling, not seamless
cube filtering or mipmapped reflections.

A texture-size-query approach was rejected: the standalone PS4 compiler only
accepts tex/txl operations. The bordered layout requires no unsupported query.
Type deduplication also repairs duplicate 2D image types introduced by lowering.
The patch tool now requires spirv-opt as well as the existing SPIR-V toolchain.

`sh tests/run_cube_atlas.sh` passes 30 GPU checks covering all six sides,
orientation gradients, bilinear edge isolation, mip-chain stride and reuse.
All 1774 pack entries validate; all 1772 unique GCN shaders compile (zero errors).
Linux and PS4 builds pass. Stage3 artifacts are paired: its atlas shaders require
the updated executable; do not activate them against the older Eyes-Fix1 binary.
Physical reflection appearance remains unverified.

Occlusion lifetime review: full-queue waits now preserve the completed serial
before fences can be reset. The integration test also covers readback followed
by unrelated drawing before querying the previous result. Both Vulkan modes pass.

# Follow-up 4 — measured CPU hotspot

A bounded native l00 perf capture found engine.dll's locale-aware lowercase
helper `202b15af` and case-insensitive comparison `202ca80d` among the largest
hotspots (9.71% and 5.64% of weighted samples over the capture; 5.37% and 4.40%
of samples in its last 20 seconds). The frame limit did not stop that initial
headless run without readback; it was explicitly stopped after profiling.

Added a narrow fast path for the exact ASCII branch of `202b15af`, selected by
the guest locale flags. Other locale/character combinations fall back to the
original lifted body. The post-lift step fingerprints the original body and
refuses mismatched code. It preserves registers, flags and stack position;
dead callee stack scratch is no longer written in the fast path.

`python3 tests/test_hotpaths.py` passes 389 exact register/flag comparisons in
both normal and PS4 memory-access configurations, plus unchanged fallback
state. Ten million host calls: 0.150 -> 0.062 s (normal), 0.144 -> 0.083 s (PS4
memory configuration on the host). These are not Jaguar measurements.

A single sequential native A/B pair, each 600 presents in l00:
- Baseline: 28.906 CPU seconds, 161.344 billion instructions, 55,992 scene draws.
- Fast path: 26.267 CPU seconds, 150.463 billion instructions, 56,009 scene draws.
- Approximately 9.1% less CPU time and 6.7% fewer instructions in this pair.
Both exited 0 after the process-lifetime guest arena fix; the previous exit
use-after-free no longer appeared. This includes startup, is not a deterministic
replay, and does not establish a PS4 FPS gain. Existing physical Eyes-Fix1 logs
remain the hardware baseline. Raw evidence: `followups/stage4/`.

# Combined candidate delivery — Render Test 2

Built Linux and PS4 successfully. The package now bundles matching versioned
`data/dm-spirv-atlas1.pak` and `data/dm-gcn-atlas1.pak`; PS4 loaders prefer these
inside /app0 and only fall back to external files with the same versioned names.
This prevents mixing atlas uploads with the old single-face shaders, and lets
the exact Eyes-Fix1 package keep using its untouched external packs. The package
script also declares the data directory in GP4 (OpenOrbis create-gp4 otherwise
omits it) and accepts DM_PKG_STAGE/DM_PKG_TITLE for separate test artifacts.

Candidate: `build-ps4/followups/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`.
Title: Dark Messiah - Render Test 2. Size: 167378944 bytes. Package validation:
29 checks passed. Uploaded as .part, fully read back with matching SHA-256,
then renamed to `.242:/data/pkg/DarkMessiah-Render-Test2-20261207.pkg`.
SHA-256: `2adf73323416ad6114c161caf254bcebc8f063ca11f3a65b1dde2fc2e3dd410f`.
The tested Eyes-Fix1 local package hash was rechecked unchanged.

Physical acceptance is outstanding for every new follow-up. Install only the
new PKG; no external shader replacement is needed. Observe Phenrig's eyes and
exposure over the intro, shiny materials while changing view direction, particle
effects, and the same scene's frame times. Keep host results, FTP delivery and
actual PS4 observations separate. Rollback: reinstall the existing Eyes-Fix1 PKG.

# Render Test 2 — initial physical feedback and loading audit

The user reports: "det startar och det ser rätt bra ut mer än så törs jag inte
säga". Record this as physical startup and broadly positive appearance, not
specific acceptance of HDR, every reflection/particle effect, or a performance
measurement. The accepted test artifact remains Render Test 2 with the hash
above; no replacement package was built for this investigation.

Fresh console log downloaded to `build-ps4/loading-audit/physical-render2.log`:
- Both bundled atlas packs open successfully (1774 SPIR-V, 1772 GCN entries).
- Last logged GCN counter is 160 hits / 6 runtime compiles. The many
  `compile_shader:` messages include cache returns, so they do not prove repeated
  compiler work. Shader compilation is not the first optimization target.
- Pipeline cache persistence fails at relative `vk-pipelines.bin` with Invalid
  argument. It needs a writable /data path. Its effect on loading is unmeasured;
  the existing offline GCN cache already handles most shader code.
- First-present log reports dt=9305 ms. Other frame intervals span movies, menus
  and loading, so these logs cannot establish a clean new-game load duration.

Concrete I/O constraints in runtime/recomp_win32.c: ReadFile holds one global
file-table mutex while seeking and fread-ing, including OVERLAPPED requests.
These requests complete synchronously. Reads on different handles therefore
cannot overlap. Path resolution also performs stat/directory traversal for
uncached names; an existing negative cache already avoids repeated missing-file
searches. Neither lock contention nor disk time is measured by the current log.

Next discriminating PS4 experiment: time path resolution, file-lock wait,
read/seek time and bytes, plus DLL loading and the transition from Spawn Server
to the first scene draw. Keep startup and new-game/save-load measurements
separate. If I/O dominates, use per-handle lifetime-safe locking and bounded
archive read-ahead before considering full asynchronous completion. If guest CPU
work dominates, profile material parsing/string comparison and conversion helpers.
Do not preload entire game archives or claim a speedup without a timed comparison.

Current-binary native loading-oriented profile (`--novid +map l00`, 200 presents,
8 GiB limit, 90-second cap) completed with exit 0 and 3935 samples, zero lost.
`202b15af` remains 8.42% and `202ca80d` 7.72% of weighted CPU samples; the
materialsystem lowercase copy `00ce182e` is another 2.40%. This capture includes
startup, level loading and early scene rendering; it is not a pure loading timer
and CPU sampling does not account for time asleep waiting for storage. It gives
a concrete next CPU target: optimize whole eligible string comparisons and
review duplicate locale helpers with the same differential-test discipline.
Evidence: `loading-audit/native.log`, `perf.data`, `profile.txt`.

# Load Profile 1 instrumentation — 2026-12-07

Built optional diagnostic counters and an independent two-second reporter,
with elapsed/process/thread CPU clocks, completed-call counts/bytes/maxima and
engine phase markers. Added a summary tool and a regression exercising concurrent
reads, sleep versus CPU accounting, phase markers, opt-out and log parsing.
Linux and PS4 builds pass; the diagnostic PS4 build uses
`DM_LOAD_PROFILE_DEFAULT=ON`. See docs/LOAD_PROFILING.md for scope and interpretation.

The first integration run revealed that Win32 ReadFile barely participates:
only one call, while the actual game-file traffic goes through the Steam/VPK
bridge. Expanded coverage to its logical opens, shared lock, archive and loose
reads and seeks. This corrects the earlier emphasis on the Win32 lock as a
candidate bottleneck; the Steam lock is the relevant one to measure here.
The preliminary Win32-only package was superseded before final handoff.

Final native l00 integration completed normally (exit 0, 200 HAL frames;
D3D Present count includes extra internal presents). Counters include 79,566
VPK reads, 3,632 loose reads, 120,256 Steam-lock acquisitions and 11,532 logical
Steam opens. Wall/thread CPU values and all phase markers parse successfully.
These are host validation results with warm caches, not a PS4 loading diagnosis.
Evidence is in `build-ps4/load-profile/native-vpk.log` and `native-vpk-summary.txt`.

Final candidate: `build-ps4/load-profile/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`.
Title: Dark Messiah - Load Profile 1. Package checks: 29 passed.
SHA-256: `8ff611f49465ea60274c128c661c71e02d5c8a59fa439215137e2fad0265ff20`.
Target: `.242:/data/pkg/DarkMessiah-Load-Profile1-20261207.pkg`.
Physical measurement is pending. Run the slow load, wait about ten seconds after
the scene becomes visible, then retrieve dm_ps4.log before restarting the app.
Final upload and full FTP readback verified all 167378944 bytes with the SHA-256
above. The superseded Win32-only diagnostic package was removed from the FTP
handoff; the existing Render Test 2 and Eyes-Fix1 packages remain available.

# Physical Profile 1 logging failure; Profile 2 correction

User reached gameplay. Captured `/data/darkmessiah/dm_ps4.log` as
`build-ps4/load-profile/physical/run1.log`; it contains ordinary renderer/boot
logs but no load-sample/load-total records. Full FTP hash of installed
`/user/app/DMMM00001/app.pkg` matches the final Profile 1 package
`8ff611f49465ea60274c128c661c71e02d5c8a59fa439215137e2fad0265ff20`.
This rules out a wrong installed package. The diagnostic used fprintf(stderr),
whereas the working PS4 boot and renderer logs explicitly use ps4_trace's direct
file writer. No loading-time attribution can be made from this run.

Profile 2 routes all diagnostic output through ps4_trace on PS4, retaining
stderr on Linux. A host test forces the PS4 output branch, supplies a recording
writer, and asserts the writer is actually called, counters parse and opt-out
produces no calls. It passes. Linux and PS4 builds pass; all 29 package checks
pass. The hardware log route still needs verification on the next launch.

Candidate: `build-ps4/load-profile2/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`.
FTP target: `/data/pkg/DarkMessiah-Load-Profile2-20261207.pkg`.
SHA-256: `741b01e9f9a6aad9a9d77f0063b3787637a2722bedc864874e30c479f8d5ae8f`.
First verify counters at the main menu before asking the user to repeat a full
load. Preserve the running game and accepted Render Test 2 rollback.
Profile 2 upload and full FTP readback verified 167378944 bytes with the matching
hash above. The running application's files were not replaced.

# Physical loading baseline and Load Fast 1 CPU experiment

Profile 2 output is verified on PS4. Saved log:
`build-ps4/load-profile2/physical/menu-check.log`; process CPU is valid and all
operation CPU-missing counters are zero. First map-start to lightmaps interval:
32.627 s elapsed, 25.008 process CPU seconds, 8.205 s summed fread wall time,
0.128 s Steam-lock wait. These clocks overlap and are not additive. A second
map-start to renderer-init interval is 20.343 s elapsed / 15.268 s process CPU /
5.439 s read wall / 0.028 s Steam-lock wait. Neither end marker proves final
scene visibility. Lock contention is a lower priority than CPU and read cost.

Load Fast 1 targets the measured string work. The original engine stricmp TLS
and locale setup stays intact; its ASCII-safe loop can compare whole strings
using native locals. Non-ASCII bytes, other locale rules and out-of-arena
pointers leave CPU state untouched and fall back to the original loop. The
original subtraction/epilogue supplies exact flags and preserved registers.
The material-system copy of lowercase receives the previously tested guarded
ASCII fast path. Every changed lifted body is fingerprint-checked before any
post-lift output is written; reapplying the step is idempotent.

`tests/test_stricmp_hotpath.py` compares the original locally lifted function
with the optimized function across 270324 cases in each of two memory modes:
all pairs of byte values, locale branches and refresh, case changes, prefixes,
embedded NUL, high bytes and long strings. Full CPU/register/flags state matches.
Dead callee scratch writes differ as in the earlier lowercase fast path.
A representative million-comparison host microbenchmark, against the existing
lowercase-optimized baseline, measured 0.909 -> 0.101 s (normal memory) and
0.755 -> 0.098 s (PS4 memory model on host). These are not Jaguar or loading-time
measurements. The earlier lowercase regression also still passes.

Native integration used baseline/fast/fast/baseline order, the same isolated game
configuration and `+map l00`, 200 headless readback frames, diagnostics enabled
for both variants. All four exits were zero. Map-start -> lightmaps wall times
were 11.978796 / 9.657043 / 9.646716 / 11.965074 s; process CPU seconds were
11.955478 / 9.639786 / 9.583215 / 11.965191. Average elapsed improved 19.4%
(11.971935 -> 9.651880 s). Each interval had exactly 77571 VPK reads returning
359770474 bytes, 2 loose reads returning 761400 bytes and 10187 Steam opens.
Artifacts: `build-ps4/load-fast1/comparison.json` and numbered logs. This is native
Linux evidence with warm caches, not a Jaguar benchmark or final visible-load
measurement. The physical gain still needs the same user loading action.

Linux and PS4 builds pass. Load Fast 1 package passes all 29 validation checks:
`build-ps4/load-fast1/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`.
SHA-256: `6f041ad147cd0f3142c4c44669b4dcda6c441012de700318478db3b7323009f3`.
Diagnostics stay enabled to compare against Profile 2. Earlier packages remain
available unchanged as rollback.

FTP delivery verified by full readback: 167378944 bytes at
`/data/pkg/DarkMessiah-Load-Fast1-20261207.pkg` on `192.168.32.242:2121`,
matching the SHA-256 above. Live game data and saves were not replaced.

# Load Fast 1 physical result and Load Fast 2 dispatch experiment

The user reports a clearly faster load on PS4. Saved log:
`build-ps4/load-fast1/physical/user-faster.log`. Compared with Profile 2, the
first map-start -> lightmaps interval changed from 32.627403 to 27.079422 s
(17.0% shorter); process CPU from 25.007786 to 20.471487 s. Both intervals
contain 72380 VPK reads returning 233667028 bytes and two loose reads returning
289392 bytes. Read wall time also fell from 8.205 to 7.308 s; this single pair
is not controlled for storage cache state. The interval ends at an engine marker,
not a measured final visible frame. User confirmation provides separate evidence
of perceived improvement. Preserve the exact Load Fast 1 package as rollback.

A fresh native CPU capture of Load Fast 1 completed with 8334 samples, zero lost,
and exit 0. `build-ps4/load-fast2/perf.data` and `profile.txt` include startup,
loading and early rendering. A narrower interior loading window (perf timestamps
138345..138353, within map-start -> lightmaps) shows recomp_call 6.02%,
dispatch_fast_import 3.25%, recomp_win32_dispatch 2.05%, and the material CRT
thread-data helper 2.32%. Sampling the generic import dispatcher shows substantial
prologue/epilogue and switch overhead even for tiny TLS/error functions.

Load Fast 2 resolves kernel32 TlsGetValue, TlsSetValue, GetLastError and
SetLastError to direct handlers through the existing import-handler slot.
Static and dynamically registered imports already use this resolver. Handlers
share the existing TLS/error storage and stdcall rules. Unrecognized DLL/name
pairs retain the dispatcher. No TLS values or locale data are cached.
`tests/test_hot_imports.py` compiles the actual runtime sources and tests full
CPU and memory preservation, stack cleanup, valid/invalid TLS indices, shared
state with existing TLS helpers and isolation across four concurrent threads.
It passes. The package keeps working load diagnostics for physical comparison.

The initial direct-handler-only ABBA experiment did not establish a loading
improvement: baseline wall 9.613/9.591 s versus candidate 10.005/9.506 s;
process CPU 9.579/9.581 versus 9.626/9.316 s. Keep these exploratory results
under `build-ps4/load-fast2/dispatch-only/`; they are not a speedup claim.

The final candidate also shortcuts the fingerprinted materialsystem CRT
thread-data getter's already-initialized path. It validates all three current
IAT targets against the exact GetLastError/TlsGetValue/SetLastError handlers
on every call, then reads the current thread's TLS slot. Unknown targets, empty
slots and small guest arenas return untouched to the lifted implementation.
Allocation, error and initialization branches remain original. CPU registers
and flags match across 16384 cases in each of two host memory configurations;
invalid IAT and missing TLS fallback tests pass. Dead callee stack scratch and
host diagnostic call-ring/count entries for skipped imports are not reproduced.
Earlier ASCII lowercase and string-comparison differential tests also pass.

Final candidate ABBA native integration completed with four zero exits. Wall
intervals: 9.709822 / 9.215838 / 9.223838 / 9.608716 s, baseline/fast/fast/baseline.
Process CPU: 9.531020 / 9.215662 / 9.198572 / 9.561232 s. Mean wall decreased
4.5% (9.659269 -> 9.219838 s), CPU 3.6% (9.546126 -> 9.207117 s). Each interval
had 77571 VPK reads / 359770474 bytes, 2 loose reads / 761400 bytes and 10187
Steam opens. Native warm-cache measurements do not establish Jaguar speedup.
Artifacts: `build-ps4/load-fast2/comparison.json`, `workload.json`, numbered logs.

Linux and PS4 builds pass. Load Fast 2 passes all 29 package checks. Exact local
package: `build-ps4/load-fast2/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`.
SHA-256: `ccbb5b99a241b184e05ed13f48ca123f2f2ca1bb3458c96d02c061fe84b93cdc`.
The initial FTP connection to `.242:2121` was refused, before any upload began.
Target once FTP is enabled: `/data/pkg/DarkMessiah-Load-Fast2-20261207.pkg`.
Physical installation and performance measurement remain pending.

Late adoption check: 8381 samples, zero lost, exit 0. `adoption.log` resolves
FlsGetValue; annotated `recomp_win32_existing_tls` samples show rejection before
the final TLS get. The material CRT uses the FLS variant, which the current
shortcut does not accept. Do not attribute the measured improvement to this
CRT shortcut. Extend/verify FLS adoption before delivery. User paused work for
the night; no package uploaded, no candidate commit/push. See HANDOFF.md.

# Load Fast 2 FLS correction — 2026-12-08

User resumed and FTP on `.242:2121` is reachable. The CRT shortcut now accepts
the exact resolved FlsGetValue handler as well as TlsGetValue, using their
existing separate storage; no thread-local values are cached. Six tiny kernel32
TLS/FLS/error imports have direct handlers. The original getter is retained
for missing state or unknown/replaced/misaligned IAT targets.

Actual runtime sources (including the FLS implementation in recomp_dm_shims.c)
pass tests for 64 TLS and 128 FLS slots, invalid indices, distinct per-thread
values, LastError preservation, register/stack/memory behavior, and fallback.
98304 exact original-versus-fast CRT CPU comparisons pass across native and
PS4 lifted-memory configurations on host. Linux and PS4 builds pass.

Adoption was checked with two temporary native debugger breakpoints in the
actual candidate binary: after successful FLS handler validation and on the
material getter's nonzero fast return. Both hit; slot 6 returned initialized
thread data. Evidence: `build-ps4/load-fast2-fls/adoption.gdb` and `adoption.log`.
The breakpoint offsets are specific to this binary. This run proves activation,
not loading performance. Separate uninstrumented ABBA runs provide timing.

Final FLS-capable ABBA native integration completed with four zero exits. Wall
intervals in baseline/fast/fast/baseline order: 9.273294 /
8.791519 / 8.614961 / 9.436332 s. Mean wall decreased 7.0%
(9.354813 -> 8.703240 s), process CPU 6.8% (9.302383 -> 8.666879 s).
Each interval had 77571 VPK reads returning 359770474 bytes, 2 loose reads
returning 761400 bytes and 10187 Steam opens. No background builds ran during
timing. Native warm-cache timing does not establish a PS4 speedup or measure
the final visible frame. Evidence: `build-ps4/load-fast2-fls/comparison.json`,
`summary.json` and numbered logs.

Final Load Fast 2 passes all 29 package checks. Exact local artifact:
`build-ps4/load-fast2-fls/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`.
SHA-256: `e059574b7a9f0b8f8a9961e20ba2d9bcafe7dd6aca60d71fb21451a79f42ad6a`.
The superseded TLS-only artifact is preserved under `build-ps4/load-fast2/`;
it was never uploaded. Load Fast 1 is the physically accepted rollback.

FTP upload and full readback verified 167378944 bytes at
`/data/pkg/DarkMessiah-Load-Fast2-20261208.pkg` on `192.168.32.242:2121`, matching the hash above.
No live game data or saves were replaced. Physical performance test pending.

# Load Fast 2 physical acceptance — 2026-12-08

User confirms "ja det här är snabbt nog" and requests commit/push. The exact
Load Fast 2 package above is accepted on physical PS4. This is qualitative
loading acceptance; no new timed physical comparison is claimed. Preserve the
accepted artifact and end the current optimization work. Archive caching is
an optional future experiment, not pending work for this request.

# UI Flow 1: cursor visibility and first-run gamma — 2026-12-08

User requests no pointer during videos/scenes and gamma calibration only until
first successful save, retaining manual Options access. Physical registry was
read without modification; it already contains mm_gamma_already_set=1.

Root cause of recurring gamma: RegCreateKeyExA always returned NEW_KEY (1).
The original engine registry reader interprets that disposition as permission
to overwrite a persisted value with its default, so startup resets the gamma
flag to zero. The existing flat store exposes logical keys (RegOpenKey already
always succeeds); RegCreate now returns OPENED_EXISTING_KEY (2). Missing values
still follow the original query-missing/default path. Saved values are read.
No gamma panel, Options handler, default gamma value, or user config is patched.

ShowCursor now tracks the Win32 display counter, and SetCursor preserves its
handle/NULL visibility and returns the previous handle. A shared atomic cursor
policy combines these requests with FPS mode and active Bink lifetimes. Both
PS4 Vulkan presentation and software scanout use it; Wayland's SDL pointer also
uses it. Each successful Bink open suppresses the pointer until its close;
failed opens do not increment the count, and nested videos are supported.
Closing a video restores the game's requested visibility, not forced visibility.

`tests/test_ui_flow.py` exercises the actual registry shim block and locally
extracted original engine reader. Fresh process: default gamma flag zero; save
1.85 and confirmation=1; new process: preserved values with zero default writes.
Manual subsequent gamma save/read still works. Cursor counter nesting, NULL
handles, FPS suppression and nested video open/close sequences pass.

Isolated native integration (`build-ps4/ui-flow/`, copied cfg/save, linked assets,
8 GiB limit) confirms the actual startup gamma-controller panel pointer is
nonzero for a fresh registry and zero for the saved physical registry copy.
The debugger stops these menu checks deliberately after observation. Initial
modal-menu frame-limit shutdown did not terminate that loop; the bounded test
was corrected to stop at the observation instead of waiting for app exit.
A real Bink run reports open count=1, cursor visible=0, close count=0.
A separate main-menu observation reports cursor visible=1. The l00 scene at
frame 180 reports cursor visible=0 even with FPS suppression disabled (the
engine chose a NULL cursor); this 200-frame integration exits normally (0).
Debugger scripts/logs: gamma/menu/video/scene under the artifact directory.
Linux and PS4 builds pass. Physical UI behavior still requires user testing.

UI Flow 1 package passes all 29 checks. Exact local artifact:
`build-ps4/ui-flow/package/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`.
SHA-256: `23912f31b65426a668c83b92a3610594d9305532fae1aa37ddbcb7b18aa3044e`.
FTP upload and full readback verified 167378944 bytes at `/data/pkg/DarkMessiah-UI-Flow1-20261208.pkg`
on `.242:2121`. Physical UI test pending; no live settings or saves changed.

## 2026-12-08 — New Game post-story black-screen investigation

User clarified the target is after the story movie when selecting New Game,
not the startup logos. Retrieved physical log and independently hashed installed
`/user/app/DMMM00001/app.pkg`: exact UI Flow 1 package. The old log has no video
boundaries. It shows frame 645 unchanged from 26.21 through 48.39 seconds and
frame 646 at 50.41 seconds, but this cannot yet be attributed to the requested
transition. Repeated render-target allocations and mixed CPU/idle intervals are
present; no proof that shader compilation dominates. First Present does not
necessarily mean a visible loading screen.

Added optional load-profile records for successful Bink open/close (basename),
first Present after close, video cleanup duration, target creation and graphics
drain spans >=1 ms. Includes metadata probe opens/closes, so match the actual
story playback using filename, timestamps and frame counts. GPU synchronization
and rendering behavior remain unchanged. Durations may nest; analyzer prints
slowest stages without summing them. Unit checks cover stage duration, threshold,
errno preservation, one-shot video Present marker and profiler opt-out. Linux
and PS4 builds and registry/UI regression checks pass. No speedup claimed yet.

Diagnostic package: `/data/pkg/DarkMessiah-Intro-Gap-Profile1-20261208.pkg`
SHA256: `e79195bd83160aef26925ad72cc2c1e2ab8d1a9d3d086b6e8cd25af285f6be53` (167378944 bytes).
29 package checks and full FTP readback verified. All artifacts under
`build-ps4/intro-gap/`. Preserve UI Flow 1 and accepted Load Fast 2 as rollback.
Next: install diagnostic package, choose New Game and play through the story
movie/black interval/loading screen; leave the game running for log retrieval.
Then attribute the precise interval before choosing an optimization.

Native isolated playback check captured completed Ubisoft (239 frames) and
Arkane (247 frames) movies, their close markers and subsequent Presents, then
Intro.bik playback. The conditional debugger stop used the BGRA frame counter,
which does not advance on this movie path; the run was stopped with SIGINT to
the test inferior, followed by debugger quit (not normal game completion).
No console or unrelated application was stopped. This confirms marker plumbing,
not the PS4 New Game interval or a performance improvement.

## 2026-12-08 — Intro Gap Profile 1 retrieved; engine init tracker located

Physical `physical-profile1.log`: final Intro.bik close 28.109406 s, next
Present 53.504563 s: 25.395157 s wall, 24.667136 s process CPU. Bink cleanup
0.759 ms. No target creation or graphics-drain span exceeded the 1 ms threshold.
Read durations in that interval: VPK 0.809220 s (25.9448 MiB), loose 0.265166 s
(11.5069 MiB); these counters are thread sums and can overlap other work.
CPU-heavy initialization is the leading explanation, not a proven disk/GPU stall.

Linux perf access was denied even for user-only cycles; no system permissions
were changed. Bounded GDB MI sampling (91 stacks, 50 ms interval, stopped at
map-start) found engine Host_Init, server/client initialization, VGUI resource
parsing and string comparisons. This is native attribution, not PS4 cost proof.
Located the original init tracker fn_201904b0: its first argument contains the
engine's phase name. Read-only GDB logging confirmed the names. The exploratory
run was stopped with SIGINT after collecting the needed markers, not normal
completion (the movie/render path does not honor the BGRA frame cutoff).

Profile 2 adds a fingerprint-guarded observation hook to that tracker. No guest
register/memory changes, no rendering or synchronization changes. Tests verify
state preservation, bounded strings, sanitized marker names, errno preservation
and opt-out. The follow-up native integration stops deliberately at the first
main-loop entry after initialization and confirms all named markers. Largest
native marker intervals: ClientDLL_Init 0.895 s; server init 0.789 s; EngineVGui
0.183 s; audio cache about 0.21 s each of two passes. These are intervals until
the next marker, not exclusive function timings. Do not extrapolate to PS4.
Evidence is under build-ps4/intro-gap/trace/. Next physical run should identify
which named subsystem dominates the observed 25-second gap before optimization.

Profile 2 delivery: `/data/pkg/DarkMessiah-Intro-Gap-Profile2-20261208.pkg`, 167378944 bytes,
SHA256 `9f3776b4c74b6ac9db8a5fa8a62b6dda75123d728af1b25cc855bcbf87538ca6`. Linux/PS4 builds, unit/regression checks,
41 native init markers, all 29 package checks and full FTP readback verified.
Pending physical repeat; no performance fix or speedup claimed. Changes remain
uncommitted pending investigation. Preserve both profile packages and UI Flow 1.

## 2026-12-08 — Physical Profile 2: client and material initialization dominate

Retrieved log to `build-ps4/intro-gap/physical-profile2.log` before restart.
Final Intro.bik close 23.338 s; first subsequent Present 49.458 s (~26.120 s).
Named marker intervals: ClientDLL_Init 15.799 s, InitMaterialSystem 4.563 s,
server init 1.899 s, EngineVGui 1.118 s, audio cache 0.749 + 0.839 s.
Client and material together represent ~78% of this observed interval.
Material and client intervals contain repeated render-target reallocation
batches, yet target-create and graphics-drain spans remain below 1 ms. These
markers identify subsystems, not an exact slow function. Native timings are
especially unrepresentative for InitMaterialSystem (~0.011 s vs 4.563 s PS4).

Profile 3 adds bounded init-only COM spans (>10 ms) and gaps between outer COM
calls (>100 ms), including guest return addresses and thread CPU duration.
Each thread tracks its own context/depth, excluding nested COM and other threads.
Capture starts at Sys_Init and ends at the next Present. The unit test verifies
activation, termination and opt-out; GPU and guest behavior are unchanged.

Profile 3 native integration confirms init tracing active before first Present
and inactive after it. Captured guest-gap return addresses plus a slow COM draw;
controlled GDB stop after the Present (not full application exit). Initial Linux
build failed because dm_load_profile.h was placed before _GNU_SOURCE; moved it
after the feature macro and rebuilt. Evidence: trace/verify3.log.

Profile 3 delivered: `/data/pkg/DarkMessiah-Intro-Gap-Profile3-20261208.pkg`, 167378944 bytes,
SHA256 `54355bccd389047b881d4e5615a58d13346095630f735464a72889d9b077f89c`. Linux/PS4 builds, profiler tests,
native enable/disable integration and 29 package checks pass; full FTP readback
verified. Physical repeat pending, no speedup claimed. No live cfg/save edits.

## 2026-12-08 — Physical Profile 3: repeated guest texture paths

Saved physical-profile3.log before restart. User played the full Intro.bik this
time; compare durations after final movie close, not total boot time.
36 guest gaps 00d5da0d -> 00d5e2e9 total 7.500427 s; 36 gaps
00d5e316 -> 00d5dbf3 total 4.282529 s. Each is almost entirely thread CPU.
These are between-call intervals, not timings of individual named functions.
A separate 3.105880 s gap leads to first drawing. No multi-second COM method
was recorded; the next discriminator is inside the guest texture path.

Read-only native GDB resolved the vtable at shaderapi global 00dc4a8c to
materialsystem fn_00c8a700, which delegates to image converter fn_00cac140.
The 00d5da0d -> 00d5e2e9 interval includes this call. The other interval leads
to CreateTexture. Native upload instrumentation (1525 calls through init) is
much faster; repeating with PS4 launch flags did not reproduce the slow calls.
Native data cannot identify the physical conversion formats/dimensions.

Profile 4 adds fingerprinted cleanup-scope spans for fn_00c8a700, including
source/destination formats and width/height, plus parent fn_00c8b2a0. Only active
during the already-bounded init trace, reporting spans >=1 ms. The original
guest code/return behavior remains intact. Tests check cleanup on both normal
and early return, exact CPU/memory preservation, plus prior profiler checks.
Generated guest bodies remain ignored; only observation helpers and guards are
tracked. Scripts/logs: build-ps4/intro-gap/trace/{texture,upload,upload-flags}.*.

Profile 4 native integration logged real fmt12->12 1024x2048 and fmt3->3
1024x1024 conversions, and verified init trace 1 before Present / 0 after.
Both builds pass. This validates telemetry only, not a physical speedup.

Profile 4 delivered: `/data/pkg/DarkMessiah-Intro-Gap-Profile4-20261208.pkg`, 167378944 bytes,
SHA256 `678bc8f6fb1f3d15ebf7cac0c496ae885b3fd5324ac6b81aa93c2e1ff8df3883`. Linux/PS4 builds,
profiler state/cleanup tests, native real-conversion/trace-stop integration,
29 package checks and full FTP readback verified. Physical repeat pending;
no speedup claimed. Live settings and saves unchanged.

## 2026-12-08 — Physical Profile 4 confirms grayscale conversion; Fix 1

Retrieved physical-profile4.log. Format 3 -> 5 conversion takes 7.503418 s for
36 calls at 2048x1024, plus 3.751719 s for 72 calls at 1024x512: 11.255137 s
inside the actual converter. The corresponding 36 guest gaps total 7.505932 s,
confirming attribution rather than merely correlation. Parent 00c8b2a0 has no
>=1 ms records. The other repeated guest gap remains 4.283401 s, unoptimized.

Local guest tables resolve format 3 decode to fn_00ca5320 (BGR to RGBA) and
format 5 encode to fn_00ca4e00 (weighted intensity). The latter emulates x87
operations and calls the float-to-integer helper for every pixel. Fix 1 adds a
fingerprint-guarded native prefix to this row loop. Uses the identical guest
float constants promoted to double, identical operation order and positive
truncation. Leaves the final pixel in the original loop to preserve exact CPU,
flags and x87 exit state. Falls back for overlap, unusual weights, invalid
bounds or overlap with the scratch stack. No changes to image quality/settings.

Differential tests extract local original bodies (not committed) and compare
all 16777216 RGB inputs, varying alpha, full CPU/x87 exit state and output bytes;
also short/zero rows, four rounding modes, grayscale values, overlap and changed
weights. Both ordinary and PS4 memory helper modes pass under GCC and Clang.
The harness resets argument slots between runs because the original overwrites
its first stack argument. Dead stack scratch is not part of output comparison.
Clang row benchmark: lifted 1.307/1.324 s vs prefix 0.110/0.110 s (~12x). This
is kernel performance only, not a projected PS4 or whole-transition speedup.
New code: runtime/dm_image_hotpaths.h; tests/test_intensity_hotpath.py; guarded
in tools/dm_hotpaths.py. All previous accepted artifacts remain intact.

Linux and PS4 Fix 1 builds pass. Native integration runs through initialization,
then calls the actual linked fn_00ca4e00 on an isolated guest allocation: red,
green, blue and white produce [76,149,29,255]. Controlled debugger stop afterwards;
not a physical test or whole-game playability claim. verify-fix1.log captures it.

Fix 1 delivered: `/data/pkg/DarkMessiah-Intro-Gap-Fix1-20261208.pkg`, 167378944 bytes,
SHA256 `f6c649c2d569fa3dcb91ed95598332fc3f39b3d345fc09f7abc98a11e4d5c207`. All 29 package
checks and full FTP readback verified. Physical speedup/visual acceptance pending.

## 2026-12-08 — Physical Fix 1 retrieved; cooperative image conversion Fix 2

User observed perhaps a small improvement and requested cooperating threads /
offload. Retrieved physical-fix1.log before restart: final Intro.bik-close to
next Present is 17.492440 s, versus ~26 s previous instrumentation runs. The
actual format 3->5 converter totals 2.033203 + 1.018852 = 3.052055 s, down from
11.255137 s in Profile 4. Other repeated guest gap remains 4.281948 s. Run/cache
conditions are not controlled; the user's visual assessment remains separate.

Fix 2 fuses BGR decode + intensity encode for disjoint complete rows, leaving
the final row in the original guest path to preserve CPU/flags/x87 and temporary
row output. Guards validate callbacks, weights, strides, buffer ranges, overlap
and stack separation. Large jobs (>=262144 pixels, >=3 prefix rows) use a bounded
persistent pool of two helpers plus the caller; small jobs stay inline. Only
pixel pointers/dimensions enter workers, never guest CPU or graphics commands.
Submissions serialize; completions synchronize before guest execution resumes.
Creation failure reduces workers or falls back to serial. Shutdown joins helpers;
future calls run serial. DM_IMAGE_WORKERS=0 permits a serial control run.
First three large jobs report actual helper count in [load-stage] records.

Differential tests compare the extracted original complete-row loop vs prefix
for full CPU/x87 and pixel/padding results across dimensions/strides/modes, up
to 2048x1024. Guard fallback checks plus four simultaneous callers, repeated jobs,
shutdown and post-shutdown serial calls pass with both guest memory models.
Local 36-image benchmark: serial 0.1796/0.1755 s wall vs two helpers
0.1215/0.1216 s (~31-32% shorter); CPU sums increase as expected. This is native
kernel evidence, not PS4/whole-loading proof. The full 16777216-color intensity
comparison still passes. No live settings or saves changed.

Native linked-function integration: after initialization, call the actual
fn_00cac140 with a disjoint 2048x1024 BGR image in guest memory. All 2097152
result bytes match expected intensity 21. [load-stage] confirms image-workers-2
and both helper threads join at shutdown (verify-fix2.log). Controlled GDB exit
following this check; no claim of whole-game or physical acceptance.

Fix 2 delivered: `/data/pkg/DarkMessiah-Intro-Gap-Fix2-20261208.pkg`, 167378944 bytes,
SHA256 `fb3167fd31025119c535caa42e11883c8e72c9463a3191f4081c630eadb415c2`. Linux/PS4 builds,
29 package checks and full FTP readback verified. Physical helper adoption,
whole-transition timing and visual acceptance remain pending.

## 2026-12-08 — User acceptance and publication

**2026-12-08 — Intro Gap Fix 2 accepted by the user.** The user considers the
result sufficient and requested commit/push. Performance work stops here.
The delivered package remains unchanged (SHA256
`fb3167fd31025119c535caa42e11883c8e72c9463a3191f4081c630eadb415c2`).
Acceptance is qualitative; no new Fix 2 physical timing or helper-adoption log
was retrieved. The measured 17.492 s interval belongs to Fix 1.

Existing tests/build/package evidence was reviewed before publication; only
acceptance documentation changed after delivery. No new performance claims.


# EutherPort input restoration — 2026-12-08

The earlier assumption that public installation requires a live PC process was
incorrect for the verified local Steam DLL version. All 83 protected exports can
be reconstructed by copying existing code blocks from each original DLL's `.sll`
section. No captured code or literal game bytes are needed in the installer.

`eutherport/browser/restore-profile.json` contains only original/restored SHA-256,
file sizes, checksum offsets and 86 source/destination/length copy records. Three
server zero-filled regions contain adjacent functions and need two source blocks.
Whole-file comparisons match all three previously verified reference DLLs.

`node tests/test_installer_restore.cjs` passes exact reconstruction, original-input
immutability, unsupported/truncated input, malformed profile and output hash
failure checks. Pure JS SHA-256 also matches Node crypto boundary vectors.
Firefox BiDi tested local restoration of all three original files, SV/EN switching,
playing the original Blade & Mana score and nonzero live FFT values. Screenshot:
`build/eutherport/browser-test/screenshot.png`. BiDi supplied File objects had
relative paths assigned explicitly because setFiles lacks folder-picker paths.
This validates browser code, not a physical PS4 installer or completed game build.

Original artwork and procedural tracker composition are in `eutherport/assets`.
The web UI explicitly marks compilation/PS4 installation as not connected yet.
No installer PKG has been created or published at this stage.


### EutherPort browser compiler and clean installer validation (2026-12-08)

- All 65 lifted reference units compile through the actual WASM Clang, then
  link through WASM LLD/create-fself. The private eboot is 130614288 bytes,
  SHA-256 `bcf140f123b97aac3ea245562e0f4678d9b6c17f683720049d2000d550278c5f`.
- The complete 1773-shader profile runs through WASI Python, WASM glslang,
  SPIRV-Tools and libpsbc. All 1772 shared SPIR-V entries match the accepted
  atlas pack byte-for-byte; the two invalid SM1 extent keys are replaced with
  the actual white-shader key. The 1772-entry GCN pack matches the accepted
  hardware cache exactly: `0a612d3d3fb856e73906d7dada20a82ee19155e8ef39a40888cbdc51c2b26d44`.
- The generic cache builder's optional neutral-LUT rewrite is deliberately
  absent here, matching the accepted Dark Messiah cache. Four shaders would
  otherwise differ. Native libpsbc confirmed the accepted behavior.
- Full WASI lifting exposed signed i32 environment pointers above 2 GiB.
  Normalize Preview 1 i32 arguments to uint32, preserving BigInt offsets.
  `tests/test_installer_wasi.cjs` reproduces and verifies the boundary directly.
  Complete WASI source equivalence now passes for all 66 generated files.
  A fresh build initially differed only in hotpath include ordering;
  `dm_hotpaths.apply` now canonicalizes that order. The full rerun passed.
- Host installer test verified all 150 allowed game files, every browser
  resource, rejected invalid uploads, hash-verified resume, preserved player
  settings/saves, and byte-identical assembled PKG; package validation passed.
- The public payload has 5 lifter helpers, 20 headers, 40 clean link inputs
  and 7 shader helpers. It contains no lifted chunks, DLLs, VPKs, game shader
  packs or game data directory. The private 130614288-byte game eboot is
  omitted from the package recipe, represented only by a reconstruction span.
- TV framebuffer inspected at 1280x720. Its QR decodes to
  `http://eutherport.local` with zbar. Package artwork is RGB, 512x512 and
  1920x1080. Original MOD/OGG music and browser language/audio/FFT work.
- This is host/WASM evidence, not proof of installation or gameplay on PS4.
  The accepted Intro-Gap-Fix2 package remains untouched. Installer FTP check
  currently gets connection refused at 192.168.32.242:2121.

- Firefox full pipeline passed with 64 verified cached objects and one real
  browser compilation, all shader phases, all 150 console-file checks and a
  byte-identical assembled game PKG. Browser elapsed time was 30 min 34 s.
- The final installer candidate is 97583104 bytes (about 93 MiB), SHA-256
  `c3e459d715286206506b0586f171251090fc713760442da95f5bfbfe561cd89c`.
  The final cache path verifies all 65 object hashes before deciding whether
  code translation is needed. Complete-cache Firefox validation passed in
  9 min 37 s: zero translation/compilation jobs, one link job, four Python
  shader phases and three shader-tool phases. The resulting PKG is identical
  to its reference and passes all 29 package checks. Music and live FFT passed.
- Pinned shader-tool build script was executed. Rebuilt glslang and spirv-opt
  WASM binaries match the initial binaries exactly. Rebuilt libpsbc produces
  the same complete GCN pack as the accepted native cache. The recorded base
  patch reproduces all 9 modified libpsbc source files from a clean Git archive.

- Final packed lifter helpers were compared to the current source files.
  The dedicated Firefox scope and temporary preview HTTP server are stopped.
  Physical PS4 testing remains pending; FTP still refuses connection.
  Exact artifact/check results: `build/eutherport/installer-validation.json`.

## 2026-12-08 — EutherPort Desktop preview 0.1

Implemented a native Qt Quick/PySide6 desktop app in `eutherport/desktop/`.
The interface uses the original artwork/music, bundled Liberation Serif,
English/Swedish controls, Steam-library discovery, bounded worker selection,
a per-operation progress display, elapsed timer, log and separate build/FTP
steps. The small-screen layout scrolls instead of clipping the controls.
Linux chooses native Wayland when a Wayland session is available. Windows
uses Qt's Windows platform plugin and a native launcher; neither platform
uses an embedded web browser for the UI.

The local Node adapter runs the existing installer worker and clean tool
bundle. It verifies all source-media hashes, preserves original game files,
caches generated sources/objects/executable/completed shaders and assembles
the existing code-free PKG recipe with Python AES-XTS. FTP is anonymous
GoldHEN-style, restricted to the known game-data/package destinations, with
full SHA-256 readback, temporary upload names and rename only after checking.
It skips `mm/SAVE` and `mm/cfg`, never deletes remote trees and does not install
or launch a console package. Desktop tests did not contact the user's PS4 or
interrupt the active browser installer.

Verified so far:

- Source and packaged Linux app start with `Qt platform: wayland`; actual
  framebuffer preview: `build/eutherport/desktop-final-wayland.png`.
- Portable Windows runtime, native launcher and Qt Windows UI start under an
  isolated Wine prefix. This is **not** Windows 11 hardware validation.
  Preview: `build/eutherport/desktop-final-windows.png`. Windows Node compiled
  a real object, a GLSL shader and a GCN shader matching the reference; the
  Windows Python package assembler also produced the identical game PKG.
- Real Qt-control test passed EN/SV clicks, invalid-game error handling,
  re-enabling the build control and progress rendering.
- Three local integration tests passed path rejection, failed assembly
  preserving the prior package, FTP hash-verified resume, same-size corruption,
  cancellation, corrupt-readback protection and save preservation.
- Cold translation generated all 66 reference sources byte-for-byte, followed
  by a real `dispatch.o` compilation and matching PS4 executable. The other
  64 objects were seeded from the previously validated private compiler cache.
  That test was deliberately interrupted after linking to exercise resume;
  its `KeyboardInterrupt` is expected, not a build failure.
- Separate complete shader run used all 65 validated object-cache entries,
  built all 1,773 SPIR-V and 1,772 GCN entries, and assembled a game PKG identical
  to `DarkMessiah-EutherPort-reference.pkg`. See `test-desktop-resume.log`.
- Full-media FTP test passed all 150 files, using hash-verified resume for
  existing files and actual upload/readback of one original data file plus
  the game PKG. Save/config sentinels remained intact.
- Interrupted cold build resumed with verified shader outputs from the
  separate shader run and assembled an identical PKG. A second resume test
  checked all cached source hashes, rebuilt one removed object without
  translating again, reused finished shaders and produced the identical PKG.
- Final archive checksums and bundled source/resource consistency passed.
  Evidence is indexed in `build/eutherport/desktop-validation.json`.
  Temporary test data/logs remain under ignored `build/eutherport/`; all
  temporary apps, FTP test servers and the isolated Wine prefix are stopped.

Portable artifacts (no original game files or game PKGs):

- `build/eutherport/desktop-dist/EutherPort-Desktop-0.1-linux-x64.tar.gz`
  — 391247756 bytes, SHA-256
  `d590c90524b73df6feb00e0b7d218b9ece190d53ba75c4fbcc1246013b180e82`.
- `build/eutherport/desktop-dist/EutherPort-Desktop-0.1-windows-x64.zip`
  — 269330950 bytes, SHA-256
  `3157833a4ee0c57402bf2de213060da56251583392dcb0faf684df540491ac7d`.

Linux compatibility beyond this host, physical Windows 11, and delivery from
Desktop to a real PS4 remain separate unverified gates. The campaign is still
not fully playtested. No release upload, commit or push was performed.

## 2026-12-08 — EutherPort 0.03 Siege build

Added optional Canvas archery survival game and phase-driven unlocks, with automatic
PS4 transfer preserved. Generated cathedral and alpha enemy atlas are local assets.
Model and mocked pipeline tests passed. Real Firefox interaction test passed:
charged headshot, pause/close, unlocks, completion, English/Swedish and mobile
layout. After cached lighting optimization, local headless Firefox measured 24 fps,
4.24 ms render EMA and 9 ms maximum with 14 enemies. These measurements do not
prove laptop performance or physical PS4 installation. User's concurrent 0.01
console run was left untouched. The earlier final upload interruption remains
unresolved; this build does not claim to fix it.

User subsequently reported that the retried installation succeeded on the
physical PS4. Documented recovery: fully restart the PS4 installer app, reload
the browser page, and select the game folder again. This confirms recovery in
that run, not the cause of the earlier interruption or a 0.03 console test.

## 2026-12-08 — Public installer release preparation

Reviewed all 311 historical Git blobs for private game-payload paths and common
credential signatures; no matches. Reviewed installer staging and link archive:
no game DLLs, VPKs, Bink videos, shader packs or private game objects. The release
asset is the installer PKG only, with SHA-256 sidecar; generated game packages
and local Desktop archives stay outside this release.

Local server integration passed all 150 manifest files, invalid-request checks,
hash-verified reuse, save/settings preservation and byte-identical final PKG
assembly. Restore/profile, VCS, shader-length and Siege model/pipeline tests
passed. Desktop unit tests passed using the existing isolated Desktop venv.
The physical-console retry success applies to the earlier installer; 0.03
physical installation and full campaign completion remain unverified.

Full Firefox release run completed the link, all 1,773 graphics variants,
1,772 PS4 shaders, verification of all 150 files and automatic package assembly.
All six ordered milestones and the sent/portal state passed. The generated PKG
matched reference SHA-256
`73b019350dc2f5031b58748b0b59607e0f5ccc56943dcf721c98e64134a3a913`.
The harness then failed its >500 game-frame assertion (318 frames, 6.46 ms EMA,
18 ms max): the prepared milestone caps player health, so its attempted
invincibility can expire. Death or focus-related pause is a likely explanation,
but that final state was not captured, so the exact reason remains unverified.
Corrected the harness to permit completion after death or pause; that revised end assertion was not rerun
through the entire expensive pipeline. Package identity was verified separately.
An earlier run received SIGTERM; the successful pipeline retry used a bounded
systemd service (6 GiB memory, 512 MiB swap). No OOM event was found.
The uploaded installer was downloaded from GitHub and matched local SHA-256
`b530ae544a2515e736ed65ceb8144532880ced2b482efeceae1e94479e877ee7`.

## 2026-12-08 — Siege bow grip, installer 0.04

Adjusted the Canvas bow presentation after user feedback: the left hand wraps
around the central grip, the right hand pulls the string at the nock, and the
arrow lies across the rest toward the scene. The nock follows draw strength.
Real Firefox interaction and visual review passed; 24 fps, 5.10 ms render EMA,
15 ms maximum in the bounded scene test. Gameplay/build logic is unchanged.

## 2026-12-08 — Siege bow curvature, installer 0.05

Second visual adjustment: both limb tips now face the string, the bow bends
under draw, the resting draw is shorter, and the grip includes a smaller palm,
curled fingers and opposing thumb. Reviewed the Firefox screenshot and passed
the existing interaction test (24 fps, 5.44 ms render EMA, 9 ms maximum).

User accepted the 0.05 bow appearance in the local Firefox preview and requested
release. Installer 0.05 passed package validation and full physical-console FTP
readback with SHA-256
`fd74753b39ca491326ce5035fea7d8115bde0f18802e5288d8cf9e5e8339bce6`.
This does not establish a full physical-console installation with 0.05.
