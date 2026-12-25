---
title: Comparison with VS Code and PyCharm
parent: Reference
nav_order: 7
---

# Comparison with VS Code and PyCharm

This page answers one question: what does it cost to open an editor only to look at what an agent changed? It compares time and memory
for that task. It does not compare features, and it says where JEditor Native does worse.

## Results

| Editor | First difference on screen | One worktree open | Three worktrees open |
| --- | --- | --- | --- |
| **JEditor Native** | **1.1 s** | **72 MiB** | **211 MiB** |
| VS Code, AI features off | 1.8 s | 1,002 MiB | 1,896 MiB |
| VS Code, as installed | 2.7 s | 1,054 MiB | 1,997 MiB |
| VS Code with the Python extension | 2.8 s | 1,616 MiB | 3,536 MiB |
| PyCharm, without a Pro subscription | 3.9 s | 2,077 MiB | 2,005 MiB |

*Measured on 25 December 2026 on one computer: Windows 11, AMD Ryzen 5 240, 32 GB of memory. JEditor Native at commit `d1aba09`,
VS Code 1.151.1, PyCharm 2026.3.2. Times are the median of five launches, except for VS Code with the Python extension: one of its
five could not be read, so it is the median of four. Memory was measured once for each number of worktrees; PyCharm's figures varied by about 100 MiB between runs.*

## Where JEditor Native does worse

- **Further worktrees cost more than in PyCharm.** Two more worktrees added about 70 MiB each here. In PyCharm, which keeps all projects in one
  process, they added nothing that could be measured: its two figures differ by less than two runs of the same test do.
  Here three separate launches are three processes. A worktree that you open from **Git › Worktrees…** shares the process and adds
  about 10 MiB and its language server.
- **It knows less about your code.** PyCharm indexes the whole project and all installed packages, which is part of what its memory pays
  for. It finds more problems and has deeper support for frameworks. The [feature map](pycharm-feature-map.md) lists what is missing here.
- **It has far fewer extensions.** VS Code has an extension for almost every language and service. JEditor Native is made for Python and has
  a small set of plugins.
- **The Agents window was not part of it.** It has been open by default since then and adds 2 to 5 MiB.
- **It was measured by its own developers**, for the task that it is made for. Run the script yourself if a number matters to you.

## What was measured

The project is a copy of this editor's repository with three worktrees and 20 changed Python files in each. Every editor starts with new
settings of its own and has opened all three worktrees once before anything is measured, so its caches and indexes are filled.

- **First difference:** from starting the program until the changed line can be read on screen. A script takes pictures of the windows about 20
  times a second and reads them afterwards with the text recognition of Windows.
- **Memory:** the private memory of the editor and of every program it started, such as language servers, while the difference is open. Private
  memory is what the computer gets back when you close the editor.

The editors do not do exactly the same work before the difference shows:

| Editor | Command | What else it opens |
| --- | --- | --- |
| JEditor Native | `JEditorNative --review FOLDER` | The project and the list of all 20 changed files |
| VS Code | `code --new-window FOLDER --diff A B` | The project |
| PyCharm | `pycharm64 diff A B` | Nothing: only a window with the difference |

Settings that differ from a new installation:

- VS Code: telemetry, updates and the question whether you trust the folder are off.
- PyCharm: it does not open the preview of `README.md` by itself, because that starts a browser and needs several hundred MiB more.
  The process of the `diff` command, which only waits for its window to close, is not counted.
- PyCharm had no Python interpreter configured. With one it also indexes the installed packages.

## Measure it yourself

The script runs on Windows and needs a [built package](building.md):

```powershell
python exe\compare_editors.py --vscode C:\path\Code.exe --vscode-extensions C:\path\extensions --pycharm C:\path\bin\pycharm64.exe --output results.json
```

It starts and closes the editors many times and takes about an hour. Leave the computer alone while it runs. PyCharm keeps a few files, such as
ids and a background service, in folders that all JetBrains products of your account share, so it writes to those as well.
