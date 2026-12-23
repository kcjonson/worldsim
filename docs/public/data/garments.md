# Garments

## Summary

A garment is one thing a [figure](figures.md) wears: a shirt, trousers, a coat, a helmet, a pack. Most of a garment is pieces. A piece names a bone and covers it from one fraction along the bone to another, standing off the body by a distance in metres. Because a piece sits on the bone and is offset from the body's own cross-sections, it fits any body without being redrawn.

A garment is an [asset definition](asset-definitions.md) with `<assetType>garment</assetType>`. A figure wears garments through the outfits on its own def.

Lengths are metres and colours are `#RRGGBB`. A garment is loaded whole or not at all: an element or attribute this page does not list is a load error, and a garment with any problem is left out and listed in the validation report.

## Where the files live

`assets/world/garments/<DefName>/<DefName>.xml`, one folder a garment: `assets/world/garments/Shirt/Shirt.xml`. The game ships Underclothes, Shirt, Trousers, Shoes, Boots, LongCoat, PaddedJacket, Breastplate, Helmet, and Backpack.

## Elements

Children of `<AssetDef>`, beside `defName` and `label`.

### garment

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| fits | string | - | - | a figure def's name | yes | The figure the garment is cut for. Its pieces name that figure's bones. |
| armor | bool | - | false | true, false | no | `true` takes the whole garment off its wearer while he is asleep, in a bed or on the ground, and puts it back when he gets up. He keeps it on to sit. |

Children: `<color>` (one or more, the first named `main`), and at least one of `<piece>`, `<hang>`, `<cap>`, `<pack>`, `<shell>`, and `<cover>`. A `<garment>` on a def of another type is a load error.

### color

A named colour of the garment, which its pieces and decals use and an outfit may override.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| name | string | - | - | unique in the garment | yes | The colour's name. The first is `main`. |
| value | colour | - | - | `#RRGGBB` | yes | The colour. |

### piece

A layer on one bone's part. A piece on a limb's bone is worn on both sides.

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

A piece that hangs from the hips over both legs: a coat's skirt, a dress. It is one shape wide enough to hold both legs wherever a pose puts them, and the legs under it are not drawn through it.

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

A rounded cap on the joint a bone starts at, one a side on a limb's bone: a pauldron on the upper arm. On a body whose limb there is wider than the cap, the cap grows in its own shape until it clears it.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| bone | string | - | - | a bone of the figure it fits | yes | The bone whose start joint it sits on. |
| radii | three numbers | metres | - | each above 0 | yes | Its half-sizes: across, front to back, up. |
| shift | three numbers | metres | 0 0 0 | - | no | How far its middle is from the joint: out to the side, to the front, up. |
| color | string | - | main | one of the garment's colour names | no | Its colour. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first worn at. |

### pack

A box-like shape on the back, sat against whatever is worn under it. A garment with a pack is put by to lie down or to sit: a figure asleep or seated wears none of it.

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

Carries decals only, drawn over whatever the bone wears along its stretch: a pack's straps over a shirt or a coat.

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| bone | string | - | - | a bone of the figure it fits | yes | The bone. |
| from | number | fraction | - | 0 to 1, below `to` | yes | Where along the bone its decals may show from. |
| to | number | fraction | - | 0 to 1, above `from` | yes | Where to. |
| standOff | number | metres | - | 0 or more | yes | How far its decals stand off what is worn under them. |
| lod | number | pixels per metre | 0 | 0 or more | no | The density it is first drawn at. |

Children: decals.

### cover

A helmet: it replaces the hair's cover on the head with the garment's colour, down to a named edge, and hides the ears and the hair above that edge. One a garment.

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

A garment has no simpler version for far zooms. Tag the pieces and decals that should drop out when the wearer is small, with the same `lod` a figure uses ([Figures: level of detail](figures.md#level-of-detail)): a number of pixels a metre, and the node is drawn at a detail level whose density is at or above it. The shipped garments tag the belt and the open collar 24 and the button line and the buckle 48, so a colonist a few pixels tall is a shirt, trousers, and shoes in flat colour.

### Outfits

An outfit is on the figure's def, not the garment's: an ordered list of garments, innermost first.

```xml
<outfit name="Settler">
  <wear garment="Shirt"/>
  <wear garment="Trousers"><color name="main" value="#4A443C"/></wear>
  <wear garment="Shoes"/>
</outfit>
```

#### wear

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| garment | string | - | - | a garment def that fits this figure | yes | The garment worn. |

Children: any number of `<color name value>`, each replacing one of the garment's named colours for this outfit. The name must be one the garment has.

#### What the order means

- Along one bone only the outermost layer shows. A later garment in the outfit is outside an earlier one wherever they overlap on a bone; within one garment, `over` decides. Where no piece covers a bone, the skin shows.
- A layer that overlaps an earlier one is pushed out until it clears it by 0.005 m, whatever its own `standOff` says. So pieces fit in any order on any body, and `standOff` only has to be right for the garment worn alone.
- The Settler outfit lists the shirt before the trousers, so the trousers' waist is outside the shirt's hem: the shirt is tucked in.
- A hang, a cap, a pack, and a shell are each sized from what is worn under them, so each fits wherever in the order its garment is. An outfit names a garment once, and its garments have one `<hang>` and one `<pack>` between them at most: two would be the same size and neither would be outside the other.

Which outfit a new figure starts in, and in what colours, is the figure def's [wardrobe](figures.md#wardrobe).

## Examples

`assets/world/garments/Trousers/Trousers.xml`:

```xml
<AssetDefinitions>
  <AssetDef>
    <defName>Trousers</defName>
    <label>Trousers</label>
    <assetType>garment</assetType>
    <garment fits="Human">
      <color name="main" value="#465068"/>
      <color name="trim" value="#2B2119"/>
      <piece bone="torso" from="0" to="0.44" standOff="0.01"/>
      <piece bone="thigh" from="0" to="1" standOff="0.012"/>
      <piece bone="shin" from="0" to="1" standOff="0.012 0.022"/>
      <piece bone="torso" from="0.39" to="0.45" standOff="0.015" color="trim" over="1" lod="24">
        <patch color="#C9A44A" points="0.4,-7 0.4,7 0.44,7 0.44,-7" lod="48"/>
      </piece>
    </garment>
  </AssetDef>
</AssetDefinitions>
```

The last piece is the belt: a narrow band in the trim colour, over the waistband, worn from 24 pixels a metre up. Its patch is the brass buckle, 7 degrees either side of the front, drawn from 48.

## Validation errors

These go into the validation report, which the asset manager shows, as errors against the def. The garment is not loaded.

| Message | Cause |
|---|---|
| `a garment def (<assetType>garment</assetType>) has a <garment>` | A garment def with no `<garment>`. |
| `<garment> is for a garment def (<assetType>garment</assetType>)` | `<garment>` on a def of another type. |
| `%s has an unknown attribute '%s'`, `%s has an unknown element <%s>` | An attribute or element this page does not list. |
| `<garment> has colours, the first named main` | No `<color>`, or the first has another name. |
| `<garment> has at least one <piece>, <hang>, <cap>, <pack>, <shell>, or <cover>` | A garment with nothing to wear. |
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
