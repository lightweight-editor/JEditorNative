---
title: 配色格式
parent: 繁體中文
nav_order: 23
---

# 配色與主題

**主題** 決定視窗、面板和清單的顏色。**配色** 決定編輯器的顏色：背景、裝訂邊和語法。兩者都在 **設定 › 外觀** 選擇，也可以用 ``Ctrl+` `` 的
快顯視窗切換，會立刻生效。

## 內建的主題與配色

| | |
| --- | --- |
| 主題 | Feather（預設）、Feather Light、Islands Dark、Dark、Darcula、High Contrast、Islands Light、Light、Paper。**與作業系統同步** 會跟隨系統的淺色或深色模式。 |
| 配色 | PyCharm 的 Islands Dark、Dark、Darcula、High Contrast、Light 和 IntelliJ Light；Monokai、GitHub Dark、GitHub Light 和 Solarized Light。**配合主題** 使用主題所屬的配色。 |
| 元件樣式 | Fusion（跟隨主題），以及你的系統提供的樣式 |

## 自己的配色

把檔案放進[設定資料夾](settings-file.md#設定放在哪裡)的 `colors` 資料夾，或在 **設定 › 外觀** 按 **匯入…**，它會把檔案複製過去。可以使用
兩種格式。

### IntelliJ／PyCharm 的 `.icls`

在 PyCharm 匯出配色（Settings › Editor › Color Scheme，按齒輪，選 Export、IntelliJ IDEA color scheme），再匯入檔案。
檔案沒有定義的值，取自 `parent_scheme` 指定的配色。會用到這些項目：

| 這裡 | 檔案裡 |
| --- | --- |
| 背景與文字 | `TEXT` 的 BACKGROUND 和 FOREGROUND |
| 目前行、選取的內容 | `CARET_ROW_COLOR`、`SELECTION_BACKGROUND` |
| 行號 | `LINE_NUMBERS_COLOR`、`LINE_NUMBER_ON_CARET_ROW_COLOR`、`GUTTER_BACKGROUND` |
| 括號、符合搜尋的文字 | `MATCHED_BRACE_ATTRIBUTES`、`SEARCH_RESULT_ATTRIBUTES` |
| 錯誤、警告、弱警告 | `ERRORS_ATTRIBUTES`、`WARNING_ATTRIBUTES`、`WEAK_WARNING_ATTRIBUTES`（EFFECT_COLOR） |
| 偵錯器、Git、主控台 | `EXECUTIONPOINT_ATTRIBUTES`、`ADDED/MODIFIED/DELETED_LINES_COLOR`、`CONSOLE_BACKGROUND_KEY` |
| 語法 | 先找 `PY.*`，再找 `DEFAULT_*` |

### JSON

```json
{
  "name": "My Scheme",
  "parent": "islands-dark",
  "colors": { "editorBackground": "#1b1c1f", "currentLine": "#232428" },
  "tokens": {
    "keyword": "#cf8e6d",
    "comment": { "foreground": "#7a7e85", "italic": true },
    "function": { "foreground": "#56a8f5", "bold": true }
  }
}
```

`parent` 是內建配色的代號或名稱，沒有寫的項目都取自它。`dark` 可以是 `true` 或 `false`；沒有寫就依背景的顏色判斷。

| 區段 | 名稱 |
| --- | --- |
| `colors` | `editorBackground`、`editorForeground`、`currentLine`、`selection`、`lineNumber`、`lineNumberCurrent`、`gutterBackground`、`matchingBracket`、`searchHit`、`errorUnderline`、`warningUnderline`、`infoUnderline`、`breakpoint`、`executionLine`、`vcsAdded`、`vcsModified`、`vcsDeleted`、`consoleBackground` |
| `tokens` | `keyword`、`string`、`escape`、`comment`、`number`、`function`、`function.builtin`、`decorator`、`constant`、`constant.builtin`、`type`、`property`、`operator`、`variable.builtin`、`variable`、`punctuation`、`parameter` |

`tokens` 的每個值是一個顏色，或含有 `foreground`、`background`、`bold` 和 `italic` 的物件。

## 主題

視窗的自訂主題由外掛提供，見外掛格式的[配色與主題](plugins.md#配色與主題)。

## 大小

- **設定 › 外觀** 的 **介面縮放：**（自動，或 100 % 到 200 %）在下次啟動時生效。環境變數 `QT_SCALE_FACTOR` 優先。
- `Alt+Shift+=`、`Alt+Shift+-` 和 `Alt+Shift+0` 立刻變更整個介面的大小。
- `Alt+Shift+.`、`Alt+Shift+,` 和 `Ctrl`＋滑鼠滾輪變更編輯器、終端機和偵錯主控台的字型大小，直到關閉編輯器為止。
