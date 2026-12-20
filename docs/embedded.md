---
title: Embedded boards
nav_order: 10
---

# Embedded boards

JEditor Native works with small boards in three ways: develop on a **Raspberry Pi** (or any Linux board) over SSH,
program **MicroPython** microcontrollers such as the Raspberry Pi Pico or ESP32 over USB, or run the editor
**on a Raspberry Pi** itself.

## Raspberry Pi over SSH

Write the code on your computer and run it on the Pi. Everything goes through the OpenSSH client (`ssh`) on your
computer; see [Remote work](remote.md) for the general features.

1. On the Pi, enable SSH (`sudo raspi-config` › Interface Options) and make sure you can sign in with a key:
   `ssh pi@raspberrypi.local` from a terminal on your computer.
2. **Settings › Remote Interpreters › Add Raspberry Pi…** fills in a profile: `pi@raspberrypi.local`, port 22,
   `python3`, and a remote folder `/home/<user>/<project>`. Change the user or host name if yours differ.
3. **Test Connection** shows the board model, CPU architecture, Python version, whether `debugpy` is installed and
   whether the remote folder exists.
4. Use **Tools › Deployment** (upload on save) or **Tools › Remote Development** (open the Pi's project as a local
   mirror with a remote terminal and the language server running on the Pi).
5. **Run › Attach › Debug on Remote Host…** runs a file on the Pi under `debugpy` through the same SSH connection, with
   breakpoints mapped to your local copy. In a Remote Development project, plain **Debug** goes to the Pi. When
   `debugpy` is missing, the editor offers to install it there (`pip install --user debugpy`); on Raspberry Pi OS
   Bookworm, whose system Python is externally managed, it tells you to run `sudo apt install python3-debugpy`.
   Stopping ends the program and the debugger on the Pi.

**New Project › Project type › Raspberry Pi (GPIO)** starts a project with a `gpiozero` example (an LED that
blinks while a button is held), `requirements.txt` and a README with the wiring.

Debugging runs the copy that is already on the Pi, so save (and let upload on save finish) before you start it.

## MicroPython boards

**Tools › MicroPython** opens a tool window for Raspberry Pi Pico, Pico W, Pico 2, ESP32 and other MicroPython
boards connected over USB. It uses the official [mpremote](https://docs.micropython.org/en/latest/reference/mpremote.html)
tool, run with the project's interpreter; when it is missing the editor offers to install it (`pip install mpremote`).

- Choose the serial port (likely MicroPython boards are listed first; press **Refresh** after plugging one in).
- **Run** runs the current editor text on the board without saving it there; **Stop** interrupts it and soft-resets.
- **Upload File** copies the current file to the board's root; **Upload Project** copies the project's `.py` files,
  keeping folders (at most 200 files and 4 MiB, hidden folders, `__pycache__` and virtual environments skipped).
- The board's files appear in a tree: expand folders, **Download…** a file or **Delete** it after confirming.
- **Reset** restarts the board. **REPL** opens the board's interactive prompt in a Terminal tab; close it before
  using the other buttons, because it holds the serial port.

Name a file `main.py` and upload it to make it run whenever the board starts.

## Run the editor on a Raspberry Pi

JEditor Native builds on Linux x64 and ARM64, including **Raspberry Pi OS 64-bit** (a Pi 4 or 5 with 4 GB or more
is recommended; 32-bit systems are not supported). There is no packaged Linux build yet; build it from source:

```bash
sudo apt install build-essential ninja-build cmake git python3-dev python3-venv libssl-dev libgl1-mesa-dev \
    libxkbcommon-dev libxkbcommon-x11-0 libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
    libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libfontconfig1 libdbus-1-3 patchelf
git clone https://github.com/lightweight-editor/JEditorNative.git
cd JEditorNative
python3 -m venv .venv
.venv/bin/pip install -r requirements-dev.txt
```

It needs Qt 6.5 or newer and CMake 3.26 or newer. Raspberry Pi OS based on Debian Trixie has both
(`sudo apt install qt6-base-dev qt6-base-dev-tools qt6-image-formats-plugins qt6-wayland`). On Bookworm, whose Qt
and CMake are older, install them with pip:

```bash
.venv/bin/pip install aqtinstall cmake
.venv/bin/aqt install-qt linux_arm64 desktop 6.10.3 linux_gcc_arm64 -O ~/Qt -m qtimageformats
export JEDITOR_QT_DIR=~/Qt/6.10.3/gcc_arm64
```

Then build, test and run (`--parallel 2` keeps a 4 GB Pi from running out of memory):

```bash
cmake --preset linux
cmake --build --preset linux --parallel 2
ctest --preset linux
cmake --install build-linux
PYTHONPATH=src .venv/bin/python -m jeditor_native
```

On Linux the terminal runs your `$SHELL` (or `/bin/bash`) in a real pseudo-terminal, Python is found as
`.venv/bin/python` or `python3` on `PATH`, and settings live in `~/.config/JEditorNative/JEditorNative.ini`.
**Download Python** uses uv; otherwise install Python with `sudo apt install python3 python3-venv`.
