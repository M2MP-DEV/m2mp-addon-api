// SPDX-License-Identifier: MIT
// M2PK reader. Format: tools/m2pk.py and docs/package-format.md. All integers are little endian.
//   header (64 B at 0): "M2PK", u16 version (1), u16 flags (low byte: table codec, 0 only), u64 toc_offset, u64 toc_size,
//                       u64 toc_raw_size, 32 B BLAKE2b-256 of the table
//   table (uncompressed): u32 count, then per entry u16 path_len, path, 70 B entry
//   entry: u64 path_hash, u64 offset, u64 stored, u64 raw, u8 codec, u16 dict, u8 crypt, u16 key, 32 B content hash
//   signature block (80 B, right after the table, end of file): 8 B key id, u8 alg, 7 B pad, 64 B signature
#include <m2mp/addon/package.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#ifdef M2MP_ADDON_WITH_PACKAGE
#include <sodium.h>
#ifdef M2MP_ADDON_WITH_ZSTD
#include <zstd.h>
#endif
#endif

namespace m2mp::addon::pack
{
	const char* errorName(PackageError code)
	{
		switch (code)
		{
		case PackageError::Ok: return "ok";
		case PackageError::Io: return "io";
		case PackageError::Unavailable: return "unavailable";
		case PackageError::TooLarge: return "too_large";
		case PackageError::Truncated: return "truncated";
		case PackageError::BadMagic: return "bad_magic";
		case PackageError::BadHeader: return "bad_header";
		case PackageError::Unsigned: return "unsigned";
		case PackageError::UnknownKey: return "unknown_key";
		case PackageError::BadSignature: return "bad_signature";
		case PackageError::TocHash: return "toc_hash";
		case PackageError::BadToc: return "bad_toc";
		case PackageError::BadPath: return "bad_path";
		case PackageError::DuplicatePath: return "duplicate_path";
		case PackageError::WrongPrefix: return "wrong_prefix";
		case PackageError::BadSize: return "bad_size";
		case PackageError::ContentHash: return "content_hash";
		case PackageError::Decompress: return "decompress";
		case PackageError::Unsupported: return "unsupported";
		case PackageError::NotFound: return "not_found";
		}
		return "unknown";
	}

	bool Reader::fail(PackageError code, std::string why)
	{
		m_code = code;
		m_error = std::move(why);
		return false;
	}

	std::string normalisePath(std::string_view p)
	{
		std::string s(p);
		for (char& c : s)
		{
			if (c == '\\') c = '/';
			else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');   // ASCII only
		}
		const size_t start = s.find_first_not_of('/');
		return start == std::string::npos ? std::string() : s.substr(start);
	}

	TrustedKeys trustedFromText(const std::string& text)
	{
		std::vector<std::string> keys;
		size_t pos = 0;
		while (pos <= text.size())
		{
			size_t end = text.find('\n', pos);
			if (end == std::string::npos) end = text.size();
			std::string line = text.substr(pos, end - pos);
			pos = end + 1;
			const size_t hash = line.find('#');
			if (hash != std::string::npos) line.resize(hash);
			const size_t a = line.find_first_not_of(" \t\r");
			if (a == std::string::npos) continue;
			const size_t b = line.find_last_not_of(" \t\r");
			keys.push_back(line.substr(a, b - a + 1));
		}
		return trustedFromHex(keys);
	}

	const Entry* Reader::find(std::string_view path) const
	{
		const std::string p = normalisePath(path);
		auto range = m_byHash.equal_range(pathHash(p));
		for (auto it = range.first; it != range.second; ++it)
			if (m_entries[it->second].path == p) return &m_entries[it->second];   // full path: no silent collisions
		return nullptr;
	}

	bool Reader::read(std::string_view path, std::vector<uint8_t>& out)
	{
		out.clear();
		const Entry* e = find(path);
		if (!e) return fail(PackageError::NotFound, "no entry " + std::string(path));
		return read(*e, out);
	}

	bool Reader::verifyAll()
	{
		if (!m_open) return fail(PackageError::NotFound, "package is not open");
		std::vector<uint8_t> tmp;
		for (const Entry& e : m_entries)
			if (!read(e, tmp)) return false;
		return true;
	}

