#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Checks an addon folder against the manifest rules (docs/manifest.md, docs/rights.md, docs/package-format.md).

    check.py <addon folder>... [--json]

Exit code 0 when every folder is clean, 1 otherwise. Python 3.10+, standard
library only. The folder holds addon.json and the layout of docs/package-format.md. The rights
(spec/rights.tsv), the allowed file endings and the size limits are the tables of this module; a marketplace
checks the same tables when a package is submitted. Required languages: M2MP_ADDON_LANGUAGES (default: en).
"""
from __future__ import annotations

import argparse
import csv
import json
import os
import re
import stat
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SPEC = HERE.parent / "spec"
DEFAULT_LANGUAGES = ["en"]

# Limits of a package.
MAX_PACKAGE_BYTES = 64 * 1024 * 1024
MAX_FILE_BYTES = 16 * 1024 * 1024

# Allowed file endings by kind: data, images, sounds, models, Python, quests.
ALLOWED_ENDINGS = {
    "data": {".json", ".csv", ".tsv", ".txt", ".xml", ".proto", ".md"},
    "image": {".png", ".jpg", ".jpeg", ".tga", ".dds", ".sub"},
    "sound": {".wav", ".ogg", ".mp3"},
    "model": {".gr2", ".msm", ".mse", ".msa", ".mdatr", ".mdc", ".dds"},
    "python": {".py"},
    "quest": {".quest", ".lua"},
}
ALLOWED = set().union(*ALLOWED_ENDINGS.values())
NO_ENDING_NAMES = {"LICENSE"}

PERMISSIONS = {}   # right -> review level, filled from spec/rights.tsv below
TOP_LEVEL = {"addon.json", "LICENSE", "server", "client", "panel", "i18n", "wiki"}
ACCOUNT_KEYS = ("player", "account", "world")
MAX_MESSAGE_BYTES = 4096 - 4   # channel payload (docs/channel.md) without session and message number
SIMPLE_WIDTH = {"u8": 1, "i8": 1, "u16": 2, "i16": 2, "u32": 4, "i32": 4}


def languages() -> list[str]:
    """The languages every addon has to ship texts for: the list in the environment variable M2MP_ADDON_LANGUAGES
    (comma separated), else English only. A host with more required languages sets the variable."""
    env = os.environ.get("M2MP_ADDON_LANGUAGES", "").strip()
    codes = [c.strip() for c in env.split(",") if c.strip()]
    return codes or DEFAULT_LANGUAGES


def load_rights() -> dict[str, str]:
    """right -> review level from spec/rights.tsv."""
    rights = {}
    for line in (SPEC / "rights.tsv").read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#") and not line.startswith("right\t"):
            right, level = line.split("\t")[:2]
            rights[right] = level
    return rights


PERMISSIONS.update(load_rights())


def load_events() -> dict[str, str]:
    """event -> right it needs, from spec/events.tsv."""
    events = {}
    for line in (SPEC / "events.tsv").read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#") and not line.startswith("event\t"):
            cells = line.split("\t")
            events[cells[0]] = cells[4]
    return events


EVENTS = load_events()


def field_size(text: str) -> int | None:
    """The largest encoded size in bytes of a field type of the manifest, or None for an invalid type."""
    if text in SIMPLE_WIDTH:
        return SIMPLE_WIDTH[text]
    match = re.fullmatch(r"str([0-9]{1,3})", text)
    if match and int(match.group(1)) >= 1:
        return 2 + int(match.group(1))
    match = re.fullmatch(r"list([0-9]{1,3}):([a-z0-9]+)", text)
    if match and int(match.group(1)) >= 1 and match.group(2) in SIMPLE_WIDTH:
        return 2 + int(match.group(1)) * SIMPLE_WIDTH[match.group(2)]
    return None


def check_events(manifest: dict, has: set[str], errors: list[str]) -> None:
    seen: set[str] = set()
    for item in manifest.get("events", []):
        name = item["name"]
        if name not in EVENTS:
            errors.append("events: %r is not an event of the core" % name)
            continue
        if name in seen:
            errors.append("events: %r is subscribed twice" % name)
        seen.add(name)
        if EVENTS[name] not in has:
            errors.append("events: subscribing to %r needs the right %s" % (name, EVENTS[name]))
    if "message" in seen and not any(m["dir"] == "cg" for m in manifest.get("messages", {}).values()):
        errors.append("events: 'message' needs at least one message with dir 'cg' (to the server)")


def check_messages(messages: dict, errors: list[str]) -> None:
    for name, body in messages.items():
        total = 0
        for field, kind in body["fields"].items():
            size = field_size(kind)
            if size is None:
                errors.append("messages.%s.%s: %r is not a field type (u8 u16 u32 i8 i16 i32, str<n>, list<n>:<simple type>, n from 1 to 999)"
                              % (name, field, kind))
            else:
                total += size
        if total > MAX_MESSAGE_BYTES:
            errors.append("messages.%s: fields can take %d bytes, the channel carries at most %d" % (name, total, MAX_MESSAGE_BYTES))


# --- the part of JSON Schema the two schema files use -------------------------

STORE_MAX_BYTES = 262144   # all declared max_bytes of one area, and the limit of the stored values (docs/store.md)
STORE_DEFAULT_BYTES = {"int": 8, "string": 255, "bitset": 256, "json": 1024}


def check_store(manifest: dict, errors: list[str]) -> None:
    """Declared sizes of the data store and the conversion steps (the shapes are in the schema)."""
    store = manifest.get("store", {})
    version = manifest.get("store_version", 1)
    for area, keys in store.items():
        total = sum(k.get("max_bytes", STORE_DEFAULT_BYTES[k["type"]]) for k in keys.values() if isinstance(k, dict) and k.get("type") in STORE_DEFAULT_BYTES)
        if total > STORE_MAX_BYTES:
            errors.append("store.%s: the max_bytes add up to %d, the limit is %d" % (area, total, STORE_MAX_BYTES))
    seen = set()
    for step in manifest.get("store_convert", []):
        if not isinstance(step, dict) or not isinstance(step.get("from"), int):
            continue
        if step["from"] >= version:
            errors.append("store_convert: from %d must be below store_version %d" % (step["from"], version))
        if (step["from"], step.get("area")) in seen:
            errors.append("store_convert: two steps for from %d and area %s" % (step["from"], step.get("area")))
        seen.add((step["from"], step.get("area")))
    if manifest.get("store_convert") and not store:
        errors.append("store_convert without a declared store")
    if version > 1 and not store:
        errors.append("store_version without a declared store")


def validate(value, schema: dict, root: dict, where: str, errors: list[str]) -> None:
    if "$ref" in schema:
        node = root
        for part in schema["$ref"].lstrip("#/").split("/"):
            node = node[part]
        return validate(value, node, root, where, errors)
    kind = schema.get("type")
    checks = {"object": dict, "array": list, "string": str, "integer": int, "boolean": bool}
    if kind in checks:
        ok = isinstance(value, checks[kind]) and not (kind == "integer" and isinstance(value, bool))
        if not ok:
            errors.append("%s: expected %s" % (where, kind))
            return
    if "enum" in schema and value not in schema["enum"]:
        errors.append("%s: must be one of %s" % (where, ", ".join(map(str, schema["enum"]))))
    if isinstance(value, str):
        if "pattern" in schema and not re.search(schema["pattern"], value):
            errors.append("%s: %r does not have the required form" % (where, value))
        if len(value) < schema.get("minLength", 0):
            errors.append("%s: too short" % where)
        if len(value) > schema.get("maxLength", 1 << 30):
            errors.append("%s: too long" % where)
    if isinstance(value, int) and not isinstance(value, bool):
        if value < schema.get("minimum", value) or value > schema.get("maximum", value):
            errors.append("%s: %d is out of range" % (where, value))
    if isinstance(value, list):
        if len(value) < schema.get("minItems", 0):
            errors.append("%s: needs at least %d entries" % (where, schema["minItems"]))
        if len(value) > schema.get("maxItems", 1 << 30):
            errors.append("%s: at most %d entries" % (where, schema["maxItems"]))
        for i, item in enumerate(value):
            if "items" in schema:
                validate(item, schema["items"], root, "%s[%d]" % (where, i), errors)
    if isinstance(value, dict):
        for key in schema.get("required", []):
            if key not in value:
                errors.append("%s: %r is missing" % (where, key))
        if len(value) > schema.get("maxProperties", 1 << 30):
            errors.append("%s: too many entries" % where)
        props = schema.get("properties", {})
        patterns = schema.get("patternProperties", {})
        for key, item in value.items():
            sub = "%s.%s" % (where, key) if where else key
            if key in props:
                validate(item, props[key], root, sub, errors)
                continue
            matched = [s for p, s in patterns.items() if re.search(p, key)]
            if matched:
                validate(item, matched[0], root, sub, errors)
            elif schema.get("additionalProperties") is False:
                errors.append("%s: unknown field" % sub)


def _no_duplicates(pairs):
    keys = [k for k, _ in pairs]
    for key in set(keys):
        if keys.count(key) > 1:
            raise ValueError("key %r twice" % key)
    return dict(pairs)


def load_json(path: Path, errors: list[str], strict: bool = False):
    try:
        return json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=_no_duplicates if strict else None)
    except (OSError, ValueError) as exc:
        errors.append("%s: not valid JSON (%s)" % (path.name, exc))
        return None


# --- version ranges ------------------------------------------------------------

def version_tuple(text: str) -> tuple[int, int, int]:
    parts = [int(p) for p in text.split(".")]
    return tuple(parts + [0] * (3 - len(parts)))  # type: ignore[return-value]


def range_is_sane(text: str) -> bool:
    """Every comparator is a version; no comparator pair excludes everything."""
    low, high = (0, 0, 0), (1 << 30, 0, 0)
    for token in text.split():
        match = re.fullmatch(r"(>=|<=|>|<|=)?([0-9]+(?:\.[0-9]+){0,2})", token)
        if not match:
            return False
        op, version = match.group(1) or "=", version_tuple(match.group(2))
        if op in (">=", ">", "="):
            low = max(low, version)
        if op in ("<=", "<", "="):
            high = min(high, version)
    return low <= high


# --- the folder ------------------------------------------------------------------

def package_files(root: Path, errors: list[str]) -> list[Path]:
    files, total = [], 0
    for path in sorted(root.rglob("*")):
        rel = path.relative_to(root).as_posix()
        if path.is_symlink():
            errors.append("%s: links are not allowed" % rel)
            continue
        if path.is_dir():
            continue
        if re.search(r"(^|/)\.\.?(/|$)|\\|^[A-Za-z]:", rel):
            errors.append("%s: path leaves the package" % rel)
            continue
        if rel.split("/")[0] not in TOP_LEVEL:
            errors.append("%s: not a place of the package layout" % rel)
            continue
        mode = path.stat().st_mode
        if mode & (stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH) and os.name != "nt":
            errors.append("%s: executable files are not allowed" % rel)
        ending = path.suffix.lower()
        if path.name not in NO_ENDING_NAMES and ending not in ALLOWED:
            errors.append("%s: file ending %r is not allowed" % (rel, ending or "(none)"))
        size = path.stat().st_size
        if size > MAX_FILE_BYTES:
            errors.append("%s: larger than %d MiB" % (rel, MAX_FILE_BYTES >> 20))
        total += size
        files.append(path)
    if total > MAX_PACKAGE_BYTES:
        errors.append("package: larger than %d MiB" % (MAX_PACKAGE_BYTES >> 20))
    return files


def read_texts(path: Path, errors: list[str]) -> dict[str, str]:
    texts: dict[str, str] = {}
    try:
        with open(path, encoding="utf-8", newline="") as handle:
            for number, row in enumerate(csv.reader(handle), 1):
                if not row or (number == 1 and row[0] == "key"):
                    continue
                if len(row) != 2 or not row[0] or not row[1].strip():
                    errors.append("%s:%d: needs a key and a text" % (path.name, number))
                    continue
                if row[0] in texts:
                    errors.append("%s:%d: key %r twice" % (path.name, number, row[0]))
                texts[row[0]] = row[1]
    except (OSError, UnicodeDecodeError) as exc:
        errors.append("%s: not readable as UTF-8 (%s)" % (path.name, exc))
    return texts


def check_addon(root: Path) -> list[str]:
    errors: list[str] = []
    manifest_path = root / "addon.json"
    if not manifest_path.is_file():
        return ["addon.json is missing"]
    manifest = load_json(manifest_path, errors, strict=True)
    if manifest is None:
        return errors
    schema = load_json(SPEC / "addon.schema.json", errors)
    wiki_schema = load_json(SPEC / "wiki.schema.json", errors)
    if schema is None or wiki_schema is None:
        return errors
    validate(manifest, schema, schema, "", errors)
    if errors:
        return errors  # the checks below rely on the fields

    addon_id = manifest["id"]
    files = package_files(root, errors)
    rels = {p.relative_to(root).as_posix() for p in files}

    if addon_id == "core":
        errors.append("id: 'core' is reserved for the core systems")
    if not range_is_sane(manifest["api"]):
        errors.append("api: the range %r excludes every version" % manifest["api"])
    for field in ("requires", "optional", "conflicts"):
        for dep in manifest.get(field, []):
            if not range_is_sane(dep["version"]):
                errors.append("%s: the range of %s excludes every version" % (field, dep["id"]))
            if dep["id"] == addon_id:
                errors.append("%s: an addon cannot name itself" % field)
    required = {d["id"] for d in manifest.get("requires", [])}
    clash = required & {d["id"] for d in manifest.get("conflicts", [])}
    if clash:
        errors.append("requires and conflicts name the same addon: %s" % ", ".join(sorted(clash)))

    permissions = manifest["permissions"]
    for name in permissions:
        if name not in PERMISSIONS:
            errors.append("permissions: %r is not in the list of rights" % name)
    if len(set(permissions)) != len(permissions):
        errors.append("permissions: a right is named twice")
    has = set(permissions)

    messages, commands = manifest.get("messages", {}), manifest.get("commands", [])
    if messages and "net.messages" not in has:
        errors.append("messages need the right net.messages")
    if "net.messages" in has and not messages:
        errors.append("net.messages without messages")
    check_events(manifest, has, errors)
    check_messages(messages, errors)
    if commands and "cmd.gm" not in has:
        errors.append("commands need the right cmd.gm")
    for scope in ACCOUNT_KEYS:
        if manifest.get("store", {}).get(scope) and "store." + scope not in has:
            errors.append("store.%s is used without the right" % scope)
        if "store." + scope in has and not manifest.get("store", {}).get(scope):
            errors.append("store.%s is a right without a declared store" % scope)
    check_store(manifest, errors)
    if "client.python" in has and not any(r.startswith("client/") and r.endswith(".py") for r in rels):
        errors.append("client.python without a Python file under client/")
    if any(r.startswith("client/") and r.endswith(".py") for r in rels) and "client.python" not in has:
        errors.append("Python files under client/ need the right client.python")
    blocks_needed = has & {"data.items", "data.mobs"}
    if blocks_needed and not manifest.get("vnum_blocks"):
        errors.append("%s need at least one vnum block" % " and ".join(sorted(blocks_needed)))

    quests = any(r.startswith("server/quests/") for r in rels)
    events = any(p.startswith("event.") for p in has) or bool(manifest.get("events"))
    if manifest["restart"] == "none" and (quests or events or messages or commands):
        errors.append("restart 'none' is only for data and text addons (no quests, events, messages or commands)")

    settings = manifest.get("settings")
    if settings and settings not in rels:
        errors.append("settings: %s is not in the package" % settings)
    elif settings:
        import settings as settings_tool   # settings.py: schema and limits
        try:
            settings_tool.load_schema(root / settings)
        except ValueError as exc:
            errors.append("settings: %s" % exc)
    if "LICENSE" not in rels:
        errors.append("LICENSE is missing")

    codes = languages()
    keys_by_language: dict[str, set[str]] = {}
    for code in codes:
        path = root / "i18n" / (code + ".csv")
        if not path.is_file():
            errors.append("i18n/%s.csv is missing" % code)
            continue
        texts = read_texts(path, errors)
        keys_by_language[code] = set(texts)
        for key in texts:
            if not key.startswith("addon.%s." % addon_id):
                errors.append("i18n/%s.csv: key %r must start with addon.%s." % (code, key, addon_id))
    for extra in sorted(r for r in rels if r.startswith("i18n/") and Path(r).stem not in codes):
        errors.append("%s: not a language of the game" % extra)
    reference = keys_by_language.get("en") or next(iter(keys_by_language.values()), set())
    for code, keys in keys_by_language.items():
        for key in sorted(reference - keys):
            errors.append("i18n/%s.csv: key %r is missing" % (code, key))
        for key in sorted(keys - reference):
            errors.append("i18n/%s.csv: key %r is not in the other languages" % (code, key))
    if reference and manifest["name"] not in reference:
        errors.append("name: the text key %s is not in the language files" % manifest["name"])

    for code in codes:
        path = root / "wiki" / (code + ".json")
        if not path.is_file():
            errors.append("wiki/%s.json is missing (wiki entry and guide in every language)" % code)
            continue
        wiki = load_json(path, errors)
        if wiki is None:
            continue
        found: list[str] = []
        validate(wiki, wiki_schema, wiki_schema, "wiki/%s.json" % code, found)
        errors.extend(found)
        for entry in wiki.get("entries", []) if isinstance(wiki, dict) else []:
            image = entry.get("image") if isinstance(entry, dict) else None
            if image and image not in rels:
                errors.append("wiki/%s.json: image %s is not in the package" % (code, image))
    return errors


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folders", nargs="+")
    parser.add_argument("--json", action="store_true", help="print the result as JSON")
    args = parser.parse_args(argv)
    result = {folder: check_addon(Path(folder)) for folder in args.folders}
    if args.json:
        print(json.dumps(result, indent=2, ensure_ascii=False))
    else:
        for folder, errors in result.items():
            print("%s: %s" % (folder, "ok" if not errors else "%d error(s)" % len(errors)))
            for line in errors:
                print("  " + line)
    return 1 if any(result.values()) else 0


if __name__ == "__main__":
    sys.exit(main())
