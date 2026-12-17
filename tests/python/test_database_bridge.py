"""以本機 SQLite 測試資料庫子程序 / Exercise the database helper against local SQLite fixtures."""

import json
import subprocess
import sys
from pathlib import Path

from pytest import fixture

HELPER = Path(__file__).resolve().parents[2] / "native/core/DatabaseBridge.py"


def request(path: Path, operation: str, sql: str = "", table: str = "", driver: str = "sqlite") -> dict:
    command = {"source": {"driver": driver, "database": str(path)}, "operation": operation, "sql": sql, "table": table}
    result = subprocess.run(
        [sys.executable, "-I", "-c", HELPER.read_text(encoding="utf-8")],
        input=json.dumps(command).encode(), capture_output=True, check=True, timeout=15,
    )
    return json.loads(result.stdout)


@fixture
def db(tmp_path: Path) -> Path:
    path = tmp_path / "數據 #.sqlite"
    assert not request(path, "create").get("error")
    assert "error" not in request(path, "commit", 'CREATE TABLE "weird""name" (文字 TEXT, number INTEGER)')
    return path


def test_create_does_not_overwrite_and_catalog_is_read_only(db: Path) -> None:
    original = db.read_bytes()
    assert "error" in request(db, "create")
    assert "error" in request(db, "query", 'DROP TABLE "weird""name"')
    assert "error" in request(db, "query", "DELETE FROM sqlite_master")
    assert request(db, "catalog")["rows"] == [["main", 'weird"name', "table"]]
    assert db.read_bytes() == original
    missing = db.with_name("missing")
    assert "error" in request(missing, "catalog")
    assert not missing.exists()


def test_identifier_binding_and_unicode_values(db: Path) -> None:
    name = 'weird"name'
    assert request(db, "commit", """INSERT INTO "weird""name" VALUES ('小貓', NULL)""")["affected"] == 1
    assert request(db, "describe", table=name)["rows"][0][:2] == ["文字", "TEXT"]
    assert request(db, "browse", table=name)["rows"] == [["小貓", None]]
    assert "error" in request(db, "browse", table=name + '"; DROP TABLE other; --')
    assert "error" in request(db, "commit", "SELECT 1; SELECT 2")
    assert request(db, "query", "SELECT X'CAFE', ''")["rows"] == [["0xcafe", ""]]


def test_read_only_blocks_side_files(db: Path) -> None:
    other = db.with_name("other").as_posix().replace("'", "''")
    assert "error" in request(db, "query", f"ATTACH DATABASE '{other}' AS other")
    assert "error" in request(db, "query", f"VACUUM INTO '{other}'")
    assert not Path(other).exists()


def test_bounds_and_errors(db: Path) -> None:
    query = "WITH RECURSIVE numbers(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM numbers) SELECT i FROM numbers"
    data = request(db, "query", query)
    assert data["truncated"]
    assert len(data["rows"]) == 1000
    assert request(db, "query", "SELECT zeroblob(10000)")["truncated"]
    if sys.version_info >= (3, 11):
        assert "error" in request(db, "query", "SELECT zeroblob(100000000)")
    assert request(db, "query", "SELECT " + ", ".join(["1"] * 101))["truncated"]
    assert "error" in request(db, "query", "SELECT * FROM missing")
    assert "error" in request(db, "query", "SELECT NULL", driver="unknown")
