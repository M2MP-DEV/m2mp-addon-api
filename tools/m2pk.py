#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""M2PK (pack format v2) reference implementation: see docs/package-format.md.

Commands: keygen <secret> <public>
          pack <dir> <out.m2pk> [--key SECRET_FILE]        (no key = unsigned dev pack)
          verify <pack> --keys PUBLIC_FILE [--allow-unsigned]
          list <pack>   extract <pack> <outdir> --keys PUBLIC_FILE [--allow-unsigned]
          selftest

Needs `zstandard` (codec 1) and `PyNaCl` (Ed25519), e.g. in a venv:
  python3 -m venv venv && venv/bin/python -m pip install PyNaCl==1.5.0 zstandard==0.23.0
The secret key file holds the 32-byte Ed25519 seed as hex, the public file one or more
public keys (64 hex), '#' starts a comment. Key id = BLAKE2b-64 of the public key.
Readers only ever need public keys. The signature covers "m2mp-pack-v2\\n" + the
64-byte header, which names toc_hash; the TOC names every file's content_hash.
The TOC is stored uncompressed, so a reader checks signature -> TOC -> file
hash with libsodium alone; only file data is zstd.
Still placeholders: path_hash = BLAKE2b-64 instead of xxh3-64; no dictionaries,
no crypt=1 (XChaCha20-Poly1305).
Layout is range-request friendly: header (64 B) at offset 0 names toc_offset/size;
TOC + signature block sit at the end -> a web client needs 2 ranges before any data.
"""
import argparse, hashlib, os, struct, sys, tempfile, zlib

try:
    import zstandard  # type: ignore
except ImportError:
    zstandard = None
try:
    import nacl.signing  # type: ignore
    import nacl.exceptions  # type: ignore
except ImportError:
    nacl = None

MAGIC = b"M2PK"
VERSION = 1
HDR = struct.Struct("<4sHHQQQ32s")          # 64 bytes
ENT = struct.Struct("<QQQQBHBH32s")         # path_hash, offset, stored, raw, codec, dict_id, crypt, key_id, content_hash
SIG = struct.Struct("<8sB7x64s")            # key_id[8], sig_alg, pad, signature[64]
SIG_PREFIX = b"m2mp-pack-v2\n"
CODEC_RAW, CODEC_ZSTD, CODEC_ZLIB = 0, 1, 3  # 3 = only read (packs of the first prototype)
ALG_UNSIGNED, ALG_ED25519 = 0, 1
BIG = 1 << 20                               # files >= 1 MiB aligned to 4 KiB, else 16 B
assert HDR.size == 64


def blake(b, n=32):
    return hashlib.blake2b(b, digest_size=n).digest()


def path_hash(p):  # 64-bit path hash: BLAKE2b with an 8-byte digest of the UTF-8 path
    return struct.unpack("<Q", blake(p.encode("utf-8"), 8))[0]


def norm(p):
    return p.replace("\\", "/").lower().lstrip("/")


def need(mod, name):
    if not mod:
        raise RuntimeError("%s is not installed (see the header of m2pk.py)" % name)


def compress(data):
    need(zstandard, "zstandard")
    c = zstandard.ZstdCompressor(level=19, write_content_size=True).compress(data)
    return (c, CODEC_ZSTD) if len(c) < len(data) else (data, CODEC_RAW)


def decompress(data, codec, raw_size):
    if codec == CODEC_RAW:
        return data
    if codec == CODEC_ZLIB:
        return zlib.decompress(data)
    if codec == CODEC_ZSTD:
        if not zstandard:
            raise RuntimeError("zstd entry but zstandard not installed")
        return zstandard.ZstdDecompressor().decompress(data, max_output_size=raw_size)
    raise ValueError("unknown codec %d" % codec)


# --- keys and signing (same files and key ids as `m2pack keygen`) --------------------
def read_key_lines(path):
    out = []
    with open(path, "r", encoding="ascii") as fh:
        for line in fh:
            line = line.split("#", 1)[0].strip()
            if line:
                out.append(bytes.fromhex(line))
    return out


def load_seed(path):
    keys = read_key_lines(path)
    if not keys or len(keys[0]) != 32:
        raise ValueError("bad secret key file " + path)
    return keys[0]


def load_trusted(path):
    keys = read_key_lines(path)
    if not keys or any(len(k) != 32 for k in keys):
        raise ValueError("bad public key file " + path)
    return {key_id(k): k for k in keys}


def key_id(public):
    return blake(public, 8)  # 8 B BLAKE2b of the public key, as manifest_sign.h


def keygen(secret_path, public_path):
    need(nacl, "PyNaCl")
    if os.path.exists(secret_path):
        raise ValueError("secret key file exists already: " + secret_path)
    sk = nacl.signing.SigningKey.generate()
    pub = bytes(sk.verify_key)
    fd = os.open(secret_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w") as fh:
        fh.write("# M2MP Addon API signing key (Ed25519 seed). Keep offline; never commit or ship it.\n%s\n" % bytes(sk).hex())
    with open(public_path, "w") as fh:
        fh.write("# M2MP Addon API public key %s\n%s\n" % (key_id(pub).hex(), pub.hex()))
    return key_id(pub).hex()


def sign(seed, msg):
    need(nacl, "PyNaCl")
    sk = nacl.signing.SigningKey(seed)
    return key_id(bytes(sk.verify_key)), sk.sign(msg).signature


def check_sig(trusted, kid, alg, msg, sig):
    """trusted: {key_id: public key}. Raises ValueError unless a trusted key signed."""
    if alg != ALG_ED25519:
        raise ValueError("pack is not signed")
    pub = trusted.get(kid)
    if pub is None:
        raise ValueError("signed by an unknown key " + kid.hex())
    need(nacl, "PyNaCl")
    try:
        nacl.signing.VerifyKey(pub).verify(msg, sig)
    except nacl.exceptions.BadSignatureError:
        raise ValueError("BAD SIGNATURE")


# --- pack ----------------------------------------------------------------------------
def pack(src, out, key=None):
    """key: secret key file (m2pack keygen); None = unsigned dev pack."""
    seed = load_seed(key) if key else None
    files = []
    for root, _, names in os.walk(src):
        for n in names:
            full = os.path.join(root, n)
            files.append((norm(os.path.relpath(full, src)), full))
    files.sort()
    seen = set()
    entries = []
    with open(out, "wb") as f:
        f.write(b"\0" * HDR.size)
        for p, full in files:
            if p in seen:
                raise ValueError("duplicate path after normalisation: " + p)
            seen.add(p)
            with open(full, "rb") as fh:
                raw = fh.read()
            stored, codec = compress(raw)
            align = 4096 if len(raw) >= BIG else 16
            pos = f.tell()
            pad = (-pos) % align
            f.write(b"\0" * pad)
            off = pos + pad
            f.write(stored)
            entries.append((p, ENT.pack(path_hash(p), off, len(stored), len(raw), codec, 0, 0, 0, blake(raw))))
        entries.sort(key=lambda e: (struct.unpack_from("<Q", e[1])[0], e[0]))  # sorted by path_hash
        toc = bytearray(struct.pack("<I", len(entries)))
        for p, e in entries:
            pb = p.encode("utf-8")
            toc += struct.pack("<H", len(pb)) + pb + e
        toc = bytes(toc)
        # TOC uncompressed (codec 0): signature -> TOC -> file hash needs no zstd
        toc_off = f.tell()
        f.write(toc)
        flags = CODEC_RAW  # low byte: TOC codec
        hdr = HDR.pack(MAGIC, VERSION, flags, toc_off, len(toc), len(toc), blake(toc))
        if seed:
            kid, sig = sign(seed, SIG_PREFIX + hdr)
            f.write(SIG.pack(kid, ALG_ED25519, sig))
        else:
            f.write(SIG.pack(b"\0" * 8, ALG_UNSIGNED, b"\0" * 64))
        f.seek(0)
        f.write(hdr)
    return len(entries)


# --- read ----------------------------------------------------------------------------
class Pack:
    def __init__(self, path, trusted=None, require_sig=True, allow_unsigned=False):
        """trusted: {key_id: public key} (load_trusted). allow_unsigned: dev packs."""
        self.f = open(path, "rb")
        hdr = self.f.read(HDR.size)
        magic, ver, flags, toc_off, toc_size, toc_raw, toc_hash = HDR.unpack(hdr)
        if magic != MAGIC or ver != VERSION:
            raise ValueError("not an M2PK v1 file")
        self.f.seek(toc_off)
        ctoc = self.f.read(toc_size)
        kid, alg, sig = SIG.unpack(self.f.read(SIG.size))
        if require_sig and not (allow_unsigned and alg == ALG_UNSIGNED):
            check_sig(trusted or {}, kid, alg, SIG_PREFIX + hdr, sig)
        if len(ctoc) != toc_size:
            raise ValueError("truncated TOC")
        toc = decompress(ctoc, flags & 0xFF, toc_raw)
        if len(toc) != toc_raw or blake(toc) != toc_hash:
            raise ValueError("TOC hash mismatch")
        self.key_id, self.sig_alg = kid, alg
        self.entries = []
        (n,), pos = struct.unpack_from("<I", toc), 4
        for _ in range(n):
            (ln,) = struct.unpack_from("<H", toc, pos); pos += 2
            p = toc[pos:pos + ln].decode("utf-8"); pos += ln
            e = ENT.unpack_from(toc, pos); pos += ENT.size
            if e[0] != path_hash(p):
                raise ValueError("path_hash mismatch for " + p)
            self.entries.append((p,) + e)
        self.by_hash = {}
        for e in self.entries:
            self.by_hash.setdefault(e[1], []).append(e)

    def find(self, p):
        p = norm(p)
        for e in self.by_hash.get(path_hash(p), []):
            if e[0] == p:  # compare full path: no silent hash collisions
                return e
        raise KeyError(p)

    def read(self, p_or_entry):
        e = self.find(p_or_entry) if isinstance(p_or_entry, str) else p_or_entry
        p, _, off, stored, raw, codec, _, crypt, _, chash = e
        if crypt:
            raise NotImplementedError("crypt=1 (XChaCha20-Poly1305) not implemented")
        self.f.seek(off)
        data = decompress(self.f.read(stored), codec, raw)
        if len(data) != raw or blake(data) != chash:
            raise ValueError("content hash mismatch: " + p)
        return data


def open_checked(a):
    trusted = load_trusted(a.keys) if a.keys else {}
    return Pack(a.pack, trusted, allow_unsigned=a.allow_unsigned)


def cmd_verify(a):
    pk = open_checked(a)
    for e in pk.entries:
        pk.read(e)
    print("OK: %d entries, key_id %s, %s" % (len(pk.entries), pk.key_id.hex(),
          "ed25519" if pk.sig_alg == ALG_ED25519 else "UNSIGNED (dev)"))


def cmd_list(a):
    pk = Pack(a.pack, require_sig=False)
    for p, h, off, st, raw, codec, *_ in sorted(pk.entries):
        print("%016x %12d %10d %10d c%d %s" % (h, off, st, raw, codec, p))


def cmd_extract(a):
    pk = open_checked(a)
    for e in pk.entries:
        dst = os.path.join(a.outdir, *e[0].split("/"))
        if os.path.isabs(e[0]) or ".." in e[0].split("/"):
            raise ValueError("unsafe path " + e[0])
        os.makedirs(os.path.dirname(dst) or ".", exist_ok=True)
        with open(dst, "wb") as fh:
            fh.write(pk.read(e))
    print("extracted %d files" % len(pk.entries))


def selftest():
    with tempfile.TemporaryDirectory() as t:
        src = os.path.join(t, "src"); os.makedirs(os.path.join(src, "Sub", "deep"))
        files = {"a.txt": b"hello " * 1000, "Sub/B.py": b"print('x')\n",
                 "Sub/deep/big.bin": os.urandom(1 << 20) + b"\0" * 5000, "empty": b"",
                 "sub/\u00e4\u00f6.txt": "\u00fcmlaut".encode()}
        for p, d in files.items():
            with open(os.path.join(src, *p.split("/")), "wb") as fh:
                fh.write(d)
        sec, pub = os.path.join(t, "k.secret"), os.path.join(t, "k.public")
        sec2, pub2 = os.path.join(t, "o.secret"), os.path.join(t, "o.public")
        keygen(sec, pub); keygen(sec2, pub2)
        trusted, other = load_trusted(pub), load_trusted(pub2)
        out = os.path.join(t, "x.m2pk"); out2 = os.path.join(t, "y.m2pk")
        assert pack(src, out, sec) == len(files)
        pack(src, out2, sec)
        assert open(out, "rb").read() == open(out2, "rb").read(), "not reproducible"  # Ed25519 is deterministic
        pk = Pack(out, trusted)
        assert pk.sig_alg == ALG_ED25519
        for p, d in files.items():
            assert pk.read(p) == d, p
        assert any(e[5] == CODEC_ZSTD for e in pk.entries), "no zstd entry"
        big = pk.find("sub/deep/big.bin")
        assert big[2] % 4096 == 0 and all(e[2] % 16 == 0 for e in pk.entries)
        pk.f.close()

        def refused(fn, what):
            try:
                fn()
            except (ValueError, zlib.error, zstandard.ZstdError):
                return
            raise AssertionError(what + " accepted")
        # tamper data -> content hash fails; tamper header -> signature fails
        blob = bytearray(open(out, "rb").read())
        e = [x for x in Pack(out, trusted).entries if x[0] == "a.txt"][0]
        blob[e[2] + 5] ^= 1; open(out2, "wb").write(blob)
        refused(lambda: Pack(out2, trusted).read("a.txt"), "changed data")
        blob = bytearray(open(out, "rb").read()); blob[40] ^= 1; open(out2, "wb").write(blob)
        refused(lambda: Pack(out2, trusted), "changed header")
        blob = bytearray(open(out, "rb").read()); blob[-10] ^= 1; open(out2, "wb").write(blob)
        refused(lambda: Pack(out2, trusted), "changed signature")
        refused(lambda: Pack(out, other), "unknown key")
        refused(lambda: Pack(out, {}), "no trusted key")
        both = dict(other); both.update(trusted)
        Pack(out, both)  # a key change: old and new key trusted together
        # signed by the other key, same content: not ours
        pack(src, out2, sec2)
        refused(lambda: Pack(out2, trusted), "other key's pack")
        # unsigned dev pack: only with allow_unsigned
        pack(src, out2)
        refused(lambda: Pack(out2, trusted), "unsigned pack")
        Pack(out2, trusted, allow_unsigned=True).read("a.txt")
    print("selftest OK (zstd %s, PyNaCl %s)" % (zstandard.__version__, nacl.__version__ if hasattr(nacl, "__version__") else "?"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("keygen"); s.add_argument("secret"); s.add_argument("public")
    s = sp.add_parser("pack"); s.add_argument("src"); s.add_argument("out"); s.add_argument("--key", help="secret key file")
    for name in ("verify", "extract"):
        s = sp.add_parser(name); s.add_argument("pack")
        if name == "extract":
            s.add_argument("outdir")
        s.add_argument("--keys", help="trusted public keys (file)")
        s.add_argument("--allow-unsigned", action="store_true", help="accept unsigned dev packs")
    s = sp.add_parser("list"); s.add_argument("pack")
    sp.add_parser("selftest")
    a = ap.parse_args()
    if a.cmd == "keygen":
        print("key pair written; key id " + keygen(a.secret, a.public))
    elif a.cmd == "pack":
        print("packed %d files%s" % (pack(a.src, a.out, a.key), "" if a.key else " (UNSIGNED dev pack)"))
    elif a.cmd == "selftest":
        selftest()
    else:
        {"verify": cmd_verify, "list": cmd_list, "extract": cmd_extract}[a.cmd](a)


if __name__ == "__main__":
    main()
