#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""resolve.plan_install gives the expected plan or refusal for every case in spec/plan_cases.json, and the same for the
reversed order of the candidates.

    python3 tests/python/test_plan.py
"""
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import resolve  # noqa: E402


def run(data):
    wanted = []
    for item in data["wanted"]:
        wanted.append(item.split("@") if "@" in item else item)
    installed = {i: dict(m, id=i) for i, m in data["installed"].items()}
    return resolve.plan_install(data["state"], installed, data["candidates"], wanted, data["api_level"], data["core"])


failures = 0
for case in json.loads((ROOT / "spec" / "plan_cases.json").read_text(encoding="utf-8")):
    result = run(case["input"])
    expect = case["expect"]
    if expect["ok"]:
        ok = result.get("ok") and [[p["id"], p["version"], p["action"]] for p in result["plan"]] == expect["plan"]
    else:
        ok = not result.get("ok") and result["reason"].split(":", 1)[0] == expect["code"]
    reversed_input = dict(case["input"], candidates={k: list(reversed(v)) for k, v in reversed(list(case["input"]["candidates"].items()))})
    stable = run(reversed_input) == result
    print("%-60s %s" % (case["name"], "ok" if ok and stable else "FAILED: %s%s" % (result, "" if stable else " (candidate order matters)")))
    failures += not (ok and stable)
sys.exit(1 if failures else 0)
