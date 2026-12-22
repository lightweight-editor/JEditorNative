---
title: 從原始碼建置
parent: 繁體中文
nav_order: 17
---

# 從原始碼建置

下列情況需要自己建置：要參與開發、你的系統沒有封裝版，或想在 Linux 上使用筆記本元件、影音播放器和瀏覽器視窗。

- [需要的東西](#需要的東西)
- [Windows](#windows)、[Linux](#linux)、[Raspberry Pi OS Bookworm](#raspberry-pi-os-bookworm)、[macOS](#macos)
- [製作封裝版](#製作封裝版)
- [參與開發](#參與開發)

## 需要的東西

| | |
| --- | --- |
| 編譯器 | Windows：含 C++ 的 Visual Studio 2026。Linux：GCC。macOS：Xcode 的命令列工具。 |
| CMake | 3.26 以上 |
| Qt | 6.5 以上；封裝版使用 6.10.3 |
| Python | 3.11 以上，含標頭檔 |
| OpenSSL | 只有 Linux 和 macOS 需要 |

CMake 會下載 Tree-sitter 和它的 Python 文法，版本和 SHA-256 都固定。

Qt 有兩個選用部分，各會多出獨立的輔助程式。沒有安裝時，建置會略過它們。

| Qt 模組 | 輔助程式 |
| --- | --- |
| `qtwebengine`、`qtwebchannel` | 互動式筆記本元件和網頁瀏覽器 |
| `qtmultimedia` | 音訊與影片播放器 |

## Windows

在 PowerShell 執行。Visual Studio 內附的 CMake 可以用，但預設不在 `PATH` 上。

```powershell
git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt

# 安裝 Qt，不需要帳號
uvx --from aqtinstall aqt install-qt windows desktop 6.10.3 win64_msvc2022_64 -O D:\Qt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"

cmake --preset windows
cmake --build --preset release
ctest --preset release                     # C++ 測試
cmake --install build --config Release     # 把編輯器和 Qt 放進 src\jeditor_native
.venv\Scripts\python.exe -m pytest         # Python 層的測試
```

啟動時可以指定資料夾或檔案；都不指定就開啟上次的專案：

```powershell
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native D:\work\project
```

`build\native\Release\JEditorNative.exe` 是同一個編輯器，不需要 Python，用來開發和測量。

## Linux

這些步驟適用於 Debian 13、Ubuntu 24.04 以上，x64 和 ARM64 都可以。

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
cmake --build --preset linux               # 記憶體只有 4 GB 時加上 --parallel 2
ctest --preset linux
cmake --install build-linux
PYTHONPATH=src .venv/bin/python -m jeditor_native
```

## Raspberry Pi OS Bookworm

Bookworm 的 Qt 和 CMake 太舊。略過上面第二行 `apt`，建立 `.venv` 之後用 pip 安裝這兩樣：

```bash
.venv/bin/pip install aqtinstall cmake
.venv/bin/aqt install-qt linux_arm64 desktop 6.10.3 linux_gcc_arm64 -O ~/Qt -m qtimageformats
export JEDITOR_QT_DIR=~/Qt/6.10.3/gcc_arm64
source .venv/bin/activate                  # 讓新的 cmake 優先
```

然後從 `cmake --preset linux` 繼續。

## macOS

預設組態適用於 Apple 晶片和 macOS 15 以上。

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

## 製作封裝版

```powershell
.venv\Scripts\python.exe exe\build_nuitka.py       # 加上 --skip-native 可沿用已安裝的 C++ 模組
```

這個腳本建置 C++ 模組，用 Nuitka 打包啟動層，再把結果啟動一次；編輯器沒有正常結束就算失敗。結果在 Windows 上是 `dist\launcher.dist`，
Linux 上是 `dist/launcher.dist`，macOS 上是 `dist/JEditor Native.app`。

GitHub Actions 會建置並測試每次推送到 `main` 和 `dev` 的內容，以及每個 Pull Request。推送到 `main` 還會發布一個
[版本](https://github.com/lightweight-editor/JEditorNative/releases)，附上所有系統的封裝檔。

## 參與開發

| 資料夾 | 內容 |
| --- | --- |
| `native/core` | 沒有介面的邏輯：語言伺服器、偵錯、Git、終端機、執行組態、外掛 |
| `native/syntax` | 用 Tree-sitter 上色、摺疊和產生大綱 |
| `native/ui` | 編輯器、工具視窗、對話方塊和主題 |
| `native/app` | 啟動流程和輔助程式 |
| `native/plugins`、`native/i18n` | 內建的語言外掛和翻譯 |
| `native/python` | Python 載入的 `_core` 擴充模組 |
| `src/jeditor_native` | 很薄的 Python 啟動層 |
| `exe` | 打包 |
| `tests/native`、`tests/python` | Qt Test 和 pytest 測試 |
| `docs` | 本指南 |

- 先讀 [architecture.md](https://github.com/lightweight-editor/JEditorNative/blob/main/architecture.md)，裡面說明各層、主要流程，以及新功能該放在哪裡。
- 以 `dev` 分支為基礎。建置不能有警告，`ruff check src exe tests native` 必須通過。
- 邏輯放進 `native/core` 並附上測試。可能影響記憶體或 CPU 的修改，前後都要測量。
- 測試時把 `JEDITOR_CONFIG_DIR` 設成一個空資料夾，才不會動到你自己的設定。

### 本指南

`docs` 裡的頁面是使用 just-the-docs 主題的 Jekyll 網站，每次推送到 `main` 時由 GitHub Pages 重新建置。要預覽，先安裝 Ruby，執行
`gem install bundler jekyll github-pages`，再執行 `jekyll serve --source docs`，然後開啟 `http://127.0.0.1:4000/`。
