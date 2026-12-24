# Garments drawn on slots: technical design

Created: 2026-12-22
Status: Design. Every slot is drawn on figures, and a garment is drawn by itself (section 8). The shipped garments are drawn, but for the Backpack and the Breastplate's shoulder, arm, and shin plates. The code of the measured way is still there, for the second half of the redraw to delete.

How a garment drawn flat, on the slots of [Clothing](../../design/game-systems/colonists/clothing/garment-art.md), becomes triangles on a figure. The design doc says what the player and the artist get; this one settles how. It builds on [Skeleton figures](./skeleton-figures.md) (4.7 garments, 5.4 lofting, 5.5 layers, 5.8 part order, 5.14 caching), whose code is in `libs/assets/assets/figure/`. The slots here are parts of the body a drawing covers. What a garment is worn in, a clothing slot such as Tops, and the order that puts worn garments in, are Skeleton figures 4.7 and 4.8; here an outfit arrives innermost first and nothing sorts it again.

"The proof" is the throwaway program of 2026-12-22 whose results are in the design doc. Its numbers are used here where it had them. A number it didn't try is marked **untried**.

The work is seven slices, called by these names below:

- **the body slice**: WOR-1592 "Draw garments on the body, arm, hand, leg, and foot slots"
- **the hanging slice**: WOR-1593 "Draw hanging cloth on the legs slot: skirts, coat bottoms, and tails"
- **the head slice**: WOR-1594 "Draw helmets and hats on the head slot"
- **the timing**: WOR-1595 "Time fifty dressed colonists and set the garment triangle budget"
- **the redraw**: WOR-1597 "Redraw the shipped garments on slots and delete the measured way"
- **the garment alone**: WOR-1572 "Show a garment by itself from the front: the asset manager's page, its thumbnail, and the ground"
- **the script slice**: WOR-1598 "Capes and wide hats from a Lua script"

## 1. The files

### Drawings

In the garment's folder, beside `<Name>.xml`. The file name is the whole hookup.

| Slot | Files |
|---|---|
| `head`, `body`, `legs` | `head-front.svg`, `head-back.svg`, and so on |
| `left-arm`, `right-arm`, `left-hand`, `right-hand`, `left-leg`, `right-leg` | `left-arm-front.svg`, `left-arm-back.svg`, and so on |
| `left-foot`, `right-foot` | `left-foot-top.svg`, `left-foot-sole.svg` |

In code a foot's top is its front and its sole is its back.

Inside a drawing:

- `viewBox` is `0 0 width height` of the template (section 2).
- `data-color="trim"` on an element or a group gives it one of the garment's colours; the nearest one wins. It replaces the fill, or the stroke of a shape with no fill. An untagged shape stays as drawn.
- `data-lod` works as in every drawing (`LodSvg.h`).
- It is paths and basic shapes. `cedar::svg::checkArt` refuses what `loadSVG` would leave out or draw as something else, and the loader refuses `evenodd` and any colour the reader would turn grey.
- Fills and strokes are flat and opaque. A gradient or anything part transparent is an error, since a piece is painted in two tones and in overlapping passes.

### XML

```xml
<garment fits="Human" wornIn="Outerwear" type="Coats" materialGroup="cloth">
  <color name="main"/>
  <color name="lapel" shade="0.6"/>
  <color name="buckle" value="#B9A04A"/>
  <slot name="body" loose="0.028"/>
  <slot name="left-arm" loose="0.022 0.032"/>
  <slot name="right-arm" mirror="left-arm"/>
  <slot name="legs" loose="0.028 0.06"/>
</garment>
```

**`<color>`**: `main` comes first and has neither: it is the colour of the material the garment was made of. Every other colour has exactly one of `value`, fixed, or `shade`, main's colour times a number above 0 and at most 2. A `shade` is worked out from main as worn, so it follows the material.

**`<slot>`**: optional. A slot with files and no row has the defaults.

| Attribute | Value | Default | Meaning |
|---|---|---|---|
| `name` | a slot | required | |
| `loose` | one or two numbers, metres, 0 to 0.3 | 0.012 | How far the cloth stands off the body at the slot's start and end. The start is the neck, shoulder, wrist (of a hand), hip, or heel. `head` takes one number. |
| `mirror` | the other arm, hand, leg, or foot | none | This side is that one mirrored, its looseness included unless `loose` is given. |
| `back` | `plain` | none | The back is the front's outline mirrored left to right, in main, with no marks. An opening is mirrored too, so a coat open at the front has a back drawing of its own. |
| `sides` | `front` or `back` | both | Only this side is meant. Turns the warning off. |
| `bare` | `true` | false | This arm, hand, leg, or foot has no drawing, and that is meant. Turns the warning off. |

There is no word for hiding hair. It follows from the drawing (section 6).

`<cap>`, `<pack>`, and `<shell>` keep their form and can sit beside slots in one garment. `<cloth>` is section 9.

## 2. Templates

A template unit has no size in metres; a template is a map of the body. `x` runs across the drawing as a viewer facing that side sees it, so on a front the wearer's left is at the right edge. `y` runs from the neck, shoulder, wrist, hip, or heel on.

