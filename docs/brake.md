# Emergency brake

An addon that throws errors in a loop or eats the server's time is switched off while the server runs, on every game core,
and the operator is told. The decision is one small class in the core (`core/include/m2mp/addon/brake.h`); what a stop means
in the game is the host's job.

## What stops an addon

| Cause | Rule | Default | Fed by |
|---|---|---|---|
| Errors | more than `errorsPerWindow` errors of one addon inside `windowSeconds` | 20 in 60 seconds | `QuestPolicy::OnError` (every failed quest run, condition or event), and every refusal the host counts as an error, for example the store write limit |
| Time | the events of the addon took more than `budgetMicrosPerMinute` in each of `budgetMinutes` minutes in a row | 6 s per minute, 2 minutes | the per-minute sums of `EventBus::TakeStats()`; a quiet minute ends the streak |

There is one counter per cause. `QuestPolicy` keeps no counter of its own once it uses the host's brake: `SetBrake(&brake)`
hands it the one the rest of the host feeds (without it the policy uses a private brake with the old budget, 20 errors in a
minute). The time budget uses the statistics the event bus keeps anyway; a budget of 0 switches it off.

## The class

```cpp
m2mp::addon::Brake brake(config);                 // BrakeConfig: errorsPerWindow, windowSeconds, budgetMicrosPerMinute, budgetMinutes
m2mp::addon::BrakeStop stop;
if (brake.OnError("hello", nowSeconds, stop))      // true once, for the error that is one too many
	host.SwitchOff(stop.addon, stop.reason);
for each running addon, once a minute:
	if (brake.OnMinute(id, microsOfThatMinute, stop)) host.SwitchOff(stop.addon, stop.reason);
brake.MarkStopped(id, reason);                     // a stop that another core decided
brake.IsStopped(id); brake.Stopped();              // addon -> reason
brake.Reactivate(id);                              // the operator switched it on again; the counters start from zero
```

`WriteLimiter` is a token bucket per addon for writes to the data store (`rate` per second, burst `burst`; default 100 and 1000).
The host calls `Allow(addon, nowMillis)` before a write and counts a refusal as one error for the brake. A write that does not
change the value (`StoreSet::Set` with the stored value, `Clear` of a key that holds nothing) is accepted without a change
and should not be counted against the limit.

`BrakeReportJson(stop, core, version, unixTime)` is the text of the error report: one JSON object with the format
`brake-report/1`, `component` (`addon:<id>`), `addon_version`, `core`, `reason` and `time`.

## What the host does on a stop

In this order, on the core that decided, and the same without the report and the message to the others on every other core:

1. Stop the quests of the addon (`QuestPolicy::Stop(id)`): no quest of it starts, no condition holds.
2. Skip its event subscriptions (`EventBus::Suspend(id)`): no cost, nothing counted.
3. Tell the clients (`EncodeDisabled(id)`, channel session 0 message 2): they hide its buttons.
4. Refuse its writes to the data store.
5. Write the addon into the status file (`Loader::SetBrakeState(brake.Stopped(), now)`, the object `brake` of
   `status/<core>.json`: addon, reason, time), so a panel shows it.
6. Write the error report with `component=addon:<id>` where the panel's error tracker takes it from.
7. Send one packet to every other core with the addon id and the reason; each applies steps 1 to 5 (and ignores it if it did
   already).

## Switching on again

Nothing is automatic. The operator reloads the addons (`/reload addons`, on every core): for each stopped addon the host calls
`Brake::Reactivate`, `QuestPolicy::Resume`, `EventBus::Resume`, resets its write bucket and sends the clients the session table
once more, so they show its buttons again. A restart does not switch anything on: the host keeps every stop in a file
(`SaveStop`, `LoadStops`, `ClearStop` on reload) and applies it after loading the addons. A folder that cannot be read
keeps every addon off, and an addon whose stop file cannot be removed is not switched on. A client that enters later gets
message 2 for every stopped addon right after the session table. An addon that still throws errors is stopped again by the
next run of errors.

