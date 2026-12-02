#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Wiki entries and guides of the active addons (wiki/<language>.json; docs/api-reference.md).

    wiki.py show <addons folder> <language>

collect() returns the entries and guides of every addon that loads, in load order, in the reader's language or in
English where the addon has no file for it. The text is written with the markup of the in-game wiki: colour codes
(|cffRRGGBB|h ... |h|r) and [ENTER] for a line break. clean() makes it plain text for the web wiki: colour codes and
every other bracket mark vanish, [ENTER] becomes a line break, markup of HTML and control characters are dropped,
so an addon cannot bring script or foreign links into a page. The in-game wiki reads the same files from the
mounted addon pack and keeps the codes.
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import resolve  # noqa: E402

COLOR = re.compile(r"\|c[0-9a-fA-F]{8}\|h|\|h|\|r")
ENTER = re.compile(r"\[ENTER\]", re.I)
MARK = re.compile(r"\[/?[A-Za-z_]+(?:[ ;=][^\]]*)?\]")
TAGS = re.compile(r"<[^>]*>?")
CONTROL = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]")


def clean(text: str) -> str:
    """Plain text for the web: no colour codes, marks or HTML; [ENTER] and line breaks stay as line breaks."""
    text = ENTER.sub("\n", text)
    text = COLOR.sub("", text)
    text = MARK.sub("", text)
    text = TAGS.sub("", text)
    text = text.replace("<", "").replace(">", "")
    return CONTROL.sub("", text).strip()


def _read(path: Path):
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    return data if isinstance(data, dict) and isinstance(data.get("entries"), list) else None


def collect(folder: Path, language: str, api_level: int = resolve.API_LEVEL, core: dict | None = None) -> dict:
    """{"entries": [{addon, category, title, text, image}], "guides": [{addon, title, text}]}; text already clean."""
    state, manifests = resolve.load_folder(folder)
    core = resolve.load_core_versions() if core is None else core
    result = resolve.resolve(state, manifests, api_level, core)
    entries, guides = [], []
    for addon_id in result["order"]:
        base = folder / "unpacked" / addon_id / state["addons"][addon_id]["version"] / "wiki"
        data = _read(base / (language + ".json")) or _read(base / "en.json")
        if data is None:
            continue
        for item in data["entries"]:
            if isinstance(item, dict) and item.get("title") and item.get("text"):
                entries.append({"addon": addon_id, "category": clean(str(item.get("category", ""))) or addon_id,
                                "title": clean(str(item["title"])), "text": clean(str(item["text"])),
                                "image": item.get("image", "")})
        guide = data.get("guide")
        if isinstance(guide, dict) and guide.get("title") and guide.get("text"):
            guides.append({"addon": addon_id, "title": clean(str(guide["title"])), "text": clean(str(guide["text"]))})
    return {"entries": entries, "guides": guides}


def main(argv=None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    if len(args) != 3 or args[0] != "show":
        print(__doc__)
        return 2
    print(json.dumps(collect(Path(args[1]), args[2]), indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
