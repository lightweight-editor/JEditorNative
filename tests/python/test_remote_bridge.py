"""只測試本機的隔離直譯器，不建立遠端連線 / Run an isolated local interpreter without a remote connection."""

import base64
import hashlib
import io
import json
import os
import runpy
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

import pytest

HELPER = Path(__file__).resolve().parents[2] / "native/core/RemoteBridge.py"


def invoke(root, action, path="", data=b"", helper=HELPER, **extra):
    request = {"action": action, "root": str(root), "path": path, **extra}
    payload = base64.b64encode(json.dumps(request).encode()).decode()
    return subprocess.run(
        [sys.executable, "-I", "-B", "-S", str(helper), payload],
        input=data,
        capture_output=True,
        timeout=10,
        check=False,
    )


def test_bridge_rejects_unsafe_paths_before_access():
    for path in ("../run.py", "/run.py", "src//x.py", ".env", "p/../a", "src\\test.py", "a\nb"):
        result = invoke("/project", "download", path)
        assert result.returncode != 0
        assert json.loads(result.stdout)["error"] == "path"
    assert json.loads(invoke("/", "list").stdout)["error"] == "path"


def test_download_reads_binary_data_and_ignores_access_time(tmp_path):
    bridge = runpy.run_path(str(HELPER))
    path = tmp_path / "script.bin"
    data = b"\x00raw\r\n\xffbytes"
    path.write_bytes(data)
    os.utime(path, (1, 1))
    with path.open("rb") as stream:
        assert bridge["download"](stream) == data


def test_script_wrapper_runs_the_verified_descriptor_and_preserves_path_and_arguments(tmp_path):
    bridge = runpy.run_path(str(HELPER))
    script = tmp_path / "script '$(date).py"
    script.write_bytes(b"raise AssertionError('must not reopen by path')\n")
    (tmp_path / "sibling.py").write_bytes(b"VALUE = 123\n")
    source = b"import json, sys, sibling\nprint(json.dumps([__file__, sys.argv, sibling.VALUE]))\n"
    result = subprocess.run(
        [sys.executable, "-I", "-S", "-B", "-c", bridge["RUN_SCRIPT"], "0", str(script), "two words"],
        input=source,
        capture_output=True,
        timeout=10,
        check=True,
    )
    assert json.loads(result.stdout) == [str(script), [str(script), "two words"], 123]


def test_upload_rejects_truncated_trailing_and_mismatched_data(monkeypatch):
    bridge = runpy.run_path(str(HELPER))
    body = b"binary\xff\x00\r\n"
    request = bridge["metadata"](body)
    for invalid in (body[:-1], body + b"extra", body[::-1]):
        monkeypatch.setattr(sys, "stdin", io.TextIOWrapper(io.BytesIO(invalid)))
        with pytest.raises(bridge["Rejected"], match="changed"):
            bridge["receive"](request)
    monkeypatch.setattr(sys, "stdin", io.TextIOWrapper(io.BytesIO(body)))
    assert bridge["receive"](request) == body


def test_fetch_rejects_malformed_path_lists(monkeypatch):
    bridge = runpy.run_path(str(HELPER))
    for paths in ({"a": 1}, ["ok.py", 3], ["x.py"] * (bridge["MAX_FETCH_FILES"] + 1)):
        body = json.dumps(paths).encode()
        monkeypatch.setattr(sys, "stdin", io.TextIOWrapper(io.BytesIO(body)))
        with pytest.raises(bridge["Rejected"], match="invalid"):
            bridge["fetch"](["srv"], bridge["metadata"](body))


def test_language_server_paths_map_both_ways_and_leave_document_text_alone():
    bridge = runpy.run_path(str(HELPER))
    paths = bridge["PathMap"]("C:\\Users\\me\\remote\\my project", "/srv/my project")
    local_uri = "file:///C:/Users/me/remote/my%20project/pkg/a.py"
    assert paths.to_remote(local_uri) == "file:///srv/my%20project/pkg/a.py"
    assert paths.to_remote("file:///c%3A/users/ME/remote/my%20project/b.py") == "file:///srv/my%20project/b.py"
    assert paths.to_remote("C:/Users/me/remote/my project") == "/srv/my project"
    assert paths.to_remote("file:///C:/elsewhere/x.py") == "file:///C:/elsewhere/x.py"
    assert paths.to_local("file:///srv/my%20project/pkg/a.py") == local_uri
    assert paths.to_local("/srv/my project/pkg/a.py") == "C:/Users/me/remote/my project/pkg/a.py"
    assert paths.to_local("/srv/my projectx/a.py") == "/srv/my projectx/a.py"
    message = {
        "params": {
            "textDocument": {"uri": local_uri, "text": "C:/Users/me/remote/my project"},
            "edit": {"changes": {local_uri: [{"newText": "C:/Users/me/remote/my project"}]}},
        }
    }
    remote = bridge["mapped"](message, paths.to_remote)
    assert remote["params"]["textDocument"] == {"uri": "file:///srv/my%20project/pkg/a.py", "text": "C:/Users/me/remote/my project"}
    assert list(remote["params"]["edit"]["changes"]) == ["file:///srv/my%20project/pkg/a.py"]
    assert remote["params"]["edit"]["changes"]["file:///srv/my%20project/pkg/a.py"][0]["newText"] == "C:/Users/me/remote/my project"


