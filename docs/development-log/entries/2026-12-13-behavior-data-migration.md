# 2026-12-13 - Behavior data migration: everything a colonist does on purpose is data

## Summary

The behavior data migration is done to the end of its plan's main line. Everything a colonist does on purpose (meeting a need, colony work, idling, a player's order, a low-mood episode) is a chain of steps in XML under `assets/config/` and the creature's folder, its targets picked by queries, its actions entries that name engine effects with their values. The hand-written option builders, start routines, factories, and the closed lists `TaskType`, `ActionType`, and `NeedType` are deleted. The engine underneath (arbitration, claims, routing, hands, the goal systems) is the one that ran before, kept and reshaped.

The spec is [Queries and chains](../../technical/queries-and-chains.md) and the plan [Behavior data migration](../../technical/behavior-data-migration.md), both written on 2026-11-17. Five behavior changes the plan lists (tickets 25, 27, 28, 29, and 42) are not built; see Next Steps.

## Details

Every path moved with its existing tests as the contract, ported by the plan's rules, and `scripts/test-assertions.mjs` checked each PR for dropped assertions. The old code for a path went in the change that moved it.

### Phase 0: preparation

| PR | Ticket | What |
|---|---|---|
| #511 | 1 | Fixes in the other docs: the ladder by rung name, the `low_mood` rung, needs from the creature's behaviors |
| #517 | 2 | Scenarios for sleep, relieving, and the pull between storage containers; the relief-spot test |
| #518 | 3 | `BM_NeedDecision`, `BM_IdleDecision`, and the vision bench |
| #512 | 4 | `scripts/test-assertions.mjs`, the assertion-count guard |
| #506 | 5 | Mood as summed need costs |
| #513 | 6 | `GoalType` on goals in place of the task type |
| #514 | 7 | The human's asset folder, `assets/world/creatures/Human/` |
| #524 | 8 | The human's config moved into its folder, found by root element |

### Phase 1: the engine

| PR | Ticket | What |
|---|---|---|
| #533 | 9 | Entry loaders for behaviors, actions, work, orders, facts, and arbitration; `task-chains.xml` and `TaskChainRegistry` deleted |
| #538 | 10 | The named ladder; `<TaskTiers>` deleted |
| #536 | 11 | Action entries as the one source of action values; `ActionTypeRegistry` deleted |
| #535 | 12 | Facts and queries, the definition cache, the per-definition spatial index |
| #540 | 13 | One primitive per effect kind, every action entry resolved at load |
| #544 | 14 | The chain runner on `Task` |
| #550 | 15 | Chains in the decision |
| #555 | 15a | Conditions on `<satisfiedBy>`, `<idle>`, and query rows |

### Phase 2: needs as data

| PR | Ticket | What |
|---|---|---|
| #556 | 16 | Need entries load: levels, drains, and `<moodCost>` rows from the behaviors |
| #558 | 17 | Enjoy nature, the first need met end to end by a chain |
| #561 | 18 | `NeedsComponent` as the creature's own need list, up to 16 |

### Phase 3: the existing needs

| PR | Ticket | What |
|---|---|---|
| #564 | 19 | Wash |
| #570 | 20 | Drink |
| #575 | 21 | Relieving (bladder, bowels, both) |
| #578 | 22 | Sleep, a bed before the ground |
| #569 | 23 | Food services extracted, no behavior change |
| #588, #592 | 24 | Eat and gather food; the need task machinery and `kActionableNeeds` deleted |
| #626 | 26 | Sleep pays as it goes, landed with the 8-hour sleep |

#572 added the arrival re-check, which relief reads to decide on arrival whether it covers both needs.

### Phase 4: idle and orders

| PR | Ticket | What |
|---|---|---|
| #594 | 30 | Wandering as `common/wandering`'s idle row; the wander option and `generateWanderTarget` deleted |
| #582 | 31 | `<order>` entries, the `player_order` rung, `relieve_here` |
| #574 | 32 | Colony membership as engine state, `<leave_colony/>` |

### Phase 5: colony work

