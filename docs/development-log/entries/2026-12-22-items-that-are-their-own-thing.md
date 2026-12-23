# 2026-12-22 - Items that are their own thing

## Summary

An axe or a carcass is one thing now, with an id, a material, and an owner that stay with it from hand to belt, pack, storage container, and ground. Garments will be the same once they are items. Owners are only recorded so far; nobody is kept from using anything.

## Details

### One path

Every move of items goes through `Goods` (`libs/sim/ecs/Goods.h`): take, put, settle what didn't fit. Units can't be copied. Losing some, or joining two different items, is logged as an error in every build and asserts in Debug. Only `makeGoods` and the functions that lift from a slot, a pile, or a site's deliveries can fill one, and `spend` is the only way items end.

### The id

An item whose `stackSize` is 1 is an entity that only holds data (`UniqueItem`, `Owner`). Its id sits in the slot, the pile, or the goods that have it. `uniqueItemFaults` checks that each is in exactly one place, alone, and that nothing counted has an id. A destroyed holder ends what it held, and what a destroyed colonist owned is shared.

Test definitions that left `stackSize` at its default of 1 and meant a material have a real stack size now.

### Seeing them

Each is a row of its own in the selection panel and the personnel file, named with its material and its owner ("Primitive Axe, Stick (Ada's)"). The belt squares of the personnel file's Gear tab still show only an icon; "Gear tab: what's worn on each place, by layer, and why" (WOR-1606) redoes that tab. `/api/state?what=items` lists every one with its place and the faults. `/api/dev/give` takes `madeOf`, and `/api/dev/owner` sets an owner.

## Related Documentation

- `docs/technical/physical-stack-inventory.md` ("Items that are their own thing")
- `docs/public/data/asset-definitions.md` (`stackSize`)
- `docs/testing/scenarios/46-items-that-are-their-own-thing.md`

## Next Steps

Owners decide who may use a thing (WOR-1586 "Owners: a thing belongs to one colonist or is shared, and nobody else uses or moves it").
