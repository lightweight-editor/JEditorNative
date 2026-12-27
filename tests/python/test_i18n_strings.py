"""翻譯表更新的測試 / Tests of updating the translation tables."""
from __future__ import annotations

import importlib.util
import json
from pathlib import Path

_PATH = Path(__file__).resolve().parents[2] / "exe" / "i18n_strings.py"
_SPEC = importlib.util.spec_from_file_location("i18n_strings", _PATH)
i18n = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(i18n)


def test_an_unchanged_table_keeps_its_bytes(tmp_path: Path) -> None:
    table = tmp_path / "zh_TW.json"
    content = '{\r\n  "Close": "關閉",\r\n  "Open": "開啟"\r\n}\r\n'.encode()
    table.write_bytes(content)
    assert i18n.update_table(table, {"Open", "Close"}) == 0
    assert table.read_bytes() == content


def test_new_strings_are_added_and_unused_ones_removed(tmp_path: Path) -> None:
    table = tmp_path / "zh_TW.json"
    table.write_text('{"Close": "關閉", "Old": "舊的"}', encoding="utf-8")
    assert i18n.update_table(table, {"Open", "Close"}) == 1
    assert json.loads(table.read_text(encoding="utf-8")) == {"Close": "關閉", "Open": ""}
