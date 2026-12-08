# Dark Messiah of Might and Magic → Linux Wayland & PS4 (EutherPort)

Initial teknisk analys, arkitekturplan och milstolpar för statisk x86-32-rekompilering av **Dark Messiah of Might and Magic (Single Player)** (Arkane Studios / Ubisoft, Source Engine 2006) — först till **Linux native Wayland + Vulkan**, därefter **PlayStation 4 (OpenOrbis / GoldHEN)**, levererat som en 100 % ren **EutherPort zero-copyright installer**.

---

## 1. Binär- och filsystemsanalyser (Veriferat mot lokal utgåva)

Spelinstallationen i `data/Dark Messiah Might and Magic Single Player/` består av:

- **Total storlek:** ~6,5 GB (`vpks/` 5,5 GB i 9 VPK v2-depåer `depot_2101..2109`, `mm/` 929 MB inkl. 13 Bink `.bik`-filmer på ~900 MB, `bin/` 25 MB, `mm/bin/` 13 MB).
- **Arkitektur:** Samtliga 51 PE-filer är **x86-32 (PE32)**.
- **Viktig upptäckt — `mm.exe` kan hoppas över helt:**
  - `mm.exe` (3,6 MB) är SecuROM-packad (`nunc`, `bibendum`, `est`, `.securom`), men i Source Engine är `.exe`-filen enbart en tunn startstubbe som anropar `LauncherMain()` i `bin/launcher.dll`.
  - **Samtliga riktiga motor- och spel-DLL:er är helt opackade, rena MSVC x86-32-binärer med kompletta relokeringstabeller (`Base Relocation Table`)!**
  - Vår nativa `main()` kan därför anropa `bin/launcher.dll!LauncherMain` direkt — **0 byte SecuROM** behöver lyftas eller emuleras.

### Kärnmoduler att statiskt lyfta (~17,4 MB x86-32 `.text`)

| Modul | `.text` (KB) | Relocs | Roll |
|---|---:|---:|---|
| `mm/bin/server.dll` | 5 661 | 994 KB | Arkane spel- och AI-logik (`CNPC_BaseArx`, magi, fällor) |
| `mm/bin/client.dll` | 3 103 | 432 KB | Klientlogik, HUD, förstapersonskamera, närstrid |
| `bin/engine.dll` | 3 093 | 253 KB | Source-kärnmotor, BSP, entitetssystem, ljud/nät |
| `bin/gameui.dll` | 1 258 | — | Huvudmeny, inställningar, spara/ladda |
| `bin/vphysics.dll` | 976 | 45 KB | Havok-fysikmotor (sparkar, rep, spikfällor!) |
| `bin/vguimatsurface.dll` | 603 | 49 KB | VGUI2-renderingsyta |
| `bin/shaderapidx9.dll` | 481 | 22 KB | Direct3D 9-backend (importerar endast `d3d9.dll` + Win32) |
| `bin/materialsystem.dll` | 477 | 28 KB | Material- och texturhantering (VMT/VTF) |
| `bin/studiorender.dll` | 382 | — | Skelett- och modellrendering (MDL) |
| `bin/vgui2.dll` | 302 | — | UI-ramverk |
| `bin/filesystem_steam.dll` | 245 | 14 KB | Filsystem / VPK-montering |
| `bin/soundemittersystem.dll` | 161 | — | Ljudskript och kanaler |
| `bin/stdshader_dx9.dll` + `stdshader_hdr_dx9.dll` | 229 | — | Source DX9/HDR-shaders (`.rdata` innehåller förkompilerad DX9-shaderbytekod) |
| `bin/launcher.dll` | 140 | 8 KB | Startpunkt (`LauncherMain`) |
| `bin/tier0.dll` + `bin/vstdlib.dll` + `bin/datacache.dll` + `bin/unicode.dll` | 335 | — | Source-basbibliotek & resurscache |

