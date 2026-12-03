# Server integration

This guide takes a server developer from an empty checkout to a game core that loads addons. The core is a C++17
library without engine types; everything it needs from the game goes through a few small interfaces that you implement.
The adapter is typically three small files (loader, quests, reload) plus about ten inserted calls in the quest system.

Examples use `extern/m2mp-addon-api` as the location of the project. Class names are in `m2mp::addon`.

## 1. Get the code

Either copy the folder into your tree, or add it as a subtree:

```
git subtree add --prefix=extern/m2mp-addon-api <repository url> <tag> --squash
```

Only `core/` is needed at run time. Keep `spec/` and `tools/` next to it; the panel and your build scripts use them.

## 2. Build

### With CMake (3.16 or newer)

```
set(M2MP_ADDON_LUA_INCLUDE_DIR /path/to/your/lua5.0/include)   # enables the quest sandbox
set(M2MP_ADDON_RAPIDJSON_DIR   /path/to/rapidjson/include)      # optional; otherwise a pinned commit is fetched
set(M2MP_ADDON_NO_TESTS ON)                                      # optional; skips the project's own tests
add_subdirectory(extern/m2mp-addon-api/core m2mp_addon_core)
target_link_libraries(game PRIVATE m2mp_addon_core)
```

The target compiles with `cxx_std_17` and exports `core/include` as an include path. Link your own Lua library into the
game binary; the core only needs the Lua headers. Without `M2MP_ADDON_LUA_INCLUDE_DIR` the quest sandbox and quest
policy are left out.

### Without CMake

Compile these files with `-std=c++17`, add `core/include` to the include path, and RapidJSON (`include/`) as a system
include path:

| Source | Part | Needs |
|---|---|---|
| `core/src/resolve.cpp` | manifests, state, resolution | RapidJSON, `channel.cpp` (field types of `messages`), `store.cpp` |
| `core/src/loader.cpp` | loader | RapidJSON |
| `core/src/proto_check.cpp` | check before a proto swap | |
| `core/src/reload.cpp` | reload chain | |
| `core/src/events.cpp` | event bus | |
| `core/src/channel.cpp` | channel codec | |
| `core/src/store.cpp` | data store (also needed by `resolve.cpp`) | RapidJSON, `channel.cpp` (UTF-8 check) |
| `core/src/lua_sandbox.cpp`, `core/src/quest_policy.cpp` | quest sandbox and policy | Lua 5.0 headers |

The Lua sources may be compiled as C or C++ depending on how your host builds Lua; the headers are used through
`#include <lua.h>`, so match your host's linkage (`extern "C"` wrapper or a C++ build of Lua).

## 3. Implement the host interfaces

The classes are declared in `core/include/m2mp/addon/host.h`, `loader.h`, `reload.h` and `events.h`. A host class derives
from the most specific one it needs; the base `IHost` is shared. The skeleton below shows the signatures; the bodies are
placeholders for your engine's functions (`MyLog`, `MyReadFile` and so on stand for your own code).

```cpp
#include <m2mp/addon/loader.h>
#include <m2mp/addon/reload.h>

class AddonLoaderHost : public m2mp::addon::ILoaderHost
{
public:
	// IHost
	void Log(int level, const std::string& text) override { MyLog(level == m2mp::addon::LOG_ERROR, text); }
	long long NowSeconds() override { return MySteadySeconds(); }
	bool ReadFile(const std::string& path, std::string& out) override { return MyReadWholeFile(path, out); }
	// ILoaderHost
	std::string AddonDir() override { return MyAddonFolderAbsolute(); }
	std::string CoreName() override { return "game1"; }              // names status/<core>.json
	long long UnixTime() override { return MyUnixTime(); }
	std::map<std::string, std::string> HostSystems() override { return MySystemVersions(); }   // "core.<name>" -> "x.y.z"
	std::string CheckIntegrity(const std::string& id, const std::string& version, bool& unsignedPackage) override;
	bool PathExists(const std::string& path) override { return MyPathExists(path); }
	bool WriteFileAtomic(const std::string& path, const std::string& text) override;   // temporary file, then rename; creates the folder
};

class AddonReloadHost : public m2mp::addon::IReloadHost
{
public:
	void Log(int level, const std::string& text) override;
	long long NowSeconds() override;
	bool ReadFile(const std::string& path, std::string& out) override;
	unsigned RequestProtoReload(unsigned revision) override;                                   // ticket, never 0; 0 = cannot ask now
	bool TakeProtoOutcome(unsigned ticket, bool& ok, std::string& reason) override;            // true once the result is there
	unsigned AppliedProtoRevision() override;
	void ReportReload(unsigned revision, const std::string& area, bool ok, const std::string& reason) override;
};
```

