// SPDX-License-Identifier: MIT
#include <m2mp/addon/reload.h>

namespace m2mp::addon
{
	ReloadChain::ReloadChain(IReloadHost& host, int limitSeconds) : m_host(host), m_limit(limitSeconds)
	{
	}

	void ReloadChain::AddStep(const std::string& area, StepFn run)
	{
		m_steps.emplace_back(area, run);
	}

	bool ReloadChain::Start(bool initiator, unsigned revision, std::string& reason)
	{
		if (m_phase != IDLE && m_host.NowSeconds() - m_started < m_limit)
		{
			reason = "a reload is still running on this core";
			return false;
		}
		m_revision = revision;
		m_started = m_host.NowSeconds();
		m_ticket = 0;
		if (initiator)
		{
			m_ticket = m_host.RequestProtoReload(revision);
			if (!m_ticket)
			{
				reason = "the proto reload cannot be asked now (the service is not reachable, or a reload is still open)";
				m_phase = IDLE;
				return false;
			}
		}
		m_phase = WAIT_PROTO;
		return true;
	}

	void ReloadChain::Finish(bool ok, const std::string& reason)
	{
		m_host.ReportReload(m_revision, "addons", ok, reason);
		m_host.Log(ok ? LOG_INFO : LOG_ERROR, std::string("reload addons ") + (ok ? "done" : "refused: " + reason) + " (revision " + std::to_string(m_revision) + ")");
		m_phase = IDLE;
		m_ticket = 0;
	}

	void ReloadChain::ProtoDone()
	{
		for (auto& step : m_steps)
		{
			std::string why;
			if (!step.second(why))
			{
				Finish(false, step.first + ": " + why);
				return;
			}
		}
		Finish(true, "");
	}

	void ReloadChain::Tick()
	{
		if (m_phase != WAIT_PROTO)
			return;
		if (m_host.NowSeconds() - m_started >= m_limit)
		{
			Finish(false, "no answer of the proto reload within " + std::to_string(m_limit) + " seconds");
			return;
		}
		if (m_ticket)
		{
			bool ok = false;
			std::string why;
			if (!m_host.TakeProtoOutcome(m_ticket, ok, why))
				return;
			if (!ok)
			{
				Finish(false, "proto: " + why);
				return;
			}
			ProtoDone();
		}
		else if (m_host.AppliedProtoRevision() >= m_revision)
			ProtoDone();
	}
}
