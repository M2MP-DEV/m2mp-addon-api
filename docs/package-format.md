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