	bool Reader::open(const std::string& file, const TrustedKeys& trusted, bool allowUnsigned)
	{
		std::FILE* f = std::fopen(file.c_str(), "rb");
		if (!f)
		{
			m_open = false;
			return fail(PackageError::Io, "cannot open " + file);
		}
		std::vector<uint8_t> data;
		uint8_t buf[65536];
		size_t n;
		bool tooLarge = false;
		while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
		{
			data.insert(data.end(), buf, buf + n);
			if (data.size() > kMaxPackageBytes) { tooLarge = true; break; }
		}
		const bool bad = std::ferror(f) != 0;
		std::fclose(f);
		if (tooLarge) { m_open = false; return fail(PackageError::TooLarge, "package is larger than the limit"); }
		if (bad) { m_open = false; return fail(PackageError::Io, "cannot read " + file); }
		return openBuffer(std::move(data), trusted, allowUnsigned);
	}

#ifndef M2MP_ADDON_WITH_PACKAGE
	bool available() { return false; }
	bool zstdAvailable() { return false; }
	TrustedKeys trustedFromHex(const std::vector<std::string>&) { return {}; }
	uint64_t pathHash(std::string_view) { return 0; }
	bool Reader::openBuffer(std::vector<uint8_t>, const TrustedKeys&, bool)
	{
		m_open = false;
		return fail(PackageError::Unavailable, "built without M2MP_ADDON_WITH_PACKAGE (libsodium)");
	}
	bool Reader::read(const Entry&, std::vector<uint8_t>& out)
	{
		out.clear();
		return fail(PackageError::Unavailable, "built without M2MP_ADDON_WITH_PACKAGE (libsodium)");
	}
#else
	bool available() { return true; }
#ifdef M2MP_ADDON_WITH_ZSTD
	bool zstdAvailable() { return true; }
#else
	bool zstdAvailable() { return false; }
#endif

	namespace
	{
		constexpr size_t HDR_SIZE = 64, SIG_SIZE = 80, ENT_SIZE = 70;
		constexpr uint8_t ALG_UNSIGNED = 0, ALG_ED25519 = 1;
		const char SIG_PREFIX[] = "m2mp-pack-v2\n";   // the format identifier, a fixed byte string of the format

		template <class T> T le(const uint8_t* p)
		{
			T v = 0;
			for (size_t i = 0; i < sizeof(T); ++i) v |= static_cast<T>(static_cast<T>(p[i]) << (8 * i));
			return v;
		}

		bool initSodium()
		{
			static const bool ok = sodium_init() >= 0;
			return ok;
		}

		std::string hex(const uint8_t* p, size_t n)
		{
			std::string s(n * 2 + 1, '\0');
			sodium_bin2hex(&s[0], s.size(), p, n);
			s.resize(n * 2);
			return s;
		}

		// Relative, '/' separated, no empty, "." or ".." part, no backslash, colon or control byte, no upper case.
		bool pathOk(const std::string& p)
		{
			if (p.empty() || p.size() > 1024 || p[0] == '/' || p.back() == '/') return false;
			size_t start = 0;
			for (size_t i = 0; i <= p.size(); ++i)
			{
				if (i == p.size() || p[i] == '/')
				{
					const size_t len = i - start;
					if (len == 0) return false;
					if (len == 1 && p[start] == '.') return false;
					if (len == 2 && p[start] == '.' && p[start + 1] == '.') return false;
					start = i + 1;
					continue;
				}
				const unsigned char c = static_cast<unsigned char>(p[i]);
				if (c < 0x20 || c == 0x7f || c == '\\' || c == ':' || (c >= 'A' && c <= 'Z')) return false;
			}
			return true;
		}
	}

	TrustedKeys trustedFromHex(const std::vector<std::string>& publicHex)
	{
		TrustedKeys t;
		if (!initSodium()) return t;
		for (const std::string& h : publicHex)
		{
			std::vector<uint8_t> pk(crypto_sign_PUBLICKEYBYTES);
			size_t len = 0;
			if (sodium_hex2bin(pk.data(), pk.size(), h.data(), h.size(), " \r\n\t", &len, nullptr) != 0 || len != pk.size())
				continue;
			uint8_t id[8];
			crypto_generichash(id, sizeof(id), pk.data(), pk.size(), nullptr, 0);
			t[hex(id, sizeof(id))] = pk;
		}
		return t;
	}

	uint64_t pathHash(std::string_view normalised)
	{
		uint8_t h[8];
		crypto_generichash(h, sizeof(h), reinterpret_cast<const uint8_t*>(normalised.data()), normalised.size(), nullptr, 0);
		return le<uint64_t>(h);
	}

