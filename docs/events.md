# Events

Events are fixed points where the core calls quests of subscribed addons. Two kinds exist: notifications (after the
fact, dialogs allowed) and vetoes (before an action, synchronous, no dialogs, the quest may refuse or change a value
inside limits the event declares).

The first events are `login`, `item_acquired` and `before_exchange_item`; further events follow when a concrete addon
needs them. The list is `spec/events.tsv`; the table below is generated from it.

<!-- BEGIN events -->
| Event | Kind | Fields | Changeable | Right | Status |
|---|---|---|---|---|---|
| `login` | notify | - | - | `event.login` | planned |
| `logout` | notify | - | - | `event.logout` | planned |
| `kill` | notify | vnum | - | `event.kill` | planned |
| `level_up` | notify | level | - | `event.level_up` | planned |
| `map_enter` | notify | map | - | `event.map_enter` | planned |
| `item_acquired` | notify | vnum, count, reason | - | `event.item_acquired` | planned |
| `item_equipped` | notify | vnum | - | `event.item_equipped` | planned |
| `exchange_done` | notify | target | - | `event.exchange_done` | planned |
| `tick` | notify | - | - | `event.tick` | planned |
| `before_item_use` | veto | vnum | - | `event.before_item_use` | planned |
| `before_exchange_item` | veto | vnum, count, target | - | `event.before_exchange_item` | planned |
| `before_equip` | veto | vnum | - | `event.before_equip` | planned |
| `message` | notify | name, data | - | `net.messages` | planned |
<!-- END events -->

Events reach subscribers only. Bots and companions are skipped unless the subscription is created with
`playersOnly = false` (`Subscription` in `core/include/m2mp/addon/events.h`). The host decides what a bot is
(`IEventHost::IsBot`, see `integration-server.md`) and creates the subscriptions; the manifest has no subscription field yet.

The core is built and tested (`EventBus`, `tests/cpp/events_test.cpp`). The status column says `planned` for every event
until a host fires it from its game code.
