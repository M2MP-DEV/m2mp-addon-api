#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Release on the signing machine (the hosted marketplace, step "release").

    market_release.py candidates --service URL --email ADDRESS --out DIR [--password-env NAME] [--totp CODE]
    market_release.py build <package folder> <index file> --key SECRET (--service URL | --serial N) [--valid-days N] [--ban-package ID:VERSION:REASON]
    market_release.py push <index file> --service URL
    market_release.py status --service URL
    market_release.py due --service URL [--days N]

`candidates` downloads the packages that passed the automatic check, for the human review. The packages a reviewer approves are
copied into one folder; `build` makes the signed index of exactly that folder with the next serial and `push` hands it to the
service, which accepts it only when the signature is one of its ring and the serial is higher than the last. The secret key
never leaves this machine. An index is valid for seven days at most, so `due` (exit code 1) reminds the operator to sign a new
one at the latest after three days, also when nothing new was approved. Nothing here signs by itself.
"""
from __future__ import annotations

import argparse
import getpass
import hashlib
import json
import os
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import index  # noqa: E402
import market_review  # noqa: E402

REISSUE_AFTER = 3 * 86400


def fetch(base: str, path: str, method: str = "GET", data: bytes | None = None, headers: dict | None = None) -> tuple[int, bytes, dict]:
    request = urllib.request.Request(base.rstrip("/") + path, data=data, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            return response.status, response.read(), dict(response.headers)
    except urllib.error.HTTPError as error:
        return error.code, error.read(), dict(error.headers)


def current_index(base: str) -> dict | None:
    status, body, _ = fetch(base, "/v1/index")
    if status == 404:
        return None
    if status != 200:
        raise RuntimeError("GET /v1/index: HTTP %d" % status)
    return json.loads(body)


def next_serial(base: str) -> int:
    document = current_index(base)
    return (document["serial"] if document else 0) + 1


def push(base: str, index_file: Path) -> dict:
    signature = index.signature_path(index_file).read_text(encoding="ascii").strip()
    status, body, _ = fetch(base, "/release/index", "PUT", index_file.read_bytes(), {"M2A-Index-Signature": signature, "Content-Type": "application/json"})
    answer = json.loads(body or b"{}")
    if status != 200:
        raise RuntimeError("the service refused the index: %s %s" % (answer.get("error", status), "; ".join(answer.get("problems", []))))
    return answer


def candidates(service: market_review.Service, out: Path) -> list[dict]:
    out.mkdir(parents=True, exist_ok=True)
    found = []
    for item in service.call("GET", "/staff/uploads/checked")["uploads"]:
        target = out / ("%s-%s.m2addon" % (item["id"], item["version"]))
        data = service.call("GET", "/staff/uploads/%s/%s/package" % (item["id"], item["version"]), raw=True)
        if hashlib.sha256(data).hexdigest() != item["hash"]:
            raise RuntimeError("%s differs from its hash" % target.name)
        target.write_bytes(data)
        target.with_suffix(".report.txt").write_text("level: %s\nsource: %s\n\n%s\n" % (item["level"], item["source_link"], item["report"]), encoding="utf-8")
        found.append(item)
    return found


def due(base: str, days: float) -> tuple[bool, str]:
    document = current_index(base)
    if document is None:
        return True, "no index is published yet"
    age = time.time() - document["issued_at"]
    left = document["expires"] - time.time()
    if left <= 0:
        return True, "the index has EXPIRED (serial %d)" % document["serial"]
    if age >= days * 86400:
        return True, "sign a new index: serial %d is %.1f days old, it expires in %.1f days" % (document["serial"], age / 86400, left / 86400)
    return False, "serial %d, issued %.1f days ago, valid for %.1f more days" % (document["serial"], age / 86400, left / 86400)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    c = sub.add_parser("candidates")
    c.add_argument("--service", required=True)
    c.add_argument("--email", required=True)
    c.add_argument("--out", required=True)
    c.add_argument("--password-env")
    c.add_argument("--totp")
    b = sub.add_parser("build")
    b.add_argument("folder")
    b.add_argument("index")
    b.add_argument("--key", required=True)
    b.add_argument("--service")
    b.add_argument("--serial", type=int)
    b.add_argument("--valid-days", type=int, default=7)
    b.add_argument("--next-key")
    b.add_argument("--retire-key")
    b.add_argument("--ban-package", action="append", default=[])
    b.add_argument("--ban-key", action="append", default=[])
    p = sub.add_parser("push")
    p.add_argument("index")
    p.add_argument("--service", required=True)
    for name in ("status", "due"):
        s = sub.add_parser(name)
        s.add_argument("--service", required=True)
        if name == "due":
            s.add_argument("--days", type=float, default=REISSUE_AFTER / 86400)
    args = parser.parse_args(argv)
    if args.command == "candidates":
        password = os.environ.get(args.password_env or "") or getpass.getpass("password: ")
        service = market_review.Service(args.service)
        service.sign_in(args.email, password, args.totp or input("code of the second factor: "))
        for item in candidates(service, Path(args.out)):
            print("%s %s (level %s)" % (item["id"], item["version"], item["level"]))
        return 0
    if args.command == "build":
        if (args.serial is None) == (args.service is None):
            parser.error("give exactly one of --serial and --service (the serial is the one after the published index)")
        serial = args.serial if args.serial is not None else next_serial(args.service)
        document = index.build(Path(args.folder), Path(args.index), args.key, "stable", args.ban_package, args.ban_key, serial, args.valid_days,
                               args.next_key, args.retire_key)
        print("serial %d, %d package(s), valid until %s" % (serial, len(document["packages"]), time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime(document["expires"]))))
        return 0
    if args.command == "push":
        answer = push(args.service, Path(args.index))
        print("published serial %d with %d package(s)" % (answer["serial"], answer["packages"]))
        return 0
    late, message = due(args.service, getattr(args, "days", REISSUE_AFTER / 86400))
    print(message)
    return 1 if (late and args.command == "due") else 0


if __name__ == "__main__":
    sys.exit(main())