	bool Reader::openBuffer(std::vector<uint8_t> data, const TrustedKeys& trusted, bool allowUnsigned)
	{
		m_open = false;
		m_signed = false;
		m_keyId.clear();
		m_entries.clear();
		m_byHash.clear();
		m_data.clear();
		m_code = PackageError::Ok;
		m_error.clear();
		if (!initSodium()) return fail(PackageError::Unavailable, "libsodium init failed");
		if (data.size() > kMaxPackageBytes) return fail(PackageError::TooLarge, "package is larger than the limit");
		if (data.size() < HDR_SIZE + SIG_SIZE) return fail(PackageError::Truncated, "shorter than header and signature block");
		const uint8_t* hdr = data.data();
		if (std::memcmp(hdr, "M2PK", 4) != 0 || le<uint16_t>(hdr + 4) != 1) return fail(PackageError::BadMagic, "not an M2PK v1 file");
		const uint16_t flags = le<uint16_t>(hdr + 6);
		const uint64_t tocOff = le<uint64_t>(hdr + 8), tocSize = le<uint64_t>(hdr + 16), tocRaw = le<uint64_t>(hdr + 24);
		const uint8_t* tocHash = hdr + 32;
		if ((flags & 0xff) != CODEC_RAW || tocSize != tocRaw) return fail(PackageError::BadHeader, "unsupported TOC (compressed or sizes differ)");
		if (tocSize > kMaxTocBytes) return fail(PackageError::TooLarge, "table of contents over the limit");
		if (tocOff < HDR_SIZE || tocOff > data.size() || tocSize > data.size() - tocOff || data.size() - tocOff - tocSize < SIG_SIZE)
			return fail(PackageError::Truncated, "table of contents outside the file");
		if (data.size() - tocOff - tocSize != SIG_SIZE) return fail(PackageError::Truncated, "bytes after the signature block");

		// signature first: nothing of the table is trusted before it
		const uint8_t* sig = data.data() + tocOff + tocSize;
		const std::string keyId = hex(sig, 8);
		const uint8_t alg = sig[8];
		if (alg == ALG_UNSIGNED)
		{
			if (!allowUnsigned) return fail(PackageError::Unsigned, "pack is not signed");
		}
		else if (alg == ALG_ED25519)
		{
			auto it = trusted.find(keyId);
			if (it == trusted.end() || it->second.size() != crypto_sign_PUBLICKEYBYTES)
				return fail(PackageError::UnknownKey, "signed by an unknown key " + keyId);
			std::vector<uint8_t> msg(SIG_PREFIX, SIG_PREFIX + sizeof(SIG_PREFIX) - 1);
			msg.insert(msg.end(), hdr, hdr + HDR_SIZE);
			if (crypto_sign_verify_detached(sig + 16, msg.data(), msg.size(), it->second.data()) != 0)
				return fail(PackageError::BadSignature, "BAD SIGNATURE");
		}
		else
			return fail(PackageError::BadHeader, "unknown signature algorithm");

		const uint8_t* toc = data.data() + tocOff;
		uint8_t h[32];
		crypto_generichash(h, sizeof(h), toc, static_cast<size_t>(tocSize), nullptr, 0);
		if (sodium_memcmp(h, tocHash, 32) != 0) return fail(PackageError::TocHash, "TOC hash mismatch");

		if (tocSize < 4) return fail(PackageError::BadToc, "TOC too short");
		const uint32_t n = le<uint32_t>(toc);
		if (n > kMaxEntries) return fail(PackageError::TooLarge, "too many entries");
		std::vector<Entry> entries;
		entries.reserve(n);
		uint64_t pos = 4, total = 0;
		const std::string prefix = "addon/" + m_addonId + "/";
		for (uint32_t i = 0; i < n; ++i)
		{
			if (tocSize - pos < 2) return fail(PackageError::BadToc, "TOC damaged");
			const uint16_t len = le<uint16_t>(toc + pos);
			pos += 2;
			if (tocSize - pos < uint64_t(len) + ENT_SIZE) return fail(PackageError::BadToc, "TOC damaged");
			Entry e;
			e.path.assign(reinterpret_cast<const char*>(toc + pos), len);
			pos += len;
			const uint8_t* p = toc + pos;
			pos += ENT_SIZE;
			e.pathHash = le<uint64_t>(p);
			e.offset = le<uint64_t>(p + 8);
			e.stored = le<uint64_t>(p + 16);
			e.raw = le<uint64_t>(p + 24);
			e.codec = p[32];
			e.crypt = p[35];
			const uint16_t dict = le<uint16_t>(p + 33), keyIndex = le<uint16_t>(p + 36);
			std::memcpy(e.contentHash, p + 38, 32);

			if (!pathOk(e.path)) return fail(PackageError::BadPath, "unsafe path in the TOC: " + e.path);
			if (e.pathHash != pathHash(e.path)) return fail(PackageError::BadToc, "path hash mismatch for " + e.path);
			if (e.crypt || dict || keyIndex) return fail(PackageError::Unsupported, "encrypted or dictionary entry: " + e.path);
			if (!m_addonId.empty() && e.path.compare(0, prefix.size(), prefix) != 0)
				return fail(PackageError::WrongPrefix, e.path + " lies outside " + prefix);
			if (e.raw > kMaxFileBytes) return fail(PackageError::TooLarge, e.path + " is larger than the file limit");
			if (e.offset < HDR_SIZE || e.offset > tocOff || e.stored > tocOff - e.offset)
				return fail(PackageError::BadSize, e.path + " lies outside the data area");
			if (e.codec == CODEC_RAW && e.stored != e.raw) return fail(PackageError::BadSize, "stored and raw size differ in " + e.path);
			if (e.raw > kRatioFreeBytes && e.raw / kMaxRatio > e.stored)
				return fail(PackageError::BadSize, e.path + " unpacks over the ratio limit");
			total += e.raw;
			if (total > kMaxTotalBytes) return fail(PackageError::TooLarge, "the files together are over the limit");
			entries.push_back(std::move(e));
		}
		if (pos != tocSize) return fail(PackageError::BadToc, "bytes left in the TOC");

		std::vector<const std::string*> names;
		names.reserve(entries.size());
		for (const Entry& e : entries) names.push_back(&e.path);
		const auto less = [](const std::string* a, const std::string* b) { return *a < *b; };
		std::sort(names.begin(), names.end(), less);
		for (size_t i = 1; i < names.size(); ++i)
			if (*names[i] == *names[i - 1]) return fail(PackageError::DuplicatePath, "duplicate path " + *names[i]);
		if (!m_addonId.empty())
		{
			const std::string manifest = prefix + "addon.json";
			if (!std::binary_search(names.begin(), names.end(), &manifest, less))
				return fail(PackageError::WrongPrefix, manifest + " is missing");
		}

		m_signed = alg == ALG_ED25519;
		m_keyId = keyId;
		m_data = std::move(data);
		m_entries = std::move(entries);
		for (size_t i = 0; i < m_entries.size(); ++i) m_byHash.emplace(m_entries[i].pathHash, i);
		m_open = true;
		return true;
	}

