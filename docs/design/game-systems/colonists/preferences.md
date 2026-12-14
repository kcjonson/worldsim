# Preferences

**Status:** Design
**Created:** 2026-12-14

---

## What it is

Every colonist likes some things and dislikes others. Ana loves butchering, can't stand turnips, and is happiest in a room with a window; Bo has never cared about anything much, until the afternoon he spent training the new dog. Preferences are what make two colonists doing the same day distinguishable. Dwarf Fortress found them the most retold part of a character, ahead of wounds and family (see [Thoughts](./thoughts.md#addendum-prior-work)).

A preference is a like or a dislike. Either is a fact about the colonist, not a meter. It's there or it isn't. It arrives in a single moment (a meal that came out perfectly, an afternoon working beside someone who loves the job) and the player learns of it when it happens.

A preference has a **strength**, a continuous value. The moment that makes a preference sets its starting strength (a bigger moment makes a stronger one), and later moments move it (see [Strengthening, weakening, and clearing](#strengthening-weakening-and-clearing)). It's not a meter: it changes only when a moment lands, never by filling or decaying on its own, and before the first moment there's nothing there at all. The player sees it as bands, mapped from the value in data: "loves", "likes", "dislikes", "can't stand". Every effect below scales with it.

How a colonist feels about **another colonist** is not a preference. That's an opinion, a score per pair moved by shared events ([Mood](./mood.md#signals-from-other-systems)), because feelings about people rise and fall by degrees in a way feelings about turnips don't.

## What a preference is about

A preference has a **subject**, which is one thing of one kind:

| Kind | Subject is | Example |
|---|---|---|
| Work | a row of the [work priorities](./work-priorities.md) tree, at any depth | likes Cooking; dislikes Butchering |
| Food | a food, or a food group | likes berries; dislikes turnips |
| Material | a material, or a material group | likes wood; dislikes rough stone |
| Animal | a species | likes dogs |
| Room | a kind of room, or a quality of one | likes rooms with windows; dislikes cramped rooms |

Kinds are data: a mod or a later system adds one by adding a kind entry and saying what its subjects are. Where the subjects form a tree (work rows, food groups, material groups), a like on a parent covers everything under it unless something below has its own like or dislike, which wins for that subject. "Likes Cooking, dislikes Butchering" is one colonist, and a fair one.

Broad preferences are rarer than narrow ones: liking Cooking, which covers Butchering and everything else under it, is less common than liking Butchering. A preference that develops in play always lands on the most specific subject the moment was about, so butchering well makes a like for Butchering, never for Cooking, and a moment for a subject with no preference of its own makes one there even when its parent carries one. Broad preferences come from backstory, and backstory weights make them less likely than narrow ones.

## What a preference does

Every preference does two things whatever its kind:

- **Mood.** Meeting the subject gives a good thought, or for a dislike a bad one, sized by strength: eating the food, working in the room, doing the work, handling the material, being near the animal. It shows in the world first: a colonist hums at the stove, pulls a face at the bowl, sighs on the way to the mop ([Thoughts](./thoughts.md)).
- **Leaning.** Where a colonist chooses between subjects, a like pulls toward one and a dislike away. It never overrides what the player set and never touches a forbid.

Each kind says what else it does and how the leaning lands:

- **Work.** Leaning is a small score term in selection, under the player's own priority, so it decides between two rows the player set equal. Learning: skill rises faster in liked work, slower in disliked. Speed: liked work goes a little faster, disliked a little slower, one part of the work speed the priorities table's hover breaks down.
- **Food.** Leaning is which meal a hungry colonist takes when there's a choice within reach, against distance and quality.
- **Material, Animal, Room.** Mood alone for now, plus leaning wherever a choice is offered later (which bed, which seat at the table). Later, a liked material will also give better results when worked, as in Dwarf Fortress; not in this pass.

All sizes are data, per kind, and each is the size at full strength.

### Dislikes are strong on purpose

Other games only reward liked work and leave disliked work neutral. Here a dislike is a real cost, and managing it is part of running the colony. A colonist kept on work they can't stand works slower, learns less, and takes a bad thought each time, and those thoughts add up to low mood and its behaviors: snapping at people, refusing work, an outburst ([Mood](./mood.md)). The priorities table never stops the player assigning disliked work, and shows the dislike in the cell, so the choice and its risk are both the player's.

### Shared preferences warm people to each other

Opinions of other colonists are their own system ([Mood](./mood.md#signals-from-other-systems)), but preferences feed it one way. When two colonists meet a subject together that they both like (eating a meal both love, working side by side at a job both enjoy, or grumbling through a chore both dislike), each one's opinion of the other rises a little. Two colonists who both love dogs end up friends without anything else in common.

### Using what you know

There's no separate gift or favour system. A player who knows Ana loves berries and serves berries at the feast gets Ana's good thought through the ordinary rules above; knowing a colonist's preferences is useful because the effects are real.

## Where preferences come from

**Backstory.** A colonist's starting likes and dislikes come from their background: a former ranch hand likes the Animals rows and dogs, a scholar likes Research and quiet rooms. Backstory says what's likely; the roll at spawn, from the colonist's seed, picks.

**Moments in play.** Likes and dislikes change during the game. A moment is a single event that can create one, by chance, for the most specific subject it was about. The shapes are shared across kinds; each kind says what its moments are.

| Moment | Can create | For work | For food |
|---|---|---|---|
| A good time with it | a like | finishing work in a good mood | a meal eaten in a good mood |
| It going well | a like | a fine-quality result, a job done unusually fast | a fine meal |
| Sharing it with someone who likes it | a like | working beside, or being taught by, someone who likes it | eating with someone who loves it |
| The first three times | a like or a dislike, both more likely than later | the first three times at an unfamiliar kind of work | the first three tastes |
| A bad time with it | a dislike | finishing work while miserable | a meal eaten while miserable |
| It going badly | a dislike | a ruined craft, an injury on the job | food poisoning |
| Sharing it with someone who dislikes it | a dislike | working beside someone who hates it | eating with someone who complains |
| A fond or bitter recall | a like or a dislike | | |

A recall is the colonist remembering an old thought ([Thoughts](./thoughts.md)). A fond recall of something is a like-type moment for it, a bitter one a dislike-type moment, one moment each like any other.

Each moment has a chance, in data. Most moments create nothing. The chances lean toward likes: in play, most new preferences are likes, and new dislikes come mostly from bad first tries, with backstory supplying the rest. Moments that strengthen a dislike the colonist already holds aren't dampened; a dislike, once there, deepens as readily as a like. The player never sees a chance or a progress bar; they see the moment that landed.

### Strengthening, weakening, and clearing

Once a colonist holds a preference, moments for its subject move its strength instead of rolling for a new one. A like-type moment on something they like makes the like stronger, and a dislike-type moment makes it weaker, each by the moment's size; dislikes work the other way round. A preference weakened to nothing clears: the colonist is neutral again and the budget slot is free. It doesn't flip straight from a like to a dislike; a new one has to form from a later moment. That's how a colonist grows into a love of something, grows out of a dislike, or sours on a job.

## Budgets

Each colonist has a likes budget and a separate dislikes budget, per kind: the most work likes they can hold, the most food likes, and so on. The caps are separate so that caring about one kind never crowds out another; a colonist full of food likes still has room to find a job they love. A colonist whose budget is full for a kind can't gain a new like of that kind until one clears. The same goes for dislikes.

Budgets come from backstory and traits, and the starting likes don't have to fill them. A colonist rolled with few work likes and a roomy budget is someone who hasn't found their thing yet, and play can give them one. A child starts with budgets that are almost empty and finds their likes growing up; first times matter most to them, which is why first times count for more. "First" is a colonist's first three times with a subject, counted for life: a long gap doesn't make it new again.

## What the player sees

- A thought when a like or dislike appears, clears, or crosses into another band, naming the subject: "Bo found he really enjoys training animals.", "Ana loves butchering now."
- A line in the dossier's Bio for each like and dislike, grouped by kind, with where it came from when there was a moment: "Loves butchering (since the harvest feast)". Backstory likes read as backstory.
- Work likes also show as a mark in the [priorities table](./work-priorities.md) cell for their row.
- The behaviour in the world: humming, grumbling, the colonist drifting to what they like when the player has left them a choice.

Nothing shows how close a colonist is to a new like, because there's no such thing as close.

## Data

- Kind entries: the kind's subjects and their tree, what meeting a subject is, its moments, and its effect sizes.
- Backstory entries name likely likes and dislikes by kind and subject, with weights, and give budget sizes per kind. Traits can widen or narrow a budget.
- Moment entries: the trigger, the kind and subjects it applies to (any by default), the chance, and whether it makes a like or a dislike.
- A colonist's likes and dislikes are saved with them: the kind, the subject, like or dislike, and the moment it came from.

## Related documents

- [Work priorities](./work-priorities.md): the table that shows work likes beside the player's own settings
- [Thoughts](./thoughts.md): the thoughts preferences give, and recall
- [Mood](./mood.md): opinions of other colonists, and the mood thoughts add to
- [Attributes](./attributes.md): backstory and traits that seed preferences and budgets
- [Skills](./skills.md): learning rate
- [Priority Config](./priority-config.md): the score term work likes add
