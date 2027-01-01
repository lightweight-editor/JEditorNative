---
title: Build from source
nav_order: 18
---

# Build from source

Build the editor to contribute, or to run it on a system without a package.

- [What you need](#what-you-need)
- [Build only the MCP server](#build-only-the-mcp-server)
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

The editor build downloads Tree-sitter, its Python grammar and libyaml 0.2.5. CMake checks their pinned SHA-256 values.
The [workflow importer](workflow-import.md) links the YAML reader statically.

Two optional parts of Qt add separate helper programs. Without them the build leaves the helpers out.

| Qt modules | Helper |
| --- | --- |
| `qtwebengine`, `qtwebchannel` | Interactive notebook widgets and the web browser |
| `qtmultimedia` | The audio and video player |

## Build only the MCP server

For a [headless session](collaboration-ai.md#run-mcp-without-the-editor), you can skip Qt Gui, Widgets,
Tree-sitter, libyaml and the Python extension. Install Qt Core, Concurrent and Network, plus OpenSSL on Linux or macOS.
Set `CMAKE_PREFIX_PATH` to the Qt installation if CMake cannot find it.

Choose one configure command. With Visual Studio or Xcode, select Release at build and install time.

```sh
cmake -S . -B build/mcp -DJEDITOR_MCP_ONLY=ON -DJEDITOR_BUILD_TESTS=OFF
```

With Ninja or Unix Makefiles, select Release when configuring.

```sh
cmake -S . -B build/mcp -DJEDITOR_MCP_ONLY=ON -DJEDITOR_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Release
```

Then build and install with the same commands on all platforms.

```sh
cmake --build build/mcp --config Release
cmake --install build/mcp --config Release --prefix build/mcp/install
```

Run `JEditorMcp` from `build/mcp/install/jeditor_native`. Windows installs the Qt DLLs beside it.
On Linux and macOS the server uses the Qt libraries installed on the machine. Language queries, Git reviews,
Python tests and debugging use their respective external tools at run time.

For integration tests, set `JEDITOR_BUILD_TESTS=ON` and install Qt Test, Git and the project's development
environment. After building, run `ctest --test-dir build/mcp -C Release --output-on-failure`.
This runs `test_mcp_headless` and `test_mcp_workflow`, including two clients reporting progress on a
[shared workflow step](collaboration-ai.md#share-one-workflow-step).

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

For an unattended editor smoke test, set `JEDITOR_CONFIG_DIR` to a new test folder, `JEDITOR_EXIT_AFTER_MS`
to `3200` and `QT_QPA_PLATFORM` to `offscreen` in the test process. Set `QT_QPA_PLATFORM_PLUGIN_PATH` to the
matching Qt development kit's `plugins\platforms` folder containing `qoffscreen.dll`. If text appears as
squares in offscreen screenshots, set `$env:QT_QPA_FONTDIR = "$env:WINDIR\Fonts"` in that PowerShell session.
The Windows application package only needs the desktop plugin. Headless MCP runs without a Qt platform plugin.

## Linux

These are the steps the automatic builds run on Ubuntu 24.04. They also suit Debian 13 and later. The second `apt` line is
for the web browser, the interactive notebook widgets and the media player.

```bash
sudo apt install build-essential ninja-build cmake git patchelf python3-dev python3-venv libssl-dev \
    libgl1-mesa-dev libegl1-mesa-dev libxkbcommon-dev libxkbcommon-x11-0 libfontconfig1 libfreetype6 libdbus-1-3 \
    libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-render-util0 libxcb-shape0 \
    libxcb-xinerama0 libxcb-xkb1 libxcb-xfixes0 libx11-xcb1
sudo apt install libnss3 libxcomposite1 libxdamage1 libxrandr2 libxtst6 libxkbfile1 libxshmfence1 libgbm1 libdrm2 \
    libasound2t64 libpulse0 libminizip1t64

git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
python3 -m venv .venv
.venv/bin/pip install -r requirements-dev.txt aqtinstall
.venv/bin/aqt install-qt linux desktop 6.10.3 linux_gcc_64 -O ~/Qt \
    -m qtwebengine qtwebchannel qtpositioning qtmultimedia qtimageformats
export JEDITOR_QT_DIR=~/Qt/6.10.3/gcc_64

cmake --preset linux
cmake --build --preset linux               # add --parallel 2 on a computer with 4 GB of memory
ctest --preset linux
cmake --install build-linux
PYTHONPATH=src .venv/bin/python -m jeditor_native
```

- **On ARM64**, use `linux_arm64` and `linux_gcc_arm64` in the `aqt` line, and `gcc_arm64` in `JEDITOR_QT_DIR`.
- **To use your distribution's Qt**, install it with
  `sudo apt install qt6-base-dev qt6-base-dev-tools qt6-image-formats-plugins qt6-wayland`, and leave out the `aqt` line and
  `JEDITOR_QT_DIR`. The build then runs only on computers with that Qt.

## Raspberry Pi OS Bookworm

Bookworm's Qt and CMake are too old, and some packages in the second `apt` line have other names. Leave that line out, and
replace the `aqt` and `JEDITOR_QT_DIR` lines with these:

```bash
.venv/bin/pip install aqtinstall cmake
.venv/bin/aqt install-qt linux_arm64 desktop 6.10.3 linux_gcc_arm64 -O ~/Qt -m qtimageformats
export JEDITOR_QT_DIR=~/Qt/6.10.3/gcc_arm64
source .venv/bin/activate                  # so that the newer cmake is found
```

Then continue with `cmake --preset linux`. This build leaves out the browser, widget and media programs.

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

The script builds the C++ module, packages the launch layer with Nuitka and starts the editor and each helper program
once; it fails if one does not exit cleanly. On Windows and Linux it also checks that the package contains every library
it needs. The result is `dist\launcher.dist` on Windows, `dist/launcher.dist` on Linux and
`dist/JEditor Native.app` on macOS.

Windows x64 builds require `MakeAppx.exe` from the Windows SDK. Both build scripts build `explorer_msix` once
and put the [Explorer test package](install.md#test-the-top-level-menu-on-windows-11) and its setup tools in `Explorer\`.
`build_nuitka.py --skip-native` reuses the installed C++ module and `build\native\explorer\Release\JEditorExplorer.msix`.
To rebuild just the extension, run `cmake --build build --config Release --target explorer_msix`.
After installation, run `.\build\native\explorer\Release\JEditorExplorerCheck.exe (Resolve-Path README.md).Path`
in a non-elevated PowerShell session to check the registered command.

`exe\check_memory.py` then starts the packaged editor, runs `exe\memory_check.perf` in it and fails when a step uses more
memory than the budget, 512 MiB on every system. If a change is meant to use more, raise the budget in the same commit and say why.

### Build a new version in one step

On Windows, one script runs the release checks and makes the ZIP. It uses the `.venv` from the steps above:

```powershell
.venv\Scripts\python.exe exe\build_release.py                     # the version in CMakeLists.txt
.venv\Scripts\python.exe exe\build_release.py --build-number 92   # 0.1.0.92
```

It runs the lint and translation checks, the build, all tests, the packaging, and the memory and start-up checks. It stops at
the first failure. The result is `dist\JEditorNative-v<version>-windows-x64.zip`, and its SHA-256 is printed at the end.

- Qt comes from `--qt`, then `JEDITOR_QT_DIR`, then the last build.
- With a build number the editor looks for updates, as a published version does. Changing the number recompiles everything.
- `--skip-tests` leaves out the C++ and Python tests.
- Nothing is tagged, pushed or published.

### Automatic builds

GitHub Actions builds and tests every push to `main` and `dev` and every pull request, except one from `dev` to `main`,
whose commits were already built. It checks the memory budget too. A push to `main` also publishes a
[release](https://github.com/lightweight-editor/JEditorNative/releases) with the packages for all systems.

### Prepare the winget manifests

The release run leaves a `winget-manifests` artifact with the three files that winget needs. To make them yourself, download
the Windows package of the release and run:

```powershell
.venv\Scripts\python.exe exe\winget_manifest.py --version 0.1.0.53 --archive JEditorNative-v0.1.0.53-windows-x64.zip --output winget
winget validate --manifest winget
```

When the code that makes them changes, the `winget` workflow installs the latest release from its manifests, starts it and
removes it again. Nothing is submitted. To offer a version in winget, open a pull request with the files at
[microsoft/winget-pkgs](https://github.com/microsoft/winget-pkgs). The package identifier is `JE-Chen.JEditorNative`; keep it,
because installed copies find their updates by it.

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
- To look for memory errors, run the tests with AddressSanitizer: `cmake --preset windows-asan`, `cmake --build --preset asan`
  and `ctest --preset asan`. On Linux all three presets are called `linux-asan`. GitHub does this for every push to `dev`.
- Put logic into `native/core` with a test, and measure memory and CPU before and after a change that could affect them.
- Set `JEDITOR_CONFIG_DIR` to an empty folder while you test, so that your own settings stay as they are.

### This guide

The pages in `docs` are a Jekyll site with the just-the-docs theme. GitHub Pages rebuilds it on every push to `main`. To
preview it, install Ruby, run `gem install bundler jekyll github-pages` and then `jekyll serve --source docs`, and open
`http://127.0.0.1:4000/`.

To check search links, install the Python Playwright package and use an installed Chrome or Edge browser.
Set `JEDITOR_TEST_GUIDE_URL` to the preview URL, including any base path. Run `python tests/browser/test_guide_search.py`.
The test opens Chinese headings and an MCP tool result in a headless browser. It defaults to Edge on Windows and
Chrome elsewhere. Set `JEDITOR_TEST_BROWSER` to `msedge` or `chrome` to choose the browser.