| Slot | Size | Marks along it (y) |
|---|---|---|
| `body` | 200 x 260 | 0 neck base, 50 shoulders, 105 chest, 165 waist, 235 hips, 260 crotch |
| arm | 100 x 240 | 0 to 30 the ball of the shoulder, 30 shoulder joint, 140 elbow, 240 wrist |
| hand | 100 x 140 | 0 wrist, 100 the end of the hand's bone, 100 to 140 the rounded fingertips. Its front is the thumb edge. **Untried** |
| leg | 100 x 330 | 0 to 30 the ball of the hip, 30 hip joint, 180 knee, 330 ankle. **Untried** above the knee |
| foot | 100 x 180 | 0 to 40 the heel, 40 to 140 the foot's bone, 140 to 180 the toe |
| `legs` | 200 x 300 | 0 hips, 150 knee, 300 ankle |
| `head` | 200 x 200 | at x 100: 72 brow, 98 eyes, 127 mouth, 171 chin; ears at (0, 104) and (200, 104); jaw corners at (27, 144) and (173, 144) |

The leg is 30 taller than the proof's, so arms and legs share one formula and a trouser leg has cloth over the ball of the hip.

### From a template to the body

Every slot but `head` and `legs` maps `(x, y)` to a place on a loft the figure already has.

**Round the body.** `u` runs 0 to 4: 0 the middle of the front, 1 the wearer's left seam, 2 the middle of the back, 3 the right seam. With `t = x / width`, a front point is at `u = 2t - 1` (plus 4 when negative) and a back point at `u = 1 + 2t`. A mirrored slot uses `4 - u`. On a ring, a point's place inside its quarter is by arc length, measured in 24 steps along the ring's own curve, so a stripe keeps its width round a square torso. The ring is `sectionAt`'s half sizes plus the looseness there, with the part's exponent and the section's forward shift.

**Along the body.** `sectionAt` is always given all of a part's keys, not the ones the level keeps, so cloth has one shape at every level.

- `body`: the six marks are the torso part's six keys in `body.xml`, 0 the last (`at="1"`) and 260 the first (`at="0"`), linear between two marks.
- arm: `y` 30 to 140 is the upper arm and 140 to 240 the forearm, each 0 to 1 along its bone. From 30 up to 0 the ring climbs the ball of the shoulder: with `cap = 90 deg * (1 - y / 30)`, the ring is shrunk by `cos(cap)` and moved back along the bone by `sin(cap)` times the mean half size. At 88 degrees, as the proof had it, the dome kept a hole at its tip that showed what was under it.
- leg: the same, with 30, 180, and 330.
- Within 14 units of an elbow or a knee the point is on a quadratic curve. It starts on the first bone's ring 14 units before the joint, passes half-way through the mean of the two bones' rings at the joint, and ends on the second bone's ring 14 units after it. A sleeve bends as one tube.
- hand and foot: one bone, with the same 90 degree caps at the ends that have one.

The looseness runs linearly from the slot's start to its end, read from the slot's `y`, so it doesn't jump at an elbow.

An arm's first 30 units are a dome, so a straight stripe there becomes a ring round the shoulder. The template says so (WOR-1596 "Templates and checks for people who draw garments" makes the template files).

The torso's six keys are part of the contract. A garment with slots, fitted to a figure whose torso part has another number, is a load error.

### `legs`

The cloth hangs in the loft `hangOf` builds today (`FigureGarments.cpp`): three rings that each hold both legs, and over a seated lap the drape along the thighs with the fall from the knees. Two things change.

- **The hem comes from the drawing.** `y` 0, 150, and 300 are fixed places on the body, and the hem is the lowest point drawn on either side. A hem at `y` up to 150 is `y / 150` thigh lengths; past it, `1 + (y - 150) / 150 * (shin length / thigh length)`. Over a seated lap the same length is measured along the thighs and down from the knees, and the hem draws in to three quarters of its width, since cloth as wide at the knees as at the hips looks like a board. On the loft, 0 is the top ring, the hem is the last ring, and the middle ring is at `y` 150, or at half the hem when the hem is above the knee; linear between.
- **`loose` replaces `standOff` and `flare`.** Each ring stands off by the looseness at its `y`, the end value being at the hem.

`legs` begins where `body` ends. In a garment that draws both, `legs`'s start looseness has to equal `body`'s end looseness, and the two are pushed outward together (section 4), so there's no step at the waist.

The loft's top ring holds the balls of both thighs, so it stands out from the trunk. Cloth that started on it left a ledge at the waist, where a dress came through the coat over it. So `y` 0 is on the trunk's own ring at the hips, and the cloth comes down evenly from there to the knee while its shape eases onto the loft's by `y` 75. A seated figure's cloth keeps the loft's ring, since the trunk's lies flat and the lap starts in front of it.

Below the hips the `body` cloth of a garment that draws `legs` is on that same surface, not on the trunk: `y` 235 to 260 of `body` is `y` 0 to about 45 of `legs`, by how long the thigh is. On the trunk, which draws in there while the skirt goes out, one `x` came to two places, and an open coat had a step and a notch at the hips. Seated, `body` keeps the trunk.

### `head`

The drawing is the head seen straight on, spread so its edge is the seam: over the crown, past the ears, and under the chin. A point at distance `r` from (100, 100) is `r / 100 * 90` degrees away from straight ahead, or from straight behind on the back, in the direction it lies on the drawing. Anything outside the circle of radius 100 is cut off at load.

The surface is the head's ellipsoid with `loose` added to its radii; a helmet's is about 0.011. The whole drawing is tipped by the face's lift, `face.lift * strength` degrees, which is the most `describeHead` moves a feature, so the opening stays over the face. An edge that is level round the head is curved on the drawing: above `y` 100 it is higher on the page at the sides than in the middle, below it lower. Drawn straight, it kinks at the seam.

