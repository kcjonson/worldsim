# Figures

## Summary

A figure is a creature drawn from a skeleton: joints in metres, posed by joint angles, wrapped in body parts that are lofted along its bones, and dressed in [garments](garments.md). It has no drawing per facing. One figure stands, walks, works, and lies down at any turn, and the same data is drawn at every zoom. The colonist (`Human`) is a figure.

A figure is an [asset definition](asset-definitions.md) with `<assetType>figure</assetType>`, and five data files beside it: a skeleton, a body, clips, a face, and hair.

Lengths are metres, angles are degrees, and colours are `#RRGGBB`. The only numbers in pixels are the level-of-detail ones, which are screen densities in pixels a metre.

A figure is loaded whole or not at all. An element or attribute this page does not list is a load error, and a figure with any problem is left out and listed in the validation report.

## Where the files live

- The def: `assets/world/creatures/<DefName>/<DefName>.xml`, for example `assets/world/creatures/Human/Human.xml`.
- The five data files are in the same folder, named by the def's `<figure>` element. A path that leaves the def's folder is refused.

| File (as the Human names them) | Root element | Holds |
|---|---|---|
| `skeleton.xml` | `<Skeleton>` | The joints and bones. |
| `body.xml` | `<Body>` | Proportions, the base body, the ranges and palettes a body is rolled from, and each bone's part as cross-sections. |
| `clips.xml` | `<Clips>` | Poses and cycles. |
| `face.xml` | `<Face>` | Face colours, the detail each feature needs, and expressions. |
| `hair.xml` | `<Hair>` | Hair edges and styles. |

## Elements

### Frames

- A figure's own frame: `+x` is its left, `+y` its front, `+z` up. The origin is the point on the ground under its root joint.
- Bearing, on the head and round a bone: degrees from the front toward the figure's left. Elevation, on the head: degrees above the head's equator.
- In the game a point at height `z` is drawn up the screen by `z * 0.35` (`heightRatio` in `assets/config/rendering/view.xml`), the same rule placed items are drawn by. The Gear tab, and the asset manager unless told otherwise, draw the same figure in the front view: level from eye height, a metre of height a metre up the screen. The attributes named `eyeLevel...` are read for the front view only, where some of what the steep view hides has to be right. None is required.

### Level of detail

There is one figure. Never write a simpler copy of it for far zooms: write one figure, and tag the things that should drop out when it is small.

- `<detailLevels>` on the def lists the screen densities, in pixels a metre, the figure is built for. The game picks the level for the camera's zoom.
- A tag is a number of pixels a metre, 0 or more. A node is drawn at a level whose density is at or above its tag. A node with no tag is 0 and is drawn at every level.
- A tag inside a tagged node takes the larger of the two: a garment decal's is the larger of its own and its piece's.
- The attribute is `lod` where an element stands for one drawn thing. Where one element stands for several, the attribute names which: `rimLod` (the dark rim), `toneLod` (the lit second tone), `seamLod` (hiding the rim between two parts at a joint).
- How finely the surviving shapes are cut is the def's `<tessellation>`, one number a level.

| Node | Attribute | At a level below the tag |
|---|---|---|
| A section key of a part | `lod` on `<key>` | The part is lofted without that key. |
| A part's rim | `rimLod` on `<part>` | The part has no rim. |
| A part's lit tone | `toneLod` on `<part>` | The part is one flat colour. |
| The head's rim and tone | `rimLod`, `toneLod` on `<head>` in the body file | The same, for the head, the ears, and the hair masses. |
| A joint's seam | `seamLod` on the `<bone>` that starts at the joint | The rim between the two parts stays as drawn. |
| A face feature | `lod` on `<feature>` | Not drawn. |
| A hair style's cover, shadow, edge line, shine, marks, each mass, the fall; a beard and each of its masses | `lod` on each element | Not drawn. |
| A garment piece | `lod` on `<piece>` | Not worn: nothing stands off it. |
| A garment decal | `lod` on `<line>`, `<patch>`, `<ring>` | Not drawn. |

The dark rim round every shape is not written on the figure: it is the outline every placed item and wall has, `<partOutline>` in `assets/config/rendering/view.xml`. Its colour is that element's `color`, and it reaches half its `widthMeters` past the shape, as far as an item's outline reaches past the item. From 24 pixels a metre up (`heldFromPixelsPerMeter` on that element) no line of a figure draws thinner than one screen pixel (`minimumPixels`), the same least width an item's and a wall's outline have. A rim that wide on a very small figure would cover most of it, so the Human has no rims below 24 pixels a metre.

### The def

Children of `<AssetDef>`, beside `defName` and `label`.

#### figure

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| skeleton | path | - | - | a file in the def's folder | yes | The skeleton file. |
| body | path | - | - | a file in the def's folder | yes | The body file. |
| clips | path | - | - | a file in the def's folder | yes | The clips file. |
| face | path | - | - | a file in the def's folder | yes | The face file. |
| hair | path | - | - | a file in the def's folder | yes | The hair file. |
| shade | number | - | - | above 0, at most 1 | yes | A part's shaded tone is its colour times this; the lit tone is the full colour. |

`<figure>` has one child, `<tessellation>`. A `<figure>` on a def of another type is a load error, and so is a figure def without one.

#### tessellation

