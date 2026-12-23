---
title: 疑難排解
parent: 繁體中文
nav_order: 16
---

# 疑難排解

## 找不到選單或面板

- 主選單收在左上角的 **☰**，也可以按 `Alt`。想一直看到它，就勾選 **檢視 › 外觀 › 主選單獨立一列**。
- `Shift+F12` 把所有面板放回預設的位置。
- `Ctrl+Shift+A` 可以用名稱找到任何指令。

## 沒有補全或錯誤提示

1. 看狀態列的左端。它會顯示語言伺服器的名稱，或說明為什麼沒有。
2. Python：在 **設定 › Python 直譯器** 選好直譯器。從原始碼建置的版本，要在專案的 `.venv` 裡安裝伺服器：`pip install basedpyright`。
3. 其他語言：從 **設定 › 外掛** 安裝外掛，以及它指定的程式。
4. 當掉的伺服器不會自己重新啟動，請選 **執行 › 重新啟動語言伺服器**。**檢視 › 工具視窗 › 記錄** 有它的訊息。

## 程式無法執行或偵錯

- 訊息說沒有直譯器：在 **設定 › Python 直譯器** 選一個。
- 偵錯需要該直譯器裡有 `debugpy`。編輯器會問你要不要安裝；安裝失敗時，在終端機執行 `pip install debugpy`。

## 文字模糊、太小，或表情符號沒有顏色

- 在 **設定 › 外觀** 調整 **介面縮放：**，再重新啟動。
- 在 Windows 上設定環境變數 `JEDITOR_FONT_ENGINE=directwrite` 再重新啟動。畫面上有中文、日文或韓文時，會多用約 35 MB 記憶體。

## 大型檔案是唯讀的

非常大或單行非常長的檔案會以分頁方式唯讀開啟。關閉其他大型檔案再重新開啟，空間足夠時就能編輯。超過 50 MiB 的檔案無法開啟。

## macOS 無法打開 App

這個 App 沒有經過公證。到 **系統設定 › 隱私權與安全性** 選擇 **強制打開**。

## Linux 上有視窗打不開

網頁瀏覽器、筆記本元件的互動檢視和影音播放器都是獨立的程式。其中一個無法啟動時，編輯器會告訴你；除了互動檢視，也會改用系統的程式。
常見的原因有兩個：

- **系統擋下瀏覽器的沙箱。** Ubuntu 23.10 以後，以及其他用 AppArmor 限制非特權使用者命名空間的系統，會擋下沒有 AppArmor 設定檔的程式。
  受影響的是網頁瀏覽器和互動檢視。編輯器不會關掉沙箱。系統管理員可以用 AppArmor 設定檔允許 `webview` 資料夾裡的程式，寫法見 Chromium 的
  [說明](https://chromium.googlesource.com/chromium/src/+/main/docs/security/apparmor-userns-restrictions.md)（英文）。
- **缺少系統函式庫。** 精簡安裝的系統會這樣。在終端機執行程式資料夾裡的 `webview/JEditorBrowser` 或 `media/JEditorMedia`，就能看到缺哪一個。
  在 Ubuntu 24.04 和 Debian 13 上，這個指令會安裝常缺的：

  ```bash
  sudo apt install libnss3 libasound2t64 libpulse0 libgbm1 libxcomposite1 libxdamage1 libxrandr2 libxtst6 \
      libxkbfile1 libxshmfence1
  ```

## 遠端主機

| 訊息或問題 | 處理方式 |
| --- | --- |
| 「SSH 失敗」 | 設定金鑰登入，再到終端機執行一次 `ssh user@host` 接受主機的金鑰。背景連線絕不會詢問密碼。 |
| 要求使用 POSIX Python 3 | 填入遠端 Linux 或 macOS 電腦上 Python 3 的路徑 |
| 要求安裝 OpenSSH 用戶端 | 在 Windows 的「設定 › 系統 › 選用功能」加入。它必須在 `PATH` 上，而且不在專案裡。 |
| 遠端專案沒有補全 | 在主機上安裝 basedpyright、pyright 或 python-lsp-server |
| 有檔案沒有同步 | 你也改過它，所以編輯器保留了你的版本。比較兩邊，刪除或覆寫你的副本，再同步一次。 |

## Code With Me

| 問題 | 處理方式 |
| --- | --- |
| 別人連不上 | 在 Windows 防火牆允許 `JEditorShare.exe` 使用私人網路，並確認所有電腦在同一個網路。邀請碼的對話方塊列有其他位址可以試。 |
| 「工作階段金鑰不符」 | 重新複製完整的邀請碼。每個工作階段的金鑰都不同。 |
| 「不同步」 | 開始新的工作階段。為了不讓文件出錯，編輯器會結束舊的。 |

## AI 助理

| 訊息 | 處理方式 |
| --- | --- |
| 要求執行 ant auth login 登入 | 在終端機執行 `ant auth login`，或設定 `ANTHROPIC_API_KEY`，再重新啟動編輯器 |
| 找不到 curl.exe | 它是 Windows 的一部分，在 `C:\Windows\System32`。確認這個資料夾在 `PATH` 上。 |

## 當機或停電之後

停止輸入幾秒後，編輯器會把未存檔的內容備份到[設定資料夾](settings-file.md#設定放在哪裡)的 `recovery`。上次沒有正常關閉時，下次啟動會詢問是否還原這些檔案。
還原的內容會在編輯器中開啟，要由你存檔才會改到原本的檔案。筆記本和還沒命名的檔案不會備份。

如果是編輯器本身當掉，還會在 `crashes` 資料夾留下報告：**說明 › 顯示當機報告**。不會傳送任何資料。`.dmp` 檔可能含有當時開啟的文字，
所以請先看 `.txt` 檔，`.dmp` 只交給你信任的人。

## 回到預設設定

關閉編輯器，把[設定資料夾](settings-file.md#設定放在哪裡)改名。舊的設定會留在改名後的資料夾裡。

## 回報問題

[開一個 issue](https://github.com/lightweight-editor/JEditorNative/issues)，寫下步驟、你的系統，以及 **檢視 › 工具視窗 › 記錄** 的內容。先刪除私人資訊。
