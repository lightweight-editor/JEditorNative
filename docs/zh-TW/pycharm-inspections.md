---
title: Python 檢查
parent: 繁體中文
nav_order: 21
---

# Python 檢查

編輯器檢查 Python 程式碼的哪些地方、怎麼執行檢查，以及每一項對應到 PyCharm 的哪個檢查。

## 問題從哪裡來

| 來源 | 時機 | 需要 |
| --- | --- | --- |
| 語言伺服器 | 輸入時 | 封裝版內附 ty |
| 內建檢查，`JE001` 到 `JE025` | 執行檢查時 | Python 3 直譯器。25 項之中預設開啟 12 項。 |
| Ruff | 輸入時，以及執行檢查時 | 專案直譯器裡或 `PATH` 上的 `ruff` |
| basedpyright 或 Pyright | 執行檢查時 | 兩者之一，位置同上 |

## 執行檢查

| 指令 | 按鍵 | 檢查的內容 |
| --- | --- | --- |
| **程式碼 › 分析程式碼 › 檢查程式碼…** | `Alt+Shift+I` | 專案裡所有已儲存的檔案，使用每一種可用的工具 |
| **程式碼 › 分析程式碼 › 執行指定檢查…** | `Ctrl+Alt+Shift+I` | 用代碼或標題找出一條規則，檢查目前的檔案或整個專案。關閉的規則也可以執行。 |
| **程式碼 › 分析程式碼 › 設定目前檔案分析…** | `Ctrl+Alt+Shift+H` | 選擇目前檔案要用哪些內建規則。**儲存並檢查** 會記住選擇並檢查檔案。 |

結果在 **問題** 裡：選 **檢查結果**，再按兩下其中一項，就會跳到那一行或那個筆記本儲存格。**停止** 會取消檢查。這些指令絕不會修改你的檔案或專案的設定。

- **內建檢查** 只剖析檔案，並讀取已安裝套件的中繼資料。它們絕不會執行你的程式碼、啟動核心或連線到套件索引。
- **Ruff** 檢查編輯器裡的文字，不論有沒有儲存。檢查整個專案時，使用專案選擇的規則。
- **basedpyright 和 Pyright** 讀取已儲存的檔案和專案的設定檔。設定檔關閉的規則，或你的版本沒有的規則，不會有結果。

## 對照表

這份清單依照 PyCharm Community 的原始碼（commit `a07a8c3`），相關的檢查放在同一列，括號裡是 PyCharm 的英文名稱。各工具檢查的深度和提供的修正不同。
**選用** 表示預設關閉的內建檢查。

