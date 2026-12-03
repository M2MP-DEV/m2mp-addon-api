// SPDX-License-Identifier: MIT
#include <m2mp/addon/loader.h>

#include <iterator>
#include <sstream>

namespace m2mp::addon
{
	namespace
	{
		std::string Escape(const std::string& text)
		{
			std::string out;
			for (unsigned char c : text)
			{
				if (c == '"' || c == '\\')
					out += std::string("\\") + static_cast<char>(c);
				else if (c < 0x20)
					out += ' ';
				else
					out += static_cast<char>(c);
			}
			return out;
		}
	}

	Loader::Loader(ILoaderHost& host) : m_host(host)
	{
	}

	std::string Loader::UnpackedDir(const LoadedAddon& addon) const
	{
		return m_host.AddonDir() + "/unpacked/" + addon.id + "/" + addon.version;
	}

	std::string Loader::GeneratedDir(int revision) const
	{
		return m_host.AddonDir() + "/generated/" + std::to_string(revision);
	}

	void Loader::WriteStatus(int revision, const std::map<std::string, StateEntry>& state, const Resolution& now,
		const std::map<std::string, Manifest>& manifests)
	{
		std::ostringstream out;
		out << "{\n  \"core\": \"" << Escape(m_host.CoreName()) << "\",\n  \"api\": " << API_LEVEL << ",\n  \"revision_read\": " << revision
			<< ",\n  \"revision_db\": -1,\n  \"written\": " << m_host.UnixTime() << ",\n  \"addons\": {";
		bool first = true;
		for (const auto& item : state)
		{
			if (item.second.state != "active")
				continue;
			std::string result, reason;
			auto rejected = now.rejected.find(item.first);
			const bool loadedBefore = m_ids.count(item.first) != 0;
			const bool loadsNow = rejected == now.rejected.end() && manifests.count(item.first);
			if (!loadsNow)
			{
				result = "rejected";
				reason = rejected != now.rejected.end() ? rejected->second : "integrity: the unpacked package is missing";
			}
			else
				result = (loadedBefore || !m_done) ? "loaded" : "pending_restart";
			out << (first ? "\n" : ",\n") << "    \"" << Escape(item.first) << "\": {\"result\": \"" << result << "\", \"reason\": \""
				<< Escape(reason) << "\", \"version\": \"" << Escape(item.second.version) << "\", \"unsigned\": "
				<< (m_unsigned.count(item.first) ? "true" : "false") << "}";
			first = false;
		}
		out << "\n  }";
		m_statusHead = out.str();
		WriteStatusFile();
	}

	void Loader::WriteStatusFile()
	{
		const std::string text = m_statusHead + (m_statusEvents.empty() ? "" : ",\n  \"events\": " + m_statusEvents)
			+ (m_statusBrake.empty() ? "" : ",\n  \"brake\": " + m_statusBrake) + "\n}\n";
		const std::string target = m_host.AddonDir() + "/status/" + m_host.CoreName() + ".json";
		if (!m_host.WriteFileAtomic(target, text))
			m_host.Log(LOG_ERROR, "cannot write " + target);
	}

	void Loader::SetEventStats(const std::map<std::pair<std::string, std::string>, EventStats>& stats)
	{
		std::map<std::string, std::map<std::string, EventStats> > byAddon;
		for (const auto& item : stats)
			byAddon[item.first.first][item.first.second] = item.second;
		std::ostringstream out;
		out << "{";
		bool firstAddon = true;
		for (const auto& addon : byAddon)
		{
			out << (firstAddon ? "\n" : ",\n") << "    \"" << Escape(addon.first) << "\": {";
			bool firstEvent = true;
			for (const auto& event : addon.second)
			{
				out << (firstEvent ? "" : ", ") << "\"" << Escape(event.first) << "\": {\"calls\": " << event.second.calls << ", \"micros\": "
					<< event.second.micros << ", \"errors\": " << event.second.errors << ", \"skipped_busy\": " << event.second.skippedBusy << "}";
				firstEvent = false;
			}
			out << "}";
			firstAddon = false;
		}
		out << (firstAddon ? "}" : "\n  }");
		m_statusEvents = out.str();
		if (!m_statusHead.empty())
			WriteStatusFile();
	}

