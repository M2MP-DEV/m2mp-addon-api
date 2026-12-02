#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Applies the data layers of the active addons (docs/integration-panel.md).

    apply.py lines <addons folder> --base-dir <folder> --out <folder> [--api N] [--host-systems <file>]

The project owns the part every host needs: resolve which addons are active and in which order, collect the layer
files of a kind from them, check the right each kind needs, find keys that two independent addons both change, merge
the layers over the host's base file in order, and write the result atomically. What a layer looks like and how
two of them merge is the host's business: it supplies a LayerKind. The command line shows the mechanism with a plain
text kind, "lines" (server/data/lines/<name>: one `key<TAB>value` per line, a later layer replaces earlier values).

A host's writers (database tables, proto files, drop tables ...) build on apply_layers() and write_set(); the host
keeps them, with their tests, in its own tree.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import sys
import tempfile
from pathlib import Path
from typing import Callable

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import resolve  # noqa: E402


def requires_closure(manifests: dict, addon_id: str) -> set[str]:
    """Every addon `addon_id` requires, directly or through others."""
    seen, todo = set(), [addon_id]
    while todo:
        for dep in manifests.get(todo.pop(), {}).get("requires", []):
            if dep["id"] in manifests and dep["id"] not in seen:
                seen.add(dep["id"])
                todo.append(dep["id"])
    return seen


class LayerKind:
    """One kind of data layer.

    folder      path inside the unpacked addon where the files of this kind live (e.g. "server/data/drops")
    right       the right an addon needs to ship such files
    names       the file names the host knows (each is merged on its own)
    parse(name, raw) -> keys   raises ValueError when the file is not valid; returns the keys the layer changes
    merge(name, base, raw) -> bytes   the base with the layer on top
    """

    def __init__(self, folder: str, right: str, names: list[str], parse: Callable, merge: Callable):
        self.folder, self.right, self.names, self.parse, self.merge = folder, right, names, parse, merge


def apply_layers(folder: Path, kind: LayerKind, base_dir: Path, out_dir: Path, api_level: int = resolve.API_LEVEL,
                 core: dict | None = None) -> dict:
    """Returns {"written": {name: [addon ids]}, "errors": [...]}; writes nothing when there is an error. Names without
    a layer are removed from out_dir."""
    state, manifests = resolve.load_folder(folder)
    result = resolve.resolve(state, manifests, api_level, core or {})
    errors: list[str] = []
    merged: dict[str, bytes] = {}
    users: dict[str, list[str]] = {}
    for name in kind.names:
        layers = []
        for addon_id in result["order"]:
            path = folder / "unpacked" / addon_id / state["addons"][addon_id]["version"] / kind.folder / name
            if path.is_file():
                if kind.right not in manifests[addon_id].get("permissions", []):
                    errors.append("%s: %s needs the right %s" % (addon_id, name, kind.right))
                    continue
                layers.append((addon_id, path.read_bytes()))
        if not layers:
            continue
        base_path = base_dir / name
        if not base_path.is_file():
            errors.append("%s is missing in %s" % (name, base_dir))
            continue
        touched: dict[str, str] = {}
        current = base_path.read_bytes()
        for addon_id, raw in layers:
            try:
                keys = kind.parse(name, raw)
            except ValueError as exc:
                errors.append("%s: %s is not valid (%s)" % (addon_id, name, exc))
                continue
            for key in keys:
                other = touched.get(key)
                if other and other != addon_id and other not in requires_closure(manifests, addon_id) \
                        and addon_id not in requires_closure(manifests, other):
                    errors.append("%s: %s is changed by %s and %s, which do not depend on each other" % (name, key, other, addon_id))
                touched[key] = addon_id
            try:
                current = kind.merge(name, current, raw)
            except ValueError as exc:
                errors.append("%s: %s does not merge (%s)" % (addon_id, name, exc))
        merged[name] = current
        users[name] = [a for a, _ in layers]
    if errors:
        return {"written": {}, "errors": errors}
    out_dir.mkdir(parents=True, exist_ok=True)
    for name in kind.names:
        target = out_dir / name
        if name in merged:
            fd, tmp = tempfile.mkstemp(prefix="." + name + ".", dir=str(out_dir))
            with os.fdopen(fd, "wb") as handle:
                handle.write(merged[name])
            os.replace(tmp, target)
        elif target.exists():
            target.unlink()
    return {"written": users, "errors": []}


def write_set(out_root: Path, revision: int, files: dict[str, bytes]) -> Path:
    """Writes the files of one revision into <out_root>/<revision>/ so that the folder appears in one rename: a run
    that stops half way leaves the previous revision as it was."""
    out_root.mkdir(parents=True, exist_ok=True)
    tmp = Path(tempfile.mkdtemp(prefix=".rev.", dir=str(out_root)))
    try:
        for name, data in files.items():
            (tmp / name).parent.mkdir(parents=True, exist_ok=True)
            (tmp / name).write_bytes(data)
        final = out_root / str(revision)
        old = None
        if final.exists():
            old = out_root / (".old.%d.%d" % (revision, os.getpid()))
            os.rename(final, old)
        os.rename(tmp, final)
        if old:
            shutil.rmtree(old)
        return final
    except BaseException:
        shutil.rmtree(tmp, ignore_errors=True)
        raise


# --- the example kind: plain text lines -------------------------------------------------------------------------------

def _lines(raw: bytes) -> dict[str, str]:
    out = {}
    for n, line in enumerate(raw.decode("utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        key, sep, value = line.partition("\t")
        if not sep or not key:
            raise ValueError("line %d: key<TAB>value expected" % n)
        out[key] = value
    return out


def lines_parse(name: str, raw: bytes) -> list[str]:
    return list(_lines(raw))


def lines_merge(name: str, base: bytes, raw: bytes) -> bytes:
    merged = _lines(base)
    merged.update(_lines(raw))
    return "".join("%s\t%s\n" % kv for kv in sorted(merged.items())).encode("utf-8")


def lines_kind(names: list[str]) -> LayerKind:
    return LayerKind("server/data/lines", "data.lines", names, lines_parse, lines_merge)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    s = sub.add_parser("lines")
    s.add_argument("folder")
    s.add_argument("--base-dir", required=True)
    s.add_argument("--out", required=True)
    s.add_argument("--api", type=int, default=resolve.API_LEVEL)
    s.add_argument("--host-systems")
    args = parser.parse_args(argv)
    names = sorted(p.name for p in Path(args.base_dir).iterdir() if p.is_file())
    core = resolve.load_host_systems(Path(args.host_systems) if args.host_systems else None)
    outcome = apply_layers(Path(args.folder), lines_kind(names), Path(args.base_dir), Path(args.out), args.api, core)
    print(json.dumps(outcome, indent=2))
    return 1 if outcome["errors"] else 0


if __name__ == "__main__":
    sys.exit(main())
