"""在新工作樹驗證退款重現步驟 / Exercise the refund scenario in fresh worktrees."""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[2] / "exe" / "agent_rehearsal.py"
CURRENCY = "test_order.py::test_currency"
REFUND = "test_order.py::test_refund[demo-17]"
GIT = shutil.which("git")
pytestmark = pytest.mark.skipif(GIT is None, reason="requires git")


def prepare(root, *args, **environment):
    return subprocess.run(
        [sys.executable, str(SCRIPT), str(root), *args],
        cwd=root.parent,
        capture_output=True,
        timeout=45,
        env={**os.environ, **environment},
        check=False,
    )


def git(folder, *args):
    env = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
    env.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
    return subprocess.check_output([GIT, *args], cwd=folder, env=env, timeout=30).decode().strip()


def run_tests(folder, *nodes, expected=0):
    env = {key: value for key, value in os.environ.items() if not key.startswith(("PYTEST_", "PYTHONPATH"))}
    env.update(PYTEST_DISABLE_PLUGIN_AUTOLOAD="1", PYTHONDONTWRITEBYTECODE="1")
    result = subprocess.run(
        [sys.executable, "-m", "pytest", "-q", "-p", "no:cacheprovider", *nodes],
        cwd=folder,
        env=env,
        timeout=45,
        capture_output=True,
        check=False,
    )
    assert result.returncode == expected, result.stdout + result.stderr
    return result.stdout


def test_reproduce_compare_and_take_over_two_changes(tmp_path):
    root = tmp_path / "退款 demo"
    created = prepare(root)
    assert created.returncode == 0, created.stderr
    main, fix, checks = (root / name for name in ("integration", "cache", "regression"))
    records = git(main, "worktree", "list", "--porcelain").splitlines()
    assert sum(line.startswith("worktree ") for line in records) == 3
    assert len({git(tree, "rev-parse", "HEAD") for tree in (main, fix, checks)}) == 1
    assert not git(main, "status", "--porcelain")
    assert git(fix, "diff", "--name-only") == "billing.py"
    assert git(checks, "diff", "--name-only") == "test_order.py"
    assert b"1 passed" in run_tests(main, REFUND)
    assert b"2 passed" in run_tests(main, REFUND, CURRENCY)
    assert b"test_refund[demo-17]" in run_tests(main, CURRENCY, REFUND, expected=1)
    assert b"2 failed" in run_tests(checks, expected=1)
    assert b"2 passed" in run_tests(fix)
    shutil.copyfile(fix / "billing.py", main / "billing.py")
    shutil.copyfile(checks / "test_order.py", main / "test_order.py")
    assert b"3 passed" in run_tests(main)
    assert not git(main, "diff", "--cached", "--name-only")


def test_unprepared_worktrees_are_ready_for_two_agents(tmp_path):
    root = tmp_path / "new"
    trap = tmp_path / "other"
    trap.mkdir()
    result = prepare(
        root, "--for-agents", GIT_DIR=str(trap / ".git"), GIT_WORK_TREE=str(trap), GIT_INDEX_FILE=str(trap / "index")
    )
    assert result.returncode == 0, result.stderr
    assert not list(trap.iterdir())
    for folder in ("integration", "cache", "regression"):
        assert not git(root / folder, "status", "--porcelain")
        assert not git(root / folder, "remote")
    assert b"1 failed" in run_tests(root / "cache", expected=1)


@pytest.mark.parametrize("args", [(), ("--for-agents",)])
def test_assignment_files_match_their_own_orders(tmp_path, args):
    root = tmp_path / "private folder"
    created = prepare(root, *args)
    assert created.returncode == 0, created.stderr
    ids = set()
    for role, writable, protected in (("cache", "billing.py", "test_order.py"), ("regression", "test_order.py", "billing.py")):
        folder = root / "handoffs" / role
        data = (folder / "handoff.json").read_bytes()
        orders = (folder / "sequence.json").read_bytes()
        assert str(root).encode() not in data + orders
        assert root.name.encode() not in data + orders
        source = json.loads(data)
        schedule = json.loads(orders)
        assert source["format"] == "jeditor-handoff/1"
        assert source["tree"] == git(root / role, "rev-parse", "HEAD^{tree}")
        items = source["items"]
        assert [item["path"] for item in items if item["kind"] == "scope"] == [writable, f"!{protected}"]
        assert [item["node"] for item in items if item["kind"] == "test"] == [CURRENCY, REFUND]
        assert all("observation" not in item for item in items)
        assert schedule["format"] == "jeditor-sequence/1"
        assert schedule["digest"] == hashlib.sha256(data).hexdigest()
        assert schedule["source"] == source["id"]
        target = next(item for item in items if item["id"] == schedule["criterion"])
        assert target["kind"] == "criterion" and target["link"] == "refund"
        assert schedule["orders"] == [
            {"steps": [REFUND], "target": 1},
            {"steps": [CURRENCY, REFUND], "target": 2},
            {"steps": [REFUND, CURRENCY], "target": 1},
        ]
        ids.update({source["id"], schedule["id"]})
    assert len(ids) == 4


def test_never_reuses_an_existing_directory(tmp_path):
    root = tmp_path / "mine"
    root.mkdir()
    existing = prepare(root)
    assert existing.returncode != 0 and b"already exists" in existing.stderr
    assert not list(root.iterdir())
    keep = root / "billing.py"
    keep.write_bytes(b"original")
    existing = prepare(root, "--for-agents")
    assert existing.returncode != 0 and b"already exists" in existing.stderr
    assert list(root.iterdir()) == [keep]
    assert keep.read_bytes() == b"original"
