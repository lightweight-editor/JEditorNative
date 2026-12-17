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


def changes(root, result):
    assert not result.get("error"), result
    return {Path(op["path"]).relative_to(root).as_posix(): op["text"] for op in result["operations"]}


def package(root):
    path = root / "src" / "catalog"
    path.mkdir(parents=True)
    (path / "__init__.py").touch()
    return path


def test_pull_to_relative_import_uses_qualified_alias_and_imports_dependencies(tmp_path):
    pkg = package(tmp_path)
    base = '"""Base classes."""\nfrom __future__ import annotations\nclass Parent: pass\n'
    (pkg / "base.py").write_text(base)
    child = "from __future__ import annotations\nfrom . import base as b\nimport math as m\nclass Child(b.Parent):\n    def rounded(self, x: float) -> int:\n        return m.floor(x)\n"
    (pkg / "child.py").write_text(child)
    plan = invoke(tmp_path, "pull_up", path="src/catalog/child.py", start=child.index("rounded"))
    edits = changes(tmp_path, plan)
    assert set(edits) == {"src/catalog/base.py", "src/catalog/child.py"}
    assert edits["src/catalog/child.py"].endswith("class Child(b.Parent):\n    pass\n")
    assert (
        "from __future__ import annotations\nimport math as m\nclass Parent:\n    def rounded"
        in edits["src/catalog/base.py"]
    )
    assert (pkg / "base.py").read_text() == base


def test_push_only_to_direct_subclasses_and_skip_exclusions(tmp_path):
    pkg = package(tmp_path)
    base = "class Parent:\n    def size(self): return len(self.items)\n"
    (pkg / "base.py").write_text(base)
    (pkg / "child.py").write_text(
        "from .base import Parent as P\nclass One(P): pass\nclass Two(P): pass\nclass Three(One): pass\n"
    )
    (pkg / "other.py").write_text("class Parent: pass\nclass Other(Parent): pass\n")
    (tmp_path / "client.py").write_text("import catalog.base\nclass Client(catalog.base.Parent): pass\n")
    skipped = tmp_path / "private"
    skipped.mkdir()
    (skipped / "client.py").write_text("from catalog.base import Parent\nclass Private(Parent): size=0\n")
    plan = invoke(
        tmp_path, "push_down", path="src/catalog/base.py", start=base.index("size"), extra={"excluded": ["private"]}
    )
    edits = changes(tmp_path, plan)
    assert set(edits) == {"src/catalog/base.py", "src/catalog/child.py", "client.py"}
    assert edits["src/catalog/child.py"].count("def size") == 2
    assert "class Three(One): pass" in edits["src/catalog/child.py"]
    assert "def size" in edits["client.py"]
    assert edits["src/catalog/base.py"] == "class Parent:\n    pass\n"


@pytest.mark.parametrize(
    "conflict", ["class Leaf(Parent): value=3", "class Leaf(Parent, Mixin): pass", "class Leaf(Parent): pass\nlen = 42"]
)
def test_push_refuses_partial_moves_and_global_shadowing(tmp_path, conflict):
    source = "class Parent:\n    def value(self): return len(self.data)\nclass Local(Parent): pass\n"
    (tmp_path / "app.py").write_text(source)
    (tmp_path / "client.py").write_text("from app import Parent\n" + conflict + "\n")
    plan = invoke(tmp_path, "push_down", start=source.index("value"))
    assert plan.get("error")
    assert "operations" not in plan


@pytest.mark.parametrize("decorator", ["classmethod", "staticmethod"])
def test_make_function_preserves_descriptors(tmp_path, decorator):
    source = f"class Demo:\n    @{decorator}\n    def work(arg): return arg\n"
    (tmp_path / "app.py").write_text(source)
    plan = invoke(tmp_path, "make_function", start=source.index("work"))
    changed = changes(tmp_path, plan)["app.py"]
    assert changed.startswith("def work(arg): return arg\n")
    assert f"class Demo:\n    work = {decorator}(work)" in changed


def test_method_move_rejects_unknown_globals(tmp_path):
    (tmp_path / "base.py").write_text("class Base: pass\n")
    child = "from base import Base\nCONSTANT = 3\nclass Child(Base):\n    def value(self): return CONSTANT\n"
    (tmp_path / "app.py").write_text(child)
    plan = invoke(tmp_path, "pull_up", start=child.index("value"))
    assert "CONSTANT" in plan.get("error", "")
    assert not plan.get("operations")


def test_push_refuses_ambiguous_star_import(tmp_path):
    source = "class Parent:\n    def value(self): return 2\nclass Local(Parent): pass\n"
    (tmp_path / "app.py").write_text(source)
    (tmp_path / "client.py").write_text("from app import *\nclass Leaf(Parent): pass\n")
    plan = invoke(tmp_path, "push_down", start=source.index("value"))
    assert plan.get("error")
    assert not plan.get("operations")


def test_pull_refuses_duplicate_declarations(tmp_path):
    source = "class Base: pass\nclass Child(Base):\n    value=2\n    def value(self): return 2\n"
    (tmp_path / "app.py").write_text(source)
    plan = invoke(tmp_path, "pull_up", start=source.index("def value"))
    assert plan.get("error")
    assert not plan.get("operations")
