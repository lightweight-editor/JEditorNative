"""
用封裝好的執行檔跑效能腳本，任何一步的記憶體超過門檻就失敗
Run the performance script in the packaged executable and fail when a step uses more memory than its budget.

用法 / Usage::

    python exe/check_memory.py [--executable PATH] [--report FILE]

專案的目標就是省記憶體，所以每次建置都量。門檻是各平台共用的上限，遠高於實測值：它只擋下嚴重的失控，緩慢的成長要看報告裡
每一步的數字。刻意要超過上限時，在同一個 commit 裡調整 BUDGETS 並說明原因。
Low memory is the point of this project, so every build measures it. The budget is one ceiling for all platforms, far above
the measured values: it stops only a serious runaway, and gradual growth shows in the report's number for each step. A change
that is meant to exceed the ceiling raises BUDGETS in the same commit and says why.
"""
from __future__ import annotations

import argparse
import json
import logging
import os
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
SCRIPT = REPO_ROOT / "exe" / "memory_check.perf"
MEBIBYTE = 1024 * 1024
TIMEOUT_SECONDS = 180
SAMPLE_FUNCTIONS = 120

# 各平台的上限（MiB）。Windows 量私有記憶體，Linux 與 macOS 量實體記憶體（含共用的 Qt 函式庫），所以數字不能互比。
# The limits per platform in MiB. Windows measures private memory; Linux and macOS measure resident memory, shared Qt
# libraries included, so the numbers do not compare with each other.
BUDGETS = {"win32": 512, "linux": 512, "darwin": 512}

_logger = logging.getLogger("check_memory")


def default_executable(system: str = sys.platform) -> Path:
    """
    build_nuitka.py 建出的執行檔
    The executable that build_nuitka.py makes.

    :param system: ``sys.platform`` 的值 / the value of ``sys.platform``
    :return: 執行檔路徑 / the path of the executable
    """
    if system == "darwin":
        return REPO_ROOT / "dist" / "JEditor Native.app" / "Contents" / "MacOS" / "JEditorNative"
    name = "JEditorNative.exe" if system == "win32" else "JEditorNative"
    return REPO_ROOT / "dist" / "launcher.dist" / name


def write_sample_project(folder: Path) -> None:
    """
    寫出要開啟的示範專案：每次內容都一樣，量到的數字才能比較
    Write the sample project to open. Its content never varies, so the measurements compare.

    :param folder: 專案資料夾 / the project folder
    """
    functions = [f'def compute_{i}(value: int) -> int:\n    """第 {i} 個計算 / Computation {i}."""\n'
                 f"    total = value * {i}\n    return total + {i}\n" for i in range(SAMPLE_FUNCTIONS)]
    (folder / "main.py").write_text("\n\n".join(functions), encoding="utf-8")
    (folder / "README.md").write_text("# Sample\n\nA project for measuring memory.\n", encoding="utf-8")


def over_budget(steps: list[dict[str, object]], budget_mib: int) -> list[str]:
    """
    超過門檻或沒有做成的步驟
    The steps that used more than the budget or did not work.

    :param steps: 報告裡的步驟 / the steps of the report
    :param budget_mib: 上限（MiB）/ the limit in MiB
    :return: 每個問題一行，沒有問題時是空清單 / one line per problem, or an empty list
    """
    problems = [] if steps else ["the report has no steps"]
    for step in steps:
        used = int(step["memory"]) / MEBIBYTE
        if step["problem"]:
            problems.append(f"{step['step']}: {step['problem']}")
        if used <= 0:
            problems.append(f"{step['step']}: memory could not be measured")
        elif used > budget_mib:
            problems.append(f"{step['step']}: {used:.1f} MiB, over the budget of {budget_mib} MiB")
    return problems


def measure(executable: Path) -> list[dict[str, object]]:
    """
    以暫存的設定資料夾啟動編輯器、執行腳本並讀回報告
    Start the editor with a throw-away settings folder, run the script and read the report back.

    :param executable: 要量的執行檔 / the executable to measure
    :return: 報告裡的步驟 / the steps of the report
    :raises RuntimeError: 編輯器沒有正常結束或沒有寫出報告時 / when the editor fails or writes no report
    """
    with tempfile.TemporaryDirectory(prefix="jeditor-memory-") as temporary:
        folder = Path(temporary)
        project = folder / "project"
        project.mkdir()
        write_sample_project(project)
        report = folder / "report.json"
        # 不讀開發者自己的代理紀錄，數字才可比 / Without the developer's own agent records, so that the numbers compare.
        environment = {"JEDITOR_AGENT_HOME": str(folder / "home"), **os.environ,
                       "JEDITOR_CONFIG_DIR": str(folder / "config"), "JEDITOR_PERF_SCRIPT": str(SCRIPT),
                       "JEDITOR_PERF_REPORT": str(report)}
        result = subprocess.run([str(executable), str(project)], env=environment, capture_output=True, text=True,
                                timeout=TIMEOUT_SECONDS, check=False)
        if result.returncode != 0 or not report.is_file():
            raise RuntimeError(f"the editor exited with {result.returncode}: {result.stderr.strip()}")
        return json.loads(report.read_text(encoding="utf-8"))["steps"]


def main() -> int:
    """
    命令列進入點
    The command line entry point.

    :return: 超過門檻時為 1 / 1 when a step is over budget
    """
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(description="Check the editor's memory against its budget")
    parser.add_argument("--executable", type=Path, default=default_executable())
    parser.add_argument("--report", type=Path, help="also write the measurements to this JSON file")
    arguments = parser.parse_args()
    steps = measure(arguments.executable)
    budget = BUDGETS[sys.platform]
    for step in steps:
        _logger.info("%8.1f MiB  %6d ms  %s", int(step["memory"]) / MEBIBYTE, step["milliseconds"], str(step["step"]).strip())
    if arguments.report:
        arguments.report.write_text(json.dumps(steps, indent=2), encoding="utf-8")
    problems = over_budget(steps, budget)
    for problem in problems:
        _logger.error("%s", problem)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
