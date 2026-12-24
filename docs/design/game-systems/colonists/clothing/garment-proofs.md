# Garment proofs

Part of [Clothing](./README.md). What [drawing garments](./garment-art.md) asks of the engine, and the picture proofs it rests on.

## What the engine needs first

From a review of the code on 2026-12-22. All of it is built but the head's (6), which is next; [Garments drawn on slots](../../../../technical/rendering/garment-slots.md) says how:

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

## Proofs before anything is built on this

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

**The front view, the head, and Lua cloth, 2026-12-22.** The same program, with three of the heads from [Heads](../heads.md), the square jaw, the pointed chin, and the full one. Judged by eye the same way.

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
- **Front view, fixed since.** Turning the arms out lifted the shoulders above the collar a little, so the sleeves are let down to the collar's line. The pieces were cut as finely as on a body, so a shirt on the ground was 1,223 triangles at the default zoom. It's flat and never bends, and it is 102 now.
- **Helmet and headband.** One drawing fits all three heads, with no jaw poking through and no gaps. The bun goes under the helmet and stays with the headband, and long hair comes out below both.
- **Cape.** It hangs right standing, walking, sitting, and asleep, at eight headings.
- **Not tried:** a cape in a real chair or with a pack on, and a poncho.
