"""每種分析器都轉成同一份報告 / Every profiler is converted to the same report format."""

import importlib.util
import json
import runpy
import subprocess
import sys
from pathlib import Path

import pytest

RUNNER = Path(__file__).resolve().parents[2] / "native/core/ProfileRunner.py"
MODULE = runpy.run_path(str(RUNNER))

SCRIPT = """\
import sys, threading, time
def leaf(n): return n * 2
def caller(n): return leaf(n)
def recurse(n): return recurse(n - 1) if n else 1
def spin():
    end = time.perf_counter() + 0.1
    while time.perf_counter() < end: caller(1)
worker = threading.Thread(target=lambda: [caller(2) for _ in range(3)])
worker.start(); worker.join()
assert recurse(3) == 1
assert sys.argv[1:] == ["two words"]
spin()
raise SystemExit(0)
"""


def profile(tmp_path, profiler, source=SCRIPT):
    target = tmp_path / "target.py"
    target.write_text(source, encoding="utf8")
    report = tmp_path / "report.json"
    process = subprocess.run(
        [sys.executable, str(RUNNER), str(report), profiler, str(target), "two words"],
        cwd=tmp_path, capture_output=True, check=False, timeout=60,
    )
    return process, (json.loads(report.read_text(encoding="ascii")) if report.exists() else None)


def by_name(report):
    return {row[0]: index for index, row in enumerate(report["functions"])}


def check_format(report, profiler, counted):
    assert report["version"] == MODULE["VERSION"]
    assert report["profiler"] == profiler
    assert report["counted"] is counted
    assert not report["truncated"]
    for name, path, line, calls, recursive, own, total in report["functions"]:
        assert isinstance(name, str) and isinstance(path, str) and line >= 0
        assert (calls > 0) if counted else (calls == 0)
        assert 0 <= recursive <= calls
        assert own >= 0 and total >= 0
    count = len(report["functions"])
    for caller, callee, calls, own, total in report["edges"]:
        assert 0 <= caller < count and 0 <= callee < count
        assert (calls > 0) if counted else (calls == 0)
        assert own >= 0 and total >= 0


@pytest.mark.parametrize(("profiler", "module"), [
    ("cprofile", None), ("yappi-wall", "yappi"), ("yappi-cpu", "yappi"),
])
def test_counting_profilers_share_one_format(tmp_path, profiler, module):
    if module and importlib.util.find_spec(module) is None:
        pytest.skip(f"{module} is not installed")
    process, report = profile(tmp_path, profiler)
    assert process.returncode == 0, process.stderr.decode(errors="replace")
    check_format(report, profiler, counted=True)
    names = by_name(report)
    recurse = report["functions"][names["recurse"]]
    assert recurse[3:5] == [4, 3]
    leaf = names["leaf"]
    edges = [edge for edge in report["edges"] if edge[1] == leaf]
    assert [edge[0] for edge in edges] == [names["caller"]]
    assert report["functions"][names["spin"]][6] > 0


def test_pyinstrument_derives_time_from_samples(tmp_path):
    pytest.importorskip("pyinstrument")
    process, report = profile(tmp_path, "pyinstrument")
    assert process.returncode == 0, process.stderr.decode(errors="replace")
    check_format(report, "pyinstrument", counted=False)
    assert report["calls"] > 0
    spin = report["functions"][by_name(report)["spin"]]
    assert spin[6] >= spin[5] > 0


def test_missing_profiler_and_failures_leave_no_report(tmp_path):
    process, report = profile(tmp_path, "unknown")
    assert process.returncode != 0 and report is None
    process, report = profile(tmp_path, "cprofile", "raise SystemExit(4)\n")
    assert process.returncode == 4 and report is None


class Frame:
    """pyinstrument 框架樹的最小替身 / A minimal stand-in for pyinstrument's frame tree."""

    def __init__(self, function, time, children=(), path="app.py", line=1, synthetic=False):
        self.function = function
        self.file_path = path
        self.line_no = line
        self.time = time
        self.children = list(children)
        self.is_synthetic = synthetic
        self.identifier = f"{function}\x00{path}\x00{line}"
        self.total_self_time = time - sum(child.time for child in self.children if not child.is_synthetic)


def test_frame_tree_counts_recursion_once_and_skips_scaffolding():
    inner = Frame("recurse", 0.2, [Frame("leaf", 0.1, line=2)], line=5)
    outer = Frame("recurse", 0.5, [inner, Frame("[self]", 0.3, path=None, synthetic=True)], line=5)
    runner = Frame("main", 0.5, [outer], path=MODULE["__file__"])
    thread = Frame("MainThread", 0.5, [runner], path=MODULE["THREAD_MARKER"])
    result = MODULE["Result"](counted=False, elapsed=0.5)
    MODULE["walk_frames"](thread, result)
    names = {node.name: node for node in result.functions.values()}
    assert set(names) == {"recurse", "leaf"}
    assert names["recurse"].total == pytest.approx(0.5)
    assert names["recurse"].own == pytest.approx(0.4)
    assert names["leaf"].total == pytest.approx(0.1)
    callers = {(caller.split("\x00")[0], callee.split("\x00")[0]) for caller, callee in result.edges}
    assert callers == {("recurse", "recurse"), ("recurse", "leaf")}