*(Onödiga moduler för enspelarläget som hoppas över: `mm.exe`, `steamclient.dll`, `friendsui.dll`, `serverbrowser.dll`, `stdshader_dx6/7/8.dll`, `bsppack.dll`, `vtex.dll`, `serverplugin_empty.dll`, `voice_miles.dll`.)*

### Moduler som shimas nativt (C/C++)
- **Win32 + COM + Direct3D 9 (`d3d9.dll`)**: Återanvänder och bygger vidare på D3D9-över-Vulkan-lagret och DXBC→SPIR-V-shaderöversättaren från `SC2_2_PS4` (med stöd för både Linux Wayland/Vulkan och PS4 OpenOrbis Vulkan/GCN).
- **Steam (`steam.dll` / `steam_api.dll`)**: Tunn offline-shim + direkt VPK v2-montering (`0x55aa1234`, ver 2) mot `vpks/depot_2101..2109_dir.vpk` och lösa filer i `mm/`.
- **Ljud (`mss32.dll` / `vaudio_miles.dll`)**: Antingen direkt lyftning av `mss32.dll` (241 KB) + `vaudio_miles.dll` (30 KB) ovanpå ett rent PCM-utgångsshim, eller ren nativ Miles-shim mot PipeWire/SDL3 (Linux) och 48 kHz `SceAudioOut` (PS4).
- **Video (`binkw32.dll`)**: Antingen lyft `binkw32.dll` (124 KB) eller nativ FFmpeg/libavcodec Bink-avkodare direkt till textur/framebuffer.

---

## 2. EutherPort-krav & Identitet (Zero-Copyright Policy)

Hela projektet följer `EUTHERPORT_GUIDE.md` strikt:

1. **0 byte upphovsrättsskyddad spelkod eller speldata i Git och i installer-PKG:n.**
   - All x86→C99-lyftning sker med ren Python (`--pure` / `python.wasm`-kompatibel avkodare utan C-bindningar).
   - Spelarens webbläsare lyfter DLL:erna, kompilerar C99-enheterna i `wasm-clang`, länkar `eboot.bin` i `wasm-ld` + `create-fself.wasm` och skickar `eboot.bin` + speldata över LAN till PS4:an, som monterar slutpaketet via `game.recipe` (AES-NI XTS).
2. **Unika PS4 Title IDs (inga krockar med övriga EutherPort-portar):**
   - **Installer:** `TITLE_ID = EPRT00005` (`IV0000-EPRT00005_00-DMMMINSTALLER001`)
   - **Spel:** `TITLE_ID = DMMM00001` (`IV0000-DMMM00001_00-DARKMESSIAHRECOM`)
3. **Musik, grafik och animationer i installern (lika prioriterat som motorn!):**
   - **Tema:** Dark Fantasy / Ashan — djup obsidian, glödande run-guld, fackeleld och magisk smaragd/blå mana-aura.
   - **Originalmusik ("Ashes of Ashan" / "Blade & Mana"):**
     - **PS4 (TV):** Nykomponerad 4-kanals PAL ProTracker `.mod` (komponerad i Python, uppspelad via `TrackerAudio`, `Triangel` = mute/unmute).
     - **PC-webbläsare:** Samma låt renderad via `openmpt123` + `ffmpeg -c:a libvorbis` till `music.ogg`, med **autoplay + engångs-fallback på första gest**, Play/Pause-knapp och **live Web Audio API FFT-equalizer** med glödande frekvensstaplar.
   - **Originalgrafik & animationer:**
     - `icon0.png` (512×512 RGB) & `pic1.png` (1920×1080 RGB med tydlig DualShock 4-kontrollguide för närstrid, spark, magi, båge och fackla).
     - **PS4 60 FPS Cracktro-UI:** Animerad demoscene-bakgrund (eld-/run-plasma, glödpartiklar, kopparbars, sinus-scroller), 192×192 BGRA-emblem, `http://eutherport.local` + genererad QR-kod + live-progress.
     - **Webbläsar-UI (`site.html`):** Tvåspråkig **SV / EN**-växlare (`localStorage`), fullskärms-`bg.jpg`, omslagsbild `art.png`, animerade glödpartiklar/run-rutnät i Canvas, smidiga stegövergångar, IndexedDB `.o`-cache och smart `/has`-hoppa-över för de 5,5 GB VPK-filerna!

