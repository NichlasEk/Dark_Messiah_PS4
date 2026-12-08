# Third-party components

The desktop app dynamically uses Qt for Python (PySide6), Shiboken and their
Qt libraries. The portable packages retain the dependency license texts.
Upstream source and license information:

- Qt for Python: https://code.qt.io/cgit/pyside/pyside-setup.git/
- Qt: https://code.qt.io/ and https://www.qt.io/licensing/open-source-lgpl-obligations
- CPython: https://github.com/python/cpython
- Node.js: https://github.com/nodejs/node (Node LICENSE included)
- cryptography: https://github.com/pyca/cryptography
- cffi: https://foss.heptapod.net/pypy/cffi
- PyInstaller (Linux packaging): https://github.com/pyinstaller/pyinstaller
- Liberation Serif: SIL Open Font License; see `FONT-LICENSE.txt`.

The compiler bundle has its own `notices/` directory. Original EutherPort
artwork and soundtrack provenance is recorded in `../assets/README.md` in
the source repository. The build payload contains toolchain code, clean
runtime inputs and metadata, not original game media or compiled game objects.

Qt and Python are bundled as separate replaceable runtime files, not linked
into the game package. Build instructions and application sources are in
`eutherport/desktop/` in the project repository.
