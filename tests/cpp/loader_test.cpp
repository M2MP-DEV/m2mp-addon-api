// SPDX-License-Identifier: MIT
// The loader with a host that keeps files in memory: first load, status file, refusals, a later state change as
// pending_restart, groups and quests (docs/integration-server.md).
#include <cstdio>
#include <map>
#include <string>

#include <m2mp/addon/loader.h>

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

struct FakeHost : ILoaderHost
{
	std::map<std::string, std::string> files;
	std::map<std::string, std::string> systems;
	std::map<std::string, std::string> integrity;
	std::vector<std::string> log;
	void Log(int, const std::string& text) override { log.push_back(text); }
	long long NowSeconds() override { return 5; }
	bool ReadFile(const std::string& path, std::string& out) override
	{
		auto it = files.find(path);
		if (it == files.end())
			return false;
		out = it->second;
		return true;
	}
	std::string AddonDir() override { return "/a"; }
	std::string CoreName() override { return "ch1_1"; }
	long long UnixTime() override { return 1700000000; }
	std::map<std::string, std::string> HostSystems() override { return systems; }
	std::string CheckIntegrity(const std::string& id, const std::string&, bool& unsignedPackage) override
	{
		unsignedPackage = id == "dev";
		auto it = integrity.find(id);
		return it == integrity.end() ? "" : it->second;
	}
	bool PathExists(const std::string& path) override { return files.count(path + "/q.quest") != 0; }
	bool WriteFileAtomic(const std::string& path, const std::string& text) override { files[path] = text; return true; }
};

static std::string manifest(const std::string& id, const std::string& extra = "")
{
	return "{\"id\":\"" + id + "\",\"version\":\"1.0.0\",\"api\":\">=1 <2\",\"permissions\":[],\"restart\":\"server\"" + extra + "}";
}

static std::string state(int revision, const std::string& addons)
{
	return "{\"format\":1,\"revision\":" + std::to_string(revision) + ",\"addons\":{" + addons + "}}";
}

static std::string entry(const std::string& id, const std::string& st = "active")
{
	return "\"" + id + "\":{\"version\":\"1.0.0\",\"state\":\"" + st + "\",\"blocks\":[],\"approved_permissions\":[],\"pending\":false}";
}

