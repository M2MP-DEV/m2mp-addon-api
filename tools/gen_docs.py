#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fills the generated tables of the documentation from spec/.

    gen_docs.py           rewrite the tables between the BEGIN and END marks
    gen_docs.py --check   exit 1 when a file differs from what the tables would give

The marks are `<!-- BEGIN rights -->` and `<!-- END rights -->` in docs/rights.md, and `events` in docs/events.md.
"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def rows(path: Path) -> list[list[str]]:
    out = []
    header_seen = False
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        cells = line.split("\t")
        if not header_seen:
            header_seen = True
            continue
        out.append(cells)
    return out


def table(head: list[str], body: list[list[str]]) -> str:
    lines = ["| " + " | ".join(head) + " |", "|" + "|".join("---" for _ in head) + "|"]
    for cells in body:
        lines.append("| " + " | ".join(c if c else "-" for c in cells) + " |")
    return "\n".join(lines)


def rights_table() -> str:
    return table(["Right", "Review level"], [["`%s`" % r[0], r[1]] for r in rows(ROOT / "spec" / "rights.tsv")])


def events_table() -> str:
    body = [["`%s`" % r[0], r[1], r[2].replace(",", ", "), r[3], "`%s`" % r[4], r[5]] for r in rows(ROOT / "spec" / "events.tsv")]
    return table(["Event", "Kind", "Fields", "Changeable", "Right", "Status"], body)


TARGETS = (("docs/rights.md", "rights", rights_table), ("docs/events.md", "events", events_table))


def fill(text: str, name: str, content: str) -> str:
    begin, end = "<!-- BEGIN %s -->" % name, "<!-- END %s -->" % name
    i, j = text.index(begin) + len(begin), text.index(end)
    return text[:i] + "\n" + content + "\n" + text[j:]


def main(argv=None) -> int:
    check = "--check" in (argv if argv is not None else sys.argv[1:])
    bad = 0
    for rel, name, build in TARGETS:
        path = ROOT / rel
        old = path.read_text(encoding="utf-8")
        new = fill(old, name, build())
        if new != old:
            if check:
                print("%s is not up to date; run tools/gen_docs.py" % rel)
                bad = 1
            else:
                path.write_text(new, encoding="utf-8")
                print("wrote " + rel)
    return bad


if __name__ == "__main__":
    sys.exit(main())
