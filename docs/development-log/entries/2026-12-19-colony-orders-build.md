# 2026-12-19: Colony orders, the build

## Summary

The player can mark trees, plants, and rocks to chop, harvest, or mine, one at a time from the selection panel or many at once with an Orders menu tool, and the colony does the marked work on the committed_work rung. A mark shows as a badge, or as the asset's own drawn mark (the Oak wears a sign nailed to its trunk). A foundation clears its footprint through marks it owns. The first wild animal, the Red Deer, can be hunted, and leaves a carcass that storage hauls. Seven PRs, each through three reviews, fix rounds, and a delta review.

## Details

- PRs, in merge order:
  - #746, Red Deer (WOR-1474): `ecs::WildAnimals`, herds placed per chunk, wander and graze. Deer generate no nav mesh; they only step on ground a colonist's served disc already covers.
  - #747, marks in the sim (WOR-1470): `MarkRegistry` and `MarkSystem`, a mark is a `GoalType::Marked` goal, `marks.xml` order kinds, MarkBonus 60, and a `marked` weigh of 300 in `cut_for_goal`. Wait states are unseen, needs_tool, not_ripe and unreachable. Dev verb `mark` and the `what=marks` view.
  - #754, selection panel and badge (WOR-1471): one button, Chop or Cancel chop, never both. `MarkMarkers` draws a kind-coloured plate; a waiting mark is a dark plate with a coloured rim, and its reason ("Needs: Axe", "Not ripe") shows on hover. Theme tokens `mark-chop`, `mark-harvest`, `mark-mine`, `mark-hunt`, and axe, hand, pick and bow glyphs.
  - #753, region marks (WOR-1476): a foundation owns marks and stays a keep-clear area until building starts. A mark has an owner (player, region, or both), `reparentGoal` moves the goal, and `followMovedRoots` re-files in-flight claims with it. `clear_site` and `GoalType::Clear` are deleted.
  - #751, asset-drawn marks (WOR-1473): an SVG `mark-<kind>` group, a Lua `mark` global, or a `<marks>` declaration, with the mark kind in the template key. The asset's mark is drawn at every zoom; the badge stands aside while it reads at 24 px or more. Marked variants prewarm in a background batch, so load time is unchanged.
  - #755, order tools (WOR-1472): the Orders menu, a rectangle drag sharing `RectangleGesture` with the drawing tools, click to toggle, Ctrl to unmark, and Cancel. The drag is anchored in the world; the preview shows dashed badges and a count label ("Chop 8 trees") from a new `<noun>` on every harvestable.
  - #752, hunting (WOR-1475): `MarkTarget` is a variant of a placed thing or a mover. A `<kill/>` effect row, `holds="target"` action data, and the carcass dropped through the resource drop path. Sighting windows are `InSight` (1 game minute) and `RecentSighting` (30). A hunter who finds the deer gone forgets the sighting.
- Calls made in the build:
  - The marked weigh reaches 300 m, so a marked source wins over a closer unmarked one.
  - Hunting takes about 20 game minutes, and the carcass is Food with a stack size of 1.
  - Site clears take their skill from the action (Harvesting), and the card reads "Chopping".
  - Gathering and Food are interim work rows until the priorities table.
  - Hunt is hidden in the Orders menu until the tools can find animals.
- Found on the way:
  - An uninitialized `GoalTask::destinationEntity` made every mark from one box share a goal (fixed in #747).
  - A creature mark queued a drawn-mark change, which only placed things have (caught in #752's merge).
  - `GameScene.cpp` outgrew MSVC's Debug object section limit; it compiles with `/bigobj`.
- Scenario: `docs/testing/scenarios/37-colony-orders.md`. A regression pass on b431f2207 passed the wild animal, hunting, single order, asset-drawn and order tool sections. Not run: the Ctrl steps (no Ctrl in `/api/input`), the oak "Needs: Axe" step (`give` cannot take a tool away), and the asset-manager step. Failed: the Mine step, since no rock could be marked (WOR-1489). Badges also crowd into one blob at the farthest zoom over a dense marked forest (WOR-1490).

## Related Documentation

- [Colony orders](../../design/game-systems/world/colony-orders.md)
- [Colony orders, technical](../../technical/colony-orders.md)
- [Colony orders spec entry](./2026-12-19-colony-orders-spec.md)

## Next Steps

- WOR-1485: Hunt in the order tools and panel, the deer's noun, and a badge that follows the animal.
- WOR-1486: Ctrl and other modifiers in salal's `/api/input`, so the Ctrl steps can be scripted.
- WOR-1489: make the Mine order reachable on a real rock.
- WOR-1490: badge density at far zoom.
- A Gathering > Clear areas work row, once the priorities table lands.
