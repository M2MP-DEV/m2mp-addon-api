# Package format

An addon package is `<id>-<version>.m2addon` in the M2PK container (`tools/m2pk.py` is the reference implementation).
Every file of the folder lands under `addon/<id>/`; paths are lower-cased and a reader refuses any path outside that
prefix. A package contains a table of contents (sorted by path hash, stored uncompressed), the zstd-compressed file
data with a BLAKE2b-256 hash per file, and an Ed25519 signature block over a 64-byte header that names the hash of the
table of contents. A reader therefore checks signature, table of contents and file hash with libsodium alone; only
unpacking a file needs zstd.

The signed text is prefixed with the format identifier `m2mp-pack-v2` (a fixed byte string of the format, kept for
compatibility with existing packs). Index signatures use `m2mp-addon-index-v1`. A new identifier comes only with a new
format number.

Tools: `tools/pack.py build|verify|keygen`. Limits: 64 MiB per package, 16 MiB per file; the allowed file endings are in
`tools/check.py`. A development package may be built unsigned (`--unsigned`) and is accepted only with an explicit flag.
Private keys never go into a repository; `.gitignore` blocks `*.key`, `*.secret` and `keys/`.

## C++ reader

`core/include/m2mp/addon/package.h` and `core/src/package.cpp` (`m2mp::addon::pack::Reader`) read what `tools/m2pk.py`
writes and refuse what it refuses. It is built with `M2MP_ADDON_WITH_PACKAGE`, which needs libsodium (Ed25519,
BLAKE2b). `M2MP_ADDON_WITH_ZSTD` adds libzstd for codec 1; without it a host can set its own decompressor
(`setDecompressor`) or only raw entries are read. CMake switches both on when pkg-config finds the libraries and
leaves them off otherwise; the core builds either way, and without the option every `open` fails with
`PackageError::Unavailable`. A host that carries its own libsodium or libzstd (a CMake target or library) names it in
`M2MP_ADDON_SODIUM_LIB` / `M2MP_ADDON_ZSTD_LIB` before `add_subdirectory`; that wins over pkg-config, so the host never
links two copies.

This is the only M2PK reader of the M2MP platform: the game server (addon integrity check) and the pack tests use it;
the platform's former second reader (`m2pack::m2pk`) is gone. The interface follows that reader (open, find, read,
entries, `setDecompressor`, key ids as hex, `trustedFromHex`, `normalisePath`, `pathHash`, `error()`), so a host moves
over by changing the namespace.

Order of checks in `open` / `openBuffer`: package size, magic and version, header (table codec 0, sizes), position of
signature block and table (the block ends the file, no bytes after it), signature over `m2mp-pack-v2\n` + header
against the trusted keys (or "unsigned", only with `allowUnsigned`), hash of the table, then every entry: path rule,
path hash, no encryption or dictionary, sizes, ratio. Files are checked again when read: unpacked size and BLAKE2b hash.

Path rule: relative, `/` separated, no empty part, no `.` or `..`, no backslash, colon or control byte, no ASCII upper
case (the writer lower-cases), at most 1024 bytes, no duplicates. With `setAddonId("<id>")` every path must start with
`addon/<id>/` and `addon/<id>/addon.json` must be present: the same rule as `tools/pack.py verify`.

Limits (constants in `package.h`): 64 MiB per package, 16 MiB per file, 256 MiB for all files together, 16384 entries,
8 MiB of table. Zip bombs: a file above 64 KiB whose unpacked size is more than 1024 times its stored size is refused,
the zstd frame size must equal the size in the table, and decompression writes into a buffer of exactly that size.

Errors are `PackageError` codes (`errorName` gives a stable word) plus a text from `error()`; nothing throws. The
package is read into memory when it is opened, so a file replaced afterwards cannot change what was verified.

```cpp
m2mp::addon::pack::Reader reader;
reader.setAddonId("hello");
auto keys = m2mp::addon::pack::trustedFromText(keyFileText);   // the host's key ring for this purpose
if (!reader.open("packages/hello/1.0.0.m2addon", keys, /*allowUnsigned=*/false)) { /* reader.errorCode(), reader.error() */ }
std::vector<uint8_t> manifest;
reader.read("addon/hello/addon.json", manifest);
```

Test: `tests/cpp/package_test.cpp` (run by `tests/cpp/run.sh` and CMake). It writes its own fixture packages in the layout
of `tools/m2pk.py`, reads one small package written by that tool, and, when PyNaCl and zstandard are installed, a fresh
package made by `tools/m2pk.py`.
