"""透過 SSH 或容器內的 Python 執行單次請求 / Serve one request inside SSH or a Linux container."""

import base64
import hashlib
import json
import os
import secrets
import re
import shutil
import stat
import subprocess
import sys
import threading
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


def run(root, stream, request):
    if regular(os.fstat(stream.fileno())).st_size > MAX_BYTES:
        raise Rejected("size")
    os.fchdir(root)
    os.set_inheritable(stream.fileno(), True)
    script = request["root"] + "/" + request["path"]
    args = [sys.executable, "-u", "-c", RUN_SCRIPT, str(stream.fileno()), script, *request.get("args", [])]
    os.execv(sys.executable, args)  # noqa: S606


def dispatch(request):
    action = request["action"]
    if not request["root"].startswith("/"):
        raise Rejected("path")
    root = parts(request["root"][1:])
    target = parts(request["path"], allow_empty=action in ("list", "tree", "fetch"))
    require_posix()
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
    for command in LANGUAGE_SERVERS:
        for folder in (root + "/.venv/bin", root + "/venv/bin"):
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


def main():
    try:
        request = json.loads(base64.b64decode(sys.argv[1], validate=True))
        if request.get("action") == "lsp" and request.get("root", "").startswith("/"):
            return language_server(request)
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
