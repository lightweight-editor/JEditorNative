"""MySQL 輔助程式：離線檢查語句與連線選項，設定伺服器時再實測。

Check the MySQL statements and connection options offline, and against a server when one is configured.
Set JEDITOR_TEST_MYSQL to a JSON object with host, port, user, password and database to run the live tests.
"""

import importlib.util
import json
import os
import secrets
import ssl
import subprocess
import sys
import types
from pathlib import Path

import pytest

HELPER = Path(__file__).resolve().parents[2] / "native/core/DatabaseBridge.py"


@pytest.fixture(scope="module")
def bridge():
    spec = importlib.util.spec_from_file_location("database_bridge", HELPER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def run_helper(message: dict) -> dict:
    result = subprocess.run(
        [sys.executable, "-I", "-c", HELPER.read_text(encoding="utf-8")],
        input=json.dumps(message).encode(), capture_output=True, check=True, timeout=30,
    )
    return json.loads(result.stdout)


def test_statements_quote_identifiers_with_backticks(bridge) -> None:
    request = {"operation": "browse", "schema": "shop`db", "table": 'line`items"'}
    assert bridge.statement(request, "mysql") == ('SELECT * FROM `shop``db`.`line``items"` LIMIT %s', (1001,))
    assert bridge.statement(request, "pg")[0] == 'SELECT * FROM "shop`db"."line`items""" LIMIT %s'
    sql, args = bridge.statement(dict(request, operation="describe"), "mysql")
    assert "table_schema = %s AND table_name = %s" in sql
    assert args == ("shop`db", 'line`items"')
    assert "DATABASE()" in bridge.statement({"operation": "catalog"}, "mysql")[0]
    assert "DATABASE()" in bridge.statement({"operation": "schema"}, "mysql")[0]


@pytest.mark.parametrize("sql", [
    "SELECT 1", "  -- note\nSHOW TABLES", "# note\nEXPLAIN SELECT 1", "/* c */ (SELECT 1) UNION (SELECT 2)",
    "with t as (select 1) select * from t", "DESC t", "TABLE t", "VALUES ROW(1)",
])
def test_read_only_accepts_reads(bridge, sql: str) -> None:
    bridge.check_mysql_read(sql)


@pytest.mark.parametrize("sql", [
    "DROP TABLE t", "/*! DROP TABLE t */", "/*M!100000 DROP TABLE t */", "SELECT 1 INTO OUTFILE '/tmp/x'",
    "SET SESSION TRANSACTION READ WRITE", "LOAD DATA LOCAL INFILE 'x' INTO TABLE t", "SELECTED", "",
])
def test_read_only_rejects_other_statements(bridge, sql: str) -> None:
    with pytest.raises(ValueError, match="Write"):
        bridge.check_mysql_read(sql)


class FakeConnection:
    def __init__(self, enforces_tls: bool, **options) -> None:
        self.options = options
        self.statements = []
        self.connected = False
        if enforces_tls:
            self._ssl_required = "ssl" in options

    def connect(self) -> None:
        self.connected = True

    def cursor(self, *_):
        return types.SimpleNamespace(execute=lambda sql, args=None: self.statements.append((sql, args)),
                                     close=lambda: None)


def fake_driver(monkeypatch, enforces_tls: bool = True) -> list:
    made = []

    def connect(**options):
        made.append(FakeConnection(enforces_tls, **options))
        return made[-1]

    monkeypatch.setitem(sys.modules, "pymysql", types.SimpleNamespace(connect=connect))
    return made


def source(host: str) -> dict:
    return {"driver": "mysql", "host": host, "port": 3306, "user": "reader", "database": "shop"}


def test_remote_connections_verify_tls_and_read_only_sessions(bridge, monkeypatch) -> None:
    made = fake_driver(monkeypatch)
    db = bridge.mysql_connection(source("db.example.test"), "雪", writable=False)
    context = db.options["ssl"]
    assert isinstance(context, ssl.SSLContext)
    assert context.verify_mode == ssl.CERT_REQUIRED and context.check_hostname
    assert db.options["password"] == "雪".encode()
    assert not db.options["local_infile"]
    assert db.connected
    assert db.statements == [("SET SESSION TRANSACTION READ ONLY", None)]
    local = bridge.mysql_connection(source("localhost"), "", writable=True)
    assert "ssl" not in local.options
    assert local.statements == []
    assert len(made) == 2


def test_old_driver_without_enforced_tls_is_refused_for_remote_hosts(bridge, monkeypatch) -> None:
    made = fake_driver(monkeypatch, enforces_tls=False)
    with pytest.raises(ValueError, match="TLS"):
        bridge.mysql_connection(source("db.example.test"), "secret", writable=False)
    assert not made[0].connected
    assert bridge.mysql_connection(source("127.0.0.1"), "secret", writable=False).connected
    with pytest.raises(ValueError, match="individual"):
        bridge.mysql_connection(dict(source("a,b"), database="x"), "", writable=False)


def test_missing_driver_names_pymysql() -> None:
    if importlib.util.find_spec("pymysql") is not None:
        pytest.skip("PyMySQL is installed")
    result = run_helper({"source": source("127.0.0.1"), "operation": "catalog", "password": "p"})
    assert "PyMySQL" in result["error"]


@pytest.fixture(scope="module")
def server():
    pytest.importorskip("pymysql")
    settings = os.environ.get("JEDITOR_TEST_MYSQL")
    if not settings:
        pytest.skip("Set JEDITOR_TEST_MYSQL to test against a MySQL or MariaDB server")
    config = json.loads(settings)
    connection = {key: config[key] for key in ("host", "port", "user", "database")}
    table = "items`" + secrets.token_hex(4)
    yield {"source": dict(connection, driver="mysql"), "password": config["password"], "table": table}
    query({"source": dict(connection, driver="mysql"), "password": config["password"]}, "commit",
          "DROP TABLE IF EXISTS `" + table.replace("`", "``") + "`")


def query(server, operation, sql="", table=""):
    message = {"source": server["source"], "password": server["password"], "operation": operation, "sql": sql,
               "schema": server["source"]["database"], "table": table}
    return run_helper(message)


def test_live_read_only_and_explicit_commits(server) -> None:
    name = server["table"]
    quoted = "`" + name.replace("`", "``") + "`"
    assert "error" not in query(server, "commit", f"CREATE TABLE {quoted} (label text)")
    assert "error" in query(server, "query", f"DROP TABLE {quoted}")
    assert "error" in query(server, "query", f"WITH x AS (SELECT 1) DELETE FROM {quoted}")
    assert "error" in query(server, "commit", "SELECT 1; SELECT 2")
    assert [server["source"]["database"], name, "BASE TABLE"] in query(server, "catalog")["rows"]
    assert query(server, "describe", table=name)["rows"][0][:2] == ["label", "text"]
    assert query(server, "commit", f"INSERT INTO {quoted} VALUES ('雪')")["affected"] == 1
    assert query(server, "browse", table=name)["rows"] == [["雪"]]
    assert query(server, "query", f"SELECT label FROM {quoted} WHERE label LIKE '%'")["rows"] == [["雪"]]
    numbers = "WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 100) SELECT a.i FROM n a, n b"
    assert query(server, "query", numbers)["truncated"]
    assert any(row[0] == name for row in query(server, "schema")["rows"])


def test_live_empty_results_and_nulls(server) -> None:
    empty = query(server, "query", "SELECT 1 AS n FROM DUAL WHERE false")
    assert empty["columns"] == ["n"]
    assert empty["rows"] == []
    assert query(server, "query", "SELECT NULL")["rows"] == [[None]]
    assert "error" in query(server, "query", "SELECT 1; SELECT 2")
