#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The marketplace index: build, sign, verify, ban (docs/marketplace.md).

    index.py build  <package folder> <index.json> --key <secret key file> [--channel stable|test]
                    [--serial N [--valid-days D]] [--next-key <public key file>] [--retire-key <key id>]
                    [--ban-package <id>:<version>:<reason>]... [--ban-key <key id>:<reason>]...
    index.py verify <index.json> --keys <public key file> [--last-serial N] [--fresh]
    index.py accept <index.json> <package.m2addon> --keys <public key file>

The index lists the packages of a folder (version, hash, rights, licences) and the
ban list; <index.json>.sig holds the Ed25519 signature of the index text. A host or panel
accepts a package only when the index signature is valid, the package is listed
with this hash, the package and the key that signed it are not banned. The
A hosted marketplace adds a header that protects against old indexes: `serial` (rising), `issued_at` and `expires` (unix
seconds, at most seven days apart; an expired index is not used), and the key rollover fields `next_key` (the public key
that signs next, announced by an index the current key signed) and `retire_key` (the id of a key to drop). Per version the
index also carries `requires`, `optional`, `conflicts`, `group`, `restart`, `title` and `summary` (English), so a panel
can decide without opening a package. The signature uses the container's key files and a prefix of its own, so a package
signature never counts for an index and the other way round.
Needs PyNaCl and zstandard, see the header of tools/m2pk.py.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import re
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pack  # noqa: E402

PREFIX = b"m2mp-addon-index-v1\n"
CHANNELS = ("stable", "test")
MAX_VALID_SECONDS = 7 * 86400
CLOCK_SKEW = 300
MAX_RING = 2


def file_hash(path: Path) -> str:
    return hashlib.blake2b(path.read_bytes(), digest_size=32).hexdigest()


def signature_path(index: Path) -> Path:
    return index.with_name(index.name + ".sig")


def english_texts(reader, addon_id: str, manifest: dict) -> tuple[str, str]:
    """title and summary of a version from its English texts: the manifest's name key, and the key `<name>.summary` or the
    first sentence of the wiki entry text."""
    try:
        rows = {}
        for line in reader.read("addon/%s/i18n/en.csv" % addon_id).decode("utf-8").splitlines():
            row = next(csv.reader([line]), [])
            if len(row) >= 2:
                rows[row[0]] = row[1]
    except Exception:
        return "", ""
    title = rows.get(manifest.get("name", ""), "")
    summary = rows.get(manifest.get("name", "") + ".summary", "")
    if not summary:
        for key, value in rows.items():
            if key.endswith(".wiki.text"):
                summary = value.split(". ")[0].strip()[:200]
                break
    return title[:80], summary[:200]


def build(folder: Path, index: Path, key: str, channel: str, ban_packages: list[str], ban_keys: list[str],
          serial: int | None = None, valid_days: int = 7, next_key: str | None = None, retire_key: str | None = None,
          now: int | None = None) -> dict:
    m2pk = pack.container()
    packages = []
    for package in sorted(folder.glob("*.m2addon")):
        match = pack.NAME.match(package.name)
        if not match:
            raise ValueError("%s: the name must be <id>-<version>.m2addon" % package.name)
        reader = m2pk.Pack(str(package), allow_unsigned=False, require_sig=False)
        manifest = json.loads(reader.read("addon/%s/addon.json" % match.group(1)).decode("utf-8"))
        title, summary = english_texts(reader, manifest["id"], manifest)
        packages.append({
            "id": manifest["id"], "version": manifest["version"], "file": package.name,
            "requires": manifest.get("requires", []), "optional": manifest.get("optional", []), "conflicts": manifest.get("conflicts", []),
            "group": manifest.get("group", ""), "restart": manifest["restart"], "title": title, "summary": summary,
            "size": package.stat().st_size, "hash": file_hash(package), "signer": reader.key_id.hex(),
            "api": manifest["api"], "permissions": manifest["permissions"],
            "license": manifest["license"], "asset_license": manifest["asset_license"],
            "tracker": manifest["tracker"], "source": manifest["source"],
        })
    banned = {"packages": [], "keys": []}
    for item in ban_packages:
        addon_id, version, reason = item.split(":", 2)
        banned["packages"].append({"id": addon_id, "version": version, "reason": reason})
    for item in ban_keys:
        key_id, reason = item.split(":", 1)
        banned["keys"].append({"key_id": key_id, "reason": reason})
    document = {"format": 1, "channel": channel, "packages": packages, "banned": banned}
    if serial is not None:
        issued = int(time.time()) if now is None else now
        if not 1 <= valid_days <= 7:
            raise ValueError("an index is valid for 1 to 7 days")
        document.update({"serial": serial, "issued_at": issued, "expires": issued + valid_days * 86400})
    if next_key:
        document["next_key"] = m2pk.read_key_lines(next_key)[0].hex()
    if retire_key:
        document["retire_key"] = retire_key
    text = json.dumps(document, indent=2, sort_keys=True, ensure_ascii=False) + "\n"
    index.write_text(text, encoding="utf-8")
    key_id, signature = m2pk.sign(m2pk.load_seed(key), PREFIX + text.encode("utf-8"))
    signature_path(index).write_text("%s %s\n" % (key_id.hex(), signature.hex()), encoding="ascii")
    return document


