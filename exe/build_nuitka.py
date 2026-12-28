"""
建置 JEditor Native 的執行檔：先建 C++ 模組，再用 Nuitka 包 Python 啟動層
Build the JEditor Native executable: the C++ module first, then the Python launch
layer packaged with Nuitka.

用法 / Usage::

    python exe/build_nuitka.py [--cmake <cmake>] [--skip-native]

需要 Qt 的路徑在環境變數 JEDITOR_QT_DIR（CMakePresets.json 讀它）。Windows 用 windows 預設組態，
Linux（x64 與 Raspberry Pi 等 ARM64）用 linux 預設組態，Linux 上的 Nuitka 還需要 patchelf。macOS（Apple 晶片）
用 macos 預設組態，產生 dist/JEditor Native.app。
Qt's location must be in the JEDITOR_QT_DIR environment variable, which CMakePresets.json reads. Windows uses the
windows preset and Linux (x64, and ARM64 such as a Raspberry Pi) the linux preset; Nuitka on Linux also needs
patchelf. macOS (Apple silicon) uses the macos preset and produces dist/JEditor Native.app.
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
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from urllib.request import urlopen
from zipfile import BadZipFile, ZipFile

REPO_ROOT = Path(__file__).resolve().parent.parent
PACKAGE_DIR = REPO_ROOT / "src" / "jeditor_native"
OUTPUT_DIR = REPO_ROOT / "dist"
DIST_DIR = OUTPUT_DIR / "launcher.dist"
EXPLORER_MSIX = REPO_ROOT / "build" / "native" / "explorer" / "Release" / "JEditorExplorer.msix"
EXECUTABLE_NAME = "JEditorNative"
IS_WINDOWS = sys.platform == "win32"
IS_MACOS = sys.platform == "darwin"
# 執行檔的副檔名：只有 Windows 有 / The executable suffix: Windows only.
EXE_SUFFIX = ".exe" if IS_WINDOWS else ""
HELPERS = ("JEditorDocs", "JEditorMcp", "JEditorShare")

# macOS 上產生的是 .app；Nuitka 的 standalone 資料夾就是裡面的 Contents/MacOS
# On macOS the result is an .app; Nuitka's standalone folder is its Contents/MacOS.
APP_NAME = "JEditor Native"
APP_BUNDLE = OUTPUT_DIR / f"{APP_NAME}.app"
BUNDLE_ID = "io.github.lightweight-editor.jeditor-native"
# Qt 6.10 支援的最低版本，和 CMakePresets.json 的 CMAKE_OSX_DEPLOYMENT_TARGET 相同
# The oldest version Qt 6.10 supports, the same as CMAKE_OSX_DEPLOYMENT_TARGET in CMakePresets.json.
MACOS_MIN_VERSION = "15.0"
MACOS_ICON = REPO_ROOT / "build-macos" / "JEditorNative.icns"
if IS_MACOS:
    DIST_DIR = APP_BUNDLE / "Contents" / "MacOS"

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
    ("darwin", "aarch64"): (
        f"ty-{TY_VERSION}-py3-none-macosx_11_0_arm64.whl",
        f"{_PYPI}/b2/19/b6681ee5642d6ac2b3b40cc7599c14cd518238b14b7d94d67d8e1ab1f3ff",
        "ad9f3530a051f37eae87a95abb52fb41d0ebc664c8dfed5e2b151da626423168"),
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

    正式版的 CI 以 JEDITOR_BUILD_NUMBER 給建置編號，和 CMakeLists.txt 一樣接在後面
    A release build in CI passes its number in JEDITOR_BUILD_NUMBER, appended as CMakeLists.txt does.

    :return: 例如 "0.1.0" 或 "0.1.0.73" / for example "0.1.0" or "0.1.0.73"
    """
    text = (REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"project\(JEditorNative VERSION ([0-9.]+)", text)
    version = match.group(1) if match else "0.0.0"
    build = os.environ.get("JEDITOR_BUILD_NUMBER", "")
    return f"{version}.{build}" if build.isdigit() else version


