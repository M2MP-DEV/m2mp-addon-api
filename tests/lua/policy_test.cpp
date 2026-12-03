// SPDX-License-Identifier: MIT
// Quest policy of the core: prefixes, rights to functions, error budget, environment of a quest (docs/sandbox.md).
// Built and run by tests/lua/run.sh.
#include <cstdio>
#include <filesystem>
#include <cstring>
#include <string>
#include <vector>

extern "C"
{
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}
#include <m2mp/addon/quest_policy.h>

static int failures;
static void check(bool ok, const char* what)
{
	if (!ok)
	{
		std::printf("FAIL: %s\n", what);
		++failures;
	}
}

struct TestHost : m2mp::addon::IHost
{
	long long now = 1000;
	std::vector<std::string> log;
	void Log(int, const std::string& text) override { log.push_back(text); }
	long long NowSeconds() override { return now; }
	bool ReadFile(const std::string&, std::string&) override { return false; }
};

static int f_name(lua_State* L) { lua_pushstring(L, "Test"); return 1; }
static int f_create(lua_State* L) { lua_pushnumber(L, 1); return 1; }

static std::string run(lua_State* L, m2mp::addon::QuestPolicy& policy, const std::string& quest, const char* code, bool* ok = NULL)
{
	lua_State* co = lua_newthread(L);
	const int ref = lua_ref(L, 1);
	std::string out;
	bool good = false;
	if (luaL_loadbuffer(co, code, strlen(code), "t") == 0 && policy.PrepareChunk(co, quest))
	{
		policy.BeforeResume(co, quest);
		good = lua_resume(co, 0) == 0;
		out = lua_gettop(co) > 0 && lua_isstring(co, -1) ? lua_tostring(co, -1) : "";
		policy.Closed(co);
	}
	if (ok)
		*ok = good;
	lua_unref(L, ref);
	return out;
}

int main()
{
	using m2mp::addon::QuestPolicy;
	check(QuestPolicy::Prefix("hello") == "a_hello__", "a plain id");
	check(QuestPolicy::Prefix("my.cool-addon") == "a_mycooladdon__", "punctuation of the id is dropped");
	check(QuestPolicy::Prefix("ab").empty() && QuestPolicy::Prefix(std::string(25, 'a')).empty(), "too short or too long");

	lua_State* L = lua_open();
	luaopen_base(L);
	luaopen_string(L);
	luaopen_io(L);
	static const luaL_reg pc[] = { { "get_name", f_name }, { NULL, NULL } };
	luaL_openlib(L, "pc", pc, 0);
	static const luaL_reg item[] = { { "create", f_create }, { NULL, NULL } };
	luaL_openlib(L, "item", item, 0);

	TestHost host;
	QuestPolicy policy(host, 100000, 3);
	const std::string rights = "right\tfunction\nbase\tpc.get_name\nitem.create\titem.create\n";
	policy.Configure({ { "hello", { "data.texts" } }, { "rich", { "item.create" } }, { "he.llo", {} }, { "ab", {} } }, rights);
	check(host.log.size() == 2, "the short id and the id with the same prefix are refused and logged");
	check(policy.IsAddonQuest("a_hello__greet") && !policy.IsAddonQuest("a_hell__x") && !policy.IsAddonQuest("greet"), "quests belong by prefix");

	check(run(L, policy, "a_hello__q", "return pc.get_name()") == "Test", "the base right gives pc.get_name");
	check(run(L, policy, "a_hello__q", "return type(item)") == "nil", "no right, no item table");
	check(run(L, policy, "a_rich__q", "return item.create()") == "1", "the approved right gives item.create");
	check(run(L, policy, "a_rich__q", "local f = pc return type(f.get_secret)") == "nil", "no function outside the lists, also through a local");
	check(run(L, policy, "core_quest", "return type(pc)") == "table", "a quest of the host keeps the globals");

	// the state file of an addon quest: its functions run in the addon's environment, not in the globals
	{
		const std::string pathText = (std::filesystem::temp_directory_path() / "m2mp_addon_state_test.lua").string();
		const char* path = pathText.c_str();
		FILE* f = std::fopen(path, "w");
		check(f != NULL, "a temporary file can be written");
		if (!f)
			return 1;
		std::fputs("a_rich__q = { start = 0 }\nfunction a_rich__q.leak() return io end\nfunction a_rich__q.name() return pc.get_name() end\n", f);
		std::fclose(f);
		std::string error;
		check(policy.LoadStateFile(L, "a_rich__q", path, error), "the state file of an addon quest loads");
		check(run(L, policy, "a_rich__q", "return type(a_rich__q.leak())") == "nil", "a quest function that returns io gets nil");
		check(run(L, policy, "a_rich__q", "return a_rich__q.name()") == "Test", "a quest function can use what the addon may");
		lua_getglobal(L, "a_rich__q");
		check(lua_istable(L, -1), "the state table is in the globals for the host");
		lua_pop(L, 1);
		check(!policy.LoadStateFile(L, "core_quest", path, error), "a state file of a host quest is not loaded this way");
		std::FILE* g = std::fopen(path, "w");
		if (g)
		{
			std::fputs("x = 1\n", g);
			std::fclose(g);
		}
		check(!policy.LoadStateFile(L, "a_rich__q", path, error) && !error.empty(), "an assignment to a global name fails the file");
		std::remove(path);
	}
	check(policy.ForeignPrefixedGlobals(L).empty(), "no foreign a_ names so far");
	lua_pushnumber(L, 1);
	lua_setglobal(L, "a_core_thing");
	check(policy.ForeignPrefixedGlobals(L).size() == 1, "a host global that begins with a_ is found");

	bool ok = true;
	run(L, policy, "a_hello__q", "local i = 0 while 1 do i = i + 1 end", &ok);
	check(!ok, "an endless loop is stopped");
	check(!policy.OnError("a_hello__q", "limit") && !policy.OnError("a_hello__q", "limit") && !policy.OnError("a_hello__q", "limit"), "three errors are inside the budget");
	check(policy.OnError("a_hello__q", "limit") && policy.IsStopped("a_hello__q"), "the fourth error in a minute stops the addon");
	check(!policy.PrepareChunk(lua_newthread(L), "a_hello__q"), "a stopped addon's quests do not run");
	check(!policy.OnError("core_quest", "x"), "errors of host quests are not counted");
	host.now += 120;
	check(!policy.OnError("a_rich__q", "x"), "errors older than a minute do not count");

	// a brake shared with the host: the errors are counted there, a stop decided elsewhere stops the quests, Resume runs them again
	{
		m2mp::addon::Brake shared(m2mp::addon::BrakeConfig{ 2, 60, 0, 1 });
		policy.SetBrake(&shared);
		check(!policy.OnError("a_rich__q", "x") && !policy.OnError("a_rich__q", "x") && policy.OnError("a_rich__q", "x") && shared.IsStopped("rich"), "the shared brake counts the errors");
		check(policy.IsStopped("a_rich__q") && !policy.PrepareChunk(lua_newthread(L), "a_rich__q"), "its stop stops the quests");
		check(policy.Resume("rich") && !policy.IsStopped("a_rich__q"), "Resume lets them run");
		check(policy.Stop("hello") && policy.IsStopped("a_hello__q") && !policy.Stop("nobody") && !policy.Resume("nobody"), "Stop is for known addons only");
		policy.SetBrake(nullptr);
	}

	lua_close(L);
	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures != 0;
}
