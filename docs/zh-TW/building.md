---
title: 從原始碼建置
parent: 繁體中文
nav_order: 18
---

# 從原始碼建置

要參與開發，或你的系統沒有封裝版時，才需要自己建置。

- [需要的東西](#需要的東西)
- [只建置 MCP 伺服器](#只建置-mcp-伺服器)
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

建置編輯器時，CMake 會下載 Tree-sitter、Python 文法和 libyaml 0.2.5，並核對各自固定的 SHA-256。
[工作流程匯入器](workflow-import.md)會靜態連結 YAML 讀取器。

Qt 有兩個選用部分，各會多出獨立的輔助程式。沒有安裝時，建置會略過它們。

| Qt 模組 | 輔助程式 |
| --- | --- |
| `qtwebengine`、`qtwebchannel` | 互動式筆記本元件和網頁瀏覽器 |
| `qtmultimedia` | 音訊與影片播放器 |

## 只建置 MCP 伺服器

使用[無頭模式](collaboration-ai.md#不開啟編輯器也能使用-mcp)時，可以省去 Qt Gui、Widgets、Tree-sitter、libyaml 和 Python 擴充模組。
請安裝 Qt Core、Concurrent 和 Network。Linux 和 macOS 還需要 OpenSSL。若 CMake 找不到 Qt，請把
`CMAKE_PREFIX_PATH` 設成 Qt 的安裝目錄。

下列兩種設定指令擇一執行。使用 Visual Studio 或 Xcode 時，等到建置和安裝時再指定 Release。

```sh
cmake -S . -B build/mcp -DJEDITOR_MCP_ONLY=ON -DJEDITOR_BUILD_TESTS=OFF
```

使用 Ninja 或 Unix Makefiles 時，在設定階段指定 Release。

```sh
cmake -S . -B build/mcp -DJEDITOR_MCP_ONLY=ON -DJEDITOR_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Release
```

接著在各平台執行相同的建置與安裝指令。

```sh
cmake --build build/mcp --config Release
cmake --install build/mcp --config Release --prefix build/mcp/install
```

在 `build/mcp/install/jeditor_native` 執行 `JEditorMcp`。Windows 會把 Qt DLL 一起安裝到這個目錄。
Linux 和 macOS 會使用電腦上安裝的 Qt 函式庫。查詢程式碼、使用 Git 審查、執行 Python 測試與偵錯時，仍需要各自的外部工具。

要跑整合測試，請設 `JEDITOR_BUILD_TESTS=ON`，並安裝 Qt Test、Git 和專案的開發環境。
建置後執行 `ctest --test-dir build/mcp -C Release --output-on-failure`。
這會執行 `test_mcp_headless` 和 `test_mcp_workflow`，包含兩個用戶端對同一個[已分享的流程步驟](collaboration-ai.md#分享一個流程步驟)回報進度。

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

若要在背景測試編輯器啟動，請只在測試程序中把 `JEDITOR_CONFIG_DIR` 指向新的測試目錄，將 `JEDITOR_EXIT_AFTER_MS`
設為 `3200`、`QT_QPA_PLATFORM` 設為 `offscreen`。將 `QT_QPA_PLATFORM_PLUGIN_PATH` 指向同版 Qt 開發套件中
含有 `qoffscreen.dll` 的 `plugins\platforms` 目錄。若離屏截圖中的文字顯示成方框，
請在該次 PowerShell 工作階段設定 `$env:QT_QPA_FONTDIR = "$env:WINDIR\Fonts"`。
Windows 封裝版只需桌面外掛。無頭 MCP 不需要 Qt 平台外掛。

## Linux

這是自動建置在 Ubuntu 24.04 上執行的步驟，也適用於 Debian 13 和更新的版本。第二行 `apt` 是給網頁瀏覽器、筆記本的互動元件和影音播放器用的。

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
cmake --build --preset linux               # 記憶體只有 4 GB 時加上 --parallel 2
ctest --preset linux
cmake --install build-linux
PYTHONPATH=src .venv/bin/python -m jeditor_native
```

- **在 ARM64 上**，`aqt` 那一行改用 `linux_arm64` 和 `linux_gcc_arm64`，`JEDITOR_QT_DIR` 改用 `gcc_arm64`。
- **想用發行版的 Qt** 時，用 `sudo apt install qt6-base-dev qt6-base-dev-tools qt6-image-formats-plugins qt6-wayland` 安裝，並略過
  `aqt` 和 `JEDITOR_QT_DIR`。這樣建出的程式只能在有那個 Qt 的電腦上執行。

## Raspberry Pi OS Bookworm

Bookworm 的 Qt 和 CMake 太舊，第二行 `apt` 裡有些套件的名稱也不同。略過那一行，並把 `aqt` 和 `JEDITOR_QT_DIR` 兩行換成：

```bash
.venv/bin/pip install aqtinstall cmake
.venv/bin/aqt install-qt linux_arm64 desktop 6.10.3 linux_gcc_arm64 -O ~/Qt -m qtimageformats
export JEDITOR_QT_DIR=~/Qt/6.10.3/gcc_arm64
source .venv/bin/activate                  # 讓系統找到較新的 cmake
```

然後從 `cmake --preset linux` 繼續。這樣建置不含瀏覽器、互動元件和播放器這幾個程式。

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

這個腳本建置 C++ 模組，用 Nuitka 打包啟動層，再把編輯器和每個輔助程式各啟動一次；有一個沒有正常結束就算失敗。
在 Windows 和 Linux 上還會檢查需要的函式庫都在封裝裡。結果在 Windows 上是 `dist\launcher.dist`，Linux 上是 `dist/launcher.dist`，macOS 上是 `dist/JEditor Native.app`。

Windows x64 建置需要 Windows SDK 的 `MakeAppx.exe`。兩個建置腳本都會建置一次 `explorer_msix`，並把[右鍵選單測試套件](install.md#在-windows-11-第一層選單測試)和安裝、移除工具放進 `Explorer\`。
`build_nuitka.py --skip-native` 會沿用已安裝的 C++ 模組與 `build\native\explorer\Release\JEditorExplorer.msix`。只需要重建擴充套件時，執行 `cmake --build build --config Release --target explorer_msix`。
建置後可用一般權限執行 `.\build\native\explorer\Release\JEditorExplorerCheck.exe (Resolve-Path README.md).Path` 檢查本機已安裝的命令。

接著 `exe\check_memory.py` 會啟動封裝好的編輯器、執行 `exe\memory_check.perf`，任何一步的記憶體超過門檻（各系統都是 512 MiB）就失敗。
刻意要用更多記憶體時，在同一個 commit 裡調高門檻並說明原因。

### 一次建置新版

在 Windows 上，一個腳本就能跑完發布前的檢查並產生 ZIP。它使用前面步驟建立的 `.venv`：

```powershell
.venv\Scripts\python.exe exe\build_release.py                     # 版本取自 CMakeLists.txt
.venv\Scripts\python.exe exe\build_release.py --build-number 92   # 0.1.0.92
```

它會依序檢查程式碼風格和翻譯、編譯、跑全部測試、打包，再檢查記憶體和啟動時間，任何一步失敗就停下來。
結果是 `dist\JEditorNative-v<版本>-windows-x64.zip`，最後會印出它的 SHA-256。

- Qt 的位置依序取自 `--qt`、`JEDITOR_QT_DIR` 和上次的建置。
- 指定建置編號後，編輯器會像正式版一樣檢查更新。換編號會重新編譯全部檔案。
- `--skip-tests` 略過 C++ 和 Python 測試。
- 不會加標籤、推送或發布。

### 自動建置

GitHub Actions 會建置並測試每次推送到 `main` 和 `dev` 的內容，以及每個 Pull Request；從 `dev` 到 `main` 的除外，因為那些 commit
已經建置過。它也會檢查記憶體門檻。推送到 `main` 還會發布一個
[版本](https://github.com/lightweight-editor/JEditorNative/releases)，附上所有系統的封裝檔。

### 準備 winget 資訊清單

發布的那次執行會留下 `winget-manifests` 成品，裡面是 winget 需要的三個檔案。要自己產生時，先下載該版本的 Windows 封裝檔，再執行：

```powershell
.venv\Scripts\python.exe exe\winget_manifest.py --version 0.1.0.53 --archive JEditorNative-v0.1.0.53-windows-x64.zip --output winget
winget validate --manifest winget
```

產生資訊清單的程式改變時，`winget` 工作流程會用最新正式版的資訊清單實際安裝、啟動，再移除一次。這不會送出任何東西。要讓某個版本出現在
winget，請帶著這些檔案到 [microsoft/winget-pkgs](https://github.com/microsoft/winget-pkgs) 開 Pull Request。套件識別碼是
`JE-Chen.JEditorNative`，請不要更改，已安裝的使用者靠它取得更新。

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
- 要找記憶體錯誤時，用 AddressSanitizer 跑測試：`cmake --preset windows-asan`、`cmake --build --preset asan`、`ctest --preset asan`；
  Linux 上三個預設組態都叫 `linux-asan`。每次推送到 `dev`，GitHub 也會跑一次。
- 邏輯放進 `native/core` 並附上測試。可能影響記憶體或 CPU 的修改，前後都要測量。
- 測試時把 `JEDITOR_CONFIG_DIR` 設成一個空資料夾，才不會動到你自己的設定。

### 本指南

`docs` 裡的頁面是使用 just-the-docs 主題的 Jekyll 網站，每次推送到 `main` 時由 GitHub Pages 重新建置。要預覽，先安裝 Ruby，執行
`gem install bundler jekyll github-pages`，再執行 `jekyll serve --source docs`，然後開啟 `http://127.0.0.1:4000/`。

要核對搜尋結果，請安裝 Python 的 Playwright 套件，並使用已安裝的 Chrome 或 Edge。
將 `JEDITOR_TEST_GUIDE_URL` 設為預覽網址，若有子路徑請一併填入，再執行 `python tests/browser/test_guide_search.py`。
測試會在無頭瀏覽器搜尋中文標題和 MCP 工具名稱，核對跳轉位置。Windows 預設使用 Edge，其他系統使用 Chrome。
可將 `JEDITOR_TEST_BROWSER` 設為 `msedge` 或 `chrome` 指定瀏覽器。