| PR | Ticket | What |
|---|---|---|
| #596 | 36 | Work services extracted, no behavior change |
| #573 | 37 | Work categories as `<category>` entries; `legacy/work-types.xml` and `WorkTypeRegistry` deleted |
| #597 | 33 | Place packaged, the first `<work>` entry |
| #598 | 34 | Deconstruct |
| #599 | 35 | Build, with the builder spots as a query |
| #601 | 38 | The site clear |
| #602, #603, #604, #605, #606, #607, #608 | 39, 40 | The gathering (cut, pile haul, carry-in) and the pull between storage containers, built in stages on test entries and shipped together in #608 |
| #609 | 41 | The craft; the last hand-written option and the factory layer deleted |

From #609 on every option the decision offers is a chain's.

### Phase 6: low-mood behaviors (ticket 43)

New behavior, not a parity move, each stage signed off by the owner: #610 (stage 1: load checks, row conditions, mood), #611 (stage 2a: the roll, the episode on the `low_mood` rung, relief, affinity), #612 (stage 2b: `count_of`, facts on the target, the end forms), #624 (stage 2c: cooldowns, baseline affinity, an episode taking a colonist from direct control), #632 (an episode takes its target from a holder on a lower rung; `low_mood` is the one rung marked `bumps`), #639 (groundwork for what the player sees), #644, #648, and #651 (the shipped behaviors), #657 and #659 (social behaviors as bursts), #664 (tendencies in the Bio), and #668 (fixes from the scenario pass).

### Phase 7: retire what is left (ticket 44)

| PR | What |
|---|---|
| #667 | `TaskType`, `ActionType`, `kActionTypeNames`, `ClaimHolder::taskType`, `EvaluatedOption::taskType`, and `classifyTier` deleted; a task is active while its chain is, an action while it holds its entry's values |
| #673 | `NeedType` deleted; two equally pressing needs go in the order of the creature's own need list (a behavior change the owner signed off) |
| #676 | The target variant on `Action` named by what each struct holds: `ActionRowTarget` with `TakeSource`, `PutReceiver`, `WorkedBlueprint`, `CraftAtStation`, and `PackagedThing` |

What ticket 44 did not verify, as #667 records it: no scenario scripts were run (the plan's "must pass" names the full scenario list), and perf was not timed because the machine read busy at the pre-capture check, so the decision loop's cost is left to the nightly batch. #673 was not timed either, for the same reason.

### Ticket 45: the docs

#679. The docs brought to the code on `main`: `config-loading.md` (the seven rungs the decision ranks on, `low_mood` among them; what the load hands the game; row conditions compiled at load), `main-loop-timing.md` (the per-update caches, the claim index's readers, the switch gate by rung), `task-claims.md` (function names: the carry-in, the craft's slot claim, cargo handed between legs, the source queries), `colonist-task-arbitration.md` (the ladder with `low_mood`, the classification by root goal), and the stale names in `priority-config.md`, `decision-trace.md`, `crafting-provisioning-architecture.md`, `interruptable-crafts.md`, `sim-cli.md`, `queries-and-chains.md`, and the plan's own "What exists now".

## Related Documentation

- [Queries and chains](../../technical/queries-and-chains.md), the spec
- [Behavior data migration](../../technical/behavior-data-migration.md), the plan and each ticket's record
- [Config loading](../../technical/config-loading.md), [Task claims](../../technical/task-claims.md), [Colonist task arbitration](../../technical/colonist-task-arbitration.md), [Main loop timing](../../technical/main-loop-timing.md)
- [Mood](../../design/game-systems/colonists/mood.md), the low-mood behaviors' design
- [Interruptable crafts](../../technical/interruptable-crafts.md)

## Next Steps

- The behavior changes the plan lists, each after the owner's sign-off, none built: the urgent-need rung (ticket 25; the ladder has `urgent_need` but the decision ranks nothing on it), eating to full at a place to eat (27; Hunger's rows are still `eat_from_pack` and `fetch_food`), food preference (28; `human/food_to_eat` weighs distance and nothing about the food, and the fact `against_diet` is unanswered), sampled relief spots (29; `human/place_to_relieve` still draws on `place="grid"`), and interruptable crafts (42).
- The scenario pass ticket 44's "must pass" names, and the perf check, which the nightly batch covers.
- Marking the plan complete and archiving it, once the owner confirms.
