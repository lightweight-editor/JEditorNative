---
title: Troubleshooting
nav_order: 14
---

# Troubleshooting

## No completion or diagnostics

- Look at the left end of the status bar: it names the running language server or says why none started.
- Python: choose an interpreter in **Settings › Python Interpreter**. In a source build, install a server in the
  project's venv, for example `pip install basedpyright`.
- Other languages: install the language's server plugin from **Settings › Plugins › Marketplace** and put the
  program it names on `PATH`, or set the command in **Settings › Languages**.
- A server that crashed is not restarted automatically; use **Run › Restart Language Servers**. **View › Tool Windows › Log**
  shows the servers' messages.

## Debugging does not start

The editor uses `debugpy` from the project's interpreter and offers to install it. If the project has no
interpreter, choose one in **Settings › Python Interpreter** first.

## Text looks blurry or emoji are missing

The default GDI font engine saves memory with CJK text. For colour emoji or DirectWrite rendering, set the
environment variable `JEDITOR_FONT_ENGINE=directwrite` and restart. Change the UI scale in
**Settings › Appearance** if text is too small on a high-DPI screen.

## A large file opens read-only

Files of 128 KiB or more open in a plain-text mode, and very large or very long-line files open read-only in pages.
Close other large tabs and reopen the file to edit it if there is room. The open-file limit is 50 MiB.

## Remote hosts, Deployment and Remote Development

- **"SSH failed"**: background connections use `BatchMode`, so they never ask for a password. Set up key
  authentication and accept the host key once, for example with **Tools › Remote Development › Open Remote
  Terminal** or `ssh user@host` in a terminal.
- **"Use POSIX Python 3"**: the remote command must be a Linux or macOS Python 3.
- **"Install the OpenSSH client"**: add Windows' OpenSSH client (Settings › System › Optional features), and make
  sure it is on `PATH` outside your project folder.
- **No code intelligence in a remote project**: install basedpyright, pyright or python-lsp-server on the host,
  in the project's `.venv` or on `PATH`.
- **A file was not synchronized**: files you changed locally since the last sync are kept and listed. Compare them,
  then delete or overwrite the local copy and synchronize again.

## Code With Me

- **Guests cannot connect**: allow `JEditorShare.exe` in the Windows Firewall prompt (private networks), make sure
  both computers are on the same network, and try another address from the host's invitation dialog by editing the
  address part of `jeshare:<address>:<port>:<key>`.
- **"The session key did not match"**: copy the whole invitation again; a new session has a new key.
- **"Out of sync"**: the session closes rather than risk a wrong document. Start a new session.

## AI Assistant

- **"Sign in with ant auth login…"**: run `ant auth login` in a terminal, or set `ANTHROPIC_API_KEY`, then restart.
- **"curl.exe was not found"**: `curl.exe` ships with Windows 10 and 11 in `C:\Windows\System32`; make sure that
  folder is on `PATH`.

## Reset everything

Close the editor and rename `%APPDATA%\JEditorNative` to keep a backup. The next start uses default settings.
To report a problem, open an issue on GitHub with the steps and, if relevant, the contents of **View › Tool Windows › Log**.
