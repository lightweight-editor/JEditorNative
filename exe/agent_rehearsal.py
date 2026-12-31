"""離線練習審查運費修改或接手退款問題 / Review shipping changes or rehearse a refund handoff offline.

python exe/agent_rehearsal.py NEW_FOLDER --shipping
python exe/agent_rehearsal.py NEW_FOLDER --lost-test
python exe/agent_rehearsal.py NEW_FOLDER [--for-agents]
python exe/agent_rehearsal.py EXISTING_FOLDER --check [--json]
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import uuid

REVIEW_IGNORES = ".jeditor/\n.venv/\n"

SHIPPING = '''"""Free shipping on orders of $50 or more."""

FREE_AT = 50
STANDARD_FEE = 5


def shipping(total: int) -> int:
    if total >= FREE_AT:
        return 0
    return STANDARD_FEE


def checkout(prices: list[int]) -> int:
    total = sum(prices)
    return total + shipping(total)
'''

SHIPPING_TESTS = """from shipping import checkout, shipping


def test_small_order():
    assert shipping(49) == 5


def test_free_shipping():
    assert shipping(50) == 0


def test_checkout():
    assert checkout([35, 25]) == 60
"""

SHIPPING_README = """# 檢查運費規則 / Check the shipping rule

訂單滿 50 美元免運，未滿則收 5 美元。在這個資料夾執行下列指令，找出 pytest 跳過了哪個測試。

Shipping is free on orders of $50 or more. Smaller orders cost $5 to ship.
Run these commands in this folder to see which test pytest skips.

```sh
python -m pytest -q -rs
JEditorNative --review .
```
"""

LOST_TEST_SHIPPING = '''def shipping(total):
    return 0 if total >= 50 else 5


def receipt(total):
    return f"{total} 元"
'''

SHIPPING_IMPORT = "from shipping import shipping\n\n\n"

BOUNDARY_TEST = """def test_免運():
    assert shipping(50) == 0


"""

OTHER_SHIPPING_TESTS = """def test_小額():
    assert shipping(49) == 5


def test_大額():
    assert shipping(60) == 0
"""

RECEIPT_TEST = '''from shipping import receipt


def test_收據():
    assert receipt(50) == "50 元"
'''

LOST_TEST_README = """# 找回消失的免運測試 / Restore the missing shipping test

在這個資料夾執行以下指令。Run these commands in this folder.

```sh
python -m pytest -q -rs
JEditorNative --review .
```

訂單滿 50 元免運。先確認三項測試都通過。

1. 在審查中按 `H` 找到 `test_00_shipping.py` 第 4 行被刪掉的 `test_免運`。
2. 按 `R` 還原這一處。保留 `test_10_receipt.py` 裡的 `test_收據`。
3. 重跑 pytest。`test_免運` 失敗了，因為剛好 50 元的訂單仍收 5 元運費。
4. 在 `shipping.py` 把 `total > 50` 改成 `total >= 50`。存檔後重跑 pytest，四項測試都會通過。

Orders of 50 元 or more ship free. Check that all three tests pass.

