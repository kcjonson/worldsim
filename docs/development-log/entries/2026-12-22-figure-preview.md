# 2026-12-22 - Skeleton colonists, stage 8: the figure preview, and the colonist in his Gear tab

## Summary

Selecting `Human` in the asset manager opens a figure to work on: any clip, posture, outfit, hair style, beard, body, and turn, with the skeleton over him and what his mesh costs beside him. In the game, a colonist's Gear tab shows the colonist himself in what he wears, where a grey silhouette stood. This is stage 8 of `docs/technical/rendering/skeleton-figures.md`, the last.

## Details

### One path to a mesh

`FigureDrawing.cpp` held the figure key, the look, and the build as its own. They are `world/rendering/FigureKey.cpp/.h` now, and the game, the preview, and the Gear tab all go through `buildFigureMesh(key, look)`, so a preview cannot drift from the game.

### The stage

`world/rendering/FigureStage.cpp/.h` turns picks into a key and what stands by the figure, with no ui in it. The pickers' lists come from the loaded def. A seat, a surface, and a carried crate are found in the data by what the clip needs, not by name. One box, the largest body over every turn, gives one scale, so a slider never changes his size on the screen but by changing him.

### The panel

`apps/asset-manager/FigurePreview.cpp/.h` replaces the figure handling in `AssetThumbnail` and `AssetDetailView`, which is deleted. Picks outlive a selection and a Reload. A mesh is built when a pick changes or a cycle reaches a step it has not shown.

### The Gear tab

`GearFigure` in `GearTabView.cpp` draws his `ecs::Body` and `ecs::Worn`, standing and facing the viewer. It is neutral: no mood posture, and nothing carried, since the hand slots beside it say what he holds.

### Two faults the close view found

- Scalp showed at the crown of long hair, and of short hair with the head tilted back: a cover quad that crossed the head's seen edge was dropped whole. It is cut at the edge.
- A line one pixel wide ran down a sitter where his slices met: a chair's strip painted between the two could round past the cut. The slice painted later overlaps it by half a millimetre.

Both were in the game as well.

## Related Documentation

- `docs/technical/rendering/skeleton-figures.md` (5.1, 5.6, 5.9, section 8)
- `docs/testing/scenarios/06-asset-manager-browse.md` ("Figures")
- `docs/testing/scenarios/39-colonist-bodies.md` (the Gear tab step)

## Next Steps

The design's open questions (section 10), among them whether the crew picker and the avatars show the person.
