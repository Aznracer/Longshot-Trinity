#!/usr/bin/env python3
"""The comparison picture from compare.html: one of all four parts for GitHub, and each part alone for a gallery. Needs Playwright and a Chrome.

    python3 docs/compare/draw.py [folder]      (default: beside this file)"""
import os
import sys

from playwright.sync_api import sync_playwright

HERE = os.path.dirname(os.path.abspath(__file__))
out = sys.argv[1] if len(sys.argv) > 1 else HERE
with sync_playwright() as p:
    browser = p.chromium.launch(executable_path=os.environ.get("CHROME", "/usr/bin/google-chrome"), args=["--no-sandbox"])
    page = browser.new_page(viewport={"width": 1080, "height": 5400}, device_scale_factor=1.5)
    page.goto("file://" + os.path.join(HERE, "compare.html"))
    page.evaluate("document.fonts.ready")
    over = page.evaluate("""() => [...document.querySelectorAll('section')].map(s => [s.id, s.scrollHeight - s.clientHeight, Math.max(...[...s.querySelectorAll('*')].map(e => e.getBoundingClientRect().right))])""")
    print(over)
    page.screenshot(path=os.path.join(out, "trinity-comparison.jpg"), full_page=True, type="jpeg", quality=92)
    for i, name in enumerate(("fps", "picture", "memory", "christmas")):
        page.locator("#" + name).screenshot(path=os.path.join(out, "trinity-comparison-%d-%s.jpg" % (i + 1, name)), type="jpeg", quality=93)
    browser.close()
