"""A quiet LSP peer. Tests deliver responses in the order they need via LspClient."""

import json
import sys


def messages():
    while line := sys.stdin.buffer.readline():
        if not line.startswith(b"Content-Length: "):
            continue
        length = int(line.split(b":")[1])
        while sys.stdin.buffer.readline() not in (b"\r\n", b"\n", b""):
            pass
        yield json.loads(sys.stdin.buffer.read(length))


def reply(request, result):
    payload = json.dumps({"jsonrpc": "2.0", "id": request["id"], "result": result}).encode()
    sys.stdout.buffer.write(f"Content-Length: {len(payload)}\r\n\r\n".encode() + payload)
    sys.stdout.buffer.flush()


for message in messages():
    method = message.get("method")
    if method == "initialize":
        capabilities = {
            "textDocumentSync": 1 if sys.argv[1] == "tailwind" else 2,
            "codeActionProvider": {"resolveProvider": True},
            "documentSymbolProvider": True,
        }
        if sys.argv[1] == "eslint":
            capabilities["workspace"] = {"workspaceFolders": {"changeNotifications": True}}
        reply(message, {"capabilities": capabilities})
    elif method == "shutdown":
        reply(message, None)
    elif method == "exit":
        break