int main()
{
	FakeHost host;
	host.files["/a/unpacked/hello/1.0.0/addon.json"] = manifest("hello", ",\"group\":\"market\"");
	host.files["/a/unpacked/hello/1.0.0/server/quests/q.quest"] = "";
	host.files["/a/unpacked/broken/1.0.0/addon.json"] = manifest("broken");
	host.integrity["broken"] = "file differs from the package: x";
	host.files["/a/unpacked/dev/1.0.0/addon.json"] = manifest("dev");
	host.files["/a/unpacked/dev/1.0.0/addon.json"] = manifest("dev", ",\"events\":[{\"name\":\"login\"},{\"name\":\"item_acquired\",\"players_only\":false}]");
	Loader loader(host);
	loader.Load(state(3, entry("hello") + "," + entry("broken") + "," + entry("dev") + "," + entry("gone") + "," + entry("off", "disabled")));
	check(loader.Done() && loader.Order().size() == 2, "two addons load");
	check(loader.IsLoaded("hello") && loader.IsLoaded("dev") && !loader.IsLoaded("broken"), "the broken one does not");
	check(loader.Addons().size() == 2 && loader.Addons()[1].id == "hello" && loader.Addons()[1].hasQuests, "addons list (hello has a quest folder)");
	check(loader.ClaimedGroups().count("market") == 1, "a group is claimed");
	check(loader.Subscriptions().size() == 2 && loader.Subscriptions()[0].event == "login" && loader.Subscriptions()[0].sub.addon == "dev" && loader.Subscriptions()[0].sub.playersOnly
		&& loader.Subscriptions()[1].event == "item_acquired" && !loader.Subscriptions()[1].sub.playersOnly, "subscriptions of the manifests, in load order");
	check(loader.Manifests().size() == 2 && loader.Manifests().count("hello") && !loader.Manifests().count("broken")
		&& loader.ManifestTexts().at("dev") == host.files["/a/unpacked/dev/1.0.0/addon.json"], "manifests and their texts of the loaded addons");
	const std::string status = host.files["/a/status/ch1_1.json"];
	check(status.find("\"hello\": {\"result\": \"loaded\"") != std::string::npos, "status: loaded");
	check(status.find("\"broken\": {\"result\": \"rejected\", \"reason\": \"integrity: file differs") != std::string::npos, "status: refused with the reason");
	check(status.find("\"gone\": {\"result\": \"rejected\", \"reason\": \"integrity: the unpacked package is missing\"") != std::string::npos, "status: no unpacked package");
	check(status.find("\"dev\": {\"result\": \"loaded\", \"reason\": \"\", \"version\": \"1.0.0\", \"unsigned\": true}") != std::string::npos, "status: unsigned package");
	check(status.find("\"off\"") == std::string::npos && status.find("\"revision_read\": 3") != std::string::npos && status.find("1700000000") != std::string::npos, "status: only active addons, revision, time");

	loader.Load(state(4, entry("hello") + "," + entry("dev") + "," + entry("late")));
	host.files["/a/unpacked/late/1.0.0/addon.json"] = manifest("late");
	loader.Load(state(5, entry("hello") + "," + entry("late")));
	const std::string later = host.files["/a/status/ch1_1.json"];
	check(loader.Order().size() == 2 && !loader.IsLoaded("late"), "a later state does not load more");
	check(later.find("\"late\": {\"result\": \"pending_restart\"") != std::string::npos && later.find("\"hello\": {\"result\": \"loaded\"") != std::string::npos, "status: the new addon waits for the restart");
	check(loader.UnpackedDir(loader.Addons()[1]) == "/a/unpacked/hello/1.0.0" && loader.GeneratedDir(7) == "/a/generated/7", "folders");

	EventStats stats; stats.calls = 3; stats.micros = 120; stats.errors = 1; stats.skippedBusy = 2;
	std::map<std::pair<std::string, std::string>, EventStats> sums;
	sums[std::make_pair(std::string("hello"), std::string("login"))] = stats;
	loader.SetEventStats(sums);
	const std::string timed = host.files["/a/status/ch1_1.json"];
	check(timed.find("\"events\": {\n    \"hello\": {\"login\": {\"calls\": 3, \"micros\": 120, \"errors\": 1, \"skipped_busy\": 2}}\n  }") != std::string::npos
		&& timed.find("\"addons\"") != std::string::npos, "status: event time per addon and event");
	loader.SetEventStats(std::map<std::pair<std::string, std::string>, EventStats>());
	check(host.files["/a/status/ch1_1.json"].find("\"events\": {}") != std::string::npos, "status: a quiet minute empties the sums");

	std::map<std::string, std::string> stopped;
	stopped["hello"] = "more than 20 errors in 60 seconds";
	loader.SetBrakeState(stopped, 1000);
	const std::string braked = host.files["/a/status/ch1_1.json"];
	check(braked.find("\"brake\": {\n    \"hello\": {\"reason\": \"more than 20 errors in 60 seconds\", \"at\": 1000}\n  }") != std::string::npos
		&& braked.find("\"events\"") != std::string::npos, "status: an addon the brake stopped, with reason and time");
	loader.SetBrakeState(stopped, 2000);
	check(host.files["/a/status/ch1_1.json"].find("\"at\": 1000") != std::string::npos, "status: the time of the stop stays the first one");
	loader.SetBrakeState(std::map<std::string, std::string>(), 3000);
	check(host.files["/a/status/ch1_1.json"].find("\"brake\"") == std::string::npos, "status: switched on again, no brake entry");

	FakeHost host2;
	Loader bad(host2);
	bad.Load("not json");
	check(!bad.Done() && !host2.log.empty(), "an unreadable state loads nothing and is logged");
	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures != 0;
}
