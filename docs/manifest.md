# Manifest (addon.json)

Every addon is a folder with an `addon.json` and a fixed layout. `tools/check.py <folder>` checks the whole folder;
the machine-readable rules are `spec/addon.schema.json` (manifest) and `spec/wiki.schema.json` (wiki files).

## Layout

```
addon.json          manifest
LICENSE             licence text(s), required
server/quests/      quests (source; the host compiles them with its own quest compiler)
server/data/        data layers: drops, item and mob tables, shops, groups, spawns
client/             Python modules, interface scripts, images, sounds
panel/settings.json setting schema (optional)
i18n/<lang>.csv     texts, one file per required language
wiki/<lang>.json    wiki entries and guide per required language
```

The languages every addon has to ship are set by the host: environment variable `M2MP_ADDON_LANGUAGES` (comma separated),
default `en`.

## Fields

| Field | Meaning |
|---|---|
| `id` | `[a-z][a-z0-9_]{1,31}`, unique in a marketplace; `core.` is reserved for host systems |
| `name` | text key `addon.<id>.<name>` |
| `version` | semantic version |
| `api` | API levels the addon supports, a range such as `>=1 <2` |
| `authors`, `license`, `asset_license`, `tracker`, `source` | provenance; the two licences are SPDX expressions, the two links `https` |
| `area` | free label for lists |
| `requires`, `optional`, `conflicts` | other addons or host systems (`core.<name>`) with a version range |
| `group` | merge group of the host; while this addon is active it is the one system of the group |
| `permissions` | the rights the addon asks for, see `rights.md` |
| `vnum_blocks` | number blocks assigned to the addon (items, mobs, refine sets, affect types, see `porting.md`) |
| `store`, `messages`, `commands` | declarations of the addon's stored values, channel messages and GM commands |
| `settings` | path of the setting schema |
| `restart` | `none` (data and text addons, applied by a reload) or `server` (quests, events, messages, commands: next restart) |

## Resolution

`tools/resolve.py` (and `m2mp::addon::Resolve` in C++, same cases in `spec/resolve_cases.json`) decides which addons load
and in which order. An addon is refused with a reason that starts with a code: `integrity`, `api`, `permission`,
`block`, `dependency`, `conflict`, `group`, `cycle`. The host's systems for `core.<name>` requirements come from a
`host_systems.json` (`spec/host_systems.schema.json`).

## State

The panel (or any tool) writes `state.json` in the addon folder: `format`, `revision`, and per addon `version`, `state`
(`installed`, `active`, `disabled`, `removed_keep_data`), `blocks`, `approved_permissions`, `pending`, `settings`.
Cores write `status/<core>.json` with the result per addon. Only one writer per file; files are written to a temporary
name and renamed.
