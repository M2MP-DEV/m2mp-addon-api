// SPDX-License-Identifier: MIT
#pragma once

// Reader for M2PK packages (`<id>-<version>.m2addon`), the format of tools/m2pk.py (docs/package-format.md). It checks
// the signature against a set of trusted keys, then the table of contents, then the hash of every file it unpacks.
//
// The shape follows the M2PK reader of the platform this project comes from (class with open/find/read/entries,
// setDecompressor, key ids as hex, one error text), so a host can switch between the two. Additions: opening from a
// buffer, an error code next to the text, size limits, the layout rule of addon packages, and zstd built in.
//
// Built with M2MP_ADDON_WITH_PACKAGE (needs libsodium); M2MP_ADDON_WITH_ZSTD adds libzstd for codec 1. Without the
// first macro every open fails with PackageError::Unavailable. Nothing here throws. A package is read completely into
// memory (at most kMaxPackageBytes) so the file cannot change behind the reader after the signature check.

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace m2mp::addon::pack
{
	enum Codec : uint8_t { CODEC_RAW = 0, CODEC_ZSTD = 1 };

	enum class PackageError
	{
		Ok,
		Io,              // the file cannot be read
		Unavailable,     // built without libsodium
		TooLarge,        // package, table of contents, file, entry count or the sum of all files over a limit
		Truncated,       // shorter than its header says, or bytes left over
		BadMagic,        // not an M2PK v1 file
		BadHeader,       // fields of the header out of range or unsupported (table codec, flags)
		Unsigned,        // the package has no signature and unsigned packages are not allowed
		UnknownKey,      // signed by a key that is not trusted
		BadSignature,    // the signature does not match the header
		TocHash,         // the table of contents does not match the hash in the signed header
		BadToc,          // the table of contents is malformed
		BadPath,         // path traversal, absolute path, empty part, backslash, control byte, upper case
		DuplicatePath,   // two entries with the same path
		WrongPrefix,     // a path outside addon/<id>/, or addon/<id>/addon.json is missing
		BadSize,         // declared sizes do not fit (offsets, stored, raw, ratio), or the data does not match them
		ContentHash,     // the file does not match its hash
		Decompress,      // no decompressor for the codec, or it refused the data
		Unsupported,     // encrypted entry or dictionary
		NotFound         // no entry of that path
	};
	const char* errorName(PackageError code);   // "bad_signature", ... stable for logs and tests

	// Limits (docs/package-format.md).
	constexpr uint64_t kMaxPackageBytes = 64ull * 1024 * 1024;   // as tools/check.py
	constexpr uint64_t kMaxFileBytes = 16ull * 1024 * 1024;      // unpacked size of one file, as tools/check.py
	constexpr uint64_t kMaxTotalBytes = 256ull * 1024 * 1024;    // sum of the unpacked sizes of all files
	constexpr uint32_t kMaxEntries = 16384;
	constexpr uint64_t kMaxTocBytes = 8ull * 1024 * 1024;
	constexpr uint64_t kRatioFreeBytes = 64ull * 1024;           // files up to this size are exempt from the ratio rule
	constexpr uint64_t kMaxRatio = 1024;                         // unpacked size over 1024 times the stored size is refused

	struct Entry
	{
		std::string path;   // normalised: lower case, '/' separators
		uint64_t pathHash = 0;
		uint64_t offset = 0, stored = 0, raw = 0;
		uint8_t codec = 0, crypt = 0;
		uint8_t contentHash[32] = {};
	};

	// Trusted Ed25519 public keys: key id (8 bytes BLAKE2b of the key, as hex) -> 32-byte key. Separate sets for separate
	// purposes (a marketplace, local development) are the host's choice.
	using TrustedKeys = std::map<std::string, std::vector<uint8_t>>;
	// 64 hex digits per element; bad elements are skipped.
	TrustedKeys trustedFromHex(const std::vector<std::string>& publicHex);
	// The key files of tools/m2pk.py: one key (64 hex) per line, '#' starts a comment. Bad lines are skipped.
	TrustedKeys trustedFromText(const std::string& text);

	std::string normalisePath(std::string_view p);   // lower case (ASCII), '\' to '/', no leading '/'
	uint64_t pathHash(std::string_view normalised);   // BLAKE2b-64, little endian (a placeholder of the format)

	class Reader
	{
	public:
		using Decompressor = std::function<bool(uint8_t codec, const std::vector<uint8_t>& in, size_t rawSize, std::vector<uint8_t>& out)>;

		// Not an addon yet: set before open. Not empty: every path must start with "addon/<id>/" and
		// "addon/<id>/addon.json" must exist.
		void setAddonId(std::string id) { m_addonId = std::move(id); }
		// Replaces the built-in zstd (or supplies one when built without libzstd).
		void setDecompressor(Decompressor d) { m_decompress = std::move(d); }

		// false + error()/errorCode(). Order of checks: size, magic, header, signature, table hash, table, paths.
		bool open(const std::string& file, const TrustedKeys& trusted, bool allowUnsigned = false);
		bool openBuffer(std::vector<uint8_t> data, const TrustedKeys& trusted, bool allowUnsigned = false);
		const std::string& error() const { return m_error; }
		PackageError errorCode() const { return m_code; }

		bool isOpen() const { return m_open; }
		bool isSigned() const { return m_signed; }
		const std::string& keyId() const { return m_keyId; }
		const std::vector<Entry>& entries() const { return m_entries; }
		const Entry* find(std::string_view path) const;

		// Unpacks one file and checks size and hash; false + error() on any mismatch, out is empty then.
		bool read(const Entry& e, std::vector<uint8_t>& out);
		bool read(std::string_view path, std::vector<uint8_t>& out);
		// Reads every file once.
		bool verifyAll();

	private:
		bool fail(PackageError code, std::string why);

		std::vector<uint8_t> m_data;
		std::vector<Entry> m_entries;
		std::multimap<uint64_t, size_t> m_byHash;
		std::string m_addonId, m_keyId, m_error;
		PackageError m_code = PackageError::Ok;
		Decompressor m_decompress;
		bool m_open = false, m_signed = false;
	};

	// Whether this build can read packages (M2MP_ADDON_WITH_PACKAGE) and unpack zstd (M2MP_ADDON_WITH_ZSTD).
	bool available();
	bool zstdAvailable();
}