---

## 3. Etappmål & Arbetsordning

### Fas 1 — Multi-DLL Static Lifter & Linux Native Wayland Boot
1. Sätt upp projektstruktur (`tools/`, `runtime/`, `hal/`, `assets/`, `eutherport/`, `CMakeLists.txt`).
2. Anpassa den rena Python-lyftaren (`tools/x86_decode.py` + `tools/lift_x86.py`, baserad på `SC2_2_PS4`:s optimerade version med död-flagga-eliminering, `cmp/test+jcc`-fusion, direkta `fn_XXXXXXXX(cpu, _mem)`-anrop och loophuvud-barriärer) för **multi-DLL-relokering** av Source-DLL:erna in i ett sammanhängande 32-bitars adressrum.
3. Bygg nativ **Linux Wayland + Vulkan + SDL3/SDL2**-HAL (`hal/hal_linux.c`) med HiDPI-korrekt mus-/tangentbords- och DualSense/DualShock-inmatning samt PipeWire/SDL-ljud.
4. Implementera Source-specifika Win32/Steam/VPK v2-shims så `launcher.dll!LauncherMain` → `engine.dll` → `filesystem_steam.dll` → `materialsystem.dll` → `shaderapidx9.dll` bootar hela vägen till D3D9-initiering.

### Fas 2 — Direct3D 9 → Vulkan & Spelbar Linux Wayland-version
1. Koppla in D3D9-över-Vulkan-lagret och DX9-shaderöversättaren (`stdshader_dx9` / `stdshader_hdr_dx9` → SPIR-V).
2. Få igång VGUI2-huvudmenyn, ljud (`vaudio_miles` / `mss32`), Bink-videor (`binkw32`) och laddning av första banan (`l00_intro` / `l01_temple`) med Havok-fysik (`vphysics.dll`).
3. Verifiera stabilt spelande på Linux native Wayland med styrning, ljud, sparfiler och stabil bildfrekvens.

### Fas 3 — OpenOrbis PS4-port & Prestandaoptimering
1. Bygg OpenOrbis PS4-HAL (`hal/hal_ps4.c`): 1080p `sceVideoOut` / PS4 Vulkan-GCN-backend (med `SC2_2_PS4`:s enkel-CB, asynkrona flip-tråd och Garlic-slab-optimeringar), 48 kHz `SceAudioOut`, och DualShock 4 FPS-styrning (höger spak kamera + aim assist/kurva, L2/R2 magi/svärd, R3/L1 spark, L3 sprint/huk, Touchpad snabbinventory).
2. Testa och profilera på fysisk PS4 (och/eller `shadPS4`) med `btver2`-optimeringar.

### Fas 4 — EutherPort Zero-Copyright Installer (Musik, Grafik & Animationer)
1. Komponera original-`.mod` + rendera `music.ogg`, samt generera `icon0.png`, `pic1.png`, `bg.jpg`, `art.png` och 192×192 cracktro-artwork.
2. Bygg `eutherport/`-pipelinen (`prepare_inputs.py`, `compile_all.py`, `link_game.cjs`, `build_installer.py`, `site.html`, `worker.js`, `main.cpp`, `game_package.cpp`) ovanpå `OrbisRecompProvisioner`.
3. Kör full automatisk E2E-verifiering: bit-identisk `eboot.bin`/PKG-montering, `PkgTool.Core pkg_validate` (`29/29 [OK]`), 200 OK på alla webbresurser och smart `/has`-verifiering för VPK-filerna.