def nuitka_command(python: str, windows: bool = IS_WINDOWS, macos: bool = IS_MACOS) -> list[str]:
    """
    Nuitka 的指令；C++ 模組與 Qt 的共享函式庫由 Nuitka 依相依關係帶進來（macOS 例外，見 _macos_options）
    The Nuitka command; the C++ module and Qt's shared libraries come in through Nuitka's dependency scan (except on
    macOS, see _macos_options).

    :param python: 執行 Nuitka 的直譯器 / the interpreter that runs Nuitka
    :param windows: 為真時加上 Windows 才有的圖示、版本資訊與無主控台模式 / add the Windows-only icon, version
                    information and console-less mode when true
    :param macos: 為真時建出 .app / build an .app when true
    :return: 指令的參數清單 / the command as an argument list
    """
    return [
        python, "-m", "nuitka",
        "--standalone",
        "--assume-yes-for-downloads",
        f"--output-dir={OUTPUT_DIR}",
        f"--output-filename={EXECUTABLE_NAME}",
        *(_windows_options() if windows else []),
        *(_macos_options() if macos else []),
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


def _macos_options() -> list[str]:
    """
    只有 macOS 的 Nuitka 選項：.app 的名稱、識別碼、版本與圖示。C++ 模組不交給 Nuitka 處理：Nuitka 會把它依賴的
    Qt framework 改寫到別的路徑，外掛卻從 @loader_path/../../lib 載入，同一個 Qt 會載入兩份；模組與 Qt 改在
    Nuitka 之後照開發時的版面放進 .app（copy_core_module、copy_qt_frameworks）
    The macOS-only Nuitka options: the .app's name, identifier, version and icon. The C++ module is kept away from
    Nuitka: it would rewrite the module's Qt frameworks to other paths while the plugins load Qt from
    @loader_path/../../lib, loading Qt twice; the module and Qt go into the .app after Nuitka in the development
    layout instead (copy_core_module, copy_qt_frameworks).

    :return: 選項清單 / the options
    """
    return [
        "--macos-create-app-bundle",
        f"--output-folder-name={APP_NAME}",
        f"--macos-app-name={APP_NAME}",
        f"--macos-signed-app-name={BUNDLE_ID}",
        f"--macos-app-version={project_version()}",
        f"--macos-app-macos-min-version={MACOS_MIN_VERSION}",
        "--macos-app-mode=gui",
        f"--macos-app-icon={MACOS_ICON}",
        "--nofollow-import-to=jeditor_native._core",
    ]


def macos_iconset_entries(source_pixels: int = 256) -> list[tuple[str, int]]:
    """
    .iconset 裡的檔名與像素，只取不必放大原圖的尺寸
    The file names and pixel sizes inside an .iconset, only those that do not enlarge the source image.

    :param source_pixels: 原圖的邊長 / the source image's side
    :return: (檔名, 邊長) 的清單 / (file name, side) pairs
    """
    entries = []
    for points in (16, 32, 128, 256, 512):
        for scale, suffix in ((1, ""), (2, "@2x")):
            if points * scale <= source_pixels:
                entries.append((f"icon_{points}x{points}{suffix}.png", points * scale))
    return entries


def make_macos_icon(target: Path = MACOS_ICON) -> Path:
    """
    用 macOS 內建的 sips 與 iconutil 從 PNG 做出 .icns（Nuitka 自己轉換要另外裝 imageio）
    Make the .icns from the PNG with macOS's own sips and iconutil (Nuitka's own conversion needs imageio).

    :param target: 輸出的 .icns / the .icns to write
    :return: target
    """
    source = REPO_ROOT / "exe" / "JEditorNative.png"
    with tempfile.TemporaryDirectory(prefix="jeditor-icon-") as folder:
        iconset = Path(folder) / "JEditorNative.iconset"
        iconset.mkdir()
        for name, pixels in macos_iconset_entries():
            subprocess.run(["/usr/bin/sips", "-z", str(pixels), str(pixels), str(source), "--out", str(iconset / name)],
                           check=True, capture_output=True)
        target.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["/usr/bin/iconutil", "-c", "icns", str(iconset), "-o", str(target)], check=True)
    return target


def collect_app_bundle() -> None:
    """
    確認 Nuitka 建出的 .app 叫做 APP_BUNDLE；舊版 Nuitka 不認得 --output-folder-name 時改名
    Make sure the .app Nuitka built is APP_BUNDLE, renaming it when an older Nuitka ignored --output-folder-name.

    :raises FileNotFoundError: 沒有 .app 時 / when there is no .app
    """
    if APP_BUNDLE.is_dir():
        return
    bundles = sorted(OUTPUT_DIR.glob("*.app"), key=lambda bundle: bundle.stat().st_mtime)
    if not bundles:
        raise FileNotFoundError(f"Nuitka built no .app in {OUTPUT_DIR}")
    bundles[-1].rename(APP_BUNDLE)