| PyCharm 的檢查 | 分組 | 對應的檢查 |
| --- | --- | --- |
| 無法解析的參考（Unresolved references） | 一般 | basedpyright `reportUndefinedVariable`、`reportAttributeAccessIssue`、`reportMissingImports`；Ruff `F821` |
| 未使用的匯入（Unused imports） | 未使用的符號 | Ruff `F401`；basedpyright `reportUnusedImport` |
| 未使用的區域符號（Unused local symbols） | 未使用的符號 | Ruff `F841`；basedpyright `reportUnusedVariable` |
| 未使用的參數（Unused parameter） | 未使用的符號 | Ruff `ARG001`–`ARG005` |
| 未使用的函式（Unused function） | 未使用的符號 | basedpyright `reportUnusedFunction`（私有函式） |
| 可疑的相對匯入（Suspicious relative imports） | 一般 | Ruff `TID252` |
| 套件需求未滿足（Unsatisfied package requirements） | 封裝 | `JE001` 找出本機沒有安裝的套件 |
| 相依套件未滿足或已過時（Dependency is not satisfied or outdated） | 相依套件 | `JE002` 用已安裝的數字版本比對宣告的限制條件 |
| 不相容的 stub 套件／建議安裝 stub 套件（Incompatible stub packages / Stub packages advertiser） | 型別提示 | basedpyright `reportMissingModuleSource`、`reportMissingTypeStubs` |
| `# type: ignore` 沒有寫代碼／忽略註解裡有未知的代碼（'# type: ignore' without a code / Unknown code in an ignore comment） | 型別提示 | Ruff `PGH003`；basedpyright `reportIgnoreCommentWithoutRule`、`reportUnnecessaryTypeIgnoreComment` |
| 建議使用 Series.to_list()／DataFrame 的布林值不明確（Series.to_list() is recommended / Truth value of a DataFrame is ambiguous） | Pandas | 選用的 `JE003` 建議把 `Series.tolist()` 換成 `.to_list()`。`JE004` 找出意義不明確的真假判斷，對象是從建構式、簡單的賦值、型別標註和常見的 CSV 讀取函式推斷出的 Series 與 DataFrame |
| 多餘的括號（Redundant parentheses） | 程式碼樣式 | Ruff `UP034` |
| 多餘的布林變數檢查（Redundant boolean variable check） | 控制流程 | Ruff `SIM210`、`SIM211`、`PLC1802` |
| 除以零（Division by zero） | 一般 | `JE005` 檢查 `/` 和 `//` 的除數是不是字面值零；`%` 則在已知左運算元是數字時檢查 |
| 把規則運算式旗標傳給不是旗標的參數（Regex flag passed to a parameter that is not a flag） | 一般 | Ruff `B034` |
| 預設引數是可變物件（The default argument is mutable） | 一般 | Ruff `B006` |
| 引數與預設值相同（Argument equal to the default parameter value） | 程式碼樣式 | 選用的 `JE006` 檢查呼叫檔案內的函式時傳入的字面值引數，該函式的預設值必須是已知的字面值 |
| 對 `for` 迴圈或 `with` 的變數重新賦值（Assignments to 'for' loop or 'with' parameter） | 賦值 | Ruff `PLW2901` |
| 呼叫協同程式時缺少 `await`（Missing 'await' in coroutine calls） | 非同步程式碼 | basedpyright `reportUnusedCoroutine`；Ruff `RUF006` |
| 實例屬性定義在 `__init__` 之外（Instance attribute defined outside `__init__`） | 類別結構 | basedpyright `reportUninitializedInstanceVariable` |
| 可以改用擴充賦值（Assignment can be replaced with augmented assignment） | 賦值 | Ruff `PLR6104` |
| `except` 子句的範圍太廣（Overly broad 'except' clause） | 例外狀況 | Ruff `BLE001`、`E722` |
| 位元組字面值含有非 ASCII 字元（Byte literal contains a non-ASCII character） | 一般 | basedpyright 的語法錯誤 |
| 呼叫無法呼叫的物件（Attempt to call a non-callable object） | 一般 | basedpyright `reportCallIssue` |
| 轉換為字串時缺少特殊方法（String conversion without dunder method） | 一般 | 選用的 `JE007` 檢查對檔案內的類別使用 `str()`、而該類別沒有父類別，也沒有 `__str__` 或 `__repr__` 的情況 |
| 用相等運算子和 None 比較（Equality operators to compare with None） | 程式碼樣式 | Ruff `E711` |
| 無效的資料類別／標準函式庫的 dataclass／attrs／dataclass_transform（Invalid data class / stdlib dataclass / attrs / dataclass_transform） | 資料類別 | basedpyright `reportGeneralTypeIssues`、`reportCallIssue` |
| 字典初始化可以改成字面值（Dictionary initialization can be a literal） | 程式碼樣式 | Ruff `C408`、`PIE800` |
| 字典含有重複的鍵（Dictionary contains duplicate keys） | 一般 | Ruff `F601`；basedpyright |
| 字典的鍵或集合的元素無法雜湊（Unhashable values in dict keys and set elements） | 一般 | basedpyright `reportUnhashable` |
| 有 `__slots__` 的類別用法無效（Invalid usages of classes with `__slots__`） | 類別結構 | basedpyright `reportAttributeAccessIssue` |
| `except` 子句的順序錯誤（Wrong order of 'except' clauses） | 例外狀況 | basedpyright `reportUnusedExcept` |
| 標為 final 的類別、方法和變數（Final classes, methods and variables） | 型別提示 | basedpyright `reportGeneralTypeIssues` |
| 繼承自互不相容的基底類別（Inheritance from disjoint bases） | 型別提示 | basedpyright `reportGeneralTypeIssues` |
| ClassVar 的用法無效（Invalid usage of ClassVar） | 型別提示 | basedpyright `reportGeneralTypeIssues` |
| `from __future__ import` 的位置不正確（Improper position of `from __future__ import`） | 一般 | Ruff `F404` |
| 有問題／多餘／被內省的延遲匯入（Problematic / redundant / introspected lazy import） | 一般 | `JE008` 標出巢狀、星號和 future 的延遲匯入。`JE009` 找出重複的繫結。選用的 `JE010` 檢查 `globals()`、`locals()` 和 `vars()` 裡以字面值進行的查詢 |
| 全域變數沒有在模組層級定義（Global variable not defined at module level） | 一般 | 選用的 `JE025` 用檔案內模組層級的繫結比對 `global` 宣告，之後才出現的定義也算 |
| 縮排不一致（Inconsistent indentation） | 一般 | Ruff `E101`、`W191`；語法錯誤 |
| `return` 陳述式不一致（Inconsistent return statements） | 控制流程 | Ruff `RET503` |
| Docstring 不正確／缺少或空白／使用單引號（Incorrect docstring / Missing or empty docstring / Single quoted docstring） | Docstring | Ruff `D417`、`D100`–`D107`、`D419`、`D300` |
| Docstring 的型別與推斷的型別不符（Docstring type does not match inferred type） | Docstring | `JE011` 用簡單的內建型別標註、預設值和回傳的字面值，比對 reST 的 `:type` 和 `:rtype` 欄位 |
| 無效的具名元組定義（Invalid named tuple definition） | 型別提示 | basedpyright `reportGeneralTypeIssues` |
| 呼叫的引數不正確（Incorrect call arguments） | 一般 | basedpyright `reportCallIssue`、`reportArgumentType` |
| 名稱未使用就重新宣告（Redeclared names without usages） | 一般 | Ruff `F811`；basedpyright `reportRedeclaration` |
| 重新宣告型別別名（Redeclared type alias） | 型別提示 | basedpyright `reportRedeclaration` |
| 在筆記本裡重新宣告全域變數（Global variable redeclaration in notebook） | 筆記本 | `JE012` 找出在已儲存的 Python 筆記本裡，不同儲存格重複賦值的全域名稱 |
| 方法的第一個參數不正確（Improper first parameter of a method） | 類別結構 | Ruff `N804`、`N805`；basedpyright `reportSelfClsParameterName` |
| 無法執行到的程式碼（Unreachable code） | 控制流程 | basedpyright `reportUnreachable` |
| 對方法的第一個引數重新賦值（Reassigning the first argument of a method） | 賦值 | Ruff `PLW0642` |
| 字串格式化錯誤（Errors in string formatting operations） | 一般 | Ruff `F501`–`F509`、`F521`–`F525`、`PLE1300`、`PLE1307`、`PLE1310` |
| 覆寫的方法簽章不相容（Incompatible signatures of overridden methods） | 繼承 | basedpyright `reportIncompatibleMethodOverride` |
| `__new__` 和 `__init__` 不相容（Incompatible `__new__` and `__init__`） | 繼承 | basedpyright `reportInconsistentConstructor` |
| 多餘的分號（Redundant semicolon） | 程式碼樣式 | Ruff `E703` |
| `__init__` 傳回了值（`__init__` returns a value） | 類別結構 | Ruff `PLE0101`；basedpyright |
| 傳統類別／舊式類別／類別沒有 `__init__`（Classic style class / Old-style class / Class has no `__init__`） | Python 2 | 選用的 `JE013` 標出沒有父類別清單的類別，`JE014` 標出檔案內的舊式子類別，`JE015` 檢查這類類別是否缺少 `__init__` |
| 例外類別沒有繼承 Exception（Exceptions not inheriting from Exception） | 例外狀況 | basedpyright `reportGeneralTypeIssues` |
| 可能未繫結的區域變數（Unbound local variables） | 控制流程 | basedpyright `reportPossiblyUnboundVariable`、`reportUnboundVariable` |
| 陳述式沒有作用（Statement has no effect） | 控制流程 | Ruff `B018`；basedpyright `reportUnusedExpression` |
| `super` 呼叫的引數錯誤（Wrong arguments to 'super' call） | 繼承 | basedpyright `reportArgumentType` |
| 檔案含有非 ASCII 字元（File contains non-ASCII character） | 一般 | Ruff `PLC2401`（識別字） |
| 對元組的項目賦值（Tuple item assignment） | 賦值 | basedpyright `reportIndexIssue` |
| Property 的存取或定義不正確（Incorrect access to properties / property definition） | Property | basedpyright `reportAttributeAccessIssue`；Ruff `PLR0206` |
| 裝飾器的巢狀組合有問題（Problematic nesting of decorators） | 一般 | `JE016` 找出 `@staticmethod`、`@classmethod` 和 `@property` 的組合 |
| 程式碼與特定 Python 版本不相容（Code incompatible with specific Python versions） | 一般 | basedpyright（`pythonVersion`）；Ruff `UP` 和目標版本 |
| 串列初始化可以改成字面值（List initialization can be a literal） | 程式碼樣式 | Ruff `FURB113` 標出連續的 append；能不能改成字面值要看前後的程式碼 |
| 多餘的反斜線（Redundant backslash） | 程式碼樣式 | `JE017` 找出括號內明確寫出的續行符號 |
| 沒有呼叫父類別的 `__init__`（Missing call to super `__init__`） | 繼承 | basedpyright `reportMissingSuperCall` |
| 函式呼叫可以改成集合字面值（Function call can be replaced with set literal） | 程式碼樣式 | Ruff `C405` |
| 在類別外使用類別專用的裝飾器（Class-specific decorator outside the class） | 一般 | 選用的 `JE018` 標出在類別外使用的 `@staticmethod`、`@classmethod` 和 `@property` |
| 型別不正確（Incorrect type） | 型別提示 | basedpyright `reportArgumentType`、`reportAssignmentType`、`reportReturnType` 和相關規則 |
| 已棄用的函式、類別或模組（Deprecated function, class or module） | 一般 | basedpyright `reportDeprecated` |
| 檔案沒有宣告編碼（No encoding specified for file） | 一般 | 選用的 `JE019` 檢查含有非 ASCII 字元、卻沒有 UTF-8 BOM 或開頭編碼宣告的原始碼 |
| 使用了沒有回傳值的函式結果（Function calls that return nothing used as values） | 一般 | `JE020` 找出使用檔案內函式的結果、而函式沒有任何回傳值的情況。有裝飾器的函式、stub、協同程式、產生器和會引發例外的函式會略過 |
| 無關型別之間的轉型／不必要的轉型（Type cast between unrelated / unnecessary cast） | 型別提示 | `JE021` 找出互不相容的內建型別之間的轉型。選用的 `JE022` 檢查多餘的轉型。basedpyright `reportInvalidCast`、`reportUnnecessaryCast` |
| 存取受保護的成員（Accessing a protected member） | 類別結構 | Ruff `SLF001`；basedpyright `reportPrivateUsage` |
| 方法沒有宣告為靜態方法（Method is not declared static） | 類別結構 | Ruff `PLR6301` |
| 名稱遮蔽外層作用域的名稱（Shadowing names from outer scopes） | 一般 | 選用的 `JE023` 用先前的定義比對函式參數和區域繫結 |
| 無效的抽象類別定義和用法（Invalid abstract class definition and usages） | 類別結構 | basedpyright `reportAbstractUsage` |
| 函式定義缺少型別標註（Missing type hinting for function definition） | 型別提示 | Ruff `ANN001`–`ANN003`、`ANN201`、`ANN202`、`ANN204`–`ANN206` |
| 無效的多載／@override／protocol／型別提示／TypedDict／NewType／assert_type／變異性／型別參數預設值／新式泛型（Invalid overloads / @override / protocol / type hints / TypedDict / NewType / assert_type / variance / type parameter defaults / new-style generics） | 型別提示 | basedpyright `reportInconsistentOverload`、`reportGeneralTypeIssues`、`reportInvalidTypeForm`、`reportTypedDictNotRequiredAccess` 和相關規則 |
| 過於複雜的鏈式比較（Too complex chained comparisons） | 程式碼樣式 | Ruff `PLR1716` |
| 違反 PEP 8 命名慣例（PEP 8 naming convention violation） | 程式碼樣式 | Ruff `N801`–`N818` |
| 違反 PEP 8 程式碼樣式（PEP 8 coding style violation） | 程式碼樣式 | Ruff `E`、`W` |
| 遮蔽內建名稱（Shadowing built-in names） | 一般 | Ruff `A001`–`A005` |
| 無效的列舉定義和用法（Invalid enum definition and usages） | 類別結構 | basedpyright `reportGeneralTypeIssues` |
| 無效的跳脫序列（Invalid escape sequence） | 一般 | Ruff `W605` |
| 模式比對（`match`）的模式無效（Invalid pattern in pattern matching） | 一般 | basedpyright 的語法和型別檢查 |
| 結果永遠是 True 或 False 的比較（Comparison that is always True or False） | 控制流程 | basedpyright `reportUnnecessaryComparison` |
| 在布林情境使用協同程式物件（Coroutine objects in boolean context） | 非同步程式碼 | basedpyright `reportUnnecessaryComparison`；Ruff `RUF006` 系列 |
| 未定義的 reST 角色（reST role is not defined） | reST | 選用的 `JE024` 檢查 `.rst`、`.rest` 和 Python docstring 裡的行內角色名稱，允許常見的角色和檔案內宣告的角色。有命名空間的角色會略過 |

