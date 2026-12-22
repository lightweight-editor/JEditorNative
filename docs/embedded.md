---
title: Embedded boards
nav_order: 12
---

# Embedded boards

- [Program a Raspberry Pi from your computer](#raspberry-pi-over-ssh)
- [Program a Pico, ESP32 or other MicroPython board](#micropython-boards)
- [Run the editor on a Raspberry Pi](#run-the-editor-on-a-raspberry-pi)

## Raspberry Pi over SSH

Write the code on your computer, and run and debug it on the Pi.

1. On the Pi, turn on SSH: `sudo raspi-config` › Interface Options. Make sure that `ssh pi@raspberrypi.local` signs in with
   a key, without a password.
2. In **Settings › Remote Interpreters**, choose **Add Raspberry Pi…**. The usual values are filled in; change the user and
   host name if yours differ.
3. **Test Connection** shows the model, the processor, the Python version and whether `debugpy` is installed.
4. Choose how the files get there: [Deployment](remote.md#deployment) for a project on your computer, or
   [Remote Development](remote.md#remote-development) for one on the Pi.
5. **Run › Attach › Debug on Remote Host…** debugs a file on the Pi with your local breakpoints.

If `debugpy` is missing, the editor offers to install it. Where the system's Python is managed by the operating system, it
tells you to run `sudo apt install python3-debugpy` instead.

The Pi runs the copy it already has, so save your changes first and wait for the upload.

**A project to start from:** in **New Project…**, set **Project type:** to **Raspberry Pi (GPIO)**. You get a `gpiozero` example
in which an LED blinks while a button is held, with the wiring in its README.

## MicroPython boards

Connect the board over USB and open **Tools › MicroPython**. It uses the official `mpremote` tool, which the editor offers
to install.

| Button | What it does |
| --- | --- |
| **Refresh** | Looks for boards again after you plug one in |
| **Run** | Runs the current file on the board without saving it there |
| **Stop** | Interrupts the program and restarts the interpreter |
| **Upload File** | Copies the current file to the board |
| **Upload Project** | Copies all `.py` files with their folders, up to 200 files and 4 MiB |
| **Reset** | Restarts the board |
| **REPL** | Opens the board's prompt in a terminal tab. Close it before you use the other buttons. |

**Board Files** shows what is on the board; you can download or delete files there. A file named `main.py` runs whenever the
board starts.

## Run the editor on a Raspberry Pi

A Raspberry Pi 4 or 5 with a 64-bit system and 4 GB of memory or more is recommended.

- **Raspberry Pi OS based on Debian 13 (Trixie)**: use the Linux ARM64 package; see [Install](install.md#linux).
- **Older releases**: [build from source](building.md#raspberry-pi-os-bookworm).

32-bit systems are not supported.
