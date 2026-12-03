#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds the core without CMake and runs the C++ tests: proto check and reload chain always, the resolution cases when
# RapidJSON is given, the package reader when libsodium and libzstd are found (pkg-config). Needs a C++17 compiler.
#   [M2MP_ADDON_RAPIDJSON_DIR=/path/to/rapidjson/include] tests/cpp/run.sh
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
for t in proto_check_test reload_chain_test; do
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" "$root/core/src/proto_check.cpp" "$root/core/src/reload.cpp" "$here/$t.cpp" -o "$out/$t"
	"$out/$t"
done
${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" "$root/core/src/brake.cpp" "$here/brake_test.cpp" -o "$out/brake_test"
"$out/brake_test"
for t in events_test channel_test; do
	src=events; [ "$t" = channel_test ] && src=channel
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" "$root/core/src/$src.cpp" "$here/$t.cpp" -o "$out/$t"
	"$out/$t"
done
if [ -n "$M2MP_ADDON_RAPIDJSON_DIR" ]; then
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" -isystem "$M2MP_ADDON_RAPIDJSON_DIR" \
		"$root/core/src/store.cpp" "$root/core/src/resolve.cpp" "$root/core/src/channel.cpp" "$here/store_test.cpp" -o "$out/store_test"
	"$out/store_test"
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" -isystem "$M2MP_ADDON_RAPIDJSON_DIR" \
		"$root/core/src/resolve.cpp" "$root/core/src/store.cpp" "$root/core/src/channel.cpp" "$here/resolve_cases_runner.cpp" -o "$out/resolve_cases"
	"$out/resolve_cases" "$root/spec/resolve_cases.json"
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" -isystem "$M2MP_ADDON_RAPIDJSON_DIR" \
		"$root/core/src/resolve.cpp" "$root/core/src/store.cpp" "$root/core/src/channel.cpp" "$root/core/src/events.cpp" "$root/core/src/loader.cpp" "$here/loader_test.cpp" -o "$out/loader_test"
	"$out/loader_test"
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" -isystem "$M2MP_ADDON_RAPIDJSON_DIR" \
		"$root/core/src/resolve.cpp" "$root/core/src/store.cpp" "$root/core/src/channel.cpp" "$root/core/src/events.cpp" "$here/declarations_test.cpp" -o "$out/declarations_test"
	"$out/declarations_test"
else
	echo "skipped: set M2MP_ADDON_RAPIDJSON_DIR to run the resolution cases"
fi

# Package reader: needs libsodium and libzstd (pkg-config). With PyNaCl and zstandard a package of tools/m2pk.py is read too, and the embedded reference package.
if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists libsodium libzstd; then
	fx=
	if python3 -c "import nacl.signing, zstandard" >/dev/null 2>&1; then
		fx="$out/fixture"
		mkdir -p "$fx/src/addon/demo/quest" "$fx/src/addon/demo/data"
		printf '{"id":"demo","version":"1.0.0"}' > "$fx/src/addon/demo/addon.json"
		python3 -c "print('line of a quest\n' * 400, end='')" > "$fx/src/addon/demo/quest/main.lua"
		python3 -c "import os; open('$fx/src/addon/demo/data/big.bin','wb').write(os.urandom(1200000) + bytes(5000))"
		: > "$fx/src/addon/demo/data/empty.txt"
		python3 "$root/tools/m2pk.py" keygen "$fx/keys.secret" "$fx/keys.public" >/dev/null
		python3 "$root/tools/m2pk.py" pack "$fx/src" "$fx/demo-1.0.0.m2addon" --key "$fx/keys.secret" >/dev/null
	else
		echo "skipped: no PyNaCl and zstandard, the package of tools/m2pk.py is not read (the other package tests run)"
	fi
	# shellcheck disable=SC2046
	${CXX:-c++} -std=c++17 -Wall -Wextra -DM2MP_ADDON_WITH_PACKAGE=1 -DM2MP_ADDON_WITH_ZSTD=1 -I"$root/core/include" $(pkg-config --cflags libsodium libzstd) \
		"$root/core/src/package.cpp" "$here/package_test.cpp" $(pkg-config --libs libsodium libzstd) -o "$out/package_test"
	"$out/package_test" $fx
else
	echo "skipped: libsodium or libzstd not found (pkg-config), no package reader test"
fi
