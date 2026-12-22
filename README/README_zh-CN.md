# JEditor Native

用 C++（Qt 6 Widgets）编写的轻量 Python IDE：具备 PyCharm 日常会用到的操作，内存与 CPU 只占一小部分。
编辑器本身是 C++ 扩展模块（`_core`），由一层很薄的 Python 启动，Nuitka 从这一层构建出可执行文件。

[English](../README.md) · [繁體中文](README_zh-TW.md)

**[使用指南](https://lightweight-editor.github.io/JEditorNative/)**（英文，另有[繁體中文版](https://lightweight-editor.github.io/JEditorNative/zh-TW/)）：
安装、第一个项目、编辑、导航、重构、运行与调试、Git、工具、远程工作、Code With Me、AI 助手、自定义、快捷键速查与故障排除。
源文件在 [`docs/`](../docs/index.md)。

## 下载

Windows 10、11（x64）：从 **[最新的发行版本](https://github.com/lightweight-editor/JEditorNative/releases/latest)** 下载
`JEditorNative-<版本>-windows-x64.zip`，解压到任意位置后运行 `JEditorNative.exe`，无需安装 Python、Visual Studio 或 Qt。
每次推送到 `main`、构建与所有测试通过后，都会发布新版本。

## 为什么

在 Windows 11（1920×1080、100% 缩放）上测量，各编辑器打开同一个含中文注释的 Python 文件，启动后约 20 秒：

| | 编辑器工作集 | 编辑器私有内存 | 启动 CPU | 子进程 |
| --- | --- | --- | --- | --- |
| JEditor（PySide6） | 419 MB | 297 MB | 6.2 秒 | QtWebEngine，223 MB |
| JEditor Native（`python -m jeditor_native`） | 76 MB | 30 MB | 0.8 秒 | 语言服务器（可不装），约 150 MB |
| JEditor Native（Nuitka 可执行文件） | 80 MB | 32 MB | 0.7 秒 | 语言服务器（可不装），约 150 MB |

上表是旧版使用外部 Python 语言服务器的记录。当前版本的欢迎界面约使用 18 MB 私有内存。较重的部分都是需要时才启动的独立程序：
语言服务器、调试器、Jupyter 内核，以及下列辅助程序。

| 辅助程序 | 何时启动 | 让编辑器无需加载的库 |
| --- | --- | --- |
| `JEditorMcp` | 工具 › MCP 服务器 | QtNetwork |
| `JEditorShare` | 工具 › Code With Me | QtNetwork |
| `JEditorWidgets` | 在 Notebook 控件上点击“打开交互视图” | Qt WebEngine（磁盘上约 240 MB） |
| `JEditorMedia` | 打开音频或视频文件 | Qt Multimedia 与 FFmpeg（约 48 MB） |

Windows 发行版现已内置 **ty**，并为 JSON、JSONC、Markdown 内置 **JEditorDocs**，提供诊断、文档符号、折叠和基本补全。服务器按需启动。已安装对应插件和可执行文件时，JSON 与 Markdown 优先使用插件。
新配置默认使用 **Feather** 主题，左侧工具栏可以打开项目树、搜索、Git、问题、终端和设置。

## 功能

快捷键沿用 Windows 上的 PyCharm，并采用用户的按键映射（"Windows Proper Redo"：`Ctrl+Y` 为重做）。
每个快捷键都可以在“设置 › 按键映射”中修改。[docs/pycharm-feature-map.md](../docs/pycharm-feature-map.md)
逐一列出 PyCharm 默认按键映射的 398 个操作及各功能领域在 JEditor Native 中的对应。

按 `Ctrl+Shift+N` 或连按两次 `Shift`，输入 `src/main.py:12:3` 后按 `Enter` 跳到第 12 行第 3 列，按 `Shift+Enter` 则在右侧打开。
在 Python 函数上按 `Alt+Enter` 补齐注解后，请检查并修改 `object` 占位类型。为简单的导入添加别名时，会同步更新语言服务器在当前文件标出的引用。
使用 tox、Sphinx、Twisted 或 Nose 前，请先在所选的 Python 环境安装对应包。

按 `Alt+8` 管理运行和测试，`F10` 切换 C/C++ 头文件与源文件，`Ctrl+Alt+Q` 切换 Markdown 预览。在 HTML 空行输入 `ul>li.item*2` 后按 `Tab` 即可展开。

| 类别 | 内容 | 快捷键 |
| --- | --- | --- |
| 编辑 | Python 使用 Tree-sitter 高亮，20 种插件语言使用正则表达式高亮；智能缩进、括号与引号配对、智能 Home 与退格 | |
| | 拆分编辑器、面包屑、粘滞行、缩略图、嵌入提示、右边距与视觉参考线、缩进参考线、空白 | 视图 › 编辑器标签页、设置 › 编辑器 |
| | 移动语句／元素、补全当前语句、包围／解包、后缀模板、循环展开单词、拆分行、自动缩进行、块注释、匹配的括号、列选择模式 | `Ctrl+Shift+Up/Down`、`Ctrl+Alt+Shift+Left/Right`、`Ctrl+Shift+Enter`、`Ctrl+Alt+T`、`Ctrl+Shift+Delete`、`Alt+/`、`Ctrl+Enter`、`Ctrl+Alt+I`、`Ctrl+Shift+/`、`Ctrl+Shift+M`、`Alt+Shift+Insert` |
| | 使用行注释进行注释、复制行或所选内容、上移／下移行；开始新行（或在当前行之前） | `Ctrl+/`、`Ctrl+D`、`Alt+Shift+Up/Down`、`Shift+Enter`、`Ctrl+Alt+Enter` |
| | 多光标 | `Alt+J`、`Alt+Shift+J`、`Ctrl+Alt+Shift+J`、`Alt+Shift`＋单击 |
| | 代码折叠（Tree-sitter、LSP、缩进、`# region`） | `Ctrl+-` / `Ctrl+=`、`Ctrl+Shift+-` / `Ctrl+Shift+=`、`Ctrl+.`、`Ctrl+Alt+.` |
| | 扩展／缩小选择 | `Ctrl+W` / `Ctrl+Shift+W` |
| | 带占位符的实时模板 | `Tab`、`Ctrl+J` |
| | 文本工具：大小写、合并行、排序（含自然排序）、移除重复行、去除尾随空格、命名风格、Base64／URL／HTML／JSON、数字进制、按分隔符对齐、统计 | `Ctrl+Shift+U`、`Ctrl+Shift+J`、编辑 › 文本 |
| | 从历史记录粘贴、粘贴时缩进到插入符位置、宏、书签（编号与助记符）、本地历史记录、草稿文件 | `Ctrl+Shift+V`、`F11`、`Shift+F11`、`Ctrl+F11`、`Ctrl+Shift+0-9`、`Ctrl+Alt+Shift+Insert` |
| | 编码（UTF-8/16、Big5、GB18030、Shift_JIS…）、行分隔符、软换行、失去焦点时自动保存、外部更改时重新加载 | “文件”菜单、状态栏 |
| 代码智能（LSP） | 补全、快速文档、转到声明、查找用法、重命名、重新格式化代码（服务器、ruff、black、autopep8、yapf、插件格式化工具或内置 JSON，可选择保存时运行） | `Ctrl+Space`、`Ctrl+Q`、`Ctrl+B`、`Alt+F7`、`Shift+F6`、`Ctrl+Alt+L` |
| | 快速修复与 Python 意图操作（含函数类型注解和导入别名）、参数信息、突出显示用法、类型信息、快速定义、语言服务器与可选的 Ruff 实时诊断、下一个／上一个错误 | `Alt+Enter`、`Ctrl+P`、`Ctrl+Shift+F7`、`Ctrl+Shift+P`、`Ctrl+Shift+I`、`Alt+6`、`F2` / `Shift+F2` |
| 重构 | 重命名、更改签名、移动、复制、安全删除、提取方法、引入变量／常量／字段／形参、内联（rope）、同文件内上移或下移方法、将方法转换为函数、模块与单文件包互转、优化导入、生成（重写／实现方法）、检查代码 | `Shift+F6`、`Ctrl+F6`、`F6`、`F5`、`Alt+Delete`、`Ctrl+Alt+M/V/C/F/P/N`、`Ctrl+Alt+O`、`Alt+Insert`、`Alt+Shift+I` |
| 导航 | 随处搜索、转到文件／类／符号／实现／类型声明／超方法／测试、文件结构、最近的文件与位置、切换器、查找操作、转到行、调用层次结构 | Double `Shift`、`Ctrl+Shift+N`、`Ctrl+N`、`Ctrl+Alt+Shift+N`、`Ctrl+Alt+B`、`Ctrl+Shift+B`、`Ctrl+U`、`Ctrl+Shift+T`、`Ctrl+F12`、`Ctrl+E`、`Ctrl+Shift+E`、`Ctrl+Tab`、`Ctrl+Shift+A`、`Ctrl+G`、`Ctrl+Alt+H` |
| | 后退／前进、上一个编辑位置、下一个／上一个方法、选择位置、复制路径/引用、复制绝对路径 | `Ctrl+Alt+Left/Right`、`Ctrl+Shift+Backspace`、`Alt+Up/Down`、`Alt+F1`、`Ctrl+Alt+Shift+C`、`Ctrl+Shift+C` |
| 搜索 | 文件内查找／替换（在所选内容中、历史记录），在后台线程中在文件中查找与替换，可指定范围与文件掩码 | `Ctrl+F` / `Ctrl+R`、`Ctrl+Shift+F` / `Ctrl+Shift+R`、`Ctrl+F3` |
| 运行 | 运行配置（脚本、模块、pytest、unittest、doctest、tox、Sphinx、Twisted Trial、Nose、指定解释器的 Shell 脚本；参数、环境变量、`.env`），自动导入 PyCharm 的配置；每个配置一个标签页，支持 ANSI 颜色、进度条与输入；边栏中的运行标记；使用覆盖率运行 | `Shift+F10`、`Ctrl+Shift+F10`、`Alt+Shift+F10`、`Ctrl+F5`、`Ctrl+F2`、`Ctrl+Alt+F6` |
| | 在 Python 控制台中执行所选内容 | `Alt+Shift+E` |
| | 显示 matplotlib 图形的“绘图”工具窗口 | |
| 调试 | debugpy：断点（条件、命中次数、日志消息、临时断点）、查看断点、单步执行（含智能步入）、栈帧、变量、监视、计算表达式、异常断点、附加到 debugpy；用 Node.js 调试 JavaScript（“运行 › Node.js 解释器…”选择使用哪一个） | `Shift+F9`、`Ctrl+F8`、`Ctrl+Shift+F8`、`F7`/`F8`/`Shift+F8`、`Shift+F7`、`F9`、`Alt+F9`、`Alt+F8`、`Ctrl+Alt+F8`、`Alt+F10`、`Ctrl+Alt+F5` |
| 测试 | pytest 树：重新运行失败的测试、运行所选、跳转到失败处 | “运行”菜单、项目树 |
| 终端 | ConPTY 终端（PowerShell，或命令提示符、Git Bash、WSL… 可设为默认或只开一个标签页）、标签页、自动激活项目的 venv、中日韩文字输入；Python 控制台 | `Alt+F12`、`Ctrl+Shift+T` |
| Python | 相关 Python 符号和方法层次结构 | `Ctrl+Alt+Home`, `Ctrl+Shift+H` |
| 项目和 Git | 附加项目根目录、源代码和测试文件夹、排除规则、Git 更改列表和分块暂存 | `Ctrl+Alt+Shift+S`, `Alt+Shift+M`, `Ctrl+Space` |
| Git | 边栏更改标记、提交工具窗口、带图形的 Git 日志、VCS 操作弹出窗口、推送、更新项目、分支、回滚、Git Blame 注解、历史记录、储藏、优选、重置、从版本控制获取（克隆）、并排差异；推送新分支时询问推送到哪个远程 | `Ctrl+K`、`Alt+9`、``Alt+` ``、`Ctrl+Shift+K`、`Ctrl+T`、`` Ctrl+Shift+` ``、`Ctrl+Alt+A`、`Ctrl+Alt+Z` |
| 项目 | 欢迎屏幕、新建项目（`.venv` 可用 venv、uv、virtualenv 或 conda 创建，并执行 `git init`）、项目树：新建／重命名／删除（移到回收站）、已排除的目录、`.gitignore`、在终端或资源管理器中打开；每个项目独立的会话；在此窗口或新窗口中打开项目 | `Alt+1`、`Alt+0`、`Alt+7`、`Alt+2`、`Ctrl+Shift+F12`、`F12`、`Shift+F12`、`Ctrl+Alt+]` / `[` |
| Python | 每个项目独立的解释器、创建 `.venv`、安装／升级／卸载软件包（pip 或 uv，自动或自选）；找不到 Python 时可选择版本下载（uv、winget，或校验固定 SHA-256 的 python.org 安装程序；仅为当前用户安装，无需管理员权限） | 设置 › Python 解释器 |
| Markdown | 实时预览：仅编辑器、拆分或仅预览 | 标签页右上角的按钮 |
| Notebook | 新建或打开 nbformat 4 笔记本、编辑代码与 Markdown 单元格、在常驻的 Python 内核中运行单个或全部单元格；显示文本、PNG 与 DataFrame 等静态 HTML 输出，单元格中的 `input()` 会弹出输入框；ipywidgets（滑块、下拉菜单、按钮…）以原生控件显示 | 文件 › 新建 Jupyter 笔记本、`Ctrl+Enter`、`Shift+Enter` |
| 数据库 | SQLite、PostgreSQL 或 MySQL／MariaDB、独立的查询标签页、结构与数据预览、导出 CSV、实体关系图；写入前必须确认 | 工具 › 数据库、`Ctrl+Enter` |
| 服务与 Docker | 运行中的配置；Docker 或 Podman 容器按 Compose 项目分组（启动、停止、重启、日志）、Compose Up／Down、镜像、卷与网络 | `Alt+8` |
| 图表与视图 | UML 类图与模块导入图、Endpoints（Flask、FastAPI、Django 路由）、CSV 图表、JSONPath、性能分析（cProfile、yappi 或 pyinstrument）与基准测试 | `Ctrl+Alt+Shift+U`、视图 › 端点、工具、运行 › 分析性能 |
| 任务 | 打开文件的上下文、从 Jira、YouTrack、GitHub（`gh`）或 GitLab（`glab`）打开任务并按任务累计时间 | `Alt+Shift+N`、`Alt+Shift+S` / `L` / `X` |
| 远程 | SSH 与 Docker 解释器、远程主机（浏览、传输、运行）、保存时自动上传的部署、远程开发：把 SSH 主机上的项目镜像到本地打开并同步，附远程终端，Python 语言服务器在主机上运行 | 工具 › 远程主机、工具 › 部署、工具 › 远程开发 |
| 嵌入式开发板 | 通过 SSH 开发 Raspberry Pi（添加 Raspberry Pi 配置、测试连接、经 SSH 用 debugpy 在远程主机上调试、GPIO 项目模板）；用 mpremote 操作 Raspberry Pi Pico、ESP32 等 MicroPython 开发板（运行、上传、板上文件、重置、REPL）；编辑器本身也能在 Raspberry Pi OS 的 Linux ARM64 上构建 | 设置 › 远程解释器、运行 › 在远程主机上调试…、工具 › MicroPython |
| Code With Me | 在局域网共享当前标签页，对方用邀请码加入实时协同编辑；以 AES-256-GCM 加密 | 工具 › Code With Me |
| AI | 用 Claude API、OpenAI 兼容服务器（OpenAI、Ollama、LM Studio…）或你已登录的本地 CLI（`claude -p`、`codex exec`、`gemini -p`、`agy -p` 或自定义命令）讨论当前文件的 AI 助手、代理模式（Claude 读取、搜索并修改项目文件，每项修改都需你批准）、用 AI 补全当前行、供 Claude Code 等 AI 客户端使用的本地 MCP 服务器 | 工具 › AI 助手、`Alt+Shift+\`、工具 › MCP 服务器 |
| 离线补全 | 在本地补全当前行：从项目自身代码学习（n-gram 模型，最多约 25 MB）；用本地模型补全当前行：使用你在本机运行的 Ollama、llama.cpp 或 LM Studio | `Ctrl+Alt+\`、`Ctrl+Alt+Shift+\`、工具 › 设置本地模型 |
| 图片与影音 | 图片（PNG、JPEG、GIF、WebP、TIFF、SVG…）在标签页中查看并可缩放；音频与视频（MP3、WAV、FLAC、MP4、MKV、WebM…）在需要时才启动的独立播放器中播放 | 打开文件 |
| 学习 | 五节交互式课程，实际完成每一步才会继续 | 帮助 › 学习 IDE 功能 |
| 设置同步 | 把设置导出／导入为一个 JSON 文件、放在 Git 仓库（设置仓库），或像 JetBrains Settings Sync 一样每十分钟自动同步；会改变编辑器要运行的程序时先询问 | 文件 › 管理 IDE 设置 |
| 性能脚本 | 在真实窗口中执行脚本步骤（打开文件、输入、执行操作、等待后台任务），列出每一步的耗时与内存 | 帮助 › 运行性能脚本 |
| 外观 | 界面主题（默认 Feather、Islands Dark，另有 Dark、Darcula、High Contrast、Islands Light、Light、Paper、与操作系统同步）、编辑器配色方案（PyCharm 内置方案、Monokai、GitHub、Solarized；可导入 `.icls`）、Fusion 或 Windows 11 控件样式、UI 缩放、字体、放大缩小；所有尺寸都跟随 UI 字体 | `Alt+Shift+.` / `Alt+Shift+,`（编辑器）、`Alt+Shift+=` / `-` / `0`（IDE）、``Ctrl+` ``、`Ctrl+Alt+S` |
| 语言 | 内置 English、繁體中文、简体中文、日本語；插件可添加更多 | 设置 › 常规 |
| 插件 | [市场](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins)提供 82 个插件，包括 31 个编程语言插件、15 个覆盖 22 种内置语言标识符的服务器集成，以及 36 个框架、版本控制、格式化等工具。插件列出的服务器和工具需要另行安装。[插件格式](../docs/plugins.md) | 设置 › 插件 |
| EditorConfig | `.editorconfig` 的缩进、行分隔符、编码、行尾空白、结尾换行与行长度 | |

保存时保留原有的编码、BOM 与换行符，并以原子方式写入。

## 要求

- Windows 10 或 11，x64（提供打包版本）。Linux x64 与 ARM64（包括 Raspberry Pi OS 64 位）可从源代码构建：
  步骤见[嵌入式开发板](../docs/embedded.md)（`cmake --preset linux`）。
- 构建：Visual Studio 2026（MSVC 14.50）及其自带的 CMake、Qt 6.10 for MSVC 2022 x64、Python 3.11 ～ 3.14
- 首次打包会下载指定版本的 ty 并核对 SHA-256。从源码运行时可使用 basedpyright、pyright、pylsp 或 jedi-language-server。
- 其他语言请到“设置 → 插件 → 市场”安装集成插件，并将相应的服务器加入 `PATH`。
  [插件目录](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins)列出了依赖项。
  “设置 → 语言”中手动指定的服务器命令优先。
- 可选、位于 `PATH` 的程序：远程工作用 OpenSSH 客户端、Docker 页面用 `docker` 或 `podman`、打开任务用 `gh` 或 `glab`、
  JavaScript 调试用 `node`；AI 功能用 Windows 自带的 `curl.exe` 配合 `ant auth login` 或 `ANTHROPIC_API_KEY`，
  或已登录的 `claude`、`codex`、`gemini`、`agy` CLI。
- 可选，安装在项目的解释器中：调试用 `debugpy`、重构用 `rope`、“使用覆盖率运行”用 `coverage`（编辑器会
  提示安装这三个）、“测试”窗口用 `pytest`、“绘图”窗口用 `matplotlib`、MySQL 用 `PyMySQL`、
  对应的分析工具用 `yappi` 或 `pyinstrument`、选为格式化工具时用 `black`、`autopep8` 或 `yapf`；实时 PEP 8 等检查需要 venv 中或
  `PATH` 上有 `ruff`；Git 功能需要 `PATH` 上有 `git`。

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

在“设置”（`Ctrl+Alt+S`）中修改，保存在 `%APPDATA%\JEditorNative\JEditorNative.ini`。
用户插件（`plugins\`）、配色方案（`colors\`）与 `snippets.json` 也位于同一文件夹。

| 键 | 含义 |
| --- | --- |
| `lsp/<language id>` | 某语言的语言服务器命令，例如 `lsp/python=pylsp`。按引号规则拆分，绝不通过 shell 运行。 |
| `keymap/<Action>` | 某个菜单操作的快捷键，例如 `keymap/DeleteLine=Ctrl+Y`；留空表示取消绑定 |
| `run/interpreter` | 项目没有自己的解释器时默认使用的 Python |
| `terminal/shell` | 默认的终端命令；可在“设置 › 运行和终端”从检测到的 Shell 选择或自行输入，例如 `cmd.exe`（默认：`pwsh.exe -NoLogo`，缺少 pwsh 时使用 `powershell.exe -NoLogo`） |
| `format/<language id>` | 格式化工具：留空（自动）、`server`、`ruff`、`black`、`autopep8`、`yapf` 或 `plugin:<id>` |
| `python/packageManager` | `pip` 或 `uv`；留空自动选择 |
| `newProject/environmentTool` | `auto`、`venv`、`uv`、`virtualenv` 或 `conda`，新建项目与“创建 .venv”共用 |
| `assistant/backend`、`assistant/command/<id>` | AI 助手的后端（`api`、`claude`、`codex`、`gemini`、`agy`、`custom`）与各工具修改过的命令行 |
| `docker/engine` | `auto`、`docker` 或 `podman` |
| `profile/profiler` | “运行 › 分析性能”使用的分析工具：cProfile、yappi（实际时间或 CPU 时间）或 pyinstrument |
| `debug/nodeExecutable` | JavaScript 调试用的 Node.js；留空则使用项目以外 `PATH` 上的 `node` |
| `todo/words`、`todo/caseSensitive` | TODO 窗口要查找的词 |
| `ui/language` | `en`、`zh_TW`、`zh_CN`、`ja` 或插件提供的语言区域；留空则与系统相同 |
| `appearance/*`、`editor/*` | 主题、配色方案、控件样式、UI 缩放、字体、标签页上限、自动保存 |

导入或同步的设置若会改变编辑器要运行的程序（`lsp/*`、`linter/*`、`vcs/gitExecutable`、`terminal/shell`、
`debug/nodeExecutable`），一律先询问。

| 环境变量 | 含义 |
| --- | --- |
| `JEDITOR_CONFIG_DIR` | 改用此文件夹存放设置、插件与配色方案（便携安装、测试） |
| `JEDITOR_FONT_ENGINE=directwrite` | 改用 DirectWrite 而非默认的 GDI 字体引擎（例如需要彩色表情符号时）。屏幕上有中日韩文字时，GDI 约省 35 MB。 |
| `JEDITOR_EXIT_AFTER_MS`、`JEDITOR_SCREENSHOT` | 无人值守的冒烟测试：经过指定毫秒后退出，退出前可先保存一张窗口截图。不会写入会话。 |

## 目录结构

```
native/core     只用 QtCore：LSP／DAP 客户端、Git、ConPTY 终端模拟器、运行配置、插件、文本工具
native/syntax   Tree-sitter 与正则表达式高亮、大纲、折叠、选择范围
native/plugins  内置语言插件（嵌入）
native/i18n     内置翻译（嵌入）
native/ui       组件：编辑器、工具窗口、对话框、主题、主窗口
native/app      应用程序启动；main.cpp 是独立可执行文件；McpServer.cpp 与 ShareServer.cpp 构建 JEditorMcp 与
                JEditorShare 辅助程序，只有它们链接 QtNetwork
native/python   _core CPython 扩展模块（稳定 ABI，Python 3.11 起）
src/jeditor_native   很薄的 Python 启动层
exe/            Nuitka 构建、翻译字符串收集工具
tests/native    Qt Test 测试（CTest）· tests/python  pytest 测试
docs/           使用指南（GitHub Pages）与参考文档
```

各部分如何衔接见 [architecture.md](../architecture.md)。

## 文档网站

`docs/` 中的使用指南是使用 [just-the-docs](https://github.com/just-the-docs/just-the-docs) 主题（在 `docs/_config.yml`
中固定为 v0.12.0）的 Jekyll 网站。发布时，在仓库的 **Settings › Pages** 选择 **Deploy from a branch**，再选择 `main`
分支与 `/docs` 文件夹，之后每次推送到该分支 GitHub 都会重新构建网站。私有仓库使用 GitHub Pages 需要付费方案，且发布出去的
网站是公开的。

本地预览（需已安装 Ruby）：`gem install bundler jekyll github-pages`，再运行 `jekyll serve --source docs`，打开
`http://127.0.0.1:4000/`。

## 许可证

MIT
