# JEditor Native

以 C++（Qt 6 Widgets）寫成的輕量 Python IDE：有 PyCharm 日常會用到的操作，記憶體與 CPU 只用一小部分。
編輯器本身是 C++ 擴充模組（`_core`），由一層很薄的 Python 啟動，Nuitka 從這一層建出執行檔。

[English](../README.md) · [简体中文](README_zh-CN.md)

## 為什麼

在 Windows 11（1920×1080、100% 縮放）上量測，各編輯器開啟同一個含中文註解的 Python 檔，啟動後約 20 秒：

| | 編輯器工作集 | 編輯器私有記憶體 | 啟動 CPU | 子行程 |
| --- | --- | --- | --- | --- |
| JEditor（PySide6） | 419 MB | 297 MB | 6.2 秒 | QtWebEngine，223 MB |
| JEditor Native（`python -m jeditor_native`） | 72 MB | 27 MB | 0.8 秒 | 語言伺服器（可不裝），約 150 MB |
| JEditor Native（Nuitka 執行檔） | 75 MB | 28 MB | 1.2 秒 | 語言伺服器（可不裝），約 150 MB |

Nuitka 建出的版本連 Python 執行環境在內共 40 MB。啟動之後，閒置時完全不耗 CPU。程式碼智慧來自另一個行程裡的
語言伺服器（預設 basedpyright），在小機器上可以完全不裝。

## 功能

| 類別 | 內容 | 快捷鍵（PyCharm 預設） |
| --- | --- | --- |
| 編輯 | Tree-sitter 增量上色、自動縮排與退縮排、括號與引號自動配對、聰明的 Home 與退格、括號配對標示 | |
| | 註解／取消註解 | `Ctrl+/` |
| | 複製行或選取範圍、刪除行 | `Ctrl+D`、`Ctrl+Y` |
| | 上移／下移行 | `Alt+Shift+Up` / `Down` |
| 程式碼智慧（LSP） | 打字時、輸入 `.` 時與手動觸發的補全 | `Ctrl+Space` |
| | 快速文件（滑鼠停留也會顯示） | `Ctrl+Q` |
| | 前往宣告（也可 `Ctrl`＋點擊） | `Ctrl+B` |
| | 尋找使用處 | `Alt+F7` |
| | 重新命名 | `Shift+F6` |
| | 重新排版（伺服器提供，否則退回 `ruff format`） | `Ctrl+Alt+L` |
| | 問題面板：即時診斷與波浪底線 | `Alt+6` |
| 導覽 | 前往檔案（模糊比對） | `Ctrl+Shift+N` |
| | 檔案結構 | `Ctrl+F12` |
| | 最近的檔案 | `Ctrl+E` |
| | 尋找動作 | `Ctrl+Shift+A` |
| | 前往行 | `Ctrl+G` |
| 搜尋 | 檔案內尋找／取代（正規表示式、大小寫、整個單字） | `Ctrl+F` / `Ctrl+R` |
| | 在背景執行緒於整個專案中尋找 | `Ctrl+Shift+F` |
| 執行 | 用專案的 `.venv`（或 PATH 上的 `python`）執行目前檔案；點追蹤訊息的行可跳到該處 | `Shift+F10`，停止 `Ctrl+F2` |
| 專案 | 專案樹、分頁、還原上次的工作階段、狀態列的記憶體指示 | `Alt+1` |

存檔時保留原本的編碼、BOM 與換行，並以原子方式寫入。

## 需求

- Windows 10 或 11，x64（其他平台尚未建置或測試）
- 建置：Visual Studio 2026（MSVC 14.50）與它自帶的 CMake、Qt 6.10 for MSVC 2022 x64、Python 3.11 ～ 3.14
- 程式碼智慧：一個 Python 語言伺服器。依序嘗試 `basedpyright-langserver`、`pyright-langserver`、`pylsp`、
  `jedi-language-server`，先在專案的 `.venv`、`venv` 或 `env`、啟動用 Python 的 `Scripts` 裡找，再找 `PATH`。

## 建置

```powershell
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # Qt 安裝的位置
cmake --preset windows
cmake --build --preset release
ctest --preset release                                # C++ 測試
cmake --install build --config Release                # 把 _core.pyd 與 Qt 放進 src/jeditor_native
.venv\Scripts\python.exe -m pytest                    # Python 層的測試
```

Qt 可以不註冊帳號安裝：`uvx --from aqtinstall aqt install-qt windows desktop 6.10.3 win64_msvc2022_64 -O D:\Qt
--archives qtbase qtsvg`。Tree-sitter 與它的 Python 文法由 CMake 下載，以版本與 SHA-256 釘住。

## 執行

```powershell
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native [資料夾或檔案]
```

資料夾會當作專案開啟。檔案會在它所屬的專案裡開啟：往上找第一個含有 `.git`、`pyproject.toml`、`setup.py`、
`setup.cfg`、`.venv`、`.idea` 或 `requirements.txt` 的資料夾。沒有參數時還原上次的工作階段。
`build\native\Release\JEditorNative.exe` 是不經 Python 的同一個編輯器，給開發與量測用。

## 執行檔（Nuitka）

```powershell
.venv\Scripts\python.exe exe\build_nuitka.py            # 加 --skip-native 沿用已安裝的模組
```

產出 `dist\launcher.dist\JEditorNative.exe`，旁邊放著 C++ 模組、Qt 的 DLL、Windows 平台外掛，以及穩定 ABI
模組所連結的 `python3.dll`。腳本最後會啟動一次執行檔，沒有正常結束就視為失敗。

## 設定

設定檔在 `%APPDATA%\JEditorNative\JEditorNative.ini`。

| 鍵 | 意義 |
| --- | --- |
| `lsp/<language id>` | 某語言的語言伺服器指令，例如 `lsp/python=pylsp` 或 `lsp/rust=rust-analyzer`。依引號規則切開，不經過殼層。 |
| `run/interpreter` | 「執行」用的 Python，取代專案的虛擬環境 |

| 環境變數 | 意義 |
| --- | --- |
| `JEDITOR_FONT_ENGINE=directwrite` | 改用 DirectWrite 而不是預設的 GDI 字型引擎（例如要彩色表情符號時）。畫面上有中日韓文字時，GDI 約省 35 MB。 |
| `JEDITOR_EXIT_AFTER_MS`、`JEDITOR_SCREENSHOT` | 無人值守的冒煙測試：經過指定毫秒後結束，結束前可先存一張視窗截圖。不會寫入工作階段。 |

## 目錄結構

```
native/core     只用 QtCore：LSP 用戶端與型別、JSON-RPC 框架、檔案索引、全專案搜尋、模糊比對
native/syntax   Tree-sitter：文件鏡像、增量語法樹、高亮查詢、QSyntaxHighlighter
native/ui       元件：編輯器、LSP 整合、各面板、主視窗
native/app      應用程式啟動；main.cpp 是獨立執行檔
native/python   _core CPython 擴充模組（穩定 ABI，Python 3.11 起）
src/jeditor_native   薄薄的 Python 啟動層
exe/            Nuitka 建置
tests/native    Qt Test 測試（CTest）· tests/python  pytest 測試
```

各部分怎麼接在一起見 [architecture.md](../architecture.md)。

## 授權

MIT
