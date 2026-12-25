---
title: 嵌入式開發板
parent: 繁體中文
nav_order: 13
---

# 嵌入式開發板

- [從你的電腦開發 Raspberry Pi](#透過-ssh-開發-raspberry-pi)
- [開發 Pico、ESP32 或其他 MicroPython 開發板](#micropython-開發板)
- [在 Raspberry Pi 上執行編輯器](#在-raspberry-pi-上執行編輯器)

## 透過 SSH 開發 Raspberry Pi

在你的電腦上寫程式，在 Pi 上執行和偵錯。

1. 在 Pi 上開啟 SSH：`sudo raspi-config` › Interface Options。確認 `ssh pi@raspberrypi.local` 用金鑰就能登入，不需要密碼。
2. 在 **設定 › 遠端直譯器** 按 **新增 Raspberry Pi…**。常用的值已經填好，使用者或主機名稱不同時再修改。
3. **測試連線** 會顯示型號、處理器、Python 版本，以及有沒有安裝 `debugpy`。
4. 選擇檔案怎麼送過去：專案在你的電腦上就用[部署](remote.md#部署)，在 Pi 上就用[遠端開發](remote.md#遠端開發)。
5. **執行 › 附加 › 在遠端主機上偵錯…** 用你電腦上的中斷點偵錯 Pi 上的檔案。

缺少 `debugpy` 時，編輯器會問你要不要安裝。系統的 Python 由作業系統管理時，則會請你執行 `sudo apt install python3-debugpy`。

Pi 執行的是它現有的副本，所以要先儲存，等上傳完成。

**現成的範例：** 在 **新增專案…** 把 **專案類型：** 設成 **Raspberry Pi（GPIO）**，會得到一個 `gpiozero` 範例：按住按鈕時 LED 閃爍，README 裡有接線方式。

## MicroPython 開發板

用 USB 接上開發板，開啟 **工具 › MicroPython**。它使用官方的 `mpremote` 工具，編輯器會問你要不要安裝。

| 按鈕 | 作用 |
| --- | --- |
| **重新整理** | 插上開發板後重新尋找 |
| **執行** | 在開發板上執行目前的檔案，不會存進去 |
| **停止** | 中斷程式並重新啟動直譯器 |
| **上傳檔案** | 把目前的檔案複製到開發板 |
| **上傳專案** | 複製所有 `.py` 檔案和資料夾，最多 200 個檔案、4 MiB |
| **重設** | 重新啟動開發板 |
| **REPL** | 在終端機分頁開啟開發板的提示字元。使用其他按鈕前要先關閉。 |

**開發板檔案** 顯示開發板上的檔案，可以下載或刪除。名為 `main.py` 的檔案會在開發板每次啟動時執行。

## 在 Raspberry Pi 上執行編輯器

建議使用 Raspberry Pi 4 或 5、64 位元系統，以及 4 GB 以上的記憶體。

- **以 Debian 13（Trixie）為基礎的 Raspberry Pi OS**：使用 Linux ARM64 封裝版，見[安裝](install.md#linux)。
- **較舊的版本**：[從原始碼建置](building.md#raspberry-pi-os-bookworm)。

不支援 32 位元系統。
