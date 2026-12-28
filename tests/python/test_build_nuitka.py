"""打包腳本的測試：語言伺服器與各平台的差異 / Tests of the packaging script: the language server and platforms."""

import configparser
import hashlib
import importlib.util
import io
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from unittest.mock import Mock
from zipfile import ZipFile

import pytest

spec = importlib.util.spec_from_file_location("build_nuitka", Path(__file__).resolve().parents[2] / "exe/build_nuitka.py")
assert spec and spec.loader
build = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build)


@pytest.fixture
def explorer_package(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    msix = tmp_path / "JEditorExplorer.msix"
    with ZipFile(msix, "w") as package:
        for name in ("AppxManifest.xml", "AppxBlockMap.xml", "[Content_Types].xml",
                     "Logo.png", "JEditorExplorer.dll", "JEditorExplorerCheck.exe"):
            package.writestr(name, b"content")
    monkeypatch.setattr(build, "EXPLORER_MSIX", msix)
    return msix


def test_windows_bundles_explorer(
        tmp_path: Path, monkeypatch: pytest.MonkeyPatch, explorer_package: Path) -> None:
    dist = tmp_path / "launcher.dist"
    dist.mkdir()
    monkeypatch.setattr(build, "DIST_DIR", dist)
    helpers = build.REPO_ROOT / "exe/explorer"
    build.copy_explorer_files(build.explorer_msix())
    for source in (explorer_package, helpers / "Install.cmd", helpers / "Uninstall.cmd"):
        assert (dist / "Explorer" / source.name).read_bytes() == source.read_bytes()


def test_missing_or_broken_explorer_package_stops_packaging(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    msix = tmp_path / "JEditorExplorer.msix"
    monkeypatch.setattr(build, "EXPLORER_MSIX", msix)
    with pytest.raises(FileNotFoundError, match="JEditorExplorer.msix"):
        build.explorer_msix()
    msix.write_bytes(b"broken")
    with pytest.raises(ValueError, match="Invalid Explorer package"):
        build.explorer_msix()
    with ZipFile(msix, "w") as package:
        package.writestr("AppxManifest.xml", b"manifest")
    with pytest.raises(ValueError, match="JEditorExplorer.dll"):
        build.explorer_msix()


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
    windows = build.nuitka_command("python", windows=True, macos=False)
    linux = build.nuitka_command("python", windows=False, macos=False)
    assert any(option.startswith("--windows-") for option in windows)
    assert not any(option.startswith(("--windows-", "--product-", "--file-", "--company-")) for option in linux)
    assert [option for option in windows if option not in linux] == build._windows_options()
    assert linux[-1].endswith("launcher.py")


@pytest.mark.usefixtures("explorer_package")
def test_skip_native_starts_nuitka_without_cmake(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(sys, "argv", ["build_nuitka.py", "--skip-native"])
    monkeypatch.delenv("CMAKE", raising=False)
    monkeypatch.setenv("PATH", str(tmp_path))
    monkeypatch.setattr(build, "_VS_CMAKE", tmp_path / "cmake.exe")
    monkeypatch.setattr(build, "make_macos_icon", Mock())
    run = Mock(side_effect=subprocess.CalledProcessError(1, "nuitka"))
    monkeypatch.setattr(subprocess, "run", run)
    with pytest.raises(subprocess.CalledProcessError):
        build.main()
    assert run.call_args.args[0] == build.nuitka_command(sys.executable)


def test_native_steps_and_helpers_follow_the_platform() -> None:
    assert build.native_steps(windows=True)[0] == ["--preset", "windows"]
    assert build.native_steps(windows=True).count(
        ["--build", "build", "--config", "Release", "--target", "explorer_msix"]) == 1
    assert build.native_steps(windows=False, macos=False) == [["--preset", "linux"], ["--build", "--preset", "linux"],
                                                              ["--install", "build-linux"]]
    assert build.package_files(windows=True) == ["JEditorDocs.exe", "JEditorMcp.exe", "JEditorShare.exe",
                                                 "Qt6Network.dll", "Qt6Svg.dll"]
    assert build.package_files(windows=False) == ["JEditorDocs", "JEditorMcp", "JEditorShare"]
    assert build.isolated_path(windows=False).split(os.pathsep) == ["/usr/bin", "/bin"]


def test_macos_builds_an_app_bundle_without_handing_the_module_to_nuitka() -> None:
    macos = build.nuitka_command("python", windows=False, macos=True)
    assert "--macos-create-app-bundle" in macos
    assert f"--macos-signed-app-name={build.BUNDLE_ID}" in macos
    assert f"--output-folder-name={build.APP_NAME}" in macos
    assert "--nofollow-import-to=jeditor_native._core" in macos
    assert not any(option.startswith("--windows-") for option in macos)
    assert macos[-1].endswith("launcher.py")
    assert build.native_steps(windows=False, macos=True) == [["--preset", "macos"], ["--build", "--preset", "macos"],
                                                             ["--install", "build-macos"]]
    assert build.APP_BUNDLE.name == "JEditor Native.app"
    wheel = build.ty_wheel("darwin", "arm64")
    assert wheel and "macosx_11_0_arm64" in wheel[0] and wheel[1].endswith("/" + wheel[0])
    assert build.ty_wheel("darwin", "x86_64") is None


def test_macos_iconset_never_enlarges_the_source() -> None:
    entries = build.macos_iconset_entries(256)
    assert ("icon_16x16.png", 16) in entries and ("icon_128x128@2x.png", 256) in entries
    assert ("icon_256x256.png", 256) in entries
    assert all(pixels <= 256 for _, pixels in entries)
    assert "icon_256x256@2x.png" not in dict(entries)
    assert len(build.macos_iconset_entries(1024)) == 10


@pytest.mark.skipif(os.name == "nt", reason="the macOS layout uses symbolic links")
def test_macos_frameworks_go_to_contents_frameworks(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    package = tmp_path / "package"
    framework = package / "lib" / "QtCore.framework"
    (framework / "Versions" / "A").mkdir(parents=True)
    (framework / "Versions" / "A" / "QtCore").write_bytes(b"macho")
    (framework / "Versions" / "Current").symlink_to("A")
    (framework / "QtCore").symlink_to("Versions/Current/QtCore")
    (package / "_core.abi3.so").write_bytes(b"module")
    dist = tmp_path / "JEditor Native.app" / "Contents" / "MacOS"
    dist.mkdir(parents=True)
    monkeypatch.setattr(build, "PACKAGE_DIR", package)
    monkeypatch.setattr(build, "DIST_DIR", dist)
    build.copy_core_module()
    build.copy_qt_frameworks()
    build.copy_qt_frameworks()
    (dist / "jeditor_native" / "qt_plugins" / "platforms").mkdir(parents=True)
    copied = dist.parent / "Frameworks" / "QtCore.framework"
    assert (copied / "QtCore").is_symlink() and (copied / "Versions" / "Current").is_symlink()
    assert (dist / "jeditor_native" / "_core.abi3.so").read_bytes() == b"module"
    # 模組、外掛（qt_plugins/<種類>/../../lib）與輔助程式（lib）都解析到同一份 framework
    # The module, the plugins (qt_plugins/<type>/../../lib) and the helpers (lib) all reach the same framework.
    for lib in (dist / "jeditor_native" / "lib", dist / "jeditor_native" / "qt_plugins" / "platforms" / ".." / ".." / "lib",
                dist / "lib"):
        assert (lib / "QtCore.framework" / "QtCore").read_bytes() == b"macho"
    assert (dist / "lib").is_symlink() and (dist / "jeditor_native" / "lib").is_symlink()


@pytest.mark.skipif(os.name == "nt", reason="the Linux layout uses symbolic links")
def test_linux_libraries_keep_their_links_and_the_plugin_layout(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    package = tmp_path / "package"
    (package / "lib").mkdir(parents=True)
    (package / "lib" / "libQt6Core.so.6.10.3").write_bytes(b"elf")
    (package / "lib" / "libQt6Core.so.6").symlink_to("libQt6Core.so.6.10.3")
    (package / "qt_plugins" / "platforms").mkdir(parents=True)
    (package / "webview").mkdir()
    monkeypatch.setattr(build, "PACKAGE_DIR", package)
    monkeypatch.setattr(build, "DIST_DIR", tmp_path / "dist")
    (tmp_path / "dist").mkdir()
    build.copy_qt_plugins()
    build.copy_qt_libraries()
    build.copy_qt_libraries()
    build.copy_helper_folders()
    copied = tmp_path / "dist" / "jeditor_native" / "lib"
    assert (copied / "libQt6Core.so.6").is_symlink()
    assert (tmp_path / "dist" / "lib").resolve() == copied.resolve()
    assert (tmp_path / "dist" / "lib" / "libQt6Core.so.6").read_bytes() == b"elf"
    # webview/ 與 media/ 的 $ORIGIN/../lib 和 qt.conf 的 ../qt_plugins 在套件與 dist 都要找得到
    # $ORIGIN/../lib and qt.conf's ../qt_plugins from webview/ and media/ resolve both in the package and in dist.
    for root in (package, tmp_path / "dist"):
        assert (root / "webview" / ".." / "lib" / "libQt6Core.so.6").is_file()
        assert (root / "webview" / ".." / "qt_plugins" / "platforms").is_dir()


def _elf(needed: list[str], run_path: str = "") -> bytes:
    """做一個只有動態區段的 64 位元 ELF 檔 / A 64-bit ELF file with nothing but a dynamic section."""
    strings = b"\0"
    entries = []
    for tag, text in [(1, name) for name in needed] + ([(29, run_path)] if run_path else []):
        entries.append((tag, len(strings)))
        strings += text.encode() + b"\0"
    base, headers = 0x400000, 64 + 2 * 56
    dynamic = headers + len(strings)
    entries += [(5, base + headers), (0, 0)]
    size = dynamic + len(entries) * 16
    header = b"\x7fELF\x02\x01" + bytes(26) + struct.pack("<Q", 64) + bytes(14) + struct.pack("<2H", 56, 2) + bytes(6)
    load = struct.pack("<2I6Q", 1, 5, 0, base, base, size, size, 0x1000)
    section = struct.pack("<2I6Q", 2, 6, dynamic, base + dynamic, base + dynamic, len(entries) * 16, len(entries) * 16, 8)
    return header + load + section + strings + b"".join(struct.pack("<qQ", *entry) for entry in entries)


def test_elf_dependencies_are_read_from_the_dynamic_section() -> None:
    assert build.elf_dependencies(_elf(["libQt6Core.so.6", "libc.so.6"], "$ORIGIN/lib:/opt/qt/lib")) == (
        ["libQt6Core.so.6", "libc.so.6"], ["$ORIGIN/lib", "/opt/qt/lib"])


def test_a_linux_helper_that_only_finds_the_build_machines_qt_is_reported(tmp_path: Path) -> None:
    for folder in ("lib", "webview", "media"):
        (tmp_path / folder).mkdir()
    (tmp_path / "lib" / "libQt6Core.so.6").write_bytes(_elf(["libicuuc.so.73", "libc.so.6"], "$ORIGIN"))
    (tmp_path / "lib" / "libicuuc.so.73").write_bytes(_elf(["libc.so.6"]))
    (tmp_path / "webview" / "JEditorBrowser").write_bytes(_elf(["libQt6Core.so.6", "libX11.so.6"], "$ORIGIN/../lib"))
    (tmp_path / "webview" / "qt.conf").write_text("[Paths]\n", encoding="utf-8")
    assert build.missing_elf_dependencies(tmp_path) == []
    (tmp_path / "media" / "JEditorMedia").write_bytes(_elf(["libQt6Core.so.6", "libavcodec.so.61"], "/home/ci/Qt/lib"))
    assert build.missing_elf_dependencies(tmp_path) == [
        "media/JEditorMedia: libQt6Core.so.6", "media/JEditorMedia: libavcodec.so.61",
        "media/JEditorMedia: run path /home/ci/Qt/lib"]


def test_every_window_helper_is_started_once(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(build, "DIST_DIR", tmp_path)
    for name in ("webview/JEditorBrowser", "webview/JEditorWidgets", "webview/QtWebEngineProcess", "media/JEditorMedia"):
        path = tmp_path / f"{name}{build.EXE_SUFFIX}"
        path.parent.mkdir(exist_ok=True)
        path.touch()
    run = Mock(return_value=Mock(returncode=0))
    monkeypatch.setattr(build.subprocess, "run", run)
    monkeypatch.setenv("QT_PLUGIN_PATH", "/usr/lib/qt6/plugins")
    build.check_helpers()
    assert [Path(call.args[0][0]).stem for call in run.call_args_list] == ["JEditorBrowser", "JEditorWidgets", "JEditorMedia"]
    assert all("QT_PLUGIN_PATH" not in call.kwargs["env"] for call in run.call_args_list)
    run.return_value = Mock(returncode=127, stderr="cannot open shared object file")
    with pytest.raises(RuntimeError, match=r"JEditorBrowser(\.exe)? exited with 127"):
        build.check_helpers()


def test_a_package_without_bundled_qt_is_refused(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(build, "PACKAGE_DIR", tmp_path)
    with pytest.raises(FileNotFoundError, match="JEDITOR_BUNDLE_QT"):
        build.copy_qt_libraries()


# Linux 的桌面整合：桌面項目、圖示、install.sh 與 uninstall.sh / Linux desktop integration: the desktop entry, the
# icon, install.sh and uninstall.sh.

def _linux_package(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    dist = tmp_path / "package"
    dist.mkdir()
    monkeypatch.setattr(build, "DIST_DIR", dist)
    build.copy_linux_desktop_files()
    return dist


def test_linux_desktop_entry_matches_the_application() -> None:
    parser = configparser.ConfigParser(interpolation=None)
    parser.optionxform = str  # type: ignore[assignment,method-assign]
    parser.read(build.REPO_ROOT / "exe" / "jeditor-native.desktop", encoding="utf-8")
    entry = parser["Desktop Entry"]
    assert entry["Type"] == "Application" and entry["Name"] == "JEditor Native"
    assert entry["Exec"].split()[-1] == "%f" and entry["Icon"] == "jeditor-native"
    # X11 的 WM_CLASS 類別是應用程式名稱 / X11's WM_CLASS class is the application name.
    assert entry["StartupWMClass"] == "JEditorNative"
    assert set(entry["Categories"].rstrip(";").split(";")) >= {"Development", "IDE", "TextEditor"}
    assert {"text/x-python", "text/plain"} <= set(entry["MimeType"].rstrip(";").split(";"))
    assert entry["Terminal"] == "false"


def test_linux_package_gets_the_desktop_files(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    dist = _linux_package(tmp_path, monkeypatch)
    assert sorted(p.name for p in dist.iterdir()) == ["install.sh", "jeditor-native.desktop", "jeditor-native.png",
                                                     "uninstall.sh"]
    icon = (dist / "jeditor-native.png").read_bytes()
    assert icon.startswith(b"\x89PNG\r\n\x1a\n")
    assert struct.unpack(">II", icon[16:24]) == (256, 256)
    for script in ("install.sh", "uninstall.sh"):
        text = (dist / script).read_bytes()
        assert b"\r" not in text
        assert text.startswith(b"#!/bin/sh\n") and b"\nset -eu\n" in text
        if os.name != "nt":
            assert os.access(dist / script, os.X_OK)
    assert b"\r" not in (dist / "jeditor-native.desktop").read_bytes()


@pytest.mark.skipif(shutil.which("sh") is None, reason="no POSIX shell")
@pytest.mark.parametrize("script", ["install.sh", "uninstall.sh"])
def test_linux_scripts_parse(script: str) -> None:
    path = build.REPO_ROOT / "exe" / "linux" / script
    subprocess.run([shutil.which("sh") or "sh", "-n", path.as_posix()], check=True)


def _desktop_quote(path: str) -> str:
    for old, new in (("\\", "\\\\\\\\"), ('"', '\\"'), ("`", "\\`"), ("$", "\\$"), ("%", "%%")):
        path = path.replace(old, new)
    return path


@pytest.mark.skipif(os.name == "nt", reason="installs with POSIX symbolic links and execute bits")
def test_linux_install_and_uninstall_for_the_current_user(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    dist = _linux_package(tmp_path, monkeypatch)
    (dist / "JEditorNative").write_text("#!/bin/sh\n", encoding="utf-8")
    (dist / "JEditorNative").chmod(0o755)
    home = tmp_path / "my home $x"
    home.mkdir()
    environment = {**os.environ, "HOME": str(home)}
    environment.pop("XDG_DATA_HOME", None)
    target = home / ".local" / "opt" / "jeditor-native"
    share = home / ".local" / "share"

    subprocess.run(["sh", str(dist / "install.sh")], env=environment, check=True, capture_output=True)
    # 從安裝好的資料夾再執行一次（更新）不能刪掉自己 / Running it again from the installed folder must not delete it.
    subprocess.run(["sh", str(target / "install.sh")], env=environment, check=True, capture_output=True)
    assert (target / "JEditorNative").is_file() and os.access(target / "JEditorNative", os.X_OK)
    desktop = (share / "applications" / "jeditor-native.desktop").read_text(encoding="utf-8")
    assert f'Exec="{_desktop_quote(str(target / "JEditorNative"))}" %f\n' in desktop
    assert "Name=JEditor Native\n" in desktop
    assert (share / "icons" / "hicolor" / "256x256" / "apps" / "jeditor-native.png").is_file()
    link = home / ".local" / "bin" / "jeditor-native"
    assert link.is_symlink() and link.resolve() == (target / "JEditorNative").resolve()

    subprocess.run(["sh", str(target / "uninstall.sh")], env=environment, check=True, capture_output=True)
    assert not target.exists() and not link.is_symlink()
    assert not (share / "applications" / "jeditor-native.desktop").exists()
    assert not (share / "icons" / "hicolor" / "256x256" / "apps" / "jeditor-native.png").exists()


def test_msvc_runtime_comes_from_the_default_redistributable_version(tmp_path: Path) -> None:
    (tmp_path / "VC/Auxiliary/Build").mkdir(parents=True)
    (tmp_path / "VC/Auxiliary/Build/Microsoft.VCRedistVersion.default.txt").write_text("14.50.35710\n")
    (tmp_path / "VC/Redist/MSVC/14.40.1/x64/Microsoft.VC143.CRT").mkdir(parents=True)
    crt = tmp_path / "VC/Redist/MSVC/14.50.35710/x64/Microsoft.VC145.CRT"
    crt.mkdir(parents=True)
    assert build.msvc_runtime_dir(tmp_path) == crt
    (tmp_path / "VC/Auxiliary/Build/Microsoft.VCRedistVersion.default.txt").write_text("14.99.0")
    with pytest.raises(FileNotFoundError):
        build.msvc_runtime_dir(tmp_path)


def test_msvc_runtime_goes_beside_every_program(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    source = tmp_path / "crt"
    source.mkdir()
    for name in build.MSVC_RUNTIME:
        (source / name).write_bytes(b"new")
    dist = tmp_path / "dist"
    (dist / "media").mkdir(parents=True)
    (dist / "vcruntime140.dll").write_bytes(b"old")
    monkeypatch.setattr(build, "DIST_DIR", dist)
    build.copy_msvc_runtime(source)
    for name in build.MSVC_RUNTIME:
        assert (dist / name).read_bytes() == b"new"
        assert (dist / "media" / name).is_file()
    assert not (dist / "webview").exists()


def _pe_with_imports(direct: list[str], delayed: list[str]) -> bytes:
    """一個只有匯入表的最小 PE32+ / A minimal PE32+ holding only import tables."""
    pe, optional_size, section_rva, section_raw = 0x40, 240, 0x1000, 0x200
    data = bytearray(section_raw + 0x400)
    struct.pack_into("<I", data, 0x3C, pe)
    data[pe:pe + 4] = b"PE\0\0"
    struct.pack_into("<HH12xH", data, pe + 4, 0x8664, 1, optional_size)
    struct.pack_into("<H", data, pe + 24, 0x20B)
    struct.pack_into("<4I", data, pe + 24 + optional_size + 8, 0x400, section_rva, 0x400, section_raw)
    cursor = 0x100
    tables = []
    for names, step, field in ((direct, 20, 12), (delayed, 32, 4)):
        table = cursor
        cursor += step * (len(names) + 1)
        for index, name in enumerate(names):
            struct.pack_into("<I", data, section_raw + table + index * step + field, section_rva + cursor)
            data[section_raw + cursor:section_raw + cursor + len(name)] = name.encode()
            cursor += len(name) + 1
        tables.append(section_rva + table if names else 0)
    struct.pack_into("<I", data, pe + 24 + 112 + 8, tables[0])
    struct.pack_into("<I", data, pe + 24 + 112 + 13 * 8, tables[1])
    return bytes(data)


def test_pe_imports_reads_direct_and_delayed_imports() -> None:
    data = _pe_with_imports(["KERNEL32.dll", "Qt6Core.dll"], ["Qt6Svg.dll"])
    assert build.pe_imports(data) == ["KERNEL32.dll", "Qt6Core.dll", "Qt6Svg.dll"]
    assert build.pe_imports(_pe_with_imports([], [])) == []


def test_missing_dependencies_judge_each_program_by_its_own_folder(tmp_path: Path) -> None:
    system = tmp_path / "System32"
    system.mkdir()
    for name in ("KERNEL32.dll", "VCRUNTIME140_1.dll"):
        (system / name).write_bytes(b"")
    root = tmp_path / "dist"
    layout = {
        "JEditorNative.exe": (["KERNEL32.dll", "api-ms-win-crt-runtime-l1-1-0.dll", "Qt6Core.dll"], []),
        "Qt6Core.dll": (["VCRUNTIME140_1.dll"], []),
        "jeditor_native/qt_plugins/imageformats/qsvg.dll": (["Qt6Core.dll"], ["Qt6Svg.dll"]),
        "media/JEditorMedia.exe": (["Qt6Core.dll"], []),
        "media/multimedia/ffmpeg.dll": (["JEditorMedia.exe"], []),
    }
    for relative, (direct, delayed) in layout.items():
        (root / relative).parent.mkdir(parents=True, exist_ok=True)
        (root / relative).write_bytes(_pe_with_imports(direct, delayed))
    assert build.missing_dependencies(root, system) == [
        "Qt6Core.dll: VCRUNTIME140_1.dll",
        str(Path("jeditor_native/qt_plugins/imageformats/qsvg.dll")) + ": Qt6Svg.dll",
        str(Path("media/JEditorMedia.exe")) + ": Qt6Core.dll",
    ]


@pytest.mark.skipif(os.name != "nt", reason="reads a real Windows executable")
def test_pe_imports_reads_a_real_python_executable() -> None:
    executable = Path(sys.base_prefix) / "python.exe"
    assert f"python{sys.version_info.major}{sys.version_info.minor}.dll" in [
        name.lower() for name in build.pe_imports(executable.read_bytes())]
