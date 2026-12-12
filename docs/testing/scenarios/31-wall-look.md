# Scenario 31: Wall look

**Status:** ready  
**Last verified:** 2026-12-11: steps 1 to 8 by dev verbs at zooms 3 and 8 (steps 6 and 7 placed at 16.5,1, 17.5,5, and 21,3); steps 9 to 12 earlier the same day; steps 13 to 16 the same day in a room of step 1's four walls alone, step 15 with a box 2.5 m tall

Built walls stand as short prisms: a cap inset on every side, toned faces on the sides that face the
viewer, mitres at corners and joins with no seam, a highlight along the lit cap edges, an outline,
and doors and windows across the cap. Walls still being built stay flat. The look can be tuned while
the game runs. An item taller than a wall is refused inside a room and stands outdoors. Spec: [walls-with-height.md](../../technical/rendering/walls-with-height.md).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Then
`curl.exe "http://127.0.0.1:<PORT>/api/dev/reveal?on=1"` and a built foundation east of the river:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/foundation?pts=14,0;22,0;22,6;14,6&material=Wood&built=1"
```

Look with `camera&x=18&y=3&zoom=3` (the default zoom) and `zoom=8`, screenshots from
`/api/ui/screenshot`.

---

## Steps

1. `walls?pts=15,1;21,1;21,5;15,5&material=Wood&thickness=Standard&host=1&built=1&close=1`: a closed
   room. Each wall's cap is narrower than its base on every side; the south wall shows a darker face
   below its cap, and the north wall shows the same face on its inside; the corners are mitred with no
   seam or gap.
2. `what=walls`: one graph, `view` `short`, `lift` 0.08, `level` 24, `viewsResident` 1.
3. `walls?pts=15,5;17,3.5&material=Wood&thickness=Light&host=1&built=1&close=0`: a Light wall from the
   south-west corner, drawn as its cap and outline alone, joined to the corner with no seam.
4. `walls?pts=19.5,1;19.5,5&material=Wood&thickness=Heavy&host=1&built=1&close=0`: a Heavy wall
   meeting the north and south walls in two T joins, its side faces wider than a Standard wall's.
5. At zoom 3, a Standard wall's east and west faces, its outline, and its highlight are each a pixel wide or more;
   the highlight runs along the north and west cap edges only.
6. `opening?type=Door&pt=16.5,1&built=1` and `opening?type=Window&pt=17.5,5&built=1` (by point: step 4
   split the north and south walls into new ids): the door and the window draw across the whole cap, the
   window's glass between its frame.
7. `opening?type=Door&seg=2&t=0.5&built=0` (segment 2 is the east wall, which step 4 left whole): an
   unbuilt door on the built east wall draws see-through over the cap.
8. Read `what=walls` twice a few seconds apart: `viewBuilds` holds still.
9. Edit the staged `assets/config/rendering/view.xml` beside the executable (or the source, then build
   the `world-sim` target): `walls taperFraction="0.35"`. `view-config` answers
   `"changed":["walls taperFraction"]`; the faces widen and the caps narrow.
10. Set `<glassColor>#FF2020FF</glassColor>` in the staged `construction/rendering.xml`. `view-config`
    answers `"renderingChanged":["Opening glassColor"]`; the window's glass turns red.
11. Set `taperFraction="0.9"` and `<glassColor>#FF20</glassColor>`. `view-config` is a 400 naming
    `taperFraction` and `glassColor`, saying each file kept its running config; the walls look as they
    did after step 10, and `viewBuilds` has not moved.
12. Restore both files and run `view-config`: the walls look as they did before step 9 (the shipped taper, blue-grey glass).
13. `spawn?def=TestOverWallBox&at=18,3&n=1&scatter=0&turn=0` (a plain box 1.2 m square and 3 m tall, half a
    metre over the walls' 2.5 m), in the west room: a 400 naming "Too tall for indoors".
14. `spawn?def=TestOverWallBox&at=25,3&n=1&scatter=0&turn=0`: placed, outdoors east of the foundation (a
    400 naming "Not buildable ground" means a tree stands there: move it a metre).
15. `spawn?def=TestTallBox&at=18,3&n=1&scatter=0&turn=0` (2 m tall): placed in the room.
16. `place?def=TestOverWallBox` and move the pointer into the room at `16.3,3`: the ghost is red with
    "Too tall for indoors" beside it, and `what=placement` reads `valid` false with that `reason`. Move it
    onto open ground east of the foundation: the ghost is valid. Right-click to leave.
17. `control?action=exit`.