def test_relay_forwards_framed_messages_through_the_server(tmp_path):
    bridge = runpy.run_path(str(HELPER))
    server = tmp_path / "echo_server.py"
    server.write_text(
        "import json, sys\n"
        "sys.path.insert(0, '')\n"
        "def read():\n"
        "    length = None\n"
        "    while True:\n"
        "        line = sys.stdin.buffer.readline()\n"
        "        if not line: return None\n"
        "        if line == b'\\r\\n': break\n"
        "        length = int(line.split(b':')[1])\n"
        "    return json.loads(sys.stdin.buffer.read(length))\n"
        "while (message := read()) is not None:\n"
        "    body = json.dumps({'id': message['id'], 'result': {'uri': message['params']['uri']}}).encode()\n"
        "    sys.stdout.buffer.write(b'Content-Length: %d\\r\\n\\r\\n' % len(body) + body)\n"
        "    sys.stdout.buffer.flush()\n",
        encoding="utf-8",
    )
    request = {"jsonrpc": "2.0", "id": 1, "params": {"uri": "file:///C:/mirror/a.py"}}
    source = io.BytesIO()
    bridge["write_message"](source, request)
    source.seek(0)

    class Sink(io.BytesIO):
        def close(self):
            self.closed_by_relay = True

    target = Sink()
    code = bridge["relay"]([sys.executable, "-I", str(server)], bridge["PathMap"]("C:/mirror", "/srv/app"), source, target, str(tmp_path))
    assert code == 0
    target.seek(0)
    assert bridge["read_message"](target) == {"id": 1, "result": {"uri": "file:///C:/mirror/a.py"}}


def test_board_model_reads_the_first_device_tree_entry(tmp_path):
    bridge = runpy.run_path(str(HELPER))
    model = tmp_path / "model"
    model.write_bytes(b"Raspberry Pi 4 Model B Rev 1.4\x00\x07")
    assert bridge["board_model"]((str(tmp_path / "missing"), str(model))) == "Raspberry Pi 4 Model B Rev 1.4"
    assert bridge["board_model"]((str(tmp_path / "missing"),)) == ""


def test_probe_reports_python_debugpy_and_the_remote_folder(tmp_path):
    result = invoke(tmp_path, "probe")
    assert result.returncode == 0, result
    response = json.loads(result.stdout)
    assert response["version"] == sys.version.split()[0]
    assert all(isinstance(response[name], bool) for name in ("debugpy", "pytest", "coverage"))
    # 問的是同一個直譯器，所以 pytest 一定在 / The same interpreter answers, so pytest is there.
    assert response["pytest"] is True
    assert isinstance(response["model"], str)
    # Windows 的暫存路徑不是 POSIX 絕對路徑 / A Windows temporary path is not an absolute POSIX path.
    assert response["root"] is (os.name == "posix")
    assert json.loads(invoke(tmp_path / "missing", "probe").stdout)["root"] is False


def test_install_uses_the_user_site_only_outside_virtual_environments():
    bridge = runpy.run_path(str(HELPER))
    system = bridge["install_command"]("/usr/bin/python3", False)
    assert system[:5] == ["/usr/bin/python3", "-m", "pip", "install", "--user"]
    assert system[-1] == "debugpy"
    project = bridge["install_command"]("/srv/.venv/bin/python", True, "coverage")
    assert "--user" not in project
    assert project[-1] == "coverage"


def test_install_accepts_only_the_packages_the_editor_offers(tmp_path):
    assert "basedpyright" in runpy.run_path(str(HELPER))["INSTALLABLE"]
    result = invoke(tmp_path, "install", package="left-pad")
    assert result.returncode == 1
    assert json.loads(result.stdout)["error"] == "invalid"


