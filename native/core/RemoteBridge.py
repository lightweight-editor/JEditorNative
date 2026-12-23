"""透過 SSH 或容器內的 Python 執行單次請求 / Serve one request inside SSH or a Linux container."""

import base64
import hashlib
import json
import os
import secrets
import re
import select
import shutil
import signal
import socket
import stat
import subprocess
import sys
import threading
import time
from contextlib import contextmanager
from urllib.parse import quote, unquote, urlsplit

MAX_BYTES = 4 * 1024 * 1024
MAX_ENTRIES = 512
MAX_INSPECTED = 4096
MAX_COMPONENT = 255
MAX_PATH = 1024
MAX_DEPTH = 64
MAX_TREE_FILES = 5000
MAX_TREE_INSPECTED = 50000
MAX_FETCH_FILES = 200
MAX_FETCH_BYTES = 16 * 1024 * 1024
# 遠端專案鏡像不需要的大型產生目錄 / Large generated folders a remote project mirror does not need.
SKIPPED_FOLDERS = frozenset({"__pycache__", "node_modules", "venv", "env", "site-packages"})


class Rejected(Exception):
    pass


def parts(path, *, allow_empty=False):
    if not path and allow_empty:
        return []
    names = path.split("/")
    if len(names) > MAX_DEPTH or len(path.encode()) > MAX_PATH:
        raise Rejected("path")
    for name in names:
        if (
            not name or name.startswith(".") or name.endswith(".") or name.strip() != name
            or not name.isprintable() or "\\" in name or len(name.encode()) > MAX_COMPONENT
        ):
            raise Rejected("path")
    return names


def resolved(root):
    """
    專案根目錄的上層可以是系統的連結（macOS 的 /var、/tmp 指向 /private，Fedora Atomic 的 /home 指向 /var/home）：
    先解析上層，再把根目錄本身接回去。根目錄自己和裡面的每一層仍不能是連結。
    The folders above the project root may be system links (/var and /tmp point into /private on macOS, /home into
    /var/home on Fedora Atomic), so resolve the parent first and put the root's own name back. The root itself and
    everything inside it still may not be a link.
    """
    parent = os.path.realpath("/" + "/".join(root[:-1]))
    return [*parts(parent[1:], allow_empty=True), root[-1]]


def require_posix():
    calls = {os.open, os.mkdir, os.stat, os.unlink, os.rename}
    if (
        os.name != "posix" or not calls.issubset(os.supports_dir_fd)
        or os.scandir not in os.supports_fd or os.stat not in os.supports_follow_symlinks
        or not hasattr(os, "O_NOFOLLOW") or not hasattr(os, "O_DIRECTORY")
    ):
        raise Rejected("platform")


@contextmanager
def directory(names, *, create_from=None):
    # 每一層都相對於已開啟的父目錄，避免在驗證與開檔之間跟隨新連結。
    # Resolve each child against an open parent so a new symlink cannot redirect a later open.
    flags = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
    current = os.open("/", flags)
    try:
        for index, name in enumerate(names):
            if create_from is not None and index >= create_from:
                try:
                    os.mkdir(name, mode=0o700, dir_fd=current)
                except FileExistsError:
                    pass
            child = os.open(name, flags, dir_fd=current)
            os.close(current)
            current = child
        yield current
    finally:
        os.close(current)


def listing(folder):
    entries = []
    truncated = False
    with os.scandir(folder) as items:
        for index, item in enumerate(items):
            if index == MAX_INSPECTED or len(entries) == MAX_ENTRIES:
                truncated = True
                break
            try:
                parts(item.name)
                info = item.stat(follow_symlinks=False)
            except (Rejected, OSError, UnicodeError):
                continue
            is_dir = stat.S_ISDIR(info.st_mode)
            if is_dir or stat.S_ISREG(info.st_mode):
                entries.append(dict(name=item.name, directory=is_dir, size=info.st_size, modified=int(info.st_mtime)))
    return dict(entries=entries, truncated=truncated, version=sys.version.split()[0])


