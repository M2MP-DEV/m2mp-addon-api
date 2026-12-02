#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Step M5b: market_review.py checks a package on the reviewers' machine: a clean one passes, a bomb is refused without unpacking.

    python3 tests/python/test_market_review.py     (needs PyNaCl and zstandard; without them the test is skipped)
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
    print("skipped: PyNaCl and zstandard are not installed")
    sys.exit(0)
import market_review as MR  # noqa: E402
import pack  # noqa: E402

HELLO = ROOT / "examples" / "hello"


class FakeReader:
    def __init__(self, entries):
        self.entries = entries


def entry(path, stored, raw, offset=0):
    return (path, 0, offset, stored, raw, 1, 0, 0, 0, b"")


def main() -> int:
    work = Path(tempfile.mkdtemp(prefix="marketreview-"))
    results = []

    def case(name, ok, detail=""):
        results.append(ok)
        print("%-58s %s" % (name, "ok" if ok else "FAILED " + str(detail)))

    try:
        built = pack.build(HELLO, work / "out", None)
        report = MR.review_package(built, work)
        case("hello passes the whole check", report["passed"], report["errors"])
        case("the report carries hash, level and the texts", report["hash"] and report["level"] and report["manifest"]["title"] and report["manifest"]["permissions"] is not None, report["manifest"])
        case("the working folder is clean afterwards", [p for p in work.iterdir() if p.name.startswith("review-")] == [])

        wrong = work / "out" / "Hello_1.0.0.m2addon"
        shutil.copy(built, wrong)
        case("a wrong file name is refused", not MR.review_package(wrong, work)["passed"])

        garbage = work / "out" / "evil-1.0.0.m2addon"
        garbage.write_bytes(b"M2PK" + b"\0" * 200)
        report = MR.review_package(garbage, work)
        case("a damaged package is refused, not crashed on", not report["passed"] and "cannot be read" in report["text"], report["text"])

        # limits, tested on the table of contents
        many = FakeReader([entry("addon/a/f%d" % i, 10, 10) for i in range(MR.MAX_FILES + 1)])
        case("too many files are refused", any("files" in e for e in MR.limit_errors(many, 10 ** 9)))
        big = FakeReader([entry("addon/a/big", 1000, MR.MAX_FILE + 1)])
        case("one file over the limit is refused", any("limit" in e for e in MR.limit_errors(big, 10 ** 9)))
        ratio = FakeReader([entry("addon/a/zeros", 1000, 40 * 1024 * 1024)])
        case("a ratio over 200 to 1 is refused", any("times" in e for e in MR.limit_errors(ratio, 10 ** 9)))
        small = FakeReader([entry("addon/a/small", 10, 100000)])
        case("a small, well compressed file is fine", MR.limit_errors(small, 10 ** 9) == [])
        total = FakeReader([entry("addon/a/f%d" % i, 10 ** 8, 40 * 1024 * 1024) for i in range(6)])
        case("a sum over the limit is refused", any("in total" in e for e in MR.limit_errors(total, 10 ** 9)))
        outside = FakeReader([entry("addon/a/x", 100, 100, offset=10 ** 6)])
        case("an entry outside the file is refused", any("outside" in e for e in MR.limit_errors(outside, 1000)))

        # a real bomb: 60 MiB of zeros in one file
        bomb = work / "bomb" / "bomb"
        shutil.copytree(HELLO, bomb)
        (bomb / "zeros.bin").write_bytes(b"\0" * (60 * 1024 * 1024))
        m2pk = pack.container()
        stage = work / "stage"
        shutil.copytree(bomb, stage / "addon" / "hello")
        target = work / "out" / "hello-9.0.0.m2addon"
        m2pk.pack(str(stage), str(target), None)
        report = MR.review_package(target, work)
        case("a real bomb is refused by the limits", not report["passed"] and "limit:" in report["text"], report["text"][:200])
        case("and nothing was unpacked", [p for p in work.iterdir() if p.name.startswith("review-")] == [])

        for bad in ("addon/a/../x", "/etc/passwd", "addon/a\\x", "addon/b/x", "addon/a//x", "addon/a/C:x"):
            case("path %r is not safe" % bad, not MR.safe_path(bad, "a"))
        case("a normal path is safe", MR.safe_path("addon/a/server/quests/x.quest", "a"))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("FAILED %d" % results.count(False) if False in results else "OK")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
