---
title: Home
nav_order: 1
description: "JEditor Native: a lightweight workbench to review, debug and take over the Python code that AI writes"
permalink: /
---

# JEditor Native

JEditor Native is a lightweight workbench for the Python code that AI writes: review it, debug it and take over. When you
want to work by hand, it is a Python IDE with PyCharm's default shortcuts, tool windows and refactorings. The editor is
written in C++ with Qt 6 and uses little memory; language servers, debuggers and notebook kernels are separate programs
that start only when you need them.

[Install](install.md){: .btn .btn-primary }
[Shortcuts](shortcuts.md){: .btn }
[繁體中文](zh-TW/index.md){: .btn }

<a id="tour" href="https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/Tour/JEditor-Native-en.md"><img src="https://raw.githubusercontent.com/lightweight-editor/JEditorNative/main/Promo/Tour/JEditor-Native-en.jpg" alt="JEditor Native feature tour" width="100%"></a>

Why did a $50 order miss out on free shipping? Find the skipped test, inspect the order in the debugger and fix the rule. The tour ends with a refund bug that only appears when two tests run in a particular order.

[Read the tour step by step, with shortcuts](https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/Tour/JEditor-Native-en.md)

[Windows commands in English, 繁中 and 简中](https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/Commands/JEditor-Native-Commands-zh-TW.md)

## Start here

1. [Install](install.md) the editor on Windows, Linux or macOS.
2. [Open your first project](first-project.md), choose its Python, run it and debug it. This takes about ten minutes.
3. [Review what AI changed](review-ai-changes.md) when an agent has worked on it.
4. Read [The window](interface.md) to see where everything is.
5. Keep the [shortcut cheat sheet](shortcuts.md) nearby. If you come from PyCharm, your fingers already know it.

Prefer to learn by doing? **Help › Learn IDE Features** opens five short lessons inside the editor.

## Find a topic

| I want to… | Page |
| --- | --- |
| Type, select and reshape code faster | [Editing](editing.md) |
| Jump to files, symbols and usages, and search the project | [Navigation and search](navigation.md) |
| Complete, check, reformat and refactor code | [Code intelligence and refactoring](code-intelligence.md) |
| Run, debug, test, profile | [Run, debug and test](run-debug-test.md) |
| Check what an AI agent did, from its first change to your commit | [Review what AI changed](review-ai-changes.md) |
| Look up the keys and rules of the Review window | [Review changes](review.md) |
| Commit, branch, resolve conflicts, review pull requests | [Git](git.md) |
| Use the terminal, notebooks, databases, Docker or HTTP requests | [Tools](tools.md) |
| Work on a server over SSH or in a container | [Remote work](remote.md) |
| Program a Raspberry Pi, a Pico or an ESP32 | [Embedded boards](embedded.md) |
| Edit together, or ask an AI assistant | [Collaboration and AI](collaboration-ai.md) |
| Start with a checklist, project instructions or CI steps | [Import a workflow](workflow-import.md) |
| Hand off work, check replies and resume after an interruption | [Agent workflows](agent-workflows.md) |
| Verify a fix with a local program, a full test run or an ordered rerun | [Workflow checks](workflow-checks.md) |
| Give a client access to saved files or share a step with an agent | [Headless MCP](collaboration-ai.md#run-mcp-without-the-editor) · [Tool permissions](mcp-tools.md) · [Share a step](collaboration-ai.md#share-one-workflow-step) |
| Change themes, keys, language or plugins | [Customize](customize.md) |
| Fix something that does not work | [Troubleshooting](troubleshooting.md) |
| Build the editor or contribute | [Build from source](building.md) |
| Look up a setting, a PyCharm action or the plugin format | [Reference](reference.md) |

## How to read this guide

- **File › Settings…** means: open the **File** menu, then choose **Settings…**. The main menu is behind **☰** at the
  top left, or press `Alt`.
- You never have to remember a menu path. Press `Ctrl+Shift+A`, type part of the command's name and press `Enter`.
- Shortcuts are the Windows and Linux ones. On macOS, press `Cmd` where the guide says `Ctrl`.
