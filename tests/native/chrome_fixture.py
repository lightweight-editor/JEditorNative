"""A single loopback page for the debugger test. No browser or HTTP server is started."""

import base64
import hashlib
import json
import re
import socket
import struct
import sys

PAGE_PATH = "/devtools/page/JEDITORTEST"
PAGE_URL = "http://localhost:5173/index.html"
SCRIPT_URL = "http://localhost:5173/add%20%E9%9B%AA.mjs?v=1"
TIMEOUT = 15


def accept_websocket(stream, client):
    assert stream.readline() == f"GET {PAGE_PATH} HTTP/1.1\r\n".encode()
    headers = {}
    while (line := stream.readline()) != b"\r\n":
        name, value = line.split(b":", 1)
        headers[name.lower()] = value.strip()
    # WebSocket 升級握手規定使用這個摘要。/ The WebSocket upgrade handshake specifies this digest.
    digest = hashlib.sha1(headers[b"sec-websocket-key"] + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11", usedforsecurity=False)
    client.sendall(
        b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "
        + base64.b64encode(digest.digest())
        + b"\r\n\r\n"
    )


def receive(stream):
    header = stream.read(2)
    if not header or header[0] == 0x88:
        return None
    assert header[0] == 0x81 and header[1] & 0x80
    length = header[1] & 0x7F
    assert length < 127
    if length == 126:
        length = struct.unpack("!H", stream.read(2))[0]
    mask = stream.read(4)
    return json.loads(bytes(byte ^ mask[i % 4] for i, byte in enumerate(stream.read(length))))


def send(client, packet):
    data = json.dumps(packet).encode()
    size = bytes([len(data)]) if len(data) < 126 else b"\x7e" + struct.pack("!H", len(data))
    client.sendall(b"\x81" + size + data)


def stop_at(client, line):
    frame = {
        "functionName": "add",
        "callFrameId": "local",
        "location": {"scriptId": "app", "lineNumber": line, "columnNumber": 4},
        "scopeChain": [{"type": "local", "object": {"objectId": "scope"}}],
    }
    params = {"callFrames": [frame], "reason": "other", "hitBreakpoints": ["first"] if line == 3 else []}
    send(client, {"method": "Debugger.paused", "params": params})


def result_for(method, params):
    if method == "Debugger.setBreakpointByUrl":
        assert params["lineNumber"] == 3
        assert re.fullmatch(params["urlRegex"], SCRIPT_URL)
        assert not re.fullmatch(params["urlRegex"], SCRIPT_URL.replace("localhost", "external.invalid"))
        return {"breakpointId": "first", "locations": []}
    if method == "Runtime.getProperties":
        assert params["objectId"] == "scope" and params["ownProperties"]
        return {
            "result": [
                {"name": "value", "writable": True, "value": {"type": "number", "value": 5}},
                {"name": "lazy", "get": {"type": "function"}},
            ]
        }
    if method == "Debugger.evaluateOnCallFrame":
        assert params["callFrameId"] == "local" and params["expression"] == "value + 2"
        return {"result": {"type": "number", "value": 7}}
    assert method in {
        "Page.enable",
        "Runtime.enable",
        "Debugger.enable",
        "Debugger.disable",
        "Debugger.setPauseOnExceptions",
        "Debugger.resume",
        "Debugger.stepOver",
        "Runtime.releaseObjectGroup",
    }, method
    return {}


def notify(client, method):
    if method == "Debugger.enable":
        send(client, {"method": "Debugger.scriptParsed", "params": {"scriptId": "app", "url": SCRIPT_URL}})
    elif method == "Debugger.setPauseOnExceptions":
        stop_at(client, 3)
    elif method == "Debugger.stepOver":
        send(client, {"method": "Debugger.resumed"})
        stop_at(client, 4)
    elif method == "Debugger.resume":
        send(client, {"method": "Debugger.resumed"})


def run_page(client, remote):
    methods = []
    with client.makefile("rb") as stream:
        accept_websocket(stream, client)
        while packet := receive(stream):
            method = packet["method"]
            methods.append(method)
            if method == "Page.getFrameTree":
                url = "https://external.invalid/" if remote else PAGE_URL
                result = {"frameTree": {"frame": {"url": url}}}
            else:
                assert not remote, method
                result = result_for(method, packet["params"])
            send(client, {"id": packet["id"], "result": result})
            notify(client, method)
    client.sendall(b"\x88\x00")
    if remote:
        assert methods == ["Page.getFrameTree"]
    else:
        assert methods.index("Debugger.resume") < methods.index("Debugger.disable")
        assert "Debugger.stepOver" in methods and "Debugger.setBreakpointByUrl" in methods


def main():
    with socket.socket() as server:
        server.bind(("127.0.0.1", 0))
        server.settimeout(TIMEOUT)
        server.listen(1)
        print(f"ws://127.0.0.1:{server.getsockname()[1]}{PAGE_PATH}", flush=True)
        client, _ = server.accept()
        with client:
            client.settimeout(TIMEOUT)
            run_page(client, sys.argv[1] == "remote")


if __name__ == "__main__":
    main()
