# M2MP Addon API

An addon system for Metin2 server and client sources: signed packages, a manifest with rights, a Lua sandbox for
quests, a message channel between client and server, and a small set of tools to build, check, sign and install
addons.

**Status:** version 0.1.0, API level 1, not yet released. Interfaces may still change before 1.0.

## What it is

| Layer | What it gives you |
|---|---|
| Format | `addon.json` manifest, M2PK package container with Ed25519 signatures, signed marketplace index with a ban list |
| Tools | `check`, `pack`, `index`, `submit`, `resolve`, `apply`, `install`, `settings`, `wiki` (Python 3, command line) |
| Server core | dependency resolution, rights, quest sandbox for Lua 5.0, loader, proto check, reload chain, event bus, channel codec (C++17, no engine types) |
| Client | `addonloader` and `addonhooks` (Python 2.7 and 3) |

## Status of the parts

Built and covered by tests: manifest and package format, all tools, resolution (C++ and Python, shared cases), quest
sandbox and quest policy, loader, proto check, reload chain, `EventBus` (notify and veto events, bots skipped, error and
time statistics), `Channel` (typed messages, session table, size and rate limits), client loader and hooks.

Not finished:

- The host side of events and channel. The core decides and encodes; the host still has to fire the events at the
  right places in its game code and to carry the channel payload in its own packets. All events in `spec/events.tsv` are
  marked `planned` until a host implements them.
- The addon data store (`store` in the manifest) is declared in the manifest only; the core has no code for it.
- The emergency brake: the channel can encode the "addon switched off" message, but nothing in the core decides when.
- A C++ reader for packages. The core does not read `.m2addon` files; the host's `ILoaderHost::CheckIntegrity` has to
  do that (the format is in `docs/package-format.md`, the reference implementation is `tools/m2pk.py`). A host that
  verifies packages itself needs libsodium; the core does not.
- Data layers beyond the plain-text example (`tools/apply.py lines`) are written by the host.

## What it is not

It is not a game server, not a panel, and not a marketplace. A source that uses it writes a small adapter
(`m2mp::addon::IHost` on the server, a pack reader on the client) and sets a few hook points. See `docs/`.

## Requirements

- Tools and tests: Python 3.10 or newer. `tools/pack.py`, `install.py`, `index.py` and the market tools need the
  packages `PyNaCl` and `zstandard` (`python3 -m pip install -r requirements.txt`); the other tools use the standard
  library only.
- Server core: a C++17 compiler and CMake 3.16 or newer (a plain compiler call works too, see
  `docs/integration-server.md`). RapidJSON (the build fetches version 1.1.0 unless `M2MP_ADDON_RAPIDJSON_DIR` is
  set). The quest sandbox needs the Lua 5.0 headers and library of the host source. The core itself does not use
  libsodium or zstd.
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
`docs/manifest.md`, `docs/package-format.md`, `docs/rights.md`, `docs/events.md`, `docs/channel.md`, `docs/sandbox.md`,
`docs/marketplace.md`, `docs/versioning.md`, `docs/porting.md` (see `CHANGELOG.md`).

## Trademark

Metin2 is a trademark of its owner. This project is not affiliated with, endorsed by or connected to it.

## License

MIT for code and documentation, CC0 for the example content. See `LICENSE` and `NOTICE`.
