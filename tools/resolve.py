#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Resolves which addons load and in which order (docs/manifest.md).

    resolve.py <addons folder> [--api <level>] [--host-systems <host_systems.json>]

A panel, the apply tool and the game core use the same resolution; this module
and the core both pass spec/resolve_cases.json. Input: the target state
(state.json), the manifests of the unpacked addons, the API level of the core
and the interface versions of the host's systems (spec/host_systems.schema.json).
Output: the load order and, for every refused addon, a reason that starts with a
code (integrity, api, permission, block, dependency, conflict, group, cycle).
"""
from __future__ import annotations

import argparse
import heapq
import json
import re
import sys
from pathlib import Path

API_LEVEL = 1
TOKEN = re.compile(r"(>=|<=|>|<|=)?([0-9]+(?:\.[0-9]+){0,2})(?:-[0-9A-Za-z.-]+)?$")


def version_tuple(text: str) -> tuple[int, int, int]:
    core = re.match(r"[0-9]+(?:\.[0-9]+){0,2}", text).group(0)
    parts = [int(p) for p in core.split(".")]
    return tuple(parts + [0] * (3 - len(parts)))  # type: ignore[return-value]


def in_range(version: str, wanted: str) -> bool:
    """True when version satisfies every comparator of the range (e.g. '>=1 <2')."""
    here = version_tuple(version)
    for token in wanted.split():
        match = TOKEN.match(token)
        if not match:
            return False
        op, other = match.group(1) or "=", version_tuple(match.group(2))
        if not {">=": here >= other, "<=": here <= other, ">": here > other, "<": here < other, "=": here == other}[op]:
            return False
    return True


def resolve(state: dict, manifests: dict, api_level: int, core: dict | None = None) -> dict:
    """state: state.json; manifests: id -> manifest (a key "_integrity" holds a fault text);
    core: core system id -> version. Returns {"order": [...], "rejected": {id: "code: text"}}."""
    core = core or {}
    active = [i for i, entry in state.get("addons", {}).items() if entry.get("state") == "active"]
    candidates = {i: manifests[i] for i in active if i in manifests}
    rejected: dict[str, str] = {i: "integrity: the unpacked package is missing" for i in sorted(active) if i not in manifests}

    def refuse(addon_id: str, reason: str) -> None:
        rejected.setdefault(addon_id, reason)

    for addon_id in sorted(candidates):
        manifest, entry = candidates[addon_id], state["addons"][addon_id]
        if manifest.get("_integrity"):
            refuse(addon_id, "integrity: " + manifest["_integrity"])
        elif not in_range(str(api_level), manifest["api"]):
            refuse(addon_id, "api: needs %s, the core has level %d" % (manifest["api"], api_level))
        elif set(manifest.get("permissions", [])) - set(entry.get("approved_permissions", [])):
            missing = sorted(set(manifest["permissions"]) - set(entry.get("approved_permissions", [])))
            refuse(addon_id, "permission: not approved: " + ", ".join(missing))
        elif set(manifest.get("vnum_blocks", [])) - set(entry.get("blocks", [])):
            refuse(addon_id, "block: a vnum block is not assigned in the state")

    def kept() -> list[str]:
        return [i for i in sorted(candidates) if i not in rejected]

    changed = True
    while changed:
        before = len(rejected)
        for addon_id in kept():
            manifest = candidates[addon_id]
            for dep in manifest.get("requires", []):
                target = dep["id"]
                version = core.get(target) if target.startswith("core.") else (
                    candidates[target]["version"] if target in candidates and target not in rejected else None)
                if version is None:
                    refuse(addon_id, "dependency: %s is missing or not loaded" % target)
                elif not in_range(version, dep["version"]):
                    refuse(addon_id, "dependency: %s %s does not fit %s" % (target, version, dep["version"]))
                if addon_id in rejected:
                    break
        for addon_id in kept():
            for conflict in candidates[addon_id].get("conflicts", []):
                other = conflict["id"]
                if other in candidates and other not in rejected and other != addon_id \
                        and in_range(candidates[other]["version"], conflict["version"]):
                    refuse(addon_id, "conflict: %s %s is active" % (other, candidates[other]["version"]))
                    break
        owners: dict[str, str] = {}
        for addon_id in kept():
            group = candidates[addon_id].get("group", "")
            if not group:
                continue
            if group in owners:
                refuse(addon_id, "group: %s already holds the group %s" % (owners[group], group))
            else:
                owners[group] = addon_id
        cycle = cycle_members({i: [d["id"] for d in candidates[i].get("requires", []) if d["id"] in candidates and d["id"] not in rejected]
                               for i in kept()})
        for addon_id in sorted(cycle):
            refuse(addon_id, "cycle: requires form a cycle")
        changed = len(rejected) != before

    return {"order": order(kept(), candidates), "rejected": dict(sorted(rejected.items()))}


def cycle_members(edges: dict[str, list[str]]) -> set[str]:
    """Nodes on a cycle (Tarjan's strongly connected components)."""
    index, low, stack, on, result, counter = {}, {}, [], set(), set(), [0]

    def visit(node: str) -> None:
        index[node] = low[node] = counter[0]
        counter[0] += 1
        stack.append(node)
        on.add(node)
        for target in edges.get(node, []):
            if target not in edges:
                continue
            if target not in index:
                visit(target)
                low[node] = min(low[node], low[target])
            elif target in on:
                low[node] = min(low[node], index[target])
        if low[node] == index[node]:
            members = []
            while True:
                member = stack.pop()
                on.discard(member)
                members.append(member)
                if member == node:
                    break
            if len(members) > 1 or node in edges.get(node, []):
                result.update(members)

    for node in sorted(edges):
        if node not in index:
            visit(node)
    return result


def order(ids: list[str], candidates: dict) -> list[str]:
    """Topological order over requires; optional only orders when its target loads and never closes a cycle."""
    before: dict[str, set[str]] = {i: set() for i in ids}  # before[x]: what has to load ahead of x
    for i in ids:
        for dep in candidates[i].get("requires", []):
            if dep["id"] in before:
                before[i].add(dep["id"])

    def precedes(a: str, b: str) -> bool:
        seen, todo = set(), [b]
        while todo:
            node = todo.pop()
            if node == a:
                return True
            if node not in seen:
                seen.add(node)
                todo.extend(before[node])
        return False

    for i in ids:
        for dep in sorted(d["id"] for d in candidates[i].get("optional", [])):
            if dep in before and dep != i and not precedes(i, dep):
                before[i].add(dep)
    waiting = {i: set(before[i]) for i in ids}
    ready = [i for i in ids if not waiting[i]]
    heapq.heapify(ready)
    result = []
    while ready:
        node = heapq.heappop(ready)
        result.append(node)
        for i in ids:
            if node in waiting[i]:
                waiting[i].discard(node)
                if not waiting[i]:
                    heapq.heappush(ready, i)
    return result


def plan_install(state: dict, installed: dict, candidates: dict, wanted: list, api_level: int, core: dict | None = None) -> dict:
    """What it takes to install or update addons from an index (docs/marketplace.md).

    state: state.json; installed: id -> manifest of the addons that are on disk; candidates: id -> list of index entries
    (version, api, requires, conflicts, group, ...); wanted: [id] or [[id, version]]; core: host systems.
    Returns {"ok": True, "plan": [{"id", "version", "action": "install" | "update"}...]} with dependencies first, or
    {"ok": False, "reason": "code: text"} with the codes api, dependency, conflict, group, cycle, missing.
    A requirement an installed addon already meets is left alone; one it does not meet is updated when a candidate fits."""
    core = core or {}
    chosen: dict[str, dict] = {}       # id -> index entry that will be on disk after the plan
    failure: list[str] = []

    def fail(code: str, text: str) -> None:
        if not failure:
            failure.append("%s: %s" % (code, text))

    def best(addon_id: str, wanted_range: str = "", exact: str = "") -> dict | None:
        found = [e for e in candidates.get(addon_id, [])
                 if in_range(str(api_level), e["api"]) and (not exact or e["version"] == exact)
                 and (not wanted_range or in_range(e["version"], wanted_range))]
        return max(found, key=lambda e: version_tuple(e["version"])) if found else None

    def place(addon_id: str, version: str = "") -> None:
        if failure or addon_id in chosen:
            return
        entry = best(addon_id, exact=version)
        if entry is None:
            known = candidates.get(addon_id)
            fail("missing" if not known else "api", "%s%s is not available for API level %d" % (addon_id, " " + version if version else "", api_level))
            return
        chosen[addon_id] = entry
        for dep in entry.get("requires", []):
            need(addon_id, dep)

    def need(owner: str, dep: dict) -> None:
        target, wanted_range = dep["id"], dep["version"]
        if failure:
            return
        if target.startswith("core."):
            if target not in core:
                fail("dependency", "%s needs %s, which the host does not have" % (owner, target))
            elif not in_range(core[target], wanted_range):
                fail("dependency", "%s needs %s %s, the host has %s" % (owner, target, wanted_range, core[target]))
            return
        if target in chosen:
            if not in_range(chosen[target]["version"], wanted_range):
                fail("dependency", "%s needs %s %s, the plan has %s" % (owner, target, wanted_range, chosen[target]["version"]))
            return
        have = installed.get(target)
        if have is not None and in_range(have["version"], wanted_range):
            return
        entry = best(target, wanted_range)
        if entry is None:
            fail("dependency", "%s needs %s %s, which is %s" % (owner, target, wanted_range, "not available" if have is None else "installed in another version and has no fitting update"))
            return
        chosen[target] = entry
        for sub in entry.get("requires", []):
            need(target, sub)

    for item in wanted:
        addon_id, version = (item, "") if isinstance(item, str) else (item[0], item[1])
        place(addon_id, version)
    if failure:
        return {"ok": False, "reason": failure[0]}

    after = {i: {"version": m["version"], "requires": m.get("requires", []), "conflicts": m.get("conflicts", []), "group": m.get("group", "")}
             for i, m in installed.items()}
    for i, e in chosen.items():
        after[i] = {"version": e["version"], "requires": e.get("requires", []), "conflicts": e.get("conflicts", []), "group": e.get("group", "")}
    for i, info in sorted(after.items()):
        for dep in info["requires"]:
            if dep["id"].startswith("core."):
                continue
            if dep["id"] not in after or not in_range(after[dep["id"]]["version"], dep["version"]):
                return {"ok": False, "reason": "dependency: %s needs %s %s, which would not be met" % (i, dep["id"], dep["version"])}
        for conflict in info["conflicts"]:
            other = conflict["id"]
            if other != i and other in after and in_range(after[other]["version"], conflict["version"]):
                return {"ok": False, "reason": "conflict: %s conflicts with %s %s" % (i, other, after[other]["version"])}
    owners: dict[str, str] = {}
    for i, info in sorted(after.items()):   # addons that are on and stay as they are hold their groups first
        if i not in chosen and state.get("addons", {}).get(i, {}).get("state") == "active" and info["group"]:
            owners.setdefault(info["group"], i)
    for i in sorted(chosen):
        group = after[i]["group"]
        if group and group in owners and owners[group] != i:
            return {"ok": False, "reason": "group: %s and %s are both systems of the group %s" % (owners[group], i, group)}
        if group:
            owners[group] = i
    edges = {i: [d["id"] for d in e.get("requires", []) if d["id"] in chosen] for i, e in chosen.items()}
    if cycle_members(edges):
        return {"ok": False, "reason": "cycle: requires form a cycle"}
    ordered = order(sorted(chosen), {i: {"requires": [d for d in e.get("requires", []) if d["id"] in chosen], "optional": []} for i, e in chosen.items()})
    return {"ok": True, "plan": [{"id": i, "version": chosen[i]["version"], "action": "update" if i in installed else "install"} for i in ordered]}


VERSION_FORM = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+$")


def load_host_systems(path: Path | None) -> dict[str, str]:
    """core.<system> -> interface version from a host_systems.json; no file means no systems. A malformed entry is
    left out, so an addon that depends on it is refused with a reason; a file of another format is an error."""
    if path is None:
        return {}
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    if data.get("format") != 1 or not isinstance(data.get("systems"), dict):
        raise ValueError("%s: not a host systems file (format 1)" % Path(path).name)
    return {k: v for k, v in data["systems"].items() if re.match(r"^core\.[a-z][a-z0-9_]*$", k) and VERSION_FORM.match(str(v))}


def load_folder(folder: Path) -> tuple[dict, dict]:
    state = json.loads((folder / "state.json").read_text(encoding="utf-8"))
    manifests = {}
    for addon_id, entry in state.get("addons", {}).items():
        path = folder / "unpacked" / addon_id / entry["version"] / "addon.json"
        if path.is_file():
            manifests[addon_id] = json.loads(path.read_text(encoding="utf-8"))
    return state, manifests


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder")
    parser.add_argument("--api", type=int, default=API_LEVEL)
    parser.add_argument("--host-systems", help="host_systems.json with the host's systems (default: none)")
    args = parser.parse_args(argv)
    state, manifests = load_folder(Path(args.folder))
    core = load_host_systems(Path(args.host_systems) if args.host_systems else None)
    print(json.dumps(resolve(state, manifests, args.api, core), indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
