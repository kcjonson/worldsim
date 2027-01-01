# Rotatable placed items

**Epic:** WOR-1131 (Freely rotatable placed assets: showing height at any angle)
**Technical spec:** [Rotatable placed items: technical design](../../../technical/rendering/rotatable-placed-items.md)

Furniture, workstations, storage, and anything else a colonist crafts and the player places turns to any angle and still shows its height. The view is RimWorld's (a top-down plan with a sliver of each object's front showing below its top), with one difference: RimWorld turns objects in quarter turns, and here an object turns freely, so a workbench can sit square to a wall drawn at 20 degrees or stand at an angle in the middle of a room.

The look is a rough simulation of a 3D object made of boxes, drawn with flat vector art. Each item is a few upright blocks (parts). Each part has a drawing for its top and drawings for its sides. The top drawing turns with the item; each side drawing is laid onto the visible side of its block at a skew, the way a texture is laid onto a face, and shaded by a fixed light. One flat drawing of a side covers every angle.

## What the player sees

- A placed item's top is its plan, undistorted, turned to the item's angle.
- Below the top, the sides that face the viewer show, as tall as the item is. A side that faces away is hidden. Turns are clockwise on the screen. A workbench square to the screen shows its front; turned 35 degrees clockwise it shows its front and its right end, each foreshortened; turned 35 degrees the other way, its front and its left end; turned 180 degrees, its back.
- Sides are toned by the direction they face: a side facing west is lightest, one facing south is mid, and one facing south-east or east is darkest, turning with the one light from the upper left. Tops are not toned.
- Every part has a dark outline of constant width around its silhouette, and a lighter line round its top. Lines in the side drawings keep their width when the side is skewed; a thin plank seam on a side seen almost edge-on is as thin as it is on a side seen front-on. A side seen so nearly edge-on that its detail would be a smear shows its plain colour instead.
- Height reads the same everywhere. An item's height in metres sets how far its top rises up the screen, by one ratio shared with everything else that has height, walls included, so a 0.8 m workbench never looks taller than a 2.5 m wall drawn at full height. Walls and the tallest item share one height, 2.5 m. The default look draws walls short, so most items stand taller on the screen than the wall beside them, by design.
- Colonists and other items sort in front of or behind an item by where they stand relative to its footprint, along its whole length: a colonist standing at the front of a diagonal bench's left end draws in front of that end, and one standing behind its right end draws behind that end.
- Zoomed out, an item drops the fine detail its artist marked as fine (grain, stitching, small tools), as flora and the ground do, so a far view of a full workshop stays cheap.
- An item no colonist can stand to use (walled in, or its working side blocked) shows a blocked marker, its info panel notes that there is nowhere to stand, a toast says so when it happens, and nothing can be ordered or done at it.
- An item's body is what has a top over it: the plan of its parts that have height. A rug or a crafting area's patch is drawn but has no body. A body may have any outline, so an L-shaped counter keeps its inside corner, and a colonist can walk into it and stand there, drawn in front of the arm behind him and behind the arm in front.
- Colonists see over an item lower than their eyes (1.6 m): a workbench, a bed, or a table hides nothing. A taller item (a wardrobe, a tall shelf) blocks sight by its size, as any tall thing does: a narrow one casts a soft shadow, a wide one or one with an inside corner a hard one. The rule is the same for everything placed, so a big rock, lower than a colonist's eye, hides nothing either.

## Using an item

A colonist uses an item from a **use area**: a patch of ground in the item's frame that turns and moves with it. An item has one or many. A storage container is used from anywhere round it; a smelter only from a patch in front of its mouth; a long counter could be worked from either of two patches along its front.

A colonist walks to the nearest point of a use area he can reach and stand on, and works from there. Ground inside the item's body is never a place to stand; the inside corner of an L-shaped counter is, and a use area may be drawn there. An item that names no use area is used from anywhere within 0.7 m of its body, the construction pathing clearance.

