# Python inspections

What the editor checks in Python code, how to run the checks, and which PyCharm inspection each one corresponds to.

## Where problems come from

| Source | When | Needs |
| --- | --- | --- |
| The language server | While you type | ty is included in the packages |
| Built-in checks, `JE001` to `JE025` | When you run an inspection | A Python 3 interpreter. 12 of the 25 are on by default. |
| Ruff | While you type, and when you run an inspection | `ruff` in the project's interpreter or on `PATH` |
| basedpyright or Pyright | When you run an inspection | Either program, in the same places |

## Run an inspection

| Command | Press | What it checks |
| --- | --- | --- |
| **Code › Analyze Code › Inspect Code…** | `Alt+Shift+I` | All saved files of the project, with every tool that is available |
| **Code › Analyze Code › Run Inspection…** | `Ctrl+Alt+Shift+I` | One rule, found by code or title, in the current file or the project. It also runs rules that are off. |
| **Code › Analyze Code › Configure Current File Analysis…** | `Ctrl+Alt+Shift+H` | Chooses the built-in rules for the current file. **Save and Inspect** keeps the choice and checks the file. |

The results are in **Problems**: choose **Inspection Results** and double-click one to go to its line or notebook cell. **Stop**
cancels a run. The commands never change your files or the project's configuration.

- **Built-in checks** only parse files and read the metadata of installed packages. They never run your code, start a kernel
  or contact a package index.
- **Ruff** checks the text in the editor, saved or not. Checking the whole project uses the rules that the project selected.
- **basedpyright and Pyright** read saved files and the project's configuration. A rule that the configuration turns off, or
  that your version does not have, gives no results.

## Coverage map

The list follows PyCharm Community's source (commit `a07a8c3`), with related inspections in one row. The tools differ in how deep
they look and in the fixes they offer. **Optional** marks a built-in check that is off by default.

