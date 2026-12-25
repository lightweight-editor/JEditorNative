"""編輯器比較腳本的測試，不啟動任何編輯器 / Tests for the editor comparison that start no editor."""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path

import pytest

pytestmark = pytest.mark.skipif(sys.platform != "win32", reason="the comparison reads windows and jobs of Windows")

if sys.platform == "win32":
    _PATH = Path(__file__).resolve().parents[2] / "exe" / "compare_editors.py"
    _SPEC = importlib.util.spec_from_file_location("compare_editors", _PATH)
    compare_editors = importlib.util.module_from_spec(_SPEC)
    # dataclass 要從 sys.modules 找到自己的模組 / A dataclass looks its own module up in sys.modules.
    sys.modules["compare_editors"] = compare_editors
    _SPEC.loader.exec_module(compare_editors)


class Recognizer:
    """只有 visible 之後的圖讀得到 / Only pictures from `visible` on can be read."""

    def __init__(self, visible: int) -> None:
        self.asked: list[int] = []
        self.stdin = self
        self.stdout = self
        self.visible = visible

    def write(self, line: str) -> None:
        self.asked.append(int(Path(line.strip()).stem.split("-")[0]))

    def flush(self) -> None:
        """不必做事 / Nothing to do."""

    def readline(self) -> str:
        return f"{self.asked[-1] >= self.visible}\n"


def moments(count: int) -> list[tuple[float, list[Path]]]:
    return [(number / 10, [Path(f"{number:05}-0.bmp")]) for number in range(count)]


@pytest.mark.parametrize("visible", [0, 1, 57, 99])
def test_the_first_picture_with_the_change_is_found(visible):
    recognizer = Recognizer(visible)
    assert compare_editors.first_readable(moments(100), recognizer) == visible / 10
    assert len(recognizer.asked) <= 8


def test_a_change_that_never_shows_has_no_time():
    assert compare_editors.first_readable(moments(100), Recognizer(100)) is None
    assert compare_editors.first_readable([], Recognizer(0)) is None


def test_every_window_of_a_moment_counts():
    recognizer = Recognizer(5)
    assert compare_editors.readable([Path("00001-0.bmp"), Path("00007-1.bmp")], recognizer)
    assert not compare_editors.readable([Path("00001-0.bmp"), Path("00002-1.bmp")], recognizer)


def test_memory_is_added_up_over_the_whole_tree():
    assert compare_editors.total({"editor.exe": [30.5, 1.5], "server.exe": [18.0]}) == 50.0
    assert compare_editors.total({}) == 0


def test_editors_start_with_settings_of_their_own(tmp_path):
    plain = compare_editors.vscode(tmp_path / "Code.exe", tmp_path / "code", None, ai=False)
    settings = json.loads(next((tmp_path / "code").rglob("settings.json")).read_text(encoding="utf-8"))
    assert settings["chat.disableAIFeatures"] is True
    assert plain.name == "VS Code without AI"
    pycharm = compare_editors.pycharm(tmp_path / "pycharm64.exe", tmp_path / "pycharm")
    properties = Path(pycharm.environment["PYCHARM_PROPERTIES"]).read_text(encoding="utf-8")
    assert f"idea.config.path={(tmp_path / 'pycharm' / 'config').as_posix()}" in properties
    assert properties.count("idea.system.path=") == 1
