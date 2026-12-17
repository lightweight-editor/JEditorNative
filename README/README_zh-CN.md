# JEditor Native

用 C++（Qt 6 Widgets）编写的轻量 Python IDE：具备 PyCharm 日常会用到的操作，内存与 CPU 只占一小部分。
编辑器本身是 C++ 扩展模块（`_core`），由一层很薄的 Python 启动，Nuitka 从这一层构建出可执行文件。

[English](../README.md) · [繁體中文](README_zh-TW.md)

## 为什么

在 Windows 11（1920×1080、100% 缩放）上测量，各编辑器打开同一个含中文注释的 Python 文件，启动后约 20 秒：

| | 编辑器工作集 | 编辑器私有内存 | 启动 CPU | 子进程 |
| --- | --- | --- | --- | --- |
| JEditor（PySide6） | 419 MB | 297 MB | 6.2 秒 | QtWebEngine，223 MB |
| JEditor Native（`python -m jeditor_native`） | 72 MB | 27 MB | 0.8 秒 | 语言服务器（可不装），约 150 MB |
| JEditor Native（Nuitka 可执行文件） | 75 MB | 28 MB | 1.2 秒 | 语言服务器（可不装），约 150 MB |

Nuitka 构建的版本连同 Python 运行环境共 40 MB。启动之后，空闲时完全不占 CPU。代码智能来自另一个进程里的
语言服务器（默认 basedpyright），在小机器上可以完全不装。

## 功能

| 类别 | 内容 | 快捷键（PyCharm 默认） |
| --- | --- | --- |
| 编辑 | Tree-sitter 增量高亮、自动缩进与反缩进、括号与引号自动配对、智能 Home 与退格、括号匹配标示 | |
| | 注释／取消注释 | `Ctrl+/` |
| | 复制行或选区、删除行 | `Ctrl+D`、`Ctrl+Y` |
| | 上移／下移行 | `Alt+Shift+Up` / `Down` |
| 代码智能（LSP） | 输入时、输入 `.` 时与手动触发的补全 | `Ctrl+Space` |
| | 快速文档（鼠标悬停也会显示） | `Ctrl+Q` |
| | 转到声明（也可 `Ctrl`＋单击） | `Ctrl+B` |
| | 查找用法 | `Alt+F7` |
| | 重命名 | `Shift+F6` |
| | 重新格式化（由服务器提供，否则退回 `ruff format`） | `Ctrl+Alt+L` |
| | 问题面板：实时诊断与波浪下划线 | `Alt+6` |
| 导航 | 转到文件（模糊匹配） | `Ctrl+Shift+N` |
| | 文件结构 | `Ctrl+F12` |
| | 最近的文件 | `Ctrl+E` |
| | 查找操作 | `Ctrl+Shift+A` |
| | 转到行 | `Ctrl+G` |
| 搜索 | 文件内查找／替换（正则表达式、大小写、全字匹配） | `Ctrl+F` / `Ctrl+R` |
| | 在后台线程中于整个项目查找 | `Ctrl+Shift+F` |
| 运行 | 用项目的 `.venv`（或 PATH 上的 `python`）运行当前文件；点击回溯信息的行可跳到该处 | `Shift+F10`，停止 `Ctrl+F2` |
| 项目 | 项目树、标签页、恢复上次的会话、状态栏的内存指示 | `Alt+1` |

保存时保留原有的编码、BOM 与换行符，并以原子方式写入。

## 要求

- Windows 10 或 11，x64（其他平台尚未构建或测试）
- 构建：Visual Studio 2026（MSVC 14.50）及其自带的 CMake、Qt 6.10 for MSVC 2022 x64、Python 3.11 ～ 3.14
- 代码智能：一个 Python 语言服务器。依次尝试 `basedpyright-langserver`、`pyright-langserver`、`pylsp`、
  `jedi-language-server`，先在项目的 `.venv`、`venv` 或 `env`、启动用 Python 的 `Scripts` 中查找，再查找 `PATH`。

## 构建

```powershell
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # Qt 的安装位置
cmake --preset windows
cmake --build --preset release
ctest --preset release                                # C++ 测试
cmake --install build --config Release                # 把 _core.pyd 与 Qt 放进 src/jeditor_native
.venv\Scripts\python.exe -m pytest                    # Python 层的测试
```

Qt 可以不注册账号安装：`uvx --from aqtinstall aqt install-qt windows desktop 6.10.3 win64_msvc2022_64 -O D:\Qt
--archives qtbase qtsvg`。Tree-sitter 及其 Python 语法由 CMake 下载，以版本与 SHA-256 固定。

## 运行

```powershell
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native [文件夹或文件]
```

文件夹会作为项目打开。文件会在它所属的项目中打开：向上查找第一个含有 `.git`、`pyproject.toml`、`setup.py`、
`setup.cfg`、`.venv`、`.idea` 或 `requirements.txt` 的文件夹。没有参数时恢复上次的会话。
`build\native\Release\JEditorNative.exe` 是不经 Python 的同一个编辑器，供开发与测量使用。

## 可执行文件（Nuitka）

```powershell
.venv\Scripts\python.exe exe\build_nuitka.py            # 加 --skip-native 沿用已安装的模块
```

生成 `dist\launcher.dist\JEditorNative.exe`，旁边放着 C++ 模块、Qt 的 DLL、Windows 平台插件，以及稳定 ABI
模块所链接的 `python3.dll`。脚本最后会启动一次可执行文件，未正常退出即视为失败。

## 配置

配置文件位于 `%APPDATA%\JEditorNative\JEditorNative.ini`。

| 键 | 含义 |
| --- | --- |
| `lsp/<language id>` | 某语言的语言服务器命令，例如 `lsp/python=pylsp` 或 `lsp/rust=rust-analyzer`。按引号规则拆分，不经过 shell。 |
| `run/interpreter` | “运行”使用的 Python，取代项目的虚拟环境 |

| 环境变量 | 含义 |
| --- | --- |
| `JEDITOR_FONT_ENGINE=directwrite` | 改用 DirectWrite 而非默认的 GDI 字体引擎（例如需要彩色表情符号时）。屏幕上有中日韩文字时，GDI 约省 35 MB。 |
| `JEDITOR_EXIT_AFTER_MS`、`JEDITOR_SCREENSHOT` | 无人值守的冒烟测试：经过指定毫秒后退出，退出前可先保存一张窗口截图。不会写入会话。 |

## 目录结构

```
native/core     只用 QtCore：LSP 客户端与类型、JSON-RPC 分帧、文件索引、全项目搜索、模糊匹配
native/syntax   Tree-sitter：文档镜像、增量语法树、高亮查询、QSyntaxHighlighter
native/ui       组件：编辑器、LSP 集成、各面板、主窗口
native/app      应用程序启动；main.cpp 是独立可执行文件
native/python   _core CPython 扩展模块（稳定 ABI，Python 3.11 起）
src/jeditor_native   很薄的 Python 启动层
exe/            Nuitka 构建
tests/native    Qt Test 测试（CTest）· tests/python  pytest 测试
```

各部分如何衔接见 [architecture.md](../architecture.md)。

## 许可证

MIT
