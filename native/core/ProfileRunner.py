"""只在被測的直譯器內讀取 cProfile，編輯器只接收 JSON。
Read cProfile in the target interpreter. Only JSON crosses the process boundary.
"""

import os
import sys


# 專案的 profile.py 不應取代 cProfile 的相依套件。
# The project may have its own profile.py. Prefer the interpreter's copy for cProfile.
original = sys.path[:]
had_profile = "profile" in sys.modules
try:
    sys.path.insert(0, os.path.dirname(os.__file__))
    import cProfile
    import heapq
    import io
    import json
    import runpy
    import time
    import types
finally:
    sys.path[:] = original
    if not had_profile:
        sys.modules.pop("profile", None)


MAX_FUNCTIONS = 1200
MAX_EDGES = 4800
MAX_NAME = 256
MAX_PATH = 1024
MAX_BYTES = 2 * 1024 * 1024
HEADER_ALLOWANCE = 512


def describe(code):
    if isinstance(code, str):
        return code[:MAX_NAME], "", 0, len(code) > MAX_NAME
    name = getattr(code, "co_qualname", code.co_name)
    path = code.co_filename
    # 截斷路徑可能導到錯誤的檔案，略去過長路徑。
    # Never navigate to a cropped path.
    return (
        name[:MAX_NAME],
        path if len(path) <= MAX_PATH else "",
        code.co_firstlineno,
        len(name) > MAX_NAME or len(path) > MAX_PATH,
    )


def select_functions(entries):
    if len(entries) <= MAX_FUNCTIONS:
        return entries
    # 同時保留熱點與它們的上層函式 / Keep both hot leaves and their expensive callers.
    hot = heapq.nlargest(MAX_FUNCTIONS // 2, entries, key=lambda stat: stat.inlinetime)
    seen = {id(stat.code) for stat in hot}
    return hot + heapq.nlargest(
        MAX_FUNCTIONS - len(hot),
        (stat for stat in entries if id(stat.code) not in seen),
        key=lambda stat: stat.totaltime,
    )


def encode(value):
    return json.dumps(value, allow_nan=False, ensure_ascii=True, separators=(",", ":"))


def graph(nodes, ids, budget):
    def edges():
        for parent in nodes:
            for child in parent.calls or ():
                target = ids.get(id(child.code))
                if target is not None:
                    yield ids[id(parent.code)], target, child.callcount, child.inlinetime, child.totaltime

    strongest = heapq.nlargest(MAX_EDGES + 1, edges(), key=lambda edge: edge[-1])
    result = []
    for edge in strongest[:MAX_EDGES]:
        budget -= len(encode(edge)) + 1
        if budget < 0:
            break
        result.append(edge)
    return result, len(result) < len(strongest)


def snapshot(profiler, elapsed):
    entries = profiler.getstats()
    functions = []
    ids = {}
    truncated = False
    remaining = MAX_BYTES - HEADER_ALLOWANCE
    selected = select_functions(entries)
    for stat in selected:
        name, path, line, clipped = describe(stat.code)
        truncated |= clipped
        row = name, path, line, stat.callcount, stat.reccallcount, stat.inlinetime, stat.totaltime
        remaining -= len(encode(row)) + 1
        if remaining < 0:
            break
        ids[id(stat.code)] = len(functions)
        functions.append(row)
    edges, clipped = graph(selected[:len(functions)], ids, remaining)
    return {
        "version": 1,
        "elapsed": elapsed,
        "calls": sum(stat.callcount for stat in entries),
        "functions": functions,
        "edges": edges,
        "truncated": truncated or clipped or len(functions) < len(entries),
    }


def target(arguments):
    module = arguments[0] == "-m"
    sys.argv[:] = arguments[1:] if module else arguments
    path = sys.argv[0]
    if not getattr(sys.flags, "safe_path", sys.flags.isolated):
        sys.path[0] = os.getcwd() if module else os.path.dirname(os.path.realpath(path))
    if module:
        return runpy.run_module, (path,), {"run_name": "__main__", "alter_sys": True}
    if os.path.isdir(path) or path.endswith(".pyz"):
        return runpy.run_path, (path,), {"run_name": "__main__"}
    with io.open_code(path) as source:
        code = compile(source.read(), path, "exec")
    # 讓 import __main__ 取得腳本本身，且不暴露分析工具的全域變數。
    # Keep the runner's globals out of the target and support import __main__.
    script = sys.modules["__main__"] = types.ModuleType("__main__")
    script.__file__ = path
    script.__cached__ = None
    return exec, (code, script.__dict__), {}


def main():
    output = os.path.abspath(sys.argv[1])
    execute, args, kwargs = target(sys.argv[2:])
    profiler = cProfile.Profile()
    start = time.perf_counter()
    try:
        profiler.runcall(execute, *args, **kwargs)
    except SystemExit as exc:
        if exc.code is not None and exc.code != 0:
            raise
    result = encode(snapshot(profiler, time.perf_counter() - start)).encode("ascii")
    if len(result) > MAX_BYTES:
        raise ValueError("Profile exceeds the report size limit")
    # 報告永不就地覆寫 / Publish the completed report atomically.
    pending = output + ".tmp"
    with open(pending, "xb") as file:
        file.write(result)
    os.replace(pending, output)


if __name__ == "__main__":
    main()
