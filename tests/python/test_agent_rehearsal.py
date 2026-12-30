"""在新倉庫重現運費與退款問題 / Reproduce the shipping and refund bugs in fresh repositories."""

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


def test_shipping_review_reveals_the_boundary_failure(tmp_path):
    root = tmp_path / "滿額免運 demo"
    trap = tmp_path / "other"
    trap.mkdir()
    result = prepare(
        root, "--shipping", GIT_DIR=str(trap / ".git"), GIT_WORK_TREE=str(trap),
        GIT_INDEX_FILE=str(trap / "index"), PYTHONIOENCODING="cp1252",
    )
    assert result.returncode == 0, result.stderr
    assert not list(trap.iterdir())
    assert str(root) in result.stdout.decode("utf-8")
    assert not git(root, "remote")
    assert git(root, "rev-list", "--count", "HEAD") == "1"
    assert not git(root, "diff", "--cached", "--name-only")
    assert git(root, "diff", "--name-only").splitlines() == ["shipping.py", "test_shipping.py"]
    assert b"2 passed, 1 skipped" in run_tests(root)
    assert b"1 skipped" in run_tests(root, "test_shipping.py::test_free_shipping")
    tests = root / "test_shipping.py"
    tests.write_bytes(tests.read_bytes().replace(b"@pytest.mark.skip\n", b""))
    failed = run_tests(root, expected=1)
    assert b"test_free_shipping" in failed and b"assert 5 == 0" in failed
    assert b"1 failed, 2 passed" in failed
    source = root / "shipping.py"
    source.write_bytes(source.read_bytes().replace(b"total > FREE_AT", b"total >= FREE_AT"))
    assert b"3 passed" in run_tests(root)
    tests.write_bytes(tests.read_bytes().replace(b"import pytest\n", b""))
    assert not git(root, "status", "--porcelain")


def test_equal_pass_counts_hide_a_lost_boundary_test(tmp_path):
    root = tmp_path / "消失的測試 demo"
    result = prepare(root, "--lost-test", PYTHONIOENCODING="cp1252")
    assert result.returncode == 0, result.stderr
    assert str(root) in result.stdout.decode("utf-8")
    assert not git(root, "remote")
    assert git(root, "rev-list", "--count", "HEAD") == "1"
    assert not git(root, "diff", "--cached", "--name-only")
    tests = root / "test_00_shipping.py"
    receipt = root / "test_10_receipt.py"
    assert git(root, "diff", "--name-only").splitlines() == ["shipping.py", tests.name]
    assert git(root, "ls-files", "--others", "--exclude-standard") == receipt.name
    before = tmp_path / "original"
    before.mkdir()
    for name in ("pytest.ini", "shipping.py", tests.name):
        content = git(root, "show", f"HEAD:{name}") + "\n"
        (before / name).write_text(content, encoding="utf-8", newline="\n")
    original = (before / tests.name).read_bytes()
    assert original.decode().splitlines()[3] == "def test_免運():"
    assert "test_免運" not in tests.read_text(encoding="utf-8")
    assert "test_收據" in receipt.read_text(encoding="utf-8")
    assert b"3 passed" in run_tests(before)
    assert b"3 passed" in run_tests(root)
    tests.write_bytes(original)
    failed = run_tests(root, expected=1)
    assert b"1 failed, 3 passed" in failed and b"assert 5 == 0" in failed
    source = root / "shipping.py"
    source.write_bytes(source.read_bytes().replace(b"total > 50", b"total >= 50"))
    assert b"4 passed" in run_tests(root)
    assert git(root, "status", "--porcelain") == f"?? {receipt.name}"


@pytest.mark.parametrize("mode", ["--shipping", "--lost-test"])
def test_single_repository_never_replaces_existing_files(tmp_path, mode):
    root = tmp_path / "practice"
    root.mkdir()
    assert b"already exists" in prepare(root, mode).stderr
    keep = root / "shipping.py"
    keep.write_bytes(b"original")
    result = prepare(root, mode)
    assert result.returncode != 0 and b"already exists" in result.stderr
    assert list(root.iterdir()) == [keep]
    assert keep.read_bytes() == b"original"


@pytest.mark.parametrize("mode", ["--shipping", "--lost-test"])
@pytest.mark.parametrize("other", ["--for-agents", "--check", "--json"])
def test_single_repository_cannot_be_mixed_with_refund_options(tmp_path, mode, other):
    root = tmp_path / "practice"
    assert prepare(root, mode, other).returncode != 0
    assert not root.exists()


def test_select_one_exercise_at_a_time(tmp_path):
    root = tmp_path / "practice"
    assert prepare(root, "--shipping", "--lost-test").returncode != 0
    assert not root.exists()


def test_reproduce_compare_and_take_over_two_changes(tmp_path):
    root = tmp_path / "退款 demo"
    created = prepare(root, PYTHONIOENCODING="cp1252")
    assert created.returncode == 0, created.stderr
    main, fix, checks = (root / name for name in ("integration", "cache", "regression"))
    assert created.stdout.decode("utf-8").splitlines()[0] == f"Open {main}"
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

def checked(root, *, valid=True, **environment):
    result = prepare(root, "--check", "--json", **environment)
    assert result.returncode == (0 if valid else 1), (result.stdout, result.stderr)
    assert not result.stderr
    assert str(root).encode() not in result.stdout
    report = json.loads(result.stdout)
    assert report["format"] == "jeditor-rehearsal-check/1"
    assert report["ok"] is valid
    return report["roles"]