Every head is one ellipsoid today, at one of a range of sizes. Varied heads (WOR-1574 "Colonist heads: varied shapes with a jaw and a chin") keep the map and the drawings, and have to change three things in how the cloth is wrapped:

- `wrapHead` takes an `Ellipsoid` and places cloth with `surfacePoint`. It needs the new head's surface in a direction, moved out by `loose`, and its outline for the shaded crescent.
- `ClothWrapArgs::ball` says the surface has no fold. That holds for any convex head. Under a chin that overhangs, cloth that faces the viewer can be behind other cloth, so a drawing that reaches there needs a rule for which is in front.
- A layer's outline is one convex hull of what shows wherever that adds nothing past the skull, which `wrapHead` takes from the head's outline as an ellipsoid. A hollow between jaw and brow has to be in that outline, or the hull fills it in.

## 3. Cutting and wrapping

### Cut once, at load

`cutGarments`, called in `AssetRegistry` straight after `checkFigureReferences`, cuts every drawing for each of the figure's detail levels and keeps the result in the `GarmentDef`. `loadGarment` can't, since the levels belong to a def that may not be loaded yet.

For each level, each shape whose `data-lod` that level draws is tessellated (`readLodSvg`, then `cedar::appendShapeMesh`), its triangles are clipped to the slot's grid, and inside one cell neighbouring triangles of one shape are joined while the join stays convex. The result is a list of `ClothPiece`: a convex ring in template units, its colour, its shape, and its cell. The drawings are kept, so a second `cutGarments` cuts them again.

A drawing's pieces and edges at one level come to at most 1,400 corners (`kMostClothCorners`), where a point on a drawn edge counts as four, since the band drawn along it takes up to that many times the vertices a piece's corner does. Past that the file is reported and its slot is left without cloth: a figure is one mesh of 65,535 vertices, and one past the limit is drawn as at a coarser level (section 7). The cap comes from drawings as fine as it allows on every slot, in three layers from neck to foot with skirts, boots, and gloves, over 24 headings, four moments, and five builds. The costliest of the kinds tried is thin upright bars: with a hat of the same bars, a crest of hair, and a full beard they come to 49,807 vertices at most in 480 poses at 96, and none steps down. Before outlines were joined (section 5) they took 64,888.

Three new lists on `<tessellation>` in `Human.xml`, one number a detail level like the rest:

| Attribute | Value | Meaning |
|---|---|---|
| `clothColumns` | `4 4 4 8 8` | Cells across one side of a slot |
| `clothSteps` | `0 1 1 2 2` | Rows: 0 the joints alone, 1 every mark and bend, 2 those halved |
| `clothCurve` | `6 6 2.5 0.5 0.5` | How far a flattened curve may stray, in template units |

| Slot | Rows at step 0 | Rows at step 1 |
|---|---|---|
| `body` | 0, 50, 165, 260 | 0, 50, 105, 165, 235, 260 |
| arm | 0, 30, 140, 240 | 0, 15, 30, 126, 140, 154, 240 |
| hand | 0, 100, 140 | 0, 50, 100, 120, 140 |
| leg | 0, 30, 180, 330 | 0, 15, 30, 166, 180, 194, 330 |
| foot | 0, 40, 140, 180 | 0, 20, 40, 140, 160, 180 |
| `legs` | 0, 150, 300 | 0, 75, 150, 225, 300 |
| `head` | squares of 50 | squares of 25 |

`head` takes its squares from `clothSteps` alone (12.5 at step 2). The values at 24, 48, and 96 are the proof's, but for `legs`, whose rows here include the knee, and the hand and leg, which it never drew whole. Two columns to a side was tried at 4 and 8, and is too few: the chest is then four-sided, and bare skin shows past it at the waist.

### Wrap at the grid's corners

A build works out the 3D point, its place on the screen, and its facing only at the corners of the grid's cells, once for each layer on each part. A piece's own points are interpolated bilinearly inside their cell. Two pieces, or a front and a back, that share an edge then share it exactly, and a build costs tens of surface points where the proof's cost thousands.

The columns are there for the body's shape, not for the paint. Below 24 what one shape covers of one row is painted as one convex patch, when its pieces fill 90% of the hull round them; a shape in several parts, or with a deep notch, keeps its pieces. Then patches of one colour are joined over the rows and the two sides by the same rule, whatever shape they came from (`joinPatches`). The later of two goes down to the earlier one's place in the painting order, and a patch of another colour that it covers stops it, so nothing comes out from under what lies on it.

The facing at a corner is the unit normal against the view ray, from differences along `u` (0.02) and over a fifth of the row along `y`. Three rules keep a sharp bend whole:

- The difference along `y` is taken inside the row, so a corner has one facing for the row above it and one for the row below. Taken across the line, at the inside of an elbow it reads the fold beyond it, and the whole row above is cut short.
- The straight line from a row's top corner to its bottom one decides which side is seen, because that is what is drawn. The slopes only say where between two columns the cloth turns.
- Cloth that runs against the rest of its row is the fold at the inside of a bend and is left out. The nearer side of a row is painted last, over whatever is left of one. The head has no fold, and near its seam a row does turn back on itself, so there this rule is off (`ClothWrapArgs::ball`): with it on, a wide head showed through its cap.

### Where it turns out of sight

Each piece is cut at facing 0, linearly along its edges, and only the part that faces the viewer is kept. Hanging cloth keeps the other part too, for its far side. A front and a back share the seam's corners, so the cut crosses the seam with no gap.

## 4. What is over what

### Layers on a part

