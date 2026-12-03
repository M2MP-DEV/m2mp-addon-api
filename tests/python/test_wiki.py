#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Step C8: wiki entries of active addons in the reader's language (English as fallback), cleaned for the web.

    python3 tests/python/test_wiki.py
"""
import json
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import wiki as W  # noqa: E402

failures = []


def check(ok, what):
    if not ok:
        failures.append(what)
        print("FAIL:", what)


check(W.clean("|cffff0000|hRed|h|r text[ENTER]next") == "Red text\nnext", "colour codes and [ENTER]")
check(W.clean("a <script>alert(1)</script> b [IMAGE src=x.tga] c") == "a alert(1) b  c", "html and marks are removed")
check("<" not in W.clean("1 < 2 > 0") and W.clean("x\x00y\x07z") == "xyz", "stray brackets and control characters")


def world(state, wiki_en, wiki_de=None):
    root = Path(tempfile.mkdtemp(prefix="wikiaddons-"))
    folder = root / "unpacked" / "hello" / "1.0.0"
    shutil.copytree(ROOT / "examples" / "hello", folder)
    for old in (folder / "wiki").glob("*.json"):
        old.unlink()
    (folder / "wiki" / "en.json").write_text(json.dumps(wiki_en), encoding="utf-8")
    if wiki_de:
        (folder / "wiki" / "de.json").write_text(json.dumps(wiki_de), encoding="utf-8")
    (root / "state.json").write_text(json.dumps({"format": 1, "revision": 1, "addons": {"hello": {
        "version": "1.0.0", "state": state, "blocks": [], "approved_permissions": ["data.texts", "data.wiki", "event.login"], "pending": False}}}), encoding="utf-8")
    return root


en = {"entries": [{"category": "Addons", "title": "Hello", "text": "Hi|cffffffff|h there|h|r"}], "guide": {"title": "G", "text": "Guide[ENTER]text"}}
de = {"entries": [{"category": "Addons", "title": "Hallo", "text": "Hallo"}], "guide": {"title": "Anleitung", "text": "Text"}}
got = W.collect(world("active", en, de), "de", core={})
check(got["entries"][0]["title"] == "Hallo" and got["guides"][0]["title"] == "Anleitung", "the reader's language")
got = W.collect(world("active", en), "fr", core={})
check(got["entries"][0]["title"] == "Hello" and got["entries"][0]["text"] == "Hi there", "English where a language is missing")
check(got["guides"][0]["text"] == "Guide\ntext", "the guide is cleaned too")
got = W.collect(world("disabled", en), "en", core={})
check(got == {"entries": [], "guides": []}, "a disabled addon has no entries")
print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