def verify_signed(index: Path, keys: str, last_serial: int | None = None, now: int | None = None,
                  fresh: bool = False) -> tuple[dict | None, str, list[str]]:
    """(document, id of the signing key as hex, errors). With `fresh` the header against old indexes is required (a panel
    of a hosted marketplace); otherwise it is checked when it is there."""
    m2pk = pack.container()
    try:
        text = index.read_bytes()
        key_id, signature = signature_path(index).read_text(encoding="ascii").split()
        m2pk.check_sig(m2pk.load_trusted(keys), bytes.fromhex(key_id), m2pk.ALG_ED25519, PREFIX + text, bytes.fromhex(signature))
        document = json.loads(text.decode("utf-8"))
    except Exception as exc:  # unreadable, unsigned, wrong key, changed: all mean "do not use"
        return None, "", ["%s: %s" % (index.name, exc)]
    if document.get("format") != 1 or document.get("channel") not in CHANNELS:
        return None, "", ["%s: unknown format or channel" % index.name]
    errors = header_errors(document, last_serial, int(time.time()) if now is None else now, fresh)
    if errors:
        return None, key_id, ["%s: %s" % (index.name, e) for e in errors]
    return document, key_id, []


def header_errors(document: dict, last_serial: int | None, now: int, fresh: bool) -> list[str]:
    present = [f for f in ("serial", "issued_at", "expires") if f in document]
    if not present and not fresh:
        return []
    errors = []
    for field in ("serial", "issued_at", "expires"):
        if not isinstance(document.get(field), int) or isinstance(document.get(field), bool):
            errors.append("%s is missing or not a number" % field)
    if errors:
        return errors
    if document["serial"] < 1:
        errors.append("serial must be 1 or more")
    if last_serial is not None and document["serial"] < last_serial:
        errors.append("serial %d is older than the last one seen (%d)" % (document["serial"], last_serial))
    if document["expires"] - document["issued_at"] > MAX_VALID_SECONDS:
        errors.append("the index is valid for more than seven days")
    if document["issued_at"] > now + CLOCK_SKEW:
        errors.append("the index is dated in the future")
    if now > document["expires"]:
        errors.append("the index has expired")
    return errors


def verify(index: Path, keys: str, last_serial: int | None = None, now: int | None = None,
           fresh: bool = False) -> tuple[dict | None, list[str]]:
    document, _, errors = verify_signed(index, keys, last_serial, now, fresh)
    return document, errors


def rollover(ring: list[str], document: dict, signer: str) -> tuple[list[str], list[str]]:
    """The key ring (public keys as hex) after an index the key `signer` (id as hex) signed: `next_key` announces the next
    key, `retire_key` drops one. The ring holds at most two keys; an index may not drop its own signer."""
    m2pk = pack.container()
    ids = {m2pk.key_id(bytes.fromhex(k)).hex(): k for k in ring}
    if signer not in ids:
        return ring, ["the signer is not in the ring"]
    new_key = document.get("next_key")
    if new_key is not None:
        try:
            public = bytes.fromhex(new_key)
            if len(public) != 32:
                raise ValueError
        except ValueError:
            return ring, ["next_key is not a public key"]
        ids.setdefault(m2pk.key_id(public).hex(), new_key)
    retired = document.get("retire_key")
    if retired is not None:
        if retired == signer:
            return ring, ["an index cannot retire its own signer"]
        ids.pop(retired, None)
    if len(ids) > MAX_RING:
        return ring, ["the ring would hold more than %d keys" % MAX_RING]
    return list(ids.values()), []


def accept(index: Path, package: Path, keys: str) -> list[str]:
    document, errors = verify(index, keys)
    if document is None:
        return errors
    match = pack.NAME.match(package.name)
    if not match:
        return ["%s: the name must be <id>-<version>.m2addon" % package.name]
    addon_id, version = match.groups()
    listed = [p for p in document["packages"] if p["id"] == addon_id and p["version"] == version]
    if not listed:
        return ["%s is not in the index" % package.name]
    entry = listed[0]
    if file_hash(package) != entry["hash"]:
        return ["%s: the hash differs from the index" % package.name]
    for ban in document["banned"]["packages"]:
        if ban["id"] == addon_id and ban["version"] in (version, "*"):
            return ["%s is banned: %s" % (package.name, ban["reason"])]
    for ban in document["banned"]["keys"]:
        if ban["key_id"] == entry["signer"]:
            return ["the key %s is banned: %s" % (entry["signer"], ban["reason"])]
    return []


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    s = sub.add_parser("build")
    s.add_argument("folder")
    s.add_argument("index")
    s.add_argument("--key", required=True)
    s.add_argument("--channel", default="stable", choices=CHANNELS)
    s.add_argument("--ban-package", action="append", default=[])
    s.add_argument("--ban-key", action="append", default=[])
    s.add_argument("--serial", type=int)
    s.add_argument("--valid-days", type=int, default=7)
    s.add_argument("--next-key")
    s.add_argument("--retire-key")
    s = sub.add_parser("verify")
    s.add_argument("index")
    s.add_argument("--keys", required=True)
    s.add_argument("--last-serial", type=int)
    s.add_argument("--fresh", action="store_true")
    s = sub.add_parser("accept")
    s.add_argument("index")
    s.add_argument("package")
    s.add_argument("--keys", required=True)
    args = parser.parse_args(argv)
    if args.command == "build":
        document = build(Path(args.folder), Path(args.index), args.key, args.channel, args.ban_package, args.ban_key,
                         args.serial, args.valid_days, args.next_key, args.retire_key)
        print("%d package(s), channel %s" % (len(document["packages"]), args.channel))
        return 0
    if args.command == "verify":
        document, errors = verify(Path(args.index), args.keys, args.last_serial, None, args.fresh)
    else:
        errors = accept(Path(args.index), Path(args.package), args.keys)
    print("\n".join(errors) if errors else "ok")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
