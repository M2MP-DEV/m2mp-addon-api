#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Step E1: an index with a wrong signature, a banned package or a banned key is refused.

    python3 tests/python/test_index.py     (needs PyNaCl and zstandard; without them the test is skipped)
"""
import json
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
try:
    import nacl.signing  # noqa: F401
    import zstandard  # noqa: F401
except ImportError:
    print("skipped: PyNaCl and zstandard are not installed (see tools/pack/v2/m2pk.py)")
    sys.exit(0)
import index  # noqa: E402
import pack  # noqa: E402

HELLO = ROOT / "examples" / "hello"


def main() -> int:
    work = Path(tempfile.mkdtemp(prefix="addonindex-"))
    results = []

    def case(name, ok):
        results.append(ok)
        print("%-50s %s" % (name, "ok" if ok else "FAILED"))

    try:
        m2pk = pack.container()
        for name in ("dev", "market", "other"):
            m2pk.keygen(str(work / (name + ".sec")), str(work / (name + ".pub")))
        package = pack.build(HELLO, work / "pkg", str(work / "dev.sec"))
        listing = work / "index.json"
        keys = str(work / "market.pub")
        document = index.build(package.parent, listing, str(work / "market.sec"), "stable", [], [])
        case("build: the package is listed with hash and rights", document["packages"][0]["hash"] == index.file_hash(package))
        case("verify: signed index is accepted", index.verify(listing, keys)[1] == [])
        case("verify: wrong key is refused", index.verify(listing, str(work / "other.pub"))[1] != [])
        changed = work / "changed" / "index.json"
        changed.parent.mkdir()
        changed.write_text(listing.read_text(encoding="utf-8").replace('"stable"', '"test"'), encoding="utf-8")
        shutil.copy(index.signature_path(listing), index.signature_path(changed))
        case("verify: a changed index is refused", index.verify(changed, keys)[1] != [])
        case("accept: the listed package", index.accept(listing, package, keys) == [])
        other = work / "pkg2" / package.name
        other.parent.mkdir()
        data = package.read_bytes()
        other.write_bytes(data[:-1] + bytes([data[-1] ^ 0xFF]))   # always another byte (the last one may already be 0)
        case("accept: a package with another hash is refused", index.accept(listing, other, keys) != [])
        dev_id = json.loads(listing.read_text(encoding="utf-8"))["packages"][0]["signer"]
        banned = work / "ban" / "index.json"
        banned.parent.mkdir()
        index.build(package.parent, banned, str(work / "market.sec"), "stable", ["hello:1.0.0:security hole"], [])
        errors = index.accept(banned, package, keys)
        case("accept: a banned package is refused with the reason", any("security hole" in e for e in errors))
        keyban = work / "keyban" / "index.json"
        keyban.parent.mkdir()
        index.build(package.parent, keyban, str(work / "market.sec"), "stable", [], [dev_id + ":key stolen"])
        errors = index.accept(keyban, package, keys)
        case("accept: a banned developer key is refused", any("key stolen" in e for e in errors))
        errors = index.accept(listing, work / "pkg" / "unknown-1.0.0.m2addon", keys)
        case("accept: a package not in the index is refused", errors != [])
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
