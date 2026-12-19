"""資料庫連線僅存活一個請求 / One database connection per request."""

import contextlib
import json
import re
import sqlite3
import sys
from pathlib import Path

MAX_ROWS = 1000
MAX_COLUMNS = 100
MAX_CHARS = 4096
MAX_TOTAL = 512 * 1024
TIMEOUT = 10
MAX_SQLITE_RECORD = 16 * 1024 * 1024
LOOPBACK = {"127.0.0.1", "localhost", "::1"}

# 設定裡的驅動程式名稱對應 SQL 方言 / Each settings driver name maps to an SQL dialect.
DIALECTS = {"sqlite": "sqlite", "postgresql": "pg", "mysql": "mysql"}
MISSING_DRIVER = {
    "postgresql": "PostgreSQL requires psycopg 3 in the selected Python interpreter.",
    "mysql": "MySQL and MariaDB require PyMySQL in the selected Python interpreter (pip install PyMySQL).",
}

# MySQL 的 DDL 會隱含提交，唯讀交易之外再限制開頭關鍵字；可執行註解（/*! 與 /*M!）不算註解。
# MySQL DDL commits implicitly, so read-only runs also check the leading keyword. Executable comments
# (/*! and /*M!) do not count as comments.
MYSQL_READ = re.compile(
    r"(?:\s+|--[^\n]*|#[^\n]*|/\*(?!!|M!).*?\*/|\()*(?:SELECT|WITH|SHOW|EXPLAIN|DESCRIBE|DESC|TABLE|VALUES)\b",
    re.IGNORECASE | re.DOTALL,
)
MYSQL_FILE = re.compile(r"\bINTO\s+(?:OUTFILE|DUMPFILE)\b", re.IGNORECASE)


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


def server_fields(source):
    dbname, host = source["database"], source["host"]
    if "=" in dbname or "://" in dbname or not host or "," in host:
        raise ValueError("Use individual connection fields.")
    return dbname, host


def postgres_connection(source, password, writable):
    import psycopg  # noqa: PLC0415

    dbname, host = server_fields(source)
    local = host in LOOPBACK
    db = psycopg.connect(host=host, port=source["port"], user=source["user"], dbname=dbname,
                         password=password, connect_timeout=TIMEOUT, sslmode="prefer" if local else "verify-full")
    db.read_only = not writable
    return db


def mysql_connection(source, password, writable):
    import ssl  # noqa: PLC0415

    import pymysql  # noqa: PLC0415

    dbname, host = server_fields(source)
    local = host in LOOPBACK
    # 遠端主機與 PostgreSQL 的 verify-full 相同：驗證憑證與主機名稱。
    # Remote hosts get the same checks as PostgreSQL's verify-full: certificate and host name.
    tls = {} if local else {"ssl": ssl.create_default_context()}
    db = pymysql.connect(host=host, port=source["port"], user=source["user"], database=dbname,
                         password=password.encode(), connect_timeout=TIMEOUT, charset="utf8mb4",
                         local_infile=False, defer_connect=True, **tls)
    # 舊版 PyMySQL 在伺服器不支援 TLS 時會改用明文，密碼可能外洩。
    # Older PyMySQL falls back to plain text when the server lacks TLS, which could expose the password.
    if not local and not getattr(db, "_ssl_required", False):
        raise ValueError("Update PyMySQL: this version cannot require TLS for remote hosts.")
    db.connect()
    if not writable:
        with contextlib.closing(db.cursor()) as cursor:
            cursor.execute("SET SESSION TRANSACTION READ ONLY")
    return db


def connect(dialect, source, request):
    if dialect == "sqlite":
        return sqlite_connection(source["database"], request["operation"])
    password, writable = request.get("password", ""), request["operation"] == "commit"
    if dialect == "pg":
        return postgres_connection(source, password, writable)
    return mysql_connection(source, password, writable)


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

# MySQL 的結構描述就是連線的資料庫；其他資料庫的參照表格加上資料庫名稱。
# A MySQL schema is the connected database. A referenced table elsewhere keeps its database prefix.
MYSQL_SCHEMA = (
    "SELECT c.table_name, c.column_name, c.column_type, c.column_key = 'PRI', "
    "CASE WHEN k.referenced_table_schema = c.table_schema THEN k.referenced_table_name "
    "ELSE CONCAT(k.referenced_table_schema, '.', k.referenced_table_name) END, k.referenced_column_name "
    "FROM information_schema.columns c LEFT JOIN information_schema.key_column_usage k "
    "ON k.table_schema = c.table_schema AND k.table_name = c.table_name AND k.column_name = c.column_name "
    "AND k.referenced_table_name IS NOT NULL "
    "WHERE c.table_schema = DATABASE() ORDER BY c.table_name, c.ordinal_position"
)

CATALOG = {
    "sqlite": "SELECT 'main', name, type FROM sqlite_master WHERE type IN ('table','view') "
              "AND name NOT LIKE 'sqlite\\_%' ESCAPE '\\' ORDER BY name",
    "pg": "SELECT table_schema, table_name, table_type FROM information_schema.tables "
          "WHERE table_schema NOT IN ('pg_catalog', 'information_schema') ORDER BY 1, 2",
    "mysql": "SELECT table_schema, table_name, table_type FROM information_schema.tables "
             "WHERE table_schema = DATABASE() ORDER BY 1, 2",
}

