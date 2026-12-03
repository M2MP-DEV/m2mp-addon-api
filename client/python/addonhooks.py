# SPDX-License-Identifier: MIT
# Hook registry for client code of addons (docs/integration-client.md).
#
# An addon ships Python under addon/<id>/client/ (right client.python). Its entry module client/main.py has a
# function Register(hooks); through `hooks` the addon takes part at fixed places only:
#   hooks.AddButton(slot, text, callback)   slot: button_minimap, button_quickbar, button_escmenu
#   hooks.AddWindow(name, factory)          factory() returns the window object (Show, Hide, Close)
#   hooks.OpenWindow(name)                  shows the addon's window of that name (the client creates it once)
#   hooks.AddTooltip(callback)              callback(item_vnum) -> list of lines for the item tooltip
#   hooks.AddInventoryMark(callback)        callback(item_vnum) -> a mark name or None
#   hooks.AddSetting(text, getter, setter)  a row in the settings window
#   hooks.AddWiki(path)                     wiki file of the addon, relative to addon/<id>/
#   hooks.AddMessageHandler(callback)       callback(name, data) for the messages of the addon channel (addonchannel.py)
#   hooks.Send(name, data)                  sends a message of the addon to the server through the channel
# The places of the interface ask Entries(kind[, slot]) and draw what they find; an addon cannot reach further.
# Modules are read from the packs (pack.Get) and run in their own restricted namespace (addonloader.py).
# An addon runs only when its pack is cleared (Trust, after the signature check of the marketplace key ring and
# `client.python: reviewed` in the signed manifest) or in developer mode. Developer mode is switched on only by the
# start switch --dev-addons (SetDeveloperMode) and counts only while the connected server is local
# (SetServer); a server, a file or a setting in the game cannot switch it on. Calls into addon code go through
# Call(): an error is logged with the addon, after MAX_ERRORS errors the hooks of the addon stop until the restart.
# Code works under Python 2.7 (the client) and 3 (tests/python/test_client_hooks.py).

import addonloader

SLOTS_BUTTON = ("button_minimap", "button_quickbar", "button_escmenu")
MAX_ENTRIES = 16        # per addon and kind
MAX_TEXT = 64
MAX_ERRORS = 5
_places = []

_entries = {}           # kind -> [(addon id, slot or None, payload)]
_loaded = []
_errors = {}
_developer_mode = [False]
_server_local = [False]
_failures = {}          # addon id -> number of errors in this session
_disabled = set()
_switched_off = set()   # addons the server switched off (channel message: addon stopped); their entries are hidden
_sender = [None]        # function(addon id, name, data) of the channel, set by addonchannel
_trusted = set()
_opener = [None]        # function(addon id, window name) of the client, shows a window registered with AddWindow
_reader = [None]        # pack reader: name -> bytes or None; set by the client at start


def ProvidePlace(name):
	"""The host (or an addon that owns a window) offers a place for tabs, for example "wardrobe"."""
	if name not in _places:
		_places.append(name)


def SetReader(function):
	_reader[0] = function


def SetWindowOpener(function):
	_opener[0] = function


def SetSender(function):
	_sender[0] = function


def SetDeveloperMode(on):
	_developer_mode[0] = bool(on)


def Trust(addon_id):
	"""Called with the result of the signature check (docs/sandbox.md) for an addon pack."""
	_trusted.add(addon_id)


def SetServer(host):
	"""The address of the connected server; developer mode counts only for a local one."""
	_server_local[0] = IsLocal(host)


def IsLocal(host):
	host = (host or "").strip().lower()
	if host in ("localhost", "::1") or host.endswith(".localhost"):
		return True
	parts = host.split(".")
	if len(parts) != 4 or not all(p.isdigit() and int(p) < 256 for p in parts):
		return False
	a, b = int(parts[0]), int(parts[1])
	return a == 127 or a == 10 or (a == 192 and b == 168) or (a == 172 and 16 <= b <= 31)


def DeveloperModeActive():
	return _developer_mode[0] and _server_local[0]


def CanRun(addon_id):
	return DeveloperModeActive() or addon_id in _trusted


def Call(addon_id, function, *args):
	"""Calls addon code. An error is caught, logged and counted; None is returned then."""
	if addon_id in _disabled:
		return None
	try:
		return function(*args)
	except Exception as error:
		_failures[addon_id] = _failures.get(addon_id, 0) + 1
		_errors[addon_id] = "%s: %s" % (error.__class__.__name__, error)
		if _failures[addon_id] >= MAX_ERRORS:
			_disabled.add(addon_id)
		return None


def Disabled(addon_id):
	return addon_id in _disabled


