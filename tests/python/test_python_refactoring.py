"""Exercise the isolated refactoring helper on actual files without modifying them."""

import base64
import hashlib
import json
import subprocess
import sys
from pathlib import Path

import pytest

HELPER = Path(__file__).resolve().parents[2] / "native" / "core" / "PythonRefactoring.py"


def invoke(root, kind, *, path="app.py", start=0, end=None, name="", extra=None, **options):
    request = {
        "root": str(root),
        "path": str(root / path),
        "start": start,
        "end": end if end is not None else start,
        "name": name,
        "kind": kind,
        "extra": extra or {},
        **options,
    }
    process = subprocess.run(
        [sys.executable, "-I", str(HELPER)],
        input=json.dumps(request).encode("utf-8"),
        capture_output=True,
        check=True,
        timeout=30,
    )
    return json.loads(process.stdout)


def test_previews_track_original_version_and_pep263_encoding(tmp_path):
    path = tmp_path / "app.py"
    text = "# coding: latin-1\r\nclass Base: pass\r\nclass Child(Base):\r\n    def title(self): return 'café'\r\n"
    before = text.encode("latin-1")
    path.write_bytes(before)
    plan = invoke(tmp_path, "pull_up", start=text.replace("\r\n", "\n").index("title"))
    assert not plan.get("error")
    op = plan["operations"][0]
    assert op.get("version") == hashlib.sha256(before).hexdigest()
    assert op["before"] == text.replace("\r\n", "\n")
    assert base64.b64decode(op["bytes"]) == op["text"].replace("\n", "\r\n").encode("latin-1")
    assert path.read_bytes() == before


def test_stale_source_never_produces_a_plan(tmp_path):
    text = "class Base: pass\nclass Child(Base):\n    def title(self): return 'changed'\n"
    (tmp_path / "app.py").write_text(text, encoding="utf-8")
    plan = invoke(tmp_path, "pull_up", start=text.index("title"), sourceHash="0" * 64)
    assert "changed" in plan.get("error", "")
    assert not plan.get("operations")


def test_rope_rename_has_revisions_for_move_and_import_rewrite(tmp_path):
    pytest.importorskip("rope")
    module = b"value = 42\n"
    main = b"\xef\xbb\xbffrom numbers_local import value\r\nprint(value)\n"
    (tmp_path / "numbers_local.py").write_bytes(module)
    (tmp_path / "app.py").write_bytes(main)
    plan = invoke(tmp_path, "rename_module", path="numbers_local.py", name="constants")
    assert not plan.get("error"), plan
    ops = {op["op"]: op for op in plan["operations"]}
    assert ops["move"].get("version") == hashlib.sha256(module).hexdigest()
    assert ops["write"].get("version") == hashlib.sha256(main).hexdigest()
    assert base64.b64decode(ops["write"]["bytes"]) == main.replace(b"numbers_local", b"constants")
    assert (tmp_path / "app.py").read_bytes() == main
    assert not (tmp_path / "constants.py").exists()


def test_source_outside_project_is_rejected(tmp_path):
    path = tmp_path / "app.py"
    project = tmp_path / "project"
    project.mkdir()
    text = "class Base: pass\nclass Child(Base):\n    def title(self): return 'original'\n"
    path.write_text(text, encoding="utf-8")
    plan = invoke(project, "pull_up", path="../app.py", start=text.index("title"))
    assert plan.get("error")
    assert not plan.get("operations")
