// SPDX-License-Identifier: MIT
#pragma once

// The check that runs before a proto reload swaps its tables (docs/porting.md): pure logic on plain rows, so the host
// maps its own table rows to these and keeps its database and swap code. Number blocks: docs/porting.md.

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace m2mp::addon
{
	struct ItemRow
	{
		uint32_t vnum = 0;
		bool hasName = true;
		int size = 1;				// grid rows, 1 to 3
		uint32_t refineSet = 0;		// 0: none
		uint32_t refinedVnum = 0;	// 0: none
	};

	struct MobRow
	{
		uint32_t vnum = 0;
		bool hasName = true;
	};

	struct ProtoSet
	{
		std::vector<ItemRow> items;
		std::vector<MobRow> mobs;
		std::vector<uint32_t> refineIds;
		uint32_t revision = 0;		// revision the tables belong to
	};

	enum { ADDON_NUMBER_FIRST = 999000, ADDON_NUMBER_LAST = 1998999, ADDON_REFINE_FIRST = 49990, ADDON_REFINE_LAST = 59989 };

	// Block of an item or mob number of the addon range (0 is the development block), -1 outside the range.
	int NumberBlock(uint32_t vnum);
	// Block of a refine set number of the addon range, -1 outside the range.
	int RefineBlock(uint32_t refineId);

	// Problems of a proto set, at most `maxShown` lines plus one line that counts the rest. Empty: the set may be used.
	//  - the revision is the one the host asked for
	//  - no table has 65,536 rows or more (the packets count with 16 bits)
	//  - no duplicate item, mob or refine number
	//  - every number in the addon range lies in an allocated block
	//  - every name and every item size (1 to 3) is set
	//  - every refine set and refined item of an item in the addon range exists
	std::vector<std::string> CheckProtoSet(const ProtoSet& set, const std::set<int>& allocatedBlocks, uint32_t expectedRevision,
		size_t maxShown = 20);
}
