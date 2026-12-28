"""
在本機建置一個新版：檢查、編譯、測試、用 Nuitka 打包，再壓成和發布頁同名的 ZIP（只支援 Windows）
Build a new version on this machine: check, compile, test, package with Nuitka, then zip it under the name the release
page uses (Windows only).

用法 / Usage::

    python exe/build_release.py [--build-number N] [--qt DIR] [--cmake PATH] [--skip-tests]

步驟和 .github/workflows/windows.yml 相同，任何一步失敗就停。只在本機產生檔案：不改版本號、不加標籤、不推送也不發布，
正式版仍由推送到 main 的 CI 發布。
The steps are those of .github/workflows/windows.yml, and the first failure stops the run. It only makes files here: no
version change, tag, push or release. Releases still come from CI after a push to main.
"""
from __future__ import annotations

import argparse
import logging
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

from build_nuitka import DIST_DIR, IS_WINDOWS, OUTPUT_DIR, REPO_ROOT, find_cmake, native_steps, project_version
from winget_manifest import archive_hash, archive_name

VENV_SCRIPTS = REPO_ROOT / ".venv" / "Scripts"
CMAKE_CACHE = REPO_ROOT / "build" / "CMakeCache.txt"
QT_CONFIG = Path("lib") / "cmake" / "Qt6" / "Qt6Config.cmake"
# 很多測試會再啟動 Git、Python 或編輯器，所以只用三分之一的處理器，免得互相拖到逾時
# Many tests start Git, Python or the editor themselves, so only a third of the processors are used; more would push
# them into their timeouts.
PROCESSORS_PER_TEST = 3
TEST_TIMEOUT_SECONDS = 600

Step = tuple[str, list[str]]

_logger = logging.getLogger("build_release")


def find_qt(explicit: str | None, cache: Path = CMAKE_CACHE) -> Path:
    """
    找出 Qt：命令列、JEDITOR_QT_DIR，最後是上次建置用的那一份
    Find Qt: the command line, JEDITOR_QT_DIR, then the one the last build used.

    :param explicit: 命令列指定的資料夾 / a folder given on the command line
    :param cache: 上次建置的 CMakeCache.txt / the last build's CMakeCache.txt
    :return: 例如 D:/Qt/6.10.3/msvc2022_64 / for example D:/Qt/6.10.3/msvc2022_64
    :raises FileNotFoundError: 找不到，或指定的資料夾不是 Qt 時 / when there is none, or the given folder is not Qt
    """
    chosen = explicit or os.environ.get("JEDITOR_QT_DIR")
    if not chosen and cache.is_file():
        match = re.search(r"^Qt6_DIR:PATH=(.+)/lib/cmake/Qt6$", cache.read_text(encoding="utf-8"), re.MULTILINE)
        chosen = match.group(1) if match else None
    if not chosen:
        raise FileNotFoundError("Qt not found: pass --qt or set JEDITOR_QT_DIR")
    if not (Path(chosen) / QT_CONFIG).is_file():
        raise FileNotFoundError(f"{chosen} is not a Qt folder: it has no {QT_CONFIG}")
    return Path(chosen).resolve()


