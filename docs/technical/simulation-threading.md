# Simulation threading

**Status:** approved by Kevin, 2026-12-26. Step 1 of the [order of work](#order-of-work) is built. Of step 2, movers are drawn from a record of the last updates and not from the simulation, and so is everything on the screen that follows one: picking, the selection outline, the badges over heads and hunted animals, the box of an order tool, the lit ground of the sight cover, the minimap's dots, and "go to". A carried crate is drawn, picked, outlined, and marked by the same record. An order given on an animal names the animal, and its mark keeps where it truly stands. Each entity's random numbers are its own too, by the number of the update. True [pause](#pause) is built, and so is the steady tick, called an update in the code: the world moves in steps of 0.05 s of play, the picture lies between them 50 ms behind, and play slows down when they don't fit ([Main Loop Timing](./main-loop-timing.md#updates-and-frames)). That is step 2. The rest is not built.
**Created:** 2026-12-26
**Companions:** [Main Loop Timing](./main-loop-timing.md) (what runs each frame today), [ECS Patterns](./ecs-patterns.md), [Low Resolution Mesh](./low-resolution-mesh.md) (versions of the nav mesh), [Far Simulation](./far-simulation.md), [Wild Animals](./wild-animals.md), [Multiplayer Architecture](./multiplayer-architecture.md)

How the simulation and everything with AI run off the main thread, each entity on its own schedule: colonists, animals, raiders, and other colonies' people.

## Requirements

Each is Kevin's, given on 2026-12-26.

1. "walkers that are off of the visible area don't need to update at the same frame rate, be bound to the game ticks, or even really be on the main thread"
2. "its not just about animals. all AI entities can be moved off the main thread and managed on their own lifecycle"
3. "we should build what we need optimally for the long term for the best performance and expandability." How much work it is, and the risk to what is built, don't count.
4. When a computer can't keep up with the chosen speed, the game runs slower than asked. That isn't shown on the main game screen, "but somewhere hidden".
5. "pause should be a true pause. no need for the simulation to run during pause."

The rest is proposed.

## Today

- The simulation runs in ticks of 50 ms of play, on the main thread, one system after another, as many in a frame as are due. Before step 2 it ran once for each frame drawn, whatever the speed.
- At the game's pause the simulation is not updated ([Pause](#pause)).
- A colonist who is working looks for nothing better until his action ends or something wakes him. Whether his work still holds is checked every tick.
- Each decision sees what the one before it claimed, and takes effect at once.
- Some calls that look like reads write: a question to the nav mesh can wait for a worker and change routes.
- The same game doesn't play out the same way twice, though [Far Simulation](./far-simulation.md) (2.1) promises it.

## The design

### Time

- **A tick is 50 ms of play.** There are 20 a second at 1x, 60 at 3x, and 200 at 10x. Its length never changes, and every timer counts ticks, so neither the speed nor the frame rate changes what happens.
- **The simulation has its own thread.** The main thread takes input and draws. It never waits for a tick.
- **Drawing runs about 50 ms of real time behind, at every speed**, and blends between ticks, so walking is smooth at any frame rate and a slow tick isn't seen.
- **When ticks don't fit, play slows down.** Nothing is skipped, and nobody thinks worse. The speed really reached is shown in the dev tools with the other timings, and not on the game screen.

### Pause

- No tick runs, and nothing in the world moves, thinks, or changes.
- The player can still give orders, mark things, and draw plans. Marks, plans, the craft queue, storage rules, work priorities, and the other lists of the player's own are written at once, and a second plan is checked against the first. A canceled plan nobody has worked on goes at once.
- Three orders change a colonist and not a list: take control, release control, and walk. They show at once and are given just before the first update after the pause. Control released in the same pause costs nothing, and the last walk order wins.
- What only a system works out keeps its last value until time runs: jobs, rooms, door leaves, sight, posture, mood, and the work table's counts.
- Work already on another thread may finish, and waits for its update.

### The life of an entity

- **It sleeps until something wakes it**: it arrives, an action ends, a need crosses a level, it loses a claim, it gets an order, or something it was waiting for changes. Needs fall at a steady rate, so the tick of a crossing is known beforehand.
- **What it waits for is narrow**: this kind of thing, at this place, for this goal. "Something in memory changed" or "someone claimed something" would wake nearly everyone all the time.
- **Conditions say how they are watched.** When a definition is loaded, each condition in it is marked as an event, a time, or something that has to be asked again now and then. This covers mods.
- **An idle or stuck colonist looks again about once a second**, staggered, in case nothing woke him.
- **Whether current work still holds is checked every tick; what would be best is not.** The first is cheap and needs no search: the mark was taken off, the work was switched off, the goal is gone, the thing in his hand is gone. So cancelling stops him at once, as today.
- **Someone with an action under way doesn't look for better work** until it ends or he is woken. Orders and urgent needs wake him.

| | How its walking is worked out | Thinks |
|---|---|---|
| Colonists, and whoever a colonist can see | a step every tick | when woken |
| Wild animals no colonist can see | a step twice a second of play, by all the time since the last ([Far Simulation](./far-simulation.md), 3.1) | when woken |
| Groups that are records | the same way, along a route across the planet | when their next moment comes |

**Everyone keeps moving, seen or not.** A mover out of sight walks its route at its usual speed, round water, and can walk into view. It goes round trees and walls too wherever colonists have been; on sparse ground the mesh holds no trees ([Low Resolution Mesh](./low-resolution-mesh.md)). Only the bookkeeping differs.

Colonists take a step every tick even when the camera is elsewhere, since they look round as they walk. The camera changes nothing in any of this.

### One tick

| Step | What | How |
|---|---|---|
| Open | orders, results due now, who wakes | in order |
| Sense | sight into each one's own memory, needs | side by side |
| Decide | those awake choose; nothing in the world may change | side by side |
| Commit | choices take effect | in order |
| Move | walking and keeping bodies apart, from where everyone stood | side by side |
| Publish | copies for drawing and the panels | side by side |

- **A decision starts and ends inside one tick**, so it reads the world in place and nothing is copied, memories of up to 10,000 things included. It writes one thing: its first choice, a few others behind it, and what each would claim.
- **The world is read-only while deciding, by type.** What a decision is handed has no way to write. The notes a colonist keeps about what he can reach are written in Sense, since others read them.
- **Searches in the middle of a job** wait for the next Decide. Commit never searches.
- **The number of decisions in a tick is capped**, most urgent first, and so is the work each may do, counted and not timed.
- **Threads are used only where they pay.** A few small decisions run on the simulation's own thread. The steps above have at most two or three points where everyone waits for everyone.

### By place

Colonists far apart share almost nothing, so **each active place runs its tick side by side with the others**, and the steps above go side by side within a place only when it is busy enough. Two places become one before anyone in them could meet. Claims and goals belong to a settlement, which can have several places, and are settled in one order.

### Conflicts

- Commit takes choices in order: orders first, then urgency, then score, then a tie-break that changes every tick, so nobody always wins.
- **It checks again what the choice rested on**: its claims, and also that the goal still stands, the material is still the one settled on, there is still room in storage, and the amount is still needed.
- Whoever loses takes the next of his choices, or decides again next tick with a higher place in the order each time.
- **Taking over another's work** happens only in Commit, which removes his claim and wakes him.

### Work that takes longer than a tick

Routes, new ground, changes to the mesh, and making another colony read a finished version of what they need and run beside the ticks. A result lands on a tick fixed by counted work, never when a thread happens to finish. If it is late, play waits and drawing doesn't.

### The nav mesh

**This is the real limit at 10x.** On the old flat mesh, 50 movers in dense forest at 10x cost 12 ms a frame on average and 159 ms at worst, and 100 kept the one thread that changes the mesh busy 122% of the time. Threads for decisions don't help it. So:

- **Each area of the mesh has storage of its own**, in small pages. Areas are changed side by side and joined in a fixed order. The ground itself is not cut at an area's edge. With today's pages of 4,096 triangles, keeping an old version would copy far too much.
- **Ground is asked for before it is needed.** A colonist takes new ground every 4 m, which is 40 ticks, so it can be made ready and land on a set tick.
- **A new version every few ticks**, and at once for a wall or a door.
- **Cheaper trees**: a trunk as one point with a width, where it is now an outline of several corners. To be proven, crowded trees included.

### The ECS

- Components stay in packed arrays, in pages that don't move when one is added.
- Creating, destroying, adding, and removing are queued, and done in Commit in a fixed order.
- Each step declares what it reads and writes. Debug builds stop on anything undeclared.
- A write leaves a mark of its tick, so others can see what changed.
- Memories live outside the arrays. Only their owner's Sense step and Commit write them. Flat sorted arrays replace their hash maps later.

### Drawing, panels, and tools

- Each tick publishes a small record for each mover that can be drawn. Ground, plants, and walls are published as finished versions.
- Panels read copies of what is open. The reasons behind a decision are kept only for whoever is selected.
- Every change by the player or a dev tool is an order to the simulation. The drawing tools check a plan against the published copy, and Commit checks it again.

### Threads

One pool replaces today's separate ones, and leaves room for the main thread and the simulation. The tick's work goes first, then routes and the mesh, then drawing work. Long jobs can't take the whole pool. Saving files and the dev server keep threads of their own.

### The same game on every machine

- Random numbers come from the session's seed, the entity, the tick, and what they are for, never from a shared stream.
  - `ecs::World` holds the seed and counts its updates, and `World::drawsFor(entity, purpose, index)` makes the generator (`EntityDraws.h`). It keeps nothing and writes nothing, so any thread may ask. Asked again with all the same it gives the same draws, so whoever may ask twice in one update gives an index.
  - `DrawPurpose` names what draws: the decision, the decision made again where a need's walk ends, the chain he runs, the episode roll, an episode a dev tool asks for, a thought's line, and an idle thought. One decision, and one update of a running chain, draws everything from its one generator, a number after another.
  - What a new colonist is like, herds, and plants have seeds of their own, from the entity or the place.
- Nothing depends on how many threads there are, which finishes first, or the order in which a hash map or an array happens to hold things.
- **Goal: any computer running the same build plays out the same.** That also needs our own sine and cosine, since Microsoft's library may choose a different method by processor. This comes last. The planned multiplayer has a server that decides everything, so it doesn't need it.

### Saving

A save is taken between ticks. It holds the wake queue, the waiting orders, and each long job with its tick. A loaded game goes on exactly as the saved one would have.

### Lua, later

Lua is used only for assets today. If it comes to behavior, scripts read the world and can't write it, have a limit on their work, and can't keep global values, which would differ from thread to thread.

## Why not another way

- **AI that thinks across many ticks from a copy of the world.** It would take the shared waiting out, but needs copies of nearly everything, and acts on facts that have changed. A decision costs too little to be worth it.
- **Each entity on a clock of its own, counted in real time.** The same game would never play out the same twice. Here an entity's schedule is its own, counted in ticks.
- **An ECS that works out by itself which systems can run together.** A decision reads nearly everything, so it would run alone anyway.
- **More threads and no sleeping.** Factorio let idle robot stations switch off and went from about 1 ms to 0.025 ms. Threading its electric network used far more of the processor, and the game ran no faster ([FFF-421](https://factorio.com/blog/post/fff-421)).

Crusader Kings 3 is reported to work in this way, reading side by side and then writing in order ([slides](https://accu.org/conf-docs/PDFs_2023/XMultiThreadingModelinParadoxGamesPastPresentandFuture.pdf)).

## Cost

Parts, measured before this design:

| | Cost | Conditions |
|---|---|---|
| One decision about work, 100 to 5,000 trees known | 12 to 54 us | benchmark without the nav mesh, idle machine (PRs 608 and 609) |
| All of AI, one colonist chopping, 4,047 marks | 0.36 ms a frame | busy machine (PR 775) |
| Sight, 50 colonists in a base | 14 ms for each second of play | benchmark ([Player Visibility](./player-visibility.md), 6.8) |

The whole simulation before this design. `world-sim-benchmarks` on an idle machine, 2026-12-27, the middle of three runs that agree within about 2%, at commit 89e107a25. A frame is 1/60 s of real time and nothing is drawn. The console log was on, so writing it is in the times. Each update was then a frame, so at 10x it covered ten times the play; now ten times as many come.

| Colonists | Deer | Speed | Mean frame | 99th percentile | AI | Sight | Colonists' decisions a frame | Of those, changed anything |
|---|---|---|---|---|---|---|---|---|
| 1 | 0 | 1x | 0.53 ms | 0.86 ms | 0.42 ms | 0.07 ms | 0.98 | 0.001 |
| 10 | 0 | 1x | 1.47 ms | 3.55 ms | 0.97 ms | 0.36 ms | 5.9 | 0.01 |
| 30 | 0 | 1x | 4.71 ms | 10.5 ms | 3.23 ms | 1.08 ms | 21.9 | 0.08 |
| 50 | 0 | 1x | 8.54 ms | 18.1 ms | 5.95 ms | 1.90 ms | 42.4 | 0.20 |
| 1 | 0 | 10x | 0.50 ms | 0.89 ms | 0.39 ms | 0.07 ms | 0.86 | 0.01 |
| 10 | 0 | 10x | 2.07 ms | 4.94 ms | 1.25 ms | 0.48 ms | 7.7 | 0.36 |
| 30 | 0 | 10x | 5.57 ms | 13.2 ms | 3.20 ms | 1.34 ms | 26.1 | 1.4 |
| 50 | 0 | 10x | 9.46 ms | 22.7 ms | 5.39 ms | 2.44 ms | 44.8 | 2.4 |
| 1 | 30 | 1x | 0.94 ms | 2.16 ms | 0.48 ms | 0.28 ms | 0.98 | 0.001 |
| 1 | 100 | 1x | 1.77 ms | 4.88 ms | 0.55 ms | 0.74 ms | 0.98 | 0.001 |
| 1 | 30 | 10x | 0.98 ms | 2.42 ms | 0.48 ms | 0.31 ms | 0.86 | 0.01 |
| 1 | 100 | 10x | 1.87 ms | 5.41 ms | 0.56 ms | 0.80 ms | 0.86 | 0.01 |

Of these:

- One of 30 or 50 colonists costs 153 to 185 us a frame, and one deer 10 to 13 us.
- AI is more than half of the frame with 10 colonists or more, and sight most of the rest. A look has since come to ask only about what could be new or gone ([Vision Architecture](./vision-architecture.md), D4); by the same benchmark, a pass of sight over 50 colonists went from 9.3 to 2.0 ms at 1x and from 12.0 to 4.6 ms at 10x, of which building the sight shapes is 1.3 and 2.9 ms (2026-12-28).
- At 1x, with 50 colonists, about 1 decision in 200 changes anything. At 10x it is about 1 in 18: a frame there covers ten times the play.

The same with the steady tick and entities that sleep until woken, still all on one thread: 2027-01-02, idle before and after, the middle of three runs, at commit 0d62c403f. Sowing and harvesting fields came later and aren't in it.

| Colonists | Speed | Mean frame | 99th percentile | AI | Sight | Colonists' decisions a frame | Of those, changed anything |
|---|---|---|---|---|---|---|---|
| 1 | 1x | 0.01 ms | 0.04 ms | under 0.01 ms | under 0.01 ms | 0.001 | 0.001 |
| 10 | 1x | 0.06 ms | 0.44 ms | 0.01 ms | 0.02 ms | 0.07 | 0.01 |
| 30 | 1x | 0.31 ms | 1.54 ms | 0.10 ms | 0.09 ms | 0.42 | 0.04 |
| 50 | 1x | 0.59 ms | 2.49 ms | 0.18 ms | 0.19 ms | 0.78 | 0.15 |
| 1 | 10x | 0.10 ms | 0.36 ms | 0.02 ms | 0.01 ms | 0.08 | 0.01 |
| 10 | 10x | 1.16 ms | 1.98 ms | 0.26 ms | 0.37 ms | 2.0 | 0.43 |
| 30 | 10x | 3.33 ms | 4.91 ms | 0.65 ms | 1.17 ms | 6.0 | 1.7 |
| 50 | 10x | 5.59 ms | 7.93 ms | 1.05 ms | 2.11 ms | 9.9 | 2.7 |
| 50, in eight walled rooms | 1x | 0.78 ms | 3.34 ms | 0.24 ms | 0.31 ms | 0.83 | 0.11 |
| 50, in eight walled rooms | 10x | 7.44 ms | 10.8 ms | 1.10 ms | 3.67 ms | 9.9 | 2.6 |

- AI is now about a fifth of the frame at 10x with 50 colonists, and sight more than a third, half of it in rooms.
- At 1x only one frame in three has an update, where each had one before, so part of the drop there is the steady tick's. At 10x a frame now has three or four updates instead of one long one, and costs less all the same.
- At 10x about 1 decision in 4 changes something.
- An update with 30 colonists takes about 1.0 ms, and with 50 about 1.7 ms, or 2.2 ms in rooms.

What deer cost since they are updated in turns is in [Far Simulation](./far-simulation.md), 3.1.

A tick has 5 ms at 10x. Estimated work for each tick, made before the second table and much of it guesswork: about 2 ms for 30 colonists, 3 ms for two colonies of 30, and 8 ms for five places with 150 colonists between them. The last needs the work spread over about 8 cores, or play runs slower than 10x. The mesh comes on top.

### Getting the numbers

The whole simulation, on the Quick Start landing, comes from `world-sim-benchmarks` (`apps/world-sim/headless/WholeGame.bench.cpp`): 1, 10, 30, and 50 colonists cutting, hauling, and building, and one colonist beside 30 and 100 deer, each at 1x and 10x. `BM_WholeGameWithRooms` is the same with 10, 30, and 50 colonists whose storage containers stand in eight walled rooms with a door each, so they walk in and out and see by the polygon path. It has more containers than `BM_WholeGame` gives as many colonists (one for every ten), so compare it between builds, not with the open case. Only an idle machine gives numbers that count:

```
cmake --build build --config RelWithDebInfo --target world-sim-benchmarks
node scripts/machine-load.mjs
build/apps/world-sim/headless/RelWithDebInfo/world-sim-benchmarks.exe --benchmark_repetitions=3 --benchmark_out=whole-game.json --benchmark_out_format=json
node scripts/machine-load.mjs
```

A frame there is 1/60 s of real time, and runs the updates due in it with no limit on their time: one in every third at 1x, three or four in each at 10x. What each case reports:

| Counter | What it is |
|---|---|
| `frame_ms`, `frame_p99_ms` | everything the simulation does in a frame, the mean and the 99th percentile. Nothing is drawn |
| `ms/<system>` | one system's share of the mean frame |
| `us/colonist`, `us/deer` | one mover's share of a frame, over the systems that go through movers one by one. This is the figure to compare between counts of movers: one that grows with the count says a mover costs more in a crowd |
| `us/decision` | one decision of a colonist |
| `decisions/...`, `changed/...` | decisions in a frame, and those that changed what the mover does |
| `sight_us/<part>`, `looks/...` | one pass of sight, whole and by part (`SightPart` in `SightCounts.h`), and its looks: all, by those who stood exactly where they last looked from, and of these the ones round whom nothing but movers changed that a look reads. Deer look too. `sight_us/counting`, what telling those apart takes, is in neither the whole nor the parts, but it is in `us/colonist` and `us/deer`. `looks/unchanged` errs low, since any wall built anywhere rebuilds every shape |
| `shapes/all`, `shapes/polygon` | the sight shapes built in a pass of sight, and those of them with an opaque body or a wall in reach |

One decision with many plants known is `BM_ChainWorkDecision` in `sim-benchmarks`, and sight on its own is `BM_SightTickTown` there.

A running game answers the same, for whatever is on the screen, in Debug and RelWithDebInfo:

- `/api/state?what=cost`: each system's time since the last reset (and, last, `CollectEntities`: recording the movers and making the frame's records, which is no system), and each colonist's and animal's share while movers are timed, with a pass of sight by part.
- `/api/state?what=decisions`: decisions by cause, and how many of each changed anything. A decision that changed nothing is one that sleeping would save, except that one that only claims more or less of the same goods counts as unchanged too, so the saving is slightly overstated. `claimIndexBuilds` counts the times the claim index was built, at most once an update.
- `/api/dev/cost?movers=1&reset=1`: starts both again and times each mover and the parts of sight. Timing them costs something itself, so read the systems' own times with `movers=0`.

### Checking a game against itself

`ecs::checksumOf` (`SimulationChecksum.h`) sums the simulation's state in parts: clock, random numbers (the session's seed and the count of updates), routes, positions, memories, people (skills, attributes, traits, and work done), needs (mood, thoughts, and episodes with them), tasks, inventories, goals, and construction. The same state gives the same sums whatever order it is held in, so two runs of one game can be compared update by update, and the parts that differ say where it began. It isn't kept up as the game runs: whoever compares calls it, after each update. `/api/state?what=checksum` answers it for the running game.

It leaves out, so a difference that begins there shows only in what comes of it:

- which plants stand, what they still hold, and when they grow back, the outfits and conditions the player has made, and whether the dev tools let building go on for nothing
- the counters for the next entity, goal, and claim ids
- what systems keep for themselves from one update to the next (timers, which doors stand open, how far a pass over the movers has come, which owned things wait to be hauled), but for the marks and the jobs held for colonists who are dressing
- what is only drawn, shown, or read by the drawing tools
- caches, indexes, and version numbers, and the nav mesh, but for the revision of a colonist's thoughts, which their lines are drawn by

`world-sim --record-orders=<file>` writes what the player orders and when. It compares what he can change before each update, and in each paused frame, with what it saw last, so no order has to report itself. A change it has no words for (whose a garment or a tool is, for one) is a line that says `unrecorded`, and the first one is logged as a warning: a game with such a line won't play out the same. Two kinds of change get no such line: one the checksum leaves out (outfits and conditions excepted, which it watches), and one to a part of the simulation that an order in the same frame changes too. The file named is written over. A later game in the same run gets a file of its own, `orders-2.txt` after `orders.txt`, or the first number no file has; each file's name is logged as its recording begins. The flag is there only in builds with the dev server.

`world-sim-replay <file>` plays a recording twice without a window, each order before the update it was given before, and says where each part first differed. Without a file it plays a Quick Start with made-up work; `--help` lists the rest.

What it shows today (step 1): two runs of the made-up game part after about 3 seconds, and soon differ in nearly everything. The first cause is **the frame a chunk's plants land on**. They are placed on other threads and join the world whenever that is done, and a colonist who sees a bush a frame later decides something else. With `--wait-for-workers`, which holds each update until that work is done, the same game plays out the same, at any speed and frame rate. Landing that work on a set tick is step 5's.

## The prototype

Headless, with a stand-in for drawing and with chunks loading: 150 colonists in five places with 9,500 memories each, 300 animals, 4,000 marks, and real food, hauling, crafting, and building. On 4, 8, and 16 cores, on an idle machine and with another program using half of it.

| Test | Pass |
|---|---|
| Mesh, first: 100 movers entering dense forest at 10x, on 8 cores | no change misses its tick, no question waits, at least 3 times faster than one thread, copying under 10% of the work |
| One decision, nav questions included | 99.9% under 1 ms, none over 3 ms |
| A tick at 10x, on known ground, 8 cores | 99% under 5 ms, none over 25 ms |
| Four cores | 30 colonists hold 10x on known ground |
| Commit | 99% under 0.3 ms, with 60 people waking for one pile |
| Drawing | never waits more than 0.5 ms, also on a loaded machine |
| Each step that runs side by side | at least 1.5 times faster than in order, or it stays in order |
| Same result | for any number of threads, at 1x and 10x, with random delays, and after saving and loading |
| Waking | nobody reacts more than a second of play later than today, and every wake is counted by its cause |
| Cancelling | every kind of work stops as soon as it does today |

If the mesh fails, it is reworked before anything else moves to threads.

## Order of work

Each step leaves the game playable.

1. Count what wakes and what costs. Record orders, and compare whole games by a checksum.
2. The steady tick, blended drawing, true pause, and random numbers for each entity, all still on the main thread.
3. Sleeping and waking, checking work apart from choosing it, and animals out of sight updated in turns. **Measure again: most of the saving should be here.**
4. Deciding apart from Commit, still on one thread. Orders in a queue. Goals and claims for each settlement.
5. Mesh storage by area, with versions.
6. One pool, places side by side, then each step that earns it.
7. Published copies, and the simulation on its own thread.

Animals need steps 1 to 3 and the [low resolution mesh](./low-resolution-mesh.md), which shares step 5. They don't need steps 6 and 7.

## Open

- **Very large battles or crowds in one place** aren't helped by splitting by place.
- **Unseen movers don't notice each other**, so wolves would pass through deer. When hunting between animals is wanted, two whose ways come close can wake each other.
