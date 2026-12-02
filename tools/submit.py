#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The automatic part of the marketplace submission check (docs/marketplace.md).

    submit.py <addon folder>... [--json]

Runs check.py on every folder, then the rules of the marketplace: licences from
the lists below, no prices or payment links in any text, no vnum block used by
two addons, no id twice. The result names the level of the human review (docs/rights.md):
the highest level of the rights decides. Exit code 0 when no folder has an error.
"""
from __future__ import annotations

import argparse
import csv
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check  # noqa: E402

# Code: any licence the OSI approved (the common ones); content: CC0, CC BY, CC BY-SA.
CODE_LICENSES = {
    "MIT", "Apache-2.0", "BSD-2-Clause", "BSD-3-Clause", "ISC", "MPL-2.0", "Zlib", "0BSD", "Unlicense", "EPL-2.0",
    "GPL-2.0-only", "GPL-2.0-or-later", "GPL-3.0-only", "GPL-3.0-or-later", "LGPL-2.1-only", "LGPL-2.1-or-later",
    "LGPL-3.0-only", "LGPL-3.0-or-later", "AGPL-3.0-only", "AGPL-3.0-or-later",
}
CONTENT_LICENSES = {"CC0-1.0", "CC-BY-4.0", "CC-BY-SA-4.0"}

# No trade and no payment (rule for the website): such words and links are refused in every text.
PAYMENT = re.compile(
    r"paypal|patreon|ko-fi|buymeacoffee|donat|spend(en|e)\b|wpła|kup teraz|buy now|premium only|"
    r"https?://[^\s]*(shop|store|pay|checkout)[^\s]*|[$€£]\s?\d|\d\s?(€|\$|£|usd|eur|pln)\b",
    re.IGNORECASE)
LEVELS = ("low", "mid", "high")
REVIEW = {"low": "automatic", "mid": "automatic, sample by a person", "high": "always by a person (two for the marketplace)"}


def licence_errors(manifest: dict) -> list[str]:
    errors = []
    for part in re.split(r" (?:AND|OR|WITH) ", manifest["license"]):
        if part not in CODE_LICENSES:
            errors.append("license: %s is not on the list of code licences" % part)
    for part in re.split(r" (?:AND|OR) ", manifest["asset_license"]):
        if part not in CONTENT_LICENSES:
            errors.append("asset_license: %s is not on the list of content licences" % part)
    return errors


def texts_of(folder: Path):
    """(file, text) of every text the player or the operator reads."""
    yield "addon.json", (folder / "addon.json").read_text(encoding="utf-8")
    for path in sorted((folder / "i18n").glob("*.csv")):
        with open(path, encoding="utf-8", newline="") as handle:
            for row in csv.reader(handle):
                if len(row) == 2:
                    yield "i18n/" + path.name, row[1]
    for path in sorted((folder / "wiki").glob("*.json")):
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except ValueError:
            continue
        yield "wiki/" + path.name, json.dumps(data, ensure_ascii=False)


def submit(folders: list[Path]) -> dict:
    result: dict[str, dict] = {}
    seen_ids: dict[str, str] = {}
    blocks: dict[int, str] = {}
    for folder in folders:
        errors = check.check_addon(folder)
        info = {"errors": errors, "review": None}
        result[str(folder)] = info
        if errors:
            continue
        manifest = json.loads((folder / "addon.json").read_text(encoding="utf-8"))
        errors.extend(licence_errors(manifest))
        reported = set()
        for name, text in texts_of(folder):
            if PAYMENT.search(text) and name not in reported:
                reported.add(name)
                errors.append("%s: a price or a payment link (no trade in the marketplace)" % name)
        if manifest["id"] in seen_ids:
            errors.append("id %s is also used by %s" % (manifest["id"], seen_ids[manifest["id"]]))
        seen_ids[manifest["id"]] = str(folder)
        for block in manifest.get("vnum_blocks", []):
            if block in blocks:
                errors.append("vnum block %d is also used by %s" % (block, blocks[block]))
            blocks[block] = manifest["id"]
        top = max((LEVELS.index(check.PERMISSIONS[p]) for p in manifest["permissions"] if p in check.PERMISSIONS), default=0)
        info["review"] = {"level": LEVELS[top], "who": REVIEW[LEVELS[top]]}
    return result


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folders", nargs="+")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    result = submit([Path(f) for f in args.folders])
    if args.json:
        print(json.dumps(result, indent=2, ensure_ascii=False))
    else:
        for folder, info in result.items():
            state = "refused (%d)" % len(info["errors"]) if info["errors"] else "accepted, review: " + info["review"]["who"]
            print("%s: %s" % (folder, state))
            for line in info["errors"]:
                print("  " + line)
    return 1 if any(i["errors"] for i in result.values()) else 0


if __name__ == "__main__":
    sys.exit(main())
