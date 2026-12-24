# 2026-12-23 - Garments are things

## Summary

Every garment a colonist wears is an item now, with an id, colours, and an owner that stay with it on the body, in a pack, or in a Storage Box. Colonists look as they did. Nobody changes clothes yet, and a garment lying on the ground wasn't drawn until [A garment by itself](./2026-12-23-garment-alone.md).

## Details

### Worn is a place

What a colonist has on is `Inventory::worn`, one unique item a garment, innermost first. The item faults, the items view, and the end of a destroyed colonist's things all cover it. The `Worn` component is gone; how a set of garments looks is a plain value, `WornLooks`. Worn clothes don't count toward what somebody carries.

`putOn` and `takeOff` (`libs/sim/ecs/Wearing.h`) are the only ways on and off, and `wouldComeOff` says what a garment clashes with before it goes on. Both give back goods, so whoever calls them settles where a garment goes. Putting one on makes it the wearer's.

### Colours

A garment keeps the colours it was made in as a component of its own, `GarmentColors`. That can be deleted whole when the material decides the colour.

### Landing

Looks are rolled from a colonist's entity id, and a garment takes an id too, so `GameScene::spawnColonists` spawns every arrival before it dresses any. A crew that lands together has the faces, bodies, and clothes it had before. A colonist spawned later gets a later id than they would have, so the dev verb gives somebody else from the second call on.

### Drawing

A figure's look is read again only when the ids it wears change. Before, every garment's name and colours were compared every frame.

### Definitions

The ten garments have a mass, one unit a stack, and the new category Clothing, which the Storage Box takes. A garment that isn't a one-hand item of that category, stacking to 1, is a validation error and isn't loaded.

### Storage dialog

With ten garments more than it had, the dialog's item list scrolls. It keeps room for the scrollbar, so no count sits under it.

### Dev verbs

`wear` takes `item=<id>` as well as `outfit=`, and `stow` puts a garment in a pack or a storage container.

## Related Documentation

- `docs/technical/physical-stack-inventory.md` ("Worn")
- `docs/public/data/garments.md`
- `docs/testing/scenarios/48-garments-are-things.md`

## Next Steps

A garment on the ground (WOR-1572 "Show a garment by itself from the front") comes before anything takes clothes off in play (WOR-1601 "Colonists put clothes on and take them off").
