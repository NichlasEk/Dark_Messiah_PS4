# EutherPort Desktop · Dark Messiah

A native Qt Quick desktop companion for Linux/Wayland and Windows 11 x64,
with the original EutherPort artwork, embers, Blade & Mana soundtrack and
English/Swedish interface. No web browser or PS4-side installer is needed to
build the game. Your original Steam files are read locally and never modified.

This is an early desktop preview and a game playtest release. The campaign has
not been played through or fully validated; bugs and progression blockers may
remain. Platform test results belong in the repository's `EXPERIMENT.md`.

## Use the portable app

Extract the **entire** archive before launching:

- Linux: run `EutherPort-Desktop` inside the extracted folder. With a Wayland
  session, the app selects Qt's native Wayland backend. X11 is a fallback for
  sessions without Wayland. System graphics, audio and desktop libraries are
  still required; an archive built on one Linux distribution is not proof of
  compatibility with every distribution.
- Windows: run `EutherPort.exe`. The portable folder contains its own Python,
  Qt and Node runtimes; no SDK, Python installation or administrator access is
  required. Keep `app`, `runtime`, `bundle` and `node.exe` together.

1. Let the app find Steam, or select your **Dark Messiah Might and Magic Single
   Player** folder. Other game versions are rejected when their hashes differ.
2. Start with **one build worker** on a modest laptop. More workers use more
   memory; only increase to two or three if memory permits.
3. Choose **Build / resume**. Allow tens of minutes for the first build, longer
   on slower computers. Keep the computer awake. Progress is per operation,
   not a predicted completion time. **Stop** keeps verified completed work.
4. Enable FTP on your PS4 and enter its IP and port (commonly `2121`). **Test
   FTP** checks the connection without modifying files. This preview supports
   the usual anonymous GoldHEN FTP service.
5. Close the game and any other installer writing its files. Select **Send to
   PS4** after the build succeeds. Original media and generated files go to
   `/data/darkmessiah/`; the game package goes to
   `/data/pkg/DarkMessiah-EutherPort-0.01.pkg`.
6. Install that package using the PS4 Package Installer, then launch the game.
   The desktop app does not remotely install packages or launch games.

Files already on the console are verified by size **and full SHA-256 readback**
before being skipped. New files are uploaded to temporary names, read back and
verified, then renamed. Interrupted individual files restart; completed files
are reused. Saves and settings (`mm/SAVE`, `mm/cfg`) are never transfer targets.
There is no remote deletion or mirror-with-delete feature. Verification adds
transfer time, especially over Wi-Fi.

Build results and a log live in the app's per-user cache directory, visible
through **Open files**. Verified translated sources, objects, executable and finished shader packs
are reused on later attempts; an unfinished translation or shader stage may
run again. After restarting the app, choose **Build / resume** for the same
folder to validate the cache and enable transfer again. Keep the cache until
you no longer need resume. Tool-bundle changes create a separate cache.

The GUI is native, but this first version deliberately runs the same WASM
compiler as the browser installer under local Node. This preserves the
validated output; it does not promise a native-compiler speedup.

## Run from source

Requires Python 3.12+, Node 24 and a prepared **clean** installer payload.
Original game files and private reference outputs are not bundled.

```sh
python -m venv .venv
# Linux: . .venv/bin/activate
# Windows PowerShell: .venv\Scripts\Activate.ps1
python -m pip install -r eutherport/desktop/requirements.txt
python eutherport/desktop/prepare_bundle.py \
  build/eutherport/installer-files-0.02 build/eutherport/desktop-bundle
python eutherport/desktop/app.py --bundle build/eutherport/desktop-bundle
```

Use a new destination for `prepare_bundle.py`. The payload comes from the
existing installer build; this is not yet a fresh-clone toolchain bootstrap.
`--cache PATH` selects a test cache; `--node PATH` selects the local runtime.
The app does not modify global Python packages or install system services.

## Package and validate

`build_linux.py` uses PyInstaller and a supplied standalone Linux Node binary:

```sh
python -m pip install pyinstaller
python eutherport/desktop/build_linux.py \
  --bundle build/eutherport/desktop-bundle --node /path/to/standalone/node
```

`build_windows.py` can assemble the portable Windows folder on Linux. It uses
LLVM (`clang`, `llvm-dlltool`, `lld-link`) for the small native launcher,
downloads official Python/Node runtimes and PyPI Windows wheels, verifies Node
against its published SHA-256 list and records all downloaded file hashes.
Third-party runtime licenses remain in the distribution. Network access is
needed to package; building a game and LAN FTP do not require Internet access.

```sh
python eutherport/desktop/build_windows.py --bundle build/eutherport/desktop-bundle
python -m pip install pyftpdlib
python tests/test_desktop.py
```

Keep original game media, reconstructed DLLs, compiled game objects and game
PKGs private. Distribute only the clean desktop app. A Wine launch test is not
a Windows 11 hardware test; FTP validation is not a PS4 gameplay test.
