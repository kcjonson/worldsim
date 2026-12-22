# 2026-12-22 - Closed rooms are a step darker

## Summary

A closed room reads as indoors: one flat black fill at 5% lies over its area and everything in it, the floor, the furniture, the colonists, and the walls' caps and faces where they draw over it. It appears when the closing wall is built and goes when the loop breaks. This is "WOR-743, visible finished/enclosed building state", built from the spec of 2026-11-20.

## Details

- `RoomFillCache` (`libs/world-view/world/rendering/`) holds each room's area as triangles, its ring less the rooms inside it, tessellated when the room's geometry changes. It took over the tessellation the rooms overlay did for its own tint; the overlay now reads the cache.
- `RoomShadeRenderer` draws one fill a room in view. Colour and strength are `<RoomShade>` in `assets/config/construction/rendering.xml`, which `/api/dev/view-config` reloads in a running game.
- `/api/state?what=rooms` lists every room with its fill's area and what the shade drew over it last frame.

Three things had landed since the spec was written, and the architecture section now says what was built:

- **Night.** The night is one fill over the whole view. The shade draws after it, so a room is 5% darker than the ground outside it at midnight as at noon; under the night's half-opaque fill the step would have shrunk by however much of the pixel is the night's own colour.
- **Walls with height.** Walls draw with the uprights now, so the shade lies over them. It is the room's area in plan: a cap or face lifted out of that area is clear, one lifted over it is darker, as the wall look's design says.
- **World coordinates.** A room's ring is in its structure's frame. A fill keeps its first vertex as a world point and its mesh in metres from there, so it is exact wherever on the planet the room is and has no frame to go stale.

The renderer takes its rooms, fills, and camera as arguments each frame, as the night does, and not as pointers held from construction as the spec had it.

## Related Documentation

- [Building and construction architecture, Enclosed shade](../../technical/building-construction-architecture.md#enclosed-shade)
- [Building and construction, Enclosed Look](../../design/game-systems/world/building-construction.md#enclosed-look)
- [Scenario 41: Enclosed room shade](../../testing/scenarios/41-enclosed-room-shade.md)

## Next Steps

The formation pulse the design asks for when a room forms is still not built. Open-air enclosures wait for roofs.
