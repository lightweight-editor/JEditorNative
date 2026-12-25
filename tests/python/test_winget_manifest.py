"""winget 資訊清單的測試 / Tests for the winget manifests."""
from __future__ import annotations

import hashlib
import importlib.util
import shutil
import subprocess
from pathlib import Path
from zipfile import ZipFile

import pytest

_PATH = Path(__file__).resolve().parents[2] / "exe" / "winget_manifest.py"
_SPEC = importlib.util.spec_from_file_location("winget_manifest", _PATH)
winget_manifest = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(winget_manifest)

VERSION = "0.1.0.53"
# winget 比資訊清單的格式舊時只會警告 / An older winget only warns about a newer manifest format
VALIDATED_WITH_WARNINGS = 0x8A150028


def package(folder: Path, member: str = "JEditorNative.exe", name: str = winget_manifest.archive_name(VERSION)) -> Path:
    path = folder / name
    with ZipFile(path, "w") as archive:
        archive.writestr(member, b"MZ")
    return path


def test_the_installer_manifest_names_the_release_file_and_its_hash(tmp_path):
    archive = package(tmp_path)
    files = winget_manifest.write_manifests(VERSION, archive, tmp_path / "winget")
    assert [file.name for file in files] == [
        "JE-Chen.JEditorNative.yaml", "JE-Chen.JEditorNative.installer.yaml", "JE-Chen.JEditorNative.locale.en-US.yaml"]
    text = files[1].read_text(encoding="utf-8")
    assert hashlib.sha256(archive.read_bytes()).hexdigest().upper() in text
    assert "/releases/download/v0.1.0.53/JEditorNative-v0.1.0.53-windows-x64.zip" in text
    assert 'NestedInstallerFiles:\n- RelativeFilePath: "JEditorNative.exe"\n' in text
    assert 'Installers:\n- Architecture: "x64"\n  InstallerUrl: ' in text


def test_a_wrong_version_file_or_layout_is_rejected(tmp_path):
    archive = package(tmp_path)
    with pytest.raises(ValueError, match="not a version"):
        winget_manifest.write_manifests("v0.1", archive, tmp_path / "out")
    with pytest.raises(ValueError, match="expected the release file"):
        winget_manifest.write_manifests("0.1.0.54", archive, tmp_path / "out")
    nested = package(tmp_path, member="JEditorNative/JEditorNative.exe")
    with pytest.raises(ValueError, match="top level"):
        winget_manifest.write_manifests(VERSION, nested, tmp_path / "out")
    assert not list((tmp_path / "out").glob("*.yaml"))


@pytest.mark.skipif(shutil.which("winget") is None, reason="winget is not installed")
def test_winget_accepts_the_manifests(tmp_path):
    winget_manifest.write_manifests(VERSION, package(tmp_path), tmp_path / "winget")
    result = subprocess.run(["winget", "validate", "--manifest", str(tmp_path / "winget"), "--disable-interactivity"],
                            capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120, check=False)
    assert result.returncode in (0, VALIDATED_WITH_WARNINGS), result.stdout
