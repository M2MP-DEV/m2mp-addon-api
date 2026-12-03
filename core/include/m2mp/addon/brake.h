// SPDX-License-Identifier: MIT
#pragma once

// The emergency brake (docs/brake.md): one decision object per core that is fed with the errors and the time of every addon and
// says "stop addon X, reason". It knows no quest, no character and no network; the host does what a stop means (quests, event
// subscriptions, channel, store, the message to the other cores, the status file, the error report).
//
// Defaults: measured with tests/lua/bench_brake.cpp (docs/brake.md, "How the defaults were measured").
// Two causes:
//   errors  more than errorsPerWindow errors of one addon inside windowSeconds (QuestPolicy::OnError feeds this, so does every
//           refusal of the host that counts as an error, e.g. the store write limit);
//   time    the events of the addon took more than budgetMicrosPerMinute in each of budgetMinutes minutes in a row (the host feeds
//           the per-minute sums of EventBus::TakeStats, the statistics that exist anyway).
// A stopped addon stays stopped until the host reactivates it (the operator's /reload addons); nothing is automatic.

#include <map>
#include <string>
#include <vector>

namespace m2mp::addon
{
	struct BrakeConfig
	{
		unsigned errorsPerWindow = 20;
		unsigned windowSeconds = 60;
		unsigned long long budgetMicrosPerMinute = 6000000ULL;   // 6 seconds of event time per minute (10% of a core); 0 switches the time budget off
		unsigned budgetMinutes = 2;
	};

	// The decision: which addon, and why (one line of plain text, for the log, the status file and the error report).
	struct BrakeStop
	{
		std::string addon;
		std::string reason;
	};

	class Brake
	{
	public:
		explicit Brake(const BrakeConfig& config = BrakeConfig()) : m_config(config) {}

		void Configure(const BrakeConfig& config) { m_config = config; }
		const BrakeConfig& Config() const { return m_config; }

		// One error of the addon at nowSeconds (steady clock). True, and `stop` filled, when this error is the one that stops it;
		// false for every later error of a stopped addon.
		bool OnError(const std::string& addon, long long nowSeconds, BrakeStop& stop);

		// The time the events of the addon took in the last minute; call once a minute for every running addon (also with 0, which
		// ends a streak). True, and `stop` filled, when the budget was exceeded budgetMinutes minutes in a row.
		bool OnMinute(const std::string& addon, unsigned long long micros, BrakeStop& stop);

		// A stop decided on another core: remembered with its reason. False when the addon was stopped already.
		bool MarkStopped(const std::string& addon, const std::string& reason);

		bool IsStopped(const std::string& addon) const { return m_stopped.count(addon) != 0; }
		std::string Reason(const std::string& addon) const;
		// addon -> reason of every stopped addon
		const std::map<std::string, std::string>& Stopped() const { return m_stopped; }

		// The operator switched the addon on again: the counters start from zero.
		void Reactivate(const std::string& addon);

	private:
		struct Track
		{
			std::vector<long long> errors;
			unsigned overMinutes = 0;
		};
		BrakeConfig m_config;
		std::map<std::string, Track> m_tracks;
		std::map<std::string, std::string> m_stopped;
	};

	// Writes of one addon to the data store: a token bucket, `rate` writes per second with a burst of `burst`. One bucket per
	// addon; the host calls Allow before a write and counts a refusal as an error for the Brake.
	class WriteLimiter
	{
	public:
		WriteLimiter(unsigned rate = 100, unsigned burst = 1000) : m_rate(rate), m_burst(burst) {}
		void Configure(unsigned rate, unsigned burst) { m_rate = rate; m_burst = burst; }
		// nowMillis: steady clock. A rate of 0 switches the limit off.
		bool Allow(const std::string& addon, long long nowMillis);
		void Reset(const std::string& addon) { m_buckets.erase(addon); }

	private:
		struct Bucket
		{
			double tokens = 0;
			long long last = 0;
		};
		unsigned m_rate, m_burst;
		std::map<std::string, Bucket> m_buckets;
	};

	// The stops as files, one per addon in `dir` (<addon>.stop with the reason), so a core that starts later does not run an
	// addon the others have switched off. The host writes one with every stop and removes it when the operator reloads.
	bool SaveStop(const std::string& dir, const BrakeStop& stop);   // replaces the file, never writes through a link
	// False when the folder exists but cannot be read: the host does not know what is stopped and must not assume nothing.
	bool LoadStops(const std::string& dir, std::vector<BrakeStop>& stops);
	// True when no stop file of the addon is left; the host switches it on again only then.
	bool ClearStop(const std::string& dir, const std::string& addon);

	// The error report of a stop as JSON (format brake-report/1) for the panel's error tracker: component "addon:<id>", the
	// core that decided, the reason, the addon version and the unix time. One object, no line breaks inside strings.
	std::string BrakeReportJson(const BrakeStop& stop, const std::string& core, const std::string& version, long long unixTime);
}
