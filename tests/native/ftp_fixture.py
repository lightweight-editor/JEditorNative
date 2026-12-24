"""
測試用的小型 FTP 伺服器：只聽本機，檔案放在指定的資料夾，並記下收到的每個指令
A small FTP server for tests: it listens on this computer only, keeps files in the given folder and logs every command

用法 / Usage::

    python ftp_fixture.py <folder> <log>

第一行輸出是連接埠。使用者 deploy 的密碼是 "p@ss \\"word\\""，用來確認特殊字元有正確送達。
The first line of output is the port. The password of the user deploy is "p@ss \\"word\\"", which shows that special
characters arrive intact.
"""
from __future__ import annotations

import socket
import socketserver
import sys
from pathlib import Path

PASSWORD = 'p@ss "word"'


class Session(socketserver.StreamRequestHandler):
    """一條控制連線 / One control connection."""

    def setup(self) -> None:
        super().setup()
        self.root, self.log = self.server.folder, self.server.log
        self.folder = "/"
        self.user = ""
        self.known = False
        self.data: socket.socket | None = None

    def reply(self, text: str) -> None:
        self.wfile.write(f"{text}\r\n".encode("utf-8"))

    def path(self, name: str) -> Path:
        full = name if name.startswith("/") else f"{self.folder.rstrip('/')}/{name}"
        return self.root / full.lstrip("/")

    def handle(self) -> None:
        self.reply("220 ready")
        while line := self.rfile.readline():
            command = line.decode("utf-8").rstrip("\r\n")
            with self.log.open("a", encoding="utf-8") as log:
                log.write(command + "\n")
            verb, _, argument = command.partition(" ")
            action = getattr(self, f"do_{verb.lower()}", None)
            if action is None:
                self.reply("502 not implemented")
            elif not self.known and verb not in ("USER", "PASS", "QUIT"):
                self.reply("530 log in first")
            elif action(argument) is False:
                return

    def do_user(self, name: str) -> None:
        self.user = name
        self.reply("331 password please")

    def do_pass(self, password: str) -> None:
        self.known = self.user == "deploy" and password == PASSWORD
        self.reply("230 welcome" if self.known else "530 wrong password")

    def do_pwd(self, _: str) -> None:
        self.reply(f'257 "{self.folder}"')

    def do_type(self, _: str) -> None:
        self.reply("200 ok")

    def do_cwd(self, name: str) -> None:
        if not self.path(name).is_dir():
            self.reply("550 no such folder")
            return
        self.folder = name if name.startswith("/") else f"{self.folder.rstrip('/')}/{name}"
        self.reply("250 ok")

    def do_mkd(self, name: str) -> None:
        self.path(name).mkdir()
        self.reply(f'257 "{name}"')

    def do_epsv(self, _: str) -> None:
        self.data = socket.create_server(("127.0.0.1", 0))
        self.reply(f"229 passive (|||{self.data.getsockname()[1]}|)")

    def do_stor(self, name: str) -> None:
        if self.data is None:
            self.reply("425 no data connection")
            return
        self.reply("150 send")
        connection, _ = self.data.accept()
        with connection, self.path(name).open("wb") as file:
            while chunk := connection.recv(65536):
                file.write(chunk)
        self.data.close()
        self.data = None
        self.reply("226 done")

    def do_quit(self, _: str) -> bool:
        self.reply("221 bye")
        return False


class Server(socketserver.ThreadingTCPServer):
    daemon_threads = True


def main() -> None:
    with Server(("127.0.0.1", 0), Session) as server:
        server.folder, server.log = Path(sys.argv[1]), Path(sys.argv[2])
        print(server.server_address[1], flush=True)
        server.serve_forever()


if __name__ == "__main__":
    main()
