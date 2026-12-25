---
title: 和 VS Code、PyCharm 比較
parent: 繁體中文
nav_order: 24
---

# 和 VS Code、PyCharm 比較

這一頁只回答一個問題：開編輯器只是為了看代理改了什麼，要付出多少代價？比較的是做這件事的時間和記憶體，不是功能，也會說明 JEditor Native
在哪些地方比較差。

## 結果

| 編輯器 | 看到第一個差異 | 開一個工作樹 | 開三個工作樹 |
| --- | --- | --- | --- |
| **JEditor Native** | **1.1 秒** | **72 MiB** | **211 MiB** |
| VS Code，關閉 AI 功能 | 1.8 秒 | 1,002 MiB | 1,896 MiB |
| VS Code，安裝後的預設狀態 | 2.7 秒 | 1,054 MiB | 1,997 MiB |
| VS Code，加上 Python 擴充功能 | 2.8 秒 | 1,616 MiB | 3,536 MiB |
| PyCharm，沒有訂閱 Pro | 3.9 秒 | 2,077 MiB | 2,005 MiB |

*2026 年 12 月 25 日在同一台電腦上測量：Windows 11、AMD Ryzen 5 240、32 GB 記憶體。JEditor Native 為提交 `d1aba09`，VS Code 1.151.1，PyCharm
2026.3.2。時間是啟動五次的中位數，只有加上 Python 擴充功能的 VS Code 例外：五次裡有一次沒有讀到畫面，所以是四次的中位數。記憶體在每種工作樹數量各量
一次；PyCharm 的數字在重複測量時相差約 100 MiB。*

## JEditor Native 比較差的地方

- **多開工作樹的代價比 PyCharm 高。** 多開的兩個工作樹，這裡每個約 70 MiB。PyCharm 把所有專案放在同一個程序，多開的用量小到量不出來：它的兩個
  數字相差的幅度，比同一項測試重做一次的差別還小。
  在這裡，分別啟動三次就是三個程序；從 **Git › 工作樹…** 開啟的會共用程序，只多約 10 MiB 和它的語言伺服器。
- **對程式碼的了解比較少。** PyCharm 會為整個專案和所有已安裝的套件建立索引，記憶體有一部分就是花在這裡。它能找出更多問題，對框架的支援也
  更深入。這裡缺少的功能列在[功能對照表](pycharm-feature-map.md)。
- **擴充功能少很多。** VS Code 幾乎每種語言和服務都有擴充功能；JEditor Native 是為 Python 做的，只有少量外掛。
- **當時還沒有代理視窗。** 它後來預設打開，會多用 2–5 MiB。
- **這是開發者自己量的**，量的也是它專門要做的事。如果某個數字對你很重要，請自己執行一次腳本。

## 量了什麼

專案是這個編輯器的倉庫複本，有三個工作樹，每個各改了 20 個 Python 檔案。每個編輯器都用全新的設定，並在測量之前先開過全部三個工作樹一次，
快取和索引都已經建好。

- **第一個差異**：從啟動程式到畫面上讀得到修改的那一行。腳本每秒擷取視窗畫面約 20 次，事後再用 Windows 的文字辨識讀取。
- **記憶體**：差異開著的時候，編輯器和它啟動的所有程式（例如語言伺服器）的私有記憶體。私有記憶體就是關閉編輯器後電腦能收回的部分。

看到差異之前，各編輯器做的事並不完全相同：

| 編輯器 | 指令 | 同時開啟的內容 |
| --- | --- | --- |
| JEditor Native | `JEditorNative --review 資料夾` | 專案，以及全部 20 個修改過的檔案清單 |
| VS Code | `code --new-window 資料夾 --diff A B` | 專案 |
| PyCharm | `pycharm64 diff A B` | 沒有，只有顯示差異的視窗 |

和全新安裝不同的設定：

- VS Code：關閉遙測、更新，以及是否信任資料夾的詢問。
- PyCharm：不自動開啟 `README.md` 的預覽，因為那會啟動瀏覽器，多用好幾百 MiB。`diff` 指令的程序只是在等視窗關閉，沒有計入。
- PyCharm 沒有設定 Python 直譯器；設定之後還會為已安裝的套件建立索引。

## 自己量一次

腳本在 Windows 上執行，需要先[建置封裝版](building.md)：

```powershell
python exe\compare_editors.py --vscode C:\path\Code.exe --vscode-extensions C:\path\extensions --pycharm C:\path\bin\pycharm64.exe --output results.json
```

它會多次啟動並關閉這些編輯器，約需一小時，執行期間請不要使用電腦。PyCharm 有一些檔案（例如識別碼和背景服務）放在你帳號下所有 JetBrains
產品共用的資料夾，所以也會寫入那裡。
