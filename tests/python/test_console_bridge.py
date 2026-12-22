"""Python Console 的變數橋接 / The Python Console variables bridge."""

import importlib.util
import json
import os
import runpy
import subprocess
import sys
import time
from pathlib import Path
from types import SimpleNamespace

import pytest

BRIDGE = Path(__file__).resolve().parents[2] / "native/core/ConsoleBridge.py"
MODULE = runpy.run_path(str(BRIDGE))
BOOTSTRAP = "__import__('runpy').run_path(__import__('sys').argv[1], run_name='_jeditor_console')"
TIMEOUT = 60


def describe(name, value):
    return MODULE["describe"](name, value, MODULE["Budget"](MODULE["SNAPSHOT_SECONDS"]))


class Watched:
    """屬性一被讀就記下來 / Records every attribute access that reaches user code."""

    calls = []  # noqa: RUF012

    def __init__(self):
        self.plain = 1

    @property
    def expensive(self):
        Watched.calls.append("property")
        return 2

    def __getattr__(self, name):
        Watched.calls.append(name)
        raise AttributeError(name)


class Hanging:
    def __init__(self):
        self.inside = [1, 2]

    def __repr__(self):
        while True:
            pass


def test_snapshot_lists_user_names_within_limits():
    namespace = {"__name__": "__main__", "text": "x" * 5000, "items": list(range(1000)), "flag": True}
    namespace.update({f"v{index:03}": index for index in range(400)})
    payload = MODULE["snapshot"](namespace)
    assert payload["protocol"] == MODULE["PROTOCOL"]
    assert payload["truncated"] is True
    assert len(payload["variables"]) == MODULE["MAX_VARIABLES"]
    rows = {row["name"]: row for row in payload["variables"]}
    assert "__name__" not in rows
    assert len(rows["text"]["value"]) <= MODULE["MAX_VALUE_CHARS"]
    assert rows["items"]["count"] == 1000 and rows["items"]["expandable"] is True
    assert rows["flag"] == {"name": "flag", "type": "bool", "value": "True", "expandable": False}


def test_properties_and_getattr_never_run():
    Watched.calls.clear()
    value = Watched()
    row = describe("w", value)
    pairs, truncated = MODULE["child_pairs"](value)
    assert row["expandable"] is True and not truncated
    assert [(label, child) for label, child, _ in pairs] == [("plain", 1)]
    assert Watched.calls == []


def test_a_hanging_repr_times_out_but_still_expands():
    started = time.monotonic()
    row = describe("h", Hanging())
    assert time.monotonic() - started < 1
    assert row["value"] == MODULE["TIMED_OUT"]
    assert row["expandable"] is True


def test_a_user_class_named_dict_is_not_read_as_one():
    calls = []

    class dict:  # noqa: N801, A001
        def items(self):
            calls.append("items")
            return []

    row = describe("fake", dict())
    assert row["type"] == "dict" and "count" not in row
    assert calls == []


def test_children_follow_paths():
    namespace = {"data": {"a": [10, 20, 30], ("k", 1): Hanging()}}
    answer = MODULE["children"](namespace, ["data"])
    assert [row["name"] for row in answer["children"]] == ["'a'", "('k', 1)"]
    assert answer["children"][0]["count"] == 3
    nested = MODULE["children"](namespace, ["data", 0])
    assert [(row["name"], row["value"]) for row in nested["children"]] == [("0", "10"), ("1", "20"), ("2", "30")]
    hanging = MODULE["children"](namespace, ["data", 1])
    assert [row["name"] for row in hanging["children"]] == ["inside"]
    big = MODULE["children"]({"big": list(range(500))}, ["big"])
    assert len(big["children"]) == MODULE["MAX_CHILDREN"] and big["truncated"] is True
    for bad in ([], [3], ["data", -1], ["data", "a"], ["data", 99], ["missing"]):
        with pytest.raises((LookupError, IndexError)):
            MODULE["children"](namespace, bad)


def test_ipython_history_names_are_hidden():
    internal = MODULE["ipython_internal"]
    assert all(internal(name) for name in ("_", "__", "___", "_i", "_ii", "_iii", "_5", "_i5", "_oh", "_ih", "_dh"))
    assert not any(internal(name) for name in ("_private", "_index", "x", "i5"))


