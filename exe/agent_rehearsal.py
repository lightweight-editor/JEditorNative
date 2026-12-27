"""建立三棵離線工作樹以練習重現與接手 / Create three offline worktrees for a handoff rehearsal.

python exe/agent_rehearsal.py NEW_FOLDER [--for-agents]
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess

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


def git(folder: Path, *args: str) -> None:
    """只操作練習專案 / Run Git only against the exercise repository."""
    # 即使從另一個工作樹的工具啟動，也不能沿用它的索引或設定。
    # A tool in another worktree may have exported its own index and configuration.
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
    env.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull, GIT_ATTR_NOSYSTEM="1")
    command = [shutil.which("git") or "git", "-c", "user.name=Sample", "-c", "user.email=sample@example.invalid"]
    subprocess.run([*command, *args], cwd=folder, env=env, check=True, capture_output=True, timeout=30)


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
    print("Run test_order.py with pytest. Compare test_refund[demo-17] alone and after test_currency.")
    if args.for_agents:
        print("Assign billing.py in cache and test_order.py in regression.")
    else:
        print("Compare the cache and regression worktrees.")


if __name__ == "__main__":
    main()
