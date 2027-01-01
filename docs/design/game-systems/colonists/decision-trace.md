# Decision Trace System

**Status:** Design
**Created:** 2025-12-09

---

## Overview

The Decision Trace system captures **why** a colonist chose their current task and what alternatives exist. This powers the task queue UI, helping players understand colonist behavior.

**Core Principle:** The "task queue" is not a pre-planned schedule. It's a **computed explanation** of what the colonist would do based on current state, generated on-demand for display.

---

## Design Goals

1. **Player Understanding:** Answer "Why isn't Bob eating?" with clear explanations
2. **Memory Alignment:** Respect that colonists only know about observed entities
3. **Scalable:** No per-entity task generation; compute from needs + memory
4. **Future-Ready:** Support task cancellation UI (Phase 2+)

---

## Architecture

### Component: DecisionTrace

Added to colonists alongside Task component. Updated each time AIDecisionSystem re-evaluates: at once on an event (no task, arrival, a need crossing into critical, a route failing) and otherwise every 0.5 s; see [AI Behavior](./ai-behavior.md#when-a-colonist-decides). `lastEvaluationTime` stamps each one.

```cpp
struct EvaluatedOption {
    uint8_t needSlot;               // A need option's need, the one it is shown by: its slot in the creature's need list
    float needValue;                // Current need value (0-100)
    float threshold;                // Seek threshold for this need

    // Fulfillment status
    enum class Status {
        Selected,       // This is the current task
        Available,      // Could do this, but lower priority
        NoSource,       // Need exists but no known entity
        Regrowing,      // Known source is regrowing: skipped now, chosen again once ready
        NoRoom,         // Can't lift any of the item now (pack full, hands busy): not offered
        Reserved,       // Another colonist's claim holds the source, station, or item (reservedBy)
        Satisfied       // Need above threshold, no action needed
    };
    Status status;

    // If Available or Selected
    std::optional<glm::vec2> targetPosition;
    std::optional<uint32_t> targetDefNameId;  // For display name lookup
    float distanceToTarget;

    // Explanation
    std::string reason;  // "Thirst at 35% (below 50% threshold)"
};

struct DecisionTrace {
    // All evaluated options, sorted by priority (highest first)
    std::vector<EvaluatedOption> options;

    // Timestamp of last evaluation
    float lastEvaluationTime;

    // Summary of selection
    std::string selectionSummary;  // "Selected Drink: Thirst more urgent than Hunger"
};
```

### Priority Calculation

Options are sorted by a lexicographic key (see [Priority Config](./priority-config.md)), `EvaluatedOption::higherPriority`:

1. `tier`, lower first: the position of the option's rung in the `<ladder>` of `priority-tuning.xml`, set when the option is offered. A need below its critical threshold is on `critical_need`, one below its urgent threshold on `urgent_need`, any other need below its seek threshold on `ordinary_need`, a mood episode on `low_mood`, a player's order on `player_order` until its work is under way and then on `own_unfinished_work`, a craft, a build, a teardown, and provisioning that serves an active work order and placing furniture on `committed_work`, other hauls and harvests on `opportunistic_work`, and the idle rows (gathering food, then strolling) and a satisfied need on `idle`. The search for food or water is an idle row too, but it is on the rung of the need it is for, and only offered while he knows no source for that need.
2. Whether it meets a need: on a need's rung an option that does goes before the search, which meets none itself.
3. `orderRank`, higher first: an idle row's place in its creature's order, so no score moves one idle row past another. 1 for an option serving the need he has set out to meet: he finishes that one before another on its rung, however near the other is met. It holds while the chain that meets it runs, so it ends when the chain does, when no source is left to him, or when his way is lost, and a higher rung still takes him off it. 0 for everything else, which comes after a search on the same rung unless it meets a need.
4. `gatheringRank`, higher first (a source that tops up a gathering trip, or the delivery itself once he adds no more, then a source another one beats unless it is a cut he puts at a better number, and last a haul of the tool a cut of his would fetch).
5. `leadRank`, higher first: 3 for the placed item already in his arms, 2 for work the player ranks above installing that also outscores it and for delivering goods he holds, 1 for work whose entry says `goesFirst` (installing a placed item), and 0 for everything else. 0 for all when no such work is offered.
6. `score`, higher first, compared only within a tier: `distanceFactor + skillBonus + hysteresisBonus + storagePriorityBias + belowMinimumBonus + boundGoodsBonus + sameGoodsBonus + waitingBonus + markBonus + workPriorityBonus`.
7. How many needs it serves, more first.
8. Of two that serve needs, the one for the need earlier in the creature's need list.
9. `tiebreakId`, lower first, so equal options resolve the same way on every machine.

No score can lift an option across a tier boundary, so a hungry colonist (`ordinary_need`) finishes a work-order delivery (`committed_work`) before eating, and a critically hungry one (`critical_need`) stops for food.

The task queue lists options in ladder order and shows each option's rung label, then its reason and score: `[Need] Thirst at 40% (12m away) - score 240`. Eating that can be done reads as what he does, without the level or why: "Eating carried food", "Eating harvested food (12m away)". The rung's position is not shown; the order of the list carries it. The labels are Survival, Critical need, Low mood, Player order, Urgent need, Own unfinished work, Work order (`committed_work`), Need (`ordinary_need`), Opportunistic, and Idle; a rung without a label shows its name. The `[AI]` log line gives the same tier number.

---

## Integration with AIDecisionSystem

### Modified Update Loop

The loop below is this design's sketch; the game's `AIDecisionSystem::update` selects and switches tasks inside the update itself and has no `selectTaskFromTrace`.

```cpp
void AIDecisionSystem::update(float deltaTime) {
    for (auto [entity, location, needs, memory, task, trace] :
         world->view<Location, NeedsComponent, Memory, Task, DecisionTrace>()) {

        if (!shouldReEvaluate(task, needs)) {
            task.timeSinceEvaluation += deltaTime;
            continue;
        }

        // Build decision trace (evaluates ALL options)
        buildDecisionTrace(entity, location.point, needs, memory, trace);

        // Select best option from trace
        selectTaskFromTrace(entity, task, trace);

        task.timeSinceEvaluation = 0.0f;
    }
}

void AIDecisionSystem::buildDecisionTrace(
    EntityID entity,
    world::WorldPoint position,
    const NeedsComponent& needs,
    const Memory& memory,
    DecisionTrace& trace
) {
    trace.options.clear();
    trace.lastEvaluationTime = currentGameTime();

    // Every need is met by chains: each chain the creature's <satisfiedBy> rows name for a need below seek is one
    // option, its first `go`'s query picking the target (addNeedOptions); a need at or above seek is a Satisfied row.
    // The creature's <idle> rows are options on the idle rung (addIdleOptions), in its order: gathering food, then
    // wandering (`human/stroll`, a point 2.4 to 8 m off that keeps him about where he last slept, ate, or worked,
    // its row's text "Wandering"). The idle row that searches is offered on a need's rung instead
    // (addSearchOptions), when hunger or thirst is urgent with no source known: `common/wander`, a point anywhere
    // round him, "Looking for food or water". The needs it is for are `trace.needsWithNoSource`, whatever is selected.
    addChainOptions(decision, trace);

    // Sort by priority (highest first)
    std::sort(trace.options.begin(), trace.options.end(),
        [](const auto& a, const auto& b) {
            return calculateOptionPriority(a) > calculateOptionPriority(b);
        });

    // Mark the top available option as Selected
    for (auto& option : trace.options) {
        if (option.status == EvaluatedOption::Status::Available) {
            option.status = EvaluatedOption::Status::Selected;
            break;
        }
    }

    // Build selection summary
    trace.selectionSummary = buildSelectionSummary(trace.options);
}
```

---

## Memory System Integration

The DecisionTrace respects the memory constraint:

| Scenario | Trace Shows |
|----------|-------------|
| Berry bush in memory | "Eating harvested food (12m away)" |
| Food in his pack | "Eating carried food" |
| Food in storage | "Eating from storage (12m away)" |
| No food in memory | Status: `NoSource`, "No known food source"; once urgent, "Looking for food or water" on the need's rung |
| Food exists but not seen | Status: `NoSource` (colonist doesn't know) |
| Only known food is regrowing | Status: `Regrowing`, "Hunger at 40% (source regrowing)" |
| Haul with no room to carry | Status: `NoRoom`, "Hauling to storage (Wood: no room to carry it)" |
| Only known food is another colonist's next meal | Status: `Reserved`, "Hunger at 40% (reserved by Alice)" |
| Tree another colonist is cutting | Status: `Reserved`, "Cutting Oak Tree for Wood (reserved by Alice)" |
| Station another crafter selected | Status: `Reserved`, "Crafting Stone Axe (station in use by Alice)" |

**Key Point:** The trace only shows entities the colonist has observed. If a berry bush exists but the colonist hasn't seen it, it won't appear in the trace.

### Query Pattern

A need's or an idle row's target is picked by the query its chain's first `go` asks (`queries::QueryEvaluator`, [Queries and chains](../../../technical/queries-and-chains.md)). A candidate is filtered by the nav mesh's component labels (are the two places joined by meshed ground), and a need's nearest few connected ones go to one nearest-of route request that answers for his width and belief; a verdict is remembered per source (`SourceReachMemo`).

A known source the colonist can't reach (across a river, say) is skipped for the next nearest, and every known source is tried before the option is `NoSource`, so a colonist goes without only when nothing it knows of is reachable. The Hunger option's query (`food_to_eat`) takes the reachable known source that best trades distance against how good its food is, of any kind: a ready harvestable whose yield is edible, a loose pile of an edible item, or a storage container the colony knows that holds one. The gather-food row's query (`ripe_food_bush`) takes the nearest free ready bush. A bush on its regrowth cooldown pays nothing, so it is passed over for the next nearest; when nothing else edible is known, both options read `Regrowing` and the colonist takes its next option (other work, a wander) until the bush is ready. Readiness is the live state of a source the colonist already remembers, the game time it is ready again (or none), asked through `AIDecisionSystem::setSourceRegrowthCallback` by interned def id only of candidates on their way to winning, nearest first, once per bush a decision. When a query finds nothing and every candidate it passed over is regrowing, it is not asked again until the earliest of them is ready or what it read changes (the query's wait), so an idle colonist waiting on food costs one compare a decision. A work Harvest is checked the same way when it comes up for selection; a construction clear is not, since it removes the bush whatever its state. A bed or toilet that can't be reached falls back to the ground, as when none is known.

"Can't reach" means two things. The pre-check: the source is in a different component of the nav mesh than the colonist. And a route request that came back "no known way": the colonist remembers a verdict on that target until his belief moves, or the label epoch moves and the verdict is at least `kVerdictMinTicks` old, then tries it again; a target with a live verdict is not asked about again. The same holds for a toilet spot or a work target, remembered by its point rather than a Memory key; a toilet spot that failed gives way to the ground where the colonist stands.

---

## UI Display

### Task Queue Panel

The EntityInfoPanel displays the options from the trace:

```
┌─────────────────────────────────────┐
│ Bob's Tasks                         │
├─────────────────────────────────────┤
│ 🟢 Drinking at Pond                 │
│    Thirst at 35% (critical)         │
├─────────────────────────────────────┤
│ ⏳ Eat at Berry Bush                │
│    Eating harvested food (12m away) │
├─────────────────────────────────────┤
│ ✓ Sleep                             │
│    Energy at 72% (satisfied)        │
├─────────────────────────────────────┤
│ ✓ Toilet                            │
│    Bladder at 85% (satisfied)       │
├─────────────────────────────────────┤
│ 🚶 Wander                           │
│    Fallback when needs satisfied    │
└─────────────────────────────────────┘
```

### Status Icons

| Icon | Status | Meaning |
|------|--------|---------|
| 🟢 | Selected | Currently executing this task |
| ⏳ | Available | Would do next if current completes |
| 🔒 | NoSource | Need exists but no known entity |
| 🌱 | Regrowing | Known source is regrowing; taken again once ready |
| 🎒 | NoRoom | A haul, fetch, pull, cut, or food gathering the colonist can't lift any of right now (or, for a top-up cut, too little room left for another cut); offered again once it has room |
| 👤 | Reserved | Another colonist's claim takes the source whole; at most one row per goal and item, naming the holder ([Task Claims](../../../technical/task-claims.md)) |
| ✓ | Satisfied | Need above threshold |
| 🚶 | Wander | Idle behavior |

### Reason Formatting

An option keeps a fixed format literal in `reason` and the ids it names (item, source and yield,
recipe); `describeOption` (`DecisionTrace.cpp`) composes the text only when the panel draws it or an
option is accepted, so evaluating an option builds no string. The sketch below shows the need text's
shape; the real function also adds "(source regrowing)" and "(reserved by Alice)".

```cpp
std::string formatOptionReason(const EvaluatedOption& option) {
    if (option.wholeReason) {
        return option.reason; // an idle row's own text, the wander's "Wandering"
    }

    std::string reason = option.reason; // the need's label, from its row
    reason += " at " + std::to_string(static_cast<int>(option.needValue)) + "%";

    if (option.status == EvaluatedOption::Status::NoSource) {
        reason += " (no known source)";
    } else if (option.needValue < 10.0f) {
        reason += " (critical)";
    } else if (option.status == EvaluatedOption::Status::Available && option.targetPosition) {
        reason += " (" + std::to_string(static_cast<int>(option.distanceToTarget)) + "m away)";
    } else if (option.status == EvaluatedOption::Status::Satisfied) {
        reason += " (satisfied)";
    }

    return reason;
}
```

---

## Future: Task Cancellation (Phase 2+)

The DecisionTrace enables future task cancellation:

1. Player clicks "Cancel" on current task
2. System marks current option as `Cancelled` (temporary status)
3. Re-run selection, skipping cancelled option
4. Next `Available` option becomes `Selected`
5. UI immediately shows what colonist will do instead

**Not implementing now**, but architecture supports it.

---

## Alignment with Existing Systems

### Task Component

The existing `Task.reason` field is populated from the trace (the function below is this design's; in the game the selected option's text is set when its chain starts, `AIDecisionSystem::startChainOption` through `describeOption`, the chain runner rewrites it as the chain goes, with a work entry's `delivering` text once the goods are lifted and an episode's renamed target, and `holdWithNoOption` sets the waiting text):

```cpp
void selectTaskFromTrace(EntityID entity, Task& task, const DecisionTrace& trace) {
    for (const auto& option : trace.options) {
        if (option.status == EvaluatedOption::Status::Selected) {
            task.targetPosition = option.targetPosition.value_or(glm::vec2{0, 0});
            task.reason = option.reason;  // Populated from trace
            return;
        }
    }
}
```

### Claims

With [task claims](../../../technical/task-claims.md), `OptionStatus` has `Reserved`: another
colonist's task holds this target. A source others' claims take whole is not offered; each goal,
item, and kind of work shows at most one Reserved row, for the first such source in rank order, and only when it
ranks ahead of every source offered. The row names the top holder from the claim index: "Cutting Oak
Tree for Wood (reserved by Alice)", "Hunger at 40% (reserved by Alice)", or for a Craft option
"(station in use by Alice)". A colonist whose target a mood episode took is shown nothing about it: that is no game
concept to the player ([Task Claims, Bumping](../../../technical/task-claims.md#bumping)).

A cut, a clear, a fetch from loose piles, and a pull from storage containers are each one option per goal and item,
showing the best ranked source offered; the others are held off the trace and tried in rank order when
the shown one fails selection (task-claims.md, Reserved rows, and option dedup). The trace shows the
source chosen, not each nearer source passed over and why.

---

## Performance Considerations

| Operation | Complexity | Notes |
|-----------|------------|-------|
| Evaluate all needs | O(n) | n = needs in the creature's list, at most 16 |
| Memory query per need | O(n) | n = entities with capability in memory |
| Sort options | O(k log k) | k = needs + one option per work goal, item, and kind + wander; not remembered sources |
| Total per colonist | O(4n) | Same as current AIDecisionSystem |

**No additional performance cost** - we're capturing information already computed.

---

## Implementation Checklist

- [ ] Add `EvaluatedOption` struct to new header
- [ ] Add `DecisionTrace` component
- [ ] Modify `AIDecisionSystem::update()` to build trace
- [ ] Add `buildDecisionTrace()` method
- [ ] Update `EntityInfoPanel` to display trace
- [ ] Add status icons and formatting
- [ ] Unit tests for trace generation
- [ ] Unit tests for priority sorting

---

## Related Documents

- [AI Behavior](./ai-behavior.md) — Decision hierarchy this trace explains
- [Memory System](./memory.md) — Constrains what colonists know about
- [Needs System](./needs.md) — Need thresholds and decay
- [Priority Config](./priority-config.md): tiers and the in-tier score terms
- [Task Registry](./task-registry.md) — Global task list (future: GlobalTaskListView)
