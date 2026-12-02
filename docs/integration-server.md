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
set(M2MP_ADDON_RAPIDJSON_DIR   /path/to/rapidjson/include)      # optional; otherwise v1.1.0 is fetched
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
| `core/src/resolve.cpp` | manifests, state, resolution | RapidJSON |
| `core/src/loader.cpp` | loader | RapidJSON |
| `core/src/proto_check.cpp` | check before a proto swap | |
| `core/src/reload.cpp` | reload chain | |
| `core/src/events.cpp` | event bus | |
| `core/src/channel.cpp` | channel codec | |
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
  them. The core has no package reader: verify signature, table of contents and file hashes with your own code (format in
  `package-format.md`; libsodium is enough) or call a script. A host that accepts everything here gives up the signature
  guarantee.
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
`Addons()` (id, version, approved rights, `hasQuests`), `UnpackedDir(addon)` and `ClaimedGroups()` tell the host what to
set up.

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
event fill `outcome`. Subscribe once per addon after loading with `EventBus::Subscribe(event, subscription, error)` (the manifest schema has no
field for subscriptions yet, so the host decides which quest of which addon listens to which event), and
call `Fire(event, actor, args)` at the place in the game code: for example `before_exchange_item` before an item is moved
into an exchange window, `login` after the character entered the game. `FireResult::vetoed` tells the caller to refuse
the action. The list of events is `events.md`.

Status: the bus is built and tested in the core. No event is wired to engine code by this project; every entry in
`spec/events.tsv` is marked `planned` until a host does that.

### Channel

`Channel` (`channel.h`) builds and checks payloads; you add the packet header. Register one client-to-server and one
server-to-client packet of variable size in your packet layer. On the server:

1. After loading, call `SetAddons(...)` with one `SessionEntry` and the parsed `MessageDef` list per active addon, in
   resolution order (`ParseFieldType` parses the field types of the manifest).
2. At every entry into the game phase send `EncodeTable()`; send `EncodeDisabled(addon)` when an addon is switched off.
3. For an incoming packet call `Decode(payload, Direction::ToServer)`; a `DecodeError` other than `None` means drop the
   packet and log it at most once a minute per player. Keep one `PlayerLimits` per player and check `Allow(addon, nowMicros)`
   before decoding.
4. Send with `Encode(addon, message, fields, out, error)`.

The payload layout and limits are in `channel.md`. The manifest parser of the core does not yet fill `MessageDef`
from `messages`; the host builds that list from the manifest it reads.

## 5. Configuration

The host decides how these are set; a Metin2-style source uses entries in its config file:

- the addon folder (an absolute path; the same for every core and the panel);
- a switch that turns the loader on, off by default;
- the file with the public keys of the marketplaces you trust (the operator enters them);
- whether unsigned development packages are accepted (off by default).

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
3. The villager with the vnum 9003 answers "Hello" with the greeting of the quest `addon_hello`.
4. A quest of an addon that calls a function whose right it lacks finds that function `nil`.
5. An endless loop in an addon quest ends with an error after 1,000,000 instructions and the server keeps running.
6. More than 20 errors of one addon within a minute stop its quests until the restart (log line below).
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
| `the quests of <id> are stopped until the restart (more than 20 errors in a minute)` | error budget used up |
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
