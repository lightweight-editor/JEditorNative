---
title: Remote work
nav_order: 11
---

# Remote work

There are three ways to work with another computer or a container. Start with the first that is enough.

| Way | Your files live | Good for |
| --- | --- | --- |
| [Remote Hosts](#remote-hosts) | In both places; you copy single files | A quick look, or running a script there |
| [Deployment](#deployment) | On your computer, copied to the server when you save | Programs that must run on the server |
| [Remote Development](#remote-development) | On the server, mirrored to your computer | Projects that belong to the server |

## Before you start

- Remote work uses the OpenSSH client (`ssh`) or the Docker command line on your computer.
- Set up **key authentication**. Background connections never ask for a password.
- Accept the host's key once: run `ssh user@host` in a terminal and answer *yes*.
- The other side needs Python 3 on Linux or macOS.

Then describe the host in **Settings › Remote Interpreters** with **Add…**. A project can have up to 32.

- **SSH**: the user and host, the port, the project folder there and its Python command.
- **Docker**: the name of a running container, the project folder in it and its Python command.

**Test Connection** checks the settings.

## Remote Hosts

**Tools › Remote Hosts** shows the remote folder. You can download and upload files, and run the remote copy of a script.
File paths in its tracebacks open your local files.

## Deployment

1. **Tools › Deployment › Choose Deployment Host…** picks one of the hosts you described.
2. **Tools › Deployment › Upload Changed Files…** sends everything that changed since the last upload.
   **Tools › Deployment › Upload Current File** sends one file.
3. Turn on **Tools › Deployment › Automatic Upload on Save** to send each file when you save it.

The remote project folder must exist; folders inside it are created. One upload sends at most 500 files of up to 4 MiB
each. Hidden files and links are skipped.

## Remote Development

The editor keeps a mirror of the remote project on your computer. The Python language server, your programs and your tests
run on the host, so everything uses the packages installed there.

### Open a project

1. Choose **Tools › Remote Development › Open Remote Project…**.
2. Enter the host as `user@host`, the port, the full path of the remote folder and the Python command, usually `python3`.
3. The editor downloads the project and opens the mirror.

Hidden files, links, `__pycache__`, `node_modules`, `venv` and `env` are not mirrored, nor are files larger than 4 MiB or
anything beyond 5,000 files.

### Work in it

- **Saving** uploads the file.
- **Tools › Remote Development › Synchronize from Remote** downloads what changed on the host. Files that you also changed
  are never overwritten; the editor lists them so that you can decide.
- **Tools › Remote Development › Open Remote Terminal** opens a shell in the remote folder.
- For completion, install a language server on the host, for example `pip install basedpyright` in the project's `.venv`.

### Run, test and debug

**Run**, **Debug**, **Run with Coverage** and the **Tests** window work as they do in a local project, but on the host:

- Your unsaved files are saved, and files that the host does not have yet are uploaded first. If that fails, nothing
  starts. When **Automatic Upload on Save** is off, the host runs the copies it already has.
- If the project's Python command is a plain name such as `python3` and the remote folder has a `.venv` or `venv`, that
  environment is used.
- A Python path from your own computer in a run configuration is ignored. A path on the host, such as
  `/opt/py312/bin/python`, is used.
- When pytest, coverage or debugpy is missing, the editor offers to install it on the host.
- Paths in the output, test results and coverage open your local files.
- Django, Flask and FastAPI servers are reachable at the same port on your computer while they run (SSH hosts only).

### Limits

- **Profile** and the plot window run on your computer.
- Deleting a file here does not delete it on the host.
- Remote Development needs an SSH host. Docker containers work with Remote Hosts and Deployment.
