# Heads

**Status:** Design
**Created:** 2026-12-22

---

## What it is

Every colonist has the same head today: one smooth egg, differing only in size. This gives people heads of different shapes, each with a jaw and a chin, so faces can be told apart by more than hair and skin.

How the head is drawn is in [Skeleton figures](../../../technical/rendering/skeleton-figures.md). Hats and helmets are in [Clothing](./clothing/garment-art.md#helmets-and-hats).

## The shape

The top of the head, from the widest line up, stays a smooth dome. Below that line the sides run down to a **jaw corner**, then taper in to a **chin**. The outline never pinches in on the way: a narrowing above the chin reads as a light bulb.

The chin sits forward, under the mouth, and the underside of the jaw runs back and up from it to the ears. So a turned head shows a jawline. A small crease under the lip marks the chin from the front.

Seven numbers make a head:

| Number | What it does |
|---|---|
| Width | the whole head, across |
| Depth | the whole head, front to back |
| Crown | how high the top is |
| Face length | how far down the chin is |
| Jaw | how wide the face is at the jaw corner |
| Jaw corner | how far down that corner is |
| Chin | how wide the chin is |

Six heads that were sketched and agreed on. Width, depth, crown, and face length are multiples of today's head. Jaw and chin are shares of the head's width, and the jaw corner is a share of the way from the widest line down to the bottom of the chin.

| Head | Width | Depth | Crown | Face length | Jaw | Jaw corner | Chin |
|---|---|---|---|---|---|---|---|
| Oval | 0.93 | 0.98 | 1.03 | 1.16 | 0.86 | 0.50 | 0.42 |
| Square jaw | 0.96 | 0.97 | 0.98 | 1.12 | 0.97 | 0.62 | 0.56 |
| Pointed chin | 0.99 | 0.98 | 1.00 | 1.20 | 0.80 | 0.44 | 0.27 |
| Long | 0.85 | 0.98 | 1.06 | 1.30 | 0.90 | 0.58 | 0.46 |
| Full | 1.04 | 1.00 | 0.96 | 1.08 | 1.00 | 0.50 | 0.50 |

The sixth was today's head, for comparison. No colonist keeps it.

## Who gets which

A colonist's numbers are drawn from ranges, the way height and shoulders are now, so the heads above are points in the range and not a list of types. Heavier people lean toward a fuller jaw. The ranges are data, so a mod can change them.

The numbers belong to the person and never change. Choosing them in the settler pane waits for that pane.

## What has to follow

- **Face.** Eyes, brows, nose, and mouth stay where they are on the head. The longer face goes below the mouth, which is the room the chin needs.
- **Hair and ears** follow the head's surface. Nothing about a hair style is written for one head.
- **Beards** follow the jaw and hang from the chin, wherever it is.
- **Hats and helmets** are drawn once and fit all of them.

## From the game's camera

The camera looks down steeply, so a chin is partly hidden under the face. The game already moves the face up the head to show it while someone faces the viewer. The head's shape tips back with it, so the jaw and chin show too.

In the sketch the tip was 34 degrees, and it looked right face on. On a head turned 40 degrees it looked like lolling, so the tip has to ease off sooner as the head turns. From the front, in the Equipped tab, there's no tip.

At the normal zoom a head is only about 8 pixels across, so head shapes show when the player zooms in and in the Equipped tab.

## Proof before it's built

The shapes were agreed from a sketch made outside the game. Before the work goes on, the five heads get a picture from the game's own drawing code:

1. Bare, with each hair style, and with each beard, at eight headings and from the front
2. Tired, hurt, and asleep, where the head hangs or lies back
3. In the Helmet

It also gives the triangle count, since a dressed figure already uses nearly all of its budget at the normal zoom.

**First look, 2026-12-22.** The clothing proofs drew the square jaw, the pointed chin, and the full head with the game's own drawing code, content and awake, at eight headings: the first two bare with short hair, and all three in a helmet or a headband over a bun and long hair. The jaw and chin read, the face and hair follow the shape, and one helmet fits all three. A pointed head with a bun cost 85 more triangles than today's at the normal zoom, 1,626 against 1,541. The tip was the game's own face lift, which already eases off as the head turns, and nothing lolled at 45 degrees.

Still to draw: the oval and long heads as a set of their own, beards, the other hair styles, tired, hurt, and asleep, and the bare heads from the front.

## Open

- How far the head tips as it turns. The game's own easing looked right in the first look.
- Whether face features should vary too: eye spacing, nose, mouth width.

## Addendum: decisions

Kevin, 2026-12-22: "we need to account for various head geometries. heads are too round now". And of the first shapes, which had no chin: "they kinda need a chin". The second set, with the numbers above, was agreed.

Kevin, 2026-12-22, on the rules still marked draft: "Continue as you see fit". They were settled on that word as written.
