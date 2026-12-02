#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The generated tables of the documentation match spec/ (tools/gen_docs.py --check), and every right that spec/events.tsv
names is in spec/rights.tsv.

    python3 tests/python/test_docs.py
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
failures = []
run = subprocess.run([sys.executable, str(ROOT / "tools" / "gen_docs.py"), "--check"], capture_output=True, text=True)
if run.returncode:
    failures.append(run.stdout.strip())
rights = {l.split("\t")[0] for l in (ROOT / "spec" / "rights.tsv").read_text(encoding="utf-8").splitlines() if l and not l.startswith(("#", "right\t"))}
for line in (ROOT / "spec" / "events.tsv").read_text(encoding="utf-8").splitlines():
    if line and not line.startswith(("#", "event\t")):
        right = line.split("\t")[4]
        if right not in rights:
            failures.append("event right %s is not in rights.tsv" % right)
for text in failures:
    print("FAIL:", text)
print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
