// SPDX-License-Identifier: MIT
#include <m2mp/addon/channel.h>

#include <algorithm>

#include <m2mp/addon/resolve.h>

namespace m2mp::addon
{
	static bool SimpleType(const std::string& t, FieldType& out)
	{
		static const struct { const char* name; FieldType type; } names[] = {
			{"u8", FieldType::U8}, {"u16", FieldType::U16}, {"u32", FieldType::U32}, {"i8", FieldType::I8}, {"i16", FieldType::I16}, {"i32", FieldType::I32}};
		for (const auto& n : names)
			if (t == n.name) { out = n.type; return true; }
		return false;
	}

	static bool ParseCount(const std::string& s, unsigned& out)
	{
		if (s.empty() || s.size() > 3)
			return false;
		unsigned v = 0;
		for (char c : s)
		{
			if (c < '0' || c > '9') return false;
			v = v * 10 + (unsigned)(c - '0');
		}
		out = v;
		return v >= 1;
	}

	bool ParseFieldType(const std::string& text, FieldDef& out)
	{
		if (SimpleType(text, out.type))
			return true;
		if (text.compare(0, 3, "str") == 0 && ParseCount(text.substr(3), out.max))
		{
			out.type = FieldType::Str;
			return true;
		}
		if (text.compare(0, 4, "list") == 0)
		{
			size_t colon = text.find(':');
			if (colon == std::string::npos || !ParseCount(text.substr(4, colon - 4), out.max) || !SimpleType(text.substr(colon + 1), out.element))
				return false;
			out.type = FieldType::List;
			return true;
		}
		return false;
	}

	static unsigned Width(FieldType t)
	{
		switch (t)
		{
		case FieldType::U8: case FieldType::I8: return 1;
		case FieldType::U16: case FieldType::I16: return 2;
		default: return 4;
		}
	}

	static bool Signed(FieldType t) { return t == FieldType::I8 || t == FieldType::I16 || t == FieldType::I32; }

	static bool InRange(FieldType t, int64_t v)
	{
		switch (t)
		{
		case FieldType::U8: return v >= 0 && v <= 255;
		case FieldType::U16: return v >= 0 && v <= 65535;
		case FieldType::U32: return v >= 0 && v <= 4294967295LL;
		case FieldType::I8: return v >= -128 && v <= 127;
		case FieldType::I16: return v >= -32768 && v <= 32767;
		default: return v >= -2147483648LL && v <= 2147483647LL;
		}
	}

	static void PutNumber(std::string& out, FieldType t, int64_t v)
	{
		uint32_t u = (uint32_t)v;
		for (unsigned i = 0; i < Width(t); ++i)
			out.push_back((char)((u >> (8 * i)) & 0xFF));
	}

	static void PutU16(std::string& out, unsigned v) { PutNumber(out, FieldType::U16, v); }

	struct Reader
	{
		const std::string& s;
		size_t pos;
		bool ok;
		Reader(const std::string& str, size_t p) : s(str), pos(p), ok(true) {}
		int64_t Number(FieldType t)
		{
			unsigned w = Width(t);
			if (pos + w > s.size()) { ok = false; return 0; }
			uint32_t u = 0;
			for (unsigned i = 0; i < w; ++i)
				u |= (uint32_t)(unsigned char)s[pos + i] << (8 * i);
			pos += w;
			if (Signed(t))
			{
				if (w == 1) return (int8_t)u;
				if (w == 2) return (int16_t)u;
				return (int32_t)u;
			}
			return u;
		}
	};

