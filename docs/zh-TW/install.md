---
title: 安裝
parent: 繁體中文
nav_order: 2
---

# 安裝

JEditor Native 可在 **Windows 10 或 11（x64）** 上執行，並提供封裝好的版本。也能在 **Linux x64 與 ARM64**（包括 Raspberry Pi OS
64 位元）上從原始碼建置，請見[嵌入式開發板](embedded.md#在-raspberry-pi-上執行編輯器)。

## 使用封裝好的版本

從[最新的發行版本](https://github.com/lightweight-editor/JEditorNative/releases/latest)下載 `JEditorNative-<版本>-windows-x64.zip` 並解壓縮。

封裝版是一個名為 `launcher.dist` 的資料夾，內含 `JEditorNative.exe`、編輯器模組、Qt 的 DLL 與輔助程式
（`JEditorDocs.exe`、`JEditorMcp.exe`、`JEditorShare.exe`）。不需要安裝 Python、Visual Studio 或 Qt。

1. 把資料夾複製到任何位置，例如 `C:\Tools\JEditorNative`。
2. 執行 `JEditorNative.exe`。想要的話可以釘選到工作列，它有自己的工作列圖示。
3. 也可以傳入資料夾或檔案：`JEditorNative.exe D:\work\project` 會把該資料夾當成專案開啟。

想自己製作封裝版，請參考下方的[建置執行檔](#build-the-executable)。

## 其他可安裝的程式

編輯器本身就能獨立運作。以下程式存在時，可以解鎖更多功能：

| 程式 | 用途 | 取得方式 |
| --- | --- | --- |
| Python 3 | 執行、偵錯、主控台、筆記本 | 設定 › Python 直譯器 可以幫你下載（uv、winget 或 python.org，安裝給目前使用者，不需系統管理員權限） |
| 專案直譯器中的 `debugpy`、`rope`、`coverage` | 偵錯、rope 重構、以涵蓋範圍執行 | 第一次需要時，編輯器會主動提議安裝 |
| `pytest` | 「測試」視窗 | 在專案的直譯器中執行 `pip install pytest` |
| `ruff` | 即時 PEP 8 等檢查、格式化 | 放在專案的 venv 或 `PATH` 中 |
| `git` | 「Git」選單的所有功能 | [git-scm.com](https://git-scm.com/) |
| Python 語言伺服器 | 從原始碼建置時的補全與診斷 | venv 或 `PATH` 中的 `basedpyright`、`pyright`、`pylsp` 或 `jedi-language-server`。封裝版已內含 **ty**。 |
| `jupyter_client`、`ipykernel` | 執行筆記本儲存格 | 在直譯器中執行 `pip install ipykernel` |
| `psycopg` 3 | PostgreSQL 主控台 | `pip install "psycopg[binary]"` |
| `PyMySQL` | MySQL／MariaDB 主控台 | `pip install PyMySQL` |
| OpenSSH 用戶端 | 遠端主機、部署、遠端開發 | Windows 內建（設定 › 選用功能） |
| Docker | Docker 頁面與 Docker 直譯器 | Docker Desktop |
| `gh` / `glab` | 以 GitHub 或 GitLab 議題開啟工作 | GitHub CLI / GitLab CLI |

其他語言的語言伺服器由外掛提供：**設定 › 外掛 › 市集**。每個外掛頁面都會說明需要哪個程式。

## 從原始碼建置

需要 Visual Studio 2026（MSVC 14.50）及其 CMake、Qt 6.10 for MSVC 2022 x64，以及 Python 3.11–3.14。

```powershell
git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # where Qt is installed
cmake --preset windows
cmake --build --preset release
cmake --install build --config Release                # puts _core.pyd and Qt into src/jeditor_native
```

Visual Studio 的 CMake 預設不在 `PATH` 中，它位於
`C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin`。

不需要帳號也能安裝 Qt：

```powershell
uvx --from aqtinstall aqt install-qt windows desktop 6.10.3 win64_msvc2022_64 -O D:\Qt --archives qtbase qtsvg
```

從原始碼目錄執行編輯器：

```powershell
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native [folder or file]
```

### 建置執行檔 {#build-the-executable}

```powershell
.venv\Scripts\python.exe exe\build_nuitka.py            # add --skip-native to reuse the installed module
```

產出的檔案是 `dist\launcher.dist\JEditorNative.exe`。腳本會啟動它一次，若沒有正常結束就視為失敗。
要安裝到其他電腦，請複製整個 `launcher.dist` 資料夾。

## 設定存放位置

設定存放在 `%APPDATA%\JEditorNative\JEditorNative.ini`。使用者外掛（`plugins\`）、配色（`colors\`）、
草稿檔案、遠端專案鏡像與 `snippets.json` 也都在同一個資料夾。設定 `JEDITOR_CONFIG_DIR` 可以改用其他資料夾，
例如在 USB 隨身碟上做可攜式安裝。

## 解除安裝

刪除程式資料夾即可；若也要移除設定，請一併刪除 `%APPDATA%\JEditorNative`。
