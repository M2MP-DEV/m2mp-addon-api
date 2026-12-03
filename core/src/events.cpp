// SPDX-License-Identifier: MIT
#include <m2mp/addon/events.h>

#include <cstring>

namespace m2mp::addon
{
	static const EventSpec kEvents[] = {
		{"login", EventKind::Notify, "", "", true},
		{"logout", EventKind::Notify, "", "", true},
		{"kill", EventKind::Notify, "vnum", "", true},
		{"level_up", EventKind::Notify, "level", "", false},
		{"map_enter", EventKind::Notify, "map", "", false},
		{"item_acquired", EventKind::Notify, "vnum,count,reason", "", true},
		{"item_equipped", EventKind::Notify, "vnum", "", false},
		{"exchange_done", EventKind::Notify, "target_pid", "", false},
		{"tick", EventKind::Notify, "", "", false},
		{"message", EventKind::Notify, "name,data", "", true},
		{"before_item_use", EventKind::Veto, "vnum", "", true},
		{"before_exchange_item", EventKind::Veto, "vnum,count,target_pid", "", true},
		{"before_equip", EventKind::Veto, "vnum", "", true},
	};

	const EventSpec* AllEvents(size_t& count)
	{
		count = sizeof(kEvents) / sizeof(kEvents[0]);
		return kEvents;
	}

	const EventSpec* FindEvent(const std::string& name)
	{
		for (const EventSpec& e : kEvents)
			if (name == e.name)
				return &e;
		return nullptr;
	}

	static bool InList(const char* list, const std::string& item)
	{
		std::string s = std::string(",") + list + ",";
		return s.find("," + item + ",") != std::string::npos;
	}

	bool EventBus::Subscribe(const std::string& event, const Subscription& sub, std::string& error)
	{
		const EventSpec* spec = FindEvent(event);
		if (!spec)
		{
			error = "unknown event " + event;
			return false;
		}
		if (!spec->sent)
		{
			error = "the event " + event + " is not sent yet; the subscription is refused";
			return false;
		}
		m_subs[event].push_back(sub);
		return true;
	}

	void EventBus::RemoveAddon(const std::string& addon)
	{
		for (auto& kv : m_subs)
		{
			std::vector<Subscription> keep;
			for (const Subscription& s : kv.second)
				if (s.addon != addon)
					keep.push_back(s);
			kv.second.swap(keep);
		}
	}

	void EventBus::Clear()
	{
		m_subs.clear();
	}

	bool EventBus::HasSubscribers(const std::string& event) const
	{
		auto it = m_subs.find(event);
		return it != m_subs.end() && !it->second.empty();
	}

	FireResult EventBus::Fire(const std::string& event, uint32_t actor, const EventArgs& args, const std::string& onlyAddon)
	{
		FireResult result;
		result.args = args;
		auto it = m_subs.find(event);
		if (it == m_subs.end() || it->second.empty())
			return result;   // no subscriber, no cost
		const EventSpec* spec = FindEvent(event);
		const bool bot = m_host.IsBot(actor);
		for (const Subscription& sub : it->second)
		{
			if ((sub.playersOnly && bot) || (!onlyAddon.empty() && sub.addon != onlyAddon) || m_suspended.count(sub.addon))
				continue;
			EventStats& stats = m_stats[std::make_pair(sub.addon, event)];
			VetoOutcome outcome;
			const long long start = m_host.NowMicros();
			RunStatus status = m_host.Run(sub, *spec, actor, result.args, spec->kind == EventKind::Veto ? &outcome : nullptr);
			stats.micros += (unsigned long long)(m_host.NowMicros() - start);
			++stats.calls;
			if (status == RunStatus::Busy)
			{
				++stats.skippedBusy;   // counted, not queued
				continue;
			}
			if (status == RunStatus::Error)
			{
				++stats.errors;
				continue;   // an error is "no veto"
			}
			++result.delivered;
			if (spec->kind != EventKind::Veto)
				continue;
			for (const auto& kv : outcome.set)
			{
				if (InList(spec->changeable, kv.first))
					result.args[kv.first] = kv.second;
				else
					m_host.Log(1, "addon " + sub.addon + ": event " + event + " does not allow changing " + kv.first);
			}
			if (outcome.veto)
			{
				result.vetoed = true;
				result.vetoedBy = sub.addon;
				break;   // the first veto ends the dispatch
			}
		}
		return result;
	}

	std::map<std::pair<std::string, std::string>, EventStats> EventBus::TakeStats()
	{
		std::map<std::pair<std::string, std::string>, EventStats> out;
		out.swap(m_stats);
		return out;
	}

	std::vector<EventSubscription> CollectSubscriptions(const std::vector<std::string>& order, const std::map<std::string, Manifest>& manifests)
	{
		std::vector<EventSubscription> out;
		for (const std::string& id : order)
		{
			auto found = manifests.find(id);
			if (found == manifests.end())
				continue;
			for (const EventDecl& decl : found->second.events)
			{
				EventSubscription item;
				item.event = decl.name;
				item.sub.addon = id;
				item.sub.playersOnly = decl.playersOnly;
				out.push_back(item);
			}
		}
		return out;
	}
}
