# 2026-12-23 - Colonists go and get the tool their work needs

## Summary

A colonist whose work needs an axe goes and gets one, off the ground or out of a storage container, and it is his from then on. Every place that tells the player a tool is missing says so only when there is none to be had. This is WOR-1568.

## Details

- `<have tool="source" fetch="get_tool"/>` as the first step of a cut's chain names the chain that gets the tool. The option is the cut's own: it names the tree, scores the whole walk by way of the tool, and reads "Cutting ... for Wood" from the first step. If the tool is gone when he gets there he looks for another, and failing that the cut ends.
- Holding is owning until tools have owners of their own. A tool on a colonist is his, and nobody else takes it or counts on it. It uses none of the room the goods need, and nothing hauls it. The first form of this change let a colonist take an axe from another who wasn't using it; Kevin ruled that tools aren't passed around, and all of it came out.
- A tool he carries as goods isn't his (`holdsOwnTool`, ChainClaims.h). When something else comes up it is put down like any goods, and the storage goal it was for opens again; if what comes up takes such a tool and he has none, he keeps it instead (`ActionSystem::keepLeftTool`).
- A loose axe a far Shelf also wants used to go to the Shelf first and come back out for the trees. Past 60 m two trips score the same for distance, so the older goal won. The haul now ranks after a cut that would take its tool from that pile (`rankToolHauls`), unless the player's numbers put the haul's row first.
- A crafted tool goes in a storage container within reach, else on the ground beside the station. It used to end up in the crafter's hands, belt, or pack, where it would now have been his for good, though he may be forbidden to fell.
- A feller laden to his limit still puts his axe in the pack when an armful wants his hands. With every belt slot and pack slot taken he lays it down and fetches it again, and in between somebody else can take it: WOR-1589.
- `ObtainableTools::couldHave` answers "could he hold or get one" for the crafting and storage dialogs, the station panel, the Tasks list, marks, and the work table's reasons. It leaves out what changes from one moment to the next: who else is on his way to it, whether he has room for it now, how far it is, and whether he can reach it. The work table says those once nobody has moved: no room, or nobody can reach it. While others are getting every axe there is, a colonist's own line says he has none.
- A mark asks who may do its row of work too, so an axe on somebody forbidden to fell leaves it waiting for a tool, as the row's "Missing Axe" says. The dialogs still don't.
- Marks are walked nearest first from the tool he would get, not from where he stands. A tool far off counts against each tree by the whole way.
- The search runs once a decision for each kind of tool, and not at all for a colonist who has it or a colony whose work takes none. Beside the branch before it, 60 random colonies in which nobody needs a tool or everybody holds one do and are offered exactly the same.
- The marks' watch goes through the colony's packs once an update for all the kinds of tool its marks wait on, and reads only the marks a change can touch: those waiting for a tool of that type when somebody gains one, the others that take it when somebody loses one.
- The loader refuses a tool fetch anywhere but at the head of a cut that has that tool, and one whose take can't take what its query finds.

## Related Documentation

- [Queries and chains](../../technical/queries-and-chains.md)
- [Equipment: getting a tool for work](../../design/game-systems/colonists/equipment.md#getting-a-tool-for-work)
- [Provisioning](../../technical/crafting-provisioning-architecture.md#5-provisioning-model-goal-driven-availability-resolved)
- Scenarios [02](../../testing/scenarios/02-stock-storage-container-with-wood.md), [29](../../testing/scenarios/29-crafting-dialog.md), and [37](../../testing/scenarios/37-colony-orders.md)

## Next Steps

Owners of tools (WOR-1589): a fetched tool lands in one place in the code, `seat` in `HarvestActions.cpp`, which is where its owner is set.
