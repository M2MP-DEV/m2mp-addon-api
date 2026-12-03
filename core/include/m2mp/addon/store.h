// SPDX-License-Identifier: MIT
#pragma once

// The addon data store (docs/store.md): the values an addon keeps, in three areas (player, account, world), declared in the
// manifest field "store" with a type and a size for every key. This file holds what does not depend on the host: the
// declaration, the checks of a value, the conversion of old rows and the values of one owner in memory. The host
// loads and saves the rows (its own database, its own packets) and calls these functions.
//
// A value is kept as text or bytes, whatever the type:
//   int     decimal text of a whole number in -2^53 .. 2^53 (every such number is exact as a Lua 5.0 number)
//   string  UTF-8 text without NUL bytes, at most max_bytes
//   bitset  raw bytes, at most max_bytes; bit n is bit (n % 8) of byte (n / 8)
//   json    one JSON value as text, at most max_bytes
// Nothing here trusts a caller: a value is checked against the declaration on every Set, and the rows a database hands over
// are checked again on Load.

#include <functional>
#include <tuple>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace m2mp::addon
{
	enum class StoreArea { Player = 0, Account = 1, World = 2 };
	enum class StoreType { Int, String, Bitset, Json };

	enum
	{
		STORE_AREAS = 3,
		STORE_MAX_KEYS = 64,                // per area and addon (the manifest schema says the same)
		STORE_MAX_VALUE_BYTES = 65536,      // the largest max_bytes a key can declare
		STORE_MAX_BYTES_PER_ADDON = 262144  // all values of one addon in one area for one owner; also the sum of the declared max_bytes
	};

	const char* StoreAreaName(StoreArea area);
	bool ParseStoreArea(const std::string& name, StoreArea& out);
	// "store.player", "store.account", "store.world": the right an area needs
	std::string StoreRight(StoreArea area);
	const char* StoreTypeName(StoreType type);
	// max_bytes of a key that declares none: int 8, string 255, bitset 256, json 1024
	unsigned StoreDefaultMaxBytes(StoreType type);

	struct StoreKeyDecl
	{
		std::string name;
		StoreType type = StoreType::Int;
		unsigned maxBytes = 8;
	};

	// How the keys of an older schema version become the keys of the next one: one step turns version `from` into `from + 1`.
	// A key named in `rename` gets the new name, a key named in `drop` is deleted; every other key stays as it is.
	struct StoreConvertStep
	{
		int from = 1;
		StoreArea area = StoreArea::Player;
		std::vector<std::pair<std::string, std::string> > rename;   // old name, new name
		std::vector<std::string> drop;
	};

	// The manifest's "store", "store_version" and "store_convert".
	struct StoreDecl
	{
		int version = 1;                      // the schema version of the declared keys, at least 1
		std::vector<StoreKeyDecl> keys[STORE_AREAS];
		std::vector<StoreConvertStep> steps;

		bool Empty() const;
		bool Declares(StoreArea area) const { return !keys[static_cast<int>(area)].empty(); }
		const StoreKeyDecl* Find(StoreArea area, const std::string& key) const;
		// The key a row of schema version `from` has in the current version: false when the conversion deletes it.
		bool Convert(StoreArea area, int from, std::string& key) const;
	};

	// "" when the value fits the declaration, else the reason.
	std::string CheckStoreValue(const StoreKeyDecl& decl, const std::string& value);
	// The text of a whole number, or false when it is outside -2^53 .. 2^53.
	bool StoreIntToText(int64_t number, std::string& out);
	bool StoreTextToInt(const std::string& text, int64_t& out);
	// A bit of a bitset value: false when the bit is outside max_bytes * 8 (reading a bit past the end of the value gives 0).
	bool StoreGetBit(const StoreKeyDecl& decl, const std::string& value, unsigned bit, bool& out);
	bool StoreSetBit(const StoreKeyDecl& decl, std::string& value, unsigned bit, bool on);

	// One stored value of an owner (a row of the database).
	struct StoreRow
	{
		std::string addon;
		std::string key;
		std::string value;
		int version = 1;   // the schema version the value was written under
	};

	// A change the host has to write: a row to store, or the row (addon, key) to delete.
	struct StoreChange
	{
		StoreRow row;
		bool removed = false;
	};

	// The declarations of the addons that are loaded, reduced to the areas whose right the addon was granted.
	class StoreCatalog
	{
	public:
		// `rights` are the approved permissions of the addon. An area without its right is not declared here.
		void Add(const std::string& addon, const StoreDecl& decl, const std::vector<std::string>& rights);
		void Clear() { m_decls.clear(); }
		const StoreDecl* Find(const std::string& addon) const;
		bool Empty() const { return m_decls.empty(); }
	private:
		std::map<std::string, StoreDecl> m_decls;
	};

	// The values of one owner (a character, an account) or of the world, for one area and all addons.
	// The writing side of the store: changes the database refused, the latest one per owner and key, until a write takes them.
	class PendingWrites
	{
	public:
		explicit PendingWrites(size_t limit = 10000, size_t byteLimit = 16u * 1024 * 1024) : m_limit(limit), m_byteLimit(byteLimit) {}
		// False when the change cannot be kept: too many keys or too many bytes wait. The caller must not treat it as stored.
		bool Keep(int area, uint32_t owner, const StoreChange& change);
		// A later write of the key reached the database: an older waiting change is obsolete.
		void Done(int area, uint32_t owner, const std::string& addon, const std::string& key);
		void Drop(int area, uint32_t owner);
		std::vector<StoreChange> Of(int area, uint32_t owner) const;
		// Writes what waits, going round: a refused key does not hold back the others. Gives up for this call after a few
		// refusals in a row (the database is away) and goes on behind them the next time. Returns how many still wait.
		size_t Retry(const std::function<bool(int area, uint32_t owner, const StoreChange&)>& write);
		size_t Size() const { return m_changes.size(); }
		size_t Bytes() const { return m_bytes; }

	private:
		typedef std::tuple<int, uint32_t, std::string, std::string> Key;
		static size_t Cost(const StoreChange& change);
		void Erase(std::map<Key, StoreChange>::iterator it);
		size_t m_limit, m_byteLimit, m_bytes = 0;
		std::map<Key, StoreChange> m_changes;
		Key m_cursor;
	};

	class StoreSet
	{
	public:
		StoreSet(const StoreCatalog& catalog, StoreArea area) : m_catalog(&catalog), m_area(area) {}

		// Replaces everything held by the rows of the database. Rows of an addon that is not loaded or of an undeclared key
		// are left out (and stay in the database untouched), rows of a newer schema version than the addon declares too.
		// Rows of an older version are converted; what the conversion changed is marked as a change to write
		// (see TakeChanges). Returns the number of rows left out.
		unsigned Load(const std::vector<StoreRow>& rows);

		bool Get(const std::string& addon, const std::string& key, std::string& value) const;
		// "" and the change to write, or the reason the value was refused (unknown key, wrong type, too large). The value the key
		// holds already, and clearing a key that holds nothing, are accepted without a change (nothing to write, nothing to send).
		std::string Set(const std::string& addon, const std::string& key, const std::string& value, StoreChange* change = nullptr);
		// Deletes the key (reading it gives the default again). "" when the key is declared.
		std::string Clear(const std::string& addon, const std::string& key, StoreChange* change = nullptr);
		// A change that came from the database (the world area): replaces the value, nothing to write back. Checked like Load.
		bool Apply(const StoreChange& change);

		// The changes since the last call (set, cleared, converted), in order; the host writes them.
		std::vector<StoreChange> TakeChanges();
		bool Dirty() const { return !m_changes.empty(); }
		// true while a change of the key waits for TakeChanges
		bool HasChange(const std::string& addon, const std::string& key) const;
		size_t Size() const { return m_values.size(); }
		// Every value held (addon, key, value), for tests and for the host's status.
		std::vector<StoreRow> Rows() const;

	private:
		typedef std::pair<std::string, std::string> Key;
		void Note(const StoreChange& change);
		const StoreCatalog* m_catalog;
		StoreArea m_area;
		std::map<Key, std::string> m_values;
		std::vector<StoreChange> m_changes;
	};
}
