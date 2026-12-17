"""Python 語言伺服器的打包測試 / Packaging tests for the Python language server."""

import hashlib
import importlib.util
import io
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
    return tmp_path / "build" / "servers" / build.TY_WHEEL


def test_bundle_only_verified_server_and_license_then_rebuild_offline(cache: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    data = io.BytesIO()
    with ZipFile(data, "w") as wheel:
        wheel.writestr(f"ty-{build.TY_VERSION}.data/scripts/ty.exe", b"server")
        wheel.writestr(f"ty-{build.TY_VERSION}.dist-info/licenses/LICENSE", b"license")
        wheel.writestr("ty/__main__.py", b"wrapper")
    expected = data.getvalue()
    monkeypatch.setattr(build, "TY_SHA256", hashlib.sha256(expected).hexdigest())
    download = Mock(return_value=io.BytesIO(expected))
    monkeypatch.setattr(build, "urlopen", download)

    build.copy_python_server()
    assert cache.read_bytes() == expected
    target = build.DIST_DIR / "servers"
    (target / "ty.exe").unlink()
    build.copy_python_server()
    download.assert_called_once()
    assert {p.name: p.read_bytes() for p in target.iterdir()} == {"ty.exe": b"server", "ty-LICENSE.txt": b"license"}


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
