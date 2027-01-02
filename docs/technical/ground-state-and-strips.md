# Ground state and strips

**Status:** Settled, and all of the build order is built.
**Created:** 2026-12-27
**Tracks:** WOR-1882 (ground that remembers its state, and strip work)
**Related:** [Fields: drawing and clearing](./fields-architecture.md) (step 1, which this builds on), [Farming](../design/game-systems/world/farming.md) (what the player sees), [Queries and chains](./queries-and-chains.md), [Task claims](./task-claims.md), [Soil](../design/game-systems/world/soil.md)

Colonists till a field, strip by strip, and the ground stays tilled. This is step 2 of the first farm ([Farming, The first build](../design/game-systems/world/farming.md#the-first-build)). The code was read at commit 25892108c, before any of it was built; the build order says what is.

## Scope

**Sowing is wholly in step 4.** Until there is a crop it has no seed to use up and nothing to show, so building it now would mean a stand-in to delete later. What sowing will use is in [The seam to the crop](#the-seam-to-the-crop).

Not in this step: rain, soil values, stones, unworkable ground, weeds, tools, or a field's priority. Tilling only what the seed covers came after it, with [A field's crop, and seed for it](./crops.md#2-a-fields-crop-and-seed-for-it).

## What exists

| Part | Today |
|---|---|
| Ground | `ChunkGround` is made from the planet and the place alone. Its amounts are bytes at mesh points, in rows 1 m apart. Nothing in it can be changed |
| Polygons | `regionOfFills` (`RingBoolean.h`) gives what some fills cover and others don't, with holes. Crossings round to whole millimetres |
| Places to work | A Build goal carries numbered spots, `<from goal="spots"/>` offers them, and a `slot` claim numbered in 16 bits holds one |
| Moving at work | None. An action runs where the walk ended (`TaskState::Arrived`). `setPosition` moves a mover, as a finishing wall does |

## Where ground state is held

### Points or shapes

| | A state at each mesh point | Shapes of worked ground |
|---|---|---|
| What a strip is | The points inside it. 1 by 10 m strips laid at random angles over points 1 m apart held 9 to 12 points nineteen times in twenty, and 6 to 15 at the extremes | Its own outline |
| Small pieces | About 1 in 13 pieces of 1 by 1 m held no point | Kept |
| Half a strip | Rounds to the nearest points, about a metre | To the millimetre |
| Memory | A byte a square metre | 16 bytes a corner |
| Growth | None | Must be kept down ([below](#growth)) |

**Shapes are the truth.** A strip is as wide as the points are apart, so points can't say which strips are done. The drawn edge is at the worker's feet, a resumed strip starts where the last one stopped, and a sown patch has to hand its exact ground to the crop.

A list of finished lengths for each band would be smaller still, but it can't say what is worked once a field grows across a cut band, or a second field lies over the ground at another angle.

**Points stay right for soil.** Its values vary smoothly and are averaged over an area, which a point a square metre does well. When they come, work done on a shape changes the points under it. The soil values and the ground's history stay at the points, as the specs say, and no copy of the state is kept there.

### The store

`fields::WorkedGround` (`libs/sim/fields/`) belongs to `GameSimulation`, beside `FieldStore`, and knows nothing of fields:

```cpp
struct RowAxes {                     // x along the rows, y across them
    world::Frame      frame;            // the field's when first worked, then its own
    geometry::Vec2i64 origin;           // the field's first corner, in `frame`
    std::int32_t      rowMillidegrees;  // what the furrows follow
};

struct GroundUse {
    GroundState                          state;            // Tilled, Sown, or Worked
    PlantingId                           planting;         // of Sown ground, and none of any other
};

struct GroundPatch {                 // ground of one use, worked in one field's axes
    RowAxes                              rows;
    GroundUse                            use;
    std::vector<geometry::RegionPolygon> ground;           // whole millimetres in `rows`
};

struct Stretch {                     // one open length of a strip, with somebody at work on it or not yet joined
    StripKey                             strip;
    StripSize                            size;             // of the strips it was cut among
    ecs::EntityID                        worker;
    RowAxes                              rows;
    geometry::RegionPolygon              ground;           // all that was open there when work began
    geometry::Ring                       outline;          // the field's about the strip, as it was then
    std::int64_t                         from;             // along the row, in millimetres
    std::int64_t                         to;               // less than `from` when worked the other way
    double                               workedMm;         // of the way from one to the other
    bool                                 isEnded;
    std::uint32_t                        crop;             // sowing alone: what is sown,
    double                               seedUnits;        // and the seed spent on it
};
```

Ground joins a patch of its own use and axes alone. `join` adds ground that is neither Tilled nor Sown, as Tilled, and takes it out of what was Worked. `move` takes what one use has under a shape and gives it another, kept in the axes of whoever worked it last, and `endPlanting` makes all of a planting's ground Worked. Each side of a cut is cut in the axes it is kept in, so what goes keeps to its strip's lines, and what stays isn't rounded again at every cut. Where the two are in different axes, corners within 3 mm of a line the shape is cut on are put on it, or two bands worked one after the other would leave a slit a millimetre wide between them. A patch also has a `revision`, which moves with every change, so that its mesh can follow it. Patches are never taken away, though all of one's ground may have moved on, so one is known by its place among them.

- **Row axes.** Shapes are kept and cut in millimetres along the rows and across them. A band's lines and the place work stops are then whole numbers, so two bands, or two halves of a strip, share an edge exactly. In the frame's own axes every line of a turned field is slanted, and every stop on one rounds.
- **Uncleared and Cleared** are never stored. They come from `RegionClearing`.
- **Removing or turning a field changes nothing here.** A patch has its own axes. A field drawn later over the same ground finds it tilled.
- **Nothing overlaps** by more than rounding. A strip is cut from what no Tilled or Sown patch covers, Worked ground being open again, and the cutter knows nothing of stretches. Ground with a stretch on it is kept from others by the claim on its strip, by `queueCut`, which cuts no strip that has one, and by `isUnderEnded`, which lets no work begin on a strip that one still to be joined lies over.
- **Precision** is a structure's: whole millimetres in a flat frame within 2 km of its origin, the limit a field already has. Another field's patch is read through `movedToRows`: rounded once where the frames are one, and otherwise by way of places, good to a millimetre or two.

### Finishing a stretch

The work moves on every tick, as a blueprint's `workDone` does, so no code has to save progress when a task ends, however it ends. A tick's work is 0.56 mm at 2 m2 an hour and normal speed, so the fraction of a millimetre is kept: rounded each time it would never move, or its pace would hang on the tick. Where work has come to, `reached()`, is the nearest whole millimetre.

`WorkedGround::moveOn` answers false once the stretch is ended or gone, which the player can bring about between two ticks of the work. Nothing reports the end of it either. `StripSystem` looks at the start of each update, and a stretch is ended once its worker is dead or no longer claims the strip, or the field is gone or has other rows. Hunger, an order, and work switched off all take the claim away, and so does coming to the end.

The ground from `from` to `reached()` of a stretch that is ended joins the patch with those axes, and the stretch goes. One is joined an update, the first begun of those ended, so twenty who stop at once take twenty updates. Until then its strip is offered to nobody. When the field was turned, or removed and another drawn there, new strips lie over that ground, and those are offered: only beginning work on one is refused. With [Crops](./crops.md), the ground also leaves the patch it was cut from.

### Growth

Unfinished rows cost about four corners each. A finished field is close to its outline and the holes round what stands in it. Turning the rows makes a second patch, never a layer over the first.

Joining does leave seams. Where a stretch stops against a slanted edge, its new corner rounds up to 0.7 mm off that edge, and a neighbour cut earlier has no corner there, so a hole or an overlap a millimetre wide is left. Three rules keep these from piling up:

- A piece narrower than 2 cm on average (twice its area over the length of its outline), or smaller than 0.01 m2, counts as **done**: it is never offered, nor counted as still to do.
- Joining fills any hole under that size.
- A stop within 2 cm along the row of the stretch's end, or of a corner of its ground, moves to it. A stretch worked for less than 2 cm adds nothing.
- What a stretch leaves past its stop, if that is under the size above, is worked with it. Otherwise a neck too thin to offer could stay between it and a little ground worked from the other end, which would then lie by itself.

The finished part is cut on the field's own outline, as the strip was (`StripCutter::openBetween`), and not out of the strip's rounded shape. Otherwise the two round apart at the stop, and what is left keeps a tail a hair wide back over the worked ground, metres long on a shallow slant. A field can be removed or turned while someone works a strip of it, so a stretch keeps the outline it was cut on: the corners about its strip are enough.

Edges a millimetre apart over metres can also hold the arrangement for thousands of passes, as `RingBoolean.h` warns, so every cut and join goes through `snapRounded` first. A join takes only the rings that come near the new ground, and the rest stay as they were.

Cuts and joins drop a corner within a millimetre of the edge without it, but never an end of an edge along the rows or across them that is 2 cm or longer (`simplifyWorked`). Where a stop falls beside the point a slanted edge meets a band's line, there are two corners a millimetre apart, one of them on the line. Without the rule either could go, and when it was the one on the line, the edge tilted off it. The band beside, still on the line, was then left joined to it at the far end alone, across a slit a millimetre wide and metres long. That is no hole, so nothing filled it.

The rounded corners on a slanted edge are nearly all simplified away as the ground beside them is joined. What stays is about one corner for every 40 m of outline: 301 on 90 fields, 53 to 298 m round, worked in random stretches. Seven in ten lie within 2 mm of the outline. Nearly all the rest are the points of notches up to 10 cm deep, where ground too small to offer was never worked: a strip that only clips the outline, or the tip past a stop. Working such a tip along with the rest took away only 38% of the extra corners, so it is left.

When ground moves from one state to another, what the state is left with that is too small to work goes along with it. That rule was tried in a script before it was built: a field 160 m round, worked back and forth between two states 120 times in three orders, then swung between 3 and 14 extra corners, with no trend, and the state being left kept at most 0.022 m2 in crumbs. Without that rule slivers of about 5 cm2 stay behind, more of them each time: the state being left had up to 27 corners in crumbs by the hundredth.

## Strips

### Cutting

Rows run along the field's direction from its first corner, `ring.front()`, so a rectangle's bands start flush with a side. That is not always its frame's origin: a field drawn beside a house has the house's frame. Modify can cut the first corner away, and has to keep the place as the field's own then, or every key would change.

- A **band** is 1 m across the rows (`stripWidthMeters`). Band `n` lies between lines `n` and `n + 1`.
- A **segment** is 10 m along them (`stripLengthMeters`), counted from the same origin.
- A **strip** is one segment of one band, and its key says so:

```cpp
struct StripKey { ecs::EntityID field; std::int32_t rowMillidegrees; std::int32_t band; std::int16_t segment; StripWork work; std::uint32_t patch; };
```

The key names a place in the field's layout and not a piece of ground, so cutting again never changes it. What is *open* in a strip is worked out: the strip, inside the field, less every patch, less the lengths where something is in the way. A colonist works the band's whole width, so a thing standing anywhere across it closes every half metre it touches, counted from the segment's start, and one that blocks nothing (a pile, a plant) closes the half metre it lies on. So that a strip's half metres fit one 64-bit mask, it can be 32 m long at most. The action looks at the ground again by the same half metres. The key also names its work, tilling, sowing, or reaping, and which ground is open depends on that: Tilled ground is what there is to sow, and a ripe planting's what there is to reap. A strip to reap is counted in the rows of the patch it is cut from, which its key names too, and nothing that lies on the ground closes any of it. Strips to sow are a whole number of the crop's rows wide, as near 1 m as that comes ([Crops](./crops.md#strip-work)).

- **Concave fields.** An outline that leaves a band and comes back gives two open lengths. A notch that only narrows it leaves one.
- **Slivers** under the size that counts as done are none of the strip. A rectangle has them: its rows are rounded to a millidegree, up to 0.9 mm off its side over 100 m. Wider ones need no rule. Work goes by area, so a band a third inside the field takes a third of the time.
- **Around a trunk** that leans in from outside the field, or furniture on it, a strip can have several open lengths. A colonist takes one and holds the whole strip, and is offered the rest at the next decision.
- **Which end.** An end is where the worker's own piece of ground ends, in the middle of the widest of it across the row (`fields::middleAhead`), which is also what they walk along by. They go to the one where work on the strip stopped, so a strip somebody left goes on from there. It is an end inside the strip, with worked ground just past it. With none, or one at each end, it is the end nearer the colonist. When they have no way to that end they take the other. Until it is known which of the two they go to, a strip is ranked by the better one, and a limit on distance goes by the nearer.

At 2 m2 an hour a strip of new ground is five hours' work, so it is a few sittings.

A stretch closes its strip to everyone **but its worker**, by the claim. A colonist at work may decide again at any time, and must be offered the strip they are on, or the decision would send them elsewhere. So while a strip has a stretch it stays as it was offered: it isn't cut again, and it doesn't close when a tile under it is unknown for a moment. What changed meanwhile counts once the stretch is joined. So what is offered of it can't be made again from the ground as it is now. It is offered them where the work has come to (`StripSystem::placeReached`), and nothing is asked of the way there. No other work takes them off it, as with a craft at its station, however near it is; an urgent need does (`AIDecisionSystem::workUnderWay`).

**Only on a clear field.** `RegionClearing::isClear` is the one place it is asked whether a field's ground may be worked: its last whole round found nothing left to clear, the count the panel shows (`leftOn`). It is false until that round is over, so a new field waits for its first. Nothing is stored for it, and it costs one look-up a field an update, whatever the field's size. While it is false no strip is offered (`mayBeginStrip`) or begun (`beginStretch`), and whoever was on the way to one is offered it no more (`mayKeepStrip`). Whoever is at work on a stretch goes on to its end. The strips are cut and kept all the same. Sowing asks the same, and reaping doesn't.

Work begins (`StripSystem::beginStretch`) with cutting the strip anew, so it starts from the ground as it is then, whoever stopped there since the strip was chosen. Somebody at work on it already goes on from where they have come to.

### Keeping them

`StripSystem` (`libs/sim/ecs/systems/`, priority 59, after `ConstructionSystem` at 58, which reads the fields' tiles, and before the decision at 60) keeps each field's open strips, and cuts again only the ones under what changed:

- **Something came or went.** `RegionClearing` leaves the ground taken on each 20 m tile of a field as its round looks at it, and reads what is placed there again only when it may have changed ([Fields, Rounds over the fields](./fields-architecture.md#rounds-over-the-fields)). When a tile's revision moves, the half metres closed on the strips under it are worked out again, and a strip whose half metres changed is cut. A strip is offered once every tile its box touches has been read with its chunks placed.
- **Ground was worked.** `WorkedGround` tells what was joined since it was last asked (`takeJoined`), and the strips under that are cut. The strip of the stretch just joined is cut in the same update, before any that wait, so the next to come is sent to where the work stopped.
- **Rows turned, or the field removed.** Its strips and its goal go. Turned rows make all its strips others, which open as new ones do.

At most 4 changed tiles are read an update and `stripsCutPerUpdate` strips cut, in key order within a field, besides the one just joined and those work begins on. Fields with strips waiting take turns, an update each, so a small field drawn beside a large one is soon ready. A turn is an update and not a strip because what cuts a field is made anew whenever ground was worked, and one update would make it for several fields. Whose turn it is is in the checksum. Both are counts and never timers, so every machine cuts the same strips at the same update. An update that joins a stretch reads no tile, looks again at no half metre a worker found closed, and cuts no strip but the one just joined, as joining is the dearest thing it does. Of the strips to till under ground just sown it reads only how much is Sown, since the seed for that ground is counted with the stretch no longer. When something else changed the ground since the last update, such as a planting that ended, the strips under that are queued and the update does no more: a stretch waits for the next. So while twenty who stopped at once are joined, what else changed waits for twenty updates.

**What a worker finds in the way.** A tile's round may be seconds old, so a half metre is looked at again as the work comes to it (`RegionClearing::takenNow`, by the rule the tiles go by). One with something in it is closed from then on, or, until the round has counted it and holds the whole field up, they would be offered the same ground at once and stop there over and over. It isn't closed for good: one of those found so is looked at again each update, and the strip is cut anew when nothing lies there. Once its tile's round knows of it too, the tile tells when it opens.

It keeps the strips of each ten bands in one segment together as a block, for choosing among them, and what ground each strip's ends are on (`OpenStrips`), so both are worked out once for everybody and again only for what changed. An end is asked about when somebody first needs it, and 200 ends an update for the whole colony (`GroundAsks`). What the decisions leave of those goes to the fields somebody is waiting on, one after another, so a hectare of new ground takes some 10 updates. How far that has come is in the checksum of the simulation.

The system also keeps the goal: it is there while a strip is open and may be begun, or is claimed, or a stretch is still to be joined.

## The work

### Goal, query, and chain

Each field has one Till goal (`GoalType::Till`) under its root goal, with the field's entity as its destination, while any strip may be begun or any stretch is held. So the colonist on the last strip keeps their goal to the end of it. A strip may be begun while the field is clear, has a crop and its share of the seed in storage covers more ground than is tilled of it (`StripSystem::mayBeginStrip`, [Seed in storage, and how it limits tilling](./crops.md#seed-in-storage-and-how-it-limits-tilling)). None is begun while a ripe planting on the field is left to reap. A field with no crop is cleared and waits for the choice. Its strips are cut and kept either way.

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
    <weigh fact="trip_seconds" by="-1"/>
    <weigh fact="storage_distance" by="-6"/>
  </query>
</colonyWork>

<action id="till" label="Till" motion="work" hands="free" interruptable="true" pays="along">
  <till squareMetersPerHour="2" stubbleSquareMetersPerHour="8" skill="Farming"/>
</action>
```

- **Rung.** `committed_work`, where the clearing marks are. On a lower rung no strip would be tilled while a mark was left anywhere, on another field or by the player's hand, a hard order the spec rules out. Only the field's own clearing comes first. On one rung the two are weighed by distance, skill, and the player's priorities. Filling a storage container short of its minimum is weighed against tilling too ([Against other work](../design/game-systems/colonists/hauling-priority.md#against-other-work)); other stocking waits for the field. Nobody is offered a strip to begin while he carries a load somewhere (`carriesLoad`) or holds an armful: he brings it in first. The last wood off a field leaves it clear while it is in a hauler's hands, and it would be put down there again for him to till. Nobody else waits for him, and he may still drop it for a critical need; lying on the field, it holds up the next strip. The goal's age adds nothing, as for all work: one goal lasts as long as the field does, so it would reach the cap and stay there.
- **What a strip costs** is its `trip_seconds`, as any source's ([What a source costs](./queries-and-chains.md#what-a-source-costs)): the walk, for the ground there is to work. One with a fifth of its ground open costs five such walks, so a scrap is left until he is beside it or little else is open. A square metre takes as long on any strip, so the work itself is no part of it.
- **Growing as a block.** `storage_distance` is a new fact: metres from the strip to the nearest shared storage container, 0 with none. It is worked out when strips are cut and when a storage container is placed or removed. A metre of it counts as a fifth of a metre's walk, 6 game seconds of the 30 that takes.

### Claims

`ClaimTarget` and `TargetIdentity` each gain a `StripKey`. A `use` claim on it holds the strip from selection, so two colonists never set out for one. `Claim::use` gets a strip form, and `claimOn` files it: today it answers none for anything but a place or an entity, and the strip would be held by nobody. `ChainTarget` gets a strip kind, matched by key, since the place to stand moves as the work does. A numbered slot won't do: 16 bits can't number the largest field's strips, and a number changes when the list is cut again.

If the player turns the rows, the key's direction no longer matches: whoever holds it ends their chain at the next tick, and the ground done stays done.

### What C++ is needed

- `GoalType::Till`, `WorkGoal::Till`, and `CandidateSource::GoalStrips`, all closed lists.
- The `storage_distance` fact.
- **Rank first, then test**, for strips. `consider` tests a candidate before it scores it, which for a builder's spot is a stand point and a route. Over 3,000 strips that is 3,000 of each in one decision. For strips the query scores each from both its ends, goes by the better, and asks claims, stand point, and route in that order. It stops once no strip left could score better than one that has passed, by the end it would be worked from. It scores blocks first, of the strips of ten bands in one segment: a block by its nearest edge, its least way to storage, and its strip with the most ground, which no strip of it beats. A block's strips are scored only once the block is the best left, so what it picks is the best of them all. A query that weighs one of those facts the other way, or any other fact of the strip, opens every block. One whose ends are on ground that isn't joined to his is passed by before any of those, and a field known to have no other is passed by before any strip is scored. The limit on how far anybody goes for work is applied as the strips are scored, so one past it is never asked. The strip a colonist holds is asked before any other and ends the walk if it passes.
- **A field not looked over yet.** A query asks about the ends of its best strip whatever was asked before it, so a field all on his own ground is never waited for. After 16 strips nobody had asked about, on no ground joined to his, or after one once the update's 200 are spent, he passes the whole field by and it is looked over in the updates that follow. He doesn't take a worse strip that happens to be known: he would hold it to its end, and where he works would hang on who asked what before him. It isn't recorded as a wait either, since nothing that one goes by moves when the look is done. Where the ground goes on changing every few updates, a field whose best strips are all shut stays passed by until it stops.
- **Walls shut out a whole field at once.** Joined ground reads every wall as open, so the strips behind one look reachable until a route to one fails. A look then tells which ends of the field's open strips that colonist has no way to (`WayLook`), and he passes all of them by. Until it is done he passes by the whole field, and needs no second refusal for it. What it found is his alone (`SourceReachMemo`), and it goes as a route verdict does: when what he knows of walls and doors changes, or up to 5 s after the ground or a lock does. It also goes once he stands on other ground than it was found from, however he got there (let through a locked door, or set down by the player); that is looked at 5 s after it was found, and again at most every 5 s while he moves. An end that opens later reads as open until he is refused a way to it. Refused again within 5 s of his last look at the same field while what that found still stands, he waits those out first.
- **One look for the whole colony, 2,000 steps an update.** A walk over a shut hectare and the ground round it is some 20,000 steps, too many for one update. The look is for whoever has waited longest and for every field he has put off when it begins: his own side of the walk is kept from field to field, and so is the far side of a shut field for its other ends. A walk that met his is not kept, since whether he fits from one triangle to the next hangs on the edge he came in by, and so a way to one end says nothing certain of another. His own side goes on by as much as each of those took, so it soon holds the open ground they are on. The answer is always what one whole walk would give in the last state. When the ground, the walls, or the doors change where his side has read them, or what he knows does, all of it begins again; where only the field's side has, that field does. He may walk on meanwhile: everything is asked from where he stood, and last of all whether he has a way from there to where he is now. If not, it begins again from there. A field not done in 300 updates is given up for 5 s if its look had to begin again within them, so ground that never comes to rest holds nobody up for good; a look that is only long goes on to its end. Whether he still stands where several fields were looked over from is one question, asked once for all of them. The next one's turn comes at once when he is dead or gone.
- The `<till>` effect, `ActionBound::Strip`, which `<sow>` and `<reap>` share, and a `WorkedStrip` target beside `WorkedBlueprint`. What the next tick goes by (the stand point, the half metre last looked at, whether they have got to the start) is in the checksum with the action.
- `StripKey` in the two variants, the claim, and the chain's target.

### The moving action

On each tick with time in it, `advanceStripWork` (`systems/action/FieldActions.cpp`):

1. Ends their chain, keeping what is done, if they have no stretch there any more (`StripSystem` ends it when the strip's field or direction has gone), or if they are farther than `kActionReachMeters` (0.4 m) plus their body radius from the current stand point, the one rule 5 steers to. It is measured from there and not from the work, since a walk may end 0.4 m short of a stand point that is itself off the work beside a trunk or a wall, and they would stop where they arrived, over and over.
2. On coming to each new half metre, looks at what lies there now, since what the strip was cut round is up to a round old, and removes its groundcover. If something lies there, their chain ends. Each is come to in its turn, so however long the tick none goes unlooked at.
3. Waits, without a step, while a colonist the player controls stands in that half metre.
4. Moves `workedMm` on by `rate x skill x time / width`, where the width is the stretch's area over its length, so the pace along one stretch is even.
5. Moves the worker with `setPosition`, no faster than they walk and only where the whole way there is clear ground with no built wall across it (`NavigationSystem::isStraightWayClear`), toward the stand point for the middle of the strip's own ground there (`Stretch::middleAhead`, the widest piece across the row). It is found anew each 0.1 m of work, as finding it asks the mesh, and the one before it stays when no spot is clear. In a long tick all of this goes by the half metre, so they walk the way they would in many short ones. An action does this first as it starts, and `reached` waits until they are at their stand point, or within the reach of rule 1 and no nearer than in the last tick. Out of reach and no nearer, nothing is begun and they decide again. If they couldn't step at all, that end is kept as one they have no way to, with a route's verdicts (`SourceReachMemo`): until what they know of walls and doors changes, or up to 5 s after the ground does. Meanwhile they are offered the strip's other end. The middle is of the ground and not of the band, so a band half in a pond never puts them in it.

**Other movers** need nothing new: `CollisionSystem` pushes any two that overlap apart, and the worker steers back by rule 5.

Ending the chain files no refusal, so they decide again at once, and the strip and the field stay open to them. Nothing but the game time handed to it tells the action how far to go, so a strip takes as long in one long tick as in many short ones.

**Skill.** The rate is for a middling farmer. It takes the shape building has, 8% a level, set so that level 10 of 20 gives the rate as written.

**The pose** is the `work` clip, facing along the row. `creaturePose` takes the direction from the action's target, as the strip is no thing to turn toward.

**No tool is needed, or looked for.** Hands are the first rate. Worked ground is tilled at 8 m2 an hour, and a stretch over both kinds goes at one pace, which takes as long as the two parts would.

### Rows in the work table

[Farming, Work types](../design/game-systems/world/farming.md#work-types) names five rows. This step adds one, in a Farming group under Food, as [Work priorities](../design/game-systems/colonists/work-priorities.md) drafts it:

```xml
<row id="farming" label="Farming" doing="farming">
  <row id="plant" label="Plant" doing="preparing a field"><match work="till sow"/></row>
  <row id="harvest_crops" label="Harvest Crops" doing="harvesting crops"><match work="harvest_crops"/></row>
</row>
```

Harvest Crops came with harvest ([Crops](./crops.md#harvest)). Tend comes with its work.

Plant is on for everybody, as every row nobody has set is ([Work priorities, Defaults](../design/game-systems/colonists/work-priorities.md#defaults)). Farming wants it on by default only for those who lean to farming, but nothing in the game sets a row from a backstory or a skill yet; skill only adds to the work's score.

### Panel

A row under State: `Tilled: 45%`, the field's area less what is still to till, over the field's area, rounded down (`StripSystem::percentWorked`). Ground something lies on is still to till, so a field with a trunk leaning in from outside stays short of 100%, and a strip somebody is at work on counts by how far along it they are. The workable area [Farming](../design/game-systems/world/farming.md) measures against leaves out only Unworkable ground (bare rock, or too stony), which no build item makes yet; good ground with a thing lying on it is not that. The row isn't there until all the field has been cut into strips once, which is also so for a moment after its rows are turned. Sown ground counts as tilled and Worked ground as still to till.

## The look

`TilledGroundRenderer` (`libs/world-view/world/rendering/`, one of `EntityRenderer`'s) reads `WorkedGround`, which it is given each frame. It draws after the terrain and before floors and `renderCommitted`, so it lies under a field's fill and outline, under groundcover, and under everything that stands. No layer in [World-space depth sorting](./rendering/world-depth-sorting.md) moves.

- **Soil:** one flat fill, darker than the ground, over a patch's shape and a hem 2 mm past each edge of it (`kSoilHemMm`). Meshes that only met would leave a line of grass a pixel wide between them, as each is rounded by itself. All patches' soil draws before any of their furrows, so a hem covers none. Stretches come after, over the patches, as the ground being tilled may still show stubble in one.
- **Furrows:** along the patch's rows, 0.25 m apart, shading evenly from a darker tone to a lighter one and back. They are pieces cut by the shape's own edges, so none sticks out past a slanted one, and lie on lines counted from the rows' origin, so they go on from strip to strip. They fade with zoom: whole where they are 6 px apart on the screen, gone at 2. The zoom goes in steps, and so does the fade, but the fill is their average, so the ground's tone holds.
- **Sown ground** has the same furrows raked nearly flat. Seen from far off, its soil takes the colour of the crop on it ([Crops](./crops.md#the-look)).
- **Worked ground** has sown ground's nearly flat furrows, and cut straws on them: short pale marks, uneven in number, length, and tone, lying mostly along the middles of rows. They are part of the patch's mesh, made with it on the worker. Each comes from a hash of its row and its place along it, so nothing is stored and the straws left stay put as the ground beside them is tilled. They are cut by the shape's edges and fade with the furrows. The ground doesn't know what stood on it once the planting is gone, so the rows are one setting, a metre apart, for every crop, and not where the stands of a narrower or wider one stood. At 18 straws a square metre at most, a hectare has some 120,000, of 4 vertices.
- **Tones** are `<TilledGround>` in `rendering.xml`: the soil's colour, how much darker and lighter the furrows are, tilled and sown, and the straws' colour, strength, number, and rows. The tones need no mesh made again. The straws' number and rows are read when a patch's mesh is next made. The soil is one colour whatever ground was there.
- **Row lines:** a field's lie on the strips' edges, counted from its first corner.
- **Edges** are hard, the one at the worker's feet included, with no smoothing: cedar gives instanced meshes none. Tufts beside the ground lean over its edge and break it up.

A patch's soil, furrows, and straws (`TilledGroundMesh`) are in metres along its rows from the middle of it, since metres from its frame, up to 2 km off, would be coarse. They are drawn through the world camera, as `FloorViews` draws a floor. They are made again when that patch changes, off the main thread and one build a patch at a time, and uploaded in chunks, the smallest patch first, so that a strip doesn't wait for a large field's straws: up to 32,768 vertices a frame, in one chunk or several small ones. One polygon's soil is never split, but for its hem, so its chunk may have up to 65,535 vertices, and then goes up in a frame by itself. The mesh before draws until all of the new one is there, and stays if the build fails, as it does for a polygon with more corners than that. A build that finishes after another join is used all the same, and the next one has the rest.

A stretch being tilled or reaped draws the same way, as the ground it is to be, from `from` up to `reached()`, where it has no hem. One being sown is drawn as the ground it is until it is Sown. Its mesh is made once, on the main thread, from all of its ground, and what is drawn is cut from that again when the work has moved by half a pixel. So it has its patch's tones and furrow lines, and a stretch nobody works, or out of view, costs no more than finding that out. Once joined it is gone from `WorkedGround`, and the renderer keeps it as below. Where the join moved the stop, to a corner or an end within 2 cm, the edge moves with it then.

**Ground that changes hands is never bare.** Patches are made again each on its own, so the one that lost ground may be drawn without it before the one that gained it is drawn at all. So a mesh that is replaced is kept, in its old look and under all the others, until every patch whose change wasn't drawn yet at that moment is drawn with it. If one is drawn with a later change instead, the ground may have gone on to a third, and the wait starts again for what isn't drawn then. A joined stretch is kept by the same rule, but over the patches, as it was while it was worked. When nothing is waited for, which is most of the time, the old mesh goes at once. After a build that fails, a replaced mesh that waits for that patch stays until the patch changes again, and nothing new waits for it. A joined stretch then waits only if that patch is the one that took it, since it lies over whatever is sown there next. At most 64 are kept, the oldest going first, so a patch that never builds can't pile them up.

### Grass

Tilling turns groundcover under. `advanceTill` removes the tufts standing on the worker's own ground in each half metre, as they come to it, through `removeEntity` (`RegionClearing::turnUnder`), as a foundation bares its ground. No baked mesh holds a tuft, so **tilling rebakes nothing**.

`GroundcoverRenderer` follows the removal log, as the nav mesh and the marks do, so only the lists that lost a tuft are touched (built, item 2). It reads the log every frame, also when zoomed too far out to draw grass, since the log holds each entry until every reader has read it.

An entry gives a tuft's chunk, place, and definition. Its place was converted from the offset in the chunk and may not convert back exactly, so the entry also has `storedOffset`, the offset itself. The variant follows from the offset, by the sum that chose it, which names one list. A frame notes every tuft that went from a list, then sweeps that list once however many they were, since a bared site takes thousands together. The list stays in one piece, so it is still one draw.

### After a chunk reloads

The ground stays bare, with the field or without it: `PlacementExecutor` keeps what was removed for the session, and leaves it out. Nothing brings the grass back until [Wild plant spread](../design/game-systems/world/wild-plant-spread.md) exists.

## Recorder, checksum, and later a save

The recorder needs no new line, since tilling is colonists' work and a replay does it again. `ChecksumPart::Ground` has the patches and the stretches, in the order they were begun. Open strips are worked out, so they aren't hashed. Every sum uses whole millimetres or `foundation::det_math`.

A save is the patches, the stretches, each tilling action's `WorkedStrip`, and the open strip (`OpenStrip`) of each that isn't ended, which stays as it was when work on it began. The rest is made again, once the half metres workers found closed are in it too: their order decides which is looked at next, so they are in the checksum, with how far the asking about ends has come.

## The seam to the crop

**Built (WOR-1897, WOR-1898):** a Sow and a Reap goal beside Till, with the same strips, claims, and walk, over Tilled ground and over ripe plantings.

| Sowing needs from a crop | Used for |
|---|---|
| A seed item, and how much a square metre takes | A `<have>` step before the walk. The action uses seed as it goes and ends when it runs out |
| The distance between rows, and the layout | The strip's width: the whole number of rows nearest 1 m. The key then says which work it is for |
| Whether it may be sown now | Whether the goal is there at all, from [Air temperature](./air-temperature.md) |

| A sown stretch hands the crop | |
|---|---|
| Its exact ground, frame, and row direction | Where stands go |
| When it was finished, and by whom | When growth starts, and how well it was sown |

The ground moves from Tilled to Sown in this store, with the planting it carries. Harvest makes it Worked, which tills again at the faster rate. The sowing rate is the action's, as tilling's is. The design is [Crops](./crops.md).

## Cost

A field of 3 ha has about 3,000 strips.

| Work | When | What could be slow |
|---|---|---|
| Cutting | The whole field when drawn or turned, else a few strips | 170 bands against 1,000 corners |
| Joining a stretch to its patch | Every few seconds with many workers | The patch's outline goes through the boolean each time |
| A decision | Each colonist's | One option a field, over up to 3,000 strips. Scoring goes by blocks of strips. Stand points and routes are asked in order of score until one passes, so the slow case is a field nobody can reach |
| What lies on the ground ahead | Each half metre | It reads what stands about it |
| Soil and furrow mesh | A patch changes | Filling a large shape, and hundreds of lines |

Benchmarks:

- `StripCutter.bench.cpp`: a whole cut, one strip, and one join, at 0.1, 1, and 5 ha, with a plain outline and one of 1,000 points, untouched, with stops staggered along slanted edges, and half worked at another angle. Item 4 adds 500 trees. If joining is too slow at 5 ha, patches are split into blocks of whole bands. The benchmark decides.
- `AIDecision.bench.cpp`: 20 colonists and ten fields of 1 ha with every strip open, idle and at work, and again with no strip reachable. And 20 colonists tilling 5 ha in long grass, the dearest whole update of them at work, of them all ending their strips at once, and of them all coming to a half metre at once. None may take over about 2 ms; what would has to be spread, by a count an update.
- `GroundcoverRenderer.bench.cpp`: one half metre bared in a chunk of dense grassland, before and after the change.
- A perf capture of a tilled hectare in view, on an idle machine.

## When things go wrong

- **Something that can't be cleared** (a BigRock has no harvest). The field is never clear, so none of it is tilled from then on, and the panel goes on counting it under what is left.
- **A strip nobody can reach.** The query passes it over for the next in rank. It also passes over one whose stand point is farther from the work than `kActionReachMeters` plus a body radius: in a corner between two walls the stand point is about 1.4 radii off, and that strip can be worked.
- **Something is laid in a worker's way.** They stop at the half metre it lies on and choose again, and nobody begins another strip of the field once its round has counted the thing. That half metre is closed from then on and looked at again, one such an update, until it is gone.
- **A worker is moved off their work.** Farther from where they stand to work than `kActionReachMeters` plus a body radius, their chain ends, and what is done is kept.
- **Something is between a worker and where they would stand next.** They stay where they are and fall behind, until the rule above ends their chain.
- **No spot to stand is clear farther along.** They work on from the last one that was.
- **The field is removed mid-strip.** The stretch holds its own ground, so what is done is kept.
- **A foundation built on tilled ground after its field is gone.** The floor draws over it, and it is still tilled if the floor is taken up.

## Build order

Each item merges alone and leaves the game working.

### 1. Worked ground and the strip cutter

**Built (WOR-1886).** The store, the cutter, the checksum, and a dev verb, `till`, that works part of a field at once. No player sees a change.

- **Files:** new `libs/sim/fields/RowAxes.h/.cpp`, `WorkedGround.h/.cpp`, `StripKey.h`, `StripCutter.h/.cpp`, their tests, and `StripCutter.bench.cpp`; new `dev/TillCommand.h/.cpp`; `FieldConfig` and `assets/config/fields/fields.xml` for the strip sizes; `snapRounded` in `RingBoolean`, `SimulationChecksum`, `OrderRecorder`, `GameSimulation`, `libs/sim/CMakeLists.txt`.
- **Tests:** strips cover the open ground once, at many angles, with nothing left or done twice above the size that counts as done; concave outlines, notches, and slivers; keys the same after any cut; a strip half done and resumed; rows turned over half-tilled ground; a second field over a removed one's ground; a field finished with staggered stops along slanted edges, with no small hole left and its corners close to the outline's count; the same answers at the landing, far away, and near a pole's limit.
- **Benchmark:** `StripCutter.bench.cpp`.
- **Depends on:** step 1's item 3 (fields as data).

### 2. Groundcover follows the removal log

**Refactor, built (WOR-1887).** `RemovedEntity` carries `storedOffset`, the renderer reads removals and sweeps the lists they name, and the groundcover half of `StaticEdits` goes. Which of two overlapping tufts is on top may change.

- **Files:** `GroundcoverRenderer.h/.cpp`, a new test and bench, `PlacementExecutor.h/.cpp` and its test, `EntityRenderer`, `libs/world-view/CMakeLists.txt`.
- **Tests:** after any mix of removals, chunk reloads, and zooming out, the instances equal a fresh build's, far from the landing too; the log empties.
- **Benchmark:** `GroundcoverRenderer.bench.cpp`.
- **Depends on:** nothing.

### 3. The look of tilled ground

**Built (WOR-1888).** The renderer, and row lines that fall on the strips' edges.

- **Files:** new `libs/world-view/world/rendering/TilledGroundMesh.h/.cpp` and `TilledGroundRenderer.h/.cpp`, their tests, and `TilledGroundMesh.bench.cpp`; `WorkedGround`, `FieldConfig`, `EntityRenderer`, `GameScene.cpp`, `RowDirection`, `FieldGeometryCache`, `FieldTarget`, `DrawingSystem`, `assets/config/construction/rendering.xml` and its reader, `docs/technical/rendering/world-depth-sorting.md`.
- **Tests:** the mesh covers the patch and no more; furrows follow the patch's direction and not the field's; a mesh is made again only when its patch changes, and the one before it draws until then.
- **Benchmark:** `TilledGroundMesh.bench.cpp`, and the perf capture.
- **Depends on:** 1, and step 1's item 4 (draw a field).

### 4. Strips as something to choose

**Built:** the ground taken by tile ([Fields, Rounds over the fields](./fields-architecture.md#rounds-over-the-fields)), `StripSystem`, the Till goal, claims on a strip, the `strips` source with its rank-first walk, and `storage_distance`.

- **Files:** new `libs/sim/ecs/systems/StripSystem.h/.cpp`; `systems/RegionClearing.h/.cpp`, `TargetIdentity.h`, `ClaimTarget.h`, `ClaimIndex`, `components/Task.h` (`Claim::use`), `components/ChainProgress.h`, `systems/action/ChainRunner.cpp` (`claimOn`), `GoalTaskRegistry`, `SimulationChecksum`, `systems/ChainOptions.cpp`, `systems/ChainClaims.cpp`, `libs/sim/queries/QueryEvaluator`, `Facts`, and `Queries.test.cpp`, `systems/AIDecision.bench.cpp`. In `libs/assets/assets/`: `Entries.h`, `EntryLoading.h`, `EntryQueryReading.cpp`.
- **Tests:** ground taken by bodies on, over, and past an edge, its revision moving with every change to the list and with nothing else. With entries made for the test: a colonist who picks a strip holds a claim the index finds, and no other is offered it; a claim lasts through a cut; the held strip is asked first and ends the walk; the walk picks what testing every strip would, and asks one stand point and one route when the best passes; a stretch closes its strip to all but its worker, and the goal lasts while one is held; a strip past the query's distance limit is not offered; a strip opens when its tree falls or its chunk is placed, and closes when a pile lands; the block grows from the storage side.
- **Benchmark:** decisions with ten fields, and `StripCutter.bench.cpp` with 500 trees.
- **Depends on:** 1, and step 1's item 6 (colonists clear fields).

### 5. Colonists till

**Built (WOR-1890).** The stretches, from beginning to joining, the `<till>` effect, the moving action, the shipped work, the Plant row, and the panel's share. The colonist's card shows how far along the strip they are.

- **Files:** new `libs/sim/ecs/systems/action/FieldActions.cpp`, `assets/config/actions/farming.xml`, and `assets/config/work/farming.xml`; `ActionEntries`, `components/Action.h`, `ActionSystem`, `action/ChainRunnerActions.cpp`, `AIDecisionSystem::workRefused`, `CreaturePose.cpp`, `WorkRowStats.cpp`, `SimulationChecksum.cpp` (the action's target), `libs/assets/assets/Entries.h` (`EffectRow`), `EntryActionReading.cpp`, `tree.xml`, `ui/adapters/SelectionAdapter`, `ui/adapters/ColonistAdapter`, `docs/technical/queries-and-chains.md`, and `docs/technical/task-claims.md`. `docs/public/data/` has no page for work or actions yet.
- **Tests:** a strip takes the time its area says, at every game speed; a worker who decides again as he works stays on their strip to its end, the field's last one included, with other work near; a walk that ends 0.4 m short, beside a trunk and beside a wall, still starts; hunger mid-strip, then another colonist finishing it; a pile, a controlled colonist, and an animal in the way; rows turned and a field removed mid-strip; no strip offered while a tree stands anywhere on the field; the row off; grass gone up to the worker and still gone after a reload; a replay to the same checksum. [Scenario 65, Till a field](../testing/scenarios/65-till-a-field.md).
- **Benchmark:** 20 colonists tilling, for the whole update.
- **Depends on:** 2, 3, and 4.

Items 1 and 2 can go side by side, and so can 3 and 4.
