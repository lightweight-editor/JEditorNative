"""用支援 H.264 的瀏覽器驗證本機影片 / Exercise the local files in a browser with H.264 support."""

import os
import unittest
from pathlib import Path

from playwright.sync_api import expect, sync_playwright

PLAYER = (Path(__file__).resolve().parents[2] / "Promo/index.html").as_uri()
BROWSER = os.environ.get("JEDITOR_TEST_BROWSER", "msedge" if os.name == "nt" else "chrome")


class TestOfflinePlayer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        api = cls.enterClassContext(sync_playwright())
        cls.browser = api.chromium.launch(channel=BROWSER, headless=True)
        cls.addClassCleanup(cls.browser.close)

    def setUp(self):
        self.page = self.browser.new_page(viewport={"width": 360, "height": 740})
        self.addCleanup(self.page.close)
        self.errors = []
        self.page.on("pageerror", self.errors.append)
        self.previous = self.page.locator("#prevScene")
        self.replay = self.page.locator("#replayScene")
        self.next = self.page.locator("#nextScene")

    def tearDown(self):
        self.assertEqual(self.errors, [])

    def open_guide(self, query, seconds):
        self.page.goto(f"{PLAYER}?{query}", wait_until="domcontentloaded")
        self.page.locator("video").evaluate("v => v.muted = true")
        self.check_position(seconds)
        for control in (self.previous, self.replay, self.next):
            expect(control).to_be_in_viewport()

    def check_position(self, seconds):
        self.page.wait_for_function(
            """time => {
                const v = document.querySelector('video');
                return v.readyState >= 2 && !v.seeking && v.paused && v.currentTime === time;
            }""",
            arg=seconds,
        )
        expect(self.page.locator("[aria-current=true]")).to_have_attribute("data-time", str(seconds))

    def test_step_while_reading_the_bookmark_commands(self):
        self.open_guide("film=Commands&t=03:36", 216)
        expect(self.page.locator("[data-command]")).to_have_count(20)
        self.next.press("Enter")
        self.check_position(224)
        self.previous.click()
        self.check_position(216)
        self.page.locator("#search").fill("Ctrl+Shift+9")
        expect(self.page.locator("#commandList .match")).to_contain_text("切換書籤 9")
        expect(self.next).to_be_disabled()
        expect(self.previous).to_be_disabled()
        self.page.locator("#clear").click()
        self.page.locator("[data-mode=Stories]").click()
        expect(self.next).to_be_hidden()
        self.page.locator("[data-mode=Commands]").click()
        self.check_position(216)
        expect(self.next).to_be_enabled()

    def test_step_across_chapters_and_between_search_results(self):
        self.open_guide("lang=en&t=00:42", 42)
        expect(self.page.locator("html")).to_have_attribute("lang", "en")
        self.next.click()
        self.check_position(48)
        expect(self.page.locator("[data-chapter].current")).to_have_attribute("data-chapter", "48")
        search = self.page.locator("#search")
        search.fill("pytest")
        self.previous.click()
        self.check_position(42)
        expect(self.previous).to_be_disabled()
        self.next.click()
        self.check_position(66)
        expect(search).to_have_value("pytest")
        search.fill("no-such-scene")
        expect(self.previous).to_be_disabled()
        expect(self.next).to_be_disabled()
        expect(self.replay).to_be_enabled()
        search.press("Escape")
        self.previous.press("Space")
        self.check_position(60)

    def test_replay_from_the_beginning_of_a_scene_then_step_during_playback(self):
        self.open_guide("lang=zh-CN&t=06:18", 378)
        expect(self.next).to_be_disabled()
        self.page.locator("video").evaluate("v => v.currentTime = 382")
        self.page.wait_for_function("!document.querySelector('video').seeking")
        self.replay.click()
        self.wait_for_playback(378)
        self.previous.click()
        self.wait_for_playback(372)

    def wait_for_playback(self, seconds):
        self.page.wait_for_function(
            """time => {
                const v = document.querySelector('video');
                return !v.seeking && !v.paused && v.currentTime > time && v.currentTime < time + 3;
            }""",
            arg=seconds,
        )


if __name__ == "__main__":
    unittest.main()
