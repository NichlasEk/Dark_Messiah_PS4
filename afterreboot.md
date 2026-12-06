# Dark Messiah PS4 / Linux Wayland — After Reboot Handoff

**Repo:** `/run/media/nichlas/Liteon500MB/Dark_Messiah_PS4` (`origin` → `https://github.com/NichlasEk/Dark_Messiah_PS4.git`, gren `main`)  
**EutherPort-ID:n:** Installer `EPRT00005` (`IV0000-EPRT00005_00-DMMMINSTALLER001`) · Spel `DMMM00001` (`IV0000-DMMM00001_00-DARKMESSIAHPS401`)  
**Zero-Copyright Policy:** `data/`, `generated/`, `build-wayland/` och alla binärer ligger i `.gitignore` — 0 byte upphovsrättsskyddad kod i Git.

---

## Nuvarande läge (verifierat före omstart)

1. **Multi-DLL statisk x86-32-lyftare klar (`--pure` / `python.wasm`-kompatibel):**
   - `tools/lift_darkmessiah.py` + `tools/lift_x86.py` + `tools/x86_decode.py`
   - Lyfter alla **25 kärn-DLL:er** relokerade i `0x00400000..0x02DC0000` (~43,7 MB, passar både Linux och PS4 DirectMemory):
     - **194 868 funktioner**, **5 357 465 instruktioner**, **2 194 switch-tabeller**
     - Inkluderar 80-bitars x87 (`mem_rf80`/`mem_wf80`, `fnsave`/`frstor`/`fxam`), MMX (`psrlq`/`psllq`/`psubusw`), full `reloc_targets`-seeding (C++ vtable-thunks) samt `.sll`-headerläsning av original-`_DllMainCRTStartup`.
2. **Linux native Wayland-bygge kompilerar och kör:**
   - `CMakeLists.txt`, `hal/hal_wayland.c` (SDL2 Wayland + Vulkan-fönster, HiDPI-mus, 48 kHz ljud), `runtime/main.c`, `runtime/recomp_runtime.c`, `runtime/recomp_win32.c`, `runtime/recomp_win32_sc.c`, `runtime/recomp_com.c`, `runtime/recomp_dm_shims.c`.
   - Hoppar över `mm.exe` helt och startar direkt i `bin/launcher.dll!LauncherMain`.
3. **Boot-kedja verifierad genom 15 Source-DLL:er (~140 000 lyfta anrop):**
   - `tier0.dll` → `vstdlib.dll` → `launcher.dll` → `filesystem_steam.dll` (+ riktig bakgrundstråd) → `datamodel.dll` → `dmserializers.dll` → `materialsystem.dll` → `studiorender.dll` → `vphysics.dll` (Havok) → `datacache.dll` → `valve_avi.dll` → `vguimatsurface.dll` → `vgui2.dll` → `soundemittersystem.dll` → **`engine.dll!DllMain` (`TRUE`)** → anrop till `engine.dll!CreateInterface`.

---

## Viktig upptäckt om `.sll` i lokal utgåva

`mm.exe` är SecuROM-packad (`nunc`/`bibendum`/`est`/`.securom`) och används inte alls.  
Tre DLL:er i `data/Dark Messiah Might and Magic Single Player/` har dock en **`.sll`**-sektion (*SecuROM Linked Library*) där vissa exporterade funktioner är nollställda (`00 00 00 00...`) i `.text` på disk:
- `bin/engine.dll`: 19/21 exporter nollställda (bl.a. `CreateInterface` på `0x2367d0`, `SV_ActivateServer`, `SV_StartSound`, `SV_PreClientUpdate`, `SV_FindOrAdd*`)
- `mm/bin/client.dll`: 1/1 export nollställd (`CreateInterface` på `0x0a33a0`)
- `mm/bin/server.dll`: 63/75 exporter nollställda (bl.a. `CNPC_BaseArx::*`, `CARXSPELL_Spells::*`, `MM_PlayerInputs::*`)

---

## Snabbkommandon efter omstart

```bash
cd /run/media/nichlas/Liteon500MB/Dark_Messiah_PS4

# Kör befintligt bygge (headless boot-test)
./build-wayland/dark_messiah_recomp --headless

# Bygg om enbart C-runtime (tar < 1 sekund)
cmake --build build-wayland -j$(nproc)

# Om du byter ut binärer (t.ex. opackade engine/client/server.dll), lyft om + bygg:
python3 tools/lift_darkmessiah.py -j 64 && cmake --build build-wayland -j$(nproc)
```

---

## Nästa steg efter omstart

1. **Snabb väg till grafik på Wayland:** Skriv ren Source `CreateInterface`-brygga för `engine.dll`/`client.dll` (läser `InterfaceReg::s_pInterfaceRegs` som redan byggts av `DllMain`) → driv boot hela vägen till `shaderapidx9.dll!Direct3DCreate9` → koppla in D3D9→Vulkan-lagret (från `SC2_2_PS4/runtime/d3d9/`) för huvudmeny på Linux native Wayland.
2. **För banladdning & spel:** Lägg in opackade (`.sll`-fria) `bin/engine.dll`, `mm/bin/client.dll` och `mm/bin/server.dll` och kör om `tools/lift_darkmessiah.py`.
3. **Fas 3:** OpenOrbis PS4-port (`hal/hal_ps4.c` + PS4 Vulkan/GCN + DualShock 4 FPS-styrning).
4. **Fas 4:** EutherPort zero-copyright PS4-installer (`EPRT00005`) med egen original-`.mod`/`music.ogg` + FFT-equalizer, 60 FPS cracktro, QR-kod, `icon0.png`/`pic1.png` och smart `/has` för de 5,5 GB VPK-filerna.
