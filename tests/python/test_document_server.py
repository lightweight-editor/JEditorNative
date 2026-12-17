"""Exercise the document server as a stdio client, including full-text changes."""

import json
import os
import subprocess
from pathlib import Path

import pytest


def frame(message: dict) -> bytes:
    data = json.dumps({"jsonrpc": "2.0", **message}, ensure_ascii=False).encode()
    return f"Content-Length: {len(data)}\r\n\r\n".encode() + data


def exchange(language: str, initial: str, changed: str) -> list[dict]:
    exe = Path(os.getenv("JEDITOR_TEST_DOCS", "build/native/Release/JEditorDocs.exe")).resolve()
    if not exe.is_file():
        pytest.skip("Build JEditorDocs or set JEDITOR_TEST_DOCS")
    doc = {"uri": "file:///a"}
    messages = [
        {"id": 1, "method": "initialize", "params": {}},
        {"method": "textDocument/didOpen",
         "params": {"textDocument": {**doc, "languageId": language, "text": initial, "version": 1}}},
        {"method": "textDocument/didChange",
         "params": {"textDocument": {**doc, "version": 2}, "contentChanges": [{"text": changed}]}},
        *[{"id": i, "method": "textDocument/" + method, "params": {"textDocument": doc}}
          for i, method in enumerate(("documentSymbol", "completion", "foldingRange"), 2)],
        {"method": "textDocument/didClose", "params": {"textDocument": doc}},
        {"id": 5, "method": "shutdown"},
        {"method": "exit"},
    ]
    output = subprocess.run([str(exe), language], input=b"".join(map(frame, messages)), capture_output=True,
                            timeout=10, check=True).stdout
    replies = []
    while output:
        header, _, output = output.partition(b"\r\n\r\n")
        size = int(header.removeprefix(b"Content-Length: "))
        replies.append(json.loads(output[:size]))
        output = output[size:]
    assert replies[0]["result"]["capabilities"]["textDocumentSync"] == 1
    assert replies[1]["params"]["diagnostics"]
    assert replies[2]["params"]["diagnostics"] == []
    assert replies[6]["params"]["diagnostics"] == []
    assert replies[7]["result"] is None
    return replies


def test_json_and_comments() -> None:
    text = '{\n "網址": "https://example.org/*", // keep\n}'
    strict = exchange("json", text, '{"a": true}')
    assert "null" in [item["label"] for item in strict[4]["result"]]
    relaxed = exchange("jsonc", "/*", text)
    assert relaxed[3]["result"][0]["name"] == "網址"
    assert relaxed[5]["result"] == [{"startLine": 0, "endLine": 2}]


def test_jsonc_preserves_key_ranges_and_strict_errors() -> None:
    text = r'{"🎲": 1, "\u4e2d" /* title */ : true, "🎲":2,}'
    replies = exchange("jsonc", '{"bad": 12 34}', text)
    assert replies[1]["params"]["diagnostics"][0]["range"]["start"] == {"line": 0, "character": 11}
    entries = replies[3]["result"]
    assert [item["name"] for item in entries] == ["🎲", "中", "🎲"]
    assert entries[1]["selectionRange"] == {
        "start": {"line": 0, "character": 11},
        "end": {"line": 0, "character": 17},
    }


def test_markdown() -> None:
    replies = exchange("markdown", "~~~\n", "# 一 Two\n~~~py\n# hidden\n~~~\n")
    assert [item["name"] for item in replies[3]["result"]] == ["一 Two"]
    assert replies[4]["result"][0]["label"] == "一-two"
    assert {"startLine": 1, "endLine": 3} in replies[5]["result"]
