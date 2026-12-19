"""
建置 JEditor Native 的執行檔：先建 C++ 模組，再用 Nuitka 包 Python 啟動層
Build the JEditor Native executable: the C++ module first, then the Python launch
layer packaged with Nuitka.

用法 / Usage::

    python exe/build_nuitka.py [--cmake <cmake>] [--skip-native]

需要 Qt 的路徑在環境變數 JEDITOR_QT_DIR（CMakePresets.json 讀它）。Windows 用 windows 預設組態，
Linux（x64 與 Raspberry Pi 等 ARM64）用 linux 預設組態，Linux 上的 Nuitka 還需要 patchelf。
Qt's location must be in the JEDITOR_QT_DIR environment variable, which CMakePresets.json reads. Windows uses the
windows preset and Linux (x64, and ARM64 such as a Raspberry Pi) the linux preset; Nuitka on Linux also needs
patchelf.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import logging
import os
import platform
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
IS_WINDOWS = sys.platform == "win32"
# 執行檔的副檔名：只有 Windows 有 / The executable suffix: Windows only.
EXE_SUFFIX = ".exe" if IS_WINDOWS else ""
HELPERS = ("JEditorDocs", "JEditorMcp", "JEditorShare")

TY_VERSION = "1.5.0"
_PYPI = "https://files.pythonhosted.org/packages"
# 每個平台的 ty 輪檔：(檔名, 網址, SHA-256)，以 (sys.platform, 機器架構) 查 / ty's wheel per platform:
# (file name, URL, SHA-256), keyed by (sys.platform, machine).
_TY_WHEELS = {
    ("win32", "x86_64"): (
        f"ty-{TY_VERSION}-py3-none-win_amd64.whl",
        f"{_PYPI}/b2/96/e425c6d203dca6ea6a086a9773f48468221743c4fc08618c83adc0631710",
        "17498058539ef9ba5fc90259ac0e5837f31e98812ffb7c380316aa59ccdab72a"),
    ("linux", "x86_64"): (
        f"ty-{TY_VERSION}-py3-none-manylinux2014_x86_64.manylinux_2_17_x86_64.whl",
        f"{_PYPI}/e9/55/3bd5e411bc3b41c457fb0c4a61e19db5223b47b2b7ce6a10273d7247fe44",
        "af44fb4ec1a86f03c1689e45428886a9c1758307ef39af094f143d067534543a"),
    ("linux", "aarch64"): (
        f"ty-{TY_VERSION}-py3-none-manylinux2014_aarch64.manylinux_2_17_aarch64.whl",
        f"{_PYPI}/9f/00/71f2e242fb4194037a6f196e9289d9436fcf7b3161af9769eb1999db7e64",
        "6e73da1399c70f802c717f1bc2983e5dc86118f80dc63653788a450c166d45b7"),
}
_MACHINE_ALIASES = {"amd64": "x86_64", "x64": "x86_64", "arm64": "aarch64"}


def ty_wheel(system: str = sys.platform, machine: str = platform.machine()) -> tuple[str, str, str] | None:
    """
    目前平台要內建的 ty 輪檔
    The ty wheel to bundle on a platform.

    :param system: ``sys.platform`` 的值 / the value of ``sys.platform``
    :param machine: ``platform.machine()`` 的值 / the value of ``platform.machine()``
    :return: (檔名, 網址, SHA-256)；沒有對應的輪檔時為 None / (file name, URL, SHA-256), or None when no wheel fits
    """
    machine = machine.lower()
    entry = _TY_WHEELS.get((system, _MACHINE_ALIASES.get(machine, machine)))
    if entry is None:
        return None
    name, folder, digest = entry
    return name, f"{folder}/{name}", digest


TY_WHEEL, TY_URL, TY_SHA256 = ty_wheel() or ("", "", "")
TY_SCRIPT = f"ty{EXE_SUFFIX}"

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


def nuitka_command(python: str, windows: bool = IS_WINDOWS) -> list[str]:
    """
    Nuitka 的指令；C++ 模組與 Qt 的共享函式庫由 Nuitka 依相依關係帶進來
    The Nuitka command; the C++ module and Qt's shared libraries come in through Nuitka's dependency scan.

    :param python: 執行 Nuitka 的直譯器 / the interpreter that runs Nuitka
    :param windows: 為真時加上 Windows 才有的圖示、版本資訊與無主控台模式 / add the Windows-only icon, version
                    information and console-less mode when true
    :return: 指令的參數清單 / the command as an argument list
    """
    return [
        python, "-m", "nuitka",
        "--standalone",
        "--assume-yes-for-downloads",
        f"--output-dir={OUTPUT_DIR}",
        f"--output-filename={EXECUTABLE_NAME}",
        *(_windows_options() if windows else []),
        "--include-package=jeditor_native",
        # 啟動層只用標準函式庫；擋掉不必要的模組讓執行檔更小
        # The launch layer uses only the standard library; keep the rest out to stay small.
        "--nofollow-import-to=tkinter,unittest,pydoc,email,http,xml,sqlite3",
        str(REPO_ROOT / "exe" / "launcher.py"),
    ]


def _windows_options() -> list[str]:
    """
    只有 Windows 的 Nuitka 選項：圖示、檔案內容的版本資訊、不開主控台
    The Windows-only Nuitka options: the icon, the version information in file properties, no console.

    :return: 選項清單 / the options
    """
    return [
        f"--windows-icon-from-ico={REPO_ROOT / 'exe' / 'JEditorNative.ico'}",
        # 工作管理員與檔案內容用這些名稱顯示，沒有它們只看得到檔名 / Task Manager and file properties show these;
        # without them only the file name appears.
        "--product-name=JEditor Native",
        "--file-description=JEditor Native",
        "--company-name=JEditor Native",
        f"--product-version={project_version()}",
        f"--file-version={project_version()}",
        "--windows-console-mode=disable",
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


def copy_qt_libraries() -> None:
    """
    Linux 上把套件的 lib/（帶進來的 Qt）放到 dist 的 jeditor_native/lib：外掛的 RUNPATH 是 $ORIGIN/../../lib，
    要和開發時的版面相同；dist 最上層的 lib 是指向它的相對連結，讓輔助程式的 $ORIGIN/lib 也找得到
    On Linux, copy the package's lib/ (the bundled Qt) to jeditor_native/lib in dist: the plugins' RUNPATH is
    $ORIGIN/../../lib, so the layout must match development; a relative link named lib at the top of dist points to
    it so the helpers' $ORIGIN/lib resolves as well.

    :raises FileNotFoundError: 套件裡沒有 lib/ 時（以系統的 Qt 建置）/ when the package has no lib/ (built on a system Qt)
    """
    source = PACKAGE_DIR / "lib"
    if not source.is_dir():
        raise FileNotFoundError(f"{source} is missing; configure with -DJEDITOR_BUNDLE_QT=ON and install again")
    target = DIST_DIR / "jeditor_native" / "lib"
    shutil.rmtree(target, ignore_errors=True)
    shutil.copytree(source, target, symlinks=True)
    link = DIST_DIR / "lib"
    if link.is_symlink() or link.is_file():
        link.unlink()
    elif link.is_dir():
        shutil.rmtree(link)
    link.symlink_to(Path("jeditor_native") / "lib", target_is_directory=True)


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
    if not TY_WHEEL:
        _logger.info("No ty wheel for %s %s; the package uses a ty or other server from PATH", sys.platform,
                     platform.machine())
        return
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
        server = target / TY_SCRIPT
        with archive.open(f"ty-{TY_VERSION}.data/scripts/{TY_SCRIPT}") as source, server.open("wb") as dest:
            shutil.copyfileobj(source, dest)
    # 輪檔裡的 zip 不保留執行權限 / The zip inside the wheel keeps no execute permission.
    server.chmod(0o755)


def isolated_path(windows: bool = IS_WINDOWS) -> str:
    """
    檢查執行檔時用的最小 PATH，不讓開發環境的 Python 與 Qt 混進來
    The minimal PATH for the executable check, keeping the development Python and Qt out of the way.

    :param windows: 為真時用 Windows 的系統資料夾 / use the Windows system folder when true
    :return: PATH 的值 / the value of PATH
    """
    if windows:
        return os.environ.get("SystemRoot", r"C:\Windows") + r"\System32"
    return os.pathsep.join(["/usr/bin", "/bin"])


def check_executable(seconds: int = 15) -> None:
    """
    啟動執行檔並等它自己結束，確認 C++ 模組真的載入得了。用真正的視窗平台：發佈版只帶 qwindows
    （Linux 上是 xcb 與 Wayland）外掛，沒有 offscreen；沒有螢幕的 Linux 機器用 xvfb-run 執行。
    Start the executable and let it quit on its own, proving the C++ module actually loads. The real
    windowing platform is used: the release ships only the qwindows plugin (xcb and Wayland on Linux),
    not offscreen; run under xvfb-run on a Linux machine without a display.

    :param seconds: 編輯器開著的秒數 / how long the editor stays open
    :raises RuntimeError: 執行檔沒有正常結束時 / when the executable does not exit cleanly
    """
    environment = dict(os.environ)
    environment.pop("QT_QPA_PLATFORM", None)
    environment["JEDITOR_EXIT_AFTER_MS"] = str(seconds * 1000)
    environment["PATH"] = isolated_path()
    for name in ("PYTHONPATH", "LD_LIBRARY_PATH", "QT_PLUGIN_PATH"):
        environment.pop(name, None)
    # 用暫存的設定資料夾：檢查時開專案會寫入最近專案等設定，不能動到使用者的設定檔
    # A temporary settings folder: opening the project writes recent projects and other settings,
    # which must never touch the user's own settings file.
    with tempfile.TemporaryDirectory(prefix="jeditor-check-") as config_dir:
        environment["JEDITOR_CONFIG_DIR"] = config_dir
        result = subprocess.run([str(DIST_DIR / f"{EXECUTABLE_NAME}{EXE_SUFFIX}"), str(REPO_ROOT)], env=environment,
                                capture_output=True, text=True, timeout=seconds + 60, check=False)
    if result.returncode != 0:
        raise RuntimeError(f"the executable exited with {result.returncode}: {result.stderr.strip()}")
    _logger.info("The executable started and exited cleanly")


def native_steps(windows: bool = IS_WINDOWS) -> list[list[str]]:
    """
    建置並安裝 C++ 模組的 cmake 步驟（CMakePresets.json 的預設組態）
    The cmake steps that build and install the C++ module (the presets in CMakePresets.json).

    :param windows: 為真時用 Windows 的預設組態，否則用 Linux 的 / the Windows presets when true, else the Linux ones
    :return: 每一步的 cmake 參數 / the cmake arguments of each step
    """
    if windows:
        return [["--preset", "windows"], ["--build", "--preset", "release"],
                ["--install", "build", "--config", "Release"]]
    return [["--preset", "linux"], ["--build", "--preset", "linux"], ["--install", "build-linux"]]


def package_files(windows: bool = IS_WINDOWS) -> list[str]:
    """
    要放到執行檔旁邊的輔助程式；Windows 另外帶 QtNetwork 的 DLL，Linux 的在 lib/ 裡
    The helper programs placed beside the executable; Windows also takes QtNetwork's DLL, which on
    Linux is inside lib/.

    :param windows: 為真時用 Windows 的檔名 / use the Windows file names when true
    :return: 套件資料夾裡的檔名 / the file names in the package folder
    """
    suffix = ".exe" if windows else ""
    return [f"{helper}{suffix}" for helper in HELPERS] + (["Qt6Network.dll"] if windows else [])


def build(cmake: str, skip_native: bool) -> None:
    """
    依序建置 C++ 模組與執行檔
    Build the C++ module, then the executable.

    :param cmake: cmake 的路徑 / the path of cmake
    :param skip_native: 為真時沿用已安裝的 C++ 模組 / reuse the installed C++ module when true
    :raises subprocess.CalledProcessError: 任何一步失敗時 / when a step fails
    """
    if not skip_native:
        for step in native_steps():
            subprocess.run([cmake, *step], cwd=REPO_ROOT, check=True)
    environment = dict(os.environ)
    environment["PYTHONPATH"] = os.pathsep.join(filter(None, [str(REPO_ROOT / "src"), environment.get("PYTHONPATH")]))
    subprocess.run(nuitka_command(sys.executable), cwd=REPO_ROOT, env=environment, check=True)
    copy_qt_plugins()
    if IS_WINDOWS:
        copy_stable_abi_dll()
    else:
        copy_qt_libraries()
    copy_python_server()
    for name in package_files():
        shutil.copy2(PACKAGE_DIR / name, DIST_DIR)
    # 有 WebEngine 時才有 webview 資料夾（Jupyter 的 JavaScript 元件）/ The webview folder exists only with WebEngine.
    # 有 Multimedia 時才有 media 資料夾（音訊與影片播放器）/ The media folder exists only with Qt Multimedia.
    for folder in ("webview", "media"):
        source = PACKAGE_DIR / folder
        if source.is_dir():
            shutil.rmtree(DIST_DIR / folder, ignore_errors=True)
            shutil.copytree(source, DIST_DIR / folder, symlinks=True)
    _logger.info("Built %s", DIST_DIR / f"{EXECUTABLE_NAME}{EXE_SUFFIX}")
    check_executable()


def main() -> int:
    """
    命令列進入點 / The command-line entry point.

    :return: 結束代碼 / the exit code
    """
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    parser.add_argument("--cmake", help="path of cmake")
    parser.add_argument("--skip-native", action="store_true", help="reuse the C++ module already installed in src/")
    arguments = parser.parse_args()
    build(find_cmake(arguments.cmake), arguments.skip_native)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
