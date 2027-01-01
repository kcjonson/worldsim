# Colonist Needs System

**Status:** Design  
**Created:** 2024-12-04  

---

## Overview

Colonists have physical and emotional needs. Some needs drive behavior (actionable), others contribute to mood. This document defines ALL need mechanics in one place.

---

## Needs are data

A need is a data entry: its name, how its level moves (draining with time, or set by the colonist's surroundings), its seek, urgent, and critical levels, and what meets it, a chain of steps the colonist carries out or work another colonist does for it. Each kind of creature lists the needs it has, so a cow can need milking and a colonist cannot, and a mod adds a need with a file. The entries and the chains behind them are specified in [Queries and chains](../../../technical/queries-and-chains.md#needs).

A new colony's needs fall more slowly while its player is learning ([Learning my surroundings](../../features/game-start/tutorial.md#learning-my-surroundings)).

## Actionable Needs

These create tasks. When they drop below threshold, colonist seeks fulfillment.

### Hunger

| Property | Value |
|----------|-------|
| Seek Threshold | ~50% |
| Urgent Threshold | ~25% |
| Critical Threshold | ~10% |
| Failure Effect | Starvation damage |
| Fulfilled By | Eating food (Edible capability) |

Different foods restore different amounts. Food quality + colonist preferneces affects mood.

**eating effects need to use bathroom**


### Thirst

| Property | Value |
|----------|-------|
| Seek Threshold | ~50% |
| Urgent Threshold | ~25% |
| Critical Threshold | ~10% |
| Failure Effect | Dehydration damage |
| Fulfilled By | Drinking water (Drinkable capability) |

Clean vs dirty water affects health. **Drinking accelerates bladder need** (biological loop).

### Energy (Sleep)

| Property | Value |
|----------|-------|
| Seek Threshold | ~30% |
| Urgent Threshold | ~20% |
| Critical Threshold | ~10% |
| Failure Effect | Collapse where standing |
| Fulfilled By | Sleeping (Sleepable capability) |

A sleep lasts 8 game hours, and his Energy rises steadily through it: a full night adds 100 times the place's sleep quality, so a night on a Straw Bed restores 70, on a Sleeping Spot 55, and on the ground 50. Woken early, he keeps what he has slept so far. While he sleeps his Energy doesn't otherwise fall, his other needs fall at half speed, and he doesn't get bored. Better sleeping spots = more recovery + mood bonus.

On the ground he sleeps clear of anything planned and not built yet (a foundation, a wall, furniture to be set up), all of him, when there is clear ground within 20 m he can walk straight to. Otherwise he sleeps where he is.

How strongly a colonist wants to sleep is to become a weighted curve over Energy, guaranteed only at its ends (asleep where they stand at 0, no sleep at 100), which a Sleep block in a [schedule](./schedules.md#how-much-a-colonist-wants-to-sleep) swaps for a stronger one. The thresholds above are what decides today.

### Bladder / Poop

| Property | Value |
|----------|-------|
| Seek Threshold | ~30% |
| Urgent Threshold | ~20% |
| Critical Threshold | ~10% |
| Failure Effect | Accident |
| Fulfilled By | Toilet capability OR outdoor spot |

**Accelerated by drinking / eating.** Each drink / food adds to bladder / poop need.

**At a toilet:** he goes to the nearest free toilet he knows of within 300 m, before any spot on the ground. One colonist uses it at a time. Nobody waits for one: when every toilet is taken, too far, or out of reach, he goes on the ground. A toilet leaves no Bio Pile and never fills up. If it is removed while he uses it, he finishes and still leaves no pile.

**Outdoor Relief Rules:**
- Must be outdoors
- NOT adjacent to water sources
- NOT on anything planned and not built yet, unless every spot he considers (16 within 20 m) is on it
- PREFER near existing waste (clustering)
- PREFER away from high-traffic areas
- Creates "Bio Pile" entity, a loose thing haulers take to a storage container the player has ticked Waste on

**Accident Consequences:**
1. Major mood penalty (embarrassment)
2. Hygiene drops to zero
3. Social penalty if witnessed
4. Creates Bio Pile at location (requires cleanup)

### Hygiene

| Property | Value |
|----------|-------|
| Seek Threshold | ~40% |
| Urgent Threshold | ~25% |
| Critical Threshold | ~15% |
| Failure Effect | Continuous mood/social penalty |
| Fulfilled By | Washing (Washable capability) |

Drops to zero on bathroom accident. Low hygiene = others like you less.

A colonist washes at water the way it drinks: below the seek threshold it walks to the nearest shore it remembers and washes there, which restores Hygiene fully. Every shore point is both Drinkable and Washable, so baths and showers are more Washable sources for the same search.

### Recreation

| Property | Value |
|----------|-------|
| Seek Threshold | ~30% |
| Urgent Threshold | ~20% |
| Critical Threshold | ~10% |
| Failure Effect | Work efficiency drops, mood penalty |
| Fulfilled By | Enjoying nature, which takes a long time for a little gain and keeps what it gained when cut short |

Drains at a steady rate while the colonist is awake, and not at all while he sleeps; only enjoying nature restores it. Below the seek threshold, or the level the player's work table sets in its place ([Work priorities](./work-priorities.md#recreation)), a colonist walks to a spot within 30 m and enjoys nature there for up to two game hours, gaining 5% an hour as it goes, ahead of opportunistic work.

### Temperature

| Property | Value |
|----------|-------|
| Comfort Band | Colonist-specific range (e.g., 15-25°C)
| Seek Threshold | ~40% |
| Urgent Threshold | ~25% |
| Critical Threshold | ~15% |
| Effects | Outside band increases Energy decay, reduces sleep recovery, and can apply mood/health penalties when extreme |
| Fulfilled By | Warmer/colder locations, shelter/indoors, fires, clothing (future) |

Temperature is a need: a colonist needs to be neither freezing nor too hot. It does not drain with time the way hunger does. Its level is set by where the colonist is and what the weather and the hour are doing, so it falls when they are outside their comfort band and recovers when they are back inside it. A colonist meets it by going somewhere warmer or cooler: shelter, a fire, shade, and later clothing, which widens the band ([Clothing](./clothing/README.md)).

### Flee

| Property | Value |
|----------|-------|
| Trigger | Active threat |
| Fulfilled By | Reaching safety |

Highest priority. See Panic in [AI Behavior](./ai-behavior.md).


---

## Mood System

Mood is a composite score from all contributors. Range 0-100%.

### Mood Contributors

Mood has two parts ([Mood](./mood.md)):

| Contributor | Source |
|-------------|--------|
| Need satisfaction | 100, less what each unmet need costs, the costs added |
| Mood effects | Carried by [thoughts](./thoughts.md). Everything else that changes how a colonist feels (surroundings, comfort, company, work they like, things that happen to them) reaches mood as a thought |

### What a need costs mood

Each need takes its own points off mood, and a need that is met gives no credit against one that is not: a colonist who is freezing is in a bad mood however well fed they are.

Every need has a cost, the most mood it takes off at its worst, and the penalty curve says how much of that cost applies: nothing at or above the comfortable level, rising gently to the warning level, then steeply to the full cost at an empty need. The needs score is 100 minus the sum of those costs, never below 0. Because the costs add and do not average, giving a creature another need changes nothing about what the others cost.

Every need can interrupt work when it gets bad enough, the ones that cannot kill included: work can run for days, and a colonist who never stops to wash or rest ends up in a low-mood behavior over it. The levels are tuned so that meeting the need comes first. A colonist leaves a long job to go and enjoy nature before they have a fit and wreck the room because they have worked too long.

These are the costs:

| Need | Cost |
|---|---|
| Temperature | 60 |
| Hunger | 25 |
| Thirst | 25 |
| Energy | 20 |
| Hygiene | 15 |
| Recreation | 15 |
| Bladder | 10 |
| Digestion | 10 |

The creature that has mood gives each cost, as a `<moodCost>` row in its own definition (for colonists, the human's), so a need is not tied to one mood cost across kinds of creature, and a need of such a creature with no cost is a load error. A mod that adds a need to the human adds its `<moodCost>` row with it. The penalty curve, which every need shares, along with the easing and the bands, is the creature's `mood.xml`.

### What low mood does

See [Colonist Mood](./mood.md): the roll curve, the behavior list, refusing work and food, and relief.

---

## Need-Capability Mapping

| Need | Capability Required | Example Entities |
|------|---------------------|------------------|
| Hunger | Edible | Berry Bush, Meals, Raw Meat |
| Thirst | Drinkable | Pond, Well, Water Bottle |
| Energy | Sleepable | Ground, Sleeping Spot, Straw Bed |
| Bladder | Toilet | Latrine, Toilet, Ground (fallback) |
| Hygiene | Washable | Pond, Bath, Shower |
| Recreation | None | Enjoying nature, at a spot nearby |

See [Entity Capabilities](../world/entity-capabilities.md) for full capability definitions.

---

## Related Documents

- [AI Behavior](./ai-behavior.md) — How needs trigger behavior rungs
- [Colonist Attributes](./attributes.md) — Static personality traits
- [Entity Capabilities](../world/entity-capabilities.md) — How entities fulfill needs

---

## Historical Addendum

This document consolidates content from two previous files. Original discussions preserved below.

### Previously in docs/design/mechanics/colonists.md

The original colonists.md file contained a "Basic Needs" section that listed:

**Survival Needs:**
- Eat (Hunger)
- Drink (Thirst) 
- Sleep (Energy)
- Use bathroom (Bladder)
- Wash (Hygiene)

**Wellbeing Needs:**
- Recreation/Fun
- Shelter (from weather)
- Flee (from danger)

This was duplicated in needs-system.md with more detail. The colonists.md file also had a "Dynamic Status" section with the same mood/breakdown thresholds now consolidated here.

**Note from original:** "Drinking accelerates bladder need, creating a realistic biological loop."

### Previously in docs/design/systems/needs-system.md

The original needs-system.md had its own "MVP Scope" section:

```
**Phase 1:** Hunger, Thirst, Energy, Bladder. Ground sleeping, outdoor bathroom with Bio Pile. Basic mood (need satisfaction only).

**Phase 2:** Hygiene, Recreation, Shelter. Mood thoughts.

**Phase 3:** Full mood system with all contributors. Breakdown behaviors.
```


### Consolidation Date
- **2024-12-04:** Merged mechanics/colonists.md (needs sections) + systems/needs-system.md → game-systems/colonists/needs.md