What the less obvious members must do:

- `CheckIntegrity` returns an empty string when the folder `unpacked/<id>/<version>/` is exactly what the package
  `packages/<id>/<version>.m2addon` holds, otherwise a short fault text (it ends up in the status file as the reason).
  Set `unsignedPackage` for a development package without a signature and refuse such packages unless the operator allowed
  them. Use the package reader of the core
  (`m2mp/addon/package.h`, built with `M2MP_ADDON_WITH_PACKAGE`; see `package-format.md`): open the package with the
  trusted keys of the host, `setAddonId(id)`, then compare every entry with the file of the unpacked folder (`read` checks
  signature, table and file hash) and check that the folder holds no file that the package does not. Without the reader
  verify the same with your own code. A host that accepts everything here gives up the signature
  guarantee.
  A sketch (error handling and the folder walk are the host's):

  ```cpp
  std::string Host::CheckIntegrity(const std::string& id, const std::string& version, bool& unsignedPackage)
  {
  	namespace pack = m2mp::addon::pack;
  	pack::Reader reader;
  	reader.setAddonId(id);
  	if (!reader.open(root + "/packages/" + id + "/" + version + ".m2addon", trustedKeys, allowUnsigned))
  		return std::string(pack::errorName(reader.errorCode())) + ": " + reader.error();
  	unsignedPackage = !reader.isSigned();
  	for (const pack::Entry& e : reader.entries())
  	{
  		std::vector<uint8_t> inPackage, onDisk;
  		if (!reader.read(e, inPackage)) return reader.error();
  		// path on disk: the entry without "addon/<id>/"; the entry "license" is the file LICENSE
  		if (!ReadDiskFile(root + "/unpacked/" + id + "/" + version + "/" + RelativePath(e.path, id), onDisk) || onDisk != inPackage)
  			return "differs from the package: " + e.path;
  	}
  	return std::string();   // and refuse files on disk that no entry names
  }
  ```
- `HostSystems` is what manifests can require as `core.<name>`. Read it from a file that follows
  `spec/host_systems.schema.json`, or build it in code. An addon that requires a system you do not list is refused.
- `WriteFileAtomic` must write through a temporary file and a rename: the panel reads `status/<core>.json` while the core
  writes it.
- `NowSeconds` is only used for the error budget and the reload time limit; a steady clock is enough.

### Run the loader

```cpp
m2mp::addon::Loader loader(host);
std::string state;
if (host.ReadFile(host.AddonDir() + "/state.json", state))
	loader.Load(state);          // the first call loads; later calls only write the status with pending_restart
else
	loader.MarkDone();           // no state.json: nothing to load
```

Call `Load` once at start, before the quest system reads its object folders. Call it again with the text of `state.json`
when the file changed (check the modification time every few seconds from the main loop); the core then only rewrites
`status/<core>.json` and marks addons whose loading would differ as `pending_restart`. After loading, `Order()`,
`Addons()` (id, version, approved rights, `hasQuests`), `UnpackedDir(addon)`, `ClaimedGroups()`, `Manifests()` (the parsed
manifests of the loaded addons) and `ManifestTexts()` (each `addon.json` as read) tell the host what to set up.

## 4. Hook points

Each hook is one call. The right-hand column names the typical function of a Metin2-style game core where the call goes;
your source may name it differently.

| Where | Call | Typical engine place |
|---|---|---|
| Quest system start, before it reads its object folders | add `<UnpackedDir>/quest/object` (or wherever your quest compiler writes the addon's compiled quests) of every addon with `hasQuests` to the folder list; then `QuestPolicy::Configure(addons, rightsTable)` | `quest::CQuestManager::Initialize` / the function that fills the quest object directory set |
| Lua state creation, after your function tables are registered and the host scripts are loaded | `lua::HardenGlobals(L)`; optionally `QuestPolicy::ForeignPrefixedGlobals(L)` and log what it returns | end of `CQuestManager::InitializeLua` |
| Loading a quest state file | `QuestPolicy::LoadStateFile(L, questName, path, error)` for quests of addons, your normal loader for the rest (`IsAddonQuest`) | the loop over the state folder in `InitializeLua` |
| Compiled quest code is on top of the coroutine stack, before it runs | `QuestPolicy::PrepareChunk(co, questName)`; false means the addon is stopped, do not run | `CQuestManager::ExecuteQuestScript` |
| Before every `lua_resume` of a quest coroutine | `QuestPolicy::BeforeResume(co, questName)` | `QuestState` run / resume function |
| A quest ended with an error | `QuestPolicy::OnError(questName, message)` | where the quest manager logs a Lua error |
| The coroutine is closed | `QuestPolicy::Closed(co)` | `CQuestManager::CloseState` / quest end |
| The quest system evaluates a condition text | `QuestPolicy::Condition(L, questName, code, size)` for addon quests | `CQuestManager::RunCondition` |
| Main loop, once a second | `ReloadChain::Tick()` | heartbeat / `main` loop |
| Operator command or packet "reload addons" | `ReloadChain::Start(initiator, revision, reason)` | GM command handler, db core packet handler |

`rightsTable` is text with one row per line: `right<TAB>function`. A function with a dot is a table function
(`pc.give_item` becomes table `pc`, name `give_item`); one without a dot is a global. Every addon gets the rows of the right
`base` plus the rows of its approved rights. The project ships the names of the rights (`spec/rights.tsv`) and their review
levels, not the function rows: those belong to your quest API and you write them.

Register steps of the reload chain with `ReloadChain::AddStep(area, fn)` (for example `drops`, `shops`, `texts`). The proto
reload itself runs in the database process in a typical setup: `RequestProtoReload` sends a request there, the database
process reads the proto tables in one snapshot, maps its rows to `ProtoSet` and calls `CheckProtoSet` before it swaps
(see `porting.md`).

### Compiling addon quests

An addon brings its quests as source (`server/quests/*.quest`). Compile them when the addon is installed or updated, not
in the core:

1. Run your quest compiler as a separate process in an empty work folder, with a time limit, and give it a function list
   that holds only the functions of the addon's approved rights (and those everybody gets). With `qc --addon <id>` it also
   accepts the `addon.<event>` triggers (`events.md`).
2. A file may hold several quests; every one of them has to be compiled. Older Metin2-style compilers kept only the last
   quest of a file, so check this with an addon that has two quests in one file (the tutorial example `tally` does).
3. Refuse the result when a quest, state or trigger file name does not begin with the addon's prefix `a_<id>__`, when the
   compiler fails or runs over its time, or when it writes outside its output folder.
4. Write the output to `<UnpackedDir>/quest/object/` and next to it a checksum list `quest/object.list`, one line per file:
   the BLAKE2b-256 hash in hex, two spaces, the path below the version folder. At start the core loads only compiled files
   that are in the list with the right hash; anything else in the folder is ignored. Write the list last (a temporary
   name, then a rename), so a half-compiled addon is never accepted.

The M2MP reference host does this with its own install step and the engine's `qc`.

### Events

`EventBus` (`events.h`) keeps subscriptions in resolution order and fires events; the host runs the quest. Implement
`IEventHost`:

```cpp
class MyEvents : public m2mp::addon::IEventHost
{
public:
	bool IsBot(uint32_t actor) override;           // true for bots and companions; they are skipped by default
	long long NowMicros() override;                // steady clock
	m2mp::addon::RunStatus Run(const m2mp::addon::Subscription& sub, const m2mp::addon::EventSpec& event, uint32_t actor,
		const m2mp::addon::EventArgs& args, m2mp::addon::VetoOutcome* outcome) override;
	void Log(int level, const std::string& text) override;
};
```

`Run` starts the quest `sub.quest` in state `sub.state` for the character `actor`, with `args` visible as `event.<field>`.
Return `Busy` when a quest of that character is already running (a notification is then skipped and counted). For a veto
event fill `outcome`. Subscribe once per addon after loading with `EventBus::Subscribe(event, subscription, error)`: `Loader::Subscriptions()`
gives addon, event and `players_only` from the manifests, the host adds quest and state from the event folders of the
compiled quests (`object/addon/<event>/<quest>.<state>`, see `events.md`). Call `Fire(event, actor, args)` at the place in the game code: for example `before_exchange_item` before an item is moved
into an exchange window, `login` after the character entered the game. `FireResult::vetoed` tells the caller to refuse
the action. The list of events is `events.md`.

`Fire(event, actor, args, onlyAddon)` takes an optional addon id: only that addon's subscriptions run. The event `message` uses it,
so a message reaches the addon it belongs to and no other.

Status: the bus is built and tested in the core. The engine code is the host's: the M2MP game core fires `login`,
`item_acquired`, `before_exchange_item` and `message` (marked `implemented` in `spec/events.tsv`); the other entries stay `planned`
until a host does that. Report the time per addon with `Loader::SetEventStats(EventBus::TakeStats())` about once a minute.

### Data store

`StoreCatalog` and `StoreSet` (`store.h`, rules in `store.md`) check values and convert old rows; the host keeps the rows.
`LoadedAddon::store` carries the manifest's declaration. Build the catalog once after loading with
`catalog.Add(addon.id, addon.store, addon.approvedPermissions)`, keep one `StoreSet(catalog, area)` per character
(`player`), per account (`account`) and one for the world, and:

1. Load the rows of the owner from your database before any quest of the character runs (`Load`), then write what
   `TakeChanges()` returns (rows converted to the current schema version, old keys deleted).
2. Serve the quest functions `addon.store_get` and `addon.store_set` from `Get`, `Set` and `Clear`, with the id of the addon
   whose quest runs. `Set` refuses an undeclared key, a value of the wrong type or size and a total above the limit; it
   returns the change to write.
3. Write `player` changes with the character's save and at logout, `account` changes at once. Keep the `account` rows in a
   cache that every game core reads through, so a second character or core sees the last value.
4. For `world` send each change to one process that stores it and sends it to every core, the sender included; call `Apply` on
   arrival (it checks the change like `Load`, writes nothing back). Send the world rows to a core when it connects.

The M2MP game core stores the rows in `m2mp_addon_data` (area, owner, addon, key, value, schema version) through its
database process: `HEADER_GD_M2MP_ADDON_STORE_SET` writes a change, `HEADER_DG_M2MP_ADDON_STORE_DATA` carries the player and
account rows with the character (right before its quests) and the world rows at setup, `HEADER_DG_M2MP_ADDON_STORE_CHANGED`
carries a change of the world area to every core. The quest functions are registered as the table `addon` with the rights
`store.player`, `store.account` and `store.world`.

### Emergency brake

`Brake` and `WriteLimiter` (`brake.h`, rules and the steps of a stop in `brake.md`) decide when an addon is switched off.
Create one `Brake` from your configuration, give it to the policy with `QuestPolicy::SetBrake`, and:

1. Feed it what the policy does not see: `OnError` for every refusal you count as an error (for example a write that exceeds
   `WriteLimiter::Allow`), and once a minute `OnMinute(addon, micros, stop)` for every running addon with the sum of its
   `EventBus::TakeStats()` micros.
2. When a call returns true (or `QuestPolicy::OnError` does), carry out the stop on this core (`QuestPolicy::Stop`,
   `EventBus::Suspend`, `EncodeDisabled`, refuse store writes, `Loader::SetBrakeState`), write the error report
   (`BrakeReportJson`) and send the other cores one packet of your own with the addon id and the reason; on arrival call
   `Brake::MarkStopped` and do the same steps.
3. On the operator's reload of the addons call `Brake::Reactivate`, `QuestPolicy::Resume`, `EventBus::Resume` for each stopped
   addon and send the session table again.

The M2MP game core does this in `m2mp_addon_brake.cpp`.

### Channel

`Channel` (`channel.h`) builds and checks payloads; you add the packet header. Register one client-to-server and one
server-to-client packet of variable size in your packet layer, only for the game phase (the head is in `channel.md`; the
M2MP numbers are 128 and 148). The M2MP game core does this in `m2mp_addon_channel.cpp`; on the server:

1. After loading, call `SetAddons(ChannelAddons(loader.Order(), loader.Manifests()))` with the `manifestHash` of each
   `SessionEntry` filled (BLAKE2b-256 of `loader.ManifestTexts()[id]`). Clear the `messages` of an addon that lacks the right
   `net.messages` first: it is listed but has no messages.
2. At every entry into the game phase send `EncodeTable()`; send `EncodeDisabled(addon)` to the players in the game when an
   addon is switched off. Bots get neither.
3. For an incoming packet check the head (`size` between the head and your limit; read the whole packet before you act, as
   with other variable packets), keep one `PlayerLimits` per player and call `Allow(addon, nowMicros)` before decoding, then
   `Decode(payload, Direction::ToServer)`. A `DecodeError` other than `None`, or a refused `Allow`, means drop the packet and
   log it at most once a minute per player.
4. Fire the event `message` with `EventBus::Fire("message", actor, args, decoded.addon)`; the host puts the fields into the
   quest as `event.data`.
5. Send with `Encode(addon, message, fields, out, error)` (for example from a quest function `addon.send`).

The payload layout and limits are in `channel.md`.

## 5. Configuration

The host decides how these are set; a Metin2-style source uses entries in its config file:

- the addon folder (an absolute path; the same for every core and the panel);
- a switch that turns the loader on, off by default;
- the file with the public keys of the marketplaces you trust (the operator enters them);
- whether unsigned development packages are accepted (off by default);
- the limits of the emergency brake (errors per window, event time per minute, store writes per second; `brake.md`).

## 6. Database tables

The project ships no SQL. The core reads no database. If your proto reload runs in a database process, it needs the
number blocks that are allocated (`CheckProtoSet` takes them as a `std::set<int>`) and the revision of the applied
addon state; where you store them is your decision. The reference layout is described in `porting.md`.

## 7. Verify

1. `python3 tools/pack.py build examples/hello <out> --unsigned`, then
   `python3 tools/install.py install <addon folder> <out>/hello-1.0.0.m2addon --allow-unsigned`. The addon enters
   `state.json` as `installed`; set it to `active` and put `data.texts` and `data.wiki` into `approved_permissions`
   (a panel does this; by hand for the test).
2. Start the core with the loader on. `status/<core>.json` exists and reports `hello` as `loaded`; the log has the line
   `revision N, 1 of 1 active addon(s) loaded`.
3. The villager with the vnum 9003 answers "Hello" with the greeting of the quest `a_hello__greet`.
4. A quest of an addon that calls a function whose right it lacks finds that function `nil`.
5. An endless loop in an addon quest ends with an error after 1,000,000 instructions and the server keeps running.
6. More than 20 errors of one addon within a minute switch the addon off (log line below); `status/<core>.json` lists it under
   `brake`, and `/reload addons` switches it on again.
7. Change `state.json` while the core runs: `status/<core>.json` shows `pending_restart` for the addon whose loading
   differs; nothing is loaded again.

## 8. Troubleshooting

These are the lines the core writes through `IHost::Log` (the host adds its own prefix).

| Log line | Meaning |
|---|---|
| `<error>; nothing is loaded` | `state.json` could not be parsed; the text before it says why |
| `<id> <version>: manifest not readable` | `unpacked/<id>/<version>/addon.json` is missing or invalid |
| `<id> refused: <code>: ...` | resolution refused the addon; the code is `integrity`, `api`, `permission`, `block`, `dependency`, `conflict`, `group` or `cycle` (`manifest.md`) |
| `cannot write <path>` | `WriteFileAtomic` failed for `status/<core>.json` |
| `revision N, X of Y active addon(s) loaded` | normal result of the first load |
| `state.json changed to revision N; addons load at the next restart` | normal; restart to apply |
| `addon <id> has no usable quest prefix (3 to 24 letters and digits are needed); its quests are not loaded` | the id reduced to letters and digits is too short or too long |
| `addon <id> gives the same quest prefix <prefix> as another addon; its quests are not loaded` | two ids reduce to the same prefix |
| `quest <name> of addon <id>: <error>` | a Lua error in an addon quest |
| `the quests of <id> are stopped until the operator switches them on again (more than 20 errors in 60 seconds)` | error budget used up; the emergency brake switches the addon off (`brake.md`) |
| `addon <id>: event <event> does not allow changing <field>` | a veto quest set a field the event does not declare changeable |
| `reload addons done (revision N)` / `reload addons refused: <reason> (revision N)` | end of a reload chain |
| `a reload is still running on this core` | `Start` was called while a chain is running (the limit is 60 seconds) |
| `the proto reload cannot be asked now (...)` | `RequestProtoReload` returned 0 |
| `no answer of the proto reload within N seconds` | `TakeProtoOutcome` never returned true |
| `proto: ...` | the proto check failed; the reason names the first faulty rows (`item N has no name`, `item N is in no allocated block`, `refine N ...`, `the revision differs: expected N`) |

Typical causes: `integrity` refusals come from `CheckIntegrity` (wrong path layout, missing `packages/<id>/<version>.m2addon`);
a function that is `nil` in a quest means the right is not approved, or your rights table has no row for it; a quest of
the host whose name begins with `a_` collides with the addon prefix, so rename it.

Parts that live deep in an engine (proto reload in the database process, replacement protos for items whose proto went
away) are described in `porting.md` as a checklist.
