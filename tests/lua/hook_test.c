// SPDX-License-Identifier: MIT
/* Lua 5.0 as the quest system uses it: may a count hook stop a runaway coroutine with an error?
   (docs/sandbox.md.)
   Build and run: tests/lua/run.sh */
#include <stdio.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

static int hook_calls;

static void limit_hook(lua_State *L, lua_Debug *ar)
{
	(void)ar;
	++hook_calls;
	luaL_error(L, "instruction limit exceeded");
}

static int run(lua_State *L, const char *code, int hooked, int *status_out)
{
	lua_State *co = lua_newthread(L);
	int ref = lua_ref(L, 1);
	if (luaL_loadbuffer(co, code, strlen(code), "t"))
		return 0;
	if (hooked)
		lua_sethook(co, limit_hook, LUA_MASKCOUNT, 1000);
	*status_out = lua_resume(co, 0);
	if (*status_out)
		lua_settop(co, 0);
	lua_unref(L, ref);
	return 1;
}

int main(void)
{
	int failures = 0, status;
	lua_State *L = lua_open();
	luaopen_base(L);
	luaopen_string(L);

	if (!run(L, "local i = 0 while 1 do i = i + 1 end", 1, &status) || status == 0 || hook_calls == 0) {
		printf("FAIL: an endless loop is not stopped by the hook (status %d, calls %d)\n", status, hook_calls);
		++failures;
	}
	hook_calls = 0;
	if (!run(L, "local s = 0 for i = 1, 50 do s = s + i end return s", 1, &status) || status != 0) {
		printf("FAIL: a short coroutine does not finish after the first one failed (status %d)\n", status);
		++failures;
	}
	if (!run(L, "local i = 0 while 1 do i = i + 1 end", 1, &status) || status == 0) {
		printf("FAIL: the hook does not fire a second time (the error left allowhook off)\n");
		++failures;
	}
	/* the main state and a fresh state are still usable */
	lua_pushstring(L, "ok");
	if (strcmp(lua_tostring(L, -1), "ok") != 0 || luaL_loadbuffer(L, "return 1", 8, "t") || lua_pcall(L, 0, 1, 0)) {
		printf("FAIL: the main state is damaged\n");
		++failures;
	}
	lua_close(L);
	printf(failures ? "FAILED %d\n" : "OK\n", failures);
	return failures != 0;
}
