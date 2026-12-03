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
| `store`, `store_version`, `store_convert`, `messages`, `events`, `commands` | declarations of the addon's stored values (with schema version and conversion), channel messages, event subscriptions and GM commands |
| `settings` | path of the setting schema |
| `restart` | `none` (data and text addons, applied by a reload) or `server` (quests, events, messages, commands: next restart) |

## Events and messages

`events` subscribes the addon to events of the core (see [events](events.md)):

```json
"events": [{"name": "login"}, {"name": "kill", "players_only": false}]
```

- `name` is an event of `spec/events.tsv`, at most once per addon.
- `players_only` (default `true`) skips bots and companions for this subscription.
- Each event needs its own right in `permissions` (the Right column of the event table), for example `event.login`.
- The quest that handles the event lives in `server/quests/`; the host names the quest and state when it creates the
  subscription.

`messages` declares the addon's channel messages (see [channel](channel.md)). `dir` is `cg` (to the server) or `gc` (to the
client); `fields` maps a field name to a type: `u8 u16 u32 i8 i16 i32`, `str<n>` or `list<n>:<simple type>`, with n from 1 to
999. All fields of one message together fit in the 4092 bytes the channel carries. A message name is used once. Declaring
messages needs the right `net.messages`; so does subscribing to the event `message`, which delivers the messages with
`dir` `cg` and therefore needs at least one of them.

```json
"messages": {"apply": {"dir": "cg", "fields": {"slot": "u16", "note": "str40"}}}
```

`store` declares the addon's stored values per area with a type and a size, `store_version` is the version of that
declaration and `store_convert` converts rows of older versions (see [store](store.md)):

```json
"store_version": 2,
"store": {"player": {"coins": {"type": "int"}}, "account": {"unlocked": {"type": "bitset", "max_bytes": 4096}}},
"store_convert": [{"from": 1, "area": "player", "rename": {"gold": "coins"}, "drop": ["old_flag"]}]
```

An area needs its right (`store.player`, `store.account`, `store.world`); the declared `max_bytes` of one area add up to at
most 262144. `tools/check.py` also reports a conversion step at or above `store_version` and a second step for the same
version and area.

`tools/check.py` reports an unknown or doubled event, a missing right, a doubled message name, a bad field type and a message
that is too large. Addons with `events` or `messages` use `restart` `server`.

In C++ `ParseManifest` fills `Manifest::events`, `Manifest::messages` and `Manifest::store`; `CollectSubscriptions` (events.h) and
`ChannelAddons` (channel.h) turn the manifests of a resolved load order into the input of `EventBus` and `Channel`.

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
