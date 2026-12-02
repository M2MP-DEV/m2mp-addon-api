#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Step C5: the schema of panel/settings.json and the limits enforced on the values.

    python3 tests/python/test_settings.py
"""
import json
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import settings as S  # noqa: E402

failures = []


def check(ok, what):
    if not ok:
        failures.append(what)
        print("FAIL:", what)


def schema_of(items):
    path = Path(tempfile.mkdtemp(prefix="settings-")) / "settings.json"
    path.write_text(json.dumps({"settings": items}), encoding="utf-8")
    return path


schema = S.load_schema(ROOT / "examples" / "hello" / "panel" / "settings.json")
check([s["key"] for s in schema] == ["enabled", "count"], "the example schema loads")
clean, errors = S.validate(schema, {})
check(clean == {"enabled": True, "count": 1} and not errors, "defaults fill the missing values")
clean, errors = S.validate(schema, {"enabled": "0", "count": "3"})
check(clean == {"enabled": False, "count": 3} and not errors, "form strings are read")
for bad, what in (({"count": "6"}, "above max"), ({"count": "0"}, "below min"), ({"count": "x"}, "not a number"),
                  ({"count": 2.5}, "not whole"), ({"enabled": "maybe"}, "not a bool"), ({"nope": 1}, "unknown key")):
    clean, errors = S.validate(schema, bad)
    check(len(errors) == 1, "refused: " + what)
enum = [{"key": "mode", "type": "enum", "options": ["a", "b"], "default": "a", "text": "t"},
        {"key": "rate", "type": "range", "min": 0.5, "max": 2, "default": 1, "text": "t2"}]
clean, errors = S.validate(enum, {"mode": "b", "rate": "1.5"})
check(clean == {"mode": "b", "rate": 1.5} and not errors, "enum and range")
check(S.validate(enum, {"mode": "c"})[1] and S.validate(enum, {"rate": "3"})[1], "enum and range limits")
for items, what in (([], "empty list"), ([{"key": "A", "type": "bool", "default": True, "text": "t"}], "bad key"),
                    ([{"key": "a", "type": "int", "default": 1, "text": "t"}], "int without limits"),
                    ([{"key": "a", "type": "int", "min": 1, "max": 2, "default": 5, "text": "t"}], "default outside"),
                    ([{"key": "a", "type": "bool", "default": True, "text": "t"}] * 2, "key twice"),
                    ([{"key": "a", "type": "enum", "options": [], "default": "x", "text": "t"}], "enum without options"),
                    ([{"key": "a", "type": "bool", "default": True}], "no label")):
    try:
        S.load_schema(schema_of(items))
        check(False, "schema refused: " + what)
    except ValueError:
        pass
print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