def test_channel_round_trip(tmp_path):
    channel = MODULE["Channel"](str(tmp_path))
    bridge = MODULE["Bridge"](channel, lambda: {"x": 1}, lambda name: False, "python")
    bridge.publish()
    assert not list(tmp_path.glob("snapshot-*.json"))
    (tmp_path / "enabled").write_bytes(b"")
    bridge.publish()
    snapshot = json.loads((tmp_path / "snapshot-1.json").read_text(encoding="ascii"))
    assert snapshot["seq"] == 1 and snapshot["variables"][0]["name"] == "x"
    (tmp_path / "request-7.json").write_text(json.dumps({"id": 7, "path": ["x"]}), encoding="utf-8")
    (tmp_path / "request-8.json").write_text("{broken", encoding="utf-8")
    (tmp_path / "request-x.json").write_text("{}", encoding="utf-8")
    bridge.answer_pending()
    answer = json.loads((tmp_path / "children-7.json").read_text(encoding="ascii"))
    assert answer["id"] == 7 and answer["children"] == [] and "error" not in answer
    assert sorted(path.name for path in tmp_path.glob("request-*")) == ["request-x.json"]
    for _ in range(3):
        bridge.publish()
    assert sorted(path.name for path in tmp_path.glob("snapshot-*.json")) == ["snapshot-3.json", "snapshot-4.json"]


def test_the_prompt_hook_publishes_once_per_statement_in_the_new_repl(tmp_path):
    (tmp_path / "enabled").write_bytes(b"")
    bridge = MODULE["Bridge"](MODULE["Channel"](str(tmp_path)), lambda: {"x": 1}, lambda name: False, "python")
    hook = MODULE["PromptHook"](">>> ", bridge)
    # 測試不在 pytest 程序裡留下稽核鉤子 / The test leaves no audit hook behind in the pytest process.
    hook.audited = True
    assert [str(hook) for _ in range(3)] == [">>> "] * 3
    assert bridge.sequence == 1
    hook.audit("exec", ())
    str(hook)
    assert bridge.sequence == 2
    assert isinstance(hook, str) and hook.translate({}) == ">>> "


def test_the_new_repl_without_colours_is_caught_when_it_waits_for_input(tmp_path):
    bridge = MODULE["Bridge"](MODULE["Channel"](str(tmp_path)), dict, lambda name: False, "python")
    hook = MODULE["PromptHook"](">>> ", bridge)
    hook.audited = True

    def frame(filename):
        return SimpleNamespace(f_code=SimpleNamespace(co_filename=filename))

    assert hook.waiting_in_new_repl(frame("<python-input-0>")) is False
    assert hook.waiting_in_new_repl(frame("/lib/_pyrepl/windows_console.py")) is True
    assert hook.waiting_in_new_repl(frame("/lib/_pyrepl/windows_console.py")) is False


def run_console(tmp_path, code, *, ipython=False):
    channel = tmp_path / "channel"
    channel.mkdir()
    (channel / "enabled").write_bytes(b"")
    environment = dict(os.environ, JEDITOR_CONSOLE_CHANNEL=str(channel), JEDITOR_CONSOLE_IPYTHON="1" if ipython else "0")
    process = subprocess.run(
        [sys.executable, "-i", "-c", BOOTSTRAP, str(BRIDGE)], input=code, env=environment, cwd=tmp_path,
        capture_output=True, text=True, check=False, timeout=TIMEOUT,
    )
    snapshots = sorted(channel.glob("snapshot-*.json"), key=lambda path: int(path.stem.split("-")[1]))
    assert snapshots, process.stderr
    return process, json.loads(snapshots[-1].read_text(encoding="ascii"))


def test_the_console_reports_globals_after_each_statement(tmp_path):
    code = "x = 41\nprint('snapshot-99.json', x + 1)\nimport sys\nprint(sys.argv, 'JEDITOR_CONSOLE_CHANNEL' in __import__('os').environ)\n"
    process, snapshot = run_console(tmp_path, code)
    assert "snapshot-99.json 42" in process.stdout
    assert "[''] False" in process.stdout
    assert snapshot["shell"] == "python"
    assert [row["name"] for row in snapshot["variables"]] == ["sys", "x"]


