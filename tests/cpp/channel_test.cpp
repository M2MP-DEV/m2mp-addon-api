// SPDX-License-Identifier: MIT
// The addon channel: types, the session table, size and rate limits, and what is thrown away.
#include <cstdio>
#include <string>
#include <vector>

#include <m2mp/addon/channel.h>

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

static MessageDef Msg(const std::string& name, Direction dir, std::vector<std::pair<std::string, std::string>> fields)
{
	MessageDef m;
	m.name = name;
	m.dir = dir;
	for (auto& f : fields)
	{
		FieldDef d;
		d.name = f.first;
		if (!ParseFieldType(f.second, d)) std::printf("bad type %s\n", f.second.c_str());
		m.fields.push_back(d);
	}
	return m;
}

static std::string Raw(unsigned session, unsigned message, const std::string& rest)
{
	std::string s;
	s.push_back((char)(session & 255)); s.push_back((char)(session >> 8));
	s.push_back((char)(message & 255)); s.push_back((char)(message >> 8));
	return s + rest;
}

int main()
{
	FieldDef f;
	check(ParseFieldType("u16", f) && f.type == FieldType::U16, "u16");
	check(ParseFieldType("str40", f) && f.type == FieldType::Str && f.max == 40, "str40");
	check(ParseFieldType("list8:i32", f) && f.type == FieldType::List && f.max == 8 && f.element == FieldType::I32, "list8:i32");
	check(!ParseFieldType("str0", f) && !ParseFieldType("list8:str4", f) && !ParseFieldType("float", f) && !ParseFieldType("str1000", f), "bad types are refused");

	std::vector<std::pair<SessionEntry, std::vector<MessageDef>>> addons;
	SessionEntry a; a.addon = "alpha"; a.version = "1.0.0"; a.manifestHash = std::string(32, 'h');
	SessionEntry b; b.addon = "beta"; b.version = "2.1.0";
	addons.push_back({a, {Msg("ping", Direction::ToServer, {{"id", "u32"}, {"note", "str10"}}), Msg("pong", Direction::ToClient, {{"id", "u32"}, {"values", "list3:i16"}}),
		Msg("buy", Direction::ToServer, {{"slot", "u8"}})}});
	addons.push_back({b, {Msg("hello", Direction::ToServer, {})}});
	Channel ch;
	ch.SetAddons(addons);
	check(ch.Table().size() == 2 && ch.Table()[0].session == 1 && ch.Table()[1].session == 2, "sessions start at 1 in the order of the resolution");
	std::string table = ch.EncodeTable();
	check(table.size() == 4 + 2 + (2 + 1 + 5 + 1 + 5 + 32) + (2 + 1 + 4 + 1 + 5 + 32) && table[2] == 1 && table[4] == 2, "the session table (message 1 of session 0)");
	check(ch.EncodeDisabled("beta").size() == 6, "message 2 says an add-on is switched off");

	// messages are numbered by name: buy 1, ping 2, pong 3
	std::string payload = Raw(1, 2, std::string("\x2a\0\0\0", 4) + std::string("\x02\0", 2) + "hi");
	Decoded d = ch.Decode(payload, Direction::ToServer);
	check(d.error == DecodeError::None && d.addon == "alpha" && d.message == "ping" && d.fields["id"].number == 42 && d.fields["note"].text == "hi", "a message arrives typed");
	check(ch.Decode(Raw(1, 1, "\x07"), Direction::ToServer).fields["slot"].number == 7, "buy is message 1");
	check(ch.Decode(Raw(1, 1, "\x07"), Direction::ToServer).fields["slot"].kind == FieldType::U8, "a decoded field knows its type (an empty text and a zero differ)");

	check(ch.Decode(Raw(9, 1, ""), Direction::ToServer).error == DecodeError::UnknownSession, "an unknown session is thrown away");
	check(ch.Decode(Raw(0, 1, ""), Direction::ToServer).error == DecodeError::UnknownSession, "session 0 is not for add-ons");
	check(ch.Decode(Raw(1, 9, ""), Direction::ToServer).error == DecodeError::UnknownMessage, "an unknown number is thrown away");
	check(ch.Decode(Raw(1, 3, ""), Direction::ToServer).error == DecodeError::WrongDirection, "a message to the client is not accepted from the client");
	check(ch.Decode(Raw(1, 1, std::string("\x07\0", 2)), Direction::ToServer).error == DecodeError::BadData, "left-over data is refused");
	check(ch.Decode(Raw(1, 1, ""), Direction::ToServer).error == DecodeError::BadData, "missing data is refused");
	check(ch.Decode(payload.substr(0, 3), Direction::ToServer).error == DecodeError::TooShort, "a cut header is refused");
	check(ch.Decode(Raw(1, 2, std::string("\x01\0\0\0", 4) + std::string("\x0b\0", 2) + std::string(11, 'x')), Direction::ToServer).error == DecodeError::BadData, "a string over its limit is refused");
	check(ch.Decode(Raw(1, 2, std::string("\x01\0\0\0", 4) + std::string("\x02\0", 2) + "\xff\xfe"), Direction::ToServer).error == DecodeError::BadData, "a string that is not UTF-8 is refused");
	check(ch.Decode(Raw(1, 2, std::string("\x01\0\0\0", 4) + std::string("\x03\0", 2) + "a\xc3"), Direction::ToServer).error == DecodeError::BadData, "a cut multi-byte character is refused");
	check(ch.Decode(Raw(1, 2, std::string("\x01\0\0\0", 4) + std::string("\x06\0", 2) + "h\xc3\xa4llo"), Direction::ToServer).error == DecodeError::None, "valid UTF-8 passes");
	check(ch.Decode(std::string(Channel::kMaxPayload + 1, 'a'), Direction::ToServer).error == DecodeError::TooLarge, "over 4096 bytes is refused");

	// the way out
	Fields out;
	out["id"].number = 7;
	out["values"].list = {-1, 300, 32767};
	std::string wire, err;
	check(ch.Encode("alpha", "pong", out, wire, err) && wire.size() == 4 + 4 + 2 + 6 && wire[2] == 3, "a message to the client is built");
	out["values"].list = {1, 2, 3, 4};
	check(!ch.Encode("alpha", "pong", out, wire, err), "too many list elements are refused");
	out["values"].list = {40000};
	check(!ch.Encode("alpha", "pong", out, wire, err), "a value out of range is refused");
	out["values"].list = {1};
	check(!ch.Encode("alpha", "ping", out, wire, err), "a message to the server cannot be sent to the client");
	check(!ch.Encode("gamma", "pong", out, wire, err) && !ch.Encode("alpha", "nothing", out, wire, err), "unknown add-on and message are refused");
	Fields missing;
	check(!ch.Encode("alpha", "pong", missing, wire, err), "a missing field is refused");

	// rate limits: 20 a second, peak 40 per add-on; 60 a second over all
	PlayerLimits lim;
	int passed = 0;
	for (int i = 0; i < 100; ++i) passed += lim.Allow("alpha", 1000000) ? 1 : 0;
	check(passed == 40, "a flood is cut at the peak of 40");
	check(lim.Allow("alpha", 1000000 + 100000) == true, "after 0.1 s two tokens are back");
	PlayerLimits lim2;
	int total = 0;
	for (int i = 0; i < 40; ++i) total += lim2.Allow("a", 5000000) ? 1 : 0;
	for (int i = 0; i < 40; ++i) total += lim2.Allow("b", 5000000) ? 1 : 0;
	check(total == 60, "over all add-ons 60 at once at most");
	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures ? 1 : 0;
}
