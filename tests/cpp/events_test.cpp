// SPDX-License-Identifier: MIT
// The event bus: only subscribers are called, bots are skipped, a busy quest is counted, a veto stops the dispatch, only
// changeable fields change, an error counts as no veto, time and errors are kept per add-on.
#include <cstdio>
#include <string>
#include <vector>

#include <m2mp/addon/events.h>

using namespace m2mp::addon;

static int failures;
static void check(bool ok, const char* what)
{
	if (!ok)
	{
		std::printf("FAIL: %s\n", what);
		++failures;
	}
}

struct Host : IEventHost
{
	std::vector<uint32_t> bots;
	long long now = 0;
	std::vector<std::string> ran, logs;
	std::string vetoer, busy, failing, setter;
	bool IsBot(uint32_t a) override { for (uint32_t b : bots) if (b == a) return true; return false; }
	long long NowMicros() override { return now += 10; }
	RunStatus Run(const Subscription& s, const EventSpec&, uint32_t, const EventArgs&, VetoOutcome* o) override
	{
		ran.push_back(s.addon);
		if (s.addon == busy) return RunStatus::Busy;
		if (s.addon == failing) return RunStatus::Error;
		if (o && s.addon == setter) { o->set["count"] = Value(1); o->set["vnum"] = Value(5); }
		if (o && s.addon == vetoer) o->veto = true;
		return RunStatus::Ok;
	}
	void Log(int, const std::string& t) override { logs.push_back(t); }
};

int main()
{
	Host h;
	EventBus bus(h);
	std::string err;
	check(!bus.Subscribe("nonsense", Subscription(), err) && err.find("unknown") == 0, "an unknown event is refused");
	check(!bus.Subscribe("level_up", Subscription(), err) && err.find("not sent yet") != std::string::npos, "an event without a trigger is refused");
	check(!bus.HasSubscribers("login"), "no subscriber at first");
	check(bus.Fire("login", 1, EventArgs()).delivered == 0 && h.ran.empty(), "no subscriber: nothing runs");

	{
		Subscription only1; only1.addon = "x"; only1.quest = "q";
		Subscription only2; only2.addon = "y"; only2.quest = "q";
		bus.Subscribe("message", only1, err); bus.Subscribe("message", only2, err);
		check(bus.Fire("message", 1, EventArgs(), "y").delivered == 1 && h.ran == std::vector<std::string>({"y"}), "a message reaches only the addon it belongs to");
		h.ran.clear();
		check(bus.Fire("message", 1, EventArgs()).delivered == 2, "without an addon name all subscribers run");
		h.ran.clear();
		check(bus.Fire("message", 1, EventArgs(), "zz").delivered == 0 && h.ran.empty(), "an addon without a subscription gets nothing");
		bus.Clear();
		h.ran.clear();
	}
	Subscription a; a.addon = "a"; a.quest = "q";
	Subscription b; b.addon = "b"; b.quest = "q";
	Subscription c; c.addon = "c"; c.quest = "q"; c.playersOnly = false;
	bus.Subscribe("login", a, err); bus.Subscribe("login", b, err); bus.Subscribe("login", c, err);
	h.bots.push_back(9);
	check(bus.Fire("login", 1, EventArgs()).delivered == 3 && h.ran == std::vector<std::string>({"a", "b", "c"}), "a player reaches all subscribers in order");
	h.ran.clear();
	check(bus.Fire("login", 9, EventArgs()).delivered == 1 && h.ran == std::vector<std::string>({"c"}), "a bot reaches only the subscriber that asked for bots");

	h.ran.clear(); h.busy = "b"; h.failing = "c";
	FireResult r = bus.Fire("login", 1, EventArgs());
	auto stats = bus.TakeStats();
	check(r.delivered == 1 && stats[{"b", "login"}].skippedBusy == 1 && stats[{"c", "login"}].errors == 1, "busy is counted and left out, an error is counted");
	check(stats[{"a", "login"}].calls == 2 && stats[{"a", "login"}].micros > 0, "time and calls per add-on");
	check(bus.TakeStats().empty(), "the statistics are cleared when taken");

	h.busy = h.failing = "";
	Subscription v1; v1.addon = "v1"; v1.quest = "q";
	Subscription v2; v2.addon = "v2"; v2.quest = "q";
	Subscription v3; v3.addon = "v3"; v3.quest = "q";
	bus.Subscribe("before_exchange_item", v1, err); bus.Subscribe("before_exchange_item", v2, err); bus.Subscribe("before_exchange_item", v3, err);
	h.ran.clear(); h.setter = "v1"; h.vetoer = "v2";
	EventArgs args; args["vnum"] = Value(100); args["count"] = Value(5); args["target_pid"] = Value(7);
	r = bus.Fire("before_exchange_item", 1, args);
	check(r.vetoed && r.vetoedBy == "v2" && h.ran == std::vector<std::string>({"v1", "v2"}), "the first veto ends the dispatch");
	check(r.args["vnum"].integer == 100 && r.args["count"].integer == args["count"].integer, "a veto event with no changeable fields changes nothing");
	check(!h.logs.empty() && h.logs[0].find("does not allow") != std::string::npos, "an attempt to change a field is logged");

	h.vetoer = ""; h.failing = "v1";
	h.ran.clear();
	r = bus.Fire("before_exchange_item", 1, args);
	check(!r.vetoed && h.ran.size() == 3, "an error in a veto counts as no veto");

	bus.RemoveAddon("v2");
	h.ran.clear(); h.failing = "";
	bus.Fire("before_exchange_item", 1, args);
	check(h.ran == std::vector<std::string>({"v1", "v3"}), "a removed add-on no longer runs");
	bus.Suspend("v1");
	h.ran.clear();
	bus.Fire("before_exchange_item", 1, args);
	check(h.ran == std::vector<std::string>({"v3"}) && bus.IsSuspended("v1"), "a suspended add-on is skipped");
	bus.TakeStats();
	bus.Fire("before_exchange_item", 1, args);
	check(bus.TakeStats().count({"v1", "before_exchange_item"}) == 0, "a suspended add-on is not counted");
	bus.Resume("v1");
	h.ran.clear();
	bus.Fire("before_exchange_item", 1, args);
	check(h.ran == std::vector<std::string>({"v1", "v3"}), "a resumed add-on runs again");
	size_t n = 0;
	const EventSpec* all = AllEvents(n);
	check(n >= 12 && all[0].name == std::string("login"), "the table of events");
	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures ? 1 : 0;
}