@pytest.mark.skipif(importlib.util.find_spec("IPython") is not None, reason="IPython is installed")
def test_without_ipython_the_standard_console_is_used(tmp_path):
    _, snapshot = run_console(tmp_path, "y = 2\n", ipython=True)
    assert snapshot["shell"] == "python"
    assert [row["name"] for row in snapshot["variables"]] == ["y"]


@pytest.mark.skipif(importlib.util.find_spec("IPython") is None, reason="IPython is not installed")
def test_ipython_is_used_when_installed(tmp_path):
    process, snapshot = run_console(tmp_path, "y = 2\nexit()\n", ipython=True)
    assert process.returncode == 0
    assert snapshot["shell"] == "ipython"
    assert [row["name"] for row in snapshot["variables"]] == ["y"]


def data(value, **request):
    budget = MODULE["Budget"](MODULE["DATA_SECONDS"])
    return MODULE["data_window"](value, request, MODULE["plain_guard"], budget)


class Shouting:
    def __str__(self):
        return "!" * 500


def test_a_list_of_lists_is_a_table_window():
    rows = [[index, index / 2, "r%d" % index] for index in range(250)] + [7, [2**60, float("nan")]]
    answer = data(rows, header=True, rows=[240, 20], columns=[0, 5])
    assert answer["protocol"] == MODULE["DATA_PROTOCOL"] and answer["kind"] == "list"
    assert answer["shape"] == [252, 3] and answer["rowStart"] == 240
    assert [column["kind"] for column in answer["columns"]] == ["i", "f", "U"]
    assert answer["columns"][0]["min"] == 0 and answer["columns"][0]["max"] == float(2**60)
    assert answer["index"][:2] == ["240", "241"] and len(answer["data"]) == 12
    assert answer["data"][-2] == [7]
    assert answer["data"][-1] == [str(2**60), "nan"]
    assert data([Shouting()], rows=[0, 1])["data"] == [["!" * (MODULE["MAX_CELL_CHARS"] - 3) + "..."]]


def test_a_data_window_stays_within_its_limits():
    rows = [["x" * 50] * 20 for _ in range(2000)]
    answer = data(rows, rows=[0, 5000], maxChars=5000)
    assert 1 <= len(answer["data"]) < 10
    assert len(data(rows, rows=[0, 5000])["data"]) == MODULE["MAX_DATA_ROWS"]
    assert "columns" not in answer
    assert len(data(rows, maxChars=1)["data"]) >= 1
    with pytest.raises(TypeError):
        data(object())


def test_the_debugger_entry_runs_without_staying_loaded():
    namespace = {"__name__": "_jeditor_data_view"}
    exec(compile(BRIDGE.read_bytes(), "<jeditor-data-view>", "exec"), namespace)  # noqa: S102
    answer = json.loads(namespace["data_window_json"]([[1, 2], [3, 4]], '{"header": true}'))
    assert answer["data"] == [[1, 2], [3, 4]]
    assert json.loads(namespace["data_window_json"](42, "{}"))["error"].startswith("TypeError")
    assert "_jeditor_data_view" not in sys.modules and "_jeditor_console" not in sys.modules


def test_a_data_request_is_answered_through_the_channel(tmp_path):
    bridge = MODULE["Bridge"](MODULE["Channel"](str(tmp_path)), lambda: {"grid": [[1, 2], [3, 4]], "n": 5},
                              lambda name: False, "python")
    for number, path in ((3, ["grid"]), (4, ["n"]), (5, ["grid", 1])):
        request = {"id": number, "kind": "data", "path": path, "rows": [0, 10], "header": True}
        (tmp_path / f"request-{number}.json").write_text(json.dumps(request), encoding="utf-8")
    bridge.answer_pending()
    grid = json.loads((tmp_path / "data-3.json").read_text(encoding="ascii"))
    assert grid["id"] == 3 and grid["data"] == [[1, 2], [3, 4]] and len(grid["columns"]) == 2
    assert json.loads((tmp_path / "data-4.json").read_text(encoding="ascii"))["error"].startswith("TypeError")
    assert json.loads((tmp_path / "data-5.json").read_text(encoding="ascii"))["data"] == [[3], [4]]
    assert not list(tmp_path.glob("children-*"))


