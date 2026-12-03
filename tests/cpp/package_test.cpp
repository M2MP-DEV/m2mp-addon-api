// SPDX-License-Identifier: MIT
// The M2PK reader. Fixture packages are written here in the layout of tools/m2pk.py (header, uncompressed table,
// signature block), so most of the test needs no Python. One small package written by tools/m2pk.py is embedded
// (with a zstd and a raw entry). With an argument (a folder that holds `demo-1.0.0.m2addon`, `keys.public` and `src/`,
// made by `tools/m2pk.py`; tests/cpp/run.sh does that when PyNaCl and zstandard exist) a fresh package of the reference
// writer is read too.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <sodium.h>
#include <zstd.h>

#include <m2mp/addon/package.h>

using namespace m2mp::addon::pack;
using Bytes = std::vector<uint8_t>;

static int failures;
static void check(bool ok, const std::string& what)
{
	if (!ok)
	{
		std::printf("FAIL: %s\n", what.c_str());
		++failures;
	}
}

static Bytes B(const std::string& s) { return Bytes(s.begin(), s.end()); }

static void Put(Bytes& out, uint64_t v, int bytes)
{
	for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

static Bytes Blake(const Bytes& d, size_t n)
{
	Bytes o(n);
	crypto_generichash(o.data(), n, d.data(), d.size(), nullptr, 0);
	return o;
}

struct FileSpec
{
	std::string path;
	Bytes data;
	int codec = -1;            // -1: zstd when smaller, else raw
	int64_t rawOverride = -1;  // a false unpacked size in the table
};

struct Keys
{
	Bytes pub, sk;
	explicit Keys(uint8_t fill)
	{
		unsigned char seed[crypto_sign_SEEDBYTES];
		std::memset(seed, fill, sizeof seed);
		pub.resize(crypto_sign_PUBLICKEYBYTES);
		sk.resize(crypto_sign_SECRETKEYBYTES);
		crypto_sign_seed_keypair(pub.data(), sk.data(), seed);
	}
	TrustedKeys Ring() const { return trustedFromHex({Hex(pub)}); }
	static std::string Hex(const Bytes& b)
	{
		static const char* d = "0123456789abcdef";
		std::string o;
		for (uint8_t c : b) { o += d[c >> 4]; o += d[c & 15]; }
		return o;
	}
};

// Same layout as pack() in tools/m2pk.py. Entries are sorted by path hash like there.
static Bytes Build(const std::vector<FileSpec>& files, const Keys* keys)
{
	Bytes out(64, 0);
	struct E { std::string path; Bytes rec; uint64_t ph; };
	std::vector<E> es;
	for (const auto& f : files)
	{
		Bytes stored = f.data;
		int codec = 0;
		if (f.codec != 0)
		{
			Bytes c(ZSTD_compressBound(f.data.size()));
			size_t n = ZSTD_compress(c.data(), c.size(), f.data.data(), f.data.size(), 19);
			c.resize(n);
			if (f.codec == 1 || n < f.data.size()) { stored = c; codec = 1; }
		}
		size_t align = f.data.size() >= (1u << 20) ? 4096 : 16;
		out.resize(out.size() + (align - out.size() % align) % align, 0);
		uint64_t off = out.size();
		out.insert(out.end(), stored.begin(), stored.end());
		Bytes ph = Blake(B(f.path), 8);
		uint64_t h = 0;
		for (int i = 7; i >= 0; --i) h = (h << 8) | ph[i];
		Bytes rec;
		Put(rec, h, 8); Put(rec, off, 8); Put(rec, stored.size(), 8);
		Put(rec, f.rawOverride >= 0 ? static_cast<uint64_t>(f.rawOverride) : f.data.size(), 8);
		Put(rec, static_cast<uint64_t>(codec), 1); Put(rec, 0, 2); Put(rec, 0, 1); Put(rec, 0, 2);
		Bytes ch = Blake(f.data, 32);
		rec.insert(rec.end(), ch.begin(), ch.end());
		es.push_back({f.path, rec, h});
	}
	std::stable_sort(es.begin(), es.end(), [](const E& a, const E& b) { return a.ph < b.ph; });
	Bytes toc;
	Put(toc, es.size(), 4);
	for (const auto& e : es)
	{
		Put(toc, e.path.size(), 2);
		toc.insert(toc.end(), e.path.begin(), e.path.end());
		toc.insert(toc.end(), e.rec.begin(), e.rec.end());
	}
	uint64_t tocOff = out.size();
	out.insert(out.end(), toc.begin(), toc.end());
	Bytes hdr = B("M2PK");
	Put(hdr, 1, 2); Put(hdr, 0, 2); Put(hdr, tocOff, 8); Put(hdr, toc.size(), 8); Put(hdr, toc.size(), 8);
	Bytes th = Blake(toc, 32);
	hdr.insert(hdr.end(), th.begin(), th.end());
	Bytes sig(80, 0);
	if (keys)
	{
		Bytes kid = Blake(keys->pub, 8);
		std::copy(kid.begin(), kid.end(), sig.begin());
		sig[8] = 1;
		Bytes msg = B("m2mp-pack-v2\n");
		msg.insert(msg.end(), hdr.begin(), hdr.end());
		unsigned long long len = 0;
		crypto_sign_detached(sig.data() + 16, &len, msg.data(), msg.size(), keys->sk.data());
	}
	out.insert(out.end(), sig.begin(), sig.end());
	std::copy(hdr.begin(), hdr.end(), out.begin());
	return out;
}

static std::string Text(int n)
{
	std::string s;
	for (int i = 0; i < n; ++i) s += "line " + std::to_string(i) + " of the quest\n";
	return s;
}

static std::vector<FileSpec> Demo()
{
	Bytes big(1500000);
	for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>((i * 2654435761u) >> 13);   // poor compression
	return {
		{"addon/demo/addon.json", B("{\"id\":\"demo\",\"version\":\"1.0.0\"}")},
		{"addon/demo/quest/main.lua", B(Text(300))},
		{"addon/demo/data/empty.txt", {}},
		{"addon/demo/data/big.bin", big},
		{"addon/demo/data/\xc3\xa4.txt", B("umlaut")},
	};
}

static bool Open(Reader& p, const Bytes& d, const Keys& k, const std::string& id = "demo", bool unsignedOk = false)
{
	p.setAddonId(id);
	return p.openBuffer(d, k.Ring(), unsignedOk);
}

static void Expect(const Bytes& d, const Keys& k, PackageError want, const char* what, const std::string& id = "demo")
{
	Reader p;
	bool ok = Open(p, d, k, id);
	check(!ok && p.errorCode() == want && !p.isOpen(),
		std::string(what) + " -> " + errorName(p.errorCode()) + " (wanted " + errorName(want) + ")");
}

static void TestValid()
{
	Keys k(7);
	auto files = Demo();
	Bytes pk = Build(files, &k);
	Reader p;
	check(Open(p, pk, k), "valid package opens: " + p.error());
	if (!p.isOpen()) return;
	check(p.isSigned() && p.entries().size() == files.size(), "signed, all entries listed");
	Bytes kid = Blake(k.pub, 8);
	check(p.keyId() == Keys::Hex(kid), "key id");
	for (const auto& f : files)
	{
		Bytes got;
		check(p.read(f.path, got) && got == f.data, "file matches: " + f.path);
	}
	check(p.find("ADDON\\DEMO\\Quest/Main.lua") != nullptr, "find normalises case and slashes");
	check(p.find("addon/demo/none") == nullptr, "find: absent");
	Bytes tmp;
	check(!p.read("addon/demo/none", tmp) && p.errorCode() == PackageError::NotFound, "read: absent");
	check(p.verifyAll(), "verifyAll");
	check(p.find("addon/demo/data/big.bin")->offset % 4096 == 0, "large file aligned");
	Reader q;   // no layout rule
	check(q.openBuffer(pk, k.Ring()), "no layout rule");
	std::string path = (std::filesystem::temp_directory_path() / "m2mp_addon_package_test.m2addon").string();
	{
		std::ofstream f(path, std::ios::binary);
		f.write(reinterpret_cast<const char*>(pk.data()), static_cast<std::streamsize>(pk.size()));
	}
	Reader fp;
	fp.setAddonId("demo");
	check(fp.open(path, k.Ring()), "open from file");
	std::remove(path.c_str());
	check(!fp.open(path, k.Ring()) && fp.errorCode() == PackageError::Io && !fp.isOpen(), "missing file");
	// a decompressor given by the host replaces the built-in one
	Reader hook;
	hook.setDecompressor([](uint8_t, const Bytes&, size_t n, Bytes& o) { o.assign(n, 'x'); return true; });
	hook.setAddonId("demo");
	check(hook.openBuffer(pk, k.Ring()), "open for hook");
	check(!hook.read("addon/demo/quest/main.lua", tmp) && hook.errorCode() == PackageError::ContentHash && tmp.empty(),
		"a wrong decompressor fails the content hash");
}

static void TestKeys()
{
	Keys k(7), other(9);
	Bytes pk = Build(Demo(), &k);
	Expect(pk, other, PackageError::UnknownKey, "wrong key");
	Reader p;
	check(!p.openBuffer(pk, {}) && p.errorCode() == PackageError::UnknownKey, "no trusted keys");
	TrustedKeys both = other.Ring();
	for (const auto& kv : k.Ring()) both.insert(kv);
	Reader b;
	check(b.openBuffer(pk, both), "both keys trusted (key change)");
	Bytes bad = pk;
	bad[bad.size() - 1] ^= 1;
	Expect(bad, k, PackageError::BadSignature, "flipped signature byte");
	Bytes uns = Build(Demo(), nullptr);
	Expect(uns, k, PackageError::Unsigned, "unsigned package");
	Reader up;
	check(Open(up, uns, k, "demo", true) && !up.isSigned(), "unsigned package with the flag");
	Bytes forged = Build(Demo(), &other);   // signed by another key, key id of ours patched in
	Bytes kid = Blake(k.pub, 8);
	std::copy(kid.begin(), kid.end(), forged.end() - 80);
	Expect(forged, k, PackageError::BadSignature, "forged key id");
	check(trustedFromText("# comment\n" + std::string(64, 'a') + "  # trailing\n\nxyz\n").size() == 1, "key text");
	check(trustedFromHex({std::string(63, 'a')}).empty(), "short hex key");
}

static void TestTamper()
{
	Keys k(7);
	Bytes pk = Build(Demo(), &k);
	Reader ok;
	Open(ok, pk, k);
	for (size_t i : {size_t(0), size_t(5), size_t(9), size_t(17), size_t(40), size_t(63)})
	{
		Bytes d = pk;
		d[i] ^= 1;
		Reader p;
		check(!Open(p, d, k), "header byte " + std::to_string(i) + " flipped");
	}
	uint64_t tocOff = 0, tocSize = 0;
	for (int i = 7; i >= 0; --i) { tocOff = (tocOff << 8) | pk[8 + i]; tocSize = (tocSize << 8) | pk[16 + i]; }
	for (uint64_t i : {tocOff, tocOff + 10, tocOff + tocSize - 1})
	{
		Bytes d = pk;
		d[i] ^= 1;
		Expect(d, k, PackageError::TocHash, "table byte flipped");
	}
	// data: opens (the table is fine), the file is refused when read
	const Entry* e = ok.find("addon/demo/quest/main.lua");
	Bytes d = pk;
	d[e->offset + e->stored / 2] ^= 1;
	Reader p;
	check(Open(p, d, k), "data flip: opens");
	Bytes out;
	check(!p.read("addon/demo/quest/main.lua", out) && out.empty(), "data flip: file refused");
	check(!p.verifyAll(), "data flip: verifyAll");
	const Entry* big = ok.find("addon/demo/data/big.bin");
	d = pk;
	d[big->offset + 1000] ^= 1;
	Reader p2;
	Open(p2, d, k);
	check(!p2.read("addon/demo/data/big.bin", out) && out.empty(), "large file data flip refused");
	for (size_t cut : {size_t(0), size_t(10), size_t(63), size_t(64), pk.size() / 2, pk.size() - 81, pk.size() - 80, pk.size() - 1})
	{
		Bytes t(pk.begin(), pk.begin() + static_cast<std::ptrdiff_t>(cut));
		Reader q;
		check(!Open(q, t, k), "truncated to " + std::to_string(cut));
	}
	Bytes more = pk;
	more.push_back(0);
	Expect(more, k, PackageError::Truncated, "trailing byte");
	Bytes magic = pk;
	magic[0] = 'X';
	Expect(magic, k, PackageError::BadMagic, "magic");
}

static void TestPaths()
{
	Keys k(7);
	auto with = [](const std::string& path) {
		auto f = Demo();
		f.push_back({path, B("x")});
		return f;
	};
	Expect(Build(with("addon/demo/../../etc/passwd"), &k), k, PackageError::BadPath, "traversal");
	Expect(Build(with("addon/demo/a/../b"), &k), k, PackageError::BadPath, "dot dot inside");
	Expect(Build(with("/addon/demo/abs"), &k), k, PackageError::BadPath, "absolute path");
	Expect(Build(with("addon/demo/a\\b"), &k), k, PackageError::BadPath, "backslash");
	Expect(Build(with("addon/demo//b"), &k), k, PackageError::BadPath, "empty part");
	Expect(Build(with("addon/demo/./b"), &k), k, PackageError::BadPath, "dot part");
	Expect(Build(with("c:/x"), &k), k, PackageError::BadPath, "drive letter");
	Expect(Build(with(std::string("addon/demo/a") + '\0' + "b"), &k), k, PackageError::BadPath, "NUL byte");
	Expect(Build(with("addon/demo/Upper.txt"), &k), k, PackageError::BadPath, "upper case");
	Expect(Build(with("addon/other/x.txt"), &k), k, PackageError::WrongPrefix, "other addon");
	Expect(Build(with("addon/demox/x.txt"), &k), k, PackageError::WrongPrefix, "prefix without slash");
	Expect(Build(with("readme.txt"), &k), k, PackageError::WrongPrefix, "outside addon/");
	Expect(Build(with("addon/demo/quest/main.lua"), &k), k, PackageError::DuplicatePath, "duplicate path");
	auto nomanifest = Demo();
	nomanifest.erase(nomanifest.begin());
	Expect(Build(nomanifest, &k), k, PackageError::WrongPrefix, "no addon.json");
	Expect(Build(Demo(), &k), k, PackageError::WrongPrefix, "package of another addon", "demo2");
}

static void TestSizes()
{
	Keys k(7);
	auto f = Demo();
	f[1].rawOverride = static_cast<int64_t>(f[1].data.size()) + 5;   // declared larger than the data
	Reader p;
	Bytes out;
	if (Open(p, Build(f, &k), k)) check(!p.read("addon/demo/quest/main.lua", out), "declared raw size too large");
	f = Demo();
	f[1].rawOverride = static_cast<int64_t>(f[1].data.size()) - 5;
	Reader p2;
	if (Open(p2, Build(f, &k), k)) check(!p2.read("addon/demo/quest/main.lua", out), "declared raw size too small");
	f = Demo();
	f[0].codec = 0;
	f[0].rawOverride = 3;
	Expect(Build(f, &k), k, PackageError::BadSize, "raw entry with different sizes");
	f = Demo();
	f[1].rawOverride = static_cast<int64_t>(kMaxFileBytes + 1);
	Expect(Build(f, &k), k, PackageError::TooLarge, "file over the limit");
	f = Demo();
	f.push_back({"addon/demo/data/bomb.bin", Bytes(8u << 20, 0)});   // a few bytes of zstd, 8 MiB unpacked
	Expect(Build(f, &k), k, PackageError::BadSize, "ratio over the limit");
	f = Demo();
	f.push_back({"addon/demo/data/zeros.bin", Bytes(60000, 0)});
	Reader ok;
	check(Open(ok, Build(f, &k), k), "small zero file is below the ratio rule");
	// offset outside the data area: patch the table of an unsigned package and fix the table hash
	Bytes u = Build(Demo(), nullptr);
	uint64_t tocOff = 0, tocSize = 0;
	for (int i = 7; i >= 0; --i) { tocOff = (tocOff << 8) | u[8 + i]; tocSize = (tocSize << 8) | u[16 + i]; }
	size_t plen = u[tocOff + 4] | (u[tocOff + 5] << 8);
	size_t offField = tocOff + 4 + 2 + plen + 8;
	for (int i = 0; i < 8; ++i) u[offField + i] = 0xff;
	Bytes toc(u.begin() + static_cast<std::ptrdiff_t>(tocOff), u.begin() + static_cast<std::ptrdiff_t>(tocOff + tocSize));
	Bytes h = Blake(toc, 32);
	std::copy(h.begin(), h.end(), u.begin() + 32);
	Reader up;
	check(!Open(up, u, k, "demo", true) && up.errorCode() == PackageError::BadSize, std::string("offset out of range -> ") + errorName(up.errorCode()));
	Bytes c = Build(Demo(), nullptr);
	c[6] = 1;
	Reader cp;
	check(!Open(cp, c, k, "demo", true) && cp.errorCode() == PackageError::BadHeader, "table codec not raw");
	// an encrypted entry is refused
	Bytes e = Build(Demo(), nullptr);
	tocOff = 0;
	for (int i = 7; i >= 0; --i) tocOff = (tocOff << 8) | e[8 + i];
	plen = e[tocOff + 4] | (e[tocOff + 5] << 8);
	e[tocOff + 4 + 2 + plen + 35] = 1;
	Bytes toc2(e.begin() + static_cast<std::ptrdiff_t>(tocOff), e.begin() + static_cast<std::ptrdiff_t>(tocOff + tocSize));
	h = Blake(toc2, 32);
	std::copy(h.begin(), h.end(), e.begin() + 32);
	Reader er;
	check(!Open(er, e, k, "demo", true) && er.errorCode() == PackageError::Unsupported, "encrypted entry");
}

// A small package written by tools/m2pk.py (raw entry "RAW.txt", zstd entry "Sub\\zstd.txt" of 4800 bytes). Its
// signature is of an older format identifier, so it is read as an unsigned package (the signature byte is cleared;
// table hash and file hashes still apply). That checks the layout and the zstd data of the reference writer.
static Bytes FromHex(const std::string& h)
{
	Bytes o;
	for (size_t i = 0; i + 1 < h.size(); i += 2) o.push_back(static_cast<uint8_t>(std::stoi(h.substr(i, 2), nullptr, 16)));
	return o;
}

static void TestEmbedded()
{
	Bytes pack = FromHex("4d32504b010000006e00000000000000a700000000000000a700000000000000d327ca6112a8d833267abc98adda803366d69e1c34af3664ef4aa15413c731846d32737000000000000000000000000028b52ffd60c011a5000060636f6d7072657373206d65200100b1f2be24010200000007007261772e7478741e3c0c3869020226400000000000000004000000000000000400000000000000000000000000f441c3015247649ca12ddcf6fe1558947919ee758430a5ab1b3556ff1a0a79b00c007375622f7a7374642e7478741cd91ed8c4bf07b750000000000000001e00000000000000c01200000000000001000000000020d5128b4bdeb95e7d34c5d5419a6801023c6f307d773474e5765f2405639e4dadadd32cf0b3dcdf010000000000000090aeb2fff4a93d62ccf0f2272e6c47bd159e5f23d8a0d956a0abfa599f4af5ee790f4e88d20bb82f9f5428bff3225dbf0f07a00d55dcf2328359af70bb373607");
	check(pack.size() == 357 && pack[pack.size() - 72] == 1, "embedded package");
	pack[pack.size() - 72] = 0;
	Reader r;
	check(!r.openBuffer(pack, {}) && r.errorCode() == PackageError::Unsigned, "reference package: unsigned without the flag");
	check(r.openBuffer(pack, {}, true), "reference package opens: " + r.error());
	if (!r.isOpen()) return;
	check(!r.isSigned() && r.entries().size() == 2, "reference package: two entries");
	Bytes out;
	check(r.read("RAW.txt", out) && out.size() == 4 && out[0] == 0x6d, "reference package: raw entry");
	const Entry* z = r.find("Sub\\zstd.txt");
	check(z && z->codec == CODEC_ZSTD && z->raw == 4800, "reference package: zstd entry listed");
	if (zstdAvailable()) check(z && r.read(*z, out) && out.size() == 4800, "reference package: zstd entry unpacks");
	else check(z && !r.read(*z, out), "reference package: zstd entry refused without a decompressor");
	for (size_t at : {size_t(20), size_t(65), pack.size() - 100})
	{
		Bytes b = pack;
		b[at] ^= 1;
		Reader t;
		check(!(t.openBuffer(b, {}, true) && t.verifyAll()), "reference package, byte " + std::to_string(at) + " flipped");
	}
}

static void TestFixture(const std::string& dir)
{
	namespace fs = std::filesystem;
	std::ifstream kf(fs::path(dir) / "keys.public");
	std::stringstream ks;
	ks << kf.rdbuf();
	const TrustedKeys trusted = trustedFromText(ks.str());
	check(trusted.size() == 1, "fresh reference key file parses");
	const std::string file = (fs::path(dir) / "demo-1.0.0.m2addon").string();
	Reader p;
	p.setAddonId("demo");
	check(p.open(file, trusted), "fresh package of tools/m2pk.py opens: " + p.error());
	if (!p.isOpen()) return;
	size_t n = 0;
	for (const auto& it : fs::recursive_directory_iterator(fs::path(dir) / "src"))
	{
		if (!it.is_regular_file()) continue;
		std::string rel = fs::relative(it.path(), fs::path(dir) / "src").generic_string();
		std::ifstream f(it.path(), std::ios::binary);
		Bytes want((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		Bytes got;
		check(p.read(rel, got) && got == want, "fresh package file matches: " + rel);
		++n;
	}
	check(n == p.entries().size() && n > 0, "fresh package: same number of files");
	Reader w;
	check(!w.open(file, Keys(9).Ring()) && w.errorCode() == PackageError::UnknownKey, "fresh package, wrong key");
	std::printf("fresh package of tools/m2pk.py: %zu files read\n", n);
}

int main(int argc, char** argv)
{
	if (sodium_init() < 0) { std::printf("FAIL: sodium_init\n"); return 1; }
	check(available(), "reader is built");
	TestValid();
	TestKeys();
	TestTamper();
	TestPaths();
	TestSizes();
	TestEmbedded();
	if (argc > 1) TestFixture(argv[1]);
	else std::printf("skipped: no fresh package from tools/m2pk.py (needs PyNaCl and zstandard)\n");
	if (failures) { std::printf("%d failures\n", failures); return 1; }
	std::printf("package_test: all passed\n");
	return 0;
}