| PyCharm inspection | Group | Corresponding checks |
| --- | --- | --- |
| Unresolved references | General | basedpyright `reportUndefinedVariable`, `reportAttributeAccessIssue`, `reportMissingImports`. Ruff `F821` |
| Unused imports | Unused symbols | Ruff `F401`. basedpyright `reportUnusedImport` |
| Unused local symbols | Unused symbols | Ruff `F841`. basedpyright `reportUnusedVariable` |
| Unused parameter | Unused symbols | Ruff `ARG001`–`ARG005` |
| Unused function | Unused symbols | basedpyright `reportUnusedFunction` (private functions) |
| Suspicious relative imports | General | Ruff `TID252` |
| Unsatisfied package requirements | Packaging | `JE001` finds missing local distributions |
| Dependency is not satisfied or outdated | Dependencies | `JE002` compares installed numeric versions against declared constraints |
| Incompatible stub packages / Stub packages advertiser | Type hinting | basedpyright `reportMissingModuleSource`, `reportMissingTypeStubs` |
| '# type: ignore' without a code / Unknown code in an ignore comment | Type hinting | Ruff `PGH003`. basedpyright `reportIgnoreCommentWithoutRule`, `reportUnnecessaryTypeIgnoreComment` |
| Series.to_list() is recommended / Truth value of a DataFrame is ambiguous | Pandas | Optional `JE003` suggests `.to_list()` for `Series.tolist()`. `JE004` detects ambiguous truth tests on inferred Series and DataFrames from constructors, simple assignments, annotations and common CSV readers |
| Redundant parentheses | Code style issues | Ruff `UP034` |
| Redundant boolean variable check | Control flow issues | Ruff `SIM210`, `SIM211`, `PLC1802` |
| Division by zero | General | `JE005` checks literal zero divisors for `/` and `//`, plus `%` with a known numeric left operand |
| Regex flag passed to a parameter that is not a flag | General | Ruff `B034` |
| The default argument is mutable | General | Ruff `B006` |
| Argument equal to the default parameter value | Code style issues | Optional `JE006` checks literal arguments to local functions with known literal defaults |
| Assignments to 'for' loop or 'with' parameter | Assignment issues | Ruff `PLW2901` |
| Missing 'await' in coroutine calls | Asynchronous code | basedpyright `reportUnusedCoroutine`. Ruff `RUF006` |
| Instance attribute defined outside `__init__` | Class structure | basedpyright `reportUninitializedInstanceVariable` |
| Assignment can be replaced with augmented assignment | Assignment issues | Ruff `PLR6104` |
| Overly broad 'except' clause | Exceptions | Ruff `BLE001`, `E722` |
| Byte literal contains a non-ASCII character | General | basedpyright syntax error |
| Attempt to call a non-callable object | General | basedpyright `reportCallIssue` |
| String conversion without dunder method | General | Optional `JE007` checks `str()` on local classes without bases, `__str__` or `__repr__` |
| Equality operators to compare with None | Code style issues | Ruff `E711` |
| Invalid data class / stdlib dataclass / attrs / dataclass_transform | Data classes | basedpyright `reportGeneralTypeIssues`, `reportCallIssue` |
| Dictionary initialization can be a literal | Code style issues | Ruff `C408`, `PIE800` |
| Dictionary contains duplicate keys | General | Ruff `F601`. basedpyright |
| Unhashable values in dict keys and set elements | General | basedpyright `reportUnhashable` |
| Invalid usages of classes with `__slots__` | Class structure | basedpyright `reportAttributeAccessIssue` |
| Wrong order of 'except' clauses | Exceptions | basedpyright `reportUnusedExcept` |
| Final classes, methods and variables | Type hinting | basedpyright `reportGeneralTypeIssues` |
| Inheritance from disjoint bases | Type hinting | basedpyright `reportGeneralTypeIssues` |
| Invalid usage of ClassVar | Type hinting | basedpyright `reportGeneralTypeIssues` |
| Improper position of `from __future__ import` | General | Ruff `F404` |
| Problematic / redundant / introspected lazy import | General | `JE008` flags nested, star and future lazy imports. `JE009` finds repeated bindings. Optional `JE010` checks literal lookups in `globals()`, `locals()` and `vars()` |
| Global variable not defined at module level | General | Optional `JE025` checks `global` declarations against local module bindings, including later definitions |
| Inconsistent indentation | General | Ruff `E101`, `W191`. syntax error |
| Inconsistent return statements | Control flow issues | Ruff `RET503` |
| Incorrect docstring / Missing or empty docstring / Single quoted docstring | Docstrings | Ruff `D417`, `D100`–`D107`, `D419`, `D300` |
| Docstring type does not match inferred type | Docstrings | `JE011` compares reST `:type` and `:rtype` fields to simple built-in annotations, defaults and literal returns |
| Invalid named tuple definition | Type hinting | basedpyright `reportGeneralTypeIssues` |
| Incorrect call arguments | General | basedpyright `reportCallIssue`, `reportArgumentType` |
| Redeclared names without usages | General | Ruff `F811`. basedpyright `reportRedeclaration` |
| Redeclared type alias | Type hinting | basedpyright `reportRedeclaration` |
| Global variable redeclaration in notebook | Notebooks | `JE012` finds repeated global assignments in separate saved Python notebook cells |
| Improper first parameter of a method | Class structure | Ruff `N804`, `N805`. basedpyright `reportSelfClsParameterName` |
| Unreachable code | Control flow issues | basedpyright `reportUnreachable` |
| Reassigning the first argument of a method | Assignment issues | Ruff `PLW0642` |
| Errors in string formatting operations | General | Ruff `F501`–`F509`, `F521`–`F525`, `PLE1300`, `PLE1307`, `PLE1310` |
| Incompatible signatures of overridden methods | Inheritance | basedpyright `reportIncompatibleMethodOverride` |
| Incompatible `__new__` and `__init__` | Inheritance | basedpyright `reportInconsistentConstructor` |
| Redundant semicolon | Code style issues | Ruff `E703` |
| `__init__` returns a value | Class structure | Ruff `PLE0101`. basedpyright |
| Classic style class / Old-style class / Class has no `__init__` | Python 2 | Optional `JE013` flags bare classes, `JE014` flags local old-style subclasses and `JE015` checks bare classes without `__init__` |
| Exceptions not inheriting from Exception | Exceptions | basedpyright `reportGeneralTypeIssues` |
| Unbound local variables | Control flow issues | basedpyright `reportPossiblyUnboundVariable`, `reportUnboundVariable` |
| Statement has no effect | Control flow issues | Ruff `B018`. basedpyright `reportUnusedExpression` |
| Wrong arguments to 'super' call | Inheritance | basedpyright `reportArgumentType` |
| File contains non-ASCII character | General | Ruff `PLC2401` (identifiers) |
| Tuple item assignment | Assignment issues | basedpyright `reportIndexIssue` |
| Incorrect access to properties / property definition | Properties | basedpyright `reportAttributeAccessIssue`. Ruff `PLR0206` |
| Problematic nesting of decorators | General | `JE016` detects combinations of `@staticmethod`, `@classmethod` and `@property` |
| Code incompatible with specific Python versions | General | basedpyright (`pythonVersion`). Ruff `UP` and target version |
| List initialization can be a literal | Code style issues | Ruff `FURB113` flags repeated appends. Literal conversion depends on context |
| Redundant backslash | Code style issues | `JE017` finds explicit line continuations inside brackets |
| Missing call to super `__init__` | Inheritance | basedpyright `reportMissingSuperCall` |
| Function call can be replaced with set literal | Code style issues | Ruff `C405` |
| Class-specific decorator outside the class | General | Optional `JE018` flags `@staticmethod`, `@classmethod` and `@property` used outside a class |
| Incorrect type | Type hinting | basedpyright `reportArgumentType`, `reportAssignmentType`, `reportReturnType` and related rules |
| Deprecated function, class or module | General | basedpyright `reportDeprecated` |
| No encoding specified for file | General | Optional `JE019` checks for non-ASCII source lacking a UTF-8 BOM or initial encoding cookie |
| Function calls that return nothing used as values | General | `JE020` detects use of a result from a local function with no value returns. Skips decorated functions, stubs, coroutines, generators and raises |
| Type cast between unrelated / unnecessary cast | Type hinting | `JE021` finds casts between disjoint built-in types. Optional `JE022` checks redundant casts. basedpyright `reportInvalidCast`, `reportUnnecessaryCast` |
| Accessing a protected member | Class structure | Ruff `SLF001`. basedpyright `reportPrivateUsage` |
| Method is not declared static | Class structure | Ruff `PLR6301` |
| Shadowing names from outer scopes | General | Optional `JE023` checks function parameters and local bindings against earlier definitions |
| Invalid abstract class definition and usages | Class structure | basedpyright `reportAbstractUsage` |
| Missing type hinting for function definition | Type hinting | Ruff `ANN001`–`ANN003`, `ANN201`, `ANN202`, `ANN204`–`ANN206` |
| Invalid overloads / @override / protocol / type hints / TypedDict / NewType / assert_type / variance / type parameter defaults / new-style generics | Type hinting | basedpyright `reportInconsistentOverload`, `reportGeneralTypeIssues`, `reportInvalidTypeForm`, `reportTypedDictNotRequiredAccess` and related rules |
| Too complex chained comparisons | Code style issues | Ruff `PLR1716` |
| PEP 8 naming convention violation | Code style issues | Ruff `N801`–`N818` |
| PEP 8 coding style violation | Code style issues | Ruff `E`, `W` |
| Shadowing built-in names | General | Ruff `A001`–`A005` |
| Invalid enum definition and usages | Class structure | basedpyright `reportGeneralTypeIssues` |
| Invalid escape sequence | General | Ruff `W605` |
| Invalid pattern in pattern matching | General | basedpyright syntax and type checks |
| Comparison that is always True or False | Control flow issues | basedpyright `reportUnnecessaryComparison` |
| Coroutine objects in boolean context | Asynchronous code | basedpyright `reportUnnecessaryComparison`. Ruff `RUF006` family |
| reST role is not defined | reST | Optional `JE024` checks inline role names in `.rst`, `.rest` and Python docstrings, allowing common roles and local declarations. Skips namespaced roles |

