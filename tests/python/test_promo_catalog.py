"""保留原始影片文字，讓離線索引與字幕能逐一核對 / Match the offline index and subtitles to the originals."""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
from html import unescape
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
PROMO = ROOT / "Promo"
SCRIPT = ROOT / "exe/promo_catalog.py"
LOCALES = ("zh-TW", "en", "zh-CN")
COMMANDS = PROMO / "Commands/JEditor-Native-Commands-zh-TW.md"


def build(script, *args):
    return subprocess.run(
        [sys.executable, str(script), *args], capture_output=True, cwd=script.parent, timeout=30, check=False
    )


def subtitles(path, step, count):
    cues = path.read_text(encoding="utf-8-sig").strip().split("\n\n")
    assert len(cues) == count
    for number, cue in enumerate(cues, start=1):
        index, timing, *lines = cue.splitlines()
        assert int(index) == number
        start, end = (number - 1) * step, number * step
        assert timing == f"00:{start // 60:02}:{start % 60:02},000 --> 00:{end // 60:02}:{end % 60:02},000"
        assert 1 <= len(lines) <= 2 and all(line.strip() for line in lines)
        yield "".join("".join(lines).split())


def test_offline_index_and_text_tracks_match_tours_and_facebook_posts():
    result = build(SCRIPT, "--check")
    assert result.returncode == 0, result.stderr + result.stdout
    script = (PROMO / "Player/catalog.js").read_text(encoding="utf-8")
    assert script.startswith("globalThis.JEditorPromo = ") and script.endswith(";\n")
    data = json.loads(script.split(" = ", 1)[1][:-2])
    assert set(data["tours"]) == set(LOCALES)
    for locale, tour in data["tours"].items():
        base = PROMO / f"Tour/JEditor-Native-{locale}"
        assert [item["start"] for item in tour["chapters"]] == list(range(0, 384, 48))
        assert [item["start"] for item in tour["scenes"]] == list(range(0, 384, 6))
        markdown = base.with_suffix(".md").read_text(encoding="utf-8")
        rows = re.findall(r"^\| (\d\d:\d\d) \| (.*?) \| (.*?) \| (.*?) \|$", markdown, re.M)
        cues = subtitles(base.with_suffix(".srt"), 6, 64)
        for (stamp, title, keys, text), scene, cue in zip(rows, tour["scenes"], cues, strict=True):
            assert int(stamp[:2]) * 60 + int(stamp[3:]) == scene["start"]
            assert (title, keys.replace("`", ""), text) == (scene["title"], scene["keys"], scene["text"])
            assert cue == "".join(text.split())
    cuts = {"Reels": (4, 9), "Feed": (4, 9), "Stories": (3, 5)}
    assert set(data["posts"]) == set(cuts)
    for placement, post in data["posts"].items():
        base = PROMO / f"Facebook/JEditor-Native-{placement}"
        assert post == base.with_suffix(".txt").read_text(encoding="utf-8").strip()
        step, count = cuts[placement]
        assert len(list(subtitles(base.with_suffix(".zh_TW.srt"), step, count))) == count


def test_player_links_match_their_language_edition_and_chapter():
    index = (PROMO / "README.md").read_text(encoding="utf-8")
    for locale in LOCALES:
        guide = (PROMO / f"Tour/JEditor-Native-{locale}.md").read_text(encoding="utf-8")
        address = f"index.html?lang={locale}"
        assert f"](../{address})" in guide and f"]({address})" in index
    for short in ("Reels", "Feed", "Stories"):
        assert f"](index.html?film={short})" in index
    assert "](../index.html?film=Commands)" in COMMANDS.read_text(encoding="utf-8")
    tour = PROMO / "Tour/JEditor-Native-zh-TW.md"
    for source, prefix in ((tour, ""), (COMMANDS, "film=Commands&")):
        times = re.findall(r"^## (\d\d:\d\d) · ", source.read_text(encoding="utf-8"), re.M)
        assert times
        for time in times:
            assert f"[{time}](index.html?{prefix}t={time})" in index


@pytest.mark.parametrize("locale", LOCALES)
def test_key_combinations_and_chinese_phrases_stay_together(locale):
    track = (PROMO / f"Tour/JEditor-Native-{locale}.srt").read_text(encoding="utf-8")
    assert "Ctrl + Alt + Shift + K" in track
    if locale != "en":
        for cue in track.strip().split("\n\n"):
            lines = cue.splitlines()[2:]
            if len(lines) == 2:
                assert lines[0].endswith(tuple("，。！？、；：")), lines


