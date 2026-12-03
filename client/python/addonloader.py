# SPDX-License-Identifier: MIT
# Runs the Python code of addons in a narrow namespace (docs/sandbox.md).
#
# Every module of an addon gets its own builtins and its own __import__. Allowed: the modules of the same addon
# (addon/<id>/client/<name>.py), the UI kit (addonkit), the hook registry (addonhooks) and the text function
# of the addon (addontext). Everything else raises ImportError. Source that names an attribute or identifier with a
# double underscore (except __init__ to build a class) or holds such a word in a string is refused before it is
# compiled: that is the second line against leaving the namespace through object attributes; the first one is
# the review of the code and the signature (docs/sandbox.md).
# Works with Python 2.7 (the client) and 3 (tests/python/test_client_hooks.py). Uses the built-in _ast module and not
# ast.py: a host's Python library need not ship the pure-Python half.
import _ast as ast
import sys
import types

try:
	import __builtin__ as _builtins
except ImportError:
	import builtins as _builtins

ALLOWED_BUILTINS = ("abs", "all", "any", "bool", "chr", "dict", "enumerate", "filter", "float", "int", "isinstance", "len",
		"list", "long", "map", "max", "min", "ord", "range", "reversed", "round", "set", "sorted", "str", "sum", "tuple",
		"unichr", "unicode", "xrange", "zip", "True", "False", "None", "Exception", "ValueError", "TypeError", "KeyError",
		"IndexError", "AttributeError", "ArithmeticError", "ZeroDivisionError", "LookupError", "StopIteration",
		"RuntimeError", "ImportError", "NameError", "OverflowError", "AssertionError", "NotImplementedError")
ALLOWED_MODULES = ("addonkit", "addonhooks", "addontext")


class Refused(Exception):
	pass


_CONSTANT = getattr(ast, "Constant", None)
_TEXT = (str, bytes) if sys.version_info >= (3,) else (str, unicode)  # noqa: F821 (py2 only name)


def _string_of(node):
	"""The text of a string literal node, else None (Python 2 and 3 name the node differently)."""
	if _CONSTANT is not None and isinstance(node, _CONSTANT):
		value = node.value
	elif hasattr(ast, "Str") and isinstance(node, ast.Str):
		value = node.s
	else:
		return None
	if isinstance(value, bytes) and sys.version_info >= (3,):
		value = value.decode("latin-1")
	return value if isinstance(value, _TEXT) else None


def _walk(tree):
	"""Every node of the tree, the tree first (as ast.walk)."""
	todo = [tree]
	while todo:
		node = todo.pop()
		yield node
		for field in getattr(node, "_fields", ()) or ():
			value = getattr(node, field, None)
			if isinstance(value, ast.AST):
				todo.append(value)
			elif isinstance(value, list):
				todo.extend(item for item in value if isinstance(item, ast.AST))


def Check(source, filename):
	"""Raises Refused for source that uses double-underscore names; otherwise returns the syntax tree."""
	tree = compile(source, filename, "exec", ast.PyCF_ONLY_AST)
	for node in _walk(tree):
		line = getattr(node, "lineno", 0)
		names = []
		if isinstance(node, ast.Name):
			names.append(node.id)
		elif isinstance(node, ast.Attribute):
			names.append(node.attr)
		elif isinstance(node, (ast.FunctionDef, ast.ClassDef)):
			names.append(node.name)
		elif hasattr(ast, "arg") and isinstance(node, ast.arg):
			names.append(node.arg)
		for name in names:
			if "__" in name and name != "__init__":
				raise Refused("%s:%d: the name %s is not allowed" % (filename, line, name))
		text = _string_of(node)
		if text is not None and "__" in text:
			raise Refused("%s:%d: a string with a double underscore" % (filename, line))
	return tree


def _builtins_for(importer):
	table = dict((n, getattr(_builtins, n)) for n in ALLOWED_BUILTINS if hasattr(_builtins, n))
	table["__import__"] = importer
	if sys.version_info >= (3,):
		table["__build_class__"] = _builtins.__build_class__
	return table


class Addon(object):
	"""The modules of one addon: reads addon/<id>/client/<name>.py through the reader and runs them restricted."""

	def __init__(self, addon_id, reader):
		self.id = addon_id
		self.reader = reader
		self.modules = {}

	def _import(self, name, globals=None, locals=None, fromlist=None, level=-1):
		if name in ALLOWED_MODULES:
			module = sys.modules.get(name)
			if module is None:
				module = __import__(name)
			return module
		if name.replace("_", "").isalnum():
			return self.Module(name)
		raise ImportError("import of %s is not allowed" % name)

	def Module(self, name):
		if name in self.modules:
			return self.modules[name]
		source = self.reader("addon/%s/client/%s.py" % (self.id, name))
		if source is None:
			raise ImportError("no module %s in addon %s" % (name, self.id))
		if isinstance(source, bytes) and sys.version_info >= (3,):
			source = source.decode("utf-8")
		filename = "addon/%s/client/%s.py" % (self.id, name)
		Check(source, filename)
		module = types.ModuleType("addon_%s_%s" % (self.id, name))
		module.__dict__["__builtins__"] = _builtins_for(self._import)
		module.__dict__["ADDON_ID"] = self.id
		self.modules[name] = module   # circular imports see the half built module
		try:
			exec(compile(source, filename, "exec"), module.__dict__)
		except BaseException:
			del self.modules[name]
			raise
		return module
