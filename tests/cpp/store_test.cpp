// SPDX-License-Identifier: MIT
// The data store: manifest declaration, value checks, limits, conversion of old rows (docs/store.md).
#include <cstdio>
#include <string>
#include <vector>

#include <m2mp/addon/resolve.h>
#include <m2mp/addon/store.h>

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

static std::string manifest(const std::string& extra)
{
	return "{\"id\":\"shop\",\"version\":\"1.2.0\",\"api\":\">=1 <2\",\"permissions\":[],\"restart\":\"server\"" + extra + "}";
}

static StoreRow row(const std::string& key, const std::string& value, int version)
{
	StoreRow r;
	r.addon = "shop";
	r.key = key;
	r.value = value;
	r.version = version;
	return r;
}

int main()
{
	Manifest m;
	std::string error;
	check(ParseManifest(manifest(",\"store_version\":3,\"store\":{\"player\":{\"gold\":{\"type\":\"int\"},\"note\":{\"type\":\"string\",\"max_bytes\":8},"
		"\"flags\":{\"type\":\"bitset\",\"max_bytes\":2},\"cfg\":{\"type\":\"json\",\"max_bytes\":40}},\"world\":{\"season\":{\"type\":\"int\"}}},"
		"\"store_convert\":[{\"from\":1,\"area\":\"player\",\"rename\":{\"coins\":\"gold\"},\"drop\":[\"old\"]},{\"from\":2,\"area\":\"player\",\"rename\":{\"gold2\":\"gold\"}}]"), m, error), "manifest parses");
	check(m.store.version == 3 && m.store.keys[0].size() == 4 && m.store.keys[2].size() == 1 && m.store.keys[1].empty(), "declaration");
	check(m.store.Find(StoreArea::Player, "note")->maxBytes == 8 && m.store.Find(StoreArea::Player, "gold")->maxBytes == 8, "sizes and defaults");
	Manifest none;
	check(ParseManifest(manifest(""), none, error) && none.store.Empty() && none.store.version == 1, "no store");

	Manifest bad;
	check(!ParseManifest(manifest(",\"store\":{\"player\":{\"x\":{\"type\":\"float\"}}}"), bad, error), "unknown type");
	check(!ParseManifest(manifest(",\"store\":{\"guild\":{}}"), bad, error), "unknown area");
	check(!ParseManifest(manifest(",\"store\":{\"player\":{\"X\":{\"type\":\"int\"}}}"), bad, error), "bad key name");
	check(!ParseManifest(manifest(",\"store\":{\"player\":{\"a\":{\"type\":\"json\",\"max_bytes\":65536},\"b\":{\"type\":\"json\",\"max_bytes\":65536},\"c\":{\"type\":\"json\",\"max_bytes\":65536},\"d\":{\"type\":\"json\",\"max_bytes\":65536},\"e\":{\"type\":\"json\",\"max_bytes\":1}}}"), bad, error), "declared sizes above the limit");
	check(!ParseManifest(manifest(",\"store_convert\":[{\"from\":1,\"area\":\"player\"}]"), bad, error), "a step needs a higher store_version");
	check(!ParseManifest(manifest(",\"store_version\":2,\"store_convert\":[{\"from\":1,\"area\":\"player\"},{\"from\":1,\"area\":\"player\"}]"), bad, error), "one step per version and area");

	// value checks
	StoreKeyDecl i{"n", StoreType::Int, 8}, s{"s", StoreType::String, 4}, b{"b", StoreType::Bitset, 2}, j{"j", StoreType::Json, 10};
	check(CheckStoreValue(i, "-12").empty() && CheckStoreValue(i, "9007199254740992").empty(), "int fits");
	check(!CheckStoreValue(i, "9007199254740993").empty() && !CheckStoreValue(i, "01").empty() && !CheckStoreValue(i, "").empty() && !CheckStoreValue(i, "1.5").empty() && !CheckStoreValue(i, "-0").empty(), "int refused");
	check(CheckStoreValue(s, "abcd").empty() && !CheckStoreValue(s, "abcde").empty() && !CheckStoreValue(s, std::string("a\0b", 3)).empty() && !CheckStoreValue(s, "\xff").empty(), "string");
	check(CheckStoreValue(b, std::string(2, '\xff')).empty() && !CheckStoreValue(b, std::string(3, 'x')).empty(), "bitset");
	check(CheckStoreValue(j, "{\"a\":1}").empty() && !CheckStoreValue(j, "{\"a\":").empty() && !CheckStoreValue(j, "{\"a\":1,\"b\":2}").empty(), "json");
	std::string bits;
	bool on = true;
	check(StoreSetBit(b, bits, 9, true) && bits.size() == 2 && StoreGetBit(b, bits, 9, on) && on && StoreGetBit(b, bits, 8, on) && !on, "set and get a bit");
	check(StoreSetBit(b, bits, 9, false) && StoreGetBit(b, bits, 9, on) && !on && !StoreSetBit(b, bits, 16, true) && !StoreGetBit(b, bits, 16, on), "bit range");

	// conversion
	std::string key = "coins";
	check(m.store.Convert(StoreArea::Player, 1, key) && key == "gold", "rename");
	key = "gold2";
	check(m.store.Convert(StoreArea::Player, 1, key) && key == "gold", "rename of a later step");
	key = "old";
	check(!m.store.Convert(StoreArea::Player, 1, key), "drop");
	key = "coins";
	check(m.store.Convert(StoreArea::Player, 3, key) && key == "coins", "current rows are not converted");
	key = "coins";
	check(m.store.Convert(StoreArea::World, 1, key) && key == "coins", "a step belongs to its area");

	// catalog: only areas with their right
	StoreCatalog catalog;
	catalog.Add("shop", m.store, {"store.player"});
	check(catalog.Find("shop") && catalog.Find("shop")->Declares(StoreArea::Player) && !catalog.Find("shop")->Declares(StoreArea::World), "area without right is not declared");
	StoreCatalog none2;
	none2.Add("shop", m.store, {});
	check(none2.Empty(), "no right, no store");

	// the values of one owner
	StoreSet set(catalog, StoreArea::Player);
	StoreChange change;
	check(set.Set("shop", "gold", "50", &change).empty() && !change.removed && change.row.version == 3, "set");
	std::string value;
	check(set.Get("shop", "gold", value) && value == "50", "get");
	check(!set.Set("shop", "gold", "x").empty() && !set.Set("shop", "nothing", "1").empty() && !set.Set("other", "gold", "1").empty() && !set.Set("shop", "note", "123456789").empty(), "refused");
	check(set.Get("shop", "gold", value) && value == "50", "a refused value changes nothing");
	set.TakeChanges();
	check(set.Set("shop", "gold", "50", &change).empty() && set.TakeChanges().empty(), "the same value again writes nothing");
	check(set.Clear("shop", "note").empty() && set.TakeChanges().empty(), "clearing a key that holds nothing writes nothing");
	check(set.Set("shop", "gold", "51").empty() && set.TakeChanges().size() == 1 && set.Set("shop", "gold", "50").empty(), "a different value is a change");
	StoreSet worldSet(catalog, StoreArea::World);
	check(!worldSet.Set("shop", "season", "1").empty(), "the world area is not granted");
	check(set.Dirty() && set.TakeChanges().size() == 1 && !set.Dirty(), "changes are taken once");
	check(set.Clear("shop", "gold", &change).empty() && change.removed && !set.Get("shop", "gold", value), "clear");

	// total limit of one addon in one area
	Manifest big;
	check(ParseManifest(manifest(",\"store\":{\"player\":{\"a\":{\"type\":\"json\",\"max_bytes\":65536},\"b\":{\"type\":\"json\",\"max_bytes\":65536},\"c\":{\"type\":\"json\",\"max_bytes\":65536},\"d\":{\"type\":\"json\",\"max_bytes\":65536}}}"), big, error), "four large keys fit the declared sum (the limit is also the sum of the declarations)");
	StoreCatalog bigCatalog;
	bigCatalog.Add("shop", big.store, {"store.player"});
	StoreSet bigSet(bigCatalog, StoreArea::Player);
	std::string text = "\"" + std::string(65000, 'x') + "\"";
	check(bigSet.Set("shop", "a", text).empty() && bigSet.Set("shop", "b", text).empty() && bigSet.Set("shop", "c", text).empty() && bigSet.Set("shop", "d", text).empty(), "within the limit");
	check(bigSet.Set("shop", "d", text).empty(), "a replaced value is not counted twice");

	// load: conversion, hidden rows
	StoreSet loaded(catalog, StoreArea::Player);
	std::vector<StoreRow> rows = {row("coins", "7", 1), row("old", "1", 1), row("gold", "9", 2), row("note", "hi", 3), row("flags", "x", 4), row("zzz", "1", 3), row("cfg", "{", 3)};
	StoreRow foreign = row("gold", "1", 3);
	foreign.addon = "gone";
	rows.push_back(foreign);
	const unsigned skipped = loaded.Load(rows);
	check(loaded.Get("shop", "gold", value) && value == "7", "the first converted row wins");
	check(loaded.Get("shop", "note", value) && value == "hi", "current row kept");
	check(!loaded.Get("shop", "flags", value) && !loaded.Get("shop", "zzz", value) && !loaded.Get("shop", "cfg", value), "newer version, undeclared and broken rows are hidden");
	check(skipped == 4, "hidden rows are counted");
	const std::vector<StoreChange> written = loaded.TakeChanges();
	bool deletedOld = false, wroteGold = false;
	for (const StoreChange& c : written)
	{
		if (c.removed && c.row.key == "old" && c.row.version == 1)
			deletedOld = true;
		if (!c.removed && c.row.key == "gold" && c.row.version == 3)
			wroteGold = true;
	}
	check(deletedOld && wroteGold, "conversion writes the new row and deletes the old one");
	loaded.Load({row("gold", "5", 3), row("coins", "7", 1)});
	check(loaded.Get("shop", "gold", value) && value == "5", "a stored row beats a converted one");

	// remote change (world area)
	StoreCatalog worldCatalog;
	worldCatalog.Add("shop", m.store, {"store.world"});
	StoreSet remote(worldCatalog, StoreArea::World);
	StoreChange incoming;
	incoming.row = row("season", "4", 3);
	check(remote.Apply(incoming) && remote.Get("shop", "season", value) && value == "4" && !remote.Dirty(), "apply");
	incoming.row.version = 2;
	check(!remote.Apply(incoming), "apply refuses another schema version");
	incoming.row = row("season", "", 3);
	incoming.removed = true;
	check(remote.Apply(incoming) && !remote.Get("shop", "season", value), "apply a removal");

	// a refused change is dropped and the stored value applied; a newer unwritten value is known
	StoreSet answered(worldCatalog, StoreArea::World);
	check(answered.Set("shop", "season", "9").empty() && answered.HasChange("shop", "season"), "an unwritten change is known");
	answered.TakeChanges();
	StoreChange back;
	back.row = row("season", "", 3);
	back.removed = true;
	check(!answered.HasChange("shop", "season") && answered.Apply(back) && !answered.Get("shop", "season", value), "a refused value is dropped");
	back.row = row("season", "4", 3);
	back.removed = false;
	check(answered.Apply(back) && answered.Get("shop", "season", value) && value == "4", "the stored value follows");

	// changes the database refused wait for a write that takes them
	PendingWrites pending(2);
	StoreChange a, b2, c;
	a.row = row("gold", "1", 3);
	b2.row = row("gold", "2", 3);
	c.row = row("coins", "7", 3);
	check(pending.Keep(0, 5, a) && pending.Keep(0, 5, b2) && pending.Size() == 1 && pending.Of(0, 5)[0].row.value == "2", "the latest change per key waits");
	check(pending.Keep(1, 9, c) && !pending.Keep(1, 9, a) && pending.Keep(0, 5, a), "the limit refuses new keys only");
	check(pending.Retry([](int, uint32_t, const StoreChange&) { return false; }) == 2, "a refused write keeps everything");
	pending.Done(0, 5, "shop", "gold");
	check(pending.Size() == 1 && pending.Of(0, 5).empty(), "a later successful write replaces the waiting one");
	check(pending.Retry([](int area, uint32_t owner, const StoreChange& change) { return area == 1 && owner == 9 && change.row.value == "7"; }) == 0, "the retry writes it");
	pending.Keep(0, 5, a);
	pending.Drop(0, 5);
	check(pending.Size() == 0 && pending.Bytes() == 0, "a deleted owner takes its changes along");

	PendingWrites small(100, 20);
	StoreChange wide;
	wide.row = row("gold", std::string(30, '1'), 3);
	check(!small.Keep(0, 1, wide) && small.Keep(0, 1, a) && !small.Keep(0, 1, wide) && small.Of(0, 1)[0].row.value == "1", "the byte limit refuses, also a larger replacement");
	PendingWrites round;
	for (uint32_t owner = 1; owner <= 20; ++owner)
		round.Keep(0, owner, a);
	auto onlyFirstBad = [](int, uint32_t owner, const StoreChange&) { return owner > 6; };	// six keys the database never takes
	round.Retry(onlyFirstBad);
	check(round.Retry(onlyFirstBad) == 6, "refused keys do not hold back the ones behind them");

	std::printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures ? 1 : 0;
}
