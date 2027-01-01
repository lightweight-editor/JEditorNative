"""以 JEDITOR_TEST_GUIDE_URL 指向已建置的文件站 / Point JEDITOR_TEST_GUIDE_URL at the built guide."""

import os
import unittest

from playwright.sync_api import expect, sync_playwright

GUIDE = os.environ.get("JEDITOR_TEST_GUIDE_URL", "").rstrip("/")
BROWSER = os.environ.get("JEDITOR_TEST_BROWSER", "msedge" if os.name == "nt" else "chrome")


@unittest.skipUnless(GUIDE, "Set JEDITOR_TEST_GUIDE_URL to the served Jekyll site")
class TestGuideSearch(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        api = cls.enterClassContext(sync_playwright())
        cls.browser = api.chromium.launch(channel=BROWSER, headless=True)
        cls.addClassCleanup(cls.browser.close)

    def check_search(self, query, destination, heading):
        page = self.browser.new_page()
        self.addCleanup(page.close)
        page.goto(f"{GUIDE}/zh-TW/workflow-import.html", wait_until="networkidle")
        field = page.locator("#search-input")
        field.fill(query)
        field.dispatch_event("keyup")
        result = page.locator(f'.search-result[href*="{destination}"]').first
        expect(result).to_be_visible()
        result.click()
        self.assertIn(destination, page.url)
        target = page.locator("main :target" if "#" in destination else "main h1")
        expect(target).to_contain_text(heading)
        expect(target).to_be_in_viewport()

    def test_chinese_menu_name(self):
        self.check_search("代理工作流程", "zh-TW/agent-workflows.html", "用自己的流程安排代理協作")

    def test_chinese_section(self):
        self.check_search("無頭", "zh-TW/install.html#", "代理工作流程與無頭 MCP")

    def test_mcp_tool_name(self):
        self.check_search("report_workflow_progress", "mcp-tools.html#read-results-and-report-progress", "Read results")


if __name__ == "__main__":
    unittest.main()
