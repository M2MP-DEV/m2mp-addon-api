// SPDX-License-Identifier: MIT
#include <m2mp/addon/store.h>

#include <algorithm>
#include <cstdlib>

#include <m2mp/addon/channel.h>

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>

namespace m2mp::addon
{
	namespace
	{
		const int64_t kMaxInt = 9007199254740992LL;   // 2^53
	}

	const char* StoreAreaName(StoreArea area)
	{
		switch (area)
		{
		case StoreArea::Player: return "player";
		case StoreArea::Account: return "account";
		default: return "world";
		}
	}

	bool ParseStoreArea(const std::string& name, StoreArea& out)
	{
		for (int i = 0; i < STORE_AREAS; ++i)
			if (name == StoreAreaName(static_cast<StoreArea>(i)))
			{
				out = static_cast<StoreArea>(i);
				return true;
			}
		return false;
	}

	std::string StoreRight(StoreArea area)
	{
		return std::string("store.") + StoreAreaName(area);
	}

	const char* StoreTypeName(StoreType type)
	{
		switch (type)
		{
		case StoreType::Int: return "int";
		case StoreType::String: return "string";
		case StoreType::Bitset: return "bitset";
		default: return "json";
		}
	}

	unsigned StoreDefaultMaxBytes(StoreType type)
	{
		switch (type)
		{
		case StoreType::Int: return 8;
		case StoreType::String: return 255;
		case StoreType::Bitset: return 256;
		default: return 1024;
		}
	}

	bool StoreDecl::Empty() const
	{
		for (int i = 0; i < STORE_AREAS; ++i)
			if (!keys[i].empty())
				return false;
		return true;
	}

	const StoreKeyDecl* StoreDecl::Find(StoreArea area, const std::string& key) const
	{
		for (const StoreKeyDecl& decl : keys[static_cast<int>(area)])
			if (decl.name == key)
				return &decl;
		return nullptr;
	}

	bool StoreDecl::Convert(StoreArea area, int from, std::string& key) const
	{
		for (int version = from; version < this->version; ++version)
		{
			for (const StoreConvertStep& step : steps)
			{
				if (step.from != version || step.area != area)
					continue;
				if (std::find(step.drop.begin(), step.drop.end(), key) != step.drop.end())
					return false;
				for (const auto& pair : step.rename)
					if (pair.first == key)
					{
						key = pair.second;
						break;
					}
			}
		}
		return true;
	}

	bool StoreIntToText(int64_t number, std::string& out)
	{
		if (number < -kMaxInt || number > kMaxInt)
			return false;
		out = std::to_string(number);
		return true;
	}

	bool StoreTextToInt(const std::string& text, int64_t& out)
	{
		size_t i = 0;
		if (i < text.size() && text[i] == '-')
			++i;
		const size_t digits = text.size() - i;
		if (digits == 0 || digits > 16 || (text[i] == '0' && digits > 1) || (text[0] == '-' && text == "-0"))
			return false;
		for (size_t k = i; k < text.size(); ++k)
			if (text[k] < '0' || text[k] > '9')
				return false;
		const int64_t value = std::strtoll(text.c_str(), nullptr, 10);
		if (value < -kMaxInt || value > kMaxInt)
			return false;
		out = value;
		return true;
	}

	std::string CheckStoreValue(const StoreKeyDecl& decl, const std::string& value)
	{
		switch (decl.type)
		{
		case StoreType::Int:
		{
			int64_t number;
			return StoreTextToInt(value, number) ? "" : "not a whole number between -2^53 and 2^53";
		}
		case StoreType::String:
			if (value.size() > decl.maxBytes)
				return "longer than max_bytes";
			if (value.find('\0') != std::string::npos)
				return "contains a NUL byte";
			return ValidUtf8(value) ? "" : "not valid UTF-8";
		case StoreType::Bitset:
			return value.size() > decl.maxBytes ? "longer than max_bytes" : "";
		default:
		{
			if (value.size() > decl.maxBytes)
				return "longer than max_bytes";
			rapidjson::Document doc;
			doc.Parse<rapidjson::kParseIterativeFlag>(value.c_str());
			if (doc.HasParseError() || value.find('\0') != std::string::npos)
				return "not valid JSON";
			return "";
		}
		}
	}

	bool StoreGetBit(const StoreKeyDecl& decl, const std::string& value, unsigned bit, bool& out)
	{
		if (decl.type != StoreType::Bitset || bit >= decl.maxBytes * 8u)
			return false;
		out = bit / 8 < value.size() && (static_cast<unsigned char>(value[bit / 8]) >> (bit % 8) & 1) != 0;
		return true;
	}