def test_project_environment_provides_python_unless_a_path_was_given(tmp_path, monkeypatch):
    bridge = runpy.run_path(str(HELPER))
    interpreter = bridge["interpreter"]
    present = {"/srv/app/venv/bin/python"}
    monkeypatch.setattr(os, "access", lambda path, mode: path in present)
    assert interpreter({"root": "/srv/app", "venv": True}) == "/srv/app/venv/bin/python"
    present.add("/srv/app/.venv/bin/python")
    assert interpreter({"root": "/srv/app", "venv": True}) == "/srv/app/.venv/bin/python"
    assert interpreter({"root": "/srv/app"}) == sys.executable
    assert interpreter({"root": "/srv/other", "venv": True}) == sys.executable


TOKEN = "0123456789abcdef" * 2


def execute(root, spec, *, extra=b"", helper=HELPER, **request):
    """和編輯器一樣，執行期間 stdin 一直開著 / Like the editor, keep stdin open for the whole run."""
    body = json.dumps({"files": {}, "env": {}, "cwd": str(root), **spec}).encode()
    fields = {"action": "exec", "root": str(root), "path": "", "size": len(body), **request}
    payload = base64.b64encode(json.dumps(fields).encode()).decode()
    command = [sys.executable, "-I", "-B", "-S", str(helper), payload]
    with tempfile.TemporaryFile() as output, tempfile.TemporaryFile() as errors:
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=output, stderr=errors) as process:
            process.stdin.write(body + extra)
            process.stdin.flush()
            try:
                process.wait(timeout=10)
            finally:
                process.kill()
        output.seek(0)
        errors.seek(0)
        return subprocess.CompletedProcess(command, process.returncode, output.read(), errors.read())


@pytest.fixture
def bridge_copy(tmp_path):
    """暫存資料夾改到測試自己的目錄 / A copy whose temporary folder lies in the test's own directory."""
    folder = tmp_path / "scratch"
    folder.mkdir()
    prefix = folder.as_posix() + "/jeditor-"
    copy = tmp_path / "RemoteBridge.py"
    source = HELPER.read_text(encoding="utf-8")
    assert source.count('SCRATCH = "/tmp/jeditor-"') == 1
    copy.write_text(source.replace('SCRATCH = "/tmp/jeditor-"', f"SCRATCH = {prefix!r}"), encoding="utf-8")
    return copy, Path(prefix + TOKEN)


def test_exec_passes_arguments_environment_folder_input_and_exit_code(tmp_path):
    code = (
        "import json, os, sys; print(json.dumps([sys.argv[1:], os.environ['JE_VALUE'], os.getcwd(), input()]));"
        "print('problem', file=sys.stderr); sys.exit(7)"
    )
    spec = {"args": ["-c", code, "two words", "$(date)"], "env": {"JE_VALUE": "值"}}
    result = execute(tmp_path, spec, extra=b"typed\n")
    assert result.returncode == 7, result
    assert json.loads(result.stdout) == [["two words", "$(date)"], "值", str(tmp_path), "typed"]
    assert result.stderr.split() == [b"problem"]


def test_exec_explains_a_program_that_cannot_start(tmp_path):
    result = execute(tmp_path, {"args": [], "program": "/missing/shell"})
    assert result.returncode == 2
    assert b"cannot start the program" in result.stderr
    assert execute(tmp_path / "missing", {"args": ["-c", ""]}).returncode == 2
    assert invoke(tmp_path, "exec", data=b"{}", size=9).returncode == 2


def test_reports_travel_through_a_private_folder_that_collect_removes(tmp_path, bridge_copy):
    helper, folder = bridge_copy
    code = f"import pathlib; p = pathlib.Path({str(folder)!r}); (p / 'results.xml').write_bytes(b'<r/>' + (p / 'targets').read_bytes())"
    files = {"targets": base64.b64encode(b"a\x00b").decode()}
    result = execute(tmp_path, {"args": ["-c", code], "files": files}, token=TOKEN, helper=helper)
    assert result.returncode == 0, result
    assert folder.is_dir()
    if os.name == "posix":
        assert folder.stat().st_mode & 0o777 == 0o700
    reply = invoke(tmp_path, "collect", token=TOKEN, skip=["targets"], helper=helper)
    header, _, data = reply.stdout.partition(b"\n")
    assert json.loads(header)["files"] == [
        {"path": "results.xml", "size": 7, "sha256": hashlib.sha256(b"<r/>a\x00b").hexdigest()}
    ]
    assert data == b"<r/>a\x00b"
    assert not folder.exists()
    again = invoke(tmp_path, "collect", token=TOKEN, skip=[], helper=helper)
    assert json.loads(again.stdout) == {"files": [], "jeditor": 1}


