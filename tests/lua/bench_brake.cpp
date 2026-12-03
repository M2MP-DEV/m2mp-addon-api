// SPDX-License-Identifier: MIT
// Micro-benchmark behind the default limits of the emergency brake (docs/brake.md, "How the defaults were measured").
// Runs typical addon handlers as event subscriptions through the path the host uses (EventBus::Fire -> a coroutine ->
// QuestPolicy::PrepareChunk / BeforeResume with the instruction hook armed -> lua_resume -> Closed) and prints median and p99
// per run, plus the cost of the brake bookkeeping. Usage: BENCH=1 sh tests/lua/run.sh   (about 10 seconds; build with -O2).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C"
{
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}
#include <m2mp/addon/brake.h>
#include <m2mp/addon/events.h>
#include <m2mp/addon/quest_policy.h>

using namespace m2mp::addon;
typedef std::chrono::steady_clock Clock;

static long long nowNanos() { return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); }

struct BenchHost : IHost
{
	void Log(int, const std::string&) override {}
	long long NowSeconds() override { return nowNanos() / 1000000000LL; }
	bool ReadFile(const std::string&, std::string&) override { return false; }
};

// Runs the function in `fnRef` as a quest of the addon, like the host does for a subscription.
struct LuaHost : IEventHost
{
	lua_State* L;
	QuestPolicy& policy;
	int fnRef = 0;
	bool failed = false;
	LuaHost(lua_State* state, QuestPolicy& p) : L(state), policy(p) {}
	bool IsBot(uint32_t) override { return false; }
	long long NowMicros() override { return nowNanos() / 1000; }
	void Log(int, const std::string&) override {}
	RunStatus Run(const Subscription& sub, const EventSpec&, uint32_t, const EventArgs&, VetoOutcome* outcome) override
	{
		lua_State* co = lua_newthread(L);
		const int anchor = lua_ref(L, 1);
		lua_getref(L, fnRef);
		lua_xmove(L, co, 1);
		RunStatus status = RunStatus::Error;
		if (policy.PrepareChunk(co, sub.quest))
		{
			policy.BeforeResume(co, sub.quest);
			if (lua_resume(co, 0) == 0)
			{
				status = RunStatus::Ok;
				if (outcome)
					outcome->veto = lua_gettop(co) > 0 && lua_toboolean(co, -1);
			}
			policy.Closed(co);
		}
		lua_unref(L, anchor);
		return status;
	}
};

struct Stats
{
	double median, p99, mean;
};

static Stats summarize(std::vector<double>& v)
{
	std::sort(v.begin(), v.end());
	double sum = 0;
	for (double x : v)
		sum += x;
	return { v[v.size() / 2], v[std::min(v.size() - 1, (size_t)(v.size() * 0.99))], sum / v.size() };
}

static void load(lua_State* L, QuestPolicy& policy, const char* code, int& ref)
{
	lua_State* co = lua_newthread(L);
	const int anchor = lua_ref(L, 1);
	if (luaL_loadbuffer(co, code, strlen(code), "bench") != 0 || !policy.PrepareChunk(co, "a_bench__q"))
	{
		std::printf("load failed: %s\n", lua_tostring(co, -1));
		std::exit(1);
	}
	lua_pushvalue(co, -1);
	ref = lua_ref(co, 1);
	lua_unref(L, anchor);
}

static void setup(lua_State* L, QuestPolicy& policy, const char* code)
{
	lua_State* co = lua_newthread(L);
	const int anchor = lua_ref(L, 1);
	if (luaL_loadbuffer(co, code, strlen(code), "setup") != 0 || !policy.PrepareChunk(co, "a_bench__q"))
		std::exit(1);
	policy.BeforeResume(co, "a_bench__q");
	if (lua_resume(co, 0) != 0)
	{
		std::printf("setup failed: %s\n", lua_tostring(co, -1));
		std::exit(1);
	}
	policy.Closed(co);
	lua_unref(L, anchor);
}

