"""對隔離執行的檢查器使用真實檔案 / Exercise the isolated analyzer on real source files."""

import json
import runpy
import subprocess
import sys
from pathlib import Path

import pytest

HELPER = Path(__file__).resolve().parents[2] / "native/core/PythonInspections.py"


ANALYZE = runpy.run_path(str(HELPER))["analyze"]


def inspect_files(files, rules, *, isolated=False, **options):
    request = {"files": [str(path) for path in files], "rules": rules, **options}
    if not isolated:
        return ANALYZE(request)
    process = subprocess.run(
        [sys.executable, "-I", "-B", "-S", str(HELPER)], cwd=files[0].parent,
        input=json.dumps(request).encode(), capture_output=True, check=True, timeout=12,
    )
    return json.loads(process.stdout)


def inspect_text(tmp_path, text, *codes, filename="source.py"):
    path = tmp_path / filename
    path.write_text(text, encoding="utf8")
    return inspect_files([path], codes, isolated="JE001" in codes)["diagnostics"]


@pytest.mark.parametrize(("code", "source", "valid"), [
    ("JE003", "import pandas as pd\ns=pd.Series([1]); s.tolist()", "values = []; values.tolist()"),
    ("JE004", "from pandas import DataFrame as DF\nif DF(): pass", "import pandas as p\nif p.DataFrame().empty: pass"),
    ("JE005", "x = 5 % -0", "x = 'hello %s' % 0"),
    ("JE006", "def f(a, b=2): pass\nf(1, b=2)", "def f(a, b=2): pass\nf(1, b=True)"),
    ("JE007", "class A: pass\nstr(A())", "class A:\n def __repr__(self): return 'a'\nstr(A())"),
    ("JE008", "def f():\n    lazy import decimal", "lazy import decimal"),
    ("JE009", "import sys\nlazy import sys", "import os\nlazy import sys"),
    ("JE010", "lazy import sys\nx = globals()['sys']", "lazy import sys\nx = globals()['os']"),
    ("JE011", "def f(a: int):\n    ''':type a: str'''", "def f(a: int):\n    ''':type a: int'''"),
    ("JE013", "class Old: pass", "class New(object): pass"),
    ("JE014", "class A: pass\nclass Child(A): pass", "class A(object): pass\nclass Child(A): pass"),
    ("JE015", "class Old: pass", "class Old:\n def __init__(self): pass"),
    ("JE016", "class A:\n @staticmethod\n @classmethod\n def f(): pass", "class A:\n @classmethod\n def f(cls): pass"),
    ("JE017", "x = (1 + \\\n   2)", 'x = "(abc)"\nx = 1 + \\\n   2'),
    ("JE018", "@property\ndef x(): pass", "class X:\n @property\n def x(self): return 3"),
    ("JE019", "x = '漢字'", "# coding: utf-8\nx = '漢字'"),
    ("JE020", "def write(): pass\nx = write()", "def stream(): yield 3\nx = stream()"),
    ("JE021", "from typing import cast\nx=cast(str, 1)", "from typing import cast\nx=cast(float, 1)"),
    ("JE022", "import typing as t\nx=t.cast(str, 'a')", "x=cast(str, 'a')"),
    ("JE025", "def f():\n global name\n name = 1", "def f():\n global name\n name = 2\nname = 0"),
    ("JE023", "name = 2\ndef f(name): pass", "name = 2\ndef f():\n global name\n name = 3"),
])
def test_python_rules_ignore_safe_examples(tmp_path, code, source, valid):
    hits = inspect_text(tmp_path, source, code)
    assert len(hits) == 1, hits
    assert hits[0]["rule"] == code
    assert inspect_text(tmp_path, valid, code) == []


def test_extra_keyword_is_not_a_positional_only_default(tmp_path):
    text = "def f(x=1, /, **options): pass\nf(2, x=1)\nf(1, x=2)\n"
    hit, = inspect_text(tmp_path, text, "JE006")
    assert (hit["line"], hit["character"]) == (2, 2)


def test_utf16_unsaved_snapshot_and_no_project_execution(tmp_path):
    path = tmp_path / "hello.py"
    path.write_text("pass", encoding="utf8")
    trap = "from pathlib import Path; Path('executed').touch()\n"
    (tmp_path / "sitecustomize.py").write_text(trap, encoding="utf8")
    (tmp_path / "tokenize.py").write_text(trap, encoding="utf8")
    text = trap + "'🐍'; x = 4 / 0\n"
    results = inspect_files([path], ["JE005"], documents={str(path): text}, isolated=True)
    hit, = results["diagnostics"]
    assert hit["line"] == 1
    assert hit["character"] == 14
    assert hit["end"] == 15
    assert not (tmp_path / "executed").exists()
    assert path.read_text() == "pass"


