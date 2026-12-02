#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""apply.py: layers of the active addons are merged over the base in resolution order; refused without the right, for a
bad file and for a key two independent addons both change; the revision folder appears in one rename.

    python3 tests/python/test_apply.py
"""
import json
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import apply as A  # noqa: E402

failures = []


def check(ok, what):
    if not ok:
        failures.append(what)
        print("FAIL:", what)


def world(addons):
    """addons: id -> (rights, requires, file text or None, state). Returns (folder, base dir, out dir)."""
    root = Path(tempfile.mkdtemp(prefix="applylines-"))
    state = {"format": 1, "revision": 1, "addons": {}}
    for addon_id, (rights, requires, text, st) in addons.items():
        manifest = {"id": addon_id, "version": "1.0.0", "api": ">=1 <2", "permissions": rights, "restart": "none",
                    "requires": [{"id": r, "version": ">=1"} for r in requires], "optional": [], "conflicts": [], "group": "", "vnum_blocks": []}
        folder = root / "addons" / "unpacked" / addon_id / "1.0.0"
        (folder / "server" / "data" / "lines").mkdir(parents=True)
        (folder / "addon.json").write_text(json.dumps(manifest), encoding="utf-8")
        if text is not None:
            (folder / "server" / "data" / "lines" / "main.txt").write_text(text, encoding="utf-8")
        state["addons"][addon_id] = {"version": "1.0.0", "state": st, "blocks": [], "approved_permissions": rights, "pending": False}
    (root / "addons" / "state.json").write_text(json.dumps(state), encoding="utf-8")
    (root / "base").mkdir()
    (root / "base" / "main.txt").write_text("a\t1\nb\t2\n", encoding="utf-8")
    return root / "addons", root / "base", root / "out"


def run(addons):
    folder, base, out = world(addons)
    outcome = A.apply_layers(folder, A.lines_kind(["main.txt"]), base, out)
    merged = (out / "main.txt").read_text(encoding="utf-8") if (out / "main.txt").exists() else None
    return outcome, merged


outcome, merged = run({"x": (["data.lines"], [], "b\t20\nc\t3\n", "active")})
check(not outcome["errors"] and outcome["written"] == {"main.txt": ["x"]} and merged == "a\t1\nb\t20\nc\t3\n", "one layer over the base")
outcome, merged = run({"x": (["data.texts"], [], "b\t20\n", "active")})
check(any("data.lines" in e for e in outcome["errors"]) and merged is None, "the right is needed")
outcome, merged = run({"x": (["data.lines"], [], "no tab here\n", "active")})
check(any("not valid" in e for e in outcome["errors"]) and merged is None, "a bad file is refused")
outcome, merged = run({"x": (["data.lines"], [], "b\t20\n", "disabled")})
check(not outcome["errors"] and merged is None, "a disabled addon has no layer")
outcome, merged = run({"x": (["data.lines"], [], "b\t20\n", "active"), "y": (["data.lines"], [], "b\t30\n", "active")})
check(any("do not depend" in e for e in outcome["errors"]) and merged is None, "independent addons may not change the same key")
outcome, merged = run({"x": (["data.lines"], [], "b\t20\n", "active"), "y": (["data.lines"], ["x"], "b\t30\n", "active")})
check(not outcome["errors"] and "b\t30" in merged, "the dependant wins over the addon it requires")
outcome, merged = run({"x": (["data.lines"], [], "b\t20\n", "active"), "y": (["data.lines"], [], "c\t30\n", "active")})
check(not outcome["errors"] and "b\t20" in merged and "c\t30" in merged, "different keys of independent addons")

root = Path(tempfile.mkdtemp(prefix="writeset-"))
A.write_set(root, 5, {"one.txt": b"1", "sub/two.txt": b"2"})
A.write_set(root, 5, {"one.txt": b"1b"})
check((root / "5" / "one.txt").read_bytes() == b"1b" and not (root / "5" / "sub").exists(), "a revision folder is replaced as a whole")
check(not [p for p in root.iterdir() if p.name.startswith(".")], "no temporary folder stays")
print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