	bool StoreSetBit(const StoreKeyDecl& decl, std::string& value, unsigned bit, bool on)
	{
		if (decl.type != StoreType::Bitset || bit >= decl.maxBytes * 8u)
			return false;
		if (bit / 8 >= value.size())
		{
			if (!on)
				return true;
			value.resize(bit / 8 + 1, '\0');
		}
		unsigned char byte = static_cast<unsigned char>(value[bit / 8]);
		byte = on ? (byte | (1u << (bit % 8))) : (byte & ~(1u << (bit % 8)));
		value[bit / 8] = static_cast<char>(byte);
		return true;
	}

	void StoreCatalog::Add(const std::string& addon, const StoreDecl& decl, const std::vector<std::string>& rights)
	{
		StoreDecl kept = decl;
		for (int i = 0; i < STORE_AREAS; ++i)
			if (std::find(rights.begin(), rights.end(), StoreRight(static_cast<StoreArea>(i))) == rights.end())
				kept.keys[i].clear();
		if (!kept.Empty())
			m_decls[addon] = kept;
	}

	const StoreDecl* StoreCatalog::Find(const std::string& addon) const
	{
		auto it = m_decls.find(addon);
		return it == m_decls.end() ? nullptr : &it->second;
	}

	void StoreSet::Note(const StoreChange& change)
	{
		m_changes.push_back(change);
	}

	unsigned StoreSet::Load(const std::vector<StoreRow>& rows)
	{
		m_values.clear();
		m_changes.clear();
		unsigned skipped = 0;
		std::vector<StoreRow> converted;   // rows that came from an older version and are stored again
		for (const StoreRow& row : rows)
		{
			const StoreDecl* decl = m_catalog->Find(row.addon);
			if (!decl || row.version > decl->version || row.version < 1)
			{
				++skipped;
				continue;
			}
			std::string key = row.key;
			const bool old = row.version < decl->version;
			if (old && !decl->Convert(m_area, row.version, key))
			{
				Note({row, true});
				continue;
			}
			const StoreKeyDecl* keyDecl = decl->Find(m_area, key);
			if (!keyDecl)
			{
				if (old)
					Note({row, true});
				else
					++skipped;
				continue;
			}
			if (!CheckStoreValue(*keyDecl, row.value).empty())
			{
				if (old)
					Note({row, true});
				else
					++skipped;
				continue;
			}
			if (old)
			{
				StoreRow next = row;
				next.key = key;
				next.version = decl->version;
				converted.push_back(next);
				Note({row, true});
			}
			else
				m_values[Key(row.addon, key)] = row.value;
		}
		// converted rows never replace a value already stored under the new name
		for (const StoreRow& row : converted)
		{
			if (m_values.count(Key(row.addon, row.key)))
				continue;
			m_values[Key(row.addon, row.key)] = row.value;
			Note({row, false});
		}
		return skipped;
	}

	bool StoreSet::Get(const std::string& addon, const std::string& key, std::string& value) const
	{
		auto it = m_values.find(Key(addon, key));
		if (it == m_values.end())
			return false;
		value = it->second;
		return true;
	}

	std::string StoreSet::Set(const std::string& addon, const std::string& key, const std::string& value, StoreChange* change)
	{
		const StoreDecl* decl = m_catalog->Find(addon);
		const StoreKeyDecl* keyDecl = decl ? decl->Find(m_area, key) : nullptr;
		if (!keyDecl)
			return "key is not declared in the area " + std::string(StoreAreaName(m_area));
		const std::string bad = CheckStoreValue(*keyDecl, value);
		if (!bad.empty())
			return bad;
		auto same = m_values.find(Key(addon, key));
		if (same != m_values.end() && same->second == value)
		{
			if (change)
				*change = StoreChange();   // nothing changed: no row for the database, no traffic to the other cores
			return "";
		}
		size_t total = value.size();
		for (const auto& entry : m_values)
			if (entry.first.first == addon && entry.first.second != key)
				total += entry.second.size();
		if (total > STORE_MAX_BYTES_PER_ADDON)
			return "the values of the addon in this area would exceed the limit";
		m_values[Key(addon, key)] = value;
		StoreRow row;
		row.addon = addon;
		row.key = key;
		row.value = value;
		row.version = decl->version;
		StoreChange made{row, false};
		Note(made);
		if (change)
			*change = made;
		return "";
	}

