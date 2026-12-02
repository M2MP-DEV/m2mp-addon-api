#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Step A4: pack.py builds a signed package, verify finds a changed file and a wrong key.

    python3 tests/python/test_pack.py     (needs PyNaCl and zstandard; without them the test is skipped)
"""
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
import pack  # noqa: E402

HELLO = ROOT / "examples" / "hello"


def main() -> int:
    work = Path(tempfile.mkdtemp(prefix="addonpack-"))
    results = []

    def case(name, ok):
        results.append(ok)
        print("%-50s %s" % (name, "ok" if ok else "FAILED"))

    try:
        m2pk = pack.container()
        m2pk.keygen(str(work / "a.sec"), str(work / "a.pub"))
        m2pk.keygen(str(work / "b.sec"), str(work / "b.pub"))
        built = pack.build(HELLO, work / "out", str(work / "a.sec"))
        case("build: name is <id>-<version>.m2addon", built.name == "hello-1.0.0.m2addon")
        case("verify: signed package is accepted", pack.verify(built, str(work / "a.pub"), False) == [])
        case("verify: wrong key is refused", pack.verify(built, str(work / "b.pub"), False) != [])
        data = bytearray(built.read_bytes())
        data[len(data) // 2] ^= 0x01
        broken = work / "broken" / "hello-1.0.0.m2addon"
        broken.parent.mkdir()
        broken.write_bytes(bytes(data))
        case("verify: a changed byte is found", pack.verify(broken, str(work / "a.pub"), False) != [])
        dev = pack.build(HELLO, work / "dev", None)
        case("verify: unsigned package is refused", pack.verify(dev, str(work / "a.pub"), False) != [])
        case("verify: unsigned package with the dev flag", pack.verify(dev, None, True) == [])
        foreign = work / "foreign"
        (foreign / "core").mkdir(parents=True)
        (foreign / "core" / "x.txt").write_text("x", encoding="utf-8")
        outside = work / "outside" / "hello-1.0.0.m2addon"
        outside.parent.mkdir()
        m2pk.pack(str(foreign), str(outside), str(work / "a.sec"))
        errors = pack.verify(outside, str(work / "a.pub"), False)
        case("verify: a path outside addon/<id>/ is refused", any("outside" in e for e in errors))
        wrong_name = work / "wrong" / "other-1.0.0.m2addon"
        wrong_name.parent.mkdir()
        shutil.copy(built, wrong_name)
        case("verify: file name and manifest must agree", pack.verify(wrong_name, str(work / "a.pub"), False) != [])
        bad = work / "bad"
        shutil.copytree(HELLO, bad / "hello")
        (bad / "hello" / "client").mkdir()
        (bad / "hello" / "client" / "x.dll").write_bytes(b"MZ")
        try:
            pack.build(bad / "hello", work / "bad-out", str(work / "a.sec"))
            case("build: an addon with errors is not built", False)
        except ValueError:
            case("build: an addon with errors is not built", True)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
