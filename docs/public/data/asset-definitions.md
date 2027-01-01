# Asset definitions

## Summary

An asset definition (AssetDef) describes one thing that exists in the world: a plant, a rock, an item a colonist carries, a ground surface, a placed station. It names the asset, says how its shape is made (an SVG file, a Lua generator, upright parts, or a skeleton), and adds optional rendering, capability, collision, and placement settings.

## Where the files live

- Folders under `assets/world/`, for example `assets/world/flora/BerryBush/` and `assets/world/misc/Berry/`. One folder per asset, holding its XML file and the SVG or Lua files it names. The XML file has the folder's name.
- Paths inside a definition resolve relative to the XML file's folder. A script path starting with `@shared/` resolves against the shared scripts folder.
- The root element is `<AssetDefinitions>`, holding any number of `<AssetDef>` elements.
- Every field below is a child element of `<AssetDef>` unless a table says otherwise. Elements not listed here are not read.

## Elements

### defName

Unique internal name. An AssetDef with an empty or missing defName is skipped.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | string | - | - | - | yes | The name other definitions refer to. |

### label

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | string | - | defName | - | no | Display name. |

### noun

What the player calls one of the thing and several, lowercase, where a count reads them: the order tools' `Chop 5 trees`. Things of different defs that share a noun count together, so it is the common word (`tree`), not the label. A plant that gives food is the exception: its noun is its own name (`berry bush`), so a count of what a field will clear says what food goes with it.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| one | string | - | - | - | for a harvestable | The noun for one (`tree`). |
| other | string | - | - | - | for a harvestable | The noun for any other count (`trees`). |

The game's config load fails a harvestable without both.

### assetType

How the shape is made.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | enum | - | procedural | simple, procedural, parts, figure, garment | no | One of the types below. Any other text, or no element, reads as procedural. |

