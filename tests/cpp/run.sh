#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds the core without CMake and runs the C++ tests: proto check and reload chain always, the resolution cases when
# RapidJSON is given. Needs a C++17 compiler.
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
for t in events_test channel_test; do
	src=events; [ "$t" = channel_test ] && src=channel
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" "$root/core/src/$src.cpp" "$here/$t.cpp" -o "$out/$t"
	"$out/$t"
done
if [ -n "$M2MP_ADDON_RAPIDJSON_DIR" ]; then
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" -isystem "$M2MP_ADDON_RAPIDJSON_DIR" \
		"$root/core/src/resolve.cpp" "$here/resolve_cases_runner.cpp" -o "$out/resolve_cases"
	"$out/resolve_cases" "$root/spec/resolve_cases.json"
	${CXX:-c++} -std=c++17 -Wall -Wextra -I"$root/core/include" -isystem "$M2MP_ADDON_RAPIDJSON_DIR" \
		"$root/core/src/resolve.cpp" "$root/core/src/loader.cpp" "$here/loader_test.cpp" -o "$out/loader_test"
	"$out/loader_test"
else
	echo "skipped: set M2MP_ADDON_RAPIDJSON_DIR to run the resolution cases"
fi
