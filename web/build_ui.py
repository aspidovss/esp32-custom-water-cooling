"""Render [[English||Russian]] pairs into flash-resident pages, no runtime templating."""
import re
from pathlib import Path

PAIR = re.compile(r"\[\[([^\[\]\n]+?)\|\|([^\[\]\n]+?)\]\]")


def render(source, language):
    page = PAIR.sub(lambda m: m.group(1 if language == "en" else 2), source)
    if language == "en" and re.search("[А-Яа-яЁё]", page):
        raise ValueError("Untranslated text in English template")
    return page


def build(folder, templates):
    folder.mkdir(parents=True, exist_ok=True)
    lines = ["#pragma once"]
    for file, name in [("web_ui", "webUi"), ("settings_ui", "settingsUi")]:
        source = (templates / (file+".html")).read_text(encoding="utf-8")
        for lang in ("en", "ru"):
            page = render(source, lang)
            lines.append(f'const char {name}{lang.upper()}[] PROGMEM=R"CWCPAGE({page})CWCPAGE";')
    output = folder / "cwc_pages.h"
    data = "\n".join(lines)+"\n"
    if not output.exists() or output.read_text(encoding="utf-8") != data:
        output.write_text(data, encoding="utf-8")