def test_run_folder_names_and_files_are_checked(tmp_path, bridge_copy):
    helper, folder = bridge_copy
    for token in ("../x", "abc", TOKEN + "/..", TOKEN.upper()):
        reply = json.loads(invoke(tmp_path, "collect", token=token, skip=[], helper=helper).stdout)
        assert reply["error"] == "path", token
    outside = {"../outside": base64.b64encode(b"x").decode()}
    result = execute(tmp_path, {"args": ["-c", ""], "files": outside}, token=TOKEN, helper=helper)
    assert result.returncode == 2
    assert not folder.exists()
    assert not (folder.parent / "outside").exists()


@pytest.mark.skipif(os.name != "posix", reason="process groups need POSIX")
def test_exec_stops_the_whole_program_when_the_editor_leaves(tmp_path):
    marker = tmp_path / "child.pid"
    code = (
        "import subprocess, sys, pathlib, time;"
        "p = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)']);"
        f"pathlib.Path({str(marker)!r}).write_text(str(p.pid)); time.sleep(60)"
    )
    body = json.dumps({"files": {}, "env": {}, "cwd": str(tmp_path), "args": ["-c", code]}).encode()
    request = {"action": "exec", "root": str(tmp_path), "path": "", "size": len(body)}
    payload = base64.b64encode(json.dumps(request).encode()).decode()
    process = subprocess.Popen([sys.executable, "-I", "-S", str(HELPER), payload], stdin=subprocess.PIPE)
    process.stdin.write(body)
    process.stdin.flush()
    deadline = time.monotonic() + 10
    while not (marker.exists() and marker.read_text()) and time.monotonic() < deadline:
        time.sleep(0.05)
    process.stdin.close()
    assert process.wait(timeout=10) != 0
    with pytest.raises(ProcessLookupError):
        for _ in range(100):
            os.kill(int(marker.read_text()), 0)
            time.sleep(0.05)


def test_debug_wrapper_explains_a_missing_debugpy():
    bridge = runpy.run_path(str(HELPER))
    result = subprocess.run(
        [sys.executable, "-I", "-S", "-B", "-c", bridge["DEBUG_SCRIPT"], "99", "main.py"],
        capture_output=True,
        timeout=10,
        check=False,
    )
    assert result.returncode == 3
    assert b"No module named debugpy" in result.stderr


def dap_message(stream):
    size = 0
    while line := stream.readline().strip():
        size = int(line.split(b":")[1])
    return json.loads(stream.read(size)) if size else None


@pytest.mark.skipif(os.name != "posix", reason="fork needs POSIX")
def test_debugging_lets_forked_children_run_past_breakpoints(tmp_path):
    pytest.importorskip("debugpy")
    program = tmp_path / "workers.py"
    program.write_text(
        "import multiprocessing\n\n\ndef work(queue):\n    queue.put(6)\n\n\nif __name__ == '__main__':\n"
        "    context = multiprocessing.get_context('fork')\n    queue = context.Queue()\n"
        "    child = context.Process(target=work, args=(queue,))\n    child.start()\n    print('got', queue.get())\n"
        "    child.join()\n",
        encoding="utf-8",
    )
    request = {"action": "debug", "root": str(tmp_path), "path": program.name}
    payload = base64.b64encode(json.dumps(request).encode()).decode()
    process = subprocess.Popen(
        [sys.executable, "-I", "-S", str(HELPER), payload], stdin=subprocess.PIPE, stdout=subprocess.PIPE
    )
    # 卡住時由計時器結束，讀取才不會等到天荒地老 / A timer ends a hung program, so that the reads cannot wait for ever.
    watchdog = threading.Timer(40, process.kill)
    watchdog.start()

    def send(number, command, **arguments):
        body = json.dumps({"seq": number, "type": "request", "command": command, "arguments": arguments}).encode()
        process.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        process.stdin.flush()

    try:
        send(1, "initialize", adapterID="python")
        send(2, "attach", redirectOutput=True)
        text = ""
        events = []
        while (message := dap_message(process.stdout)) and message.get("event") != "terminated":
            events.append(message.get("event"))
            if events[-1] == "initialized":
                send(3, "setBreakpoints", source={"path": str(program)}, breakpoints=[{"line": 5}])
                send(4, "configurationDone")
            elif events[-1] == "output":
                text += message["body"]["output"]
        assert "got 6" in text
        assert "stopped" not in events
    finally:
        watchdog.cancel()
        process.kill()
        process.wait()


