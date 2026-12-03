# SPDX-License-Identifier: MIT
# Offline test of the client's side of the addon channel (client/python/addonchannel.py). Run with Python 3 or 2.7:
#   python3 tests/python/test_client_channel.py
import json
import os
import struct
import sys
import types

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path.insert(0, os.path.join(ROOT, 'client', 'python'))
sys.modules["addonkit"] = types.ModuleType("addonkit")
import addonhooks as H
import addonchannel as C

failures = []


def check(ok, what):
	if not ok:
		failures.append(what)
		print("FAIL: " + what)


MANIFEST = json.dumps({"id": "hello", "messages": {
	"zeta": {"dir": "gc", "fields": {"note": "str10", "slots": "list3:u16", "level": "i8"}},
	"alpha": {"dir": "cg", "fields": {"slot": "u16", "text": "str8"}},
	"beta": {"dir": "gc", "fields": {"count": "u32"}},
}}).encode("utf-8")
OTHER = json.dumps({"id": "other", "messages": {"ping": {"dir": "gc", "fields": {}}}}).encode("utf-8")
FILES = {
	"addon/hello/addon.json": MANIFEST,
	"addon/other/addon.json": OTHER,
	"addon/hello/client/main.py": b"def Register(hooks):\n    hooks.AddMessageHandler(lambda n, d: GOT.append((n, d)))\n    hooks.AddButton('button_minimap', 'H', lambda: 1)\nGOT = []\n",
	"addon/other/client/main.py": b"def Register(hooks):\n    hooks.AddMessageHandler(lambda n, d: 1 / 0)\n",
}
H.SetReader(lambda name: FILES.get(name))
sent = []
C.SetSender(lambda session, message, data: sent.append((session, message, data)) or True)
tables = []
C.SetOnTable(lambda ids: tables.append(ids))


def digest(addon):
	"""The manifest hash of the table: BLAKE2b-256 of addon.json where the Python has it (3.6 and later), else zeros (not checked then)."""
	import hashlib
	if hasattr(hashlib, "blake2b") and ("addon/%s/addon.json" % addon) in FILES:
		return hashlib.blake2b(FILES["addon/%s/addon.json" % addon], digest_size=32).digest()
	return b"\0" * 32


def table(entries):
	body = struct.pack("<H", len(entries))
	for session, addon in entries:
		body += struct.pack("<H", session) + struct.pack("<B", len(addon)) + addon.encode() + struct.pack("<B", 1) + b"1" + digest(addon)
	return struct.pack("<HH", 0, 1) + body


def gc(session, message, body):
	return struct.pack("<HH", session, message) + body


check(not C.Receive(gc(1, 1, b"")), "no session before the table")
check(C.Receive(table([(1, "hello"), (2, "other")])) and C.Active() == ["hello", "other"] and tables == [["hello", "other"]], "the table gives the sessions in order")
check(not C.Receive(table([(1, "a"), (1, "b")])) and C.Active() == [], "doubled session numbers: table refused, nothing active")
check(C.Receive(table([(1, "hello"), (2, "other")])), "a new table replaces the old one")

H.Trust("hello")
H.Trust("other")
check(H.Load("hello") and H.Load("other"), "the addons run")