int main()
{
	BenchHost host;
	lua_State* L = lua_open();
	luaopen_base(L);
	luaopen_string(L);
	luaopen_table(L);
	luaopen_math(L);
	QuestPolicy policy(host, 1000000, 20);
	policy.Configure({ { "bench", {} } }, "right\tfunction\n");
	setup(L, policy,
		"a_bench__player = { name = 'Alice', level = 42, gold = 123456, map = 'metin2_map_a1' }\n"
		"a_bench__counts = {}\n"
		"a_bench__text = 'The quick brown fox'\n"
		"function a_bench__greet(name) return string.format('Welcome back, %s!', name) end\n");

	struct Case { const char* name; const char* event; const char* code; int runs; };
	const Case cases[] = {
		{ "a login greeter", "login",
			"local p = a_bench__player local s = string.format('%s (level %d) enters %s', p.name, p.level, p.map) "
			"local g = a_bench__greet(p.name) return false", 100000 },
		{ "b item_acquired counter", "item_acquired",
			"local v = 27001 local n = (a_bench__counts[v] or 0) + 3 a_bench__counts[v] = n "
			"a_bench__counts.total = (a_bench__counts.total or 0) + 1 return false", 100000 },
		{ "c veto check", "before_exchange_item",
			"local p = a_bench__player if p.level < 30 or p.gold < 1000 then return true end return false", 100000 },
		{ "d heavy: 200 loop, strings", "login",
			"local t = a_bench__text local n = 0 for i = 1, 200 do local s = string.format('%d:%s', i, string.sub(t, 1, 1 + math.mod(i, 10))) "
			"s = string.upper(s) .. string.rep('x', 3) n = n + string.len(s) end return false", 20000 },
		{ "e runaway (1,000,000 instr.)", "login", "local i = 0 while 1 do i = i + 1 end", 150 },
	};

	std::printf("%-30s %10s %10s %10s\n", "handler (per run, us)", "median", "p99", "mean");
	double heavyMedian = 0, typicalMedian = 0;
	for (const Case& c : cases)
	{
		std::string code = c.code;
		for (size_t pos; (pos = code.find("%%")) != std::string::npos;)
			code.replace(pos, 2, "%");
		EventBus* bus = nullptr;
		LuaHost lh(L, policy);
		int ref = 0;
		load(L, policy, code.c_str(), ref);
		lh.fnRef = ref;
		EventBus b(lh);
		bus = &b;
		Subscription sub;
		sub.addon = "bench";
		sub.quest = "a_bench__q";
		std::string err;
		bus->Subscribe(c.event, sub, err);
		for (int i = 0; i < 200; ++i)
			bus->Fire(c.event, 1, EventArgs());   // warm-up
		bus->TakeStats();
		std::vector<double> us;
		us.reserve(c.runs);
		for (int i = 0; i < c.runs; ++i)
		{
			const long long t0 = nowNanos();
			bus->Fire(c.event, 1, EventArgs());
			us.push_back((nowNanos() - t0) / 1000.0);
		}
		Stats s = summarize(us);
		std::printf("%-30s %10.2f %10.2f %10.2f\n", c.name, s.median, s.p99, s.mean);
		if (c.name[0] == 'a' || c.name[0] == 'b' || c.name[0] == 'c')
			typicalMedian = std::max(typicalMedian, s.median);
		if (c.name[0] == 'd')
			heavyMedian = s.median;
	}

	// the brake bookkeeping itself (nanoseconds per call)
	std::printf("\n%-40s %10s\n", "bookkeeping (ns per call)", "mean");
	const int N = 2000000;
	{
		struct NullHost : IEventHost
		{
			bool IsBot(uint32_t) override { return false; }
			long long NowMicros() override { return nowNanos() / 1000; }
			RunStatus Run(const Subscription&, const EventSpec&, uint32_t, const EventArgs&, VetoOutcome*) override { return RunStatus::Ok; }
			void Log(int, const std::string&) override {}
		} nh;
		EventBus bus(nh);
		Subscription sub;
		sub.addon = "bench";
		std::string err;
		bus.Subscribe("login", sub, err);
		long long t0 = nowNanos();
		for (int i = 0; i < N; ++i)
			bus.Fire("login", 1, EventArgs());
		std::printf("%-40s %10.1f\n", "EventBus::Fire, empty subscriber (timing+stats)", (nowNanos() - t0) / (double)N);
		t0 = nowNanos();
		long long sink = 0;
		for (int i = 0; i < N; ++i)
			sink += nowNanos();
		std::printf("%-40s %10.1f\n", "steady_clock::now", (nowNanos() - t0) / (double)N);
		if (sink == 42)
			std::printf(" ");
	}
	{
		Brake brake(BrakeConfig{ 1000000, 60, 0, 5 });   // never trips: the cost of the counting
		BrakeStop stop;
		long long t0 = nowNanos();
		for (int i = 0; i < 200000; ++i)
			brake.OnError("bench", i / 1000, stop);   // about 1000 errors per second in the window: worst case for the vector
		std::printf("%-40s %10.1f\n", "Brake::OnError (~20000 in window)", (nowNanos() - t0) / 200000.0);
	}
	{
		Brake brake(BrakeConfig{ 20, 60, 10000000ULL, 5 });
		BrakeStop stop;
		long long t0 = nowNanos();
		for (int i = 0; i < N; ++i)
			brake.OnError("bench", i / 100000, stop), brake.Reactivate("bench");
		std::printf("%-40s %10.1f\n", "Brake::OnError + Reactivate (cold)", (nowNanos() - t0) / (double)N);
		t0 = nowNanos();
		for (int i = 0; i < N; ++i)
			brake.OnMinute("bench", 1000, stop);
		std::printf("%-40s %10.1f\n", "Brake::OnMinute", (nowNanos() - t0) / (double)N);
	}
	{
		WriteLimiter limiter(20, 40);
		long long t0 = nowNanos();
		unsigned allowed = 0;
		for (int i = 0; i < N; ++i)
			allowed += limiter.Allow("bench", i / 1000) ? 1 : 0;
		std::printf("%-40s %10.1f\n", "WriteLimiter::Allow", (nowNanos() - t0) / (double)N);
		if (allowed == 12345678)
			std::printf(" ");
	}

	// what the numbers mean for the budget: one core's time per minute at a given load
	std::printf("\nrun time of the typical handlers (max median) %.2f us, heavy handler %.2f us\n", typicalMedian, heavyMedian);
	const double loads[] = { 600, 6000, 60000, 600000 };
	std::printf("%-22s %14s %14s\n", "events/min (one addon)", "typical (ms)", "heavy (ms)");
	for (double e : loads)
		std::printf("%-22.0f %14.1f %14.1f\n", e, e * typicalMedian / 1000.0, e * heavyMedian / 1000.0);
	lua_close(L);
	return 0;
}
