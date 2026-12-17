"""使用臨時本機資料庫驗證 PostgreSQL 輔助程式 / Exercise the bridge on a disposable loopback database."""

import json
import os
import secrets
import shutil
import socket
import subprocess
import sys
from pathlib import Path

import pytest

HELPER = Path(__file__).resolve().parents[2] / "native/core/DatabaseBridge.py"


@pytest.fixture(scope="module")
def cluster_directory(tmp_path_factory: pytest.TempPathFactory):
    if os.name != "nt":
        yield tmp_path_factory.mktemp("postgres")
        return
    # Windows 的 initdb 以受限權杖執行，無法讀取 pytest 的私有暫存資料夾。
    # Windows initdb runs with a restricted token that cannot read pytest's private temp directories.
    parent = Path(__file__).resolve().parents[2] / "build"
    root = parent / ("pg-test-" + secrets.token_hex(12))
    root.mkdir(parents=True)
    try:
        yield root
    finally:
        if root.resolve().parent == parent.resolve():
            shutil.rmtree(root)


@pytest.fixture(scope="module")
def local_pg(cluster_directory: Path):
    pytest.importorskip("psycopg")
    pg = pytest.importorskip("pgserver")
    root = cluster_directory
    binaries = Path(pg.__file__).parent / "pginstall" / "bin"
    ext = ".exe" if os.name == "nt" else ""
    password = secrets.token_urlsafe()
    pwfile = root / "pw"
    pwfile.write_text(password + "\n", encoding="ascii")
    data = root / "cluster"
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    subprocess.run([binaries / ("initdb" + ext), "-D", data, "-U", "jeditor", "-A", "scram-sha-256",
                    "--pwfile", pwfile, "--encoding=UTF8", "--no-locale", "--no-sync"], check=True, timeout=45)
    pwfile.unlink()
    ctl = [binaries / ("pg_ctl" + ext), "-D", data, "-w", "-t", "30"]
    opts = f"-p {port} -h 127.0.0.1 -F"
    if os.name != "nt":
        opts += " -k ''"
    subprocess.run([*ctl, "-l", root / "log", "-o", opts, "start"], check=True, timeout=45)
    try:
        source = {"driver": "postgresql", "database": "postgres", "host": "127.0.0.1", "port": port, "user": "jeditor"}
        yield {"source": source, "password": password}
    finally:
        subprocess.run([*ctl, "-m", "fast", "stop"], check=True, timeout=45)


def query(local_pg, operation, sql="", table=""):
    message = dict(local_pg, operation=operation, sql=sql, schema="public", table=table)
    result = subprocess.run(
        [sys.executable, "-I", "-c", HELPER.read_text(encoding="utf-8")],
        input=json.dumps(message).encode(), capture_output=True, check=True, timeout=15,
    )
    return json.loads(result.stdout)


def test_read_only_streams_and_explicit_commits(local_pg):
    name = 'items"quoted'
    assert "error" not in query(local_pg, "commit", 'CREATE TABLE "items""quoted" (label text)')
    assert "error" in query(local_pg, "query", 'DROP TABLE "items""quoted"')
    assert "error" in query(local_pg, "commit", "SELECT 1; SELECT 2")
    assert ["public", name, "BASE TABLE"] in query(local_pg, "catalog")["rows"]
    assert query(local_pg, "describe", table=name)["rows"][0][:2] == ["label", "text"]
    assert query(local_pg, "commit", """INSERT INTO "items""quoted" VALUES ('雪')""")["affected"] == 1
    assert query(local_pg, "browse", table=name)["rows"] == [["雪"]]
    assert query(local_pg, "query", "SELECT * FROM generate_series(1, 10000)")["truncated"]


def test_empty_results_and_nulls(local_pg):
    empty = query(local_pg, "query", "SELECT 1 AS n WHERE false")
    assert empty["columns"] == ["n"]
    assert empty["rows"] == []
    assert query(local_pg, "query", "SHOW transaction_read_only")["rows"] == [["on"]]
    assert query(local_pg, "query", "EXPLAIN SELECT 1")["rows"]
    assert "error" in query(local_pg, "query", "SELECT 1; SELECT 2")
    assert query(local_pg, "query", "SELECT NULL")["rows"] == [[None]]
