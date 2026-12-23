# 2026-12-23 - The next craft on offer at once, and storage jobs that wait

## Summary

Two faults from the first end-to-end play of the supply chain. A crafter with an order for several turned to something else between two of them, and a storage container short of its minimum was missing from the Tasks panel while nobody could be offered the work.

## Details

- `CraftingGoalSystem` looks at every station each 60th frame. A craft that ended left up to a second in which the order wanted nothing, as its supply goals had closed with the last inputs. `ActionSystem` now tells it that a craft ended (`craftEnded`), and it looks at that one station at the next frame, before anybody decides. The poll keeps its frames, and every other station waits for it as before.
- `refillWaits` (`WorkRowStats.h`) says what a storage container short of a minimum waits on, from the counter and the judgement the work table uses, so the panel and the table can't disagree about a piece. Each container is asked as if the stock were for it alone: the table deals one pile to one container, and the second would have read that nobody knows of any. Each item is judged by itself, and work on one doesn't hide that another waits: a row that is worked says so in its status, and what waits beside it, with why, in its detail. A cut asks for what the known goods don't make up.
- The line is the minimum. It is what the player asked for, so a container short of one is waiting work whatever anybody knows. A rule with none takes what turns up, and listing those would put a row in the panel for every container with room.
- The panel refreshes five times a second, so the whole count isn't taken there. The waits read the stock and the colonists' memories only once a container is short of a minimum, or has one for a category, whose items are only known from what there is.
- "Waiting (no source found)" became "Waiting (no known source)", the storage dialog's words.

## Related Documentation

- [Task claims, Player-facing output](../../technical/task-claims.md#player-facing-output)
- [Provisioning model](../../technical/crafting-provisioning-architecture.md)
- [In-game, Tasks panel](../../design/ui/screens/in-game.md#tasks-panel)
- [Scenario 02](../../testing/scenarios/02-stock-storage-container-with-wood.md), [scenario 43](../../testing/scenarios/43-work-priorities.md)

## Next Steps

- A pile a colonist remembers and another has since taken counts as one unit to be had, in the table and so in the panel, until he looks at the spot again.
- `ConstructionSystem` polls every 30 frames, so a build whose last material has just landed, and a wall whose foundation is just done, still wait up to half a second.
