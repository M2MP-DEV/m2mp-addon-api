#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds the bundled Lua 5.0.3 (tests/lua/vendor), the sandbox and the quest policy of the core, and runs the three
# tests: hook_test (a count hook that raises an error), sandbox_test (the environment of an addon quest), policy_test.
# Needs a C and a C++17 compiler. At run time a host uses its own Lua.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
lua="$here/vendor/lua-5.0.3"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
for f in "$lua"/src/*.c "$lua"/src/lib/*.c; do
	${CC:-cc} -w -fno-strict-aliasing -I"$lua/include" -I"$lua/src" -c "$f" -o "$out/$(basename "$f").o"
done
${CC:-cc} -w -I"$lua/include" -o "$out/hook_test" "$here/hook_test.c" "$out"/*.o -lm
"$out/hook_test"
for t in sandbox_test policy_test; do
	${CXX:-c++} -std=c++17 -w -I"$lua/include" -I"$root/core/include" -o "$out/$t" "$here/$t.cpp" \
		"$root/core/src/lua_sandbox.cpp" "$root/core/src/quest_policy.cpp" "$out"/*.o -lm
	"$out/$t"
done
