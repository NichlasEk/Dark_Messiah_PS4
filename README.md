# Dark Messiah of Might and Magic → Linux Wayland & PS4 (EutherPort)

Statisk x86-32-rekompilering och zero-copyright **EutherPort**-port av *Dark Messiah of Might and Magic (Single Player)* (Source Engine 7) till:

1. **Linux native Wayland + Vulkan** — full 3D-grafik, belysning, ljud, WASD + 1:1 mouselook, Save/Load, live brightness/gamma och persistent inställningsregister.
2. **PlayStation 4 (OpenOrbis + `vulkan-ps4` + `opengnm` + `opengnm-psbc`)** — körs i 3D på riktig PS4-hårdvara (GoldHEN) med 1 582 förkompilerade AMD GCN ISA-shaders (`dm-gcn.pak`), full 3D-belysning, Darkvision (3D LUT), ljud, Save/Load och DualShock 4-stöd.

> **Zero-Copyright Policy:** Detta arkiv innehåller **0 byte** upphovsrättsskyddad spelkod, binärer (`.exe`/`.dll`), lyftad C-kod (`generated/`), eller spelresurser (`.vpk`/`.bik`). Spelaren tillhandahåller sin egen lagliga PC/Steam-installation.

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

- [Initial analys, arkitektur och etappmål](docs/INITIAL_ANALYSIS.md)
- **Tilldelade PS4 Title IDs:**
  - Spel-FPKG: `DMMM00001` (`IV0000-DMMM00001_00-DARKMESSIAHRECOM`)
  - EutherPort Installer *(Phase 4)*: `EPRT00005` (`IV0000-EPRT00005_00-DMMMINSTALLER001`)

### Bygg & Deploy (översikt)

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
