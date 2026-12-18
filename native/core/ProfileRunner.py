"""只在被測的直譯器內讀取分析結果，編輯器只接收 JSON。
Read the profiler in the target interpreter. Only JSON crosses the process boundary.

用法 / Usage: ProfileRunner.py REPORT PROFILER (SCRIPT | -m MODULE) [ARGUMENTS...]
PROFILER 為 cprofile、yappi-wall、yappi-cpu 或 pyinstrument，各自的結果都轉成同一份格式。
PROFILER is cprofile, yappi-wall, yappi-cpu or pyinstrument; every result is converted to one format.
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
    import importlib
    import io
    import json
    import runpy
    import time
    import types
finally:
    sys.path[:] = original
    if not had_profile:
        sys.modules.pop("profile", None)


VERSION = 2
MAX_FUNCTIONS = 1200
MAX_EDGES = 4800
MAX_NAME = 256
MAX_PATH = 1024
MAX_BYTES = 2 * 1024 * 1024
HEADER_ALLOWANCE = 512
SAMPLE_INTERVAL = 0.001
MISSING_PROFILER = 3
THREAD_MARKER = "<thread>"
RUNNER = os.path.normcase(os.path.abspath(__file__))


class Function:
    """一個函式的累計統計；calls 在取樣式分析器中為 0。
    Accumulated statistics of one function. Sampling profilers leave calls at zero.
    """

    __slots__ = ("calls", "clipped", "line", "name", "own", "path", "recursive", "total")

    def __init__(self, name, path, line):
        self.name = name[:MAX_NAME]
        # 截斷路徑可能導到錯誤的檔案，略去過長路徑。
        # Never navigate to a cropped path.
        self.path = path if len(path) <= MAX_PATH else ""
        self.line = line if isinstance(line, int) and line > 0 else 0
        self.clipped = len(name) > MAX_NAME or len(path) > MAX_PATH
        self.calls = 0
        self.recursive = 0
        self.own = 0.0
        self.total = 0.0

    def row(self):
        # 浮點相減可能留下極小的負數，報告只接受非負時間。
        # Float subtraction can leave a tiny negative. The report accepts only non-negative times.
        return self.name, self.path, self.line, self.calls, self.recursive, max(self.own, 0.0), max(self.total, 0.0)


class Result:
    def __init__(self, counted, elapsed):
        self.counted = counted
        self.elapsed = elapsed
        self.calls = 0
        self.functions = {}
        self.edges = {}

    def function(self, key, name, path, line):
        found = self.functions.get(key)
        if found is None:
            found = self.functions[key] = Function(name, path, line)
        return found

    def edge(self, caller, callee):
        return self.edges.setdefault((caller, callee), [0, 0.0, 0.0])


def invoke(start, stop, execute, args, kwargs):
    """執行目標並回傳經過的秒數，不含轉換結果的時間。
    Run the target and return its elapsed seconds, excluding the conversion that follows.
    """
    start()
    began = time.perf_counter()
    try:
        execute(*args, **kwargs)
    except SystemExit as exc:
        if exc.code is not None and exc.code != 0:
            raise
    finally:
        elapsed = time.perf_counter() - began
        stop()
    return elapsed


def describe(code):
    if isinstance(code, str):
        return code, "", 0
    return getattr(code, "co_qualname", code.co_name), code.co_filename, code.co_firstlineno


def run_cprofile(_option, execute, args, kwargs):
    profiler = cProfile.Profile()
    elapsed = invoke(profiler.enable, profiler.disable, execute, args, kwargs)
    result = Result(counted=True, elapsed=elapsed)
    for stat in profiler.getstats():
        node = result.function(stat.code, *describe(stat.code))
        node.calls, node.recursive = stat.callcount, stat.reccallcount
        node.own, node.total = stat.inlinetime, stat.totaltime
        result.calls += stat.callcount
        for child in stat.calls or ():
            result.edges[stat.code, child.code] = [child.callcount, child.inlinetime, child.totaltime]
    return result


def yappi_name(stat):
    if stat.builtin and not stat.name.startswith("<"):
        return f"{stat.module}.{stat.name}"
    return stat.name


def run_yappi(clock, execute, args, kwargs):
    yappi = importlib.import_module("yappi")
    yappi.set_clock_type(clock)
    yappi.clear_stats()
    # 預設合併所有執行緒的統計 / Statistics from every thread are merged by default.
    start = lambda: yappi.start(builtins=True, profile_threads=True)  # noqa: E731
    result = Result(counted=True, elapsed=invoke(start, yappi.stop, execute, args, kwargs))
    for stat in yappi.get_func_stats():
        path = "" if stat.builtin else stat.module
        node = result.function(stat.full_name, yappi_name(stat), path, stat.lineno)
        node.calls, node.recursive = stat.ncall, stat.ncall - stat.nactualcall
        node.own, node.total = stat.tsub, stat.ttot
        result.calls += stat.ncall
        for child in stat.children:
            result.edges[stat.full_name, child.full_name] = [child.ncall, child.tsub, child.ttot]
    return result


def frame_key(frame):
    path = frame.file_path or ""
    # 執行緒標記與分析工具本身的框架只是外殼，讓它們的子框架接到上一層。
    # Thread markers and the runner's own frames are scaffolding. Their children attach to the frame above.
    if frame.is_synthetic or path == THREAD_MARKER or (path and os.path.normcase(os.path.abspath(path)) == RUNNER):
        return None
    return frame.identifier


def record_frame(result, frame, key, caller, active):
    owner = getattr(frame, "class_name", None)
    name = f"{owner}.{frame.function}" if owner else frame.function
    node = result.function(key, name, frame.file_path or "", frame.line_no or 0)
    own = frame.total_self_time
    node.own += own
    # 遞迴時只算最外層的總時間 / Count the total once across recursive activations.
    if not active.get(key):
        node.total += frame.time
    if caller is not None:
        edge = result.edge(caller, key)
        edge[1] += own
        edge[2] += frame.time


def walk_frames(root, result):
    # 取樣只有時間沒有次數，總時間與自身時間由框架樹推算。
    # Samples carry time but no call counts. Derive self and total time from the frame tree.
    active = {}
    pending = [(root, None, None)]
    while pending:
        frame, caller, leaving = pending.pop()
        if leaving is not None:
            active[leaving] -= 1
            continue
        key = frame_key(frame)
        if key is None:
            pending.extend((child, caller, None) for child in frame.children)
            continue
        record_frame(result, frame, key, caller, active)
        active[key] = active.get(key, 0) + 1
        pending.append((None, None, key))
        pending.extend((child, key, None) for child in frame.children)
    return result


def run_pyinstrument(_option, execute, args, kwargs):
    profiler = importlib.import_module("pyinstrument").Profiler(interval=SAMPLE_INTERVAL, async_mode="disabled")
    result = Result(counted=False, elapsed=invoke(profiler.start, profiler.stop, execute, args, kwargs))
    session = profiler.last_session
    root = session.root_frame(trim_stem=False) if session else None
    if root is not None:
        walk_frames(root, result)
        result.calls = session.sample_count
    return result


PROFILERS = {
    "cprofile": (run_cprofile, None, None),
    "yappi-wall": (run_yappi, "wall", "yappi"),
    "yappi-cpu": (run_yappi, "cpu", "yappi"),
    "pyinstrument": (run_pyinstrument, None, "pyinstrument"),
}


def select_functions(entries):
    if len(entries) <= MAX_FUNCTIONS:
        return entries
    # 同時保留熱點與它們的上層函式 / Keep both hot leaves and their expensive callers.
    hot = heapq.nlargest(MAX_FUNCTIONS // 2, entries, key=lambda entry: entry[1].own)
    seen = {id(entry[1]) for entry in hot}
    return hot + heapq.nlargest(
        MAX_FUNCTIONS - len(hot),
        (entry for entry in entries if id(entry[1]) not in seen),
        key=lambda entry: entry[1].total,
    )


def encode(value):
    return json.dumps(value, allow_nan=False, ensure_ascii=True, separators=(",", ":"))


def graph(edges, ids, budget):
    def rows():
        for (caller, callee), (calls, own, total) in edges.items():
            source, target = ids.get(caller), ids.get(callee)
            if source is not None and target is not None:
                yield source, target, calls, max(own, 0.0), max(total, 0.0)

    strongest = heapq.nlargest(MAX_EDGES + 1, rows(), key=lambda edge: edge[-1])
    result = []
    for edge in strongest[:MAX_EDGES]:
        budget -= len(encode(edge)) + 1
        if budget < 0:
            break
        result.append(edge)
    return result, len(result) < len(strongest)


def snapshot(result, profiler):
    functions = []
    ids = {}
    truncated = False
    remaining = MAX_BYTES - HEADER_ALLOWANCE
    for key, node in select_functions(list(result.functions.items())):
        row = node.row()
        remaining -= len(encode(row)) + 1
        if remaining < 0:
            break
        truncated |= node.clipped
        ids[key] = len(functions)
        functions.append(row)
    edges, clipped = graph(result.edges, ids, remaining)
    return {
        "version": VERSION,
        "profiler": profiler,
        "counted": result.counted,
        "elapsed": result.elapsed,
        "calls": result.calls,
        "functions": functions,
        "edges": edges,
        "truncated": truncated or clipped or len(functions) < len(result.functions),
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


def load_profiler(name):
    if name not in PROFILERS:
        raise SystemExit(f"Unknown profiler: {name}")
    run, option, module = PROFILERS[name]
    # 第三方分析器在專案路徑加入前匯入，專案裡的同名檔案無法取代它。
    # Import a third-party profiler before the project joins sys.path, so a namesake cannot replace it.
    if module is not None:
        try:
            importlib.import_module(module)
        except ImportError:
            sys.stderr.write(f"{module} is not installed for {sys.executable}\n")
            raise SystemExit(MISSING_PROFILER) from None
    return run, option


def main():
    output = os.path.abspath(sys.argv[1])
    profiler = sys.argv[2]
    run, option = load_profiler(profiler)
    execute, args, kwargs = target(sys.argv[3:])
    report = encode(snapshot(run(option, execute, args, kwargs), profiler)).encode("ascii")
    if len(report) > MAX_BYTES:
        raise ValueError("Profile exceeds the report size limit")
    # 報告永不就地覆寫 / Publish the completed report atomically.
    pending = output + ".tmp"
    with open(pending, "xb") as file:
        file.write(report)
    os.replace(pending, output)


if __name__ == "__main__":
    main()
