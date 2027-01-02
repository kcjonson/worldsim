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
- A priority is a score term within the rung the option is on (`committed_work`, `opportunistic_work`); it never moves an option between rungs, though it counts when a refill is weighed against committed work ([Against other work](./hauling-priority.md#against-other-work))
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
score = distanceFactor          // -300*log2(1+d/60), falling with every metre
      + workPriority            // the player's priority for the row (see section 1)
      + workPreference          // the colonist's like or dislike for the row
      + skillBonus              // colonist's skill level for this work type
      + stocking terms          // hauls and cuts for storage only: level, minimum, more of the same, waiting
      + markBonus               // +60 on a thing the player marked
      + hysteresisBonus         // +50 on the current in-progress option only
```

Work whose root goal is a craft or a build is classified on `committed_work`, not scored higher within `opportunistic_work`. The work priority and the colonist's preference order options within `committed_work` and `opportunistic_work`, never across rungs.

---

## Priority Formula

### AI Selection: lexicographic (tier, score)

When a colonist selects their next task, options are compared as `(tier, score)` pairs. The tier is the position in the `<ladder>` of the rung the option is offered on: `critical_need` for a need past its critical threshold, `urgent_need` for one past its urgent threshold, `committed_work` for a craft, a build, a teardown, and provisioning that serves an active work order (or furniture already carried), `ordinary_need` for any other need below its seek threshold, `opportunistic_work` for other hauls, harvests, and placements, and `idle` for gathering food and Wander. A search for food or water he knows none of is on the rung of the need it is for. A ladder without one of the rungs the decision ranks on (these, `low_mood`, `player_order` for an order the player gave, and `own_unfinished_work`, where a craft under way ranks against a switch and an order ranks once its work is under way, below an urgent need) or without `survival`, or with them out of order, fails the load. Score orders within a tier only:

```
score = distanceFactor      // -300 * log2(1 + d/60): 0 at his feet, -300 at 60 m, -635 at 200 m
      + skillBonus          // 0 to +100
      + hysteresisBonus     // +50 applied to the in-progress option only (same tier)
      + storagePriorityBias // stocking only: the destination storage container's priority rank (0..3) * 300
      + belowMinimumBonus   // stocking only: 900 to 1050 when it fills a storage container short of its minimum
      + boundGoodsBonus     // stocking only: +1500 for a pile cut for the minimum it fills
      + sameGoodsBonus      // stocking only: +150 for more of what he is carrying
      + waitingBonus        // stocking only: 10 for each game hour the pile has lain there, at most 200
      + markBonus           // +60 for work on a player's mark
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
| `<Bonuses><DistanceFactor>` (`factor` 300, `scale` 60) | `calculateDistanceFactor` | the distance term |
| `<Bonuses><InProgress><bonus>` (50) | `getInProgressBonus` | the hysteresis term, and the 10 m head start of the source he is walking to |
| `<Bonuses><HarvestedLean><share>` (0.2) | `getHarvestedLean` | how much less than their time goods already harvested count when a colonist picks where to get them |
| `<Bonuses><BelowMinimum>` (`bonus` 900, `missing` 150) | `calculateBelowMinimumBonus` | the below-minimum term |
| `<Bonuses><RefillAgainstWork>` (`bonus` 60, `missing` 465, `startsAt` 0.25) | `calculateRefillAgainstWork`, `getRefillStartsAt` | no term of the score: what a refill counts for, in place of the below-minimum and cut-for-it terms, when it is weighed against tilling, building, and marked work ([Against other work](./hauling-priority.md#against-other-work)) |
| `<Bonuses><BoundGoods><bonus>` (1500) | `getBoundGoodsBonus` | the cut-for-it term |
| `<Bonuses><SameGoods><bonus>` (150) | `getSameGoodsBonus` | the more-of-the-same term |
| `<Bonuses><Stocking><withinMeters>` (50) | `getStockingMeters` | no term of the score: how far from a storage container lie the goods that hauling takes only to stock it ([How far goods come](./hauling-priority.md#how-far-goods-come)) |
| `<Bonuses><Waiting>` (`bonusPerHour` 10, `maxBonus` 200) | `calculateWaitingBonus` | the waiting term |
| `<Bonuses><AddedWalk>` (`tripSaved` 425, `hurry` 2) | `calculateMostAddedMeters` | no term of the score: how far out of his way a hauler with goods in hand goes for more, and how much less far once a container waits only for them ([Filling a load](./hauling-priority.md#filling-a-load)) |
| `<Bonuses><StoragePriority><weight>` (300) | `getStoragePriorityWeight` | the storage-priority term |
| `<Bonuses><OwnContainer><weight>` (1000) | `getOwnContainerWeight` | how strongly an owned thing goes to its owner's own container; it picks the place and is in no job's score ([Ownership](./ownership.md#hauling-owned-things)) |
| `<Bonuses><WorkPriority>` (`pointsPerStep` 60, `valuePerStep` 100, `onLevel` 5, `seekPerStep` 8) | `calculateWorkPriorityBonus`, `workValueAt`, `workLevelOf`, `calculateSeekShift` | the work-priority term, how far apart the values behind two shown numbers are, which number simple mode's "on" is, and how many points of a need in the table (Recreation) sooner a step has him go for it |

---

## Bonus Details

### Distance factor

`-factor * log2(1 + metres / scale)`, for all work. Every metre counts, with no distance past which it stops, and each counts less the farther off it is. The metres are the walk to the thing, and for a haul or a cut the way on to where the goods go as well. For a colonist with goods in hand for storage, who walks in anyway, a haul or a cut for storage counts only the metres it adds to that: its trip, and the way on from its container to the one his load goes to, less the straight walk to that one from where he stands (`LoadWalk`).

**Examples:**
- 0 m away: 0
- 15 m away: -97
- 30 m away: -175
- 60 m away: -300
- 200 m away: -635
- 500 m away: -967

Points are worth more metres the farther off a thing is. Where scores are compared, a priority step or a mark (60 points) is worth about 9 m close by, 18 m at 60 m, and 39 m at 200 m; full skill (100) is worth 16 m close by.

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

A shown step is worth 60 points, which is the first 9 m of the distance factor and more metres farther off, so Crafting at 1 takes a colonist 44 m off past a haul at 5 at his feet. A cut, a loose pile, and stored goods for one goal are weighed by what each trip costs a unit, and there a step takes off what walking 12 m takes, over as many units as the largest of those trips is for. Two kinds of work on the same number are weighed as if neither had one. Where a colonist setting out has a better number for cutting than for the cheaper source's work, the two are compared by score like any two kinds of work, so with Gathering at 1 and Hauling at 9 he cuts while there is something wanted to cut. A better number never turns him from a source he is already walking to to another of the same goods; it counts when he next picks ([What a source costs](../../../technical/queries-and-chains.md#what-a-source-costs)).

Between two stocking jobs the storage containers count for more than the colonist's own numbers. A level is worth 300, five steps, and being short of a minimum 900 to 1050, fifteen steps or more. Of two that are as short at one level his numbers choose: with Hauling at 1 and Gathering at 9 he fills the one a pile feeds before the one a rock feeds. Numbers more than five steps apart do outweigh a single level at the same distance.

### Stocking storage

A haul, a cut, or a delivery into storage has four terms no other work has. [Hauling priority](./hauling-priority.md) says why each is there and works through examples.

- **Level:** 300 for each step of the destination's level for the item, Low to Critical.
- **Below its minimum:** 900, which is what lies between Low and Critical, and up to 150 more by the share of the minimum that is missing, the item's or its category's, whichever lacks more. Goods others are bringing count as there. Work begun for a minimum keeps the 900 until it ends, so nobody turns back as the container reaches it.
- **More of the same:** 150 for a source he would add to his load from, when he already has some of that kind.
- **Waiting:** 10 for each game hour a loose pile has lain where it was put down, dropped, or cut (`ResourceStack::waitingSince`), at most 200. What joins a pile later has waited as long as the first of it. What the world scattered, stored goods, and a cut get nothing.

---

## What orders hauling

The "hauling problem" (from RimWorld) is colonists hauling everything before other work, walking across the map for low-value items. Nothing hauling-specific guards against it; the general `(tier, score)` key does, as follows.

1. **Tier.** A haul or a cut serving an active work order (its root goal a build or a craft) is on `committed_work`; any other, storage stocking included, is on `opportunistic_work`, but for one filling a container short of its minimum, which goes up to `committed_work` where it wins over the tilling, building, and marked work on offer ([Against other work](./hauling-priority.md#against-other-work)). Placing a packaged thing is on `committed_work` too. `opportunistic_work` loses to every need (`ordinary_need`, `urgent_need`, or `critical_need`, by its level) and to work orders, so an opportunistic haul only happens when nothing above it is available.
2. **Gathering rank, within a tier and before the score** (`EvaluatedOption::gatheringRank`): the carry-in the colonist has already chosen to walk (2, `kGatheringRankChosenDelivery`), then the source he adds to the goods in his hands (1, `kGatheringRankTopUp`), or in its place the carry-in once he adds no more (1, `kGatheringRankBringsIn`), then everything else, a carry-in not yet chosen included (0), then a source some other way to the goods beats (-1, `kGatheringRankDearerSource`; not a cut whose row has a better number than every cheaper source's as he sets out, which stays at 0 for the score to decide), and last the haul to storage of a tool a cut open to him would fetch from that very pile, unless the player put the haul's row before the cut's (-2, `kGatheringRankHaulsHisTool`). Cuts, loose piles, and stored goods for one goal are compared by what the whole trip costs, the walk and the work, with a small lean toward goods already harvested ([What a source costs](../../../technical/queries-and-chains.md#what-a-source-costs)). A colonist fills its trip before walking it in, unless coming back would cost less than the detour. Toward storage he also adds only what lies near enough to his way in (`calculateMostAddedMeters`), and the source he would add from keeps its rank only while it also outscores all other work he could do on its rung; when something else does, he brings in what he holds and takes that next (`AIDecisionSystem::weighTopUps`).
3. **What goes first, within a tier and gathering rank** (`EvaluatedOption::leadRank`): installing a placed item, whose work entry says `goesFirst`, comes before every other work at its own number or a worse one, whatever the scores. Work at a better number than Install furniture is weighed against it by score, so with Build one step above it a colonist builds first at a like distance, and still installs the crate at his feet before a site far off. Goods he is carrying for a site, a station, or storage are delivered first, those put aside for a drink on the way included; a piece of building or a craft he is at is finished first. An item in his arms goes on to its spot whatever the numbers and distances: only an urgent need, a higher rung, or the player cancelling the placement or forbidding Install furniture takes him off it. Forbidden, it ranks by score like any other work, so he sets it down for work that outscores it and doesn't lift it again until it's allowed. A crate the player places while he is carrying it off a site is first set down where he was taking it, then lifted again and installed. An item he found no way to, or no way to the spot of, isn't offered him again until a route finds one; he does other work meanwhile, and goes for it soon after a way he knows of opens. With none to install, nothing here changes any order.
4. **Score, within a tier and those ranks** (`populatePriorityBonuses`, `EvaluatedOption::computeScore`), the sum of:
   - distance factor, `-300 * log2(1 + d / 60)`, of the walk a haul adds where he has goods to bring in anyway;
   - skill bonus, `min(skillLevel * 10, 100)`;
   - hysteresis, +50 on the option the colonist is already doing;
   - for a stocking option only, the four terms of [Stocking storage](#stocking-storage): the level, a minimum it is short of, more of the same, and waiting;
   - the mark bonus, +60 on a thing the player marked, and +600 on a thing lying in a doorway;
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
    float   calculateDistanceFactor(float distance) const; // -300*log2(1+d/60)
    float   calculateBelowMinimumBonus(float missingShare) const;
    float   calculateRefillAgainstWork(float missingShare) const; // what it is worth against committed work
    float   getRefillStartsAt() const;
    int16_t getBoundGoodsBonus() const;
    int16_t getSameGoodsBonus() const;
    float   getStockingMeters() const;                     // how far goods come that only stock a container
    float   calculateWaitingBonus(double gameHours) const;
    int16_t getInProgressBonus() const;                    // within-tier hysteresis margin (50)

private:
    std::vector<std::string> rungNames;   // the ladder, highest first
    DecisionRungs            decisionRungPositions;
    DistanceFactorConfig  distanceFactorConfig;
    InProgressBonusConfig inProgressConfig;
    BelowMinimumConfig    belowMinimumConfig;
    RefillAgainstWorkConfig refillAgainstWorkConfig;
    BoundGoodsConfig      boundGoodsConfig;
    SameGoodsConfig       sameGoodsConfig;
    StockingConfig        stockingConfig;
    WaitingConfig         waitingConfig;
};
```

### Loading at Startup

`assets::loadWorkConfig(configRoot, human)` loads priority-tuning.xml after the work types, as `PriorityConfig::Get().loadFromFile(configRoot / "arbitration", "priority-tuning.xml")`, and then checks that the ladder has every rung the decision ranks on, in the order `critical_need`, `low_mood`, `player_order`, `urgent_need`, `own_unfinished_work`, `committed_work`, `ordinary_need`, `opportunistic_work`, `idle` (other rungs may sit anywhere among them): `decisionRungProblems` gives one error naming each missing rung, else one naming the first two out of order. The ladder holds at most 255 rungs; position 255 marks a task nothing has ranked. Any problem fails the game load and is shown on the loading scene ([Config Loading](../../../technical/config-loading.md)).

---

## Tuning Guidelines

Tier is decided first and is not tuned by a score: reorder the rungs in `<ladder>`, or fix the offer that files an option on the wrong rung. The knobs below only reorder options inside a tier.

### When to increase the distance factor

**Symptom:** Colonists walk across the map for a task when a nearby one of the same tier exists.

**Fix:** Increase `<DistanceFactor><factor>` so every metre outweighs the other terms more, or decrease `<scale>` so the first metres do and the far ones differ less.

### Skill bonus (no knob)

The skill bonus is `min(skillLevel * 10, 100)`, fixed in AIDecisionSystem; `priority-tuning.xml` has no skill setting. If skill must count for more against distance, lower `factor` instead.

### When to change the hysteresis margin

**Symptom:** Colonists flip between two same-tier tasks, or stick to a far task when a much nearer one appears.

**Fix:** Raise `<InProgress><bonus>` against thrashing, lower it against stickiness.

### When to change the storage priority weight

**Symptom:** A higher-priority storage container is stocked after a nearer lower-priority one, or the reverse is wanted.

**Fix:** Raise or lower `<StoragePriority><weight>`. At 300 a level is worth the first 60 m of walk, and more metres farther off. `<BelowMinimum><bonus>` says how many levels being short of a minimum is worth.

### When to change the work priority step

**Symptom:** A colonist set to favor a kind of work still takes whatever is nearest, or crosses the whole base for it.

**Fix:** Raise or lower `<WorkPriority><pointsPerStep>`. Divide by 5 for the metres of walk a step is worth between two sources of the same goods.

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