def tree(root):
    """
    列出 root 底下所有一般檔案（不含隱藏、連結與產生目錄），每層都從已開啟的父目錄解析。
    List every regular file under root, without hidden entries, links or generated folders, resolving each level
    from an open parent.
    """
    files = []
    inspected = 0
    pending = [[]]
    while pending:
        names = pending.pop()
        try:
            with directory(root + names) as folder, os.scandir(folder) as items:
                for item in items:
                    inspected += 1
                    if inspected > MAX_TREE_INSPECTED or len(files) >= MAX_TREE_FILES:
                        return dict(files=files, truncated=True, version=sys.version.split()[0])
                    try:
                        parts(item.name)
                        info = item.stat(follow_symlinks=False)
                    except (Rejected, OSError, UnicodeError):
                        continue
                    if (
                        stat.S_ISDIR(info.st_mode) and item.name not in SKIPPED_FOLDERS
                        and len(root) + len(names) + 1 < MAX_DEPTH
                    ):
                        pending.append([*names, item.name])
                    elif stat.S_ISREG(info.st_mode):
                        path = "/".join([*names, item.name])
                        files.append(dict(path=path, size=info.st_size, modified=info.st_mtime_ns // 1_000_000))
        except OSError:
            # 子資料夾可能沒有讀取權限或剛被刪掉：略過它，不要讓整個鏡像失敗；專案根目錄本身的錯誤照常回報。
            # A subfolder may be unreadable or just removed: skip it rather than fail the whole mirror. Errors on
            # the project root itself are still reported.
            if not names:
                raise
    return dict(files=files, truncated=False, version=sys.version.split()[0])


def fetch(root, request):
    """
    一次讀多個檔案：路徑清單從 stdin 讀入並核對雜湊；個別檔案失敗只記在該檔，總量有上限。
    Read several files at once. The path list arrives on stdin with a checked hash; a failing file is reported on
    its own entry, and the total is capped.
    """
    paths = json.loads(receive(request))
    if not isinstance(paths, list) or len(paths) > MAX_FETCH_FILES or not all(isinstance(p, str) for p in paths):
        raise Rejected("invalid")
    entries, chunks, total = [], [], 0
    for path in paths:
        try:
            target = parts(path)
            with directory(root + target[:-1]) as parent, open_file(parent, target[-1]) as stream:
                data = download(stream)
        except Rejected as error:
            entries.append(dict(path=path, error=str(error)))
            continue
        except OSError:
            entries.append(dict(path=path, error="missing"))
            continue
        if total + len(data) > MAX_FETCH_BYTES:
            entries.append(dict(path=path, error="budget"))
            continue
        total += len(data)
        entries.append(dict(path=path, **metadata(data)))
        chunks.append(data)
    return dict(files=entries), b"".join(chunks)


def regular(info):
    if not stat.S_ISREG(info.st_mode):
        raise Rejected("path")
    return info


def current_version(parent, name):
    try:
        return regular(os.stat(name, dir_fd=parent, follow_symlinks=False))
    except FileNotFoundError:
        return None


def revision(info):
    # 讀檔可能更新 atime。只比較身分、內容及權限的變化。
    # Reading may update atime. Compare only identity, content and permission changes.
    return None if info is None else (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns)


def metadata(data):
    return dict(size=len(data), sha256=hashlib.sha256(data).hexdigest())


def receive(request):
    size = request["size"]
    if not 0 <= size <= MAX_BYTES:
        raise Rejected("size")
    data = sys.stdin.buffer.read(size + 1)
    if len(data) != size or metadata(data)["sha256"] != request["sha256"]:
        raise Rejected("changed")
    return data


def upload(parent, name, data):
    previous = current_version(parent, name)
    temp = ".jeditor-" + secrets.token_hex(16)
    fd = os.open(temp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            if previous is not None:
                os.fchmod(fd, previous.st_mode & 0o777)
            stream.flush()
            os.fsync(fd)
        if revision(previous) != revision(current_version(parent, name)):
            raise Rejected("changed")
        os.replace(temp, name, src_dir_fd=parent, dst_dir_fd=parent)
    finally:
        try:
            os.unlink(temp, dir_fd=parent)
        except FileNotFoundError:
            pass
    return metadata(data)


def open_file(parent, name):
    regular(os.stat(name, dir_fd=parent, follow_symlinks=False))
    return os.fdopen(os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=parent), "rb")


def download(stream):
    info = regular(os.fstat(stream.fileno()))
    if info.st_size > MAX_BYTES:
        raise Rejected("size")
    data = stream.read(MAX_BYTES + 1)
    if len(data) != info.st_size or revision(info) != revision(os.fstat(stream.fileno())):
        raise Rejected("changed")
    return data


# 重新啟動使用者的 Python 環境，保留已驗證的檔案描述元及原始路徑供 traceback 使用。
# Start the user's Python environment with the verified descriptor and original filename for tracebacks.
RUN_SCRIPT = f"""
import os, sys
sys.argv.pop(0)
with open(int(sys.argv.pop(0)), "rb") as source:
    data = source.read({MAX_BYTES} + 1)
    if len(data) > {MAX_BYTES}:
        raise SystemExit("Remote script exceeds 4 MiB.")
    code = compile(data, sys.argv[0], "exec")
    del data
__file__ = sys.argv[0]
if sys.path and sys.path[0] == '':
    sys.path.pop(0)
sys.path.insert(0, os.path.dirname(__file__))
exec(code)
"""


# 專案資料夾有 .venv 時用它的 Python，和在本機開啟專案時一樣；使用者指定完整路徑時照用。
# A .venv in the project folder provides the Python, as it does for a local project; a full path given by the user is
# used as it is.
def interpreter(request):
    root = request.get("root")
    if request.get("venv") and isinstance(root, str) and root.startswith("/"):
        for name in (".venv", "venv"):
            candidate = f"{root}/{name}/bin/python"
            if os.access(candidate, os.X_OK):
                return candidate
    return sys.executable


def run(root, stream, request):
    if regular(os.fstat(stream.fileno())).st_size > MAX_BYTES:
        raise Rejected("size")
    os.fchdir(root)
    os.set_inheritable(stream.fileno(), True)
    script = request["root"] + "/" + request["path"]
    python = interpreter(request)
    args = [python, "-u", "-c", RUN_SCRIPT, str(stream.fileno()), script, *request.get("args", [])]
    os.execv(python, args)  # noqa: S606


def dispatch(request):
    action = request["action"]
    if not request["root"].startswith("/"):
        raise Rejected("path")
    root = parts(request["root"][1:])
    target = parts(request["path"], allow_empty=action in ("list", "tree", "fetch"))
    require_posix()
    root = resolved(root)
    if action == "tree":
        return tree(root + target), b""
    if action == "fetch":
        return fetch(root + target, request)
    if action == "list":
        with directory(root + target) as folder:
            return listing(folder), b""
    if action == "upload":
        data = receive(request)
        with directory(root + target[:-1], create_from=len(root)) as parent:
            return upload(parent, target[-1], data), b""
    with directory(root + target[:-1]) as parent, open_file(parent, target[-1]) as stream:
        if action == "run":
            with directory(root) as folder:
                run(folder, stream, request)
        if action == "download":
            data = download(stream)
            return metadata(data), data
    raise Rejected("invalid")


# 遠端語言伺服器：在本機鏡像與遠端資料夾之間轉換 file URI 與路徑；文件內容本身不轉換。
# The remote language server: map file URIs and paths between the local mirror and the remote folder; document text
# itself is left alone.
MAX_MESSAGE = 64 * 1024 * 1024
LANGUAGE_SERVERS = (
    ["basedpyright-langserver", "--stdio"], ["pyright-langserver", "--stdio"], ["pylsp"], ["jedi-language-server"],
)
UNMAPPED_KEYS = frozenset({"text", "newText"})
DRIVE = re.compile(r"/[A-Za-z]:")


class PathMap:
    def __init__(self, local, remote):
        self.local = local.replace("\\", "/").rstrip("/")
        self.remote = remote.rstrip("/")
        self.windows = bool(re.match(r"[A-Za-z]:", self.local))

    @staticmethod
    def _under(path, root, fold=False):
        same, base = (path.casefold(), root.casefold()) if fold else (path, root)
        if same == base:
            return ""
        return path[len(root):] if same.startswith(base + "/") else None

    def _uri(self, path):
        prefix = "file:///" if self.windows else "file://"
        return prefix + quote(path.lstrip("/") if self.windows else path, safe="/:")

    def to_remote(self, text):
        if text.startswith("file:"):
            path = unquote(urlsplit(text).path)
            path = path[1:] if DRIVE.match(path) else path
            rest = self._under(path, self.local, self.windows)
            return text if rest is None else "file://" + quote(self.remote + rest, safe="/")
        rest = self._under(text.replace("\\", "/"), self.local, self.windows) if len(text) >= len(self.local) else None
        return text if rest is None else self.remote + rest

    def to_local(self, text):
        if text.startswith("file:"):
            rest = self._under(unquote(urlsplit(text).path), self.remote)
            return text if rest is None else self._uri(self.local + rest)
        rest = self._under(text, self.remote) if text.startswith("/") else None
        return text if rest is None else self.local + rest


def mapped(value, convert, key=None):
    if isinstance(value, str):
        return value if key in UNMAPPED_KEYS else convert(value)
    if isinstance(value, list):
        return [mapped(item, convert) for item in value]
    if isinstance(value, dict):
        return {convert(name): mapped(item, convert, name) for name, item in value.items()}
    return value


def read_message(stream):
    length = None
    while True:
        line = stream.readline(4096)
        if not line:
            return None
        if line in (b"\r\n", b"\n"):
            break
        name, _, number = line.decode("ascii").partition(":")
        if name.strip().lower() == "content-length":
            length = int(number)
    if length is None or not 0 <= length <= MAX_MESSAGE:
        raise Rejected("invalid")
    body = stream.read(length)
    return json.loads(body) if len(body) == length else None


def write_message(stream, message):
    body = json.dumps(message, separators=(",", ":")).encode()
    stream.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
    stream.flush()


def pump(source, target, convert):
    try:
        while (message := read_message(source)) is not None:
            write_message(target, mapped(message, convert))
    except (OSError, ValueError, Rejected):
        pass
    finally:
        try:
            target.close()
        except OSError:
            pass


def find_server(root):
    # pip --user 裝到 ~/.local/bin，但那裡不一定在 PATH 上 / pip --user installs into ~/.local/bin, which may not be on PATH.
    folders = (root + "/.venv/bin", root + "/venv/bin", os.path.expanduser("~/.local/bin"), os.path.dirname(sys.executable or ""))
    for command in LANGUAGE_SERVERS:
        for folder in folders:
            candidate = folder + "/" + command[0]
            if os.access(candidate, os.X_OK):
                return [candidate, *command[1:]]
        found = shutil.which(command[0])
        if found:
            return [found, *command[1:]]
    return None


def relay(command, paths, source, target, cwd):
    server = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, cwd=cwd)  # noqa: S603
    inbound = threading.Thread(target=pump, args=(source, server.stdin, paths.to_remote), daemon=True)
    inbound.start()
    pump(server.stdout, target, paths.to_local)
    return server.wait()


def language_server(request):
    root = request["root"]
    parts(root[1:])
    command = find_server(root)
    if command is None:
        sys.stderr.write("No language server found: install basedpyright, pyright, python-lsp-server or jedi-language-server on the remote.\n")
        return 3
    return relay(command, PathMap(request["local"], root), sys.stdin.buffer, sys.stdout.buffer, root)


# 開發板資訊（Raspberry Pi 等）：型號來自 device tree，另外回報 Python 版本、架構與 debugpy 是否可用。
# Board information (Raspberry Pi and friends): the model comes from the device tree, plus the Python version, the
# architecture and whether debugpy is available.
MODEL_FILES = ("/proc/device-tree/model", "/sys/firmware/devicetree/base/model")
MAX_MODEL = 256
PROBE_TIMEOUT = 20
INSTALL_TIMEOUT = 540
MAX_DETAIL = 1500
# 編輯器只需要知道這幾個套件在不在，也只安裝它們 / The packages the editor asks about, and the only ones it installs.
PACKAGES = ("debugpy", "pytest", "coverage")
INSTALLABLE = (*PACKAGES, "basedpyright")
INSPECT = "import importlib.util as u, json, sys; print(json.dumps([sys.version.split()[0], [bool(u.find_spec(n)) for n in sys.argv[1:]]]))"


def board_model(paths=MODEL_FILES):
    for path in paths:
        try:
            with open(path, "rb") as stream:
                raw = stream.read(MAX_MODEL).split(b"\0")[0]
        except OSError:
            continue
        text = "".join(char for char in raw.decode("utf-8", "replace") if char.isprintable()).strip()
        if text:
            return text
    return ""


def inspect(python):
    # 這個轉接程式以 -I -S 執行，看不到使用者的套件：另開一個一般的直譯器來查。
    # This helper runs with -I -S and cannot see the user's packages, so ask an ordinary interpreter.
    try:
        found = subprocess.run(  # noqa: S603
            [python, "-c", INSPECT, *PACKAGES], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, timeout=PROBE_TIMEOUT, check=True,
        )
        version, present = json.loads(found.stdout)
    except (OSError, ValueError, subprocess.SubprocessError):
        return sys.version.split()[0], {}
    return version, dict(zip(PACKAGES, present, strict=True))


def probe(request):
    root = request.get("root")
    exists = isinstance(root, str) and root.startswith("/") and os.path.isdir(root)
    machine = os.uname().machine if hasattr(os, "uname") else ""
    version, present = inspect(interpreter(request))
    return dict(model=board_model(), machine=machine, version=version, root=exists, server=exists and find_server(root) is not None,
                **{name: present.get(name, False) for name in PACKAGES})


def install_command(executable, virtual, package="debugpy"):
    # 虛擬環境不接受 --user；系統的 Python 裝到使用者目錄，不需要 sudo。
    # A virtual environment refuses --user; the system Python installs into the user's folder without sudo.
    command = [executable, "-m", "pip", "install", "--disable-pip-version-check", "--no-input", package]
    if not virtual:
        command.insert(4, "--user")
    return command


def install(request):
    package = request.get("package", "debugpy")
    if package not in INSTALLABLE:
        raise Rejected("invalid")
    python = interpreter(request)
    virtual = python != sys.executable or sys.prefix != sys.base_prefix
    try:
        done = subprocess.run(  # noqa: S603
            install_command(python, virtual, package), stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=INSTALL_TIMEOUT, check=False,
        )
    except subprocess.TimeoutExpired:
        return dict(error="install", detail="pip timed out.")
    except OSError:
        return dict(error="pip")
    if done.returncode == 0:
        return dict(installed=True)
    output = done.stdout.decode("utf-8", "replace")
    if "externally-managed-environment" in output:
        return dict(error="managed")
    if "No module named pip" in output:
        return dict(error="pip")
    return dict(error="install", detail=output[-MAX_DETAIL:])


# 遠端除錯：在 debugpy 底下啟動程式，再把本程序的 stdin/stdout 接到 debugpy 的轉接器，編輯器就直接透過這條
# SSH 連線說 DAP，本機不需要 debugpy 也不用開連接埠。程式的輸出走 stderr（DAP 另外會轉送一份）。
# Remote debugging: start the program under debugpy and join this process's stdin and stdout to debugpy's adapter, so
# the editor speaks DAP straight over this SSH connection, with no local debugpy and no local port. The program's own
# output goes to stderr (DAP forwards a copy).
DEBUG_START_TIMEOUT = 60
DEBUG_STOP_TIMEOUT = 3
MAX_CHUNK = 65536
DEBUG_SCRIPT = r"""
import os, sys
ready = int(sys.argv.pop(1))
try:
    import debugpy
except ImportError:
    sys.stderr.write("No module named debugpy for " + sys.executable + "\n")
    raise SystemExit(3)
debugpy.configure(subProcess=False)

def untraced():
    # A forked child inherits the breakpoints but no debugger that would resume it, so it must stop looking for them.
    if hasattr(sys, "monitoring"):
        if sys.monitoring.get_tool(sys.monitoring.DEBUGGER_ID):
            sys.monitoring.set_events(sys.monitoring.DEBUGGER_ID, 0)
            sys.monitoring.free_tool_id(sys.monitoring.DEBUGGER_ID)
        return
    import pydevd_tracing
    pydevd_tracing.SetTrace(None)
    frame = sys._getframe()
    while frame:
        frame.f_trace = None
        frame = frame.f_back

os.register_at_fork(after_in_child=untraced)
port = debugpy.listen(("127.0.0.1", 0))[1]
os.write(ready, b"%d\n" % port)
os.close(ready)
debugpy.wait_for_client()
sys.argv.pop(0)
import runpy
if sys.argv[0] == "-m":
    sys.argv.pop(0)
    runpy.run_module(sys.argv[0], run_name="__main__", alter_sys=True)
else:
    if sys.path and sys.path[0] == "":
        sys.path.pop(0)
    sys.path.insert(0, os.path.dirname(sys.argv[0]))
    runpy.run_path(sys.argv[0], run_name="__main__")
"""


def debug_port(source, timeout=DEBUG_START_TIMEOUT):
    data = b""
    deadline = time.monotonic() + timeout
    while b"\n" not in data and len(data) < 16:
        remaining = deadline - time.monotonic()
        if remaining <= 0 or not select.select([source], [], [], remaining)[0]:
            return None
        chunk = os.read(source, 16)
        if not chunk:
            return None
        data += chunk
    try:
        port = int(data.split(b"\n")[0])
    except ValueError:
        return None
    return port if 0 < port < 65536 else None


def stop_group(child):
    # debugpy 的轉接器是程式的子程序：整個程序群組一起結束，遠端不留下任何東西。
    # debugpy's adapter is a child of the program: end the whole process group so nothing stays on the remote.
    for number in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(child.pid, number)
        except OSError:
            break
        try:
            child.wait(timeout=DEBUG_STOP_TIMEOUT)
        except subprocess.TimeoutExpired:
            continue
    child.wait()


def forward(connection, child):
    def inbound():
        try:
            while chunk := os.read(0, MAX_CHUNK):
                connection.sendall(chunk)
        except OSError:
            pass
        # 編輯器那端關了（停止除錯或 SSH 斷線）：結束遠端程式 / The editor's side closed (stop or a dropped SSH link):
        # end the remote program.
        stop_group(child)
        try:
            connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

    threading.Thread(target=inbound, daemon=True).start()
    output = sys.stdout.buffer
    try:
        while chunk := connection.recv(MAX_CHUNK):
            output.write(chunk)
            output.flush()
    except OSError:
        pass


# 執行一個設定：要跑什麼從 stdin 讀進來，環境變數（可能有密碼）才不會出現在主機的程序清單。報告寫在一個只有
# 自己能讀的暫存資料夾，結束後由 collect 取回並刪除。
# Run a configuration. What to run arrives on stdin, so environment variables, which may hold passwords, never show in
# the host's process list. Reports go to a temporary folder only the user can read, which collect returns and removes.
SCRATCH = "/tmp/jeditor-"  # noqa: S108
MAX_SPEC = 48 * 1024 * 1024
MAX_COLLECT = 32 * 1024 * 1024


def read_spec(request):
    size = request["size"]
    if not 0 <= size <= MAX_SPEC:
        raise Rejected("size")
    chunks = []
    while size and (chunk := os.read(0, min(size, MAX_CHUNK))):
        chunks.append(chunk)
        size -= len(chunk)
    if size:
        raise Rejected("changed")
    return json.loads(b"".join(chunks))


def scratch(request):
    token = request.get("token")
    if token and not re.fullmatch("[0-9a-f]{32}", token):
        raise Rejected("path")
    return SCRATCH + token if token else None


def unpack(folder, files):
    if folder is None:
        return
    os.mkdir(folder, 0o700)
    for name, data in files.items():
        if os.path.basename(name) != name:
            raise Rejected("path")
        with open(os.path.join(folder, name), "xb") as stream:
            stream.write(base64.b64decode(data))


def discard(folder):
    if folder is not None:
        shutil.rmtree(folder, ignore_errors=True)


def feed(child, dropped):
    try:
        while chunk := os.read(0, MAX_CHUNK):
            try:
                child.stdin.write(chunk)
                child.stdin.flush()
            except (OSError, ValueError):
                # 程式不再讀輸入，但仍要知道編輯器何時離線 / The program reads no more, but a lost editor must still show.
                continue
    except OSError:
        pass
    dropped.set()
    stop_group(child)


def execute(request):
    folder = scratch(request)
    try:
        spec = read_spec(request)
        unpack(folder, spec["files"])
        child = subprocess.Popen(  # noqa: S603
            [spec.get("program") or interpreter(request), *spec["args"]], cwd=spec["cwd"],
            env={**os.environ, **spec["env"]}, stdin=subprocess.PIPE, start_new_session=True,
        )
    except (Rejected, OSError, KeyError, TypeError, ValueError, AttributeError) as error:
        discard(folder)
        sys.stderr.write(f"JEditor: cannot start the program on this host ({error}).\n")
        return 2
    dropped = threading.Event()
    feeder = threading.Thread(target=feed, args=(child, dropped), daemon=True)
    feeder.start()
    code = child.wait()
    if dropped.is_set():
        feeder.join(2 * DEBUG_STOP_TIMEOUT)
        discard(folder)
    return code if code >= 0 else 128 - code


def collect(request):
    folder = scratch(request)
    entries, chunks, total = [], [], 0
    if folder is None or not os.path.isdir(folder):
        # 程式沒有啟動時資料夾已經刪掉 / The folder is already gone when the program never started.
        return dict(files=[]), b""
    try:
        with os.scandir(folder) as items:
            for item in items:
                size = item.stat(follow_symlinks=False).st_size
                if not item.is_file(follow_symlinks=False) or item.name in request["skip"]:
                    continue
                total += size
                if total > MAX_COLLECT:
                    raise Rejected("size")
                with open(item.path, "rb") as stream:
                    data = stream.read(size)
                entries.append(dict(path=item.name, **metadata(data)))
                chunks.append(data)
    finally:
        discard(folder)
    return dict(files=entries), b"".join(chunks)


def debug_target(request):
    if "size" in request:
        spec = read_spec(request)
        unpack(scratch(request), spec["files"])
        return spec["args"], spec["cwd"], spec["env"]
    require_posix()
    if not request["root"].startswith("/"):
        raise Rejected("path")
    root = resolved(parts(request["root"][1:]))
    target = parts(request["path"])
    args = request.get("args", [])
    if not isinstance(args, list) or not all(isinstance(arg, str) for arg in args):
        raise Rejected("invalid")
    with directory(root + target[:-1]) as parent, open_file(parent, target[-1]):
        pass
    return [request["root"] + "/" + request["path"], *args], request["root"], {}


def debug_session(request):
    try:
        args, cwd, env = debug_target(request)
        python = interpreter(request)
    except (Rejected, OSError, KeyError, TypeError, ValueError, AttributeError) as error:
        reason = str(error) if isinstance(error, Rejected) else type(error).__name__
        sys.stderr.write(f"JEditor: cannot debug the remote file ({reason}).\n")
        return 2
    ready, writer = os.pipe()
    try:
        child = subprocess.Popen(  # noqa: S603
            [python, "-u", "-c", DEBUG_SCRIPT, str(writer), *args], cwd=cwd, env={**os.environ, **env},
            stdin=subprocess.DEVNULL, stdout=sys.stderr.fileno(), stderr=sys.stderr.fileno(), pass_fds=(writer,),
            start_new_session=True,
        )
    except OSError as error:
        sys.stderr.write(f"JEditor: cannot start {python} ({error.strerror}).\n")
        discard(scratch(request))
        return 2
    finally:
        os.close(writer)
    try:
        port = debug_port(ready)
        if port is not None:
            with socket.create_connection(("127.0.0.1", port), timeout=DEBUG_START_TIMEOUT) as connection:
                connection.settimeout(None)
                forward(connection, child)
    except OSError as error:
        sys.stderr.write(f"JEditor: cannot reach debugpy ({error.strerror}).\n")
    finally:
        os.close(ready)
        stop_group(child)
        discard(scratch(request))
    return child.returncode if child.returncode and child.returncode > 0 else 0


def main():
    try:
        request = json.loads(base64.b64decode(sys.argv[1], validate=True))
        action = request.get("action")
        if action == "lsp" and request.get("root", "").startswith("/"):
            return language_server(request)
        if action == "debug":
            return debug_session(request)
        if action == "exec":
            return execute(request)
        if action == "probe":
            response, data = probe(request), b""
        elif action == "install":
            response, data = install(request), b""
        elif action == "collect":
            response, data = collect(request)
        else:
            response, data = dispatch(request)
    except Rejected as error:
        response, data = {"error": str(error)}, b""
    except FileNotFoundError:
        response, data = {"error": "missing"}, b""
    except PermissionError:
        response, data = {"error": "denied"}, b""
    except (IndexError, ValueError, TypeError, KeyError, AttributeError, OSError, NotImplementedError):
        response, data = {"error": "invalid"}, b""
    response["jeditor"] = 1
    sys.stdout.buffer.write(json.dumps(response, separators=(",", ":")).encode() + b"\n")
    sys.stdout.buffer.write(data)
    return int("error" in response)


if __name__ == "__main__":
    raise SystemExit(main())
