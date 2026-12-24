# 2026-12-23 - Colonists change clothes

## Summary

Told what to put on and what to take off, a colonist does it between jobs: walks to each garment, puts it on, and puts away what came off. Packs and armour come off to sleep and go back on in the morning. Nothing in the game chooses clothes yet; the dev verb `dress` is the only one that asks.

## Details

### One entrance

`changeClothes` (`libs/sim/ecs/ClothesChange.h`) takes a colonist and a list: put this on for this condition, take that off. Whoever chooses (WOR-1603 "Colonists choose their clothes and change when it's worth it") calls it and nothing else. The list is a component, `ClothesChange`, so an urgent need can cut in and the rest is done after. The condition a garment went on for is `UniqueItem::putOnFor` and goes when it comes off.

### Chains, not code

`assets/config/behaviors/human/dressing.xml` has the four chains and `assets/config/actions/dressing.xml` the actions with their times. A `<changeClothes>` row names the chains, the rung, and how far what came off is carried. The engine side is two effects, `<wear>` and `<undress>`. Whether a garment is armour or a pack is in its own definition.

### Where a thing goes

`whereItGoes` (`libs/sim/ecs/WhereItGoes.h`) answers it once: on them if nothing else fills the slot, their own container, a shared one, on them if there's room at all, the ground. WOR-1588 "Personal storage: a container given to someone, and where their things go" extends it.

### Making room

Making room for goods used to drop or store whatever was in the pack. It now passes over what is somebody's, so nobody loses a shirt because the colony wanted wood carried.

### To bed

The sleep chains take packs and armour off first and lay them beside the sleeper. A pack's contents stay with it on the pack's own item, in a component of its own (`LaidByPack`), so no storage list, haul, or craft of the colony's sees them. They come back when the pack does, and land beside it if the owner dies, leaves, or gives the pack away.

The pack's owner takes food and tools out of it where it lies, by the path everything else is fetched by: `<from container>` lists it for them and nobody else. A first version had them put the pack on to eat. That sent a tired and slightly hungry colonist up and down all night, ended a player's order, and passed over nearer food.

They dress when they are up to stay up. One who would only go back to bed isn't dressed, and one who gets up for work dresses first.

### When it can't be done

With no hand or slot free for a garment, one thing of theirs is set down and picked up again after. A step that can never be done ends with a log line, so nothing waits for good.

`Task::boundForSleep` used to look at the next action only. It now asks whether a sleep is still ahead in the chain, so it holds through the undressing.

## Related Documentation

- `docs/technical/queries-and-chains.md` ("Changing clothes")
- `docs/technical/physical-stack-inventory.md` ("Worn")
- `docs/design/game-systems/colonists/clothing/dressing.md`
- `docs/testing/scenarios/51-colonists-change-clothes.md`

## Next Steps

The choice of what to wear (WOR-1603 "Colonists choose their clothes and change when it's worth it").