def copy_core_module() -> None:
    """
    macOS 上 C++ 模組不經過 Nuitka（見 _macos_options），原樣放進 .app 的 jeditor_native 資料夾，由 Python 的
    匯入機制載入；它的 rpath（@loader_path/lib）在安裝時已經設好
    On macOS the C++ module bypasses Nuitka (see _macos_options) and goes unchanged into the .app's jeditor_native
    folder, where Python's import system loads it; its rpath (@loader_path/lib) was set by the install.

    :raises FileNotFoundError: 套件裡沒有模組時 / when the package has no module
    """
    modules = sorted(PACKAGE_DIR.glob("_core*.so"))
    if not modules:
        raise FileNotFoundError(f"No _core module in {PACKAGE_DIR}; run the native build first")
    target = DIST_DIR / "jeditor_native"
    target.mkdir(parents=True, exist_ok=True)
    for module in modules:
        shutil.copy2(module, target / module.name)


def _replace_with_link(link: Path, target: Path) -> None:
    """
    把 link 換成指向 target 的相對符號連結 / Replace link with a relative symbolic link to target.

    :param link: 連結的位置 / where the link goes
    :param target: 連結指向的相對路徑 / the relative path it points to
    """
    if link.is_symlink() or link.is_file():
        link.unlink()
    elif link.is_dir():
        shutil.rmtree(link)
    link.symlink_to(target, target_is_directory=True)


def copy_qt_frameworks() -> None:
    """
    macOS 上把套件 lib/ 裡的 Qt framework 放到 .app 標準的 Contents/Frameworks（codesign 只認得那裡的
    framework），jeditor_native/lib 與最上層的 lib 是指向它的相對連結：模組的 @loader_path/lib、外掛的
    @loader_path/../../lib 與輔助程式的 @loader_path/lib 都和開發時的版面一樣解析得到
    On macOS, put the Qt frameworks of the package's lib/ into the .app's standard Contents/Frameworks (the only
    place codesign accepts frameworks); jeditor_native/lib and the top-level lib are relative links to it, so the
    module's @loader_path/lib, the plugins' @loader_path/../../lib and the helpers' @loader_path/lib resolve as in
    the development layout.

    :raises FileNotFoundError: 套件裡沒有 lib/ 時（以 Homebrew 的 Qt 建置）/ when the package has no lib/ (built on
                               Homebrew's Qt)
    """
    source = PACKAGE_DIR / "lib"
    if not source.is_dir():
        raise FileNotFoundError(f"{source} is missing; configure with -DJEDITOR_BUNDLE_QT=ON and install again")
    frameworks = DIST_DIR.parent / "Frameworks"
    frameworks.mkdir(parents=True, exist_ok=True)
    for item in source.iterdir():
        target = frameworks / item.name
        if target.is_symlink() or target.is_file():
            target.unlink()
        elif target.is_dir():
            shutil.rmtree(target)
        if item.is_dir() and not item.is_symlink():
            shutil.copytree(item, target, symlinks=True)
        else:
            shutil.copy2(item, target, follow_symlinks=False)
    (DIST_DIR / "jeditor_native").mkdir(parents=True, exist_ok=True)
    _replace_with_link(DIST_DIR / "jeditor_native" / "lib", Path("..") / ".." / "Frameworks")
    _replace_with_link(DIST_DIR / "lib", Path("jeditor_native") / "lib")


