#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Step E3: submissions with one fault each are refused, a clean one is accepted.

    python3 tests/python/test_submit.py
"""
import json
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import submit  # noqa: E402
import test_check as base  # noqa: E402


def make(work: Path, name: str, **changes) -> Path:
    folder = work / name
    manifest = base.variant(id=name, name="addon.%s.name" % name, **changes)
    base.build(folder, manifest)
    for csv_file in (folder / "i18n").glob("*.csv"):
        csv_file.write_text(csv_file.read_text(encoding="utf-8").replace("addon.demo.", "addon.%s." % name), encoding="utf-8")
    return folder


def main() -> int:
    work = Path(tempfile.mkdtemp(prefix="addonsubmit-"))
    results = []

    def case(name, folders, expected):
        outcome = submit.submit([Path(f) for f in folders])
        errors = [e for info in outcome.values() for e in info["errors"]]
        ok = (not errors) if expected is None else any(expected in e for e in errors)
        results.append(ok)
        print("%-45s %s" % (name, "ok" if ok else "FAILED: %s" % errors[:3]))

    try:
        case("accepted: clean submission", [make(work, "clean")], None)
        case("refused: licence not on the list", [make(work, "lic", license="Proprietary")], "license:")
        case("refused: non-commercial content licence", [make(work, "nc", asset_license="CC-BY-NC-4.0")], "asset_license:")
        pay = make(work, "pay")
        wiki = pay / "wiki" / "en.json"
        data = json.loads(wiki.read_text(encoding="utf-8"))
        data["guide"]["text"] = "Support the author at " + "https://" + "paypal.me/someone"
        wiki.write_text(json.dumps(data), encoding="utf-8")
        case("refused: a payment link in the guide", [pay], "payment link")
        one = make(work, "one", permissions=["data.texts", "data.wiki", "data.items"], vnum_blocks=[7])
        two = make(work, "two", permissions=["data.texts", "data.wiki", "data.items"], vnum_blocks=[7])
        case("refused: the same vnum block twice", [one, two], "vnum block 7")
        case("refused: the same id twice", [make(work, "same"), work / "same"], "id same")
        high = submit.submit([make(work, "risky", permissions=["data.texts", "data.wiki", "item.create"], restart="server")])
        level = next(iter(high.values()))["review"]["level"]
        results.append(level == "high")
        print("%-45s %s" % ("review level follows the highest right", "ok" if level == "high" else "FAILED"))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