`dressFigure` answers per bone today, both sides alike. It becomes per part: each side of a limb has its own `DressedPart`. That dresses the arms separately, and whatever reads `wornBetween` for one side reads that side's.

A slot adds one layer to each part it covers, in the outfit's order: `body` to the torso, an arm to the upper arm and forearm, a leg to the thigh and shin, a hand and a foot to their own. The layer's stand-off is its looseness, pushed outward as today: `bump = max(0, under + 0.005 - own)`. `under` is the largest stand-off of the layers already on those parts where the drawings' `y` extents overlap, and a slot has one bump, so an arm doesn't step at the elbow. A garment's `body` and `legs` share the larger of their two.

Measured pieces hide what's under them (`PartStretch` shows only the highest rank). Slot layers don't. They all paint.

### Painting one part

1. The outline of a clothed part's skin and of every slot layer, in the outline colour (section 5). Then what the joint puts back over them (below).
2. The skin and the measured pieces, each measured stretch's outline and then its fill, as today. A piece of a garment worn over drawn cloth waits for that cloth, and goes on after it. A measured hem or cuff keeps its line, which is only there because its outline is painted over the stretch beside it.
3. Each cloth layer, innermost first. Its pieces in their colour times the figure's `shade`; then the pieces again in full colour, clipped to the convex hull of the part's lit rings at that layer's stand-off. For the `body` of a garment with `legs` the hull takes in the skirt down to its hem, so that no shaded band crosses it where the body ends. A piece wholly inside the hull is painted once, in full colour. A level that doesn't draw the part's tone paints one flat tone.
4. Shells, then caps, as today.

Slot cloth's outlines come before its fills because an outline reaches past its shape. Painted in turn, a jacket's would run across the shirt in its opening. They are one colour, so two that fill the shape round both, but for 0.6 of a square pixel, are painted as that shape, and one inside another isn't painted.

### Across a joint

A part painted later has its outline over the part painted earlier. `Builder::drawPart` covers that today, at its seams, for two parts of one colour. For cloth, where both parts wear the same garment, the earlier part's pieces of the outermost garment they share are painted again, clipped to the joint's 16-sided disc and to this part's outline, between steps 1 and 2. Whatever the earlier part wears over that garment away from the joint (trousers over a shirt's tail) goes back on, with this part's outline over it. The outline is that of everything this part wears, since a jacket's reaches past the trousers it covers. Plates and caps the earlier part wears over that garment, a greave or a pauldron, are left out of the region with their outlines, so the cloth never goes over them (`besidePlates`). It is skipped when the earlier part wears something further out with cloth at the joint; without that, trousers' seat lands on a jacket. The joints are shoulder, elbow, wrist, hip, knee, ankle, and the waist, where `body` meets `legs` with the disc a hang's seam has today.

### Parts against each other

`FigureOrder` decides, as now. Hanging cloth is what changes. Today a hang swallows the legs under it and paints over them, so its far side is never seen. With drawn cloth there are two entries in its place, for all the hanging cloth on a figure together:

- **The far entry** paints the far side of every `legs` layer, **outermost first**, in its colour times `shade` squared, and then the legs under the cloth with everything they wear.
- **The near entry** paints the near side of every `legs` layer, innermost first. It is always `after` the far entry. The outlines of all of them go before the cloth of any: painted in turn, a coat's ran across the dress in its opening.
- **The torso** is always `after` the near entry: within a garment `body` lies over `legs`, and a jacket's hem lies over a dress.

"The legs under the cloth" are the thighs, and the shins too when the lowest hem is past the knee, as today. Shins and feet that aren't under it keep their own entries, `after` the far one, and before or after the near one by the plane the longest hem is in: what comes out below the cloth is past that plane, so it is in front of the cloth when the cloth's mouth is toward the viewer (lying with his feet this way) and behind it when it isn't (standing). Over a seated lap the hem is over the feet. Both entries are `trunk`, so arms are ordered against them as they are against a hang today.

A figure whose only hangs are measured has the near entry alone, which paints the legs and then the hang. A measured hang goes all the way round and has no far side to see.

With more than one `legs` layer, the outer's rings grow until the outer clears the inner loft by 0.005, down to whichever hem is the higher. A ring grows as far on every side, not in proportion: a seated lap is deep, and growing in proportion to it made a coat very wide. The underside of a lap is left out, since it is out of sight.

Cloth that goes all the way round with its mouth away from the viewer hides its own inside and that of any no longer cloth under it. When it comes down to `y` 225 or further, the middle of the shin, it hides the thighs too. None of them is painted.

