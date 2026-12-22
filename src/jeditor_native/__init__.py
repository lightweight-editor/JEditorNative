"""
JEditor Native 的 Python 啟動層
The Python launch layer of JEditor Native.

編輯器本身是 C++（``_core`` 擴充模組）；這一層只準備好環境再把控制權交出去，
所以啟動後幾乎不佔 Python 的記憶體與 CPU。Nuitka 從這一層建出執行檔。
The editor itself is C++ (the ``_core`` extension module); this layer only prepares the
environment and hands over control, so Python costs next to no memory or CPU once the
editor runs. Nuitka builds the executable from this layer.
"""
from __future__ import annotations

import os
import sys
from collections.abc import MutableMapping, Sequence
from pathlib import Path

__all__ = ["main", "prepare_environment", "qt_library_dirs", "qt_plugin_dir", "tool_dirs"]

_PACKAGE_DIR = Path(__file__).resolve().parent

# os.add_dll_directory 回傳的物件要留著，關掉就失效
# The handles os.add_dll_directory returns must be kept; closing one undoes it.
_dll_directories: list[object] = []

# 和 native/core/EnvironmentOverrides.h 的約定：改過的變數名稱與原值放在這兩種變數裡
# The contract with native/core/EnvironmentOverrides.h: the names of changed variables and their originals.
_LAUNCHER_OVERRIDES = "JEDITOR_LAUNCHER_OVERRIDES"
_ORIGINAL_PREFIX = "JEDITOR_ORIGINAL_"


def qt_plugin_dir(package_dir: Path = _PACKAGE_DIR) -> Path:
    """
    Qt 外掛（平台外掛等）所在的資料夾
    The folder holding Qt's plugins (the platform plugin and friends).

    :param package_dir: 套件資料夾 / the package folder
    :return: 外掛資料夾 / the plugin folder
    """
    return package_dir / "qt_plugins"


def qt_library_dirs(package_dir: Path = _PACKAGE_DIR, system: str = os.name) -> list[Path]:
    """
    載入 C++ 模組前要讓系統找得到 Qt 共享函式庫的資料夾
    The folders where the system must find Qt's shared libraries before the C++ module loads.

    Windows 的 DLL 放在模組旁邊，要用 os.add_dll_directory 告訴系統；Linux 上模組的 RPATH 已指向
    套件裡的 lib/（或建置時的 Qt），不必、也不該改 LD_LIBRARY_PATH，所以回傳空清單。
    On Windows the DLLs sit next to the module and the system has to be told with
    os.add_dll_directory; on Linux the module's RPATH already points at the package's lib/ (or the
    Qt it was built against), so LD_LIBRARY_PATH need not and should not change: the list is empty.

    :param package_dir: 套件資料夾 / the package folder
    :param system: ``os.name`` 的值 / the value of ``os.name``
    :return: 要加入的資料夾 / the folders to add
    """
    if system == "nt" and package_dir.is_dir():
        return [package_dir]
    return []


def tool_dirs(prefix: str = sys.prefix) -> list[str]:
    """
    目前 Python 環境放執行檔的資料夾，用 pip 裝在同一環境的語言伺服器才找得到
    The executable folder of the running Python environment, so language servers
    installed into the same environment with pip are found.

    :param prefix: Python 環境的根目錄 / the root of the Python environment
    :return: 存在的資料夾，可能是空清單 / the folders that exist, possibly none
    """
    scripts = Path(prefix) / ("Scripts" if os.name == "nt" else "bin")
    return [str(scripts)] if scripts.is_dir() else []


