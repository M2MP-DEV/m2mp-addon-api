// SPDX-License-Identifier: MIT
#pragma once

// Events the core sends to subscribed quests (docs/events.md). Two kinds:
//   notify  after the fact; runs like an ordinary quest event, dialogs allowed.
//   veto    before an action; runs synchronously without waiting; a quest may veto or change the fields the event declares
//           changeable. An error or abort counts as "no veto" and as an error of the addon.
// The bus holds the subscriptions in the order of the add-on resolution and does not know quests, Lua or characters: the
// host runs a subscription and reports the outcome. No subscription for an event means no cost beyond one empty check.

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <m2mp/addon/resolve.h>

namespace m2mp::addon
{
	enum class EventKind { Notify, Veto };

	struct EventSpec
	{
		const char* name;
		EventKind kind;
		const char* fields;      // comma separated: what the quest sees as event.<field>
		const char* changeable;  // comma separated subset of fields a veto may set
		bool sent;               // false: planned, the reference host has no trigger yet and Subscribe refuses it
	};

	// The events the core knows (spec/events.tsv); nullptr for an unknown name.
	const EventSpec* FindEvent(const std::string& name);
	const EventSpec* AllEvents(size_t& count);

	struct Value
	{
		int64_t integer = 0;   // not "number": game engines define a macro of that name
		std::string text;
		Value() {}
		Value(int64_t n) : integer(n) {}
		Value(const std::string& s) : text(s) {}
	};
	typedef std::map<std::string, Value> EventArgs;

	struct Subscription
	{
		std::string addon;
		std::string quest;
		int state = 0;
		bool playersOnly = true;   // skip bots and companions (the default; a manifest can turn it off)
	};

	// One subscription of a manifest, for the event it names.
	struct EventSubscription
	{
		std::string event;
		Subscription sub;   // addon and playersOnly are filled; the host sets quest and state
	};

	// The subscriptions the manifests declare under "events", for the addons of `order` (the load order of the resolution),
	// in that order and in the order of each manifest. Addons missing from `manifests` are skipped. Names are not checked
	// here: EventBus::Subscribe refuses an unknown one.
	std::vector<EventSubscription> CollectSubscriptions(const std::vector<std::string>& order, const std::map<std::string, Manifest>& manifests);

	enum class RunStatus { Ok, Error, Busy };   // Busy: a quest of the character is running; a notify is left out and counted

	struct VetoOutcome
	{
		bool veto = false;
		EventArgs set;   // fields the quest asked to change
	};

	class IEventHost
	{
	public:
		virtual ~IEventHost() {}
		virtual bool IsBot(uint32_t actor) = 0;
		virtual long long NowMicros() = 0;   // steady clock
		// Runs one subscription for the actor. For a veto event `outcome` is filled.
		virtual RunStatus Run(const Subscription& sub, const EventSpec& event, uint32_t actor, const EventArgs& args, VetoOutcome* outcome) = 0;
		virtual void Log(int level, const std::string& text) = 0;
	};

	struct FireResult
	{
		bool vetoed = false;
		std::string vetoedBy;   // add-on id
		EventArgs args;         // the arguments after the changes the quests were allowed to make
		unsigned delivered = 0;
	};

	struct EventStats
	{
		unsigned long long calls = 0, micros = 0, errors = 0, skippedBusy = 0;
	};

	class EventBus
	{
	public:
		explicit EventBus(IEventHost& host) : m_host(host) {}

		// false (and the reason) for an unknown event name; a veto subscription for a notify event and the reverse are the same name, so no mismatch is possible.
		bool Subscribe(const std::string& event, const Subscription& sub, std::string& error);
		// Removes every subscription of an add-on (switched off, reloaded).
		void RemoveAddon(const std::string& addon);
		void Clear();
		// The emergency brake (docs/brake.md): a suspended add-on's subscriptions stay but are skipped, without cost and without
		// being counted, until Resume.
		void Suspend(const std::string& addon) { m_suspended.insert(addon); }
		void Resume(const std::string& addon) { m_suspended.erase(addon); }
		bool IsSuspended(const std::string& addon) const { return m_suspended.count(addon) != 0; }
		bool HasSubscribers(const std::string& event) const;

		// onlyAddon: when not empty, only that addon's subscriptions run (the event `message` goes to the addon the message belongs to).
		FireResult Fire(const std::string& event, uint32_t actor, const EventArgs& args, const std::string& onlyAddon = std::string());

		// Time and errors per add-on and event (cleared by TakeStats), for the status file.
		std::map<std::pair<std::string, std::string>, EventStats> TakeStats();

	private:
		IEventHost& m_host;
		std::map<std::string, std::vector<Subscription>> m_subs;
		std::set<std::string> m_suspended;
		std::map<std::pair<std::string, std::string>, EventStats> m_stats;
	};
}
