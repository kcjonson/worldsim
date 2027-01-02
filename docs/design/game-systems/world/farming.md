# Farming

Colonists grow food and fibre in fields the player draws on the ground. A field is a polygon with a plan: what grows there this year and the years after, and when each piece of work happens. Crops behave the way the real plant does. They sprout when the soil is warm enough, develop as warmth accumulates, ripen, and spoil in the field if nobody brings them in; frost kills the tender ones and a heat wave at flowering costs grain. The ground matters as much as the weather, so a field on damp river silt and a field on a stony slope in the same biome are different farms.

Farming starts small and gets big. A first field at landing is three steps (clear it, plant it, harvest it), with a hardy crop (barley or turnips, for example) that rides on rain or damp riverside soil. A grown colony runs several large fields on multi-year rotations, with harder crops that need weeding, water, and fertilizer, and a schedule that keeps it all going without the player re-entering it each year.

A colony started with the [Simplified farming](../../features/game-start/scenarios.md#simplified-farming) option uses none of the seed, tending, or scheduling below.

## Design pillars

1. The environment decides. Weather and place drive every plant: when it can be sown, how fast it grows, whether it ripens, what it yields. Crops never take a fixed number of days.
2. Real plants, real numbers. Crop behaviour, yields, seed rates, and care needs come from real agronomy, scaled to the planet's year by one rule. Yields are masses in kg true to the area grown.
3. Big, slow, and worth the care. Fields are large and take seasons to establish, closer to Farthest Frontier than RimWorld. Care is repaid in kg at harvest.
4. Easy to start. The minimal viable farm is clear, plant, harvest. Weeding, watering, fertilizing, and rotation matter as the farm grows, and not before.
5. Good defaults, everything adjustable. Picking a crop fills in a sensible schedule for that field's climate. Every step can be changed, and the schedule repeats on its own.
6. Shown in the world. A thirsty, weedy, frost-bitten, or rotting crop looks it. The numbers behind it are one click away and never buried.
7. Defined in data. Crops, families, care profiles, and tending tasks are XML, with an optional named Lua script where a crop needs logic XML can't express.
8. Vector to the player. A field is a polygon, its rows run at any angle, and everything it holds is placed by position. No grid appears in what the player draws or sees.

## The first build

The first farm is one field and one stand-in plant, Crop One, taken through the whole loop: draw the field (Rectangle and Freeform; Paint follows directly after, and Modify after that), clear it, till it, sow it, grow it, harvest it, and sow again from that harvest. Crop One also grows wild, so colonists gather the first seed from wild plants, and its harvest is its seed. It grows by warmth, from the air temperature at the field's place and date. Until [Weather](./weather.md) gives soil temperature and frost risk, its sowing waits on the day's mean air temperature being warm enough for it.

It is built in this order:

1. Drawing and clearing.
2. Ground that remembers its state, and strip work.
3. Air temperature by place and date.
4. The crop.

Then each of these is added to the working farm, in this order: the rest of [Weather](./weather.md), [Soil](./soil.md), [Groundwater](./groundwater.md), [Wild plant spread](./wild-plant-spread.md) (weeds), and research (WOR-1222, research basics).

The first build has no rain, soil values, wetness, weeds, tending, fertilizer, research gate, or scheduler. Amounts are counted in units until produce is counted by mass (WOR-1223, produce counted by mass). The rest of this spec is the full design the first build grows into.

## Plants as stands, produce by mass

Plants in the world are already abstractions. One berry bush on screen is a patch of bushes, one tree is a few trees, and an item of berries in a pack is an unknown number of berries. Farming makes this explicit, and it is the architectural rule the rest of this spec builds on.

- A planted crop is made of stands. A stand is a single asset, like a berry bush, covering a share of the field that follows from the asset's footprint and the layout ([Row direction and layout](#row-direction-and-layout)): a potato stand covers about 1.5 m2 of row and stands for the few potato plants growing there; a barley stand covers about 4 m2 of broadcast grain. The stand is drawn as a small cluster of plants in that crop's layout.
- A stand's yield is a real mass for the area it covers. A potato stand on good ground gives about 1.8 kg, because potatoes yield about 1.2 kg/m2 without modern inputs.
- Produce is a mass noun counted in kg: Potatoes 312 kg, Barley 41 kg, Berries 6 kg. Item names are plural or mass nouns for the same reason.
- A stand's area is derived, never a number in the crop's def: its footprint length along the row times the row pitch across (its footprint width plus any aisle). Large-plant crops (squash, cabbage) come to about 1 m2, row crops 1.5 to 2 m2, and broadcast grain 4 m2.

Stands, the weeds among them, and the state of the field's ground (tilled, sown) are saved. Wild flora regenerates from the world seed when a chunk loads, but not into saved cleared ground such as a field or a foundation, and every change play makes to wild flora is kept ([Wild plant spread](./wild-plant-spread.md)).

### Simulation and scale

- Development is held per planting: the stands sown together on one patch share one clock of thermal time, stage, and vernalization. Each stand carries its own modifiers (water stress, soil, weeds, frost and heat damage) and its yield so far.
- Crops update once a game day (development, water, weed competition, condition), with a frost check against each night's minimum. The slow seasonal plant tick trees use is too coarse for them.
- Colonist memory holds fields and plantings, never single stands. A colonist working a field reads the stands in front of them.
- A stand or weed blocks movement only if its asset has a collision shape, as a berry bush does ([Wild plant spread](./wild-plant-spread.md)). Stands without one are walked through. Where stands do block, the layout leaves an aisle, so colonists walk between the rows either way.
- A colony of 30 fed from its fields farms about 6 to 12 ha, fallow included. At the typical stand areas above (1 to 4 m2 of field per stand, aisle included) that is about 15,000 to 120,000 stands, and the weed cap (one weed per 4 m2 of field at most, [Wild plant spread](./wild-plant-spread.md)) adds at most 30,000 more, so farming can hold up to about 150,000 plants, each stand a whole patch and not one plant. These figures are for the default planet, whose year is about 365 game days (a calendar ratio of 1), with one crop a year. They scale with the planet's year, its orbital period ([Game clock](../../features/game-clock.md)): a longer year makes the fields per colonist larger by the same factor, and a shorter one smaller.

## Concepts

| Term | Meaning |
|------|---------|
| Field | A drawn polygon designated for growing, with a name, a row direction, a priority, and a schedule |
| Crop | A plant species that can be cultivated, defined by a plant def with a cultivation block |
| Family | A crop's botanical family, which sets how many years it rests between crops on the same ground |
| Stand | A single asset covering a share of a field, with its own modifiers and yield so far. How it is stored (a plant placement record or an ECS entity, for example) is the technical design's to choose |
| Planting | One sowing on one patch: the stands of one crop sown together, sharing one development clock |
| Entry | One position in a rotation: a crop, Fallow, or Field maintenance. A crop entry is sown as one or more plantings |
| Care profile | A reusable definition of how much care a kind of crop needs: weed sensitivity, water need, fertilizer response, tending tasks |
| Rotation | The ordered list of entries a field cycles through, repeating on its own |
| Schedule | A field's rotation with each entry's steps (till, fertilize, sow, tend, water, harvest) and the trigger for each |
| Trigger | What starts a step: a condition read from the weather (the default), a date, the end of the previous step, or the player |
| Window | The span in which a step's condition holds. The scheduler shows the window predicted from climate normals; the actual one comes from the year's weather |
| Growth speed | One config constant that multiplies every crop's development ([Growth speed](#growth-speed)) |
| Latest-sow date | The end of a sow window: the last date from the normals at which the crop still ripens before the usual killing frost |
| Seed | Whatever a crop is planted from: true seed, seed tubers, or cuttings. An item by mass, stored and hauled like any other |
| Weed | Any wild plant growing on a field's Tilled or Sown ground ([Weeds](#weeds), [Wild plant spread](./wild-plant-spread.md)) |
| Ground state | What stage of the field's work a spot of ground has reached: Uncleared, Cleared, Tilled, Sown, or Unworkable. It belongs to the ground and not to the field, and worked ground is kept as the exact shapes that were worked |
| Strip | A band of a field along its rows, about one reach wide, that one colonist takes and walks end to end. Worked out from the field and its ground states each time work is offered |
| Ground history | The five soil values, disease, and crop history, kept in the ground data ([Soil](./soil.md)) |

## Fields

### Designating a field

Field is an entry in the command bar's Zones menu, beside Stockpile and Dumping. Selecting it opens the field tool and its config strip. A field is a designation, like a stockpile: drawing one costs nothing, and the work it creates (clearing, tilling, sowing) is done by colonists over time.

Every colonist knows every field and its plantings, the way they know blueprints.

A field is drawn on explored ground. Ground in the unexplored area can't be part of a field, and the tool reads refused there as the foundation tool does.

### Drawing a field

Fields use the shared drawing tools ([Drawing system](./drawing-system.md)): Rectangle, Freeform, and Paint with a circle or square brush of adjustable size; an existing field changes through Modify. The same family draws foundations, dumping zones, and paths. Paint suits fields best, since good ground rarely comes in rectangles: a player can paint along a river bank where the suitability overlay is green and stop short of the stony patch at its edge.

What the shared tools do (snapping, brush shapes and sizes, turning what a movement paints into a clean polygon, the shape rules) is that spec's. What's particular to a field:

- The config strip carries, beside the shared mode picker and brush controls (and in Modify the Add and Subtract toggle), an optional crop picker, the overlay picker (below), the row direction readout, and live readouts: area in m2 and, when a crop is picked, the predicted harvest in kg and the seed it needs in kg.
- Fields block nothing, so the shape rules that exist for pathing (corner angles, sliver clearance) don't apply to them. The minimum field area is a config value, default 4 m2, room for a few stands. A field has no holes, and holds at most 1,000 points across its outline, in whatever mode it was drawn.
- A field never overlaps another field, a stockpile, a dumping zone, or a foundation (built or blueprint). A shape that overlaps any of them is an invalid shape, red with its reason, and places nothing; a field grows through Modify ([Reshaping a placed field](#reshaping-a-placed-field)).
- Drawing a field with no crop picked is fine. When the field is finished its panel opens with the crop picker.

### Row direction and layout

Every field has a row direction, set while drawing. It starts along the field's longest straight edge, or along the long axis of a painted shape with no straight edge. **Q** and **E** turn it in the drawing tools' angle step (15 degrees); holding **Alt** with Q or E turns it by 1 degree. A faint overlay of parallel lines across the field shows it, spaced at the picked crop's row pitch, derived from its stand asset as below, or at 1 m with no crop picked. The direction can be changed later from the field's panel, by dragging a direction handle on the field; it applies to the next sowing, never to stands already in the ground.

How stands are laid out is the layout, which the crop's def gives a default for and the player can change per entry:

| Layout | Stands | Example crops |
|--------|--------|----------------|
| Rows | Laid end to end along row lines, each a length of row | Potatoes, beans, maize, roots, brassicas |
| Broadcast | Scattered evenly over the ground, no lines, by a seeded scatter | Barley, wheat, flax, wild rice |
| Hills | Mounds spaced along the rows, a few plants to a mound | Squash |
| Spaced | Single plants at wide spacing along the rows | Perennial bushes |

Spacing comes from the stand's asset, never from numbers in the crop's def. The asset's footprint has a width across the row and a length along it. Stands sit end to end along a row at the footprint length. The pitch between row lines is the footprint width plus an aisle:

- A stand whose asset has a collision shape is an obstacle, so the layout adds an aisle between rows as wide as a colonist's own clearance (the width they need to walk and work), so tending and harvest reach every stand.
- A stand whose asset has no collision shape is walked through, so rows sit at the footprint width with no aisle.
- A crop's layout may add an extra gap between rows or stands, which is the only spacing the def itself can give.

Scattered layouts (Broadcast, and wild rice) space stands by the footprint the same way, as a seeded scatter at the density one footprint per stand area allows, with the same aisle rule where the asset blocks. A stand's area is its footprint length times the pitch, so its share of aisle is part of its area, and yield is stated per m2 of field with aisles included: stand yield is that rate times the stand's area, and the stand count of a field follows from its area divided by the stand area.

Row lines are cut by the field's outline, and a part of a row too short to hold half a stand is left bare. With Broadcast the row direction still sets the direction work moves in (below), and the overlay draws it fainter. Trellises and espalier are layouts technology adds ([Technology extensions](#technology-extensions)).

### Terrain suitability while drawing

While the field tool is active the ground shows how well it would farm, as vector shapes with soft edges coloured green, orange, and red, built from the ground data (the five soil values, wetness) and the terrain polygons (water edges). The player never sees points or pixels. The overlay picker chooses what it shows:

- Fit: with a crop picked, how well that crop would do here, all inputs together. With none picked, general farmability.
- Soil: one of the five soil values at a time (Grain, Organics, Acidity, Fertility, Stoniness), Fertility by default ([Soil](./soil.md)).
- Wetness: how damp the ground stays through the growing season, from groundwater and rain ([Groundwater](./groundwater.md)), from waterlogged to dry.
- Water: distance to open water, for watering by hand.

A readout at the pointer gives the numbers in a line: `Fertility 72%  Loam  Damp  Stones low  River 6 m`, and with a crop picked, its fit and expected yield there: `Turnips: good, about 2.1 kg/m2`. The overlay and the readout put the information behind the choice of ground in front of the player, and they're where a player first sees that the river bank is better ground than the hill behind the camp.

### What a field can't hold

A field is placed by a foundation's rules ([Building & Construction](./building-construction.md#shape-constraints), the terrain row): a shape over ground it can't hold is invalid, reads red with its reason, and places nothing. Nothing is trimmed off to make it fit.

- Water of any depth, a pond or a stream shallow enough to wade included. Water is what the terrain polygons say it is. The waterlogged margin of a river or lake is ground, not water, and a field may run up to the water's edge; only a crop that tolerates waterlogging is planted there, and with any other crop that part of the field stays unplanted and its panel says why (`22 m2 too wet for Barley`).
- Foundations, built or blueprint. A field overlapping one is an invalid shape, and so is a foundation drawn over a field. A building on field ground goes there after the field is made smaller with Modify ([Reshaping a placed field](#reshaping-a-placed-field)).
- Other zones (above).
- Ground within 50 km of either pole: "the ground is unbuildable".
- Ground that can't be worked. Bare rock, or Stoniness above the working limit, stays in the field with the Unworkable state ([Ground states](#ground-states)).

Trees, rocks, bushes, wild plants, and loose items don't stop a field being drawn. They're cleared.

### Clearing

A field clears its ground with [Area clearing](./area-clearing.md), the one clear-area behaviour foundations, dumping zones, and paths use too. A field sets it this way:

- Region: the field's polygon.
- Release: the whole region. Nobody begins to till or sow a strip while anything is left to clear anywhere on the field, and something that lands on it later holds the next strip up until it is gone; a strip somebody is already on is finished. What can't be cleared yet, as a big rock, holds the field up for good, and the panel says it is there. A tree just outside isn't the field's to clear: it holds nothing up, and the ground its trunk takes is left.
- Groundcover: left. Groundcover (grasses and low cover) stays, and tilling turns it under. Groundcover spreading in later is a weed on Tilled or Sown ground ([Weeds](#weeds)).
- Yield: the shared policy. Every other wild plant, wild crop stands included, is harvested first if it has ripe yield (berries, or seed the colonist clearing it knows how to gather), then removed; a felled tree gives its wood, produce is hauled by storage, and items are hauled to the nearest ground outside the field and outside any other zone.
- Kept: nothing. Every wild plant goes, including wild plants of the field's own crop. A player who wants to keep a particular plant cuts it out of the field's edge with Modify.
- Checks: cleared ground is not assumed to stay clear. The field is a [keep-clear area](./area-clearing.md#keep-clear-areas) for its whole life, with rules by the state of its ground. On Cleared ground, groundcover spreading in stays (it was left), while any other plant spreading in or an item set down gets a clear order for that one thing. On Tilled ground before sowing, any wild plant on it, groundcover included, is a weed; sowing prepares the seedbed and turns those weeds under as part of the sowing pass, so no clear order is issued for them, and an item set down gets a clear order. On Sown ground, a spreading plant is a weed handled by tending, and an item set down gets a clear order for that item alone. On every state, work that needs the ground waits on a colonist the player controls and steps any other mover out, and movers walk between rows on Sown ground.

### Ground states

A field is one polygon the player drew and one keep-clear area for its whole life. Tilling and sowing are not areas and the player never creates or manages them. Each spot of ground inside the field has a state, which belongs to the ground:

| State | Meaning |
|-------|---------|
| Uncleared | Something stands or lies on it that the field's clearing has not yet dealt with |
| Cleared | Nothing stands on it; ready to be tilled once all of the field is clear |
| Tilled | Turned and prepared; ready to be sown while the window is open |
| Sown | Carries a planting (its crop and row direction), which grows as stands |
| Unworkable | Skipped by tilling and sowing |

The tilled and sown parts of a field are kept as the exact shapes that were worked, and Uncleared and Cleared are worked out from what stands there ([Ground state and strips](../../../technical/ground-state-and-strips.md)). They are never objects the player handles. Because the state belongs to the ground, merging, splitting, or subtracting a field never loses progress: the reshaped field reads the states where they lie.

Unworkable ground is bare rock, or Stoniness above a limit: takes the Unworkable state; the overlay shows it and sowing skips it. A thing the player wants kept (a tree, a boulder, a shrine) is cut out of the field from its edge with Modify; a field has no holes.

The config strip lists what a finished field will clear before the player commits it, as counts (`Clears 3 trees, 12 berry bushes, 2 rocks`), so nobody loses a berry thicket by surprise.

Breaking new ground is slow. The first tilling of sod or forest floor takes several times the work of tilling a worked field (roots, turf), and stony ground needs its stones picked before root crops do well. Opening a large field on hard ground can take more than one season, and that is intended.

### Reshaping a placed field

A field can be reshaped at any time with the drawing system's [Modify](./drawing-system.md#modifying-a-shape): select it, choose Modify, then draw in Freeform to add to it, or hold Ctrl to cut from it. Add extends it, and the new ground is cleared and joins the field's schedule. Subtract takes ground away; stands on the removed ground are left unmanaged, as when a field is removed (below), and the strip reads what goes before the click commits (`Leaves 14 stands unmanaged, about 25 kg of Potatoes`).

Split cuts a field in two along a line the player draws across it (click, click, or a chain of clicks ending on the far edge). Each part becomes a field with a copy of the schedule, and plantings in the ground split with their stands and keep growing.

Merge joins two or more selected fields that touch, unless the merged field would enclose ground that isn't field ("Would enclose a hole"). The merged field takes the schedule of the field selected first; plantings in the ground keep their own crops and row directions until harvested.

None of these loses work or history. Progress lives in the ground states and the sown stands, and history lives in the ground data, so a reshaped field reads both from where they lie.

### Removing a field

Remove field, from the panel, takes a second click to confirm. Its stands become unmanaged. Annuals finish their cycle and die back; anything ripe can still be taken with the Harvest order, and what isn't sheds its seed by the wild spread rules. Perennials (berry bushes) stay as wild plants and spread as wild plants do. The ground keeps its history, and wild plants colonize it by [Wild plant spread](./wild-plant-spread.md), the same rules that bring weeds into fields.

### Many fields

A colony can have any number of fields. Each has a name (Field 1, Field 2, renamable), a priority (Low, Normal, or High) that weighs its work against other fields' work of the same kind, and can be paused, which stops all work on it while its crops keep growing. A Fields list (from the Zones menu) shows every field in one table: crop and stage, area, predicted harvest in kg, next step, and its worst warning, with a click to jump the camera to it.

## Crops and how they grow

The design rests on categories: life cycle, care profile, family, soil needs (Grain, Acidity, Fertility draw), climate and water needs, layout, and seed habit. Every crop is a point in that space, defined in data. The crops named in this spec (barley, potato, squash, and the rest) are examples that show the range the definitions cover, and the set of crops can grow or change without touching the rules.

### Life cycles

| Life cycle | Behaviour | Examples |
|------------|-----------|----------|
| Annual | Sown, grows, ripens, harvested, gone, all in one season | Barley, spring wheat, maize, field beans, squash, flax |
| Winter annual | Sown in the cooling part of the year, stays small through the cold, needs a cold spell (vernalization) before it will flower, ripens as the next year warms | Winter wheat |
| Biennial | Gives its food in the first season. Flowers and sets seed only in its second, after a spell of cold | Carrot, turnip, cabbage |
| Tuber | Annual top, replanted from part of its own harvest | Potato |
| Perennial | Planted once, yields every year, dormant through the cold, no tilling once established | Berry bushes. Orchards: [Technology extensions](#technology-extensions) |

### Growth stages in the world

A planting moves through stages, and each stage has its own art on its stands, so a field reads at a glance:

1. Sown: bare tilled rows, or a scatter of seed on dark soil.
2. Sprouted: a fine green haze along the rows.
3. Growing: leafy, filling in, the rows closing over.
4. Flowering: the crop's flowers (potato flowers, bean flowers, grain heads emerging).
5. Ripening: colour turning, grain going gold, potato tops yellowing.
6. Ripe: ready to harvest.
7. Past ripe: losing mass in the field (below).

Perennials and winter annuals add Dormant. Biennials kept for seed add Bolting and Seed head in their second year. A dead stand is shown dead (blackened by frost, collapsed by rot) until it is cleared or tilled under.

On top of the stage, a stand shows its condition: pale and drooping when thirsty, yellowing when waterlogged, scorched tips after a heat wave, blackened leaves after a frost, spotted leaves when the crop's family has built up disease on that ground. Weeds are plants of their own and are seen as themselves.

A crop's stages and conditions are data in its asset, never engine code: the XML def lists the states it draws (a `<states>` block, below), and its Lua generator draws each one from the stage and condition it is handed, or a simple asset names an SVG variant per state. The [Asset Manager](../../features/asset-manager/README.md) previews every one: a grid of the crop's stages against its conditions, so an artist sees a thirsty flowering potato and a frost-bitten ripe one without growing either in the game.

### The environment drives growth

A crop responds to signals from the weather at its own field, the way the real plant does, and the weather comes from the planet's climate plus the year's variation ([Weather](./weather.md)). Where the ground warms early the crop is sown early; in a colder year it waits.

#### Thermal time

Development between stages runs on thermal time (growing degree days), the standard model of crop development. Each day a planting gains the day's mean air temperature above the crop's base temperature, capped at the crop's ceiling, times the calendar ratio and the growth speed (both below):

```
gain = ratio x growth speed x max(0, min(daily mean, ceiling) - base)
```

Each stage needs a set amount of thermal time, from the crop's def, in degree-days. For example, barley (base 0 C) needs about 1300 to 1500 degree-days from sowing to ripe; maize (base 10 C) needs about 1300 to 1600 above its higher base, which is why maize fails where barley thrives.

#### The calendar ratio

A crop def holds real agronomy: thermal time in real degree-days, and every other duration (vernalization, how long a ripe crop holds in the field) in real days. The pacing assumes the planet's year length, its orbital period in game days as the seasons model gives it ([Season system](../../features/season-system.md), [Planet parameters](../../features/world-generation/planet-parameters.md#derived-orbital-values)). The calendar ratio is 365 over that length, and the crop clock runs at it: each game day counts as that many days of development, times the growth speed. The default planet's year is about 365 game days (365.26 by its orbit), so its ratio is 1: at real pace a day of 15 C mean gives barley 15 degree-days, and barley kept at that warmth ripens in about 87 to 100 game days.

At real pace a crop takes the same share of the planet's year that it takes of Earth's under the same climate. Barley sown as the soil warms ripens in the warm part of the year whatever the year's length. Weather runs on the same clock: heat waves, dry spells, and cold snaps last the same share of the year they do on Earth, so a heat wave covers the same share of a crop's flowering it would in reality ([Weather](./weather.md)).

Colonist work keeps its real hours, since a day's digging is a day's digging. How long a ripe crop holds in the field before it starts to lose mass has a floor in game days (config, default 2), so a short year never makes a harvest window too short to work.

Water scales with the calendar ratio: a crop's water need is given per real day and scaled by the ratio, and the weather spreads a year's real rainfall over the planet's year, so supply and demand stay in step.

#### Growth speed

Growth speed is one config constant that multiplies every crop's development. Crop defs always hold the real figures, and no crop is sped up on its own. A value of 1 is real pace; it is 3 while farming is being tested, so on the default planet a day of 15 C mean gives barley 45 degree-days, and barley kept at that warmth ripens in about 29 to 33 game days.

It speeds development (thermal time and vernalization) and regrowth after picking. It doesn't touch the weather, a crop's water need per day, colonist work, or how long a ripe crop holds. Predicted windows and latest-sow dates include it.

#### Signals

| Signal | What it does | Examples |
|--------|--------------|----------|
| Soil temperature at sowing depth | Seed won't germinate below the crop's minimum; the default sow trigger waits for it. Read from the weather's lagged soil temperature | Barley 4 C, potatoes 7 C, maize 10 C, squash 15 C |
| Frost risk | The default sow trigger for a tender crop waits until frost is unlikely, from the normals and the year so far | Squash and maize after last frost; barley and beans tolerate a light one |
| Thermal time | Moves a planting from stage to stage, from the daily mean | All crops |
| Vernalization | A winter annual must spend a set number of days between about 0 and 8 C before it can flower. A year too mild to provide them leaves the crop growing leaves and never heading | Winter wheat; biennials before their seed year |
| Day length | Where a crop needs it, a stage waits for the day to be long or short enough. Day length comes from latitude and date ([Season system](../../features/season-system.md)) | Winter wheat heads in lengthening days |
| Cooling | The default sow trigger for a winter annual: the year's warmest point has passed and the soil is in the crop's range, early enough for it to establish before the cold | Winter wheat |
| Soil moisture | Where rain sets the season, the sow trigger can wait for the ground to wet up | Crops on planets with wet and dry seasons |

Below its base temperature a crop doesn't develop, and a perennial or winter annual drops into Dormant while the cold lasts.

### Water

A stand needs water by stage, given in its def and care profile; most crops need the most around flowering. Supply is rain and the wetness of the ground at the field, which [Groundwater](./groundwater.md) owns: ground over a shallow water table, as on a river floodplain, stays damp through dry spells, and upland ground dries out between rains. When supply falls short the stand builds water stress, which slows it and cuts its yield, most at its sensitive stage. A long drought kills.

Damp ground is how an early colony farms without watering. Most hardy crops on a river floodplain need no watering in an ordinary year, because the soil holds enough. Watering by hand is a tending task ([Watering](#watering)), possible only with a vessel to carry water in, and realistic only for small plots; larger fields need irrigation ([Technology extensions](#technology-extensions)).

### Frost and heat

Each crop gives, per stage, a temperature at which frost damages it and one at which frost kills it, checked against the night's minimum. A seedling of barley shrugs off a light frost; a squash plant dies at about 0 C at any stage; potato tops die at about -2 C while the tubers below survive until the soil itself freezes; winter wheat sits out -15 C as a small plant, more under snow. Damage is a share of the stand's yield lost and shows as blackened leaves.

Heat costs yield where the real plant is sensitive. Each crop gives a threshold for a stage, read against the day's maximum, and a loss for each degree-day above it: grain loses kernels when it flowers above about 30 C, potatoes stop filling tubers above about 29 C, maize pollen fails above about 35 C, and beans drop their flowers in heat. A heat wave at the wrong moment shows as scorched stands and a smaller harvest, rarely as a dead field.

### Wet ground and water-loving crops

Too much water hurts most crops. Ground that stays wetter than field capacity drowns roots, and each crop's care profile gives a waterlogging tolerance: potatoes and beans tolerate little, barley some. A wet year on low ground shows as yellowing stands and lower yields, and the Wetness overlay warns of it while drawing.

A few crops want wet feet. Wild rice grows on the waterlogged ground at a lake or slow river margin and needs no watering; its fields run right up to the water's edge. Such crops are, beside damp floodplain soil, the second way a colony with no means to water can farm.

### Yield

A stand's yield starts from its crop's potential, in kg/m2 times the stand's area, and is shaped by everything that happened to it. The factors multiply, and each one is shown on the stand and summed up on the field as a percentage, so a player can see why a harvest came in small:

- Fertility at the stand, and how well its Grain and Acidity fit the crop's preferred ranges ([Soil](./soil.md)); ground outside a crop's Grain range or Acidity range costs up to about 10% yield each.
- Water stress through the season.
- Weed competition (below).
- Frost and heat damage.
- Disease built up from the crop's family on this ground.
- How the ground was prepared: hand-scratched soil gives a little less than dug ground.
- Stoniness, for root crops, whose roots fork in stony soil.
- The farmers' skill and what they know of the crop ([Skill and tools](#skill-and-tools)).

Sowing late needs no factor of its own: a late crop has less season to develop in, and frost or the end of the year catches it smaller.

### Left in the field

A ripe crop holds for a while after it ripens (its def gives real days, scaled by the calendar ratio and not the growth speed, with the floor above), and then loses mass in the way the real crop does:

| Crop kind | What happens |
|-----------|--------------|
| Grain | Shatters (seed falls), lodges (stalks flatten), and in wet weather sprouts in the head. Loss speeds up when wet |
| Beans | Pods shatter |
| Potatoes and roots | Keep in the ground for weeks, then rot in wet soil, and are ruined when the soil freezes |
| Squash | Keeps on the vine until frost, then rots |
| Brassicas | Bolt in heat, split or rot in wet |
| Wild rice | Shatters within days of ripening |

Losses are gradual, a share per day, never the whole field at once, except a killing frost on a tender crop. Shattered seed falls on the ground and sprouts the next season by the wild spread rules as volunteers: weeds like any other spread plant, which tilling turns under with the rest.

### Crops

Example crops, which show the range the definitions cover. Default values from agronomy, tuned in data. Seasons are real days on Earth from sowing to harvest; thermal time is in degree-days above the base.

| Crop | Life cycle | Family | Care profile | Real season | Base, thermal time | Frost | Heat sensitivity |
|------|-----------|--------|--------------|-------------|--------------------|-------|------------------|
| Barley | Annual | Grasses | Hardy grain | 70 to 110 days | 0 C, 1300 to 1500 | Hardy as a seedling | Flowering above 30 C |
| Spring wheat | Annual | Grasses | Hardy grain | 100 to 130 days | 0 C, 1500 to 1700 | Hardy as a seedling | Flowering above 30 C |
| Winter wheat | Winter annual | Grasses | Hardy grain | 240 to 300 days | 0 C, about 1900, plus vernalization | Very hardy until it grows on after the cold | Flowering above 30 C |
| Field beans | Annual | Legumes | Enriching legume | 90 to 120 days | 0 C, about 1600 | Tolerates light frost | Flower drop above 30 C |
| Potato | Tuber | Nightshades | Tuber | 90 to 140 days | 7 C, about 900 | Tops die at -2 C | Tubers stop filling above 29 C |
| Maize | Annual | Grasses | Tender warm crop | 90 to 150 days | 10 C, 1300 to 1600 | Killed at 0 C | Pollination fails above 35 C |
| Squash | Annual | Cucurbits | Tender warm crop | 90 to 120 days | 10 C, about 1000 | Killed at 0 C | Tolerant |
| Carrot | Biennial | Umbellifers | Root vegetable | 70 to 120 days | 4 C, about 1000 | Hardy to -5 C in the ground | Tolerant |
| Turnip | Biennial | Brassicas | Root vegetable | 50 to 90 days | 4 C, about 700 | Hardy to -5 C | Bolts in heat |
| Cabbage | Biennial | Brassicas | Brassica | 90 to 150 days | 4 C, about 1300 | Hardy to -6 C | Bolts in heat |
| Flax | Annual | Flax | Fibre | 90 to 120 days | 3 C, about 1100 | Tolerates light frost | Flowering above 30 C |
| Wild rice | Annual | Grasses | Water-loving | 100 to 180 days | 8 C, about 1400 | Killed at 0 C | Tolerant |
| Berry bush | Perennial | Roses | Perennial bush | Fruits yearly | 5 C to fruit, about 900 | Dormant in the cold | Tolerant |

| Crop | Yield, kg/m2 | Seed, kg/m2 | Seed is | Typical stand area | Products |
|------|-------------|-------------|---------|------------|----------|
| Barley | 0.08 to 0.12 | 0.015 to 0.02 | Its own grain | 4 m2 | Barley, Straw |
| Spring wheat | 0.06 to 0.09 | 0.015 to 0.02 | Its own grain | 4 m2 | Wheat, Straw |
| Winter wheat | 0.07 to 0.10 | 0.015 to 0.02 | Its own grain | 4 m2 | Wheat, Straw |
| Field beans | 0.10 to 0.15 | 0.02 to 0.025 | Its own beans | 2 m2 | Field Beans |
| Potato | 1.0 to 1.5 | 0.15 to 0.25 | Part of the harvest | 1.5 m2 | Potatoes |
| Maize | 0.10 to 0.20 | 0.002 to 0.003 | Its own grain | 2 m2 | Maize |
| Squash | 1.0 to 2.0 | 0.0005 | Seed from ripe fruit | 1 m2 | Squash, Squash Blossoms |
| Carrot | 1.5 to 2.5 | 0.0005 | Second-year seed heads | 1 m2 | Carrots |
| Turnip | 1.5 to 2.5 | 0.0003 | Second-year seed heads | 1 m2 | Turnips |
| Cabbage | 2.0 to 3.0 | 0.0005 | Second-year seed heads | 1 m2 | Cabbage |
| Flax | 0.05 fibre, 0.04 seed | 0.006 to 0.01 | Its own seed | 4 m2 | Flax Fibre, Flaxseed |
| Wild rice | 0.03 to 0.05 | 0.01 | Its own grain | 4 m2 | Wild Rice |
| Berry bush | 0.3 to 0.6 a year | Cuttings, 0.05 | Cuttings from a bush | 2 m2 | Berries |

Yields are per m2 of field, aisles included. The stand area is typical, from the stand asset's footprint and pitch ([Row direction and layout](#row-direction-and-layout)); a different asset of the same crop changes the stand count, not the yield per m2.

These yields are for good ground and fair care without modern inputs. Grain, beans, flax, and potatoes return about 3 to 8 times their seed, what they gave before modern farming, and that ratio is what makes the seed bootstrap ([Seeds](#seeds)) a real loop. Maize is the exception, at 50 to 70 times: its large kernels are sown singly at wide spacing, about 2 to 3 g/m2 (20 to 30 kg/ha, the real rate), and each grows an ear of hundreds. Seed of biennials and squash is tiny and returns hundreds of times over, at the cost of a year's wait for a biennial's seed.

### Families

Example families, with the example crops in each. A crop's family sets how many years it rests before the same family grows on the same ground again; planting it sooner builds disease (below).

| Family | Rest years | Crops |
|--------|-----------|-------|
| Grasses | 0 | Barley, wheat, maize, wild rice |
| Legumes | 2 | Field beans |
| Nightshades | 2 | Potato |
| Brassicas | 2 | Turnip, cabbage |
| Umbellifers | 2 | Carrot |
| Cucurbits | 1 | Squash |
| Flax | 5 | Flax |
| Roses | 0 | Berry bush (perennial, never rotated) |

### Wild forms

A crop may grow wild, by its def's `<placement>` block, and then its wild stands are a seed source. Some crops have no wild form at all and their seed comes only from elsewhere: salvage, trade, other survivors, or discovery (below). The colony's first seed usually comes from wild stands, so each landing biome needs at least one plantable wild grain-like crop and one root or legume-like crop within reach of water, so a first field is possible wherever the colony lands. Example wild forms by biome, which show the placement the content carries:

| Biome | Example wild crops |
|-------|--------------------|
| Temperate deciduous forest | Wild barley and wild turnip in clearings and meadows near water, wild field beans at forest edges, berry bushes |
| Temperate grassland | Wild barley, wild wheat, wild carrot, wild flax, wild field beans |
| Temperate wetland, boreal forest | Wild rice in lake and slow-river margins, wild turnip on banks, berry bushes |
| Montane forest, alpine grassland | Wild potato on damp ground near water |
| Tropical seasonal forest, tropical savanna | Wild maize, wild squash |
| Xeric shrubland, semi-desert | Wild squash in washes |
| Beach | Wild cabbage on dunes and sea cliffs |

The Quick Start landing biome, temperate deciduous forest, holds a wild grain and a wild root and legume within reach of the river (wild barley, wild turnip, and wild field beans in the examples above), which the first-landing walkthrough relies on.

## Tending

### Weeds

A weed is any wild plant growing on a field's Tilled or Sown ground; the term names a place and a state, and any species can be one. Groundcover is the most common weed. On Cleared ground the grass is left standing as groundcover, tilling turns it under, and the same grass creeping back over Tilled or Sown ground is then a weed, turned under by the sowing pass on Tilled ground and pulled by the Weed step once sown. Outside fields, and on a field's Cleared ground before tilling, groundcover is only groundcover.

Weeds are wild plants, and their arrival in a field is [Wild plant spread](./wild-plant-spread.md): seed rain from nearby wild plants by species, the ground's seed bank, the ground's Fertility, groundwater, and season, colonizing bare and tilled ground as it colonizes any open ground. A field in temperate grassland fills with grasses and wildflowers; a field cut from forest fills with bramble and herbs. Each weed is an ordinary wild plant, seen and harvestable like any other, and capped in density by species, so fallow ground never fills without limit. A weed left to set seed raises the seed bank, so a weedy year makes a weedier next year; tilling turns weeds under before they seed.

A weed takes water, nutrients, and light from the stands near it, in proportion to its size and the crop's weed sensitivity. That competition counts most in the crop's critical period, the first part of its development (about the first 4 to 6 weeks of a real season). Crops that close a canopy (potatoes, maize, squash) shade out new weeds once established; low crops like carrots and flax never do.

Whether a weed blocks movement comes from its species' asset: one with a collision shape is an obstacle, one without is walked through.

The Weed step pulls them, strip by strip. Seedling weeds come out fast and grown ones slowly, so weeding early is cheaper as well as better.

The care profile is what makes a crop easy or hard. Barley loses perhaps a fifth of its yield to a weedy field. Carrots in an unweeded field may give almost nothing.

### Watering

Watering is a tending task. A colonist fills a vessel at open water, carries it to the field, and waters there, the driest stands weighing most. Each litre wets a square metre by a millimetre. Water need per game day is the crop's real daily need times the calendar ratio, so, for example, on the default planet (a ratio of 1) a crop needing 4 mm a real day needs 4 L/m2 each game day, and a potato at flowering (5 mm) needs 5 L/m2. A 10 L vessel waters 2.5 m2 for a game day, and a colonist carrying twenty vessels a day keeps about 50 m2 going through a dry spell (40 m2 of flowering potatoes): hand watering saves a kitchen plot and does nothing useful for a hectare of grain. The Water step runs when the ground at a stand is drier than its crop wants, and only if the colony has a vessel and the field is in reach of water; otherwise the field's panel says the field relies on rain.

### Fertilizing

Fertilizing is an optional step in a crop's schedule, off unless the player turns it on. It spreads fertilizer over the field before sowing (or, for a perennial, at the start of its year) at a rate in kg/m2. A fertilizer is any organic matter or mineral worth putting on soil: animal manure, human waste (Bio Pile), compost, crop residue and other plant waste, bone meal, wood ash, lime. Each is an item whose def gives the soil values it moves, per kg/m2, and what else it carries: a germ load ([Germs](./germs.md)) and a smell ([Smell](./smell.md)).

| Fertilizer | Fertility | Organics | Acidity | Germs | Smell |
|------------|-----------|----------|---------|-------|-------|
| Wood ash | Raises | None | Raises | None | None |
| Lime | None | None | Raises | None | None |
| Bone meal | Raises | None | None | None | Faint |
| Animal manure, raw | Raises | Raises | None | Some | Strong, fades in days |
| Bio Pile (raw) | Raises | Raises | None | Heavy | Strong, fades in days |
| Compost | Raises | Raises | None | Almost none | Earthy |
| Plant waste (straw, stalks, leaves, spent crop) | Raises a little | Raises | None | None | Faint |

Bio Pile is the colonists' own waste, left wherever they relieve themselves ([Needs](../colonists/needs.md)), and it is a fertilizer as it lies. Raw manure and Bio Pile are fast and rich. Spread raw, they put their germs on the ground and onto the crop, which matters most for crops eaten raw and for the colonists who spread and harvest them, and they smell while fresh. Composting takes both down over time, as hot composting does in reality: a pile of manure, Bio Pile, or plant waste turns into compost at a bin, and its germ load and smell fall as it ages, so spreading older compost is safe and spreading fresh waste is not. Raw animal manure is the milder case of the same thing.

Each field's Fertilize step has an allowed list, the fertilizers it may take from storage. The default list is everything except raw Bio Pile; the player adds it by hand. A field's schedule picks from its list by what the colony has, and the scheduler shows the predicted gain in kg beside the material it will take and a germ and smell tag where one applies.

The soil's response is [Soil](./soil.md)'s, and each crop's care profile gives how much yield it gains from added Fertility, so heavy feeders (potatoes, cabbage, maize) repay fertilizer and hardy grain barely notices. Where each fertilizer comes from is [Crafting](./crafting.md)'s, kept animals', and the colony's own waste.

`Sickness traced to Field 2: raw Bio Pile on the lettuce` is the shape of the notification when it goes wrong, once, per [Failure and feedback](#failure-and-feedback).

### Other tending

Care profiles can name further tending tasks, each a reusable definition with a work rate and an effect, so a mod can add one without code:

| Task | What it does | Crops |
|------|--------------|-------|
| Thin | Pulls extra seedlings so the rest have room; skipping it costs yield | Carrots, turnips |
| Earth up | Mounds soil over the rows; more tubers, none turned green by light, a little frost protection | Potatoes |
| Pick stones | Takes stones out of the soil; lowers Stoniness slowly and gives Small Stone | Any field, as field maintenance |
| Mulch | Covers the soil; holds moisture and keeps weeds down | Squash, berry bushes |
| Prune | Cuts out old wood; keeps a perennial's yield up and gives cuttings | Berry bushes |

### Care profiles

Example profiles, with example crops in each.

| Profile | Difficulty | Weed sensitivity | Water need | Fertilizer response | Fertility draw | Tending | Examples |
|---------|-----------|------------------|------------|---------------------|----------------|---------|----------|
| Hardy grain | 1 | Low | Low | Low | Light | Weed | Barley, wheat |
| Enriching legume | 1 | Medium | Medium | None | Restores | Weed | Field beans |
| Root vegetable | 3 | Very high | Medium | Medium | Light | Weed, Thin | Carrot, turnip |
| Tuber | 2 | Medium, then shades out | Medium, high at flowering | High | Heavy | Weed, Earth up | Potato |
| Brassica | 3 | Medium | High | High | Heavy | Weed | Cabbage |
| Tender warm crop | 2 | Medium, then shades out | Medium | High | Heavy | Weed, Mulch | Maize, squash |
| Fibre | 3 | Very high | Medium | Low | Light | Weed | Flax |
| Water-loving | 2 | Low (water keeps weeds out) | Waterlogged ground | Low | Neutral | None | Wild rice |
| Perennial bush | 1 | Low once established | Medium | Medium | Neutral | Prune, Mulch | Berry bush |

Watering is a step every crop's schedule has (below), so profiles don't list it.

A profile is a default, and a crop def can override any value of it. Turnips are a root vegetable with low weed sensitivity, which is part of why they make a good first crop ([Definitions](#definitions)).

### Rotation effects: fertility and disease

Each crop's def gives a signed effect on Fertility for each season it grows on the ground, taken at harvest. A light draw is within what the ground recovers in a year, so a light crop grown again and again settles a little below the ground's starting Fertility; a heavy draw keeps falling until something restores it. Beans restore Fertility, and a fallow year restores it slowly. Tilling burns Organics off a little each year, and green manure, manure, and compost build it back, so a field worked hard with nothing returned loses both.

Planting a family again before its rest years are up builds disease, a yield factor that grows with each repeat and fades with each year the family is away. Disease shows as spotted, stunted stands. It is a consequence of rotation, with no plague system of its own.

The five soil values, disease, and crop history are kept in the ground data ([Soil](./soil.md)), with play's changes in a saved layer over the generated values, and a field reads the ground under it, blended so values vary smoothly. Merging, splitting, subtracting, and sowing part of a field leave the history where it lies, so ground that grew potatoes last year remembers it whichever field it now belongs to.

## Seeds

### What seed is

Seed is whatever a crop is planted from: grain for barley, beans for beans, seed tubers for potatoes, tiny seed for carrots, cuttings for berry bushes. It is an item counted by mass, and each crop gives a seed rate in kg/m2. Where a crop's seed is its food (grain, beans, potatoes), the seed item is the produce item itself: Barley is food and seed both, one item in one store.

Seed is stored, hauled, and moved between containers like any other item, and it belongs to no field: any field growing the crop sows from what storage holds, so a rotation moving a crop from one field to another strands nothing. Keeping enough of it for the next sowing is the player's stock management, done the way any stock is kept, with the per-container item rules, priorities, and amounts of [Storage system](../../features/storage-system.md). Farming adds nothing special for it.

Seed is food of a sort, and colonists eat it the way they choose any food. A seed item that isn't also produce (Turnip Seed, Flaxseed) is edible in its item def with low nutrition and Poor quality, so the food choice, which weighs food by quality ([Food preference](../../../technical/queries-and-chains.md#food-preference)), leaves it until better food is gone. Where seed and food are one item (grain, beans, tubers), its edible values are that item's own. Seed has no eating rule of its own: how much an eater wants it is that eater's own taste, so a colonist who loves seed, or an animal such as a chicken, may go for it first. Keeping seed safe is a matter of where it is stored.

Seed keeps for a while. Each seed item gives how many real years it keeps (scaled by the calendar ratio), and old seed sprouts less well, which shows as gaps in the rows.

### Where seed comes from

Discovery gates seed as it gates everything: colonists never go looking for plants they haven't seen, so each gathers seed from the plants they remember themselves.

- Wild plants. Gather seed is its own action, separate from harvesting a plant's food, and its own piece of knowledge (below). A wild plant gives seed only when its own phenology has it in seed, which comes as the plant ripens under the weather: wild barley once enough warmth has built up, a wild turnip only in its second year. Wild plants give little seed each.
- The colony's own plantings. A crop whose seed is its food brings its seed in with the harvest, since the grain, beans, or tubers harvested are the seed item, and a biennial leaves part of its planting in the ground to flower the next year ([Biennials kept for seed](#biennials-kept-for-seed)).
- Items found at the start. A start may scatter items around where the colony begins, or none, as its scenario sets ([Scenarios](../../features/game-start/scenarios.md)), and seed may be among them like any other item.
- Other sources: wreckage and salvage, trade and other survivors, and discoveries. Seed turns up as an item like any other, and for a crop with no wild form these are the only way to start it. Seeing the seed teaches the plant to the colonist who sees it, as any found item does ([Technology discovery](../colonists/technology-discovery.md)).

Farming needs three facts per plant, which research basics (WOR-1222) owns: how to harvest its food, how to gather its seed, and how to cultivate it. A colonist learns them by investigating a plant they have seen, and each colonist knows what they have learned themselves. The crop picker offers a crop when at least one living colonist of the colony knows how to cultivate it. A plant's wild stands are a seed source only for a colonist who knows how to gather its seed. The work on a field is known to every colonist, as blueprints are, and any colonist with the work type does it. How knowledge passes from one colonist to another is open, and research basics settles it. A colonist's knowledge grows past these facts as they grow a crop, and with it the crop's results ([Skill and tools](#skill-and-tools)).

### Seed demand

Each crop the colony cultivates has a standing seed goal, all year, and the goal is work. While the upcoming sowings of that crop (the next sowing of every field growing it, or taking it up next in its rotation) need more seed than storage holds, colonists gather it from wild sources in seed, each from those they remember and know how to gather (Harvest Wild), and from every planting in seed (Harvest Crops), and the seed goes to storage as an ordinary item. Each field's panel says what its next sowing needs and what storage holds. A crop with no wild form has nothing to gather until seed arrives from salvage, trade, other survivors, or discovery; its goal stays open. The field panel shows `no known source` while no living colonist knows of one. The goal doesn't wait for a sowing window. Wild sources seed in their own season, and seed gathered out of season waits in storage: wild barley gathered after the year's warmest days is sown when the soil warms the next year, while seed of a crop sown as the year cools, like winter wheat, goes in the same year.

### Biennials kept for seed

For biennials the schedule leaves a share of the planting in the ground to go to seed, sized by default from next year's sowing of that crop across all fields, with half as much over, and never less than one seed stand, so the crop's seed line stays alive in a year no field grows it. That share lives through the cold and flowers in its second year beside whatever the field grows next, as its own planting. The player can change the share, or turn it off where seed comes from elsewhere.

### Sowing what the seed covers

Every sow window ends at its latest-sow date, from the normals at the field: the last date at which the thermal time left before the usual killing frost covers the crop's need to ripen, with a margin (default 15%), counted at the growth speed. For a winter annual it is the last date the crop can establish before the cold stops its growth. The scheduler shows the date on the timeline, and sowing stops at it.

Prepare tills only the ground the seed will sow: the crop's seed in storage, plus the seed expected before the latest-sow date (wild sources that living colonists remember coming into seed by then, plantings ripening by then, from the normals) less a margin (default 20%), so a shortfall in what was expected doesn't leave tilled ground bare. As more seed arrives, Prepare extends. Ground the seed won't reach stays as it is until a later season's seed covers it, and the panel says so in a line: `Barley: seed covers about 45 of 120 m2`.

Sowing takes its seed from storage as any work takes an input, hauled to the field strip by strip, and where several fields sow the same crop, the higher-priority field's sowing weighs more. When seed is eaten, cooked, or used elsewhere after the ground was tilled, sowing sows what the seed in storage still covers, the tilled ground past it waits, and the panel and a one-line notification say so ([Failure and feedback](#failure-and-feedback)).

### Filling a field

A big field and a handful of seed is the normal start, and a field fills over several harvests, as fast as the seed the colony keeps allows. Whatever of the crop is in storage when the sow window opens is sown; whatever was eaten is not. How much of a harvest to keep is the player's call, made through storage like any other stock.

The numbers, for barley returning about 6 times its seed and a 1,500 m2 field needing about 26 kg of seed, one sowing a year:

| Seed at the start | Of each harvest, kept for seed | Area sown each year | Full from |
|-------------------|--------------------------------|---------------------|-----------|
| 0.2 kg | All | 11, 69, 410 m2 | Year 4 |
| 0.2 kg | Half | 11, 34, 103, 309, 926 m2 | Year 6 |
| 2 kg | All | 114, 686 m2 | Year 3 |
| 2 kg | Half | 114, 343, 1029 m2 | Year 4 |

Grain from a few hundred grams of wild seed takes four to six years to fill a field that size if the colony keeps all of each harvest for seed or half of it, and the food in the first years is small, since a colony keeping half of a 1.2 kg harvest eats a meal of the rest. Seed gathered from wild stands each year adds to these and shortens them. The table counts sowings, so where a high growth speed or a long season fits more than one sowing in a year, the field fills in fewer years. Potatoes and beans fill at much the same pace. Biennials are faster: one square metre of turnip seed heads (about 0.05 kg of seed) sows about 170 m2, so a turnip field is full from its first sowing if the colony finds wild turnips in seed, and a new generation of seed waits a year.

The field's panel shows the loop in numbers: `Seed 6 of 52 kg in storage. Sows about 12% this year`, and after the harvest: `Barley in storage covers about 40% of next year's sowing`.

## Picking what to plant

The crop picker opens from the field tool's strip, from a new field's panel, and from each entry in the scheduler. It lists each crop that at least one living colonist of the colony knows how to cultivate, and for each, its fit for this field, worked out from the field's soil and the climate normals at its location:

- Will it ripen here: in most years, about half, or rarely, from the crop's phenology run over the normals and their spread.
- Expected yield for the whole field in kg, and per m2.
- Soil and water fit: good, fair, or poor, with the reason (`Too wet in part`, `Prefers lighter soil`).
- Seed: needed for the field, in storage, and whether any living colonist knows of a source.
- Care: the care profile and its difficulty.
- When: the usual sowing and harvest windows here, and the latest-sow date, as a small bar across the year.

Crops that fit poorly are listed in orange or red with their reason; none is hidden. A plant some colonist has seen but none knows how to cultivate is listed greyed, with what's missing (`Investigate to learn how to grow it`).

## The scheduler

The scheduler is a follow-up (WOR-1234), built after the first farming implementation. Until it exists, each field runs on its crop's defaults ([Defaults](#defaults)): the crop's steps and triggers, its default rotation, and no adjustments.

The scheduler is a Dialog, opened with Schedule on a field's panel. It holds the field's rotation and every step of every entry in it.

### Rotation

A rotation is an ordered list of entries the field cycles through, repeating on its own: crops, Fallow, and Field maintenance. In a climate with seasons the entries are grouped into years, and a year can hold more than one crop where the season is long enough (barley, then turnips after it). A winter annual's entry spans the turn of the year. A rotation is one to six years long.

- Fallow rests the ground. It is tilled through the season, as fallow was ploughed, so weeds are turned under before they set seed and the weed seed bank falls; Fertility recovers slowly.
- Field maintenance is a year of work in place of a crop: pick stones (lowering Stoniness), dig deep, and spread whatever fertilizer the step names, from the field's allowed list.
- Any crop entry can end with Till in, which turns the crop under as green manure (beans and the like) and gives its Fertility and Organics to the next crop in place of food now.

A perennial field has no rotation: its schedule is one repeating year until the planting is removed.

### Steps and triggers

Each crop entry is a sequence of steps, each with a trigger:

| Step | Default trigger | Optional |
|------|-----------------|----------|
| Prepare (till) | Before the sow window opens, early enough to finish it, over the ground the seed will cover | No |
| Fertilize | Just before sowing, with fertilizer from the field's allowed list | Yes, off by default |
| Sow | The crop's sow conditions (soil temperature, frost risk, cooling, soil moisture), until the latest-sow date. Sowing prepares the seedbed and turns under any weeds on the Tilled ground | No |
| Thin, Earth up, other tending | At the stage the care profile names | Per the profile |
| Weed | Whenever weeds compete with the crop, through its critical period and after | Yes, on by default |
| Water | Whenever the ground is drier than the crop wants | Yes, on by default |
| Harvest | Each product's stage (Ripe by default), one step per product | No |
| Keep for seed | At harvest, for a biennial: its seed share left in the ground to flower the next year | Yes |
| After harvest | Till the stubble in, or leave it to the next Prepare | Yes |

Harvested produce drops at the field, and storage hauls it, as it hauls clearing's yield.

Every trigger can be changed to one of:

- When conditions hold (the default): the crop's own signals, with the thresholds adjustable (`Sow when soil reaches 8 C`).
- On a date in the year.
- Right after the previous step.
- When I say: the step waits for the player to press Go on the field.

Steps that run whenever needed (weed, water) can be turned off. A step that can't run (watering with no vessel) stays in the plan and says why.

### Predicted windows and the actual year

The scheduler draws the year ahead as it usually goes at this field, and the year itself as it actually goes.

- Predicted: each step's window comes from running the crop over the climate normals at the field's location, with the spread of a typical year round it, drawn as a band: `Sow: when soil reaches 7 C, usually days 96 to 126 of the year, latest day 156`. Frost risk is drawn as a shaded band at each end of the year.
- Actual: steps fire on the real weather of this year. As the year goes, the prediction re-runs with the weather so far and the normals for the rest, so the bars move and the dialog says so in a line: `Running warmer than usual: sowing likely 10 days early`.

The prediction is a forecast from climate, never a promise. A late frost can still come.

### Defaults

Picking a crop fills its steps with defaults for this field's climate, read from the crop's def and care profile: the sow conditions, the tending its profile calls for, weeding and watering on, fertilizing off, and for a biennial, its default seed share left in the ground.

Picking a crop for a field also fills its rotation. A light crop whose family needs no rest repeats on its own: barley, year after year. A crop whose family needs rest, or that draws Fertility down heavily, fills a suggested rotation from the crops the picker offers here, following the rules rotation runs on (a legume just before a heavy feeder, each family's rest years kept, a fallow year where nothing restores Fertility). For example, potatoes with barley and beans known become Potatoes, Barley, Field Beans; with only beans known, Potatoes, Fallow, Field Beans. Turnips with only barley known become Turnips, Barley, Fallow.

Suggest rotation, in the scheduler, fills a rotation by the same rules at any time. Every entry stays editable.

A player who never opens the scheduler has a field that works, and a player who opens it once gets a plan that repeats for the rest of the game.

### Copy and paste

Copy schedule on a field, then Paste schedule on one or more selected fields, copies the whole rotation and every step. Paste asks for one thing: which year of the rotation each field starts at, so three fields pasted with starts at years 1, 2, and 3 make a classic three-field system in two clicks.

### Warnings

A field warns before it goes wrong, in the scheduler and on its panel, one line each, in the severity colours (green, orange, red):

- `Won't ripen before frost in most years here`.
- `Seed: needs 52 kg, 6 kg in storage, no known source` (or `wild barley sets seed as it ripens`).
- `Barley: seed covers about 45 of 120 m2`.
- `Harvest needs about 360 colonist-hours, the window here is usually 18 days`: the field is bigger than its farmers.
- `Fertility falls about 8% each rotation. Add a legume or fallow year, or fertilize`. The Fertility effect of each entry is shown beside it as a signed number, with the total per rotation.
- `Potatoes 2 years running: disease risk`.
- `Relies on rain; dry spells here usually come at flowering`.
- `22 m2 too wet for Barley`.
- `Tend is off for every colonist: weeds won't be pulled`.

A falling-Fertility warning shows as soon as the plan is made, before the soil is spent.

### Climates without a killing frost

Where the normals at a field never bring the night minimum below the kill temperature of its crops in a typical year (a planet that stays warm all year, the tropics), the field has no killing frost, and the scheduler shows the rotation as a cycle of crops in place of a year: Prepare follows right after the previous harvest, each entry is sown once its ground is prepared and its sow conditions hold, and the rotation advances one entry per crop. With no killing frost, a sow window has no latest-sow date. Where wet and dry seasons set the year, the default sow trigger is the wetting of the soil.

### Layout of the dialog

- A list of the rotation's entries down the left, year by year, each with its crop, its Fertility effect, and its predicted harvest in kg. Add, remove, and reorder entries there; the picker opens from each.
- A timeline across the year on the right, the field's season phase as a band across the top ([Planet orbit and rotation](../../../technical/planet-orbit-and-rotation.md#9-seasons)), the frost-risk bands shaded at the ends, and a line for now. Each crop entry is a bar divided into its stages, with its steps and its latest-sow date as markers on it. All years of the rotation stack, so a winter annual's bar wraps visibly from one year into the next.
- Clicking a step opens its settings beside the timeline: its trigger, thresholds, and options (fertilizer and rate, a biennial's seed share).
- A foot with the totals: predicted harvest per product in kg, seed needed and in storage, work estimated against the window, Fertility per rotation, and the warnings.

The dialog takes the room its content needs and doesn't resize as entries are selected.

## Work and task ordering

A field is one work source. What it needs is clearing first, and once it is clear, on each part of its ground, the step of its schedule that ground is ready for: tilling Cleared ground the seed covers, sowing Tilled ground while the window is open, weeding where weeds compete, harvest where stands have reached a product's stage. It offers that work as strips.

### Work types

| Work type | Field work | Skill |
|-----------|------------|-------|
| Plant | Till, fertilize, sow, and till fallow | Farming |
| Tend | Weed, water, thin, earth up, mulch, prune, pick stones | Farming |
| Harvest Crops | Harvest, and gather seed from plantings in seed | Farming |
| Harvest Wild | Gather food and seed from wild plants | None |
| Clearing | The work types [Area clearing](./area-clearing.md) uses | As they say |
| Haul | Seed and fertilizer to the field, produce from it to storage | None |

Plant, Tend, and Harvest Crops are on by default for colonists whose backstory or skills lean to farming ([Work priorities](../colonists/work-priorities.md)), so a new colony has farmers without the player setting any.

### Strips

A strip is a band of the field's polygon along its row direction, about one reach wide (the width one colonist works in a pass, given by each piece of work: about 1 m for hand work), cut by the field's outline. Strips are worked out from the polygon and the ground states each time work is offered, and only over ground in the state the step needs (for tilling, Cleared; for sowing, Tilled); they are never stored.

A colonist takes a strip for one step and walks it along the rows. How far along the strip they are is kept with the ground, as a distance. The tilled shape drawn in the world is the finished strips plus the current strip up to the colonist's position, an exact vector shape following the rows, so the leading edge sits at their feet; neighbouring strips advance side by side. When a strip finishes, or its colonist stops, the ground done joins the Tilled ground (for sowing, Sown with the planting) as that exact shape, with furrows laid along the rows. A colonist who stops leaves a clean edge mid-strip, and whoever resumes carries on from it, so part-done work is never lost. Add, Subtract, Split, and Merge never lose part-done work, because the next strips are cut from the new polygon over the states the ground already holds.

Strips are what let a large field take many workers at once, and what make a half-sown field look like a sown block beside a tilled one.

### Order within a field

Each spot of ground goes through its entry's steps in order: clear, prepare, fertilize, sow, tend, harvest, with its state recording how far it has got. A strip waits only on its own ground's previous step, never on the rest of the field.

Which strip a colonist takes, when more than one step has ground waiting, is one weighted score like any other choice they make: how urgent the work is, how far off it is, and how long it has waited ([Hauling priority](../colonists/hauling-priority.md) scores hauls the same way). No step goes first by rule. A less urgent strip close by can win over a more urgent one across a large field, and work left waiting gains weight. Strips nearer the colony's storage weigh a little more, so the sown part grows as a block.

What makes field work urgent, from what weighs most to what weighs least:

- Harvest of stands that are ripe and losing mass, more the faster they lose it. A tender crop ripe at the edge of the frost window weighs most of all.
- Sowing tilled ground while the sow window is open and seed is on hand, more as the latest-sow date nears.
- Weeding a crop in its critical period.
- Preparing more ground for a window that is open or coming.
- Everything else: watering, other tending, weeding after the critical period, tilling fallow, field maintenance. A crop badly short of water weighs more than one a little dry.

The weights are tuning, in config.

### What overlaps

Clearing comes first, over the whole field. After it different parts of the ground are at different steps at once, so one colonist tills while another sows behind them. Hauling seed and fertilizer runs alongside. Gathering seed runs whenever a crop's upcoming sowings need more seed than storage holds and a source is in seed. A biennial's seed share and the next crop beside it are worked independently.

### A big field with few hands

A large field and two farmers progress as far as their hours allow, strip by strip, and every strip is useful the moment it's done. If the latest-sow date passes with tilled ground unsown, the tilled ground waits and the field says how much was sown (`Sown 1400 of 3000 m2`). If the harvest outruns the farmers, the stands not yet reached lose mass at their own crop's rate, the most urgent ones weigh most in what is harvested next, and the scheduler's labour warning has been saying so since the plan was made. Nothing deadlocks: no step waits for the whole field.

### Between fields and other work

Field work is ordinary work. Colonists pick it by their work priorities ([Work priorities](../colonists/work-priorities.md)) like anything else, and the field's priority weighs it against other fields' work of the same type. Within the Harvest Crops work type, harvest of stands losing mass weighs more as the losses mount, so a ripe field soon outweighs calmer harvest work nearer by. Urgency never lifts Harvest Crops above the player's work priorities.

### Skill and tools

How well a crop does depends on who farms it and what they know, as well as on the ground and the weather. Two things carry that, each with its own spec, and farming reads both:

- Skill. A colonist's Farming skill ([Skills](../colonists/skills.md)) sets how fast and how well they work: even sowing and good spacing (more seed comes up), thorough weeding, timely watering, clean harvesting (less left in the field). A novice's field shows it in gaps, weeds, and losses.
- Knowledge. What a colonist knows about a crop ([Technology discovery](../colonists/technology-discovery.md)) grows past the three facts above as they grow it season after season: its signals, its pests and diseases, the timing that suits this ground and climate. More knowledge means better default windows in the scheduler, earlier warnings, and higher success and growth for that crop. How what several colonists know counts toward one field is research's to settle.

The skills and knowledge specs own the curves; farming owns where they apply: germination, growth rate, losses to weeds and disease, yield, and harvest losses.

A colonist works with the best tool they have for the job: a spade or hoe to dig, a sickle to reap. A colonist with no digging tool scratches the soil with a stick or their hands, which counts as tilling, though it is slower than digging, gives a little less yield than dug ground, and lets weeds back sooner. The tools themselves are [Equipment](../colonists/equipment.md)'s; the plough and draft animals are [Technology extensions](#technology-extensions).

### Work rates

Default values, per working hour of one colonist of middling skill, in config:

| Work | Rate |
|------|------|
| Scratch the soil, no tool, worked ground | 8 m2 |
| Scratch the soil, no tool, new ground | 2 m2 |
| Dig with a spade or hoe, worked ground | 15 m2 |
| Dig with a spade or hoe, new ground | 5 m2 |
| Sow broadcast grain | 400 m2 |
| Sow in rows (for example beans, maize, roots) | 60 m2 |
| Plant potatoes | 40 m2 |
| Weed, young weeds | 30 m2 |
| Weed, grown weeds | 10 m2 |
| Spread fertilizer | 100 m2, plus hauling |
| Harvest grain, by hand | 40 m2 |
| Harvest grain, with a sickle | 125 m2 |
| Dig potatoes | 25 m2 |
| Pull roots, pick beans | 30 m2 |

### Area per colonist

A colonist fed only from fields needs about 2,000 to 4,000 m2 of mixed crops a year, fallow included, more where the soil is poor and the crops are grain, less where it's rich and the crop is potatoes, so a colony of ten farms about 2 to 4 ha. These figures are for the default planet, whose year is about 365 game days (a calendar ratio of 1), with one crop a year. They scale with the planet's year, its orbital period ([Game clock](../../features/game-clock.md)): a longer year makes the area per colonist larger by the same factor, and a shorter one smaller. A higher growth speed changes no harvest, but where it fits more crops into a year the area falls to match. A first field of 50 to 150 m2 supplements foraging: one harvest feeds one colonist for about 5 to 27 game days. This falls out of real yields per area and the food a colonist eats in the planet's year; the yields stay true, and the food side is tuned in [Needs](../colonists/needs.md).

## Terrain dependence

Where a field is matters more here than in other colony games, and the game shows it at every step.

| Input | Where it comes from | What it changes |
|-------|---------------------|-----------------|
| Climate at the location | Worldgen temperature mean and range, precipitation, latitude; the weather | Which crops ripen at all, sowing and harvest windows, frost and heat risk, rain |
| Fertility and Organics | [Soil](./soil.md) | Yield of every crop; Organics feeds Fertility back and holds water |
| Grain | [Soil](./soil.md) | Up to about 10% yield, by crop preference; how fast the ground drains; tilling effort |
| Acidity | [Soil](./soil.md) | Up to about 10% yield, by crop preference; lime and ash move it |
| Wetness and water table | [Groundwater](./groundwater.md) | Whether a crop needs watering, waterlogging, where water-loving crops can grow |
| Distance to water | Terrain polygons | Whether hand watering can reach |
| Stoniness | [Soil](./soil.md) | Tilling work, root crop yield, the stones picked |
| Biome | Worldgen | Which wild plants become weeds, which crops, if any, grow wild nearby as seed sources |
| Existing cover | The world | How much clearing and breaking ground the field needs |

The player sees it in four places: the suitability overlay and pointer readout while drawing, the crop picker's per-field fit, the field panel's soil summary, and inspection of any stand.

## Info panels and inspection

Selecting a field opens its panel:

- Name, area in m2, priority.
- What is left to clear, by kind and count (`3 trees, 12 berry bushes`), while anything is.
- Ground progress as percentages of the workable area: tilled, sown.
- Each crop in the ground: its plantings, stage, sown area of total, predicted harvest in kg with its range, and when it's likely ripe.
- Soil: Grain, Organics, Acidity, Fertility, Stoniness, wetness, weed pressure, and any family's disease, each a number, read from the ground under the field.
- Next step and progress, by area: `Weed: 120 of 400 m2`.
- Seed: what the next sowing needs, and what storage holds.
- Warnings, as in the scheduler.
- Actions: Schedule, Pick crop, Modify, Split, Merge (with another field selected; [Reshaping a placed field](#reshaping-a-placed-field)), Row direction, Priority, Pause, Remove field.

In the world, tilled ground is drawn as darker turned soil with furrows along the field's row direction, and sown ground shows seedling rows along the rows. The panel's percentages repeat what the ground already shows. Unworkable ground is marked in the overlay.

Selecting a stand shows its crop, its planting's stage and progress through it, when it was sown, its yield so far in kg, and the factors behind it as percentages: `Fertility 92%  Water 85%  Weeds 70%  Heat -8%`. A weed shows as the wild plant it is.

## Failure and feedback

Farming fails in the world before it fails in a panel. A thirsty field droops, a weedy one is visibly green between the rows, frost blackens, rot collapses, and a field nobody harvested goes brown and flat. The numbers are always there for the player who wants them, and short: a percentage, a kg, a date.

It's forgiving early. Hardy crops are low-care, losses come as shares and never wipe a field except a killing frost on a tender crop, and the scheduler warns before a plan goes wrong. A first field that does badly still gives food.

Notifications are few and one line: `Frost hit Field 2: Squash lost`, `Field 1 is ripe`, `Not enough seed to sow Field 3: 18 kg needed, 6 kg in storage`. One per event per field.

Colonists enjoy it. The first sprouts in a new field give whoever sowed it a good thought, a harvest brought in gives the farmers pride, and fresh produce at a meal is a small pleasure. Working a field on a fine day is calm work. These are moments in the world, a thought and an expression, never paragraphs of text.

## Walkthroughs

The walkthroughs use the example crops, the default planet's year of about 365 game days, and a growth speed of 1.

### A first field by the river

1. The colony lands about 73 days before the year's longest day, in temperate deciduous forest beside a river. In the first days colonists see the meadow along the bank: wild turnips, some in their second year and flowering; wild barley, still green; berry bushes.
2. A colonist investigates the wild turnip and another the wild barley. Each now knows how to harvest, gather seed from, and cultivate the plant they investigated, so the crop picker offers both, and a standing seed goal opens for each.
3. Around the longest day the flowering turnips set seed, and the colonist who knows how, on Harvest Wild, gathers about 60 g of it into storage. The barley isn't in seed yet.
4. The player opens Zones, Field, picks Turnips in the strip, and paints along the bank with a large circle brush where the overlay is green: damp, loam, high Fertility. 120 m2. The strip reads `Clears 4 berry bushes, 1 rock`, the predicted harvest `about 230 kg`, seed `0.04 kg, 0.06 kg in storage`. Turnips are brassicas and need two years' rest, so the field's rotation fills as Turnips, Barley, Fallow. The scheduler shows the turnip sow window open now and its latest-sow date, about 50 days after the longest day.
5. A colonist picks the ripe berries off the bushes in the way, then clears them; the rock is hauled to the nearest ground outside the field. Nobody has a spade, so once all of the field is clear tilling is scratching, from the end nearest camp, and sowing follows a strip behind. Watering says `Can't water: no vessel. Relies on rain and damp soil`, and the damp soil makes that fine.
6. Turnips are up within days. Nobody weeds much and it hardly matters.
7. About 60 days after the longest day the wild barley comes into seed, and the barley goal sends the colonist who knows it to gather some: about 0.8 kg goes into storage, where it waits for the soil to warm the next year.
8. About 90 days after the longest day the turnips are ripe, the farmers pull them, and 200-odd kg of Turnips are hauled from the field to storage. The default seed share stays in the ground at one end.
9. The next year the rotation moves to Barley. Prepare tills only the ground the seed covers, and the panel reads `Barley: seed covers about 45 of 120 m2`. The barley is sown when the soil reaches 4 C. Its harvest goes to storage; the colony eats half, and the Barley still in storage at the next sow window sows whichever field grows barley next.
10. Around the longest day the turnip seed share flowers beside the barley and sets seed, which is hauled to storage. The player draws a second turnip field by the first, and it sows from that seed before its latest-sow date.

### A working farm

1. The colony has grown to a dozen, with a spade, sickles, a water vessel, wood ash from the kitchen fires, and barley, beans, and potatoes in storage. The player wants grain and potatoes for the cold part of the year.
2. Three fields on the floodplain, each around 9,000 m2, drawn as rectangles with rows square to the river. The player picks Potatoes for the first, and its rotation fills as Potatoes, Barley, Field Beans. Copy schedule; paste onto the other two starting at years 2 and 3.
3. The scheduler warns: harvest of 9,000 m2 of barley needs about 72 colonist-hours with sickles, and the window is fine; the potato field's harvest needs about 360 hours and fits only with three farmers. The player turns on Harvest Crops for a third colonist.
4. Fertilize is turned on for the potato year only, with ash; the scheduler shows the gain, `+840 kg Potatoes`.
5. The year warms early: the scheduler says sowing likely 10 days early, and the barley goes in early. The beans need weeding through their first weeks; one colonist on Tend keeps up.
6. A heat wave arrives as the barley flowers. Scorched heads show in the field, and the barley comes in at 80% of its prediction; the field panel's factors show `Heat -20%`. The potatoes, earthed up and in damp ground, barely notice.
7. Over the years the fields hold their Fertility, because beans restore what the potatoes take, and no family repeats too soon. A fourth field of flax goes in on the lighter upland soil the overlay marked fair; flax needs five years' rest, so its rotation fills to six years with flax once.

### From landing to harvest

How the designer's six steps map to the systems above:

1. Land near a river: the landing brings the colony to a floodplain, the best early farmland on the map.
2. Discover local plants, investigate them, learn to harvest them and gather their seed as separate actions: the three plant facts research basics provides.
3. With seed in hand, draw a field and pick what to plant: Zones, Field, the shared drawing tools, the crop picker, the default schedule and rotation.
4. Colonists clear the whole field, then prepare it, and gather seed as needed, never waiting for all the seed: area clearing, strips, the standing seed goal, and sowing what the seed covers.
5. Crops grow: phenology driven by the weather, shown by stage art.
6. Crops get harvested: Harvest Crops, the harvest hauled to storage with the seed it holds, the schedule moves on to the next entry.

## Definitions

Every crop, family, care profile, and tending task is XML that works on its own, with an optional named Lua script for logic the XML can't express. The crops in the examples are illustrative.

The `<cultivation>` and `<states>` blocks, the `stage`, `endsStand`, `regrowDays`, and `costsLater` attributes on `<product>`, `kgMin` and `kgMax` on `<harvestable>`, the CropFamilyDef, CareProfileDef, and TendingTaskDef defs, and on items `countedBy`, `nutritionPerKg`, `<keeps>`, and `<fertilizer>` are schema this spec adds. `<generator>`, `<placement>`, and `<capabilities>` are the existing schema of [Asset definitions](../../../technical/asset-system/asset-definitions.md).

### Crop

A crop is a plant def with a cultivation block. Where the plant also grows wild, the same def places it, by its `<placement>` block, and grows it in fields, so a wild potato and a field potato are one species with one look and one phenology. A plant without a cultivation block can't be planted; one without placement never grows wild, and its seed comes only from other sources ([Where seed comes from](#where-seed-comes-from)). A wild stand yields by its `<harvestable>`, in kg per stand (`kgMin` to `kgMax`), since a plant growing wild has no stand area; it names the same item as `<cultivation><products>` at the lower wild rate. A stand in a field yields by `<products>`, in kg per m2 of field times the stand's derived area and its factors. The stand's size comes from its asset, so a def gives no stand area or row spacing.

A crop can give several products, each its own item def and its own `<product>`. Each product says when it is taken (`stage`, the growth stage it is harvested at) and whether taking it ends the stand (`endsStand`). A product that leaves the stand standing is picked again after its `regrowDays` (real days, scaled by the calendar ratio and the growth speed) while the stand stays in that stage. Each product is its own harvest job, with its own window in the schedule. Grain and straw share a stage and are taken in one pass; a tuber at Ripe ends the stand, and its stalk comes with it as plant waste, a separate item; a flower picked at Flowering leaves the plant to fruit later:

```xml
<products>
  <product item="SquashBlossoms" kgPerM2="0.05" stage="Flowering" endsStand="false" regrowDays="3" costsLater="2"/>
  <product item="Squash"         kgPerM2="2.0"  stage="Ripe"      endsStand="true"/>
</products>
```

Picking an early product can cost a later one, as picking blossoms costs fruit in a real squash patch: `costsLater` is the kg of later products lost per kg taken.

```xml
<AssetDefinitions>
  <AssetDef>
    <defName>Flora_Potato</defName>
    <label>Potato</label>
    <assetType>procedural</assetType>
    <generator>
      <scriptPath>potato.lua</scriptPath>   <!-- draws each stage and condition -->
      <params>
        <leafColor>#3E7A35</leafColor>
      </params>
    </generator>

    <!-- every state the game can draw; the generator receives stage and condition as params -->
    <states>
      <stages>Sown Sprouted Growing Flowering Ripening Ripe PastRipe Dead</stages>
      <conditions>Thirsty Waterlogged HeatScorched FrostBitten Diseased</conditions>
    </states>

    <capabilities>
      <harvestable yield="Potatoes" kgMin="0.2" kgMax="0.5" durability="20" destructive="true"/>
    </capabilities>

    <placement>
      <biome name="MontaneForest" near="Mud" distance="6">
        <spawnChance>0.01</spawnChance>
        <distribution>clumped</distribution>
      </biome>
    </placement>

    <cultivation>
      <lifeCycle>tuber</lifeCycle>
      <family>Family_Nightshade</family>
      <careProfile>Care_Tuber</careProfile>

      <!-- stand footprint and collision shape come from this asset; row pitch, stand spacing, and stand area are derived from them -->
      <layout default="rows" extraGapM="0"/>   <!-- optional extra gap; Potato's stand has no collision shape, so no aisle is added -->

      <seed item="Potatoes" kgPerM2="0.2"/>
      <products>
        <!-- stage: when it is taken; endsStand: whether taking it ends the stand -->
        <product item="Potatoes" kgPerM2="1.2" stage="Ripe" endsStand="true"/>
      </products>

      <environment>
        <soil grainMinMm="0.03" grainMaxMm="1" acidityMin="5.0" acidityMax="6.5"/>   <!-- Loam and Sandy; outside either range costs up to 10% -->
        <wetness min="0.3" best="0.5" max="0.65"/>   <!-- 0 dry to 1 saturated -->
        <standingWater maxDepthM="0"/>
      </environment>

      <phenology baseC="7" ceilingC="30">
        <sow soilAtLeastC="7" frostRiskBelow="0.1"/>
        <stage name="Sprouted"  degreeDays="150"/>
        <stage name="Growing"   degreeDays="300"/>
        <stage name="Flowering" degreeDays="200"/>
        <stage name="Ripening"  degreeDays="250"/>
        <stage name="Ripe"/>
      </phenology>

      <frost>
        <stage name="Sown"    damageC="-3" killC="-6"/>   <!-- seed tubers under soil -->
        <stage name="Growing" damageC="-1" killC="-2"/>
      </frost>
      <heat stage="Ripening" maxAboveC="29" yieldLossPerDegreeDay="0.002"/>

      <water stage="Flowering" needMmPerDay="5"/>
      <afterRipe holdsDays="30" loss="rot" lossPerDay="0.02" wetMultiplier="3" ruinedBelowSoilC="-1"/>
      <soilEffect fertility="-0.05"/>   <!-- per harvest, on the 0 to 1 scale -->
    </cultivation>
  </AssetDef>
</AssetDefinitions>
```

Temperatures are in degrees C, wetness is [Groundwater](./groundwater.md)'s scale, and days are real days, scaled by the calendar ratio (and by the [growth speed](#growth-speed) for vernalization and regrowth). A winter annual adds vernalization and day length, and may name a Lua script for anything the XML can't say:

```xml
<phenology baseC="0" ceilingC="30">
  <sow afterWarmestPoint="true" soilBetweenC="5,15"/>
  <stage name="Sprouted"  degreeDays="150"/>
  <stage name="Tillering" degreeDays="300"/>
  <vernalize days="45" betweenC="0,8"/>
  <dormantBelowC>3</dormantBelowC>
  <stage name="Growing"   degreeDays="700"/>
  <stage name="Flowering" degreeDays="150" dayLengthAtLeastH="13"/>
  <stage name="Ripening"  degreeDays="600"/>
  <stage name="Ripe"/>
  <script>Phenology_WinterCereal</script>   <!-- optional -->
</phenology>
```

A biennial's second year is its seed year. A crop overrides any value of its care profile by giving the same element in its cultivation block; turnips lower the root vegetable profile's weed sensitivity:

```xml
<cultivation>
  <lifeCycle>biennial</lifeCycle>
  <family>Family_Brassica</family>
  <careProfile>Care_RootVegetable</careProfile>
  <weeds sensitivity="0.3"/>   <!-- the profile's is 0.9 -->
  ...
  <seedYear>
    <vernalize days="40" betweenC="0,8"/>
    <stage name="Bolting"   degreeDays="300"/>
    <stage name="Seed head" degreeDays="600"/>
    <products>
      <product item="TurnipSeed" kgPerM2="0.05" stage="Seed head" endsStand="true"/>
    </products>
  </seedYear>
</cultivation>
```

### Family

```xml
<CropFamilyDefs>
  <CropFamilyDef>
    <defName>Family_Nightshade</defName>
    <label>Nightshades</label>
    <restYears>2</restYears>
    <diseaseYieldLossPerRepeat>0.15</diseaseYieldLossPerRepeat>
  </CropFamilyDef>
</CropFamilyDefs>
```

### Care profile

```xml
<CareProfileDefs>
  <CareProfileDef>
    <defName>Care_Tuber</defName>
    <label>Tuber</label>
    <difficulty>2</difficulty>

    <weeds sensitivity="0.5" criticalUntil="0.35" shadesOutFrom="0.4"/>
    <water need="medium" stressSensitivity="0.7" sensitiveStage="Flowering"/>
    <waterlogging tolerance="0.3"/>
    <fertilizerResponse>0.7</fertilizerResponse>
    <stones percentForMaxLoss="60" yieldLossAtMax="0.15"/>

    <tending>
      <task def="Tend_Weed"/>
      <task def="Tend_EarthUp" atStage="Growing"/>
    </tending>
  </CareProfileDef>
</CareProfileDefs>
```

### Tending task

```xml
<TendingTaskDefs>
  <TendingTaskDef>
    <defName>Tend_EarthUp</defName>
    <label>Earth up</label>
    <workType>Tend</workType>
    <m2PerHour>20</m2PerHour>
    <reachM>1.5</reachM>
    <effect yield="0.10" frostProtectionC="1"/>
    <ifSkipped yield="-0.10"/>
  </TendingTaskDef>
</TendingTaskDefs>
```

### Produce, seed, and fertilizer items

Produce and seed are items counted by mass. Food value is per kg, and `quality` is the edible capability's number from 0 to 100, shown as a tier from Terrible to Excellent ([Quality](./entity-capabilities.md#quality)), which the food choice weighs. A seed item that is also produce (Potatoes) is one def; a seed item of its own (Turnip Seed) is edible like any food, with low nutrition and Poor quality. A fertilizer's `germs` and `smell` are the load and strength it carries (0 to 1) when spread or stored; `composts` names what it becomes after `days` in a compost bin, and the values it ends at. `allowedByDefault="false"` keeps it off a new field's allowed list.

```xml
<AssetDef>
  <defName>Potatoes</defName>
  <label>Potatoes</label>
  <category>Food</category>
  <item countedBy="mass">
    <edible nutritionPerKg="0.8" quality="50" spoilable="true"/>
    <keeps days="120"/>
  </item>
</AssetDef>

<AssetDef>
  <defName>TurnipSeed</defName>
  <label>Turnip Seed</label>
  <item countedBy="mass">
    <edible nutritionPerKg="0.2" quality="25"/>
    <keeps days="1500"/>   <!-- real days, scaled; old seed sprouts less well -->
  </item>
</AssetDef>

<AssetDef>
  <defName>WoodAsh</defName>
  <label>Wood Ash</label>
  <item countedBy="mass">
    <fertilizer fertilityPerKgPerM2="0.4" acidityPerKgPerM2="0.3" germs="0" smell="0"/>
  </item>
</AssetDef>

<AssetDef>
  <defName>Misc_BioPile</defName>
  <label>Bio Pile</label>
  <item countedBy="mass">
    <fertilizer fertilityPerKgPerM2="0.5" organicsPerKgPerM2="0.2" germs="0.8" smell="0.7"
                allowedByDefault="false"/>
    <composts into="Compost" days="120" germsAfter="0.02" smellAfter="0.1"/>
  </item>
</AssetDef>

<AssetDef>
  <defName>Compost</defName>
  <label>Compost</label>
  <item countedBy="mass">
    <fertilizer fertilityPerKgPerM2="0.3" organicsPerKgPerM2="0.2" germs="0.02" smell="0.1"/>
  </item>
</AssetDef>
```

## Technology extensions

Technology adds to farming at set points. Each is designed here as far as where it attaches.

- Fertilizers: manure, Bio Pile, compost, plant waste, bone meal, ash, and lime are fertilizer items, made by crafting, kept animals, and the colony's own waste. The Fertilize step takes any on the field's allowed list, and each gives its effect on the soil values it moves (Fertility, Organics, Acidity) and the germs and smell it carries.
- Irrigation: channels from a river and wells raise the wetness of the ground they serve, as rain does ([Groundwater](./groundwater.md)), and pumped water carries it further. A field they serve needs no Water step.
- Tools and traction: the plough, draft animals, and a seed drill are faster Prepare and Sow rates and deeper tillage than digging, chosen by the best-tool rule.
- Trellises and espalier: layouts. Grapes and climbing beans grow on trellises, and fruit trees are trained flat against a wall or wire. Orchards of free-standing fruit trees are perennial fields of trees.
- Season extension: cold frames and greenhouses warm the ground they cover, which raises its soil temperature, lowers its frost risk, and so widens every window.
- Animals and pests: grazing and trampling, birds at the seed, and fences to keep them out.
- Seed selection: seed saved from the best stands carries a little of their yield, so a colony's own line of a crop slowly suits its planet.
- Threshing and winnowing: grain harvested as sheaves and processed at a threshing floor, a work step between the field and the store.

## Related documents

- [Drawing system](./drawing-system.md): the shared Rectangle, Freeform, and Paint tools fields are drawn with.
- [Area clearing](./area-clearing.md): the shared clear-area behaviour and the parameters a field sets.
- [Wild plant spread](./wild-plant-spread.md): weeds, volunteers, and regrowth on cleared and removed ground.
- [Building and construction](./building-construction.md): foundations, the other main user of area clearing.
- [Soil](./soil.md): Grain, Organics, Acidity, Fertility, Stoniness, and the ground's history.
- [Weather](./weather.md): daily temperature, soil temperature, rain, frost, and heat waves at a place and date.
- [Groundwater](./groundwater.md): the wetness scale, water table, and waterlogging, at field margins too.
- [Season system](../../features/season-system.md): the calendar, climate normals, and day length.
- [Planet parameters](../../features/world-generation/planet-parameters.md): the orbital period that sets the year length.
- [Wetness](./wetness.md): rain and drying.
- [Technology discovery](../colonists/technology-discovery.md): how colonists learn what plants are.
- [Memory](../colonists/memory.md): what colonists know about fields and wild seed sources.
- [Work priorities](../colonists/work-priorities.md): Plant, Tend, Harvest Crops, Harvest Wild.
- [Skills](../colonists/skills.md): the Farming skill.
- [Equipment](../colonists/equipment.md): farming tools and water vessels.
- [Task registry](../colonists/task-registry.md) and [Task chains](../colonists/task-chains.md): goals and the chains that serve them.
- [Tree variety](../../../technical/asset-system/tree-variety.md): plant age and the slow plant tick.
- [Storage system](../../features/storage-system.md): produce by mass, and the item rules seed is kept by like any other item.
- [Crafting](./crafting.md): recipes that use produce, and fertilizers.
- [Needs](../colonists/needs.md): food.
- [In-game screen](../../ui/screens/in-game.md): the Zones menu.

## Addendum: decisions

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. The owner's words are dated 2026-11-30 unless an entry gives another date.

- Paint as a third drawing tool beside Rectangle and Freeform, shared with other systems: "the user should be able to paint a field in with a small variety of brush sizes. circle, square with size adjustments. we may use these paint tools elsewhere (dumping zones, maybe paths in the future)."
- Fields clear like foundations, with one shared behaviour: "this should be a shared behavior in code, not duplicated and made generic for other systems to use".
- Pacing like Farthest Frontier, not RimWorld: "farms are large, take time, and require care (at least in the advanced stage)".
- A stand per entity, yields by mass: "a single plant isn't a single plant in reality. a potato plant can represent a few of them". Produce is counted by mass.
- Layout is configurable with defaults by crop, and fields have a row direction: "when setting the farming area, there should be a 'direction' for rows if they exist for the crop later, maybe show in a faint overlay". Trellises and espalier are tech-unlocked.
- Pacing bound to the planet and the plant: "the environment sets the seeding/growing conditions (and harvesting to some extent). we want to follow real world plant behavior here." The scheduler predicts from the planet's climate; the weather triggers.
- The minimal viable farm is clear, plant, harvest; hand-scratched soil counts as tilling; weeding and fertilizer matter at scale.
- Weeds are real wild plants that spread into tilled ground.
- The scheduler is per field, a multi-year rotation, copy and paste between fields, optional fertilization, fallow years allowed.
- Planting never waits on all the seed: prep, enough seed for a first planting, plant, gather more, plant, until the field is full.
- Placing a field moves all existing things on it out of the way.

Calls made in review, 2026-11-30:

- Clearing is one behaviour, [Area clearing](./area-clearing.md), with parameters per user. Fields clear everything, wild plants of their own crop included; adopting wild stands is dropped.
- Weeds, volunteers, and regrowth on removed fields are [Wild plant spread](./wild-plant-spread.md), with no farming spawner. Play's changes to wild flora persist, regenerated flora is not placed into saved fields or foundations, and weeds are capped per m2 by species.
- Seed demand is a standing goal per crop, all year. Prepare tills only what the seed will cover. Each sow window ends at a latest-sow date from the normals. The reserve is per crop and colony-wide. A filling field has Grow for (Seed and food by default, half eaten; or Seed first). Grain from grams takes several years to fill a field.
- Picking a crop with a family rest or a heavy draw fills a suggested rotation; a light crop may repeat. Fallow is tilled.
- The calendar ratio stays. Weather spells run on the same year clock; heat reads the daily maximum, thermal time the daily mean; sow triggers read a lagged soil temperature. The year length is the planet's.
- Temperatures in defs are degrees C.
- A field is one work source; strips are derived bands, never stored, and progress lives on the ground. Harvest urgency acts only within Harvest Crops. A colonist uses their best tool. Knowledge is the colony's. Plant, Tend, and Harvest Crops are on by default for some colonists.
- Development is held per planting with per-stand modifiers; crops update daily with a frost check; stands and weeds aren't obstacles; memory holds fields and plantings.
- The five soil values, disease, and crop history live in the ground data and stay with the ground when fields change. The suitability overlay is drawn as vector shapes with soft edges built from it. Owner, 2026-11-30: "I said that the game is vector. meaning the game to the player" and "the data structure still exists in tiles."
- Without a killing frost in the normals, Prepare follows right after the previous harvest.
- The wild-gathered care profile is dropped. Wild forms of the crops are required content, and the landing biome has a wild grain and a wild root and legume.
- A removed field's annuals finish their cycle and die back; its perennials stay as wild plants.
- 2026-11-30: soil is five physical values (Grain, Organics, Acidity, Fertility, Stoniness), with no named nutrients and no depth. Owner: "I like the idea of sticking to physical properties as a know limit of our game."
- 2026-11-30: the system is Soil (not "soil fertility"), and its fast value is Fertility (was Richness). Fertility means the one value; the five together are the soil.
- 2026-11-30: cleared ground may not stay clear: plant spread, an item a colonist drops, and a mover wandering in can all arrive after a clear. Owner: "all systems need to account for the fact". Refined: "note that clear area is a temporary work order that can be completed. once completed it no longer exists as a task. its not a long running thing". So a clear order is issued for a region and ends when it is clear, and no system assumes ground is still clear. Each checks the ground when it acts (build work before and during a stretch, tilling and sowing before working a strip, a path's upkeep, dumping) and issues a new clear order for what arrived, or handles it itself (tending takes a weed in a sown field); a mover in the way is asked to step out then.
- 2026-11-30: two concepts, kept distinct. Owner: "there may be a seperate thing, a concept of a 'keep clear area' that is indeed a manually drawn persistent thing. but thats not what a clear order is. however a zone like a dumping zone or a farm field, inherits the behavior of this 'keep clear area' so that if something is dropped there, and order to clear the item (not the whole zone) is issues." A clear order is a temporary work order over a region, done when it is clear. A keep-clear area is persistent, and anything arriving in it gets a clear order for that one thing; fields, dumping zones, and paths are keep-clear areas with their own arrival rules, and foundations are not (build work checks its footprint when it acts).
- 2026-11-30: a foundation blueprint is a keep-clear area until it is built. Owner: "I guess a foundation blueprint would also inherit the keep clear area behavior." An item set down or a plant spreading into the footprint gets a clear order for that one thing; movers follow the wall rule, so a player's colonist is waited on and any other mover is stepped out. Once built, the floor is the barrier and the keep-clear behavior ends.
- 2026-11-30: a field is one keep-clear area for its whole life; tilled and sown are states of its ground, and its arrival rules follow the state. Owner: "tilling and sowing aren't AREAS at all. they're states of a farm plot".
- 2026-11-30: tilled and sown ground is shown in the world, not as a percentage alone: darker turned soil with furrows along the rows, then seedling rows; the panel repeats the percentage. Work runs in strips about a reach wide (about 1 m) along the row direction. A colonist takes a strip and the job carries the distance walked, so the drawn tilled shape is finished strips plus the current one up to their feet, as an exact vector shape; a finished strip is written to the tile data as Tilled (Sown with the planting for sowing), after which the shape is the tiles clipped to the field outline with furrows over the tile steps. A stopped colonist leaves a clean mid-strip edge and the next picks up at the saved distance.
- 2026-11-30: a crop's visual stages and conditions are declared in its asset (XML `<states>`, drawn by its Lua generator or SVG variants) and previewed in the Asset Manager as a stage by condition grid. Owner: "we'll need to manage these states in the asset manager", "and by that I mean in LUA/XML".
- 2026-11-30: whether a stand or weed blocks movement, and how wide rows are, come from the asset. Owner: "depends on the asset. a 'stand' is a single asset (like a berry bush) and assets can have their own collision mesh. the crop field rows must know how wide the asset is and adjust, the rows are not a fixed size."
- 2026-11-30: a new field also never overlaps a foundation, and placed items in a cleared region are uninstalled and moved out like any other item. Owner: "or foundation. placed items such as workbenches. would get cleared in the clear area behavior like any other (uninstalled and moved)".
- 2026-11-30: reshaping a placed field (Add, Subtract, Split, Merge from its panel) stays in the spec as behavior, and its build order is tracked on the board. Owner: "later. thats a followup", then "can still be in the spec, just noted as a followup", then "the spec should be the behavior needed, we just want to make sure when we make tickets its noted as a followup".
- 2026-11-30: groundcover and weeds are one set of plants in two places. A field's Cleared ground keeps its groundcover, tilling turns it under, and groundcover growing back on Tilled or Sown ground is a weed. Owner: "yes. note the relation between 'groundcover' and 'weeds' here".
- 2026-11-30: the named crops are examples. Owner: "note that the exact crops may differ. I may add in a whole bunch of alien totally made up crops that loosely resemble real world things. I'll need to think of the gameplay narrative here. treat all actual crops/assets as examples for now. we'll build as is, but I don't want the spec reading like this is our final list." The design rests on the categories (life cycle, care profile, family, soil needs, climate and water needs, layout, seed habit); the wild-form requirement is a grain-like and a root or legume-like plantable crop per landing biome.
- 2026-11-30: a crop need not grow wild; some seed comes only from salvage, trade, other survivors, or discovery. Owner: "this is not true. certain seeds may only be available from other means."
- 2026-11-30: seed carried from the crashed ship, of crops the world doesn't grow, is irreplaceable and precious, and keeping it alive is gameplay. Owner: "colonists may have come with some seeds that did not exist on the world. these would obviously be extremely precious and it would be a huge loss to the colony if they were lost or planted then the crop failed. this is a gameplay element".
- 2026-11-30: fertilizing covers organic matter in general, human waste included. Owner: "bio-mass should be generalized beyond manure here. you should have the option to spread human poo on things. when we get germs in play later ... you might not want to do that. or smell ... yuck."
- 2026-11-30: the game never tells the player that ship's seed is rare or irreplaceable; it shows and behaves like any seed and the player deduces its worth. Owner: "nope. the player won't know this." and "no, won't even say that its rare. the player must deduce this."
- 2026-11-30: items from the ship carry no origin; they are ordinary items. Owner: "do other things have an origin? things from the ship are just things. could be literally any item. they're not special."
- 2026-11-30: there is no ship's seed. A start may scatter items or none, and seed among them is an ordinary item; the Ship's seed section is removed. Owner: "there is no thing as a "ships seed". we may even have a gameplay mode with no ship. at the first second of gameplay, there may be some things scattered about, or maybe not. some of these things might be a package of seeds. nothing special about it."
- 2026-11-30: a crop's seed may or may not occur on the world; nothing more is designed around it. Owner: "the point is that there may or may not be seeds that occur on the world. thats it."
- 2026-11-30: crop success, growth rate, and yield relate to the farmers' skill and the colony's knowledge of the crop; skill and knowledge are their own specs. Owner: "we'll need to expand this with skill and knowledge. which are their own specs. but we'll need to note that crop success, growth rate, etc are somehow related."
- 2026-11-30: there is no seed reserve; the reserve and the Grow for setting are removed. Seed is an ordinary item, stored and hauled like any other, and keeping enough for sowing is the player's stock management through storage. Owner: "there is no seed reserve. seeds are just an asset, an item. they get stored and moved around like any other. they're not a special thing." The starving colonist's eat-seed-last rule becomes ordinary food data: a seed item is edible with low nutrition and Poor quality, and the food choice leaves it until better food is gone. Owner: "this should just naturally be part of the food priority system. seeds are low calorie and undesirable, but edible."
- 2026-11-30: how much an eater wants seed is the eater's own taste, a colonist or an animal; keeping seed safe is where it is stored. Owner: "who knows, maybe some colonist will LOVE eating seeds. Or maybe a chicken. Better keep the seeds stored in a place where a chicken can't get to them".
- 2026-11-30: the scheduler is a follow-up ticket (WOR-1234), outside the first implementation; the spec says so at the top of the scheduler section. Owner: "note in the spec that the crop scheduler is a followup ticket. not part of the initial implementation."
- 2026-11-30: a crop gives one or more products, each its own item def, each saying when it is taken and whether taking it ends the stand. Owner, asked about a plant that produces "a Flower and a Fruit? Or a tuber and a stalk?": "add".
- 2026-11-30: the colonists' own waste is the existing Bio Pile item, used as a fertilizer; no separate night soil item. Owner: "what is NightSoil? you mean bio mass? don't colonists poop already?"
- 2026-11-30: a field is valid or refused, never trimmed, and takes a foundation's placement rules, so no water of any depth is in a field and water-loving crops grow on the waterlogged margin. Owner: "A pond cannot be in a farm. A shape must be valid. Same placement rules as a foundation."

Decisions of 2026-12-27. Where an entry above says otherwise, these are later:

- 2026-12-27: the first build is one field and one stand-in plant, Crop One, through the whole loop, from wild seed to sowing again from its own harvest. The owner chose the build order: drawing and clearing; ground that remembers its state, and strip work; air temperature by place and date; the crop. Then, each added to the working farm: the rest of weather, soil, groundwater, wild plant spread, research ([The first build](#the-first-build)).
- 2026-12-27: one growth speed constant multiplies every crop's development, and is 3 while farming is being tested. Owner: "Let's make crops a bit quick just for testing. Might be nice to have a single acceleration constant."
- 2026-12-27: choices are one weighted score (urgency, distance, waiting time), never hard order rules, so the list of urgencies within a field says what weighs more and is no sequence. A spot of ground still goes through its steps in order.
- 2026-12-27: corrections. The examples use the default planet's year of about 365 game days in place of 60. Knowledge is each colonist's own, by the owner's ruling of 2026-12-23 that colonists don't share it colony-wide, in place of "Knowledge is the colony's" above. The game has no named seasons. A stand is a single asset, and how it is stored is left to the technical design.
- 2026-12-27: calls made by the design, not the owner, who left them to it ("Use your best judgement to move forward based on the other tools and systems we've built so far"): the panel counts what is left to clear, since trunks cover too little ground for a share of area to say anything; a placed field always shows its outline and a faint fill, as an unbuilt foundation does, and its row lines while it is selected or a field is being drawn; a field may be drawn over an installed item, as a foundation may, and the item stays until uninstalling is built (WOR-1231, uninstall a placed item back into its packaged form). How large farms get is settled after the first farm has been played.
- 2026-12-27: tilled and sown ground is kept as the exact shapes that were worked, in place of being written to the tile data at the ground's points, since a strip is only about as wide as the points are apart. The soil values and the ground's history stay in the tile data. The design's call: asked whether to change it, the owner answered "Up to you".
- 2026-12-27: calls made by the design for the first build, on the owner's "Use your best judgement": clicking a crop selects its field, and single stands can be selected once they carry something of their own; wild plants bear grain all year, until plants change over the year; and a field with no crop chosen is cleared, then waits for the choice before it is tilled.

Decision of 2027-01-01. Where an entry above says otherwise, this is later:

- 2027-01-01: nothing on a field is tilled or sown until the whole field is clear, in place of tilling the clear ground while trees still stand elsewhere. This is a fixed order, unlike the choices weighed by score above. Owner, on a picture of a field sown between its trees: "Shouldn't be able to plant while the field isn't clear", and, asked whether tilling should wait too: "Yes, wait for the whole field to be cleared".
