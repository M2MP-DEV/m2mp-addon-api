# Rights

An addon asks for rights in `permissions`; the operator approves them. Each right has a review level that decides who
must look at an addon before a marketplace lists it: `low` automatic checks only, `mid` a reviewer reads the data and
texts, `high` a reviewer reads all code. The table is `spec/rights.tsv`; the version below is generated from it
(`tools/gen_docs.py`).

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
| `gold.change` | high |
| `ops.data_write` | high |
| `ops.text_write` | high |
<!-- END rights -->

The functions behind a right are the host's: `m2mp::addon::QuestPolicy::Configure` takes a table of rows
`right<TAB>function` (`pc.give_item` for a table function, `say` for a global). Every addon gets the rows of the right
`base` and of its approved rights. The project ships the rights and levels above, not the function rows.
