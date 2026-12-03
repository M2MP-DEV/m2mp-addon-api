# M2MP Addon API

An addon system for Metin2 server and client sources: signed packages, a manifest with rights, a Lua sandbox for
quests, a message channel between client and server, and a small set of tools to build, check, sign and install
addons.

**Status:** version 0.2.0 (pre-release), API level 1. Interfaces may still change before 1.0.

## What it is

| Layer | What it gives you |
|---|---|
| Format | `addon.json` manifest, M2PK package container with Ed25519 signatures, signed marketplace index with a ban list |
| Tools | `check`, `pack`, `index`, `submit`, `resolve`, `apply`, `install`, `settings`, `wiki` (Python 3, command line) |
| Server core | dependency resolution, rights, quest sandbox for Lua 5.0, loader, proto check, reload chain, event bus, channel codec, data store, emergency brake (C++17, no engine types) |
| Client | `addonloader`, `addonhooks` and `addonchannel` (Python 2.7 and 3) |

## Status of the parts

Built and covered by tests: manifest and package format (with a C++ reader), all tools, resolution (C++ and Python, shared cases), quest
sandbox and quest policy, loader, proto check, reload chain, `EventBus` (notify and veto events, bots skipped, error and
time statistics), `Brake` and `WriteLimiter` (error window, time budget, store write limit), `Channel` (typed messages, session table, size and rate limits), data store (`StoreSet`: types, sizes, limits, conversion of old rows), client loader, hooks and channel module.

Not finished:

- The host side of events and channel. The core decides and encodes; the host fires the events at the right places in
  its game code and carries the channel payload in its own packets. The M2MP game core fires `login`, `logout`, `kill`,
  `item_acquired`, `before_item_use`, `before_exchange_item`, `before_equip` and `message` (the channel, packets 128 and
  148, with `addon.send` and the client module `addonchannel`); the other events in `spec/events.tsv` stay `planned` until
  a host implements them.
- The host side of the emergency brake. `Brake` decides (errors in a window, event time over several minutes) and `WriteLimiter`
  limits store writes; both are built and tested. What a stop does (quests, subscriptions, channel message, store, status,
  error report, the message to the other cores) is the host's; the M2MP game core does it and sends the P2P packet. Not tried in a
  running game yet.
- The package reader (`m2mp/addon/package.h`) is optional: it is built only when libsodium is found (libzstd for
  zstd entries). The host still decides where packages lie and calls the reader from `ILoaderHost::CheckIntegrity`.
- Data layers beyond the plain-text example (`tools/apply.py lines`) are written by the host.

## First steps

`docs/tutorial.md` builds the example `examples/tally` (two quests in one file, a login and kill counter in the data store,
a villager who reports it), checks it, signs it with a test key, installs it into an addon folder and switches it on, and
lists what a host should show at each step.

## What it is not

It is not a game server, not a panel, and not a marketplace. A source that uses it writes a small adapter
(`m2mp::addon::IHost` on the server, a pack reader on the client; the core has one for packages) and sets a few hook points. See `docs/`.

## Requirements

- Tools and tests: Python 3.10 or newer. `tools/pack.py`, `install.py`, `index.py` and the market tools need the
  packages `PyNaCl` and `zstandard` (`python3 -m pip install -r requirements.txt`); the other tools use the standard
  library only.
- Server core: a C++17 compiler and CMake 3.16 or newer (a plain compiler call works too, see
  `docs/integration-server.md`). RapidJSON (the build fetches a pinned commit unless `M2MP_ADDON_RAPIDJSON_DIR` is
  set). The quest sandbox needs the Lua 5.0 headers and library of the host source. The package reader is optional: it needs
  libsodium, and libzstd for zstd entries; without them the core builds without the reader.
- Client: Python 2.7 or 3, no further packages.
- Tests: a C and a C++ compiler for the Lua and C++ tests; the Lua 5.0.3 copy under `tests/lua/vendor` is for the tests only.

## Quick start

```
python3 tools/check.py examples/hello
python3 tools/pack.py build examples/hello out --unsigned
sh tests/run_all.sh
```

## Documents

`docs/integration-server.md`, `docs/integration-client.md`, `docs/integration-panel.md`, `docs/api-reference.md`,
`docs/manifest.md`, `docs/package-format.md`, `docs/rights.md`, `docs/events.md`, `docs/channel.md`, `docs/store.md`, `docs/brake.md`, `docs/sandbox.md`,
`docs/marketplace.md`, `docs/versioning.md`, `docs/porting.md` (see `CHANGELOG.md`).

## Trademark

Metin2 is a trademark of its owner. This project is not affiliated with, endorsed by or connected to it.

## License

MIT for code and documentation, CC0 for the example content. See `LICENSE` and `NOTICE`.
