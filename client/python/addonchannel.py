# SPDX-License-Identifier: MIT
# The client's side of the addon channel (docs/channel.md). The host passes every packet of the channel to Receive(payload);
# the payload is what follows the packet head: u16 session, u16 message, the fields (little endian, no padding, no nesting,
# used up exactly). Session 0 belongs to the core: message 1 is the table of the active addons, message 2 says an addon was
# switched off. The messages of an addon come from its manifest (addon/<id>/addon.json in the pack, read through
# addonhooks.ReadPack); their numbers are the positions of the names in alphabetical order, starting at 1. A message that does
# not fit (unknown session or number, wrong direction, wrong size or type, text that is not UTF-8) is thrown away. Delivery
# is addonhooks.on_message(addon id, name, data), only for the addon the message belongs to.
# Code works under Python 2.7 (the client) and 3 (tests/python/test_client_channel.py).

import collections
import json
import re
import struct

import addonhooks

MAX_PAYLOAD = 4096
SESSION_CORE = 0
MESSAGE_TABLE = 1
MESSAGE_DISABLED = 2

_TYPES = {"u8": ("<B", 1, 0, 255), "u16": ("<H", 2, 0, 65535), "u32": ("<I", 4, 0, 4294967295),
	"i8": ("<b", 1, -128, 127), "i16": ("<h", 2, -32768, 32767), "i32": ("<i", 4, -2147483648, 2147483647)}

_sessions = {}      # session number -> addon id (valid until the next table)
_by_addon = {}      # addon id -> session number
_messages = {}      # addon id -> [(name, direction, [(field, type)])] sorted by name; the message number is the position + 1
_on_table = [None]
_sender = [None]
_last_error = [""]


def SetOnTable(function):
	"""function(ids) is called with the addon ids of every session table (for example addonhooks.LoadAll)."""
	_on_table[0] = function


def SetSender(function):
	"""function(session, message, data) sends the packet of the client (the net module's SendAddonPacket)."""
	_sender[0] = function


def LastError():
	return _last_error[0]


def Active():
	"""The addon ids of the last table, in the order of their sessions."""
	return [_sessions[s] for s in sorted(_sessions)]


def Reset():
	_sessions.clear()
	_by_addon.clear()
	_messages.clear()
	_last_error[0] = ""


def _parse_type(text):
	"""('number', code, width, low, high), ('str', max) or ('list', max, element type); None when the text is not a type."""
	if text in _TYPES:
		return ("number",) + _TYPES[text]
	found = re.match(r"^str([0-9]{1,3})$", text)
	if found and int(found.group(1)) >= 1:
		return ("str", int(found.group(1)))
	found = re.match(r"^list([0-9]{1,3}):(u8|u16|u32|i8|i16|i32)$", text)
	if found and int(found.group(1)) >= 1:
		return ("list", int(found.group(1)), ("number",) + _TYPES[found.group(2)])
	return None


def _read_manifest(addon_id, expected_hash):
	"""The messages of an addon from its manifest, or None when it cannot be read or is not the one the server has."""
	raw = addonhooks.ReadPack("addon/%s/addon.json" % addon_id)
	if raw is None:
		return None
	try:
		import hashlib
		maker = getattr(hashlib, "blake2b", None)
		if maker is not None and expected_hash and maker(raw, digest_size=32).digest() != expected_hash:
			_last_error[0] = "%s: the manifest differs from the server's" % addon_id
			return None
		manifest = json.loads(_text(raw), object_pairs_hook=collections.OrderedDict)   # the order of the fields is part of the layout
		result = []
		for name, body in manifest.get("messages", {}).items():
			if body.get("dir") not in ("cg", "gc"):
				return None
			fields = []
			for field, text in body.get("fields", {}).items():
				kind = _parse_type(text)
				if kind is None:
					return None
				fields.append((field, kind))
			result.append((name, body["dir"], fields))
		result.sort(key=lambda m: m[0])
		return result
	except (ValueError, TypeError, AttributeError):
		_last_error[0] = "%s: manifest not readable" % addon_id
		return None


def _take(payload, pos, size):
	if pos + size > len(payload):
		raise ValueError("short")
	return payload[pos:pos + size], pos + size


def _read_table(body):
	pos = 0
	chunk, pos = _take(body, pos, 2)
	count = struct.unpack("<H", chunk)[0]
	entries = []
	for _ in range(count):
		chunk, pos = _take(body, pos, 2)
		session = struct.unpack("<H", chunk)[0]
		chunk, pos = _take(body, pos, 1)
		addon, pos = _take(body, pos, ord(chunk))
		chunk, pos = _take(body, pos, 1)
		version, pos = _take(body, pos, ord(chunk))
		digest, pos = _take(body, pos, 32)
		entries.append((session, _text(addon), _text(version), digest))
	if pos != len(body):
		raise ValueError("data left")
	return entries


def _set_table(body):
	try:
		entries = _read_table(body)
	except (ValueError, struct.error, UnicodeDecodeError):
		_last_error[0] = "bad session table"
		return False
	Reset()
	for session, addon, version, digest in entries:
		if session == 0 or session in _sessions or addon in _by_addon:
			_last_error[0] = "bad session table"
			Reset()
			return False
		_sessions[session] = addon
		_by_addon[addon] = session
		messages = _read_manifest(addon, digest)
		if messages is not None:
			_messages[addon] = messages
	addonhooks.SwitchOnAll()
	if _on_table[0]:
		_on_table[0](Active())
	return True


