# Events

Events are fixed points where the core calls quests of subscribed addons. Two kinds exist: notifications (after the
fact, dialogs allowed) and vetoes (before an action, synchronous, no dialogs, the quest may refuse or change a value
inside limits the event declares).

The reference host sends the events marked `implemented`; a subscription to a `planned` one is refused with a message in the
log. Further events follow when a concrete addon needs them.
`logout` runs when the character leaves a core (also on a change of core); a quest cannot wait there. The list is `spec/events.tsv`; the table below is generated from it.

<!-- BEGIN events -->
| Event | Kind | Fields | Changeable | Right | Status |
|---|---|---|---|---|---|
| `login` | notify | - | - | `event.login` | implemented |
| `logout` | notify | - | - | `event.logout` | implemented |
| `kill` | notify | vnum | - | `event.kill` | implemented |
| `level_up` | notify | level | - | `event.level_up` | planned |
| `map_enter` | notify | map | - | `event.map_enter` | planned |
| `item_acquired` | notify | vnum, count, reason | - | `event.item_acquired` | implemented |
| `item_equipped` | notify | vnum | - | `event.item_equipped` | planned |
| `exchange_done` | notify | target_pid | - | `event.exchange_done` | planned |
| `tick` | notify | - | - | `event.tick` | planned |
| `before_item_use` | veto | vnum | - | `event.before_item_use` | implemented |
| `before_exchange_item` | veto | vnum, count, target_pid | - | `event.before_exchange_item` | implemented |
| `before_equip` | veto | vnum | - | `event.before_equip` | implemented |
| `message` | notify | name, data | - | `net.messages` | implemented |
<!-- END events -->

Events reach subscribers only. Bots and companions are skipped unless the subscription is created with
`playersOnly = false` (`Subscription` in `core/include/m2mp/addon/events.h`). The host decides what a bot is
(`IEventHost::IsBot`, see `integration-server.md`) and creates the subscriptions.

## Subscribing

An addon subscribes in its manifest (see [manifest](manifest.md)):

```json
"permissions": ["event.login"],
"events": [{"name": "login"}]
```

Each subscription needs the right of its event (the Right column above). `players_only` is `true` unless the entry sets it
to `false`. The load order is the order of the resolution, so a veto goes to the addons in that order.
`CollectSubscriptions(order, manifests)` returns one `EventSubscription` per entry, in load order, with `addon` and
`playersOnly` filled; the host sets `quest` and `state` and passes each one to `EventBus::Subscribe`, which refuses an
unknown event name. `tools/check.py` refuses an unknown event, a doubled one and a missing right before that.

The core is built and tested (`EventBus`, `tests/cpp/events_test.cpp`). The status column says `implemented` for an event a
host fires from its game code (the reference host is the M2MP game core: `login`, `item_acquired`, `before_exchange_item` and `message`)
and `planned` for the others.

## The quest side

A quest subscribes with a trigger of the form `addon.<event>`:

```
quest a_hello__welcome begin
	state start begin
		when addon.login begin
			chat("welcome, " .. pc.get_name())
		end
		when addon.item_acquired with event.count >= 5 begin
			chat("a big stack: " .. event.vnum .. " x" .. event.count .. " (" .. event.reason .. ")")
		end
	end
end
```

- The quest compiler accepts `addon.<event>` only with `qc --addon <id>`, writes the state script to
  `object/addon/<event>/<quest>.<state>` and refuses event names that `FindEvent` does not know.
- The host reads those folders for the events the manifest lists and subscribes one `Subscription` per quest state. The
  script runs when the character is in that state (a quest the character has not begun counts as in `start`).
- The fields appear in the read-only table `event` (`event.vnum`, `event.count`, `event.reason`, ...).
- A notification runs like an ordinary quest event; dialogs are allowed. It is left out and counted when a quest of the
  character is open.
- A veto (`before_...`) runs at once in its own coroutine. `say`, `select`, `input`, `wait`, `confirm` and timers raise an
  error there. `event.veto()` refuses the action; `event.set(field, value)` changes a field the event lists as changeable
  (none of the first events has one). An error or the instruction limit counts as no veto and as an error of the addon.
- `message` delivers a message of the addon channel (see [channel](channel.md)) to the addon it belongs to and to no other:
  `event.name` is the message name and `event.data` a read-only table with the decoded fields (numbers, texts, and lists as
  plain tables of numbers). The right is `net.messages`, not `event.message`.
- `item_acquired` reasons of the reference host (stable names): `pickup` (from the ground), `npc_buy` (NPC shop), `trade` (exchange window,
  both sides), `quest` (`pc.give_item`, `pc.give_or_drop_item`; delivered when the character's quest run has ended, so the receiving
  quest is not busy), `craft` (cube), `storage` (safebox and mall), `mail` (item taken out of a letter), `guild_storage` (taken out of
  the guild storage), `player_shop` (bought in a player's shop, or taken out of an offline shop's safebox). `mail` and `guild_storage`
  fire after the database confirmed the take-out.
- Time per addon and event (calls, microseconds, errors, skipped) is written once a minute under `events` in the host's
  status file (`Loader::SetEventStats`).