def test_requirements_check_installed_distributions_without_imports(tmp_path):
    lines = "jeditor-imaginary-lib-for-tests>=0.1\npytest>=99999.0\npytest>=1\npytest[foo]>=1; python_version < '1.0'\n"
    req = inspect_text(tmp_path, lines, "JE001", "JE002", filename="requirements-dev.txt")
    assert [(hit["line"], hit["rule"]) for hit in req] == [(0, "JE001"), (1, "JE002")]
    project = "[project]\ndependencies = [\n 'jeditor-imaginary-lib-for-tests~=1.0',\n 'pytest<1.0',\n]\n"
    req = inspect_text(tmp_path, project, "JE001", "JE002", filename="pyproject.toml")
    assert [(hit["line"], hit["rule"]) for hit in req] == [(2, "JE001"), (3, "JE002")]


def test_notebook_locations_reference_code_cells_without_running_them(tmp_path):
    doc = {"cells": [{"cell_type": "code", "source": ["# first\n", "x = 1"]},
                     {"cell_type": "markdown", "source": "x = 2"},
                     {"cell_type": "code", "source": "def f():\n    x = 0\n"},
                     {"cell_type": "code", "source": "%time 1\nx = 4"}]}
    hit, = inspect_text(tmp_path, json.dumps(doc), "JE012", filename="notes.ipynb")
    assert (hit["cell"], hit["line"], hit["character"]) == (3, 1, 0)


def test_local_restructured_text_roles_and_docstrings(tmp_path):
    text = ".. role:: custom\n\n:custom:`good` :bad:`oops` :py:class:`int` :ref:`x`"
    hit, = inspect_text(tmp_path, text, "JE024", filename="index.rst")
    assert hit["line"] == 2
    assert hit["detail"] == "bad"
    hits = inspect_text(tmp_path, "'''Example :undefined:`sym`'''", "JE024")
    assert len(hits) == 1


def test_per_file_overrides_and_truncation(tmp_path):
    files = [tmp_path / name for name in ["a.py", "b.py", "c.py"]]
    for path in files:
        path.write_text("x = 1 / 0\ny = 2 / 0\n", encoding="utf8")
    report = inspect_files(files, ["JE005"], profiles={str(files[0]): []}, limit=3)
    assert report["truncated"]
    assert len(report["diagnostics"]) == 3
    assert all(Path(hit["path"]) != files[0] for hit in report["diagnostics"])


def test_bad_files_do_not_erase_other_results(tmp_path):
    files = [tmp_path / name for name in ["broken.py", "broken.ipynb", "good.py"]]
    for path in files:
        path.write_text("if", encoding="utf8")
    files[-1].write_text("4//0\n", encoding="utf8")
    report = inspect_files(files, ["JE005", "JE012"])
    assert report["skipped"] == 2
    assert len(report["diagnostics"]) == 1


def test_no_false_positives_for_rebindings_stubs_and_unrelated_types(tmp_path):
    text = """
import pandas as pd
from typing import cast
def work():
    ...
class C:
    def shared(self, value=3):
        def nested():
            pass
        return value
p = pd.DataFrame()
p = None
if p: pass
def f(z=3): return z
f = work
x = f(3)
y = work()
cast = work
z = cast(str, 1)
"""
    assert not inspect_text(tmp_path, text, "JE004", "JE006", "JE020", "JE021")


def test_simple_readers_and_scoped_imports(tmp_path):
    source = """import pandas as p
data = p.read_csv('table.csv')
assert data
chunks = p.read_csv('table.csv', chunksize=30)
if chunks: pass
lazy import os; import sys
a = globals()['sys']
"""
    assert [d["rule"] for d in inspect_text(tmp_path, source, "JE004", "JE010")] == ["JE004"]


def test_requirement_syntax_and_toml_locations(tmp_path):
    reqs = """not a package
./folder
not-valid~1
pytest~=1
pytest<2.*
pytest~=1.0.*
pytest>=1,<=99999
jeditor-dummy[dev] >= 1.0, < 2.0
"""
    hits = inspect_text(tmp_path, reqs, "JE001", "JE002", filename="requirements.txt")
    assert [(item["line"], item["rule"]) for item in hits] == [(7, "JE001")]
    pyproject = """[project]
description = 'jeditor-dummy'
dependencies = ['pytest>=1', 'jeditor-dummy']
"""
    hit, = inspect_text(tmp_path, pyproject, "JE001", filename="pyproject.toml")
    assert hit["line"] == 2


def test_non_ascii_cookie_must_be_early(tmp_path):
    assert not inspect_text(tmp_path, "\ufeffx='語'", "JE019")
    assert not inspect_text(tmp_path, "#!/bin/python\n# coding: utf-8\nx='語'", "JE019")
    assert len(inspect_text(tmp_path, "x=1\n# coding: utf-8\ny='語'", "JE019")) == 1


def test_annotations_do_not_create_notebook_values(tmp_path):
    doc = {"cells": [{"cell_type": "code", "source": "data: int"},
                     {"cell_type": "code", "source": "data = 2"}]}
    assert not inspect_text(tmp_path, json.dumps(doc), "JE012", filename="notes.ipynb")
    doc["metadata"] = {"kernelspec": {"language": "julia"}}
    doc["cells"][0]["source"] = "data = 1"
    assert not inspect_text(tmp_path, json.dumps(doc), "JE012", filename="notes.ipynb")
