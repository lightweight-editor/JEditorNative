---
title: 安裝
parent: 繁體中文
nav_order: 2
---

# 安裝

封裝好的版本不需要 Python、Qt 或編譯器。從[最新的發行版本](https://github.com/lightweight-editor/JEditorNative/releases/latest)
下載符合你系統的檔案：

| 系統 | 檔案 |
| --- | --- |
| Windows 10 或 11，x64 | `JEditorNative-<版本>-windows-x64.zip` |
| Linux x64 | `JEditorNative-<版本>-linux-x64.tar.gz` |
| Linux ARM64，包括 Raspberry Pi 4 和 5 | `JEditorNative-<版本>-linux-arm64.tar.gz` |
| macOS 15 以上，Apple 晶片 | `JEditorNative-<版本>-macos-arm64.zip` |

## 代理工作流程與無頭 MCP

這兩項功能在 `v0.1.0.141` 之後加入。若找不到 **工具 › 代理工作流程…** 或 `--headless` 選項，
請在[開發版建置紀錄](https://github.com/lightweight-editor/JEditorNative/actions?query=branch%3Adev)選擇適用於你系統、已成功的建置，
從 **Artifacts** 下載下表對應的檔案。Linux 和 macOS 下載後，請把裡面的壓縮檔也解開。
也可以[從原始碼建置](building.md)或[只建置 MCP 伺服器](building.md#只建置-mcp-伺服器)。

[匯入自己的工作流程](workflow-import.md)需使用完整編輯器。設定[無頭模式用戶端](collaboration-ai.md#不開啟編輯器也能使用-mcp)時，
請填入下列程式的絕對路徑，並保留同一套件中的相依程式庫。

| 系統 | 開發版下載項目 | 解壓縮後的程式位置 |
| --- | --- | --- |
| Windows | `JEditorNative-windows-x64` | `JEditorNative.exe` 旁的 `JEditorMcp.exe` |
| Linux | `JEditorNative-linux-x64` 或 `JEditorNative-linux-arm64` | `JEditorNative` 旁的 `JEditorMcp` |
| macOS | `JEditorNative-macos-arm64` | `JEditor Native.app/Contents/MacOS/JEditorMcp` |

## Windows

1. 把檔案解壓縮到任何資料夾，例如 `C:\Tools\JEditorNative`。
2. 執行 `JEditorNative.exe`。想要的話可以釘選到工作列。

### 在檔案總管按右鍵開啟檔案

1. 開啟 **設定 › 一般**，勾選 **在檔案總管的右鍵選單顯示「使用 JEditor Native 開啟」**，再按 **套用**。
2. 在檔案總管對一個檔案按右鍵，選 **使用 JEditor Native 開啟**。Windows 11 可能需要先選 **顯示更多選項**。

這只會替目前的 Windows 帳號新增右鍵選項。按兩下檔案仍會使用原本的預設程式。
移動可攜版後，從新位置啟動編輯器並重新勾選。刪除程式前，取消勾選並套用即可移除選項。

### 用 JEditor Native 開啟 md、html 等檔案

第一次啟動編輯器時，它會把自己加進 Windows 的 **開啟檔案** 選單和 **預設應用程式**，並用通知告訴你。

- 只想開一次時，在檔案總管對檔案按右鍵，從 **開啟檔案** 選 **JEditor Native**。
- 想讓按兩下就用它開啟時，在 **設定 › 一般** 按 **選擇預設應用程式…**，在 Windows 設定裡替 `.md`、`.html` 等類型選 **JEditor Native**。
- 不想列在裡面時，在 **設定 › 一般** 取消勾選 **在「開啟檔案」與「預設應用程式」顯示 JEditor Native**，再按 **套用**。之後不會自己加回去，要重新勾選才會出現。

已有預設程式的類型不會改變，因為 Windows 只接受你自己選的預設。還沒有預設程式的類型，按兩下可能會直接用 JEditor Native 開啟。

清單包含所有已啟用的語言外掛支援的副檔名，例如 `.py`、`.md`、`.html`、`.json`、`.yml` 和 `.ts`，
另外加上 `.txt`、`.log`、`.diff`、`.patch` 和 `.env`。`.bat` 和 `.cmd` 不在清單中，按兩下仍會執行。
安裝新的語言外掛後，下次啟動編輯器時清單就會更新。

這也只影響目前的 Windows 帳號。移動可攜版後，從新位置啟動一次即可。電腦上有好幾份時，維持已經列出的那一份；想換成另一份，就在那一份裡勾選。
刪除程式前，取消勾選並套用。從原始碼執行，或設定了 `JEDITOR_CONFIG_DIR` 時，編輯器不會自己加入。

### 在 Windows 11 第一層選單測試

Windows x64 可攜版的 `Explorer` 資料夾隨附[未簽署的測試套件](https://learn.microsoft.com/en-us/windows/msix/package/unsigned-package)。安裝需要系統管理員權限，可能影響其他帳號。請先確認套件來源可信，並只在測試機上安裝。使用傳統右鍵選單可略過這一步。

解壓縮完整 ZIP，從預計使用的資料夾啟動編輯器。勾選上述選項後按 **套用** 或 **確定**，編輯器會先註冊傳統右鍵選單。若目前帳號尚未安裝擴充套件，編輯器會自動啟動安裝。Windows 要求授權時，請確認使用同一帳號。

取消授權或安裝失敗時，仍可從 **顯示更多選項** 開啟檔案。若要重試，可取消勾選並套用，再重新勾選並套用，也可以用系統管理員身分執行 `Explorer\Install.cmd`。

取消勾選並套用會停用兩層選單。套件會保留，下次啟用時不必重裝。若要移除目前帳號的套件，按兩下 `Explorer\Uninstall.cmd`，再按 `Y`。

## 從終端機開啟

| 指令 | 開啟什麼 |
| --- | --- |
| `JEditorNative.exe D:\work\project` | 一個專案 |
| `JEditorNative.exe "D:\work\退款 demo"` | 路徑有中文和空格的專案 |
| `JEditorNative.exe main.py:42` | 檔案的某一行 |
| `JEditorNative.exe --review` | 目前所在專案的[修改](review.md) |
| `JEditorNative.exe --review D:\work\project` | 指定專案的修改 |

專案已經開著時，接手檔案或審查要求的視窗會移到前面。若上層專案和子專案都開著，優先交給子專案。
原視窗若在接手前關閉，或超過兩秒沒有回應，這次指令可另開視窗。Linux 和 macOS 用該系統的執行指令，參數相同。

## Linux

封裝版需要 glibc 2.38 以上：Ubuntu 24.04、Debian 13、Fedora 39、以 Debian 13 為基礎的 Raspberry Pi OS，或更新的版本。較舊的系統請
[從原始碼建置](building.md#linux)。

```bash
tar -xzf JEditorNative-<版本>-linux-x64.tar.gz
JEditorNative/install.sh
```

`install.sh` 只替目前的使用者安裝，不需要 root：程式放在 `~/.local/opt/jeditor-native`，在 `~/.local/bin` 建立名為 `jeditor-native`
的連結，並加入應用程式選單。更新時，執行新版的同一個指令碼。也可以不安裝，直接在解壓縮的位置執行 `JEditorNative/JEditorNative`。

## macOS

1. 解壓縮，把 **JEditor Native.app** 移到 **應用程式**。
2. 這個 App 沒有經過 Apple 公證，所以 macOS 會擋下第一次啟動。先試著打開一次，再到 **系統設定 › 隱私權與安全性** 選擇 **強制打開**。

## 各系統的差別

| 功能 | Windows | Linux | macOS |
| --- | --- | --- | --- |
| 自帶 JavaScript 的筆記本元件（互動檢視） | 內附 | 內附 ¹ | 沒有 |
| 音訊與影片播放器 | 內附 | 內附 | 改開系統的播放器 |
| 網頁瀏覽器視窗 | 內附 | 內附 ¹ | 改開系統的瀏覽器 |

¹ 有些 Linux 系統不允許這兩個視窗啟動，Ubuntu 24.04 就是其中之一。這時瀏覽器會改開系統的瀏覽器；筆記本元件請選 **在瀏覽器中開啟**。
[原因和處理方式](troubleshooting.md#linux-上有視窗打不開)。

除非頁面另有說明，本指南的其他內容三種系統都適用。

## 選用的程式

編輯器單獨就能使用。裝了下列程式會多出一些功能：

| 程式 | 用途 | 取得方式 |
| --- | --- | --- |
| Python 3 | 執行、偵錯、主控台、筆記本 | 編輯器可以[幫你下載](first-project.md#2-選擇-python-直譯器) |
| `git` | **Git** 選單的所有功能 | [git-scm.com](https://git-scm.com/) |
| `debugpy`、`rope`、`coverage` | 偵錯、大部分的重構、涵蓋範圍 | 第一次用到時，編輯器會問你要不要安裝 |
| `pytest` | **測試** 視窗 | `pip install pytest` |
| `ruff` | 即時的風格檢查、格式化 | `pip install ruff`，或放在 `PATH` |
| `ipykernel`、`jupyter_client` | 執行筆記本儲存格 | `pip install ipykernel` |
| `psycopg` 3、`PyMySQL` | PostgreSQL、MySQL 與 MariaDB | `pip install "psycopg[binary]"`、`pip install PyMySQL` |
| `matplotlib` | **繪圖** 視窗 | `pip install matplotlib` |
| OpenSSH 用戶端 | 遠端主機與部署 | Windows（設定 › 系統 › 選用功能）、Linux 和 macOS 都有 |
| `docker` 或 `podman` | 容器與 Compose | Docker Desktop 或 Podman |
| `gh`、`glab` | Pull Request、Merge Request，以及 GitHub 或 GitLab 的議題 | GitHub CLI、GitLab CLI |
| `node` | 偵錯 JavaScript | [nodejs.org](https://nodejs.org/) |

Python 套件要裝在專案自己的直譯器裡，其他程式要在 `PATH` 上。

封裝版內附 Python 的語言伺服器 **ty**。其他語言的伺服器從 **設定 › 外掛** 安裝，外掛頁面會說明需要哪個程式。

## 更新與解除安裝

- **新版本**：編輯器每天向 GitHub 查一次最新版本的編號，有新版時顯示通知，不會自行下載或安裝。可以在 **設定 › 一般** 關閉，
  或隨時用 **說明 › 檢查更新…** 檢查。
- **更新**：關閉編輯器，換掉程式資料夾，或執行新版的 `install.sh`。設定會保留。
- **解除安裝**：刪除程式資料夾；在 Linux 上執行 `uninstall.sh`。要連設定一起移除，再刪除
  [設定資料夾](settings-file.md#設定放在哪裡)。
