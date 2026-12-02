#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Installs, updates, rolls back and removes addons in the addon folder (docs/integration-panel.md).

    install.py install  <addons folder> <package.m2addon> [--keys <public key file>] [--allow-unsigned]
    install.py rollback <addons folder> <id>
    install.py remove   <addons folder> <id> [--delete-data]

A panel calls these functions; it is the only writer of state.json (a temporary file, then a rename).
install: the package is verified (signature, hashes, manifest, rules of check.py), unpacked into
unpacked/<id>/<version>/ and copied to packages/<id>/<version>.m2addon. A new addon enters the state as
"installed" (switching on is the operator's decision, with the rights approved). An addon that is there already
is updated: the state entry takes the new version, state and approvals stay, rights the new version
asks for in addition have to be approved again before it loads. Before every change state.json is saved to
backup/<id>/<time>/ together with a note on the versions; rollback puts the entry of that addon back from the
newest backup (the old version stays in unpacked/ until it is removed).
remove: only for an addon that is not active. Without --delete-data the item and mob files stay in
retained/<id>/ and the state becomes "removed_keep_data" (its blocks stay assigned, its items are unavailable);
with --delete-data everything of the addon goes, also the entry, and the blocks are free again.
The addon's own store is saved and restored by the host.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check  # noqa: E402
import pack  # noqa: E402

RETAINED_FILES = ("server/data/item_proto.tsv", "server/data/mob_proto.tsv")


def read_state(folder: Path) -> dict:
    try:
        state = json.loads((folder / "state.json").read_text(encoding="utf-8"))
    except FileNotFoundError:
        return {"format": 1, "revision": 0, "addons": {}}
    if state.get("format") != 1 or not isinstance(state.get("addons"), dict):
        raise ValueError("state.json: unknown format")
    return state


def write_state(folder: Path, state: dict) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=".state-", suffix=".tmp", dir=str(folder))
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as handle:
            json.dump(state, handle, indent=2, sort_keys=True)
            handle.write("\n")
        os.replace(tmp, folder / "state.json")
    except BaseException:
        if os.path.exists(tmp):
            os.unlink(tmp)
        raise


