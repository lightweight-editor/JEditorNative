"""兩個 MCP 用戶端共用審查資料 / Two MCP clients share a review with or without the editor."""
from __future__ import annotations

import asyncio
import hashlib
import importlib.util
import json
import os
import sys
import uuid
from contextlib import asynccontextmanager
from pathlib import Path

import pytest

import jeditor_native

_READ = "get_review_comments"
_REPLY = "resolve_review_comment"
_EXIT_MS = 10000
_TIMEOUT = 20


def editor_and_helper() -> tuple[list, Path]:
    packaged = os.environ.get("JEDITOR_TEST_EDITOR")
    helper = "JEditorMcp.exe" if os.name == "nt" else "JEditorMcp"
    if packaged:
        editor = Path(packaged).resolve(strict=True)
        return [editor], editor.with_name(helper).resolve(strict=True)
    package = Path(jeditor_native.__file__).parent
    if os.name != "nt" or not importlib.util.find_spec("jeditor_native._core") or not (package / helper).is_file():
        pytest.skip("install the Windows module and MCP helper or set JEDITOR_TEST_EDITOR")
    code = ("import sys; sys.path.insert(0, sys.argv.pop(1)); "
            "import jeditor_native; raise SystemExit(jeditor_native.main())")
    return [sys.executable, "-I", "-c", code, package.parent], package / helper


def prepare(tmp: Path, project: Path) -> tuple[Path, str]:
    project.mkdir()
    (project / "pyproject.toml").write_text("[project]\nname='demo'\nversion='1'\n", encoding="utf-8")
    (project / "main.py").write_text("# moved\ncurrency = 'TWD'\namount = 13\n", encoding="utf-8")
    key = project.as_posix().lower() if os.name == "nt" else project.as_posix()
    store = tmp / "settings/checkpoints" / hashlib.sha256(key.encode()).hexdigest()[:16] / "comments.json"
    store.parent.mkdir(parents=True)
    revision = str(uuid.uuid4())
    rows = [
        dict(id=2, path="main.py", line=1, code="currency = 'TWD'", text="Check currency"),
        dict(id=5, path="main.py", line=2, code="amount = 13", text="Check amount", replyRevision=revision),
    ]
    store.write_text(json.dumps(rows), encoding="utf-8")
    return store, revision


