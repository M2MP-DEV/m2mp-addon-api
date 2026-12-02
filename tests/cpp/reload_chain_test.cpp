// SPDX-License-Identifier: MIT
// The reload chain: the initiator asks and waits for the ticket, other cores wait for the revision, steps run in order and
// stop at the first refusal, a missing answer ends the chain after the limit (docs/porting.md).
#include <cstdio>
#include <string>
#include <vector>

#include <m2mp/addon/reload.h>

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

struct FakeHost : IReloadHost
{
	long long now = 100;
	unsigned nextTicket = 5, applied = 0, asked = 0;
	bool outcomeReady = false, outcomeOk = true, canAsk = true;
	std::string outcomeReason;
	struct Report { unsigned revision; std::string area; bool ok; std::string reason; };
	std::vector<Report> reports;
	void Log(int, const std::string&) override {}
	long long NowSeconds() override { return now; }
	bool ReadFile(const std::string&, std::string&) override { return false; }
	unsigned RequestProtoReload(unsigned revision) override { asked = revision; return canAsk ? nextTicket : 0; }
	bool TakeProtoOutcome(unsigned ticket, bool& ok, std::string& reason) override
	{
		if (!outcomeReady || ticket != nextTicket)
			return false;
		ok = outcomeOk;
		reason = outcomeReason;
		return true;
	}
	unsigned AppliedProtoRevision() override { return applied; }
	void ReportReload(unsigned revision, const std::string& area, bool ok, const std::string& reason) override { reports.push_back({ revision, area, ok, reason }); }
};

int main()
{
	std::string why;
	{
		FakeHost host;
		ReloadChain chain(host);
		std::vector<std::string> ran;
		chain.AddStep("drops", [&](std::string&) { ran.push_back("drops"); return true; });
		chain.AddStep("texts", [&](std::string&) { ran.push_back("texts"); return true; });
		check(chain.Start(true, 9, why) && host.asked == 9 && chain.Busy(), "the initiator asks the proto reload");
		chain.Tick();
		check(ran.empty() && host.reports.empty(), "nothing runs before the answer");
		check(!chain.Start(true, 9, why) && why.find("still running") != std::string::npos, "a second start is refused while one runs");
		host.outcomeReady = true;
		chain.Tick();
		check(ran == std::vector<std::string>({ "drops", "texts" }) && host.reports.size() == 1 && host.reports[0].ok && host.reports[0].revision == 9 && !chain.Busy(), "after the answer the steps run in order");
	}
	{
		FakeHost host;
		host.applied = 4;
		ReloadChain chain(host);
		int ran = 0;
		chain.AddStep("drops", [&](std::string&) { ++ran; return true; });
		check(chain.Start(false, 9, why) && host.asked == 0, "a peer core does not ask");
		chain.Tick();
		check(ran == 0, "it waits while the applied revision is lower");
		host.applied = 9;
		chain.Tick();
		check(ran == 1 && host.reports.size() == 1 && host.reports[0].ok, "it goes on when the revision is in use");
	}
	{
		FakeHost host;
		ReloadChain chain(host);
		bool second = false;
		chain.AddStep("drops", [&](std::string& r) { r = "does not load"; return false; });
		chain.AddStep("texts", [&](std::string&) { second = true; return true; });
		chain.Start(true, 3, why);
		host.outcomeReady = true;
		chain.Tick();
		check(!second && host.reports.size() == 1 && !host.reports[0].ok && host.reports[0].reason == "drops: does not load", "a refusing step ends the chain");
	}
	{
		FakeHost host;
		host.outcomeReady = true;
		host.outcomeOk = false;
		host.outcomeReason = "item 5 twice";
		ReloadChain chain(host);
		bool ran = false;
		chain.AddStep("drops", [&](std::string&) { ran = true; return true; });
		chain.Start(true, 3, why);
		chain.Tick();
		check(!ran && host.reports.size() == 1 && host.reports[0].reason == "proto: item 5 twice", "a refused proto reload runs no step");
	}
	{
		FakeHost host;
		ReloadChain chain(host, 60);
		chain.Start(true, 3, why);
		host.now += 61;
		chain.Tick();
		check(host.reports.size() == 1 && !host.reports[0].ok && host.reports[0].reason.find("no answer") != std::string::npos, "no answer ends the chain after the limit");
		host.canAsk = false;
		check(!chain.Start(true, 4, why) && why.find("cannot be asked") != std::string::npos && !chain.Busy(), "a request that cannot be asked is refused");
	}
	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures != 0;
}
