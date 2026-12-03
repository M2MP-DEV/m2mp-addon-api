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
   | `tab` | a place the host provides (`ProvidePlace`, M2MP: `wardrobe`) | `(text, factory)` |
   | `window` | name | `factory()`, returns an object with `Show`, `Hide`, `Close` |
   | `tooltip` | - | `callback(item_vnum)`, returns lines |
   | `mark` | - | `callback(item_vnum)`, returns a mark name or `None` |
   | `setting` | - | `(text, getter, setter)` |
   | `wiki` | - | path of a wiki file relative to `addon/<id>/` |

   An addon shows its own window with `hooks.OpenWindow(name)`; the client provides that with
   `addonhooks.SetWindowOpener(function)`, `function(addon id, name)` creates the window once through the factory and
   shows it.

   Call addon callbacks through `addonhooks.Call(id, function, *args)`: an error is caught, kept in `Errors()`, and after
   five errors the addon's entries disappear until the restart.
**Tabs.** A host that wants addon tabs in a window calls `addonhooks.ProvidePlace("<name>")` before addons load and
draws `addonhooks.Entries("tab", "<name>")`: each entry is `(text, factory)`. Call `factory(panel)` once through
`addonhooks.Call` with the host's object for building widgets, and call what it returns each time the tab is shown.

7. **Developer mode.** `addonhooks.SetDeveloperMode(True)` runs untrusted addons, but only while the server you are
   connected to is local (`127.0.0.1`, `10.x`, `192.168.x`, `172.16-31.x` or `localhost`; tell the module with
   `addonhooks.SetServer(host)`). Switch it on from a start argument only, never from a setting or the server.

## Channel

`client/python/addonchannel.py` is the client's side of the addon channel (`channel.md`). Copy it next to `addonhooks.py`;
it imports `addonhooks`. In your packet layer register the server-to-client packet (variable size, game phase only) and
pass the bytes after the head (`session`, `message`, data) to `addonchannel.Receive(payload)`. Provide the sender with
`addonchannel.SetSender(function)`: `function(session, message, data)` builds the head, sends the packet and returns true.
`addonchannel.SetOnTable(addonhooks.LoadAll)` loads the addons of every session table.

`Receive` reads each addon's `messages` from `addon/<id>/addon.json` in the pack (through `addonhooks.ReadPack`), so the
manifest must be in the client's packs. Where the Python has `hashlib.blake2b` (3.6 and later) it compares the manifest with
the hash in the table and uses the addon's messages only when they match; Python 2.7 does not check the hash.
Addon code gets its messages through `hooks.AddMessageHandler(callback)`, `callback(name, data)`, and sends with
`hooks.Send(name, data)`; the module function `addonhooks.on_message(addon id, name, data)` runs only the handlers of that
addon. A message 2 of session 0 ("switched off") calls `addonhooks.SwitchOff(id)`: the addon's entries are hidden and it
gets no messages until `Reset()`. Test: `python3 tests/python/test_client_channel.py` and the same with Python 2.7.

## Notes

- Source with a double underscore in an identifier or a string (except `__init__`) is refused before compiling. This is a
  second line of defence, not a sealed sandbox (`sandbox.md`); the boundary is review and signature.
- Limits per addon and kind: 16 entries; button text up to 64 characters.
- `addonhooks.Reset()` clears state, useful for tests and relogin.

## Packages

A client that receives `.m2addon` packages checks them before it unpacks anything, with the package reader of the core
(`m2mp/addon/package.h`, `package-format.md`): `Reader::open` with the trusted keys of the client, `setAddonId(id)`, then
`read` per file; every failure is an error code and the package is refused as a whole. A client that already has its own
M2PK reader can use that instead, as long as it applies the same path rule (`addon/<id>/`), size limits and
hash checks. Never run a file that was not read through `read`.

## Check

Run `python2 tests/python/test_client_hooks.py` and `python3 tests/python/test_client_hooks.py`. In the client: an addon
with a `button_minimap` button shows the button, a click calls the callback, and an addon whose callback raises five times
loses its entries while the others keep working. The example addon `examples/hello` has no client part; write a small
`client/main.py` with `Register(hooks)` to test.
