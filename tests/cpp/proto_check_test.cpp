// SPDX-License-Identifier: MIT
// The proto set check: a broken row keeps the old state (the check says so), a valid set passes (docs/porting.md).
#include <cstdio>
#include <string>

#include <m2mp/addon/proto_check.h>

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

static bool has(const std::vector<std::string>& v, const std::string& part)
{
	for (const std::string& s : v)
		if (s.find(part) != std::string::npos)
			return true;
	return false;
}

static ProtoSet good()
{
	ProtoSet s;
	s.revision = 7;
	s.items = { { 1000, true, 1, 0, 0 }, { 1001, true, 2, 0, 0 }, { 1000000, true, 1, 50000, 1000001 }, { 1000001, true, 1, 0, 0 } };
	s.mobs = { { 101, true }, { 1000010, true } };
	s.refineIds = { 10, 50000 };
	return s;
}

int main()
{
	const std::set<int> blocks = { 1 };
	check(NumberBlock(999000) == 0 && NumberBlock(999999) == 0 && NumberBlock(1000000) == 1 && NumberBlock(1000999) == 1 && NumberBlock(1001000) == 2
		&& NumberBlock(1998999) == 999 && NumberBlock(1999000) == -1 && NumberBlock(5000) == -1, "item number blocks");
	check(RefineBlock(49990) == 0 && RefineBlock(50000) == 1 && RefineBlock(50009) == 1 && RefineBlock(50010) == 2 && RefineBlock(59989) == 999 && RefineBlock(59990) == -1, "refine blocks");

	check(CheckProtoSet(good(), blocks, 7).empty(), "a valid set passes");
	ProtoSet s = good();
	check(has(CheckProtoSet(s, blocks, 8), "revision differs"), "another revision");
	s = good(); s.items.push_back({ 1000, true, 1, 0, 0 });
	check(has(CheckProtoSet(s, blocks, 7), "item 1000 twice"), "duplicate item");
	s = good(); s.mobs.push_back({ 101, true });
	check(has(CheckProtoSet(s, blocks, 7), "mob 101 twice"), "duplicate mob");
	s = good(); s.refineIds.push_back(10);
	check(has(CheckProtoSet(s, blocks, 7), "refine 10 twice"), "duplicate refine");
	s = good(); s.items.push_back({ 1005000, true, 1, 0, 0 });
	check(has(CheckProtoSet(s, blocks, 7), "item 1005000 is in no allocated block"), "item outside the allocated blocks");
	s = good(); s.mobs.push_back({ 1005000, true });
	check(has(CheckProtoSet(s, blocks, 7), "mob 1005000 is in no allocated block"), "mob outside the allocated blocks");
	s = good(); s.refineIds.push_back(50030);
	check(has(CheckProtoSet(s, blocks, 7), "refine 50030 is in no allocated block"), "refine outside the allocated blocks");
	s = good(); s.items[2].refineSet = 50001;
	check(has(CheckProtoSet(s, blocks, 7), "refine set 50001"), "missing refine set");
	s = good(); s.items[2].refinedVnum = 1000009;
	check(has(CheckProtoSet(s, blocks, 7), "refines into 1000009"), "missing refined item");
	s = good(); s.items[0].refineSet = 77; s.items[0].refinedVnum = 99999999;
	check(CheckProtoSet(s, blocks, 7).empty(), "the base data is not held to the references");
	s = good(); s.items[1].hasName = false; s.items[1].size = 9;
	check(has(CheckProtoSet(s, blocks, 7), "has no name") && has(CheckProtoSet(s, blocks, 7), "invalid size"), "name and size");
	s = good();
	for (uint32_t i = 0; i < 70000; ++i)
		s.mobs.push_back({ 2000000 + i, true });
	check(has(CheckProtoSet(s, blocks, 7), "more than 65535"), "too many rows");
	s = good();
	for (uint32_t i = 0; i < 40; ++i)
		s.items.push_back({ 1000, true, 1, 0, 0 });
	const std::vector<std::string> many = CheckProtoSet(s, blocks, 7, 5);
	check(many.size() == 6 && has(many, "and 35 more"), "at most the first lines are shown");
	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures != 0;
}
