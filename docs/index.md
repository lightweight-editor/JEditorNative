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

<video id="tour" controls playsinline preload="metadata" width="100%" poster="https://raw.githubusercontent.com/lightweight-editor/JEditorNative/main/Promo/Tour/JEditor-Native-en.jpg" aria-label="JEditor Native feature tour">
  <source src="https://raw.githubusercontent.com/lightweight-editor/JEditorNative/main/Promo/Tour/JEditor-Native-en.mp4" type="video/mp4">
</video>

<select aria-label="Jump to a chapter" onchange="document.getElementById('tour').currentTime = Number(this.value); this.selectedIndex = 0">
  <option disabled selected>Jump to a chapter</option>
  <option value="0">00:00 · Review and debug</option>
  <option value="48">00:48 · Work with agents</option>
  <option value="96">01:36 · Edit and navigate</option>
  <option value="144">02:24 · Refactor and test</option>
  <option value="192">03:12 · Git and data</option>
  <option value="240">04:00 · Tools and remote work</option>
  <option value="288">04:48 · Advanced tools</option>
  <option value="336">05:36 · Worktree rehearsal</option>
</select>

Why did a $50 order miss out on free shipping? Find the skipped test, inspect the order in the debugger and fix the rule. The tour ends with a refund bug that only appears when two tests run in a particular order.

6:24 · On-screen text and music · [Download MP4](https://raw.githubusercontent.com/lightweight-editor/JEditorNative/main/Promo/Tour/JEditor-Native-en.mp4) · [Timestamps and shortcuts](https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/Tour/JEditor-Native-en.md)

[Windows commands in English, 繁中 and 简中](https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/Commands/JEditor-Native-Commands-zh-TW.md) · [Watch offline](https://github.com/lightweight-editor/JEditorNative/blob/main/Promo/README.md)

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
| Change themes, keys, language or plugins | [Customize](customize.md) |
| Fix something that does not work | [Troubleshooting](troubleshooting.md) |
| Build the editor or contribute | [Build from source](building.md) |
| Look up a setting, a PyCharm action or the plugin format | [Reference](reference.md) |

## How to read this guide

- **File › Settings…** means: open the **File** menu, then choose **Settings…**. The main menu is behind **☰** at the
  top left, or press `Alt`.
- You never have to remember a menu path. Press `Ctrl+Shift+A`, type part of the command's name and press `Enter`.
- Shortcuts are the Windows and Linux ones. On macOS, press `Cmd` where the guide says `Ctrl`.
