#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Settings of an addon (panel/settings.json; docs/manifest.md).

The addon only ships a schema, a panel draws the page and the game reads the values from state.json
("settings" of the addon's entry). The limits are enforced here, in the code both a panel and the core's
tools use, never by the page alone:

    {"settings": [{"key": "count", "type": "int", "default": 1, "min": 1, "max": 5, "text": "addon.hello.setting.count"}]}

Types: bool (default true or false), int (min, max), range (like int, numbers with decimals), enum (options: a list
of strings). `key` is [a-z][a-z0-9_]{0,31}, `text` the i18n key of the label. Values come as strings from a form
or as JSON values; validate() returns the cleaned values and the errors, and a refused value changes nothing.

    settings.py check <settings.json>
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

KEY = re.compile(r"^[a-z][a-z0-9_]{0,31}$")
TYPES = ("bool", "int", "range", "enum")
MAX_SETTINGS = 32


def load_schema(path: Path) -> list[dict]:
    """The checked list of settings; ValueError names what is wrong."""
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        raise ValueError("%s: %s" % (path, exc))
    items = data.get("settings") if isinstance(data, dict) else None
    if not isinstance(items, list) or not items or len(items) > MAX_SETTINGS:
        raise ValueError("settings: a list of 1 to %d entries is needed" % MAX_SETTINGS)
    seen = set()
    for n, item in enumerate(items, 1):
        where = "settings[%d]" % n
        if not isinstance(item, dict):
            raise ValueError("%s: not an object" % where)
        key, kind = item.get("key"), item.get("type")
        if not isinstance(key, str) or not KEY.match(key) or key in seen:
            raise ValueError("%s: key missing, malformed or twice" % where)
        seen.add(key)
        if kind not in TYPES:
            raise ValueError("%s: type must be one of %s" % (where, ", ".join(TYPES)))
        if not isinstance(item.get("text"), str) or not item["text"]:
            raise ValueError("%s: text (the i18n key of the label) is missing" % where)
        if kind in ("int", "range"):
            for bound in ("min", "max"):
                if not isinstance(item.get(bound), (int, float)) or isinstance(item.get(bound), bool):
                    raise ValueError("%s: %s needs min and max" % (where, kind))
            if item["min"] > item["max"]:
                raise ValueError("%s: min is above max" % where)
        if kind == "enum":
            options = item.get("options")
            if not isinstance(options, list) or not options or not all(isinstance(o, str) and o for o in options):
                raise ValueError("%s: enum needs options" % where)
        if "default" not in item:
            raise ValueError("%s: default is missing" % where)
        clean, errors = _value(item, item["default"])
        if errors:
            raise ValueError("%s: the default is invalid: %s" % (where, errors))
    return items


def _value(item: dict, raw):
    kind = item["type"]
    try:
        if kind == "bool":
            if isinstance(raw, bool):
                return raw, ""
            if str(raw).lower() in ("1", "true", "on", "yes"):
                return True, ""
            if str(raw).lower() in ("0", "false", "off", "no", ""):
                return False, ""
            return None, "not a yes or no"
        if kind == "int":
            if isinstance(raw, float) and raw != int(raw):
                return None, "not a whole number"
            value = int(raw)
        elif kind == "range":
            value = float(raw)
        else:
            if raw not in item["options"]:
                return None, "not one of the options"
            return raw, ""
    except (TypeError, ValueError):
        return None, "not a number"
    if not item["min"] <= value <= item["max"]:
        return None, "outside %s to %s" % (item["min"], item["max"])
    return value, ""


def validate(schema: list[dict], values: dict) -> tuple[dict, dict]:
    """(clean values for every setting, {key: error}); a key that is not in the schema is an error."""
    clean, errors = {}, {}
    known = {item["key"] for item in schema}
    for key in values:
        if key not in known:
            errors[key] = "unknown setting"
    for item in schema:
        key = item["key"]
        if key not in values:
            clean[key] = item["default"]
            continue
        value, why = _value(item, values[key])
        if why:
            errors[key] = why
        else:
            clean[key] = value
    return clean, errors


def main(argv=None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    if len(args) != 2 or args[0] != "check":
        print(__doc__)
        return 2
    try:
        load_schema(Path(args[1]))
    except ValueError as exc:
        print(exc)
        return 1
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
