# Tutorial: your first addon

This walk-through takes the example `examples/tally` from its source folder to a running addon: check, sign, install,
approve, compile its quests, load it and see it work in the game. Every step says what you should see. The tools steps run
anywhere; the host steps need a game server that integrates this project (`integration-server.md`).

`tally` counts how often a character logged in and how many monsters it defeated, and a villager reports the numbers. It
uses two events (`login`, `kill`), two values per character in the data store, and two quests in one file.

## Before you start

- Python 3.10 or newer and the packages for signing and packing: `python3 -m pip install -r requirements.txt`
  (`PyNaCl`, `zstandard`).
- For the host steps: a game server with the addon loader, its quest compiler, and a test character. Use a test server,
  not a live one.

The commands run from the root of this repository and use three folders of your choice: `keys/`, `out/` and `addons/`
(the addon folder of the host; take an absolute path for it).

## 1. Look at the example

| File | What it holds |
|---|---|
| `addon.json` | id `tally`, version, the rights `data.texts`, `data.wiki`, `event.login`, `event.kill`, `store.player`, the subscribed events and the two store keys `logins` and `kills` (type `int`) |
| `server/quests/tally.quest` | `a_tally__count` counts in `when addon.login` and `when addon.kill`; `a_tally__report` answers the villager (vnum 9003) |
| `i18n/en.csv`, `wiki/en.json` | name, wiki entry and guide text |
| `LICENSE` | code under MIT, texts under CC0 |

Every quest, state and global name of an addon begins with `a_<id>__`, here `a_tally__` (`sandbox.md`).

## 2. Check it

    python3 tools/check.py examples/tally

You see `examples/tally: ok`. Change something to see a refusal, for example remove `event.kill` from `permissions`: the
check reports `events: subscribing to 'kill' needs the right event.kill`.

## 3. Make a test signing key

    mkdir -p keys
    python3 tools/pack.py keygen keys/test-signing.secret keys/test-signing.public

The tool prints `key id` and 16 hex digits. The secret file is readable by you only; the public file is two lines, a comment
with the key id and the key. A test key is for your own test server. A marketplace signs with its own key, and an operator
trusts only keys they entered themselves.

## 4. Build and verify the package

    python3 tools/pack.py build examples/tally out --key keys/test-signing.secret
    python3 tools/pack.py verify out/tally-1.0.0.m2addon --keys keys/test-signing.public

`build` runs the check again, packs the folder and prints the path of `out/tally-1.0.0.m2addon`. `verify` prints `ok`.
Verified against any other key it prints `signed by an unknown key <key id>`; a changed byte in the package makes it
fail as well (`package-format.md`).

## 5. Install it

    python3 tools/install.py install addons out/tally-1.0.0.m2addon --keys keys/test-signing.public

The tool prints `{"id": "tally", "version": "1.0.0", "action": "installed"}`. In `addons/` you now find `state.json`,
`packages/tally/1.0.0.m2addon`, the unpacked files under `unpacked/tally/1.0.0/` and `backup/`. In `state.json` the
addon is `installed` with no approved rights: installing never switches anything on.

## 6. Approve the rights and switch it on

This is the operator's decision, usually taken in a panel (`integration-panel.md`). By hand, for this test: in
`addons/state.json` put the five rights of `addon.json` into `approved_permissions` of `tally`, set its `state` to
`active` and raise `revision` by one. Write the file under a temporary name and rename it, as a panel does. Then:

    python3 tools/resolve.py addons

prints `tally` under `order` and nothing under `rejected`. Leave out a right and `tally` is rejected, for example with
`permission: not approved: store.player`.

## 7. Compile its quests

The host compiles the quests of an addon at install time (`integration-server.md`, section "Compiling addon quests"),
with a function list of the approved rights only. For `tally` the result is the compiled code of both quests below
`addons/unpacked/tally/1.0.0/quest/object/` and the checksum list `quest/object.list`. With the reference host's
compiler these are seven files: `state/a_tally__count`, `state/a_tally__report`, `addon/login/a_tally__count.start`,
`addon/kill/a_tally__count.start` and three files below `9003/chat/` for the villager. Check that both quests are there. A compiler that keeps only the last quest of a file loses the
counter, and the villager then always reports 0.

## 8. Start the server with the loader on

Switch the loader on, name the absolute path of `addons/` and the file with the trusted public keys (here
`keys/test-signing.public`) in the host's configuration (`integration-server.md`, section "Configuration"), and start
it. Each core logs `revision N, 1 of 1 active addon(s) loaded`, registers the quests `a_tally__count` and
`a_tally__report`, and reports that `tally` listens to `login` and `kill`; `addons/status/<core>.json` shows `tally` with
`"result": "loaded"`. Without the trusted key the addon is refused:
`tally refused: integrity: package: signed by an unknown key <key id>`, and the status file says `rejected` with that
reason.

## 9. See it in the game

1. Log in with a test character. The count of logins is now 1.
2. Defeat a monster. The count of kills goes up by one per monster. Bots and companions do not trigger the event
   (`players_only`, the default).
3. Talk to the villager (vnum 9003) and choose **My tally**. It says `Logins: 1` and `Monsters defeated: <n>`.
4. Log out and in again, and ask again: logins are 2. The values live in the host's database (area `player`,
   `store.md`), not in the quest.

## 10. What a missing right does

Add this line to the `when 9003.chat."My tally"` block, raise the version to `1.0.1`, and repeat steps 2 to 8:

    pc.give_item2(27001, 1)

`tally` does not ask for `item.create`, so the function is not in its environment. The check in step 2 warns about it if
your quest compiler knows the rights table; at run time the villager's answer stops with a Lua error naming `give_item2`
and `a nil value` in the server log, no item is given, and the counter quest goes on working. Each such error counts for
the emergency brake: more than 20 errors in a minute switch the addon off on every core until the operator switches it on
again (`brake.md`). Asking for `item.create` in `permissions` makes the addon a `high` review case (`rights.md`).

## 11. Remove it

Set `tally` to `installed` in `state.json` (raise `revision`), restart, then

    python3 tools/install.py remove addons tally --delete-data

removes the files and the entry. The values in the data store belong to the host, which saves and restores them
(`store.md`).

## Next

- `manifest.md`: every field of `addon.json`.
- `events.md`: all events and the quest side of veto events.
- `store.md`: areas, types, sizes and schema versions.
- `channel.md`: messages between the client part of an addon and its quests.
