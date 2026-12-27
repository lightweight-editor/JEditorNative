"""
收集 C++ 原始碼裡所有 tr("…") 字串，更新 native/i18n/*.json 翻譯表
Collect every tr("…") string in the C++ sources and update the native/i18n/*.json tables.

用法 / Usage::

    python exe/i18n_strings.py            # 加入新字串、移除不再使用的、列出未翻譯數 / add, prune, report
    python exe/i18n_strings.py --check    # 有未翻譯字串時以非零結束 / exit non-zero when any is untranslated

翻譯表的鍵是原文；同一原文在不同類別要不同譯法時，用 "Context|原文" 另外加一筆。
A table's keys are the source texts; when one source needs different translations in different
classes, add a "Context|source" entry as well.
"""
from __future__ import annotations

import argparse
import json
import logging
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
SOURCE_DIR = REPO_ROOT / "native"
TABLE_DIR = SOURCE_DIR / "i18n"

# tr("…") 與 QT_TR_NOOP("…")；多段相鄰字串常值會接起來
# tr("…") and QT_TR_NOOP("…"); adjacent string literals are joined.
_CALL = re.compile(r'\b(?:tr|QT_TR_NOOP)\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)')
# QCoreApplication::translate("Context", "…") 與 QT_TRANSLATE_NOOP：第二個參數是原文
# QCoreApplication::translate("Context", "…") and QT_TRANSLATE_NOOP: the second argument is the source.
_CONTEXT_CALL = re.compile(r'\b(?:translate|QT_TRANSLATE_NOOP)\(\s*"[^"]*"\s*,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)')
_LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
_ESCAPES = {"n": "\n", "r": "\r", "t": "\t", '"': '"', "\\": "\\"}

# Qt 自己的對話框按鈕與選單文字，翻好才不會中英夾雜
# Qt's own dialog buttons and menu texts, translated so the interface is not half English.
QT_STRINGS = [
    "QPlatformTheme|OK", "QPlatformTheme|Save", "QPlatformTheme|Save All", "QPlatformTheme|Open",
    "QPlatformTheme|&Yes", "QPlatformTheme|Yes to &All", "QPlatformTheme|&No", "QPlatformTheme|N&o to All",
    "QPlatformTheme|Abort", "QPlatformTheme|Retry", "QPlatformTheme|Ignore", "QPlatformTheme|Close",
    "QPlatformTheme|Cancel", "QPlatformTheme|Discard", "QPlatformTheme|Help", "QPlatformTheme|Apply",
    "QPlatformTheme|Reset", "QPlatformTheme|Restore Defaults", "QPlatformTheme|Don't Save",
    "QWidgetTextControl|&Undo", "QWidgetTextControl|&Redo", "QWidgetTextControl|Cu&t",
    "QWidgetTextControl|&Copy", "QWidgetTextControl|&Paste", "QWidgetTextControl|Delete",
    "QWidgetTextControl|Select All", "QWidgetTextControl|Copy &Link Location",
    "QLineEdit|&Undo", "QLineEdit|&Redo", "QLineEdit|Cu&t", "QLineEdit|&Copy", "QLineEdit|&Paste",
    "QLineEdit|Delete", "QLineEdit|Select All",
    "QDockWidget|Float", "QDockWidget|Close", "QMessageBox|Show Details...", "QMessageBox|Hide Details...",
]

_logger = logging.getLogger("i18n_strings")


def unescape(text: str) -> str:
    """
    把 C++ 字串常值的跳脫字元還原
    Undo the escapes of a C++ string literal.

    :param text: 常值內容 / the literal's content
    :return: 實際文字 / the actual text
    """
    return re.sub(r"\\(.)", lambda match: _ESCAPES.get(match.group(1), match.group(1)), text)


def collect_sources(source_dir: Path) -> set[str]:
    """
    找出所有要翻譯的字串
    Find every string that needs translating.

    :param source_dir: C++ 原始碼資料夾 / the C++ source folder
    :return: 原文集合 / the set of source texts
    """
    found: set[str] = set(QT_STRINGS)
    for path in sorted(source_dir.rglob("*.cpp")) + sorted(source_dir.rglob("*.h")):
        content = path.read_text(encoding="utf-8")
        for pattern in (_CALL, _CONTEXT_CALL):
            for call in pattern.finditer(content):
                found.add("".join(unescape(part) for part in _LITERAL.findall(call.group(1))))
    return found


def update_table(path: Path, sources: set[str]) -> int:
    """
    更新一個翻譯表：加入新字串（空白譯文），移除不再使用的，依原文排序寫回
    Update one table: add new strings with empty translations, drop unused ones, write back sorted.

    :param path: 翻譯表路徑 / the table's path
    :param sources: 目前的原文 / the current source texts
    :return: 未翻譯的數量 / how many are untranslated
    """
    table: dict[str, str] = json.loads(path.read_text(encoding="utf-8")) if path.exists() else {}
    # "Context|原文" 的額外譯法只要原文還在就保留 / Extra "Context|source" entries stay while their source exists.
    kept = {key: value for key, value in table.items()
            if key in sources or ("|" in key and key.split("|", 1)[1] in sources)}
    for source in sources:
        kept.setdefault(source, "")
    ordered = dict(sorted(kept.items(), key=lambda item: item[0].casefold()))
    text = json.dumps(ordered, ensure_ascii=False, indent=2) + "\n"
    # 內容沒變就不寫：重寫會把 Windows 工作區的換行換掉，讓檔案看起來被改過
    # An unchanged table is not written: that would replace the line endings of a Windows checkout and make the file
    # look modified.
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8", newline="\n")
    return sum(1 for value in ordered.values() if not value)


def main() -> int:
    """
    命令列進入點 / The command-line entry point.

    :return: 結束代碼 / the exit code
    """
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    parser.add_argument("--check", action="store_true", help="fail when a table has untranslated strings")
    arguments = parser.parse_args()
    sources = collect_sources(SOURCE_DIR)
    missing_total = 0
    for path in sorted(TABLE_DIR.glob("*.json")):
        missing = update_table(path, sources)
        missing_total += missing
        _logger.info("%s: %d strings, %d untranslated", path.name, len(sources), missing)
    return 1 if arguments.check and missing_total else 0


if __name__ == "__main__":
    sys.exit(main())
