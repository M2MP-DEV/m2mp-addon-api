// SPDX-License-Identifier: MIT
#include <m2mp/addon/lua_sandbox.h>

#include <cstring>
#include <unordered_map>

extern "C"
{
#include <lua.h>
#include <lauxlib.h>
}

namespace m2mp::addon
{
namespace lua
{
	namespace
	{
		const char* const SAFE_BASE[] = { "pairs", "ipairs", "next", "type", "tostring", "tonumber", "unpack", "assert", "error", "rawequal", NULL };
		const size_t TEXT_LIMIT = 65536;		// string.rep / table.concat results, texts handed to the pattern functions
		const size_t PATTERN_LIMIT = 256;
		const int MEMORY_LIMIT_KB = 8192;		// growth during one run of a coroutine
		const char* const LIBRARIES[] = { "string", "table", "math", NULL };
		const int HOOK_STEP = 1000;

		struct Budget { long left; bool hit; int startKb; };
		std::unordered_map<lua_State*, Budget> s_budget;

		enum GuardKind { GUARD_REP = 1, GUARD_PATTERN = 2, GUARD_CONCAT = 3 };

		// The count hook does not see the work inside a C function. These wrappers refuse arguments that would make the
		// original run for long or build a huge result, then call it.
		int Guarded(lua_State* L)
		{
			const int kind = static_cast<int>(lua_tonumber(L, lua_upvalueindex(2)));
			const int n = lua_gettop(L);
			if (kind == GUARD_REP)
			{
				const double count = luaL_checknumber(L, 2);
				luaL_checktype(L, 1, LUA_TSTRING);
				const double len = static_cast<double>(lua_strlen(L, 1));
				if (count > 0 && len * count > static_cast<double>(TEXT_LIMIT))
					return luaL_error(L, "the result of string.rep is too long");
			}
			else if (kind == GUARD_PATTERN)
			{
				luaL_checktype(L, 1, LUA_TSTRING);
				luaL_checktype(L, 2, LUA_TSTRING);
				if (lua_strlen(L, 1) > TEXT_LIMIT)
					return luaL_error(L, "the text is too long for a pattern function");
				if (lua_strlen(L, 2) > PATTERN_LIMIT)
					return luaL_error(L, "the pattern is too long");
			}
			else if (kind == GUARD_CONCAT)
			{
				luaL_checktype(L, 1, LUA_TTABLE);
				size_t total = 0;
				const int items = luaL_getn(L, 1);
				for (int i = 1; i <= items && total <= TEXT_LIMIT; ++i)
				{
					lua_rawgeti(L, 1, i);
					if (lua_type(L, -1) == LUA_TSTRING)
						total += lua_strlen(L, -1) + 1;
					else
						total += 32;
					lua_pop(L, 1);
				}
				if (total > TEXT_LIMIT)
					return luaL_error(L, "the result of table.concat is too long");
			}
			lua_pushvalue(L, lua_upvalueindex(1));
			lua_insert(L, 1);
			lua_call(L, n, LUA_MULTRET);
			return lua_gettop(L);
		}

		// replaces field `name` of the table at `table` by a guarded call of the original
		void Guard(lua_State* L, int table, const char* name, GuardKind kind)
		{
			lua_pushstring(L, name);
			lua_rawget(L, table);
			if (!lua_isfunction(L, -1))
			{
				lua_pop(L, 1);
				return;
			}
			lua_pushnumber(L, kind);
			lua_pushcclosure(L, Guarded, 2);
			lua_pushstring(L, name);
			lua_insert(L, -2);
			lua_rawset(L, table);
		}

		int ReadOnly(lua_State* L)
		{
			return luaL_error(L, "this table is read only");
		}

		// t[k] = v on the environment: only names with the addon's prefix, written to the environment and the globals
		int EnvNewIndex(lua_State* L)
		{
			const char* prefix = lua_tostring(L, lua_upvalueindex(1));
			const size_t plen = strlen(prefix);
			if (lua_type(L, 2) != LUA_TSTRING || strncmp(lua_tostring(L, 2), prefix, plen) != 0)
				return luaL_error(L, "assignment to a global name is not allowed");
			lua_pushvalue(L, 2);
			lua_pushvalue(L, 3);
			lua_rawset(L, 1);
			lua_pushvalue(L, 2);
			lua_pushvalue(L, 3);
			lua_rawset(L, lua_upvalueindex(2));	// the real globals (a C function sees the globals of its caller, which are the environment)
			return 0;
		}