	std::string StoreSet::Clear(const std::string& addon, const std::string& key, StoreChange* change)
	{
		const StoreDecl* decl = m_catalog->Find(addon);
		if (!decl || !decl->Find(m_area, key))
			return "key is not declared in the area " + std::string(StoreAreaName(m_area));
		if (!m_values.erase(Key(addon, key)))
		{
			if (change)
				*change = StoreChange();   // nothing was held: nothing to delete in the database
			return "";
		}
		StoreRow row;
		row.addon = addon;
		row.key = key;
		row.version = decl->version;
		StoreChange made{row, true};
		Note(made);
		if (change)
			*change = made;
		return "";
	}

	bool StoreSet::Apply(const StoreChange& change)
	{
		const StoreDecl* decl = m_catalog->Find(change.row.addon);
		const StoreKeyDecl* keyDecl = decl ? decl->Find(m_area, change.row.key) : nullptr;
		if (!keyDecl || change.row.version != decl->version)
			return false;
		if (change.removed)
		{
			m_values.erase(Key(change.row.addon, change.row.key));
			return true;
		}
		if (!CheckStoreValue(*keyDecl, change.row.value).empty())
			return false;
		m_values[Key(change.row.addon, change.row.key)] = change.row.value;
		return true;
	}

	bool StoreSet::HasChange(const std::string& addon, const std::string& key) const
	{
		for (const StoreChange& change : m_changes)
			if (change.row.addon == addon && change.row.key == key)
				return true;
		return false;
	}

	std::vector<StoreChange> StoreSet::TakeChanges()
	{
		std::vector<StoreChange> out;
		out.swap(m_changes);
		return out;
	}

	std::vector<StoreRow> StoreSet::Rows() const
	{
		std::vector<StoreRow> out;
		for (const auto& entry : m_values)
		{
			StoreRow row;
			row.addon = entry.first.first;
			row.key = entry.first.second;
			row.value = entry.second;
			const StoreDecl* decl = m_catalog->Find(row.addon);
			row.version = decl ? decl->version : 1;
			out.push_back(row);
		}
		return out;
	}

	size_t PendingWrites::Cost(const StoreChange& change)
	{
		return change.row.addon.size() + change.row.key.size() + change.row.value.size();
	}

	void PendingWrites::Erase(std::map<Key, StoreChange>::iterator it)
	{
		m_bytes -= Cost(it->second);
		m_changes.erase(it);
	}

	bool PendingWrites::Keep(int area, uint32_t owner, const StoreChange& change)
	{
		const Key key(area, owner, change.row.addon, change.row.key);
		auto it = m_changes.find(key);
		const size_t held = it == m_changes.end() ? 0 : Cost(it->second);
		if ((it == m_changes.end() && m_changes.size() >= m_limit) || m_bytes - held + Cost(change) > m_byteLimit)
			return false;
		m_bytes = m_bytes - held + Cost(change);
		m_changes[key] = change;
		return true;
	}

	void PendingWrites::Done(int area, uint32_t owner, const std::string& addon, const std::string& key)
	{
		auto it = m_changes.find(Key(area, owner, addon, key));
		if (it != m_changes.end())
			Erase(it);
	}

	void PendingWrites::Drop(int area, uint32_t owner)
	{
		for (auto it = m_changes.begin(); it != m_changes.end();)
		{
			auto next = std::next(it);
			if (std::get<0>(it->first) == area && std::get<1>(it->first) == owner)
				Erase(it);
			it = next;
		}
	}

	std::vector<StoreChange> PendingWrites::Of(int area, uint32_t owner) const
	{
		std::vector<StoreChange> out;
		for (const auto& item : m_changes)
			if (std::get<0>(item.first) == area && std::get<1>(item.first) == owner)
				out.push_back(item.second);
		return out;
	}

	size_t PendingWrites::Retry(const std::function<bool(int, uint32_t, const StoreChange&)>& write)
	{
		const unsigned giveUp = 5;
		unsigned refused = 0;
		for (size_t tries = m_changes.size(); tries && refused < giveUp; --tries)
		{
			auto it = m_changes.upper_bound(m_cursor);
			if (it == m_changes.end())
				it = m_changes.begin();
			m_cursor = it->first;
			if (write(std::get<0>(it->first), std::get<1>(it->first), it->second))
			{
				Erase(it);
				refused = 0;
			}
			else
				++refused;
		}
		return m_changes.size();
	}
}
