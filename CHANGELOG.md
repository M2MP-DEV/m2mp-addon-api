# Changelog

All notable changes. Format after Keep a Changelog.

## [Unreleased]

## [0.3.0] - 2026-12-03

### Added
- Right `item.look` (review level mid): an addon reads, applies and removes the look of an item through host functions.
- Client hooks: `AddTab(place, text, factory)` puts addon content into a window of the host; the host, or an addon that
  owns a window, offers the place with `ProvidePlace(name)`. Without a provider `AddTab` raises `ValueError`.

### Changed
- Client loader: uses the built-in `_ast` module, so a host's Python library need not ship `ast.py`.

## [0.2.0] - 2026-12-03

### Fixed
- Data store: a refused change is dropped on the core that made it (`StoreSet::HasChange` protects a newer one).
- Reference host: waiting `kill` events are delivered one at a time.
- `EventBus::Subscribe` refuses planned events (`EventSpec::sent`); `kill` during an open quest is delivered afterwards.
- `PendingWrites` has a byte limit and goes on behind refused keys; the reference host reports a change it cannot keep.
- Stop files are replaced without following links; an unreadable folder keeps addons off; a stop that cannot be removed stays.
- Emergency brake: stops are kept in files (`SaveStop`, `LoadStops`, `ClearStop`), so a core that starts later keeps a stopped addon off. A new session table starts again on the client (`SwitchOnAll`); the host repeats the "switched off" message.
- Data store: `PendingWrites` keeps changes the database refused until a write takes them.
- Reference host: the lengths of store packets are checked against the transport; `addon.send` refuses too long texts and lists before copying them; `logout`, `kill`, `before_item_use` and `before_equip` are sent (`implemented`).

### Changed
- CI: the Python 2.7 job also runs the channel test; the docs job checks every example, not only `hello`.
- README: status of the parts brought up to date (events the reference host fires, RapidJSON from a pinned commit).
- Client `addonchannel.py`: text and byte conversion with own helpers, so it works on Python 2 runtimes without the `encodings` package.
- Core CMake: `M2MP_ADDON_SODIUM_LIB` and `M2MP_ADDON_ZSTD_LIB` now win over pkg-config (a host with its own libraries no longer links a second copy). The M2MP platform dropped its own M2PK reader and uses `m2mp::addon::pack::Reader` everywhere (`docs/package-format.md`).

### Added
- `docs/tutorial.md` and the example `examples/tally`: an addon from check to signed package, install and switching it on,
  with the expected result at each step (two quests in one file, store, `login` and `kill` events).
- Docs: `rights.md` says what a missing right does (`item.create` as example); `store.md` describes the generation per key
  that keeps a late refusal from dropping a newer value; `integration-server.md` has a section on compiling addon quests
  (every quest of a file, prefix rule, checksum list `quest/object.list`).
- Brake defaults measured with `tests/lua/bench_brake.cpp` (`BENCH=1`): event time 6 s per minute for 2 minutes, store writes 100/s with burst 1000; results in `docs/brake.md`.
- Docs: the `item_acquired` reasons of the reference host are listed with stable names (`mail`, `guild_storage`, `player_shop`, `quest` added); `store.md` says a host deletes the rows of a deleted character and account.
- Emergency brake (`docs/brake.md`): `Brake` (one decision object per core: more than N errors in a window, or the event time over a budget for several minutes in a row; stop with reason, remembered until `Reactivate`), `WriteLimiter` (token bucket for data store writes), `BrakeReportJson` (error report with `component=addon:<id>`); `QuestPolicy` counts its errors in the host's brake (`SetBrake`) and gets `Stop` and `Resume`; `EventBus::Suspend` and `Resume`; `Loader::SetBrakeState` writes the object `brake` into the status file. `StoreSet::Set` and `Clear` accept a write that changes nothing without a change. Tests `brake_test`, and additions to `events_test`, `loader_test`, `store_test` and `policy_test`. The M2MP game core stops quests, subscriptions, channel and store writes of the addon on every core through one P2P packet and writes the error report.
- Data store (`docs/store.md`): the manifest fields `store`, `store_version` and `store_convert` (schema version and declarative conversion: rename, drop) are read by `ParseManifest` (`Manifest::store`, `LoadedAddon::store`); core classes `StoreCatalog` and `StoreSet` check type, size and the limit per addon, convert rows of older versions on load and collect the changes the host writes; `tools/check.py` and the schema check sizes and conversion steps; test `store_test`. The M2MP game core implements the three areas and the quest functions `addon.store_get` and `addon.store_set`.
- Addon channel, host side: the event `message` (`implemented`) delivers a message to the addon it belongs to (`EventBus::Fire` takes an optional addon id); `Loader::Manifests()` and `ManifestTexts()`; `Field::kind` tells a number, a text and a list apart after `Decode`. Client: `addonchannel.py` (reads the table, decodes with the manifest of the pack, sends), `addonhooks.on_message`, `SwitchOff`, `hooks.AddMessageHandler` and `hooks.Send`; test `test_client_channel.py` under Python 2.7 and 3. Docs: `channel.md`, `integration-server.md`, `integration-client.md`.
- Quest side of events: `qc --addon <id>` accepts `when addon.<event>`; `Loader::Subscriptions()` hands the manifest subscriptions to the host; `Loader::SetEventStats` writes the time per addon and event into the status file. Field `target` of `exchange_done` and `before_exchange_item` is now `target_pid`; `login`, `item_acquired` and `before_exchange_item` are `implemented` in the reference host.
- Manifest field `events`: an addon subscribes to events of the core (name, `players_only`); `tools/check.py` checks event names, duplicates and rights, and the declared `messages` (types, bounds, size).
- Core: `ParseManifest` reads `events` and `messages`; `CollectSubscriptions` and `ChannelAddons` hand them to `EventBus` and `Channel` in load order; test `declarations_test`.
- Example `hello` subscribes to `login`.
- Core: `m2mp::addon::pack::Reader`, a C++ reader for `.m2addon` packages (signature against trusted keys, table and file hashes, path rule `addon/<id>/`, size and zip-bomb limits, zstd). Optional: `M2MP_ADDON_WITH_PACKAGE` (libsodium) and `M2MP_ADDON_WITH_ZSTD` (libzstd); test `package_test`.

## [0.1.0] - 2026-12-02

### Fixed
- C++ build without `M2MP_ADDON_RAPIDJSON_DIR`: RapidJSON is fetched from a pinned commit with checksum (the v1.1.0 release no longer compiles with current GCC); CI actions moved to versions that run on Node 24.
- `test_index.py`: the package with another hash really differs now (it replaced the last byte with 0, which failed about once in 256 runs).

### Added
- Project skeleton.
- Index header for hosted marketplaces (serial, validity, key rollover) and per-version fields; `index.py verify --fresh`.
- Core: `EventBus` (events to subscribed quests: notify and veto, bots skipped, busy quests counted, time per add-on) and `Channel` (typed addon messages: session table, encode and decode with limits, rate limits); tests `events_test`, `channel_test`.
- `market_review.py`: checks a package on the reviewers' machine (limits against decompression bombs, unpack, check, submit) and reports to a marketplace service.
- `market_release.py`: downloads checked candidates, builds the signed index with the next serial, pushes it to the service; `due` reminds of re-signing.
- `resolve.plan_install` with shared cases; marketplace interface specification and cases (`spec/market-api.yaml`).