def _text(data):
	"""data as text. On Python 2, str.decode needs the codec registry, which a runtime library may lack; unicode() has its own UTF-8 path."""
	if bytes is str:
		return unicode(data, "utf-8")  # noqa: F821
	return data.decode("utf-8")


def _utf8(text):
	try:
		return text.encode("utf-8")
	except LookupError:  # Python 2 without the encodings package
		out = []
		units = [ord(c) for c in text]
		index = 0
		while index < len(units):
			code = units[index]
			index += 1
			if 0xD800 <= code < 0xDC00 and index < len(units) and 0xDC00 <= units[index] < 0xE000:
				code = 0x10000 + ((code - 0xD800) << 10) + (units[index] - 0xDC00)
				index += 1
			if code < 0x80:
				out.append(chr(code))
			elif code < 0x800:
				out.append(chr(0xC0 | (code >> 6)) + chr(0x80 | (code & 0x3F)))
			elif code < 0x10000:
				out.append(chr(0xE0 | (code >> 12)) + chr(0x80 | ((code >> 6) & 0x3F)) + chr(0x80 | (code & 0x3F)))
			else:
				out.append(chr(0xF0 | (code >> 18)) + chr(0x80 | ((code >> 12) & 0x3F)) + chr(0x80 | ((code >> 6) & 0x3F)) + chr(0x80 | (code & 0x3F)))
		return "".join(out)


def _decode(fields, body):
	data = {}
	pos = 0
	for name, kind in fields:
		if kind[0] == "number":
			chunk, pos = _take(body, pos, kind[2])
			data[name] = struct.unpack(kind[1], chunk)[0]
		elif kind[0] == "str":
			chunk, pos = _take(body, pos, 2)
			length = struct.unpack("<H", chunk)[0]
			if length > kind[1]:
				raise ValueError("too long")
			chunk, pos = _take(body, pos, length)
			if b"\0" in chunk:
				raise ValueError("NUL")
			data[name] = _text(chunk)
		else:
			chunk, pos = _take(body, pos, 2)
			count = struct.unpack("<H", chunk)[0]
			if count > kind[1]:
				raise ValueError("too many")
			element = kind[2]
			chunk, pos = _take(body, pos, count * element[2])
			data[name] = list(struct.unpack("<%d%s" % (count, element[1][1]), chunk)) if count else []
	if pos != len(body):
		raise ValueError("data left")
	return data


def Receive(payload):
	"""A packet of the channel (after the head). True when it was a valid message or table and was handled."""
	try:
		if len(payload) < 4 or len(payload) > MAX_PAYLOAD:
			return False
		session, message = struct.unpack("<HH", payload[:4])
		body = payload[4:]
		if session == SESSION_CORE:
			if message == MESSAGE_TABLE:
				return _set_table(body)
			if message == MESSAGE_DISABLED and len(body) == 2:
				addon = _sessions.get(struct.unpack("<H", body)[0])
				if addon is not None:
					addonhooks.SwitchOff(addon)
					return True
			return False
		addon = _sessions.get(session)
		definitions = _messages.get(addon)
		if definitions is None or message < 1 or message > len(definitions):
			return False
		name, direction, fields = definitions[message - 1]
		if direction != "gc":
			return False
		data = _decode(fields, body)
	except (ValueError, struct.error, UnicodeDecodeError):
		return False
	addonhooks.on_message(addon, name, data)
	return True


def _encode(fields, data):
	out = []
	for name, kind in fields:
		if name not in data:
			raise ValueError("field %s is missing" % name)
		value = data[name]
		if kind[0] == "number":
			if isinstance(value, bool) or not isinstance(value, (int, type(1 << 40))) or value < kind[3] or value > kind[4]:
				raise ValueError("field %s is not a number in its range" % name)
			out.append(struct.pack(kind[1], value))
		elif kind[0] == "str":
			text = value if isinstance(value, bytes) else _utf8(value)
			if len(text) > kind[1] or b"\0" in text:
				raise ValueError("field %s is too long" % name)
			_text(text)
			out.append(struct.pack("<H", len(text)) + text)
		else:
			element = kind[2]
			if not isinstance(value, (list, tuple)) or len(value) > kind[1]:
				raise ValueError("field %s is not a list of at most %d" % (name, kind[1]))
			out.append(struct.pack("<H", len(value)))
			for item in value:
				if isinstance(item, bool) or not isinstance(item, (int, type(1 << 40))) or item < element[3] or item > element[4]:
					raise ValueError("field %s has a value out of range" % name)
				out.append(struct.pack(element[1], item))
	for name in data:
		if name not in [f[0] for f in fields]:
			raise ValueError("field %s is not declared" % name)
	return b"".join(out)


def Send(addon_id, name, data):
	"""Sends the message `name` of the addon to the server. True when it was handed to the network; False when the channel is not
	ready (no session table yet, no connection); ValueError when the message or the data do not fit the manifest."""
	session = _by_addon.get(addon_id)
	definitions = _messages.get(addon_id)
	if session is None or definitions is None:
		return False
	for number, (message, direction, fields) in enumerate(definitions):
		if message == name:
			if direction != "cg":
				raise ValueError("%s is not a message to the server" % name)
			body = _encode(fields, data)
			if len(body) + 4 > MAX_PAYLOAD:
				raise ValueError("the message is larger than the channel allows")
			function = _sender[0]
			if function is None:
				try:
					import net
					function = net.SendAddonPacket
				except ImportError:
					return False
			return bool(function(session, number + 1, body))
	raise ValueError("unknown message " + name)


addonhooks.SetSender(Send)