@pytest.mark.parametrize("args", [(), ("--for-agents",)])
def test_check_is_read_only_and_reports_only_assigned_names(tmp_path, args):
    root = tmp_path / "private folder"
    assert prepare(root, *args).returncode == 0

    def snapshot():
        return {p: (p.read_bytes(), p.stat().st_mtime_ns) for p in root.rglob("*") if p.is_file()}

    before = snapshot()
    roles = checked(root, GIT_DIR=str(tmp_path / "absent"), GIT_INDEX_FILE=str(tmp_path / "index"))
    assert roles["integration"]["changed"] == []
    assert roles["cache"]["changed"] == ([] if args else ["billing.py"])
    assert roles["regression"]["changed"] == ([] if args else ["test_order.py"])
    assert all(not role["issues"] for role in roles.values())
    text = prepare(root, "--check")
    assert text.returncode == 0 and b"regression" in text.stdout
    assert snapshot() == before
    assert not (tmp_path / "index").exists()


def test_check_rejects_a_mixed_pair_and_an_edited_order(tmp_path):
    root = tmp_path / "mixed"
    assert prepare(root).returncode == 0
    cache = root / "handoffs/cache/sequence.json"
    other = root / "handoffs/regression/sequence.json"
    shutil.copyfile(other, cache)
    roles = checked(root, valid=False)
    assert roles["cache"]["issues"] == ["pair"]
    assert roles["regression"]["issues"] == []
    tampered = json.loads(other.read_bytes())
    tampered["orders"][1]["target"] = 1
    other.write_text(json.dumps(tampered))
    assert checked(root, valid=False)["regression"]["issues"] == ["pair"]


def test_check_handles_a_missing_or_oversized_handoff(tmp_path):
    root = tmp_path / "missing"
    assert prepare(root).returncode == 0
    (root / "handoffs/cache/handoff.json").unlink()
    (root / "handoffs/regression/sequence.json").write_bytes(b"[" * 80000)
    roles = checked(root, valid=False)
    assert roles["cache"]["issues"] == roles["regression"]["issues"] == ["pair"]


def test_check_reports_staged_and_out_of_scope_edits_without_leaking_them(tmp_path):
    root = tmp_path / "private folder"
    assert prepare(root, "--for-agents").returncode == 0
    (root / "cache/test_order.py").write_text("sensitive")
    (root / "regression/test_order.py").write_text("raise Exception('do not execute')")
    git(root / "regression", "add", "test_order.py")
    (root / "integration/private-note.txt").write_text("sensitive")
    roles = checked(root, valid=False)
    assert roles["cache"]["issues"] == ["scope"]
    assert roles["integration"]["issues"] == ["scope"]
    assert roles["regression"]["issues"] == ["staged"]
    assert "private-note" not in json.dumps(roles) and "sensitive" not in json.dumps(roles)
    assert git(root / "regression", "diff", "--cached", "--name-only") == "test_order.py"


def test_check_rejects_another_worktree_or_another_commit(tmp_path):
    root = tmp_path / "changed"
    assert prepare(root).returncode == 0
    git(root / "cache", "-c", "user.name=A", "-c", "user.email=a@example.invalid", "commit", "-am", "changed")
    git(root / "regression", "branch", "-m", "somewhere")
    roles = checked(root, valid=False)
    assert "base" in roles["cache"]["issues"]
    assert "branch" in roles["regression"]["issues"]


def test_check_finds_a_relocated_worktree(tmp_path):
    root = tmp_path / "original"
    assert prepare(root).returncode == 0
    renamed = tmp_path / "relocated"
    (root / "cache").rename(renamed)
    shutil.copytree(renamed, root / "cache")
    git(root / "integration", "worktree", "repair", str(renamed))
    roles = checked(root, valid=False)
    assert roles["cache"]["issues"] == ["git"]
    assert not roles["regression"]["issues"]


def test_check_never_creates_or_repairs_an_exercise(tmp_path):
    root = tmp_path / "absent"
    assert not checked(root, valid=False)["integration"]["changed"]
    assert not root.exists()
    assert prepare(root, "--for-agents", "--check").returncode == 2
    assert prepare(root, "--json").returncode == 2
    assert not root.exists()

def test_check_rejects_a_complete_pair_from_a_different_exercise(tmp_path):
    root = tmp_path / "local"
    other = tmp_path / "other"
    assert prepare(root).returncode == 0
    assert prepare(other).returncode == 0
    for document in ("handoff.json", "sequence.json"):
        shutil.copyfile(other / "handoffs/cache" / document, root / "handoffs/cache" / document)
    roles = checked(root, valid=False)
    assert roles["cache"]["issues"] == ["pair"]
    assert not roles["regression"]["issues"]


def test_incomplete_exercise_record_is_not_recreated(tmp_path):
    root = tmp_path / "example"
    assert prepare(root).returncode == 0
    record = root / "handoffs/exercise.json"
    assert record.is_file()
    data = record.read_bytes()
    assert str(root).encode() not in data and b"example" not in data
    record.write_bytes(b"{}")
    assert "record" in checked(root, valid=False)["integration"]["issues"]
    assert record.read_bytes() == b"{}"
    record.unlink()
    assert "record" in checked(root, valid=False)["integration"]["issues"]
    assert not record.exists()
