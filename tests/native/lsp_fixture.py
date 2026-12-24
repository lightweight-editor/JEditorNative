"""以固定答案回應的語言伺服器：第一個參數是 {方法: 結果} 的 JSON 檔，initialize 的 capabilities 也在裡面。
有 "publish" 時，每次開啟、修改或關閉文件都連續送出那份診斷，模擬編輯器關閉時診斷還在路上。
A language server with canned answers: the first argument is a JSON file of {method: result}, capabilities included.
With "publish", every open, change or close of a document sends those diagnostics several times over, as when an editor
closes while diagnostics are still on their way."""

import json
import sys


def read_message(stream):
    length = 0
    while True:
        line = stream.readline()
        if not line:
            return None
        if line in (b"\r\n", b"\n"):
            return json.loads(stream.read(length))
        name, _, value = line.partition(b":")
        if name.lower() == b"content-length":
            length = int(value)


def write_message(stream, message):
    body = json.dumps({"jsonrpc": "2.0", **message}).encode()
    stream.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
    stream.flush()


PUBLISH_COUNT = 20
DOCUMENT_EVENTS = ("textDocument/didOpen", "textDocument/didChange", "textDocument/didClose")


def publish(stream, message, diagnostics):
    params = {"uri": message["params"]["textDocument"]["uri"], "diagnostics": diagnostics}
    for _ in range(PUBLISH_COUNT):
        write_message(stream, {"method": "textDocument/publishDiagnostics", "params": params})


def main():
    with open(sys.argv[1], encoding="utf-8") as file:
        answers = json.load(file)
    source, target = sys.stdin.buffer, sys.stdout.buffer
    while (message := read_message(source)) is not None:
        method = message.get("method")
        if method == "exit":
            return
        if method in DOCUMENT_EVENTS and "publish" in answers:
            publish(target, message, answers["publish"])
        if method is None or "id" not in message:
            continue
        result = {"capabilities": answers["capabilities"]} if method == "initialize" else answers.get(method)
        write_message(target, {"id": message["id"], "result": result})


if __name__ == "__main__":
    main()
