"""打包腳本的測試：語言伺服器與各平台的差異 / Tests of the packaging script: the language server and platforms."""

import hashlib
import importlib.util
import io
import os
from pathlib import Path
from unittest.mock import Mock
from zipfile import ZipFile

import pytest

spec = importlib.util.spec_from_file_location("build_nuitka", Path(__file__).resolve().parents[2] / "exe/build_nuitka.py")
assert spec and spec.loader
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)


@pytest.fixture
def cache(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    monkeypatch.setattr(build, "REPO_ROOT", tmp_path)
    monkeypatch.setattr(build, "DIST_DIR", tmp_path / "dist")
    if not build.TY_WHEEL:
        pytest.skip("no ty wheel for this platform")
    return tmp_path / "build" / "servers" / build.TY_WHEEL


def test_bundle_only_verified_server_and_license_then_rebuild_offline(cache: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    data = io.BytesIO()
    with ZipFile(data, "w") as wheel:
        wheel.writestr(f"ty-{build.TY_VERSION}.data/scripts/{build.TY_SCRIPT}", b"server")
        wheel.writestr(f"ty-{build.TY_VERSION}.dist-info/licenses/LICENSE", b"license")
        wheel.writestr("ty/__main__.py", b"wrapper")
    expected = data.getvalue()
    monkeypatch.setattr(build, "TY_SHA256", hashlib.sha256(expected).hexdigest())
    download = Mock(return_value=io.BytesIO(expected))
    monkeypatch.setattr(build, "urlopen", download)

    build.copy_python_server()
    assert cache.read_bytes() == expected
    target = build.DIST_DIR / "servers"
    (target / build.TY_SCRIPT).unlink()
    build.copy_python_server()
    download.assert_called_once()
    assert {p.name: p.read_bytes() for p in target.iterdir()} == {build.TY_SCRIPT: b"server", "ty-LICENSE.txt": b"license"}
    assert os.access(target / build.TY_SCRIPT, os.X_OK)


def test_reject_corrupt_cache_and_unverified_download(cache: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    cache.parent.mkdir(parents=True)
    cache.write_bytes(b"broken")
    download = Mock(return_value=io.BytesIO(b"invalid"))
    monkeypatch.setattr(build, "urlopen", download)
    with pytest.raises(RuntimeError, match="SHA-256 mismatch"):
        build.copy_python_server()
    download.assert_called_once()
    assert cache.read_bytes() == b"broken"
    assert not build.DIST_DIR.exists()


def test_each_supported_platform_has_its_own_pinned_wheel() -> None:
    windows = build.ty_wheel("win32", "AMD64")
    x64 = build.ty_wheel("linux", "x86_64")
    arm64 = build.ty_wheel("linux", "aarch64")
    assert windows and windows[0].endswith("win_amd64.whl")
    assert x64 and x64[0].endswith("x86_64.whl")
    # Raspberry Pi OS 64 位元回報 aarch64，macOS 式的 arm64 也接受 / 64-bit Raspberry Pi OS reports aarch64.
    assert arm64 and arm64 == build.ty_wheel("linux", "arm64") and "aarch64" in arm64[0]
    assert len({windows[2], x64[2], arm64[2]}) == 3
    assert all(wheel[1].endswith("/" + wheel[0]) for wheel in (windows, x64, arm64))
    assert build.ty_wheel("linux", "armv7l") is None


def test_windows_only_options_stay_off_linux() -> None:
    windows = build.nuitka_command("python", windows=True)
    linux = build.nuitka_command("python", windows=False)
    assert any(option.startswith("--windows-") for option in windows)
    assert not any(option.startswith(("--windows-", "--product-", "--file-", "--company-")) for option in linux)
    assert [option for option in windows if option not in linux] == build._windows_options()
    assert linux[-1].endswith("launcher.py")


def test_native_steps_and_helpers_follow_the_platform() -> None:
    assert build.native_steps(windows=True)[0] == ["--preset", "windows"]
    assert build.native_steps(windows=False) == [["--preset", "linux"], ["--build", "--preset", "linux"],
                                                 ["--install", "build-linux"]]
    assert build.package_files(windows=True) == ["JEditorDocs.exe", "JEditorMcp.exe", "JEditorShare.exe",
                                                 "Qt6Network.dll"]
    assert build.package_files(windows=False) == ["JEditorDocs", "JEditorMcp", "JEditorShare"]
    assert build.isolated_path(windows=False).split(os.pathsep) == ["/usr/bin", "/bin"]


@pytest.mark.skipif(os.name == "nt", reason="the Linux layout uses symbolic links")
def test_linux_libraries_keep_their_links_and_the_plugin_layout(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    package = tmp_path / "package"
    (package / "lib").mkdir(parents=True)
    (package / "lib" / "libQt6Core.so.6.10.3").write_bytes(b"elf")
    (package / "lib" / "libQt6Core.so.6").symlink_to("libQt6Core.so.6.10.3")
    monkeypatch.setattr(build, "PACKAGE_DIR", package)
    monkeypatch.setattr(build, "DIST_DIR", tmp_path / "dist")
    (tmp_path / "dist").mkdir()
    build.copy_qt_libraries()
    build.copy_qt_libraries()
    copied = tmp_path / "dist" / "jeditor_native" / "lib"
    assert (copied / "libQt6Core.so.6").is_symlink()
    assert (tmp_path / "dist" / "lib").resolve() == copied.resolve()
    assert (tmp_path / "dist" / "lib" / "libQt6Core.so.6").read_bytes() == b"elf"


def test_a_package_without_bundled_qt_is_refused(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(build, "PACKAGE_DIR", tmp_path)
    with pytest.raises(FileNotFoundError, match="JEDITOR_BUNDLE_QT"):
        build.copy_qt_libraries()
