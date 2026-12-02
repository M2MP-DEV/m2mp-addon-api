# Porting notes

The core does not copy code from any game source. For each source the adapter names the functions it hooks and the lines
it inserts.

## Number blocks

Block `n` (1 to 999) of an addon gets item and mob numbers `1,000,000 + (n - 1) * 1000` to `+ 999`; block 0 is a
development block `999,000` to `999,999`. Refine sets use `50,000 + (n - 1) * 10` to `+ 9` (block 0: `49,990` to
`49,999`), affect types `20,000 + (n - 1) * 10` to `+ 9` (block 0: `19,990` to `19,999`). Check that every table column
that holds an item or mob number is wide enough (32 bit) and that no code truncates them to 16 bit.

## Proto reload (checklist)

1. Read item, mob and refine tables into new containers in one consistent snapshot, with the revision of the applied
   addon state.
2. Check before swapping: no duplicate numbers, fewer than 65,536 rows per table (if the packet counts are 16 bit), every
   number of the addon range inside an allocated block, every reference of an addon item (refine set, refined item)
   exists, mandatory fields set, revision as expected.
3. Swap only on success; on failure keep the old tables and report the first problems to every core.
4. In the game core: an item whose proto went away keeps a blank proto instead of a null pointer (same number, name,
   size and stack; no type, no wear flags, no values; anti-flags for drop, sell, trade and shop). Rebuild every map that
   points into the old prototype vector.

## Places that must refuse an unavailable item

Use, equip, trade, sell to a shop, private shops and auctions, mail, guild storage, drop, refine, crafting and
combining, bonus changes. Moving it inside inventory and storage stays allowed so players can make room.

## Lua versions

The sandbox needs `lua_setfenv` and the count hook (Lua 5.0 and 5.1). Lua 5.2 and newer replace `setfenv` by `_ENV`
and are not targets of API level 1.
