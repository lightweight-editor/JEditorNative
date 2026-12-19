---
title: Remote work
nav_order: 10
---

# Remote work

Everything remote goes through the OpenSSH client (`ssh`) or the Docker CLI installed on your computer, found on
`PATH` outside the project. Background connections never ask for passwords: set up key authentication and accept
the host key once (for example with **Open Remote Terminal**, below, or `ssh user@host` in a terminal). The remote
side needs POSIX Python 3. For a Raspberry Pi, see [Embedded boards](embedded.md).

## Remote interpreters and hosts

**Settings › Remote Interpreters** stores up to 32 profiles per project. A profile is either

- **SSH**: `user@host`, port, the remote project folder and the remote Python command, or
- **Docker**: a running container's name, the project folder inside it and its Python command.

**Tools › Remote Hosts** then browses the remote folder, downloads or uploads single files and runs the remote copy
of a script after you confirm. Tracebacks from the remote run link back to your local files.

## Deployment

**Tools › Deployment** keeps a remote copy of the project up to date:

1. **Choose Deployment Host…** picks one of the project's remote profiles.
2. **Upload Changed Files…** uploads files changed since their last upload (it remembers size and modification
   time per host and asks before a batch), and **Upload Current File** sends just this one.
3. Turn on **Automatic Upload on Save** to upload each file as you save it.

Uploads are limited to 500 files per run and 4 MiB per file; hidden files and links are skipped. The remote project
folder must exist; folders below it are created.

## Remote Development

Remote Development lets you work on a project that lives on an SSH host as if it were local: the files are
mirrored to your computer, and the Python language server runs on the host, so analysis sees the packages installed
there.

### Open a remote project

1. **Tools › Remote Development › Open Remote Project…**
2. Enter the SSH destination (`user@host`), port, the remote folder (an absolute path such as
   `/home/me/project`) and the remote Python command (`python3`).
3. The editor downloads the project into a mirror under `%APPDATA%\JEditorNative\remote\` and opens it.
   Hidden files and folders, links, `__pycache__`, `node_modules`, `venv` and `env` are not mirrored; files larger
   than 4 MiB and anything beyond 5,000 files are skipped.

### Work in it

- **Saving uploads the file** to the host automatically (Deployment is turned on for the mirror).
- **Synchronize from Remote** downloads what changed on the host since the last sync. A file you changed locally
  is never overwritten or deleted; the editor lists such files instead, so you can compare and decide.
- **Open Remote Terminal** opens an interactive `ssh` session in the remote project folder. The first connection
  to a new host is the place to confirm its host key.
- **Run** remote scripts from **Tools › Remote Hosts**; the mirror already has the host's profile.
- **Code intelligence** runs on the host: the editor starts basedpyright, pyright, pylsp or jedi-language-server there (the project's
  `.venv` first, then `PATH`) and translates file paths between the mirror and the remote folder. Install one of
  them on the host, for example `pip install basedpyright` in the project's venv.

### Limits

The mirror is a copy: programs started locally see the mirror, not the host. Debugging, coverage and the Tests
window are local features. Docker profiles can be used for Remote Hosts and Deployment but not for Remote
Development.
