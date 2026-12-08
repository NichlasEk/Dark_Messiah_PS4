# Dark Messiah of Might and Magic (Static Recompilation) — Status

**2026-12-08 — Intro Gap Fix 2 accepted by the user.** The user considers the
result sufficient and requested commit/push. Performance work stops here.
The delivered package remains unchanged (SHA256
`fb3167fd31025119c535caa42e11883c8e72c9463a3191f4081c630eadb415c2`).
Acceptance is qualitative; no new Fix 2 physical timing or helper-adoption log
was retrieved. The measured 17.492 s interval belongs to Fix 1.

**2026-12-08 — Intro Gap Fix 2 delivered:** physical Fix 1 log shows gap
17.492 s and converter 3.052 s (previously ~26 s / 11.255 s). Fix 2 fuses large
BGR/intensity row work and shares it between the caller and two persistent
helpers. Exact-state/output, stride/fallback and concurrent-caller tests pass;
native linked-function check confirms two helpers. Linux/PS4 builds, 29 package
checks and FTP readback pass. `/data/pkg/DarkMessiah-Intro-Gap-Fix2-20261208.pkg`
awaits physical adoption/timing/visual acceptance; work remains uncommitted.

**2026-12-08 — Intro Gap Fix 1 delivered:** Profile 4 confirms 11.255 s in
large format 3->5 conversions. A fingerprinted native grayscale-row prefix
preserves exact byte output and CPU/x87 exit state; all 16777216 RGB values and
edge cases pass differential tests. Local kernel benchmark ~12x, not a PS4
speedup claim. Linux/PS4 builds, native linked-function check, 29 package checks
and FTP readback pass. `/data/pkg/DarkMessiah-Intro-Gap-Fix1-20261208.pkg` awaits
physical timing and visual acceptance. Work remains uncommitted.

**2026-12-08 — Intro Gap Profile 4 delivered:** Profile 3 isolates two guest
texture-path intervals repeated 36 times each (11.783 s total). One includes
the material image converter. Profile 4 records actual conversion formats,
dimensions and parent duration; native checks and both builds pass, 29 package
checks and FTP readback verified. `/data/pkg/DarkMessiah-Intro-Gap-Profile4-20261208.pkg`
awaits physical repeat. No performance fix yet; changes remain uncommitted.

**2026-12-08 — Intro Gap Profile 3 delivered:** init-only COM durations and
between-call gaps now include guest code addresses. Linux/PS4 builds, native
activation/termination check, profiler tests, 29 package checks and full FTP
readback pass. `/data/pkg/DarkMessiah-Intro-Gap-Profile3-20261208.pkg` awaits a
physical repeat; no performance fix yet. See HANDOFF.md for next analysis step.

**2026-12-08 — Physical Profile 2 analyzed:** post-Intro gap ~26.12 s.
Client initialization accounts for a 15.799 s marker interval and material
initialization 4.563 s (~78% combined). Target creation/drain spans are <1 ms.
Preparing init-only COM/gap tracing to distinguish slow port calls from guest
work; exact culprit and a speedup remain unproven.

**2026-12-08 — Intro Gap Profile 2 delivered:** physical Profile 1 confirms
25.395 s from Intro.bik close to next Present, with 24.667 s process CPU.
Named engine initialization tracking now distinguishes server/client/VGUI/audio
steps; 41 native markers verified. Linux/PS4 builds, regression tests, package
checks and FTP readback pass. `/data/pkg/DarkMessiah-Intro-Gap-Profile2-20261208.pkg`
is awaiting a physical repeat. No speedup claimed; investigation is uncommitted.

**2026-12-08 — New Game black interval: diagnostic package delivered.**
User means the transition after the story movie. Existing log cannot identify
its boundaries; do not attribute the observed startup frame gap to this yet.
`/data/pkg/DarkMessiah-Intro-Gap-Profile1-20261208.pkg` adds movie, target creation
and graphics wait timing. Builds/tests/package checks and FTP readback pass.
Physical repeat pending; this is instrumentation, no measured speedup yet.

