"""本機建置新版的腳本測試 / Tests of the script that builds a new version locally."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import subprocess
import sys
from pathlib import Path
from unittest.mock import Mock
from zipfile import ZipFile

import pytest

_EXE = Path(__file__).resolve().parents[2] / "exe"
# 腳本從同一個資料夾匯入別的腳本 / The script imports its neighbours from its own folder.
sys.path.insert(0, str(_EXE))
_SPEC = importlib.util.spec_from_file_location("build_release", _EXE / "build_release.py")
release = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(release)
sys.path.remove(str(_EXE))


def make_qt(folder: Path) -> Path:
    config = folder / release.QT_CONFIG
    config.parent.mkdir(parents=True)
    config.touch()
    return folder.resolve()


def test_qt_comes_from_the_option_then_the_environment_then_the_last_build(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    option, variable, last = (make_qt(tmp_path / name) for name in ("option", "variable", "last build"))
    cache = tmp_path / "CMakeCache.txt"
    cache.write_text(f"CMAKE_PREFIX_PATH:UNINITIALIZED=\nQt6_DIR:PATH={last.as_posix()}/lib/cmake/Qt6\n", encoding="utf-8")
    monkeypatch.setenv("JEDITOR_QT_DIR", str(variable))
    assert release.find_qt(str(option), cache) == option
    assert release.find_qt(None, cache) == variable
    monkeypatch.delenv("JEDITOR_QT_DIR")
    assert release.find_qt(None, cache) == last


def test_missing_or_wrong_qt_is_reported(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.delenv("JEDITOR_QT_DIR", raising=False)
    with pytest.raises(FileNotFoundError, match="pass --qt"):
        release.find_qt(None, tmp_path / "CMakeCache.txt")
    with pytest.raises(FileNotFoundError, match="is not a Qt folder"):
        release.find_qt(str(tmp_path), tmp_path / "CMakeCache.txt")


def test_steps_run_in_the_order_of_the_release_workflow() -> None:
    steps = release.release_steps(str(Path("tools") / "cmake.exe"), processors=12)
    assert [name for name, _ in steps] == [
        "Lint", "Translations", "Configure", "Compile", "Build Explorer extension",
        "C++ tests", "Install the module", "Python tests",
        "Package with Nuitka", "Memory budget", "Review start-up time"]
    commands = dict(steps)
    assert commands["C++ tests"][:5] == [str(Path("tools") / "ctest.exe"), "--preset", "release", "--parallel", "4"]
    # 模組已經編譯並安裝，打包時不再建一次 / The module is already built and installed; packaging must not build it again.
    assert commands["Build Explorer extension"] == [
        str(Path("tools") / "cmake.exe"), "--build", "build", "--config", "Release", "--target", "explorer_msix"]
    assert commands["Package with Nuitka"][-1] == "--skip-native"


def test_skipping_tests_keeps_every_other_step() -> None:
    everything = [name for name, _ in release.release_steps("cmake.exe")]
    without = [name for name, _ in release.release_steps("cmake.exe", run_tests=False)]
    assert without == [name for name in everything if name not in ("C++ tests", "Python tests")]


def test_the_first_failure_stops_the_run(monkeypatch: pytest.MonkeyPatch) -> None:
    run = Mock(side_effect=[None, subprocess.CalledProcessError(2, ["second"])])
    monkeypatch.setattr(release.subprocess, "run", run)
    with pytest.raises(subprocess.CalledProcessError):
        release.run_steps([("one", ["first"]), ("two", ["second"]), ("three", ["third"])])
    assert [call.args[0] for call in run.call_args_list] == [["first"], ["second"]]


def test_archive_has_the_release_name_and_the_executable_at_its_top(tmp_path: Path) -> None:
    package = tmp_path / "launcher.dist"
    (package / "servers").mkdir(parents=True)
    (package / "JEditorNative.exe").write_bytes(b"editor")
    (package / "servers" / "ty.exe").write_bytes(b"server")
    (package / "Explorer").mkdir()
    for name in ("JEditorExplorer.msix", "Install.cmd", "Uninstall.cmd"):
        (package / "Explorer" / name).write_bytes(b"extension")
    archive, digest = release.make_archive("0.1.0.92", package, tmp_path)
    assert archive == tmp_path / "JEditorNative-v0.1.0.92-windows-x64.zip"
    assert digest == hashlib.sha256(archive.read_bytes()).hexdigest().upper()
    with ZipFile(archive) as content:
        assert {"JEditorNative.exe", "servers/ty.exe", "Explorer/JEditorExplorer.msix",
                "Explorer/Install.cmd", "Explorer/Uninstall.cmd"} <= set(content.namelist())


def test_archive_without_the_executable_is_refused(tmp_path: Path) -> None:
    package = tmp_path / "launcher.dist"
    package.mkdir()
    with pytest.raises(ValueError, match=r"no JEditorNative\.exe"):
        release.make_archive("0.1.0", package, tmp_path)


def test_build_number_must_be_a_number() -> None:
    assert release.build_number("92") == "92"
    for wrong in ("", "v92", "0.1.0.92", "-1"):
        with pytest.raises(argparse.ArgumentTypeError):
            release.build_number(wrong)


def test_build_number_reaches_the_steps_and_the_archive(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    # 先設定，結束時才會還原 main() 寫入的值 / Set first, so that what main() writes is undone afterwards.
    monkeypatch.setenv("JEDITOR_BUILD_NUMBER", "7")
    monkeypatch.setenv("JEDITOR_QT_DIR", str(make_qt(tmp_path / "qt")))
    monkeypatch.setattr(release, "IS_WINDOWS", True)
    monkeypatch.setattr(release, "find_cmake", Mock(return_value="cmake.exe"))
    seen = []
    monkeypatch.setattr(release, "run_steps", lambda steps: seen.append(release.os.environ["JEDITOR_BUILD_NUMBER"]))
    archive = Mock(return_value=(tmp_path / "package.zip", "0" * 64))
    monkeypatch.setattr(release, "make_archive", archive)

    monkeypatch.setattr(sys, "argv", ["build_release.py", "--build-number", "92"])
    assert release.main() == 0
    assert seen == ["92"]
    assert archive.call_args.args[0].endswith(".92")
    # 沒指定編號時不沿用環境裡留下的 / Without the option, a number left in the environment is not used.
    monkeypatch.setattr(sys, "argv", ["build_release.py"])
    assert release.main() == 0
    assert seen == ["92", ""]
    assert not archive.call_args.args[0].endswith(".92")
