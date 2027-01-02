# Crops: seed, sowing, growing, and harvest

**Status:** Settled, and all six items are built: the plant and its grain, a field's crop and seed for it, plantings that grow, the look of a crop, sowing, and harvest.
**Created:** 2026-12-27
**Tracks:** WOR-1883 (Crop One: seed, sowing, growing by warmth, harvest, and sowing again)
**Related:** [Farming](../design/game-systems/world/farming.md) (what the player sees), [Fields](./fields-architecture.md) (step 1), [Ground state and strips](./ground-state-and-strips.md) (step 2), [Air temperature](./air-temperature.md) (step 3), [Queries and chains](./queries-and-chains.md), [Wild plant spread](../design/game-systems/world/wild-plant-spread.md)

Colonists gather seed from a plant growing wild, sow it on tilled ground, and harvest what grows. Part of the harvest is the next seed. This is the last step of the first farm ([Farming, The first build](../design/game-systems/world/farming.md#the-first-build)). The code was read at commit cff2c7147. Steps 1 to 3 aren't built, so their classes are read from their designs.

## Scope

One stand-in plant, Crop One, whose harvest is its seed. The code never names it: everything about it is in its definition.

Two limits of the first build depart from the spec: a click on a crop selects its field and never a stand, and wild plants bear grain all year.

Not in this step: rain, soil, groundwater, weeds, frost, disease, heat damage, tending, storage life, seed that ages, rotation, the scheduler, sow windows with an end, tools, research, perennials, broadcast layouts, crops with aisles, and crops 1 m tall or more. Amounts are whole units until produce is counted by mass (WOR-1223).

## What exists

| Piece | What it does today |
|---|---|
| Placed flora (`PlacementExecutor`, `PlacedEntity`) | Worked out again from the planet when a chunk loads. Play's removals and marks are kept over it. Nothing can add a plant during play |
| Colonist memory (`Memory.h`) | Holds at most 10,000 things (`kMaxWorldEntities`), oldest out first. Sight files every placed thing and every entity with an appearance |
| Short flora (`BakedChunkRenderer`) | Under 1 m tall, baked into one mesh for each 64 m square. A plant that changes its look has its square baked again |
| Age classes (`<ageClasses>`) | Named looks of one plant, each with variants. The generator gets the name as the global `ageClass`. Placement picks one by weight |
| Goods | The `cut_and_leave` chain cuts a plant and leaves the goods beside it. `PlacementSystem::dropPiles` is the one path to the ground |

## The crop's definition

A crop is a plant's `AssetDef` with a `<cultivation>` block. The same definition places the plant in the wild and grows it in fields, so there is one plant with one look.

```xml
<AssetDef>
  <defName>CropOne</defName>
  <!-- label, noun, and generator as in any plant -->
  <ageClasses>
    <ageClass name="Sprouted" variants="3"/>    <!-- Growing, Flowering, and Ripening the same way -->
    <ageClass name="Ripe" variants="4" weight="1"/>
    <ageClass name="PastRipe" variants="3"/>
  </ageClasses>
  <capabilities>
    <harvestable order="harvest" yield="CropOneGrain" amountMin="4" amountMax="8" durability="200"
                 destructive="false" regrowthTime="86400"/>
  </capabilities>
  <placement> ... </placement>
  <cultivation>
    <seed item="CropOneGrain" perM2="0.5"/> <product item="CropOneGrain" perM2="3"/>
    <growth baseC="0" ceilingC="30" sowAtLeastC="5">
      <stage name="Sprouted"  degreeDays="120"/>   <!-- since the stage before -->
      <stage name="Growing"   degreeDays="230"/>
      <stage name="Flowering" degreeDays="450"/>
      <stage name="Ripening"  degreeDays="200"/>
      <stage name="Ripe"      degreeDays="400"/>
    </growth>
    <afterRipe holdsDays="30" lossPerDay="0.03"/>
  </cultivation>
</AssetDef>
```

Every figure is a placeholder to be tuned in play. With a unit of 0.03 kg they are near the spec's barley: 0.015 kg of seed and 0.09 kg of harvest a square metre, and 1,400 degree-days to ripen.

- **Stages are age classes.** The names, the variants, the Lua global, and the template ids all exist. Three things change. In a plant with `<cultivation>` an age class may leave out its weight, and one without a weight never grows wild; the weights present still sum to 1. `ageClassOf` gives the last class whenever none before it is picked, which would be PastRipe, so it will give the last class that has a weight. And the class a definition is measured by, `mature` today, is Ripe for a crop.
- **Growth is XML, and Lua only draws.** A simple crop can be SVG files with no script, once age classes can name a file each. That isn't needed for Crop One and isn't built.
- **Sown** has no art. It is seed under the soil, and the ground shows it.
- **The harvest is one item**, `CropOneGrain`, in the Food category and edible. It has no flag that calls it seed. A plant's `<seed>` says so.
- **A stand is as wide as its art.** Upright art isn't turned to follow a row, so its width is the one measure it has, and the stand takes that much ground both along the row and across it. The width is the widest Ripe variant's, to the nearest centimetre. Crop One is drawn about 1 m wide, so rows are about 1 m apart and a hectare has about 10,000 stands.

Loading refuses a cultivated plant when an item or a stage doesn't resolve, when a stage has no degree-days (PastRipe has none), when a rate isn't above 0, when it isn't a procedural asset, when it has a collision shape, or when it is 1 m tall or more. A simple asset is one drawing, so it has no stages to show until age classes can name a file each. The last two need aisles and depth sorting, which come with the first crop that has them.

`fields.xml` gains `growthSpeed` (3 while farming is tested, 1 is real) and `ripeHoldFloorDays` (2).

## Plantings

```cpp
struct Sowing {                        // what makes two stretches one planting
    ecs::EntityID           field;     // may since have been removed
    std::uint32_t           crop;      // the plant's def id
    std::int64_t            day;       // the game day it was sown on
};

struct Planting {                      // what was sown in one field on one game day
    PlantingId              id;
    Sowing                  sowing;
    world::WorldPoint       place;     // where it reads the temperature
    Growth                  growth;    // degreeDays, and daysSinceRipe
    std::int64_t            owed;      // harvest cut but not yet a whole unit, in millionths
};
```

`fields::Plantings` (`libs/sim/fields/`) holds them by id. Their ground is in `WorkedGround`: a patch gains a state, `Tilled`, `Sown`, or `Worked`, and a `Sown` one carries its `PlantingId`. Only patches of the same planting join. The ground exists once, and a planting with none left is gone.

A stretch that finishes sowing joins the planting of its field, crop, and day, or starts one. A field sown over five days has five plantings, each a little behind the one before.

### Why stands aren't stored

A stand has nothing of its own in this build. Water, soil, weeds, and frost will give it something, and they come later. So a stand is worked out from its planting's ground:

- Slots lie end to end along each row, counted from the origin of the patch's row axes ([Ground state and strips](./ground-state-and-strips.md#the-store)). A stand is there when the middle of its slot is in the patch's ground. That counts each stand once, leaves a row's end bare when under half a stand fits, and takes stands away as harvest passes.
- A hash of the planting, the row, and the slot gives its variant, a small offset, a size within a few percent, and how far it runs ahead of or behind the planting (up to 4%). A field changes stage in a scatter over a few days and not all at once.

| Stands as | Against it |
|---|---|
| Entities | One hectare fills a colonist's memory, so they forget everything else. Each would be walked by every system that reads placed things, and hashed |
| Placed flora | No way to add one in play, and a reload would work the chunk out again without it. Each record holds a string and about 90 bytes. Every stage change bakes the ground's squares again |
| **Worked out** | Nothing can be recorded against one stand |

When stands get modifiers, each planting gains an array by row and slot. The slots are already numbered for it, and a stand can be selected then.

### Growing

`CropSystem` (`libs/sim/ecs/systems/`, priority 50) acts when a game day ends. Where the sun stands still a day is 24 hours of game time. For each planting, `gain = 365 / game days in the planet's year x growthSpeed x max(0, min(mean, ceilingC) - baseC)`.

- `mean` is the day's mean at the planting's place. A skip in time can cross many days, so each is stepped with its own mean, at its own midday, from `dailyMeanTemperature(point, time)` and `TimeSystem::planetTimeAt`.
- A planting sown today starts tomorrow.
- One update takes plantings through 500 days between them, and a long skip goes on in the next.
- It is Ripe when its slowest stand would be, so nobody cuts green plants. Stands' differences change the look and nothing else.
- Cold only stops growth. A planting that isn't ripe before the cold waits, and goes on in the warmth. Frost will change that.

Sums run in a fixed order over plain arithmetic, and the mean comes from `det_math`.

### Never harvested

A ripe planting holds for `holdsDays`, scaled by the calendar ratio and not by growth speed, and never under the 2-day floor. Then its look is PastRipe and its yield falls by `lossPerDay` of the full yield a day, on the same scale. At nothing its ground becomes Worked and it is gone, with any `owed`, which is under one unit. That is a whole update's work, so plantings end one an update, by id, and no day passes until all that have nothing left are gone: they end in the same order however time was skipped. `StripSystem` joins no stretch in an update after one ended. A stretch being harvested there ends at the next tick, and the grain it had cut is set down.

When a field is removed, its plantings grow on, ripen, and die back the same way. Harvest work needs a field, so nobody cuts them unless a new field is drawn over them.

## The field's crop

`Field` gains `crop`, none at first. The panel gets a picker, and the row spacing on the ground follows the crop, once sowing makes strips as wide as its rows; until then rows are 1 m apart.

- **What it offers:** each plant with `<cultivation>` that some living colonist has seen (`Knowledge::knownDefs`). This stands in for knowing how to cultivate it, which research (WOR-1222, research basics) will own.
- **A new choice** affects the next sowing. What stands in the field is harvested first.
- **No crop, no tilling.** Nothing says how much ground to till, so a new field is cleared and then waits for a choice.
- **Clear first.** Nobody begins to till or sow a strip while anything is left to clear on the field ([Ground state and strips](./ground-state-and-strips.md#cutting)). Its seed is gathered and hauled meanwhile.

### Seed in storage, and how it limits tilling

**On hand** is what shared storage holds of a crop's seed, and nothing else: no piles, and nothing carried. Tilling, the sower's fetch, and the panel all read that one figure.

The fields growing a crop share its seed by one rule (`StripSystem::shareSeed`), which both tilling and the panel go by. First what is already Tilled and unsown in each field is covered, in the order the fields were drawn; then what is left goes to the fields in that order, each up to what of its own area isn't Sown. A field's place in the order holds seed for all its ground, so one that can't be worked yet keeps that seed from the later ones until there is enough for both. A clear field's Till goal is open while its share covers more ground than is Tilled and unsown in it. What is left of a seed already spent on the field opens it only for the last of the field, when it covers all that isn't Sown; short of that, a strip would be tilled for part of a seed. Here the seed its sowers carry counts as its own, so that tilling doesn't close each time some is fetched; the panel leaves that out. Among the fields whose goals are open, colonists choose by distance, skill, and priority as for any work. Each field still wants seed for all of its ground that isn't Sown, so what they want together is gathered. A strip already started is finished, so tilling can pass the limit by one strip a worker. A strip counts as far as its worker has come. Storage is counted every 10 updates, and at once when a field comes, goes, or changes, or a container comes, goes, or is moved. A change of what is in a container may wait up to 10 updates to be counted. What is tilled in a field is known once all its strips have been cut, so until then, as just after it is drawn or its rows are turned, nobody begins a strip of it. It keeps its place in the order meanwhile, but what is tilled of it isn't covered ahead of the others' open ground until it is cut. Seed that is only expected isn't counted, since the forecast needs the normals.

Seed is an ordinary item, stored, hauled, and eaten like any other. If it is eaten after the ground was tilled, sowing covers what is left and the rest stays tilled.

### Gathering the first seed

Each field with a crop has a seed goal under its root, of a type of its own (`GoalType::Seed`, `WorkGoal::Seed`). Work is matched to goals by type alone, so sharing `Harvest` would let `cut_for_goal` serve this goal and `gather_seed` serve every storage container's.

The entry is `gather_seed`, on `opportunistic_work`, with `wild_seed` for its query and `cut_and_leave` for its chain.

- **What it wants.** `rootNeed` answers for a field: for its crop's seed, the ground not yet Sown times `perM2`, and nothing for any other item. That is all it wants and not what is missing. The path for goods left lying (`stillToCut`) adds up what every root wants, then takes off what is stored, what is coming, and what lies in piles colonists remember.
- **Leaving the goods.** A chain named by `withoutHauling` leaves its goods. A cut whose own chain ends in `<drop to="ground"/>` counts as one too, for everybody and not only for those who may not haul.
- **No deliveries.** `carry_in` and `mayCarry` pass over a field's root. Its seed comes by the sower.
- **Which plant.** The trip is priced as a cut's for a container is, the walk from the plant to the goal included, though nobody walks to the field: of two plants as near a colonist, the one nearer the field wins.
- **Who knows.** `wild_seed` reads `<from yields="goal"/>`, so each colonist looks among the plants they remember. The goal is open all year and doesn't wait for warmth. A Harvest mark and a storage container's minimum bring in the same grain through the work that exists.

**With no storage container that takes the grain,** it lies where it was cut. Gathering stops once stored and remembered lying grain covers what is wanted. On hand is 0, so nothing is tilled or sown, and the panel says `none in storage`. When a container that takes it is placed, its own Haul goal brings the piles in. On hand rises with the first load, the Till goals open, and sowing follows. Nothing waits on a message or a count kept from before: each figure is read from the world. A pile that is eaten or is forgotten by everybody stops counting, and gathering goes on.

## Strip work

`StripKey` gains the work it is for: Till, Sow, or Reap. `StripSystem` cuts each kind from different ground.

| | Ground | The goal is there while |
|---|---|---|
| Till | Neither Tilled nor Sown | The field is clear, a crop is chosen, and the field's share of the seed covers more than is tilled of it, some of it with seed on hand, or by credit alone when that covers all that isn't Sown. None is begun while anything on the field is left to reap ([Harvest](#harvest)) |
| Sow | Tilled | The field is clear (`RegionClearing::isClear`), the day's mean is at least `sowAtLeastC`, and there is seed on hand, credit for a unit's ground or for all that is open, a strip claimed, or a stretch held |
| Reap | Sown, of a Ripe or PastRipe planting | There is any |

Till strips stay 1 m wide. Sow strips are a whole number of rows, as near 1 m as that comes, so one usually lies over two or three till strips. Strips to reap follow the rows of the patch they cut, so turning a field's rows never cuts across standing plants. Their key names that patch, so each is of one planting, and plantings that lie side by side have strips of their own that may overlap as shapes and never as ground. Turning the rows still drops the field's goals, so a reaper in hand is stopped once, sets down the grain, and is offered the rest.

When a stretch ends, its ground leaves the patch it was cut from and joins the patch of its new state. That is only ever ground that was open when the stretch began: what came open beside it since stays as it is. Worked ground is tilled at 8 m2 an hour (`stubbleSquareMetersPerHour` in `<till>`), and a strip that is part new ground takes the time both parts take.

### Sowing

```xml
<work id="sow" goal="sow" category="plant" rung="committed_work" skill="Farming" label="Sowing field" card="Sowing">
  <source query="open_strip"/>
  <chain id="sow"/>
</work>
<chain id="sow">
  <have item="seed" fetch="get_seed"/>
  <go to="source"/>
  <do action="sow" claims="use inbound in_flight"/>
</chain>
<chain id="get_seed">
  <go query="seed_to_get"/>
  <do action="withdraw" claims="source_quantity"/>
</chain>
<query id="seed_to_get">
  <from container="goal"/>
  <weigh fact="trip_seconds" by="-1"/>
</query>
```

- `item="seed"` is the seed of the crop the goal's field grows, as much as the strip held still takes. `get_seed` goes to the shared storage container they know of that makes the shortest trip to the strip, and takes.
- **Behind the tilling.** A strip isn't offered while ground in it is still to be tilled and the field may be tilled now, or somebody holds the till strip that ground is in. Sown sooner, it would leave a sliver a few centimetres wide for another trip. Once no more may be tilled, because the seed covers no more or nothing is left that can be, what is Tilled is offered as it is. A till strip found to have both ends off the mesh holds nothing back either. One whose ends are on ground nobody has a way to still does, for as long as the field may be tilled. What something lies on isn't ground still to be tilled here, nor is ground past it in the same strip, which a wall may shut off. A strip somebody already holds stays theirs. The strips are sorted a few an update, and tilling that opens waits for that. (`StripSystem::keepSowingBehindTilling`)
- **How much.** Seed goes to the field strip by strip, as the spec has it. A strip of Crop One takes 5 units. The take claims them at the storage container (`source_quantity`) and toward the field's root (`in_flight`), as any fetch for a root does, and the strip is held by one sower, so two never fetch for the same ground.
- **Using it.** `<sow squareMetersPerHour="60" skill="Farming"/>` spends one unit as it starts each unit's worth of ground (2 m2 for Crop One). The part of a unit left when a stretch ends is the field's credit, which the next stretch there begins with. `StripSystem` keeps it, by field and crop, and it goes with either. A sower plans on what the others on their way to sow there leave of it, each of them counting on what their strip takes beyond the seed they bring. A field takes its area's seed and less than a unit more for each who sows a last strip of it at the same time, since what one of them has over is known only once their strip ends. (`StripSystem::creditFor`)
- **A full pack.** A sower brings no more than they can carry. With room for none the work shows as having no room, and they don't set out.
- **The container gone.** When the one a sower is walking to is gone, empty, or can't be reached, the chain ends and they decide again, since only the decision weighs the trip on to the strip.
- **The last corner.** The strip's amount is taken after the credit. Where the credit covers all of it the amount is none, and `<have>` is met with nothing in hand. With no seed on hand the goal is there while the credit covers one unit's ground, or all that is open to sow if that is less. Whoever sets out then brings nothing, sows what the credit covers, and leaves a clean edge, as when seed runs out. So does a colonist who knows of no seed they can get, whatever lies where others know of it. Less than a unit's worth waits for the next seed, so nobody walks out for less than that.
- **The last seed.** Taking it from storage leaves none on hand, so the goal stays while a strip is claimed or a stretch is held. Sow is offered by its open strips and not by how much seed the field still needs, and whoever holds a strip is always offered it again.
- **Running out.** With less in storage than the strip takes, the sower takes what there is. The action ends where it runs out. The ground passed is Sown with a clean edge, and the rest stays Tilled.
- **Left over.** A sower stopped partway may hold a few units. They go the way of any goods whose delivery ends ([Task claims](./task-claims.md#cargo-whose-delivery-ends)): a material is set down, and food, as this grain is, becomes the colonist's provisions, which are theirs to eat and aren't sown.
- **Against stocking.** A colonist who could sow doesn't refill a container with that seed on the same footing as work (`AIDecisionSystem::weighRefillsAgainstWork`), as with what a building site is waiting for. It holds for that colonist alone: one who can't sow may still refill it.
- **When it may be sown** is asked when a day ends and when a field, its crop, or its ground changes. A day that turns cold closes the goal, and strips already started are finished.

### Harvest

`harvest_crops` has the same shape, with the chain `go`, then `do action="reap"`. `<reap squareMetersPerHour="40" skill="Farming"/>` is the rate by hand. The code says "reap" for this effect and its goal, since `Harvest` already means cutting one plant.

- **Which strip.** Distance and `storage_distance`, as for tilling, and one new fact, `past_ripe`, worth about 20 m. Losing grain outweighs a short walk and is no hard order.
- **When.** On any day, and whatever lies on the field. Tilling waits while anything on the field is left to reap, so one field isn't at two steps at once over the same few strips. Only a strip found to have both ends off the mesh is left out of that; one whose ends are on ground nobody has a way to still holds tilling up. Ground tilled before is sown meanwhile. With Harvest Crops forbidden to everybody, the ground beside a ripe planting is tilled only once the planting has died back. Nobody who carries a load somewhere or holds an armful begins a strip: they bring it in first.
- **What it gives.** Area cut times `perM2`, less what the planting has lost when the stretch ends. When it ends, however it ends, whole units go down as one pile where the work stopped, as any dropped goods do, and the part left goes to `owed` for the next, so a planting gives the same total however it is cut up. A full strip gives 30 units, and a stack holds 200. If the planting dies back under a reaper, what was cut by then is kept at its last yield, and a part of a unit is lost with the planting. (`CropSystem::reap`, `StripSystem::reapGround`)
- **Then** hauling takes the piles to storage as it does any goods. Where no container takes them, step 1 has them carried off the field before it is tilled again. A pile left on the field holds up tilling and sowing all over it, and never harvest.
- **After it** the ground is Worked, and the field wants seed for all of it again. Hauling brings the harvest into storage, so the ground is tilled, and sown when it is warm enough. That is the loop.

### In the work table

`sow` joins the Plant row. A new row, Harvest Crops, sits beside it under Farming and matches `harvest_crops`. `harvest_crops` is on `committed_work`, as tilling and sowing are, so the player sets it before or after them by its row. `gather_seed` joins Foraging, the row that holds gathering food from the wild today.

## What the player is told

| Row in the panel | Says |
|---|---|
| Crop | The picker |
| Seed | `covers about 45 of 120 m²`, by the field's own share, which is 0 while the other fields of its crop take all there is. With none on hand, `none in storage`, or `No known source` when no living colonist remembers a pile of it or a plant that gives it |
| Sowing | `Too cold to sow` while that is what holds it up |
| Growth | The stage of each planting and its share of the field: `Growing, 60%`. When it is losing grain, `Past ripe, losing grain` |

Nothing is said of where the plant grows, what temperature it wants, when it will ripen, or how much it will give. Players find those out by growing it. Every colonist knows every field and its plantings, as they know blueprints, and each knows only the wild plants they have seen.

## The look

`CropRenderer` (`libs/world-view/world/rendering/`) draws stands as groundcover is drawn: one uploaded mesh for each stage and variant, and lists of places. A patch's lists are split into blocks of 32 slots a side, counted from the rows' origin, so only what is in view is sent, and close up that is a small part of a field. It draws in the short flora pass, after groundcover, so a colonist always covers it.

- **A list is made again** when its patch changes or a day's tick moves a stand to another stage, which is when the slowest stand there can be or the fastest has begun another. Nothing is baked. Four blocks are listed a frame, patches taking turns in the order they changed, and a patch's old lists draw until all its new ones are there. A change that comes meanwhile waits for the next turn. The stands under a stretch being reaped are left out as `reached` passes the middle of each one's slot, and stay out until a list without them is there, so none comes back when the stretch is joined.
- **Meshes** are the registry's templates. The load makes every stage and variant of every crop, so none is made in play. They go to the GPU one a frame once the crop is first sown, before it sprouts.
- **Upright.** Lists are in metres along the rows, drawn with a camera that has the rows' turn. Each stand is turned back by as much, again when the view has turned by a redraw step, as groundcover is. Lists are then sorted again four blocks a frame, the rest keeping their order until their turn, and none that has faded.
- **Order.** Each list runs from north to south, so stands of one variant and stage cover each other rightly. Between lists the order is fixed and not by place, so where a stand overlaps its neighbour in the next row, the farther one can lie on top. Groundcover does this today. It is accepted because neighbours are one plant in one set of colours, leaning over each other by part of a metre. It could show in the days when two stages stand mixed, so item 4 is judged there, close up.
- **An instance is 32 bytes**, so a hectare in view sends about 320 KB a frame. When zoomed out, stands fade at the same sizes on screen as short flora (`shortFloraAlpha`), each stage by its own height. The soil under them takes the stages' average colour by as much as they have faded, weighed by how many stands are at each and how much of a slot one covers. So a ripe field still looks ripe from far off. Detail levels are tags on the one asset ([Asset definitions](./asset-system/asset-definitions.md)), if one is ever needed. None is now: a ripe hectare in view held the full frame rate when it was timed.
- **Soil.** `TilledGroundRenderer` draws Sown ground with its furrows raked nearly flat, and Worked ground the same with cut straws on it. A stretch being reaped has its straws up to where the reaper has come. Worked ground doesn't keep which crop stood on it, so the straws lie along rows a fixed 1 m apart (`stubbleRowMeters`), which are the lines the stands stood on only for a crop whose stands are 1 m wide. The tones are in `rendering.xml`, and ground that changes use is never bare for a frame ([Ground state and strips](./ground-state-and-strips.md#the-look)).
- **Asset manager.** A crop has a grid in its detail pane: a row for each stage, a column for each variant.

## Recorder, checksum, and later a save

The recorder gains `field_crop` (field, crop). All else is colonists' work, and a replay does it again. `ChecksumPart::Fields` has each field's crop and seed credit, the plantings in id order, the last day ticked, and the floors under which plants are still to end; `ChecksumPart::Ground` gains the planting on a patch. Seed amounts and stands are worked out, so they aren't hashed. A save is the same list.

## Cost

| Work | When | Size |
|---|---|---|
| The daily tick | Once a game day | A few plantings a field, one temperature each. Ten fields should not show in a frame |
| Making stand lists | When a patch or stage changes | 10,000 slots a hectare, each tested against the patch's ground. By row, with the row's crossings found once, and not a point test each. At most four blocks a frame, 4,096 stands |
| Cutting strips | When ground changes state | Step 2's cost, over three kinds of ground, and one more boolean to join a stretch |
| Harvested piles | After a harvest | A hectare gives 30,000 units: 1,000 drops of 30, and at least 150 full stacks. Step 1 tests 200 piles |
| Drawing | Each frame | 10,000 to 30,000 instances, against groundcover's hundreds of thousands. But by its script a ripe stand of the stand-in has some 700 vertices and 550 triangles, so a hectare in view has about 7 million vertices |

`Crops.bench.cpp` times the tick for ten fields of 1 ha with ten plantings each, 60 days skipped at once, `CropSystem`'s update at the most days it passes in one, the updates in which a planting ends and `StripSystem` cuts its field again, and stand lists for 1 and 3 ha, whole and half harvested. `StripCutter.bench.cpp` gains fields half sown and half ripe. `RegionClearing.bench.cpp` gains a field with 1,000 piles, and `AIDecision.bench.cpp` the hauling of them and ten fields with every goal open. A perf capture takes a ripe hectare in view, at the zooms where stands are largest, start to fade, and are gone, under the rules in [Testing](../testing/README.md).

## When things go wrong

- **The crop changes while strips are held.** Whoever is sowing ends at the next tick. What they sowed stays, as a planting of the old crop.
- **The field is removed mid-strip.** As step 2 has it: the ground done stays done, and a reaper's grain is set down.
- **Rows turned with plants standing.** The plants keep their own rows until they are cut. New sowing follows the field.
- **A foundation built over plants** whose field is gone. The part of a planting under it goes as building starts, when its site's groundcover does, with nothing given, and that ground is Worked. Until then the site may be cancelled, and the plants stand. What is outside it grows on and dies back, and a planting covered whole is gone. One patch is cut an update. Tilled and Worked ground under a floor stays as it is. (`CropSystem::endUnder`)

## What changes in the earlier designs

| Document | Change |
|---|---|
| [Ground state and strips](./ground-state-and-strips.md) | A state on each patch, and a planting on a Sown one. Ground can leave a patch. `StripKey` names its work, and what is open depends on it. Till waits for a crop and for seed in storage. The panel's `Tilled` counts Sown ground too. Worked ground has its rate, two rows join the work table, and Sown and Worked ground have looks. The sowing rate is the action's and not the crop's |
| [Fields](./fields-architecture.md) | The record gains the crop, the panel four rows, and the recorder `field_crop`. A field's `rootNeed` answers for seed |
| [Air temperature](./air-temperature.md) | `dailyMeanTemperature` takes a time, and `planetTimeAt` comes now and not with the daily swing |

## Build order

Each item merges alone and leaves the game working. **Item 1 can be built today, before steps 1 to 3.** So can the arithmetic of item 3 (`CropGrowth` and `StandLayout`, which take numbers and shapes), if it is wanted early, though nothing would call it yet.

### 1. The plant and its grain

The plant grows wild and is gathered and eaten like berries. The asset manager shows its stages.

- **Files:** new `assets/world/flora/CropOne/` and the `CropOneGrain` item beside `Berry`; in `libs/assets/assets/`, `AssetDefinition.h`, `TreeDefSchema.cpp`, `AssetRegistry.cpp`, a new `CultivationSchema.h/.cpp`, and the validator; `TreeTraits.cpp` for classes without a weight; `placement/globe/QuickStartChunks.test.cpp`; `apps/asset-manager/AssetDetailView`; `docs/public/data/asset-definitions.md`.
- **Side effects:** the wild plant changes the counts and hashes `QuickStartChunks.test.cpp` pins, if it grows round that landing. CI skips the test, so it is run here and pinned again. An edible yield also adds to its biomes' food (`BiomeProvisions.cpp`), so some landings are rated better. Compare the suggested sites before and after.
- **Tests:** each refusal in the schema; classes without a weight never placed, a last one included; stand width from the Ripe class; the shipped plant loads and places in its biomes. A look at every stage in the asset manager.
- **Benchmark:** none. The placement bench that exists should not move. **Depends on:** nothing.

### 2. A field's crop, and seed for it

**Built (WOR-1894).** The picker, seed on hand, the seed goal, and the limit on tilling.

- **Files:** `libs/sim/fields/FieldStore`, `ecs/systems/ConstructionSystem` (`lookOverNextTile`), `StripSystem` (the limit), `GoalTaskRegistry`, `ChainOptions.cpp`, `AIDecisionSystem`, `WorkRowStats.cpp` (`forGoal` takes the first entry for a goal); `libs/assets/assets/Entries.h` and its readers; `assets/config/work/farming.xml` and `tree.xml`; `ui/adapters/SelectionAdapter`, `GlobalTaskAdapter`, and the field panel; `docs/technical/queries-and-chains.md`; `OrderRecorder`, `PlayerState`, `SimulationChecksum`.
- **Tests:** no crop, no tilling; tilling stops within a strip a worker of what seed covers, and goes on when more comes; a seed goal is served by `gather_seed` alone, and a container's minimum never by it; a colonist gathers only from plants they remember, and leaves the grain there; with no container gathering stops at what is wanted, and placing one starts the tilling; a replay to the same checksum.
- **Benchmark:** decisions with ten fields and a seed goal. **Depends on:** 1, and step 2's item 5 (colonists till).

### 3. Plantings that grow

**Built (WOR-1895).** The store, the daily tick, and a dev verb that sows part of a field at once and sets its degree-days.

- **Files:** new `libs/sim/fields/Plantings`, `CropGrowth`, `StandLayout`, `Crops.bench.cpp`, and `ecs/systems/CropSystem`; `WorkedGround` (states, the planting on a patch, moving ground), `FieldConfig` and `fields.xml`, `WeatherSystem`, `TimeSystem`, `SimulationChecksum`, `dev/DevCommandHandler`.
- **Tests:** each stage on its day for a steady warmth; one skip of 60 days equals 60 single days; cold stops growth and loses none; other year lengths, and a sun that stands still; holding, the floor, and the loss to nothing; each stand counted once at many angles, and the same ones after part is cut; ground moved between states with none lost or doubled.
- **Benchmark:** `Crops.bench.cpp`. **Depends on:** 1, step 2's item 1 (worked ground), and step 3's item 2 (the simulation asks for temperature).

### 4. The look of a crop

**Built (WOR-1896).** The stands, the soil of Sown and Worked ground, and ground that is never bare between two uses. A ripe hectare in view was timed on a busy machine, to compare with the same ground tilled: it needs no detail levels. That is no baseline, which is still to be taken.

- **Files:** new `libs/world-view/world/rendering/CropRenderer` and `RowsCamera`, `TilledGroundRenderer`, `EntityRenderer`, `GameScene.cpp`, `<TilledGround>` in `rendering.xml`, `docs/technical/rendering/world-depth-sorting.md`.
- **Tests:** the lists equal the layout after any mix of days and cuts; only changed patches are made again, four blocks a frame; the same lists from a renderer made afresh, which covers a chunk that reloads, since lists know nothing of chunks; stands upright and north to south, again after the view turns; stands drawn where the layout has them, at every test place; the fade, and the colour the soil takes; soil in every frame as ground changes use.
- **Benchmark:** the perf capture. **Depends on:** 3, and step 2's item 3 (the look of tilled ground).

### 5. Colonists sow

**Built (WOR-1897).** The Sow goal and its strips, `item="seed"`, the `<sow>` effect, the field's credit, and the planting each stretch joins. The Seed row says what it said before.

- **Files:** `StripKey`, `StripSystem`, `StripCutter`, `GoalTaskRegistry`, `action/FieldActions.cpp`, `ActionSystem`, the chain runner and `ChainOptions` for `item="seed"`; `Entries.h` and its readers; `farming.xml` in actions and work; `tree.xml`; the panel; `docs/public/data/`, `docs/technical/queries-and-chains.md`.
- **Tests:** seed used equals area times rate however the field is split, and two sowers of several strips take at most one unit over; seed running out mid-strip leaves a clean edge; two sowers take no more than their strips want, and come to the same checksum in two runs; the last corner sown on credit, credit sown though more is open than it covers, and nothing tilled for credit alone; a full pack; a stopped sower keeps grain as provisions, and sets down a seed that is no food, with thirst to stop them; the crop changed and the field removed mid-strip; sowing behind tilling, with seed for all of a field and for part; ground tilled beside a sower; too cold, then warm; the credit in the checksum. [Scenario 71, Sow a field](../testing/scenarios/71-sow-a-field.md).
- **Benchmark:** 20 colonists sowing, for the whole update (`BM_Tilling` with `work` at 1). **Depends on:** 2, 3, and 4.

### 6. Colonists harvest, and sow again

**Built (WOR-1898).** The Reap goal and its strips, the `<reap>` effect, the `past_ripe` fact, tilling Worked ground, the Harvest Crops row, and plants that go as they are reaped. A foundation ends what stands under it of a field since removed (WOR-2006).

- **Files:** as 5, less the seed, with the `reap` effect, the `past_ripe` fact, tilling Worked ground, and the Harvest Crops row.
- **Tests:** the total is the same for one worker or ten, whole strips or broken ones; grain past ripe gives less; one pile a stretch; a planting that dies back under a reaper; a removed field dies back, and a new field over it is harvested; the whole loop twice from wild seed, with no hand from the player after the crop is chosen; stands and stubble in every frame while a stretch is reaped and joined. [Scenario 72, From wild seed to a second sowing](../testing/scenarios/72-from-wild-seed-to-a-second-sowing.md).
- **Benchmark:** 20 colonists harvesting (`BM_Tilling` with `work` at 2), and `StripCutter.bench.cpp` with mixed ground (`BM_CutAFieldToReap`), and ten fields that ripen, or begin to lose their yield, at once (`BM_StripSystem` with its third argument at 5 and 6). **Depends on:** 5.