A use area is usable when one colonist fits in it: somewhere in it there is room for the largest colonist's body (a disc 0.6 m across), on open walkable ground. One is enough; a use area serves one person at a time. An item whose drawn use area could never fit a colonist fails to load.

An item also has a **clearance**: space round its body that other items' bodies and walls stay out of. A Storage Box has none and can sit against another. A bed might keep a strip clear down one side so it can be got into; a forge might keep space round its hot sides. Clearance is walkable, it is not a wall, and two items' clearances may overlap: two benches facing each other can share one aisle.

Use areas and clearance follow the item when it moves. Placement checks them, and refuses an item that would leave another item no use area a colonist fits in. If walls later take the room in every use area, the item is blocked: it shows the blocked marker, its info panel says nowhere to stand, and a toast says so once, when it happens. While it is blocked, every order, command, and use of it is blocked in the task list: its rows read "Blocked: nowhere to stand", nothing is offered for it, a new order for it is refused with the toast, and the orders it already has (a station's bills) stay and wait rather than vanish. A colonist on his way to it, or working at it, drops that work at once, whatever else there is for him to do, and goes to other work; a short craft already under way finishes first. When room returns, it clears and the waiting orders go on. A use area in ground nobody has explored yet doesn't make an item blocked; its panel says the use area is unexplored. Which items a colonist knows about, and which he can reach, follow the same rules as everything else he works with.

## Placing an item

Placing works the way the drawing tools do: it snaps by default, and holding **Alt** drops the snaps that are about style and keeps the ones that are about fitting against what is there.

1. Pick the item (from the Production menu, or **Place** on a crafted item waiting in its crate). A ghost of the item follows the pointer, at the turn last used for that item this game, or front-down the first time. The ghost shows the item's use areas and clearance on the ground beneath it.
2. Turn it with the keyboard or the mouse.
   - **Q** turns it one step counter-clockwise, **E** one step clockwise.
   - Or press where the item goes and drag: the item stays where the press was and turns so its front faces the pointer. Once the drag has turned it, releasing keeps the new turn and goes back to ordinary placement, the item following the pointer again; nothing is placed, and a later click places it at that turn. A press that never moved past 4 logical pixels (`doubleClickDistancePx`, the drawing tools' click distance) is a click, which places it at the turn it shows.
3. The turn snaps, first that applies wins:
   1. **Square to a wall or a foundation edge.** Within 2 m of the item, the nearest wall face or foundation edge, built or blueprint, offers its direction and its four quarter turns (the direction itself and 90, 180, and 270 degrees from it). A turn within half an angle step (7.5 degrees) of one of those takes it.
   2. **The angle step.** Otherwise the turn rounds to a multiple of the angle step, 15 degrees, measured from front-down. The step is the drawing tools' angle step, one value for both.
   Q and E step to the next stop in their direction: the next multiple of 15 degrees, or a quarter turn of a nearby wall's direction if that comes first.
4. The position snaps flush. An item with a side parallel to a wall face, or to a side of another placed item, and within 0.3 m of it (the drawing tools' edge snap radius) slides until it touches: a workbench backs onto the wall, and a row of beds lines up side to side. A side with clearance stops that far off instead of touching. Otherwise the item sits where the pointer is.
5. Hold **Alt** to turn freely: no square-to-a-wall, no angle step, and Q and E turn by 1 degree. The flush slide stays, as the wall tools keep their snaps to existing corners and edges under Alt, so a freely turned item that happens to be parallel to a wall still backs onto it. The ground rules still apply.
6. A click where the item can't go places nothing; the ghost reads red and says why, in a word or two beside it: the ground isn't buildable (water, or within 50 km of a pole) or hasn't been seen, it overlaps another item or a spot a crate is waiting to be installed on, it is too close to an item or a wall for one of their clearances, no use area has room for a colonist (or its use areas are unexplored), or it would leave another item with no use area a colonist fits in.

The turn snaps whatever the drawing tools' Angle steps setting says: an item at a stray 3 degrees reads as a mistake, and an item has no rectangle tool to square it.

After the click whatever was picked from the Production menu (a Sleeping Spot, a Crafting Area) keeps its ghost on the pointer at the same turn, so several can be placed in a row. Giving a crate its spot ends placement with its one click.

**Esc** or right-click leaves placement. While placing, the key guide panel lists Q/E, drag to turn, and Alt.

Every placed item can be moved, except one that is dug (the Hole In The Ground) and the site it is dug at: furniture, beds, storage containers, and crafting stations, the Crafting Area and the Sleeping Spot included. **Move** on its panel packs it up where it stands, and a colonist carries the crate to the spot the player picks and installs it. A storage container keeps what it holds and its settings, and a station keeps its orders, the materials brought to it, and the work done on a part-done unit. Whoever was crafting at it stops, and the craft goes on from there once it is installed. Backing out with Esc or right-click before a spot is picked leaves the item in its crate where it stood, out of use, until it is placed again.

**Deconstruct**, on the panel of a placed item or its crate, orders it taken apart. A colonist who does construction work takes it down where it stands, or where its crate lies, and half of each thing its recipe takes comes back, rounded down, as for a wall. With no Construction skill that takes its craft time; a skilled builder is faster, as with walls. Until the work begins the panel reads "Waiting to be taken apart" with **Cancel**, and a cancel costs nothing: what a container holds, and a station's orders, materials, and part-done work, stay as they were. While the order stands nobody crafts at the item or brings anything into it, and it can't be moved; a crate waiting to be installed loses its spot. When the work begins everything it holds is put down, into storage in reach or on the ground beside it, and anything owned stays its owner's. An item made of nothing, the Crafting Area, the Sleeping Spot, and the Hole In The Ground today, has **Remove** in its place, which takes it away at once, in a pause too, and puts down what it held. A sleeper sleeps on through the order; the sleep ends when the bed or spot is gone, with the rest already had. An item no recipe makes has neither button, and nor has a crate somebody is carrying.

A placed item keeps its turn. Moving an item (relocating it) starts the ghost at the item's current turn, or, for one already waiting to be installed, at the turn chosen for its spot. A crafted item waiting to be installed shows its ghost, with its use areas and clearance, at the chosen spot and turn until it is installed there or the placement is cancelled, while a colonist carries it and sets it up included. A click on that ghost selects the item, the same as a click on its crate, and is the way to select it while it is carried; the ghost is picked before furniture, piles, and structures under it, which another click on the spot reaches, and after a colonist, an animal, or a crafting station.

While a spot is chosen the item's panel reads "Packaged (waiting to be installed)" and offers **Cancel** beside Place. Cancel takes the spot back: the ghost goes, the item stays in its crate where it lies, and Place can choose a spot again later. A colonist already carrying it sets it down where he stands, still in its crate; one already setting it up finishes the motion and installs nothing. A new spot or turn chosen while a colonist is setting it up is the one that counts: he finishes the motion, sets the crate down if he carried it, and it is then taken to the new spot. If he installs it before the player has clicked a new spot, choosing one ends by itself.

## The art contract

This section is for whoever draws an item. The worked numbers are for the demo workbench of the technical spec's worked example (a carcass, a worktop, a vise, and a toolbox), not the game's Workbench.

### What an item is made of

An item is a few **parts**. A part is an upright block: a footprint (a rectangle, or a regular polygon given by its side count and its circumradius), a bottom height and a top height in metres, a drawing for its top, and drawings for its sides. Parts are placed inside the item; one part can be placed many times (a stool's four legs are one leg part placed four times, each with its own offset and turn). Parts belong to their item: there is no library of parts shared between items.

A Storage Box is one part. That is the simplest item, and every placed item, however plain, is drawn this way.

Parts stand side by side or stack. Two parts whose footprints overlap must be separated in height (a worktop on its carcass); the higher draws over the lower. Two parts whose footprints don't overlap draw nearer-in-front, whatever their heights. An item whose parts overlap both in plan and in height fails to load.

The item's body, what colonists, walls, and other items can't pass through, is the plan of the parts that have height, seen from above: a slab on four legs is the slab's whole rectangle, so nothing stands under it, and an L of two blocks is an L. A flat part (a rug, a mat) has no body.

### Files

One SVG file per drawing, in the item's folder. A drawing used on several faces is one file. The item's XML says which file goes where; nothing about the item's structure lives in the SVG, so the files open and save cleanly in any vector program.

### Sizes

Drawings are fully vector and have no fixed resolution. Draw at whatever scale is comfortable; what matters is the proportions.

- A **top drawing** covers its part's footprint: its viewBox maps onto the footprint's bounding box, top-left to the back-left corner. A 3.0 m by 1.0 m slab's top is a drawing three times as wide as it is tall (`0 0 300 100`, or `0 0 3 1`, both work). For a round part the viewBox covers the bounding box of its corners, which is square only when the side count is a multiple of 4.
- A **side drawing** is the face seen straight on, flat: its viewBox maps onto a rectangle as wide as the face is long and as tall as the part is high. The demo workbench's carcass front, 2.84 m long and 0.72 m high, is a drawing 3.94 times as wide as it is tall. The drawing's left edge is the face's left end as seen standing in front of that face; its top edge is the part's top.
- A round part's sides are one drawing, a strip as wide as one facet, repeated on every facet. A 12-sided round of radius 0.4 m has facets 0.207 m wide and 0.5 m high (if the part is): a drawing 0.414 times as wide as it is tall.

A drawing's proportions must match its face to within 1%, or the item fails to load. Two faces share a drawing only when they have the same proportions; the drawing stretches to each.

Line widths in a drawing scale with the drawing: a stroke one hundredth of a 3 m face's width is 3 cm wide on the face.

### Detail levels

Mark fine detail with `data-lod`, as on ground and flora art: an element, or a `<g>` round several, with `data-lod="40"` is drawn only when the screen shows at least 40 pixels a metre (the game's zoom runs about 2 to 160, 24 by default). Unmarked shapes always draw. Put grain, stitching, nail heads, and the small things on a shelf under a `data-lod`; keep the shapes that say what the item is unmarked. An item lists the zooms it is built for with `<detailLevels>`, as flora does.

### Which faces need a drawing

The sides of a rectangle are named as someone standing in front of the item sees them: **front** (facing down the screen when the item is unturned), **back**, **left**, and **right**. Each side either has a drawing or is a plain colour. Draw a side when it carries detail the player should see (drawers, a firebox, shelves with goods); leave it plain when it is just material. A side that is never seen in practice (a wardrobe's back, if the player always puts it against a wall) still shows when the item is turned, so it gets at least its material colour.

A top with no drawing is a plain colour too. A top hidden under another part (a carcass under its worktop) is left plain.

### Use areas and clearance

Each is a set of shapes in the item's plan, in metres, written in the XML or drawn, mixed freely:

- In the XML: all round the item within a distance (the default use area), a circle at a point (a place to stand), or a rectangle.
- Drawn: an SVG in the item's folder whose filled shapes are the area. Its viewBox maps onto a rectangle the XML gives in the item's frame, so draw the area over a sketch of the item's plan at whatever scale suits. Strokes are ignored, so an outline of the item kept in the file as a guide doesn't count.

Clearance has a shorthand, one number for a margin all round the body; zero, the default, is none.

### Light, colour, and lines

- No baked light. Every drawing turns with the item, so nothing in it may assume where the light is: no highlight on one edge, no shadow on another, no gradient that reads as light falling. The game shades each side by the direction it faces. Draw the material's own colour, flat, with its own markings (grain, joints, stitching). This holds for tops as well as sides.
- Shading is applied over everything on a side, fills and lines alike, so a side's art darkens as a whole when it turns from the light.
- Outlines are the game's. Don't draw a silhouette outline round a drawing; the game draws one round each part. Draw lines inside the art (plank seams, drawer edges) as strokes, at the width they should look; they stay that width on any skew.
- Art stays inside its viewBox. A side's art is cut to its face, so anything past the edge is lost.
- What SVG may hold is what the asset pipeline reads already: paths and the basic shapes, filled and stroked in colours or gradients. No filters, masks, clip paths, text, images, patterns, markers, `<use>`, style sheets, or dashed strokes.

### What a typical item costs

| Item | Parts (unique, placed) | Drawings | Notes |
|---|---|---|---|
| Demo workbench | 4 unique, 4 placed (carcass, worktop, vise, toolbox) | 12: 3 tops, 9 sides | The carcass is 3 sides (front, back, both ends as one); the worktop has a top and one drawing for both ends, its long edges plain; the vise and toolbox carry the rest |
| Demo workbench body alone | 2 (carcass, worktop) | 5 | RimWorld draws a bench as 3 textures (south, north, east, with west mirrored) |
| Stool | 2 unique (leg, seat), 5 placed | 1 (the seat top) | Legs and seat sides are plain wood |
| The game's Workbench | 3 unique (leg, rail, worktop), 7 placed | 2: 1 top, 1 side | One leg drawing on all four faces of every leg; the tools on the worktop are in its top drawing; the worktop's edges and the rails, a few centimetres tall, are plain wood |
| Loom | 18 unique, 30 placed | 16: 11 tops, 5 sides | The most parts of any item, since it is open and its threads show through. The long sides of its warp and cloth beams use their top drawings. Its warp is three strips, and its rails and stretchers stop at the uprights: a long part that lies over one thing and under another can close a loop in the drawing order, and the load refuses it |

Most furniture lands between the stool and the demo workbench: a body part with a front drawing and a top, plus a part or two for what sits on it. Use areas and clearance are usually a line of XML each, or nothing.

## Out of scope

- Flora. Trees, bushes, and grass keep their billboard art and don't turn.
- Ground shadows. An item's parts carry the data a shadow needs (footprints and heights), and the shadows themselves are designed in WOR-1135 (Shadows: one soft-edge system for placed-item shadows, wall shadows, and sight edges).
- How walls are drawn. This spec sets the one height rule and the shared ratio; [Walls with height](../../../technical/rendering/walls-with-height.md) draws walls by it.
- Turning a placed item in place. An item is turned while it is placed or relocated, not afterwards on its own.
- Moving parts and animation. Drawers that open, a bellows that pumps: parts are static.
- Sloped or curved tops, parts that are not upright blocks, and one item standing under another (a chair pushed under a desk). An item's body is the plan of its parts with height, so nothing stands under a desktop.
- Day and night light. The light is fixed, one config value, and nothing in an asset depends on where it is.

## Addendum: decisions

A supplement, not part of the spec. Where it and the spec disagree, the spec is right. It holds the owner's decisions; the owner's words are dated 2026-11-20.

- The goal: "we want the same view style as rimworld, but infinitely rotatable." The starting idea was a freely rotated SVG top, SVG sides, and side height data: "place the top then model the box and skew of the sides (polygon skew) then paint the side asset on at a skew as if it were a texture"; "we're essentially roughly simulating if it were a 3d object that could be rotated, but by skewing the assets as if they were textures."
- Several blocks per item, chosen over one box per item with all the detail painted on its sides: "Parts is perfect. This is better than I expected."
- Placed items only: "not rotating flora. this is for placed items, furnature, workstations, crafted things."
- Parts reused within one item: "you have parts for the legs, but they're all essentially the same leg, so we wouldn't need unique assets for every leg. we should have some reusable part structure." Asked whether parts are shared across items or reused only within one: "Within one asset".
- One SVG per drawing, chosen over one SVG holding all of an item's drawings with structure in its metadata: "one per file I think would be easier to import and modify in vector programs because it wouldn't smash our unique structure or metadata, right?"
- The height ratio below 0.5, tuned with the walls. Shown a ratio of 0.5, he said: "I think it needs to be lower, because we'll need to get this visual style in line with wall height and size, it can't look like the station is taller than the walls. note: we have not worked on wall style yet, still need to do that, so its adjustable to tune the walls and assets together."
- Constant line widths: lines keep their width on skewed faces, rather than letting the skew thin them.
- Snapping: "snap by default, free on request. just like walls."
- A fixed light from the upper left, matching the flora art.
- Shadows moved to their own epic: "well, we'll want to do the shadows the same place we do other edge smoothing like the sight cones and wall shadows. should be a single approach, especially since they'll need to stack and maybe even effect each other. perhaps shadows should be their own follow up epic". They are WOR-1135 (Shadows: one soft-edge system for placed-item shadows, wall shadows, and sight edges).
- Fully vector, no pixel sizes, detail by level-of-detail tags: "we don't talk pixels here mate. assets can get as detailed as they want to be and have LOD tags. we already have this in code. these assets are fully vector. no raster anywhere".
- Use areas, one or many an item: "usage location. this should be one or many painted/defined areas that the asset can be accessed from or used from. a storage box would essentially just have a circle around it, but the smelter could only be used right in front of it."
- Clearance: "like usage location, but slightly different, clearance requirements. a box can be be placed right against another, but other items might need a little bit of space around them, either visually or functionally."
- Use areas and clearance as shapes, written in the XML or drawn, and shown in the asset manager: "the view/clearance areas are essentially shapes, we can either define them in the def XML OR have them as complex shapes like a part in the svg. I think for authoring large complex things an artist may want to draw and scale the shapes in there vector editor. but for simple things like a place to stand a circle at a point would be fine. in our asset viewer app, we'll need to see them visually."
- Sight by height. Asked whether placed items block sight, he chose "By height": an obstacle carries its height, a body lower than a colonist's eye height never casts a sight shadow or adds forest depth, a body at or above it follows the existing size rule, and no code names furniture. Asked whether that should reach rocks, since a big rock is 1.5 m tall: "big rocks not blocking sight was fine. I just set it that way to test shadows." The rule applies to every placed thing.
- Detail-level thresholds keep their existing units: "Keep them as they are".
- The body is the tops, any shape. Told that an item's collision would be the convex outline round all its parts: "thats not entirely true. a rug for instance has zero height, only a top texture and no collision. the collision should largely just be the TOP. sides arn't that high, camera is mostly above. so allowing complex shapes and shouldn't be that bad. we want to allow non-convex collision."
- Usable means one colonist fits, and a blocked item is loud. Asked how the player is told when every use area is blocked: "use areas should have a minimum volume, which is the size of the largest colonist collider. so long as anywhere in the use area can fit a single colonist collider, its useable by one person. after that, then it should have a marker, info panel not, and toast. (and all orders/commands/use blocked from the task list)". "info panel not" is read as "info panel note".
- Turning by keys and by drag. Asked how the player turns an item while placing it, he chose "Q/E and drag": Q and E step the turn, press and drag turns the front to the pointer, and Alt makes either free.
- Clearances share, and a broken rule refuses the placement. Asked whether two items' clearances may overlap and whether placement is refused when a body or clearance is violated or no use area has room, he chose "Share and refuse".
- A blocked station keeps its bills. Asked what happens to the bills queued on a station with nowhere to stand, he chose "Keep them, paused": they stay, and work resumes when room returns.
- The plan of record. Told the spec was still unread, he said "Continue means fully build out the rotatable assets as we planned", and chose to merge it as the plan.
