// SPDX-License-Identifier: MIT
// Runs spec/resolve_cases.json through the C++ resolution (core/src/resolve.cpp). Built and run by CMake (ctest) or by
// tests/cpp/run.sh.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <m2mp/addon/resolve.h>

using namespace m2mp::addon;

static std::string Dump(const rapidjson::Value& value)
{
	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	value.Accept(writer);
	return buffer.GetString();
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: %s resolve_cases.json\n", argv[0]);
		return 2;
	}
	std::ifstream file(argv[1]);
	std::stringstream text;
	text << file.rdbuf();
	rapidjson::Document cases;
	cases.Parse(text.str().c_str());
	if (cases.HasParseError() || !cases.IsArray())
	{
		std::fprintf(stderr, "the case file is not valid JSON\n");
		return 2;
	}
	int failures = 0;
	for (rapidjson::Value& test : cases.GetArray())
	{
		rapidjson::Value& input = test["input"];
		std::map<std::string, StateEntry> state;
		int revision = 0;
		std::string error;
		if (!ParseState(Dump(input["state"]), revision, state, error))
		{
			std::printf("%-60s FAILED: %s\n", test["name"].GetString(), error.c_str());
			++failures;
			continue;
		}
		std::map<std::string, Manifest> manifests;
		for (auto it = input["manifests"].MemberBegin(); it != input["manifests"].MemberEnd(); ++it)
		{
			rapidjson::Document manifest;
			manifest.Parse(Dump(it->value).c_str());
			manifest.AddMember("id", rapidjson::Value(it->name.GetString(), manifest.GetAllocator()), manifest.GetAllocator());
			Manifest parsed;
			if (!ParseManifest(Dump(manifest), parsed, error))
			{
				std::printf("%-60s FAILED: %s\n", test["name"].GetString(), error.c_str());
				++failures;
				continue;
			}
			if (it->value.HasMember("_integrity"))
				parsed.integrityError = it->value["_integrity"].GetString();
			manifests[parsed.id] = parsed;
		}
		std::map<std::string, std::string> core;
		for (auto it = input["core"].MemberBegin(); it != input["core"].MemberEnd(); ++it)
			core[it->name.GetString()] = it->value.GetString();

		Resolution result = Resolve(state, manifests, input["api_level"].GetInt(), core);

		std::vector<std::string> wantedOrder;
		for (const rapidjson::Value& id : test["expect"]["order"].GetArray())
			wantedOrder.push_back(id.GetString());
		std::map<std::string, std::string> wantedCodes, codes;
		for (auto it = test["expect"]["rejected"].MemberBegin(); it != test["expect"]["rejected"].MemberEnd(); ++it)
			wantedCodes[it->name.GetString()] = it->value.GetString();
		for (const auto& item : result.rejected)
			codes[item.first] = item.second.substr(0, item.second.find(':'));
		const bool ok = result.order == wantedOrder && codes == wantedCodes;
		std::printf("%-60s %s\n", test["name"].GetString(), ok ? "ok" : "FAILED");
		failures += !ok;
	}

	return failures ? 1 : 0;
}