Nine lists, each one number for each detail level, in the levels' order, separated by spaces or commas. All but `clothCurve` are whole numbers. A list of another length is a load error.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| ringPoints | integer list | - | - | each 4 to 32 | yes | Points round a part's cross-section. |
| roundEndRings | integer list | - | - | each 0 to 4 | yes | Rings in a part's rounded end; 0 is a flat end. |
| midStations | integer list | - | - | each 0 to 4 | yes | Sections added between neighbouring keys. |
| lumpPoints | integer list | - | - | each 6 to 48 | yes | Points round the head's outline and round an ear, a nose, or a hair mass. |
| coverColumns | integer list | - | - | each 4 to 90 | yes | The hair cover's columns round the head. |
| coverRows | integer list | - | - | each 1 to 6 | yes | The hair cover's rows up the head. |
| clothColumns | integer list | - | - | each 1 to 16 | yes | The columns one side of a [garment's drawing](garments.md#drawings) is cut into. |
| clothSteps | integer list | - | - | each 0 to 2 | yes | The rows it is cut into: 0 at the joints alone, 1 at every mark and bend, 2 those halved. |
| clothCurve | number list | template units | - | each 0.5 to 20 | yes | How far a drawn curve may stray once it is flattened. |

#### detailLevels

Required on a figure def. One to eight densities above 0, strictly ascending, comma separated, and the list must hold 24: the selection outline is cut at that density.

#### outfit

A set of garments that can be worn together. Repeatable. A figure with no [wardrobe](#wardrobe) starts in the first.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique in the def | yes | The outfit's name. |
| under | bool | - | false | true on one outfit at most | no | What a garment is shown over on its own page and in the list of the asset manager. With no such outfit a garment is shown on bare skin. |

Children: `<wear>`, in any order. See [Garments](garments.md#outfits) for `<wear>`, and for [what can be worn together](garments.md#what-can-be-worn-together).

#### wardrobe

What a new figure of this def is dressed in. Optional, one a def; a second is refused. Children: `<start>` and `<dye>`, any number of each.

```xml
<wardrobe>
  <start outfit="Settler" weight="5"/>
  <start outfit="Coat" weight="2"/>
  <dye garment="Shirt" color="main" shade="trim" shadeFactor="0.62" values="#C8623F #5F8291 #B9A04A"/>
</wardrobe>
```

A `<start>` is an outfit a new figure may start in. One is picked by weight; an outfit with no `<start>` is never picked.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| outfit | string | - | - | one of the def's outfits | yes | The outfit. |
| weight | number | - | 1 | above 0 | no | Its share among the starts. |

A `<dye>` gives one colour of one garment a list to be drawn from, whichever outfit the garment is in. A colour the outfit's own `<wear>` sets is left as the outfit has it.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| garment | string | - | - | a garment def | yes | The garment dyed. |
| color | string | - | - | one of the garment's colour names | yes | The colour that is drawn from `values`. Not one with a `shade`: that follows `main`. |
| values | colour list | - | - | one or more `#RRGGBB`, space separated | yes | The colours to draw from. |
| shade | string | - | none | one of the garment's colour names, not `color` | no | Another colour of the garment, set to the drawn colour times `shadeFactor`: a shirt's trim. |
| shadeFactor | number | - | 1 | 0 to 1 | no | How much darker the shade is: 1 the same colour, 0 black. |

#### postures

Which posture ([posture](#posture), in the clips file) a figure of this def holds. Optional, one a def; a second is refused. Children: `<when>`, any number. The first row whose conditions all hold gives the posture; a row with no conditions always holds, so it goes last. A row that no figure could reach, because a row before it matches whenever it would, is refused. A figure no row matches holds none, and a creature with no mood holds none at all.

```xml
<postures>
  <when asleep="true" posture="none"/>
  <when episode="true" posture="upset"/>
  <when band="Collapsing" posture="hurt"/>
  <when feeling="delighted" withinGameMinutes="30" posture="joyful"/>
  <when band="Very low" posture="tired"/>
  <when band="Low" posture="tired"/>
  <when band="Content" posture="content"/>
</postures>
```

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| asleep | bool | - | either | true, false | no | Whether the creature's action has it asleep. |
| episode | bool | - | either | true, false | no | Whether it is in a low-mood episode. |
| band | string | - | any | a mood band's name (`mood.xml`) | no | The band its mood is in. A name `mood.xml` does not have is refused when the game loads its config. A creature keeps its band until its mood is `<Bands edgeHold>` points (`mood.xml`, 2 as shipped) past the band's edge, so a mood at an edge does not flip its posture. |
| feeling | string | - | any | a `<feeling>` id of the thoughts config | no | A feeling one of its thoughts gave it lately. An id the thoughts config does not have is refused when the game loads its config. |
| withinGameMinutes | number | game minutes | - | above 0 | with `feeling` | How long after the thought lands, or a repeat of one still held, the row matches. |
| posture | string | - | - | none, or a posture of the clips file | yes | The posture held. |

### Skeleton file

A skeleton is one root, one spine, one head, and any number of limbs. Every bone and joint name is unique.

```xml
<Skeleton>
  <root name="hips" footClearance="0.05"/>
  <spine name="torso" from="hips" to="neck" length="spine" below="0.10"/>
  <head name="head" from="neck" bone="neck" length="neck" partTo="0.62"
        radiusAcross="0.125" radiusFront="0.14" radiusUp="0.135"/>
  <limb name="leg" joint="hip" sides="left right" mount="hips" across="hipOffset" up="-0.02"
        bend="back" lowerOutShare="0.4">
    <bone name="thigh" length="thigh" to="knee" seam="thighTop*1.7+0.03" seamLod="24"/>
    <bone name="shin" length="shin" to="ankle" seam="knee+0.03" seamLod="24"/>
    <bone name="foot" length="foot" to="toe" end="foot" along="0.02" seam="0.07" seamLod="24"/>
  </limb>
</Skeleton>
```

A `length` or `across` is the name of a body length. The game works these out from the body, for a figure with two legs: `headScale`, `thigh`, `shin`, `neck`, `spine`, `upperArm`, `forearm`, `hand`, `foot`, `shoulderOffset`, `hipHalf`, `hipOffset`.

#### root

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | - | yes | The root joint (the hips). |
| footClearance | number | metres | - | - | yes | How far the lowest ankle or toe stands above the ground when a clip does not set `rootHeight`. |

#### spine

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | - | yes | The spine's bone (the torso). |
| from | string | - | - | the root joint | yes | Where it starts. |
| to | string | - | - | - | yes | Its top joint (the neck base). |
| length | string | - | - | a body length | yes | Its length. |
| below | number | metres | 0 | - | no | How far the spine's part runs below the root joint. |

#### head

The head is one ellipsoid on a neck bone.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | - | yes | The head's joint, at its centre. |
| from | string | - | - | the spine's top joint | yes | Where the neck starts. |
| bone | string | - | - | - | yes | The neck's bone. |
| length | string | - | - | a body length | yes | The neck's length, to the head's centre. |
| partTo | number | - | 1 | above 0, at most 1 | no | Where along the neck bone its part stops; the head covers the rest. |
| radiusAcross | number | metres | - | above 0 | yes | Head radius side to side, before the body's head scale. |
| radiusFront | number | metres | - | above 0 | yes | Head radius front to back. |
| radiusUp | number | metres | - | above 0 | yes | Head radius up. |

#### limb

A limb is a mount point and exactly three `<bone>` children. It is made on both sides.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | - | yes | The limb's name, which a clip's channels use (`leg.swing`). |
| joint | string | - | - | - | yes | The joint the limb starts at (hip, shoulder). |
| sides | string | - | - | `left right` | yes | Both sides; no other value is read. |
| mount | string | - | - | the root joint or the spine's top joint | yes | Where the limb hangs from. A limb on the spine's top joint is an arm. |
| across | string | - | - | a body length | yes | How far out to each side the limb's joint is. |
| up | number | metres | 0 | - | no | The joint's height from its mount along the spine; negative is below. |
| eyeLevelUp | number | metres | the limb's `up` | - | no | Front view only: `up` there. For a limb on the spine's top joint. |
| bend | enum | - | - | back, forward | yes | Which way the middle joint folds: `back` is a knee, `forward` an elbow. |
| lowerOutShare | number | - | 0 | - | no | The share of the limb's `out` angle its second bone takes when a clip sets no `lowerOut`. |

#### bone

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | - | yes | The bone, which a part and a garment piece name. |
| length | string | - | - | a body length | yes | Its length. |
| to | string | - | - | - | yes | The joint at its far end. |
| end | enum | - | - | foot, straight | third bone only | How the limb's last bone lies: `foot` turns it forward from the second bone, `straight` carries on along it. The first two bones have none. |
| along | number | metres | 0 | - | no | On the third bone: moves its end joint this far along the second bone's direction. |
| eyeLevelOut | number | degrees | 0 | - | no | Front view only: how far the foot turns out, since one pointing at the viewer is a disc. For a bone whose `end` is `foot`. |
| seam | value | metres | - | a value, as in the body file | yes | The radius round the joint this bone starts at inside which a neighbour of the same colour hides the rim between them. |
| seamLod | number | pixels per metre | 0 | 0 or more | no | The density the seam is first hidden at. |

A joint is named for its side when a clip or the game needs one: `kneeLeft`, `handRight`.

### Body file

```xml
<Body>
  <proportions referenceHeight="1.7" thighLength="0.79" shinLength="0.88" armLength="0.868"
               limbThickness="1.084" trunkDepth="1.06" shoulderWidth="1.048" hipWidth="1.036"
               headSize="1.25" reach="0.8"/>
  <base height="1.72" legs="0.515" shoulders="0.205" hips="0.168" girth="0.3" muscle="0.45" chest="0.3" head="1.0"
        skin="#E3AB7C" hairStyle="Bun" hairColor="#6B3D22" beard="none"/>
  <ranges>
    <height    from="1.52"  to="1.92"/>
    <legs      from="0.492" to="0.542"/>
    <shoulders from="0.172" to="0.234" muscle="0.012"/>
    <hips      from="0.142" to="0.192" girth="0.022"/>
    <girth     from="0"     to="1" power="1.25"/>
    <muscle    from="0"     to="1"/>
    <chest     from="0"     to="1" power="1.6"/>
    <head      from="0.92"  to="1.12"/>
  </ranges>
  <palette name="skin" colors="#F0C8A4 #E3AB7C #C98F62 #A8703F #7C4F2D #5A3A22"/>
  <palette name="hair" colors="#2A1F1A #4A2E1C #6B3D22 #96602C #C9A253 #A13D1F #9A9A94 #D9D6CC"/>
  <head rimLod="24" toneLod="24"/>
  <radius name="thighTop" value="0.078" girth="0.032" muscle="0.008" scale="limb"/>
  <radius name="knee"     value="0.053" girth="0.012" muscle="0.004" scale="limb"/>
  <part bone="thigh" exponent="2" roundStart="true" roundEnd="true" rimLod="24" toneLod="48">
    <key at="0"   width="thighTop" depth="thighTop*1.06"/>
    <key at="0.5" width="mix(thighTop,knee,0.45)" depth="mix(thighTop,knee,0.4)" lod="48"/>
    <key at="1"   width="knee" depth="knee*1.05"/>
  </part>
</Body>
```

#### proportions

How every body of this figure is styled. All ten are required.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| referenceHeight | number | metres | - | above 0 | yes | The height the fixed lengths are written for; a body's lengths scale by its height over this. |
| thighLength | number | multiplier | - | - | yes | On the true thigh length. |
| shinLength | number | multiplier | - | - | yes | On the true shin length. |
| armLength | number | multiplier | - | - | yes | On the upper arm and forearm. |
| limbThickness | number | multiplier | - | - | yes | What `scale="limb"` multiplies by. |
| trunkDepth | number | multiplier | - | - | yes | What `scale="trunk"` multiplies by. |
| shoulderWidth | number | multiplier | - | - | yes | On the shoulders' half-width. |
| hipWidth | number | multiplier | - | - | yes | On the hips' half-width. |
| headSize | number | multiplier | - | - | yes | On the head. The Human's is 1.25. |
| reach | number | - | - | - | yes | How far along the ground a limb joint is drawn from its parent, as a share of the true distance. The Human's is 0.8; heights are not changed. |

The standing height holds whatever the multipliers: the spine takes up what the legs give.

#### base

The body of a figure nothing has rolled one for: the asset manager's thumbnails and garment previews, what its figure preview opens on, and a creature in the game with no body of its own. A colonist's is rolled (`ranges`, below), and each number of the base body is within what its range rolls. All twelve are required.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| height | number | metres | - | above 0 | yes | Standing height. |
| legs | number | share | - | between 0 and 1 | yes | Share of the height below the hips. |
| shoulders | number | metres | - | - | yes | Half-width at the shoulders. |
| hips | number | metres | - | - | yes | Half-width at the hips. |
| girth | number | - | - | 0 to 1 | yes | Lean to heavy. |
| muscle | number | - | - | 0 to 1 | yes | Slight to brawny. |
| chest | number | - | - | 0 to 1 | yes | Chest fullness. |
| head | number | multiplier | - | above 0 | yes | Head size. |
| skin | colour | - | - | `#RRGGBB` | yes | Skin colour. |
| hairStyle | string | - | - | a style in the hair file | yes | Hair style. |
| hairColor | colour | - | - | `#RRGGBB` | yes | Hair colour. |
| beard | enum | - | - | none, stubble, full | yes | The beard, drawn as the hair file's `<beards>` says. |

#### ranges

What a colonist's body is rolled from when he is made. It holds one element for each of a body's eight numbers, named as `base` names them: `height`, `legs`, `shoulders`, `hips`, `girth`, `muscle`, `chest`, `head`. All eight are required. Girth and muscle are drawn first, and each other number is `from + u^power * (to - from)` for an even draw `u` from 0 to 1, plus its `girth` and `muscle` times the girth and muscle drawn.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| from | number | the number's own | - | - | yes | The least an even draw gives. |
| to | number | the number's own | - | at least `from` | yes | The most. |
| power | number | - | 1 | above 0 | no | Above 1 leans the draws toward `from`: the Human's girth is 1.25 and chest 1.6, so most people are lean. |
| girth | number | per unit of girth | 0 | - | no | Added for each unit of the girth drawn. Not on `<girth>` or `<muscle>`. |
| muscle | number | per unit of muscle | 0 | - | no | Added for each unit of the muscle drawn. Not on `<girth>` or `<muscle>`. |

Height and head stay above 0 and legs between 0 and 1 over the whole of what can be drawn.

#### palette

The colours a roll picks from, each as likely as the next. Two are required: `name="skin"` and `name="hair"`.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | enum | - | - | skin, hair | yes | Which palette. |
| colors | list of colours | - | - | 1 to 255 of `#RRGGBB`, separated by spaces | yes | The colours. A body keeps its colour's place in the list, so adding to the end leaves every body as it was. |

#### head

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| rimLod | number | pixels per metre | 0 | 0 or more | no | The density the head, the ears, and the hair masses first have a rim at. |
| toneLod | number | pixels per metre | 0 | 0 or more | no | The density they are first shaded at. |

#### width, radius, depth

A named value that parts, later named values, and the skeleton's seams refer to. The three element names read the same way; pick the one that says what the value is. A name is letters and digits with a letter first, and it may be used only below where it is written.

Each has exactly one of `value`, `from`, and `between`.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique | yes | The name. |
| value | number | metres | - | - | one of three | A constant. |
| from | string | - | - | a body length or an earlier name | one of three | Another value, times `times`. |
| times | number | multiplier | 1 | - | no | With `from`. |
| between | string | - | - | two names | one of three | From the smaller of the two times `low` to the larger times `high`, by how far along `by` is. |
| low | number | multiplier | - | - | with between | See `between`. |
| high | number | multiplier | - | - | with between | See `between`. |
| by | enum | - | - | girth, muscle, chest | with between | The body number that picks the point between. |
| girth | number | metres | 0 | - | no | Added times the body's girth. Not with `between`. |
| muscle | number | metres | 0 | - | no | Added times the body's muscle. |
| chest | number | metres | 0 | - | no | Added times the body's chest. |
| scale | enum | - | none | limb, trunk | no | Multiplies the sum by the proportions' `limbThickness` or `trunkDepth`. |

A body with a lying clip must name a value `backDepth`: a lying figure rests on its back at that height. A body with a seated clip must name a value `thighTop`: a seated figure's hips rest that far over the seat.

#### part

One for every bone, no more and no fewer. A part is a loft: cross-sections along the bone, each a rounded shape with a half-width across the figure and a half-depth front to back.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| bone | string | - | - | a bone of the skeleton | yes | The bone the part is on. |
| exponent | number | - | 2 | at least 1 | no | The cross-section's shape: 2 is an ellipse, larger is squarer. |
| roundStart | bool | - | false | true, false | no | Rounds the part's start. |
| roundEnd | bool | - | false | true, false | no | Rounds the part's end. |
| rimLod | number | pixels per metre | 0 | 0 or more | no | The density the part first has a rim at. |
| toneLod | number | pixels per metre | 0 | 0 or more | no | The density the part is first shaded in two tones at. |

Children: two or more `<key>`, in ascending order from 0 to 1.

#### key

One cross-section.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| at | number | fraction | - | 0 to 1 | `at` or `spine` | Where along the part: 0 its start, 1 its end. |
| spine | number | share | - | - | `at` or `spine` | On the spine's part only: the key sits at this share of the spine, measured from the root joint, whatever the body's height. |
| width | value | metres | - | - | with depth | Half-width across the figure. |
| depth | value | metres | - | - | with width | Half-depth front to back. |
| radius | value | metres | - | - | instead of width and depth | Both at once, for a round section. |
| forward | value | metres | 0 | - | no | Moves the section's centre toward the part's front. |
| scale | enum | - | none | limb, trunk | no | Scales both width and depth. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density the key is first used at. A part's first and last keys take none, so every level lofts the whole bone. |

Each of `width`, `depth`, `radius`, and `forward` also takes the suffixes `Girth`, `Muscle`, `Chest` (a number of metres added times that body number) and `Scale` (`limb` or `trunk`, for that one value): `depthGirth="0.03"`, `depthScale="trunk"`.

A value is one of:

| Form | Example |
|---|---|
| a number | `0.075` |
| a name | `knee` |
| name times a factor | `hipHalf*0.62` |
| name plus or minus a constant | `knee+0.004`, `shoulderOffset-0.012` |
| name times a factor, plus or minus a constant | `thighTop*1.7+0.03` |
| a mix of two names | `mix(thighTop,knee,0.45)`: 0.45 of the way from the first to the second |

A name is a body length or a value named earlier in the file. A named value already carries its own scale.

### Clips file

A clip is a named pose or cycle. Each `<drive>` sets one channel of the skeleton, and drives on one channel add. There are no versions of a clip per facing.

```xml
<Clips>
  <clip name="stand" period="4">
    <drive channel="lean" offset="2"/>
    <drive channel="arm.out" offset="9" perGirth="9"/>
  </clip>
  <clip name="walk" stride="1.454">
    <drive channel="leg.swing" side="alternate" offset="2" fn="triangle" amp="25"/>
    <drive channel="leg.bend"  side="alternate" offset="5" fn="halfsine" power="1.2" amp="62" phase="0.25"/>
  </clip>
  <clip name="sleep" period="4.5" lying="true" expression="asleep">
    <drive channel="rootPitch" offset="90"/>
  </clip>
</Clips>
```

The file must have a clip named `stand`, the pose of a figure doing nothing. The game asks for `walk` while a figure moves, and otherwise for the clip its action (`<action motion="work">`) or the item it is using ([usePose](asset-definitions.md#usepose)) names.

#### clip

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique | yes | What the game, an action, or a use pose asks for. |
| period | number | seconds | - | above 0 | `period` or `stride` | Seconds a cycle. A clip whose drives have only offsets is a held pose, and any period does. |
| stride | number | leg lengths | - | above 0 | `period` or `stride` | Ground covered a cycle, in leg lengths (the first two bones of a limb on the root joint), so a short person steps faster. The clip runs on distance walked. |
| lying | bool | - | false | true, false | no | The figure lies down: it rests on its back, is placed by its head, and its limbs are drawn at their true reach. |
| seated | bool | - | false | true, false | no | The figure sits: its hips rest on what the item's use pose names (`on`), a thigh's thickness over it, and each leg is bent so its foot is on the ground, whatever the body. A clip is lying or seated, not both. |
| hands | enum | - | - | pinned | no | The arms are solved so the hands rest on the surface the use pose's `hands` part gives. |
| expression | string | - | - | an expression in the face file | no | A face the clip forces. |

#### posture

A stance a mood gives, laid over whatever clip plays. Children: `<drive>`, with `channel`, `offset`, `perGirth`, and a `side` of left, right, or both.

```xml
<posture name="upset" expression="upset" walk="stomp">
  <drive channel="lean" offset="4"/> <drive channel="headPitch" offset="4"/>
  <drive channel="arm.bend" offset="70"/> <drive channel="arm.out" offset="40"/>
</posture>
```

A channel the posture drives takes the posture's value in place of the clip's; one it leaves is the clip's. `lean`, the head channels, and the shoulder channels are taken over every clip. A limb's channels are taken only over `stand`, so a worker keeps his hands where they are. A posture's own `walk` is played whole, with nothing laid over it. Over another clip with a stride (`carry`), a changed `lean` is added to the legs' swing, so the feet stay where the clip has them. A lying clip takes none of it, and a posture may not drive `rootHeight`, `rootForward`, or `rootPitch`. Which posture a figure holds is the def's [postures](#postures) table.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique among postures; not `none` or `mood` | yes | What a `<when>` row names. |
| expression | string | - | none | an expression in the face file | no | The face it brings. A clip's own expression comes first. |
| walk | string | - | `walk` | a clip with a `stride`, not lying or seated, and no `hands` | no | The clip it moves by in place of `walk`. Carrying something in both arms it moves by `carry` all the same. A creature's speed does not change with its posture, so a shorter stride is a quicker step. |

#### drive

A drive's value is `offset + amp * fn(freq * phase + phase offset) + perGirth * girth`, where the clip's phase runs 0 to 1 over a cycle.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| channel | string | - | - | a channel, below | yes | What it sets. |
| side | enum | - | both | left, right, both, alternate | no | On a limb's channel only. `alternate` is the left as written and the right half a cycle later. |
| offset | number | the channel's | 0 | - | no | The held value. |
| fn | enum | - | - | sine, triangle, halfsine | no | The wave. `halfsine` is a sine's positive half and then 0: a foot that lifts and plants. |
| amp | number | the channel's | 0 | - | no | The swing about the offset. Needs `fn`. |
| freq | number | - | 1 | - | no | Waves a clip cycle. Needs `fn`. |
| phase | number | cycles | 0 | - | no | Where in its cycle the wave starts. Needs `fn`. |
| power | number | - | 1 | above 0 | no | A `halfsine` only: raises the wave to this power, which sharpens it. |
| perGirth | number | the channel's | 0 | - | no | Added times the body's girth (a heavier person holds the arms further out). |

#### Channels

| Channel | Unit | Meaning |
|---|---|---|
| `lean` | degrees | The spine tips forward about the hips. |
| `sway` | degrees | The trunk tips toward his left about the hips, with the head and arms. The legs stay as they are. Not for a posture, nor a clip with `hands="pinned"`. |
| `rootHeight` | metres | Hips above the ground. Not set: the lowest foot stands `footClearance` above the ground. |
| `rootForward` | metres | Hips moved along the figure's front. |
| `rootPitch` | degrees | The whole figure pitched back about the hips; 90 lies it on its back. |
| `headPitch`, `headRoll`, `headYaw` | degrees | Nod down, tilt toward the left shoulder, turn left. |
| `shoulderDrop`, `shoulderForward` | metres | Both shoulders lowered, or brought forward. |
| `<limb>.swing` | degrees | The limb's first bone forward from straight down. |
| `<limb>.bend` | degrees | The bend at its middle joint. |
| `<limb>.out` | degrees | The first bone out to the side. |
| `<limb>.lowerOut` | degrees | The second bone's own out angle. Not set: `out` times the limb's `lowerOutShare`. |
| `<limb>.inward` | - | The second bone's direction pulled toward the body's middle by this much. |

`<limb>` is a limb's name in the skeleton: `leg.swing`, `arm.bend`.

### Face file

The feature shapes are fixed in the game. The file sets colours, how the face is cheated toward the viewer, the detail each feature needs, and the expressions.

```xml
<Face featureScale="1.3" lift="28" tip="6" fringe="52"
      whiteColor="#F6EEDD" irisColor="#2B1A12" blushColor="#D9765A" mouthColor="#6A2C22">
  <feature name="iris" lod="24"/>
  <feature name="mouth" lod="48"/>
  <expression name="content" eye="open"   brow="26 25.5 18" mouth="smile" blush="0.45"/>
  <expression name="asleep"  eye="closed" brow="25 24 17"   mouth="small" blush="0.4"/>
</Face>
```

#### Face

All are required but `eyeLevelFringe`.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| featureScale | number | multiplier | - | above 0 | yes | Enlarges the eyes and brows about their centres. |
| lift | number | degrees | - | - | yes | How far features near the front of the face slide up the head while the figure faces the viewer. The view looks down on a head, so without this a face is mostly hidden. It eases to nothing as the figure turns away or lies down. |
| tip | number | degrees | - | - | yes | How far the head tips back while the figure faces the viewer, easing off the same way. |
| fringe | number | degrees | - | - | yes | The elevation a hair edge across the forehead is raised to while he faces the viewer, to clear the brows. |
| eyeLevelFringe | number | degrees | none | - | no | Front view only: the elevation a hair edge across the forehead goes to. A higher edge comes three quarters of the way down to it, so the hair is no sliver along the crown, and a lower one goes all the way up, clear of the brows. Not set, the edge stays where the style has it. A helmet's edge is not moved. |
| whiteColor | colour | - | - | `#RRGGBB` | yes | Eye whites and glints. |
| irisColor | colour | - | - | `#RRGGBB` | yes | Irises. |
| blushColor | colour | - | - | `#RRGGBB` | yes | Cheeks. |
| mouthColor | colour | - | - | `#RRGGBB` | yes | Mouth. |

#### feature

A feature with no row is drawn at every level.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | enum | - | - | blush, eyeWhite, iris, glint, lash, brow, mouth, nose, ears | yes | The feature. `lash` is the lash and closed-eye lines. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first drawn at. |

#### expression

The file must have one named `content`, the face of a figure nothing gives another.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique | yes | What a clip's or a posture's `expression` names. |
| eye | enum | - | - | open, closed, happy, lidded, angry, shut | yes | The eye shape: `closed` a level line (asleep), `happy` an arch, `lidded` half shut, `angry` open under a heavy brow, `shut` screwed tight. |
| brow | number list | degrees | - | three numbers | yes | The brow's elevation at its inner end, middle, and outer end. |
| mouth | enum | - | - | smile, small, open, flat, frown, grimace | yes | The mouth shape. `open` shows teeth in a laugh, `grimace` clenched. |
| blush | number | opacity | 0 | 0 to 1 | no | How strongly the cheeks show. |

### Hair file

Hair is paint on the skull above a lower edge, plus lumps hung on the head, plus (long hair) a fall down the back. The file also holds the two beards. Every style in the file is one a new colonist can be rolled with, so a style added here appears in the game with nothing else changed.

```xml
<Hair>
  <edge name="back">
    <at bearing="0" low="54"/>
    <at bearing="85" low="11"/>
    <at bearing="180" low="-26"/>
  </edge>
  <style name="Bun" label="Hair in a Bun" ears="true">
    <cover edge="back"/>
    <shadow lod="48"/>
    <edgeLine lod="48"/>
    <shine lod="48"/>
    <marks kind="radial" lod="96"/>
    <mass bearing="180" elevation="62" reach="1.1" radii="0.058 0.058 0.058" lod="24"/>
  </style>
  <beards chance="0.45" fullShare="0.5">
    <stubble halfWidth="75" top="-6" drop="52" taper="0.2" hairShare="0.4" lod="48"/>
    <full halfWidth="75" top="-6" drop="57" taper="0.2" lod="24">
      <mass bearing="0" elevation="-38" reach="1.05" radii="0.06 0.045 0.065" lod="24"/>
    </full>
  </beards>
</Hair>
```

#### edge

A cover's lower edge: its elevation by bearing round the head. The two sides of the head match, so rows run from the front (0) to the back (180). An edge is written before the style that uses it.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique | yes | What a `<cover>` names. |

Children: two or more `<at bearing low>` rows in ascending bearing, the first at 0 and the last at 180. `bearing` and `low` are degrees, both required; `low` is the edge's elevation there, and the edge eases between rows.

#### style

The file has one or more, and at least one has a `weight` above 0. A colonist keeps his style's name, so the styles can be put in any order, and a style can be added anywhere. A colonist whose style is taken out of the file is drawn with no hair, and the log says so.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique | yes | What a body's `hairStyle` names. |
| label | string | - | name | - | no | Display name. |
| ears | bool | - | false | true, false | no | `true` shows the ears; `false` means the hair covers them. |
| weight | number | - | 1 | 0 or more | no | The style's share of the styles a new colonist is rolled from. 0 keeps it out of the roll. |
| beard | bool | - | true | true, false | no | `false` keeps a rolled colonist with this style clean-shaven. |

Each thing a style is drawn from is its own child element with its own `lod`. One that is not written is not drawn.

| Element | Attributes | Draws |
|---|---|---|
| `<cover>` | edge (required, an edge name), skinTint (0 to 1, default 1), partDrop (degrees, default 0), lod | The hair colour painted on the skull above the edge. `skinTint` is the share of the hair's colour in it, the rest the skin: under 1 is hair cropped close. `partDrop` lowers the edge by that much on the head's left and raises it on its right, a side parting. |
| `<shadow>` | lod | The cover's shadow on the forehead. Needs a cover. |
| `<edgeLine>` | lod | A darker line along the cover's edge. Needs a cover. |
| `<shine>` | lod | A highlight on the cover. Needs a cover. |
| `<marks>` | kind (`radial`, `side`, `centre`, `whorl`), lod | Strand lines: `radial` from the edge all round toward the crown, `side` a side parting, `centre` a centre parting over the crown, `whorl` a spiral at the back of the crown. Needs a cover. |
| `<mass>` | bearing, elevation (degrees, required), reach (default 1), radii (three numbers, required), eyeLevelRadii (three numbers), lod, blend | An ellipsoid of hair (a bun). Repeatable. Its centre is in the direction given from the head's centre, at `reach` times the head's surface; `radii` are across, front, and up in metres, before the body's head scale. `eyeLevelRadii` (default `radii`) are the same in the front view only, where a mass behind the head has to be wider than the head by more than their two outlines to show as hair. Masses that touch are drawn as one shape. `blend="true"` (default false) is for a mass that runs into the hair on the skull: no rim is drawn where it lies over the head. |
| `<fall>` | length (metres, required), lod; two or more `<key at width depth>` children | Hair down the back: a sheet from the back of the skull to `length` below the head joint (the top of the neck bone), lying on whatever the back wears. A key is its half-width and half-depth in metres at `at`, from 0 at the skull to 1 at its end, in ascending order. One a style at most. |

A helmet hides the cover and every mass above its edge; a fall shows below it.

#### beards

Required, once. A new colonist whose style allows a beard has one `chance` of the time, and `fullShare` of those are full, the rest stubble.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| chance | number | share | - | 0 to 1 | yes | The share of new colonists with a beard, among styles that allow one. |
| fullShare | number | share | - | 0 to 1 | yes | The share of beards that are full. |

Children: one `<stubble>` and one `<full>`, both required. Each is a band painted across the jaw, and may hold `<mass>` elements as a style does, which hang under the chin and are drawn behind the head, and are not drawn in the front view, where the band runs on to the chin. A beard's `<mass>` takes no `blend` and no `eyeLevelRadii`.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| halfWidth | number | degrees | - | above 0, at most 120 | yes | How far round the head from the chin the band reaches, either side. |
| top | number | degrees | - | - | yes | The elevation of its upper edge at its ends. |
| dip | number | degrees | 0 | - | no | How far the upper edge dips under the mouth. |
| eyeLevelDip | number | degrees | 0 | - | no | Front view only: added to `dip`, since an edge at one elevation is a straight line there. |
| drop | number | degrees | - | above 0 | yes | How far below `top` its lower edge is at the chin. |
| taper | number | - | 0 | 0 to under 1 | no | Narrows the band toward the chin. |
| hairShare | number | share | 1 | 0 to 1 | no | The share of the hair's colour in it, the rest the skin: stubble is under 1. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first drawn at. |

## Examples

The Human's def, without its `<creature>` block:

```xml
<AssetDefinitions>
  <AssetDef>
    <defName>Human</defName>
    <assetType>figure</assetType>
    <figure skeleton="skeleton.xml" body="body.xml" clips="clips.xml" face="face.xml" hair="hair.xml" shade="0.76">
      <tessellation ringPoints="6 6 8 12 16" roundEndRings="0 0 1 2 2" midStations="0 0 0 1 1"
                    lumpPoints="8 10 16 24 30" coverColumns="8 12 24 40 60" coverRows="1 1 2 3 3"
                    clothColumns="4 4 4 8 8" clothSteps="0 1 1 2 2" clothCurve="6 6 2.5 0.5 0.5"/>
    </figure>
    <detailLevels>4, 8, 24, 48, 96</detailLevels>
    <outfit name="Settler">
      <wear garment="Shirt"/>
      <wear garment="Trousers"/>
      <wear garment="Shoes"/>
    </outfit>
  </AssetDef>
</AssetDefinitions>
```

What its tags let in at each level:

| Level (pixels per metre) | Drawn |
|---|---|
| 4 and 8 | Flat parts in their outermost colour, the hair cover, the shirt, trousers, and shoes. No rims. |
| 24 | Every rim; two tones on the torso, neck, and head; seams; eyes as iris dots; ears; the bun; the belt; the open collar. |
| 48 | Each limb part's middle key and its lit tone; eye whites, lash lines, brows, mouth, nose; the hair's forehead shadow, edge line, and shine; the shirt's button line; the belt buckle. |
| 96 | Blush, eye glints, the hair's strand marks. |

## Validation errors

These go into the validation report, which the asset manager shows, as errors against the def. The figure is not loaded.

| Message | Cause |
|---|---|
| `a figure def (<assetType>figure</assetType>) has a <figure>` | A figure def with no `<figure>`. |
| `<figure> is for a figure def (<assetType>figure</assetType>)` | `<figure>` on a def of another type. |
| `<figure> names its %s file` | One of the five file attributes is missing. |
| `the %s file is outside the def's folder (%s)` | A file path leaves the folder. |
| `%s has an unknown attribute '%s'`, `%s has an unknown element <%s>` | An attribute or element this page does not list. |
| `%s needs a '%s'` | A required attribute is missing. |
| `%s: '%s' is not a number (%s)`, `%s: '%s' is not #RRGGBB (%s)`, `%s: '%s' is true or false (%s)` | A value of the wrong kind. |
| `%s: '%s' is a number of pixels a metre, 0 or more` | A negative level-of-detail tag. |
| `a def with a <figure> has a <detailLevels>, which must list ...` | `<detailLevels>` is missing or breaks its rule. |
| `<detailLevels> lists the reference density, 24, which the selection outline is cut at (%s)` | The list has no 24. |
| `<figure> has a <tessellation>` | No `<tessellation>`. |
| `<tessellation>: '%s' is one whole number a detail level (%zu), each %d to %d (%s)`, and `one number` for `clothCurve` | A list of the wrong length, or a number out of range. |
| `<Skeleton> has exactly one <%s>` | No, or more than one, root, spine, or head. |
| `%s: '%s' names '%s', which is no body length` | A `length` or `across` that is not one of the twelve. |
| `%s has three bones` | A limb with more or fewer. |
| `%s: a limb's third bone has 'end' foot or straight, and its first two none` | `end` missing or misplaced. |
| `%s: 'eyeLevelUp' is for a limb on the spine's top joint` | It is on a leg, where it would do nothing. |
| `%s: 'eyeLevelOut' is for a bone whose 'end' is foot` | It is on another bone, where it would do nothing. |
| `the bone '%s' is named twice` (also joint, limb) | A repeated name. |
| `<part bone="%s">: the skeleton has no such bone`, `... is written twice`, `the bone '%s' has no <part>` | Parts and bones do not match one to one. |
| `<part bone="%s"> has at least two keys` | Under two keys. |
| `<part bone="%s">: its first and last keys have no 'lod', so every level lofts the whole bone` | A tag on an end key. |
| `<part bone="%s">: its keys run from 0 to 1 in ascending order` | Keys out of order or out of range. |
| `<part bone="%s">: a key has 'radius', or 'width' and 'depth'` | A key with both, neither, or one of the pair. |
| `<part bone="%s">: only the spine's part places a key by 'spine'` | `spine` on another part's key. |
| `%s names '%s', which is no body length and no value named before it` | A value uses a name not yet written. |
| `<proportions>: '%s' is above 0` | A proportion of 0 or less. |
| `<Body> has a <ranges>, what a body is rolled from`, `<ranges> has a <%s>` | The ranges, or one of the eight, missing. |
| `%s: 'to' is at least 'from', and 'power' is above 0` | A range written backwards, or a power of 0 or less. |
| `<ranges>: <height> and <head> stay above 0, and <legs> is a share between 0 and 1` | A range that could roll a body with no height, no head, or no trunk. |
| `<base>: '%s' is %g, and <ranges> rolls it from %g to %g` | A base body that nobody could be rolled as. |
| `<Body> has one <palette name="%s"> of 1 to 255 colours`, `%s: a palette is skin or hair`, `%s: '%s' is not #RRGGBB` | A palette missing, written twice, empty, or of another name, or a colour that is not one. |
| `%s: a <mass>'s three radii are above 0`, `... 'reach' is above 0` | A hair mass with no size, or at no distance. |
| `%s has one of 'value', 'from', and 'between'` | A named value with none or several. |
| `a clip is lying, so the body names a value 'backDepth'` | A lying clip and no `backDepth`. |
| `a clip is seated, so the body names a value 'thighTop'` | A seated clip and no `thighTop`. |
| `is lying or seated, not both` | A clip with both flags. |
| `<base>: '%s' is no hair style` | The base body's style is not in the hair file. |
| `%s has a 'period' (seconds a cycle) or a 'stride' (leg lengths a cycle)` | A clip with both or neither. |
| `%s: '%s' is no channel of the skeleton` | An unknown channel, or a limb the skeleton lacks. |
| `%s: only a limb's channel has a 'side' (%s)` | `side` on a body channel. |
| `%s: 'amp', 'freq', 'phase', and 'power' shape a wave, so the drive needs an 'fn' (%s)` | A wave attribute with no `fn`. |
| `%s: 'power' is a halfsine's (%s)` | `power` on another wave. |
| `<Clips> has a clip named stand, the pose of a figure doing nothing` | No `stand`. |
| `<clip name="%s">: '%s' is no expression of the face` | A clip's expression is not in the face file. |
| `<posture name="%s">: '%s' is no expression of the face` | A posture's expression is not in the face file. |
| `<posture name="%s" ...>: 'walk' is a clip with a stride, on its feet and its hands free (%s)` | A posture's `walk` is no clip, or one that is timed, lying, seated, or holding. |
| `%s: a posture is a held stance, so its drives have no '%s'` | `fn`, `amp`, `freq`, `phase`, or `power` on a posture's drive. |
| `%s: a posture's drive is for the left, the right, or both, not alternate` | `side="alternate"` on a posture's drive. |
| `%s: none and mood are not names a posture can have (...)` | A posture named `none` or `mood`. |
| `<when ...> is never reached: a <when> before it matches whenever it would` | A row repeated, or after a row that covers it. |
| `<when ...> has a 'posture': none, or a <posture> of the figure's clips` | A row with no `posture`. |
| `[%s] <postures>: <when band="%s"> names no mood band (%s), so it never matches` | A band `mood.xml` lacks; reported with the config's errors. |
| `[%s] <postures>: <when feeling="%s"> names no feeling, so it never matches` | A feeling the thoughts config lacks; reported with the config's errors. |
| `<when ...> has a 'feeling' and a 'withinGameMinutes' above 0, or neither` | One without the other, or no time. |
| `%s: a posture leaves the root to the clip it is laid over` | A posture drives a root channel. |
| `%s: a posture has no sway, which would take the hands off a worktop; its walk may have` | A posture drives `sway`. |
| `%s: a clip with its hands pinned has no sway, which would take them off the worktop` | A clip with `hands="pinned"` drives `sway`. |
| `<when posture="%s"> is none, or a <posture> of the figure's clips` | A row of the def's table names a posture the clips file lacks. |
| `<figure> has one <postures> at most` | A second table. |
| `'eye' is open, closed, happy, lidded, angry, or shut (%s)`, `'mouth' is smile, small, open, flat, frown, or grimace (%s)` | An unknown eye or mouth shape. |
| `<Face> has an expression named content, the face of a figure nothing gives another` | No `content`. |
| `%s is no feature of a face (blush, eyeWhite, iris, glint, lash, brow, mouth, nose, ears)` | An unknown feature name. |
| `%s has rows of ascending bearing, the first at 0 and the last at 180` | A hair edge's rows break the rule. |
| `%s: '%s' is no <edge> written before it` | A cover names an edge that is missing or written after the style. |
| `%s: <%s> is drawn on a <cover>` | A shadow, edge line, shine, or marks on a style with no cover. |
| `%s: 'weight' is 0 or more`, `%s: a <cover>'s 'skinTint' is a share of the hair's colour, 0 to 1` | A style's weight or tint out of range. |
| `%s: a <marks> 'kind' is radial, side, centre, or whorl (%s)` | An unknown kind of marks. |
| `%s: a <fall> has two or more <key>s of ascending 'at', the first at 0 and the last at 1`, `%s: a <fall>'s 'length' and its keys' 'width' and 'depth' are above 0` | A fall with too few keys, keys out of order, or no size. |
| `<Hair> has a <style> whose 'weight' is above 0, or nobody could be rolled one` | Every style's weight is 0. |
| `%s: a beard's <mass> takes no '%s'` | `blend` or `eyeLevelRadii` on a mass of a beard. |
| `<Hair> has a <beards>`, `<beards> has a <%s>`, `<beards>: 'chance' and 'fullShare' are shares, 0 to 1` | The beards, or one of the two, missing; or a share out of range. |
| `%s: 'halfWidth' is above 0 and no more than 120, and 'drop' is above 0`, `%s: 'taper' is from 0 to under 1 and 'hairShare' from 0 to 1` | A beard's numbers out of range. |
| `<outfit name="%s">: '%s' is no garment def` | A `<wear>` names something that is not a garment. |
| `<outfit name="%s">: %s fits %s, not this figure` | The garment fits another figure. |
| `<outfit name="%s">: %s has no colour named '%s'` | A colour override names a colour the garment lacks. |
| `<outfit name="%s">: %s and %s clash: both cover the %s on the %s layer`, `<outfit name="%s">: %s and %s clash: both are worn on the %s` | Two of its garments cover one place on one layer, or both are on the back or the belt. |
| `<outfit name="%s"> wears %s twice` | An outfit names a garment once. |
| `<outfit name="%s">: one outfit has 'under' at most` | Two outfits written `under="true"`. |
| `<outfit name="%s">: its garments have more than one <hang>` | One hang an outfit, whichever garments they are in. |
| `<outfit name="%s">: its garments have more than one <pack>` | One pack an outfit. |
| `<figure> has one <wardrobe> at most` | Two wardrobes. |
| `<dye garment="%s">: 'shadeFactor' is from 0 to 1` | A factor that could take a colour out of range. |
| `<dye garment="%s">: 'shade' is another colour than 'color'` | The shade names the dyed colour itself. |
| `%s's '%s' is a shade of its main colour and takes no dye: dye 'main', and it follows` | The dye's `color` has a `shade` in the garment, so the dye would change nothing. |
| `<start outfit="%s"> is none of the figure's outfits` | A wardrobe start names no outfit of the def. |
| `<start outfit="%s">: 'weight' is above 0` | A weight of 0 or less. |
| `<dye garment="%s">: '%s' is not #RRGGBB` | A value that is no colour. |
| `<dye garment="%s"> has 'values', one colour or more` | A dye with nothing to draw from. |
| `<dye garment="%s">: it is no garment def` | The dye's garment is not a garment. |
| `<dye garment="%s">: %s has no colour named '%s'` | Its `color` or `shade` is not one of the garment's colours. |