def test_command_guide_keeps_each_menu_path_and_shortcut():
    script = (PROMO / "Player/catalog.js").read_text(encoding="utf-8")
    guide = json.loads(script.split(" = ", 1)[1][:-2])["commands"]
    assert [chapter["start"] for chapter in guide["chapters"]] == list(range(0, 768, 64))
    source = COMMANDS.read_text(encoding="utf-8")
    sections = re.split(r"^### ", source, flags=re.M)[1:]
    entries = []
    cues = subtitles(COMMANDS.with_suffix(".srt"), 8, 96)
    for i, (section, scene, cue) in enumerate(zip(sections, guide["scenes"], cues, strict=True)):
        heading, paragraph, table = section.split("\n\n", 2)
        assert scene["start"] == i * 8
        assert heading == f"{i * 8 // 60:02}:{i * 8 % 60:02} · {scene['title']}"
        assert paragraph == scene["text"] and "".join(paragraph.split()) == cue
        rows = [line for line in table.splitlines()[2:] if line.startswith("|")]
        for line, entry in zip(rows, scene["entries"], strict=True):
            fields = [unescape(cell.strip()) for cell in line.strip("|").split("|")]
            assert [entry[field] for field in ("tw", "keys", "path", "en", "cn")] == fields
            entries.append(entry)
    assert len(entries) == 522
    assert any(entry["keys"] == "Alt+`" and entry["path"] == "Git" for entry in entries)
    assert any(entry["keys"] == "Alt+Shift+, / Alt+Shift+<" for entry in entries)
    assert any(entry["keys"] == "Alt+Shift+. / Alt+Shift+>" for entry in entries)
    assert any(entry["keys"] == "H / Shift+H" and entry["path"] == "審查修改" for entry in entries)


@pytest.fixture
def copy_sources(tmp_path):
    inputs = [SCRIPT, COMMANDS, *PROMO.glob("Tour/*.md"), *PROMO.glob("Facebook/*.txt")]
    for source in inputs:
        target = tmp_path / source.relative_to(ROOT)
        target.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(source, target)
    return tmp_path / "exe" / SCRIPT.name


def test_check_only_reports_stale_files_and_never_writes(copy_sources):
    promo = copy_sources.parents[1] / "Promo"
    target = promo / "Player/catalog.js"
    assert build(copy_sources, "--check").returncode != 0
    assert not target.exists()
    assert build(copy_sources).returncode == 0
    original = target.read_bytes()
    assert original == (PROMO / "Player/catalog.js").read_bytes().replace(b"\r\n", b"\n")
    changed = promo / "Facebook/JEditor-Native-Reels.txt"
    changed.write_text("末尾的引號 \"\n\n</script>\n", encoding="utf-8")
    assert build(copy_sources, "--check").returncode != 0
    assert target.read_bytes() == original
    assert build(copy_sources).returncode == 0
    assert build(copy_sources, "--check").returncode == 0


def test_duplicate_time_is_rejected_before_any_output(copy_sources):
    promo = copy_sources.parents[1] / "Promo"
    source = promo / "Tour/JEditor-Native-en.md"
    source.write_text(source.read_text(encoding="utf-8").replace("| 00:06 |", "| 00:00 |"), encoding="utf-8")
    assert build(copy_sources).returncode != 0
    assert not list(promo.rglob("*.srt"))
    assert not (promo / "Player/catalog.js").exists()


@pytest.mark.parametrize(
    ("original", "replacement"),
    [
        ("### 00:08 · ", "### 00:00 · "),
        ("| 尋找動作… |", "|  |"),
        ("| Ctrl+Shift+A |", "| &#32; |"),
        ("## 01:04 · ", "## 01:12 · "),
        ("| 重設 IDE 縮放 |", None),
    ],
)
def test_invalid_commands_are_rejected_before_any_output(copy_sources, original, replacement):
    promo = copy_sources.parents[1] / "Promo"
    source = promo / COMMANDS.relative_to(PROMO)
    text = source.read_text(encoding="utf-8")
    assert original in text
    changed = text.partition(original)[0] if replacement is None else text.replace(original, replacement, 1)
    source.write_text(changed, encoding="utf-8")
    result = build(copy_sources)
    assert result.returncode != 0 and source.name.encode() in result.stderr
    assert not list(promo.rglob("*.srt"))
    assert not (promo / "Player/catalog.js").exists()
