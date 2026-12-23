# Drawing garments

Part of [Clothing](./README.md). How an artist or a modder makes one.

An artist draws a garment, and the drawing is the garment. They draw the cloth laid flat on a standard set of **slots**, and the game wraps it onto the skeleton. It then fits any body, in any pose, from any direction, so nobody draws it once per body and facing. RimWorld needs 16 to 32 pictures for each.

## Drawing slots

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

Drawing slots aren't the [slots](./slots.md) clothes are worn in. Those say what a garment clashes with, and drawing slots say where its cloth is drawn. A shirt is worn in one, Tops, and drawn on three; trousers are worn in Bottoms and draw their seat and waistband on `body`.

## Drawing on a slot

- Each side of each slot has a **template**, an SVG of fixed size with the waist, hip, elbow, knee, and shoulder marked, and on the head the brow, ears, jaw, and chin. A point on the template is always the same point on the body, whatever the body's size.
- **Where there's drawing there's cloth.** Where there's none, whatever is underneath shows. Necklines, sleeve lengths, hems, open fronts, and holes all come from the outline that was drawn.
- Front and back meet at the side seam, and over the top of the shoulders. There's no side view to draw.
- The template is the surface unrolled, so the middle is the centre front or back and the edges are the seams.
- The head's template is simply the head as it looks from the front, and from behind. The two meet over the crown, past the ears, and under the chin.
- Fine detail carries the same `data-lod` tag as every other drawing in the game: the zoom, in pixels a metre, it first shows at. Buttons, stitching, and pleats belong at 48 or closer; 24 is the default zoom. There's one drawing, never a simpler copy for far away.
- How far the cloth stands off the body is a number for each slot, with one for its start and one for its end, so a sleeve or a trouser leg can flare. `legs` starts at the looseness `body` ends with, or there's a step at the waist.
- Within one garment, `body` lies over `legs`, and `legs` over each leg.
- From the game's camera the head hides most of the collar. A bow tie barely shows, so detail at the neck is mostly for the front view.

## Files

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

The XML holds what a drawing can't say: the name, the slot it's worn in, its place in the tree of types, material, colours, and looseness. In outline, with the exact words left to the technical design:

```xml
<garment fits="Human" wornIn="Outerwear" type="Coats" material="any cloth">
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

## Helmets and hats

A helmet is drawn like any other garment, on `head-front.svg` and `head-back.svg`. The gap left in the front is the face opening, and a nose bar or a cheek piece is part of the drawing. The face itself is always drawn under it, so a visor or a mask covers a face by being drawn there.

**It fits every head.** Heads differ in length, jaw, and chin ([Heads](../heads.md)), and the drawing follows the marks on the template, so one helmet fits all of them. A metal helmet therefore bends a little to a square or a full jaw. That's accepted: the other choice is gaps, or a jaw poking through.

**Hair is hidden where it's covered,** and nothing in the XML says so:

- Hair on the head shows only where there's no drawing over it.
- Hair that stands off the head, a bun or a crest, goes when the place it grows from is covered.
- Hair that hangs below the drawing still shows, so long hair comes out under a helmet.
- A headband leaves the crown bare, so a bun stays.
- Ears follow the same rule.

A cap and a helmet are both worn on the head, so one is never drawn over the other.

On the ground a helmet is its front view with the dark inside of its back showing through the face opening.

Horns, a plume, and a crest stick out of the head, so they're measured shapes added to the drawing. A wide brim comes from a Lua script.

**A wide brim is worn tipped back,** about 25 degrees. The camera is so steep that a level brim of 13 cm covers the whole face but the mouth, and one of 8 cm still covers most of the eyes. Tipped back, the face shows whenever the person faces the camera. Chosen from the [proof](./garment-proofs.md); Kevin hasn't ruled on it.

## What isn't drawn on slots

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

## In the asset manager

The [asset manager](../../../features/asset-manager/README.md) is for browsing what's on disk, and maybe editing it one day. A garment there is its files: the XML definition, the drawing for each slot, and any Lua script, shown as themselves, with any problems found in them.

Its picture, on the page and in the list, is the garment alone from the front, never on a body. That's the same drawing that lies on the ground. Today both show it on a bare person, which this replaces.

Dressing a figure in it is a later extension and no part of the base view. The Human's own page keeps its figure and outfit picker.

## Decisions

Kevin, 2026-12-22, on drawing garments: "think as a creator. I want to make a fancy shirt, a tuxedo. I'm an asset artist, I draw my shirt. I now have an SVG. how do I add it?" One drawing wrapped all the way round was turned down: "the front and back of a tux are very different". So was a part for tails: "thats a non standard attribute. we need fixed slots to draw on". On the slots: "no skirt. left leg, right leg, or legs (both) and could be all three or just one", and "we need one sleeved shirts for sure".

Kevin, 2026-12-22, on helmets: agreed, from a sketch of one helmet on six heads, that helmets are drawn on the head slot and fit every head shape, and that what's covered decides what hair shows.

Kevin, 2026-12-22, on the asset manager: "the base view is just the svg assets directly in the asset editor. in the future we can have a 'display on a figure' extension." And: "the shirt shouldn't be on a body in the asset manager". And: it "primarily is a tool to browse whats on disk, and maybe edit in the future."
