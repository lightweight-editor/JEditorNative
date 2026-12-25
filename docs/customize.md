---
title: Customize
nav_order: 15
---

# Customize

`Ctrl+Alt+S` opens **Settings**. The search box finds pages and the options inside them, so type what you are looking for.

![The editor in the Feather Light theme](assets/images/light-en.png)

## Themes and fonts

**Settings › Appearance** has the theme, the colours of the editor, the fonts and the size of the interface.

- **Themes**: Feather (the default), Feather Light, Islands Dark, Dark, Darcula, High Contrast, Islands Light, Light and
  Paper. **Sync with OS** follows the light or dark mode of your system.
- **Editor colours** can differ from the theme: PyCharm's own schemes, Monokai, GitHub and Solarized are included, and
  **Import…** adds a scheme exported from PyCharm (`.icls`). To write your own, see [Colour schemes](color-schemes.md).
- ``Ctrl+` `` switches the theme or the scheme from a popup, with a preview.
- `Alt+Shift+=` and `Alt+Shift+-` make the whole interface larger or smaller; `Alt+Shift+0` resets it. `Alt+Shift+.` and
  `Alt+Shift+,` do the same for the code only.
- **UI scale:** takes effect at the next start. The other settings apply at once.

## Shortcuts

**Settings › Keymap** lists every command. Select one, press the new shortcut and choose **Apply**.

- If another command already has the shortcut, the editor asks. **Remove** takes it from the other command. **Leave** keeps
  both, but then neither works while both commands are available.
- **Remove Shortcut** leaves the command without one, and **Reset to Default** restores PyCharm's.

## Language

English, 繁體中文, 简体中文 and 日本語 are built in, and plugins add others. Change the language in **Settings › General**; it
takes effect at the next start.

## Plugins

**Settings › Plugins** has two tabs: **Installed** and **Marketplace**. The
[marketplace](https://github.com/Jeffrey-Plugin-Repos/JEditorNative_Plugins) has more than 80 plugins:

- programming languages and their language servers, such as TypeScript, Rust, Go, C++ and Java;
- frameworks, such as Django, Flask, FastAPI, React, Vue and Angular;
- formatters, linters, version control systems and colour schemes.

A plugin's page names the program it needs; install that yourself. The marketplace needs `git`.

**TextMate** imports a TextMate grammar or bundle. To write a plugin, see [Plugin format](plugins.md).

## Notifications

A message appears at the bottom right when a push, an update, a package installation or a language server fails or
finishes. **View › Tool Windows › Notifications** keeps them all.

- **Settings › Notifications** chooses, for each kind of message, **Balloon**, **Tool window only** or **No popup**.
- **Settings › System Settings** turns on notifications from your system for when the editor is in the background, and an
  icon in the system tray.

## All settings pages

| Page | What is there |
| --- | --- |
| **General** | Language, where projects open, number of tabs, automatic saving |
| **Appearance** | Theme, colours, fonts, scale, main menu |
| **System Settings** | Tray icon, system notifications |
| **Notifications** | How each kind of message appears |
| **Keymap** | Shortcuts |
| **Editor** | What the editor shows, spelling, hints |
| **Code Style and Templates** | Indentation, soft wraps, what happens on save, the template for new Python files |
| **Version Control** | The Git program, how to update, the commit message margin |
| **Project Structure** | Extra folders; source, test and [excluded folders](troubleshooting.md#the-project-is-very-large) |
| **Python Interpreter** | The interpreter and its packages |
| **Remote Interpreters** | SSH hosts and containers |
| **Languages** | The language server and formatter for each language |
| **Database** | Connections |
| **Python Integrated Tools** | Test runner, docstring format |
| **Run and Terminal** | Terminal shell, plots, values while debugging |
| **Plugins** | Installed plugins, marketplace |

## Take your settings with you

**Once.** **File › Manage IDE Settings › Export Settings…** writes a JSON file, and
**File › Manage IDE Settings › Import Settings…** reads it on the other computer.

**Always.** Keep the settings in a Git repository:

1. Create a private repository and clone it on each computer.
2. Choose the clone in **File › Manage IDE Settings › Settings Repository…**.
3. Turn on **File › Manage IDE Settings › Sync Settings Automatically**.

The editor then syncs at start and every ten minutes. If both sides changed, this computer's settings win. You can also use
**File › Manage IDE Settings › Push Settings to Repository** and
**File › Manage IDE Settings › Pull Settings from Repository** by hand.

The file holds appearance, keys, editor and tool settings, templates and colour schemes. Projects, interpreters, database
connections and window positions stay on each computer. If new settings would change a program that the editor runs, such as
the terminal shell or a language server, it asks you first.