Because the torso is over the near side, anything an inner garment draws low on `body` (trousers' seat, underclothes) would paint over an outer garment's skirt. So a garment that draws `legs` draws `body` down to 260 wherever its `legs` has cloth at the top. The loader warns of each side where it doesn't. That isn't enough lying down, where the thighs rise and take the skirt with them, off the seat. So just before a garment's `body` cloth the near side of its skirt is painted again within the outline of the seat, unless there is neither skin nor cloth inside it there.

| Pose | What happens |
|---|---|
| Standing, walking | As above. A tail hangs behind the legs from the front, and covers them from behind. |
| Sitting | The near side is the lap and the fall from the knees, with the torso over it at every heading. The last ring leans, its top before the knees and its bottom at the shins, which is right in the game's view. At eye level it opens toward the viewer and shows the inside and the shins; only the asset manager's front view of a sitting clip draws that. |
| Lying | As above, with a bed's cover over all of it, unchanged. |
| Carrying, or wearing a pack | Both are ordered against the torso and arms, unchanged. |

### Leaving out what's covered

- A **cell** is full when one opaque shape fills it. A layer's pieces in a cell are left out when some one layer outside it is full in that cell and in all its neighbours. The neighbours matter at the figure's edge, where the inner layer can show past the outer. `cutGarments` marks full cells and a build only looks them up.
- A **row** is closed when all its cells, front and back, are full, each in any layer. The skin under a closed row is not lofted, but for the quarter of it beside an open row. A bone's rounded end goes when some one layer runs from seam to seam at that end, front and back, even if its row is open: a boot over a trouser leg is open at the ankle, and the shin's end stuck out of it.

That is two rules on a grid and no geometry. It misses a cell that two shapes fill only together, which costs triangles and never looks wrong.

## 5. Outlines

An outline goes round a layer's **big** shapes, those over 12% of the template's area, or 5% on the head, where a headband is a whole garment. The rest are marks on them.

- **Below 24**: none, as today (`rimLod`).
- **At 24**: the figure is outlined, not each garment (the head is in section 6). For each big shape and grid row, a few convex hulls round what shows are grown by the rim's width and painted in step 1, under everything. What is left showing is the figure's outer edge. Pieces that don't touch never share a hull, so none crosses a slit or a coat's opening. A hang's outlines are painted over the legs, so there a hull also takes in no hollow along the shape's edge with a mean depth (its area over the hull's length) over 0.15 px, or the bend of a hem would be filled in. Which pieces are at an edge is found at the cut (`ClothPiece::atEdge`); anywhere else a hollow has the next row's cloth in it.
- **At 24, where cloth ends on skin**: a line one pixel wide at half strength along the big shapes' drawn edges, where no other cloth of the outfit lies at that place on the slot (`clothedCells`): hems, a waist, a neckline. Without it pale underclothes run into the skin. Edges on other cloth get none, since a coat's would take 260 more triangles and close up a helmet's face, and hanging cloth and the head have the outlines above.
- **From 48**: also a line 0.008 m wide along each big shape's own drawn edge, painted in step 3 just before the layer's fills, as a stroke whose inner half they cover. `cutGarments` finds those edges: the outline of each big shape as it was drawn, cut off at the template, less whatever is at a closed end or has another shape of the layer just past it. Past a seam is the other side's drawing, so a front that hangs lower than its back has a line down its free sides. A line stops where the cloth turns out of sight, and starts again as a new one. It goes down both sides of an open jacket and never across the opening. Growing the pieces, as the proof did, also drew a line across every elbow and along the turn out of sight.

The selection outline and the click shape use the same row hulls, cut at the reference level 24 whatever level is drawn, beside the skin's.

## 6. The head

The drawing takes the place of `HeadHelmet`, the hair file's `helmet` edge, and the painted ridge and nose bar. In `drawHead`:

1. The head, hair, and face as for a bare head, without the ears and the lumps of hair that are covered.
2. The outline of each `head` layer where it reaches past the head, over the hair and ears that lie under it, so a bob coming round doesn't cover a cap's edge: one hull of all that shows of it, grown by the rim's width. Where an opening turns out of sight that hull would be a dark patch beside the skull, so when it covers a square pixel or more past the skull that the cloth's own outlines don't, those are painted instead: the hulls section 5 gives a big shape row by row, with its rules for pieces that don't touch and for hollows.
3. Each `head` layer, innermost first: from 48 the line along each big shape's drawn edge, then its pieces, front and back, cut at facing 0. What is in the head's shaded crescent is in the crescent's mix of its colour.
4. Hair that stands off the head and isn't covered (a bun, a crest), over the cloth and its outline.

A second layer clears the first by 0.005 as on any part, so a mask under a helmet needs no rule of its own.

**Covered** means that a direction from the head's middle, put on the template, falls inside a shape some worn `head` layer draws at this level.

- A lump of hair (a bun, a crest, a beard's mass) and an ear go when the direction they grow from is covered with the drawing level, not tipped (`underHeadCloth`). The tip goes as the head turns away, and a bob under a cap came and went with it.
- An ear is on the seam, so it goes when the front and the back both cover it there.
- Hair painted on the head stays, since the cloth is painted over it. Leaving it out saved 3 to 6% of the triangles at 24 under a mask or a helmet, and left bare skin in a narrow gap between two garments and under the edge of cloth that stands well off the head.
- The fall stays. When the head at bearing 180, elevation -30 is covered, it leaves the skull lower and further back, as it does under today's helmet (`HairFallArgs::helmeted`, renamed `covered`).
- The face is always drawn. A visor covers it by being painted later.

**A wide brim isn't cloth on this slot.** The drawing is a surface round the head, `loose` off it all over, so it has nowhere to put a flat ring that stands out. A brim comes from the script slice, as in section 9, over a crown drawn here or in the same script.

Horns and plumes, which the design doc wants measured, aren't designed here: `<cap>` sits on a bone's joint, and no first-version garment needs one on the head.

## 7. Cost and caching

Nothing changes in how a figure is kept. `FigureKey` already carries `person`, a number for each distinct body and set of worn garments (`FigureKey.cpp`), and cloth is part of the same mesh, so there is no new key field, no second mesh, and no second draw. A drawn garment is built with the figure, on the figure builder's threads ([Skeleton figures](./skeleton-figures.md), section 5.15), and a build reads its drawings and its colours from the look, which keeps them, never from the asset registry.

Nothing is copied each frame. A mesh is uploaded once, when it is first drawn, and drawn from the GPU after that. So what an outfit with more triangles makes longer is its build on those threads, once for each step a walker takes and once for someone holding still, the one upload of each mesh, and the drawing of it. Triangles at 24, walking, the most over eight headings and four moments of the clip on the base body:

| | Measured | Drawn |
|---|---|---|
| Settler | 1,579 | 1,930 |
| Jacket | 1,744 | 1,979 |
| Guard | 1,516 | 2,266 |
| Coat | 1,669 | 2,642 |
| Tuxedo | | 2,110 |
| Dress under an open coat | | 2,162 |

On the head, with nothing else worn, the most at eight headings, walking, with a bun and with long hair:

| Pixels a metre | 4 | 8 | 24 | 48 | 96 |
|---|---|---|---|---|---|
| Nothing | 117 | 127 | 1,626 | 10,409 | 13,824 |
| The old Helmet, measured | 117 | 127 | 1,566 | 10,233 | 13,580 |
| The Helmet, drawn | 132 | 188 | 1,952 | 11,567 | 14,970 |
| Drawn headband | 141 | 179 | 1,860 | 10,966 | 14,381 |
| Drawn mask, over the crown | 123 | 176 | 1,984 | 11,400 | 14,962 |
| Drawn test helmet | 144 | 202 | 2,100 | 11,549 | 14,935 |
| Drawn mask under the test helmet | 173 | 227 | 2,385 | 11,892 | 15,281 |

Asleep is the most a dress under an open coat takes at 24, 2,290, because both insides show.

So a colonist in drawn clothes has from an eighth to nearly three fifths more triangles to build, upload, and draw, and about a third of them are the outline. The shipped garments were redrawn before that was timed; the timing (WOR-1595, Time fifty dressed colonists and set the garment triangle budget) says what it costs. Until then tests hold a ceiling at 24, the proof's counts rounded up: 2,200 for the tuxedo and 2,600 for the dress under a coat. If fifty figures cost too much, the numbers to turn, in order: `clothColumns` at 24, the big shapes' 12%, then the lit pass on cloth.

A figure's mesh has at most 65,535 vertices. One that would have more is drawn as at the finest level under its own that fits (`FigureMesh::level` says which; 48 is cut nearly as fine as 96, so it can be 24), and `FigureDrawing` logs a warning once for each person in each set of clothes. The same goes for one cut among an item's strips, as on a chair, since its slices share the one mesh.

## 8. A garment by itself

```cpp
cedar::TessellatedMesh buildGarmentPicture(const GarmentDef&, std::span<const cedar::Color> colors, const FigureDef&, uint8_t level, const ViewConfig&);
```

It wraps the garment on the figure's base body, standing, seen by `Viewpoint::Front`, and draws no body. The mesh is in metres, x right and y down, with its middle at the origin.

- The arms are turned out 17 degrees. That lifts the ball of the shoulder above the collar, so each sleeve, its glove with it, is let down until its top is no higher than the trunk beside it. A pair of gloves with no sleeves is brought together, 5 cm apart.
- Order: every outline; the inside of every back, in its colour times `shade` cubed (about 0.44); then the outsides, the near side of each leg, `legs`, `body`, the arms, hands, feet, and `head`; then caps. No order rule runs.
- It's flat, so it is cut with the coarsest level's columns and one row at each place down a body, with the asked level's curve and `data-lod`. Outlines of neighbouring cells are joined where the hollow between them is under 0.15 of a pixel. Up to 24 a shape's patches are too, down its rows. Patches of different shapes are joined on the head alone: on a trunk that would close the neck. A shirt is 218 triangles at 24, against the proof's 1,223, and the most any garment takes there is 375, the Long Coat.
- Cloth below the hips on `body` follows the line of the skirt under it, so the two meet without a step.
- A garment that is only a pack is seen from behind, the side with something on it.

Measured pieces come out the same way. What only they need is `MeasuredPicture.cpp`, which goes with them in the redraw.

`AssetRegistry::garmentTemplate(defName, material)` keeps one template a garment and material, with the detail levels of the figure it fits, so two alike share a mesh and the instanced renderer picks the level by zoom. It never changes with a pose, so none of this goes through the figure builder. The frame that first draws a garment in a material builds its level at 24, 12 triangles for the Backpack to 293 for the Helmet; the other levels are built off the main thread, as any template's are. `templateId` of a garment is the one in its usual material. `buildMeshes` gives the same picture to the asset manager.

On the ground, `worldview::looseItem` picks the template by what the garment is made of, and a turn of up to 40 degrees either way from its id, so it lies the same way whenever it is seen and a heap doesn't line up. `pileLayout` keys it at its far edge, so whatever stands on it is drawn over it, and what is drawn, clicked, outlined, and kept clear of by the next drop all come from there. The next drop keeps clear of the box that holds it at any turn.

## 9. Cloth from a script

The script slice, last. `<cloth script="cape.lua" worn="back"/>`, where `worn` is `back` or `head`.

It is a cover's script (`lua/CoverScript.cpp`) with another table in and another call out: the same prelude, `seed`, seeded `math.random`, attributes as `params`, kept state, and instruction budget.

- **It gets** `body`, in metres. For the back: `neck`, `shoulder`, `ground`, and `back(z)`, how far behind the hips the dressed back stands at a height. For the head: `width`, `depth`, `brow`, and `top`.
- **It writes** `cloth:sheet{ rows = { { {x, y, z}, .. }, .. }, color = "main", closed = false, lod = 0 }`, every row as long as the last. x is the wearer's left, y the front, z up, from the hips or from the head's middle. `closed` joins each row's ends.
- **The outside** is the side from which points run left to right and rows run top to bottom.

It runs once for a garment on a body, at most one run a frame, as covers do, and its sheets are kept with the look. A build then places the rows on the pose. Head cloth follows the head, tipped as the script drew it. Back cloth follows the trunk above the hips; below them each point is pushed back until it clears both legs, then averaged with its neighbours. A sheet's far side paints with section 4's far entry. Its near side is an entry of its own, ordered as a pack is.

## 10. What the loader reports

Every message names the def and the file, and inside a drawing the element and its line, which `readLodSvg` gives. An error leaves the garment out, as today.

| Problem | |
|---|---|
| `coat-front.svg` is no slot's drawing (any `.svg` in the folder that isn't a slot's file) | error |
| `body-front.svg`: the viewBox is `0 0 100 100`, and `body`'s is `0 0 200 260` | error |
| `Body-Front.SVG`, or a drawing in a folder inside the garment's | error |
| `body-front.svg`: draws nothing, or only past the template (on `head`, outside its circle) | error |
| `body-front.svg`, an element: text, an image, `<use>`, `<style>`, a clip path, a mask, a filter, dashes, `evenodd`, or a colour the reader doesn't know | error |
| `body-front.svg`: more than 1,400 corners once cut | error, from `cutGarments`, and the slot is left bare |
| `body-front.svg`, an element: the garment has no colour `lapell`, and the ones it has | error |
| `body-front.svg`, an element: a gradient, or a paint that isn't opaque | error |
| `body-front.svg`: a bad `data-lod`, bad XML, or past the limits | error, in `readLodSvg`'s words |
| `<color>`: both or neither of `value` and `shade`, or a `shade` on `main` | error |
| `<slot>`: an unknown name, a name given twice, or a slot with no drawing, `mirror`, or `bare` | error |
| `<slot>`: `mirror` of a slot that isn't its other side, isn't drawn, or is mirrored itself; or beside drawings of its own | error |
| `<slot>`: `back="plain"` with no front, or beside a back | error |
| `<slot>`: `sides` or `bare` that the files contradict | error |
| `<slot name="legs">` starts at 0.02 and `body` ends at 0.014 | error |
| the figure it fits has a torso of 5 keys, not 6 | error, from `checkFigureReferences` |
| one arm, hand, leg, or foot drawn and not the other | warning, off with `bare` |
| a front without a back, or a back without a front | warning, off with `sides` |
| a side of `legs` has cloth at its top where that side of `body` stops short of 260 | warning |
| a side of `legs` starts below its top | warning |

The limits (`SvgLimits`, and those every SVG has: `asset-definitions.md`): a drawing stays within 10 units of its template, flattens to at most 4,000 points, and has no stroke wider than 40 units.

## 11. What can't be settled on paper

Each with the smallest check. A failed check changes this doc before the work goes on.

| Risk | Check | In |
|---|---|---|
| Interpolating inside a cell flattens curves that the proof bent point by point. | The tuxedo at 24 and 48, at eight headings, beside the proof's pictures. If it shows, raise `clothColumns` one step. | The body slice's first picture |
| The torso is painted over the near side of hanging cloth. The proof left that to `FigureOrder`'s spheres. Seated and facing the viewer, the body's lower edge could cut into the lap. | A dress on a chair, and one walking, at eight headings, before anything else in the slice. Done: both are right at all eight with the torso always over the near side, on lean and heavy bodies too, so sitting has no order of its own. | The hanging slice's first picture |
| A slot leg above the knee and a hand were never drawn. | Trousers and gloves as test garments, walking, sitting, and working. | The body slice |
| A mask under a helmet was never drawn. | A mask that reaches the ears under the helmet, at eight headings. Done: the mask shows in the helmet's opening and nowhere else. | The head slice |
| The cost at 24. | Fifty dressed figures against `main` on an idle machine. | The timing |
| A cape on a chair. | One picture at eight headings. | The script slice |
| Walking diagonally away, the proof's outline has a nick on the far side, cause unknown. | Look for it in the first tuxedo sheet. | The body slice |

## 12. What is deleted, and what stays

All in the redraw, in one change with the redrawn garments. The wardrobe's `<dye>`, with its `shade` and `shadeFactor`, went before it, when the material came to decide a garment's colour.

**XML**: `<piece>` for cloth, and its `over`; `<hang>`; `<cover>` with `<edgeLine>`, `<ridge>`, and `<nasal>`; the `<patch>` and `<ring>` decals and the `skin` decal colour; the `helmet` edge in `hair.xml`.

**Code**:

- `FigureDef.h`: `GarmentPieceDef`, `GarmentHangDef`, `GarmentCoverDef`, `DecalKind::Patch`, `DecalColorSource::Skin`, and `GarmentDef`'s `pieces`, `hangs`, and `cover`.
- `FigureLoader.cpp`: their readers, and the checks of a piece's bone and a cover's edge.
- `FigureGarments`: `helmetOf`, the patch branch of `placeDecals`, `FigureHang::def`, and `flare` in `hangOf`.
- `FigureHead`: `HeadHelmet` and everything under `helmet != nullptr`.
- `FigureLoft`: the pieces' branch of `dressFigure`, `PartLayer::rank`, and `PartStretch`, replaced by the list of rows whose skin is drawn.
- The tests of all of these, and what describes them in sections 4.7 and 5.5 of [Skeleton figures](./skeleton-figures.md) and in [Garments](../../public/data/garments.md).

**Stays**: a measured plate on a limb, for the Breastplate's bracers and greaves, which are pieces today, so what of `<piece>` and its code they need stays until they have a form of their own; the Backpack whole, that is `<pack>` with its `<ring>` and `<backLine>`, and its strap `<shell>` with `<line>` (`DecalKind::Ring` stays for the pack's band); `<cap>`, for the Breastplate's shoulder plates; `hangOf`'s rings; the skin's repaint at joints; `wornDuring`; one `<pack>` an outfit.

A figure can wear both kinds, as the Guard does. On one part each garment's measured pieces go over the drawn cloth of those under it, and stacking counts both.

## 13. The slices

In this order. Each builds and passes by itself, and the shipped garments look as they do today until the redraw.

Test garments are SVG and XML text in `GarmentDrawings.test.h`, written to a temporary folder and loaded from it: the tuxedo (jacket and shirt), a striped shirt with one sleeve, trousers, gloves, a boot, a dress, an open coat, a helmet, a mask that comes up over the crown, and a headband. They aren't shipped. To see one on a colonist, put it in the `assets/` staged beside the built game, with an outfit in the staged `Human.xml`, and wear it with `/api/dev/wear`.

### The body slice

New files:

- `GarmentSlots.h/.cpp`: the slot table (names, files, sizes, marks, rows), and `slotPoint`, the maps of section 2 onto bones.
- `GarmentCut.h/.cpp`: `readSlotDrawing` over `readLodSvg`, `cutGarments`, `ClothPiece`, full cells, and drawn extents. It cuts every slot, `legs` and `head` included.
- `FigureCloth.h/.cpp`: `wrapCloth` (corners, facing, pieces, row hulls, edge lines), given the map from a corner to a point, so the next two slices reuse it with maps of their own; and `coveredCells`.

Changes: `FigureDef.h` (`GarmentSlotDef`, `shade`, the three tessellation lists); `FigureLoader` (`<slot>`, the folder, every report of section 10); `Human.xml`'s `<tessellation>`; `FigureLoft` (`dressFigure` by part, slot layers); `drawPart`, `cutPart`, and the seams in `FigureMesh.cpp`; the call in `AssetRegistry.cpp`; `FigureLook.cpp` and `WornRoll.cpp`, where a `shade` follows main.

Steps, each a commit:

1. `dressFigure` by part. The shipped outfits draw as they did, triangle for triangle.
2. Load, cut, and report. Nothing is drawn yet.
3. Wrap and paint.
4. Leave out what's covered.

Tests: `GarmentSlots.test` (each mark lands on its joint or key; front and back meet at the seam; a mirrored point is the mirror image), `GarmentCut.test` (pieces cover the drawing's area at every level, full cells, `data-lod`), `FigureLoader.test` (each report once), `FigureCloth.test` (nothing facing away is kept; an open jacket keeps the shirt in its opening; a closed one drops the shirt and the skin; one sleeve is one arm), and in `FigureMesh.test` the tuxedo's ceiling and no order loops in the test outfits. No scenario lines, since no shipped garment has changed.

### The hanging slice

Owns `hangOf` and `FigureHang`, `HangSurface` in `GarmentSlots`, and the entries in `Builder::arrange` and `Builder::draw`. `FigureOrder` and `FigureSlices` did not change. The error for more than one `<hang>` an outfit is gone.

Tests: `GarmentSlots.test` (the cloth is on the trunk at the waist and on each ring at its mark), `FigureCloth.test` (what counts as closed cloth), `FigureGarments.test` (the hem from the drawing on short and long shins; the outer holds the inner on every build and in every pose), and `FigureMesh.test` (no loops walking, working, sitting, and lying, at 24 turns, with one and two hanging garments; the far side before the legs and the outermost first; the near side over them; the ceiling of a dress under a coat).

### The head slice

Owns `drawHead`, `FigureHead`, and a new `HeadCloth.h/.cpp` (`dressHead`, `underHeadCloth`, and the map between the template and directions from the head's middle). Today's `<cover>` works beside it until the redraw.

Tests: `HeadCloth.test` (each mark's direction; covered and bare at the forehead, ear, crown, and nape; a bun goes under a helmet and stays over a headband; long hair comes out below; an ear goes when both drawings cover it; the two sides' lines meet at the seam; a narrow gap and the edge of a loose hood show the head as it is without them; a mask shows only in the helmet's gap; nothing shows through a hat on three shapes of head, looking up, down, and asleep; the ceiling far off).

### The timing, then the redraw

The redraw owns `assets/world/garments/`, section 12's list, and scenario 39, whose bodies and headings are its regression pass. `EveryOutfitIsOneMeshAtEveryLevelOnEveryBuild` (`FigureGarments.test`) then covers slots through the shipped outfits.

### The garment alone

Owns `GarmentPicture.h/.cpp`, `AssetRegistry::garmentTemplate`, `LooseItem.h/.cpp` in world-view, and a garment's page in `apps/asset-manager`. It was built before the redraw, so it draws measured garments too.

Tests: `GarmentPicture.test` (the inside of the back shows in an open coat and an empty helmet and is covered under a closed front; no shoulder above the collar; the ceiling), `LooseItem.test` (every garment on the ground is drawn), and `SelectionSystem.test` (clicked and outlined where it lies). Scenarios 06 and 48 have the steps.

## 14. What the redraw loses

- The Long Coat and Padded Jacket have a collar on the neck's own bone. `body` ends at the neck base and no slot covers the neck, so it goes. In the game's view the head hides most of it.