## 範圍與限制

- Python 檢查適用於 `.py`、`.pyw` 和 `.pyi`。檢查程式使用 Python 的 AST 和 tokenizer，並依原始碼的順序判斷檔案內的名稱繫結。綜合運算（comprehension）、
  lambda 和不支援的語法等不確定的情況會略過。Python 2 的規則只適用於能夠剖析的程式碼。
  剖析器版本較舊時，延遲匯入會先改寫再檢查，並保留原本的 token。
- 相依套件的檢查讀取 `requirements*.txt`、`requirements/*.txt`，以及 `pyproject.toml` 裡以字面值寫出的 `[project].dependencies` 項目。
  它們用本機套件中繼資料裡的數字版本來比較，支援 `==`、`!=`、大小比較、相容版本（`~=`）和等式萬用字元。
  環境標記、直接網址、預先發行版、鎖定檔、解析器的行為，以及是否為最新發行版，都不在範圍內。
- 筆記本的檢查依文件順序，比較已儲存的 Python nbformat 4 儲存格裡最外層的賦值。Shell 和 magic 指令的行會略過。
  它無法推斷核心的狀態或執行的順序。
- 檢查專案時使用檔案索引，沒有索引時改在背景掃描，最多找 200,000 個檔案。內建的讀取程式接受 1 MiB 以內的 UTF-8 原始碼和 8 MiB 以內的筆記本。
  編輯器快照的上限是 1,048,576 個 UTF-16 碼元。每個處理程序最多輸出 12 MiB。一次檢查最多回報 3,000 項診斷。時間上限是單一檔案 30 秒、
  專案三分鐘。有輸入被略過、結果被截短或工具失敗時，**問題** 會顯示警告。其中一個工具失敗時，其他工具仍會回報結果。