**2026-12-08 — UI Flow 1 delivered for physical testing:** cursor visibility now
honors ShowCursor/SetCursor and Bink playback in PS4 scanout and Wayland.
Gamma first-run state is preserved: the flat registry store no longer falsely
reports NEW_KEY and causes the engine to overwrite saved values with defaults.
The Options gamma path remains intact. Native checks confirm fresh gamma panel
present / saved panel absent, pointer hidden during video and l00 scene, pointer
visible in the main menu, and video suppression released on close. Registry
restart and cursor-state tests, Linux/PS4 builds and 29 package checks pass.
FTP upload and full readback verified:
`/data/pkg/DarkMessiah-UI-Flow1-20261208.pkg` on `.242` (167378944 bytes).
SHA-256: `23912f31b65426a668c83b92a3610594d9305532fae1aa37ddbcb7b18aa3044e`.
Physical UI acceptance is pending. The console's existing gamma flag is already
saved, so the first launch of this update should skip calibration. No live
configuration or saves were changed. Keep the accepted Load Fast 2 as rollback.

**2026-12-08 — Load Fast 2 accepted on physical PS4:** the material CRT
getter now accepts the game's actual FLS path, with current IAT validation and
fallback to original initialization. TLS/FLS/error imports have direct handlers.
Native ABBA mean map-start -> lightmaps is 9.355 -> 8.703 s (7.0% shorter than
Load Fast 1); process CPU is 9.302 -> 8.667 s (6.8%). Read work matches in all
four runs. Actual FLS fast return was verified separately with a debugger.
98304 exact CRT CPU comparisons across two host memory configurations, thread
isolation tests, Linux/PS4 builds and all 29 package checks pass. PS4 speedup
remains unmeasured; working load diagnostics remain enabled.
FTP upload and full readback verified 167378944 bytes at
`/data/pkg/DarkMessiah-Load-Fast2-20261208.pkg` on `.242`.
SHA-256: `e059574b7a9f0b8f8a9961e20ba2d9bcafe7dd6aca60d71fb21451a79f42ad6a`.
The superseded TLS-only candidate from December 7 was never uploaded.
User confirms loading is now fast enough. Loading optimization is complete for
the requested scope; preserve the exact tested package above. This is qualitative
hardware acceptance, not a measured PS4 speedup percentage.
See [HANDOFF.md](HANDOFF.md) and [docs/LOAD_PROFILING.md](docs/LOAD_PROFILING.md).

**2026-12-07 — Load Fast 1 feels faster on physical PS4:** user confirms a
clearly faster load. The first map-start -> lightmaps interval changed from
32.627 to 27.079 s (17.0%) with identical read bytes/calls; CPU fell from 25.008
to 20.471 s. This single pair does not control disk caches or time final scene
visibility. Keep the exact Load Fast 1 package as rollback.

**2026-12-07 — Load Fast 1 CPU candidate:** native ABBA testing reduced the
map-start to lightmaps interval from 11.972 s to 9.652 s on average (19.4%).
All four runs read identical byte counts and completed successfully. Guarded
ASCII string comparisons and material lowercase now avoid repeated lifted work;
540648 differential cases pass across two host memory configurations. Linux and
PS4 builds and all 29 package checks pass; the physical follow-up is above.
Package: `/data/pkg/DarkMessiah-Load-Fast1-20261207.pkg` on `.242`.
SHA-256: `6f041ad147cd0f3142c4c44669b4dcda6c441012de700318478db3b7323009f3`.
Diagnostics remain enabled for comparison with the preserved Profile 2 package.

**2026-12-07 — Load Profile 2 measured on physical PS4:** the first map-start
to lightmaps interval was 32.627 s elapsed / 25.008 process CPU seconds, with
8.205 s summed read wall time and 0.128 s Steam-lock wait. These clocks overlap.
The direct log writer and CPU clocks work; this marker is not final scene visibility.
Instructions and counter limits: [docs/LOAD_PROFILING.md](docs/LOAD_PROFILING.md).

