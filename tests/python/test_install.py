#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Step C6: install, update, roll back and remove addons from a local package, with a backup before every change.

    python3 tests/python/test_install.py       (needs PyNaCl and zstandard, like the package tools)
"""
import json
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools"))
try:
    import nacl  # noqa: F401
    import zstandard  # noqa: F401
except ImportError:
    print("skipped: PyNaCl and zstandard are not installed (see tools/pack/v2/m2pk.py)")
    sys.exit(0)
import install as I  # noqa: E402
import pack as P  # noqa: E402

HELLO = ROOT / "examples" / "hello"
failures = []


def check(ok, what):
    if not ok:
        failures.append(what)
        print("FAIL:", what)


def build(version, extra=None, dest=None):
    work = Path(tempfile.mkdtemp(prefix="inst-src-"))
    src = work / "hello"
    shutil.copytree(HELLO, src)
    manifest = json.loads((src / "addon.json").read_text(encoding="utf-8"))
    manifest["version"] = version
    manifest.update(extra or {})
    (src / "addon.json").write_text(json.dumps(manifest), encoding="utf-8")
    return P.build(src, dest or work / "out", None)


folder = Path(tempfile.mkdtemp(prefix="inst-")) / "addons"
v1 = build("1.0.0")
r = I.install(folder, v1, allow_unsigned=True)
state = I.read_state(folder)
check(r["action"] == "installed" and state["addons"]["hello"]["state"] == "installed" and state["revision"] == 1, "a new addon enters as installed")
check((folder / "unpacked/hello/1.0.0/addon.json").is_file() and (folder / "packages/hello/1.0.0.m2addon").is_file(), "package and unpacked files are in place")
check(any((folder / "backup/hello").iterdir()), "a backup is written before the change")

try:
    I.install(folder, v1, allow_unsigned=True)
    check(False, "the same version again is refused")
except ValueError as exc:
    check("installed already" in str(exc), "the same version again is refused")
try:
    I.install(folder, v1)
    check(False, "an unsigned package without allow_unsigned is refused")
except ValueError:
    pass
check(not list((folder / "unpacked" / "hello").glob(".stage-*")), "no stage folder stays after a refusal")

state["addons"]["hello"]["state"] = "active"
state["addons"]["hello"]["approved_permissions"] = ["data.texts", "data.wiki", "event.login"]
I.write_state(folder, state)
v2 = build("1.1.0")
r = I.install(folder, v2, allow_unsigned=True)
state = I.read_state(folder)
e = state["addons"]["hello"]
check(r["action"] == "updated" and e["version"] == "1.1.0" and e["state"] == "active" and e["approved_permissions"] == ["data.texts", "data.wiki", "event.login"],
      "an update keeps state and approvals")
check(e["pending"] is True, "a server addon waits for the restart (pending)")
check((folder / "unpacked/hello/1.0.0").is_dir() and (folder / "unpacked/hello/1.1.0").is_dir(), "both versions stay on disk")

r = I.rollback(folder, "hello")
e = I.read_state(folder)["addons"]["hello"]
check(r["version"] == "1.0.0" and e["version"] == "1.0.0" and e["state"] == "active", "rollback puts the old entry back")

try:
    I.remove(folder, "hello")
    check(False, "an active addon is not removed")
except ValueError as exc:
    check("switch it off" in str(exc), "an active addon is not removed")
state = I.read_state(folder)
state["addons"]["hello"]["state"] = "disabled"
I.write_state(folder, state)
r = I.remove(folder, "hello")
e = I.read_state(folder)["addons"]["hello"]
check(r["action"] == "removed_keep_data" and e["state"] == "removed_keep_data" and not (folder / "unpacked" / "hello").exists()
      and not (folder / "packages" / "hello").exists(), "remove keeps the entry, deletes package and unpacked files")
r = I.remove(folder, "hello", delete_data=True)
check("hello" not in I.read_state(folder)["addons"] and not (folder / "retained" / "hello").exists(), "remove with deleting data drops the entry")

try:
    I.rollback(folder, "nothere")
    check(False, "rollback without a backup is refused")
except ValueError:
    pass
print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
