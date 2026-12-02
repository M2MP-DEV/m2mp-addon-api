// SPDX-License-Identifier: MIT
#pragma once

// What a quest of an addon may do (docs/sandbox.md): the quest name prefix, the functions of the approved rights, the
// environment table, the instruction limit and the error budget. The host's quest system calls these functions at the
// points listed in docs/integration-server.md.

#include <map>
#include <string>
#include <vector>

#include <m2mp/addon/host.h>
#include <m2mp/addon/lua_sandbox.h>

struct lua_State;

namespace m2mp::addon
{
	class QuestPolicy
	{
	public:
		struct Addon
		{
			std::string id;
			std::vector<std::string> approvedPermissions;
		};

		explicit QuestPolicy(IHost& host, long instructionLimit = 1000000, int errorsPerMinute = 20);

		// Builds the environment of every addon. rightsTable is the text of the table "right<TAB>function" (the base
		// table of the project plus the host's additions); every addon gets the right "base" and its approved rights.
		// An addon whose id cannot make a quest prefix, or whose prefix another addon already has, is left out and logged.
		void Configure(const std::vector<Addon>& addons, const std::string& rightsTable);

		// "a_<id>__" with the id reduced to letters and digits; "" when that leaves fewer than 3 or more than 24.
		static std::string Prefix(const std::string& addonId);

		// true when Configure accepted the addon (its quests may be loaded).
		bool HasAddon(const std::string& addonId) const { return m_addons.count(addonId) != 0; }
		bool IsAddonQuest(const std::string& questName, std::string* addonId = nullptr) const;
		bool IsStopped(const std::string& questName) const;

		// The compiled quest code is on top of the stack of co: gives it the addon's environment. Nothing for quests of the
		// host. False when the addon is stopped and the quest must not run.
		bool PrepareChunk(lua_State* co, const std::string& questName);
		void BeforeResume(lua_State* co, const std::string& questName);
		void Closed(lua_State* co);

		// A run that ended in an error. Returns true when this error stopped the addon (more than the budget in a minute).
		bool OnError(const std::string& questName, const char* what);

		// Loads the state file of an addon quest (what qc wrote: the state table and every function of the quest) into the
		// addon's environment, not into the globals, so the quest's functions see only what the addon may. False and an error
		// text when the file does not load, the quest does not belong to an addon, or the addon is stopped.
		bool LoadStateFile(lua_State* L, const std::string& questName, const std::string& path, std::string& error);

		// Global names that begin with "a_" and belong to no configured addon: a name of the host that would be taken for an
		// addon's (docs/sandbox.md). Call once after the host's own scripts are loaded.
		std::vector<std::string> ForeignPrefixedGlobals(lua_State* L) const;

		// Stops every addon: their quests no longer run until the restart.
		void StopAll();

		// A condition of a quest, run in a coroutine of L in the addon's environment; true when it holds.
		bool Condition(lua_State* L, const std::string& questName, const char* code, int size);

	private:
		struct State
		{
			lua::EnvSpec spec;
			int envRef = 0;
			std::vector<long long> errors;
			bool stopped = false;
		};
		State* Find(const std::string& questName, std::string* id);
		const State* Find(const std::string& questName, std::string* id) const;
		void PushEnv(lua_State* L, State& state);

		IHost& m_host;
		long m_limit;
		int m_budget;
		std::map<std::string, State> m_addons;
	};
}