## Scope and limits

- Python checks cover `.py`, `.pyw` and `.pyi`. The helper uses Python's AST and tokenizer
  with local source-order bindings. It skips uncertain contexts such as comprehensions,
  lambdas and unsupported syntax. Python 2 rules flag patterns in parseable code.
  Lazy imports use a token-preserving rewrite for inspection on older parsers.
- Dependency checks read `requirements*.txt`, `requirements/*.txt` and literal
  `[project].dependencies` entries in `pyproject.toml`. They compare numeric releases in
  local distribution metadata using `==`, `!=`, inequalities, compatible releases (`~=`)
  and equality wildcards. Markers, direct URLs, prereleases, lock files, resolver behavior
  and checks for the latest published release are outside their scope.
- Notebook checks compare top-level assignments in saved Python nbformat 4 cells in document
  order. The helper skips shell and magic lines. It cannot infer kernel state or execution order.
- Project scans use the file index or a background fallback, with a 200,000-file discovery
  limit. The built-in reader accepts UTF-8 source up to 1 MiB and notebooks up to 8 MiB.
  Editor snapshots are capped at 1,048,576 UTF-16 units. Each process has a 12 MiB output
  budget. A run returns up to 3,000 diagnostics. The time limits are 30 seconds for a file
  and three minutes for a project. Problems shows warnings for skipped inputs, truncation
  and tool failures. Other tools can still return results when one fails.