**2026-12-07 — Render Test 2 starts on physical PS4:** user reports that it
starts and looks fairly good; detailed visual and performance checks remain.
Previous delivery evidence: all four
follow-ups have host-tested candidates: missing ps_1_x shaders, measured
occlusion queries, six-face environment reflections, and a profiled ASCII
lowercase fast path. Linux A/B (600 presents each) used about 9.1% less CPU time;
this is not a measured PS4 FPS gain. Shader coverage is 1774 entries / 1772
unique GCN shaders, with zero compile failures. The 160 MiB test package passed
29 checks and full FTP readback at
`/data/pkg/DarkMessiah-Render-Test2-20261207.pkg` on `.242`.
SHA-256: `2adf73323416ad6114c161caf254bcebc8f063ca11f3a65b1dde2fc2e3dd410f`.
Its matched `*-atlas1.pak` shaders are bundled in `/app0/data`; only the PKG
needs installing. The older external packs and exact Eyes-Fix1 rollback are
preserved. Detailed exposure/eyes, reflections, particles and frame-time checks
on PS4 remain pending.
See [EXPERIMENT.md](EXPERIMENT.md) for measurements and limitations.

**2026-12-07 — Phenrig eyes verified on physical PS4:** Eyes-Fix1 restores
visible eyes by substituting neutral exposure only for Eyes draws whose c30.x
has collapsed to zero. Guest constants and other shaders remain unchanged.
User visual confirmation and the physical activation log agree. Exact tested
package: `DarkMessiah-Eyes-Fix1-20261207.pkg`, SHA-256
`112eadeadb461f20520461f11f6322edb78a9d9c360583b44a67b36937aacf6d`.
See [EXPERIMENT.md](EXPERIMENT.md) for evidence, remaining limits and candidates.
The older status snapshot below predates this investigation.

**Senast uppdaterad:** 2026-12-06 (`HEAD` @ `ffb60a2` + denna statusfil)  
**Repo:** `https://github.com/NichlasEk/Dark_Messiah_PS4.git` (`main`)

---

## 1. Vad som fungerar just nu

### Native Linux (Wayland + Vulkan — `build-wayland/dark_messiah_recomp`)
- 100 % spelbart med full 3D-belysning, `D3DRS_SRGBWRITEENABLE` (`VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT` + `vue_srgb`), TrueType-typsnitt, ljud, WASD + mouselook, Save/Load och realtids-Bink-filmer via FFmpeg.

### Native PlayStation 4 (`build-ps4/pkg/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg`, `DMMM00001`)
- **FPKG:** 127 MB (`eboot.bin` 121 MB, 28/28 `[OK]`), FTP-uppladdad till `192.168.32.242:2121/data/pkg/`.
- **Intro- och mellansekvenser (Bink `.bik`):**
  - Den långsamma lyfta x86-32 `binkw32.dll` (~50–70 ms/frame) har ersatts med vår native x86-64 `-O3 -march=btver2` FFmpeg-dekoder i [runtime/recomp_bink.c](runtime/recomp_bink.c) (`binkvideo` + `binkaudio_dct`/`rdft`).
  - Ljud mixas via PS4:ans 48 kHz-ringbuffert (65 536 frames ≈ 1,36 s) med stöd för `BinkSetSoundTrack`.
  - 97× snabbare texturuppladdning via `vk_ps4_sc2_upload_tiles` + cachad 4-slot tile-LUT (`952 ms → 9,8 ms/frame`).
  - Borttagen gammal 200 ms (5 FPS) flip-spärr när `npipe < 10` i [runtime/d3d9/sc2_d3d9v.c](runtime/d3d9/sc2_d3d9v.c).
  - **Resultat:** Silkeslena filmer i exakt **25.00 FPS** (`Logo_ubi.bik`, `Intro.bik`) och **30.00 FPS** (`LogoArkane.bik`).
