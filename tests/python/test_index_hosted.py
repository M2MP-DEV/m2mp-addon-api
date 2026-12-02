#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The header of an index of a hosted marketplace: serial, validity, key rollover, and the per-version fields a panel needs.

    python3 tests/python/test_index_hosted.py     (needs PyNaCl and zstandard; without them the test is skipped)
"""
import json
import shutil
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
try:
    import nacl.signing  # noqa: F401
    import zstandard  # noqa: F401
except ImportError:
    print("skipped: PyNaCl and zstandard are not installed (see tools/m2pk.py)")
    sys.exit(0)
import index  # noqa: E402
import pack  # noqa: E402

HELLO = ROOT / "examples" / "hello"
failures = []


def check(ok, what):
    if not ok:
        failures.append(what)
        print("FAIL:", what)


work = Path(tempfile.mkdtemp(prefix="indexhosted-"))
try:
    m2pk = pack.container()
    for name in ("dev", "market", "next"):
        m2pk.keygen(str(work / (name + ".sec")), str(work / (name + ".pub")))
    package = pack.build(HELLO, work / "pkg", str(work / "dev.sec"))
    keys = str(work / "market.pub")
    now = int(time.time())

    def build(name, **kw):
        path = work / name / "index.json"
        path.parent.mkdir(exist_ok=True)
        index.build(package.parent, path, str(work / "market.sec"), "stable", [], [], **kw)
        return path

    first = build("a", serial=5, now=now)
    document, signer, errors = index.verify_signed(first, keys, fresh=True)
    check(document is not None and not errors, "a fresh index with a header is accepted")
    check(document["serial"] == 5 and document["expires"] - document["issued_at"] == 7 * 86400, "the header holds serial and seven days")
    entry = document["packages"][0]
    check(entry["restart"] == "server" and entry["group"] == "" and entry["requires"] == [] and entry["title"] == "Hello Addon"
          and entry["summary"].startswith("The Hello Addon"), "the version carries requires, restart, title and summary")

    check(index.verify(first, keys, last_serial=6, fresh=True)[1] != [], "a smaller serial than the last one seen is refused")
    check(index.verify(first, keys, last_serial=5, fresh=True)[1] == [], "the same serial is the same index")
    check(index.verify(first, keys, now=now + 8 * 86400, fresh=True)[1] != [], "an expired index is refused")
    check(index.verify(first, keys, now=now - 3600, fresh=True)[1] != [], "an index dated in the future is refused")
    plain = build("b")
    check(index.verify(plain, keys)[1] == [], "an old index without a header is accepted by default")
    check(index.verify(plain, keys, fresh=True)[1] != [], "a panel of a hosted marketplace requires the header")
    try:
        build("c", serial=1, valid_days=8)
        check(False, "more than seven days are refused when building")
    except ValueError:
        pass
    other = work / "other.pub"
    m2pk.keygen(str(work / "other.sec"), str(other))
    check(index.verify(first, str(other), fresh=True)[1] != [], "an index signed by a key that is not in the ring is refused")

    # key rollover
    market_hex = m2pk.read_key_lines(str(work / "market.pub"))[0].hex()
    next_hex = m2pk.read_key_lines(str(work / "next.pub"))[0].hex()
    announce = build("d", serial=6, now=now, next_key=str(work / "next.pub"))
    document, signer, errors = index.verify_signed(announce, keys, fresh=True)
    ring, errors = index.rollover([market_hex], document, signer)
    check(not errors and set(ring) == {market_hex, next_hex}, "next_key adds the announced key to the ring")
    third = m2pk.read_key_lines(str(other))[0].hex()
    ring3, errors = index.rollover([market_hex, next_hex], {"next_key": third}, m2pk.key_id(bytes.fromhex(market_hex)).hex())
    check(errors and ring3 == [market_hex, next_hex], "a ring of three keys is refused")
    old_id = m2pk.key_id(bytes.fromhex(market_hex)).hex()
    new_id = m2pk.key_id(bytes.fromhex(next_hex)).hex()
    ring4, errors = index.rollover([market_hex, next_hex], {"retire_key": old_id}, new_id)
    check(not errors and ring4 == [next_hex], "retire_key drops the old key when the new one signed")
    check(index.rollover([market_hex, next_hex], {"retire_key": new_id}, new_id)[1], "an index cannot retire its own signer")
    check(index.rollover([market_hex], {"next_key": next_hex}, "00" * 8)[1], "a signer outside the ring cannot announce a key")
    check(index.rollover([market_hex], {"next_key": "zz"}, old_id)[1], "a malformed next_key is refused")
finally:
    shutil.rmtree(work, ignore_errors=True)
print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
