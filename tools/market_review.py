#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The checks of the marketplace on the reviewers' machine (the hosted marketplace, step "review").

    market_review.py local <package>... [--workdir DIR] [--keys FILE] [--json]
    market_review.py run --service URL --email ADDRESS [--password-env NAME] [--totp CODE] [--workdir DIR] [--keys FILE]

`local` checks packages without a network. `run` signs in as a reviewer, fetches the queue of the quarantine, checks every
package the same way and uploads the report. The service never unpacks anything; this tool does, in an empty folder,
after the limits against decompression bombs: number of files, size of one file, sum of all sizes and the ratio between
unpacked and stored size. A package over a limit is rejected without being unpacked.
"""
from __future__ import annotations

import argparse
import getpass
import hashlib
import http.cookiejar
import json
import os
import re
import shutil
import sys
import tempfile
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check  # noqa: E402
import index  # noqa: E402
import pack  # noqa: E402
import submit  # noqa: E402

MAX_FILES = 2000
MAX_FILE = 50 * 1024 * 1024
MAX_TOTAL = 200 * 1024 * 1024
MAX_RATIO = 200          # unpacked / stored, for files over 1 MiB (small files compress well and are harmless)
RATIO_FROM = 1 << 20
MAX_PACKAGE = 50 * 1024 * 1024
LEVELS = ("low", "mid", "high")


def limit_errors(reader, package_size: int) -> list[str]:
    """The limits, tested on the table of contents alone: nothing is decompressed yet."""
    errors = []
    entries = reader.entries
    if len(entries) > MAX_FILES:
        errors.append("%d files (limit %d)" % (len(entries), MAX_FILES))
    total = 0
    for entry in entries:
        path, offset, stored, raw = entry[0], entry[2], entry[3], entry[4]
        total += raw
        if raw > MAX_FILE:
            errors.append("%s is %d bytes unpacked (limit %d)" % (path, raw, MAX_FILE))
        if raw >= RATIO_FROM and raw > MAX_RATIO * max(stored, 1):
            errors.append("%s unpacks to %d times its stored size (limit %d)" % (path, raw // max(stored, 1), MAX_RATIO))
        if offset + stored > package_size:
            errors.append("%s lies outside the package" % path)
    if total > MAX_TOTAL:
        errors.append("%d bytes unpacked in total (limit %d)" % (total, MAX_TOTAL))
    return errors


def safe_path(path: str, addon_id: str) -> bool:
    parts = path.split("/")
    return (path.startswith("addon/%s/" % addon_id) and "\\" not in path and not path.startswith("/")
            and all(p not in ("", ".", "..") and ":" not in p for p in parts))


def extract(reader, addon_id: str, destination: Path) -> Path:
    for entry in reader.entries:
        if not safe_path(entry[0], addon_id):
            raise ValueError("%s is not a path inside addon/%s/" % (entry[0], addon_id))
    destination.mkdir(parents=True, exist_ok=True)
    root = destination.resolve()
    prefix = "addon/%s/" % addon_id
    for entry in reader.entries:
        rel = entry[0][len(prefix):]
        if rel == "license":   # the container lower-cases every path; this one name is upper case in the layout
            rel = "LICENSE"
        target = destination / "addon" / addon_id / rel
        if not str(target.resolve()).startswith(str(root) + os.sep):
            raise ValueError("%s leaves the folder" % entry[0])
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(reader.read(entry))
    return destination / "addon" / addon_id


def review_package(package: Path, workdir: Path, keys: str | None = None) -> dict:
    """The report of one package: {passed, hash, errors, warnings, manifest, level, text}."""
    data_hash = hashlib.sha256(package.read_bytes()).hexdigest()
    report = {"passed": False, "hash": data_hash, "errors": [], "manifest": {}, "level": ""}

    def done() -> dict:
        report["passed"] = not report["errors"]
        lines = ["file: %s" % package.name, "sha256: %s" % data_hash, "level of the human review: %s" % (report["level"] or "unknown")]
        lines += ["ERROR: %s" % e for e in report["errors"]] or ["all automatic checks passed"]
        report["text"] = "\n".join(lines)
        return report

    match = pack.NAME.match(package.name)
    if not match:
        report["errors"].append("the name must be <id>-<version>.m2addon")
        return done()
    addon_id, version = match.groups()
    if package.stat().st_size > MAX_PACKAGE:
        report["errors"].append("the package is larger than %d bytes" % MAX_PACKAGE)
        return done()
    m2pk = pack.container()
    try:
        reader = m2pk.Pack(str(package), m2pk.load_trusted(keys) if keys else {}, require_sig=bool(keys), allow_unsigned=not keys)
    except Exception as exc:
        report["errors"].append("the package cannot be read: %s" % exc)
        return done()
    limits = limit_errors(reader, package.stat().st_size)
    if limits:
        report["errors"] += ["limit: " + e for e in limits]
        return done()
    report["errors"] += pack.verify(package, keys, not keys)
    if report["errors"]:
        return done()
    folder_root = Path(tempfile.mkdtemp(prefix="review-", dir=str(workdir)))
    try:
        folder = extract(reader, addon_id, folder_root)
        result = submit.submit([folder])[str(folder)]
        report["errors"] += result["errors"]
        manifest = json.loads((folder / "addon.json").read_text(encoding="utf-8"))
        title, summary = index.english_texts(reader, addon_id, manifest)
        if result["review"]:
            report["level"] = result["review"]["level"]
        report["manifest"] = {"api": str(manifest.get("api", "")), "permissions": manifest.get("permissions", []), "title": title, "summary": summary,
                              "highest_right": report["level"], "version": version}
    except Exception as exc:
        report["errors"].append("the package could not be checked: %s" % exc)
    finally:
        shutil.rmtree(folder_root, ignore_errors=True)
    return done()


# ---- the service ----------------------------------------------------------------------------------------------------

class Service:
    def __init__(self, base: str):
        self.base = base.rstrip("/")
        self.opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))

    def call(self, method: str, path: str, body: dict | None = None, raw: bool = False):
        data = None if body is None else json.dumps(body).encode()
        request = urllib.request.Request(self.base + path, data=data, method=method, headers={"Content-Type": "application/json"})
        try:
            with self.opener.open(request, timeout=60) as response:
                payload = response.read()
        except urllib.error.HTTPError as error:
            payload = error.read()
            try:
                raise RuntimeError("%s %s: %s" % (method, path, json.loads(payload).get("error", error.code)))
            except ValueError:
                raise RuntimeError("%s %s: HTTP %d" % (method, path, error.code))
        return payload if raw else json.loads(payload or b"{}")

    def sign_in(self, email: str, password: str, totp: str) -> None:
        self.call("POST", "/account/login", {"email": email, "password": password})
        self.call("POST", "/account/totp/verify", {"code": totp})


def run(service: Service, workdir: Path, keys: str | None) -> list[dict]:
    outcomes = []
    for item in service.call("GET", "/staff/uploads")["uploads"]:
        base = "/staff/uploads/%s/%s" % (item["id"], item["version"])
        package = workdir / ("%s-%s.m2addon" % (item["id"], item["version"]))
        package.write_bytes(service.call("GET", base + "/package", raw=True))
        report = review_package(package, workdir, keys)
        if report["hash"] != item["hash"]:
            report = {**report, "passed": False, "text": "the package differs from the hash of the upload", "manifest": {}}
        service.call("POST", base + "/report", {"passed": report["passed"], "text": report["text"], "hash": item["hash"], "manifest": report["manifest"]})
        outcomes.append({"id": item["id"], "version": item["version"], "passed": report["passed"]})
        package.unlink()
    return outcomes


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    s = sub.add_parser("local")
    s.add_argument("packages", nargs="+")
    s.add_argument("--json", action="store_true")
    r = sub.add_parser("run")
    r.add_argument("--service", required=True)
    r.add_argument("--email", required=True)
    r.add_argument("--password-env", help="name of the environment variable that holds the password (else it is asked)")
    r.add_argument("--totp")
    for p in (s, r):
        p.add_argument("--workdir")
        p.add_argument("--keys", help="public keys of the developers; without it unsigned packages are accepted for the check")
    args = parser.parse_args(argv)
    workdir = Path(args.workdir or tempfile.mkdtemp(prefix="market-review-"))
    workdir.mkdir(parents=True, exist_ok=True)
    if args.command == "local":
        failed = 0
        for name in args.packages:
            report = review_package(Path(name), workdir, args.keys)
            failed += 0 if report["passed"] else 1
            print(json.dumps(report, indent=2) if args.json else "%s: %s\n%s" % (name, "ok" if report["passed"] else "REFUSED", report["text"]))
        return 1 if failed else 0
    password = os.environ.get(args.password_env or "") or getpass.getpass("password: ")
    service = Service(args.service)
    service.sign_in(args.email, password, args.totp or input("code of the second factor: "))
    for outcome in run(service, workdir, args.keys):
        print("%s %s: %s" % (outcome["id"], outcome["version"], "checked" if outcome["passed"] else "rejected"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
