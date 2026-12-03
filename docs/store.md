# Data store

An addon keeps its values in the data store of the core. It has no tables of its own and no SQL: the manifest declares the
keys with a type and a size, the core checks every value against that declaration, and the host keeps the rows in its own
database. Quests read and write with `addon.store_get` and `addon.store_set`.

## Areas

| Area | Right | Owner | Loaded | Written |
|---|---|---|---|---|
| `player` | `store.player` | the character | with the character, before any event or quest of the addon runs | with every save of the character and at logout |
| `account` | `store.account` | the account | with the character, from the host's database (not from the character's data) | at once, so another character of the account and another core see the same value |
| `world` | `store.world` | nobody | when the core starts | through the host's database process, which sends every change to all cores |

An area without its right is not declared: the keys are unknown to the addon.

## Declaration

```json
"store_version": 2,
"store": {
  "player":  {"coins": {"type": "int"}, "note": {"type": "string", "max_bytes": 64}},
  "account": {"unlocked": {"type": "bitset", "max_bytes": 4096}},
  "world":   {"season": {"type": "json", "max_bytes": 2048}}
},
"store_convert": [{"from": 1, "area": "player", "rename": {"gold": "coins"}, "drop": ["old_flag"]}]
```

Key names are `[a-z][a-z0-9_]{0,31}`, at most 64 keys per area.

| Type | Value | `max_bytes` (default) |
|---|---|---|
| `int` | whole number from -2^53 to 2^53 (exact as a Lua 5.0 number), kept as decimal text | not used (8) |
| `string` | UTF-8 text without NUL bytes | 255 |
| `bitset` | raw bytes; bit `n` is bit `n % 8` of byte `n / 8` | 256 |
| `json` | one JSON value, kept as text | 1024 |

`max_bytes` is 1 to 65536. Limits per addon: the `max_bytes` of one area add up to at most 262144, and so do the stored values
of one addon in one area for one owner. `tools/check.py` and `ParseManifest` refuse a manifest above that; the store refuses
a value that does not fit.

## Schema version and conversion

`store_version` (default 1) is the version of the declared keys. Every row records the version it was written under. A
change of the declaration that old rows do not fit raises `store_version` by at least one, in a new minor version of the
addon (see `versioning.md`); there is no way back.

`store_convert` says how rows of an older version become rows of the next one, declaratively: one step turns version `from`
into `from + 1` in one area; `rename` maps old key names to new ones, `drop` deletes keys. Everything else stays. A row is
converted when the host loads it, step by step up to the current version, before any quest or event sees it. The converted rows
are stored again (the old key is deleted), so a player who comes back weeks after an update is converted at the login.
A converted value still has to fit the type and size of its new key, otherwise it is dropped. When the new name already
holds a value, that value wins. To change the type of a key, declare a new key and drop the old one.

Rows with a newer version than the declaration (the addon was rolled back), rows of an addon that is not loaded and rows of
keys that are not declared are not shown to the addon and stay in the database untouched.

## Quest functions

Granted by `store.player`, `store.account` and `store.world`; the addon is the one whose quest runs.

| Call | Result |
|---|---|
| `addon.store_get(area, key)` | `int`: a number, 0 when unset; `string`, `json`: a string, `""` when unset; `bitset`: the bytes as a string |
| `addon.store_get(area, key, bit)` | `bitset`: 1 or 0 |
| `addon.store_set(area, key, value)` | a number for `int`, a string for the other types; `nil` deletes the key |
| `addon.store_set(area, key, bit, 1)` | `bitset`: sets (1) or clears (0) one bit |

`area` is `"player"`, `"account"` or `"world"`. `store_set` returns `true`, or `false` and the reason when the declaration
refuses the value (undeclared key, wrong type, too large). Nothing is written then. `player` and `account` need a
character; `store_get` returns `nil` for an undeclared key.

A write that does not change the value, and `store_set(area, key, nil)` on a key that holds nothing, is accepted and does
nothing. The host limits the writes of one addon (the M2MP game core: 20 a second, burst 40, per core); a write over the limit
fails with a reason and counts as an error for the emergency brake (`brake.md`), which switches the addon off when that
repeats. A switched-off addon cannot write.

Values come from quests on the server only. The client cannot read or write the store; a value that reaches the client goes
through a channel message the addon declares (`channel.md`).

## Host side

The core holds the declarations (`StoreCatalog::Add(id, manifest.store, approvedRights)`, which drops the areas whose right
was not granted) and the values of one owner (`StoreSet`). The host:

1. loads the rows of an owner from its database and calls `StoreSet::Load(rows)`; it writes what `TakeChanges()` returns
   after a load (converted rows) and after every `Set` or `Clear`;
2. stores the `player` changes with the character's save and at logout, the `account` changes at once, and sends `world`
   changes through one process that distributes them to every core (`Apply` takes a change from the database);
3. exposes `Get`, `Set` and `Clear` to the quests of the addon whose quest runs;
4. deletes the rows of a character (area `player`, owner the player id) when the character is deleted, and the rows of an account
   (area `account`) when the account is deleted, and drops its cached rows.

A change counts as written only when the database took it: the writing process keeps a refused change (`PendingWrites`), serves
it to readers and tries again; what it cannot keep any more (limit of keys and bytes) it reports to the core that
made the change, with area, owner and key: the core drops its value, takes the stored one and counts an error.
Several changes of one key can be under way at once, so every change carries a generation number per area, owner and key
that the writing process sends back with its answer. A core applies a refusal, and the stored value that follows it, only
when the generation is still the newest it sent for that key; a late answer to an older change must not touch a newer value.
`StoreSet::HasChange` tells whether a newer change of the key still waits for `TakeChanges`. The game core and the writing
process have to be updated together when this field is introduced. A failed first query must not be treated as an empty table. The lengths of every packet of
rows are checked against the length the transport delivered.

The reference host (`docs/integration-server.md`, section "Data store") does this with one table and three packets.
