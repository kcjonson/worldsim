# Clothing

**Status:** Design
**Created:** 2026-12-22

---

## What it is

Colonists wear real clothes. A shirt is woven, sewn, carried home, put on, taken off, and put away in somebody's own box, and it stays the same shirt the whole way: the same material, the same colour, the same owner. Colonists dress themselves, and the player can lean on that choice as much or as little as they like.

This doc covers what can be worn together, what a garment is made of, how colonists choose and change clothes, and how a garment is made and modded. Who owns a garment, and where it goes when it's taken off, is [Ownership](./ownership.md). How a garment is drawn on a body is [Skeleton figures](../../../technical/rendering/skeleton-figures.md). Hands, belt slots, and pack capacity are [Equipment](./equipment.md).

The decisions behind this are in the [addendum](#addendum-decisions).

## What can be worn together

A garment names the **places** it covers and the **layer** it's worn on. One place on one layer is a **spot**: body on the clothes layer is where a shirt goes, body on the over layer is where a jacket goes. A garment fills one or more spots, and two garments clash only when they share one. That's the whole rule, and there are no lists of which garment goes with which, so clothes from two mods work together without either knowing about the other.

**Places:** head, face, neck, body (arms included), hands, legs, feet, back, belt.

**Layers**, innermost first:

| Layer | Holds |
|---|---|
| Underwear | Underclothes, socks |
| Clothes | Shirts, trousers, dresses, shoes, boots, caps |
| Over | Coats, jackets, gloves, scarves, wool hats |
| Armour | Breastplates, helmets |

Back and belt have no layers. Each holds one thing, a pack or a tool belt, which is gear and never comes on or off for a condition, sleep aside.

A garment can cover several places. A dress takes body and legs on the clothes layer, so it clashes with both a shirt and trousers. Putting on something that clashes takes off whatever it clashes with.

The ten garments the game ships:

| Garment | Places | Layer |
|---|---|---|
| Underclothes | body, legs | Underwear |
| Shirt | body | Clothes |
| Trousers | legs | Clothes |
| Shoes, Boots | feet | Clothes |
| Long Coat | body, legs | Over |
| Padded Jacket | body | Over |
| Breastplate | body, legs | Armour |
| Helmet | head | Armour |
| Backpack | back | none |

So a padded jacket goes under a breastplate, a cap stays on under a helmet, and nobody wears two coats.

A place is something the garment states. It isn't worked out from the shape: boots reach up the shin but only cover the feet, or they'd clash with trousers.

Layers also decide what's drawn outside what. Where two garments on one layer meet, the one on the legs lies outside: shirts are always tucked into the waistband.

## What colonists do by themselves

Every slot on a colonist (a spot, above) starts on **Auto**: colonists wear what they like, out of what there is. The player never has to touch any of it.

Nothing here is an absolute. Everything below adds weight to a choice, and the colonist takes the best of what's around:

- **Theirs** weighs heavily. A garment that belongs to someone else is never picked.
- **Near** weighs heavily too. There's a limit on how far anyone goes for clothes, 100 m to start with.
- **How it suits the temperature**, while they're too cold or too hot.
- **What the player asked for**: the types ticked for a slot, and the outfits that [conditions](#conditions) trigger.
- Later, wear, quality, and the colonist's own taste as a small pull ([Preferences](./preferences.md)).

Putting something on makes it [theirs](./ownership.md).

### Too cold, too hot

Temperature is a [need](./needs.md#temperature), and clothes are one way to meet it. Each colonist has their own comfort band, and a garment shifts it: a coat insulates, and light clothes don't, or cool.

- **Too cold:** they look for something warmer, among their own things first. If they own nothing that helps, they go for things nobody owns.
- **Too hot:** they take off outer layers. The shirt and trousers never just come off, but they can be swapped for lighter ones, a flannel shirt and long trousers for a t-shirt and shorts.

### A change of mind lasts

Leaving the comfort band sets off a moment, "I'm cold" or "I'm hot", with a timer on it. Until the timer runs out the colonist looks for clothes that help, and the opposite moment can't start. Someone who steps out of a heated house into the cold gets "I'm cold"; if they then walk somewhere really hot, "I'm hot" waits for the timer. So nobody bobs in and out of a coat at a doorway.

### Swapping

What comes off stays on them, in the pack, on the belt, or wherever else they have room, so they can swap back. What they can carry and the slots they have still hold ([Equipment](./equipment.md)).

They lean against carrying two things for the same slot. A coat or a pair of gloves goes on and off and comes along; a light shirt and a heavy shirt don't both.

What they don't want to carry goes into storage, and on the ground only if there's none: their own container first, then a shared one. It's still theirs in either ([Ownership](./ownership.md#where-a-thing-goes-when-its-put-away)).

Changing happens between jobs, never in the middle of one, and it has to be worth the trip: nobody swaps between two equal shirts. Each garment takes a moment to put on or take off, more for armour. If an urgent need cuts in, the colonist goes as they are and finishes dressing after.

**Bed.** Packs and armour come off to sleep and go back on in the morning. They wait beside the bed, a pack with its contents still in it.

## Outfits

An **outfit** is a named set of clothing, and that's all it is. The player makes it and names it: "Logging", "Winter", "Sunday best". It belongs to nobody, it has no conditions of its own, and nothing in it is ranked above anything else.

It's made slot by slot, always by type, from the [tree of types](#the-tree-of-types), the same way a colonist's own slot is. A slot with nothing ticked is one the outfit says nothing about, so Logging can be a pair of work gloves and no more.

A new colony has no outfits.

### The tree of types

Types of clothing are a nested tree of checkboxes, from broad to narrow:

```
All outerwear
  Coats
    Bulletproof Coat
      Red Bulletproof Coat
```

Ticking a branch ticks everything under it, and the player can open it and untick some. A ticked branch also takes in types added to it later. The tree goes as deep as the clothes do and comes from their definitions, so a mod's coat turns up under Coats by itself. It's always types, never the actual garments in the colony, and there's no separate setting for material or colour: a red one is in the tree only when it's a type of its own.

## Conditions

**Conditions trigger outfits.** A condition is something that's so right now: it's raining, they're asleep, they're fighting, they're logging. They all work the same way, and weather is only one kind. The player says which outfits, one or several, each one triggers.

The list is open, and it will get very long: radiation, germs, electromagnetic storms, and whatever a mod adds. So each condition is a definition in data that says what sets it off, and nothing in the choosing, the ownership rules, or the screens knows one condition from another. Adding one never means changing those. Garments don't know about conditions either: a condition triggers an outfit, and the outfit names the clothes.

The first ones:

| Condition | Example | Needs |
|---|---|---|
| Activity | a row of the [work priorities](./work-priorities.md) tree, at any depth: Fell trees, or all of Gathering | the work tree |
| Sleep | nightclothes | |
| Time | between two hours of the day | |
| Weather | rain, snow | weather in the game ([Weather](../world/weather.md)) |
| Temperature | below 5 °C, above 28 °C | air temperature in the game |
| Combat | armour on | combat, which has no design yet |

While a condition holds, everything in its outfits weighs more in the colonist's choice. That's the whole effect. It doesn't order anyone into anything: a colonist with no work gloves within reach fells trees without them, and one who's freezing can keep a coat on that the outfit doesn't name. When the condition ends the weight goes with it.

Several conditions can hold at once, and each adds its own weight. There's no order between them. On a cold day at the trees, gloves from Logging and a coat from Winter both weigh more, and the colonist wears both.

A colonist changes for a real stretch of an activity, not for one tree.

### For one colonist

The player can also say which outfits a condition triggers for one colonist alone, from that colonist's details or from the conditions screen. The outfits are the same shared ones.

## What the player sees

- **Clothing, on the colonist details pane.** The colonist, with the slots around them. Each slot is on Auto, or on the types of clothing the player ticked for it. Taking a slot off Auto shows the [tree of types](#the-tree-of-types) that go there, and the colonist picks among the ticked ones. It's types and nothing else: it doesn't say which exist in the colony, how many, or where. The pane doesn't explain what Auto chooses.
- **Outfits screen.** The list of outfits, each one an item in it. The player makes, names, copies, and deletes them, and opens one to tick types slot by slot. No people, conditions, or ranking here.
- **Conditions screen.** A different screen from outfits. It lists the conditions the player has set up, not every one there is, and each says plainly what sets it off and which outfits it triggers. Adding one is a pick from the full list, grouped and searchable, since that list can be huge.

## A garment is a thing

Every garment is its own thing, on a body, in a box, or on the ground. It keeps its definition, its material, and its owner, and later its wear, wetness, and quality. Two garments never merge into a stack.

Every garment has a mass in kilograms and is a one-hand thing, coats and breastplates included, so any of them can go in a pack. Clothing is an item category of its own.

Garments are stored in any container that takes clothing. The Storage Box is one.

On the ground a garment is its **front view** with nobody in it: a shirt lying flat is just the shirt seen from the front, in its own colours, at whatever turn it landed. There's no folded bundle. The game puts it together from the same drawings the worn garment uses, with the arms held out a little so it reads as a shirt, so nobody draws a separate lying-down picture.

With no wearer, an open collar shows the inside of the back, in a darker shade, where it would show skin. A tailcoat's tails show below its front the same way.

## Materials and colour

A garment asks for a kind of material, such as "any cloth", and the material it was made from decides its colour. One Shirt definition is a linen shirt or a wool one. Later the material also decides warmth, mass, and how fast it wears.

A material is the item it was cut from, Cotton Cloth for instance. The garment's main colour is the cloth's colour. Its other named colours (trim, lining) are lighter or darker shades of it, or fixed where they're something else, like a buckle.

There's no dyeing. If it comes later it comes as cloth: a recipe that makes Red Cotton Cloth, and a shirt made from that is red, with no change to the shirt.

Starting clothes follow the same rule. They're made of cloth the crew brought, in more colours than the colony can weave, so a crew still lands looking like different people.

## Making clothes

| Step | Where | From | Makes |
|---|---|---|---|
| Improvised | Crafting Area | Plant Fiber | an improvised shirt, trousers, and shoes |
| Weaving | the Loom, made at the Workbench | Plant Fiber, later flax, cotton, and wool | cloth: Reed Cloth from Plant Fiber |
| Tailoring | a tailoring bench | cloth | shirts, trousers, coats, jackets, underclothes, work gloves, and nightshirts |

Plant Fiber already comes from reeds, so a colony can clothe itself from the first day, badly. Improvised clothes are garments of their own that look the part, not a worse Shirt. The improvised pieces, Work Gloves, and Nightshirt are new garments; the last two give felling and sleep something to wear. Lighter clothes, a t-shirt and shorts, come with warmth.

Amounts stay small and carries few, since one carry stands for more than it shows. An order names the garment and can limit the material.

Leather waits for butchering, and boots and armour wait for leather and metal. Until then a colony has only the ones it landed with. How a colonist learns to make better clothes is left for later; the first version uses the rule recipes have now.

## Starting clothes

What each colonist wears at the start is chosen in the settler pane when starting a game, and they land in it, owning it. It isn't rolled at landing. Until that pane is built, today's weighted roll stands in.

## Making and modding garments

An artist draws a garment, and the drawing is the garment. They draw the cloth laid flat on a standard set of **slots**, and the game wraps it onto the skeleton. It then fits any body, in any pose, from any direction, so nobody draws it once per body and facing. RimWorld needs 16 to 32 pictures for each.

### Slots

Every garment draws on the same slots, and a garment can't add its own. It uses as many as it needs.

| Slot | Covers | Sides |
|---|---|---|
| `head` | the whole head: crown, brow, ears, jaw, and chin | front, back |
| `body` | the collar down to the crotch, without the arms | front, back |
| `left-arm`, `right-arm` | shoulder to wrist, across the elbow | front, back |
| `left-hand`, `right-hand` | the hand | front, back |
| `left-leg`, `right-leg` | hip to ankle, across the knee | front, back |
| `legs` | one cloth hanging from the hips round both legs | front, back |
| `left-foot`, `right-foot` | the foot | top, sole |

Kevin set `body`, the legs, and front and back. Splitting the arms, hands, and feet the same way, and where each slot starts and ends, follow from that.

`legs` isn't for trousers. It's a dress, a kilt, the bottom of a long coat, or a tailcoat's tails, drawn on the back only. A garment can use `legs`, `left-leg`, and `right-leg` together, or just one of them.

Left and right are the wearer's. In a front view the wearer's left is on the viewer's right, and the template says so.

A slot isn't a place. Places say what a garment clashes with, and slots say where its cloth is drawn. A shirt covers one place, the body, and draws on three slots; trousers cover the legs and draw their seat and waistband on `body`.

### Drawing on a slot

- Each side of each slot has a **template**, an SVG of fixed size with the waist, hip, elbow, knee, and shoulder marked, and on the head the brow, ears, jaw, and chin. A point on the template is always the same point on the body, whatever the body's size.
- **Where there's drawing there's cloth.** Where there's none, whatever is underneath shows. Necklines, sleeve lengths, hems, open fronts, and holes all come from the outline that was drawn.
- Front and back meet at the side seam, and over the top of the shoulders. There's no side view to draw.
- The template is the surface unrolled, so the middle is the centre front or back and the edges are the seams.
- The head's template is simply the head as it looks from the front, and from behind. The two meet over the crown, past the ears, and under the chin.
- Fine detail carries the same `data-lod` tag as every other drawing in the game: the zoom, in pixels a metre, it first shows at. Buttons, stitching, and pleats belong at 48 or closer; 24 is the default zoom. There's one drawing, never a simpler copy for far away.
- How far the cloth stands off the body is a number for each slot, with one for its start and one for its end, so a sleeve or a trouser leg can flare. `legs` starts at the looseness `body` ends with, or there's a step at the waist.
- Within one garment, `body` lies over `legs`, and `legs` over each leg.
- From the game's camera the head hides most of the collar. A bow tie barely shows, so detail at the neck is mostly for the front view.

### Files

The file names are the slot names, so there's nothing to hook up. A tailcoat:

```
garments/Tailcoat/
  Tailcoat.xml
  body-front.svg         lapels, buttons
  body-back.svg
  left-arm-front.svg
  left-arm-back.svg
  legs-back.svg          the tails
```

The XML holds what a drawing can't say: the name, places, layer, kind, material, colours, and looseness. In outline, with the exact words left to the technical design:

```xml
<garment fits="Human" kind="coat" layer="Over" places="body" material="any cloth">
  <color name="main"/>
  <color name="lapel" shade="0.6"/>
  <slot name="body"      loose="0.014"/>
  <slot name="left-arm"  loose="0.012 0.018"/>
  <slot name="right-arm" mirror="left-arm"/>
  <slot name="legs"      loose="0.014 0.05"/>
</garment>
```

**One side only.** A slot with no drawing is bare, so a shirt with one sleeve is a shirt with one arm drawn. The XML can say an arm, hand, leg, or foot is the other one mirrored. A mirrored drawing flips any lettering, so a sleeve with writing on it is drawn twice.

**Plain backs.** The XML can ask for a plain back, cut to the front's outline in the main colour. A simple shirt is then two drawings and the XML.

**Forgotten drawings.** One arm without the other, or a front without a back, is reported as a warning unless the XML says it's meant.

**Colours.** A shape in the drawing can be tagged with one of the garment's named colours. A shape tagged main takes the colour of the cloth it was made from, and anything untagged stays exactly as drawn.

### Helmets and hats

A helmet is drawn like any other garment, on `head-front.svg` and `head-back.svg`. The gap left in the front is the face opening, and a nose bar or a cheek piece is part of the drawing. The face itself is always drawn under it, so a visor or a mask covers a face by being drawn there.

**It fits every head.** Heads differ in length, jaw, and chin ([Heads](./heads.md)), and the drawing follows the marks on the template, so one helmet fits all of them. A metal helmet therefore bends a little to a square or a full jaw. That's accepted: the other choice is gaps, or a jaw poking through.

**Hair is hidden where it's covered,** and nothing in the XML says so:

- Hair on the head shows only where there's no drawing over it.
- Hair that stands off the head, a bun or a crest, goes when the place it grows from is covered.
- Hair that hangs below the drawing still shows, so long hair comes out under a helmet.
- A headband leaves the crown bare, so a bun stays.
- Ears follow the same rule.

A cap and a helmet are on different layers, and both are drawn on `head`. The helmet stands outside the cap, and the cap shows only where the helmet has a gap.

On the ground a helmet is its front view with the dark inside of its back showing through the face opening.

Horns, a plume, and a crest stick out of the head, so they're measured shapes added to the drawing. A wide brim comes from a Lua script.

**A wide brim is worn tipped back,** about 25 degrees. The camera is so steep that a level brim of 13 cm covers the whole face but the mouth, and one of 8 cm still covers most of the eyes. Tipped back, the face shows whenever the person faces the camera. Chosen from the proof below; Kevin hasn't ruled on it.

### What isn't drawn on slots

- **Solid things**, like a backpack or a breastplate's shoulder plates, are built from measurements in the XML, as every garment is today. One garment can mix the two: a breastplate's chest drawn, its shoulders measured.
- **Cloth that hangs free of the body**, like a cape, a poncho, or a wide brim, is built by a Lua script, the way the bed blanket is. The script runs once and its result is kept, never every frame. It's given the body's measurements, and it says which side of the cloth is the outside. The game then moves the cloth with the back or the head, and pushes a cape clear of the legs in each pose.

The garments the game ships are redrawn on slots, all but the Backpack, and the measured way of making cloth goes when they are:

| Garment | Slots |
|---|---|
| Underclothes, Trousers | `body`, both legs |
| Shirt, Padded Jacket | `body`, both arms |
| Long Coat | `body`, both arms, `legs` |
| Shoes | both feet |
| Boots | both feet, both legs |
| Helmet | `head` |
| Breastplate | `body` and both legs, its shoulder plates measured |

### What the engine needs first

From a review of the code on 2026-12-22. All of it is built but the head's (6), which is next; [Garments drawn on slots](../../../technical/rendering/garment-slots.md) says how:

1. **Show what's underneath.** Only the outermost garment was drawn on each stretch of the body, so an open jacket would have shown no shirt.
2. **Bend a drawing round the body.** The marks on garments made of pieces are drawn whole or left out, by how much of them faces the viewer. A drawing has to be cut up so it bends, and cut off where it turns out of sight.
3. **Dress each side separately.** Both arms always got the same sleeve.
4. **Draw the far side of hanging cloth behind the legs.** It was always painted over them, so tails would have covered the legs from the front. Legs under hanging cloth also have to be drawn before the body: after it, a heavy person's trousers paint over the back of their jacket.
5. **Allow more than one hanging garment.** A dress under a long coat was an error. On the far side the outermost garment is drawn first.
6. **Cover the head by what's drawn.** A helmet today is a colour painted above a fixed line round the head, with the hair hidden above that line. The drawing replaces the line.
7. **Outline the figure, not each garment, at the default zoom.** An outline is never thinner than a pixel, and one down each side of an open jacket covers the shirt between them. Close up each garment gets a thin line, and it follows the drawn edge, or it closes an opening.

**What a drawing costs.** A dressed figure is budgeted about 1,540 triangles at the default zoom and uses nearly all of them. The first tuxedo test drew about 35,000. A light version draws 2,177, against 1,673 for today's Long Coat, and looks nearly the same there. Close up it's about 12,600 against 10,536. The engine has to do what the light version did:

- Leave out what the `data-lod` tags leave out, and use the body's own tags for shading.
- Cut a drawing only where the body bends, more finely close up, and join the pieces that needn't be separate.
- At the default zoom, outline each large shape once, not every piece of it.
- Skip skin and cloth that's fully covered.

That's still about 40% over budget, and a dress under a long coat draws about 2,570. The budget came from a guess at what fifty figures could cost, never a timing. So the first engine version is timed with fifty dressed figures on an idle machine, and that sets the budget and each garment's limit.

**Caching.** The game already keeps a dressed figure's finished triangles for each pose, direction, and zoom level it's seen in, up to a memory limit, and drawn garments are part of the same figure, so they're kept too. Wrapping is paid once for each. The kept triangles are still drawn every frame and still take memory, so the count matters anyway.

### Proofs before anything is built on this

Each part gets a picture proof on a moving body first, judged from the game's steep camera before the front view, and set beside the colonists as they look today. The look from above is already right, so a proof that's worse there fails, however good it is from the front.

1. An open tuxedo jacket with tails over a shirt, standing and walking, at eight headings. **Done 2026-12-22, results below.**
2. The same, sitting and asleep. **Done.**
3. A striped shirt with one sleeve, arms bent, watching the elbow, the shoulder top, and the side seam. **Done.**
4. A dress under a long coat, mid-stride. **Done.**
5. The first and third at the default zoom, on a lean and a heavy body, with their triangle counts. **Done, but for the striped shirt on a lean body.**
6. Front view with nobody in it: a shirt, a long coat, boots, and a helmet. **Done.**
7. From Lua: a cape and a wide-brimmed hat. **Done.**
8. The Helmet and a headband, over a bun and over long hair, on a pointed, a square, and a full head, at eight headings. **Done.**

If a proof fails, this section changes before the work goes on.

**The tuxedo, 2026-12-22.** A throwaway program, not kept, wrapped nine flat SVGs onto the game's own skeleton, clips, and camera: a jacket with tails and a shirt, on the base body, with today's trousers and shoes.

- The drawings hold their place through the whole walk at all eight headings. The opening, lapels, back seams, tails, elbows, and shoulders all read, about as clean as today's Long Coat beside it. Kevin's word on the look of the light version, 2026-12-22: "It looks ok."
- At the default zoom the jacket, lapels, and shirt read, once only the figure's outer edge was outlined. Buttons and seams mostly don't.
- It drew about 35,000 triangles at the default zoom. A second version the same day, tagged with `data-lod` and cut as above, drew 2,177 and held together through the same walk at all eight headings. What it lost at the default zoom is the buttons and seams, which barely showed. No frame times were taken.
- Walking diagonally away, the outline has a small nick on the far side. The cause wasn't found.

**The rest of the body, 2026-12-22.** The same program, with the light wrapping, one frame of each pose at eight headings. Judged by eye; Kevin was sent the pictures and hasn't ruled on them.

| | Default zoom | Close up |
|---|---|---|
| Tuxedo, sitting | 2,059 | 12,204 |
| Tuxedo, asleep | 2,116 | 11,876 |
| Tuxedo, walking, heavy body | 2,050 | 12,622 |
| Striped shirt with one sleeve | 2,033 | 12,562 |
| Dress under an open coat, walking | 2,535 | 14,807 |
| Dress under an open coat, sitting | 2,568 | 14,685 |

- All of them hold together. Tails and skirts follow the lap when sitting, a sleeve can be left off one arm, and the drawings stretch to a lean or a heavy body without a new drawing.
- Two faults came up and were fixed: the trousers over a heavy back and the closed opening, both in the list above.
- The top of an arm template is the ball of the shoulder, so a stripe there comes out as a ring, and an empty strip as a white disc. The template says so.
- Stripes about 3 cm wide turn to speckle at the default zoom, where a pixel is about 4 cm. A pattern that fine gets a `data-lod` tag, over a plain colour that stands for it from further off.
- Nobody was drawn in a real chair or bed, only in the pose.

**The front view, the head, and Lua cloth, 2026-12-22.** The same program, with three of the heads from [Heads](./heads.md), the square jaw, the pointed chin, and the full one. Judged by eye the same way.

| At the default zoom, standing | Triangles |
|---|---|
| Today's round head, bun | 1,541 |
| Pointed chin, bun | 1,626 |
| The same with a headband | 1,738 |
| The same with the Helmet | 1,936 |
| Pointed chin, long hair | 1,603 |
| The same with the Helmet | 2,028 |
| The same with a wide hat | 2,053 |

A cape added 380 to a walking colonist, 1,957 against 1,577.

- **Front view.** A shirt, an open coat, boots, and a helmet all read at once with nobody in them. The inside has to be much darker than the outside, or an open coat looks closed and a nose bar vanishes. Boots work from the front; stood up and seen from the game's camera they don't.
- **Front view, still to fix.** Turning the arms out lifts the shoulders above the collar a little. The pieces were cut as finely as on a body, so a shirt on the ground was 1,223 triangles at the default zoom. It's flat and never bends, so it should be far cheaper.
- **Helmet and headband.** One drawing fits all three heads, with no jaw poking through and no gaps. The bun goes under the helmet and stays with the headband, and long hair comes out below both.
- **Cape.** It hangs right standing, walking, sitting, and asleep, at eight headings.
- **Not tried:** a cape in a real chair or with a pack on, and a poncho.

### In the asset manager

The [asset manager](../../features/asset-manager/README.md) is for browsing what's on disk, and maybe editing it one day. A garment there is its files: the XML definition, the drawing for each slot, and any Lua script, shown as themselves, with any problems found in them.

Its picture, on the page and in the list, is the garment alone from the front, never on a body. That's the same drawing that lies on the ground. Today both show it on a bare person, which this replaces.

Dressing a figure in it is a later extension and no part of the base view. The Human's own page keeps its figure and outfit picker.

## First version, and what waits

**In:** places and layers; garments as things with a material and an owner; storing, wearing, and swapping; improvised clothes, the loom, and the tailoring bench; slots on Auto or on ticked types; outfits; and conditions, with activity, sleep, and time first.

Drawing garments on slots comes in with the first version once its proofs pass. The limit of one hanging garment is gone, so a dress or a Nightshirt goes under a coat.

**Waits:**

- Warmth, "I'm cold" and "I'm hot", lighter clothes, and temperature and weather conditions, for air temperature and heated buildings in the game ([Weather](../world/weather.md)). Clothes then shift a colonist's comfort band, by material and garment.
- Combat conditions and protection, for combat.
- Wear and repair, [wetness](../world/wetness.md), and quality.
- Leather, dyed cloth, and learning better clothing.
- What clothes do for mood and work speed. A nice shirt should lift mood quietly for as long as it's worn ([Mood](./mood.md)).

Until warmth lands, clothes change how colonists look and give the colony something to make, and little else.

## Open

- How long "I'm cold" and "I'm hot" last. Tuning.
- Where a cape goes. The proof hung it from the shoulders close against the back, which leaves no room for a pack, so the likely answer is on the back in place of one.
- How far is too far to go for clothes, and how long a stretch is long enough. Tuning.

## Related documents

- [Ownership](./ownership.md): whose garment it is, and where it goes when it comes off
- [Heads](./heads.md): the head shapes a helmet has to fit
- [Equipment](./equipment.md): hands, belt, and pack
- [Schedules](./schedules.md): named schedules that colonists follow
- [Work priorities](./work-priorities.md): the tree of work that activity conditions name
- [Needs](./needs.md): the comfort band
- [Skeleton figures](../../../technical/rendering/skeleton-figures.md): how garments are drawn
- [Garments](../../../public/data/garments.md): the definition as the game reads it today

## Addendum: decisions

Kevin, 2026-12-23, on the whole of outfits, replacing the ordered sets, the Everyday outfit, "only" sets, and following an outfit in the older decisions below. By default: "all slots are set to auto, colonists can wear whatever they want", they're moved by "a need calculation for temperature", they "prefer to wear things they own", and "we don't want bobbling". On outfits: "these are not unique to a colonist, they're just sets of clothing. that is all." On conditions: "this is not a condition for a set, but a condition that triggers a colonist now having a preference to wear that set (once again, just changing the weighting calc, no absolutes)". And: "the set management and the condition management are two unique interfaces." On the screens, the same day: "outfits don't have any sort of ranking within them", and "the clothing is on the colonist details pane." On conditions: "weather is just one type of condition", and "there will be MANY more conditions in the future, radiation, germs, electromagnetic storms, it can be a HUGE list." And: "conditions trigger outfits." On taking a slot off Auto, replacing assigning one actual garment: "this has nothing to do with what available. its just a list of types", "its a checkbox list of types 't-shirt, long sleeve shirt, dress shirt'". On outfits using the same lists: "yes. its always by types for that slot." On the list itself: "its a nested tree 'all upperwear' 'coats' 'bulletproof coat' 'red bulletproof coat' or something like that." The top one was corrected the same day: "I meant all outerwear."

Kevin, 2026-12-22, agreed: SVG is artwork laid onto a garment, not whole garments (replaced the same day, below); new shapes come from a Lua script; the places and layers above; and a first version of making, storing, wearing, and swapping, with warmth designed but waiting on air temperature.

Kevin, 2026-12-22, on outfits: "it will default to one outfit for all climate conditions, but the user can open an advanced pane and specify what types of clothing should be worn for various things. certainly tempature, but perhaps even for activities. imagine that you had a set of clothes for logging to change into, or even for combat."

Kevin, 2026-12-22, on the default: "I don't want colonists stripping down as the default scenario, even in hot weather. if we have the concept of layers, base clothes (pants and shirt) and over layers then the default could be that over layers are removable".

Kevin, 2026-12-22, on entries: they need to run from "a coat" to "only this exact coat". "this will be a UI challenge mostly, but the code will need to support it".

Kevin, 2026-12-23, on limiting an entry by material and colour, from the mock of the outfits screen: "no on material and color. too complicated."

Kevin, 2026-12-23, on the simple view: "simple mode means that you pick a thing that is on a ground or chest and assign it to a person and they wear it, or they pick their own (opaquely)". And: "simple mode is just an opaque view of advanced where you don't see whats going on", "they're not different functionality." And, with a picture of the figure and its slots: "the base/default mode still looks like this, slots showing. they're all just 'auto' by default, or hard assigned". On Advanced, which showed the sets as columns of a grid: "I have no idea what those columns are in advanced mode".

Kevin, 2026-12-22, on sets: "a set should only fill the places it names. so if you had a set with a hat, when that set activates it would not remove everything else. actually we can make this a property of the set 'only' or 'exclusive' sets would remove everything else". The list is ordered, and the order is the priority.

Kevin, 2026-12-22, on changing: agreed that a colonist changes only for a real stretch of work with the clothes close by, with "a strong weighted bias towards nearby (and a strong bias towards things they own)".

Kevin, 2026-12-22, agreed: improvised clothes from Plant Fiber at the Crafting Area, a loom for cloth, a tailoring bench for the rest, and leather once there's butchering.

Kevin, 2026-12-22, already settled before this doc: packs and armour come off to sleep, starting clothes are chosen in the settler pane, and the Back slot shows the worn pack.

Kevin, 2026-12-22, on colour: "for now its the raw material color. perhaps in the future you could create 'red cotton cloth' instead of just 'cotton cloth' and then the garment would be red if made from the red cloth".

Kevin, 2026-12-22, on the ground: "no folded state, just its shape lying on the ground", and "a lying flat shirt is just the front view shirt".

Kevin, 2026-12-22, on the asset manager: "the base view is just the svg assets directly in the asset editor. in the future we can have a 'display on a figure' extension." And: "the shirt shouldn't be on a body in the asset manager". And: it "primarily is a tool to browse whats on disk, and maybe edit in the future."

Kevin, 2026-12-22, on drawing garments: "think as a creator. I want to make a fancy shirt, a tuxedo. I'm an asset artist, I draw my shirt. I now have an SVG. how do I add it?" One drawing wrapped all the way round was turned down: "the front and back of a tux are very different". So was a part for tails: "thats a non standard attribute. we need fixed slots to draw on". On the slots: "no skirt. left leg, right leg, or legs (both) and could be all three or just one", and "we need one sleeved shirts for sure".

Kevin, 2026-12-22, on helmets: agreed, from a sketch of one helmet on six heads, that helmets are drawn on the head slot and fit every head shape, and that what's covered decides what hair shows.

Kevin, 2026-12-22: how a colonist learns better clothing is left for later. [Skills](./skills.md) and [Technology discovery](./technology-discovery.md) disagree on it.

Kevin, 2026-12-22, on the rules still marked draft: "Continue as you see fit". The rest were settled on that word as written, all but two, answered the same day. A choice of tucked or loose shirts: "Too much detail. No", and then "Shirts are always tucked." A separate order to wear one garment: "There is a whole system of controls for how outfits work planned. This is included in those requirements". So it's an outfit entry for that exact garment and nothing more.

## Addendum: prior work

- **RimWorld** uses places and layers with the same clash rule, and mods add garments and layers to it freely. Its base game has no gloves or boots, trousers don't show, and players report parkas in heatwaves.
- **Going Medieval** has one head slot, so a cap and a helmet evict each other. Swapped clothes were dropped on the spot and forbidden. Seasonal outfits came in 1.0 after years of requests.
- **Project Zomboid** lists clashes in pairs, hundreds of them, in one file that mods fight over. Its people are 3D models in a 2D world: modders supply a male and a female model for a garment, and masks hide the clothes underneath so they don't poke through.
- **Dwarf Fortress** adds up bulk against a limit, which players can't predict, and owned rags pile up because nobody lets go of them.
- **The Sims 4** has the player build outfits and the game switch them. The common complaint is that people don't change back, or freeze before they change.