def release_steps(cmake: str, run_tests: bool = True, processors: int | None = None) -> list[Step]:
    """
    壓縮之前的所有步驟，依執行順序
    Every step before the archive, in order.

    :param cmake: cmake 的路徑；ctest 用同一個資料夾裡的 / the path of cmake; ctest comes from the same folder
    :param run_tests: 為假時略過 C++ 與 Python 測試 / leave out the C++ and Python tests when false
    :param processors: 處理器數，預設為這台電腦的 / the number of processors, this machine's by default
    :return: (名稱, 指令) 的清單 / (name, command) pairs
    """
    python = str(VENV_SCRIPTS / "python.exe")
    exe = REPO_ROOT / "exe"
    jobs = max(1, (processors or os.cpu_count() or 1) // PROCESSORS_PER_TEST)
    configure, compile_native, explorer, install = ([cmake, *step] for step in native_steps(windows=True))
    cpp_tests: list[Step] = [("C++ tests", [
        str(Path(cmake).with_name("ctest.exe")), "--preset", "release", "--parallel", str(jobs),
        "--timeout", str(TEST_TIMEOUT_SECONDS)])]
    python_tests: list[Step] = [("Python tests", [python, "-m", "pytest"])]
    return [
        # 幾秒就跑完的檢查放最前面，有錯不必等編譯 / The checks that take seconds come first, before the long compile.
        ("Lint", [str(VENV_SCRIPTS / "ruff.exe"), "check", "src", "exe", "tests", "native"]),
        ("Translations", [python, str(exe / "i18n_strings.py"), "--check"]),
        ("Configure", configure),
        ("Compile", compile_native),
        ("Build Explorer extension", explorer),
        *(cpp_tests if run_tests else []),
        ("Install the module", install),
        *(python_tests if run_tests else []),
        ("Package with Nuitka", [python, str(exe / "build_nuitka.py"), "--skip-native"]),
        # 這兩步量的是記憶體與時間，不能和別的步驟同時跑 / These two measure memory and time, so nothing runs beside them.
        ("Memory budget", [python, str(exe / "check_memory.py")]),
        ("Review start-up time", [python, str(exe / "check_review.py")]),
    ]


def run_steps(steps: list[Step]) -> None:
    """
    依序執行，並記錄每一步花的時間
    Run the steps in order and log how long each one takes.

    :param steps: (名稱, 指令) 的清單 / (name, command) pairs
    :raises subprocess.CalledProcessError: 任何一步失敗時 / when a step fails
    """
    for number, (name, command) in enumerate(steps, start=1):
        _logger.info("[%d/%d] %s", number, len(steps), name)
        began = time.monotonic()
        subprocess.run(command, cwd=REPO_ROOT, check=True)
        _logger.info("[%d/%d] %s: done in %.0f s", number, len(steps), name, time.monotonic() - began)


def make_archive(version: str, package: Path = DIST_DIR, output: Path = OUTPUT_DIR) -> tuple[Path, str]:
    """
    把套件壓成 ZIP，執行檔在最上層；同版本的舊檔會被取代
    Zip the package with the executable at its top level, replacing an older file of the same version.

    :param version: 不含 v 的版本 / the version without its v
    :param package: 打包好的資料夾 / the packaged folder
    :param output: ZIP 要放的資料夾 / the folder for the ZIP
    :return: (ZIP 的路徑, SHA-256) / (the ZIP's path, its SHA-256)
    """
    target = output / archive_name(version)
    shutil.make_archive(str(target.with_suffix("")), "zip", root_dir=package)
    return target, archive_hash(target)


def build_number(text: str) -> str:
    """
    檢查建置編號：CMakeLists.txt 會默默忽略不是數字的值
    Check the build number: CMakeLists.txt silently ignores a value that is not a number.

    :param text: 命令列上的值 / the value on the command line
    :return: 同一個值 / the same value
    """
    if not re.fullmatch(r"[0-9]+", text):
        raise argparse.ArgumentTypeError(f"not a build number: {text}")
    return text


def main() -> int:
    """
    命令列進入點 / The command-line entry point.

    :return: 結束代碼 / the exit code
    """
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(
        description="Build, test and zip the Windows editor with its optional Windows 11 Explorer extension.")
    parser.add_argument("--build-number", type=build_number,
                        help="the last part of the version, such as 92 for 0.1.0.92; the editor then looks for updates")
    parser.add_argument("--qt", help="Qt's folder; by default JEDITOR_QT_DIR, then the one the last build used")
    parser.add_argument("--cmake", help="path of cmake")
    parser.add_argument("--skip-tests", action="store_true", help="leave out the C++ and Python tests")
    arguments = parser.parse_args()
    if not IS_WINDOWS:
        parser.error("Windows only; use exe/build_nuitka.py on this system")
    # CMake 與 build_nuitka.py 都從環境變數讀這兩個值 / CMake and build_nuitka.py both read these from the environment.
    os.environ["JEDITOR_BUILD_NUMBER"] = arguments.build_number or ""
    try:
        os.environ["JEDITOR_QT_DIR"] = str(find_qt(arguments.qt))
        version = project_version()
        _logger.info("Building %s with Qt from %s", version, os.environ["JEDITOR_QT_DIR"])
        run_steps(release_steps(find_cmake(arguments.cmake), not arguments.skip_tests))
        archive, digest = make_archive(version)
    except subprocess.CalledProcessError as error:
        _logger.error("Stopped: exit code %d from %s", error.returncode, subprocess.list2cmdline(error.cmd))
        return 1
    except (OSError, ValueError) as error:
        _logger.error("Stopped: %s", error)
        return 1
    _logger.info("Built %s\nSHA-256 %s", archive, digest)
    return 0


if __name__ == "__main__":
    sys.exit(main())
