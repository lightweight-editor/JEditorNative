"""以固定答案回應的語言伺服器：第一個參數是 {方法: 結果} 的 JSON 檔，initialize 的 capabilities 也在裡面。
A language server with canned answers: the first argument is a JSON file of {method: result}, capabilities included."""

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


def main():
    with open(sys.argv[1], encoding="utf-8") as file:
        answers = json.load(file)
    source, target = sys.stdin.buffer, sys.stdout.buffer
    while (message := read_message(source)) is not None:
        method = message.get("method")
        if method == "exit":
            return
        if method is None or "id" not in message:
            continue
        result = {"capabilities": answers["capabilities"]} if method == "initialize" else answers.get(method)
        write_message(target, {"id": message["id"], "result": result})


if __name__ == "__main__":
    main()
