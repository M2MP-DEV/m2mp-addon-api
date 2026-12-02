// SPDX-License-Identifier: MIT
#pragma once

// The Lua side of addon quests (docs/sandbox.md).
//
// A quest of an addon runs in its own environment table instead of the globals: it holds only the functions of the
// rights the operator approved, read-only copies of string, table and math (without string.dump), a few safe base
// functions, and nothing else (no io, os, debug, coroutine, pcall, setfenv, getmetatable, _G, loadstring, ...). Names
// the quest assigns must begin with the addon's quest prefix; they also land in the real globals so the quest manager
// finds the state tables (BuildStateIndexToName). A count hook ends a coroutine that runs too long.
//
// This unit uses only the Lua 5.0 C API and is tested without a game (tests/lua).

#include <map>
#include <set>
#include <string>

struct lua_State;

namespace m2mp::addon
{
namespace lua
{
	struct EnvSpec
	{
		std::string questPrefix;	// quest names of the addon begin with this
		// allowed functions by table; the key "" lists allowed global functions (say, select, set_state ...)
		std::map<std::string, std::set<std::string> > functions;
	};

	// Once, after all function tables are registered: removes what no addon may reach through the string metatable.
	void HardenGlobals(lua_State* L);

	// Pushes a new environment for the spec, built from the globals of L now.
	void PushEnvironment(lua_State* L, const EnvSpec& spec);

	// Count hook: Arm before every lua_resume of an addon coroutine; the coroutine is stopped with an error after about
	// `instructions` virtual machine instructions. Disarm when the coroutine is closed.
	void Arm(lua_State* co, long instructions);
	void Disarm(lua_State* co);
	// true when the last error of the coroutine came from the limit
	bool LimitHit(lua_State* co);
}
}
