"""
從一個已發布的 Windows 套件產生 winget 資訊清單（三個 YAML 檔）
Write the winget manifests, three YAML files, for a published Windows package.

用法 / Usage::

    python exe/winget_manifest.py --version 0.1.0.53 --archive JEditorNative-v0.1.0.53-windows-x64.zip --output winget

只產生檔案，不下載也不送出任何東西。雜湊取自 --archive，所以要用發布頁上的同一個檔案，之後以
``winget validate --manifest winget`` 檢查。
It only writes files: nothing is downloaded or submitted. The hash is that of --archive, so pass the very file of the
release page, then check the result with ``winget validate --manifest winget``.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import logging
import re
import sys
from pathlib import Path
from zipfile import ZipFile

IDENTIFIER = "JE-Chen.JEditorNative"
REPOSITORY = "https://github.com/lightweight-editor/JEditorNative"
EXECUTABLE = "JEditorNative.exe"
MANIFEST_VERSION = "1.28.0"
LOCALE = "en-US"
CHUNK_BYTES = 1024 * 1024

_logger = logging.getLogger("winget_manifest")


def archive_name(version: str) -> str:
    """
    發布頁上 Windows 套件的檔名（和 windows.yml 一致）
    The name of the Windows package on the release page, as windows.yml writes it.

    :param version: 不含 v 的版本 / the version without its v
    :return: 檔名 / the file name
    """
    return f"JEditorNative-v{version}-windows-x64.zip"


def archive_hash(archive: Path) -> str:
    """
    檢查套件最上層有執行檔，並算出 SHA-256
    Check that the executable is at the top of the package and return its SHA-256.

    :param archive: Windows 套件 / the Windows package
    :return: 大寫的十六進位雜湊 / the hash in upper-case hexadecimal
    """
    with ZipFile(archive) as package:
        if EXECUTABLE not in package.namelist():
            raise ValueError(f"{archive.name} has no {EXECUTABLE} at its top level")
    digest = hashlib.sha256()
    with archive.open("rb") as stream:
        while chunk := stream.read(CHUNK_BYTES):
            digest.update(chunk)
    return digest.hexdigest().upper()


def manifests(version: str, sha256: str) -> dict[str, dict[str, object]]:
    """
    三個資訊清單的內容，鍵是檔名
    The content of the three manifests by file name.

    :param version: 不含 v 的版本 / the version without its v
    :param sha256: 套件的雜湊 / the hash of the package
    :return: 檔名對應內容 / file names with their content
    """
    common = {"PackageIdentifier": IDENTIFIER, "PackageVersion": version}

    def closing(kind: str) -> dict[str, object]:
        return {"ManifestType": kind, "ManifestVersion": MANIFEST_VERSION}

    return {
        f"{IDENTIFIER}.yaml": common | {"DefaultLocale": LOCALE} | closing("version"),
        f"{IDENTIFIER}.installer.yaml": common | {
            # Qt 6.10 需要 Windows 10 1809 / Qt 6.10 needs Windows 10 1809.
            "MinimumOSVersion": "10.0.17763.0",
            "InstallerType": "zip",
            "NestedInstallerType": "portable",
            "NestedInstallerFiles": [{"RelativeFilePath": EXECUTABLE}],
            # winget 預設只建一個連到執行檔的符號連結，從那裡啟動會找不到旁邊的 DLL；改成把資料夾加進 PATH
            # By default winget only makes a symbolic link to the executable, which then does not find the DLLs beside it.
            # This adds the folder to PATH instead.
            "ArchiveBinariesDependOnPath": True,
            "Commands": [Path(EXECUTABLE).stem],
            "Installers": [{
                "Architecture": "x64",
                "InstallerUrl": f"{REPOSITORY}/releases/download/v{version}/{archive_name(version)}",
                "InstallerSha256": sha256,
            }],
        } | closing("installer"),
        f"{IDENTIFIER}.locale.{LOCALE}.yaml": common | {
            "PackageLocale": LOCALE,
            "Publisher": "JE-Chen",
            "PublisherUrl": "https://github.com/lightweight-editor",
            "PublisherSupportUrl": f"{REPOSITORY}/issues",
            "PackageName": "JEditor Native",
            "PackageUrl": REPOSITORY,
            "License": "MIT",
            "LicenseUrl": f"{REPOSITORY}/blob/main/LICENSE",
            "ShortDescription": "A lightweight workbench to review, debug and take over the Python code that AI writes",
            "Moniker": "jeditor-native",
            "Tags": ["code-review", "debugger", "editor", "ide", "python"],
            "ReleaseNotesUrl": f"{REPOSITORY}/releases/tag/v{version}",
        } | closing("defaultLocale"),
    }


def yaml_lines(content: dict[str, object], indent: str = "") -> list[str]:
    """
    把資訊清單用得到的結構寫成 YAML；純量用 JSON 的寫法，那也是合法的 YAML
    Write the structures that manifests use as YAML. Scalars use JSON notation, which is valid YAML too.

    :param content: 欄位 / the fields
    :param indent: 每行前面的空白 / the space before every line
    :return: 每一行 / the lines
    """
    lines = []
    for key, value in content.items():
        if not isinstance(value, list):
            lines.append(f"{indent}{key}: {json.dumps(value)}")
            continue
        lines.append(f"{indent}{key}:")
        for item in value:
            if isinstance(item, dict):
                first, *rest = yaml_lines(item, f"{indent}  ")
                lines += [f"{indent}- {first.strip()}", *rest]
            else:
                lines.append(f"{indent}- {json.dumps(item)}")
    return lines


def write_manifests(version: str, archive: Path, output: Path) -> list[Path]:
    """
    寫出三個檔案
    Write the three files.

    :param version: 不含 v 的版本 / the version without its v
    :param archive: Windows 套件 / the Windows package
    :param output: 目的資料夾，不存在就建立 / the folder to write to, created when missing
    :return: 寫出的檔案 / the files written
    """
    if not re.fullmatch(r"\d+(\.\d+){1,3}", version):
        raise ValueError(f"not a version: {version}")
    if archive.name != archive_name(version):
        raise ValueError(f"expected the release file {archive_name(version)}, not {archive.name}")
    output.mkdir(parents=True, exist_ok=True)
    written = []
    for name, content in manifests(version, archive_hash(archive)).items():
        kind = "defaultLocale" if ".locale." in name else "installer" if ".installer." in name else "version"
        schema = f"# yaml-language-server: $schema=https://aka.ms/winget-manifest.{kind}.{MANIFEST_VERSION}.schema.json"
        path = output / name
        path.write_text("\n".join([schema, "", *yaml_lines(content), ""]), encoding="utf-8", newline="\n")
        written.append(path)
    return written


def main() -> int:
    """:return: 結束碼 / the exit code"""
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(description="Write the winget manifests for a published Windows package.")
    parser.add_argument("--version", required=True, help="the release version without the v, such as 0.1.0.53")
    parser.add_argument("--archive", required=True, type=Path, help="the Windows package of that release")
    parser.add_argument("--output", required=True, type=Path, help="the folder to write the manifests to")
    arguments = parser.parse_args()
    try:
        for path in write_manifests(arguments.version, arguments.archive, arguments.output):
            _logger.info("%s", path)
    except (OSError, ValueError) as error:
        _logger.error("%s", error)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
