"""
量 `--review` 從啟動到看見第一個差異要多久，超過上限就失敗
Measure how long `--review` takes from launch to the first visible difference and fail above the limit.

用法 / Usage::

    python exe/check_review.py [--executable PATH] [--runs N]

審查視窗要在「看一下就關」時也划算，所以啟動時間是功能的一部分。取幾次裡最快的一次，機器忙碌時才不會誤判。
The review window has to be worth opening for a quick look, so its start-up time is part of the feature. The fastest of a few
runs counts, so a busy machine does not fail the check.
"""
from __future__ import annotations

import argparse
import json
import logging
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from check_memory import MEBIBYTE, default_executable

TIMEOUT_SECONDS = 120
SAMPLE_FILES = 200
CHANGED_FILES = 20
# 上限（毫秒）：CI 的機器慢而且共用，所以遠高於本機實測值 / The limit in milliseconds. CI machines are slow and shared, so it is far
# above what a desktop computer measures.
LIMIT_MS = 8000

_logger = logging.getLogger("check_review")


def run_git(folder: Path, *arguments: str) -> None:
    """
    在示範專案裡執行 git
    Run git in the sample project.

    :param folder: 專案資料夾 / the project folder
    :param arguments: git 的參數 / the arguments for git
    """
    identity = ["-c", "user.name=Sample", "-c", "user.email=sample@example.invalid", "-c", "commit.gpgsign=false"]
    subprocess.run([shutil.which("git") or "git", *identity, *arguments], cwd=folder, check=True, capture_output=True)


def write_sample_repository(folder: Path) -> None:
    """
    寫出一個提交過、之後有幾個檔案被改過的專案
    Write a project with one commit and a few files changed after it.

    :param folder: 專案資料夾 / the project folder
    """
    folder.mkdir()
    lines = [f"value_{i} = {i}" for i in range(100)]
    for number in range(SAMPLE_FILES):
        (folder / f"module_{number:03}.py").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    run_git(folder, "init", "-b", "main")
    run_git(folder, "add", ".")
    run_git(folder, "commit", "-m", "Sample")
    for number in range(CHANGED_FILES):
        changed = list(lines)
        changed[10] = f"value_10 = {number + 1000}"
        changed.insert(60, "added = True")
        (folder / f"module_{number:03}.py").write_text("\n".join(changed) + "\n", encoding="utf-8", newline="\n")


def measure(executable: Path) -> tuple[float, float]:
    """
    啟動一次，回傳毫秒數與當時的記憶體
    Launch once and return the milliseconds taken and the memory used then.

    :param executable: 要量的執行檔 / the executable to measure
    :return: 毫秒與 MiB / milliseconds and MiB
    :raises RuntimeError: 沒有正常結束或沒有看到差異時 / when it fails or shows no difference
    """
    with tempfile.TemporaryDirectory(prefix="jeditor-review-", ignore_cleanup_errors=True) as temporary:
        folder = Path(temporary)
        write_sample_repository(folder / "project")
        script = folder / "review.perf"
        script.write_text("%waitForReview 60000\n", encoding="utf-8")
        report = folder / "report.json"
        # 不讀開發者自己的代理紀錄，數字才可比 / Without the developer's own agent records, so that the numbers compare.
        environment = {"JEDITOR_AGENT_HOME": str(folder / "home"), **os.environ,
                       "JEDITOR_CONFIG_DIR": str(folder / "config"), "JEDITOR_PERF_SCRIPT": str(script),
                       "JEDITOR_PERF_REPORT": str(report)}
        started = time.time()
        result = subprocess.run([str(executable), "--review", str(folder / "project")], env=environment, capture_output=True,
                                text=True, timeout=TIMEOUT_SECONDS, check=False)
        if result.returncode != 0 or not report.is_file():
            raise RuntimeError(f"the editor exited with {result.returncode}: {result.stderr.strip()}")
        step = json.loads(report.read_text(encoding="utf-8"))["steps"][0]
        if step["problem"]:
            raise RuntimeError(step["problem"])
        return step["finishedAt"] - started * 1000, step["memory"] / MEBIBYTE


def main() -> int:
    """
    命令列進入點
    The command line entry point.

    :return: 超過上限時為 1 / 1 above the limit
    """
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(description="Check how soon the review window shows a difference")
    parser.add_argument("--executable", type=Path, default=default_executable())
    parser.add_argument("--runs", type=int, default=3)
    arguments = parser.parse_args()
    results = [measure(arguments.executable) for _ in range(arguments.runs)]
    for milliseconds, memory in results:
        _logger.info("%6.0f ms  %6.1f MiB", milliseconds, memory)
    fastest = min(milliseconds for milliseconds, _ in results)
    if fastest > LIMIT_MS:
        _logger.error("the fastest launch took %.0f ms, over the limit of %d ms", fastest, LIMIT_MS)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