@pytest.mark.skipif(importlib.util.find_spec("numpy") is None, reason="numpy is not installed")
def test_numpy_arrays_are_sliced_and_ranged():
    import numpy  # noqa: PLC0415

    cube = numpy.arange(24, dtype="float64").reshape(2, 3, 4)
    cube[1, 0, 0] = numpy.inf
    answer = data(cube, header=True, slice=[7])
    assert answer["dims"] == [2, 3, 4] and answer["slice"] == [1] and answer["shape"] == [3, 4]
    assert answer["data"][0] == ["inf", 13.0, 14.0, 15.0]
    assert answer["columns"][0]["min"] == 16.0 and answer["columns"][0]["max"] == 20.0
    vector = data(numpy.array([True, False]), header=True)
    assert vector["shape"] == [2, 1] and vector["data"] == [["True"], ["False"]] and "min" not in vector["columns"][0]
    assert data(numpy.zeros((0, 2, 3)), header=True)["shape"] == [0, 0]


@pytest.mark.skipif(importlib.util.find_spec("pandas") is None, reason="pandas is not installed")
def test_pandas_frames_and_series_show_dtypes_and_index():
    import pandas  # noqa: PLC0415

    frame = pandas.DataFrame({"a": [1.5, None, 3.0], "b": ["x", "y", "z"]}, index=["p", "q", "r"])
    answer = data(frame, header=True, rows=[1, 5])
    assert [(column["name"], column["dtype"], column["kind"]) for column in answer["columns"]] == [
        ("a", "float64", "f"), ("b", "object", "O")]
    assert answer["columns"][0]["min"] == 1.5 and answer["columns"][0]["max"] == 3.0
    assert answer["index"] == ["q", "r"] and answer["data"] == [["nan", "y"], [3.0, "z"]]
    series = data(frame["a"].rename(None), header=True)
    assert series["kind"] == "Series" and series["columns"][0]["name"] == "0" and series["shape"] == [3, 1]


def test_literals_are_assigned_without_running_code():
    namespace = {"n": 1, "items": [1, 2, 3], "table": {"a": 1, "b": 2}, "custom": Hanging()}
    MODULE["assign"](namespace, ["n"], "[1, {'x': (2, 3)}]")
    assert namespace["n"] == [1, {"x": (2, 3)}]
    MODULE["assign"](namespace, ["items", 1], "'two'")
    assert namespace["items"] == [1, "two", 3]
    MODULE["assign"](namespace, ["table", 1], "None")
    assert namespace["table"] == {"a": 1, "b": None}
    MODULE["assign"](namespace, ["fresh"], "-4.5")
    assert namespace["fresh"] == -4.5
    for path, source in ((["n"], "__import__('os').getcwd()"), (["n"], "len([])"), (["custom", 0], "1"),
                         (["items", 99], "1"), ([], "1"), (["n"], 5)):
        with pytest.raises((ValueError, TypeError, LookupError, IndexError, SyntaxError)):
            MODULE["assign"](namespace, path, source)
    assert namespace["n"] == [1, {"x": (2, 3)}]


def test_a_set_request_publishes_or_answers_with_the_error(tmp_path):
    namespace = {"x": 1}
    bridge = MODULE["Bridge"](MODULE["Channel"](str(tmp_path)), lambda: namespace, lambda name: False, "python")
    (tmp_path / "enabled").write_bytes(b"")
    for number, value in ((1, "42"), (2, "open('f')")):
        request = {"id": number, "kind": "set", "path": ["x"], "value": value}
        (tmp_path / f"request-{number}.json").write_text(json.dumps(request), encoding="utf-8")
    bridge.answer_pending()
    assert namespace["x"] == 42
    snapshot = json.loads((tmp_path / "snapshot-1.json").read_text(encoding="ascii"))
    assert snapshot["variables"][0]["value"] == "42"
    error = json.loads((tmp_path / "children-2.json").read_text(encoding="ascii"))
    assert error["id"] == 2 and error["path"] == ["x"] and error["error"].startswith("ValueError")
