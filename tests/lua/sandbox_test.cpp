// SPDX-License-Identifier: MIT
// Environment and instruction limit of addon quests (docs/sandbox.md), on the
// bundled Lua 5.0 without the game. Build and run: tests/lua/run.sh
#include <cstdio>
#include <cstring>
#include <string>

extern "C"
{
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}
#include <m2mp/addon/lua_sandbox.h>

static int failures;

static std::string last;
static void check(bool ok, const char* what)
{
	if (!ok)
	{
		printf("FAIL: %s (%s)\n", what, last.c_str());
		++failures;
	}
}

static int f_name(lua_State* L) { lua_pushstring(L, "Test"); return 1; }
static int f_secret(lua_State* L) { lua_pushstring(L, "secret"); return 1; }
static int f_create(lua_State* L) { lua_pushnumber(L, 1); return 1; }
static int f_say(lua_State* L) { return 0; }

// runs `code` in the environment `env` (a table on the stack at index `env`) in a new coroutine; true when it ended without error;
// the first result as a string goes to `result`
static bool run(lua_State* L, int env, const char* code, std::string* result = NULL, long budget = 0)
{
	lua_State* co = lua_newthread(L);
	const int ref = lua_ref(L, 1);
	bool ok = false;
	if (luaL_loadbuffer(co, code, strlen(code), "t") == 0)
	{
		lua_pushvalue(L, env);
		lua_xmove(L, co, 1);
		lua_setfenv(co, -2);
		if (budget)
			m2mp::addon::lua::Arm(co, budget);
		ok = lua_resume(co, 0) == 0;
		if (ok && result && lua_gettop(co) > 0)
			*result = lua_isnil(co, -1) ? "nil" : lua_tostring(co, -1);
		if (!ok && result && lua_isstring(co, -1))
			*result = lua_tostring(co, -1);
		if (budget)
			m2mp::addon::lua::Disarm(co);
	}
	lua_unref(L, ref);
	return ok;
}

int main()
{
	lua_State* L = lua_open();
	luaopen_base(L);
	luaopen_table(L);
	luaopen_string(L);
	luaopen_math(L);
	luaopen_io(L);
	luaopen_debug(L);
	static const luaL_reg pc_functions[] = { { "get_name", f_name }, { "get_secret", f_secret }, { NULL, NULL } };
	luaL_openlib(L, "pc", pc_functions, 0);
	static const luaL_reg item_functions[] = { { "create", f_create }, { NULL, NULL } };
	luaL_openlib(L, "item", item_functions, 0);
	lua_pushcfunction(L, f_say);
	lua_setglobal(L, "say");
	m2mp::addon::lua::HardenGlobals(L);

	m2mp::addon::lua::EnvSpec spec;
	spec.questPrefix = "a_demo__";
	spec.functions[""].insert("say");
	spec.functions["pc"].insert("get_name");
	m2mp::addon::lua::PushEnvironment(L, spec);
	const int env = lua_gettop(L);
	std::string& r = last;

	check(run(L, env, "return pc.get_name()", &r) && r == "Test", "an allowed function works");
	check(run(L, env, "return type(pc.get_secret)", &r) && r == "nil", "a function of a table that is not allowed is nil");
	check(run(L, env, "return type(item)", &r) && r == "nil", "a table without the right is not there");
	for (const char* name : { "io", "os", "debug", "coroutine", "pcall", "xpcall", "_G", "getmetatable", "setmetatable", "setfenv", "getfenv",
	                          "rawget", "rawset", "loadstring", "loadfile", "dofile", "require", "collectgarbage", "gcinfo", "print", "newproxy", "__codecache" })
	{
		std::string code = std::string("return type(") + name + ")";
		check(run(L, env, code.c_str(), &r) && r == "nil", name);
	}
	check(run(L, env, "return type(string.dump)", &r) && r == "nil", "string.dump is not in the copy");
	// Lua 5.0 does not index strings (no string metatable): the real string table, which HardenGlobals took dump out of, is not reachable either
	check(!run(L, env, "return ('x').dump", &r) || r == "nil", "string.dump is not reachable through a string either");
	check(run(L, env, "return string.format('%d', 3)", &r) && r == "3", "string functions work");
	check(!run(L, env, "pc.get_name = nil", &r), "a function table is read only");
	check(!run(L, env, "string.format = nil", &r), "string is read only");
	check(!run(L, env, "x = 1", &r) && r.find("not allowed") != std::string::npos, "a global name without the prefix cannot be assigned");
	check(run(L, env, "a_demo__quest = { a = 1 } return a_demo__quest.a", &r) && r == "1", "a name with the prefix can be assigned");
	lua_getglobal(L, "a_demo__quest");
	check(lua_istable(L, -1), "the prefixed name is in the real globals (the quest manager finds it)");
	lua_pop(L, 1);
	check(run(L, env, "local f = function() return io end return type(f())", &r) && r == "nil", "functions made in the quest keep the environment");
	check(run(L, env, "return pcall == nil and 'nil' or 'there'", &r) && r == "nil", "no pcall to catch the limit");

	// the instruction limit
	check(!run(L, env, "local i = 0 while 1 do i = i + 1 end", &r, 50000) && r.find("instruction limit") != std::string::npos, "an endless loop is stopped");
	check(run(L, env, "local s = 0 for i = 1, 100 do s = s + i end return s", &r, 50000) && r == "5050", "a short quest finishes under the limit");
	check(!run(L, env, "local i = 0 while 1 do i = i + 1 end", &r, 50000), "the limit works again after an abort");
	check(run(L, env, "return pc.get_name()", &r) && r == "Test", "the state is intact after the aborts");

	// C functions the count hook does not see
	check(!run(L, env, "return string.rep('x', 1000000000)", &r) && r.find("too long") != std::string::npos, "string.rep with a huge result is refused");
	check(run(L, env, "return string.len(string.rep('ab', 3))", &r) && r == "6", "string.rep with a small result works");
	check(!run(L, env, "return string.find(string.rep('a', 60000)..string.rep('a', 60000), 'a*b')", &r), "a pattern function on a huge text is refused");
	check(!run(L, env, "return string.gsub('abc', string.rep('a', 300), 'x')", &r) && r.find("pattern is too long") != std::string::npos, "a long pattern is refused");
	check(run(L, env, "return (string.gsub('hello', 'l', 'L'))", &r) && r == "heLLo", "gsub works");
	check(run(L, env, "local a, b = string.find('hello', 'l') return b", &r) && r == "3", "find returns all its results");
	check(!run(L, env, "local t = {} for i = 1, 5000 do t[i] = string.rep('x', 100) end return table.concat(t)", &r), "table.concat with a huge result is refused");
	check(run(L, env, "return table.concat({'a', 'b'}, '-')", &r) && r == "a-b", "table.concat works");
	// memory
	check(!run(L, env, "local t = {} for i = 1, 3000000 do t[i] = i end return 1", &r, 100000000) && r.find("memory limit") != std::string::npos, "memory growth over the limit stops the run");

	lua_close(L);
	printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures != 0;
}
