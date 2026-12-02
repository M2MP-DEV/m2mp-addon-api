// SPDX-License-Identifier: MIT
#pragma once

// The reload chain of a game core (docs/porting.md): ask the proto reload, wait for its result with the expected revision,
// then run the data steps in order. Each step swaps its own data only on success. The chain is a state machine driven
// by Tick(), so the game thread never waits. One chain per core; the core that was asked starts the proto reload, the
// others wait for the result.

#include <functional>
#include <string>
#include <vector>

#include <m2mp/addon/host.h>

namespace m2mp::addon
{
	class IReloadHost : public IHost
	{
	public:
		// Asks the proto reload for this revision; a ticket (never 0), or 0 when it cannot be asked now.
		virtual unsigned RequestProtoReload(unsigned revision) = 0;
		// The result of an asked reload, once it has come.
		virtual bool TakeProtoOutcome(unsigned ticket, bool& ok, std::string& reason) = 0;
		// The revision of the proto tables in use.
		virtual unsigned AppliedProtoRevision() = 0;
		// The end of the chain on this core, for the operator's view.
		virtual void ReportReload(unsigned revision, const std::string& area, bool ok, const std::string& reason) = 0;
	};

	class ReloadChain
	{
	public:
		typedef std::function<bool(std::string& reason)> StepFn;

		explicit ReloadChain(IReloadHost& host, int limitSeconds = 60);

		// A data step that runs after the proto tables are in use (drops, shops, groups, texts ...).
		void AddStep(const std::string& area, StepFn run);

		// Starts a chain for the revision of the addon state. False (and a reason) when one is still running, or when
		// the initiator's request cannot be asked.
		bool Start(bool initiator, unsigned revision, std::string& reason);

		// Once a second.
		void Tick();

		bool Busy() const { return m_phase != IDLE; }

	private:
		enum Phase { IDLE, WAIT_PROTO };
		void Finish(bool ok, const std::string& reason);
		void ProtoDone();

		IReloadHost& m_host;
		int m_limit;
		Phase m_phase = IDLE;
		unsigned m_ticket = 0;
		unsigned m_revision = 0;
		long long m_started = 0;
		std::vector<std::pair<std::string, StepFn> > m_steps;
	};
}
