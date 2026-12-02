# Addon channel

One packet pair carries every addon's messages between client and server: client to server and server to client, only in
the game phase, with a dynamic size. The packet numbers belong to the host. The core (`core/include/m2mp/addon/channel.h`)
builds and checks the payload; the host adds its packet header and passes the payload in and out.

## Payload

`u16 session, u16 message`, then the fields, little endian, no padding, no nesting. The data must be used up exactly.

- **Session 0 belongs to the core.** Message 1 is the table of the active addons (`u16 count`, then per addon `u16 session`,
  `u8 length` and the id, `u8 length` and the version, 32 bytes manifest hash). The server sends it at every entry into the
  game phase, also after a map or core change; a session number is valid until the next table. Message 2 (`u16 session`)
  says an addon was switched off: the client hides its buttons.
- **Sessions** of addons start at 1 in the order of the resolution.
- **Messages** are declared in the manifest under `messages`: a name, a direction (`cg` to the server, `gc` to the client) and
  typed fields. Message numbers are the positions of the names in alphabetical order, starting at 1.
- **Field types:** `u8 u16 u32 i8 i16 i32`, `str<n>` (`u16` length, at most n bytes, valid UTF-8, no NUL) and
  `list<n>:<type>` (`u16` count, at most n elements of a simple type).

## Limits

- At most 4096 bytes of payload.
- A token bucket per player and addon: 20 messages a second, peak 40; and 60 a second over all addons of the player.
- Thrown away, not answered: unknown session, unknown message number, a message in the wrong direction, short, long or
  malformed data. The host logs this at most once a minute per player. Bots get no table and no messages.

## From the quest

A message to the server reaches the addon as the event `message` (see [events](events.md)) with `event.name` and
`event.data`. `addon.send(name, table)` (right `net.messages`; a function the host adds to its rights table) checks the fields against the manifest and sends to the
character of the running quest. Sending to other characters is not part of API level 1.
