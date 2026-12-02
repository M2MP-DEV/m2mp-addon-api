# Client integration

The client part is two Python modules, `client/python/addonloader.py` (runs an addon's modules in a narrow namespace) and
`client/python/addonhooks.py` (the registry of what addons add to the interface). Both work under Python 2.7 (the usual
client) and 3; `tests/python/test_client_hooks.py` runs under both. They use tabs for indentation and no third-party
packages.

## Steps

1. **Copy the modules.** Put `addonloader.py` and `addonhooks.py` into the folder your client loads Python modules from.
   `addonhooks` imports `addonloader`.
2. **Provide the three modules an addon may import.** Addon code can import only its own modules, `addonhooks`,
   `addonkit` (your interface kit: the window and button classes you want addons to use) and `addontext` (a function
   that returns the addon's text in the player's language). `addonkit` and `addontext` are yours to write; the project
   does not ship them. Everything else raises `ImportError`.
3. **Provide the pack reader.** `addonhooks.SetReader(function)`, where `function(name)` returns the bytes of
   `addon/<id>/client/<file>` from your pack system, or `None`. An addon's entry point is `addon/<id>/client/main.py`
   with a function `Register(hooks)`.
4. **Decide which packs run.** Call `addonhooks.Trust(id)` for an addon whose pack passed the signature check against your
   key ring and whose signed manifest holds the right `client.python` as reviewed. Code of an addon that is not trusted does
   not run.
5. **Load at start.** After the interface exists, call `addonhooks.LoadAll(ids)` with the active addons from the
   server's table (the channel's session table, `channel.md`, or your own list). `Load(id)` returns True when the module ran.
6. **Draw the entries.** At the fixed places of your interface ask `addonhooks.Entries(kind, slot)`, which returns
   `[(addon id, payload)]`, and draw what you find:

   | Kind | Slot | Payload |
   |---|---|---|
   | `button` | `button_minimap`, `button_quickbar`, `button_escmenu` | `(text, callback)` |
   | `window` | name | `factory()`, returns an object with `Show`, `Hide`, `Close` |
   | `tooltip` | - | `callback(item_vnum)`, returns lines |
   | `mark` | - | `callback(item_vnum)`, returns a mark name or `None` |
   | `setting` | - | `(text, getter, setter)` |
   | `wiki` | - | path of a wiki file relative to `addon/<id>/` |

   Call addon callbacks through `addonhooks.Call(id, function, *args)`: an error is caught, kept in `Errors()`, and after
   five errors the addon's entries disappear until the restart.
7. **Developer mode.** `addonhooks.SetDeveloperMode(True)` runs untrusted addons, but only while the server you are
   connected to is local (`127.0.0.1`, `10.x`, `192.168.x`, `172.16-31.x` or `localhost`; tell the module with
   `addonhooks.SetServer(host)`). Switch it on from a start argument only, never from a setting or the server.

## Notes

- Source with a double underscore in an identifier or a string (except `__init__`) is refused before compiling. This is a
  second line of defence, not a sealed sandbox (`sandbox.md`); the boundary is review and signature.
- Limits per addon and kind: 16 entries; button text up to 64 characters.
- `addonhooks.Reset()` clears state, useful for tests and relogin.

## Check

Run `python2 tests/python/test_client_hooks.py` and `python3 tests/python/test_client_hooks.py`. In the client: an addon
with a `button_minimap` button shows the button, a click calls the callback, and an addon whose callback raises five times
loses its entries while the others keep working. The example addon `examples/hello` has no client part; write a small
`client/main.py` with `Register(hooks)` to test.
