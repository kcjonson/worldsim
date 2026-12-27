# Ground state and strips

**Status:** Draft, not built.
**Created:** 2026-12-27
**Tracks:** WOR-1882 (ground that remembers its state, and strip work)
**Related:** [Fields: drawing and clearing](./fields-architecture.md) (step 1, which this builds on), [Farming](../design/game-systems/world/farming.md) (what the player sees), [Queries and chains](./queries-and-chains.md), [Task claims](./task-claims.md), [Soil](../design/game-systems/world/soil.md)

Colonists till a field, strip by strip, and the ground stays tilled. This is step 2 of the first farm ([Farming, The first build](../design/game-systems/world/farming.md#the-first-build)). The code it describes was read at commit 25892108c. Step 1 isn't built yet, so `FieldStore`, `RegionClearing`, and `FieldSystem` are read from its design.

## Scope

In: a store of worked ground that outlives fields and chunk unloading; strips cut from a field; the Till goal, work, and action; the Plant row; the look of tilled ground; grass gone where it is tilled; the panel's tilled share.

**Sowing is wholly in step 4.** It has no seed to use up, nothing to look like, and nothing to come of it until there is a crop, so building it now would mean a stand-in to delete later. Tilling needs none of that, and can be played alone: draw, clear, and till. What sowing will use is in [The seam to the crop](#the-seam-to-the-crop).

Not in this step: rain, soil values, stones, unworkable ground, weeds, tools, a field's priority, or tilling only what the seed covers.

## What exists

| Part | Today |
|---|---|
| Ground | `ChunkGround` is made from the planet and the place alone. Its amounts are bytes at mesh points, in rows 1 m apart. Nothing in it can be changed |
| Polygons | `regionOfFills` (`RingBoolean.h`) gives what some fills cover and others don't, exactly, in whole millimetres, with holes |
| Lasting work | `advanceWork` adds to a blueprint's `workDone` on every tick, so a builder pulled away loses nothing and any other goes on |
| Places to work | A Build goal carries numbered spots, `<from goal="spots"/>` offers them, and a `slot` claim numbered in 16 bits holds one |
| Moving at work | None. An action runs where the walk ended (`TaskState::Arrived`). `setPosition` moves a mover, as a finishing wall does |
| Grass | The one groundcover. `GroundcoverRenderer` draws it as instances, and it is in no baked mesh |
| Removed plants | `PlacementExecutor::removeEntity` remembers each for the session, and leaves it out when its chunk is placed again |

## Where ground state is held

### Points or shapes

| | A state at each mesh point | Shapes of worked ground |
|---|---|---|
| What a strip is | The points inside it. 1 by 10 m strips laid at random angles over points 1 m apart held 9 to 12 points nineteen times in twenty, and 6 to 15 at the extremes | Its own outline |
| Small pieces | About 1 in 13 pieces of 1 by 1 m held no point, so tilling one would leave no trace and it would be offered again | Kept |
| Half a strip | Rounds to the nearest points, about a metre | To the millimetre |
| A new row direction | Nothing to do | Cut the new strips against the old shapes |
| Memory | A byte a square metre | 16 bytes a corner |
| Growth | None | Must be kept down ([below](#growth)) |

**Shapes are the truth.** A strip is as wide as the points are apart, so points can't say which strips are done. The drawn edge is at the worker's feet, a resumed strip starts where the last one stopped, and a sown patch has to hand its exact ground to the crop.

A list of finished lengths for each row band, with no polygons, would be smaller still. It can't say what is worked where an outline cuts along a band and the field later grows across it, or where a second field lies over the first one's ground at another angle.

**Points stay right for soil.** Its values vary smoothly and are averaged over an area, which a point a square metre does well. When they come, work done on a shape changes the points under it. Nothing here has to change for that, and no copy of the state is kept at the points: whoever wants the state of a place asks the shapes.

### The store

`fields::WorkedGround` (`libs/sim/fields/`) belongs to `GameSimulation`, beside `FieldStore`, and knows nothing of fields:

```cpp
enum class GroundState : std::uint8_t { Tilled };   // step 4 adds Sown, and Worked for harvested ground

struct GroundPatch {                 // ground worked in one frame and row direction
    PatchId                              id;
    world::Frame                         frame;            // the field's when first worked, then its own
    std::int32_t                         rowMillidegrees;  // what its furrows follow
    GroundState                          state;
    std::vector<geometry::RegionPolygon> ground;           // whole millimetres in `frame`
};

struct Stretch {                     // a strip somebody is working
    StripKey                             strip;
    ecs::EntityID                        worker;
    world::Frame                         frame;
    std::vector<geometry::RegionPolygon> ground;           // all that was open in the strip when work started
    std::int64_t                         from;             // along the row, in millimetres
    std::int64_t                         reached;
    std::int64_t                         to;               // less than `from` when worked the other way
};
```

- **Uncleared and Cleared are never stored.** They come from `RegionClearing`, as step 1 says.
- **Removing or turning a field changes nothing here.** A patch has its own frame and direction. A field drawn later over the same ground finds it tilled.
- **Nothing overlaps.** A strip is cut from what no patch and no stretch covers, and what is written is that same cut ground.
- **Precision** is a structure's: whole millimetres in a flat frame within 2 km of its origin, the limit a field already has. Another frame's patch is read through the places of its corners (`movedToFrame`), good to about a millimetre.
- **Unloading a chunk does nothing to it.** The store isn't chunk data.

`stateAt(point)` answers for a place, and `workedIn(frame, box)` gives the patches near a box, moved into that frame. `version()` moves when a patch changes, and never as a stretch advances.

### Finishing a stretch

`reached` moves on every tick, as a blueprint's `workDone` does, so no code has to save progress when a task ends, however it ends. When the stretch is done, or its worker's running action no longer names it, the ground from `from` to `reached` joins the patch with that frame, direction, and state, and the stretch goes. The next worker is offered what is left.

### Growth

Bands beside each other share their long edge, with the same corners from the same sum, so joining them leaves no seam. Unfinished rows cost about four corners each. A finished field is back to its outline and the holes round what stands in it. Turning the rows makes a second patch, never a layer over the first.

Rounding can leave gaps a millimetre wide. A piece narrower than 2 cm on average (twice its area over the length of its outline), or smaller than 0.01 m2, counts as done: it is never offered, and it is left out of the area still to do.

## Strips

### Cutting

Rows run along the field's direction from its frame's origin, which is the first corner drawn, so a rectangle's bands start flush with a side.

- A **band** is 1 m across the rows (`stripWidthMeters`). Band `n` lies between lines `n` and `n + 1`.
- A **segment** is 10 m along them (`stripLengthMeters`), counted from the same origin.
- A **strip** is one segment of one band, and its key says so:

```cpp
struct StripKey { ecs::EntityID field; std::int32_t rowMillidegrees; std::int32_t band; std::int32_t segment; };
```

The key names a place in the field's layout and not a piece of ground, so cutting again never changes it. What is *open* in a strip is worked out: the strip, inside the field, less every patch and stretch, less the lengths where something stands. A thing standing anywhere across the band closes that length of it, since a colonist works its whole width.

- **Concave fields.** Where an outline leaves a band and comes back, the band has two open lengths. Where a notch only narrows it, both sides of the notch are one length, walked once.
- **Slivers at the outline** need no rule. Work goes by area, so a band a third inside the field takes a third of the time.
- **Around a tree** a strip can have several open lengths. A colonist takes one and holds the whole strip, and is offered the rest at the next decision. When the tree falls the length it closed is open.
- **Which end.** One that touches worked ground first, so a strip somebody left goes on from where they stopped. Otherwise the end nearer the colonist.

At 2 m2 an hour a 10 m strip of new ground is five hours' work, so it is a few sittings, and stopping costs nothing.

### Keeping them

`StripSystem` (`libs/sim/ecs/systems/`, priority 56, after `RegionClearing` at 53 and before the decision at 60) keeps each field's open strips. A whole field is cut when its outline or row direction moves. Otherwise it cuts only the strips under what changed: a stretch taken, finished, or left, or a thing arriving or going.

For the last it needs more from `RegionClearing` than `clearAt`. Asking `clearAt` of every strip against every tree is a product of two large numbers, so the driver also gives the region's candidates with the ground each covers, the chunks still unplaced, and a number that moves when either does. `clearAt` stays the test as work starts and goes on.

The system also joins stretches nobody is working to their patch, and keeps the goal.

## The work

### Goal, query, and chain

Each field with an open strip has one Till goal (`GoalType::Till`) under its root goal, with the field's entity as its destination. When nothing is open there is no goal.

```xml
<colonyWork>
  <work id="till" goal="till" category="plant" rung="committed_work" skill="Farming" label="Tilling field" card="Tilling">
    <source query="open_strip"/>
    <chain id="till"/>
  </work>
  <chain id="till">
    <go to="source"/>
    <do action="till" claims="use"/>
  </chain>
  <query id="open_strip">
    <from goal="strips"/>
    <weigh fact="distance" by="-1"/>
    <weigh fact="storage_distance" by="-0.2"/>
  </query>
</colonyWork>

<action id="till" label="Till" motion="work" hands="free" interruptable="true" pays="along">
  <till squareMetersPerHour="2" skill="Farming"/>
</action>
```

- **Rung.** `committed_work`, where the clearing marks are. On a lower rung no strip would be tilled while a mark was left anywhere, which is the hard order the spec rules out. On one rung the two are weighed by distance, age, skill, and the player's priorities.
- **Growing as a block.** `storage_distance` is a new fact: metres from the strip to the nearest shared storage container, 0 with none. It is a small weight, so a strip close by still wins. It is worked out when strips are cut and when a storage container is placed or removed.
- **Needs.** The action is interruptable, as building is. An urgent need ends it, and what was tilled stays tilled.

### Claims

`ClaimTarget` and `TargetIdentity` each gain a `StripKey`. A `use` claim on it holds the strip from selection, so two colonists never set out for one. A numbered slot on the field won't do: 16 bits can't number the strips of the largest field, and a number in a list changes when the list is cut again.

A colonist deciding again is asked about the strip they hold first, as a builder is about their spot. If the player turns the rows, the key's direction no longer matches: whoever holds it ends their chain at the next tick, and the ground done stays done.

### What C++ is needed

- `GoalType::Till`, `WorkGoal::Till`, and `CandidateSource::GoalStrips`, all closed lists.
- The `storage_distance` fact.
- The `<till>` effect, `ActionBound::Till`, and a `WorkedStrip` target beside `WorkedBlueprint`.
- `StripKey` in the two variants.

Which work there is, its rung, its rate, its query, and its row are data.

### The moving action

On each tick with time in it, `advanceTill`:

1. Stops, keeping what is done, if the strip's field or direction has gone, or the worker is more than `kActionReachMeters` (0.4 m) from where the work has reached. They decide again, and the same strip is usually nearest.
2. On coming to each new half metre, asks `RegionClearing::clearAt` for it and removes its groundcover. If something lies there, the action ends. This is the check that nothing has arrived since.
3. Waits while a colonist the player controls stands in that half metre.
4. Moves `reached` on by `rate x skill x time / width`, where the width is the stretch's area over its length, so the pace along one stretch is even.
5. Moves the worker toward the middle of the strip's own ground there with `setPosition`, no faster than they walk. The middle is of the ground and not of the band, so a band half in a pond never puts them in it.

**Other movers** need nothing new: `CollisionSystem` pushes any two that overlap apart, and the worker steers back by rule 5.

**Skill.** The rate is for a middling farmer. It takes the shape building has, 8% a level, set so that level 10 of 20 gives the rate as written.

**The pose** is the `work` clip, facing along the row. `poseAtTarget` turns only toward a thing or an entity, so it gains the strip's direction.

**No tool is needed, or looked for.** Hands are the first rate. All ground is new ground in this step. The rate for worked ground (8 m2 an hour) arrives with `Worked`, and tools with tools.

### Rows in the work table

[Farming, Work types](../design/game-systems/world/farming.md#work-types) names five. This step adds a Farming group with one row, under Food as [Work priorities](../design/game-systems/colonists/work-priorities.md) drafts it:

```xml
<row id="farming" label="Farming" doing="farming">
  <row id="plant" label="Plant" doing="preparing a field"><match work="till"/></row>
</row>
```

Sowing joins Plant. Tend and Harvest Crops come with the work that falls under them. The row starts on for everyone, as every row does now.

### Panel

A row under State: `Tilled: 45%`, the field's area less what is still to till, over the field's area. It moves as stretches advance.

## The look

`TilledGroundRenderer` (`libs/world-view/world/rendering/`) reads `WorkedGround`, which it is given. It draws after the terrain and before floors and `renderCommitted`, so it lies under a field's fill and outline, under groundcover, and under everything that stands. The layers in [World-space depth sorting](./rendering/world-depth-sorting.md) stay as they are.

- **Soil:** one flat fill, darker than the ground, over a patch's exact shape.
- **Furrows:** lines along the patch's rows, 0.25 m apart, in a darker and a lighter tone, cut by the shape. They fade out where they would fall closer together than a few pixels, and the fill is their average, so nothing jumps.
- **Edges** are clean, the one at the worker's feet included. Tufts beside the ground lean over its edge and break it up.
- Colours and spacing go in `assets/config/construction/rendering.xml`, beside the field's.

A patch's soil and furrows are one mesh, in metres from the patch's frame, uploaded once and drawn through the world camera, as `FloorViews` draws a floor. It is made again when that patch changes, at most one patch a frame. A stretch being worked is a few quads made each frame, up to `reached`.

### Grass

Tilling turns groundcover under. `advanceTill` removes the tufts standing in each half metre through `removeEntity`, as a foundation bares its ground. No baked mesh holds a tuft, so **tilling rebakes nothing**. Bushes and other short plants do cause a rebake, but they went when the ground was cleared.

The cost is in `dropRemovedGroundcover`. When a tuft goes, it looks up every tuft it holds for that 64 m sub-region in the index, on the render thread. Baring a site does that once. A field does it at every half metre of every worker. So the renderer changes to follow the removal log, as the nav mesh and the marks do, and takes out only the tufts the log names. It reads the log every frame, also when zoomed too far out to draw grass, since the log holds each entry until every reader has read it.

### After a chunk reloads

The ground stays bare, because `PlacementExecutor` leaves out what was removed. That also holds after the field is gone. Nothing brings the grass back until [Wild plant spread](../design/game-systems/world/wild-plant-spread.md) exists.

## Recorder, checksum, and later a save

The recorder needs no new line, since tilling is colonists' work and a replay does it again. `ChecksumPart::Fields` gains the patches and the stretches, in id and key order. Open strips are worked out, so they aren't hashed. Every sum uses whole millimetres or `foundation::det_math`, and changes are made in key order, never in a hash map's.

A save is the patches and the stretches. Strips, goals, and meshes are made again.

## The seam to the crop

Step 4 adds a Sow goal beside Till, over the same strips, claims, and walk. The strips it offers are open where the ground is Tilled.

| Sowing needs from a crop | Used for |
|---|---|
| A seed item, and how much a square metre takes | A `<have>` step before the walk. The action uses seed as it goes and ends when it runs out |
| The distance between rows, and the layout | The strip's width: the whole number of rows nearest 1 m, so no row falls between two strips. The key then says which work it is for |
| A sowing rate | The action's pace |
| Whether it may be sown now | Whether the goal is there at all, from [Air temperature](./air-temperature.md) |

| A sown stretch hands the crop | |
|---|---|
| Its exact ground, frame, and row direction | Where stands go |
| When it was finished, and by whom | When growth starts, and how well it was sown |

The ground moves from Tilled to Sown in this store, with the planting it carries. Harvest makes it Worked, which tills again at the faster rate. The store stays the only place that says what state ground is in. Step 4 also limits the Till goal to the area the seed will cover.

## Cost

A field of 3 ha has about 3,000 strips.

| Work | When | What could be slow |
|---|---|---|
| Cutting a whole field | Drawn, or its rows turned | 170 bands against 1,000 corners |
| Cutting what changed | A stretch or a standing thing changes | A few strips |
| Joining a stretch to its patch | Every few seconds with many workers | The whole patch goes through the boolean each time |
| A decision | Each colonist's | One option a field, over up to 3,000 strips. Distance is cheap, and stand points and routes are asked for the best few only |
| `clearAt` | Each half metre | It reads the region's candidates |
| Soil and furrow mesh | A patch changes | Filling a large shape, and hundreds of lines |
| Grass | Each half metre | Above |

Benchmarks:

- `StripCutter.bench.cpp`: a whole cut, one strip, and one join, at 0.1, 1, and 5 ha, with a plain outline and one of 1,000 points, and with 500 trees. If joining is too slow at 5 ha, patches are split into blocks of whole bands. The benchmark decides.
- `AIDecision.bench.cpp`: 20 colonists and ten fields of 1 ha with every strip open.
- `GroundcoverRenderer.bench.cpp`: one half metre bared in a chunk of dense grassland, before and after the change.
- A perf capture of a tilled hectare in view, on an idle machine.

## When things go wrong

- **A pile set down ahead of the worker.** The stretch ends there. The driver marks the pile, and the strip is open again once it is carried off.
- **Something that can't be cleared** (a BigRock has no harvest). Its lengths stay closed, the rest is tilled, and the panel stops short of 100%.
- **A strip nobody can reach.** The query passes it over for the next, as it does a builder spot.
- **The field is removed mid-strip.** The stretch holds its own ground, so what is done is kept.
- **Two fields with a shared edge.** Each has its own bands, and neither cuts into the other.
- **The worker dies or is taken under control.** `StripSystem` finds the stretch unworked at its next update and joins it.
- **A foundation built on tilled ground after its field is gone.** The floor draws over it. The soil is still tilled if the floor is taken up.

## Build order

Each item merges alone and leaves the game working.

### 1. Worked ground and the strip cutter

The store, the cutter, and the checksum. Nothing uses them yet, so no player sees a change.

- **Files:** new `libs/sim/fields/WorkedGround.h/.cpp`, `StripKey.h`, `StripCutter.h/.cpp`, their tests, and `StripCutter.bench.cpp`; `FieldConfig` and `assets/config/fields/fields.xml` for the strip sizes; `SimulationChecksum`, `GameSimulation`, `libs/sim/CMakeLists.txt`. The sentences in `soil.md` and `farming.md` that keep the ground state at mesh points.
- **Tests:** strips cover the open ground once, at many angles, with none left and none twice; concave outlines, notches, and slivers; keys the same after any cut; a strip half done and resumed; rows turned over half-tilled ground; a second field over a removed one's ground; corners back to the outline's count when a field is finished; the same answers at the landing, far away, and near a pole's limit.
- **Benchmark:** `StripCutter.bench.cpp`.
- **Depends on:** step 1's item 3 (fields as data).

### 2. Groundcover follows the removal log

**Pure refactor.** `dropRemovedGroundcover` reads removals and not whole sub-regions, and the groundcover half of `StaticEdits` goes.

- **Files:** `GroundcoverRenderer.h/.cpp`, a new test and bench, `PlacementExecutor.h/.cpp` and its test, `EntityRenderer`, `libs/world-view/CMakeLists.txt`.
- **Tests:** after any mix of removals, chunk reloads, and zooming out, the instances equal a fresh build's; the log empties.
- **Benchmark:** `GroundcoverRenderer.bench.cpp`.
- **Depends on:** nothing.

### 3. The look of tilled ground

The renderer, and a dev verb that tills part of a field at once.

- **Files:** new `libs/world-view/world/rendering/TilledGroundRenderer.h/.cpp` and its test; `GameScene.cpp`, `dev/DevCommandHandler`, `assets/config/construction/rendering.xml` and its reader, `docs/technical/rendering/world-depth-sorting.md`.
- **Tests:** the mesh covers the patch and no more; furrows follow the patch's direction and not the field's; a mesh is made again only when its patch changes.
- **Benchmark:** the perf capture.
- **Depends on:** 1, and step 1's item 4 (draw a field).

### 4. Strips as something to choose

`StripSystem`, the Till goal, the `strips` source, `storage_distance`, and claims on a strip. No work entry ships yet, so colonists do nothing new.

- **Files:** new `libs/sim/ecs/systems/StripSystem.h/.cpp`; `RegionClearing` for its candidates; `TargetIdentity.h`, `ClaimTarget.h`, `ClaimIndex`, `GoalTaskRegistry`, `SimulationChecksum`, `systems/ChainOptions.cpp`, `systems/ChainClaims.cpp`, `libs/sim/queries/QueryEvaluator` and `Facts`, `systems/AIDecision.bench.cpp`. In `libs/assets/assets/`: `Entries.h`, `EntryLoading.h`, `EntryQueryReading.cpp`.
- **Tests:** with entries made for the test: two colonists never hold one strip; a claim lasts through a cut; the held strip is kept; a strip opens when its tree falls and closes when a pile lands; the block grows from the storage side.
- **Benchmark:** decisions with ten fields.
- **Depends on:** 1, and step 1's item 6 (colonists clear fields).

### 5. Colonists till

The `<till>` effect, the moving action, the shipped work, the Plant row, and the panel's share.

- **Files:** new `libs/sim/ecs/systems/action/FieldActions.cpp`, `assets/config/actions/farming.xml`, and `assets/config/work/farming.xml`; `ActionEntries`, `components/Action.h`, `ActionSystem`, `action/ChainRunnerActions.cpp`, `AIDecisionSystem::workRefused`, `CreaturePose.cpp`, `WorkRowStats.cpp`, `EntryActionReading.cpp`, `tree.xml`, `ui/adapters/SelectionAdapter`, `docs/technical/queries-and-chains.md`, `docs/technical/task-claims.md`, and `docs/public/data/`.
- **Tests:** a strip takes the time its area says, at every game speed; hunger mid-strip, then another colonist finishing it; a pile, a controlled colonist, and an animal in the way; rows turned and a field removed mid-strip; tilling at one end while trees fall at the other; the row off; grass gone up to the worker and still gone after a reload; a replay to the same checksum. A scenario, "Till a field".
- **Benchmark:** 20 colonists tilling, for the whole update.
- **Depends on:** 2, 3, and 4.

Items 1 and 2 can go side by side, and so can 3 and 4.
