"""以隔離的專案直譯器驗證位元碼建置 / Exercise bytecode builds in an isolated interpreter."""

import importlib.util
import json
import os
import subprocess
import sys
from pathlib import Path

HELPER = Path(__file__).resolve().parents[2] / "native/core/PythonBuild.py"


def build(cache: Path, *files: Path, **options):
    request = {"cache": str(cache), "files": [str(path) for path in files], **options}
    proc = subprocess.run(
        [sys.executable, "-I", "-B", "-S", str(HELPER)],
        cwd=files[0].parent,
        input=json.dumps(request).encode(),
        capture_output=True,
        check=True,
        timeout=15,
    )
    return json.loads(proc.stdout)


def test_incremental_build_tracks_content_without_importing_the_project(tmp_path):
    cache = tmp_path / "artifacts"
    path = tmp_path / "專案.py"
    path.write_bytes(b"open('should_not_exist', 'w')\nVALUE = 1\n")
    previous = path.stat()
    first = build(cache, path)
    assert first["built"] == 1
    assert not first["diagnostics"]
    assert not (tmp_path / "should_not_exist").exists()
    assert not (tmp_path / "__pycache__").exists()
    [pyc] = list(cache.rglob("*.pyc"))
    old = pyc.read_bytes()
    assert old[:4] == importlib.util.MAGIC_NUMBER
    assert old[8:16] == importlib.util.source_hash(path.read_bytes())
    again = build(cache, path)
    assert again["built"] == 0
    assert again["unchanged"] == 1
    path.write_bytes(path.read_bytes().replace(b" = 1", b" = 2"))
    os.utime(path, ns=(previous.st_atime_ns, previous.st_mtime_ns))
    assert build(cache, path)["built"] == 1
    assert old != pyc.read_bytes()
    pyc.write_bytes(b"partial")
    assert build(cache, path)["built"] == 1


def test_compile_catches_semantic_syntax_errors_without_executing_code(tmp_path):
    cache = tmp_path / "cache"
    ok = tmp_path / "worker.pyw"
    ok.write_bytes(b"# coding: latin1\nword = '\xe0'\n")
    bad = tmp_path / "bad.py"
    bad.write_text('label = "😀"\nreturn 42\n', encoding="utf8")
    report = build(cache, ok, bad, tmp_path / "missing.py", tmp_path / "data.json")
    assert report["built"] == 1
    assert report["unchanged"] == 0
    assert report["failed"] == 2
    errors = {Path(item["path"]).name: item for item in report["diagnostics"]}
    assert sorted(errors) == ["bad.py", "missing.py"]
    assert errors["bad.py"]["line"] == 1
    assert "outside function" in errors["bad.py"]["detail"]
    assert errors["bad.py"]["character"] == 0
    assert errors["bad.py"]["end"] > 0


def test_same_name_in_different_paths_and_utf16_columns(tmp_path):
    source = tmp_path / "app.py"
    source.write_text('s = "😀"; return s\n', encoding="utf8")
    [error] = build(tmp_path / "cache", source)["diagnostics"]
    assert error["character"] == len('s = "😀"; '.encode("utf-16-le")) // 2
    source.write_text("VALUE = 2\n", encoding="utf8")
    other = tmp_path / "sub" / "app.py"
    other.parent.mkdir()
    other.write_text("VALUE = 3\n", encoding="utf8")
    cache = tmp_path / "cache"
    assert build(cache, source, other)["built"] == 2
    assert len(list(cache.rglob("*.pyc"))) == 2


def test_capped_errors_and_unavailable_cache_cannot_report_success(tmp_path):
    path = tmp_path / "valid.py"
    path.write_text("alive = True\n", encoding="utf8")
    cache = tmp_path / "taken"
    cache.write_bytes(b"keep this file")
    report = build(cache, path, tmp_path / "gone.py", limit=1)
    assert report["built"] == 0
    assert report["failed"] == 2
    assert len(report["diagnostics"]) == 1
    assert report["truncated"]
    assert cache.read_bytes() == b"keep this file"
