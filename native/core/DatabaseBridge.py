"""資料庫連線僅存活一個請求 / One database connection per request."""

import contextlib
import json
import sqlite3
import sys
from pathlib import Path

MAX_ROWS = 1000
MAX_COLUMNS = 100
MAX_CHARS = 4096
MAX_TOTAL = 512 * 1024
TIMEOUT = 10
MAX_SQLITE_RECORD = 16 * 1024 * 1024


def sqlite_connection(filename, operation):
    path = Path(filename)
    if not path.is_absolute():
        raise ValueError("Choose an absolute database path.")
    if operation == "create":
        # 新檔只准排他建立，不覆寫現有資料庫 / Create exclusively, never overwrite an existing database.
        path.open("xb").close()
    writable = operation in {"commit", "create"}
    mode = "rw" if writable else "ro"
    db = sqlite3.connect(path.as_uri() + "?mode=" + mode, uri=True, timeout=TIMEOUT)
    if hasattr(db, "setlimit"):
        db.setlimit(sqlite3.SQLITE_LIMIT_LENGTH, MAX_SQLITE_RECORD)
    db.execute("PRAGMA trusted_schema = OFF")
    if operation == "create":
        db.execute("PRAGMA user_version = 0")
    if not writable:
        db.execute("PRAGMA query_only = ON")
    # 唯讀連線也可能使用 ATTACH 或 VACUUM INTO 建立其他檔案。
    # Even a read-only database could otherwise create other files via ATTACH or VACUUM INTO.
    blocked = {sqlite3.SQLITE_ATTACH, sqlite3.SQLITE_DETACH}
    db.set_authorizer(lambda action, *_: sqlite3.SQLITE_DENY if action in blocked else sqlite3.SQLITE_OK)
    return db


def postgres_connection(source, password, writable):
    import psycopg  # noqa: PLC0415

    dbname, host = source["database"], source["host"]
    if "=" in dbname or "://" in dbname or not host or "," in host:
        raise ValueError("Use individual connection fields.")
    local = host in {"127.0.0.1", "localhost", "::1"}
    db = psycopg.connect(host=host, port=source["port"], user=source["user"], dbname=dbname,
                         password=password, connect_timeout=TIMEOUT, sslmode="prefer" if local else "verify-full")
    db.read_only = not writable
    return db


PG_SCHEMA = (
    "SELECT c.table_schema || '.' || c.table_name, c.column_name, c.data_type, "
    "CASE WHEN pk.column_name IS NULL THEN 0 ELSE 1 END, fk.target_table, fk.target_column "
    "FROM information_schema.columns c "
    "LEFT JOIN (SELECT k.table_schema, k.table_name, k.column_name FROM information_schema.table_constraints t "
    "JOIN information_schema.key_column_usage k ON t.constraint_name = k.constraint_name "
    "AND t.table_schema = k.table_schema WHERE t.constraint_type = 'PRIMARY KEY') pk "
    "ON pk.table_schema = c.table_schema AND pk.table_name = c.table_name AND pk.column_name = c.column_name "
    "LEFT JOIN (SELECT k.table_schema, k.table_name, k.column_name, "
    "u.table_schema || '.' || u.table_name AS target_table, u.column_name AS target_column "
    "FROM information_schema.table_constraints t JOIN information_schema.key_column_usage k "
    "ON t.constraint_name = k.constraint_name AND t.table_schema = k.table_schema "
    "JOIN information_schema.constraint_column_usage u ON t.constraint_name = u.constraint_name "
    "AND t.table_schema = u.constraint_schema WHERE t.constraint_type = 'FOREIGN KEY') fk "
    "ON fk.table_schema = c.table_schema AND fk.table_name = c.table_name AND fk.column_name = c.column_name "
    "WHERE c.table_schema NOT IN ('pg_catalog', 'information_schema') ORDER BY 1, c.ordinal_position"
)


def identifier(value):
    # 驅動程式不接受把表格名稱當值參數 / A table identifier cannot be bound as a parameter.
    return '"' + value.replace('"', '""') + '"'


def catalog_statement(_request, pg):
    if pg:
        return ("SELECT table_schema, table_name, table_type FROM information_schema.tables "
                "WHERE table_schema NOT IN ('pg_catalog', 'information_schema') ORDER BY 1, 2", ())
    return ("SELECT 'main', name, type FROM sqlite_master WHERE type IN ('table','view') "
            "AND name NOT LIKE 'sqlite\\_%' ESCAPE '\\' ORDER BY name", ())


def schema_statement(_request, pg):
    # 每列：表格、欄位、型別、是否主鍵、參照的表格與欄位
    # Per row: table, column, type, primary key, referenced table and column.
    if pg:
        return (PG_SCHEMA, ())
    return ("SELECT m.name, p.name, p.type, p.pk, f.\"table\", f.\"to\" FROM sqlite_master m "
            "JOIN pragma_table_info(m.name) p LEFT JOIN pragma_foreign_key_list(m.name) f ON f.\"from\" = p.name "
            "WHERE m.type = 'table' AND m.name NOT LIKE 'sqlite\\_%' ESCAPE '\\' ORDER BY m.name, p.cid", ())


