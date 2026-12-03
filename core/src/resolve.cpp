// SPDX-License-Identifier: MIT
#include <m2mp/addon/resolve.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <queue>
#include <set>
#include <sstream>

#include <rapidjson/document.h>

namespace m2mp::addon
{
	namespace
	{
		typedef std::array<long, 3> Version;

		// "1.2.3-beta" -> {1, 2, 3}; missing parts are 0.
		Version VersionOf(const std::string& text)
		{
			Version v = {0, 0, 0};
			size_t pos = 0;
			for (int part = 0; part < 3 && pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])); ++part)
			{
				size_t end = pos;
				while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])))
					++end;
				v[part] = std::strtol(text.substr(pos, end - pos).c_str(), nullptr, 10);
				pos = end;
				if (pos < text.size() && text[pos] == '.')
					++pos;
				else
					break;
			}
			return v;
		}

		// One comparator: optional operator, version, optional "-suffix"; false when it is anything else.
		bool Comparator(const std::string& token, std::string& op, Version& version)
		{
			size_t pos = 0;
			if (token.compare(0, 2, ">=") == 0 || token.compare(0, 2, "<=") == 0)
				pos = 2;
			else if (!token.empty() && (token[0] == '>' || token[0] == '<' || token[0] == '='))
				pos = 1;
			op = pos ? token.substr(0, pos) : "=";
			if (pos >= token.size() || !std::isdigit(static_cast<unsigned char>(token[pos])))
				return false;
			size_t end = pos;
			int dots = 0;
			while (end < token.size() && (std::isdigit(static_cast<unsigned char>(token[end])) || (token[end] == '.' && dots < 2 && end + 1 < token.size()
				&& std::isdigit(static_cast<unsigned char>(token[end + 1])))))
			{
				if (token[end] == '.')
					++dots;
				++end;
			}
			if (end < token.size())
			{
				if (token[end] != '-' || end + 1 >= token.size())
					return false;
				for (size_t i = end + 1; i < token.size(); ++i)
					if (!std::isalnum(static_cast<unsigned char>(token[i])) && token[i] != '.' && token[i] != '-')
						return false;
			}
			version = VersionOf(token.substr(pos, end - pos));
			return true;
		}

		std::vector<std::string> Split(const std::string& text)
		{
			std::vector<std::string> parts;
			std::istringstream in(text);
			std::string token;
			while (in >> token)
				parts.push_back(token);
			return parts;
		}

		bool HasPrefix(const std::string& text, const char* prefix)
		{
			return text.compare(0, std::char_traits<char>::length(prefix), prefix) == 0;
		}

		std::string Join(const std::vector<std::string>& parts, const char* glue)
		{
			std::string out;
			for (size_t i = 0; i < parts.size(); ++i)
				out += (i ? glue : "") + parts[i];
			return out;
		}

		// Nodes on a cycle of the requires graph (Tarjan's strongly connected components).
		struct Cycles
		{
			const std::map<std::string, std::vector<std::string>>& edges;
			std::map<std::string, int> index, low;
			std::vector<std::string> stack;
			std::set<std::string> on, result;
			int counter = 0;

			explicit Cycles(const std::map<std::string, std::vector<std::string>>& e) : edges(e) {}

			void Visit(const std::string& node)
			{
				index[node] = low[node] = counter++;
				stack.push_back(node);
				on.insert(node);
				const std::vector<std::string>& targets = edges.at(node);
				for (const std::string& target : targets)
				{
					if (!edges.count(target))
						continue;
					if (!index.count(target))
					{
						Visit(target);
						low[node] = std::min(low[node], low[target]);
					}
					else if (on.count(target))
						low[node] = std::min(low[node], index[target]);
				}
				if (low[node] == index[node])
				{
					std::vector<std::string> members;
					for (;;)
					{
						std::string member = stack.back();
						stack.pop_back();
						on.erase(member);
						members.push_back(member);
						if (member == node)
							break;
					}
					if (members.size() > 1 || std::find(targets.begin(), targets.end(), node) != targets.end())
						result.insert(members.begin(), members.end());
				}
			}

			std::set<std::string> Run()
			{
				for (const auto& item : edges)
					if (!index.count(item.first))
						Visit(item.first);
				return result;
			}
		};

		std::vector<std::string> Order(const std::vector<std::string>& ids, const std::map<std::string, Manifest>& candidates)
		{
			std::map<std::string, std::set<std::string>> before; // before[x]: what loads ahead of x
			for (const std::string& id : ids)
				before[id];
			for (const std::string& id : ids)
				for (const Dependency& dep : candidates.at(id).requires_)
					if (before.count(dep.id))
						before[id].insert(dep.id);

			auto precedes = [&before](const std::string& a, const std::string& b) {
				std::set<std::string> seen;
				std::vector<std::string> todo(1, b);
				while (!todo.empty())
				{
					std::string node = todo.back();
					todo.pop_back();
					if (node == a)
						return true;
					if (seen.insert(node).second)
						todo.insert(todo.end(), before[node].begin(), before[node].end());
				}
				return false;
			};

			for (const std::string& id : ids)
			{
				std::set<std::string> wanted;
				for (const Dependency& dep : candidates.at(id).optional)
					wanted.insert(dep.id);
				for (const std::string& dep : wanted)
					if (before.count(dep) && dep != id && !precedes(id, dep))
						before[id].insert(dep);
			}

			std::map<std::string, std::set<std::string>> waiting = before;
			std::priority_queue<std::string, std::vector<std::string>, std::greater<std::string>> ready;
			for (const std::string& id : ids)
				if (waiting[id].empty())
					ready.push(id);
			std::vector<std::string> result;
			while (!ready.empty())
			{
				std::string node = ready.top();
				ready.pop();
				result.push_back(node);
				for (const std::string& id : ids)
					if (waiting[id].erase(node) && waiting[id].empty())
						ready.push(id);
			}
			return result;
		}
	}

	bool InRange(const std::string& version, const std::string& range)
	{
		const Version here = VersionOf(version);
		for (const std::string& token : Split(range))
		{
			std::string op;
			Version other;
			if (!Comparator(token, op, other))
				return false;
			bool ok = false;
			if (op == ">=") ok = here >= other;
			else if (op == "<=") ok = here <= other;
			else if (op == ">") ok = here > other;
			else if (op == "<") ok = here < other;
			else ok = here == other;
			if (!ok)
				return false;
		}
		return true;
	}

	Resolution Resolve(const std::map<std::string, StateEntry>& state, const std::map<std::string, Manifest>& manifests,
		int apiLevel, const std::map<std::string, std::string>& core)
	{
		std::map<std::string, Manifest> candidates;
		for (const auto& item : state)
		{
			auto found = manifests.find(item.first);
			if (item.second.state == "active" && found != manifests.end())
				candidates[item.first] = found->second;
		}
		Resolution result;
		std::map<std::string, std::string>& rejected = result.rejected;
		for (const auto& item : state)
			if (item.second.state == "active" && !manifests.count(item.first))
				rejected[item.first] = "integrity: the unpacked package is missing";
		auto refuse = [&rejected](const std::string& id, const std::string& reason) { rejected.insert(std::make_pair(id, reason)); };
		auto kept = [&candidates, &rejected]() {
			std::vector<std::string> ids;
			for (const auto& item : candidates)
				if (!rejected.count(item.first))
					ids.push_back(item.first);
			return ids;
		};

		for (const auto& item : candidates)
		{
			const std::string& id = item.first;
			const Manifest& manifest = item.second;
			const StateEntry& entry = state.at(id);
			std::vector<std::string> missing;
			for (const std::string& right : manifest.permissions)
				if (std::find(entry.approvedPermissions.begin(), entry.approvedPermissions.end(), right) == entry.approvedPermissions.end())
					missing.push_back(right);
			std::sort(missing.begin(), missing.end());
			bool blockMissing = false;
			for (int block : manifest.vnumBlocks)
				if (std::find(entry.blocks.begin(), entry.blocks.end(), block) == entry.blocks.end())
					blockMissing = true;
			if (!manifest.integrityError.empty())
				refuse(id, "integrity: " + manifest.integrityError);
			else if (!InRange(std::to_string(apiLevel), manifest.api))
				refuse(id, "api: needs " + manifest.api + ", the core has level " + std::to_string(apiLevel));
			else if (!missing.empty())
				refuse(id, "permission: not approved: " + Join(missing, ", "));
			else if (blockMissing)
				refuse(id, "block: a vnum block is not assigned in the state");
		}

		for (bool changed = true; changed;)
		{
			const size_t before = rejected.size();
			for (const std::string& id : kept())
			{
				for (const Dependency& dep : candidates[id].requires_)
				{
					std::string version;
					bool found = false;
					if (HasPrefix(dep.id, "core."))
					{
						auto it = core.find(dep.id);
						if (it != core.end()) { version = it->second; found = true; }
					}
					else if (candidates.count(dep.id) && !rejected.count(dep.id))
					{
						version = candidates[dep.id].version;
						found = true;
					}
					if (!found)
						refuse(id, "dependency: " + dep.id + " is missing or not loaded");
					else if (!InRange(version, dep.version))
						refuse(id, "dependency: " + dep.id + " " + version + " does not fit " + dep.version);
					if (rejected.count(id))
						break;
				}
			}
			for (const std::string& id : kept())
			{
				for (const Dependency& conflict : candidates[id].conflicts)
				{
					if (conflict.id != id && candidates.count(conflict.id) && !rejected.count(conflict.id)
						&& InRange(candidates[conflict.id].version, conflict.version))
					{
						refuse(id, "conflict: " + conflict.id + " " + candidates[conflict.id].version + " is active");
						break;
					}
				}
			}
			std::map<std::string, std::string> owners;
			for (const std::string& id : kept())
			{
				const std::string& group = candidates[id].group;
				if (group.empty())
					continue;
				auto owner = owners.find(group);
				if (owner != owners.end())
					refuse(id, "group: " + owner->second + " already holds the group " + group);
				else
					owners[group] = id;
			}
			std::map<std::string, std::vector<std::string>> edges;
			for (const std::string& id : kept())
			{
				std::vector<std::string>& targets = edges[id];
				for (const Dependency& dep : candidates[id].requires_)
					if (candidates.count(dep.id) && !rejected.count(dep.id))
						targets.push_back(dep.id);
			}
			for (const std::string& id : Cycles(edges).Run())
				refuse(id, "cycle: requires form a cycle");
			changed = rejected.size() != before;
		}
		result.order = Order(kept(), candidates);
		return result;
	}

	namespace
	{
		bool StringList(const rapidjson::Value& parent, const char* key, std::vector<std::string>& out)
		{
			if (!parent.HasMember(key))
				return true;
			const rapidjson::Value& list = parent[key];
			if (!list.IsArray())
				return false;
			for (const rapidjson::Value& item : list.GetArray())
			{
				if (!item.IsString())
					return false;
				out.push_back(item.GetString());
			}
			return true;
		}

		bool Dependencies(const rapidjson::Value& parent, const char* key, std::vector<Dependency>& out)
		{
			if (!parent.HasMember(key))
				return true;
			const rapidjson::Value& list = parent[key];
			if (!list.IsArray())
				return false;
			for (const rapidjson::Value& item : list.GetArray())
			{
				if (!item.IsObject() || !item.HasMember("id") || !item["id"].IsString() || !item.HasMember("version") || !item["version"].IsString())
					return false;
				out.push_back(Dependency{item["id"].GetString(), item["version"].GetString()});
			}
			return true;
		}

		std::string Text(const rapidjson::Value& parent, const char* key, const char* fallback = "")
		{
			return parent.HasMember(key) && parent[key].IsString() ? parent[key].GetString() : fallback;
		}

		bool Events(const rapidjson::Value& parent, std::vector<EventDecl>& out)
		{
			if (!parent.HasMember("events"))
				return true;
			const rapidjson::Value& list = parent["events"];
			if (!list.IsArray())
				return false;
			for (const rapidjson::Value& item : list.GetArray())
			{
				if (!item.IsObject() || !item.HasMember("name") || !item["name"].IsString())
					return false;
				EventDecl decl;
				decl.name = item["name"].GetString();
				if (item.HasMember("players_only"))
				{
					if (!item["players_only"].IsBool())
						return false;
					decl.playersOnly = item["players_only"].GetBool();
				}
				out.push_back(decl);
			}
			return true;
		}

		bool Messages(const rapidjson::Value& parent, std::vector<MessageDef>& out, std::string& error)
		{
			if (!parent.HasMember("messages"))
				return true;
			const rapidjson::Value& list = parent["messages"];
			if (!list.IsObject())
			{
				error = "messages: expected an object";
				return false;
			}
			for (auto it = list.MemberBegin(); it != list.MemberEnd(); ++it)
			{
				MessageDef def;
				def.name = it->name.GetString();
				const rapidjson::Value& body = it->value;
				const std::string dir = body.IsObject() ? Text(body, "dir") : "";
				if (dir != "cg" && dir != "gc")
				{
					error = "messages." + def.name + ": dir must be cg or gc";
					return false;
				}
				def.dir = dir == "cg" ? Direction::ToServer : Direction::ToClient;
				if (!body.HasMember("fields") || !body["fields"].IsObject())
				{
					error = "messages." + def.name + ": fields must be an object";
					return false;
				}
				const rapidjson::Value& fields = body["fields"];
				for (auto f = fields.MemberBegin(); f != fields.MemberEnd(); ++f)
				{
					FieldDef field;
					field.name = f->name.GetString();
					if (!f->value.IsString() || !ParseFieldType(f->value.GetString(), field))
					{
						error = "messages." + def.name + "." + field.name + ": unknown field type";
						return false;
					}
					def.fields.push_back(field);
				}
				out.push_back(def);
			}
			return true;
		}

		bool IsKeyName(const std::string& name)
		{
			if (name.empty() || name.size() > 32 || name[0] < 'a' || name[0] > 'z')
				return false;
			for (char c : name)
				if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
					return false;
			return true;
		}

		bool Store(const rapidjson::Value& parent, StoreDecl& out, std::string& error)
		{
			if (parent.HasMember("store_version"))
			{
				const rapidjson::Value& v = parent["store_version"];
				if (!v.IsInt() || v.GetInt() < 1)
				{
					error = "store_version: expected a whole number of at least 1";
					return false;
				}
				out.version = v.GetInt();
			}
			if (parent.HasMember("store"))
			{
				const rapidjson::Value& store = parent["store"];
				if (!store.IsObject())
				{
					error = "store: expected an object";
					return false;
				}
				for (auto area = store.MemberBegin(); area != store.MemberEnd(); ++area)
				{
					StoreArea which;
					if (!ParseStoreArea(area->name.GetString(), which) || !area->value.IsObject())
					{
						error = std::string("store.") + area->name.GetString() + ": unknown area or not an object";
						return false;
					}
					if (area->value.MemberCount() > STORE_MAX_KEYS)
					{
						error = std::string("store.") + area->name.GetString() + ": too many keys";
						return false;
					}
					unsigned total = 0;
					for (auto key = area->value.MemberBegin(); key != area->value.MemberEnd(); ++key)
					{
						const std::string where = std::string("store.") + area->name.GetString() + "." + key->name.GetString();
						StoreKeyDecl decl;
						decl.name = key->name.GetString();
						const std::string type = key->value.IsObject() ? Text(key->value, "type") : "";
						if (!IsKeyName(decl.name))
						{
							error = where + ": bad key name";
							return false;
						}
						if (type == "int") decl.type = StoreType::Int;
						else if (type == "string") decl.type = StoreType::String;
						else if (type == "bitset") decl.type = StoreType::Bitset;
						else if (type == "json") decl.type = StoreType::Json;
						else
						{
							error = where + ": unknown type";
							return false;
						}
						decl.maxBytes = StoreDefaultMaxBytes(decl.type);
						if (key->value.HasMember("max_bytes"))
						{
							const rapidjson::Value& m = key->value["max_bytes"];
							if (!m.IsInt() || m.GetInt() < 1 || m.GetInt() > STORE_MAX_VALUE_BYTES)
							{
								error = where + ": max_bytes must be 1 to 65536";
								return false;
							}
							decl.maxBytes = static_cast<unsigned>(m.GetInt());
						}
						total += decl.maxBytes;
						out.keys[static_cast<int>(which)].push_back(decl);
					}
					if (total > STORE_MAX_BYTES_PER_ADDON)
					{
						error = std::string("store.") + area->name.GetString() + ": max_bytes add up to more than 262144";
						return false;
					}
				}
			}
			if (parent.HasMember("store_convert"))
			{
				const rapidjson::Value& list = parent["store_convert"];
				if (!list.IsArray())
				{
					error = "store_convert: expected an array";
					return false;
				}
				for (const rapidjson::Value& item : list.GetArray())
				{
					StoreConvertStep step;
					StoreArea which;
					if (!item.IsObject() || !item.HasMember("from") || !item["from"].IsInt() || !ParseStoreArea(Text(item, "area"), which))
					{
						error = "store_convert: a step needs from and area";
						return false;
					}
					step.from = item["from"].GetInt();
					step.area = which;
					if (step.from < 1 || step.from >= out.version)
					{
						error = "store_convert: from must be at least 1 and below store_version";
						return false;
					}
					for (const StoreConvertStep& other : out.steps)
						if (other.from == step.from && other.area == step.area)
						{
							error = "store_convert: one step for each from and area";
							return false;
						}
					if (item.HasMember("rename"))
					{
						if (!item["rename"].IsObject())
						{
							error = "store_convert: rename must be an object";
							return false;
						}
						for (auto r = item["rename"].MemberBegin(); r != item["rename"].MemberEnd(); ++r)
						{
							if (!r->value.IsString() || !IsKeyName(r->name.GetString()) || !IsKeyName(r->value.GetString()))
							{
								error = "store_convert: rename maps a key name to a key name";
								return false;
							}
							step.rename.push_back(std::make_pair(std::string(r->name.GetString()), std::string(r->value.GetString())));
						}
					}
					if (item.HasMember("drop") && !StringList(item, "drop", step.drop))
					{
						error = "store_convert: drop must be a list of key names";
						return false;
					}
					out.steps.push_back(step);
				}
			}
			return true;
		}

		bool IntList(const rapidjson::Value& parent, const char* key, std::vector<int>& out)
		{
			if (!parent.HasMember(key))
				return true;
			const rapidjson::Value& list = parent[key];
			if (!list.IsArray())
				return false;
			for (const rapidjson::Value& item : list.GetArray())
			{
				if (!item.IsInt())
					return false;
				out.push_back(item.GetInt());
			}
			return true;
		}
	}

	bool ParseManifest(const std::string& json, Manifest& out, std::string& error)
	{
		rapidjson::Document doc;
		doc.Parse(json.c_str());
		if (doc.HasParseError() || !doc.IsObject())
		{
			error = "not valid JSON";
			return false;
		}
		out = Manifest();
		out.id = Text(doc, "id");
		out.version = Text(doc, "version");
		out.api = Text(doc, "api");
		out.group = Text(doc, "group");
		out.restart = Text(doc, "restart", "server");
		if (out.id.empty() || out.version.empty() || out.api.empty())
		{
			error = "id, version and api are required";
			return false;
		}
		if (!StringList(doc, "permissions", out.permissions) || !IntList(doc, "vnum_blocks", out.vnumBlocks)
			|| !Dependencies(doc, "requires", out.requires_) || !Dependencies(doc, "optional", out.optional)
			|| !Dependencies(doc, "conflicts", out.conflicts))
		{
			error = "a list has the wrong form";
			return false;
		}
		if (!Events(doc, out.events))
		{
			error = "events has the wrong form";
			return false;
		}
		if (!Messages(doc, out.messages, error) || !Store(doc, out.store, error))
			return false;
		return true;
	}

	bool ParseState(const std::string& json, int& revision, std::map<std::string, StateEntry>& out, std::string& error)
	{
		rapidjson::Document doc;
		doc.Parse(json.c_str());
		if (doc.HasParseError() || !doc.IsObject() || !doc.HasMember("format") || !doc["format"].IsInt() || doc["format"].GetInt() != 1
			|| !doc.HasMember("addons") || !doc["addons"].IsObject())
		{
			error = "state.json: unknown format";
			return false;
		}
		revision = doc.HasMember("revision") && doc["revision"].IsInt() ? doc["revision"].GetInt() : 0;
		out.clear();
		for (auto it = doc["addons"].MemberBegin(); it != doc["addons"].MemberEnd(); ++it)
		{
			if (!it->value.IsObject())
			{
				error = "state.json: an addon entry is not an object";
				return false;
			}
			StateEntry entry;
			entry.version = Text(it->value, "version");
			entry.state = Text(it->value, "state", "installed");
			entry.pending = it->value.HasMember("pending") && it->value["pending"].IsBool() && it->value["pending"].GetBool();
			if (!IntList(it->value, "blocks", entry.blocks) || !StringList(it->value, "approved_permissions", entry.approvedPermissions))
			{
				error = "state.json: a list has the wrong form";
				return false;
			}
			out[it->name.GetString()] = entry;
		}
		return true;
	}
}
