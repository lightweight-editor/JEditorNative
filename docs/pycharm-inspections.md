# PyCharm Python inspections and how JEditor Native covers them

繁中摘要：PyCharm Community 的 114 個 Python 檢查（取自 `JetBrains/intellij-community` 的
`python/**/resources` 註冊與 `PyPsiBundle.properties` 名稱，commit `a07a8c3`）在 JEditor Native 裡由
basedpyright（型別與語意）與 ruff（風格、未使用、命名等，以第二個語言伺服器即時執行，也用於 Inspect Code）提供。
下表列出每一項對應的規則；「—」表示目前沒有等效規則（114 項中有 22 項，多為 Python 2、筆記本、pandas 與套件需求檢查）。

PyCharm analyses Python itself. JEditor Native keeps the editor process small and leaves analysis to
two external tools that run as language servers and in **Code › Inspect Code**:

- **basedpyright** (`reportXxx` rules) for names, types, calls, classes and control flow.
- **ruff** (rule codes) for style, PEP 8, naming, unused code and common bug patterns. Some codes
  below are only enabled when selected in the project's ruff configuration (`select = [...]`);
  basedpyright rules follow its `typeCheckingMode`.

| PyCharm inspection | Group | Covered by |
| --- | --- | --- |
| Unresolved references | General | basedpyright `reportUndefinedVariable`, `reportAttributeAccessIssue`, `reportMissingImports`; ruff `F821` |
| Unused imports | Unused symbols | ruff `F401`; basedpyright `reportUnusedImport` |
| Unused local symbols | Unused symbols | ruff `F841`; basedpyright `reportUnusedVariable` |
| Unused parameter | Unused symbols | ruff `ARG001`–`ARG005` |
| Unused function | Unused symbols | basedpyright `reportUnusedFunction` (private functions) |
| Suspicious relative imports | General | ruff `TID252` |
| Unsatisfied package requirements | Packaging | — (Settings › Python Interpreter lists installed packages) |
| Dependency is not satisfied or outdated | Dependencies | — |
| Incompatible stub packages / Stub packages advertiser | Type hinting | basedpyright `reportMissingModuleSource`, `reportMissingTypeStubs` |
| '# type: ignore' without a code / Unknown code in an ignore comment | Type hinting | ruff `PGH003`; basedpyright `reportIgnoreCommentWithoutRule`, `reportUnnecessaryTypeIgnoreComment` |
| Series.to_list() is recommended / Truth value of a DataFrame is ambiguous | Pandas | ruff `PD011` (partly) / — |
| Redundant parentheses | Code style issues | ruff `UP034` |
| Redundant boolean variable check | Control flow issues | ruff `SIM210`, `SIM211`, `PLC1802` |
| Division by zero | General | — |
| Regex flag passed to a parameter that is not a flag | General | ruff `B034` |
| The default argument is mutable | General | ruff `B006` |
| Argument equal to the default parameter value | Code style issues | — |
| Assignments to 'for' loop or 'with' parameter | Assignment issues | ruff `PLW2901` |
| Missing 'await' in coroutine calls | Asynchronous code | basedpyright `reportUnusedCoroutine`; ruff `RUF006` |
| Instance attribute defined outside '__init__' | Class structure | basedpyright `reportUninitializedInstanceVariable` |
| Assignment can be replaced with augmented assignment | Assignment issues | ruff `PLR6104` |
| Overly broad 'except' clause | Exceptions | ruff `BLE001`, `E722` |
| Byte literal contains a non-ASCII character | General | basedpyright syntax error |
| Attempt to call a non-callable object | General | basedpyright `reportCallIssue` |
| String conversion without dunder method | General | — |
| Equality operators to compare with None | Code style issues | ruff `E711` |
| Invalid data class / stdlib dataclass / attrs / dataclass_transform | Data classes | basedpyright `reportGeneralTypeIssues`, `reportCallIssue` |
| Dictionary initialization can be a literal | Code style issues | ruff `C408`, `PIE800` |
| Dictionary contains duplicate keys | General | ruff `F601`; basedpyright |
| Unhashable values in dict keys and set elements | General | basedpyright `reportUnhashable` |
| Invalid usages of classes with '__slots__' | Class structure | basedpyright `reportAttributeAccessIssue` |
| Wrong order of 'except' clauses | Exceptions | basedpyright `reportUnusedExcept` |
| Final classes, methods and variables | Type hinting | basedpyright `reportGeneralTypeIssues` |
| Inheritance from disjoint bases | Type hinting | basedpyright `reportGeneralTypeIssues` |
| Invalid usage of ClassVar | Type hinting | basedpyright `reportGeneralTypeIssues` |
| Improper position of from __future__ import | General | ruff `F404` |
| Problematic / redundant / introspected lazy import | General | — (Python 3.15 lazy imports) |
| Global variable not defined at module level | General | ruff `PLW0601` |
| Inconsistent indentation | General | ruff `E101`, `W191`; syntax error |
| Inconsistent return statements | Control flow issues | ruff `RET503` |
| Incorrect docstring / Missing or empty docstring / Single quoted docstring | Docstrings | ruff `D417`, `D100`–`D107`, `D419`, `D300` |
| Docstring type does not match inferred type | Docstrings | — |
| Invalid named tuple definition | Type hinting | basedpyright `reportGeneralTypeIssues` |
| Incorrect call arguments | General | basedpyright `reportCallIssue`, `reportArgumentType` |
| Redeclared names without usages | General | ruff `F811`; basedpyright `reportRedeclaration` |
| Redeclared type alias | Type hinting | basedpyright `reportRedeclaration` |
| Global variable redeclaration in notebook | Notebooks | — (no notebooks) |
| Improper first parameter of a method | Class structure | ruff `N804`, `N805`; basedpyright `reportSelfClsParameterName` |
| Unreachable code | Control flow issues | basedpyright `reportUnreachable` |
| Reassigning the first argument of a method | Assignment issues | ruff `PLW0642` |
| Errors in string formatting operations | General | ruff `F501`–`F509`, `F521`–`F525`, `PLE1300`–`PLE1310` |
| Incompatible signatures of overridden methods | Inheritance | basedpyright `reportIncompatibleMethodOverride` |
| Incompatible '__new__' and '__init__' | Inheritance | basedpyright `reportInconsistentConstructor` |
| Redundant semicolon | Code style issues | ruff `E703` |
| __init__ returns a value | Class structure | ruff `PLE0101`; basedpyright |
| Classic style class / Old-style class / Class has no __init__ | Python 2 | — (Python 2 only) |
| Exceptions not inheriting from Exception | Exceptions | basedpyright `reportGeneralTypeIssues` |
| Unbound local variables | Control flow issues | basedpyright `reportPossiblyUnbound`, `reportUnboundVariable` |
| Statement has no effect | Control flow issues | ruff `B018`; basedpyright `reportUnusedExpression` |
| Wrong arguments to 'super' call | Inheritance | basedpyright `reportArgumentType` |
| File contains non-ASCII character | General | ruff `PLC2401` (identifiers) |
| Tuple item assignment | Assignment issues | basedpyright `reportIndexIssue` |
| Incorrect access to properties / property definition | Properties | basedpyright `reportAttributeAccessIssue`; ruff `PLR0206` |
| Problematic nesting of decorators | General | — |
| Code incompatible with specific Python versions | General | basedpyright (`pythonVersion`); ruff `UP` and target version |
| List initialization can be a literal | Code style issues | ruff `FURB113`, `C405`/`C406` family |
| Redundant backslash | Code style issues | — |
| Missing call to super '__init__' | Inheritance | ruff `PLW0231` |
| Function call can be replaced with set literal | Code style issues | ruff `C405` |
| Class-specific decorator outside the class | General | — |
| Incorrect type | Type hinting | basedpyright `reportArgumentType`, `reportAssignmentType`, `reportReturnType` and related rules |
| Deprecated function, class or module | General | basedpyright `reportDeprecated` |
| No encoding specified for file | General | — (Python 2 era) |
| Function calls that return nothing used as values | General | — |
| Type cast between unrelated / unnecessary cast | Type hinting | basedpyright `reportUnnecessaryCast` / — |
| Accessing a protected member | Class structure | ruff `SLF001`; basedpyright `reportPrivateUsage` |
| Method is not declared static | Class structure | ruff `PLR6301` |
| Shadowing names from outer scopes | General | — (pylint `redefined-outer-name`) |
| Invalid abstract class definition and usages | Class structure | basedpyright `reportAbstractUsage` |
| Missing type hinting for function definition | Type hinting | ruff `ANN001`–`ANN206` |
| Invalid overloads / @override / protocol / type hints / TypedDict / NewType / assert_type / variance / type parameter defaults / new-style generics | Type hinting | basedpyright `reportInconsistentOverload`, `reportGeneralTypeIssues`, `reportInvalidTypeForm`, `reportTypedDictNotRequiredAccess` and related rules |
| Too complex chained comparisons | Code style issues | ruff `PLR1716` |
| PEP 8 naming convention violation | Code style issues | ruff `N801`–`N818` |
| PEP 8 coding style violation | Code style issues | ruff `E`, `W` |
| Shadowing built-in names | General | ruff `A001`–`A005` |
| Invalid enum definition and usages | Class structure | basedpyright `reportGeneralTypeIssues` |
| Invalid escape sequence | General | ruff `W605` |
| Invalid pattern in pattern matching | General | basedpyright syntax and type checks |
| Comparison that is always True or False | Control flow issues | basedpyright `reportUnnecessaryComparison` |
| Coroutine objects in boolean context | Asynchronous code | basedpyright `reportUnnecessaryComparison`; ruff `RUF006` family |
| reST role is not defined | reST | — |

Not covered (marked —): 22 of the 114 inspections, mostly Python 2, notebooks, Python 3.15 lazy imports,
pandas-specific and package-requirement checks. Quick fixes for the covered ones come from the servers' code actions (`Alt+Enter`).
