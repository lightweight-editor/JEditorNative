---
title: 繁體中文
nav_order: 19
has_children: true
permalink: /zh-TW/
description: "JEditor Native：AI 寫 Python 時，用來審查、偵錯和接手的輕量工作台"
---

# JEditor Native

JEditor Native 是 AI 寫 Python 時，人用來審查、偵錯和接手的輕量工作台。想自己動手時，它就是一套 Python IDE，預設快捷鍵、工具視窗和重構
功能都和 PyCharm 相同。編輯器以 C++ 和 Qt 6 寫成，占用的記憶體很少；語言伺服器、偵錯器和筆記本核心都是獨立的程式，需要時才啟動。

[安裝](install.md){: .btn .btn-primary }
[快捷鍵](shortcuts.md){: .btn }
[English](../index.md){: .btn }

<a id="tour" href="https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/Tour/JEditor-Native-zh-TW.md"><img src="https://raw.githubusercontent.com/lightweight-editor/JEditorNative/main/Promo/Tour/JEditor-Native-zh-TW.jpg" alt="JEditor Native 完整功能導覽" width="100%"></a>

滿 50 元免運，為什麼還收 5 元？找出被略過的測試，停在中斷點核對金額，再修正免運條件。最後一章換個案例，看看為什麼先跑換幣測試，下一筆退款就會用錯幣別。

[逐段看完整導覽與快捷鍵](https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/Tour/JEditor-Native-zh-TW.md)

[三語指令表與 Windows 快捷鍵](https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/Commands/JEditor-Native-Commands-zh-TW.md)

## 從這裡開始

1. 在 Windows、Linux 或 macOS 上[安裝](install.md)編輯器。
2. [開啟第一個專案](first-project.md)，選好 Python，執行並偵錯一次，大約十分鐘。
3. 代理改過專案之後，照著[審查 AI 的修改](review-ai-changes.md)做一次。
4. 讀[視窗介面](interface.md)，知道東西都放在哪裡。
5. 把[快捷鍵速查表](shortcuts.md)放在手邊。用過 PyCharm 的人不必重學。

想邊做邊學，可以開啟 **說明 › 學習 IDE 功能**，編輯器裡有五堂短課程。

## 依主題查找

| 我想… | 頁面 |
| --- | --- |
| 更快地輸入、選取和調整程式碼 | [編輯](editing.md) |
| 跳到檔案、符號和使用處，搜尋整個專案 | [導覽與搜尋](navigation.md) |
| 補全、檢查、格式化和重構程式碼 | [程式碼智慧與重構](code-intelligence.md) |
| 執行、偵錯、測試、分析效能 | [執行、偵錯與測試](run-debug-test.md) |
| 檢查 AI 代理做的事，從第一處修改到提交 | [審查 AI 的修改](review-ai-changes.md) |
| 查審查視窗的按鍵與規則 | [審查修改](review.md) |
| 提交、開分支、解決衝突、審查 Pull Request | [Git](git.md) |
| 使用終端機、筆記本、資料庫、Docker 或 HTTP 請求 | [工具](tools.md) |
| 透過 SSH 或在容器裡工作 | [遠端工作](remote.md) |
| 開發 Raspberry Pi、Pico 或 ESP32 | [嵌入式開發板](embedded.md) |
| 多人一起編輯，或請 AI 助理幫忙 | [協作與 AI](collaboration-ai.md) |
| 匯入自己的工作流程，分派步驟並驗收成果 | [代理工作流程](agent-workflows.md) |
| 更換主題、按鍵、語言或外掛 | [自訂](customize.md) |
| 排除問題 | [疑難排解](troubleshooting.md) |
| 自己建置編輯器或參與開發 | [從原始碼建置](building.md) |
| 查設定、PyCharm 的對應功能或外掛格式 | [參考資料](reference.md) |

## 閱讀方式

- **檔案 › 設定…** 的意思是：打開 **檔案** 選單，再選 **設定…**。主選單收在左上角的 **☰**，也可以按 `Alt`。
- 不必記選單位置。按 `Ctrl+Shift+A`，輸入指令名稱的一部分，再按 `Enter`。
- 快捷鍵以 Windows 和 Linux 為準。在 macOS 上，看到 `Ctrl` 請按 `Cmd`。