def sign_app_bundle() -> None:
    """
    Nuitka 簽好章之後又放進了模組、Qt 與輔助程式，以 ad-hoc 簽章重新封存整個 .app。失敗只提醒：每個檔案本身都已簽章，
    程式照樣能執行，只是 codesign --verify 會回報有改動
    Nuitka signed the .app before the module, Qt and the helpers went in, so the whole .app is sealed again with an
    ad-hoc signature. A failure is only reported: every file is signed on its own, so the program still runs, but
    codesign --verify reports the changes.
    """
    result = subprocess.run(["/usr/bin/codesign", "--force", "--sign", "-", str(APP_BUNDLE)], capture_output=True,
                            text=True, check=False)
    if result.returncode != 0:
        _logger.warning("Could not seal %s again: %s", APP_BUNDLE, result.stderr.strip())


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
    要和開發時的版面相同；dist 最上層的 lib 與 qt_plugins 是指向它們的相對連結，讓輔助程式的 $ORIGIN/lib、
    webview/ 與 media/ 的 $ORIGIN/../lib 和 qt.conf 的 ../qt_plugins 也找得到
    On Linux, copy the package's lib/ (the bundled Qt) to jeditor_native/lib in dist: the plugins' RUNPATH is
    $ORIGIN/../../lib, so the layout must match development. Relative links named lib and qt_plugins at the top of
    dist point to them, so the helpers' $ORIGIN/lib resolves, as do $ORIGIN/../lib and qt.conf's ../qt_plugins in
    webview/ and media/.

    :raises FileNotFoundError: 套件裡沒有 lib/ 時（以系統的 Qt 建置）/ when the package has no lib/ (built on a system Qt)
    """
    source = PACKAGE_DIR / "lib"
    if not source.is_dir():
        raise FileNotFoundError(f"{source} is missing; configure with -DJEDITOR_BUNDLE_QT=ON and install again")
    target = DIST_DIR / "jeditor_native" / "lib"
    shutil.rmtree(target, ignore_errors=True)
    shutil.copytree(source, target, symlinks=True)
    for name in ("lib", "qt_plugins"):
        link = DIST_DIR / name
        if link.is_symlink() or link.is_file():
            link.unlink()
        elif link.is_dir():
            shutil.rmtree(link)
        link.symlink_to(Path("jeditor_native") / name, target_is_directory=True)


# Linux 套件裡的桌面整合檔：(來源, dist 裡的檔名, 是否可執行) / The Linux package's desktop-integration files:
# (source, name in dist, executable).
LINUX_DESKTOP_FILES = (
    (Path("exe") / "jeditor-native.desktop", "jeditor-native.desktop", False),
    (Path("exe") / "JEditorNative.png", "jeditor-native.png", False),
    (Path("exe") / "linux" / "install.sh", "install.sh", True),
    (Path("exe") / "linux" / "uninstall.sh", "uninstall.sh", True),
)


def copy_linux_desktop_files() -> None:
    """
    Linux 套件放進桌面項目、圖示與 install.sh／uninstall.sh，讓使用者不用 root 就能裝進應用程式選單。
    文字檔一律改成 LF：在 Windows 取出的檔案可能是 CRLF，sh 與桌面項目都不接受
    Put the desktop entry, the icon and install.sh / uninstall.sh into the Linux package, so a user can add it to
    the application menu without root. Text files are written with LF: a Windows checkout may have CRLF, which
    neither sh nor a desktop entry accepts.
    """
    for source, name, executable in LINUX_DESKTOP_FILES:
        data = (REPO_ROOT / source).read_bytes()
        if source.suffix != ".png":
            data = data.replace(b"\r\n", b"\n")
        target = DIST_DIR / name
        target.write_bytes(data)
        target.chmod(0o755 if executable else 0o644)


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


# 編譯器執行階段：乾淨的 Windows 沒有，每個執行檔所在的資料夾都要帶一份（app-local 部署）
# The compiler runtime: a clean Windows lacks it, so every folder holding an executable gets its own copy (app-local
# deployment).
MSVC_RUNTIME = ("vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll")
_MSVC_REDISTRIBUTABLE = re.compile(
    r"^(vcruntime140(_1|_threads)?|msvcp140(_\d|_atomic_wait|_codecvt_ids)?|concrt140|vccorlib140|vcomp140)\.dll$", re.I)
_VSWHERE = (Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
            / "Microsoft Visual Studio" / "Installer" / "vswhere.exe")


def _visual_studio_root() -> Path:
    """
    最新的、含 C++ 工具組的 Visual Studio 安裝資料夾
    The newest Visual Studio installation that has the C++ toolset.

    :return: 安裝資料夾 / the installation folder
    :raises subprocess.CalledProcessError: vswhere 失敗時 / when vswhere fails
    """
    output = subprocess.run([str(_VSWHERE), "-latest", "-products", "*", "-requires",
                             "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
                            capture_output=True, text=True, check=True).stdout
    return Path(output.strip())


def msvc_runtime_dir(vs_root: Path | None = None) -> Path:
    """
    Visual Studio 附的可轉散發執行階段資料夾，版本和建置用的工具組相同
    Visual Studio's redistributable runtime folder, the same version as the toolset that built the code.

    :param vs_root: Visual Studio 的安裝資料夾；None 時用 vswhere 找 / the installation folder; found with vswhere
                    when None
    :return: Microsoft.VC14x.CRT 資料夾 / the Microsoft.VC14x.CRT folder
    :raises FileNotFoundError: 找不到時 / when there is none
    """
    root = vs_root or _visual_studio_root()
    version = (root / "VC" / "Auxiliary" / "Build" / "Microsoft.VCRedistVersion.default.txt").read_text().strip()
    folders = sorted((root / "VC" / "Redist" / "MSVC" / version / "x64").glob("Microsoft.VC*.CRT"))
    if not folders:
        raise FileNotFoundError(f"no Microsoft.VC*.CRT folder for {version} under {root}")
    return folders[-1]


def copy_msvc_runtime(source: Path) -> None:
    """
    把執行階段放進最上層與每個輔助程式資料夾；蓋掉 Nuitka 從 Python 帶來的舊版，讓整組版本一致
    Put the runtime at the top and in each helper folder, replacing the older copies Nuitka took from Python so the
    whole set has one version.

    :param source: Microsoft.VC14x.CRT 資料夾 / the Microsoft.VC14x.CRT folder
    """
    for folder in (DIST_DIR, DIST_DIR / "media", DIST_DIR / "webview"):
        if folder.is_dir():
            for name in MSVC_RUNTIME:
                shutil.copy2(source / name, folder / name)


# PE 格式裡用到的位移 / Offsets used in the PE format.
_PE_HEADER_POINTER = 0x3C
_PE_SIGNATURE_SIZE = 4
_COFF_HEADER_SIZE = 20
_PE32_PLUS_MAGIC = 0x20B
_DATA_DIRECTORIES_PE32 = 96
_DATA_DIRECTORIES_PE32_PLUS = 112
_DATA_DIRECTORY_SIZE = 8
_IMPORT_DIRECTORY = 1
_DELAY_IMPORT_DIRECTORY = 13
_SECTION_HEADER_SIZE = 40
_IMPORT_DESCRIPTOR_SIZE = 20
_IMPORT_NAME_OFFSET = 12
_DELAY_DESCRIPTOR_SIZE = 32
_DELAY_NAME_OFFSET = 4


def _pe_layout(data: bytes) -> tuple[int, list[tuple[int, int, int]]]:
    """
    找出資料目錄的位置與各區段的 (虛擬位址, 大小, 檔案位移)
    Locate the data directories and each section's (virtual address, size, file offset).

    :param data: PE 檔的內容 / the PE file's bytes
    :return: (資料目錄的位移, 區段清單) / (the data directories' offset, the sections)
    """
    pe = struct.unpack_from("<I", data, _PE_HEADER_POINTER)[0]
    section_count, optional_size = struct.unpack_from("<H12xH", data, pe + _PE_SIGNATURE_SIZE + 2)
    optional = pe + _PE_SIGNATURE_SIZE + _COFF_HEADER_SIZE
    magic = struct.unpack_from("<H", data, optional)[0]
    directories = optional + (_DATA_DIRECTORIES_PE32_PLUS if magic == _PE32_PLUS_MAGIC else _DATA_DIRECTORIES_PE32)
    sections = []
    for index in range(section_count):
        virtual_size, address, raw_size, raw_offset = struct.unpack_from(
            "<4I", data, optional + optional_size + index * _SECTION_HEADER_SIZE + 8)
        sections.append((address, max(virtual_size, raw_size), raw_offset))
    return directories, sections


def pe_imports(data: bytes) -> list[str]:
    """
    PE 檔直接匯入與延遲匯入的 DLL 名稱
    The DLLs a PE file imports, directly or delay-loaded.

    :param data: PE 檔的內容 / the PE file's bytes
    :return: DLL 名稱 / the DLL names
    """
    directories, sections = _pe_layout(data)

    def offset(rva: int) -> int:
        return next((rva - address + raw for address, size, raw in sections if address <= rva < address + size), -1)

    def name_at(rva: int) -> str:
        start = offset(rva)
        return data[start:data.index(b"\0", start)].decode("ascii")

    names = []
    for directory, step, name_offset in ((_IMPORT_DIRECTORY, _IMPORT_DESCRIPTOR_SIZE, _IMPORT_NAME_OFFSET),
                                         (_DELAY_IMPORT_DIRECTORY, _DELAY_DESCRIPTOR_SIZE, _DELAY_NAME_OFFSET)):
        table = struct.unpack_from("<I", data, directories + directory * _DATA_DIRECTORY_SIZE)[0]
        position = offset(table) if table else -1
        while position >= 0 and (name_rva := struct.unpack_from("<I", data, position + name_offset)[0]):
            names.append(name_at(name_rva))
            position += step
    return names


def _executable_folder(folder: Path, root: Path) -> Path:
    """
    載入這個資料夾裡的 DLL 的程式所在處：最近一個含有 .exe 的上層資料夾
    Where the program that loads this folder's DLLs lives: the nearest folder upwards that holds an .exe.
    """
    while folder != root and not any(folder.glob("*.exe")):
        folder = folder.parent
    return folder


def missing_dependencies(root: Path, system_dir: Path) -> list[str]:
    """
    乾淨的 Windows 上解析不到的匯入：不在自己或程式的資料夾、不是 API set，也不是系統內建的 DLL
    Imports a clean Windows cannot resolve: not beside the file or its program, not an API set and not a DLL
    Windows itself ships.

    :param root: 套件資料夾 / the package folder
    :param system_dir: System32
    :return: 「檔案: DLL」的清單 / "file: DLL" entries
    """
    files = [path for path in root.rglob("*") if path.suffix.lower() in (".exe", ".dll", ".pyd")]
    present = {}
    for path in files:
        present.setdefault(path.parent, set()).add(path.name.lower())
    missing = []
    for path in files:
        program = _executable_folder(path.parent, root)
        for name in pe_imports(path.read_bytes()):
            lower = name.lower()
            if (lower.startswith(("api-ms-win-", "ext-ms-")) or lower in present.get(path.parent, set())
                    or lower in present.get(program, set())):
                continue
            if _MSVC_REDISTRIBUTABLE.match(lower) or not (system_dir / name).is_file():
                missing.append(f"{path.relative_to(root)}: {name}")
    return sorted(missing)


def check_dependencies() -> None:
    """
    確認套件在沒有 Visual Studio、Python 與 Qt 的 Windows 上找得到每個 DLL；執行檔檢查看不出這點，因為
    Windows 一定會到 System32 找，開發機上那裡有 VC++ 執行階段
    Prove the package finds every DLL on a Windows without Visual Studio, Python or Qt. The executable check cannot
    show this: Windows always searches System32, which holds the VC++ runtime on a development machine.

    :raises RuntimeError: 有解析不到的匯入時 / when an import cannot be resolved
    """
    system_dir = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32"
    missing = missing_dependencies(DIST_DIR, system_dir)
    if missing:
        raise RuntimeError("DLLs missing on a clean Windows:\n  " + "\n  ".join(missing))
    _logger.info("Every DLL resolves inside the package or Windows itself")


# ELF 檔（64 位元小端序）的格式常數，只用來讀動態區段 / ELF format constants (64-bit little-endian), used only to
# read the dynamic section.
_ELF_MAGIC = b"\x7fELF\x02\x01"
_ELF_HEADER_TABLE = 32
_ELF_HEADER_COUNTS = 54
_ELF_PROGRAM_HEADER = "<2I4Q"
_ELF_LOAD = 1
_ELF_DYNAMIC = 2
_ELF_DYNAMIC_ENTRY_SIZE = 16
_ELF_NEEDED = 1
_ELF_STRING_TABLE = 5
_ELF_RPATH = 15
_ELF_RUNPATH = 29
# 系統不會提供、或版本對不上的函式庫：Qt 與它帶的 FFmpeg、ICU / Libraries a system does not provide, or not in this
# version: Qt and the FFmpeg and ICU it ships.
_BUNDLED_LIBRARY = re.compile(r"lib(Qt6|av(codec|format|util)|sw(scale|resample)|icu)")


def elf_dependencies(data: bytes) -> tuple[list[str], list[str]]:
    """
    ELF 檔需要的共享函式庫與它自己的搜尋路徑
    The shared libraries an ELF file needs, and its own run path.

    :param data: ELF 檔的內容 / the ELF file's bytes
    :return: (函式庫名稱, 搜尋路徑)；靜態連結的檔案兩者皆空 / (library names, run path entries), both empty for a
             statically linked file
    """
    table = struct.unpack_from("<Q", data, _ELF_HEADER_TABLE)[0]
    entry_size, count = struct.unpack_from("<2H", data, _ELF_HEADER_COUNTS)
    headers = [struct.unpack_from(_ELF_PROGRAM_HEADER, data, table + index * entry_size) for index in range(count)]
    entries = [struct.unpack_from("<qQ", data, position)
               for kind, _flags, offset, _address, _physical, size in headers if kind == _ELF_DYNAMIC
               for position in range(offset, offset + size, _ELF_DYNAMIC_ENTRY_SIZE)]
    strings = next((value for tag, value in entries if tag == _ELF_STRING_TABLE), None)
    if strings is None:
        return [], []
    start = next(offset + strings - address for kind, _flags, offset, address, _physical, size in headers
                 if kind == _ELF_LOAD and address <= strings < address + size)

    def texts(*tags: int) -> list[str]:
        return [data[start + value:data.index(b"\0", start + value)].decode() for tag, value in entries if tag in tags]

    folders = [folder for path in texts(_ELF_RPATH, _ELF_RUNPATH) for folder in path.split(":") if folder]
    return texts(_ELF_NEEDED), folders


def missing_elf_dependencies(root: Path) -> list[str]:
    """
    套件在別台 Linux 上找不到的 Qt 函式庫，以及指向套件外面的搜尋路徑
    Qt libraries the package cannot find on another Linux machine, and run paths that point outside the package.

    :param root: 套件資料夾 / the package folder
    :return: 「檔案: 函式庫或路徑」的清單 / "file: library or path" entries
    """
    missing = []
    for path in root.rglob("*"):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open("rb") as file:
            if file.read(len(_ELF_MAGIC)) != _ELF_MAGIC:
                continue
            file.seek(0)
            needed, folders = elf_dependencies(file.read())
        name = path.relative_to(root).as_posix()
        missing += [f"{name}: run path {folder}" for folder in folders if not folder.startswith("$ORIGIN")]
        inside = [Path(folder.replace("$ORIGIN", str(path.parent))) for folder in folders if folder.startswith("$ORIGIN")]
        missing += [f"{name}: {library}" for library in needed if _BUNDLED_LIBRARY.match(library)
                    and not any((folder / library).is_file() for folder in inside)]
    return sorted(missing)


def check_elf_dependencies() -> None:
    """
    確認 Linux 套件自給自足；在建置的機器上執行看不出來，因為那裡的 Qt 就在原本的位置
    Prove the Linux package is self-contained. Running it on the build machine cannot show this: Qt is still where it
    was built against there.

    :raises RuntimeError: 有找不到的函式庫，或指向套件外面的路徑時 / when a library is missing or a path leaves the package
    """
    missing = missing_elf_dependencies(DIST_DIR)
    if missing:
        raise RuntimeError("The Linux package is not self-contained:\n  " + "\n  ".join(missing))
    _logger.info("Every Qt library resolves inside the package")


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


def clean_environment() -> dict[str, str]:
    """
    檢查套件用的環境：沒有建置機器上的 Qt、Python 與函式庫路徑
    The environment for checking the package: none of the build machine's Qt, Python or library paths.

    :return: 環境變數 / the environment variables
    """
    environment = dict(os.environ)
    environment["PATH"] = isolated_path()
    for name in ("QT_QPA_PLATFORM", "PYTHONPATH", "LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH", "DYLD_FRAMEWORK_PATH",
                 "QT_PLUGIN_PATH"):
        environment.pop(name, None)
    return environment


def check_helpers(timeout: int = 60) -> None:
    """
    啟動 webview/ 與 media/ 的每個輔助程式並立刻關掉輸入，它們就會自己結束：證明函式庫與平台外掛都載入得了
    Start every helper in webview/ and media/ and close its input at once, which makes it quit: this proves its
    libraries and platform plugin load.

    :param timeout: 每個程式最多等幾秒 / how many seconds to wait for each program
    :raises RuntimeError: 有輔助程式沒有正常結束時 / when a helper does not exit cleanly
    """
    for helper in sorted(DIST_DIR.glob(f"webview/JEditor*{EXE_SUFFIX}")) + sorted(DIST_DIR.glob(f"media/JEditor*{EXE_SUFFIX}")):
        result = subprocess.run([str(helper)], env=clean_environment(), input="", capture_output=True, text=True,
                                timeout=timeout, check=False)
        if result.returncode != 0:
            raise RuntimeError(f"{helper.name} exited with {result.returncode}: {result.stderr.strip()}")
        _logger.info("%s started and exited cleanly", helper.name)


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
    environment = clean_environment()
    environment["JEDITOR_EXIT_AFTER_MS"] = str(seconds * 1000)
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


def native_steps(windows: bool = IS_WINDOWS, macos: bool = IS_MACOS) -> list[list[str]]:
    """
    建置並安裝 C++ 模組的 cmake 步驟（CMakePresets.json 的預設組態）
    The cmake steps that build and install the C++ module (the presets in CMakePresets.json).

    :param windows: 為真時用 Windows 的預設組態 / the Windows presets when true
    :param macos: 為真時用 macOS 的預設組態；兩者皆假時用 Linux 的 / the macOS presets when true; the Linux ones when
                  both are false
    :return: 每一步的 cmake 參數 / the cmake arguments of each step
    """
    if windows:
        return [["--preset", "windows"], ["--build", "--preset", "release"],
                ["--build", "build", "--config", "Release", "--target", "explorer_msix"],
                ["--install", "build", "--config", "Release"]]
    if macos:
        return [["--preset", "macos"], ["--build", "--preset", "macos"], ["--install", "build-macos"]]
    return [["--preset", "linux"], ["--build", "--preset", "linux"], ["--install", "build-linux"]]


def package_files(windows: bool = IS_WINDOWS) -> list[str]:
    """
    要放到執行檔旁邊的輔助程式；Windows 另外帶 Nuitka 看不到的 Qt DLL：輔助程式用的 QtNetwork 與 SVG
    圖片外掛用的 QtSvg。Linux 的在 lib/ 裡
    The helper programs placed beside the executable; Windows also takes the Qt DLLs Nuitka cannot see: QtNetwork
    for the helpers and QtSvg for the SVG image plugin. On Linux they are inside lib/.

    :param windows: 為真時用 Windows 的檔名 / use the Windows file names when true
    :return: 套件資料夾裡的檔名 / the file names in the package folder
    """
    suffix = ".exe" if windows else ""
    return [f"{helper}{suffix}" for helper in HELPERS] + (["Qt6Network.dll", "Qt6Svg.dll"] if windows else [])


def copy_helper_folders() -> None:
    """
    複製輔助程式的資料夾：有 WebEngine 時才有 webview/（網頁瀏覽器、Jupyter 的 JavaScript 元件），有 Multimedia 時才有
    media/（音訊與影片播放器）
    Copy the helpers' folders: webview/ (the web browser and Jupyter's JavaScript widgets) exists only with WebEngine,
    media/ (the audio and video player) only with Qt Multimedia.
    """
    for folder in ("webview", "media"):
        source = PACKAGE_DIR / folder
        if source.is_dir():
            shutil.rmtree(DIST_DIR / folder, ignore_errors=True)
            shutil.copytree(source, DIST_DIR / folder, symlinks=True)


def explorer_msix() -> Path:
    """驗證 Windows 11 右鍵選單套件 / Check the Windows 11 context menu package."""
    msix = EXPLORER_MSIX
    if not msix.is_file():
        raise FileNotFoundError(f"Missing {msix}. Run build_nuitka.py without --skip-native to build it.")
    required = {"AppxManifest.xml", "AppxBlockMap.xml", "[Content_Types].xml",
                "Logo.png", "JEditorExplorer.dll", "JEditorExplorerCheck.exe"}
    try:
        with ZipFile(msix) as package:
            missing = required.difference(package.namelist())
            if missing:
                raise ValueError(f"{msix} is missing {', '.join(sorted(missing))}")
            damaged = package.testzip()
            if damaged:
                raise ValueError(f"{msix} contains a damaged file: {damaged}")
    except BadZipFile as error:
        raise ValueError(f"Invalid Explorer package: {msix}") from error
    return msix


def copy_explorer_files(msix: Path) -> None:
    """隨附右鍵選單套件與安裝工具 / Bundle the Explorer package and its setup tools."""
    target = DIST_DIR / "Explorer"
    target.mkdir(exist_ok=True)
    shutil.copy2(msix, target)
    for name in ("Install.cmd", "Uninstall.cmd"):
        shutil.copy2(REPO_ROOT / "exe" / "explorer" / name, target)


def build(cmake: str | None, skip_native: bool) -> None:
    """
    依序建置 C++ 模組與執行檔
    Build the C++ module, then the executable.

    :param cmake: cmake 的路徑 / the path of cmake
    :param skip_native: 為真時沿用已安裝的 C++ 模組 / reuse the installed C++ module when true
    :raises subprocess.CalledProcessError: 任何一步失敗時 / when a step fails
    """
    if not skip_native:
        cmake = find_cmake(cmake)
        for step in native_steps():
            subprocess.run([cmake, *step], cwd=REPO_ROOT, check=True)
    explorer = explorer_msix() if IS_WINDOWS else None
    environment = dict(os.environ)
    environment["PYTHONPATH"] = os.pathsep.join(filter(None, [str(REPO_ROOT / "src"), environment.get("PYTHONPATH")]))
    if IS_MACOS:
        make_macos_icon()
    subprocess.run(nuitka_command(sys.executable), cwd=REPO_ROOT, env=environment, check=True)
    if IS_MACOS:
        collect_app_bundle()
        copy_core_module()
    copy_qt_plugins()
    if IS_WINDOWS:
        copy_stable_abi_dll()
    elif IS_MACOS:
        copy_qt_frameworks()
    else:
        copy_qt_libraries()
        copy_linux_desktop_files()
    copy_python_server()
    for name in package_files():
        shutil.copy2(PACKAGE_DIR / name, DIST_DIR)
    copy_helper_folders()
    if explorer is not None:
        copy_explorer_files(explorer)
    if IS_WINDOWS:
        copy_msvc_runtime(msvc_runtime_dir())
        check_dependencies()
    elif IS_MACOS:
        sign_app_bundle()
    else:
        check_elf_dependencies()
    _logger.info("Built %s", APP_BUNDLE if IS_MACOS else DIST_DIR / f"{EXECUTABLE_NAME}{EXE_SUFFIX}")
    check_executable()
    check_helpers()


def main() -> int:
    """
    命令列進入點 / The command-line entry point.

    :return: 結束代碼 / the exit code
    """
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    parser.add_argument("--cmake", help="path of cmake")
    parser.add_argument("--skip-native", action="store_true",
                        help="reuse the C++ module installed in src/ and, on Windows, the Explorer MSIX in build/")
    arguments = parser.parse_args()
    build(arguments.cmake, arguments.skip_native)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