	bool Reader::read(const Entry& e, std::vector<uint8_t>& out)
	{
		out.clear();
		if (!m_open) return fail(PackageError::NotFound, "package is not open");
		if (e.crypt) return fail(PackageError::Unsupported, "encrypted entries are not supported yet: " + e.path);
		if (e.raw > kMaxFileBytes || e.offset > m_data.size() || e.stored > m_data.size() - e.offset)
			return fail(PackageError::BadSize, "entry does not belong to this package: " + e.path);
		const uint8_t* src = m_data.data() + e.offset;
		if (e.codec == CODEC_RAW)
			out.assign(src, src + e.stored);
		else if (m_decompress)
		{
			const std::vector<uint8_t> stored(src, src + e.stored);
			if (!m_decompress(e.codec, stored, static_cast<size_t>(e.raw), out))
			{
				out.clear();
				return fail(PackageError::Decompress, "cannot decompress " + e.path);
			}
		}
#ifdef M2MP_ADDON_WITH_ZSTD
		else if (e.codec == CODEC_ZSTD)
		{
			const unsigned long long known = ZSTD_getFrameContentSize(src, static_cast<size_t>(e.stored));
			if (known != ZSTD_CONTENTSIZE_UNKNOWN && known != e.raw) return fail(PackageError::BadSize, "frame size differs from the TOC: " + e.path);
			out.resize(static_cast<size_t>(e.raw));
			const size_t got = ZSTD_decompress(out.data(), out.size(), src, static_cast<size_t>(e.stored));
			if (ZSTD_isError(got))
			{
				out.clear();
				return fail(PackageError::Decompress, e.path + ": " + ZSTD_getErrorName(got));
			}
		}
#endif
		else
			return fail(PackageError::Decompress, "no decompressor for codec " + std::to_string(e.codec) + ": " + e.path);
		uint8_t h[32];
		crypto_generichash(h, sizeof(h), out.data(), out.size(), nullptr, 0);
		if (out.size() != e.raw || sodium_memcmp(h, e.contentHash, 32) != 0)
		{
			out.clear();
			return fail(PackageError::ContentHash, "content hash mismatch: " + e.path);
		}
		return true;
	}
#endif
}
