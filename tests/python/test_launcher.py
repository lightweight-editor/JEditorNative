"""
Python 啟動層的測試 / Tests of the Python launch layer.
"""
from __future__ import annotations

import importlib.util
import os
import re
import subprocess
import sys
import time
from pathlib import Path

import pytest

import jeditor_native

_CORE_BUILT = importlib.util.find_spec("jeditor_native._core") is not None


def test_the_plugin_folder_is_used_when_it_exists(tmp_path: Path) -> None:
    (tmp_path / "qt_plugins").mkdir()
    environ = {"PATH": "", "QT_PLUGIN_PATH": "C:/other/qt/plugins"}
    jeditor_native.prepare_environment(environ, package_dir=tmp_path, prefix=str(tmp_path / "no-env"))
    assert environ["QT_PLUGIN_PATH"] == str(tmp_path / "qt_plugins")


def test_a_foreign_plugin_path_is_dropped_when_the_package_has_none(tmp_path: Path) -> None:
    environ = {"PATH": "", "QT_PLUGIN_PATH": "C:/PySide6/plugins"}
    jeditor_native.prepare_environment(environ, package_dir=tmp_path, prefix=str(tmp_path))
    assert "QT_PLUGIN_PATH" not in environ


def test_the_users_plugin_path_is_recorded_for_child_processes(tmp_path: Path) -> None:
    (tmp_path / "qt_plugins").mkdir()
    environ = {"PATH": "", "QT_PLUGIN_PATH": "C:/PySide6/plugins"}
    jeditor_native.prepare_environment(environ, package_dir=tmp_path, prefix=str(tmp_path / "no-env"))
    jeditor_native.prepare_environment(environ, package_dir=tmp_path, prefix=str(tmp_path / "no-env"))
    assert environ["JEDITOR_LAUNCHER_OVERRIDES"] == "QT_PLUGIN_PATH"
    assert environ["JEDITOR_ORIGINAL_QT_PLUGIN_PATH"] == "C:/PySide6/plugins"


def test_an_unset_plugin_path_is_recorded_as_unset(tmp_path: Path) -> None:
    (tmp_path / "qt_plugins").mkdir()
    environ = {"PATH": ""}
    jeditor_native.prepare_environment(environ, package_dir=tmp_path, prefix=str(tmp_path / "no-env"))
    assert environ["JEDITOR_LAUNCHER_OVERRIDES"] == "QT_PLUGIN_PATH"
    assert "JEDITOR_ORIGINAL_QT_PLUGIN_PATH" not in environ


def test_the_environment_tool_folder_goes_first_on_path_once(tmp_path: Path) -> None:
    scripts = tmp_path / ("Scripts" if os.name == "nt" else "bin")
    scripts.mkdir()
    # 用這個平台的絕對路徑：Linux 的 PATH 分隔符號是冒號，"C:/" 會被拆開
    # Use this platform's absolute paths: on Linux the PATH separator is a colon, which splits "C:/".
    first, last = ("C:/first", "C:/last") if os.name == "nt" else ("/opt/first", "/opt/last")
    environ = {"PATH": os.pathsep.join([first, str(scripts), last])}
    jeditor_native.prepare_environment(environ, package_dir=tmp_path, prefix=str(tmp_path))
    jeditor_native.prepare_environment(environ, package_dir=tmp_path, prefix=str(tmp_path))
    entries = environ["PATH"].split(os.pathsep)
    assert entries == [str(scripts), first, last]
    assert jeditor_native.tool_dirs(str(tmp_path / "missing")) == []


def test_only_windows_needs_a_dll_folder_for_qt(tmp_path: Path) -> None:
    # Linux 靠模組的 RPATH 找 Qt / Linux finds Qt through the module's RPATH.
    assert jeditor_native.qt_library_dirs(tmp_path, system="nt") == [tmp_path]
    assert jeditor_native.qt_library_dirs(tmp_path, system="posix") == []
    assert jeditor_native.qt_library_dirs(tmp_path / "missing", system="nt") == []


@pytest.mark.skipif(not _CORE_BUILT, reason="the C++ module has not been built and installed")
def test_the_native_module_loads_on_the_stable_abi() -> None:
    # 在子行程載入，避免 Qt 的 DLL 留在測試行程裡 / Loaded in a child process so Qt's DLLs stay out of this one.
    code = (
        "import os, sys\n"
        "sys.path.insert(0, sys.argv[1])\n"
        "import jeditor_native\n"
        "for folder in jeditor_native.qt_library_dirs():\n"
        "    os.add_dll_directory(str(folder))\n"
        "from jeditor_native import _core\n"
        "print(_core.version())\n"
    )
    source_root = str(Path(jeditor_native.__file__).parent.parent)
    result = subprocess.run([sys.executable, "-I", "-c", code, source_root], capture_output=True, text=True,
                            timeout=60, check=False)
    assert result.returncode == 0, result.stderr
    # 正式版的版本多一段建置編號 / A release's version has the build number as a fourth part.
    assert re.fullmatch(r"\d+\.\d+\.\d+(\.\d+)?", result.stdout.strip())


@pytest.mark.skipif(os.name != "nt" or not _CORE_BUILT, reason="requires the installed Windows editor")
def test_window_registers_the_unicode_project_passed_to_the_python_launcher(tmp_path: Path) -> None:
    project = tmp_path / "退款 🐳 demo"
    project.mkdir()
    config = tmp_path / "settings"
    env = {k: v for k, v in os.environ.items() if not k.startswith(("JEDITOR_", "QT_"))}
    env.update(JEDITOR_CONFIG_DIR=str(config), JEDITOR_EXIT_AFTER_MS="1500", JEDITOR_AGENT_HOME=str(tmp_path / "agents"),
               CODEX_HOME=str(tmp_path / "codex"), CLAUDE_CONFIG_DIR=str(tmp_path / "claude"))
    # 參數由 Python 提供，Qt 也會取走自己的選項。程序正常結束不代表開對了專案。
    # Python supplies argv and Qt consumes its own options. A clean exit alone cannot prove the right project opened.
    code = (
        "import sys\n"
        "sys.path.insert(0, sys.argv[1])\n"
        "import jeditor_native\n"
        "raise SystemExit(jeditor_native.main(['test', '-style', 'Fusion', sys.argv[2]]))\n"
    )
    source = Path(jeditor_native.__file__).parent.parent
    with subprocess.Popen([sys.executable, "-I", "-c", code, source, project], cwd=tmp_path, env=env,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE) as app:
        registered = set()
        deadline = time.monotonic() + 45
        try:
            while app.poll() is None and time.monotonic() < deadline:
                for marker in (config / "instances").glob("*/project"):
                    try:
                        registered.add(Path(marker.read_text(encoding="utf-8")))
                    except FileNotFoundError:
                        pass
                if project in registered:
                    break
                time.sleep(0.05)
            _, stderr = app.communicate(timeout=15)
        finally:
            if app.poll() is None:
                app.kill()
                app.communicate()
    assert app.returncode == 0, stderr
    assert project in registered


def test_core_candidates_follow_the_extension_suffixes(tmp_path: Path) -> None:
    import importlib.machinery  # noqa: PLC0415

    suffix = importlib.machinery.EXTENSION_SUFFIXES[0]
    (tmp_path / f"_core{suffix}").write_bytes(b"")
    (tmp_path / "_core.txt").write_bytes(b"")
    assert jeditor_native.core_candidates(tmp_path) == [tmp_path / f"_core{suffix}"]
    assert jeditor_native.core_candidates(tmp_path / "missing") == []