1. In Review, press `H` to find the deleted `test_免運` on line 4 of `test_00_shipping.py`.
2. Press `R` to restore that test. Keep `test_收據` in `test_10_receipt.py`.
3. Rerun pytest. `test_免運` fails because shipping costs 5 元 on an order of exactly 50 元.
4. In `shipping.py`, change `total > 50` to `total >= 50`. Save and rerun pytest. All four tests pass.
"""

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


ASSIGNMENTS = {
    "cache": ("billing.py", "test_order.py", FIX),
    "regression": ("test_order.py", "billing.py", CHECK),
}
MAX_ATTACHMENT_BYTES = 64 * 1024


def documents(role: str, tree: str, source_id: str, order_id: str) -> tuple[bytes, bytes]:
    """兩份交接分開配對，結果由接手者取得 / Bind each order to one assignment. Results come from local runs."""
    edit, review, task = ASSIGNMENTS[role]
    source = {
        "format": "jeditor-handoff/1",
        "id": source_id,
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
        "id": order_id,
        "source": source["id"],
        "digest": hashlib.sha256(data).hexdigest(),
        "criterion": "isolation",
        "orders": [
            {"steps": [REFUND], "target": 1},
            {"steps": [CURRENCY, REFUND], "target": 2},
            {"steps": [REFUND, CURRENCY], "target": 1},
        ],
    }
    return data, (json.dumps(schedule, indent=2) + "\n").encode()


def write_handoff(folder: Path, tree: str) -> list[str]:
    """只寫新建的資料夾 / Write each pair in a new folder."""
    folder.mkdir()
    identifiers = [f"refund-{folder.name}-{uuid.uuid4().hex}", f"orders-{uuid.uuid4().hex}"]
    source, orders = documents(folder.name, tree, *identifiers)
    with (folder / "handoff.json").open("xb") as output:
        output.write(source)
    with (folder / "sequence.json").open("xb") as output:
        output.write(orders)
    return identifiers


def git(folder: Path, *args: str) -> bytes:
    """只操作練習專案 / Run Git only against the exercise repository."""
    # 即使從另一個工作樹的工具啟動，也不能沿用它的索引或設定。
    # A tool in another worktree may have exported its own index and configuration.
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
    env.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull, GIT_ATTR_NOSYSTEM="1",
               GIT_NO_LAZY_FETCH="1", GIT_TERMINAL_PROMPT="0")
    command = [shutil.which("git") or "git", "-c", "user.name=Sample", "-c", "user.email=sample@example.invalid"]
    return subprocess.run([*command, *args], cwd=folder, env=env, check=True, capture_output=True, timeout=30).stdout


def write_source(path: Path, text: str) -> None:
    path.write_text(text, encoding="utf-8", newline="\n")


def init_repository(folder: Path, files: dict[str, str], message: str, *, extra_ignores: str = "") -> None:
    folder.mkdir()
    sources = {
        **files,
        "pytest.ini": "[pytest]\ntestpaths = .\n",
        ".gitignore": "__pycache__/\n.pytest_cache/\n" + extra_ignores,
        ".gitattributes": "* text=auto eol=lf\n",
    }
    for name, text in sources.items():
        write_source(folder / name, text)
    git(folder, "init", "--template=", "-b", "main")
    git(folder, "add", "--", *sources)
    git(folder, "commit", "-m", message)


def prepare_shipping(root: Path) -> None:
    files = {"shipping.py": SHIPPING, "test_shipping.py": SHIPPING_TESTS, "README.md": SHIPPING_README}
    init_repository(root, files, "Set free shipping at $50", extra_ignores=REVIEW_IGNORES)
    write_source(root / "shipping.py", SHIPPING.replace("total >= FREE_AT", "total > FREE_AT"))
    skipped = SHIPPING_TESTS.replace("def test_free_shipping", "@pytest.mark.skip\ndef test_free_shipping")
    write_source(root / "test_shipping.py", "import pytest\n" + skipped)


def prepare_lost_test(root: Path) -> None:
    files = {
        "shipping.py": LOST_TEST_SHIPPING,
        "test_00_shipping.py": SHIPPING_IMPORT + BOUNDARY_TEST + OTHER_SHIPPING_TESTS,
        "README.md": LOST_TEST_README,
    }
    init_repository(root, files, "Check delivery on orders at the threshold", extra_ignores=REVIEW_IGNORES)
    write_source(root / "shipping.py", LOST_TEST_SHIPPING.replace("total >= 50", "total > 50"))
    write_source(root / "test_00_shipping.py", SHIPPING_IMPORT + OTHER_SHIPPING_TESTS)
    write_source(root / "test_10_receipt.py", RECEIPT_TEST)


def prepare(root: Path, *, for_agents: bool) -> None:
    """建立一份共同基準，另兩棵工作樹可預先放入修改 / Create a shared commit and optional working-tree changes."""
    root.mkdir()
    main = root / "integration"
    files = {"billing.py": BILLING, "test_order.py": TESTS}
    init_repository(main, files, "Reproduce a refund with another customer's currency")
    for branch in ("cache", "regression"):
        git(main, "worktree", "add", "-b", branch, "../" + branch, "HEAD")
    handoffs = root / "handoffs"
    handoffs.mkdir()
    head, tree = git(main, "rev-parse", "HEAD", "HEAD^{tree}").decode("ascii").splitlines()
    pairs = {role: write_handoff(handoffs / role, tree) for role in ASSIGNMENTS}
    write_record(handoffs, head, tree, pairs)
    if not for_agents:
        fixed = BILLING.replace('"shared"', "customer")
        write_source(root / "cache" / "billing.py", fixed)
        write_source(root / "regression" / "test_order.py", TESTS + REGRESSION)


def write_record(handoffs: Path, head: str, tree: str, pairs: dict) -> None:
    """各次練習可能共用同一棵 Git 樹，另記這一次的代號 / Distinguish runs that share the same Git tree."""
    record = {"format": "jeditor-rehearsal/1", "head": head, "tree": tree, "pairs": pairs}
    with (handoffs / "exercise.json").open("x", encoding="utf-8", newline="\n") as output:
        json.dump(record, output, indent=2)
        output.write("\n")


def read_attachment(path: Path) -> bytes:
    """只接受練習產生的小型一般檔案 / Expect small regular files produced by this exercise."""
    if path.is_symlink() or not path.is_file():
        raise ValueError
    with path.open("rb") as source:
        data = source.read(MAX_ATTACHMENT_BYTES + 1)
    if len(data) > MAX_ATTACHMENT_BYTES:
        raise ValueError
    return data


def read_record(handoffs: Path) -> dict:
    """角色與檔名固定，不能用紀錄裡的文字當路徑 / Roles and paths are fixed, never supplied by the record."""
    if handoffs.is_symlink():
        raise ValueError
    record = json.loads(read_attachment(handoffs / "exercise.json"))
    if not isinstance(record, dict) or record.get("format") != "jeditor-rehearsal/1":
        raise ValueError
    for key in ("head", "tree"):
        if not re.fullmatch(r"[0-9a-f]{40}(?:[0-9a-f]{24})?", record.get(key, "")):
            raise ValueError
    order_ids = set()
    for role in ASSIGNMENTS:
        pair = record["pairs"][role]
        if not isinstance(pair, list) or len(pair) != 2:
            raise ValueError
        if not re.fullmatch(rf"refund-{role}-[0-9a-f]{{32}}", pair[0]):
            raise ValueError
        if not re.fullmatch(r"orders-[0-9a-f]{32}", pair[1]) or pair[1] in order_ids:
            raise ValueError
        order_ids.add(pair[1])
    return record


def check_pair(folder: Path, record: dict) -> bool:
    """由任務重建兩份原始檔案以核對步驟和範圍 / Match the original generated scope and orders for this role."""
    try:
        if folder.is_symlink():
            return False
        source = read_attachment(folder / "handoff.json")
        orders = read_attachment(folder / "sequence.json")
        return (source, orders) == documents(folder.name, record["tree"], *record["pairs"][folder.name])
    except (OSError, ValueError):
        return False


def inspect_tree(folder: Path) -> tuple[str, str]:
    """不能把外層專案或複製的資料夾誤認為工作樹 / Exclude the enclosing repository and unrelated clones."""
    if folder.is_symlink() or not (folder / ".git").exists():
        raise ValueError
    info = git(folder, "--no-optional-locks", "rev-parse", "--path-format=absolute", "--show-toplevel",
               "--git-common-dir", "HEAD", "HEAD^{tree}")
    worktree, common, head, tree = info.decode().splitlines()
    if Path(worktree).resolve() != folder or Path(common).resolve() != folder.parent / "integration" / ".git":
        raise ValueError
    # 連結工作樹搬到新位置之後，原地的複本仍能讀取 HEAD。也要核對 Git 登記的路徑。
    # An old copy can read HEAD after a linked worktree moves. Check the path registered with Git too.
    records = git(folder, "--no-optional-locks", "worktree", "list", "--porcelain", "-z")
    registered = {Path(line[9:].decode()) for line in records.split(b"\0") if line.startswith(b"worktree ")}
    if folder not in registered:
        raise ValueError
    return head, tree


def check_scope(folder: Path, issues: list[str]) -> list[str]:
    """只列出分配過的路徑，不輸出其他檔名 / Include only assigned paths, never unrelated names."""
    assigned = [ASSIGNMENTS[folder.name][0]] if folder.name in ASSIGNMENTS else ["billing.py", "test_order.py"]
    allowed = {name.encode() for name in assigned}
    status = git(folder, "--no-optional-locks", "-c", "core.fsmonitor=false", "status", "--branch", "--porcelain=v1",
                 "-z", "--no-renames", "--untracked-files=normal")
    branch, *entries = status.rstrip(b"\0").split(b"\0")
    expected = folder.name if folder.name in ASSIGNMENTS else "main"
    if branch != b"## " + expected.encode():
        issues.append("branch")
    if any(entry[:1] not in (b" ", b"?") for entry in entries):
        issues.append("staged")
    if any(entry[3:] not in allowed or entry[:2] not in (b" M", b"M ", b"MM") for entry in entries):
        issues.append("scope")
    modified = {entry[3:] for entry in entries}
    return [name for name in assigned if name.encode() in modified]


def check_exercise(root: Path) -> dict:
    """不執行工作樹的程式，也不改動索引 / Never run the exercise code or refresh its indexes."""
    report = {"format": "jeditor-rehearsal-check/1", "ok": False, "roles": {}}
    roles = report["roles"]
    for role in ("integration", *ASSIGNMENTS):
        roles[role] = {"changed": [], "issues": []}
    try:
        record = read_record(root / "handoffs")
    except (OSError, KeyError, TypeError, ValueError, RecursionError):
        for result in roles.values():
            result["issues"].append("record")
        return report
    for role, result in roles.items():
        issues = result["issues"]
        try:
            if inspect_tree(root / role) != (record["head"], record["tree"]):
                issues.append("base")
            result["changed"] = check_scope(root / role, issues)
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
            issues.append("git")
        if role in ASSIGNMENTS and not check_pair(root / "handoffs" / role, record):
            issues.append("pair")
    report["ok"] = not any(r["issues"] for r in roles.values())
    return report


def print_check(report: dict) -> None:
    """指出要檢查的地方，不顯示絕對路徑 / Explain failures without printing local paths."""
    explanations = {
        "base": "Compare HEAD with the original exercise commit.",
        "record": "Check handoffs/exercise.json or create a new exercise in another folder.",
        "pair": "Check the original handoff.json and sequence.json for this role.",
        "branch": "Check the original branch.",
        "git": "Check worktree links, access and Git ownership under this account.",
        "staged": "Review staged changes.",
        "scope": "Review changes outside the assigned files, including removals and new files.",
    }
    for role, result in report["roles"].items():
        print(f"[{role}]", ", ".join(result["changed"]) or "No assigned edits")
        for issue in result["issues"]:
            print("  -", explanations[issue])
    print("Worktrees and handoffs match the exercise." if report["ok"] else "Check the items above before handing off.")
    print("This check does not run tests or agents.")


def main() -> None:
    """顯示練習入口，不啟動代理或測試 / Show the entry points without starting agents or tests."""
    parser = argparse.ArgumentParser(description="Create an offline pytest exercise. The default is a refund handoff.")
    parser.add_argument("folder", type=Path, help="New exercise folder, or an existing one for --check")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--shipping", action="store_const", dest="review", const=prepare_shipping,
                      help="Review shipping changes in one local Git repository")
    mode.add_argument("--lost-test", action="store_const", dest="review", const=prepare_lost_test,
                      help="Restore a deleted test for free shipping on orders of exactly 50")
    mode.add_argument("--for-agents", action="store_true", help="Leave both worktrees clean for the two assignees")
    mode.add_argument("--check", action="store_true", help="Check the worktrees and original assignments without editing")
    parser.add_argument("--json", action="store_true", help="Return --check results as JSON without local paths")
    args = parser.parse_args()
    if args.json and not args.check:
        parser.error("--json requires --check.")
    if not shutil.which("git"):
        parser.error("Git is required.")
    root = args.folder.absolute()
    if args.check:
        report = check_exercise(root.resolve())
        if args.json:
            print(json.dumps(report, sort_keys=True))
        else:
            print_check(report)
        raise SystemExit(0 if report["ok"] else 1)
    try:
        if args.review:
            args.review(root)
            print("Open", root)
            print("Run these commands in that folder.")
            print("python -m pytest -q -rs")
            print("JEditorNative --review .")
            return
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
    # Windows 重新導向輸出時，系統編碼可能無法表示工作樹路徑。
    # Redirected output on Windows may use a code page that cannot represent the worktree path.
    sys.stdout.reconfigure(encoding="utf-8")
    main()
