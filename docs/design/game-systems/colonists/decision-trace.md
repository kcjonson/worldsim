# Decision Trace System

**Status:** Design
**Created:** 2025-12-09
**MVP Status:** See [MVP Scope](../../mvp-scope.md) — Task queue display in Phase 1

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
    TaskType taskType;
    NeedType needType;              // For FulfillNeed tasks: the hand-written needs code's handle
    std::string needLabel;          // For FulfillNeed tasks: the need's label from the creature's list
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

1. `tier`, lower first: the position of the option's rung in the `<ladder>` of `priority-tuning.xml`. `classifyTier` puts a need below its critical threshold on `critical_need`, any other need below its seek threshold on `ordinary_need`, a craft, a build, a teardown, and provisioning that serves an active work order (or furniture already carried) on `committed_work`, other hauls, harvests, and placements on `opportunistic_work`, and gathering food, a satisfied need, and Wander on `idle`.
2. `gatheringRank`, higher first (a cut that continues a gathering trip).
3. `score`, higher first, compared only within a tier: `distanceFactor + skillBonus + taskAgeBonus + hysteresisBonus + storagePriorityBias`.
4. `tiebreakId`, lower first, so equal options resolve the same way on every machine.

No score can lift an option across a tier boundary, so a hungry colonist (`ordinary_need`) finishes a work-order delivery (`committed_work`) before eating, and a critically hungry one (`critical_need`) stops for food.

The task queue lists options in ladder order and shows each option's rung label, then its reason and score: `[Need] Hunger at 40% (12m away) - score 240`. The rung's position is not shown; the order of the list carries it. The labels are Survival, Critical need, Low mood, Player order, Urgent need, Own unfinished work, Work order (`committed_work`), Need (`ordinary_need`), Opportunistic, and Idle; a rung without a label shows its name. The `[AI]` log line gives the same tier number.

---

## Integration with AIDecisionSystem

### Modified Update Loop

```cpp
void AIDecisionSystem::update(float deltaTime) {
    for (auto [entity, position, needs, memory, task, trace] :
         world->view<Position, NeedsComponent, Memory, Task, DecisionTrace>()) {

        if (!shouldReEvaluate(task, needs)) {
            task.timeSinceEvaluation += deltaTime;
            continue;
        }

        // Build decision trace (evaluates ALL options)
        buildDecisionTrace(entity, position, needs, memory, trace);

        // Select best option from trace
        selectTaskFromTrace(entity, task, trace);

        task.timeSinceEvaluation = 0.0f;
    }
}

void AIDecisionSystem::buildDecisionTrace(
    EntityID entity,
    const Position& position,
    const NeedsComponent& needs,
    const Memory& memory,
    DecisionTrace& trace
) {
    trace.options.clear();
    trace.lastEvaluationTime = currentGameTime();

    // Evaluate each need the hand-written needs code meets; a need its creature's chains meet is a chain option
    for (const NeedType needType : NeedsComponent::kActionableNeeds) {
        const auto& need = needs.get(needType);

        EvaluatedOption option;
        option.taskType = TaskType::FulfillNeed;
        option.needType = needType;
        option.needLabel = needs.labelOf(*needs.slotOf(needType));
        option.needValue = need.value;
        option.threshold = need.seekThreshold;

        // Check memory for fulfillment source
        auto capability = needToCapability(needType);
        // Nearest known source the colonist can reach (see Query Pattern below)
        auto nearest = findNearestReachableWithCapability(
            memory, capability, position.value, anySource, reachable, m_sourceScratch);

        if (nearest.has_value()) {
            option.targetPosition = nearest->position;
            option.targetDefNameId = nearest->defNameId;
            option.distanceToTarget = glm::distance(position.value, nearest->position);

            if (need.needsAttention()) {
                option.status = EvaluatedOption::Status::Available;
            } else {
                option.status = EvaluatedOption::Status::Satisfied;
            }
        } else if (needType == NeedType::Energy || needType == NeedType::Bladder) {
            // Ground fallback
            option.targetPosition = position.value;
            option.distanceToTarget = 0.0f;
            option.status = need.needsAttention()
                ? EvaluatedOption::Status::Available
                : EvaluatedOption::Status::Satisfied;
        } else {
            option.status = EvaluatedOption::Status::NoSource;
        }

        option.reason = formatOptionReason(option);
        trace.options.push_back(option);
    }

    // Add wander option
    EvaluatedOption wanderOption;
    wanderOption.taskType = TaskType::Wander;
    wanderOption.needType = NeedType::Count;  // N/A
    wanderOption.status = EvaluatedOption::Status::Available;
    wanderOption.reason = "All needs satisfied";
    trace.options.push_back(wanderOption);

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
| Berry bush in memory | "Eat at Berry Bush (12m away)" |
| No food in memory | Status: `NoSource`, "No known food source" |
| Food exists but not seen | Status: `NoSource` (colonist doesn't know) |
| Only known food is regrowing | Status: `Regrowing`, "Hunger at 40% (source regrowing)" |
| Haul with no room to carry | Status: `NoRoom`, "Hauling to storage (Wood: no room to carry it)" |
| Only known food is another colonist's next meal | Status: `Reserved`, "Hunger at 40% (reserved by Alice)" |
| Tree another colonist is cutting | Status: `Reserved`, "Cutting Oak Tree for Wood (reserved by Alice)" |
| Station another crafter selected | Status: `Reserved`, "Crafting Stone Axe (station in use by Alice)" |

**Key Point:** The trace only shows entities the colonist has observed. If a berry bush exists but the colonist hasn't seen it, it won't appear in the trace.

### Query Pattern

```cpp
// A candidate is filtered by the nav mesh's component labels (are the two places joined by meshed ground);
// the nearest few connected ones go to one nearest-of route request that answers for his width and belief.

