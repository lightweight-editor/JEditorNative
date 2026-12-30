"""從導覽表格和貼文建立離線索引與字幕 / Build the offline catalog and subtitles from tour tables and posts."""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import TypedDict

PROMO = Path(__file__).resolve().parents[1] / "Promo"
LOCALES = ("zh-TW", "en", "zh-CN")
CHAPTER_COUNT = 8
SCENES_PER_CHAPTER = 8
SCENE_SECONDS = 6
SINGLE_LINE_WIDTH = 42
PUNCTUATION_BONUS = 18
CLAUSE_BREAK = re.compile(r"(?<=[，。！？、；：])(?=\S)")
WORD_BREAK = re.compile(r"(?<!\+) (?!\+)")


class Chapter(TypedDict):
    start: int
    title: str


class Scene(Chapter):
    keys: str
    text: str


class Tour(TypedDict):
    chapters: list[Chapter]
    scenes: list[Scene]


def mmss(seconds: int) -> str:
    minutes, seconds = divmod(seconds, 60)
    return f"{minutes:02}:{seconds:02}"


def cells(row: str, start: int, path: Path) -> list[str]:
    fields = [cell.strip() for cell in row[1:-1].split("|")]
    if not row.startswith("|") or not row.endswith("|") or len(fields) != 4 or not all(fields):
        raise ValueError(f"{path.name} needs four cells at {mmss(start)}")
    return fields


def parse_scene(row: str, start: int, path: Path) -> Scene:
    stamp, title, keys, text = cells(row, start, path)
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
        stamp, separator, title = heading.partition(" · ")
        if not separator:
            break
        start = len(scenes) * SCENE_SECONDS
        if stamp != mmss(start) or not title.strip():
            raise ValueError(f"{path.name} needs a chapter at {mmss(start)}")
        chapters.append(Chapter(start=start, title=title.strip()))
        table = body.strip().partition("\n\n")[0].splitlines()
        if len(table) != SCENES_PER_CHAPTER + 2 or table[1] != "| --- | --- | --- | --- |":
            raise ValueError(f"{path.name} needs a table of {SCENES_PER_CHAPTER} scenes at {stamp}")
        cells(table[0], start, path)
        for row in table[2:]:
            scenes.append(parse_scene(row, len(scenes) * SCENE_SECONDS, path))
    if len(chapters) != CHAPTER_COUNT:
        raise ValueError(f"{path.name} needs {CHAPTER_COUNT} timed chapters")
    return Tour(chapters=chapters, scenes=scenes)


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


def subtitles(scenes: list[Scene]) -> str:
    cues = []
    for number, scene in enumerate(scenes, start=1):
        start = scene["start"]
        timing = f"00:{mmss(start)},000 --> 00:{mmss(start + SCENE_SECONDS)},000"
        cues.append(f"{number}\n{timing}\n{wrap_caption(scene['text'])}\n")
    return "\n".join(cues)


def render_outputs() -> dict[Path, str]:
    outputs = {}
    tours = {}
    for locale in LOCALES:
        source = PROMO / "Tour" / f"JEditor-Native-{locale}.md"
        tours[locale] = read_tour(source)
        outputs[source.with_suffix(".srt")] = subtitles(tours[locale]["scenes"])
    posts = {}
    for placement in ("Reels", "Feed"):
        source = PROMO / "Facebook" / f"JEditor-Native-{placement}.txt"
        posts[placement] = source.read_text(encoding="utf-8").strip()
        if not posts[placement]:
            raise ValueError(f"{source.name} is empty")
    catalog = json.dumps({"tours": tours, "posts": posts}, ensure_ascii=False, indent=2)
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
