# Dark Messiah of Might and Magic (Static Recompilation) — Status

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
- **Shader-paket på PS4 (`/data/darkmessiah/`):**
  - `dm-spirv.pak` (1 584/1 584), `dm-gcn.pak` (1 583/1 583, inkl. `hud/bink` `ps_0bdd9e8fbb8686fb.bin`).

---

## 2. Kvar att fixa / nästa steg

### Prio 1 — Överexponerad/blåvit gubbe & runor i huvudmenyn på PS4 (efter ~0,5 s)
- **Symptom:** De första ~0,5 sekunderna (statisk 2D-bakgrund) ser huvudmenyn perfekt ut. Så fort 3D-scenen (`background01.bsp`) laddar blir gubbens hud/axel och de röda runorna märkligt ljusa/blåvita.
- **Redan uteslutet:**
  - `+mat_disable_bloom 1` tog bort de ljusa rutorna runt `NEW GAME / LOAD GAME / CREDITS / OPTIONS / QUIT`, men inte ljuset på gubben/runorna.
  - `+mat_colorcorrection 0` påverkade det inte.
  - Återställning av `runtime/d3d9/ps4_blit_spv.h` till original passthrough (`0191ea5`) gjorde det tydligt bättre, men en del ljusstyrka/överexponering på 3D-gubben/runorna kvarstår.
- **Nästa felsökningssteg:**
  1. Gör snabb A/B-koll mellan `0191ea5` (där menyn såg normal ut) och `HEAD` på de enda 3 kvarvarande PS4-ändringarna sedan `0191ea5`:
     - `pixels_rgba` fast-path (`f == 21u || f == 22u`) / `vk_ps4_sc2_upload_tiles` för `niveaux == 1` i [runtime/d3d9/sc2_d3d9v.c](runtime/d3d9/sc2_d3d9v.c) & [tools/ps4-command.patch](tools/ps4-command.patch)
     - `-O2 -march=btver2 -DSC2_PS4_NONVOLATILE_MEM` i [CMakeLists.txt](CMakeLists.txt) (kolla om t.ex. `c31.x` eller `SetPixelShaderConstantF` / belysningsberäkning i `dm_lifted` beter sig annorlunda utan `volatile` eller med `-O3` på `sc2_d3d9.c`)
     - Nya `dm-gcn.pak` på PS4 (kolla om någon befintlig shader fick annan kompilering)

### Prio 2 — Mät & optimera in-game FPS på PS4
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