// Both tests take the source's Memory key, so a verdict can be remembered per source (SourceReachMemo)
auto accept = [&](uint64_t sourceKey, const KnownWorldEntity& known) {
    return notKnownUnreachable(sourceKey, known);  // Hunger also requires an edible yield
};
auto reachable = [&](uint64_t sourceKey, const glm::vec2& sourcePosition) {
    return canReachSource(sourceKey, sourcePosition);  // remembered verdict, or asked of the route request the first time
};

std::optional<KnownWorldEntity> nearest = findNearestReachableWithCapability(
    memory,          // Colonist's personal memory
    capability,      // Harvestable, Drinkable, etc.
    position.value,  // Colonist position
    accept,          // A satisfied need passes always-true tests: it only shows its nearest
    reachable,
    sourceScratch    // Reused candidate storage (std::vector<SourceCandidate>)
);
```

A known source the colonist can't reach (across a river, say) is skipped for the next nearest, and every known source is tried before the option is `NoSource`, so a colonist goes without only when nothing it knows of is reachable. With no food in its pack, one nearest-first search answers both food options. The Hunger option takes the nearest reachable known source of any kind: a ready harvestable whose yield is edible, a loose pile of an edible item, or a storage box the colony knows that holds one (piles and boxes only while the colonist is hungry). The gather-food option takes the nearest free ready bush. A bush on its regrowth cooldown pays nothing, so it is passed over for the next nearest; when nothing else edible is known, both options read `Regrowing` and the colonist takes its next option (other work, a wander) until the bush is ready. Readiness is the live state of a source the colonist already remembers, the game time it is ready again (or none), asked through `AIDecisionSystem::setSourceRegrowthCallback` by interned def id only of candidates on their way to winning, nearest first. When the search finds nothing and every edible harvestable the colonist knows is regrowing, the harvestables are not searched again until the earliest of them is ready or the colonist remembers or forgets a world entity (`SourceReachMemo::FoodWait`), so an idle colonist waiting on food costs one compare a decision. A work Harvest is checked the same way when it comes up for selection; a construction clear is not, since it removes the bush whatever its state. A bed or toilet that can't be reached falls back to the ground, as when none is known.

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
│    Hunger at 48% (12m away)         │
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
    if (option.taskType == TaskType::Wander) {
        return "All needs satisfied";
    }

    std::string reason = needTypeName(option.needType);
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

The existing `Task.reason` field is populated from the trace:

```cpp
void selectTaskFromTrace(EntityID entity, Task& task, const DecisionTrace& trace) {
    for (const auto& option : trace.options) {
        if (option.status == EvaluatedOption::Status::Selected) {
            task.type = option.taskType;
            task.needToFulfill = option.needType;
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
"(station in use by Alice)". Bumping is not built, so no trace shows a "bumped by" row.

A cut, a clear, a fetch from loose piles, and a pull from boxes are each one option per goal and item,
showing the best ranked source offered; the others are held off the trace and tried in rank order when
the shown one fails selection (task-claims.md, Reserved rows, and option dedup). The trace shows the
source chosen, not each nearer source passed over and why.

---

## Performance Considerations

| Operation | Complexity | Notes |
|-----------|------------|-------|
| Evaluate all needs | O(4) | Fixed 4 need types |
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
- [MVP Scope](../../mvp-scope.md) — Task queue display requirements
- [Priority Config](./priority-config.md): tiers and the in-tier score terms
- [Task Registry](./task-registry.md) — Global task list (future: GlobalTaskListView)