## The M2MP game core

Configuration (`ADDON_*` in the game config; 0 or a missing line means the default, `ADDON_BRAKE_TIME_MS 0` and
`ADDON_STORE_RATE 0` switch the check off):

| Key | Default | Meaning |
|---|---|---|
| `ADDON_BRAKE_ERRORS` | 20 | errors allowed inside the window |
| `ADDON_BRAKE_WINDOW` | 60 | window in seconds |
| `ADDON_BRAKE_TIME_MS` | 6000 | event time per minute an addon may use |
| `ADDON_BRAKE_TIME_MINUTES` | 2 | minutes in a row over that time |
| `ADDON_STORE_RATE` | 100 | store writes per second and addon on one core |
| `ADDON_STORE_BURST` | 1000 | burst of the write limit |

The message to the other cores is the P2P packet `HEADER_GG_ADDON_BRAKE` (39). The error report is a file
`reports/<core>-<time>-<id>.json` in the addon folder; the panel takes it over as an error report with the component
`addon:<id>` (an id that is not installed becomes `core`).

## How the defaults were measured

`tests/lua/bench_brake.cpp` (`BENCH=1 sh tests/lua/run.sh`, built with `-O2`) runs typical addon handlers as event
subscriptions through the path of the host: `EventBus::Fire`, a coroutine, `QuestPolicy::PrepareChunk` and `BeforeResume`
(sandbox environment, instruction hook armed with the limit of 1,000,000), `lua_resume`. Vendored Lua 5.0.3, Apple M-series
Mac, one thread, steady clock, 20,000 to 100,000 runs per handler (150 for the runaway). The chunk is compiled once, as the
host does with a quest. A real core adds the cost of its own quest and character code; the numbers are the part of the
addon.

| Handler (one run, including event bus timing) | Median | p99 |
|---|---|---|
| login greeter (table reads, `string.format`, one call) | 0.75 us | 2.9 us |
| item_acquired counter (lookup, arithmetic, table write) | 0.42 us | 2.4 us |
| veto check (compare two fields, return) | 0.42 us | 2.4 us |
| heavy: loop of 200 with string operations | 93 us | 128 us |
| runaway, ends at the instruction limit (1,000,000) | 2.8 ms | 3.2 ms |

| Bookkeeping of the brake | Cost |
|---|---|
| `EventBus::Fire` with an empty subscriber (two clock reads, statistics) | 53 ns |
| `Brake::OnError`, `OnMinute`, `WriteLimiter::Allow` | 12 ns, 6 ns, 5 ns |

The bookkeeping is far below the cost of one handler run (under 10%), so counting everything is free.

Assumptions for a full core: 1000 players, about 6 item pickups per player and minute (6000 `item_acquired`, 60 logins and
100 veto checks per minute) and one addon subscribed to all of them. Even with the heavy handler on every pickup that is
about 0.56 s of event time per minute (1% of a core); with the light handlers it is 5 ms.

- Time: 6 s per minute (10% of a core) is more than 10 times the busy heavy case, and a runaway that stays just under the
  instruction limit (2.8 ms per run) reaches it with 2,200 events per minute. Two minutes in a row ride out a short burst
  (a mass login after a restart) and stop a real hog within two minutes. 5 minutes was too slow.
- Errors: a healthy addon throws a few errors an hour. A runaway that hits the instruction limit or a bug in a common event
  throws an error with every event, so 20 in 60 seconds stops it in seconds.
- Store: a counter addon that writes on every pickup needs about 10 writes per second on average and about 70 at the peak of
  1000 players, so 20 per second (the first start value) would stop a healthy addon. 100 per second is ten times the average;
  the burst of 1000 lets one write per player of a mass login through without counting an error. A runaway is refused after
  the burst, each refusal is an error, and the error rule stops it. The cost of the database packets was not measured here.

Measure again after a change of the Lua build, the hook step or the instruction limit, and set the values in the game
config (`ADDON_BRAKE_*`, `ADDON_STORE_*`) if the host's costs differ.