def describe_statement(request, pg):
    if pg:
        return ("SELECT column_name, data_type, is_nullable, column_default FROM information_schema.columns "
                "WHERE table_schema = %s AND table_name = %s ORDER BY ordinal_position",
                (request["schema"], request["table"]))
    return ("SELECT name, type, \"notnull\", dflt_value, pk FROM pragma_table_info(?)", (request["table"],))


def browse_statement(request, pg):
    schema = identifier(request["schema"] if pg else "main")
    table = identifier(request["table"])
    limit = "%s" if pg else "?"
    return f"SELECT * FROM {schema}.{table} LIMIT {limit}", (MAX_ROWS + 1,)  # noqa: S608


def raw_statement(request, _pg):
    return request["sql"], ()


# 每種操作各自產生 SQL，分派表讓單一函式不必有一長串分支
# Each operation builds its own SQL; the dispatch table keeps any one function from a long branch chain.
STATEMENTS = {
    "catalog": catalog_statement,
    "create": catalog_statement,
    "schema": schema_statement,
    "describe": describe_statement,
    "browse": browse_statement,
    "query": raw_statement,
    "commit": raw_statement,
}


def statement(request, pg):
    builder = STATEMENTS.get(request["operation"])
    if builder is None:
        raise ValueError("Unknown database operation.")
    return builder(request, pg)


def cell(value):
    if value is None:
        return None
    if isinstance(value, (bytes, bytearray, memoryview)):
        data = bytes(value[:MAX_CHARS // 2 + 1])
        return "0x" + data.hex()
    return str(value)


def collect(cursor, rows):
    result = {"columns": [], "rows": [], "affected": -1, "truncated": False}
    remaining = MAX_TOTAL
    for row in rows:
        if len(result["rows"]) == MAX_ROWS:
            result["truncated"] = True
            break
        values = []
        for x in row[:MAX_COLUMNS]:
            value = cell(x)
            if value is not None:
                if len(value) > MAX_CHARS:
                    value = value[:MAX_CHARS] + "…"
                    result["truncated"] = True
                remaining -= len(value)
            values.append(value)
        if remaining < 0:
            result["truncated"] = True
            break
        result["rows"].append(values)
    if cursor.description:
        result["columns"] = [desc[0][:MAX_CHARS] for desc in cursor.description[:MAX_COLUMNS]]
        if len(cursor.description) > MAX_COLUMNS:
            result["truncated"] = True
    else:
        result["affected"] = cursor.rowcount
    return result


def execute(db, request, pg):
    sql, args = statement(request, pg)
    writable = request["operation"] == "commit"
    if pg and not writable:
        # SHOW 與 EXPLAIN 不支援 DECLARE CURSOR。查詢則以有名稱的遊標取得空表的欄名。
        # SHOW and EXPLAIN cannot use DECLARE CURSOR. A named cursor keeps column metadata even for zero rows.
        if sql.lstrip().upper().startswith(("SHOW ", "EXPLAIN ")):
            with db.cursor() as cursor, contextlib.closing(cursor.stream(sql, args or None)) as rows:
                return collect(cursor, rows)
        with db.cursor(name="jeditor_preview") as cursor:
            cursor.itersize = 16
            cursor.execute(sql, args or None)
            return collect(cursor, cursor)
    with contextlib.closing(db.cursor()) as cursor:
        if pg:
            cursor.execute(sql, args or None, prepare=True)
        else:
            cursor.execute(sql, args)
        result = collect(cursor, cursor if cursor.description else ())
    if writable:
        db.commit()
    return result


def run(request):
    source = request["source"]
    operation = request["operation"]
    pg = source["driver"] == "postgresql"
    if pg:
        connection = postgres_connection(source, request.get("password", ""), operation == "commit")
    elif source["driver"] == "sqlite":
        connection = sqlite_connection(source["database"], operation)
    else:
        raise ValueError("Unknown database driver.")
    with contextlib.closing(connection) as db:
        return execute(db, request, pg)


def main():
    request = json.loads(sys.stdin.buffer.read())
    try:
        result = run(request)
    except ImportError:
        result = {"error": "PostgreSQL requires psycopg 3 in the selected Python interpreter."}
    except Exception as exc:
        message = str(exc).splitlines()[0] if str(exc) else type(exc).__name__
        password = request.get("password")
        if password:
            message = message.replace(password, "****")
        result = {"error": message[:MAX_CHARS]}
    sys.stdout.buffer.write(json.dumps(result, ensure_ascii=False).encode("utf-8"))


if __name__ == "__main__":
    main()
