# Colonist AI Behavior

**Status:** Design  
**Created:** 2024-12-04  

---

## Overview

Colonists are autonomous agents who make their own decisions. The player influences behavior through priority settings and environmental design, but does not micromanage individual actions.

**Core Experience Goal:** Leave the game running and watch colonists take care of themselves. They eat when hungry, sleep when tired, work when able, and wander when idle.

---

## Decision Hierarchy

Colonists always evaluate what to do in this fixed order. A higher rung interrupts a lower one. The key is lexicographic: a `(rung, score)` pair is compared rung-first, so any `critical_need` option beats any `ordinary_need` option regardless of distance or skill. See [Colonist Task Arbitration](../../../technical/colonist-task-arbitration.md) for the implementation.

| Rung                  | Trigger                                          | Example                            |
| --------------------- | ------------------------------------------------ | ---------------------------------- |
| `survival`            | Active threat, flee (reserved)                   | Being chased by a predator         |
| `critical_need`       | Need below its critical threshold                | Bladder emergency                  |
| `low_mood`            | A low-mood behavior during a mood episode        | Snapping at a colonist             |
| `player_order`        | An order the player gave                         | Harvest that bush                  |
| `urgent_need`         | Need below its urgent threshold                  | Very hungry, leaves its work       |
| `own_unfinished_work` | A craft whose part-done unit the colonist holds  | Back to the half-made axe          |
| `committed_work`      | A queued craft, build, teardown, site clear, or placement carry, and its provisioning | Finish the house foundation        |
| `ordinary_need`       | Need below its seek threshold                    | Slightly hungry, seeks food        |
| `opportunistic_work`  | Needs satisfied; loose work available. Filling a container short of its minimum can go before committed work ([Against other work](./hauling-priority.md#against-other-work)) | Haul items, stock storage, harvest |
| `idle`                | Nothing else to do                               | Gather food for larder, wander     |

What a colonist does at each rung (a need's chain, a piece of work, an idle chain, a player's order, a low-mood behavior) is defined in data as chains of steps whose targets are picked by queries ([Queries and chains](../../../technical/queries-and-chains.md#rungs), which holds the ladder); the rungs say only what comes first. A low-mood behavior sits directly below critical needs and above the player's orders ([Mood](./mood.md#the-episode-cycle)), and [Interruptable crafts](../../../technical/interruptable-crafts.md#the-ladder) gives urgent needs and a crafter's own unfinished work their rungs.

`committed_work` sits above `ordinary_need`: a colonist finishes a committed craft or build before addressing a slightly hungry or tired state. Only a critical need, a mood episode, or a player's order takes a colonist off committed work; an ordinary need does not. See [Colonist Task Arbitration](../../../technical/colonist-task-arbitration.md), section 3, for the locked design basis (multi-colonist crafting section 2b, "finishing is very high priority").

### `survival` (reserved)

Colonist is actively threatened — chased by predator, caught in fire, etc.

**Behavior:** Seek safety by running toward shelter or other colonists.

**Design Note:** RimWorld's panic is criticized because colonists flee randomly into more danger. Our panic must pathfind to actual safety.


### `critical_need`

Any physical need falls below its critical threshold (set per need in the needs config, ~10% for most). Colonist immediately addresses it, bypassing all other priorities including active work orders. With no food or water it knows of, that means going to look for some, asleep or not.


### `low_mood`

A colonist in a mood episode acts on one of the low-mood behaviors, which outrank the player's orders: it cannot be drafted or directed until the episode ends. A critical need still interrupts it. See [Mood](./mood.md#the-episode-cycle).

### `player_order`

An order the player gave a colonist, such as harvesting a bush they clicked, runs as a chain on this rung and outranks work and needs below a critical one. Direct control is not a rung: it suspends the colonist's AI altogether. See [Player Control](../../features/player-control.md).


### `urgent_need`

A need below its urgent threshold; see the ladder table in [Interruptable crafts](../../../technical/interruptable-crafts.md#the-ladder).

Urgently hungry or thirsty with no food or water he knows a way to, a colonist puts down his work and goes looking for some ([Memory System](./memory.md#search--discovery-behaviors)). He wanders with no place to keep to, however far that takes him, and his card reads "Seeking food/water". The moment he sees some he goes to it, and once he has eaten or drunk he goes back to his work. Food he knows of that isn't ripe yet, or that someone else is taking, is no reason to look: he works on and waits for it. Too tired as well, he sleeps until the worst of it is over before he goes. Where there is nowhere to go looking, on an islet or shut in by walls, he gives it up after a few tries and gets on with his work, taking down the wall if he was told to, and tries again every so often. A grubby or bored colonist never goes looking.

### `own_unfinished_work`

A craft whose part-done unit the colonist holds; see the ladder table in [Interruptable crafts](../../../technical/interruptable-crafts.md#the-ladder).

### `committed_work` (sticky)

A queued craft or build order and its entire provisioning chain (haul, harvest). The colonist commits to this work and will not switch to a same- or lower-rung task without a large score advantage. A need only past its seek threshold (`ordinary_need`) never interrupts it; one past its urgent threshold (`urgent_need`) or its critical one (`critical_need`) does, besides a mood episode or a player's order, and the colonist returns to finish afterwards, the work kept ([An urgent-need rung](../../../technical/queries-and-chains.md#an-urgent-need-rung)).

This rung is the mechanism that implements the "finishing is very high priority" invariant from [Multi-colonist Crafting](../../multi-colonist-crafting.md). Chain steps (provisioning hauls and harvests that serve an active work order) are on `committed_work`, not `opportunistic_work`, so they stay bound to the parent order. A craft's materials are fetched from loose piles and from storage containers the colony knows, the shorter trip first, and are cut fresh only when neither has any.


### `ordinary_need`

Physical needs have dropped below comfortable thresholds. Colonist seeks entities that fulfill the most urgent need.

**Key Constraint:** Colonist must KNOW where to find fulfillment. No omniscient pathfinding to unseen resources. See [Memory System](./memory.md).

**Hunger sources.** A hungry colonist eats the food it can reach that best trades distance against how good it is, whatever kind: its own pack first (no walking), then a ripe berry bush, a loose pile of food it remembers, or a storage container the colony knows that holds food. From a pile or storage container it takes one meal, enough to stop being hungry, and leaves the rest for everyone else; from a bush it keeps what the cut gives. A full pack never stops it eating: at the food it puts away just enough of what it carries to make room for the meal, never a tool, and cargo it is carrying for someone's work last. The one limit: a colonist whose every pack slot, belt slot, and hand holds a tool can't make room, and its take lifts nothing. Stored food is the buffer between harvests, so a colonist whose bushes are all regrowing eats from the larder instead of waiting. Colonists can starve, but only if they never find food: another colonist's work (hauling the berries to a storage container, cutting the bush for a goal) never keeps food from a hungry one, though a hungry colonist prefers food nobody is heading for. Between two hungry colonists of different urgency, the critically hungry one takes food the routinely hungry one was walking to; at equal urgency the first to claim it keeps it, and the other looks elsewhere. See [Task Claims](../../../technical/task-claims.md#need-chains-claims).

**Water.** A thirsty colonist drinks, and a grubby one washes, at the nearest shore it remembers. Water never runs out, so any number of colonists drink and wash at one shore point together. Drinking and washing are separate tasks at the same water: a colonist low on both takes a critical need first, else drinks first, then does the other.


### `opportunistic_work`

Needs comfortable; no active work order. Colonist does available work: haul loose items to storage, stock containers, undirected harvest. The player's work priorities and the colonist's own preferences affect within-rung ordering, and a forbidden row is never offered ([Work Priorities](./work-priorities.md), [Preferences](./preferences.md)).


### `idle`

Nothing else to do. Colonist gathers food into its own pack (only while the pack holds none) or strolls about near home, which:
- Looks natural (no frozen standing)
- Creates social interaction opportunities

He strolls about a place, not off across the map. The place is drawn from where he last slept, ate, and worked, where he slept by far the likeliest, and he keeps to it for some hours before he draws again. When he is somewhere else, he drifts back toward it a stroll at a time. A colonist who has done none of the three yet stays about where he fell idle.

The places and their weights are data ([Queries and chains](../../../technical/queries-and-chains.md#the-place-he-idles-about)).


---

## The Task Queue

Each colonist has a visible queue showing current and pending tasks. The queue is **computed on-demand** from the colonist's current needs and memory — it's not a pre-planned schedule.

**Shows:**
- Current task with progress
- Pending tasks in priority order
- Reason each task was selected

**Implementation:** See [Decision Trace](./decision-trace.md) for the system that powers this display.

**Player Value:** "Why isn't Bob eating?" → Check queue → "Oh, he's drinking first because Thirst is at 35%."

---

## Claims

When a colonist accepts work, its task claims what it will use: the berry bush, the units it will take from a pile, the room it will fill in a storage container. Other colonists see those claims and pick something else, so two colonists never cut the same plant or haul the same units. Food is the exception: a hungry colonist still takes a bush or berries that another colonist's work or idle gathering holds, and one a less urgent eater holds, though it picks food nobody holds first when it knows some. The one other exception is a mood episode: a colonist in one takes the thing his episode is for even when another colonist is on his way to it, and that colonist does something else. Nothing else takes a target from a colonist, not even a starving one ([Bumping](../../../technical/task-claims.md#bumping)). See [Task Claims](../../../technical/task-claims.md).

---

## Task Selection Algorithm

The sketch leaves out `low_mood`, `urgent_need`, and `own_unfinished_work`.

```python
def select_task(colonist, task_registry, priority_config):
    # Build a list of (rung, score) candidates; return the lexicographic winner.
    # A higher rung wins. Score orders within the same rung only.

    if is_threatened(colonist):
        return flee_to_safety()  # survival: reserved (no threats yet)

    for need in colonist.needs:
        if need.value < need.critical_threshold:
            return fulfill_need_urgently(need)  # critical_need: preempts everything below; looks for a source if it knows none

    # player_order: handled by the order mechanism (separate epic)

    # committed_work: sticky, stays committed across ordinary-need interruptions
    active_order = get_active_work_order(colonist, task_registry)
    if active_order:
        return active_order  # Craft, build, or provisioning chain step for the order

    for need in colonist.needs:
        if need.value < need.seek_threshold:
            task = find_fulfillment(need, colonist.memory)
            if task:
                return task  # ordinary_need: actionable need

    # opportunistic_work: haul, stock, undirected harvest
    work_task = select_work_from_registry(colonist, task_registry, priority_config)
    if work_task:
        return work_task

    return idle()  # idle: gather food for larder, wander
```

See [Task Registry](./task-registry.md) for GlobalTaskRegistry architecture and [Work Priorities](./work-priorities.md) for detailed work selection algorithm.

### What a colonist can get to

A decision never searches for a path. For each place it considers, it asks nav whether the place is
joined to him by ground colonists have explored, which is a quick compare
([Nav mesh](../../../technical/nav-mesh-variable-resolution.md), 4.6). "Not joined" rules the place out
for this decision only. "Joined" is not a promise: a gap too narrow for him, or a wall he knows of,
can still stop him, and only a route answers that.

For a need, he takes the nearest few sources he remembers, by straight line, that are joined to him,
and asks for one route to whichever of them is nearest on foot. The route that comes back decides
which one he goes to. If none can be reached, he remembers "no way" for each of them and the next
decision tries the next few, so a source that is close but sealed off never keeps him from one a
little farther away. A need that finds no way in a round of 8 asks about 16 sources the next time,
then 32; a route that comes back resets it to 8. If the source he is sent to is claimed by another
colonist before the answer arrives, he drops his claims and decides again at once. A thing inside an obstacle, such as a tree to cut or a pile dropped at a bush's
centre, is walked to the spot beside it where he can stand; with no such spot it isn't offered.

"No way" is remembered per colonist, because it depends on his size and on the walls he knows. It is
recorded against the nav mesh's connectivity as it stands and against what he knows. When what he
knows changes (he learns of a wall or a door), every "no way" is forgotten at once. When the mesh's
connectivity changes (the ground changes, an obstacle is felled, a wall or door changes), only the
ones at least 300 AI updates old are forgotten, so a busy colony cannot keep wiping them; a way that
opens can go unnoticed for up to 5 s of play. A place he simply hasn't explored his way to is never
remembered as "no way"; it is out of reach only until ground between gets explored.

A colonist shut in by walls he knows doesn't try everything outside one by one. After three places in a row with no way to
them he looks how far the ground he can get to reaches, and then has no way to anything that lies past all of it, until what
he knows or the connectivity changes, as above. If that ground runs on to where the known ground ends, he isn't shut in.

The route comes a moment after he asks, usually two updates. While it is out he stands, and the panel
says "Finding a way" once the wait is noticeable; if he is already walking toward the same place
(a replan after he spots a wall, or after obstacles appear ahead of him), he keeps walking and
switches to the new route where he stands (at his projection onto the nearest leg of it), and the
panel says "Re-routing" if it is slow.

While the forward snap holds him inside an obstacle, his decisions wait, one interval each, up to 4;
if the wait runs out the route fails without a "no way" on the target.

A decision's cost: he is located once, and each place costs one component-label lookup and a
compare. Finding the spot beside a thing inside an obstacle is done only for the places that have
no label of their own and are on the mesh. A wander point must share his component label and fit
his disc; a wander already under way keeps its point and probes nothing.

---

## When a colonist decides

A colonist runs the selection above on an event, and otherwise now and then: every half second of play while he walks to what he chose, waits, or is in a low-mood episode (`AIDecisionSystem::kReEvalInterval`), and once a second while he strolls or idles (`kLookUpdates`). At work, asleep, or eating he looks for nothing better until his action ends or one of the events below wakes him. Nobody decides in a pause: what the player orders there is taken up once play goes on. `AIDecisionSystem::shouldReEvaluate` holds the triggers.

He decides at once when:

- he has no task (he just spawned, or finished or dropped one);
- he has arrived where his task leads, and as his action there starts. At its end he decides when it ended the chain, when the next step acts too, or when it lifted goods; when the next step is a walk he sets off without deciding. An animal follows the same rule. An interruptable action yields to the same or a higher rung, and one that is not interruptable yields to nothing ([Queries and chains](../../../technical/queries-and-chains.md#an-action-entry));
- something takes from him what he acts at or strolls for: its mark or goal is gone, the player switched the work off, he left the colony, a higher rung took its target, his order or episode is over, its item has nowhere to stand, or a placement was withdrawn. This is checked every frame, so canceling stops him at once at any speed. A decision that lets him finish is not asked for the same thing again;
- the player forbids or allows him some work, or goods he may carry;
- while he acts, one of his needs comes to be one he goes for, or eases past a level: a sleeper gets up to drink, say;
- while he sleeps, rests, or hauls, there is new work for the colony, which could come before what he is at. He decides on it at most once a second;
- the action system asks for a decision now: after a landed cut, or a pickup by a colonist already carrying goods from earlier legs of the same gathering;
- a need crosses into critical, unless he already serves a critical need. The crossing is measured against the needs that were critical at his last decision (`Task::criticalNeedsAtDecision`, one bit per need), so a need set critical directly by a dev verb or a test counts as a crossing, and one already critical when he spawns or finishes another task is caught by the no-task event. A need that recovers is struck from them at once, so it asks again when it next turns critical, though he decided nothing in between;
- his route fails (`NavState::CantFindWayTo`, a route answer of "no known way"), once, at the failure. If the decision that follows picks a target whose route fails too, later decisions wait for the interval until a route is found (`Task::routeFailureDecided`).

Waiting for a route is not an event: he stands with his movement off, decides on the interval like any other walk, and a route that comes back adds no decision.

Better work, or an ordinary need, is taken up to a second of play after it appears on a walking wander (idle or in search of food or water). At an action it waits for the action to end, but for what wakes him above.

Everything that persists runs on the interval: an urgent or critical need with nothing reachable to serve it, at work and asleep too, a route that keeps failing, a wait on regrowing food, food another eater holds. A critical need or a failed route no longer re-decides every frame for as long as it lasts. He never freezes either; each interval he looks again and takes whatever has become available.

---

## Related Documents

- [Needs System](./needs.md): What triggers `critical_need` and `ordinary_need`
- [Memory System](./memory.md) — What colonists know about
- [Decision Trace](./decision-trace.md) — Task queue display system
- [Work Priorities](./work-priorities.md): `opportunistic_work` behavior
- [Player Control](../../features/player-control.md): direct control and player orders
- [Entity Capabilities](../world/entity-capabilities.md) — How needs are fulfilled
- [Task Registry](./task-registry.md): Global task list architecture for `committed_work` and `opportunistic_work`
- [Priority Config](./priority-config.md): Within-rung score factors and thresholds
- [Task Chains](./task-chains.md) — Multi-step task continuation
- [Queries and chains](../../../technical/queries-and-chains.md): needs, actions, work, and behaviors as data; the authority for the ladder
- [Colonist Task Arbitration](../../../technical/colonist-task-arbitration.md): Authority for the (rung, score) key and the switch gate

---

## Historical Addendum

This document is derived from docs/design/systems/colonist-ai.md with the following changes:

### Removed MVP Scope Section

The original file had:
```
## MVP Scope

**Phase 1:** Tiers 5-7 only. Four needs (Hunger, Thirst, Energy, Bladder). One work type (Foraging). Basic queue display.

**Later:** Panic, Breakdown, Player Control, complex work types.
```


### Cross-Reference Updates

Original file referenced `../../mechanics/colonists.md` for mood thresholds. This is now in [needs.md](./needs.md).

### Consolidation Date
- **2024-12-04:** Moved from systems/colonist-ai.md → game-systems/colonists/ai-behavior.md
