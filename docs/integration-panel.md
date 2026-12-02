# Panel integration

The project has no panel. It offers command line tools (Python 3.10 or newer; `pack.py`, `install.py` and `index.py`
need `PyNaCl` and `zstandard`) and file formats. A panel is a web page or program that calls them. The panel is the only
writer of `state.json`; every game core writes only its own `status/<core>.json`. Files are written to a temporary name
and renamed.

## Addon folder

```
<addons folder>/
  state.json                 written by the panel (format 1: revision, per addon version, state, blocks, approved_permissions, pending, settings)
  status/<core>.json         written by each core: result per addon (loaded, pending_restart, rejected, with a reason)
  packages/<id>/<version>.m2addon
  unpacked/<id>/<version>/   the package unpacked
  backup/<id>/<time>/        state.json before each change
  retained/<id>/             data kept after remove
```

## Calls

| Task | Call |
|---|---|
| Install or update a package | `python3 tools/install.py install <addons folder> <package> --keys <public key file>` (`--allow-unsigned` for development packages) |
| Roll an addon back | `python3 tools/install.py rollback <addons folder> <id>` |
| Remove an inactive addon | `python3 tools/install.py remove <addons folder> <id> [--delete-data]` |
| Preview what an activation would refuse | `python3 tools/resolve.py <addons folder> [--api N] [--host-systems <file>]` |
| Validate settings | `tools/settings.py check <settings.json>`, or import `settings` and call `validate()` |
| Wiki and guide texts for a web page | `python3 tools/wiki.py show <addons folder> <language>` |
| Merge data layers over a base | `python3 tools/apply.py lines <addons folder> --base-dir <folder> --out <folder>` (example kind); a host builds its own on `apply_layers()` and `write_set()` |

`install` verifies the package, unpacks it, copies it to `packages/`, and enters a new addon in `state.json` as
`installed`. Switching it on is the operator's decision. When an update asks for rights that are not approved yet, the
addon does not load until they are. `resolve.py` prints the load order and, for every refused addon, a reason that
starts with a code (`integrity`, `api`, `permission`, `block`, `dependency`, `conflict`, `group`, `cycle`).

## What a panel must do

- Show the rights an addon asks for with their review levels (`rights.md`) and require the operator's approval before
  it writes them to `approved_permissions` and sets the state `active`.
- Ask before switching off an addon that others depend on: run `resolve.py` on the proposed state first.
- Render settings from the addon's `panel/settings.json` (types `bool`, `int`, `range`, `enum`), validate them with
  `settings.py` on every change and write the clean values into the addon's entry in `state.json`. Never trust the
  page alone for limits.
- Increase `revision` in `state.json` with every change. Cores compare it with the revision of the proto tables.
- Show `status/<core>.json` so the operator sees `pending_restart` and refusals.
- Trust only keys the operator entered; a marketplace index is checked with `tools/index.py verify` (`marketplace.md`).
- Put wiki text through `wiki.py` (it strips markup and foreign links) before showing it on a web page.

## Check

Install `examples/hello` unsigned, approve `data.texts` and `data.wiki`, set it `active`, run
`python3 tools/resolve.py <addons folder>`: `hello` is in the order and not in the refusals.
