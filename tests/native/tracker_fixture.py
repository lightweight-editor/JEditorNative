"""本機的 Jira／YouTrack 替身，只用來測試 / A local Jira and YouTrack stand-in, for tests only."""
import base64
import json
from http.server import BaseHTTPRequestHandler, HTTPServer


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):  # noqa: N802 - the http.server hook name
        auth = self.headers.get("Authorization", "")
        if self.path.startswith("/rest/api/3/search/jql"):
            ok = auth == "Basic " + base64.b64encode(b"dev@example.invalid:jira-token").decode()
            body = {"issues": [{"key": "PROJ-12", "fields": {"summary": "Fix login"}}]}
        elif self.path == "/rest/api/2/issue/PROJ-12?fields=description":
            ok = auth == "Basic " + base64.b64encode(b"dev@example.invalid:jira-token").decode()
            body = {"key": "PROJ-12", "fields": {"description": "The button does nothing.\r\n<!-- template -->Steps: click it."}}
        elif self.path == "/api/issues/YT-3?fields=description":
            ok = auth == "Bearer yt-token"
            body = {"description": "It crashes."}
        elif self.path.startswith("/api/issues"):
            ok = auth == "Bearer yt-token"
            body = [{"idReadable": "YT-3", "summary": "Crash on start"}]
        else:
            ok, body = False, {}
        data = json.dumps(body if ok else {"error": "unauthorized"}).encode()
        self.send_response(200 if ok else 401)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):
        pass


server = HTTPServer(("127.0.0.1", 0), Handler)
print(server.server_address[1], flush=True)
server.serve_forever()