| Type | Shape | Reference |
|---|---|---|
| simple | SVG files. | `svgPath`, below |
| procedural | A Lua generator. | `generator`, below |
| parts | A placed item built from upright parts. | [Parts elements](#parts-elements) |
| figure | A creature drawn from a skeleton: joints in metres, posed by clips, wrapped in lofted body parts, and dressed in garments. The colonist is one. | [Figures](figures.md) |
| garment | One thing a figure wears: cloth drawn on the parts of the body, and solid parts on its bones. | [Garments](garments.md) |

### role

Which render and placement pipeline the asset uses.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | enum | - | WorldObject | WorldObject, Groundcover, Ground | no | Groundcover is dense instanced cover such as grass. Ground is the repeating tile art of one land surface and is never placed in the world. |

### generator

Lua generator settings for a procedural asset.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | - | - | Child element `<name>`: generator name. |
| scriptPath | path | - | - | - | - | Child element `<scriptPath>`: the Lua file. A run of it stops with a script error past 500,000,000 Lua instructions, 64 MiB of memory held or 1 GiB allocated in all, 1 MiB in one string, or 5,000,000 vertices. The game's heaviest take about a tenth of the instructions and of the vertices. |
| params | element list | - | - | - | - | Child element `<params>`: every child element becomes a named string parameter passed to the script. Names belong to the script, but for `color`: an item's script is given the [`<item>`'s `<color>`](#item) as it, and a `<color>` here as well is a load error. |

### svgPath

Source SVG for a simple asset. Repeatable; each element adds one file.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | path | - | - | - | - | SVG file, relative to the XML file. |

### motion

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | path | - | - | - | no | Animation clips file (root element `<Motion>`): the walk, work, and sleep clips of a creature drawn from named SVG parts. Format: `docs/technical/vector-graphics/creature-motion.md`. A figure does not use one; its clips are in its own clips file ([Figures](figures.md#clips-file)). |

### worldHeight

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | number | metres | 1.0 | - | no | - |

### randomRotation

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | number | degrees | 0 | - | no | Largest random rotation applied at placement. 0 is upright. |

### variantCount

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | integer | - | 1 (8 for Ground) | - | no | Number of generated variants. A simple Ground asset takes the count of its svgPath elements. Not allowed together with ageClasses. |

### rendering

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| complexity | enum | - | simple | simple, complex | no | Child element `<complexity>`. |

### animation

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| type | enum | - | - | parametric, bezier | - | Child element `<type>`. |
| windResponse | number | - | 0.3 | - | no | Child element `<windResponse>`. |
| swayFrequency | range | - | 0.5,1.0 | - | no | Child element `<swayFrequency>`: `min,max` or one number. |

### category

Item category, used for storage matching.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | enum | - | unset | RawMaterial, Food, Tool, Furniture, Clothing, Waste | no | Any other text logs a warning and leaves the category unset. |

### handsRequired

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | integer | - | 1 | - | no | - |

### toolType

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | string | - | empty | - | no | - |

### item

Properties of the asset when it is carried or stored.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| stackSize | integer | - | 1 | - | no | Child element `<stackSize>`: most units in one stack. 1 makes each unit its own thing: it never shares a stack, and it keeps its own material and owner wherever it goes. A tool or a garment must be 1. A construction material and furniture must not. |
| mass | number | kilograms | 1.0 | - | no | Child element `<mass>`: mass of one unit. |
| color | color | - | none | `#RRGGBB`, with a `name` | no | Child element `<color name="Straw">#C8BB93</color>`: the colour of what is made from it, and what that colour is called. A [garment's material](garments.md#what-it-is-made-of) needs one. A script that draws the item gets it as its `color` parameter; an SVG file is drawn to match by hand. Any other text, or a `name` that is missing or blank, is a load error. |
| effect | element | - | - | - | no | Child elements `<effect name="warmth" factor="1.3"/>`: how many times as much of a [garment's effect](garments.md#effect) it has when it is made of this. `factor` is 0 or more; an effect not named here is unchanged. Without a name or a factor, or with a name another has, it is a load error. |
| edible | element | - | - | - | no | Child element `<edible>`, with the attributes listed under capabilities. |

### capabilities

What colonists can do with the asset. Each capability is a child element; one asset can have several.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| edible | element | - | - | - | no | Attributes: nutrition (number, default 0.3), quality, spoilable (bool, default false). |
| drinkable | element | - | - | - | no | Attribute: quality. |
| sleepable | element | - | - | - | no | Attributes: quality, recoveryMultiplier (number, default 1.0). |
| toilet | element | - | - | - | no | Attribute: hygieneBonus (bool, default false). |
| waste | element | - | - | - | no | Marker, no attributes. |
| carryable | element | - | - | - | no | Attribute: quantity (integer, default 1). |
| harvestable | element | - | - | - | no | Attributes below. |
| craftable | element | - | - | - | no | Marker, no attributes. |
| storage | element | - | - | - | no | Child elements below. |
| washable | element | - | - | - | no | Marker, no attributes. |
| sittable | element | - | - | - | no | Attribute: comfort (number from 0 to 100, default 50), read as a quality is. |
| huntable | element | - | - | - | no | On a creature. Attributes below. |

The quality attribute is a number from 0 to 100, 50 when left out; the player sees it as a tier (Terrible, Poor, Normal, Good, Excellent; thresholds in [entity-capabilities.md](../../design/game-systems/world/entity-capabilities.md#quality)). Anything else is an error and the capability is dropped.

#### storage

A storage container. Its rules start as every item in the categories it lists, and the player changes them only within those categories.

| Element | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| capacity | integer | stacks | 50 | - | no | How many stacks it holds. |
| acceptedCategories | element | - | every category | - | no | The item categories it holds, one `<category>` child for each. Waste needs no listing: every storage holds it, and starts with it unticked. A storage with no `<acceptedCategories>` holds every category. When the element is there it has at least one `<category>` and no other child, and a storage has at most one of it. |
| category | string | - | - | RawMaterial, Food, Tool, Furniture, Clothing, Waste | yes | Child of `<acceptedCategories>`: one item category the container holds. |

`<storage>` takes no other child element.

#### harvestable

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| order | string | - | - | an id in `config/orders/marks.xml`: chop, harvest, mine, dig | yes | The kind of mark the player puts on it, and so the work row its cut falls under. The game's config load fails one that leaves it out or names no mark kind taking harvestables. See [Marks](marks.md). |
| yield | string | - | - | - | unless `becomes` is set | defName of the item produced. With neither it nor `becomes` the capability is skipped. |
| becomes | string | - | empty | an asset's defName | no | What stands in its place, turned as it was, once it is worked down. This makes the asset the site of the one it names: the player places that one and its site goes down instead, already ordered, and goes again if the order is cancelled. Give it `destructive` true and no resource pool. The game's config load fails one naming no asset. |
| amountMin | integer | - | 1 | - | no | 0 without a `yield`. |
| amountMax | integer | - | 3 | - | no | 0 without a `yield`. |
| durability | number | work units | 40 | - | no | - |
| destructive | bool | - | true | - | no | - |
| regrowthTime | number | seconds | 0 | - | no | - |
| totalResourceMin | integer | - | 0 | - | no | - |
| totalResourceMax | integer | - | 0 | - | no | - |
| requiresTool | string | - | empty | - | no | - |

#### huntable

A creature the player can mark to hunt (the `hunt` kind in [Marks](marks.md)). The hunt kills it and leaves its yield where it fell, for storage to haul.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| yield | string | - | - | an item's defName | yes | What the hunt leaves, one of it. Without it the capability is skipped; the game's config load fails one naming no item. |
| durability | number | work units | 40 | - | no | The hunt's work, done at the hunter's Hunting skill rate as a harvest's cut is at Harvesting. |

A work unit is what an untrained worker does in a sixth of a game minute: 10 units a game minute at skill 0, 26 at skill 20 (8% more a level). A durability of 200 is 20 game minutes for an untrained hunter. The `durability` of a harvestable is in the same units.

### collision

Physical footprint for navigation: a `<rect>` or a `<polygon>`. The rect wins when both are present. A parts def has no `<collision>`; its collider comes from its parts.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| rect | element | metres | - | - | - | Attributes minX, minY, maxX, maxY (number, default 0). Needs maxX > minX and maxY > minY. |
| polygon | element | metres | - | - | - | Child `<point x="" y="">` elements (number, default 0), at least 3. |

### placement

Where and how the asset appears in the world. Ground assets have no placement.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| biome | element list | - | - | - | - | One `<biome>` per biome. |
| groups | element | - | - | - | no | `<group>` children: names this asset belongs to. An empty group is skipped. A garment's [`materialGroup`](garments.md#what-it-is-made-of) is one of these: what it can be made of is every item in the group with a `<color>` in its `<item>`. Whatever else is in the group shares it for placement alone; an item with no `<color>` there is a warning, and a group no item of which has one is an error on the garment. |
| relationships | element | - | - | - | no | `<affinity>`, `<avoids>`, and `<requires>` children. |
| scale | element | - | - | - | no | Attributes min and max. |
| samplePitch | number | metres | - | 1, 2, 4 | no | How far apart the spots placement tries are: one in each cell about this wide. Any other text drops the element. |
| crownSpacing | number | - | - | above 0, at most 2 | no | Any other text drops the element. |

#### biome

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | - | yes | Biome name. A biome with no name is skipped. |
| near | string | - | empty | a surface name, Water included | no | Surface the placement must be near. |
| distance | number | metres | 0 | - | no | How near, used with near. Under 1 counts as 1. |
| spawnChance | number | - | 0.3 | - | no | Child element `<spawnChance>`. |
| distribution | enum | - | uniform | uniform, clumped, spaced | no | Child element `<distribution>`. |
| clumping | element | - | - | - | no | Children `<clumpSize>` (default 3,12), `<clumpRadius>` (default 0.5,2.0), `<clumpSpacing>` (default 3.0,8.0), each `min,max`; a single number sets both ends, a reversed pair is swapped. |
| spacing | element | - | - | - | no | Child `<minDistance>` (number, default 2.0). |

#### relationships

Each child element is one rule: `<affinity>` (also the reading of any other name), `<avoids>`, or `<requires>`. The target is `defName`, else `group`, else `type="same"`.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| defName | string | - | - | - | - | Target asset by name. |
| group | string | - | - | - | - | Target group. |
| type | string | - | - | same | - | Target is the same asset. |
| distance | number | metres | 5.0 | - | no | Reach of the rule. |
| strength | number | - | 1.5 | - | no | On `<affinity>` only. |
| penalty | number | - | 0.5 | - | no | On `<avoids>` only. |
| effect | string | - | - | required | no | On `<requires>` only. `required` makes the relationship mandatory; any other text leaves it optional. |

#### scale

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| min | number | - | - | above 0 | yes | Smallest placed scale. |
| max | number | - | - | at least min | yes | Largest placed scale. Both must be numbers a float holds, else the element is dropped. |

### ageClasses

Age stages of a tree. Replaces variantCount; a def with both drops the block. Each `<ageClass>` is a child element with the attributes below. The weights must sum to 1 (within 0.001), names are unique and not empty, and there are 1 to 256 classes. Any error in the block drops all of it.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | not empty, unique | yes | Name of the stage. |
| weight | number | - | - | above 0 | yes, but no in a def with `<cultivation>` | Share of the wild population in this stage. In a def with `<cultivation>` a stage that leaves it out never grows wild. |
| variants | integer | - | - | 1 to 65535 | yes | Generated variants of the stage. |
| yieldScale | number | - | 1 | above 0 | no | Scale on the harvest yield of a plant in this stage. |
| workScale | number | - | 1 | above 0 | no | Scale on the work to harvest it. |

### cultivation

Makes a plant a crop: what it takes to grow it in a field. The asset must be procedural and have `<ageClasses>`, which are the crop's stages, with one named `Ripe` and one named `PastRipe`. The Ripe stage is the one the crop is measured by: a stand takes the width of its widest Ripe variant, to the centimetre. A crop has no collision shape and is under 1 m tall at every stage. Any error drops the whole block. For now the game checks the block and the asset manager shows the stages; nothing grows from it yet.

```xml
<cultivation>
  <seed item="CropOneGrain" perM2="0.5"/>
  <product item="CropOneGrain" perM2="3"/>
  <growth baseC="0" ceilingC="30" sowAtLeastC="5">
    <stage name="Growing" degreeDays="800"/>
    <stage name="Ripe" degreeDays="600"/>
  </growth>
  <afterRipe holdsDays="30" lossPerDay="0.03"/>
</cultivation>
```

| Element | Attribute | Type | Unit | Values | Required | Description |
|---|---|---|---|---|---|---|
| seed | item | string | - | the defName of an asset with an `<item>` | yes | What the field is sown with. |
| seed | perM2 | number | units per square metre | above 0 | yes | Seed used. |
| product | item | string | - | the defName of an asset with an `<item>` | yes | What the harvest gives. It may be the seed. |
| product | perM2 | number | units per square metre | above 0 | yes | Full yield. |
| growth | baseC | number | degrees Celsius | - | yes | Daily mean temperature at and below which it doesn't grow. |
| growth | ceilingC | number | degrees Celsius | above baseC | yes | Daily mean above which more warmth adds nothing. |
| growth | sowAtLeastC | number | degrees Celsius | - | yes | Lowest daily mean it is sown at. |
| stage | name | string | - | an age class other than `PastRipe` | yes | One `<stage>` for each, in the order they come, `Ripe` last. |
| stage | degreeDays | number | degree-days | above 0 | yes | Warmth it takes to reach the stage from the one before, or from sowing for the first. |
| afterRipe | holdsDays | number | days | above 0 | yes | How long a ripe crop stands before it is `PastRipe`. |
| afterRipe | lossPerDay | number | share of the full yield | above 0 | yes | What it loses each day after that. |

### detailLevels

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| (text) | number list | pixels per metre | - | 1 to 8 numbers above 0, strictly ascending | no | Comma-separated screen densities a mesh is cut for. Read only for a procedural, parts, or figure asset; on a simple asset the element is dropped. A figure must have one, and it must list 24 ([Figures](figures.md#detaillevels)). A parts asset's dark outline is at least one screen pixel wide at each listed density of 24 or more, so list 24 and 48 for its outline to match a wall's at every zoom; with no list it has one view and its outline thins as the camera pulls back. |

### Ground elements

Read only when role is Ground. A ground def has no `<placement>` biome rules.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| surface | enum | - | - | a land surface name | no | Land surface the tile set paints. The loader warns and leaves it unset when missing or unknown; the asset validator reports that as an error. Water is not a land surface. |
| period | number | metres | 4.0 | above 0 | no | Metres one variant covers. |
| pixelsPerMeter | integer | pixels per metre | 64 | power of two, 16 to 512 | no | Bake density. |
| rotate | enum | - | free | free, quarter, none, mirror | no | How the shader may rotate a tile. The first letter may be capitalised. Unknown text reads as free. |
| seedGroup | string | - | defName | - | no | Defs sharing a group share generator seeds. |
| speedModifier | number | multiplier | 1.0 | above 0 | no | Every mover's walking speed multiplier on this surface, 1.0 for no change. A built floor's modifier wins over it. Water's, for wading a fordable stream, is `wadingSpeedModifier` in `config/terrain/terrain.xml`. |
| transition | element | - | - | - | no | Edge band against a lower surface, below. |
| macro | element | - | - | - | no | Low-frequency tint, below. |

#### transition

One `<transition>` without `over` is the default band. A `<transition over="Surface">` overrides it for one lower surface, starting from the default's values. `over` names a land surface below this one in the stacking order: Mud, Sand, Dirt, GrassShort, Grass, GrassMeadow, GrassTall, Rock, Snow. Only the first default and the first override per surface are read. The fields are child elements.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| width | number | metres | 0.4 | 0.05 to 1.4 | no | Band half-width from the isoline. |
| offset | number | metres | 0 | -1.4 to 1.4, inside (-width, width) | no | Positive spills this surface over the lower one, negative the lower one over this. |
| softness | number | - | 0.1 | 0.03 to 0.3 | no | Height window with no mip term. |
| breakup | number | - | 0.5 | 0 to 0.8 | no | Peak-to-peak height of the along-edge noise. |
| shadow | number | - | 0 | 0 to 1 | no | Contact shadow on the lower surface. |
| stain | number | - | 0 | 0 to 1 | no | Darkens this surface toward the edge. |
| ridge | number | - | 0 | 0 to 1 | no | Lightens a line near the outer reach. |
| tint | number | - | 0 | 0 to 1 | no | Veils the lower surface with this one's color. |

Width plus the absolute offset is at most 1.5 m.

#### macro

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| dry | number list | - | 1,1,1 | r,g,b, each 0 to 2 | no | Tint where the field is low. |
| lush | number list | - | 1,1,1 | r,g,b, each 0 to 2 | no | Tint where the field is high. |
| amplitude | number | - | 0 | 0 to 1 | no | Strength of the tint; 0 turns it off. |
| wavelengths | number list | metres | 96,24 | two numbers above 0 | no | Coarse and fine noise wavelengths. |

### Figure and garment elements

A figure def has `<figure>`, `<detailLevels>`, and `<outfit>` elements, and names five data files in its folder; a garment def has a `<garment>`. A `<figure>` or `<garment>` on a def of another type is a load error. Full reference: [Figures](figures.md) and [Garments](garments.md).

### Parts elements

Read only when assetType is parts. A parts def builds a placed item (a station, storage, or furniture) from upright parts. It may not have `svgPath`, `worldHeight`, `variantCount`, `placement`, `collision`, or `generator`; its size, art, and collider come from its parts. Lengths are metres. A craftable, storage, or Furniture def must be a parts def.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| parts | element | - | - | - | yes | `<part>` children. |
| placements | element | - | - | - | yes | `<place>` children, at least one. |
| useAreas | element | - | - | - | no | Where a colonist stands to use the item. |
| clearance | element | - | - | - | no | Ground kept free around the item. |
| usePose | element | - | - | - | no | How a creature using the item is drawn. |
| partsScript | path | - | - | - | no | Lua script, inside the item's folder, that adds to the parts. It has a generator's limits, and may write 10,000 parts, placements, areas, shapes, and faces in all. |

#### part

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique | yes | Name other elements refer to. |
| outline | string | - | outlined | none | no | `none` leaves the part's outline off. |
| footprint | element | metres | - | - | yes | Child `<rect minX minY maxX maxY>` (max above min) or `<round x y radius sides>` (x and y default 0, radius above 0, sides 3 to 32). Exactly one. |
| height | element | metres | - | 0 <= bottom <= top | yes | Attributes bottom and top. Top equal to bottom is a flat part; a part with height has a minimum thickness. |
| top | element | - | - | - | yes | Attribute color (`#RRGGBB`) or drawing (SVG file). |
| sides | element | - | - | - | no | Attributes color and drawing, for a part with height. `<face side="" drawing="">` children name a drawing for `front`, `back`, `left`, or `right` of a rect (side takes several words). A plain face needs a color. |

#### place

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| part | string | - | - | a part name | yes | Part placed. Every part is placed at least once. |
| x | number | metres | 0 | - | no | Offset in the item's frame. |
| y | number | metres | 0 | - | no | Offset in the item's frame. |
| turnDegrees | number | degrees | 0 | finite | no | Turn of the part. |

#### useAreas and clearance

Both hold shape children: `<around distanceMeters>`, `<circle x y radius>`, `<rect minX minY maxX maxY>`, and `<drawing file minX minY maxX maxY>`. `<useAreas>` shapes form one unnamed area, and `<area name="">` children (name required) add named areas. `<clearance>` also takes a `marginMeters` attribute (number, default 0) that widens it around the collider.

#### usePose

A creature running an action on the item plays a clip, in place of the one its action plays, and may be put at a point of the item, turned with it, rested on one of its parts, given a part to lay its hands on, and covered by a cloth while it lies there. Only a parts def has one. An attribute not listed here is a load error, and so is a child other than `<cover>`.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| motion | string | - | - | a clip's name | yes | Clip the creature plays (`sleep`, `sit`, `workAtSurface`): a clip of a figure's [clips file](figures.md#clips-file), or of a cutout creature's motion file. |
| x | number | metres | - | - | no | Where it is drawn, in the item's frame, turning with the item as its use areas do: where the head lies for a lying clip, where the hips are for a seated one, else where it stands. With neither x nor y, it stays where it walked to; with one, the other is 0. |
| y | number | metres | - | - | no | As x. |
| facing | number | degrees | - | - | no | Added to the item's turn to give the creature's. 0 faces the way the item's front (+y) faces; 180 looks at the item from its front. A lying creature's head points away from where it faces. Left out, it turns toward the item. |
| on | string | - | - | a part's name | no | The part whose top the creature rests on (a bed's mattress, a chair's seat). Left out, the ground. The part is placed exactly once. Needed when `motion` is a clip that seats a creature. |
| hands | string | - | - | a part's name | no | The part whose top its hands rest on (a worktop), for a clip with `hands="pinned"`. Each hand goes 0.03 m above the top, 0.15 m either side of the creature's middle, and 0.46 m ahead of it or 0.05 m short of the part's far edge, whichever is nearer. The part is placed exactly once. |

##### cover

A `<cover>` child spreads a cloth over a creature lying on the item: a bed's blanket. It is drawn only while someone lies there. The item's own drawings do not change, so paint the cloth folded or put away on the part for when the item is empty, where the spread cloth will lie over it. An item with no `<cover>` covers nobody. It needs the pose's `on`, `x` and `y`, and `facing`. A `<usePose>` holds one `<cover>` at most, and a `<cover>` holds no child.

The cloth is made by a Lua script, so its shape is yours to change: edit the script, point `script` at your own, or patch the attributes it reads.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| script | path | - | - | - | yes | The Lua script that spreads the cloth, beside the XML or under `@shared/`. |
| (any other) | string | - | - | - | no | Handed to the script as written. The script says which it reads, and refuses the rest. |

The game's script is `@shared/blanket.lua`. It reads:

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| color | color | - | - | `#RRGGBB` | yes | The cloth. |
| hemColor | color | - | color | `#RRGGBB` | no | The band along its upper edge. |
| hemWidth | number | metres | 0.04 | 0 or more | no | Width of that band. 0 draws none. |
| hemLod | number | pixels a metre | 0 | 0 or more | no | The band is drawn when the camera shows this many pixels a metre or more, as a `data-lod` group is. |
| upTo | number | - | 0.62 | 0 to 1 | no | How far up the sleeper's spine it is drawn: 0 the hips, 1 the base of the neck. 0.62 is the chest. Each sleeper's is a little lower or higher. |
| hang | number | metres | 0 | 0 or more | no | How far it hangs down the sides of the part. The height of the part's sides covers them. |
| foldLod | number | pixels a metre | 24 | 0 or more | no | Its crease lines are drawn from this many pixels a metre. |

**Writing a cover script.** It runs once each time a creature lies down, not every frame, and what it writes is kept and drawn at every zoom and every turn of the item. Everything is in metres in the sleeper's own frame: the origin on the ground under the middle of the head, x across the sleeper, +y toward the feet, +z up. The shared library (`lib.num`, `lib.random`, `lib.color`) is loaded.

| Global | Description |
|---|---|
| sleeper.hips, sleeper.neck, sleeper.head | Joints, each `{x, y, z}`. |
| sleeper.parts | The body's parts as dressed. Each has `bone`, `neck`, `from`, `to`, `limb` and `side` for a limb's, and `sections`: cross-sections `{x, y, z, radius, top}`. |
| surface.top, surface.outline | The top of the `on` part, and its footprint as `{x, y}` points (its convex hull, for one that is not convex). |
| params | The other attributes of `<cover>`, as strings. `getFloat(name, default)` and `getString(name, default)` read them. |
| seed | A number that is the same for one sleeper through one sleep and differs between sleepers, beds, and nights. `math.random` is seeded with it, so random draws give each sleeper their own cloth without it changing from frame to frame. |

| Call | Description |
|---|---|
| cloth:flat{points, color, facing, tone, lod} | A flat convex piece. With `facing`, drawn only when that direction is toward the viewer; `tone="face"` shades it by the direction, as the side of a block. |
| cloth:loft{rings, color, lod} | A solid through cross-sections, rimmed and shaded as a body part is. |
| cloth:outline{points, closed, facing} | A line in the outline everything has. |
| cloth:line{points, color, width, closed, lod} | A line of its own colour and width in metres. |
| cloth:cut{points, facing} | A hole through everything written before it, when `facing` is toward the viewer. |
| cloth:hide(i) | `sleeper.parts[i]` is not drawn: the cloth is in its place. |

Points are `{x=, y=, z=}`; colours come from `Color.rgba(r, g, b, a)`; `lod` is pixels a metre. A script error, or a key a call does not take, is a load error against the item, and its sleepers then lie uncovered.

A run is on its own: a global the script sets is gone before the next run, the libraries cannot be written to, and `setmetatable` refuses a metatable with `__gc` or `__close`. A run also has a budget of 20,000,000 Lua instructions, about fifty times what the game's blanket uses, and the memory limits of a generator. A script that runs past any of them (a loop that never ends) stops with a script error, reported like any other.

A whole cover, a flat sheet over the lower half of the part in the `<cover>`'s colour:

```lua
local low, high = { x = 1e9, y = 1e9 }, { x = -1e9, y = -1e9 }
for _, corner in ipairs(surface.outline) do
	low.x, low.y = math.min(low.x, corner.x), math.min(low.y, corner.y)
	high.x, high.y = math.max(high.x, corner.x), math.max(high.y, corner.y)
end
local middle = sleeper.hips.y + (math.random() - 0.5) * 0.2 -- each sleeper's a little different
local top = surface.top + 0.25                               -- clear of the body
local color = lib.color.hex("color", "#6B7A56")
cloth:flat({
	points = {
		{ x = low.x, y = middle, z = top }, { x = high.x, y = middle, z = top },
		{ x = high.x, y = high.y, z = top }, { x = low.x, y = high.y, z = top },
	},
	color = Color.rgba(color[1], color[2], color[3], 1),
})
for number, part in ipairs(sleeper.parts) do
	if part.limb and part.from.y > middle and part.to.y > middle then
		cloth:hide(number)
	end
end
```

`facing`, `on`, `hands`, and `<cover>` are read for a [figure](figures.md); a cutout creature takes the clip and the point only. `x` and `y` move where the creature is drawn, not where it walks to, so they suit a pose that leaves the ground (lying in a bed). To choose where a standing creature works, shape the use area: it stands at the point of the area nearest where it came from, 0.3 m in from the area's edge, so an area 0.7 m wide holds it within 0.05 m of the area's middle. Use poses the game ships:

```xml
<!-- Straw Bed: lying on the mattress, head 0.18 m in from the head end, which is the bed's -x end, under a
     wool blanket that hangs down the mattress's 0.14 m sides. -->
<usePose motion="sleep" x="-0.72" y="0" facing="-90" on="mattress">
  <cover script="@shared/blanket.lua" color="#6B7A56" hemColor="#8A9670" hemWidth="0.05" hemLod="24" upTo="0.62" hang="0.14"/>
</usePose>

<!-- Sleeping Spot: on the ground, with no cover. -->
<usePose motion="sleep" x="-0.6" y="0" facing="-90"/>

<!-- Workbench: standing where he walked to, facing it, hands on the worktop. Its use area is one colonist wide
     at the middle of its front, so that is where he stands. -->
<usePose motion="workAtSurface" facing="180" hands="worktop"/>

<!-- Loom: as at the Workbench, hands on the woven cloth. -->
<usePose motion="workAtSurface" facing="180" hands="cloth"/>

<!-- Wooden Chair: seated on the seat, hips over its middle, facing the chair's front. -->
<usePose motion="sit" x="0" y="0.06" facing="0" on="seat"/>
```

A creature seated in an item is drawn among the item's parts: over the seat, and behind the back when the back is toward the viewer. That works at every turn only where the seat and the back are separate solids with a gap between them of 6 cm or more, as the Wooden Chair's are; a seat drawn as one solid has its sitter wholly in front of it or wholly behind it.

## Examples

An item, copied in full from `assets/world/misc/Berry/Berry.xml`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- Berry - Harvested from berry bushes, edible food item
     Unified entity: exists in world (when dropped) or inventory (when carried)
     Source: Harvested from Flora_BerryBush
-->
<AssetDefinitions>
  <AssetDef>
    <defName>Berry</defName>
    <label>Berry</label>
    <assetType>simple</assetType>
    <svgPath>berry.svg</svgPath>
    <worldHeight>0.08</worldHeight>

    <rendering>
      <complexity>simple</complexity>
    </rendering>

    <!-- Item category: food -->
    <category>Food</category>

    <!-- Item properties (when in inventory) -->
    <item>
      <stackSize>200</stackSize>
      <mass>0.15</mass>
      <edible nutrition="0.3" quality="50" spoilable="true"/>
    </item>

    <!-- Entity capabilities -->
    <capabilities>
      <carryable quantity="1"/>
      <edible nutrition="0.3" quality="50"/>
    </capabilities>

    <!-- No placement - berries don't spawn naturally, they're harvested -->
  </AssetDef>
</AssetDefinitions>
```

## Validation errors

The loader logs these. A message is quoted as in the code, with `%s` for text, `%u` for a number, and `%zu` for a count filled in. Unless noted a message is a warning and the asset still loads.

| Message | Cause |
|---|---|
| `Failed to load XML: %s - %s` | The file does not parse as XML. Logged as an error; the file is skipped. |
| `Missing <AssetDefinitions> root element in %s` | The file's root element has another name. Logged as an error; the file is skipped. |
| `Skipping asset definition with empty defName` | An AssetDef has no defName. |
| `Skipping biome placement with empty name` | A `<biome>` has no name attribute. |
| `Unknown item category '%s' in %s` | category is not one of the six values. |
| `AssetDef '%s' has <harvestable> with neither 'yield' nor 'becomes'; skipping capability` | harvestable gives nothing and becomes nothing. |
| `AssetDef '%s' harvestable: amountMax (%u) < amountMin (%u); swapping values` | amountMax is below amountMin. |
| `AssetDef '%s' harvestable: totalResourceMax (%u) < totalResourceMin (%u); swapping` | totalResourceMax is below totalResourceMin. |
| `AssetDef '%s' harvestable: totalResourceMin/Max specified with destructive=true or regrowthTime>0; these modes are mutually exclusive (resource pool takes priority)` | A resource pool is set together with destructive true (the default) or a regrowth time. |
| `AssetDef '%s' <storage> has an unknown element <%s>` | storage has a child other than capacity and acceptedCategories. Logged as an error and listed in the validation report. |
| `AssetDef '%s' <storage> has more than one <acceptedCategories>` | storage has two or more acceptedCategories elements. Logged as an error and listed in the validation report. |
| `AssetDef '%s' <acceptedCategories> has an unknown element <%s>` | acceptedCategories has a child other than category; element names are case sensitive. Logged as an error and listed in the validation report. |
| `AssetDef '%s' <acceptedCategories> lists no <category>; a <storage> without the element holds every category` | acceptedCategories is there with no category in it. Logged as an error and listed in the validation report. |
| `AssetDef '%s' <storage> accepts an unknown category '%s' (RawMaterial, Food, Tool, Furniture, Clothing, Waste)` | A storage `<category>` is not one of the six values, which the message ends with. Logged as an error and listed in the validation report. |
| `AssetDef '%s' <%s> quality must be a number from 0 to 100, got "%s"; the capability is dropped` | An edible, drinkable, or sleepable quality, or a sittable comfort, is not a number, or is outside 0 to 100. Logged as an error and listed in the validation report; that capability is not loaded. |
| `AssetDef '%s' <item> <color> must be #RRGGBB, got "%s", in %s` | An item's color is written any other way. Logged as an error and listed in the validation report, naming the file; the item then has no color. |
| `AssetDef '%s' <item> <color> needs a 'name', what the colour is called, in %s` | The `name` is missing or blank. Logged and listed the same way, and the item has no color. |
| `AssetDef '%s' its script is given the <item>'s <color>, so <params> has no <color>, in %s` | The color is written twice. Logged and listed the same way. |
| `AssetDef '%s' <collision><rect> is degenerate (max <= min); ignoring` | The rect has no area. |
| `AssetDef '%s' <collision><polygon> has fewer than 3 points (%zu); ignoring` | The polygon has under 3 points. |
| `AssetDef '%s' has <collision> with no valid <rect> or <polygon>; ignoring` | Neither child is present. |
| `AssetDef '%s' <%s> %s ('%s'); ignoring the block` | A tree element broke its schema. The second `%s` is ageClasses, ageClass, scale, samplePitch, crownSpacing, or detailLevels; the third is one of the tree messages below; the last is the value as written. A `<cultivation>` problem has the same form, naming cultivation, seed, product, growth, stage, or afterRipe. |
| `Ground AssetDef '%s' has no valid <surface> ('%s')` | A ground def's surface is missing or unknown. |
| `Ground AssetDef '%s' has unknown <rotate> '%s'; using free` | rotate is not one of the four values. |
| `Ground AssetDef '%s' <transition>: %s (%s)` | A transition block broke its schema; the message is one of the transition messages below, and the context names the block. |
| `Ground AssetDef '%s' <macro><%s> %s ('%s'); keeping the default` | A macro child broke its schema. |

Tree messages, the third `%s` of the tree line:

| Message | Cause |
|---|---|
| `<ageClasses> replaces <variantCount>; a def may not have both` | A def has both. |
| `<ageClasses> needs at least one <ageClass>` | The block is empty. |
| `at most 256 age classes` | More than 256 classes. |
| `name must not be empty` | An age class has no name. |
| `duplicate age class name` | Two classes share a name. |
| `weight must be a number above 0 that a float can hold` | A weight is zero, negative, or not a number, or is missing in a def without `<cultivation>`. |
| `variants must be a whole number from 1 to 65535` | variants is missing or out of range. |
| `yieldScale must be a number above 0 that a float can hold` | yieldScale is not above 0. |
| `workScale must be a number above 0 that a float can hold` | workScale is not above 0. |
| `age class weights must sum to 1` | The weights do not sum to 1 within 0.001; checked once the classes are otherwise valid. |
| `<scale> needs numbers min and max a float can hold with 0 < min <= max` | scale is missing a number or breaks the order. |
| `<samplePitch> must be 1, 2 or 4 meters` | samplePitch is another value. |
| `<crownSpacing> must be a number above 0 and at most 2` | crownSpacing is out of range. |
| `must list 1 to 8 pixels-a-meter densities above 0, strictly ascending, comma separated` | detailLevels is empty, longer than 8, not ascending, or not numbers. |
| `only a procedural def's generator or a parts def's views are cut for a density` | detailLevels on a simple asset. |

Crop messages, in the same place as the tree messages:

| Message | Cause |
|---|---|
| `needs <ageClasses>, which are the crop's stages` | The def has no `<ageClasses>`. |
| `needs a <%s>` | seed, product, growth, or afterRipe is missing. |
| `needs an age class named PastRipe` | No age class has that name. |
| `item must name an item` | seed or product has no item. |
| `%s must be a number` | A temperature is missing or not a number. |
| `%s must be a number above 0` | perM2, degreeDays, holdsDays, or lossPerDay is missing, not a number, or not above 0. |
| `ceilingC must be above baseC` | The ceiling is at or under the base. |
| `name must be one of the plant's age classes` | A stage names no age class. |
| `PastRipe is no stage of growth: <afterRipe> says when it comes` | A stage is named PastRipe. |
| `duplicate stage` | Two stages share a name. |
| `the last <stage> must be Ripe` | Ripe is missing or is not last. |
| `every age class but PastRipe needs a <stage> with its degree-days` | An age class has no stage. |

Once everything is loaded, a crop is checked against the other assets and its own art. These are errors in the validation report, for the field cultivation:

| Message | Cause |
|---|---|
| `its <seed> must name an item`, `its <product> must name an item` | No asset has that defName, or the one that does has no `<item>`. |
| `a crop may not have a collision shape` | It has a `<collision>`, or its script sets one. |
| `a crop's stages are drawn by a generator, so it must be procedural` | The assetType is another one. |
| `a crop must be under 1 m tall at every stage` | A variant of the named stage is 1 m tall or more, before its placement scale. |

Transition messages, the second `%s` of the transition line:

| Message | Cause |
|---|---|
| `<%s> is not a transition field; it has no effect` | An unknown child. |
| `<%s> is not a number` | A field is not a number. |
| `<%s> must be from %g to %g` | A field is outside its range. |
| `<offset> must lie strictly between -width and width` | The offset is at least the width. |
| `width + |offset| must be at most 1.5 m, as far as the land field reports an edge` | The band reaches past 1.5 m. |
| `A second default <transition>; only the first is read` | Two default blocks. |
| `over must name a land surface` | over is unknown or Water. |
| `over must name a surface below this one in the stack's order: Mud, Sand, Dirt, GrassShort, Grass, GrassMeadow, GrassTall, Rock, Snow` | over is not below this def's surface. |
| `A second <transition> over this surface; only the first is read` | Two overrides for one surface. |

Macro messages, the third `%s` of the macro line: `must be three numbers, r,g,b`, `channels must be from 0 to 2`, `must be a number`, `must be from 0 to 1`, `must be two numbers, coarse,fine (meters)`, `must both be above 0`.

Parts defs report errors through the validation report:

| Message | Cause |
|---|---|
| `a parts def has no <%s>; its parts are its art, size, and collider` | A parts def has one of the refused elements. |
| `a station, storage, or furniture is placed by the player, so it is a parts def (<assetType>parts</assetType>); it can't be placed` | A craftable, storage, or Furniture def is not a parts def. |
| `a part has no name` | A `<part>` has no name. |
| `part '%s' needs a <height bottom top>` | A part has no `<height>`. |
| `the item places no parts; it needs at least one <place>` | `<placements>` is empty. |
| `the parts script is outside the item's folder` | partsScript leaves the folder. |
| `<%s> is not read here` | An unknown child of `<parts>`, a part, `<sides>`, `<placements>`, or an area. |

The asset validator adds these checks, and reports the tree messages above as errors:

| Message | Cause |
|---|---|
| `Ground def needs a <surface> naming a world surface` | surface is missing or unknown. |
| `Water is not a land surface; ground tiles paint land only` | surface is Water. |
| `Another ground def already paints this surface` | Two ground defs share a surface. |
| `pixelsPerMeter must be a power of two from 16 to 512` | pixelsPerMeter is another value. |
| `period must be a positive number of meters` | period is 0, negative, or not a number. |
| `speedModifier must be positive (1.0 = no change)` | speedModifier is zero, negative, infinite, or not a number. |
| `Unknown rotate; the loader treats it as free` | A warning for an unknown rotate. |
| `Ground defs are never placed in the world; remove the <biome> rules` | A ground def has biome rules. |
| `A tool stacks to 1, so that each has its own owner` | An asset of category Tool, or one with a `<toolType>`, has an `<item>` whose `<stackSize>` is over 1. |
| `Furniture is never an item that stacks to 1; leave out its <item>` | An asset of category Furniture has an `<item>` whose stackSize is 1 or left out. |
| `Unknown assetType; the loader treats it as Procedural` | A warning. |
| `Unknown role; the loader treats it as WorldObject` | A warning. |
