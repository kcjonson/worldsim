# 2026-12-22 - Skeleton colonists, stage 6: moods as posture

## Summary

A colonist's mood shows in how he stands. Fine, he stands easy; in the Low and Very low bands he slumps; Collapsing, he is doubled over; in a low-mood episode he has his hands on his hips and a scowl. Zoomed in, his face says the same. A joyful stance is defined and nothing in the game gives it yet. This is stage 6 of `docs/technical/rendering/skeleton-figures.md`.

## Details

### Postures

`clips.xml` has five `<posture>` elements: held drives, laid over whatever clip plays (`layPosture`, `figure/FigurePose.cpp`). A channel a posture drives takes the posture's value in place of the clip's. The lean, head, and shoulder channels are taken over every clip; a limb's only over `stand`, so a walker keeps his stride, a worker's hands stay pinned to the surface, and a sitter's legs stay the seat's. A lying clip takes none.

`Human.xml` has the `<postures>` table that says who holds which: asleep none, in an episode upset, Collapsing hurt, Very low and Low tired, Content content. `ecs::PostureSystem` settles it once a tick for every creature with a mood and keeps it in `ecs::Posture`; the drawing only reads it. A band the table names that `mood.xml` lacks is refused when the config loads.

### Faces

`face.xml` has all six expressions, and `FigureHead.cpp` draws the eyes (open, closed, happy, lidded, angry, shut) and mouths (smile, small, open, flat, frown, grimace). A clip's own expression comes first, then the posture's, then `content`.

An eye that is a line has a flat dark mark from the iris's level, so a hurt, joyful, or sleeping face is not eyeless between the levels.

Tired is a deeper slump than the approved look's: more lean, shoulders further down and forward, arms hanging forward, feet together, so it reads at the default zoom. Head pitch for tired and upset is less than the approved look's numbers (5 and 4 degrees, from 9): at 9 the mouth turned out of sight under this view and the eyes sat at the head's lower edge.

### A band held at its edge

The sim's band is the band mood is in, with nothing to steady it, and mood eases a few points an hour, so a mood sitting at a band's edge would flip the stance each time it crossed. The posture goes by a band of its own (`ecs::steadyBand`): it leaves the band it holds only once mood is 2 points past that band's edge. The mood panel and toasts read the sim's band as before.

### The mesh table

The posture is in the figure key. A stander's mood change is one mesh, built that frame; a walker's is his heading's cycle again, one mesh a frame as he reaches each step, drawing the mesh he holds meanwhile. Meshes of the posture he left stay until the table's bound lets them go, so going back costs nothing. Each posture a colonist has walked in is a walk of its own in the table.

### Dev API

`/api/dev/mood` sets a colonist's mood, `/api/dev/posture` forces a posture (the only way joyful is seen), and the colonists view reports `posture` and `postureForced`.

## Known defects

- At the default zoom tired is weakest from straight behind.
- Over a walk, work, and a seat a posture is the lean, head, and face only.
- A lowered head hides most of the mouth; brows and eyes carry the face.
- A change of posture is instant, as every pose change is.

## Related Documentation

- `docs/technical/rendering/skeleton-figures.md` (4.6, 4.10, 5.1, 5.14, section 8)
- `docs/public/data/figures.md` (postures, posture, expression)
- `docs/testing/scenarios/32-low-mood.md` ("His stance")
- `docs/testing/README.md` (the `mood` and `posture` verbs)

## Next Steps

Stage 7, carrying. A trigger for the joyful stance waits on the game having a moment of joy.
