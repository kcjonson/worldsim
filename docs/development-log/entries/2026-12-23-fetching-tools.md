# 2026-12-23 - Colonists go and get the tool their work needs

## Summary

A colonist whose work needs an axe goes and gets one: off the ground, out of a storage container, or from a colonist who is awake and has one to spare. Every place that tells the player a tool is missing says so only when there is none to be had. This is WOR-1568.

## Details

- `<have tool="source" fetch="get_tool"/>` as the first step of a cut's chain names the chain that gets the tool. The option is the cut's own: it names the tree, scores the whole walk by way of the tool, and reads "Cutting ... for Wood" from the first step. If the tool is gone when he gets there he looks for another, and failing that the cut ends.
- The tool is his own once taken. It uses none of the room the goods need, and nothing hauls it.
- `<from holder="tool"/>` adds tools other colonists have to the places the query looks. `toolsToSpare` (`SpareTools.h`) is the one rule for whose may be taken, read by the decision, on the walk, and again at the taking: nothing from a sleeper, no tool of two hands, none he carries for somebody else, and one kept back while his work cuts with it.
- "While his work cuts with it" runs from setting out until the goods are in. That is what stops two fellers passing one axe to and fro: over 25 trees it changed hands 0 times, and 21 times with the rule taken out.
- Whoever has the tool is followed as he walks. If he lies down or sets out to cut with it first, the trip ends as it does for a tool already taken.
- The spare tools are listed once an update, for everybody who decides in it, and only if somebody lacks one. A decision asks the same queries in a colony of 3 and of 40.
- `ObtainableTools::couldHave` answers "could he hold or get one" for the crafting and storage dialogs, the station panel, the Tasks list, marks, and the work table's reasons. It leaves out what changes from one moment to the next: who else is on his way to it, whether he has room for it now, how far it is, whether he can reach it, and whether its holder is asleep or at work with it. An axe on a sleeper's belt isn't missing; the work table calls that row not ready.
- Marks are walked nearest first from the tool he would get, not from where he stands. A tool far off counts against each tree by the whole way.
- The search runs once a decision for each kind of tool, and not at all for a colonist who has it or a colony whose work takes none. Beside the branch before it, 60 random colonies in which nobody needs a tool or everybody holds one do and are offered exactly the same.
- A hauled axe becomes his own when the work he drops the haul for cuts with it and he has no other. It was set down at his feet and picked up again at first.
- The loader refuses a tool fetch anywhere but at the head of a cut that has that tool, and one whose take can't take what its query finds.

## Related Documentation

- [Queries and chains](../../technical/queries-and-chains.md)
- [Equipment: getting a tool for work](../../design/game-systems/colonists/equipment.md#getting-a-tool-for-work)
- [Provisioning](../../technical/crafting-provisioning-architecture.md#5-provisioning-model-goal-driven-availability-resolved)
- Scenarios [02](../../testing/scenarios/02-stock-storage-container-with-wood.md), [29](../../testing/scenarios/29-crafting-dialog.md), and [37](../../testing/scenarios/37-colony-orders.md)

## Next Steps

Owners of tools: whose axe may be taken goes in `toolsToSpare`.