	void Loader::SetBrakeState(const std::map<std::string, std::string>& reasons, long long unixTime)
	{
		for (auto it = m_brakeAt.begin(); it != m_brakeAt.end();)
			it = reasons.count(it->first) ? std::next(it) : m_brakeAt.erase(it);
		std::ostringstream out;
		out << "{";
		bool first = true;
		for (const auto& item : reasons)
		{
			const long long at = m_brakeAt.emplace(item.first, unixTime).first->second;
			out << (first ? "\n" : ",\n") << "    \"" << Escape(item.first) << "\": {\"reason\": \"" << Escape(item.second) << "\", \"at\": " << at << "}";
			first = false;
		}
		out << (first ? "}" : "\n  }");
		m_statusBrake = first ? std::string() : out.str();
		if (!m_statusHead.empty())
			WriteStatusFile();
	}

	void Loader::Load(const std::string& stateText)
	{
		int revision = 0;
		std::map<std::string, StateEntry> state;
		std::string error;
		if (!ParseState(stateText, revision, state, error))
		{
			m_host.Log(LOG_ERROR, error + "; nothing is loaded");
			return;
		}
		std::map<std::string, Manifest> manifests;
		std::map<std::string, std::string> texts;
		for (const auto& item : state)
		{
			if (item.second.state != "active")
				continue;
			const std::string& id = item.first;
			const std::string unpacked = m_host.AddonDir() + "/unpacked/" + id + "/" + item.second.version;
			std::string text;
			Manifest manifest;
			if (!m_host.ReadFile(unpacked + "/addon.json", text) || !ParseManifest(text, manifest, error))
			{
				m_host.Log(LOG_ERROR, id + " " + item.second.version + ": manifest not readable");
				continue;
			}
			bool unsignedPackage = false;
			manifest.integrityError = m_host.CheckIntegrity(id, item.second.version, unsignedPackage);
			if (unsignedPackage)
				m_unsigned.insert(id);
			manifest.hasQuests = m_host.PathExists(unpacked + "/server/quests");
			manifests[id] = manifest;
			texts[id] = text;
		}
		const Resolution now = Resolve(state, manifests, API_LEVEL, m_host.HostSystems());
		for (const auto& item : now.rejected)
			m_host.Log(LOG_ERROR, item.first + " refused: " + item.second);
		WriteStatus(revision, state, now, manifests);
		if (!m_done)
		{
			m_order = now.order;
			m_ids.insert(now.order.begin(), now.order.end());
			for (const std::string& id : now.order)
			{
				LoadedAddon addon;
				addon.id = id;
				addon.version = state[id].version;
				addon.approvedPermissions = state[id].approvedPermissions;
				addon.hasQuests = manifests[id].hasQuests;
				addon.store = manifests[id].store;
				m_addons.push_back(addon);
				auto m = manifests.find(id);
				if (m != manifests.end() && !m->second.group.empty())
					m_groups[m->second.group].push_back(id);
				if (m != manifests.end())
				{
					m_manifests[id] = m->second;
					m_manifestTexts[id] = texts[id];
				}
			}
			m_subscriptions = CollectSubscriptions(now.order, manifests);
			m_done = true;
			m_host.Log(LOG_INFO, "revision " + std::to_string(revision) + ", " + std::to_string(now.order.size()) + " of " +
				std::to_string(manifests.size()) + " active addon(s) loaded");
		}
		else
			m_host.Log(LOG_INFO, "state.json changed to revision " + std::to_string(revision) + "; addons load at the next restart");
	}
}
