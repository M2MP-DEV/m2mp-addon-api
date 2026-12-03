// SPDX-License-Identifier: MIT
#include <m2mp/addon/quest_policy.h>

#include <set>
#include <sstream>

extern "C"
{
#include <lua.h>
#include <lauxlib.h>
}

namespace m2mp::addon
{
	QuestPolicy::QuestPolicy(IHost& host, long instructionLimit, int errorsPerMinute)
		: m_host(host), m_limit(instructionLimit), m_ownBrake(BrakeConfig{ static_cast<unsigned>(errorsPerMinute), 60, 0, 1 }), m_brake(&m_ownBrake)
	{
	}

	std::string QuestPolicy::Prefix(const std::string& addonId)
	{
		std::string clean;
		for (char c : addonId)
			if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
				clean += c;
		return (clean.size() < 3 || clean.size() > 24) ? std::string() : "a_" + clean + "__";
	}

	void QuestPolicy::Configure(const std::vector<Addon>& addons, const std::string& rightsTable)
	{
		std::map<std::string, std::vector<std::string> > rights;
		std::istringstream in(rightsTable);
		std::string line;
		while (std::getline(in, line))
		{
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			if (line.empty() || line[0] == '#' || line.compare(0, 6, "right\t") == 0)
				continue;
			const size_t tab = line.find('\t');
			if (tab != std::string::npos)
				rights[line.substr(0, tab)].push_back(line.substr(tab + 1));
		}
		for (const Addon& addon : addons)
		{
			const std::string prefix = Prefix(addon.id);
			if (prefix.empty())
			{
				m_host.Log(LOG_ERROR, "addon " + addon.id + " has no usable quest prefix (3 to 24 letters and digits are needed); its quests are not loaded");
				continue;
			}
			bool taken = false;
			for (const auto& other : m_addons)
				taken = taken || other.second.spec.questPrefix == prefix;
			if (taken)
			{
				m_host.Log(LOG_ERROR, "addon " + addon.id + " gives the same quest prefix " + prefix + " as another addon; its quests are not loaded");
				continue;
			}
			State state;
			state.spec.questPrefix = prefix;
			std::vector<std::string> granted(1, "base");
			granted.insert(granted.end(), addon.approvedPermissions.begin(), addon.approvedPermissions.end());
			for (const std::string& right : granted)
			{
				const auto it = rights.find(right);
				if (it == rights.end())
					continue;
				for (const std::string& fn : it->second)
				{
					const size_t dot = fn.find('.');
					if (dot == std::string::npos)
						state.spec.functions[""].insert(fn);
					else
						state.spec.functions[fn.substr(0, dot)].insert(fn.substr(dot + 1));
				}
			}
			m_addons[addon.id] = state;
		}
	}

	QuestPolicy::State* QuestPolicy::Find(const std::string& questName, std::string* id)
	{
		for (auto& kv : m_addons)
		{
			const std::string& prefix = kv.second.spec.questPrefix;
			if (questName.compare(0, prefix.size(), prefix) == 0)
			{
				if (id)
					*id = kv.first;
				return &kv.second;
			}
		}
		return nullptr;
	}

	const QuestPolicy::State* QuestPolicy::Find(const std::string& questName, std::string* id) const
	{
		return const_cast<QuestPolicy*>(this)->Find(questName, id);
	}

	bool QuestPolicy::IsAddonQuest(const std::string& questName, std::string* addonId) const
	{
		return Find(questName, addonId) != nullptr;
	}

	bool QuestPolicy::IsStopped(const std::string& questName) const
	{
		const State* s = Find(questName, nullptr);
		return s && s->stopped;
	}

	void QuestPolicy::PushEnv(lua_State* L, State& state)
	{
		if (!state.envRef)
		{
			lua::PushEnvironment(L, state.spec);
			state.envRef = lua_ref(L, 1);
		}
		lua_rawgeti(L, LUA_REGISTRYINDEX, state.envRef);
	}

