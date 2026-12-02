#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Builds, signs and verifies addon packages (docs/package-format.md).

    pack.py check  <addon folder>
    pack.py build  <addon folder> <output folder> --key <secret key file> [--unsigned]
    pack.py verify <package.m2addon> --keys <public key file> [--allow-unsigned]
    pack.py keygen <secret key file> <public key file>

A package is <id>-<version>.m2addon in the M2PK container (docs/package-format.md),
written and read by tools/m2pk.py: one format for client packs and addons.
Every file of the folder lands under addon/<id>/ (paths are lower-cased by the
container), the signature covers the table of contents, the table holds one hash
per file. Needs PyNaCl and zstandard, see the header of m2pk.py.
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check  # noqa: E402

NAME = re.compile(r"^([a-z][a-z0-9_]{1,31})-([0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?)\.m2addon$")


def container():
    import m2pk
    return m2pk


def build(folder: Path, out_dir: Path, key: str | None) -> Path:
    errors = check.check_addon(folder)
    if errors:
        raise ValueError("the addon has %d error(s); run check first:\n  %s" % (len(errors), "\n  ".join(errors[:10])))
    manifest = json.loads((folder / "addon.json").read_text(encoding="utf-8"))
    out_dir.mkdir(parents=True, exist_ok=True)
    target = out_dir / ("%s-%s.m2addon" % (manifest["id"], manifest["version"]))
    with tempfile.TemporaryDirectory(prefix="addon-api-") as stage:
        shutil.copytree(folder, Path(stage) / "addon" / manifest["id"])
        container().pack(stage, str(target), key)
    return target


def verify(package: Path, keys: str | None, allow_unsigned: bool) -> list[str]:
    """Signature, table of contents and every file hash, then the rules of the package."""
    match = NAME.match(package.name)
    if not match:
        return ["%s: the name must be <id>-<version>.m2addon" % package.name]
    addon_id, version = match.groups()
    m2pk = container()
    trusted = m2pk.load_trusted(keys) if keys else {}
    try:
        pack = m2pk.Pack(str(package), trusted, allow_unsigned=allow_unsigned)
        contents = {entry[0]: pack.read(entry) for entry in pack.entries}
    except Exception as exc:  # signature, hash, format: all mean "do not install"
        return ["%s: %s" % (package.name, exc)]
    errors = []
    prefix = "addon/%s/" % addon_id
    for path in contents:
        if not path.startswith(prefix):
            errors.append("%s: lies outside %s" % (path, prefix))
    manifest_path = prefix + "addon.json"
    if manifest_path not in contents:
        errors.append("%s is missing" % manifest_path)
    else:
        try:
            manifest = json.loads(contents[manifest_path].decode("utf-8"))
        except ValueError:
            return errors + ["%s is not valid JSON" % manifest_path]
        if manifest.get("id") != addon_id or manifest.get("version") != version:
            errors.append("the manifest says %s %s, the file name says %s %s"
                          % (manifest.get("id"), manifest.get("version"), addon_id, version))
    return errors


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    s = sub.add_parser("check")
    s.add_argument("folder")
    s = sub.add_parser("build")
    s.add_argument("folder")
    s.add_argument("out")
    s.add_argument("--key")
    s.add_argument("--unsigned", action="store_true", help="a development package without a signature")
    s = sub.add_parser("verify")
    s.add_argument("package")
    s.add_argument("--keys")
    s.add_argument("--allow-unsigned", action="store_true")
    s = sub.add_parser("keygen")
    s.add_argument("secret")
    s.add_argument("public")
    args = parser.parse_args(argv)

    if args.command == "check":
        errors = check.check_addon(Path(args.folder))
        print("\n".join(errors) if errors else "ok")
        return 1 if errors else 0
    if args.command == "keygen":
        print("key id", container().keygen(args.secret, args.public))
        return 0
    if args.command == "build":
        if not args.key and not args.unsigned:
            parser.error("build needs --key (or --unsigned for a development package)")
        try:
            print(build(Path(args.folder), Path(args.out), None if args.unsigned else args.key))
        except (ValueError, OSError) as exc:
            print(exc, file=sys.stderr)
            return 1
        return 0
    errors = verify(Path(args.package), args.keys, args.allow_unsigned)
    print("\n".join(errors) if errors else "ok")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
