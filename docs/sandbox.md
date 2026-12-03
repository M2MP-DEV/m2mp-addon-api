# Quest and client sandbox

## Server: Lua 5.0

A quest of an addon runs in its own environment table instead of the globals (`m2mp::addon::lua::PushEnvironment`):

- the functions of the approved rights only (`m2mp::addon::QuestPolicy`); a function that is not in the table is `nil`,
  also through `local f = pc`;
- read-only views of `string`, `table` and `math`, without `string.dump`; `string.rep`, `find`, `gsub`, `gfind` and
  `table.concat` are guarded (results at most 64 KiB, patterns at most 256 bytes);
- the safe base functions `pairs ipairs next type tostring tonumber unpack assert error rawequal`;
- not present: `io os debug coroutine loadlib require dofile loadfile loadstring setfenv getfenv pcall xpcall rawget
  rawset setmetatable getmetatable collectgarbage gcinfo newproxy _G` and every SQL function of the host;
- assignments to global names fail unless the name begins with the addon's quest prefix `a_<id>__` (the id reduced to
  letters and digits, 3 to 24 characters); such names are also written to the real globals so the host's quest
  manager finds the state tables.

A count hook stops a coroutine after 1,000,000 instructions per resume and after 8 MiB of memory growth; an addon with
more than 20 errors in a minute is stopped by the emergency brake (`QuestPolicy::OnError`, [brake](brake.md)) until the operator
switches it on again or the host restarts. The hook runs on every coroutine
of an addon quest (`BeforeResume`) and on conditions (`Condition`). An error raised from a count hook is safe in Lua 5.0
(`tests/lua/hook_test.c`). Lua 5.2 and newer are not targets of API level 1.

The library does not ship Lua. `tests/lua/vendor` holds Lua 5.0.3 for the tests only.

## Client: Python 2.7 and 3

`client/python/addonloader.py` runs an addon's modules with their own builtins and `__import__`. Allowed imports: the
addon's own modules, the interface kit, the hook registry and the addon text function. Source with identifiers or strings
that contain a double underscore (except `__init__`) is refused before it is compiled. This is a second line of defence:
Python 2.7 cannot be sealed. The boundary is review and signature.

`client/python/addonhooks.py` is the registry (buttons, windows, tooltips, inventory marks, settings, wiki files at
fixed places). Code runs only when the addon pack is cleared by the key ring of the marketplace, or in developer mode.
Developer mode is switched on by a start switch only, and counts only while the connected server is local. After five
errors an addon's hooks stop until the restart.
