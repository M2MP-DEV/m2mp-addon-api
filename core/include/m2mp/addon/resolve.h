// SPDX-License-Identifier: MIT
#pragma once

// Which addons load and in which order (docs/manifest.md).
//
// The same resolution as tools/resolve.py; both pass spec/resolve_cases.json (tests/cpp builds this library and runs the
// cases). No dependency on a game: the host feeds it, the test feeds it from the JSON file.

#include <map>
#include <string>
#include <vector>

#include <m2mp/addon/channel.h>
#include <m2mp/addon/store.h>

namespace m2mp::addon
{
	struct Dependency
	{
		std::string id;
		std::string version; // range, e.g. ">=1 <2"
	};

	// One entry of the manifest field "events": the addon subscribes to the event; playersOnly skips bots and companions.
	struct EventDecl
	{
		std::string name;
		bool playersOnly = true;
	};

	struct Manifest
	{
		std::string id;
		std::string version;
		std::string api;
		std::string group;
		std::string integrityError; // set by the caller when signature or a hash is wrong
		std::vector<std::string> permissions;
		std::vector<int> vnumBlocks;
		std::vector<Dependency> requires_;
		std::vector<Dependency> optional;
		std::vector<Dependency> conflicts;
		std::vector<EventDecl> events;      // "events": subscriptions, in the order of the manifest
		std::vector<MessageDef> messages;   // "messages": channel messages, in the order of the manifest
		StoreDecl store;                    // "store", "store_version", "store_convert": the data store (docs/store.md)
		std::string restart; // "none" or "server"
		bool hasQuests = false; // set by the loader from the package files
	};

	// One addon of state.json.
	struct StateEntry
	{
		std::string version;
		std::string state; // installed, active, disabled, removed_keep_data
		std::vector<int> blocks;
		std::vector<std::string> approvedPermissions;
		bool pending = false;
	};

	struct Resolution
	{
		std::vector<std::string> order; // load order
		std::map<std::string, std::string> rejected; // id -> "code: text"
	};

	// true when version satisfies every comparator of the range (">=1 <2").
	bool InRange(const std::string& version, const std::string& range);

	Resolution Resolve(const std::map<std::string, StateEntry>& state,
		const std::map<std::string, Manifest>& manifests, int apiLevel,
		const std::map<std::string, std::string>& core);

	// JSON of addon.json / state.json; false and a reason on bad input.
	bool ParseManifest(const std::string& json, Manifest& out, std::string& error);
	bool ParseState(const std::string& json, int& revision, std::map<std::string, StateEntry>& out, std::string& error);
}
