"""透過 SSH 或容器內的 Python 執行單次請求 / Serve one request inside SSH or a Linux container."""

import base64
import hashlib
import json
import os
import secrets
import stat
import sys
from contextlib import contextmanager

MAX_BYTES = 4 * 1024 * 1024
MAX_ENTRIES = 512
MAX_INSPECTED = 4096
MAX_COMPONENT = 255
MAX_PATH = 1024
MAX_DEPTH = 64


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
    target = parts(request["path"], allow_empty=action == "list")
    require_posix()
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


def main():
    try:
        request = json.loads(base64.b64decode(sys.argv[1], validate=True))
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