class Hooks(object):
	def __init__(self, addon_id):
		self.addon = addon_id

	def _add(self, kind, slot, payload):
		mine = [e for e in _entries.get(kind, []) if e[0] == self.addon]
		if len(mine) >= MAX_ENTRIES:
			raise ValueError("too many %s entries" % kind)
		_entries.setdefault(kind, []).append((self.addon, slot, payload))

	def AddButton(self, slot, text, callback):
		if slot not in SLOTS_BUTTON or not callable(callback) or not text or len(text) > MAX_TEXT:
			raise ValueError("bad button")
		self._add("button", slot, (text, callback))

	def AddTab(self, place, text, factory):
		"""A tab in a window of the host; factory(panel) fills it once and may return what to call each time it
		is shown. ValueError when nobody provides the place: the addon then opens a window of its own."""
		if place not in _places or not callable(factory) or not text or len(text) > MAX_TEXT:
			raise ValueError("bad tab")
		self._add("tab", place, (text, factory))

	def AddWindow(self, name, factory):
		if not name or not callable(factory):
			raise ValueError("bad window")
		self._add("window", name, factory)

	def OpenWindow(self, name):
		"""Shows the addon's own window of that name; False when the client has none."""
		function = _opener[0]
		return bool(function(self.addon, name)) if function else False

	def AddTooltip(self, callback):
		if not callable(callback):
			raise ValueError("bad tooltip")
		self._add("tooltip", None, callback)

	def AddInventoryMark(self, callback):
		if not callable(callback):
			raise ValueError("bad mark")
		self._add("mark", None, callback)

	def AddSetting(self, text, getter, setter):
		if not text or not callable(getter) or not callable(setter):
			raise ValueError("bad setting")
		self._add("setting", None, (text, getter, setter))

	def AddWiki(self, path):
		if not path or path.startswith("/") or ".." in path:
			raise ValueError("bad wiki path")
		self._add("wiki", None, path)

	def AddMessageHandler(self, callback):
		if not callable(callback):
			raise ValueError("bad message handler")
		self._add("message", None, callback)

	def Send(self, name, data):
		"""Sends one of the addon's own messages to the server; False while the channel is not ready."""
		function = _sender[0]
		return bool(function(self.addon, name, data)) if function else False


def Entries(kind, slot=None):
	"""What the addons registered for a kind (and slot): [(addon id, payload)] in registration order."""
	return [(a, p) for a, s, p in _entries.get(kind, []) if (slot is None or s == slot) and a not in _disabled and a not in _switched_off]


def SwitchOff(addon_id):
	"""The server switched the addon off (emergency brake): its entries are hidden and it gets no more messages until Reset()."""
	_switched_off.add(addon_id)


def SwitchOnAll():
	"""A new session table: the server says again which addons are switched off."""
	_switched_off.clear()


def SwitchedOff(addon_id):
	return addon_id in _switched_off


def on_message(addon_id, name, data):
	"""A message of the channel for the addon: calls the handlers the addon registered, and only those. Returns the number of calls."""
	if addon_id in _switched_off:
		return 0
	calls = 0
	for owner, handler in Entries("message"):
		if owner == addon_id:
			Call(addon_id, handler, name, data)
			calls += 1
	return calls


def Errors():
	return dict(_errors)


def Loaded():
	return list(_loaded)


def Reset():
	_entries.clear()
	del _loaded[:]
	_errors.clear()
	_trusted.clear()
	_failures.clear()
	_disabled.clear()
	_switched_off.clear()


def ReadPack(name):
	"""The bytes of a file of the packs (for example addon/<id>/addon.json), or None."""
	return _read(name)


def _read(name):
	function = _reader[0]
	return function(name) if function else None


def Load(addon_id):
	"""Reads addon/<id>/client/main.py from the packs, runs it restricted and calls Register. True when it ran; an
	addon without client code is skipped without an error."""
	if addon_id in _loaded:
		return True
	if _read("addon/%s/client/main.py" % addon_id) is None:
		return False	# a server-only addon: nothing to run here
	if not CanRun(addon_id):
		_errors[addon_id] = "not allowed to run"
		return False
	addon = addonloader.Addon(addon_id, _read)
	try:
		module = addon.Module("main")
		module.Register(Hooks(addon_id))
	except Exception as error:
		for kind in list(_entries):
			_entries[kind] = [e for e in _entries[kind] if e[0] != addon_id]
		_errors[addon_id] = "%s: %s" % (error.__class__.__name__, error)
		return False
	_loaded.append(addon_id)
	return True


def LoadAll(addon_ids):
	"""Loads the addons of the list in order; one that fails does not stop the others. Returns the ids that ran."""
	return [a for a in addon_ids if Load(a)]
