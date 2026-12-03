// SPDX-License-Identifier: MIT
// The manifest fields "events" and "messages": ParseManifest reads them, the helpers hand them to EventBus and Channel in
// the order of the resolution.
#include <cstdio>
#include <string>
#include <vector>

#include <m2mp/addon/channel.h>
#include <m2mp/addon/events.h>
#include <m2mp/addon/resolve.h>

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

static std::string manifest(const std::string& id, const std::string& extra)
{
	return "{\"id\":\"" + id + "\",\"version\":\"1.2.0\",\"api\":\">=1 <2\",\"permissions\":[],\"restart\":\"server\"" + extra + "}";
}

struct NullHost : IEventHost
{
	bool IsBot(uint32_t) override { return false; }
	long long NowMicros() override { return 0; }
	RunStatus Run(const Subscription&, const EventSpec&, uint32_t, const EventArgs&, VetoOutcome*) override { return RunStatus::Ok; }
	void Log(int, const std::string&) override {}
};

int main()
{
	Manifest a, b, plain;
	std::string error;
	check(ParseManifest(manifest("alpha", ",\"events\":[{\"name\":\"login\"},{\"name\":\"kill\",\"players_only\":false}],"
		"\"messages\":{\"ping\":{\"dir\":\"cg\",\"fields\":{\"id\":\"u32\",\"note\":\"str10\"}},\"pong\":{\"dir\":\"gc\",\"fields\":{\"values\":\"list3:i16\"}}}"), a, error), "a manifest with both fields parses");
	check(a.events.size() == 2 && a.events[0].name == "login" && a.events[0].playersOnly, "players_only defaults to true");
	check(a.events[1].name == "kill" && !a.events[1].playersOnly, "players_only can be turned off");
	check(a.messages.size() == 2 && a.messages[0].name == "ping" && a.messages[0].dir == Direction::ToServer && a.messages[0].fields.size() == 2, "messages");
	check(a.messages[0].fields[1].type == FieldType::Str && a.messages[0].fields[1].max == 10, "str field bound");
	check(a.messages[1].dir == Direction::ToClient && a.messages[1].fields[0].type == FieldType::List && a.messages[1].fields[0].element == FieldType::I16, "list field");

	check(ParseManifest(manifest("beta", ",\"events\":[{\"name\":\"login\"}]"), b, error) && b.messages.empty(), "events without messages");
	check(ParseManifest(manifest("plain", ""), plain, error) && plain.events.empty() && plain.messages.empty(), "neither field");

	Manifest bad;
	check(!ParseManifest(manifest("x", ",\"events\":{}"), bad, error), "events must be an array");
	check(!ParseManifest(manifest("x", ",\"events\":[{\"players_only\":true}]"), bad, error), "an event needs a name");
	check(!ParseManifest(manifest("x", ",\"events\":[{\"name\":\"login\",\"players_only\":1}]"), bad, error), "players_only must be a bool");
	check(!ParseManifest(manifest("x", ",\"messages\":{\"m\":{\"dir\":\"up\",\"fields\":{}}}"), bad, error) && error.find("dir") != std::string::npos, "bad direction");
	check(!ParseManifest(manifest("x", ",\"messages\":{\"m\":{\"dir\":\"cg\",\"fields\":{\"f\":\"float\"}}}"), bad, error) && error.find("m.f") != std::string::npos, "bad field type");
	check(!ParseManifest(manifest("x", ",\"messages\":{\"m\":{\"dir\":\"cg\"}}"), bad, error), "fields are required");

	std::map<std::string, Manifest> manifests;
	manifests["alpha"] = a;
	manifests["beta"] = b;
	manifests["plain"] = plain;
	std::vector<std::string> order;
	order.push_back("beta");
	order.push_back("plain");
	order.push_back("gone");
	order.push_back("alpha");
	const std::vector<EventSubscription> subs = CollectSubscriptions(order, manifests);
	check(subs.size() == 3, "three subscriptions");
	check(subs[0].sub.addon == "beta" && subs[0].event == "login" && subs[1].sub.addon == "alpha" && subs[1].event == "login", "resolution order");
	check(subs[2].event == "kill" && !subs[2].sub.playersOnly, "the flag is carried over");

	NullHost host;
	EventBus bus(host);
	for (const EventSubscription& item : subs)
		check(bus.Subscribe(item.event, item.sub, error), "the bus takes the subscription");
	check(bus.HasSubscribers("login") && bus.HasSubscribers("kill") && !bus.HasSubscribers("tick"), "bus state");
	Subscription unknown;
	check(!bus.Subscribe("nonsense", unknown, error), "an unknown event is refused by the bus");

	Channel channel;
	channel.SetAddons(ChannelAddons(order, manifests));
	check(channel.Table().size() == 3 && channel.Table()[0].addon == "beta" && channel.Table()[2].addon == "alpha" && channel.Table()[2].version == "1.2.0", "session table");
	Fields fields;
	fields["values"].list.push_back(-3);
	fields["values"].list.push_back(9);
	std::string payload;
	check(channel.Encode("alpha", "pong", fields, payload, error), "a declared message to the client encodes");
	const Decoded decoded = channel.Decode(payload, Direction::ToClient);
	check(decoded.error == DecodeError::None && decoded.addon == "alpha" && decoded.message == "pong" && decoded.fields.at("values").list.size() == 2, "and decodes");
	check(!channel.Encode("beta", "pong", fields, payload, error), "another addon has no such message");

	if (failures)
		return 1;
	std::printf("declarations_test: ok\n");
	return 0;
}
