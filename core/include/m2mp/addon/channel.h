// SPDX-License-Identifier: MIT
#pragma once

// The addon channel: typed messages between the client and the server over one pair of variable-length packets
// (docs/channel.md). This file holds what does not depend on the host's packet layer: the message
// definitions of the manifests, the session table, encoding and decoding with type checks and the rate limits. The
// host adds the packet header (its own packet numbers) and calls Decode with the payload.
//
// Payload: u16 session, u16 message, then the fields of the message, little endian, no padding, no nesting, and the data
// must be used up exactly. Session 0 belongs to the core: message 1 is the session table, message 2 says "addon switched off".

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace m2mp::addon
{
	enum class Direction { ToServer, ToClient };
	enum class FieldType { U8, U16, U32, I8, I16, I32, Str, List };

	struct FieldDef
	{
		std::string name;
		FieldType type = FieldType::U8;
		unsigned max = 0;                    // Str: bytes, List: elements
		FieldType element = FieldType::U8;   // List
	};

	struct MessageDef
	{
		std::string name;
		Direction dir = Direction::ToServer;
		std::vector<FieldDef> fields;
	};

	// "u8", "u16", "u32", "i8", "i16", "i32", "str40", "list8:u16" (the forms of the manifest schema).
	bool ParseFieldType(const std::string& text, FieldDef& out);

	struct Field
	{
		FieldType kind = FieldType::U8;   // set by Decode: tells a number, a text and a list apart when the value is empty or zero
		int64_t number = 0;
		std::string text;
		std::vector<int64_t> list;
	};
	typedef std::map<std::string, Field> Fields;

	enum class DecodeError { None, TooLarge, TooShort, UnknownSession, UnknownMessage, WrongDirection, BadData, RateLimited };

	struct Decoded
	{
		DecodeError error = DecodeError::None;
		std::string addon;
		std::string message;
		Fields fields;
	};

	struct SessionEntry
	{
		uint16_t session = 0;
		std::string addon;
		std::string version;
		std::string manifestHash;   // 32 raw bytes
	};

	class Channel
	{
	public:
		static const unsigned kMaxPayload = 4096;

		// The active add-ons in the order of the resolution: session numbers start at 1. Messages are numbered 1.. in the order of their names.
		void SetAddons(const std::vector<std::pair<SessionEntry, std::vector<MessageDef>>>& addons);

		const std::vector<SessionEntry>& Table() const { return m_table; }
		// Message 1 of session 0: u16 count, then per entry u16 session, u8+id, u8+version, 32 bytes hash.
		std::string EncodeTable() const;
		// Message 2 of session 0: the add-on was switched off (emergency brake).
		std::string EncodeDisabled(const std::string& addon) const;

		bool Encode(const std::string& addon, const std::string& message, const Fields& fields, std::string& out, std::string& error) const;
		Decoded Decode(const std::string& payload, Direction expected) const;

	private:
		struct Entry { SessionEntry info; std::vector<MessageDef> messages; };
		std::vector<SessionEntry> m_table;
		std::map<uint16_t, Entry> m_sessions;
		std::map<std::string, uint16_t> m_byAddon;
	};

	// The channel input for the addons of `order` (the load order of the resolution), taken from the manifests: id, version
	// and the messages of each. The host sets manifestHash. Addons missing from `manifests` are skipped.
	struct Manifest;
	std::vector<std::pair<SessionEntry, std::vector<MessageDef>>> ChannelAddons(const std::vector<std::string>& order,
		const std::map<std::string, Manifest>& manifests);

	// A token bucket per key: `rate` tokens per second, at most `burst` at once.
	class RateLimiter
	{
	public:
		RateLimiter(double rate, double burst) : m_rate(rate), m_burst(burst) {}
		bool Allow(const std::string& key, long long nowMicros);
		void Forget(const std::string& key) { m_state.erase(key); }
	private:
		struct State { double tokens; long long last; };
		double m_rate, m_burst;
		std::map<std::string, State> m_state;
	};

	// The limits of the channel for one player: 20 a second per add-on (peak 40) and 60 a second over all add-ons.
	class PlayerLimits
	{
	public:
		PlayerLimits() : m_perAddon(20, 40), m_total(60, 60) {}
		bool Allow(const std::string& addon, long long nowMicros) { return m_total.Allow("*", nowMicros) && m_perAddon.Allow(addon, nowMicros); }
	private:
		RateLimiter m_perAddon, m_total;
	};

	bool ValidUtf8(const std::string& s);
}