# 每列：表格、欄位、型別、是否主鍵、參照的表格與欄位
# Per row: table, column, type, primary key, referenced table and column.
SCHEMA = {
    "sqlite": "SELECT m.name, p.name, p.type, p.pk, f.\"table\", f.\"to\" FROM sqlite_master m "
              "JOIN pragma_table_info(m.name) p LEFT JOIN pragma_foreign_key_list(m.name) f ON f.\"from\" = p.name "
              "WHERE m.type = 'table' AND m.name NOT LIKE 'sqlite\\_%' ESCAPE '\\' ORDER BY m.name, p.cid",
    "pg": PG_SCHEMA,
    "mysql": MYSQL_SCHEMA,
}

# MySQL 8 的 information_schema 欄名是大寫，別名讓表頭與 PostgreSQL 一致。
# MySQL 8 reports information_schema column names in upper case. Aliases match the PostgreSQL headers.
DESCRIBE = {
    "pg": "SELECT column_name, data_type, is_nullable, column_default FROM information_schema.columns "
          "WHERE table_schema = %s AND table_name = %s ORDER BY ordinal_position",
    "mysql": "SELECT column_name AS column_name, column_type AS data_type, is_nullable AS is_nullable, "
             "column_default AS column_default, column_key AS column_key FROM information_schema.columns "
             "WHERE table_schema = %s AND table_name = %s ORDER BY ordinal_position",
}


def identifier(value, dialect):
    # 驅動程式不接受把表格名稱當值參數 / A table identifier cannot be bound as a parameter.
    quote = "`" if dialect == "mysql" else '"'
    return quote + value.replace(quote, quote * 2) + quote


def catalog_statement(_request, dialect):
    return CATALOG[dialect], ()


def schema_statement(_request, dialect):
    return SCHEMA[dialect], ()


def describe_statement(request, dialect):
    if dialect == "sqlite":
        return ("SELECT name, type, \"notnull\", dflt_value, pk FROM pragma_table_info(?)", (request["table"],))
    return DESCRIBE[dialect], (request["schema"], request["table"])


def browse_statement(request, dialect):
    schema = identifier("main" if dialect == "sqlite" else request["schema"], dialect)
    table = identifier(request["table"], dialect)
    limit = "?" if dialect == "sqlite" else "%s"
    return f"SELECT * FROM {schema}.{table} LIMIT {limit}", (MAX_ROWS + 1,)  # noqa: S608


def raw_statement(request, _dialect):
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


def statement(request, dialect):
    builder = STATEMENTS.get(request["operation"])
    if builder is None:
        raise ValueError("Unknown database operation.")
    return builder(request, dialect)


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


def sqlite_execute(db, sql, args, writable):
    with contextlib.closing(db.cursor()) as cursor:
        cursor.execute(sql, args)
        result = collect(cursor, cursor if cursor.description else ())
    if writable:
        db.commit()
    return result


def pg_execute(db, sql, args, writable):
    if not writable:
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
        cursor.execute(sql, args or None, prepare=True)
        result = collect(cursor, cursor if cursor.description else ())
    db.commit()
    return result


def check_mysql_read(sql):
    if not MYSQL_READ.match(sql) or MYSQL_FILE.search(sql):
        raise ValueError("Run read-only accepts SELECT, WITH, SHOW, EXPLAIN, DESCRIBE, TABLE and VALUES. "
                         "Use Write for other statements.")


def mysql_execute(db, sql, args, writable):
    # 沒有參數時傳 None，PyMySQL 才不會把 SQL 中的 % 當成格式字元。
    # Pass None without arguments so PyMySQL leaves any % in the SQL alone.
    if writable:
        with contextlib.closing(db.cursor()) as cursor:
            cursor.execute(sql, args or None)
            result = collect(cursor, cursor if cursor.description else ())
        db.commit()
        return result
    check_mysql_read(sql)
    import pymysql.cursors  # noqa: PLC0415

    # 串流游標關閉時會讀完剩下的列，所以保持開啟，由關閉連線捨棄它們。
    # Closing an unbuffered cursor drains every remaining row, so leave it open and drop them with the connection.
    cursor = db.cursor(pymysql.cursors.SSCursor)
    cursor.execute(sql, args or None)
    return collect(cursor, cursor)


EXECUTORS = {"sqlite": sqlite_execute, "pg": pg_execute, "mysql": mysql_execute}


def execute(db, request, dialect):
    sql, args = statement(request, dialect)
    return EXECUTORS[dialect](db, sql, args, request["operation"] == "commit")


def run(request):
    source = request["source"]
    dialect = DIALECTS.get(source["driver"])
    if dialect is None:
        raise ValueError("Unknown database driver.")
    with contextlib.closing(connect(dialect, source, request)) as db:
        return execute(db, request, dialect)


def main():
    request = json.loads(sys.stdin.buffer.read())
    try:
        result = run(request)
    except ImportError:
        driver = request.get("source", {}).get("driver")
        result = {"error": MISSING_DRIVER.get(driver, "The selected Python interpreter lacks the database driver.")}
    except Exception as exc:
        message = str(exc).splitlines()[0] if str(exc) else type(exc).__name__
        password = request.get("password")
        if password:
            message = message.replace(password, "****")
        result = {"error": message[:MAX_CHARS]}
    sys.stdout.buffer.write(json.dumps(result, ensure_ascii=False).encode("utf-8"))


if __name__ == "__main__":
    main()
