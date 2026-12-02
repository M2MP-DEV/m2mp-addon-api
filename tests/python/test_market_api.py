#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""spec/market-api.yaml against spec/market_cases.json: every case names a path, a method and a status the specification
has, its query parameters, headers, request and response bodies agree with the specification (or, for the negative
cases, do not). A service and a panel share these cases.

    python3 tests/python/test_market_api.py     (needs PyYAML; without it the test is skipped)
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
try:
    import yaml
except ImportError:
    print("skipped: PyYAML is not installed")
    sys.exit(0)
import check  # noqa: E402

spec = yaml.safe_load((ROOT / "spec" / "market-api.yaml").read_text(encoding="utf-8"))
failures = []


def find_path(path):
    for template, item in spec["paths"].items():
        pattern = "^" + re.sub(r"\{[a-z]+\}", "[^/]+", template) + "$"
        if re.match(pattern, path):
            return item
    return None


def schema_of(content):
    return content["content"]["application/json"]["schema"] if content and "content" in content and "application/json" in content["content"] else None


def problems(case):
    out = []
    item = find_path(case["path"])
    if item is None or case["method"].lower() not in item:
        return ["no such operation"]
    op = item[case["method"].lower()]
    if case["status"] not in op["responses"]:
        out.append("status %s is not specified" % case["status"])
    params = op.get("parameters", [])
    known = {p["name"] for p in params if p["in"] == "query"}
    for name in case.get("query", {}):
        if name not in known:
            out.append("unknown query parameter " + name)
    for name, value in case.get("query", {}).items():
        for p in params:
            if p["name"] == name and p["schema"].get("type") == "integer" and not str(value).isdigit():
                out.append("parameter %s is not a number" % name)
            if p["name"] == name and "enum" in p["schema"] and value not in p["schema"]["enum"]:
                out.append("parameter %s is not one of the allowed values" % name)
    required = {p["name"] for p in params if p["in"] == "header" and p.get("required")}
    if required - set(case.get("headers", [])):
        out.append("missing headers: " + ", ".join(sorted(required - set(case.get("headers", [])))))
    if "request_body" in case:
        schema = schema_of(op.get("requestBody"))
        if schema is None:
            out.append("the operation takes no body")
        else:
            check.validate(case["request_body"], schema, spec, "request", out)
    if "response_body" in case:
        schema = schema_of(op["responses"].get(case["status"]))
        if schema is None:
            out.append("the response has no body in the specification")
        else:
            check.validate(case["response_body"], schema, spec, "response", out)
    return out


for case in json.loads((ROOT / "spec" / "market_cases.json").read_text(encoding="utf-8")):
    found = problems(case)
    ok = (not found) == case["valid"]
    print("%-60s %s" % (case["name"], "ok" if ok else "FAILED: %s" % found))
    if not ok:
        failures.append(case["name"])
sys.exit(1 if failures else 0)
