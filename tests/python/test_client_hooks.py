# SPDX-License-Identifier: MIT
# Offline test of the client's hook registry and loader for addons (client/python). Run with Python 3 or 2.7:
#   python3 tests/python/test_client_hooks.py
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path.insert(0, os.path.join(ROOT, 'client', 'python'))
import addonhooks as H

failures = []


def check(ok, what):
	if not ok:
		failures.append(what)
		print("FAIL: " + what)


import types
sys.modules["addonkit"] = types.ModuleType("addonkit")

FILES = {
	"addon/a/client/main.py": b"def Register(hooks):\n    hooks.AddButton('button_minimap', 'A', lambda: 1)\n    hooks.AddTooltip(lambda v: ['x'])\n",
	"addon/b/client/main.py": b"def Register(hooks):\n    hooks.AddButton('nowhere', 'B', lambda: 1)\n",
	"addon/c/client/main.py": b"def Register(hooks):\n    hooks.AddButton('button_escmenu', 'C', lambda: 1)\n    raise RuntimeError('boom')\n",
	"addon/d/client/main.py": b"import helper\ndef Register(hooks):\n    hooks.AddButton('button_quickbar', helper.NAME, lambda: 1)\n",
	"addon/d/client/helper.py": b"NAME = 'D'\n",
	"addon/e/client/main.py": b"def Register(hooks):\n    hooks.AddWiki('../x')\n",
}
H.SetReader(lambda name: FILES.get(name))

check(not H.Load("a"), "nothing runs without permission")
check("not allowed" in H.Errors()["a"], "the reason is kept")
H.Trust("a")
check(H.Load("a") and H.Loaded() == ["a"], "a trusted addon runs")
check([e[0] for e in H.Entries("button", "button_minimap")] == ["a"] and len(H.Entries("tooltip")) == 1, "its entries are found by slot")
H.SetDeveloperMode(True)
check(not H.CanRun("zz"), "developer mode alone is not enough: no local server known")
H.SetServer("example.org")
check(not H.CanRun("zz"), "developer mode against a foreign server is off")
def ip(*parts):
	return ".".join(str(x) for x in parts)


H.SetServer(ip(192, 168, 1, 20))
check(H.CanRun("zz") and H.IsLocal("localhost") and H.IsLocal(ip(10, 0, 0, 1)) and not H.IsLocal(ip(172, 32, 0, 1)) and not H.IsLocal(ip(192, 0, 2, 7)), "developer mode for a local server")
check(not H.Load("b") and "bad button" in H.Errors()["b"], "an unknown slot is refused")
check(not H.Load("c"), "an addon that raises does not load")
check(not [e for e in H.Entries("button") if e[0] == "c"], "its earlier entries are taken back")
check([e[0] for e in H.Entries("button", "button_minimap")] == ["a"], "other addons stay")
check(H.Load("d") and H.Entries("button", "button_quickbar")[0][1][0] == "D", "a module of the same addon can be imported")
check(not H.Load("e") and "bad wiki" in H.Errors()["e"], "a wiki path outside the addon is refused")
check(not H.Load("missing") and "missing" not in H.Errors(), "no main.py (server-only addon): skipped without an error")
check(H.LoadAll(["a", "b", "d"]) == ["a", "d"], "LoadAll skips the failing addon")
# C3: what an addon cannot do
BAD = {
	"os": b"import os\ndef Register(hooks): pass\n",
	"op": b"def Register(hooks):\n    open('x')\n",
	"imp": b"def Register(hooks):\n    __import__('os')\n",
	"cls": b"def Register(hooks):\n    ().__class__\n",
	"fmt": b"def Register(hooks):\n    '{0.__class__}'.format(1)\n",
	"ga": b"def Register(hooks):\n    getattr(hooks, 'x')\n",
	"ev": b"def Register(hooks):\n    eval('1')\n",
	"kit": b"import addonkit\ndef Register(hooks): hooks.AddWiki('x.json')\n",
}
for name, code in BAD.items():
	FILES["addon/x%s/client/main.py" % name] = code
for name in BAD:
	ok = H.Load("x" + name)
	if name == "kit":
		check(ok, "the UI kit can be imported")
	else:
		check(not ok, "refused: " + name)
check(not H.Load("xos") and "ImportError" in H.Errors()["xos"], "import os fails with ImportError")
# errors in callbacks: counted, after five the hooks of the addon stop
def boom():
	raise ValueError("x")
for _ in range(4):
	H.Call("a", boom)
check(not H.Disabled("a") and H.Entries("tooltip"), "four errors: still on")
H.Call("a", boom)
check(H.Disabled("a") and not H.Entries("tooltip") and H.Call("a", lambda: 1) is None, "five errors: the hooks stop")
try:
	H.Hooks("d").AddTab("somewhere", "T", lambda panel: None)
	refused = False
except ValueError:
	refused = True
check(refused, "a tab needs a provided place")
H.ProvidePlace("somewhere")
H.Hooks("d").AddTab("somewhere", "T", lambda panel: None)
check(len(H.Entries("tab", "somewhere")) == 1, "the tab is listed at its place")

H.Reset()
check(H.Loaded() == [] and H.Entries("button") == [], "Reset clears all")
print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
