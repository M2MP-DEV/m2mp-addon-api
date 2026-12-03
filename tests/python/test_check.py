#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Step A1: ten manifests, five valid and five with one fault each, give the expected result.

    python3 tests/python/test_check.py
"""
import copy
import json
import os
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
os.environ["M2MP_ADDON_LANGUAGES"] = "en,ko,pl"   # the test needs a list of several required languages
import check  # noqa: E402

BASE = {
    "id": "demo",
    "name": "addon.demo.name",
    "version": "1.0.0",
    "api": ">=1 <2",
    "authors": ["Test"],
    "license": "MIT",
    "asset_license": "CC0-1.0",
    "tracker": "https://example.org/demo/issues",
    "source": "https://example.org/demo",
    "permissions": ["data.texts", "data.wiki"],
    "restart": "none",
}


def build(folder: Path, manifest: dict, extra: dict | None = None, skip: tuple = ()) -> None:
    """A complete addon folder: manifest, license, 17 language files and 17 wiki files."""
    (folder / "i18n").mkdir(parents=True)
    (folder / "wiki").mkdir()
    (folder / "addon.json").write_text(json.dumps(manifest), encoding="utf-8")
    (folder / "LICENSE").write_text("MIT\n", encoding="utf-8")
    for code in check.languages():
        if code in skip:
            continue
        (folder / "i18n" / (code + ".csv")).write_text("addon.demo.name,Demo\naddon.demo.hint,Hint\n", encoding="utf-8")
        (folder / "wiki" / (code + ".json")).write_text(json.dumps({
            "entries": [{"category": "Demo", "title": "Demo", "text": "Text"}],
            "guide": {"title": "Demo", "text": "Guide"}}), encoding="utf-8")
    for rel, content in (extra or {}).items():
        path = folder / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content if isinstance(content, bytes) else content.encode("utf-8"))


def variant(**changes) -> dict:
    manifest = copy.deepcopy(BASE)
    manifest.update(changes)
    return manifest


RIGHTS_EV = ["data.texts", "data.wiki", "event.login"]
RIGHTS_NET = ["data.texts", "data.wiki", "net.messages"]
MSG = {"ping": {"dir": "cg", "fields": {"id": "u32", "note": "str40"}}, "pong": {"dir": "gc", "fields": {"values": "list8:i16"}}}


def ev(*names, **extra):
    return [dict({"name": n}, **extra) for n in names]


CASES = [
    # (name, manifest, extra files, skipped languages, error text expected or None)
    ("valid: texts only", variant(), {}, (), None),
    ("valid: account store", variant(permissions=["data.texts", "data.wiki", "store.account"], restart="none",
        store={"account": {"unlocked": {"type": "bitset", "max_bytes": 4096}}}), {}, (), None),
    ("valid: store with a schema version and a conversion", variant(permissions=["data.texts", "data.wiki", "store.player"], restart="none",
        store={"player": {"gold": {"type": "int"}}}, store_version=2, store_convert=[{"from": 1, "area": "player", "rename": {"coins": "gold"}, "drop": ["old"]}]),
        {}, (), None),
    ("valid: quests need a restart", variant(permissions=["data.texts", "data.wiki", "event.login"], restart="server"),
        {"server/quests/demo.quest": "quest demo begin\nend\n"}, (), None),
    ("valid: items with a block", variant(permissions=["data.texts", "data.wiki", "data.items"], vnum_blocks=[3]),
        {"server/data/item_proto.csv": "vnum,name\n"}, (), None),
    ("valid: dependency on a core system", variant(requires=[{"id": "core.costume", "version": ">=1"}]), {}, (), None),
    ("valid: event subscription", variant(permissions=RIGHTS_EV, restart="server", events=ev("login")), {}, (), None),
    ("valid: players_only off", variant(permissions=RIGHTS_EV, restart="server", events=ev("login", players_only=False)), {}, (), None),
    ("valid: message events and messages",
        variant(permissions=RIGHTS_NET, restart="server", events=ev("message"), messages=MSG), {}, (), None),
    ("fault: unknown event", variant(permissions=RIGHTS_EV, restart="server", events=ev("teleport")), {}, (), "'teleport' is not an event"),
    ("fault: event twice", variant(permissions=RIGHTS_EV, restart="server", events=ev("login", "login")), {}, (), "'login' is subscribed twice"),
    ("fault: event without the right", variant(permissions=["data.texts", "data.wiki"], restart="server", events=ev("kill")), {}, (),
        "needs the right event.kill"),
    ("fault: events with restart none", variant(permissions=RIGHTS_EV, events=ev("login")), {}, (), "restart 'none'"),
    ("fault: players_only not a bool", variant(permissions=RIGHTS_EV, restart="server", events=[{"name": "login", "players_only": "no"}]), {}, (),
        "expected boolean"),
    ("fault: event field not known", variant(permissions=RIGHTS_EV, restart="server", events=[{"name": "login", "x": 1}]), {}, (), "unknown field"),
    ("fault: message event without a message", variant(permissions=RIGHTS_NET, restart="server", events=ev("message"),
        messages={"pong": MSG["pong"]}), {}, (), "needs at least one message with dir 'cg'"),
    ("fault: messages without the right", variant(restart="server", messages=MSG), {}, (), "messages need the right net.messages"),
    ("fault: bad direction", variant(permissions=RIGHTS_NET, restart="server", messages={"m": {"dir": "up", "fields": {}}}), {}, (), "must be one of"),
    ("fault: unknown field type", variant(permissions=RIGHTS_NET, restart="server", messages={"m": {"dir": "cg", "fields": {"f": "float"}}}), {}, (),
        "does not have the required form"),
    ("fault: string bound of zero", variant(permissions=RIGHTS_NET, restart="server", messages={"m": {"dir": "cg", "fields": {"f": "str0"}}}), {}, (),
        "is not a field type"),
    ("fault: list of a string", variant(permissions=RIGHTS_NET, restart="server", messages={"m": {"dir": "cg", "fields": {"f": "list4:str4"}}}), {}, (),
        "does not have the required form"),
    ("fault: message too large for the channel", variant(permissions=RIGHTS_NET, restart="server",
        messages={"m": {"dir": "cg", "fields": {"a": "list999:u32", "b": "list999:u32", "c": "list999:u32"}}}), {}, (), "the channel carries at most"),
    ("fault: store sizes above the limit", variant(permissions=["data.texts", "data.wiki", "store.player"], restart="none",
        store={"player": {"a": {"type": "json", "max_bytes": 65536}, "b": {"type": "json", "max_bytes": 65536}, "c": {"type": "json", "max_bytes": 65536},
               "d": {"type": "json", "max_bytes": 65536}, "e": {"type": "string", "max_bytes": 10}}}), {}, (), "the limit is 262144"),
    ("fault: store conversion from the current version", variant(permissions=["data.texts", "data.wiki", "store.player"], restart="none",
        store={"player": {"gold": {"type": "int"}}}, store_version=2, store_convert=[{"from": 2, "area": "player"}]), {}, (), "below store_version"),
    ("fault: store conversion without a store", variant(store_version=2, store_convert=[{"from": 1, "area": "player"}]), {}, (), "without a declared store"),
    ("fault: store type unknown", variant(permissions=["data.texts", "data.wiki", "store.player"], restart="none",
        store={"player": {"gold": {"type": "float"}}}), {}, (), "must be one of"),
    ("fault: id with a capital", variant(id="Demo"), {}, (), "id: 'Demo' does not"),
    ("fault: unknown right", variant(permissions=["data.texts", "data.wiki", "root.shell"]), {}, (), "not in the list of rights"),
    ("fault: restart none with an event", variant(permissions=["data.texts", "data.wiki", "event.login"]), {}, (), "restart 'none'"),
    ("fault: language file missing", variant(), {}, ("ko",), "i18n/ko.csv is missing"),
    ("fault: library in the package", variant(), {"client/native.dll": b"MZ"}, (), "not allowed"),
]


def main() -> int:
    failures = 0
    for name, manifest, extra, skip, expected in CASES:
        folder = Path(tempfile.mkdtemp(prefix="addoncheck-")) / "demo"
        try:
            build(folder, manifest, extra, skip)
            errors = check.check_addon(folder)
        finally:
            shutil.rmtree(folder.parent, ignore_errors=True)
        ok = (not errors) if expected is None else any(expected in line for line in errors)
        print("%-45s %s" % (name, "ok" if ok else "FAILED: %s" % errors[:3]))
        failures += not ok
    # A name twice in the JSON text is only visible before parsing.
    folder = Path(tempfile.mkdtemp(prefix="addoncheck-")) / "demo"
    try:
        build(folder, variant(permissions=RIGHTS_NET, restart="server", messages=MSG))
        text = (folder / "addon.json").read_text(encoding="utf-8")
        (folder / "addon.json").write_text(text.replace('"messages": {', '"messages": {"ping": {"dir": "cg", "fields": {}}, ', 1)
                                           if '"messages": {' in text else text.replace('"messages":{', '"messages":{"ping":{"dir":"cg","fields":{}},', 1),
                                           encoding="utf-8")
        errors = check.check_addon(folder)
    finally:
        shutil.rmtree(folder.parent, ignore_errors=True)
    ok = any("key 'ping' twice" in line for line in errors)
    print("%-45s %s" % ("fault: message name twice", "ok" if ok else "FAILED: %s" % errors[:3]))
    failures += not ok
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
