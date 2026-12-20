---
title: 嵌入式開發板
parent: 繁體中文
nav_order: 10
---

# 嵌入式開發板

JEditor Native 有三種方式支援小型開發板：透過 SSH 在 **Raspberry Pi**（或任何 Linux 開發板）上開發、透過 USB 撰寫
Raspberry Pi Pico、ESP32 等 **MicroPython** 微控制器的程式，或直接**在 Raspberry Pi 上**執行編輯器。

## 透過 SSH 開發 Raspberry Pi

在電腦上寫程式、在 Pi 上執行。一切都經由你電腦上的 OpenSSH 用戶端（`ssh`）；一般功能請見[遠端工作](remote.md)。

1. 在 Pi 上啟用 SSH（`sudo raspi-config` › Interface Options），並確認能用金鑰登入：在電腦的終端機執行
   `ssh pi@raspberrypi.local`。
2. **設定 › 遠端直譯器 › 新增 Raspberry Pi…** 會填好設定：`pi@raspberrypi.local`、連接埠 22、`python3`，以及
   遠端資料夾 `/home/<使用者>/<專案>`。使用者或主機名稱不同時請修改。
3. **測試連線** 顯示開發板型號、CPU 架構、Python 版本、是否已安裝 `debugpy`，以及遠端資料夾是否存在。
4. 使用 **工具 › 部署**（儲存時自動上傳）或 **工具 › 遠端開發**（把 Pi 上的專案開成本機鏡像，附遠端終端機，語言伺服器在
   Pi 上執行）。
5. **執行 › 附加 › 在遠端主機上偵錯…** 透過同一條 SSH 連線在 Pi 上以 `debugpy` 執行檔案，中斷點對應到本機副本。在遠端開發
   專案中，一般的 **偵錯** 也會在 Pi 上執行。缺少 `debugpy` 時會提議在 Pi 上安裝（`pip install --user debugpy`）；
   Raspberry Pi OS Bookworm 的系統 Python 受外部管理，這時會提示你執行 `sudo apt install python3-debugpy`。
   停止偵錯時，Pi 上的程式與偵錯器會一起結束。

**新增專案 › 專案類型 › Raspberry Pi（GPIO）** 會建立一個 `gpiozero` 範例專案（按住按鈕時 LED 閃爍），附
`requirements.txt` 與說明接線的 README。

偵錯執行的是 Pi 上已有的副本，所以開始前請先儲存（並等儲存時上傳完成）。

## MicroPython 開發板

**工具 › MicroPython** 開啟工具視窗，操作經由 USB 連接的 Raspberry Pi Pico、Pico W、Pico 2、ESP32 等 MicroPython
開發板。它使用官方的 [mpremote](https://docs.micropython.org/en/latest/reference/mpremote.html)，以專案的直譯器執行；
未安裝時編輯器會提議安裝（`pip install mpremote`）。

- 選擇序列埠（可能是 MicroPython 開發板的會排在前面；插上開發板後按 **重新整理**）。
- **執行** 在開發板上執行目前編輯器中的內容，不會存到開發板；**停止** 中斷並軟重設。
- **上傳檔案** 把目前的檔案複製到開發板根目錄；**上傳專案** 複製專案的 `.py` 檔並保留資料夾結構（最多 200 個
  檔案、4 MiB，略過隱藏資料夾、`__pycache__` 與虛擬環境）。
- 開發板上的檔案以樹狀列出：展開資料夾、**下載…** 下載檔案，或確認後 **刪除**。
- **重設** 重新啟動開發板。**REPL** 在終端機分頁開啟開發板的互動提示字元；它會佔用序列埠，使用其他按鈕前請先關閉。

把檔案命名為 `main.py` 並上傳，開發板每次開機都會執行它。

## 在 Raspberry Pi 上執行編輯器

JEditor Native 可在 Linux x64 與 ARM64 建置，包括 **Raspberry Pi OS 64 位元**（建議 4 GB 以上的 Pi 4 或 5；不支援
32 位元系統）。目前還沒有封裝好的 Linux 版本，請從原始碼建置：

```bash
sudo apt install build-essential ninja-build cmake git python3-dev python3-venv libssl-dev libgl1-mesa-dev \
    libxkbcommon-dev libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
    libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libfontconfig1 libdbus-1-3 patchelf
git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
python3 -m venv .venv
.venv/bin/pip install -r requirements-dev.txt
```

需要 Qt 6.5 以上與 CMake 3.26 以上。以 Debian Trixie 為基礎的 Raspberry Pi OS 兩者都有
（`sudo apt install qt6-base-dev qt6-base-dev-tools qt6-image-formats-plugins qt6-wayland`）。Bookworm 的 Qt 與 CMake
較舊，請用 pip 安裝：

```bash
.venv/bin/pip install aqtinstall cmake
.venv/bin/aqt install-qt linux_arm64 desktop 6.10.3 linux_gcc_arm64 -O ~/Qt -m qtimageformats
export JEDITOR_QT_DIR=~/Qt/6.10.3/gcc_arm64
```

接著建置、測試並執行（`--parallel 2` 可避免 4 GB 的 Pi 記憶體不足）：

```bash
cmake --preset linux
cmake --build --preset linux --parallel 2
ctest --preset linux
cmake --install build-linux
PYTHONPATH=src .venv/bin/python -m jeditor_native
```

在 Linux 上，終端機以真正的虛擬終端執行你的 `$SHELL`（或 `/bin/bash`），Python 會從 `.venv/bin/python` 或 `PATH`
上的 `python3` 找到，設定存放在 `~/.config/JEditorNative/JEditorNative.ini`。**下載 Python** 使用 uv；
否則請以 `sudo apt install python3 python3-venv` 安裝。