- **TrueType-typsnitt & UI:**
  - `stb_truetype` laddar `mm/resource/*.ttf` (`DM.ttf`, `DMb.ttf`, `DMi.ttf`, `DMz.ttf`, `arial.ttf` m.fl.) + Marlett-symboler för radioknappar/kryssrutor.
  - Fixad `OPAQUE` DIB-rensning i `dm_gdi_ext_text_out` ([runtime/recomp_dm_shims.c](runtime/recomp_dm_shims.c)) så New Game-dialogen (`Normal`, `Hard`, `Hardcore`, `OK`, `Cancel`) inte längre ritar bokstäver ovanpå varandra.
  - Borttagen `-console`-flagga så utvecklarkonsolen inte poppar upp automatiskt på startskärmen.
- **CPU-optimering för PS4 Jaguar:**
  - Alla 64 lyfta spel-chunks (`dm_lifted`) kompileras nu med `-O2 -fno-strict-aliasing -march=btver2 -DSC2_PS4_NONVOLATILE_MEM` (krympte `eboot.bin` från 142 MB → 121 MB!).
  - Runtime + D3D9 + `vulkan-ps4` kompileras med `-O3 -march=btver2`.
  - `+mat_disable_bloom 1` + `+mat_colorcorrection 0` på PS4.
  - **Huvudmenyn:** Låsta **60.00 FPS** (`avg_ms = 16.7 ms`, `com = 1.1 ms`).
- **3D-belysning & skuggor på PS4:**
  - Alla 640 normaliserings-cubemap-samples i 384 pixelshaders (`s5` / `binding = 7`, `VertexLitGeneric_ps20` m.fl.) skrivs nu om av [tools/patch-spirv-ps4.py](tools/patch-spirv-ps4.py) till exakt SPIR-V-matte `vec4(normalize(dir), 1.0)` (signed `[-1, +1]`), vilket ger 100 % korrekta 3D-skuggor på karaktärer och miljöer utan rutmönster ("skuggnät").
  - `dm-spirv.pak` (1 584/1 584) och `dm-gcn.pak` (1 583/1 583, 0 failed) uppladdade till `/data/darkmessiah/`.

---

## 2. Kvar att fixa / nästa steg

### Prio 1 — Mät & optimera in-game FPS på PS4
- Hoppa in i templet (`Prologue`) och läs av nya `[real-fps]` och `[frame-cost]` i `/data/darkmessiah/dm_ps4.log` efter `-O2 -march=btver2` + non-volatile guest memory (tidigare låg templet på 7–9 FPS i tunga rum, 11–15 FPS i medelrum, 18–25 FPS i små rum).
- Profilera kvarvarande CPU-flaskhalsar (`outside` vs `com` / `DrawIndexedPrimitive` / dynamiska vertexbuffertar / `msvcrt` `memcpy`/`memset`/math-shims).

### Prio 3 — Fas 4: EutherPort PS4-installer (`EPRT00005`)
- Bygga zero-copyright PS4-installationspaket (`EPRT00005`) när in-game grafik och FPS sitter.

---

## 3. Senaste commits på `origin/main`
- `ffb60a2` — `PS4: restore original passthrough ps4_blit_spv.h`
- `436abf5` — `PS4: add +mat_colorcorrection 0`
- `991f27f` — `PS4: pass +mat_disable_bloom 1`
- `c7c7497` — `Fix garbled/overlapping VGUI2 dialog text: clear shared glyph DIB in OPAQUE ExtTextOut`
- `1896755` — `PS4: fix double-gamma overexposure in hal_sc2_set_gamma_ramp`
- `58c92c7` — `PS4: enable -O2 -march=btver2 + non-volatile guest mem for in-game FPS; remove -console auto-popup`
- `96f802b` — `PS4: remove 200ms (5 FPS) flip throttle when npipe<10 so Bink videos flip at full 25/30 FPS`
- `40736ce` — `Replace lifted binkw32.dll with native FFmpeg binkvideo/binkaudio shim (25 FPS locked on PS4)`
- `f57d6ad` — `ps4+linux: add TrueType fonts (stb_truetype + GGO_BITMAP), sRGB lighting, live PS4 gamma UBO, L2 dispatch cache & 97x faster TileDMA uploads`