def backup(folder: Path, addon_id: str, note: dict) -> Path:
    stamp = time.strftime("%Y%m%dT%H%M%S", time.gmtime())
    target = folder / "backup" / addon_id / stamp
    n = 0
    while target.exists():
        n += 1
        target = folder / "backup" / addon_id / ("%s-%d" % (stamp, n))
    target.mkdir(parents=True)
    if (folder / "state.json").exists():
        shutil.copy2(folder / "state.json", target / "state.json")
    note = dict(note, at=stamp)
    (target / "note.json").write_text(json.dumps(note, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return target


def install(folder: Path, package: Path, keys: str | None = None, allow_unsigned: bool = False) -> dict:
    errors = pack.verify(package, keys, allow_unsigned)
    if errors:
        raise ValueError("; ".join(errors))
    addon_id, version = pack.NAME.match(package.name).groups()
    m2pk = pack.container()
    trusted = m2pk.load_trusted(keys) if keys else {}
    reader = m2pk.Pack(str(package), trusted, allow_unsigned=allow_unsigned)
    prefix = "addon/%s/" % addon_id
    unpacked = folder / "unpacked" / addon_id
    target = unpacked / version
    if target.exists():
        raise ValueError("%s %s is installed already" % (addon_id, version))
    unpacked.mkdir(parents=True, exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix=".stage-", dir=str(unpacked)))
    try:
        for entry in reader.entries:
            path = entry[0]
            rel = path[len(prefix):]
            if rel == "license":   # the container lower-cases every path; this one name is upper case in the layout
                rel = "LICENSE"
            destination = stage / rel
            if not str(destination.resolve()).startswith(str(stage.resolve()) + os.sep):
                raise ValueError("%s leaves the addon folder" % path)
            destination.parent.mkdir(parents=True, exist_ok=True)
            destination.write_bytes(reader.read(entry))
        rule_errors = check.check_addon(stage)
        if rule_errors:
            raise ValueError("the package breaks the rules: " + "; ".join(rule_errors[:5]))
        manifest = json.loads((stage / "addon.json").read_text(encoding="utf-8"))
        state = read_state(folder)
        entry = state["addons"].get(addon_id)
        backup(folder, addon_id, {"action": "update" if entry else "install", "from": entry["version"] if entry else None, "to": version})
        packages = folder / "packages" / addon_id
        packages.mkdir(parents=True, exist_ok=True)
        shutil.copy2(package, packages / ("%s.m2addon" % version))
        os.rename(stage, target)
    except BaseException:
        shutil.rmtree(stage, ignore_errors=True)
        raise
    blocks = sorted(manifest.get("vnum_blocks", []))
    if entry is None:
        state["addons"][addon_id] = {"version": version, "state": "installed", "blocks": blocks, "approved_permissions": [],
                                     "pending": False}
        action = "installed"
    else:
        entry["version"] = version
        entry["blocks"] = blocks
        entry["pending"] = entry["state"] == "active" and manifest.get("restart") == "server"
        action = "updated"
    state["revision"] = int(state.get("revision", 0)) + 1
    write_state(folder, state)
    return {"id": addon_id, "version": version, "action": action}


def latest_backup(folder: Path, addon_id: str) -> Path | None:
    root = folder / "backup" / addon_id
    if not root.is_dir():
        return None
    for path in sorted((p for p in root.iterdir() if (p / "state.json").exists() and (p / "note.json").exists()), reverse=True):
        note = json.loads((path / "note.json").read_text(encoding="utf-8"))
        if note.get("action") == "update":
            return path
    return None


def rollback(folder: Path, addon_id: str) -> dict:
    saved = latest_backup(folder, addon_id)
    if saved is None:
        raise ValueError("%s has no backup of an update to go back to" % addon_id)
    before = json.loads((saved / "state.json").read_text(encoding="utf-8"))["addons"].get(addon_id)
    if before is None or not (folder / "unpacked" / addon_id / before["version"] / "addon.json").is_file():
        raise ValueError("the old version of %s is not on disk any more" % addon_id)
    state = read_state(folder)
    current = state["addons"].get(addon_id)
    if current is None:
        raise ValueError("%s is not installed" % addon_id)
    backup(folder, addon_id, {"action": "rollback", "from": current["version"], "to": before["version"]})
    state["addons"][addon_id] = before
    state["revision"] = int(state.get("revision", 0)) + 1
    write_state(folder, state)
    return {"id": addon_id, "version": before["version"], "action": "rolled_back"}


def remove(folder: Path, addon_id: str, delete_data: bool = False) -> dict:
    state = read_state(folder)
    entry = state["addons"].get(addon_id)
    if entry is None:
        raise ValueError("%s is not installed" % addon_id)
    if entry["state"] == "active":
        raise ValueError("%s is active; switch it off first" % addon_id)
    others = [a for a, e in state["addons"].items() if a != addon_id and e["state"] == "active"
              and any(r.get("id") == addon_id for r in _requires(folder, a, e["version"]))]
    if others:
        raise ValueError("%s is required by %s" % (addon_id, ", ".join(sorted(others))))
    backup(folder, addon_id, {"action": "remove", "from": entry["version"], "delete_data": delete_data})
    retained = folder / "retained" / addon_id
    source = folder / "unpacked" / addon_id / entry["version"]
    if delete_data:
        shutil.rmtree(retained, ignore_errors=True)
        del state["addons"][addon_id]
    else:
        for name in RETAINED_FILES:
            if (source / name).is_file():
                (retained / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source / name, retained / name)
        entry["state"] = "removed_keep_data"
        entry["pending"] = False
    shutil.rmtree(folder / "unpacked" / addon_id, ignore_errors=True)
    shutil.rmtree(folder / "packages" / addon_id, ignore_errors=True)
    state["revision"] = int(state.get("revision", 0)) + 1
    write_state(folder, state)
    return {"id": addon_id, "action": "removed" if delete_data else "removed_keep_data"}


def _requires(folder: Path, addon_id: str, version: str) -> list[dict]:
    try:
        return json.loads((folder / "unpacked" / addon_id / version / "addon.json").read_text(encoding="utf-8")).get("requires", [])
    except (OSError, ValueError):
        return []


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    s = sub.add_parser("install")
    s.add_argument("folder")
    s.add_argument("package")
    s.add_argument("--keys")
    s.add_argument("--allow-unsigned", action="store_true")
    s = sub.add_parser("rollback")
    s.add_argument("folder")
    s.add_argument("id")
    s = sub.add_parser("remove")
    s.add_argument("folder")
    s.add_argument("id")
    s.add_argument("--delete-data", action="store_true")
    args = parser.parse_args(argv)
    try:
        if args.command == "install":
            result = install(Path(args.folder), Path(args.package), args.keys, args.allow_unsigned)
        elif args.command == "rollback":
            result = rollback(Path(args.folder), args.id)
        else:
            result = remove(Path(args.folder), args.id, args.delete_data)
    except (ValueError, OSError) as exc:
        print(exc, file=sys.stderr)
        return 1
    print(json.dumps(result))
    return 0


if __name__ == "__main__":
    sys.exit(main())
