# Addon channel

One packet pair carries every addon's messages between client and server: client to server and server to client, only in
the game phase, with a dynamic size. The packet numbers belong to the host. The core (`core/include/m2mp/addon/channel.h`)
builds and checks the payload; the host adds its packet header and passes the payload in and out.

## Packet

Head `{u8 header, u16 size, u16 session, u16 message}`, then the fields; `size` is the length of the whole packet, so the
payload below is `size - 3` bytes. The M2MP host uses `HEADER_CG_ADDON` 128 (client to server) and `HEADER_GC_ADDON` 148
(server to client) in its shared protocol header; another host picks two numbers that are free in both of its packet lists.
A client or server that does not know the packet does not send or accept it, so a client without the channel simply does
not take part.

## Payload

`u16 session, u16 message`, then the fields, little endian, no padding, no nesting. The data must be used up exactly.

- **Session 0 belongs to the core.** Message 1 is the table of the active addons (`u16 count`, then per addon `u16 session`,
  `u8 length` and the id, `u8 length` and the version, 32 bytes manifest hash). The server sends it at every entry into the
  game phase, also after a map or core change; a session number is valid until the next table. Message 2 (`u16 session`)
  says an addon was switched off: the client hides its buttons. A new table clears this; the server repeats message 2 for
  every addon that is still off.
- **Sessions** of addons start at 1 in the order of the resolution.
- **Messages** are declared in the manifest under `messages`: a name, a direction (`cg` to the server, `gc` to the client) and
  typed fields. Message numbers are the positions of the names in alphabetical order, starting at 1.
- **Field types:** `u8 u16 u32 i8 i16 i32`, `str<n>` (`u16` length, at most n bytes, valid UTF-8, no NUL) and
  `list<n>:<type>` (`u16` count, at most n elements of a simple type).

The server sends the table with a BLAKE2b-256 hash of each `addon.json`; a client that has the same file in its pack and a
hash function compares them and uses an addon's messages only when they match. An addon without the right `net.messages` is
listed in the table but has no messages.

The manifest list is read by `ParseManifest` (`Manifest::messages`). `ChannelAddons(order, manifests)` turns the manifests
of the load order into the input of `Channel::SetAddons`: one entry per addon with its id, version and messages; the host
adds the manifest hash. Subscribing to the event `message` (see [events](events.md)) is how a quest receives the messages
sent to the server; the manifest field is described in [manifest](manifest.md).

## Limits

- At most 4096 bytes of payload.
- A token bucket per player and addon: 20 messages a second, peak 40; and 60 a second over all addons of the player.
- Thrown away, not answered: unknown session, unknown message number, a message in the wrong direction, short, long or
  malformed data. The host logs this at most once a minute per player. Bots get no table and no messages.

## Client

The packet goes to the client's Python module `addonchannel` (`client/python/addonchannel.py`, see
[client integration](integration-client.md)): `Receive(payload)` reads the table (session 0, message 1), the "switched off"
message (session 0, message 2) and the messages of the addons. It decodes them with the messages of the addon's manifest
(`addon/<id>/addon.json` of the pack) and calls `addonhooks.on_message(addon id, name, data)`, which runs only the handlers
the addon registered with `hooks.AddMessageHandler(callback)`. `hooks.Send(name, data)` encodes a message of the addon and
hands it to the network. Anything that does not fit (unknown session or number, wrong direction, wrong size, type or
text) is thrown away.

## From the quest

A message to the server reaches the addon as the event `message` (see [events](events.md)) with `event.name` and
`event.data` (read-only; numbers, texts, and lists as plain tables of numbers). `event.name` and `event.data` reach the quests of
the addon the message belongs to and no other. A notification is left out when a quest of the character is open (see
[events](events.md)).

`addon.send(name, table)` (right `net.messages`; a function the host adds to its rights table) checks the fields against the
manifest and sends to the character of the running quest. It returns `true`, or `false` and a reason when the table does
not fit the message, the message is not one to the client, or the character cannot receive it (a bot, or not in the game).
A call from a quest that is not an addon quest raises an error. Sending to other characters is not part of API level 1.
