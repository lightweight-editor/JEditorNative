"""從導覽、指令速查和貼文建立離線索引與字幕 / Build the offline catalog and subtitles from tours, commands and posts."""

from __future__ import annotations

import argparse
import json
import re
import sys
from collections.abc import Sequence
from html import unescape
from pathlib import Path
from typing import TypedDict

PROMO = Path(__file__).resolve().parents[1] / "Promo"
LOCALES = ("zh-TW", "en", "zh-CN")
CHAPTER_COUNT = 8
SCENES_PER_CHAPTER = 8
SCENE_SECONDS = 6
COMMAND_CHAPTERS = 12
COMMAND_SECONDS = 8
COMMAND_ENTRIES = 522
COMMAND_TABLE = [
    "| 繁體中文 | Windows 預設 | 入口 | English | 简体中文 |",
    "| --- | --- | --- | --- | --- |",
]
SINGLE_LINE_WIDTH = 42
PUNCTUATION_BONUS = 18
CLAUSE_BREAK = re.compile(r"(?<=[，。！？、；：])(?=\S)")
WORD_BREAK = re.compile(r"(?<!\+) (?!\+)")


class Chapter(TypedDict):
    start: int
    title: str


class Caption(Chapter):
    text: str


class Scene(Caption):
    keys: str


class Tour(TypedDict):
    chapters: list[Chapter]
    scenes: list[Scene]


class Command(TypedDict):
    tw: str
    keys: str
    path: str
    en: str
    cn: str


class CommandScene(Caption):
    entries: list[Command]


class CommandGuide(TypedDict):
    chapters: list[Chapter]
    scenes: list[CommandScene]


def mmss(seconds: int) -> str:
    minutes, seconds = divmod(seconds, 60)
    return f"{minutes:02}:{seconds:02}"


def timed_heading(heading: str, start: int, path: Path) -> Chapter:
    stamp, _, title = heading.partition(" · ")
    if stamp != mmss(start) or not title.strip() or "\n" in title:
        raise ValueError(f"{path.name} needs a heading at {mmss(start)}")
    return Chapter(start=start, title=title.strip())


def cells(row: str, start: int, path: Path, count: int) -> list[str]:
    fields = [cell.strip() for cell in row[1:-1].split("|")]
    if not row.startswith("|") or not row.endswith("|") or len(fields) != count or not all(fields):
        raise ValueError(f"{path.name} needs {count} cells at {mmss(start)}")
    return fields


def parse_scene(row: str, start: int, path: Path) -> Scene:
    stamp, title, keys, text = cells(row, start, path, 4)
    keys = keys.replace("`", "").strip()
    if stamp != mmss(start) or not keys:
        raise ValueError(f"{path.name} needs a complete scene at {mmss(start)}")
    return Scene(start=start, title=title, keys=keys, text=text)


def read_tour(path: Path) -> Tour:
    chapters: list[Chapter] = []
    scenes: list[Scene] = []
    sections = re.split(r"^## ", path.read_text(encoding="utf-8"), flags=re.MULTILINE)
    for section in sections[1:]:
        heading, _, body = section.partition("\n")
        if " · " not in heading:
            break
        start = len(scenes) * SCENE_SECONDS
        chapters.append(timed_heading(heading, start, path))
        table = body.strip().partition("\n\n")[0].splitlines()
        if len(table) != SCENES_PER_CHAPTER + 2 or table[1] != "| --- | --- | --- | --- |":
            raise ValueError(f"{path.name} needs a table of {SCENES_PER_CHAPTER} scenes at {mmss(start)}")
        cells(table[0], start, path, 4)
        for row in table[2:]:
            scenes.append(parse_scene(row, len(scenes) * SCENE_SECONDS, path))
    if len(chapters) != CHAPTER_COUNT:
        raise ValueError(f"{path.name} needs {CHAPTER_COUNT} timed chapters")
    return Tour(chapters=chapters, scenes=scenes)


def parse_command_scene(section: str, start: int, path: Path) -> CommandScene:
    heading, _, body = section.partition("\n\n")
    scene = timed_heading(heading, start, path)
    text, _, table = body.partition("\n\n")
    if not text or text != text.strip() or "\n" in text or text.startswith(("#", "|")):
        raise ValueError(f"{path.name} needs an explanation at {mmss(start)}")
    rows = table.rstrip("\n").splitlines()
    if rows[:2] != COMMAND_TABLE or len(rows) <= 2:
        raise ValueError(f"{path.name} needs a command table at {mmss(start)}")
    entries = []
    for row in rows[2:]:
        fields = [unescape(cell) for cell in cells(row, start, path, 5)]
        if row in COMMAND_TABLE or not all(field.strip() for field in fields):
            raise ValueError(f"{path.name} needs a complete command at {mmss(start)}")
        tw, keys, location, en, cn = fields
        entries.append(Command(tw=tw, keys=keys, path=location, en=en, cn=cn))
    return CommandScene(**scene, text=text, entries=entries)


