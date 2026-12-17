"""在專案外建置 Python 位元碼，不匯入來源 / Build bytecode outside the project without importing source."""

import ast
import hashlib
import importlib.util
import json
import os
import py_compile
import sys
import warnings
from pathlib import Path

MAX_SOURCE = 8 * 1024 * 1024
MAX_ERRORS = 3000


def compiler_uses_byte_offsets():
    # 某些 Python 版本在剖析後產生的錯誤使用 UTF-8 位移。
    # Some Python versions report post-parse compiler errors in UTF-8 bytes.
    prefix = "'é'; "
    try:
        compile(prefix + "return", "<column-probe>", "exec")
    except SyntaxError as exc:
        return exc.offset == len(prefix.encode("utf8")) + 1
    return False


COMPILER_BYTES = compiler_uses_byte_offsets()


def columns(source, exc):
    line = (getattr(exc, "text", None) or "").rstrip("\r\n")
    start = max((getattr(exc, "offset", None) or 1) - 1, 0)
    end = (getattr(exc, "end_offset", None) or start + 2) - 1
    byte_offsets = False
    if line and not line.isascii() and source and COMPILER_BYTES:
        try:
            compile(source, "<parse>", "exec", flags=ast.PyCF_ONLY_AST)
            byte_offsets = True
        except (SyntaxError, ValueError, OverflowError, RecursionError):
            pass

    def utf16(index):
        prefix = line.encode("utf8")[:index].decode("utf8", "ignore") if byte_offsets else line[:index]
        return len(prefix.encode("utf-16-le")) // 2

    char = utf16(start)
    return char, max(char + 1, utf16(end))


def error_for(path, source, error):
    exc = error.exc_value if isinstance(error, py_compile.PyCompileError) else error
    start, end = columns(source, exc)
    message = getattr(exc, "msg", None) or str(exc)
    return {
        "path": path,
        "rule": "PYCOMPILE",
        "detail": message[:1024],
        "line": max((getattr(exc, "lineno", None) or 1) - 1, 0),
        "character": start,
        "end": end,
    }


def artifact(cache, path):
    name = os.path.normcase(os.path.abspath(path))
    digest = hashlib.sha256(os.fsencode(name)).hexdigest()
    return cache / sys.implementation.cache_tag / digest[:2] / (digest + ".pyc")


def unchanged(target, source):
    try:
        if target.is_symlink() or not target.is_file() or target.stat().st_size <= 16:
            return False
        with target.open("rb") as stream:
            header = stream.read(16)
    except OSError:
        return False
    # CHECKED_HASH 的旗標是 3。快取只讀標頭，不解譯任何位元碼。
    # Flags 3 denote checked hashes. Read only the header, never unmarshal cached code.
    return (header[:4] == importlib.util.MAGIC_NUMBER and header[4:8] == b"\x03\0\0\0"
            and header[8:16] == importlib.util.source_hash(source))


def build(request):
    cache = Path(request["cache"])
    report = {"built": 0, "unchanged": 0, "failed": 0, "truncated": False, "diagnostics": []}
    report["limited"] = request.get("limited", False)
    limit = min(MAX_ERRORS, request.get("limit", MAX_ERRORS))
    for filename in request["files"]:
        path = Path(filename)
        if path.suffix.lower() not in (".py", ".pyw"):
            continue
        source = None
        try:
            if path.is_symlink() or not path.is_file():
                raise OSError("Expected a regular Python source file")
            with path.open("rb") as stream:
                source = stream.read(MAX_SOURCE + 1)
            if len(source) > MAX_SOURCE:
                raise ValueError("Python source exceeds 8 MiB")
            target = artifact(cache, filename)
            if unchanged(target, source):
                report["unchanged"] += 1
                continue
            py_compile.compile(filename, cfile=str(target), doraise=True,
                               invalidation_mode=py_compile.PycInvalidationMode.CHECKED_HASH)
            report["built"] += 1
        except (OSError, py_compile.PyCompileError, ValueError, OverflowError, RecursionError) as exc:
            report["failed"] += 1
            if len(report["diagnostics"]) < limit:
                report["diagnostics"].append(error_for(filename, source, exc))
            else:
                report["truncated"] = True
    return report


if __name__ == "__main__":
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        result = build(json.load(sys.stdin.buffer))
    sys.stdout.buffer.write(json.dumps(result).encode("ascii"))
