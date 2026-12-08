# EutherPort · Dark Messiah

An original PS4 installer presentation with the **Blade & Mana** soundtrack,
animated rune seal, embers, QR code, and a Swedish/English browser interface.
The installer reads the player's own supported Steam installation, restores
the required code from those same files, and builds the PS4 executable and
shader caches locally in the browser. No running PC game or separate recovery
step is required for the verified file version.

## Playtest installation

1. Install and start `DarkMessiah-EutherPort-Installer-0.03.pkg` on the PS4.
2. Open the address shown on the TV in a desktop browser on the same network.
   Use the displayed IP address if `eutherport.local` does not resolve.
3. Select your `Dark Messiah Might and Magic Single Player` folder. Keep the
   browser and installer open while the displayed stages finish.
4. Install `/data/pkg/DarkMessiah-EutherPort-0.01.pkg` with Package Installer,
   then launch Dark Messiah.

### Finding your Steam game folder

In Steam, right-click the game in your Library and choose **Properties →
Installed Files → Browse** to find its installation folder. Select the entire
`Dark Messiah Might and Magic Single Player` folder in the installer's folder
picker, rather than a subfolder or the Multi-Player installation.

On Linux, a common location is:

```text
/home/<your-username>/.local/share/Steam/steamapps/common/Dark Messiah Might and Magic Single Player
```

Steam may also use `~/.steam/steam/steamapps/common`, or a custom library on
another drive. Folders whose names begin with a dot, such as `.local` and
`.steam`, are hidden by default. In many Linux file pickers, **Ctrl+H** shows
hidden folders. Alternatively, press **Ctrl+L**, paste the full absolute path
to the game folder, and press **Enter**, then confirm the folder selection.
Replace `<your-username>` with your Linux username. If these shortcuts are
unavailable, look for **Show Hidden Files** in the file picker's menu.

The browser verifies the supported DLL versions before building. Other game
editions and modified files are not currently validated. A desktop computer
with several GB of available memory is needed. **The first installation can
take tens of minutes, and longer on slower computers or modest laptops.**
Keep the computer awake, the browser tab open, and the PS4 installer running
until it finishes. Follow the current operation, progress indicators and
elapsed timer; compilation time varies with your hardware.
The verified game data totals about 6.4 GiB on the console, plus
the installer and the resulting game package.
Completed object files are cached in the browser when storage is available.
If all 65 cached objects still match their expected hashes, retries skip the
entire code translation and compilation stage.
On retry, existing console files are checked by size and SHA-256 before being
skipped. Uploads use temporary files and are renamed only after verification.
Existing `mm/cfg` settings and `mm/SAVE` saves are preserved.

The PS4 screen starts in English. Press **Options** to switch between English
and Swedish; the current language and shortcut are shown on screen. This
choice lasts until the installer closes. Triangle toggles the TV music.
The browser has its own music control, language
selection, spectrum display, elapsed timer and operation progress.

### If installation stops or reports an interruption

If the installer reports an error (such as `NetworkError when attempting to
fetch resource`) or stops responding:

1. Fully close the EutherPort installer app on the PS4, then launch it again.
   You do not need to reinstall the installer PKG.
2. Reload the installer page in your computer's browser. If the address has
   changed, open the address now shown on the TV.
3. Select the same `Dark Messiah Might and Magic Single Player` folder again.
4. Leave the PS4 app and browser page open until installation finishes.

Use the same browser and keep its site data so cached compilation results can
be reused. Already transferred files are verified before being skipped; some
build stages may run again. You do not need to delete the game data or saves.
A long compilation stage alone does not mean installation has stopped.

This restart-and-retry procedure recovered a reported interruption during a
physical PS4 installation. The underlying cause is still under investigation.
If it happens again, note the stage and error message and include them in your
report.

## Reporting playtest results

**This is an early playtest release: ready to try, but not fully playtested.**
The game has not been played through from beginning to end, and campaign
completion is not verified. Expect bugs, rendering issues, crashes or possible
progression blockers. Player testing and reports will help identify what still
needs fixing.

Report the installer version,
PS4 model, level/checkpoint, what happened, and whether it happens again after
loading the same save. A short video or screenshot helps for rendering issues.
For crashes, collect `/data/darkmessiah/dm_ps4.log` **before restarting the
game**, because startup replaces that log. Include the relevant save when a
problem depends on a specific situation. Keep your original game files private.

Only the EutherPort installer is the distribution artifact. The locally built
game PKG, reconstructed DLLs, shaders, and original game media stay with the
player. Do not publish the private build/reference directories.

## Desktop GUI alternative

[EutherPort Desktop](desktop/README.md) provides a native Qt Quick interface
for local building and verified FTP transfer, with English/Swedish controls
and the same artwork and soundtrack. See its guide for portable Windows/Linux
packages, cache behavior and platform-testing limitations.

## Manual native build and FTP installation (advanced)

You can compile the PS4 game on a Linux development computer and transfer it
by FTP instead of using the browser installer. This is currently a developer
workflow for a **prepared checkout**, not a complete fresh-clone setup guide.
EutherPort remains the simpler route for players.

### Prerequisites

- CMake, Ninja, Clang/LLVM (including LLD), Python 3 and `patch`.
- The OpenOrbis PS4 toolchain, including `create-fself`, `create-gp4` and
  `PkgTool.Core` with its required runtime.
- A compatible, built `PS4_STACK` containing `vulkan-ps4`, `opengnm`,
  `opengnm-psbc` and `Vulkan-Headers`.
