# Garments

## Summary

A garment is one thing a [figure](figures.md) wears: a shirt, trousers, a coat, a helmet, a pack. It says which clothing slot it is worn in, which decides what it can be worn with and what it is drawn over, and what type of garment it is. Cloth is [drawn](#drawings): flat SVG files, one for the front and one for the back of each part of the body it covers, which the game wraps round whoever wears it. Solid things are measured: a [piece](#piece) names a bone and covers it from one fraction along the bone to another, standing off the body by a distance in metres, and a [cap](#cap) or a [pack](#pack) is a shape set on it. Both fit any body without being redrawn, and one garment can have both. The game's own garments are drawn, but for the Backpack and the Breastplate's plates on the shoulders, arms, and shins.

A garment is an [asset definition](asset-definitions.md) with `<assetType>garment</assetType>`. A figure wears garments through the outfits on its own def.

Lengths are metres and colours are `#RRGGBB`. A garment is loaded whole or not at all: an element or attribute this page does not list is a load error, and a garment with any problem is left out and listed in the validation report.

## Where the files live

`assets/world/garments/<DefName>/<DefName>.xml`, one folder a garment: `assets/world/garments/Shirt/Shirt.xml`. A garment's drawings go beside its XML file. The game ships Underclothes, Shirt, Trousers, Shoes, Boots, LongCoat, PaddedJacket, Breastplate, Helmet, and Backpack.

## Elements

Children of `<AssetDef>`, beside `defName` and `label`.

### category and item

A garment is an item, one thing each, that a colonist can wear, carry in one hand or a pack, and keep in a container that takes clothing. So it needs these [asset definition](asset-definitions.md) elements as well, or it is a validation error and the garment is not loaded:

- `<category>Clothing</category>`
- `<item>`, with a `<stackSize>` of 1, which is also what one left out is

A `<handsRequired>` is 1 or left out. Give the garment a `<mass>` in kilograms in its `<item>`, and `<capabilities><carryable quantity="1"/></capabilities>` so that colonists can pick it up; one without either is loaded, with a warning. What a colonist wears doesn't count toward what they carry.

### garment

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| fits | string | - | - | a figure def's name | yes | The figure the garment is cut for. Its pieces name that figure's bones. |
| wornIn | string list | - | - | Underwear, Tops, Bottoms, Footwear, Midlayer, Belt, Outerwear, Hands, Neck, Face, Eyes, Head | yes, unless `onBack` is true | The [clothing slots](#what-can-be-worn-together) it fills, separated by spaces, each named once. The first also decides [what it is drawn over](#what-is-drawn-over-what). |
| onBack | bool | - | false | true, false | no | It is worn on the back, which holds one thing and is no clothing slot: a pack. A garment can be on the back and in a slot too. |
| type | string | - | - | names with a `/` between two, each starting with a capital | no | Its branch in the [tree of types](#the-tree-of-types), from broad to narrow: `Coats/Bulletproof Coats`. Without one it is directly under its slot. A garment with no `wornIn` has none. |
| materialGroup | string | - | - | an [item group](asset-definitions.md#placement) with a material in it | yes | What the garment is made of: any material of this group. See [What it is made of](#what-it-is-made-of). |
| armour | bool | - | false | true, false | no | It is off its wearer while he is asleep, in a bed or on the ground, and back on when he gets up. He keeps it on to sit. Armour goes in any slot. |
| everyday | bool | - | true | true, false | no | Colonists may choose it by themselves. With `false`, as for a nightshirt or a hazmat suit, they wear it when an outfit or the player asks for it and no everyday clothes would do, or when they have nothing better, and take it off when that is over. |

Children: `<color>` (one or more, the first `<color name="main"/>`), any number of [`<effect>`](#effect), and at least one of `<piece>`, `<hang>`, `<cap>`, `<pack>`, `<shell>`, `<cover>`, and a [drawing](#drawings) in its folder, with a `<slot>` where the drawing needs one. A `<garment>` on a def of another type is a load error.

#### What it is made of

Each garment is made of one item, its material, and takes its main colour from it. A Shirt has `materialGroup="cloth"`, so one Shirt def is a Rust Linen shirt or a Reed Cloth one, and the game lists it as "Shirt, Rust Linen (Ada's)". The garment knows no cloth by name.

A material is any item def in the group, with a `<color>` in its `<item>`. Anything else in the group, such as an ore boulder a mod puts in `metal`, is there for its placement. This file alone is a new cloth, which every cloth garment can be made of. Put it in a folder of its name, `assets/world/materials/TealSilk/TealSilk.xml`:

```xml
<AssetDefinitions>
  <AssetDef>
    <defName>TealSilk</defName>
    <label>Teal Silk</label>
    <assetType>procedural</assetType>
    <generator>
      <scriptPath>@shared/bolt.lua</scriptPath>
    </generator>
    <item>
      <stackSize>10</stackSize>
      <mass>0.3</mass>
      <color name="Teal">#1F7F7A</color>
    </item>
    <placement>
      <groups>
        <group>cloth</group>
      </groups>
    </placement>
  </AssetDef>
</AssetDefinitions>
```

The script draws the item itself, a bolt in the item's `<color>`. To land settlers in the cloth, add it to the figure's [wardrobe](figures.md#wardrobe). The shipped groups:

| Group | Materials | Garments |
|---|---|---|
| cloth | Reed Cloth, which colonists weave, and the cloth settlers bring: Rust, Ochre, Sand, and Cream Linen; Slate, Plum, and Brick Cotton; Moss, Charcoal, Brown, and Taupe Wool; Navy, Khaki, and Olive Twill; Blue Denim | Underclothes, Shirt, Trousers, LongCoat, PaddedJacket |
| leather | Leather | Shoes, Boots |
| metal | Steel | Breastplate, Helmet |
| canvas | Canvas | Backpack |

Nothing in the game makes any of these but Reed Cloth yet. They are in `assets/world/materials/`.

A recipe that makes a garment takes its material, and the garment is made of whichever cloth went in. This input is four of any one cloth, and the player reads it as "Any Cloth":

```xml
<inputs>
  <input group="cloth" count="4"/>
</inputs>
```

An input has a `thing` or a `group`, not both. A group's input takes the group's materials a colonist can carry, those with `<carryable/>` in their `<capabilities>`. All of one garment comes from one of them, and an order can name which. A recipe can have other inputs that name a `thing`, and more than one input of its group, but not two groups. These are load errors that name the recipe: a group nothing is in, one with no material to carry, and a garment made from no material of its `materialGroup`.

#### What can be worn together

Each clothing slot holds one garment, and so does the back. Two garments clash when they share a slot or are both on the back, and that is the whole rule. A shirt (`Tops`) goes under a breastplate (`Midlayer`), and the breastplate under a coat (`Outerwear`). Two coats clash. A dress (`Tops Bottoms`) clashes with a shirt and with trousers.

| Slot | Holds |
|---|---|
| Underwear | Underclothes, one garment for the whole body, socks included |
| Tops | T-shirts, shirts |
| Bottoms | Trousers, shorts, skirts |
| Footwear | Shoes, boots |
| Midlayer | Sweaters, waistcoats, breastplates |
| Belt | Plain belts, tool belts, holsters |
| Outerwear | Coats, jackets |
| Hands | Gloves, gauntlets |
| Neck | Scarves |
| Face | Masks |
| Eyes | Goggles, glasses |
| Head | Caps, wool hats, helmets |

Putting a garment on takes off every garment it clashes with. An outfit whose garments clash is a load error.

A slot is what the garment says, not what its pieces reach. Boots reach up the shin and are only Footwear, or they would clash with trousers. These are other slots than the ones a [drawing](#drawings) is named for, which are parts of the body.

The shipped garments:

| Garment | Worn in | Type | Armour |
|---|---|---|---|
| Underclothes | Underwear | none | no |
| Shirt | Tops | Shirts | no |
| Trousers | Bottoms | none | no |
| Shoes | Footwear | none | no |
| Boots | Footwear | none | no |
| Breastplate | Midlayer | Armour | yes |
| LongCoat | Outerwear | Coats | no |
| PaddedJacket | Outerwear | Jackets | no |
| Helmet | Head | Helmets | yes |
| Backpack | the back | none | no |

#### The tree of types

Each slot has a tree of the garments that go in it, from broad to narrow, for a player to pick clothes from by the branch or by the garment. Nothing in the game shows it yet. It is built from the garments loaded, so there is no list to add to: a garment is under the branches its `type` names, and a branch is there because some garment names it. With this one in a mod,

```xml
<garment fits="Human" wornIn="Outerwear" type="Coats/Bulletproof Coats" materialGroup="cloth">
```

the tree for Outerwear is

```
All outerwear
  Coats
    Bulletproof Coats
      Red Bulletproof Coat
    Long Coat
  Jackets
    Padded Jacket
```

A garment goes by its `label`. At each level the branches come first and then the garments, each by name. Branches are one branch when their names are the same letter for letter, so write a shipped one as it is written here: Shirts, Armour, Coats, Jackets, Helmets. Each starts with a capital, or with a letter of an alphabet other than a to z. A garment in several slots is in the tree of each, under the same branches. A garment worn only on the back is in none.

#### On the ground

A garment with nobody in it, on the ground and in the asset manager, is drawn from the same drawings or pieces: seen from the front on the figure's base body, the arms held out a little, with nothing to draw or write for it. Through an open collar, an open coat, or a helmet's face shows the inside of its back, a good deal darker than the outside, so draw the back of anything that opens. A garment that is only a pack is seen from behind.

#### What is drawn over what

Along one bone only the outermost piece shows, and where no piece covers a bone the skin does. Drawn cloth is painted over the pieces, and what a drawing leaves open shows what is under it.

- The slots go from the body outward: Underwear, Tops, Bottoms, Footwear, Midlayer, Belt, Outerwear, Hands, Neck, Face, Eyes, Head. So a shirt is always tucked into the trousers, boots are over trousers, a belt is over a sweater and under a coat, and gloves are over sleeves. What is worn on the back alone is over them all.
- A garment in several slots goes by the first one it names. `Outerwear Footwear`, a suit with boots of its own, goes over a sweater; `Footwear Outerwear` would go under it.
- Within one garment, a piece's `over` decides.
- A piece or a drawing that overlaps one under it is pushed out until it clears it by 0.005 m, whatever its own `standOff` or `loose` says, so each only has to be right for the garment worn alone.
- A hang, a cap, a pack, and a shell are each sized from what is worn under them.

### effect

How much of something the garment holds off. Colonists use it to find clothes that are enough. An effect a garment doesn't name is one it doesn't help with, and an effect exists by being named, so a mod adds one by writing it here and in a clothing condition (`assets/config/outfits/conditions`). Nothing in the game reads them yet.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | each once in the garment | yes | The effect. The shipped one is `warmth`. |
| value | number | the effect's; degrees Celsius for `warmth` | - | any | yes | How much, before its material shifts it: an [`<item>`'s `<effect>`](asset-definitions.md#item). All that somebody has on adds up. A new effect does best in a unit worth about what a degree is, since one short of what's needed counts the same whatever it is of. |

### color

A named colour of the garment, which its pieces, decals, and drawings use. The first is `<color name="main"/>`, with nothing else: it is the colour of the garment's material. Every other one has a `shade` of main or a fixed `value`, one of the two.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique in the garment | yes | The colour's name. The first is `main`. |
| value | colour | - | - | `#RRGGBB` | no | A colour that is the same whatever the garment is made of, such as a leather belt's. |
| shade | number | - | - | above 0, at most 2 | no | Main's colour times this: under 1 darker, over 1 lighter. |

### Drawings

A drawing is an SVG file named for its slot, the part of the body it covers, and for its side. The name, in lower case, is all that connects it to the garment. Every `.svg` file in the garment's folder has to be one of these, and none is read from a folder inside it.

| Slot | Files | viewBox | Marks along it (y) |
|---|---|---|---|
| body | `body-front.svg`, `body-back.svg` | 0 0 200 260 | 0 neck base, 50 shoulders, 105 chest, 165 waist, 235 hips, 260 crotch |
| left-arm, right-arm | `left-arm-front.svg`, `left-arm-back.svg`, and so on | 0 0 100 240 | 30 shoulder joint, 140 elbow, 240 wrist |
| left-hand, right-hand | `left-hand-front.svg`, `left-hand-back.svg`, and so on | 0 0 100 140 | 0 wrist, 100 to 140 the fingertips; the front is the thumb edge |
| left-leg, right-leg | `left-leg-front.svg`, `left-leg-back.svg`, and so on | 0 0 100 330 | 30 hip joint, 180 knee, 330 ankle |
| left-foot, right-foot | `left-foot-top.svg`, `left-foot-sole.svg`, and so on | 0 0 100 180 | 0 heel, 40 ankle, 140 to 180 the toe |
| legs | `legs-front.svg`, `legs-back.svg` | 0 0 200 300 | 0 hips, 150 knee, 300 ankle |
| head | `head-front.svg`, `head-back.svg` | 0 0 200 200 | the head seen straight on, its seam a circle of 100 round the middle |

Trousers go on three slots: `left-leg`, `right-leg`, and `body` for the seat and the waistband. `legs` is one cloth that hangs round both legs, as a skirt or a coat's tail does. Its lowest drawn point is the hem, at the same place on a short leg as on a long one, and where it is open or shorter on one side its inside shows, darker, behind the legs. A garment that draws `legs` needs `body` cloth down to 260 above it, on each side that has a skirt, or what is worn under it shows over it at the waist. Tails hang behind only, so they are `legs-back.svg` alone and a `<slot>` with `sides="back"`.

The bottom of `body` lies over the top of `legs`: 235 on `body` is 0 on `legs`, and 260 is about 45. An open coat's front edges therefore meet when they have the same x at those two places. Draw the edge straight down from 235 on `body` and from 0 to 45 on `legs`, at one x, and let it slant or curve below that.

A helmet, a cap, or a headband goes on `head`, and one drawing fits every head. A point's distance from the middle is its angle from straight ahead (or straight behind), 100 to the quarter turn, so the crown is at the top edge and an ear at each side. On the line down the middle the brow is at 72, the eyes at 98, the mouth at 127, and the chin at 171, and on the back the nape is at about 133; the ears are at (0, 104) and (200, 104). What is outside that circle isn't drawn.

- The cloth is painted over the hair and the face. Leave the face open in the front drawing unless it is a mask; a nose guard is a strip in the opening.
- Hair that stands off the head goes when the place it grows from is covered: a bun at (100, 31) and a bob at (100, 133) on the back, a full beard's bulk at (100, 142) on the front. An ear goes when the front and the back both cover it. Long hair still comes out below.
- An edge that is level round the head is a curve on the drawing. Above y 100 it is higher on the page at the sides than in the middle, and below y 100 lower. A straight line across bends at the seam.
- A stroke along the edge of an opening is painted over the edge's outline, and one wider than about 3.5 units hides it.
- A mask (`Face`) goes under a helmet (`Head`) and shows only in the helmet's opening. A cap and a helmet are both on the head, so nobody wears the two.
- A wide brim can't be drawn: the cloth lies on the head, up to 0.3 m off it all round, and a brim stands out flat. The game has no brims yet.

A piece is painted over the drawn cloth of what is worn under its garment, and what its own garment draws there is painted over it. So the Breastplate's plates go over drawn trousers and sleeves. A `<cover>` is painted under all drawn cloth on the head.

A side is drawn as somebody facing it sees it, so on a front the wearer's left is at the right edge. The left and right edges are the seams where front and back meet. A line that crosses a seam at the same height on both runs on round the body, and one straight across an arm goes round it as a ring. The first 30 units of an arm or a leg climb the ball of the joint, and its whole top edge is one point there, the middle of the ball. A strip left empty at the top shows as a plain disc on the shoulder, and stripes across it become rings round that point.

- `data-color="trim"` on an element or a group gives it one of the garment's colours, the nearest one winning. It replaces the fill, or the stroke of a shape with no fill. A shape without one keeps the colour it is drawn in.
- `data-lod="48"` is the density it is first drawn at, as `lod` is on a piece.
- Colours are flat and opaque: no gradient and nothing part transparent. Write them as `#RRGGBB`, `#RGB`, or `rgb(r, g, b)`; of the names only black, white, gray, grey, red, green, blue, yellow, cyan, and magenta are read.
- A drawing is paths and basic shapes, in groups. Text, images, `<use>`, `<style>`, clip paths, masks, filters, dashes, and `fill-rule="evenodd"` are errors.
- A drawing stays within 10 units of its viewBox, comes to 4,000 points at most, and has no stroke wider than 40 units. What is past the viewBox isn't drawn. Wrapped on the body it is cut into pieces, whose corners come to 1,400 at most, and the outlined edge of a big shape counts four times, so a ragged edge uses that up soonest; small shapes that only show close up take a `data-lod`.
- Somebody in many garments all drawn nearly that fine can be too much to draw at the closest zoom: over 65,535 vertices. They are then drawn with the detail of a zoom further out, and the log says so once. Three layers and a hat, all that fine, are about the most that fit.
- A shape over 12% of the viewBox (5% on `head`) is cloth and gets an outline. A smaller one is a mark on it and gets none. At the default zoom the outline goes round the whole figure, with a faint line where cloth ends on bare skin; closer in it follows every edge of the cloth.

### slot

What a drawing can't say about its slot. A slot with files and no `<slot>` has the defaults.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | a slot from the table above | yes | The slot. |
| loose | one or two numbers | metres | 0.012 | each 0 to 0.3 | no | How far the cloth stands off the body, at the slot's start and its end. The start is the neck, shoulder, wrist (of a hand), hip, or heel. `head` takes one. |
| mirror | string | - | - | the other arm, hand, leg, or foot | no | This side is that one mirrored, its looseness too unless `loose` is given. |
| back | string | - | - | plain | no | For a slot with a front drawing and no back one: the back is the front's outline in the main colour, with no marks. An opening in the front is in it too, so an open coat needs a back drawing. |
| sides | string | - | - | front, back | no | Only this side is meant to have a drawing, which turns the warning about the other off. |
| bare | bool | - | false | true, false | no | This arm, hand, leg, or foot is meant to have no drawing, which turns the warning about it off. |

A jacket's folder holds `Jacket.xml`, `body-front.svg`, `body-back.svg`, `left-arm-front.svg`, and `left-arm-back.svg`:

```xml
<garment fits="Human" wornIn="Outerwear" type="Jackets" materialGroup="cloth">
  <color name="main"/>
  <color name="lapel" shade="0.5"/>
  <slot name="body" loose="0.028"/>
  <slot name="left-arm" loose="0.024 0.030"/>
  <slot name="right-arm" mirror="left-arm"/>
</garment>
```

Its `left-arm-front.svg`, a sleeve that stops short of the wrist, with a cuff:

```xml
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 240">
  <path data-color="main" d="M0,0 H100 V226 H0 Z"/>
  <path data-color="lapel" d="M0,212 H100 V226 H0 Z"/>
</svg>
```

A skirt's folder holds `Skirt.xml` and four drawings, with a waistband on `body`. Its hem is just above the knee, at 145:

```xml
<garment fits="Human" wornIn="Bottoms" materialGroup="cloth">
  <color name="main"/>
  <slot name="body" loose="0.014"/>
  <slot name="legs" loose="0.014 0.05"/>
</garment>
```

`legs` starts as loose as `body` ends, here 0.014, and its second number is how far the hem stands out. The two `body` drawings and the two `legs` ones:

```xml
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 260">
  <path data-color="main" d="M0,165 H200 V260 H0 Z"/>
</svg>
```

```xml
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 300">
  <path data-color="main" d="M0,0 H200 V145 H0 Z"/>
</svg>
```

The asset manager's front view of somebody sitting shows the inside of a skirt between the knees. The game looks down and never draws that, so there is nothing to fix.

### piece

A hard plate on one bone's part, such as a greave. A piece on a limb's bone is worn on both sides. Cloth is [drawn](#drawings), not made of pieces.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| bone | string | - | - | a bone of the figure it fits | yes | The bone covered. |
| from | number | fraction | - | 0 to 1, below `to` | yes | Where along the bone the piece starts; 0 is the bone's start. |
| to | number | fraction | - | 0 to 1, above `from` | yes | Where it ends. |
| standOff | number or two | metres | - | 0 or more | yes | How far the piece stands off the body. Two numbers are its start and its end, so a sleeve or a trouser leg can widen toward the cuff. |
| color | string | - | main | one of the garment's colour names | no | The piece's colour. |
| over | integer | - | 0 | -1, 0, 1 | no | Orders pieces of this one garment where they overlap along a bone: the higher is outside (a belt over a waistband). |
| lod | number | pixels per metre | 0 | 0 or more | no | The screen density the piece is first worn at. Below it the piece is not on the bone at all, and nothing stands off it. |

On the torso, fraction 0 is the bottom of the torso's part, below the hips, and 1 is the neck base.

Children: any number of the decals below.

### hang

The measured way to hang cloth from the hips over both legs. Draw a new skirt on the [`legs` slot](#drawings) instead. It is one shape wide enough to hold both legs wherever a pose puts them, and the legs under it are not drawn through it.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| from | string | - | - | the figure's root joint | yes | The joint it hangs from. It hangs over the limb mounted there. |
| hem | number | lengths of the limb's first bone | - | above 0, no more than 2 | yes | Where it ends, from the hip. 1 is the knee; past 1 it runs on down the shin. |
| standOff | number | metres | - | 0 or more | yes | How far it stands off the legs. |
| flare | number | - | 1 | 1 or more | no | How much wider the hem is than the legs it holds. |
| color | string | - | main | one of the garment's colour names | no | Its colour. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first worn at. |

Children: decals, placed by the fraction along the hang (0 its top, 1 its hem) and the bearing round it.

### cap

A rounded cap on the joint a bone starts at, one a side on a limb's bone: a pauldron on the upper arm. On a body whose limb there is wider than the cap, the cap grows in its own shape until it clears it. A garment worn over this one hides the cap when it covers the joint with a piece, or with a sleeve or a leg drawn front and back, as a coat's sleeve hides a pauldron. A drawing on one side alone doesn't. Nor does a skirt over a cap on the thigh: the skirt is painted over it and isn't widened for it, so the cap shows where it stands out past the cloth.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| bone | string | - | - | a bone of the figure it fits | yes | The bone whose start joint it sits on. |
| radii | three numbers | metres | - | each above 0 | yes | Its half-sizes: across, front to back, up. |
| shift | three numbers | metres | 0 0 0 | - | no | How far its middle is from the joint: out to the side, to the front, up. |
| color | string | - | main | one of the garment's colour names | no | Its colour. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first worn at. |

### pack

A box-like shape on the back, sat against whatever is worn under it. A garment with one has `onBack="true"`. It is put by to lie down or to sit: a figure asleep or seated wears none of it.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| bone | string | - | - | the figure's spine bone | yes | A pack is worn on the back. |
| from | number | fraction | - | 0 to 1, below `to` | yes | Where along the bone it starts. |
| to | number | fraction | - | 0 to 1, above `from` | yes | Where it ends. |
| halfWidth | number | metres | - | above 0 | yes | Half its width across the back. |
| halfDepth | number | metres | - | above 0 | yes | Half its depth out from the back. |
| color | string | - | main | one of the garment's colour names | no | Its colour. |
| trim | string | - | trim | one of the garment's colour names | no | The colour of its top, the ring round it, and the line down its back. |
| squareness | number | - | - | 2 to 8 | yes | How square its cross-section is: 2 is an ellipse, 8 nearly a box. The Backpack's is 3.6. |
| capTone | number | - | - | above 0, at most 2 | yes | Its top is the trim colour times this: above 1 lighter, below 1 darker. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first worn at. |
| trimLod | number | pixels per metre | 0 | 0 or more | no | The density its ring and back line are first drawn at. |

Children, each optional and drawn when it is there, in the trim colour:

- `<ring at width>`: a band round the pack. `at` is where along the pack, 0 its start and 1 its end; `width` is in metres, above 0. Both required.
- `<backLine from to width>`: a line down the middle of its back between two places along the pack, each 0 to 1; `width` in metres, above 0. All three required.

```xml
<pack bone="torso" from="0.44" to="0.98" halfWidth="0.15" halfDepth="0.085" squareness="3.6" capTone="1.25" trimLod="48">
  <ring at="0.62" width="0.014"/>
  <backLine from="0.62" to="0.2" width="0.02"/>
</pack>
```

### shell

Carries decals only, drawn over whatever the bone wears along its stretch: a pack's straps over a shirt or a coat. A garment worn over this one hides them when it covers the whole stretch with one piece, or with cloth drawn front and back, even open cloth: a coat hides a belt. One that covers only some of the stretch has them drawn over it.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| bone | string | - | - | a bone of the figure it fits | yes | The bone. |
| from | number | fraction | - | 0 to 1, below `to` | yes | Where along the bone its decals may show from. |
| to | number | fraction | - | 0 to 1, above `from` | yes | Where to. |
| standOff | number | metres | - | 0 or more | yes | How far its decals stand off what is worn under them. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first drawn at. |

Children: decals.

### cover

The measured way to make a helmet. Draw a new one on the [`head` slot](#drawings) instead. It replaces the hair's cover on the head with the garment's colour, down to a named edge, and hides the ears and the hair above that edge. One a garment.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| edge | string | - | - | an `<edge>` of the figure's hair file | yes | Where the cover ends round the head. |
| scale | number | - | 1 | 1 to 1.5 | no | How much larger the head under it is drawn. |
| color | string | - | main | one of the garment's colour names | no | Its colour. |
| trim | string | - | trim | one of the garment's colour names | no | The colour of its marks. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first worn at. |

Children, each optional and drawn when it is there. Each takes an optional `lod`; every other attribute is required, and widths are in metres, above 0.

- `<edgeLine width trimWidth>`: a dark rim along the edge, `width` wide, with a line of the trim colour `trimWidth` wide on it.
- `<ridge width tone to>`: a ridge from the brow over the crown and down the back of the head to the elevation `to` (degrees, -90 to 75; -30 is the nape), in the cover's colour times `tone` (above 0, at most 2).
- `<nasal drop width trimWidth>`: a bar from the edge at the brow down over the nose by `drop` degrees (above 0, at most 90), a dark bar `width` wide under a trim one `trimWidth` wide.

```xml
<cover edge="helmet" scale="1.07">
  <edgeLine lod="24" width="0.024" trimWidth="0.013"/>
  <ridge lod="48" width="0.024" tone="1.25" to="-30"/>
  <nasal lod="24" drop="32" width="0.036" trimWidth="0.024"/>
</cover>
```

### Decals

Marks on the surface of a piece, a hang, or a shell. A point is `fraction,bearing`: the fraction along the bone, and the bearing round it in degrees, 0 at the front and positive toward the figure's left. Points are separated by spaces.

A decal's `color` is one of the garment's colour names, `skin` (the wearer's skin, for an open collar), or a `#RRGGBB`. Its `lod` is the larger of its own and its piece's.

#### line

A stroke through the points, cut where the surface turns away from the viewer.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| color | string | - | - | a colour name, `skin`, or `#RRGGBB` | yes | The stroke's colour. |
| width | number | metres | - | above 0 | yes | The stroke's width. |
| points | point list | - | - | two or more | yes | The points it runs through. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first drawn at. |

#### patch

A filled shape, drawn when at least 60% of its points face the viewer.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| color | string | - | - | a colour name, `skin`, or `#RRGGBB` | yes | The fill. |
| points | point list | - | - | three or more | yes | The shape's corners. |
| rim | bool | - | false | true, false | no | Outlines it, 0.008 m wide. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first drawn at. |

#### ring

A stroke round the bone at one fraction: a cuff, a quilting line.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| color | string | - | - | a colour name, `skin`, or `#RRGGBB` | yes | The stroke's colour. |
| width | number | metres | - | above 0 | yes | The stroke's width. |
| at | number | fraction | - | - | yes | Where along the bone. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first drawn at. |

### Level of detail

A garment has no simpler version for far zooms. Tag the pieces and decals that should drop out when the wearer is small, with the same `lod` a figure uses ([Figures: level of detail](figures.md#level-of-detail)): a number of pixels a metre, and the node is drawn at a detail level whose density is at or above it. The shipped garments tag belts, collars, and cuffs 24 and buttons, pockets, stitching, and buckles 48, so a colonist a few pixels tall is a shirt and trousers in flat colour. Don't tag everything a garment has: with nothing left to draw at a far zoom, it disappears where it lies on the ground.

### Outfits

An outfit is on the figure's def, not the garment's: a list of garments that don't clash, in any order. Their slots decide [what is drawn over what](#what-is-drawn-over-what), not the order they are written in.

```xml
<outfit name="Settler">
  <wear garment="Shirt"/>
  <wear garment="Trousers" material="CharcoalWool"/>
  <wear garment="Shoes"/>
</outfit>
```

#### wear

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| garment | string | - | - | a garment def that fits this figure | yes | The garment worn. |
| material | string | - | from the [wardrobe](figures.md#wardrobe) | a material of the garment's `materialGroup` | no | What it is made of in this outfit. |

An outfit names a garment once, and its garments have one `<pack>` between them at most: two would be the same size and neither would be outside the other. Any number may hang from the hips, each held clear of those under it. The errors an outfit can have are listed with the [figure's](figures.md#validation-errors).

Which outfit a new figure starts in, and what its garments are made of, is the figure def's [wardrobe](figures.md#wardrobe).

## Examples

`assets/world/garments/Trousers/Trousers.xml`:

```xml
<AssetDefinitions>
  <AssetDef>
    <defName>Trousers</defName>
    <label>Trousers</label>
    <assetType>garment</assetType>
    <category>Clothing</category>
    <item>
      <stackSize>1</stackSize>
      <mass>0.6</mass>
    </item>
    <capabilities>
      <carryable quantity="1"/>
    </capabilities>
    <garment fits="Human" wornIn="Bottoms" materialGroup="cloth">
      <color name="main"/>
      <color name="seam" shade="0.66"/>
      <color name="trim" value="#2B2119"/>
      <color name="buckle" value="#C9A44A"/>
      <slot name="body" loose="0.012"/>
      <slot name="left-leg" loose="0.012 0.022"/>
      <slot name="right-leg" mirror="left-leg"/>
    </garment>
  </AssetDef>
</AssetDefinitions>
```

The trim is a fixed brown, so the belt is leather whatever the cloth. Beside it are `body-front.svg`, `body-back.svg`, `left-leg-front.svg`, and `left-leg-back.svg`; the right leg is the left one mirrored. `body-front.svg`:

```xml
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 260">
  <path data-color="main" d="M0,162 H200 V260 H0 Z"/>
  <path data-color="trim" data-lod="24" d="M0,166 H200 V185 H0 Z"/>
  <g data-lod="48" data-color="main">
    <path d="M44,163 H52 V188 H44 Z"/>
    <path d="M148,163 H156 V188 H148 Z"/>
  </g>
  <path data-color="buckle" data-lod="48" d="M87,163 H113 V188 H87 Z"/>
  <path data-color="trim" data-lod="48" d="M93,169 H107 V182 H93 Z"/>
  <g data-lod="48" data-color="seam" fill="none" stroke="#000000" stroke-width="3">
    <path d="M100,188 V250"/>
    <path d="M112,188 V226 Q111,238 100,241"/>
    <path d="M40,187 Q36,214 8,220"/>
    <path d="M160,187 Q164,214 192,220"/>
  </g>
</svg>
```

In order: the cloth from the waist down, the belt over it, drawn from 24 pixels a metre up, then what shows from 48: two belt loops, the buckle with the belt through it, and the fly and the pockets as stitched lines. The cloth runs to 260, the bottom of the body, and each leg begins again at the hip, so there is no gap between them. `left-leg-front.svg` is the leg, with a line of stitching over the hem:

```xml
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 330">
  <path data-color="main" d="M0,0 H100 V330 H0 Z"/>
  <path data-color="seam" data-lod="48" d="M0,313 H100 V316 H0 Z"/>
</svg>
```

## Validation errors

These go into the validation report, which the asset manager shows, as errors against the def, with the file it is in. The garment is not loaded. The last six are warnings, and the garment is loaded. An error in any def stops the game at the loading screen, which shows its message.

| Message | Cause |
|---|---|
| `a garment def (<assetType>garment</assetType>) has a <garment>` | A garment def with no `<garment>`. |
| `a garment is an item of the category Clothing that stacks to 1 and is held in one hand: %s` | What is wrong follows the colon: no `<item>`, a `<stackSize>` other than 1, no `<category>` or another one, or a `<handsRequired>` other than 1. |
| `<garment> is for a garment def (<assetType>garment</assetType>)` | `<garment>` on a def of another type. |
| `%s has an unknown attribute '%s'`, `%s has an unknown element <%s>` | An attribute or element this page does not list. |
| `<garment> needs a '%s'` | No `fits` or no `materialGroup`. |
| `<garment> needs a 'wornIn', or onBack="true"` | It is worn nowhere. |
| `<garment>: 'wornIn' has '%s', which is none of Underwear, Tops, Bottoms, Footwear, Midlayer, Belt, Outerwear, Hands, Neck, Face, Eyes, Head` | A slot that does not exist. |
| `<garment>: 'wornIn' has '%s' twice` | A slot named twice. |
| `<garment>: 'onBack' is true or false (%s)`, `<garment>: 'armour' is true or false (%s)`, `<garment>: 'everyday' is true or false (%s)` | Another word. |
| `<garment>: 'type' is names with a / between two, each starting with a capital, as in Coats/Bulletproof Coats ('%s')` | An empty type, a name that starts with a small letter, or a space beside a `/` or a space too many. |
| `<garment>: a garment with no 'wornIn' is in no slot's tree of types, so it has no 'type'` | A type on a pack. |
| `<garment> with a <pack> is worn on the back: it needs onBack="true"` | A pack on a garment that doesn't say it is on the back. |
| `<garment> has colours, the first <color name="main"/>` | No `<color>`. |
| `<color name="%s">: the first of a garment's colours is main` | Another colour is written first. |
| `<color name="main"> is the colour of what the garment is made of, so it has no 'value' and no 'shade'` | A `value` or a `shade` on main. |
| `%s has text in it (%s), which colours nothing` | A colour written between the tags, `<color name="trim">#445566</color>`, instead of as its `value`. |
| `<garment> has at least one <piece>, <hang>, <cap>, <pack>, <shell>, or <cover>, or a drawing on a slot` | A garment with nothing to wear. |
| `<color name="%s"> has a 'shade' of main or a 'value' of its own, one of the two` | Both are written, or neither. |
| `<color name="%s">: 'shade' is above 0 and at most 2` | Another shade. |
| `%s is no slot's drawing: one is named for its slot and side, as body-front.svg is` | An SVG file in the folder with another name. |
| `%s isn't read: a drawing's name is in lower case, %s` | `Body-Front.SVG`. |
| `%s isn't read: a garment's drawings go beside its XML file, not in a folder of their own` | An SVG file in a folder inside the garment's. |
| `%s: the viewBox is '%s', and %s's is '%s'` | A drawing of another size than its slot's. |
| `%s: draws nothing: draw the cloth in it, or delete the file` | A drawing with no shape in it, or none with a fill or a stroke. |
| `%s: has curves that flatten into %d points, more than 4000` | Too many curves, or curves too long, to read. |
| `%s: draws only outside its template, 0 0 %d %d, where there is no body: move it inside, or delete the file` | Every shape is in the 10 units past the viewBox. |
| `%s: draws only outside its template, the circle of radius 100 about 100 100, where there is no head: move it inside, or delete the file` | Every shape of a `head` drawing is in its corners. |
| `%s:%d: <%s> is not drawn by loadSVG: %s` | Text, an image, `<use>`, `<style>`, or another element a drawing can't have. |
| `%s:%d: <%s> has a %s, which loadSVG doesn't draw` | A clip path, a mask, a filter, a marker, or dashes. |
| `%s: <%s> on line %d: fill-rule evenodd, which is filled as nonzero; draw it with nonzero paths` | A shape whose holes would be filled in. |
| `%s: <%s> on line %d: the %s '%s' can't be read; write it as #RRGGBB` | A colour name or form that isn't in the list above. |
| `%s: at %g pixels a metre its pieces and edges come to %d corners, and a drawing's have at most 1400: draw it with fewer shapes and plainer edges, or give its small ones a data-lod` | Too much detail to draw on everybody who wears it. The slot is left bare. |
| `%s: <%s> on line %d: the garment has no colour '%s'; it has %s` | A `data-color` that is none of the garment's colours. |
| `%s: <%s> on line %d: a gradient; a garment's paint is flat`, `%s: <%s> on line %d: a paint that isn't opaque` | A paint a garment can't have. |
| `%s: %s` | Anything else wrong in the file: bad XML, a `data-lod` that isn't a number, a shape far outside the viewBox, too many points, too wide a stroke. |
| `<slot name="%s">: there is no slot '%s'`, `<slot name="%s"> is written twice` | A name that isn't in the table, or is there twice. |
| `<slot name="%s"> has no drawing, no 'mirror', and is not 'bare'` | A `<slot>` with nothing on it. |
| `<slot name="%s">: 'loose' is one number, or two for its start and end, from 0 to 0.3 (%s)` | Another count, or a number out of range. |
| `<slot name="%s">: 'mirror' is the other side's slot (%s)` | A mirror of something else than the other arm, hand, leg, or foot. |
| `<slot name="%s"> mirrors %s, which has no drawing`, `<slot name="%s"> mirrors %s and has a drawing of its own` | A mirror of nothing, or beside a drawing. |
| `<slot name="%s">: 'back' is plain (%s)`, `<slot name="%s">: a plain back is for a slot with a front drawing and no back one` | Another word, or a plain back where there is one already. |
| `<slot name="%s">: 'sides' is front or back (%s)`, `<slot name="%s">: 'sides' says only its %s is drawn, and that is not what its files hold` | Another word, or one the files contradict. |
| `<slot name="%s">: only an arm, a hand, a leg, or a foot is 'bare'`, `<slot name="%s"> is 'bare' and drawn` | `bare` where it can't be meant. |
| `<slot name="legs"> starts at %g and <slot name="body"> ends at %g: they meet at the waist, so the two are the same` | Two loosenesses that would leave a step at the waist. |
| `<hang> has a hem above 0 and no more than 2, a standOff of 0 or more, and a flare of 1 or more` | One of the three is out of range. |
| `<cap bone="%s">: 'radii' are above 0` | A radius of 0 or less. |
| `<pack bone="%s">: 'halfWidth' and 'halfDepth' are above 0` | A pack with no size. |
| `<shell bone="%s">: 'standOff' is 0 or more` | A negative stand-off. |
| `<garment> has one <cover> at most` | Two covers. |
| `<pack bone="%s">: 'squareness' is from 2 to 8 and 'capTone' above 0 and at most 2` | One of the two is missing or out of range. |
| `<pack bone="%s">: <ring> has 'at' from 0 to 1 and a 'width' above 0` | A ring off the pack or with no width. |
| `<pack bone="%s">: <backLine> has 'from' and 'to' from 0 to 1 and a 'width' above 0` | A back line off the pack or with no width. |
| `<cover>: <%s> has a '%s' above 0` | A mark's width is missing or 0. |
| `<cover>: <ridge> has a 'tone' above 0 and at most 2 and a 'to' from -90 to 75` | A ridge's tone or end is out of range. |
| `<cover>: <nasal> has a 'drop' above 0 and at most 90` | A nose bar that goes nowhere or too far. |
| `<cover>: 'scale' is from 1 to 1.5` | Another scale. |
| `<pack bone="%s">: a pack is worn on %s's spine bone, %s` | A pack on another bone. |
| `<hang from="%s">: a hang is from %s's root joint, %s, over the limbs mounted there` | A hang from another joint, or a figure with no limb at its root. |
| `<cover edge="%s">: %s's hair has no such edge` | The figure's hair file has no edge of that name. |
| `<piece bone="%s"> runs from a fraction to a larger one, both 0 to 1` | `from` and `to` out of range or out of order. |
| `<piece bone="%s">: 'standOff' is one distance, or two for its start and end (%s)` | Not one or two numbers, or a negative one. |
| `<piece bone="%s">: '%s' is none of the garment's colours` | A piece's `color` is not a named colour. |
| `<piece bone="%s">: 'over' is -1, 0, or 1` | Another value. |
| `%s: '%s' is none of the garment's colours, skin, or #RRGGBB` | A decal's colour. |
| `%s: 'points' is two or more fraction,bearing pairs (%s)` | A point list that does not parse. |
| `<patch> has at least three points` | A patch with two. |
| `%s: 'width' is above 0` | A line or ring with no width. |
| `it fits '%s', which is no figure def` | `fits` names nothing, or a def that is not a figure. |
| `<piece bone="%s">: %s's skeleton has no such bone` | A piece names a bone the figure lacks. |
| `it is drawn on slots, which are laid on 6 keys of the %s, and %s's has %d` | A drawn garment for a figure whose torso part has another number of keys. |
| `there is a %s and no %s; <slot name="%s"> says sides="%s" when that is meant` | A front without a back, or a back without a front. |
| `%s is drawn and %s isn't; <slot name="%s"> says mirror="%s", or bare="true" when that is meant` | One arm, hand, leg, or foot without the other. |
| `%s has cloth at its top, and %s has none at its bottom: what is worn under it at the waist shows over it` | One side of a skirt or a coat bottom with no cloth over the hips on that side. |
| `%s starts at y %g: start it at 0, or there is a gap at the waist, or body's cloth hides its top` | A side of `legs` that doesn't begin at the hips. |
| `a garment has a <mass> in its <item>; with none it is 1 kg` | An `<item>` with no `<mass>`. |
| `a garment has a <carryable> in its <capabilities>; with none nobody picks it up` | No `<carryable>`. |

What garments are made of is checked once every def is loaded:

| Message | Cause |
|---|---|
| `its 'materialGroup' is %s, and nothing in that group is a material: an <item> with a <color name="...">` | An unknown group, or one that no garment can be made of. |
| `it is in the group %s, which %s is made of, but its <item> has no <color name="...">, so no garment is made of it` | An item in the group with no colour. A warning on the item, since it may be there for its placement alone. |
| `its colour is named %s, and so is %s's, so an outfit that asks for %s takes either` | Two materials of one group with the same colour name. A warning. |
