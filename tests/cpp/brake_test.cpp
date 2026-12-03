// SPDX-License-Identifier: MIT
// The emergency brake: the error window, the time budget over several minutes, a stop decided elsewhere, reactivation,
// the write limiter and the report text.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>
#include <string>

#include <m2mp/addon/brake.h>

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

int main()
{
	BrakeConfig config;
	config.errorsPerWindow = 3;
	config.windowSeconds = 60;
	config.budgetMicrosPerMinute = 1000;
	config.budgetMinutes = 3;
	Brake brake(config);
	BrakeStop stop;

	// errors: more than 3 inside 60 seconds stop the addon, once
	check(!brake.OnError("a", 0, stop) && !brake.OnError("a", 10, stop) && !brake.OnError("a", 20, stop), "three errors are inside the budget");
	check(brake.OnError("a", 30, stop) && stop.addon == "a" && stop.reason.find("more than 3 errors in 60 seconds") == 0, "the fourth error stops the addon");
	check(brake.IsStopped("a") && brake.Reason("a") == stop.reason, "the stop is remembered with its reason");
	check(!brake.OnError("a", 31, stop), "a stopped addon reports its stop only once");
	check(!brake.OnError("b", 31, stop) && !brake.IsStopped("b"), "another addon is not touched");

	// errors older than the window do not count
	for (int i = 0; i < 3; ++i)
		check(!brake.OnError("c", i * 100, stop), "spread-out errors stay inside the budget");
	check(!brake.IsStopped("c"), "errors a window apart never add up");

	// time: over the budget three minutes in a row; one quiet minute ends the streak
	check(!brake.OnMinute("t", 5000, stop) && !brake.OnMinute("t", 5000, stop), "two minutes over the budget are not enough");
	check(!brake.OnMinute("t", 10, stop), "a quiet minute ends the streak");
	check(!brake.OnMinute("t", 5000, stop) && !brake.OnMinute("t", 5000, stop), "the streak starts again");
	check(brake.OnMinute("t", 5000, stop) && stop.addon == "t" && stop.reason.find("per minute for 3 minutes") != std::string::npos, "three in a row stop the addon");
	check(!brake.OnMinute("t", 5000, stop), "reported once");
	check(!brake.OnMinute("u", 1000, stop) && !brake.OnMinute("u", 1000, stop) && !brake.OnMinute("u", 1000, stop), "exactly the budget is allowed");
	BrakeConfig off = config;
	off.budgetMicrosPerMinute = 0;
	Brake noTime(off);
	check(!noTime.OnMinute("x", 1ULL << 40, stop) && !noTime.OnMinute("x", 1ULL << 40, stop) && !noTime.OnMinute("x", 1ULL << 40, stop) && !noTime.OnMinute("x", 1ULL << 40, stop), "a budget of 0 switches the time check off");

	// a stop decided on another core
	check(brake.MarkStopped("p", "from a peer") && !brake.MarkStopped("p", "again") && brake.Reason("p") == "from a peer", "a peer's stop is remembered once");
	check(brake.Stopped().size() == 3, "the list holds a, t and p");

	// reactivation: stopped no more, counters from zero
	brake.Reactivate("a");
	check(!brake.IsStopped("a") && brake.Reason("a").empty(), "reactivated");
	check(!brake.OnError("a", 40, stop) && !brake.OnError("a", 41, stop) && !brake.OnError("a", 42, stop) && brake.OnError("a", 43, stop), "the counters start from zero");

	// the write limiter: burst, then the rate, per addon
	WriteLimiter limiter(10, 5);
	int allowed = 0;
	for (int i = 0; i < 20; ++i)
		allowed += limiter.Allow("w", 1000) ? 1 : 0;
	check(allowed == 5, "a burst of 5, then nothing at the same instant");
	check(!limiter.Allow("w", 1050) && limiter.Allow("w", 1100), "10 per second: the next token comes after 100 ms");
	check(limiter.Allow("other", 1100), "another addon has its own bucket");
	int later = 0;
	for (int i = 0; i < 20; ++i)
		later += limiter.Allow("w", 600000) ? 1 : 0;
	check(later == 5, "a long pause refills only up to the burst");
	WriteLimiter unlimited(0, 0);
	check(unlimited.Allow("w", 0) && unlimited.Allow("w", 0), "a rate of 0 switches the limit off");

	// the stops over a restart
	namespace fs = std::filesystem;
	const std::string dir = (fs::temp_directory_path() / "addon_brake_test").string();
	fs::remove_all(dir);
	std::vector<BrakeStop> kept;
	check(LoadStops(dir, kept) && kept.empty(), "no folder, no stops");
	check(SaveStop(dir, {"hello", "too many errors"}) && SaveStop(dir, {"b", ""}) && SaveStop(dir, {"hello", "again"}), "stops are kept");
	check(!SaveStop(dir, {"../x", "out"}) && !SaveStop(dir, {"", "none"}), "an id never leaves the folder");
	check(LoadStops(dir, kept) && kept.size() == 2 && kept[0].addon == "b" && kept[1].addon == "hello" && kept[1].reason == "again", "one file per addon, the latest reason");
	std::error_code ec;
	const fs::path outside = fs::path(dir) / "outside";
	{ std::ofstream(outside) << "keep"; }
	fs::create_symlink(outside, fs::path(dir) / "linked.stop", ec);
	if (!ec)
	{
		std::string content;
		SaveStop(dir, {"linked", "stop"});
		std::ifstream(outside) >> content;
		check(content == "keep" && !fs::is_symlink(fs::path(dir) / "linked.stop"), "a link is replaced, not written through");
	}
	check(ClearStop(dir, "hello") && ClearStop(dir, "b") && ClearStop(dir, "linked") && ClearStop(dir, "never"), "the operator's reload removes them");
	check(LoadStops(dir, kept) && kept.empty(), "nothing left");
	check(!LoadStops(outside.string(), kept), "a stop folder that cannot be read is not an empty one");
	fs::remove_all(dir);

	// the report
	BrakeStop shown;
	shown.addon = "hello";
	shown.reason = "more than \"3\" errors";
	const std::string json = BrakeReportJson(shown, "ch1_13000", "1.0.0", 1790000000);
	check(json.find("\"component\": \"addon:hello\"") != std::string::npos && json.find("\\\"3\\\"") != std::string::npos
		&& json.find("\"time\": 1790000000") != std::string::npos && json.find("\"core\": \"ch1_13000\"") != std::string::npos, "the report names the component, the core and the time, quotes escaped");

	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures ? 1 : 0;
}
