"""
建置 JEditor Native 的執行檔：先建 C++ 模組，再用 Nuitka 包 Python 啟動層
Build the JEditor Native executable: the C++ module first, then the Python launch
layer packaged with Nuitka.

用法 / Usage::

    python exe/build_nuitka.py [--cmake <cmake.exe>] [--skip-native]

需要 Qt 的路徑在環境變數 JEDITOR_QT_DIR（CMakePresets.json 讀它）。
Qt's location must be in the JEDITOR_QT_DIR environment variable, which CMakePresets.json reads.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import logging
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from urllib.request import urlopen
from zipfile import ZipFile

REPO_ROOT = Path(__file__).resolve().parent.parent
PACKAGE_DIR = REPO_ROOT / "src" / "jeditor_native"
OUTPUT_DIR = REPO_ROOT / "dist"
DIST_DIR = OUTPUT_DIR / "launcher.dist"
EXECUTABLE_NAME = "JEditorNative"

TY_VERSION = "1.5.0"
TY_WHEEL = f"ty-{TY_VERSION}-py3-none-win_amd64.whl"
TY_URL = ("https://files.pythonhosted.org/packages/b2/96/"
          f"e425c6d203dca6ea6a086a9773f48468221743c4fc08618c83adc0631710/{TY_WHEEL}")
TY_SHA256 = "17498058539ef9ba5fc90259ac0e5837f31e98812ffb7c380316aa59ccdab72a"

_logger = logging.getLogger("build_nuitka")

# Visual Studio 自帶的 CMake，PATH 上沒有 cmake 時用 / Visual Studio's own CMake, used when PATH has none.
_VS_CMAKE = Path(r"C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE"
                 r"\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe")


def find_cmake(explicit: str | None) -> str:
    """
    找出要用的 cmake
    Find the cmake to use.

    :param explicit: 命令列指定的路徑 / a path given on the command line
    :return: cmake 的路徑 / the path of cmake
    :raises FileNotFoundError: 找不到時 / when there is none
    """
    for candidate in (explicit, os.environ.get("CMAKE"), shutil.which("cmake"), str(_VS_CMAKE)):
        if candidate and Path(candidate).is_file():
            return candidate
    raise FileNotFoundError("cmake not found: pass --cmake or set CMAKE")


def project_version() -> str:
    """
    從 CMakeLists.txt 的 project() 讀版本，讓執行檔與發行版本一致
    Read the version from project() in CMakeLists.txt, so the executable matches the release.

    :return: 例如 "0.1.0" / for example "0.1.0"
    """
    text = (REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"project\(JEditorNative VERSION ([0-9.]+)", text)
    return match.group(1) if match else "0.0.0"


def nuitka_command(python: str) -> list[str]:
    """
    Nuitka 的指令；C++ 模組與 Qt 的 DLL 由 Nuitka 依相依關係帶進來
    The Nuitka command; the C++ module and Qt's DLLs come in through Nuitka's dependency scan.

    :param python: 執行 Nuitka 的直譯器 / the interpreter that runs Nuitka
    :return: 指令的參數清單 / the command as an argument list
    """
    return [
        python, "-m", "nuitka",
        "--standalone",
        "--assume-yes-for-downloads",
        f"--output-dir={OUTPUT_DIR}",
        f"--output-filename={EXECUTABLE_NAME}",
        f"--windows-icon-from-ico={REPO_ROOT / 'exe' / 'JEditorNative.ico'}",
        # 工作管理員與檔案內容用這些名稱顯示，沒有它們只看得到檔名 / Task Manager and file properties show these;
        # without them only the file name appears.
        "--product-name=JEditor Native",
        "--file-description=JEditor Native",
        "--company-name=JEditor Native",
        f"--product-version={project_version()}",
        f"--file-version={project_version()}",
        "--windows-console-mode=disable",
        "--include-package=jeditor_native",
        # 啟動層只用標準函式庫；擋掉不必要的模組讓執行檔更小
        # The launch layer uses only the standard library; keep the rest out to stay small.
        "--nofollow-import-to=tkinter,unittest,pydoc,email,http,xml,sqlite3",
        str(REPO_ROOT / "exe" / "launcher.py"),
    ]


def copy_qt_plugins() -> None:
    """
    Qt 的外掛是執行時才載入的，Nuitka 看不到，要自己複製
    Qt's plugins are loaded at run time, invisible to Nuitka, so they are copied by hand.

    :raises FileNotFoundError: 套件裡沒有外掛時（C++ 模組沒有安裝）/ when the package has no plugins
    """
    source = PACKAGE_DIR / "qt_plugins"
    if not source.is_dir():
        raise FileNotFoundError(f"{source} is missing; run the native build first")
    target = DIST_DIR / "jeditor_native" / "qt_plugins"
    shutil.rmtree(target, ignore_errors=True)
    shutil.copytree(source, target)


def copy_stable_abi_dll() -> None:
    """
    C++ 模組用穩定 ABI 建置，連結的是 python3.dll；Nuitka 只帶 python3XX.dll，少了它
    載入模組時只會丟出沒有訊息的 ImportError
    The C++ module is built on the stable ABI and links python3.dll; Nuitka ships only
    python3XX.dll, and without python3.dll loading the module fails with a bare ImportError.

    :raises FileNotFoundError: Python 安裝裡沒有 python3.dll 時 / when the Python install has none
    """
    source = Path(sys.base_prefix) / "python3.dll"
    if not source.is_file():
        raise FileNotFoundError(f"{source} is missing")
    shutil.copy2(source, DIST_DIR / source.name)


def copy_python_server() -> None:
    """內建 ty 的獨立執行檔與授權，啟動時不連網 / Bundle standalone ty and its license for offline use."""
    cache = REPO_ROOT / "build" / "servers" / TY_WHEEL
    wheel = cache.read_bytes() if cache.is_file() else b""
    if hashlib.sha256(wheel).hexdigest() != TY_SHA256:
        _logger.info("Downloading %s", TY_WHEEL)
        with urlopen(TY_URL, timeout=60) as response:  # noqa: S310 - 固定 HTTPS 網址 / Pinned HTTPS URL
            wheel = response.read()
        if hashlib.sha256(wheel).hexdigest() != TY_SHA256:
            raise RuntimeError(f"SHA-256 mismatch for {TY_WHEEL}")
        cache.parent.mkdir(parents=True, exist_ok=True)
        cache.write_bytes(wheel)

    target = DIST_DIR / "servers"
    target.mkdir(parents=True, exist_ok=True)
    with ZipFile(io.BytesIO(wheel)) as archive:
        (target / "ty-LICENSE.txt").write_bytes(archive.read(f"ty-{TY_VERSION}.dist-info/licenses/LICENSE"))
        with archive.open(f"ty-{TY_VERSION}.data/scripts/ty.exe") as source, (target / "ty.exe").open("wb") as dest:
            shutil.copyfileobj(source, dest)


def check_executable(seconds: int = 15) -> None:
    """
    啟動執行檔並等它自己結束，確認 C++ 模組真的載入得了。用真正的 Windows 平台：
    發佈版只帶 qwindows 外掛，沒有 offscreen。
    Start the executable and let it quit on its own, proving the C++ module actually loads. The
    real Windows platform is used: the release ships only the qwindows plugin, not offscreen.

    :param seconds: 編輯器開著的秒數 / how long the editor stays open
    :raises RuntimeError: 執行檔沒有正常結束時 / when the executable does not exit cleanly
    """
    environment = dict(os.environ)
    environment.pop("QT_QPA_PLATFORM", None)
    environment["JEDITOR_EXIT_AFTER_MS"] = str(seconds * 1000)
    # 不讓開發環境的 Python 與 Qt 混進來 / Keep the development Python and Qt out of the way.
    environment["PATH"] = os.environ.get("SystemRoot", r"C:\Windows") + r"\System32"
    environment.pop("PYTHONPATH", None)
    # 用暫存的設定資料夾：檢查時開專案會寫入最近專案等設定，不能動到使用者的設定檔
    # A temporary settings folder: opening the project writes recent projects and other settings,
    # which must never touch the user's own settings file.
    with tempfile.TemporaryDirectory(prefix="jeditor-check-") as config_dir:
        environment["JEDITOR_CONFIG_DIR"] = config_dir
        result = subprocess.run([str(DIST_DIR / f"{EXECUTABLE_NAME}.exe"), str(REPO_ROOT)], env=environment,
                                capture_output=True, text=True, timeout=seconds + 60, check=False)
    if result.returncode != 0:
        raise RuntimeError(f"the executable exited with {result.returncode}: {result.stderr.strip()}")
    _logger.info("The executable started and exited cleanly")


def build(cmake: str, skip_native: bool) -> None:
    """
    依序建置 C++ 模組與執行檔
    Build the C++ module, then the executable.

    :param cmake: cmake 的路徑 / the path of cmake
    :param skip_native: 為真時沿用已安裝的 C++ 模組 / reuse the installed C++ module when true
    :raises subprocess.CalledProcessError: 任何一步失敗時 / when a step fails
    """
    if not skip_native:
        for step in (["--preset", "windows"], ["--build", "--preset", "release"],
                     ["--install", "build", "--config", "Release"]):
            subprocess.run([cmake, *step], cwd=REPO_ROOT, check=True)
    environment = dict(os.environ)
    environment["PYTHONPATH"] = os.pathsep.join(filter(None, [str(REPO_ROOT / "src"), environment.get("PYTHONPATH")]))
    subprocess.run(nuitka_command(sys.executable), cwd=REPO_ROOT, env=environment, check=True)
    copy_qt_plugins()
    copy_stable_abi_dll()
    copy_python_server()
    for helper in ("JEditorDocs.exe", "JEditorMcp.exe", "JEditorShare.exe", "Qt6Network.dll"):
        shutil.copy2(PACKAGE_DIR / helper, DIST_DIR)
    # 有 WebEngine 時才有 webview 資料夾（Jupyter 的 JavaScript 元件）/ The webview folder exists only with WebEngine.
    # 有 Multimedia 時才有 media 資料夾（音訊與影片播放器）/ The media folder exists only with Qt Multimedia.
    for folder in ("webview", "media"):
        source = PACKAGE_DIR / folder
        if source.is_dir():
            shutil.rmtree(DIST_DIR / folder, ignore_errors=True)
            shutil.copytree(source, DIST_DIR / folder)
    _logger.info("Built %s", DIST_DIR / f"{EXECUTABLE_NAME}.exe")
    check_executable()


def main() -> int:
    """
    命令列進入點 / The command-line entry point.

    :return: 結束代碼 / the exit code
    """
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    parser.add_argument("--cmake", help="path of cmake.exe")
    parser.add_argument("--skip-native", action="store_true", help="reuse the C++ module already installed in src/")
    arguments = parser.parse_args()
    build(find_cmake(arguments.cmake), arguments.skip_native)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
