# JEditor Native

在同一个 Python 编辑器里审查代理的修改、调试失败的测试，再接手修复。JEditor Native 会记住你看过的修改，即使代理已经提交也能继续审查。
支持 Windows、Linux 和 macOS，默认沿用 PyCharm 快捷键。

**[使用指南（英文）](https://lightweight-editor.github.io/JEditorNative/)** ·
[下载](https://github.com/lightweight-editor/JEditorNative/releases/latest) ·
[English](../README.md) · [繁體中文](README_zh-TW.md)

[![从免运费测试到跨工作树修复退款问题，JEditor Native 完整功能介绍](../Promo/Tour/JEditor-Native-zh-CN.jpg)](../Promo/Tour/JEditor-Native-zh-CN.md)

满 50 元免运费，为什么还收 5 元？跟着这笔订单审查修改、调试，再看如何从两棵工作树中选出修复退款问题所需的代码。

[逐段查看完整介绍与快捷键](../Promo/Tour/JEditor-Native-zh-CN.md)

[三语指令表与 Windows 快捷键](../Promo/Commands/JEditor-Native-Commands-zh-TW.md) · [操作示例](#操作示例) · [导入工作流程](#把清单变成工作流程) · [无头 MCP](#不打开编辑器也能连接-mcp)

## 下载

从 **[最新的发行版本](https://github.com/lightweight-editor/JEditorNative/releases/latest)** 下载适合你系统的文件。编辑器可以独立启动。要运行 Python 程序，请先在项目中选择解释器。

| 系统 | 文件 | 启动方式 |
| --- | --- | --- |
| Windows 10 或 11，x64 | `…-windows-x64.zip` | 解压后运行 `JEditorNative.exe` |
| Linux x64 | `…-linux-x64.tar.gz` | 解压后运行 `JEditorNative/install.sh` |
| Linux ARM64，Raspberry Pi 4 和 5 | `…-linux-arm64.tar.gz` | 同上 |
| macOS 15 及以上，Apple 芯片 | `…-macos-arm64.zip` | 把 App 移到“应用程序”。它没有经过公证，需要在“隐私与安全性”中允许一次。 |

Linux 安装包需要 glibc 2.38 或更高版本，例如 Ubuntu 24.04 或 Debian 13。详细步骤、可选的程序和各系统的差别见[安装](../docs/install.md)（英文）。

## 操作示例

工作流程和无头 MCP 示例使用 `v0.1.0.141` 之后加入的功能。可以[选用开发版或单独构建服务器](../docs/install.md#agent-workflows-and-headless-mcp)（英文）。

### 审查 Git 项目中的修改

打开有修改的项目，按 `Ctrl+Alt+Shift+K`。如果已将 `JEditorNative` 加入 PATH，也可以在项目目录中运行
`JEditorNative --review`。首次审查会将当前文件与最近一次提交进行比较。

1. 按 `H` 逐条查看提示，例如这次修改跳过了哪个测试。
2. 在需要评论的那一行按 `C`，输入“优惠券过期时会怎么处理？”，再按 `Ctrl+Enter` 保存。
3. 确认没问题后按 `M` 标为已读。编辑器会自动跳到下一处还没看过的修改。

[查看审查流程，将意见发给代理（英文）](../docs/review-ai-changes.md)

### 运行折扣计算，观察两次调用的区别

选择“新建项目…”，在“设置 › Python 解释器”中选择解释器，将以下代码保存为 `main.py`。

```python
def discount(amount, code):
    if code == "WELCOME10":
        return amount * 0.10
    return 0.0


print(discount(80, "WELCOME10"))
print(discount(80, "EXPIRED"))
```

按 `Ctrl+Shift+F10`，“运行”窗口会依次显示 `8.0` 和 `0.0`。点击 `if code` 这一行左侧的空白处设置断点，再按
`Ctrl+Shift+F9`。第一次暂停时，`code` 是 `"WELCOME10"`。按 `F9` 继续，第二次就会看到 `"EXPIRED"`。
首次调试时，编辑器可能会询问是否安装 `debugpy`。[第一个项目教程（英文）](../docs/first-project.md)

### 把清单变成工作流程

打开项目，选择**工具 › 代理工作流程… › 模板 › 导入…**。点击**粘贴文本…**，选择 **Markdown**，粘贴这两行。

```markdown
- [x] 核对退款币种
- [ ] 复查两位顾客先后交易的测试
```

1. 点击**选择可导入的项目**，保持勾选**按勾选顺序串联列表项目**，再点击**继续编辑**。
2. ID 填 `refund-check`，名称填“退款复查”，点击**核对定义**。
3. 确认有两个阶段。第二步会等待第一步完成，原有的 `[x]` 在本次运行中仍需重新确认。
   点击**使用此定义**并确认即可保存为个人模板，也可以取消并放弃草稿。

| 选择要导入的步骤 | 保存前核对顺序 |
| --- | --- |
| [![导入清单时并排显示选中的两项和原文](../docs/assets/images/workflow-import-zh-cn.png)](../docs/assets/images/workflow-import-zh-cn.png) | [![退款复查的两个手动步骤分为两个阶段](../docs/assets/images/workflow-preview-zh-cn.png)](../docs/assets/images/workflow-preview-zh-cn.png) |

预演不会更改项目文件、联系代理或运行命令。接下来可以结合[退款练习](#复现单独运行能通过一起运行却失败的测试)，
导入[单人复查](../plans/agent-workflows/review.workflow.json)或[双人分工](../plans/agent-workflows/refund.workflow.yaml)。示例中的任务说明使用繁体中文。

### 不打开编辑器也能连接 MCP

先保存修改。将 `JEditorMcp` 加入 PATH 后，在信任的项目文件夹中运行以下命令。

```sh
JEditorMcp --headless --project . --access read
```

服务器会等待来自标准输入的 MCP 消息。也可以让客户端指定项目绝对路径并启动服务器，再调用 `list_files` 确认连接。
详见[客户端配置](../docs/collaboration-ai.md#run-mcp-without-the-editor)和[工具与权限](../docs/mcp-tools.md)（英文）。

### 复现单独运行能通过、一起运行却失败的测试

先安装 Git、Python 和 pytest。在 JEditor Native 源代码目录中运行以下命令，练习用的 `refund-practice` 文件夹必须尚未存在。

```sh
python exe/agent_rehearsal.py ../refund-practice
cd ../refund-practice/integration
python -m pytest -q test_order.py -k test_refund
python -m pytest -q test_order.py
```

单独运行退款测试会通过。运行整个文件时，第一个测试把另一位顾客的币种设为 JPY，退款测试就收到 JPY，预期的却是 TWD。
跟着[三棵工作树的练习（英文）](../docs/collaboration-ai.md#practice-with-three-worktrees)，从另外两棵工作树引入修复和回归测试。
整个练习都能在本地完成，无需启动代理。

## 能做什么

- **[审查 AI 的修改](../docs/review-ai-changes.md)**（英文）：按几个键就能看完上次审查之后的所有修改，已经提交的、从没打开过的文件也包括在内。
  跳过的测试、新增的依赖、没有测试运行过的新代码都会有提示。
- **同时与多个代理合作**：在独立的工作树中启动 Claude Code、Codex 或其他代理，看得到谁在工作、谁在等你、谁做完了，并把审查意见、失败的测试、
  问题或调试器的状态交给它。你可以[按顺序复现 pytest 失败](../docs/run-debug-test.md#reproduce-a-failure-in-order)、
  [分配工作并验收](../docs/collaboration-ai.md#split-a-handoff-and-check-the-combined-result)，再[将选中的改动带回编辑器](../docs/git.md#bring-selected-changes-into-the-editor)，每个文件可一次撤销。
  也可以[用三个工作树离线练习](../docs/collaboration-ai.md#practice-with-three-worktrees)，在交接前核对两份分工。
- **[沿用自己的工作流程](../docs/agent-workflows.md)**（英文），把清单、`SKILL.md` 或 `AGENTS.md` 中的指引和本地测试组合起来。
  [导入](../docs/workflow-import.md) JSON、受限 YAML、脚本或选中的 CI 步骤后，核对导入的内容并关联本地配置。
  中断后可从历史记录继续，最后由你验收。
- **看得到每个代理和它的花费**：无需设置就能找出这台电脑上运行中的代理，支持 Claude Code、Codex、Gemini CLI、Antigravity CLI、Copilot CLI、OpenCode
  等 20 多种。大部分都看得到 token 与估算花费，并可按模型、代理、项目或日期分组。
- **为每个项目设置 MCP 权限**，让代理查询语言服务器、运行测试或共用调试会话。
  也可以[分享一个流程步骤](../docs/collaboration-ai.md#share-one-workflow-step)（英文）让代理汇报进度。关闭分享窗口即可撤回，结果仍由你核对。
- **用 Git 提交**：并排比较、只提交或还原文件的一部分、变更列表、历史图、交互式 rebase、三方合并、搁置、子模块、GitHub 的 Pull Request 与
  GitLab 的 Merge Request。
- **运行与调试**：运行配置（可导入 PyCharm 的）、断点、监视、在代码中显示变量值、pytest 与 unittest、覆盖率与性能分析。能识别
  Django、Flask 和 FastAPI 项目。
- **询问 AI 助手**：对话和整行补全可用 Claude、Codex、Gemini 或本地模型，代理模式的每个修改都要你同意。
- **编辑**：补全、多光标、实时模板与后缀模板、折叠、拆分视图、缩略图、书签、本地历史记录。
- **看懂代码**：转到声明、查找用法、调用与类层次结构、类图、结构化搜索、实时错误提示。
- **重构**：重命名、更改签名、提取、内联、移动、安全删除等，动手前都有预览。
- **工具**：终端、Python 控制台、支持交互组件的 Jupyter 笔记本、数据库、HTTP 请求、Docker 与 Podman。
- **在别处工作**：SSH 主机和容器里的项目、在 Raspberry Pi 上调试、MicroPython 开发板。
- **协作**：在局域网内一起编辑文件。
- **自定义**：九种主题、PyCharm 的配色、任何快捷键、四种语言、80 多个插件。

| 审查 AI 的修改 | 调试，变量值显示在代码旁 |
| --- | --- |
| ![审查窗口提示有一个测试被跳过](../docs/assets/images/review-zh-cn.png) | ![调试器停在断点](../docs/assets/images/debug-zh-cn.png) |
| **比较差异并提交** | **九种主题** |
| ![文件与上次提交的内容比较](../docs/assets/images/commit-zh-cn.png) | ![使用 Feather Light 主题的编辑器](../docs/assets/images/light-zh-cn.png) |

用过 PyCharm？[功能对照表](../docs/pycharm-feature-map.md)（英文）说明哪些相同、哪些不同、哪些没有。

## 为什么

代码大多由 AI 编写时，打开编辑器是为了看，不是为了整天打字，所以应该几乎没有负担。下表是从启动程序到看见第一个差异的时间，以及私有内存；
内存包含编辑器启动的所有程序，例如语言服务器：

| | 看到第一个差异 | 一个工作树 | 三个工作树 |
| --- | --- | --- | --- |
| **JEditor Native** | **1.1 秒** | **72 MiB** | **211 MiB** |
| VS Code，安装后的默认状态 | 2.7 秒 | 1,054 MiB | 1,997 MiB |
| VS Code，加上 Python 扩展 | 2.8 秒 | 1,616 MiB | 3,536 MiB |
| PyCharm，没有订阅 Pro | 3.9 秒 | 2,077 MiB | 2,005 MiB |

*Windows 11，2026 年 12 月，最多启动五次的中位数。其他编辑器用这些内存多做了一些事：PyCharm 会为整个项目建立索引，VS Code 的扩展多很多。
测量方法、脚本，以及 JEditor Native 比较差的地方，见[比较](../docs/comparison.md)（英文）。*

编辑器用 C++ 和 Qt 6 Widgets 编写。较重的部分都是独立的程序，用到才启动，用完就结束：语言服务器、调试器、笔记本内核，以及这些辅助程序。

| 辅助程序 | 用途 | 让编辑器不必加载 |
| --- | --- | --- |
| `JEditorDocs` | JSON 和 Markdown | |
| `JEditorMcp`、`JEditorShare` | MCP 服务器；一起编辑 | Qt Network |
| `JEditorWidgets`、`JEditorBrowser` | 自带 JavaScript 的笔记本组件；网页浏览器 | Qt WebEngine，磁盘上约 240 MB |
| `JEditorMedia` | 音频和视频文件 | Qt Multimedia 和 FFmpeg，磁盘上约 48 MB |

## 文档

使用指南有[英文版](https://lightweight-editor.github.io/JEditorNative/)和[繁体中文版](https://lightweight-editor.github.io/JEditorNative/zh-TW/)，
源文件在 [`docs/`](../docs/index.md)。界面本身可以切换成简体中文。

| 目标 | 说明文档 |
| --- | --- |
| 入门 | [安装](../docs/install.md) · [第一个项目](../docs/first-project.md) · [窗口界面](../docs/interface.md) · [快捷键](../docs/shortcuts.md) |
| 写代码 | [编辑](../docs/editing.md) · [导航与搜索](../docs/navigation.md) · [代码智能](../docs/code-intelligence.md) |
| 运行与分享 | [运行、调试与测试](../docs/run-debug-test.md) · [Git](../docs/git.md) |
| 代理协作（英文） | [工作流程](../docs/agent-workflows.md) · [导入来源](../docs/workflow-import.md) · [本地检查](../docs/workflow-checks.md) · [共享步骤](../docs/collaboration-ai.md#share-one-workflow-step) · [MCP 工具](../docs/mcp-tools.md) |
| 更多功能 | [工具](../docs/tools.md) · [远程工作](../docs/remote.md) · [嵌入式开发板](../docs/embedded.md) · [协作与 AI](../docs/collaboration-ai.md) |
| 查资料 | [自定义](../docs/customize.md) · [设置文件](../docs/settings-file.md) · [插件格式](../docs/plugins.md) · [故障排除](../docs/troubleshooting.md) |

## 从源代码构建

在 Windows 上，需要 Visual Studio 2026、Qt 6.10 和 Python 3.11 或更高版本：

```powershell
uv venv --python 3.12 .venv
uv pip install --python .venv\Scripts\python.exe -r requirements-dev.txt
$env:JEDITOR_QT_DIR = "D:\Qt\6.10.3\msvc2022_64"     # Qt 的安装位置
cmake --preset windows
cmake --build --preset release
cmake --install build --config Release
$env:PYTHONPATH = "src"
.venv\Scripts\python.exe -m jeditor_native
```

[从源代码构建](../docs/building.md)（英文）说明 Linux、Raspberry Pi 和 macOS 的步骤、怎么安装 Qt、测试和制作安装包。
[architecture.md](../architecture.md) 说明各部分怎么组合。修改请提交到 `dev` 分支，也欢迎[报告问题](https://github.com/lightweight-editor/JEditorNative/issues)。

## 许可证

[MIT](../LICENSE)