# beta = message 2 (alphabetical: alpha 1, beta 2, zeta 3), zeta carries text, a list and a signed byte
check(C.Receive(gc(1, 2, struct.pack("<I", 70000))), "a valid message is delivered")
check(C.Receive(gc(1, 3, struct.pack("<H", 4) + b"hi\xc3\xa4" + struct.pack("<H", 2) + struct.pack("<HH", 7, 9) + struct.pack("<b", -3))), "text, list and signed value decode")
check(not C.Receive(gc(1, 1, struct.pack("<HH", 1, 2) + b"x")), "a message to the server arriving at the client is thrown away")
check(not C.Receive(gc(1, 4, b"")), "an unknown message number is thrown away")
check(not C.Receive(gc(9, 1, b"")), "an unknown session is thrown away")
check(not C.Receive(gc(1, 2, struct.pack("<I", 1) + b"x")), "data left over is thrown away")
check(not C.Receive(gc(1, 2, b"\x01")), "short data is thrown away")
check(not C.Receive(gc(1, 3, struct.pack("<H", 11) + b"x" * 11 + struct.pack("<H", 0) + b"\0")), "a string longer than declared is thrown away")
check(not C.Receive(gc(1, 3, struct.pack("<H", 2) + b"\xff\xfe" + struct.pack("<H", 0) + b"\0")), "a string that is not UTF-8 is thrown away")
check(not C.Receive(gc(1, 3, struct.pack("<H", 0) + struct.pack("<H", 4) + b"\0" * 9)), "a list longer than declared is thrown away")
check(not C.Receive(b"\0" * 4097) and not C.Receive(b"\0\0"), "too large and too short")

# delivery goes to the handlers of the addon the message belongs to, and a failing handler of another addon does not matter
calls = H.on_message("hello", "x", {"a": 1})
check(calls == 1, "on_message calls only the handlers of that addon")
check(H.on_message("nobody", "x", {}) == 0, "an addon without a handler gets nothing")
check(C.Receive(gc(2, 1, b"")), "a message for an addon whose handler raises is still a valid message")
check("other" in H.Errors() and H.on_message("hello", "y", {}) == 1, "the error stays with that addon, the other one still gets its messages")
C.Receive(table([(1, "hello")])[:-32] + b"\1" * 32)
check(not hasattr(__import__("hashlib"), "blake2b") or not C.Receive(gc(1, 2, struct.pack("<I", 1))), "a manifest that is not the server's is not used (Python with blake2b)")
C.Receive(table([(1, "hello"), (2, "other")]))

# switched off: the entries are hidden and no messages arrive
check(any(a == "hello" for a, _ in H.Entries("button")), "the button is there")
check(C.Receive(struct.pack("<HHH", 0, 2, 1)) and H.SwitchedOff("hello"), "message 2 of the core switches an addon off")
check(not any(a == "hello" for a, _ in H.Entries("button")) and H.on_message("hello", "x", {}) == 0, "its entries are hidden and it gets no messages")
check(not C.Receive(struct.pack("<HHH", 0, 2, 9)), "switching off an unknown session does nothing")
C.Receive(table([(1, "hello"), (2, "other")]))
check(not H.SwitchedOff("hello"), "a new table starts again; the server repeats what is off")

# sending
check(C.Send("hello", "alpha", {"slot": 5, "text": "ok"}) and sent[-1] == (1, 1, struct.pack("<H", 5) + struct.pack("<H", 2) + b"ok"), "a message to the server is encoded with its number")
for bad, what in (({"slot": 5}, "a missing field"), ({"slot": 70000, "text": "x"}, "a value out of range"), ({"slot": 1, "text": "123456789"}, "a text that is too long"),
		({"slot": 1, "text": "x", "more": 1}, "an undeclared field"), ({"slot": True, "text": "x"}, "a bool for a number")):
	try:
		C.Send("hello", "alpha", bad)
		check(False, what + " is refused")
	except ValueError:
		pass
try:
	C.Send("hello", "beta", {"count": 1})
	check(False, "a message to the client cannot be sent")
except ValueError:
	pass
try:
	C.Send("hello", "nothing", {})
	check(False, "an unknown message cannot be sent")
except ValueError:
	pass
check(C.Send("nobody", "alpha", {}) is False, "an addon without session cannot send")
count = len(sent)
check(H.Hooks("hello").Send("alpha", {"slot": 1, "text": ""}) and len(sent) == count + 1, "hooks.Send sends for the addon itself")

print("FAILED %d" % len(failures) if failures else "OK")
sys.exit(1 if failures else 0)
