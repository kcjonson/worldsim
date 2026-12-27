# Hauling priority

**Status:** Proposed, not built (WOR-1862)
**Created:** 2026-12-27

What a hauler does next is one weighted score, like any other choice a colonist makes: how much the goods are needed, how far off they are, how long they have waited, and whether they are more of what he already has in his arms. No haul goes first by rule, whatever the distance.

Hauling for a craft or a building site isn't covered: that is work on an order, and comes before stocking storage. Needs come before both.

## What it replaces

Three things keep the score from deciding today ([What orders hauling](./priority-config.md#what-orders-hauling)):

- Once a hauler has goods in hand, more of them come before any other haul, scores aside. In a test Bob walked over 150 m for single stones while a coat lay 6 m from him.
- A container below its minimum comes before every one that isn't, by one stick or by all of it, next door or a kilometre off.
- Distance stops counting at 60 m, and nothing records how long a thing has waited, so every haul gets the same bonus for it.

## The score

| Part | Worth | Why |
|---|---|---|
| Container level | 0, 300, 600, or 900, for Low to Critical | As today |
| Below its minimum | 300, plus up to 900 by the share that is missing | An empty container is urgent, one a stick short is not |
| Distance | 0 at his feet, -300 at 60 m, -635 at 200 m, -967 at 500 m | Every metre counts, and each counts less the farther off it is |
| Waiting | 10 for each game hour, up to 200 | Nothing is left lying for good |
| More of the same | 150 | A load of stones looks more natural than a mix |
| His skill, his work numbers, the job he is on | As today | |

Distance is `-300 * log2(1 + metres / 60)`. It replaces the shared distance term, so all work is weighed by it and hauls stay comparable with cutting and building.

Waiting counts from when a thing was put down, dropped, or cut. A stone the world put there hasn't been waiting for anybody, so it gets nothing.

What is missing below a minimum leaves out what others are already bringing, as today.

The weights go in `priority-tuning.xml`.

## Filling his arms

With goods in hand he goes for more of the same as long as that outscores every other haul open to him, and as long as fetching it now costs less than coming back for it (as today). When another haul scores more, he brings in what he holds, then goes for that one. He never drops goods to go sooner.

That one rule covers a container that falls short while he is out, so the separate rule for it (WOR-1860) goes.

A trip still carries one kind of thing.

## Examples

All for containers at Medium, for a hauler with three stones in his arms unless it says otherwise.

| Choice | Scores | He |
|---|---|---|
| A stone 15 m off, or a coat 6 m off | 353, 259 | takes the stone |
| A stone 40 m off, or the coat | 229, 259 | brings the stones in, then takes the coat |
| A stone 150 m off, or the coat | -92, 259 | the same |
| A stone 15 m off, or the coat after a day on the ground | 353, 459 | the same |
| Empty hands: an empty container with a minimum, goods 200 m off, or goods 10 m off for a Critical container above its minimum | 865, 833 | fills the empty one |
| Empty hands: a container 1 short of 20, goods 500 m off, or goods 10 m off for a Low container | -322, -67 | does the near one |

## Open questions

1. Should a hauler pick up a different thing that lies on his way, when he has room for it? Proposed: not in the first version. It would mean trips with several kinds of goods and several destinations, which the sim doesn't have.
2. Is it right that a container barely below its minimum can wait for closer work? Until now one below its minimum always came first.