def prepare_environment(environ: MutableMapping[str, str], package_dir: Path = _PACKAGE_DIR,
                        prefix: str = sys.prefix) -> None:
    """
    設定 Qt 外掛路徑並把工具資料夾加到 PATH 前面
    Point Qt at its plugins and put the tool folders at the front of PATH.

    QT_PLUGIN_PATH 一律覆寫：別的 Qt（例如 PySide6）的外掛版本不合會讓程式當掉。原值記在
    JEDITOR_ORIGINAL_QT_PLUGIN_PATH，C++ 端在 Qt 讀過之後還原，執行的程式與終端機才拿到使用者自己的值。
    QT_PLUGIN_PATH is always overwritten: plugins of another Qt (PySide6, say) with a
    different version would crash the editor. The original goes to JEDITOR_ORIGINAL_QT_PLUGIN_PATH and the C++ side
    puts it back once Qt has read it, so programs run from the editor and its terminals get the user's own value.

    :param environ: 要修改的環境變數 / the environment to change
    :param package_dir: 套件資料夾 / the package folder
    :param prefix: Python 環境的根目錄 / the root of the Python environment
    """
    # 已經記過時不再記：第二次呼叫看到的是編輯器自己的路徑 / Recorded once only: a second call would see the
    # editor's own path.
    if _LAUNCHER_OVERRIDES not in environ:
        if "QT_PLUGIN_PATH" in environ:
            environ[f"{_ORIGINAL_PREFIX}QT_PLUGIN_PATH"] = environ["QT_PLUGIN_PATH"]
        environ[_LAUNCHER_OVERRIDES] = "QT_PLUGIN_PATH"
    plugins = qt_plugin_dir(package_dir)
    if plugins.is_dir():
        environ["QT_PLUGIN_PATH"] = str(plugins)
    else:
        environ.pop("QT_PLUGIN_PATH", None)
    tools = tool_dirs(prefix)
    rest = [entry for entry in environ.get("PATH", "").split(os.pathsep) if entry and entry not in tools]
    environ["PATH"] = os.pathsep.join([*tools, *rest])


def main(argv: Sequence[str] | None = None) -> int:
    """
    啟動編輯器並回傳結束代碼
    Start the editor and return its exit code.

    :param argv: 命令列參數，第二個（若有）是要開的資料夾或檔案；``None`` 用 ``sys.argv``
                 the command line; its second item, if any, is the folder or file to open.
                 ``None`` means ``sys.argv``
    :return: 結束代碼 / the exit code
    :raises ImportError: C++ 模組沒有建置時 / when the C++ module has not been built
    """
    # 開發時 Qt 的 DLL 放在模組旁邊；Nuitka 建出的版本則放在執行檔旁邊
    # In development Qt's DLLs sit next to the module; in a Nuitka build, next to the executable.
    for folder in qt_library_dirs():
        _dll_directories.append(os.add_dll_directory(str(folder)))
    prepare_environment(os.environ)
    return load_core().run(list(sys.argv if argv is None else argv))


def core_candidates(folder: Path) -> list[Path]:
    """
    套件資料夾裡的 C++ 模組檔，依這個 Python 接受的副檔名順序
    The C++ module files in the package folder, in the order this Python accepts extension suffixes.

    :param folder: 套件資料夾 / the package folder
    :return: 存在的模組檔 / the module files that exist
    """
    import importlib.machinery  # noqa: PLC0415 - 只有後備路徑用得到 / only the fallback needs it

    return [folder / f"_core{suffix}" for suffix in importlib.machinery.EXTENSION_SUFFIXES
            if (folder / f"_core{suffix}").is_file()]


def load_core():
    """
    載入 C++ 模組。macOS 的 .app 裡 Nuitka 不處理這個模組（以免 Qt 載入兩份），編譯過的套件也不會自己去找它，
    所以一般匯入失敗時直接從套件資料夾載入
    Load the C++ module. In the macOS .app Nuitka leaves it alone (so Qt is not loaded twice) and the compiled package
    does not look for it, so when the normal import fails it is loaded straight from the package folder.

    :return: ``jeditor_native._core``
    :raises ImportError: 找不到模組時 / when the module cannot be found
    """
    try:
        from jeditor_native import _core  # noqa: PLC0415 - 環境備妥後才能載入 / loadable only once the environment is ready
    except ImportError:
        import importlib.util  # noqa: PLC0415 - 只有後備路徑用得到 / only the fallback needs it

        for candidate in core_candidates(Path(__file__).resolve().parent):
            spec = importlib.util.spec_from_file_location("jeditor_native._core", candidate)
            if spec is None or spec.loader is None:
                continue
            module = importlib.util.module_from_spec(spec)
            sys.modules[spec.name] = module
            spec.loader.exec_module(module)
            return module
        raise
    return _core
