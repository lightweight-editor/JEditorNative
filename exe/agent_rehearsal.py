"""建立三棵離線工作樹以練習重現與接手 / Create three offline worktrees for a handoff rehearsal.

python exe/agent_rehearsal.py NEW_FOLDER [--for-agents]
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import uuid

BILLING = """_currencies = {}


def remember_currency(customer, currency):
    _currencies["shared"] = currency


def refund_currency(customer):
    return _currencies.get("shared", "TWD")
"""

TESTS = """import pytest

from billing import refund_currency, remember_currency


def test_currency():
    remember_currency("demo-01", "JPY")
    assert refund_currency("demo-01") == "JPY"


@pytest.mark.parametrize("customer", ["demo-17"])
def test_refund(customer):
    assert refund_currency(customer) == "TWD"
"""

REGRESSION = """

def test_independent_customers():
    remember_currency("demo-02", "USD")
    remember_currency("demo-03", "EUR")
    assert refund_currency("demo-02") == "USD"
    assert refund_currency("demo-03") == "EUR"
"""


CURRENCY = "test_order.py::test_currency"
REFUND = "test_order.py::test_refund[demo-17]"
FIX = (
    "只改 billing.py。記住各顧客的幣別，確認其他顧客的交易不影響 demo-17 的退款。"
    " / Change only billing.py. Keep currencies separate so another customer's transaction cannot affect demo-17's refund."
)
CHECK = (
    "只改 test_order.py。新增兩位顧客互不影響的案例，保留原測試。回報修正前的失敗。"
    " / Change only test_order.py. Add an isolation test for two customers, keep the existing tests and report the failure before the fix."
)


def write_handoff(folder: Path, tree: str, edit: str, review: str, task: str) -> None:
    """兩份交接分開配對，結果由接手者取得 / Bind each order to one assignment. Results come from local runs."""
    folder.mkdir()
    source = {
        "format": "jeditor-handoff/1",
        "id": f"refund-{folder.name}-{uuid.uuid4().hex}",
        "tree": tree,
        "items": [
            {"id": "edit", "kind": "scope", "path": edit},
            {"id": "review", "kind": "scope", "path": f"!{review}"},
            {"id": "currency", "kind": "test", "node": CURRENCY},
            {"id": "refund", "kind": "test", "node": REFUND},
            {"id": "isolation", "kind": "criterion", "text": task, "link": "refund"},
        ],
    }
    # 指紋依照 Qt encodePackage 的縮排與鍵順序。原生測試會用同一份檔案核對兩邊的編碼。
    # The fingerprint uses Qt encodePackage's indentation and key order. The native test compares both encodings.
    data = (json.dumps(source, ensure_ascii=False, indent=4, sort_keys=True) + "\n").encode()
    schedule = {
        "format": "jeditor-sequence/1",
        "id": f"orders-{uuid.uuid4().hex}",
        "source": source["id"],
        "digest": hashlib.sha256(data).hexdigest(),
        "criterion": "isolation",
        "orders": [
            {"steps": [REFUND], "target": 1},
            {"steps": [CURRENCY, REFUND], "target": 2},
            {"steps": [REFUND, CURRENCY], "target": 1},
        ],
    }
    with (folder / "handoff.json").open("xb") as output:
        output.write(data)
    with (folder / "sequence.json").open("x", encoding="utf-8", newline="\n") as output:
        json.dump(schedule, output, indent=2)
        output.write("\n")


def git(folder: Path, *args: str) -> bytes:
    """只操作練習專案 / Run Git only against the exercise repository."""
    # 即使從另一個工作樹的工具啟動，也不能沿用它的索引或設定。
    # A tool in another worktree may have exported its own index and configuration.
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
    env.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull, GIT_ATTR_NOSYSTEM="1")
    command = [shutil.which("git") or "git", "-c", "user.name=Sample", "-c", "user.email=sample@example.invalid"]
    return subprocess.run([*command, *args], cwd=folder, env=env, check=True, capture_output=True, timeout=30).stdout


def prepare(root: Path, *, for_agents: bool) -> None:
    """建立一份共同基準，另兩棵工作樹可預先放入修改 / Create a shared commit and optional working-tree changes."""
    root.mkdir()
    main = root / "integration"
    main.mkdir()
    sources = {
        "billing.py": BILLING,
        "test_order.py": TESTS,
        "pytest.ini": "[pytest]\ntestpaths = .\n",
        ".gitignore": "__pycache__/\n.pytest_cache/\n",
        ".gitattributes": "* text=auto eol=lf\n",
    }
    for name, text in sources.items():
        (main / name).write_text(text, encoding="utf-8", newline="\n")
    git(main, "init", "--template=", "-b", "main")
    git(main, "add", "--", *sources)
    git(main, "commit", "-m", "Reproduce a refund with another customer's currency")
    for branch in ("cache", "regression"):
        git(main, "worktree", "add", "-b", branch, "../" + branch, "HEAD")
    handoffs = root / "handoffs"
    handoffs.mkdir()
    tree = git(main, "rev-parse", "HEAD^{tree}").strip().decode("ascii")
    write_handoff(handoffs / "cache", tree, "billing.py", "test_order.py", FIX)
    write_handoff(handoffs / "regression", tree, "test_order.py", "billing.py", CHECK)
    if not for_agents:
        fixed = BILLING.replace('"shared"', "customer")
        (root / "cache" / "billing.py").write_text(fixed, encoding="utf-8", newline="\n")
        (root / "regression" / "test_order.py").write_text(TESTS + REGRESSION, encoding="utf-8", newline="\n")


def main() -> None:
    """顯示練習入口，不啟動代理或測試 / Show the entry points without starting agents or tests."""
    parser = argparse.ArgumentParser(description="Create an offline pytest exercise in three linked Git worktrees.")
    parser.add_argument("folder", type=Path, help="New directory under an existing parent")
    parser.add_argument("--for-agents", action="store_true", help="Leave both worktrees clean for the two assignees")
    args = parser.parse_args()
    if not shutil.which("git"):
        parser.error("Git is required.")
    root = args.folder.absolute()
    try:
        prepare(root, for_agents=args.for_agents)
    except FileExistsError:
        parser.error(f"Choose a new folder. The path already exists: {root}")
    except subprocess.SubprocessError as error:
        parser.error(f"Git could not finish creating the exercise in {root}. {error}")
    except OSError as error:
        parser.error(str(error))
    print("Open", root / "integration")
    print("Open each handoff.json and sequence.json together, from handoffs/cache or handoffs/regression.")
    print("Run test_order.py with pytest. Compare test_refund[demo-17] alone and after test_currency.")
    if args.for_agents:
        print("Assign billing.py in cache and test_order.py in regression.")
    else:
        print("Compare the cache and regression worktrees.")


if __name__ == "__main__":
    main()
