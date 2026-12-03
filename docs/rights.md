# Rights

An addon asks for rights in `permissions`; the operator approves them. Each right has a review level that decides who
must look at an addon before a marketplace lists it: `low` automatic checks only, `mid` a reviewer reads the data and
texts, `high` a reviewer reads all code. The table is `spec/rights.tsv`; the version below is generated from it
(`tools/gen_docs.py`).

## A right that is not granted

A right stands for the quest functions it unlocks; the host's rights table maps each function to its right (the M2MP game
core reads it from a tab-separated file with the columns `right` and `function`; the right `base` is for everybody). In the
environment of an addon quest a function whose right is not approved is not there at all. For example, without
`item.create` the call `pc.give_item2(27001, 1)` stops that quest run with the Lua error
``attempt to call field `give_item2' (a nil value)`` (Lua 5.0 wording); `type(pc.give_item2)` is `"nil"`. The error counts for the
emergency brake (`brake.md`), other quests and addons go on. An addon that needs such a function lists the right in
`permissions`, and the operator approves it; `tools/check.py` and a quest compiler that knows the rights table warn about
calls outside the requested rights before the addon is packed.

## The rights

`item.look` guards host functions only: the library has no item model of its own. A host that offers it checks every
application itself (kind of item, class, ownership, price) and never takes a value from the client.

<!-- BEGIN rights -->
| Right | Review level |
|---|---|
| `data.texts` | low |
| `data.wiki` | low |
| `client.assets` | low |
| `event.login` | low |
| `event.level_up` | low |
| `data.items` | mid |
| `data.mobs` | mid |
| `data.drops` | mid |
| `data.shops` | mid |
| `data.groups` | mid |
| `data.spawns` | mid |
| `store.player` | mid |
| `store.account` | mid |
| `store.world` | mid |
| `client.ui` | mid |
| `cmd.gm` | mid |
| `event.logout` | mid |
| `event.kill` | mid |
| `event.item_acquired` | mid |
| `event.item_equipped` | mid |
| `event.exchange_done` | mid |
| `event.map_enter` | mid |
| `event.tick` | mid |
| `client.python` | high |
| `net.messages` | high |
| `event.before_item_use` | high |
| `event.before_exchange_item` | high |
| `event.before_equip` | high |
| `item.create` | high |
| `item.remove` | high |
| `item.look` | mid |
| `gold.change` | high |
| `ops.data_write` | high |
| `ops.text_write` | high |
<!-- END rights -->

The functions behind a right are the host's: `m2mp::addon::QuestPolicy::Configure` takes a table of rows
`right<TAB>function` (`pc.give_item` for a table function, `say` for a global). Every addon gets the rows of the right
`base` and of its approved rights. The project ships the rights and levels above, not the function rows.