def read_commands(path: Path) -> CommandGuide:
    chapters: list[Chapter] = []
    scenes: list[CommandScene] = []
    intro, *sections = re.split(r"^## ", path.read_text(encoding="utf-8"), flags=re.MULTILINE)
    if len(sections) != COMMAND_CHAPTERS or re.search(r"^(##|\|)", intro, flags=re.MULTILINE):
        raise ValueError(f"{path.name} needs {COMMAND_CHAPTERS} timed chapters")
    for section in sections:
        heading, *parts = re.split(r"^### ", section, flags=re.MULTILINE)
        start = len(scenes) * COMMAND_SECONDS
        chapters.append(timed_heading(heading.rstrip("\n"), start, path))
        if len(parts) != SCENES_PER_CHAPTER:
            raise ValueError(f"{path.name} needs {SCENES_PER_CHAPTER} scenes at {mmss(start)}")
        for part in parts:
            scenes.append(parse_command_scene(part, len(scenes) * COMMAND_SECONDS, path))
    if sum(len(scene["entries"]) for scene in scenes) != COMMAND_ENTRIES:
        raise ValueError(f"{path.name} needs {COMMAND_ENTRIES} command entries")
    return CommandGuide(chapters=chapters, scenes=scenes)


def display_width(text: str) -> int:
    return sum(1 if char.isascii() else 2 for char in text)


def wrap_caption(text: str) -> str:
    if display_width(text) <= SINGLE_LINE_WIDTH:
        return text
    breaks = CLAUSE_BREAK if CLAUSE_BREAK.search(text) else WORD_BREAK
    choices = []
    for split in breaks.finditer(text):
        left, right = text[:split.start()], text[split.end():]
        score = abs(display_width(left) - display_width(right))
        if left[-1] in ".?!,。！？":
            score -= PUNCTUATION_BONUS
        choices.append((score, f"{left}\n{right}"))
    return min(choices)[1] if choices else text


def subtitles(scenes: Sequence[Caption], seconds: int) -> str:
    cues = []
    for number, scene in enumerate(scenes, start=1):
        start = scene["start"]
        timing = f"00:{mmss(start)},000 --> 00:{mmss(start + seconds)},000"
        cues.append(f"{number}\n{timing}\n{wrap_caption(scene['text'])}\n")
    return "\n".join(cues)


def render_outputs() -> dict[Path, str]:
    outputs = {}
    tours = {}
    for locale in LOCALES:
        source = PROMO / "Tour" / f"JEditor-Native-{locale}.md"
        tours[locale] = read_tour(source)
        outputs[source.with_suffix(".srt")] = subtitles(tours[locale]["scenes"], SCENE_SECONDS)
    source = PROMO / "Commands/JEditor-Native-Commands-zh-TW.md"
    commands = read_commands(source)
    outputs[source.with_suffix(".srt")] = subtitles(commands["scenes"], COMMAND_SECONDS)
    posts = {}
    for placement in ("Reels", "Feed", "Stories"):
        source = PROMO / "Facebook" / f"JEditor-Native-{placement}.txt"
        posts[placement] = source.read_text(encoding="utf-8").strip()
        if not posts[placement]:
            raise ValueError(f"{source.name} is empty")
    catalog = json.dumps({"tours": tours, "posts": posts, "commands": commands}, ensure_ascii=False, indent=2)
    outputs[PROMO / "Player/catalog.js"] = f"globalThis.JEditorPromo = {catalog};\n"
    return outputs


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Report missing or stale outputs without writing files.")
    args = parser.parse_args()
    try:
        outputs = render_outputs()
        if args.check:
            stale = False
            for path, content in outputs.items():
                if not path.is_file() or path.read_bytes().replace(b"\r\n", b"\n") != content.encode("utf-8"):
                    print(f"Missing or stale file: {path.relative_to(PROMO)}", file=sys.stderr)
                    stale = True
            return int(stale)
        for path, content in outputs.items():
            path.parent.mkdir(exist_ok=True)
            path.write_text(content, encoding="utf-8", newline="\n")
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
