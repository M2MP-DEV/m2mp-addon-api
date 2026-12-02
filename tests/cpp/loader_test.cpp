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
	Loader loader(host);
	loader.Load(state(3, entry("hello") + "," + entry("broken") + "," + entry("dev") + "," + entry("gone") + "," + entry("off", "disabled")));
	check(loader.Done() && loader.Order().size() == 2, "two addons load");
	check(loader.IsLoaded("hello") && loader.IsLoaded("dev") && !loader.IsLoaded("broken"), "the broken one does not");
	check(loader.Addons().size() == 2 && loader.Addons()[1].id == "hello" && loader.Addons()[1].hasQuests, "addons list (hello has a quest folder)");
	check(loader.ClaimedGroups().count("market") == 1, "a group is claimed");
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

	FakeHost host2;
	Loader bad(host2);
	bad.Load("not json");
	check(!bad.Done() && !host2.log.empty(), "an unreadable state loads nothing and is logged");
	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures != 0;
}
