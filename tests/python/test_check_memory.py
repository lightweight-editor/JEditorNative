"""記憶體門檻檢查的測試 / Tests for the memory budget check."""
from __future__ import annotations

import importlib.util
from pathlib import Path

_PATH = Path(__file__).resolve().parents[2] / "exe" / "check_memory.py"
_SPEC = importlib.util.spec_from_file_location("check_memory", _PATH)
check_memory = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(check_memory)


def step(memory_mib: float, problem: str = "") -> dict[str, object]:
    return {"step": "open", "milliseconds": 5, "memory": int(memory_mib * check_memory.MEBIBYTE), "problem": problem}


def test_steps_within_the_budget_pass():
    assert check_memory.over_budget([step(30), step(60)], 60) == []


def test_growth_failures_and_missing_measurements_are_reported():
    problems = check_memory.over_budget([step(61), step(10, "Could not open main.py"), step(0)], 60)
    assert len(problems) == 3
    assert "over the budget of 60 MiB" in problems[0]
    assert "Could not open main.py" in problems[1]
    assert "could not be measured" in problems[2]


def test_a_report_without_steps_fails():
    assert check_memory.over_budget([], 60)


def test_the_sample_project_is_always_the_same(tmp_path):
    first, second = tmp_path / "a", tmp_path / "b"
    for folder in (first, second):
        folder.mkdir()
        check_memory.write_sample_project(folder)
    assert (first / "main.py").read_bytes() == (second / "main.py").read_bytes()


def test_every_release_platform_has_a_budget():
    assert set(check_memory.BUDGETS) == {"win32", "linux", "darwin"}
