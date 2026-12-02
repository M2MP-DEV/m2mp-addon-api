#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""resolve.py gives the expected result for every case in spec/resolve_cases.json (the C++ core passes the same file),
and the same result for the reversed input; the host systems file is read as the schema says.

    python3 tests/python/test_resolve.py
"""
import json
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import resolve  # noqa: E402


def reversed_input(data: dict) -> dict:
    return {
        "api_level": data["api_level"], "core": dict(reversed(list(data["core"].items()))),
        "state": {**data["state"], "addons": dict(reversed(list(data["state"]["addons"].items())))},
        "manifests": dict(reversed(list(data["manifests"].items()))),
    }


def run(data: dict) -> dict:
    return resolve.resolve(data["state"], data["manifests"], data["api_level"], data["core"])


def host_systems_checks() -> int:
    failures = 0
    folder = Path(tempfile.mkdtemp(prefix="hostsystems-"))

    def check(ok, what):
        nonlocal failures
        print("%-60s %s" % (what, "ok" if ok else "FAILED"))
        failures += not ok

    good = folder / "good.json"
    good.write_text(json.dumps({"format": 1, "systems": {"core.a": "1.2.0", "core.b": "1", "other": "1.0.0"}}), encoding="utf-8")
    check(resolve.load_host_systems(good) == {"core.a": "1.2.0"}, "only well formed systems are taken")
    check(resolve.load_host_systems(None) == {}, "no file, no systems")
    bad = folder / "bad.json"
    bad.write_text(json.dumps({"format": 2, "systems": {}}), encoding="utf-8")
    try:
        resolve.load_host_systems(bad)
        check(False, "another format is an error")
    except ValueError:
        check(True, "another format is an error")
    return failures


def main() -> int:
    failures = host_systems_checks()
    for case in json.loads((ROOT / "spec" / "resolve_cases.json").read_text(encoding="utf-8")):
        result = run(case["input"])
        codes = {i: reason.split(":", 1)[0] for i, reason in result["rejected"].items()}
        ok = result["order"] == case["expect"]["order"] and codes == case["expect"]["rejected"]
        stable = run(reversed_input(case["input"])) == result
        print("%-60s %s" % (case["name"], "ok" if ok and stable else "FAILED: %s %s%s" % (result["order"], codes, "" if stable else " (input order matters)")))
        failures += not (ok and stable)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
