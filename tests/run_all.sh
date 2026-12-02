#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs every test of the project that does not need a game. Each step prints its own result.
set -e
here="$(cd "$(dirname "$0")" && pwd)"
status=0
for t in "$here"/python/test_*.py; do
	[ -e "$t" ] || continue
	echo "== $(basename "$t")"
	python3 "$t" || status=1
done
echo "== cpp tests"
sh "$here/cpp/run.sh" || status=1
if command -v cc >/dev/null 2>&1 && command -v c++ >/dev/null 2>&1; then
	echo "== lua sandbox tests"
	sh "$here/lua/run.sh" || status=1
else
	echo "skipped: no C and C++ compiler for the Lua tests"
fi
exit $status
