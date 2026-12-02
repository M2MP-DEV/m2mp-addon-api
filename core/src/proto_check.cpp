// SPDX-License-Identifier: MIT
#include <m2mp/addon/proto_check.h>

namespace m2mp::addon
{
	namespace
	{
		class Collector
		{
		public:
			explicit Collector(size_t maxShown) : m_max(maxShown) {}
			void Add(const std::string& text)
			{
				++m_total;
				if (m_shown.size() < m_max)
					m_shown.push_back(text);
			}
			std::vector<std::string> Done()
			{
				if (m_total > m_shown.size())
					m_shown.push_back("and " + std::to_string(m_total - m_shown.size()) + " more");
				return m_shown;
			}
		private:
			size_t m_max, m_total = 0;
			std::vector<std::string> m_shown;
		};

		template <typename Rows, typename Key>
		void Duplicates(const Rows& rows, Key key, const char* what, Collector& out)
		{
			std::set<uint32_t> seen;
			for (const auto& row : rows)
				if (!seen.insert(key(row)).second)
					out.Add(std::string(what) + " " + std::to_string(key(row)) + " twice");
		}
	}

	int NumberBlock(uint32_t vnum)
	{
		if (vnum >= 999000 && vnum <= 999999)
			return 0;
		if (vnum < 1000000 || vnum > ADDON_NUMBER_LAST)
			return -1;
		return static_cast<int>((vnum - 1000000) / 1000) + 1;
	}

	int RefineBlock(uint32_t id)
	{
		if (id >= 49990 && id <= 49999)
			return 0;
		if (id < 50000 || id > ADDON_REFINE_LAST)
			return -1;
		return static_cast<int>((id - 50000) / 10) + 1;
	}

	std::vector<std::string> CheckProtoSet(const ProtoSet& set, const std::set<int>& blocks, uint32_t expectedRevision, size_t maxShown)
	{
		Collector out(maxShown);
		if (set.revision != expectedRevision)
			out.Add("the revision differs: expected " + std::to_string(expectedRevision) + ", the tables have " + std::to_string(set.revision));
		if (set.items.size() > 65535 || set.mobs.size() > 65535 || set.refineIds.size() > 65535)
			out.Add("more than 65535 rows in a table");
		Duplicates(set.items, [](const ItemRow& r) { return r.vnum; }, "item", out);
		Duplicates(set.mobs, [](const MobRow& r) { return r.vnum; }, "mob", out);
		std::set<uint32_t> refine, items;
		for (uint32_t id : set.refineIds)
		{
			if (!refine.insert(id).second)
				out.Add("refine " + std::to_string(id) + " twice");
			if (id >= ADDON_REFINE_FIRST && (RefineBlock(id) < 0 || !blocks.count(RefineBlock(id))))
				out.Add("refine " + std::to_string(id) + " is in no allocated block");
		}
		for (const ItemRow& row : set.items)
			items.insert(row.vnum);
		for (const ItemRow& row : set.items)
		{
			if (!row.hasName)
				out.Add("item " + std::to_string(row.vnum) + " has no name");
			if (row.size < 1 || row.size > 3)
				out.Add("item " + std::to_string(row.vnum) + " has an invalid size");
			if (row.vnum < ADDON_NUMBER_FIRST)
				continue;	// the base data is not held to the references
			if (NumberBlock(row.vnum) < 0 || !blocks.count(NumberBlock(row.vnum)))
				out.Add("item " + std::to_string(row.vnum) + " is in no allocated block");
			if (row.refineSet && !refine.count(row.refineSet))
				out.Add("item " + std::to_string(row.vnum) + " names refine set " + std::to_string(row.refineSet) + ", which does not exist");
			if (row.refinedVnum && !items.count(row.refinedVnum))
				out.Add("item " + std::to_string(row.vnum) + " refines into " + std::to_string(row.refinedVnum) + ", which does not exist");
		}
		for (const MobRow& row : set.mobs)
		{
			if (!row.hasName)
				out.Add("mob " + std::to_string(row.vnum) + " has no name");
			if (row.vnum >= ADDON_NUMBER_FIRST && (NumberBlock(row.vnum) < 0 || !blocks.count(NumberBlock(row.vnum))))
				out.Add("mob " + std::to_string(row.vnum) + " is in no allocated block");
		}
		return out.Done();
	}
}