		// a read-only view of the table at `from` (absolute index), left on the stack: an empty table whose metatable reads
		// from a hidden copy of the entries that pass the filter and refuses every write (also to existing keys)
		void PushReadOnlyCopy(lua_State* L, int from, const std::set<std::string>* only, const char* skip, int guard = 0)
		{
			lua_newtable(L);
			const int copy = lua_gettop(L);
			lua_pushnil(L);
			while (lua_next(L, from))
			{
				if (lua_type(L, -2) == LUA_TSTRING)
				{
					const char* key = lua_tostring(L, -2);
					const bool wanted = only ? only->count(key) != 0 : true;
					if (wanted && !(skip && !strcmp(key, skip)))
					{
						lua_pushvalue(L, -2);
						lua_pushvalue(L, -2);
						lua_rawset(L, copy);
					}
				}
				lua_pop(L, 1);
			}
			lua_newtable(L);	// the view
			const int view = lua_gettop(L);
			lua_newtable(L);	// its metatable
			lua_pushstring(L, "__index");
			lua_pushvalue(L, copy);
			lua_rawset(L, -3);
			if (guard == 1)
			{
				Guard(L, copy, "rep", GUARD_REP);
				Guard(L, copy, "find", GUARD_PATTERN);
				Guard(L, copy, "gsub", GUARD_PATTERN);
				Guard(L, copy, "gfind", GUARD_PATTERN);
			}
			else if (guard == 2)
				Guard(L, copy, "concat", GUARD_CONCAT);
			lua_pushstring(L, "__newindex");
			lua_pushcfunction(L, ReadOnly);
			lua_rawset(L, -3);
			lua_pushstring(L, "__metatable");
			lua_pushboolean(L, 1);
			lua_rawset(L, -3);
			lua_setmetatable(L, view);
			lua_remove(L, copy);	// the view stays on top
		}

		void Hook(lua_State* L, lua_Debug*)
		{
			Budget& b = s_budget.emplace(L, Budget{ 1000000, false, lua_getgccount(L) }).first->second;
			b.left -= HOOK_STEP;
			if (b.left <= 0)
			{
				b.hit = true;
				b.left = HOOK_STEP;	// the hook stays sharp until the run is over: an error raised again ends it
				luaL_error(L, "instruction limit of the addon exceeded");
			}
			if (lua_getgccount(L) - b.startKb > MEMORY_LIMIT_KB)
			{
				b.hit = true;
				b.startKb = lua_getgccount(L) - MEMORY_LIMIT_KB + 64;	// raise again at the next step if the run goes on
				luaL_error(L, "memory limit of the addon exceeded");
			}
		}
	}

	void HardenGlobals(lua_State* L)
	{
		// ("").dump reaches string.dump through the string metatable, which points at the global string table
		lua_getglobal(L, "string");
		if (lua_istable(L, -1))
		{
			lua_pushstring(L, "dump");
			lua_pushnil(L);
			lua_rawset(L, -3);
		}
		lua_pop(L, 1);
	}

	void PushEnvironment(lua_State* L, const EnvSpec& spec)
	{
		const int top = lua_gettop(L);
		lua_newtable(L);
		const int env = lua_gettop(L);

		for (int i = 0; SAFE_BASE[i]; ++i)
		{
			lua_pushstring(L, SAFE_BASE[i]);
			lua_getglobal(L, SAFE_BASE[i]);
			if (lua_isnil(L, -1))
				lua_pop(L, 2);
			else
				lua_rawset(L, env);
		}
		for (int i = 0; LIBRARIES[i]; ++i)
		{
			lua_getglobal(L, LIBRARIES[i]);
			if (lua_istable(L, -1))
			{
				PushReadOnlyCopy(L, lua_gettop(L), NULL, "dump", !strcmp(LIBRARIES[i], "string") ? 1 : !strcmp(LIBRARIES[i], "table") ? 2 : 0);
				lua_pushstring(L, LIBRARIES[i]);
				lua_insert(L, -2);
				lua_rawset(L, env);
			}
			lua_pop(L, 1);
		}
		for (std::map<std::string, std::set<std::string> >::const_iterator it = spec.functions.begin(); it != spec.functions.end(); ++it)
		{
			if (it->first.empty())
			{
				for (std::set<std::string>::const_iterator f = it->second.begin(); f != it->second.end(); ++f)
				{
					lua_getglobal(L, f->c_str());
					if (lua_isfunction(L, -1))
					{
						lua_pushstring(L, f->c_str());
						lua_insert(L, -2);
						lua_rawset(L, env);
					}
					else
						lua_pop(L, 1);
				}
				continue;
			}
			lua_getglobal(L, it->first.c_str());
			if (lua_istable(L, -1))
			{
				PushReadOnlyCopy(L, lua_gettop(L), &it->second, NULL);
				lua_pushstring(L, it->first.c_str());
				lua_insert(L, -2);
				lua_rawset(L, env);
			}
			lua_pop(L, 1);
		}

		// assignments to names with the quest prefix
		lua_newtable(L);
		lua_pushstring(L, "__newindex");
		lua_pushstring(L, spec.questPrefix.c_str());
		lua_pushvalue(L, LUA_GLOBALSINDEX);
		lua_pushcclosure(L, EnvNewIndex, 2);
		lua_rawset(L, -3);
		lua_pushstring(L, "__metatable");
		lua_pushboolean(L, 1);
		lua_rawset(L, -3);
		lua_setmetatable(L, env);
		lua_settop(L, top + 1);
	}

	void Arm(lua_State* co, long instructions)
	{
		s_budget[co] = Budget{ instructions, false, lua_getgccount(co) };
		lua_sethook(co, Hook, LUA_MASKCOUNT, HOOK_STEP);
	}

	void Disarm(lua_State* co)
	{
		s_budget.erase(co);
		lua_sethook(co, NULL, 0, 0);
	}

	bool LimitHit(lua_State* co)
	{
		auto it = s_budget.find(co);
		return it != s_budget.end() && it->second.hit;
	}
}
}