@asynccontextmanager
async def running(command: list, project: Path, env: dict[str, str]):
    process = await asyncio.create_subprocess_exec(*command, cwd=project, env=env,
                                                   stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
    try:
        yield process
    finally:
        # 讓伺服器讀到 EOF，編輯器則由計時器退出。卡住時也要回收。
        # The relay exits on EOF and the editor on its timer. Reap either process even on timeout.
        process.stdin.close()
        try:
            output, _ = await asyncio.wait_for(process.communicate(), _TIMEOUT)
            assert process.returncode == 0, output[:500]
        finally:
            if process.returncode is None:
                process.kill()
                await process.wait()


class Client:
    def __init__(self, process: asyncio.subprocess.Process):
        self.process = process
        self.number = 0

    async def send(self, **message) -> None:
        self.process.stdin.write(json.dumps(dict(jsonrpc="2.0", **message)).encode() + b"\n")
        await self.process.stdin.drain()

    async def request(self, method: str, **params):
        self.number += 1
        await self.send(id=self.number, method=method, params=params)
        async with asyncio.timeout(_TIMEOUT):
            while line := await self.process.stdout.readline():
                message = json.loads(line)
                if message.get("id") == self.number:
                    assert "result" in message, message
                    return message["result"]
        raise AssertionError("MCP helper exited before replying")

    async def call(self, name: str, *, rejected: bool = False, **arguments) -> str:
        result = await self.request("tools/call", name=name, arguments=arguments)
        assert result.get("isError", False) == rejected, result
        return result["content"][0]["text"]

    async def comments(self) -> list:
        await self.request("initialize", protocolVersion="2025-03-26", capabilities={},
                           clientInfo={"name": "jeditor-test", "version": "1"})
        await self.send(method="notifications/initialized")
        tools = (await self.request("tools/list"))["tools"]
        reply = next(tool for tool in tools if tool["name"] == _REPLY)
        assert "reply_revision" in reply["inputSchema"]["properties"]
        return json.loads(await self.call(_READ))


async def check_replies(first: Client, second: Client, store: Path, revision: str) -> None:
    # 清理程序前，先讓兩個讀取工作結束。 / Finish both reads before either process is drained.
    async with asyncio.TaskGroup() as clients:
        a = clients.create_task(first.comments())
        b = clients.create_task(second.comments())
    left, right = a.result(), b.result()
    assert left == right
    assert [row["line"] for row in left] == [2, 3]
    assert right[1]["reply_revision"] == revision
    note = "已核對幣別"
    await first.call(_REPLY, id=2, note=note)
    before = store.read_bytes()
    await second.call(_REPLY, id=2, note=note)
    assert store.read_bytes() == before
    conflict = await second.call(_REPLY, rejected=True, id=2, note="Other answer")
    assert note not in conflict
    await first.call(_REPLY, rejected=True, id=5, note="Missing revision")
    await first.call(_REPLY, rejected=True, id=5, note="Earlier round", reply_revision=str(uuid.uuid4()))
    assert store.read_bytes() == before
    await second.call(_REPLY, id=5, note="Rechecked", reply_revision=revision)
    rows = json.loads(store.read_bytes())
    assert [row["note"] for row in rows] == [note, "Rechecked"]
    assert all(row["handled"] for row in rows)


async def exercise(tmp: Path, editor: list | None, helper: Path) -> None:
    project = tmp / "退款 🐳 demo"
    store, revision = prepare(tmp, project)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("JEDITOR_", "QT_", "MCP_", "GIT_", "PYTHON"))}
    env.update(JEDITOR_CONFIG_DIR=str(tmp / "settings"), JEDITOR_AGENT_HOME=str(tmp / "agents"),
               CODEX_HOME=str(tmp / "codex"), CLAUDE_CONFIG_DIR=str(tmp / "claude"), UV_OFFLINE="1",
               GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1", PYTHONDONTWRITEBYTECODE="1")
    registry = tmp / "settings/instances"
    command = [helper, "--stdio", "--project", project]
    if editor is None:
        command.append("--headless")
        async with running(command, project, env) as a, running(command, project, env) as b:
            first, second = Client(a), Client(b)
            await check_replies(first, second, store, revision)
            await first.call("open_file", path="main.py", line=2)
            assert "main.py" not in await second.call("get_open_files")
            assert not registry.exists()
        return
    if os.environ.get("QT_QPA_PLATFORM") == "offscreen" and not os.environ.get("JEDITOR_TEST_EDITOR"):
        env["QT_QPA_PLATFORM"] = "offscreen"
        if plugins := os.environ.get("QT_QPA_PLATFORM_PLUGIN_PATH"):
            env["QT_QPA_PLATFORM_PLUGIN_PATH"] = plugins
    async with running([*editor, project], project, dict(env, JEDITOR_EXIT_AFTER_MS=str(_EXIT_MS))) as app:
        async with asyncio.timeout(_TIMEOUT):
            while not any(registry.glob("*/project")):
                assert app.returncode is None
                await asyncio.sleep(0.05)
        async with running(command, project, env) as a, running(command, project, env) as b:
            await check_replies(Client(a), Client(b), store, revision)
        assert not list(registry.glob("*/*.taken"))
        assert not list(registry.glob("*/*.json"))


def test_two_independent_clients_share_the_same_review(tmp_path: Path) -> None:
    editor, helper = editor_and_helper()
    asyncio.run(exercise(tmp_path.resolve(), editor, helper))


def test_headless_clients_share_reviews_but_keep_separate_sessions(tmp_path: Path) -> None:
    _, helper = editor_and_helper()
    asyncio.run(exercise(tmp_path.resolve(), None, helper))
