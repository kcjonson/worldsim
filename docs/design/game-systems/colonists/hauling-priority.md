# Hauling priority

**Status:** Built (WOR-1862), loads of several kinds of goods for storage included.
**Created:** 2026-12-27

What a hauler does next is one weighted score, like any other choice a colonist makes: how much the goods are needed, how far off they are, how long they have waited, and whether they are more of what he already carries. No haul goes first by rule, whatever the distance. One rule leaves hauls out: goods that only stock a container come from near it ([How far goods come](#how-far-goods-come)).

Hauling for a craft or a building site isn't covered: that is work on an order, and comes before stocking storage, but for a container short of its minimum ([Against other work](#against-other-work)). Needs short of urgent come after the order and before the stocking.

[What orders hauling](./priority-config.md#what-orders-hauling) has the rest of the order a haul is chosen in.

## What it replaced

Three things kept the score from deciding:

- Once a hauler had goods in hand, more of them came before any other haul, scores aside. In a test Bob walked over 150 m for single stones while a coat lay 6 m from him.
- A container below its minimum came before every one that wasn't, by one stick or by all of it, next door or a kilometre off.
- Distance stopped counting at 60 m, and nothing recorded how long a thing had waited, so every haul got the same bonus for it.

## The score

| Part | Worth | Why |
|---|---|---|
| Container level | 0, 300, 600, or 900, for Low to Critical | A level says where the rest goes |
| Below its minimum | 900, plus up to 150 by the share that is missing | Being short matters most, more than any level; how short matters a little |
| Cut for it | 1500 | Goods cut for a container's minimum go there while it is short of more than the load the hauler already has for it, whoever hauls them. If he set out with no such load, this holds though others fill it on his way |
| Distance | 0 at his feet, -300 at 60 m, -635 at 200 m, -967 at 500 m | Every metre counts, and each counts less the farther off it is |
| Waiting | 10 for each game hour, up to 200 | Nothing is left lying for good |
| More of the same | 150 | A load of stones looks more natural than a mix. Only for what he may add to his load ([Filling a load](#filling-a-load)) |
| His skill, his work numbers, the job he is on | As for any work | |

Distance is `-300 * log2(1 + metres / 60)`. It is the distance term of all work, so hauls stay comparable with cutting and building.

The metres of a haul are the walk to the goods and on to their container. With goods in hand he walks in anyway, so only what a haul adds to that counts. It is measured as one round that brings in both: the walk to the goods, on to their container, and on from there to the container his load goes to, less the straight way to that one from where he stands. When both go to one container the third leg is nothing. Otherwise a container far off would make a stone 150 m away and a coat 6 m away look alike. Work that isn't a haul or a cut for storage counts its own walk.

Waiting counts from when a thing was put down, dropped, or cut. A stone the world put there hasn't been waiting for anybody, so it gets nothing.

What is missing below a minimum leaves out what others are already bringing.

A pile remembers the container whose minimum its goods were cut or fetched for, while that one is short and takes them. A Critical container just as short, right beside the pile, gets the goods only when the other is about 180 m farther off. Goods for two containers that land in one pile count as all for the last one named. A hauler setting out to fill that container takes such a pile before another unless its trip is over 300 m longer. When the container is gone, the pile is like any other.

A container below its minimum starts ahead of one that isn't, whatever their levels: an empty Low one has 1050 where a Critical one has 900. Distance can still turn it round, and so can goods that have waited long, or his own work numbers.

The weights are in `priority-tuning.xml`.

## How far goods come

Hauling that only stocks or tidies takes goods that lie within 50 m of the container they go to. It is measured from the container, not from the hauler, so a stone at his feet stays where it is when the container is 60 m off, and one beside a container is his to put away from anywhere. Without it he walks 230 m for a load nobody is waiting for.

- Goods farther off stay where they lie, and are still fetched when something needs them.
- A container short of a minimum takes goods from as far as anybody goes for work, 2 km, until that minimum is met. Somebody already on his way finishes his trip, though others meet it first. So do a building site and a craft.
- What comes of something the player marked or ordered is hauled in from up to 2 km too: the wood of a marked tree, the carcass of a marked deer, a finished craft, and what comes out of something taken down or apart, the things in a container among it. Whoever marks ten trees wants the wood of all ten. Goods keep this from where they are set down until they are stored or used; put down again after that, they are like any other. A pile any of them lies on counts as asked for. It adds nothing to the score, and nothing shows it. Goods cut to clear a field or a building site don't have it, nor does what was simply lying about.
- Seed comes from as far while storage holds less of it than the fields that grow it want.
- It holds for loose goods, for goods out of a container of a lower level, for somebody's own things, and for the rest of a load that would score better in another container.
- What he has on him already is brought in from anywhere.
- Somebody clearing a field leaves what storage takes for hauling only where hauling will fetch it. Anything else they carry off the field themselves.

The 50 m is `<Stocking>` in `priority-tuning.xml`.

## Against other work

Tilling, building, and what the player marked come before stocking storage. Filling a container to its minimum is the exception: it is weighed against them, hauled or cut for, by how much is missing and how far the trip is. A field takes one person very long, and nobody who works it would refill the berries before it is done.

It counts for less there than between two hauls, or one missing stick would stop a house. In place of the 900 to 1050 for being short it gets 60, and up to 465 more by the share that is missing. That it was cut for the container counts for nothing. Level, distance, and waiting count as they do between hauls. The longest trip he leaves work for that he is already at:

| Container | A quarter missing | Half missing | Empty |
|---|---|---|---|
| Low | 20 m | 45 m | 120 m |
| Medium | 100 m | 150 m | 300 m |
| High | 260 m | 360 m | 660 m |
| Critical | 580 m | 780 m | 1,380 m |

Skill at that work and the player's numbers move this, as they do between any two jobs.

- It starts once a quarter of a minimum is missing and goes on until that minimum is met, by the most that was missing in that time. So nobody leaves a field for one berry, and a container far off isn't left half full.
- Until then it waits for that work like any other stocking, and so does all stocking past the minimum.
- Who already has goods on them for a container's minimum brings them in first.
- Where other goods leave no room for a refill worth leaving work for, they bring those in first, and then go for it. That walk counts as part of the trip, and once begun it is walked to its end.
- What they carry for a building site goes there first, before any container is filled, and a thing to install that is in their hands is installed first.
- While they can fetch an item for a building site, no container is filled with that item before it: the site would draw it out again.
- A refill that goes before work goes before needs short of urgent too, as the work does.
- A container that is used as fast as it is filled keeps counting by the most it was short, until it is met once. Setting another minimum starts afresh.
- One trip worth it is enough: they then go for whichever goods cost them least, as for any refill, which may lie farther off.
- Work for a craft still goes first: while there is some he could do, no container is weighed against anything.
- Of several short containers worth leaving work for, he takes the one he would have taken anyway.

## Filling a load

What he can carry is as in [Equipment](./equipment.md): both arms hold one stack of one bulky thing, like Wood, and the pack holds a stack of anything smaller in each slot, up to the weight he can bear. So arms never mix, and a pack may.

- With goods on him he goes on to whatever scores best, as long as it fits and fetching it now costs less than coming back for it, or for whatever else lies near enough to add. More of the same has its lean, so loads are mostly one kind, with something else along when it lies close by.
- However cheap it would be to fetch now, he adds only what is worth the walk it adds to his way in. The walk costs what distance costs in the score, and saving a later trip is worth 425, so he goes about 100 m out of his way: for a stone up to 50 m straight past him. Cuts go by the same rule. Food and tools don't.
- Once he holds all that a container is short of, what others are bringing counted, it waits for him alone, and the walk costs up to three times as much, by the share of its minimum that is missing without his load:

| His load covers | The walk costs | He goes out of his way |
|---|---|---|
| An empty container's whole minimum | 3 times | 23 m |
| The last half | twice | 38 m |
| The last tenth | 1.2 times | 76 m |
| Only part of what is missing, or the container isn't short | as it is | 100 m |

- That is settled as he sets out for a source. What others take on for the container after that counts from his next choice, and doesn't turn him back.
- When the best source is too far, he adds a nearer one that isn't, if there is one. The far one he goes for once the load is in, when it is still the best thing to do.
- A kind he has none of joins by the same rules as more of what he has, without the 150. The limit is for the whole load: he is in a hurry once it covers what the container is short of, of every kind in it and the one he would add. Only a load that is all food and tools takes more food and tools past the limit.
- A pile joins only if he can lift as much of it now as he could with his load down, and the container must have a slot left beside what he already has for it. A pile that doesn't join is weighed as his next job.
- What joins a load goes to the same container as the rest of it, even a kind that would score better in another. Goods for several containers on one round can come later.
- At the container he puts in one kind after another, at one visit. Each is shared out between it and any container where it would score better, by [Two requests](#two-requests).
- An armful can go with small goods in the pack, as one load. He keeps both when the player takes him over, and between two puts. Of his needs only a critical one interrupts an armful, and he puts it down when that needs his hands. The pack goods stay on him.
- When the best haul doesn't fit his load, or goes to another container, he brings in what he holds first, then goes for it. He never drops goods to go sooner. A load for storage that a need, a sleep, or the player took him off is brought in the same way, before other work of its kind; so is one whose container stops taking it, to another that does. Goods left over from a craft or a building site were never for storage, so they wait their turn by score. What he cut or picked up to fill a container's minimum goes to that container while it is short and takes it, or he would cut for it again and again. What is left past the minimum goes by score ([Two requests](#two-requests)). Other goods he gathered go to whichever container scores best for them, which may not be the one he set out for. Food and tools go only where they were fetched for, and so do goods taken out of another container: put back, they would be fetched again for ever. Once the container those were for takes them no more, or he can't get to it, they go to any other, and back where they came from only when nothing else takes them.

That covers a container that falls short while he is out, so no separate rule covers it.

Loads for a building site or a workbench are one kind. So are goods taken out of another container, which nothing joins, and somebody's own things go one a trip.

His task names what he brings in: "Stocking Small Stone and Shirt into storage", or "Stocking Small Stone and 2 more into storage". While he fetches, it names what he is fetching.

## Two requests

A container short of its minimum asks for exactly what is missing, less what is on its way, and that request has the below-minimum worth. For whatever else it has room for it asks at its plain level. One load may serve both, or a second container.

He sets out with a full load all the same. At the container he puts down what it is short of. The rest, or the whole load where it is short of nothing, is weighed there against every other request for it, a fill or plain storing: leaving it here is worth this container's level with no walk, and bringing it to another is worth what that haul scores from where he stands. Where another scores better he takes there what it has room for, or, where only its fill scores better, what it is short of. Everything else stays, between equals too. Goods taken out of storage go on only to a container that names them or is short of them, as for any pull, and never back where they came from.

Twelve sticks cut for a Low container short of 2, and another 60 m off:

| The other | Scores, here and there | The other ten |
|---|---|---|
| Low, short of 10 of 10 | 0, 750 | go there |
| Critical, not short | 0, 600 | go there |
| Low, not short | 0, -300 | stay |

Food and tools can't be shared out that way, since what he keeps would pass for his own. While the rest would score better elsewhere he fetches that much less, though never less than the first is missing.

## Examples

All for containers at Medium, unless the row says otherwise.

A hauler has three small stones in his pack. The coat and the other stones lie straight past him as seen from the container, so each adds twice its distance to his walk in. That holds for a container 20 m off, or 300 m. The coat and the stones go to one container, unless the row says otherwise. Goods more than 50 m from a container are there only for one short of its minimum, and the scores leave out the same 900 or more on each side.

| Choice | Scores | He |
|---|---|---|
| A stone 15 m off, or a coat 6 m off | 275, 221 | takes the stone |
| A stone 40 m off, or the coat | 83, 221 | adds the coat to his load |
| The same, but the coat goes to another container, beside the first | 83, 221 | brings the stones in, then takes the coat |
| A stone 40 m off, or the coat for a container 100 m past it | 83, -354 | takes the stone |
| A stone 150 m off, or the coat | -475, 221 | adds the coat, and leaves the far stone for another trip |
| A stone 40 m off, and nothing else | 83 | adds the stone |
| A stone 150 m off, and nothing else | -475 | brings the stones in, and then goes for it |
| A stone 15 m off, or the coat after a day on the ground | 275, 421 | adds the coat first, then the stone |

With empty hands the whole trip counts, to the goods and on to the container.

| Choice | Scores | He |
|---|---|---|
| Both trips 60 m: goods for a container 1 short of 20, or for an empty one with a minimum | 908, 1050 | fills the empty one |
| Both trips 60 m: the empty one, or a Critical container above its minimum | 1050, 600 | fills the empty one |
| The same, the empty one at Low | 750, 600 | fills the empty one |
| The empty one at Low, a trip of 200 m, or the Critical one, a trip of 60 m | 415, 600 | fills the Critical one |
| The empty one at Medium, a trip of 200 m, or a trip of 10 m for a container above its minimum | 715, 233 | fills the empty one |
| The one 1 short of 20, a trip of 500 m, or the trip of 10 m | 241, 233 | fills the one that is short |
| The same, but a trip of 600 m | 170, 233 | does the near one |
| Wood cut for an empty Low container, a trip of 100 m, or an empty Critical one, a trip of 10 m | 2125, 1883 | fills the Low one |
