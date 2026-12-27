# Priority Configuration System

**Status:** Design
**Created:** 2025-01-02

---

## Overview

Task priority is calculated using a lexicographic `(tier, score)` key. An option's tier is the position of its rung in the ladder (lower position = higher priority), compared first and inviolable; a far `committed_work` option always beats a near `ordinary_need` one. Score orders options within the same tier only. The ladder and all score weights are defined in `assets/config/arbitration/priority-tuning.xml`, allowing tuning without code changes; code names a rung, never a number.

The numeric bands of the earlier design (`Critical 30000`, `Needs 10000`, etc.) were replaced by the tier and are gone, config and accessors both: nothing read them. See [Colonist Task Arbitration](../../../technical/colonist-task-arbitration.md) for the full implementation.

**Design Goal:** Make priority tuning a data-driven process. When testers report "colonists walk too far for low-priority tasks," designers can adjust distance penalties without programmer involvement.

---

## Two Priority Concepts

**Important:** There are two distinct priority concepts. Don't confuse them.

### 1. Colonist work priority

The player sets, per colonist, a priority for each row of the work tree, or forbids it ([Work priorities](./work-priorities.md)). The player sees 1 to 9 (1 first) or on/off; the sim keeps a finer value behind it.

- Forbid removes the row's options from that colonist's selection at every work rung
- A priority is a score term within the rung the option is on (`committed_work`, `opportunistic_work`); it never moves an option between rungs
- The colonist's own [preferences](./preferences.md) (likes and dislikes) add a smaller term in the same place
- Setting a row sets everything under it; a row with nothing set reads the nearest one above it that has something, and with nothing set anywhere it is on at the middle, 5, which is worth 0 points
- What a colonist has on their way when their row is forbidden is still delivered
- The table in code is `ecs/WorkPriorities.h`; the dev verb `work-priority` sets it, there is no screen yet
- Preferences aren't built: no colonist has one and nothing reads one

### 2. Goal Priority (Buildings/Entities)

Buildings and entities can be marked with urgency:

- Storage container marked "Urgent" → all haul tasks to it get +bonus
- Crafting station marked "High" → crafting orders there score higher
- Construction blueprint marked "Critical" → builds it first

- **Set on the goal (building/entity), not on individual tasks**
- Affects all tasks that target that goal
- Players define outcomes ("fill this with stone"), not individual tasks

### How They Combine (AI selection)

AI arbitration is a `(tier, score)` key, not a single float. Within the same tier:

```
score = distanceFactor          // dominant; 300*max(0,1-d/60), nearest source wins
      + workPriority            // the player's priority for the row (see section 1)
      + workPreference          // the colonist's like or dislike for the row
      + skillBonus              // colonist's skill level for this work type
      + goalPriority adjustment // urgent storage etc., within-tier lift only
      + taskAgeBonus            // stale tasks slowly rise
      + hysteresisBonus         // +50 on the current in-progress option only
```

Work whose root goal is a craft or a build is classified on `committed_work`, not scored higher within `opportunistic_work`. The work priority and the colonist's preference order options within `committed_work` and `opportunistic_work`, never across rungs.

---

## Priority Formula

### AI Selection: lexicographic (tier, score)

When a colonist selects their next task, options are compared as `(tier, score)` pairs. The tier is the position in the `<ladder>` of the rung the option is offered on: `critical_need` for a need past its critical threshold, `urgent_need` for one past its urgent threshold, `committed_work` for a craft, a build, a teardown, and provisioning that serves an active work order (or furniture already carried), `ordinary_need` for any other need below its seek threshold, `opportunistic_work` for other hauls, harvests, and placements, and `idle` for gathering food and Wander. A search for food or water he knows none of is on the rung of the need it is for. A ladder without one of the rungs the decision ranks on (these, `low_mood`, `player_order` for an order the player gave, and `own_unfinished_work`, where a craft under way ranks against a switch and an order ranks once its work is under way, below an urgent need) or without `survival`, or with them out of order, fails the load. Score orders within a tier only:

```
score = distanceFactor      // dominant: 300 * max(0, 1 - d/60), nearest source wins
      + skillBonus          // 0 to +100
      + taskAgeBonus        // 0 to +100 (old tasks rise)
      + hysteresisBonus     // +50 applied to the in-progress option only (same tier)
      + storagePriorityBias // stocking only: the destination storage container's priority rank (0..3) * 300
      + workPriorityBonus   // the player's priority for its row, 60 a step from the middle: +240 at 1, -240 at 9;
                      // of a need's ways (kinds of recreation), how much less than the best of them: 0 for the best
```