	bool QuestPolicy::PrepareChunk(lua_State* co, const std::string& questName)
	{
		State* s = Find(questName, nullptr);
		if (!s)
			return true;
		if (s->stopped)
			return false;
		PushEnv(co, *s);
		lua_setfenv(co, -2);
		return true;
	}

	void QuestPolicy::BeforeResume(lua_State* co, const std::string& questName)
	{
		if (Find(questName, nullptr))
			lua::Arm(co, m_limit);
	}

	void QuestPolicy::Closed(lua_State* co)
	{
		lua::Disarm(co);
	}

	bool QuestPolicy::OnError(const std::string& questName, const char* what)
	{
		std::string id;
		State* s = Find(questName, &id);
		if (!s)
			return false;
		m_host.Log(LOG_ERROR, "quest " + questName + " of addon " + id + ": " + (what ? what : "error"));
		BrakeStop stop;
		if (s->stopped || !m_brake->OnError(id, m_host.NowSeconds(), stop))
			return false;
		s->stopped = true;
		m_host.Log(LOG_ERROR, "the quests of " + id + " are stopped until the operator switches them on again (" + stop.reason + ")");
		return true;
	}

	bool QuestPolicy::Stop(const std::string& addonId)
	{
		auto it = m_addons.find(addonId);
		if (it == m_addons.end())
			return false;
		it->second.stopped = true;
		return true;
	}

	bool QuestPolicy::Resume(const std::string& addonId)
	{
		auto it = m_addons.find(addonId);
		if (it == m_addons.end())
			return false;
		it->second.stopped = false;
		return true;
	}

	bool QuestPolicy::LoadStateFile(lua_State* L, const std::string& questName, const std::string& path, std::string& error)
	{
		State* s = Find(questName, nullptr);
		if (!s)
		{
			error = "the quest " + questName + " belongs to no addon";
			return false;
		}
		if (s->stopped)
		{
			error = "the addon is stopped";
			return false;
		}
		if (luaL_loadfile(L, path.c_str()) != 0)
		{
			error = lua_isstring(L, -1) ? lua_tostring(L, -1) : "the state file does not load";
			lua_pop(L, 1);
			return false;
		}
		PushEnv(L, *s);
		lua_setfenv(L, -2);
		lua::Arm(L, m_limit);
		const int status = lua_pcall(L, 0, 0, 0);
		lua::Disarm(L);
		if (status != 0)
		{
			error = lua_isstring(L, -1) ? lua_tostring(L, -1) : "the state file failed";
			lua_pop(L, 1);
			return false;
		}
		return true;
	}

	std::vector<std::string> QuestPolicy::ForeignPrefixedGlobals(lua_State* L) const
	{
		std::vector<std::string> found;
		lua_pushvalue(L, LUA_GLOBALSINDEX);
		lua_pushnil(L);
		while (lua_next(L, -2))
		{
			if (lua_type(L, -2) == LUA_TSTRING)
			{
				const std::string name = lua_tostring(L, -2);
				if (name.compare(0, 2, "a_") == 0 && !IsAddonQuest(name))
					found.push_back(name);
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		return found;
	}

	void QuestPolicy::StopAll()
	{
		for (auto& kv : m_addons)
			kv.second.stopped = true;
	}

	bool QuestPolicy::Condition(lua_State* L, const std::string& questName, const char* code, int size)
	{
		State* s = Find(questName, nullptr);
		if (!s || s->stopped)
			return !s;	// a stopped addon's condition is false
		lua_State* co = lua_newthread(L);
		const int ref = lua_ref(L, 1);
		bool result = false;
		if (luaL_loadbuffer(co, code, size, "condition") == 0)
		{
			PushEnv(co, *s);
			lua_setfenv(co, -2);
			lua::Arm(co, m_limit);
			if (lua_resume(co, 0) == 0)
				result = lua_gettop(co) > 0 && lua_toboolean(co, -1) != 0;
			else
				OnError(questName, lua_isstring(co, -1) ? lua_tostring(co, -1) : "condition failed");
			lua::Disarm(co);
		}
		lua_unref(L, ref);
		return result;
	}
}
