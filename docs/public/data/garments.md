# Garments

## Summary

A garment is one thing a [figure](figures.md) wears: a shirt, trousers, shoes. It is made of pieces. A piece names a bone and covers it from one fraction along the bone to another, standing off the body by a distance in metres. Because a piece sits on the bone and is offset from the body's own cross-sections, it fits any body without being redrawn.

A garment is an [asset definition](asset-definitions.md) with `<assetType>garment</assetType>`. A figure wears garments through the outfits on its own def.

Lengths are metres and colours are `#RRGGBB`. A garment is loaded whole or not at all: an element or attribute this page does not list is a load error, and a garment with any problem is left out and listed in the validation report.

## Where the files live

`assets/world/garments/<DefName>/<DefName>.xml`, one folder a garment: `assets/world/garments/Shirt/Shirt.xml`. The game ships Shirt, Trousers, and Shoes.

## Elements

Children of `<AssetDef>`, beside `defName` and `label`.

### garment

| Attribute | Type | Unit | Default | Values | Required | Description |
|---|---|---|---|---|---|---|
| fits | string | - | - | a figure def's name | yes | The figure the garment is cut for. Its pieces name that figure's bones. |

Children: `<color>` (one or more, the first named `main`) and `<piece>` (one or more). A `<garment>` on a def of another type is a load error.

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

### Decals

Marks on a piece's surface. A point is `fraction,bearing`: the fraction along the bone, and the bearing round it in degrees, 0 at the front and positive toward the figure's left. Points are separated by spaces.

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
- A layer that overlaps an earlier one is pushed out until it clears it by 0.005 m, whatever its own `standOff` says. So any order of garments works on any body, and `standOff` only has to be right for the garment worn alone.
- The Settler outfit lists the shirt before the trousers, so the trousers' waist is outside the shirt's hem: the shirt is tucked in.

Until colonists get outfits of their own, every figure wears its def's first outfit.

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
      <piece bone="shin" from="0" to="0.93" standOff="0.012 0.022"/>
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
| `<garment> has at least one <piece>` | No pieces. |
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
