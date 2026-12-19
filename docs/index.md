---
title: Home
nav_order: 1
description: "JEditor Native: a lightweight Python IDE with PyCharm's everyday workflow"
permalink: /
---

# JEditor Native

JEditor Native is a lightweight Python IDE for Windows. It follows PyCharm's everyday workflow, including the
same default shortcuts, tool windows and refactorings, while using a fraction of the memory and CPU. The
editor is written in C++ with Qt 6, and the language servers, debugger and kernels start only when you need them.

[繁體中文版說明](zh-TW/index.md){: .btn .btn-primary }
[Install](install.md){: .btn }
[Shortcuts](shortcuts.md){: .btn }

![The editor with a Python project open](assets/images/editor-en.png)

## What you get

| Area | Highlights |
| --- | --- |
| Editing | Tree-sitter highlighting, multiple carets, live and postfix templates, folding, split editors, text tools, Local History |
| Code intelligence | Completion, quick documentation, go to declaration, find usages, rename, quick fixes and Python intentions (`Alt+Enter`) |
| Refactoring | Rename, Change Signature, Move, Safe Delete, Extract, Introduce, Inline, Pull Up / Push Down |
| Run, debug, test | Run configurations (PyCharm's are imported), debugpy debugger, pytest tree, coverage, profiler |
| Git | Commit window with changelists and hunk staging, log graph, branches, blame, stash, diff |
| Tools | Terminal, Python Console, Jupyter notebooks, SQLite / PostgreSQL / MySQL consoles, Docker or Podman, diagrams, charts, profilers |
| Remote | SSH and Docker interpreters, Deployment, Remote Development with a remote language server |
| Embedded boards | Raspberry Pi over SSH with remote debugging, MicroPython boards (Pico, ESP32), the editor on Raspberry Pi OS |
| Collaboration and AI | Code With Me on the LAN, AI Assistant and line completion with Claude or a local CLI (claude, codex, gemini, agy), a local MCP server |
| Customisation | Themes, colour schemes, keymap, four built-in languages, 80+ plugins |

## Where to start

1. [Install](install.md) the editor or build it from source.
2. [Open your first project](first-project.md) and choose its Python interpreter.
3. Learn the [editing](editing.md) and [navigation](navigation.md) basics, or open
   **Help › Learn IDE Features** for interactive lessons inside the editor.
4. Keep the [shortcut cheat sheet](shortcuts.md) nearby. Coming from PyCharm, your muscle memory works:
   the [PyCharm feature map](pycharm-feature-map.md) lists every default PyCharm action and what it does here.

## Why it is small

Measured on Windows 11 with the same Python file open, about 20 seconds after start:

| | Private memory | Start-up CPU |
| --- | --- | --- |
| JEditor (PySide6) | 297 MB | 6.2 s |
| JEditor Native | about 30 MB | 0.7 s |

Language servers, debuggers, kernels and other helpers are separate processes that start on demand. Helpers that
need the network, `JEditorMcp.exe` and `JEditorShare.exe`, start only when you turn the feature on, so the editor
itself never loads a network library.