`chainBonus` (+2000) is gone; a chain step is classified on `committed_work` (active work order), not scored higher within `opportunistic_work`. `inProgressBonus` is gone; it is replaced by the `hysteresisBonus` (50) applied within the same tier only. `kWorkOrderProvisionFloor` and `kStorageStockingFloor` are deleted; tiers make them unnecessary.

---

## Config File Format

**File:** `assets/config/arbitration/priority-tuning.xml` (root `<arbitration>`, which also holds the ladder). The file itself is the reference for values; its comments explain each element. What reads each one:

| Element | Read by | Effect |
|---|---|---|
| `<ladder>` | `PriorityConfig::decisionRungs` at load, checked by `loadWorkConfig`; `AIDecisionSystem` (each offer's rung), `ClaimIndex`, the task list | each rung's position, which is its tier |
| `<Bonuses><DistanceFactor>` (`maxDistance` 60, `maxFactor` 300) | `calculateDistanceFactor` | the distance term |
| `<Bonuses><InProgress><bonus>` (50) | `getInProgressBonus` | the hysteresis term, and the 10 m head start of the source he is walking to |
| `<Bonuses><HarvestedLean><share>` (0.2) | `getHarvestedLean` | how much less than their time goods already harvested count when a colonist picks where to get them |
| `<Bonuses><TaskAge>` (1 per minute, at most 100) | `calculateTaskAgeBonus` | the task-age term |
| `<Bonuses><StoragePriority><weight>` (300) | `getStoragePriorityWeight` | the storage-priority term |
| `<Bonuses><OwnContainer><weight>` (1000) | `getOwnContainerWeight` | how strongly an owned thing goes to its owner's own container; it picks the place and is in no job's score ([Ownership](./ownership.md#hauling-owned-things)) |
| `<Bonuses><WorkPriority>` (`pointsPerStep` 60, `valuePerStep` 100, `onLevel` 5, `seekPerStep` 8) | `calculateWorkPriorityBonus`, `workValueAt`, `workLevelOf`, `calculateSeekShift` | the work-priority term, how far apart the values behind two shown numbers are, which number simple mode's "on" is, and how many points of a need in the table (Recreation) sooner a step has him go for it |

---

## Bonus Details

### Distance factor

The dominant within-tier term; nearest reachable source wins.

```cpp
float distanceFactor(float distance) {
    return 300.0f * std::max(0.0f, 1.0f - distance / 60.0f);
}
```

**Examples:**
- 0m away: 300 (maximum)
- 15m away: 225
- 30m away: 150
- 45m away: 75
- 60m+ away: 0

The old `±50 distanceBonus` range was too narrow relative to the skill/age terms; a high-skill colonist could prefer a tree 70m away over an adjacent one. The new range (0-300) dominates skill (0-100) and age (0-100), so the nearest source reliably wins within a tier.

### Skill Bonus

Skilled colonists naturally gravitate toward work they're good at. The bonus is `min(skillLevel * 10, 100)`, fixed in AIDecisionSystem (not tuned in the XML), and each skill's bonus is worked out once per decision.

**Examples:**
- Skill level 0: +0
- Skill level 5: +50
- Skill level 8: +80
- Skill level 10+: +100 (capped)

### Chain continuation

Chain steps are kept together by tier classification, not score inflation. Any work whose root goal is a craft or a build is classified on `committed_work` (active work order), whatever rung its work entry names. Since `committed_work` outranks `ordinary_need` (a need past its seek threshold) and `opportunistic_work`, chain steps stay bound to their parent order without a score term; `urgent_need` and `critical_need` outrank it, so a need past its urgent threshold puts the work down. The old `+2000 chainBonus` is deleted.

**Effect:** A colonist finishing a provisioning haul cannot be pulled away by a need short of its urgent threshold or an opportunistic task, because the chain step is on `committed_work` and those alternatives are on `ordinary_need` or `opportunistic_work`.

### Work priority

A shown step is worth 60 points, which is 12 m of the distance factor, so Crafting at 1 takes a colonist past a haul at 5 up to 48 m nearer. It says the same thing wherever two kinds of work are compared: a cut, a loose pile, and stored goods for one goal are weighed by what each trip costs a unit, and there a step takes off what walking 12 m takes, over as many units as the largest of those trips is for. So two kinds of work on the same number are weighed as if neither had one. Where a colonist setting out has a better number for cutting than for the cheaper source's work, the two are compared by score like any two kinds of work, so with Gathering at 1 and Hauling at 9 he cuts while there is something wanted to cut. A better number never turns him from a source he is already walking to to another of the same goods; it counts when he next picks ([What a source costs](../../../technical/queries-and-chains.md#what-a-source-costs)).

Between two stocking jobs the storage containers count for more than the colonist's own numbers. A level is worth 300, five steps. One short of its minimum is filled before every one that isn't, whatever their levels, his numbers, and the distances, as that is compared before the score. Of two that are both short at one level his numbers choose: with Hauling at 1 and Gathering at 9 he fills the one a pile feeds before the one a rock feeds. Numbers more than five steps apart do outweigh a single level at the same distance, between two that are both short or both not.

### Task Age Bonus

Prevents low-priority tasks from being starved forever.

```cpp
int16_t calculateTaskAgeBonus(float taskAge, const TaskAgeConfig& config) {
    float minutes = taskAge / 60.0f;
    return std::min(
        static_cast<int16_t>(minutes * config.bonusPerMinute),
        config.maxBonus
    );
}
```

In the game the age is not a goal's own: no goal system stamps `createdAt` (it stays 0), so the age is the AI clock (`AIDecisionSystem::m_elapsedTime`, real seconds since the session started) and every Available option with a goal, of a work entry that ages, gets the same term (every entry but `build`, `craft`, `deconstruct`, and `place_packaged`, which say `ages="false"`); other options get none. It reaches +100 after 100 real minutes and orders nothing against other goals.

---

## What orders hauling

The "hauling problem" (from RimWorld) is colonists hauling everything before other work, walking across the map for low-value items. Nothing hauling-specific guards against it; the general `(tier, score)` key does, as follows.

1. **Tier.** A haul or a cut serving an active work order (its root goal a build or a craft) is on `committed_work`; any other, storage stocking included, is on `opportunistic_work`. Placing a packaged thing is on `committed_work` too. `opportunistic_work` loses to every need (`ordinary_need`, `urgent_need`, or `critical_need`, by its level) and to work orders, so an opportunistic haul only happens when nothing above it is available.
2. **Gathering rank, within a tier and before the score** (`EvaluatedOption::gatheringRank`): the carry-in the colonist has already chosen to walk (2, `kGatheringRankChosenDelivery`), then the source he adds to the goods in his hands (1, `kGatheringRankTopUp`), or in its place the carry-in once a refill waits for him (1, `kGatheringRankEndsTrip`), then everything else, a carry-in not yet chosen included (0), then a source some other way to the goods beats (-1, `kGatheringRankDearerSource`; not a cut whose row has a better number than every cheaper source's as he sets out, which stays at 0 for the score to decide), and last the haul to storage of a tool a cut open to him would fetch from that very pile, unless the player put the haul's row before the cut's (-2, `kGatheringRankHaulsHisTool`). Cuts, loose piles, and stored goods for one goal are compared by what the whole trip costs, the walk and the work, with a small lean toward goods already harvested ([What a source costs](../../../technical/queries-and-chains.md#what-a-source-costs)). A colonist fills its trip before walking it in, unless coming back would cost less than the detour.
3. **What goes first, within a tier and gathering rank** (`EvaluatedOption::leadRank`): installing a placed item, whose work entry says `goesFirst`, comes before every other work at its own number or a worse one, whatever the scores and the minimums of storage containers. Work at a better number than Install furniture is weighed against it by score, so with Build one step above it a colonist builds first at a like distance, and still installs the crate at his feet before a site far off. Goods he is carrying for a site, a station, or storage are delivered first, those put aside for a drink on the way included; a piece of building or a craft he is at is finished first. An item in his arms goes on to its spot whatever the numbers and distances: only an urgent need, a higher rung, or the player cancelling the placement or forbidding Install furniture takes him off it. Forbidden, it ranks by score like any other work, so he sets it down for work that outscores it and doesn't lift it again until it's allowed. A crate the player places while he is carrying it off a site is first set down where he was taking it, then lifted again and installed. An item he found no way to, or no way to the spot of, isn't offered him again until a route finds one; he does other work meanwhile, and goes for it soon after a way he knows of opens. With none to install, nothing here changes any order.
4. **Score, within a tier and those ranks** (`populatePriorityBonuses`, `EvaluatedOption::computeScore`), the sum of:
   - distance factor, `300 * max(0, 1 - d / 60)`, so the nearest reachable source wins;
   - skill bonus, `min(skillLevel * 10, 100)`;
   - task age, for a Haul or Harvest option with a goal whose status is Available only, and the same for every such option today (see Task Age Bonus);
   - hysteresis, +50 on the option the colonist is already doing;
   - storage priority, for a stocking option only: the destination storage container's priority for the item (Low 0 to Critical 3) times `<StoragePriority><weight>` (300), so a higher-priority storage container beats a nearer lower one. While it holds less of the item than its minimum, counting what others are bringing, filling it comes before the rest of the tier whatever the scores (`EvaluatedOption::fillsMinimum`, compared after the gathering rank and before the score). Work begun for that keeps its place until it ends, so a colonist does not turn back when the storage container reaches its minimum on his way.
   - work priority, the player's for the row the option falls under, 0 for a row at the middle. A row they forbade is not offered at all.
5. **Ties** break on `tiebreakId`, a stable id, never container order.

---

## Config Loading

### Registry Class

```cpp
class PriorityConfig {
public:
    static PriorityConfig& Get();

    // false, with problems() naming the file and element, when configRoot / file has any mistake
    bool loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file);
    const std::vector<std::string>& problems() const;

    // The ladder (AI arbitration). A rung's position is its tier; lower = higher priority.
    const std::vector<std::string>& rungs() const;
    const DecisionRungs& decisionRungs() const;                    // the decision's rungs, as positions
    const std::vector<std::string>& decisionRungProblems() const; // a rung missing, or two out of order

    // Within-tier score terms
    float   calculateDistanceFactor(float distance) const; // dominant: 300*max(0,1-d/60)
    int16_t calculateTaskAgeBonus(float taskAge) const;
    int16_t getInProgressBonus() const;                    // within-tier hysteresis margin (50)

private:
    std::vector<std::string> rungNames;   // the ladder, highest first
    DecisionRungs            decisionRungPositions;
    DistanceFactorConfig  distanceFactorConfig;
    InProgressBonusConfig inProgressConfig;
    TaskAgeBonusConfig    taskAgeConfig;
};
```

### Loading at Startup

`assets::loadWorkConfig(configRoot, human)` loads priority-tuning.xml after the work types, as `PriorityConfig::Get().loadFromFile(configRoot / "arbitration", "priority-tuning.xml")`, and then checks that the ladder has every rung the decision ranks on, in the order `critical_need`, `low_mood`, `player_order`, `urgent_need`, `own_unfinished_work`, `committed_work`, `ordinary_need`, `opportunistic_work`, `idle` (other rungs may sit anywhere among them): `decisionRungProblems` gives one error naming each missing rung, else one naming the first two out of order. The ladder holds at most 255 rungs; position 255 marks a task nothing has ranked. Any problem fails the game load and is shown on the loading scene ([Config Loading](../../../technical/config-loading.md)).

---

## Tuning Guidelines

Tier is decided first and is not tuned by a score: reorder the rungs in `<ladder>`, or fix the offer that files an option on the wrong rung. The knobs below only reorder options inside a tier.

### When to increase the distance factor

**Symptom:** Colonists walk across the map for a task when a nearby one of the same tier exists.

**Fix:** Increase `<DistanceFactor><maxFactor>` so distance outweighs skill, age, and hysteresis more, or decrease `<maxDistance>` so the factor falls to 0 sooner.

### Skill bonus (no knob)

The skill bonus is `min(skillLevel * 10, 100)`, fixed in AIDecisionSystem; `priority-tuning.xml` has no skill setting. If skill must count for more against distance, lower `maxFactor` instead.

### When to change the hysteresis margin

**Symptom:** Colonists flip between two same-tier tasks, or stick to a far task when a much nearer one appears.

**Fix:** Raise `<InProgress><bonus>` against thrashing, lower it against stickiness.

### When to change the storage priority weight

**Symptom:** A higher-priority storage container is stocked after a nearer lower-priority one, or the reverse is wanted.

**Fix:** `<StoragePriority><weight>` at or above `maxFactor` makes storage container priority beat distance within `opportunistic_work`; below it, a much nearer lower storage container can win. No weight decides between a storage container short of its minimum and one that isn't: the short one always comes first.

### When to change the work priority step

**Symptom:** A colonist set to favor a kind of work still takes whatever is nearest, or crosses the whole base for it.

**Fix:** Raise or lower `<WorkPriority><pointsPerStep>`. Divide by 5 for the metres a step is worth.

For recreation it is `<seekPerStep>`: a colonist favored for it still waits until he is bored, or goes while the need is nearly full.

### Chain continuation (no score to tune)

There is no chain score to tune. A provisioning step (work whose root goal is a craft or a
build) is classified on `committed_work`, and tier beats score, so the colonist stays on the chain by construction.
If chains break, the bug is in tier classification (the option not being marked as serving the
work order), not in a bonus value.

---

## Related Documents

- [Task Registry System](./task-registry.md) — Where priorities are used
- [Task Generation Architecture](../../technical/task-generation-architecture.md) — When priorities are calculated
- [Task Chains](./task-chains.md) — Multi-step tasks and chain bonus
- [Work Priorities](./work-priorities.md) — The player's per-colonist work priorities table
