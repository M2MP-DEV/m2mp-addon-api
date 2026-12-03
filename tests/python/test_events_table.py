#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The event table of the core (core/src/events.cpp) names the same events, kinds and fields as spec/events.tsv.

    python3 tests/python/test_events_table.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "core" / "src" / "events.cpp").read_text(encoding="utf-8")
code = {m.group(1): (m.group(2).lower(), m.group(3)) for m in re.finditer(r'\{"([a-z_]+)", EventKind::(Notify|Veto), "([a-z_,]*)", "[a-z_,]*", (?:true|false)\}', source)}
sent = {m.group(1): m.group(2) == "true" for m in re.finditer(r'\{"([a-z_]+)", EventKind::[A-Za-z]+, "[a-z_,]*", "[a-z_,]*", (true|false)\}', source)}
spec = {}
planned = {}
for line in (ROOT / "spec" / "events.tsv").read_text(encoding="utf-8").splitlines():
    if line and not line.startswith(("#", "event\t")):
        cells = line.split("\t")
        spec[cells[0]] = (cells[1], cells[2])
        planned[cells[0]] = cells[-1] == "planned"
failures = []
if code != spec:
    failures.append("differs: only in code %s, only in spec %s, different %s" % (
        sorted(set(code) - set(spec)), sorted(set(spec) - set(code)), sorted(k for k in code if k in spec and code[k] != spec[k])))
wrong = sorted(n for n in code if n in planned and sent.get(n) == planned[n])
if wrong:
    failures.append("sent in code and status in spec disagree: %s" % wrong)
for text in failures:
    print("FAIL:", text)
print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
