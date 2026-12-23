# 2026-12-22 - Cutting without hauling

## Summary

A colonist who may cut but not haul leaves the goods where he cut them and goes on cutting (WOR-1579). Any colonist sets down an armful before he starts work that doesn't move it, so nobody chops through the day with the first tree's wood in his arms (WOR-1581). With both, a chopper, a hauler, and a crafter can each do their own part.

## Details

- `<chain id="cut_and_carry_in" withoutHauling="cut_and_leave"/>` names the leaving chain in the data, for goal cuts and marked cuts alike.
- The leaving cut claims the plant and nothing toward the goal. The first design kept an in-flight claim until the goods landed; it kept a crafter waiting for a tree with the wood in the box beside him, so choppers are held to the need by counting instead: what the goals want, less what is stored, lying, or being cut to be left. The count is made once an item a decision.
- Goods count only if someone the player lets carry them can get to them, and within the distance work is done over. Reading the chopper's own reach would have been cheaper and wrong: he never goes for goods, so he never learns that there is no way to them.
- Stored goods are counted by the rules that move them: all a storage container holds for a bench or a site, what it has past its minimum for another storage container short of its own ([A storage minimum is refilled to](./2026-12-22-storage-minimum-restocks.md)). Before a short one ranked above the rest, a storage container that asked for nothing took every load and the choppers felled the forest for the one that did.
- A chopper at his tree decides every frame, and with 200 piles about that was 1,557 stand-point searches and 155,000 key compares a frame. Piles are now counted only for a cut to be left and only until the need is covered, and whether there is a place to stand beside a pile is kept until the mesh, its obstacles, or a wall changes: 20 searches and 4 compares in the same scene, 9 once the colonists had been about for ten seconds.
- The yield of a cut to be left never passes through his pack. It did at first, and a chopper with a full pack cut the same rock over and over, lifting nothing and leaving nothing.
- A landed pile goes into the memory of whoever stands where it was let go (`rememberLandedPile`), as sight could take five updates to find it.
- A chopper with more marks to cut sets each tree's wood down at the stump and hauls once the marks are done. He would otherwise have to break off committed work for stocking, which a rung never lets him do.
- Goods he already has when the last way of carrying them is forbidden are set down at the next decision. A delivery under way finishes; food and tools stay on him.

## Related Documentation

- [Queries and chains: cutting without hauling](../../technical/queries-and-chains.md#cutting-without-hauling)
- [Work priorities](../../design/game-systems/colonists/work-priorities.md)
- [Scenario 43](../../testing/scenarios/43-work-priorities.md)

## Next Steps

The table's screen, and fetching the tool a cut needs.