	bool ValidUtf8(const std::string& s)
	{
		size_t i = 0;
		while (i < s.size())
		{
			unsigned char c = (unsigned char)s[i];
			unsigned n;
			unsigned long cp;
			if (c == 0)
				return false;   // no NUL in texts
			if (c < 0x80) { n = 0; cp = c; }
			else if (c >= 0xC2 && c <= 0xDF) { n = 1; cp = c & 0x1F; }
			else if (c >= 0xE0 && c <= 0xEF) { n = 2; cp = c & 0x0F; }
			else if (c >= 0xF0 && c <= 0xF4) { n = 3; cp = c & 0x07; }
			else return false;
			if (i + n >= s.size() + (n == 0 ? 1 : 0) && n != 0)
				return false;   // cut short
			for (unsigned k = 1; k <= n; ++k)
			{
				unsigned char d = (unsigned char)s[i + k];
				if ((d & 0xC0) != 0x80) return false;
				cp = (cp << 6) | (d & 0x3F);
			}
			if ((n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
				return false;
			i += n + 1;
		}
		return true;
	}

	void Channel::SetAddons(const std::vector<std::pair<SessionEntry, std::vector<MessageDef>>>& addons)
	{
		m_table.clear();
		m_sessions.clear();
		m_byAddon.clear();
		uint16_t next = 1;
		for (const auto& a : addons)
		{
			Entry e;
			e.info = a.first;
			e.info.session = next++;
			e.messages = a.second;
			std::sort(e.messages.begin(), e.messages.end(), [](const MessageDef& x, const MessageDef& y) { return x.name < y.name; });
			m_table.push_back(e.info);
			m_byAddon[e.info.addon] = e.info.session;
			m_sessions[e.info.session] = e;
		}
	}

	std::string Channel::EncodeTable() const
	{
		std::string out;
		PutU16(out, 0);
		PutU16(out, 1);
		PutU16(out, (unsigned)m_table.size());
		for (const SessionEntry& e : m_table)
		{
			PutU16(out, e.session);
			out.push_back((char)std::min<size_t>(e.addon.size(), 32));
			out += e.addon.substr(0, 32);
			out.push_back((char)std::min<size_t>(e.version.size(), 16));
			out += e.version.substr(0, 16);
			std::string h = e.manifestHash;
			h.resize(32, '\0');
			out += h;
		}
		return out;
	}

	std::string Channel::EncodeDisabled(const std::string& addon) const
	{
		std::string out;
		PutU16(out, 0);
		PutU16(out, 2);
		auto it = m_byAddon.find(addon);
		PutU16(out, it == m_byAddon.end() ? 0 : it->second);
		return out;
	}

	bool Channel::Encode(const std::string& addon, const std::string& message, const Fields& fields, std::string& out, std::string& error) const
	{
		auto sit = m_byAddon.find(addon);
		if (sit == m_byAddon.end()) { error = "unknown add-on " + addon; return false; }
		const Entry& e = m_sessions.at(sit->second);
		for (size_t i = 0; i < e.messages.size(); ++i)
		{
			const MessageDef& m = e.messages[i];
			if (m.name != message)
				continue;
			if (m.dir != Direction::ToClient) { error = message + " is not a message to the client"; return false; }
			std::string body;
			PutU16(body, e.info.session);
			PutU16(body, (unsigned)(i + 1));
			for (const FieldDef& f : m.fields)
			{
				auto fit = fields.find(f.name);
				if (fit == fields.end()) { error = "field " + f.name + " is missing"; return false; }
				const Field& v = fit->second;
				if (f.type == FieldType::Str)
				{
					if (v.text.size() > f.max || !ValidUtf8(v.text)) { error = "field " + f.name + " is too long or not UTF-8"; return false; }
					PutU16(body, (unsigned)v.text.size());
					body += v.text;
				}
				else if (f.type == FieldType::List)
				{
					if (v.list.size() > f.max) { error = "field " + f.name + " has too many elements"; return false; }
					PutU16(body, (unsigned)v.list.size());
					for (int64_t x : v.list)
					{
						if (!InRange(f.element, x)) { error = "field " + f.name + " has a value out of range"; return false; }
						PutNumber(body, f.element, x);
					}
				}
				else
				{
					if (!InRange(f.type, v.number)) { error = "field " + f.name + " is out of range"; return false; }
					PutNumber(body, f.type, v.number);
				}
			}
			if (body.size() > kMaxPayload) { error = "the message is larger than the channel allows"; return false; }
			out = body;
			return true;
		}
		error = "unknown message " + message;
		return false;
	}

	Decoded Channel::Decode(const std::string& payload, Direction expected) const
	{
		Decoded d;
		if (payload.size() > kMaxPayload) { d.error = DecodeError::TooLarge; return d; }
		if (payload.size() < 4) { d.error = DecodeError::TooShort; return d; }
		Reader r(payload, 0);
		unsigned session = (unsigned)r.Number(FieldType::U16);
		unsigned message = (unsigned)r.Number(FieldType::U16);
		auto sit = m_sessions.find((uint16_t)session);
		if (session == 0 || sit == m_sessions.end()) { d.error = DecodeError::UnknownSession; return d; }
		const Entry& e = sit->second;
		if (message < 1 || message > e.messages.size()) { d.error = DecodeError::UnknownMessage; return d; }
		const MessageDef& m = e.messages[message - 1];
		if (m.dir != expected) { d.error = DecodeError::WrongDirection; return d; }
		d.addon = e.info.addon;
		d.message = m.name;
		for (const FieldDef& f : m.fields)
		{
			Field v;
			v.kind = f.type;
			if (f.type == FieldType::Str)
			{
				unsigned n = (unsigned)r.Number(FieldType::U16);
				if (!r.ok || n > f.max || r.pos + n > payload.size()) { d.error = DecodeError::BadData; return d; }
				v.text = payload.substr(r.pos, n);
				r.pos += n;
				if (!ValidUtf8(v.text)) { d.error = DecodeError::BadData; return d; }
			}
			else if (f.type == FieldType::List)
			{
				unsigned n = (unsigned)r.Number(FieldType::U16);
				if (!r.ok || n > f.max) { d.error = DecodeError::BadData; return d; }
				for (unsigned i = 0; i < n; ++i)
					v.list.push_back(r.Number(f.element));
			}
			else
				v.number = r.Number(f.type);
			if (!r.ok) { d.error = DecodeError::BadData; return d; }
			d.fields[f.name] = v;
		}
		if (r.pos != payload.size()) { d.error = DecodeError::BadData; return d; }   // the data must be used up exactly
		return d;
	}

	bool RateLimiter::Allow(const std::string& key, long long now)
	{
		auto it = m_state.find(key);
		if (it == m_state.end())
			it = m_state.insert(std::make_pair(key, State{m_burst, now})).first;
		State& s = it->second;
		s.tokens = std::min(m_burst, s.tokens + (double)(now - s.last) * m_rate / 1e6);
		s.last = now;
		if (s.tokens < 1.0)
			return false;
		s.tokens -= 1.0;
		return true;
	}

	std::vector<std::pair<SessionEntry, std::vector<MessageDef>>> ChannelAddons(const std::vector<std::string>& order,
		const std::map<std::string, Manifest>& manifests)
	{
		std::vector<std::pair<SessionEntry, std::vector<MessageDef>>> out;
		for (const std::string& id : order)
		{
			auto found = manifests.find(id);
			if (found == manifests.end())
				continue;
			SessionEntry entry;
			entry.addon = id;
			entry.version = found->second.version;
			out.push_back(std::make_pair(entry, found->second.messages));
		}
		return out;
	}
}