- PS4 FFmpeg headers and static libraries already prepared under
  `build-ps4/ffmpeg-bink/` (`libavformat`, `libavcodec`, `libavutil`).
- Locally generated `generated/dispatch.c`, all 64 `generated/chunk_*.c`
  files and associated headers, produced from your supported game version.
- Matching shader packs at `data/dm-spirv-ps4.pak` and `data/dm-gcn.pak`.
- Your own supported Single Player game files and the matching prepared
  runtime DLLs in a separate `reconstructed/` directory.

The private generated files, game data and prepared dependencies are not all
included in Git. CMake does not generate or download them automatically.
Do not mix generated code, runtime DLLs or shader packs from different builds.

### Compile and package

Run from the repository root, replacing the SDK and graphics-stack paths:

```sh
export OO_PS4_TOOLCHAIN="/path/to/OpenOrbis/PS4Toolchain"
cmake -S . -B build-ps4 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/openorbis.cmake \
  -DPS4_STACK="/path/to/opengnm-stack" \
  -DDM_LIFTED_O2=ON
cmake --build build-ps4 --parallel 2
./tools/build-ps4-pkg.sh
```

Start with two build workers on a laptop; reduce to one if memory is tight.
The packaging script validates the PKG and prints its SHA-256. Its output is:

```text
build-ps4/pkg/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg
```

The script recreates its package staging directory (`build-ps4/pkg` by
default). Keep personal files out of that directory. This native package
includes the matching atlas shader packs, but **does not include the original
PC game data**.

### Transfer to the PS4

Close the game before replacing its files. Enable the PS4 FTP server and use
its displayed IP address and port in FileZilla or another FTP client. The
usual GoldHEN FTP port is `2121`; use your console's actual settings. Use
binary transfers and preserve file names and directory structure.

Upload the game PKG to `/data/pkg/`. Upload the contents of your supported
`Dark Messiah Might and Magic Single Player` folder to `/data/darkmessiah/`:
`bin`, `mm` and `vpks` must sit directly inside that destination, without an
extra enclosing game-folder level. Place your matching prepared runtime DLLs
in `/data/darkmessiah/reconstructed/` as well. Copying only the PKG, or only
the unprepared Steam folder, is not sufficient for this manual route.

Back up existing `mm/SAVE` and `mm/cfg` before a transfer. For an existing
installation, skip those directories so that saves and settings are preserved.
Do not delete the destination tree or use a mirror-with-delete option.
The native PKG already supplies the matching atlas shader packs; no separate
shader upload is needed for this packaging route.

For example, upload just the PKG with curl (replace the example IP):

```sh
curl --fail --show-error --ftp-create-dirs \
  --upload-file build-ps4/pkg/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg \
  ftp://192.168.1.100:2121/data/pkg/IV0000-DMMM00001_00-DARKMESSIAHRECOM.pkg
```

After transfer, download the uploaded PKG to a separate local file and compare
its SHA-256 with the build output. Transfer completion alone is not a content
check. Then install it using the PS4 Package Installer and launch Dark Messiah.
FTP delivery and package validation do not establish that the game works on
hardware; test startup, loading and gameplay separately.

## Developer validation and builds

Build the current native PS4 runtime first. `browser/prepare_inputs.py` stages
the clean runtime/link objects, required headers and browser compiler inputs.
Set `EUTHERPORT_WASM` to the prepared wasm-clang/CPython/create-fself toolchain
directory if it is not at the local default path. No lifted game objects are
included in the staged runtime archive.

The shader tools use Emscripten 4.0.10. `shaders/build_tools.py` records the
source revisions, local PS4 compiler patch and 8 MiB stacks needed by the
browser compilers. Source checkouts live in the ignored `build/eutherport/`
directory; the PS4 SDK stack is never modified by this build.

```sh
python3 eutherport/browser/prepare_inputs.py
node tests/test_installer_restore.cjs
python3 tests/test_installer_vcs.py
python3 tests/test_shader_length.py
node tests/test_installer_wasi.cjs
node eutherport/browser/test_lift.cjs
python3 eutherport/browser/compile_all.py -j 3
(cd build/eutherport/tools && node ../../../eutherport/browser/link_game.cjs)
node eutherport/shaders/test_pipeline.cjs
python3 eutherport/build_installer.py
python3 tests/test_installer_server.py
```

The lifting and shader tests execute the actual browser WASM tools under Node.
The host server test checks all resources, invalid requests, hash-verified
resume, save/config preservation, byte-identical PKG assembly and package
validation. `tests/test_installer_browser.py` drives a dedicated Firefox BiDi
session on port 19247: it exercises the full pipeline with 64 verified cached
objects and one real browser compilation, plus the complete shader build.
It uses private local fixtures and must not run against somebody else's
active installer. Physical PS4 installation and gameplay remain separate tests.

### Blade & Mana: The Siege (installer 0.03)

The web installer includes an optional Canvas archery game while the build runs.
Hold the mouse button to draw, release to fire, and use Space or right-click to
kick. Keys 1–4 select arrows; Q casts Tempest when unlocked. P pauses and Esc
returns to the installer. Closing or losing the minigame does not stop the build.
Completed build phases unlock frost, fire, arcane arrows and Tempest. Transfer to
PS4 remains automatic. The final portal opens only after the server confirms the
finished package: “Sent to PS4. The portal is open.”

Rendering is capped at 24 fps and pauses when hidden or closed. Version 0.03 has
local Firefox gameplay and pipeline-ordering coverage; a full physical-console
installation with this version remains unverified. It does not yet include a
verified fix for the reported interrupted final upload in version 0.01.
