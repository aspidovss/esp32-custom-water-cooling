"""Check both languages of the Standard firmware without a board."""
from pathlib import Path
import re
import shutil
import subprocess
import unittest

from web.build_ui import render

ROOT = Path(__file__).resolve().parents[1]


class WebPages(unittest.TestCase):
    def test_localization(self):
        for name in ("web_ui", "settings_ui", "debug_ui"):
            source = (ROOT / "web" / (name + ".html")).read_text(encoding="utf-8")
            for lang in ("en", "ru"):
                with self.subTest(page=name, lang=lang):
                    page = render(source, lang)
                    self.assertIn(f'<html lang="{lang}">', page)
                    self.assertIn(f'lang="{lang}" aria-pressed="true"', page)
                    self.assertIn('href="https://github.com/aspidovss/esp32-custom-water-cooling"', page)
                    self.assertEqual(bool(re.search("[А-Яа-яЁё]", page)), lang == "ru")
                    ids = re.findall(r' id="([^"]+)"', page)
                    self.assertEqual(len(ids), len(set(ids)))
                    self.assertEqual(page.count('aria-current="page"'),1)
                    self.assertNotIn("{{",page)
                    if name == "settings_ui":
                        self.assertTrue({"username", "current", "newPass", "repeat"} <= set(ids))
                        self.assertIn("api('login'", page)
                    if shutil.which("node"):
                        script = page.split("<script>")[1].split("</script>")[0]
                        subprocess.run(["node", "--check"], input=script.encode(), check=True)
