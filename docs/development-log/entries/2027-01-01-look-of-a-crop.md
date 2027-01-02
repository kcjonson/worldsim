# 2027-01-01 - The look of a crop

## Summary

What is sown can be seen (WOR-1896): plants stand in rows through their stages, sown ground has its furrows raked nearly flat, and cut ground has stubble. Only the dev verb `sow` sows yet.

## Details

- `CropRenderer` draws stands as groundcover is drawn, from lists of places worked out from the ground and the planting. It lists four blocks a frame, of 32 by 32 slots, and only where a stand changed stage or the ground changed.
- Its meshes are the templates the load already makes to check a crop, so a stage first needed in play builds nothing. They go to the GPU one a frame when the crop is first sown.
- Stands fade with zoom as short flora does, by one function now (`assets::shortFloraAlpha`), and the soil takes their average colour as they go.
- Stubble is cut straws in the patch's mesh, some 500,000 vertices a hectare, each placed by a hash of its row. It was the furrows in a straw colour at first, which looked like fresher tilling.
- `TilledGroundRenderer` has one rule for ground that changes hands: a replaced mesh is kept under the patches, and a joined stretch over them, until every change not drawn at that moment is drawn. It replaces the stretch's own rule. Without it, the patch that lost ground could be drawn without it some frames before the patch that gained it.
- `RowsCamera` is the camera for anything measured along a field's rows, which both renderers use.

## Related Documentation

- [Crops](../../technical/crops.md#the-look)
- [Ground state and strips](../../technical/ground-state-and-strips.md#the-look)
- [World-space depth sorting](../../technical/rendering/world-depth-sorting.md)

## Next Steps

- A perf baseline of a ripe hectare in view, on an idle machine. Timed on a busy one it needs no detail levels
- The furrows of sown ground and the stubble, from one labelled sheet
- WOR-1883: colonists sow (item 5)
