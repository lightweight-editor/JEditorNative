# JEditor Native

AI 寫 Python 時，人用來審查、偵錯和接手的輕量工作台，適用於 Windows、Linux 和 macOS。

記憶體用量約為以 Python 寫成的前一代的十分之一，可以一直開在 AI 程式旁邊，也可以只在要看的時候開。想自己動手時，它就是一套 Python
IDE，預設快捷鍵、工具視窗和重構功能都和 PyCharm 相同。

**[使用指南](https://lightweight-editor.github.io/JEditorNative/zh-TW/)** ·
[下載](https://github.com/lightweight-editor/JEditorNative/releases/latest) ·
[English](../README.md) · [简体中文](README_zh-CN.md)

[![編輯器補全程式碼、修正問題、搜尋、執行測試與偵錯](../docs/assets/images/intro-zh-tw.webp)](https://lightweight-editor.github.io/JEditorNative/assets/video/intro-zh-tw.mp4)

*[觀看完整影片](https://lightweight-editor.github.io/JEditorNative/assets/video/intro-zh-tw.mp4)，51 秒，沒有聲音。*

## 下載

從 **[最新的發行版本](https://github.com/lightweight-editor/JEditorNative/releases/latest)** 下載符合你系統的檔案。不需要 Python、Qt 或編譯器。

| 系統 | 檔案 | 啟動方式 |
| --- | --- | --- |
| Windows 10 或 11，x64 | `…-windows-x64.zip` | 解壓縮後執行 `JEditorNative.exe` |
| Linux x64 | `…-linux-x64.tar.gz` | 解壓縮後執行 `JEditorNative/install.sh` |
| Linux ARM64，Raspberry Pi 4 和 5 | `…-linux-arm64.tar.gz` | 同上 |
| macOS 15 以上，Apple 晶片 | `…-macos-arm64.zip` | 把 App 移到「應用程式」。它沒有經過公證，要在「隱私權與安全性」允許一次。 |

Linux 封裝版需要 glibc 2.38 以上，例如 Ubuntu 24.04 或 Debian 13。詳細步驟、選用的程式和各系統的差別見[安裝](../docs/zh-TW/install.md)。

## 能做什麼

- **用 Git 審查**：和上次提交並排比較、只提交或還原檔案的一部分、變更清單、歷史圖、互動式 rebase、三方合併、擱置、工作樹、GitHub 的
  Pull Request 與 GitLab 的 Merge Request。
- **執行與偵錯**：執行組態（可匯入 PyCharm 的）、中斷點、監看式、在程式碼裡顯示變數值、pytest 與 unittest、涵蓋範圍與效能分析。認得
  Django、Flask 和 FastAPI 專案。
- **和 AI 程式並用**：MCP 伺服器讓它們讀取開啟的專案；AI 助理和整行補完可用 Claude、Codex、Gemini 或本機模型，代理
  模式的每個修改都要你同意。
- **編輯**：補全、多重游標、即時範本與後置範本、摺疊、分割畫面、縮圖、書籤、本機歷程記錄。
- **看懂程式碼**：前往宣告、尋找使用處、呼叫與類別階層、類別圖、結構化搜尋、即時錯誤提示。
- **重構**：重新命名、變更簽章、擷取、內嵌、移動、安全刪除等，動手前都有預覽。
- **工具**：終端機、Python 主控台、支援互動元件的 Jupyter 筆記本、資料庫、HTTP 請求、Docker 與 Podman。
- **在別處工作**：SSH 主機和容器裡的專案、在 Raspberry Pi 上偵錯、MicroPython 開發板。
- **協作**：在區域網路上一起編輯檔案。
- **自訂**：九種主題、PyCharm 的配色、任何快捷鍵、四種語言、80 多個外掛。

| 隨處搜尋 | 偵錯，變數值顯示在程式碼旁 |
| --- | --- |
| ![隨處搜尋列出檔案、類別與指令](../docs/assets/images/search-zh-tw.png) | ![偵錯器停在中斷點](../docs/assets/images/debug-zh-tw.png) |
| **比較差異並提交** | **九種主題** |
| ![檔案和上次提交的內容比較](../docs/assets/images/commit-zh-tw.png) | ![使用 Feather Light 主題的編輯器](../docs/assets/images/light-zh-tw.png) |

用過 PyCharm？[功能對照表](../docs/zh-TW/pycharm-feature-map.md)說明哪些相同、哪些不同、哪些沒有。

## 為什麼

程式大多由 AI 寫的時候，開編輯器是為了看，不是為了整天打字，所以應該幾乎沒有負擔。兩個編輯器開啟同一個 Python 檔案，啟動 20 秒後：

| | 私有記憶體 | 工作集 | 啟動用的 CPU 時間 |
| --- | --- | --- | --- |
| JEditor，以 Python 寫成的前一代（PySide6） | 297 MB | 419 MB | 6.2 秒 |
| **JEditor Native** | **31 MB** | **72 MB** | **0.9 秒** |

*Windows 11，1920×1080、100% 縮放，檔案含中文註解，以 `python -m jeditor_native` 啟動。JEditor Native 於 2026 年 12 月測量，JEditor 是較早之前在
同一台電腦上測量。JEditor 還會啟動 QtWebEngine，另佔 223 MB。表中只算編輯器本身；旁邊的語言伺服器 ty 另佔 18 MB
私有記憶體。狀態列顯示的是全部加起來的用量。*

編輯器以 C++ 和 Qt 6 Widgets 寫成。比較重的部分都是獨立的程式，用到才啟動，用完就結束：語言伺服器、偵錯器、筆記本核心，以及這些輔助程式。

| 輔助程式 | 用途 | 讓編輯器不必載入 |
| --- | --- | --- |
| `JEditorDocs` | JSON 和 Markdown | |
| `JEditorMcp`、`JEditorShare` | MCP 伺服器；一起編輯 | Qt Network |
| `JEditorWidgets`、`JEditorBrowser` | 自帶 JavaScript 的筆記本元件；網頁瀏覽器 | Qt WebEngine，磁碟上約 240 MB |
| `JEditorMedia` | 音訊和影片檔案 | Qt Multimedia 和 FFmpeg，磁碟上約 48 MB |

## 文件

[使用指南](https://lightweight-editor.github.io/JEditorNative/zh-TW/)的原始檔在 [`docs/zh-TW/`](../docs/zh-TW/index.md)。

| | |
| --- | --- |
| 入門 | [安裝](../docs/zh-TW/install.md) · [第一個專案](../docs/zh-TW/first-project.md) · [視窗介面](../docs/zh-TW/interface.md) · [快捷鍵](../docs/zh-TW/shortcuts.md) |
| 寫程式 | [編輯](../docs/zh-TW/editing.md) · [導覽與搜尋](../docs/zh-TW/navigation.md) · [程式碼智慧](../docs/zh-TW/code-intelligence.md) |
| 執行與分享 | [執行、偵錯與測試](../docs/zh-TW/run-debug-test.md) · [Git](../docs/zh-TW/git.md) |
| 更多功能 | [工具](../docs/zh-TW/tools.md) · [遠端工作](../docs/zh-TW/remote.md) · [嵌入式開發板](../docs/zh-TW/embedded.md) · [協作與 AI](../docs/zh-TW/collaboration-ai.md) |
| 查資料 | [自訂](../docs/zh-TW/customize.md) · [設定檔](../docs/zh-TW/settings-file.md) · [外掛格式](../docs/zh-TW/plugins.md) · [疑難排解](../docs/zh-TW/troubleshooting.md) |

## 從原始碼建置

在 Windows 上，需要 Visual Studio 2026、Qt 6.10 和 Python 3.11 以上：

```powershell
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # Qt 的安裝位置
cmake --preset windows
cmake --build --preset release
cmake --install build --config Release
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native
```

[從原始碼建置](../docs/zh-TW/building.md)說明 Linux、Raspberry Pi 和 macOS 的步驟、怎麼安裝 Qt、測試和製作封裝版。
[architecture.md](../architecture.md) 說明各部分怎麼組合。修改請送到 `dev` 分支，也歡迎[回報問題](https://github.com/lightweight-editor/JEditorNative/issues)。

## 授權

[MIT](../LICENSE)
