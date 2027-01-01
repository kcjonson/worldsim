# 2027-01-01 - The look of tilled ground

## Summary

Worked ground is drawn: dark soil over a patch's exact shape, with furrows along its rows (WOR-1888). Only the dev verb `till` works ground yet, so a player sees one change: a field's row lines now lie on the edges of its strips.

## Details

- `TilledGroundMesh` makes a patch's mesh. `TilledGroundRenderer`, which `EntityRenderer` owns, builds, uploads, and draws it, after the terrain and before the floors.
- The furrows are pieces cut by the ground's own edges, each even in tone from the middle of a furrow to the ridge beside it. Lines laid over the soil would have stuck out past slanted edges.
- A furrow's vertices hold 0 and 2, tinted with the soil's colour and laid over it at the furrows' strength. So their mean is the soil's colour, and neither a change of tone nor the fade with zoom makes a mesh again.
- A patch has a `revision` that moves with every join. One build a patch runs at a time, off the main thread, and the old mesh draws until the new one is all uploaded. A build is used even if the ground has been joined to since, or ground worked all the time would never show.
- A field's lines had their own spacing in `fields.xml`, and began half of it in from the nearest side. They are now a strip's width apart from the field's first corner, and that setting is gone.
- The soil's edge has no smoothing, since cedar gives instanced meshes none. Whether it needs a soft edge is to be judged in the game.

## Related Documentation

- [Ground state and strips](../../technical/ground-state-and-strips.md#the-look)
- [World-space depth sorting](../../technical/rendering/world-depth-sorting.md)

## Next Steps

- The soil's colour and the furrows' strength, from one labelled sheet
- WOR-1890: colonists till a field