def test_debug_rejects_unsafe_paths_on_stderr_and_keeps_stdout_for_dap():
    result = invoke("/project", "debug", "../main.py")
    assert result.returncode == 2
    assert result.stdout == b""
    assert b"cannot debug" in result.stderr


def test_requires_posix_with_descriptor_relative_file_operations(tmp_path):
    if os.name != "posix":
        result = invoke("/project", "list")
        assert result.returncode != 0
        assert json.loads(result.stdout)["error"] == "platform"
        return
    result = invoke(tmp_path, "list")
    assert result.returncode == 0
    assert json.loads(result.stdout)["entries"] == []


if os.name == "posix":

    def test_deploy_and_run_the_existing_remote_file(tmp_path):
        root = tmp_path / "Project with spaces"
        root.mkdir()
        path = "src/範例 '$(echo test).py"
        data = b"import sys\nprint(__file__, sys.argv[1], input(), sep='|')\n"
        digest = hashlib.sha256(data).hexdigest()
        result = invoke(root, "upload", path, data, size=len(data), sha256=digest)
        assert result.returncode == 0, result
        assert json.loads(result.stdout)["sha256"] == digest
        listing = json.loads(invoke(root, "list", "src").stdout)
        assert [entry["name"] for entry in listing["entries"]] == [Path(path).name]
        header, content = invoke(root, "download", path).stdout.split(b"\n", 1)
        assert json.loads(header)["sha256"] == digest
        assert content == data
        run = invoke(root, "run", path, b"input test\n", args=["argument with spaces"])
        assert run.returncode == 0
        assert run.stdout.decode().strip() == f"{root / path}|argument with spaces|input test"

    def test_debug_port_reads_one_line_and_rejects_garbage():
        bridge = runpy.run_path(str(HELPER))
        for data, expected in ((b"5678\n", 5678), (b"x\n", None), (b"0\n", None), (b"", None)):
            reader, writer = os.pipe()
            os.write(writer, data)
            os.close(writer)
            try:
                assert bridge["debug_port"](reader, timeout=5) == expected
            finally:
                os.close(reader)

    def test_symlinked_directories_and_files_never_cross_the_mapping(tmp_path):
        root = tmp_path / "workspace"
        root.mkdir()
        target = tmp_path / "outside.py"
        target.write_bytes(b"print('must never run')")
        (root / "parent").symlink_to(tmp_path, target_is_directory=True)
        (root / "file.py").symlink_to(target)
        assert not json.loads(invoke(root, "list").stdout)["entries"]
        protected = target.read_bytes()
        for path in ["file.py", "parent/outside.py"]:
            for action in ["run", "download", "upload"]:
                result = invoke(root, action, path, b"", size=0, sha256=hashlib.sha256(b"").hexdigest())
                assert result.returncode != 0
                assert b"must never run" not in result.stdout
        assert target.read_bytes() == protected
        assert (root / "file.py").is_symlink()
        assert invoke(root / "parent", "list").returncode != 0

    def test_bad_content_never_replaces_existing_remote_file(tmp_path):
        target = tmp_path / "worker.py"
        target.write_bytes(b"keep this version")
        result = invoke(tmp_path, "upload", target.name, b"wrong", size=5, sha256="bad")
        assert result.returncode != 0
        assert target.read_bytes() == b"keep this version"
        assert list(tmp_path.iterdir()) == [target]

    def test_tree_and_fetch_mirror_the_project_without_hidden_links_or_caches(tmp_path):
        root = tmp_path / "project"
        (root / "pkg" / "__pycache__").mkdir(parents=True)
        (root / ".git").mkdir()
        (root / "pkg" / "mod.py").write_bytes(b"x = 1\n")
        (root / "pkg" / "__pycache__" / "mod.pyc").write_bytes(b"cache")
        (root / ".git" / "config").write_bytes(b"secret")
        (root / "main.py").write_bytes(b"print('hi')\n")
        (root / "link.py").symlink_to(root / "main.py")
        listing = json.loads(invoke(root, "tree").stdout)
        assert sorted(item["path"] for item in listing["files"]) == ["main.py", "pkg/mod.py"]
        assert listing["truncated"] is False
        body = json.dumps(["main.py", "pkg/mod.py", "link.py", "../outside.py", "gone.py"]).encode()
        result = invoke(root, "fetch", "", body, size=len(body), sha256=hashlib.sha256(body).hexdigest())
        header, content = result.stdout.split(b"\n", 1)
        files = json.loads(header)["files"]
        assert [item.get("error") for item in files] == [None, None, "path", "path", "missing"]
        assert content == b"print('hi')\nx = 1\n"
