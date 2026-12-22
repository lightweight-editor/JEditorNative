---
title: Build from source
nav_order: 17
---

# Build from source

Build the editor to contribute, to run it on a system without a package, or to get the notebook widget, media and browser
windows on Linux.

- [What you need](#what-you-need)
- [Windows](#windows) · [Linux](#linux) · [Raspberry Pi OS Bookworm](#raspberry-pi-os-bookworm) · [macOS](#macos)
- [Make a package](#make-a-package)
- [Contribute](#contribute)

## What you need

| | |
| --- | --- |
| Compiler | Windows: Visual Studio 2026 with C++. Linux: GCC. macOS: Xcode's command line tools. |
| CMake | 3.26 or newer |
| Qt | 6.5 or newer; the packages are built with 6.10.3 |
| Python | 3.11 or newer, with its headers |
| OpenSSL | Linux and macOS only |

CMake downloads Tree-sitter and its Python grammar, pinned by version and SHA-256.

Two optional parts of Qt add separate helper programs. Without them the build leaves the helpers out.

| Qt modules | Helper |
| --- | --- |
| `qtwebengine`, `qtwebchannel` | Interactive notebook widgets and the web browser |
| `qtmultimedia` | The audio and video player |

## Windows

Run these in PowerShell. Visual Studio's own CMake works, but it is not on `PATH` by default.

```powershell
git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt

# Qt, without an account
uvx --from aqtinstall aqt install-qt windows desktop 6.10.3 win64_msvc2022_64 -O D:\Qt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"

cmake --preset windows
cmake --build --preset release
ctest --preset release                     # C++ tests
cmake --install build --config Release     # puts the editor and Qt into src\jeditor_native
.venv\Scripts\python.exe -m pytest         # tests of the Python layer
```

Start it with a folder or a file, or with neither to reopen the last project:

```powershell
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native D:\work\project
```

`build\native\Release\JEditorNative.exe` is the same editor without Python, for development and measurements.

## Linux

These steps are for Debian 13, Ubuntu 24.04 and later, on x64 and ARM64.

```bash
sudo apt install build-essential ninja-build cmake git python3-dev python3-venv libssl-dev libgl1-mesa-dev \
    libxkbcommon-dev libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
    libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libfontconfig1 libdbus-1-3 patchelf
sudo apt install qt6-base-dev qt6-base-dev-tools qt6-image-formats-plugins qt6-wayland

git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
python3 -m venv .venv
.venv/bin/pip install -r requirements-dev.txt

cmake --preset linux
cmake --build --preset linux               # add --parallel 2 on a computer with 4 GB of memory
ctest --preset linux
cmake --install build-linux
PYTHONPATH=src .venv/bin/python -m jeditor_native
```

## Raspberry Pi OS Bookworm

Bookworm's Qt and CMake are too old. Leave out the second `apt` line above, and install both with pip after you have made
the `.venv`:

```bash
.venv/bin/pip install aqtinstall cmake
.venv/bin/aqt install-qt linux_arm64 desktop 6.10.3 linux_gcc_arm64 -O ~/Qt -m qtimageformats
export JEDITOR_QT_DIR=~/Qt/6.10.3/gcc_arm64
source .venv/bin/activate                  # so that the newer cmake is found
```

Then continue with `cmake --preset linux`.

## macOS

The preset builds for Apple silicon and macOS 15 or later.

```bash
brew install ninja cmake openssl@3 python@3.12 uv
git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
uv venv --python "$(brew --prefix python@3.12)/bin/python3.12" .venv
uv pip install --python .venv/bin/python -r requirements-dev.txt
uvx --from aqtinstall aqt install-qt mac desktop 6.10.3 clang_64 -O ~/Qt -m qtimageformats
export JEDITOR_QT_DIR=~/Qt/6.10.3/macos

cmake --preset macos
cmake --build --preset macos
ctest --preset macos
cmake --install build-macos
PYTHONPATH=src .venv/bin/python -m jeditor_native
```

## Make a package

```powershell
.venv\Scripts\python.exe exe\build_nuitka.py       # add --skip-native to reuse the installed C++ module
```

The script builds the C++ module, packages the launch layer with Nuitka and starts the result once; it fails if the editor
does not exit cleanly. The result is `dist\launcher.dist` on Windows, `dist/launcher.dist` on Linux and
`dist/JEditor Native.app` on macOS.

GitHub Actions builds and tests every push to `main` and `dev` and every pull request. A push to `main` also publishes a
[release](https://github.com/lightweight-editor/JEditorNative/releases) with the packages for all systems.

## Contribute

| Folder | Contents |
| --- | --- |
| `native/core` | Logic without a user interface: language servers, debugging, Git, the terminal, run configurations, plugins |
| `native/syntax` | Highlighting, folding and outlines, with Tree-sitter |
| `native/ui` | The editor, tool windows, dialogs and themes |
| `native/app` | Start-up, and the helper programs |
| `native/plugins`, `native/i18n` | Built-in language plugins and translations |
| `native/python` | The `_core` extension module that Python loads |
| `src/jeditor_native` | The thin Python launch layer |
| `exe` | Packaging |
| `tests/native`, `tests/python` | Qt Test and pytest suites |
| `docs` | This guide |

- Read [architecture.md](https://github.com/lightweight-editor/JEditorNative/blob/main/architecture.md) first. It
  describes the layers, the main flows and where to add things.
- Base your work on `dev`. The build must stay free of warnings, and `ruff check src exe tests native` must pass.
- Put logic into `native/core` with a test, and measure memory and CPU before and after a change that could affect them.
- Set `JEDITOR_CONFIG_DIR` to an empty folder while you test, so that your own settings stay as they are.

### This guide

The pages in `docs` are a Jekyll site with the just-the-docs theme. GitHub Pages rebuilds it on every push to `main`. To
preview it, install Ruby, run `gem install bundler jekyll github-pages` and then `jekyll serve --source docs`, and open
`http://127.0.0.1:4000/`.
