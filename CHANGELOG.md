# Changelog

All notable changes. Format after Keep a Changelog.

## [Unreleased]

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
