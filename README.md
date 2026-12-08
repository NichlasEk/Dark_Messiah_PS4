# Dark Messiah of Might and Magic → Linux Wayland & PS4 (EutherPort)

Statisk x86-32-rekompilering och zero-copyright **EutherPort**-port av *Dark Messiah of Might and Magic (Single Player)* (Source Engine 7) till:

1. **Linux native Wayland + Vulkan** — full 3D-grafik, belysning, ljud, WASD + 1:1 mouselook, Save/Load, live brightness/gamma och persistent inställningsregister.
2. **PlayStation 4 (OpenOrbis + `vulkan-ps4` + `opengnm` + `opengnm-psbc`)** — körs i 3D på riktig PS4-hårdvara (GoldHEN) med 1 772 förkompilerade AMD GCN ISA-shaders, full 3D-belysning, Darkvision (3D LUT), ljud, Save/Load och DualShock 4-stöd.

> **Distributionsinnehåll:** Arkivet och installerpaketet innehåller ingen originalspelkod, spelbinärer (`.exe`/`.dll`), lyftad spelkod (`generated/`) eller extraherade spelresurser (`.vpk`/`.bik`). Spelaren tillhandahåller sin egen lagliga PC/Steam-installation. Skärmbilderna nedan används för dokumentation.

## Download & install (English)

Download the **installer PKG** from [GitHub Releases](https://github.com/NichlasEk/Dark_Messiah_PS4/releases).
You need a PS4 that can run homebrew packages, your own supported Steam
Single Player installation, and a computer browser on the same local network.
The installer builds the game locally and transfers it automatically to your PS4.
No original game files are included in the download.

Follow the [installation instructions](eutherport/README.md#playtest-installation),
including [recovery after an interruption](eutherport/README.md#if-installation-stops-or-reports-an-interruption).
The first build can take tens of minutes or longer on slower laptops. Play the
optional **Blade & Mana: The Siege** minigame while you wait.

**Early playtest release:** the full campaign has not been verified. Save often
and [report reproducible problems](https://github.com/NichlasEk/Dark_Messiah_PS4/issues),
with the installer version, level, console model and steps to reproduce.


## Screenshots

### EutherPort installer

![EutherPort installer screen with gothic artwork, QR code and browser instructions](docs/screenshots/eutherport-installer.png)

*Rendered preview of the PS4 installer interface. The displayed IP is an example;
the QR code points to `eutherport.local`.*

### Dark Messiah in shadPS4

![Master Phenrig in the prologue, captured in shadPS4](docs/screenshots/shadps4-phenrig.png)

*Master Phenrig in the opening scene.*

![Prologue gameplay with the Spider Key objective and player HUD, captured in shadPS4](docs/screenshots/shadps4-prologue.png)

*Prologue gameplay and the Spider Key objective. These are unmodified shadPS4
captures, not physical PS4 captures; emulator rendering artifacts are visible.*


---

## DualShock 4-kontroller (PlayStation 4)

Kontrollerna växlar **automatiskt** mellan **3D / FPS-läge** (där muspekaren döljs) och **Meny / Inventory-läge** (där muspekaren visas).

### 3D / Gameplay (FPS-läge)

| Knapp | Funktion | PC-motsvarighet |
| :--- | :--- | :--- |
| **Vänster spak** | Gå / Strafe | `W` `A` `S` `D` |
| **L3** *(tryck vänster spak)* | **Sprint (toggle / latching)** — klicka en gång för att springa, klicka igen för att stänga av *(släpps även automatiskt i menyer)* | `Shift` |
| **Höger spak** | Kamera / Sikta (analog 1:1) | Mus |
| **R2** | Attackera / Använd vapen | `MOUSE1` |
| **L2** | Blockera / Kasta magi | `MOUSE2` |
| **R1** | Spark (Kick) | `F` |
| **L1** | Huka (Crouch) | `Ctrl` |
| **Kryss (✕)** | Hoppa | `Space` |
| **Fyrkant (□)** | Använd / Plocka upp / Interagera | `E` |
| **Triangel (△)** | Uppdrag / Objectives | `O` |
| **Cirkel (○)** | Inventory / Character Sheet | `Tab` |
| **D-Pad Vänster / Höger** | Bläddra i Quickbar | Mushjul upp / ner |
| **Options** | Pausmeny *(Save Game / Load Game / Options)* | `ESC` |

### Meny & Inventory-läge

| Knapp | Funktion | PC-motsvarighet |
| :--- | :--- | :--- |
| **Vänster eller Höger spak** | Flytta muspekaren | Mus |
| **L2** *(håll inne)* | Finjustering / långsammare muspekare | — |
| **Kryss (✕)** | Vänsterklick *(dubbeltryck = dubbelklick)* | `MOUSE1` |
| **Cirkel (○)** | Högerklick | `MOUSE2` |
| **Fyrkant (□)** / **Touchpad** | Stäng / växla Inventory | `Tab` |
| **Triangel (△)** | Stäng / växla Objectives | `O` |
| **Options** | Stäng meny / Tillbaka | `ESC` |

---

## Kontroller (Linux Wayland)

- **Rörelse:** `W` `A` `S` `D` (QWERTY), `Shift` = Sprint, `Ctrl` = Crouch, `Space` = Hoppa
- **Strid & Interaktion:** `MOUSE1` = Attack, `MOUSE2` = Block/Magi, `F` = Spark, `E` = Använd, `Mushjul` = Quickbar
- **Menyer:** `Tab` = Inventory, `O` = Objectives, `ESC` = Pausmeny (släpper automatiskt mouselook)

---

## Status & Dokumentation

- **Speltestversion:** hela kampanjen är ännu inte verifierad. Spara ofta och rapportera reproducerbara problem.
- [EutherPort Installer: installation, bygge och speltestrapporter](eutherport/README.md). Den verifierade Steam-versionen förbereds direkt från spelarens filer; inget separat steg med ett körande PC-spel behövs.
- [Initial analys, arkitektur och etappmål](docs/INITIAL_ANALYSIS.md)
- **Tilldelade PS4 Title IDs:**
  - Spel-FPKG: `DMMM00001` (`IV0000-DMMM00001_00-DARKMESSIAHRECOM`)
  - EutherPort Installer: `EPRT00005` (`IV0000-EPRT00005_00-DMMMINSTALLER001`)

### EutherPort Desktop

[Native GUI för Linux/Wayland och Windows](eutherport/desktop/README.md): lokal
byggning, återupptagning och verifierad FTP-överföring. Tidig testversion;
plattformstester och begränsningar dokumenteras separat.

### Bygg & Deploy (översikt)

Se även [manuellt PS4-bygge och FTP-installation (engelska)](eutherport/README.md#manual-native-build-and-ftp-installation-advanced), inklusive krav på förberedd byggmiljö och speldata.

- **Linux Wayland + Vulkan:**
  ```bash
  cmake -B build-wayland -G Ninja
  cmake --build build-wayland -j$(nproc)
  ./build-wayland/dark_messiah_recomp
  ```
- **PlayStation 4 (OpenOrbis):**
  ```bash
  cmake -B build-ps4 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/openorbis.cmake -DDM_LIFTED_O2=ON
  cmake --build build-ps4 -j$(nproc)
  ./tools/build-ps4-pkg.sh
  ```
