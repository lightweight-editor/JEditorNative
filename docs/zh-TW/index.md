---
title: 繁體中文
nav_order: 16
has_children: true
permalink: /zh-TW/
description: "JEditor Native：具備 PyCharm 日常工作流程的輕量 Python IDE"
---

# JEditor Native

JEditor Native 是 Windows 上的輕量 Python IDE。它沿用 PyCharm 的日常工作流程，包括相同的預設快捷鍵、工具視窗與重構功能，
記憶體與 CPU 用量卻只有一小部分。編輯器以 C++ 和 Qt 6 撰寫，語言伺服器、偵錯器與核心（kernel）只在需要時才啟動。

[English](../index.md){: .btn .btn-primary }
[安裝](install.md){: .btn }
[快捷鍵](shortcuts.md){: .btn }

![開啟 Python 專案的編輯器](../assets/images/editor-zh-tw.png)

## 功能一覽

| 類別 | 重點 |
| --- | --- |
| 編輯 | Tree-sitter 語法醒目提示、多重游標、即時範本與後置範本、程式碼摺疊、分割編輯器、文字工具、本機歷程記錄 |
| 程式碼智慧 | 補全、快速文件、前往宣告、尋找使用處、重新命名、快速修正與 Python 意圖動作（`Alt+Enter`） |
| 重構 | 重新命名、變更簽章、移動、安全刪除、擷取、引入、內嵌、將成員上移／下移 |
| 執行、偵錯、測試 | 執行組態（可匯入 PyCharm 的組態）、debugpy 偵錯器、pytest 測試樹、涵蓋範圍、效能分析器 |
| Git | 支援變更清單與區塊暫存的提交視窗、記錄圖、分支、Blame、暫存（stash）、差異比較 |
| 工具 | 終端機、Python 主控台、Jupyter 筆記本、SQLite／PostgreSQL／MySQL 主控台、Docker 或 Podman、類別圖、圖表、效能分析 |
| 遠端 | SSH 與 Docker 直譯器、部署、搭配遠端語言伺服器的遠端開發 |
| 嵌入式開發板 | 透過 SSH 開發 Raspberry Pi 並遠端偵錯、MicroPython 開發板（Pico、ESP32）、在 Raspberry Pi OS 上執行編輯器 |
| 協作與 AI | 區域網路上的 Code With Me、使用 Claude 或本機 CLI（claude、codex、gemini、agy）的 AI 助理與整行補完、本機 MCP 伺服器 |
| 自訂 | 主題、配色、按鍵對應、四種內建介面語言、80 多個外掛 |

## 從哪裡開始

1. [安裝](install.md)編輯器，或從原始碼建置。
2. [開啟第一個專案](first-project.md)並選擇它的 Python 直譯器。
3. 學習[編輯](editing.md)與[導覽](navigation.md)的基本操作，或開啟
   **說明 › 學習 IDE 功能**，在編輯器裡跟著互動課程練習。
4. 把[快捷鍵速查表](shortcuts.md)放在手邊。從 PyCharm 轉過來的話，你的肌肉記憶照樣管用：
   [PyCharm 功能對照表](../pycharm-feature-map.md)列出 PyCharm 的每個預設動作，以及它在這裡的對應功能。

## 為什麼這麼小

在 Windows 11 上開啟同一個 Python 檔案，於啟動約 20 秒後測量：

| | 私有記憶體 | 啟動 CPU 時間 |
| --- | --- | --- |
| JEditor (PySide6) | 297 MB | 6.2 秒 |
| JEditor Native | 約 30 MB | 0.7 秒 |

語言伺服器、偵錯器、核心與其他輔助程式都是獨立的處理程序，需要時才啟動。需要網路的輔助程式
`JEditorMcp.exe` 與 `JEditorShare.exe` 只在你開啟對應功能時才會啟動，因此編輯器本身從不載入網路函式庫。
