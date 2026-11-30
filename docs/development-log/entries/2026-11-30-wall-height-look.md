# 2026-11-30 - Wall look: walls with height

## Summary

Walls were drawn as flat plan bands with no height, beside placed items that now stand up as boxes in a planometric oblique view. Kevin's brief: "the key item here is that walls need to visually have a height." Approaches were mocked in rounds and the result is the design spec [Wall look](../../design/game-systems/world/wall-look.md): a wall is a prism (a lifted cap, a base tapered out 0.08 m, faces between), a default short-wall view with a lift of 0.08 per metre of height, a full-height view at the placed items' 0.35, and a full-height view with roofs, plus shadows from one light, depth-strip sorting, a joins requirement, and a local reveal around colonists and the cursor. Docs only; nothing was built. Kevin's words below are dated 2026-11-30.

## Details

### What was mocked, and why each fell away

First round, seven approaches:

| Mock | What it was | Outcome |
|---|---|---|
| A | Flat band, as walls draw now | No height, the problem itself |
| B | Straight-down cap, a bevel, a cast shadow | "B is closest to what I was thinking. but visually needs more height." |
| C | Full-height extruded south face | Not chosen as the default; it is the full-height view |
| D | Cutaway | Not chosen |
| E | Perspective lean | Not chosen |
| F | Fading south face | Not chosen as such; led to the reveal options below |
| G | Roofs | Kept as a later view: "in the future we should have the option to toggle on full height walls, and full height walls with a roof." |

Second round, B made taller:

| Mock | What it was | Outcome |
|---|---|---|
| B1 | Long hard shadow | Not chosen; B3 preferred |
| B2 | Feathered shadow, bright caps, dimmed rooms | Not chosen |
| B3 | A thin strip of the south face plus a long shadow | "I'm leaning towards B3. what would it look like if you could see a little of the wall on the left and right of vertical walls." |
| B4 | A skirt toward the shadow | Not chosen |

Third round, side strips on walls running up and down the screen:

| Mock | What it was | Outcome |
|---|---|---|
| B3a | Side strips in one tone | Not chosen |
| B3b | Side strips lit from the upper left | "B3B works." Chosen |
| B3c | Wider side strips | Not chosen |

The side strips became the base taper: the base is the footprint offset outward 0.08 m, so every face shows `taper + lift * n.y` across its edge, which covers south faces, both sides of a north to south wall, and every angle between with one rule.

Reveal options, for tall things in front of colonists:

| Mock | What it was | Outcome |
|---|---|---|
| F2 | Local reveal: a soft circle round each covered colonist and the cursor thins the tall thing | Kevin's own proposal, written into the spec: "I think there is another option like F but also on top of the of the wall fading, colonists and the cursor increase visibility around them. we'll need this for when colonists walk behind trees" |
| F3 | The whole wall or crown fades | Not yet compared by Kevin against F2 |
| F4 | A colonist's silhouette drawn through what covers it | Not yet compared by Kevin against F2 |

F2 is the least confirmed part of the spec: Kevin proposed it but has not chosen it against F3 and F4 with the mocks side by side.

### Numbers from the mock

The mock drew a 0.22 m wood wall, 2.4 m tall, lifting 0.19 m (`wallLift` 0.08), with a 0.08 m taper (0.38 m at the ground). Wood colours: cap #C8915A, face toward the light #AF7E49 (0.875 of the cap), south face #6F4D2D (0.555), face away from the light #583D24 (0.44). These became the spec's shade anchors 0.88, 0.56, and 0.44. Shadows ran 0.66 m per metre of height (2.4 m wall 1.6 m, 1.5 m shelf 1.0 m, 0.5 m box 0.33 m), shorter than the true 1.19 m at 40 degrees of elevation so they don't fill the rooms. The reveal ran 10% opacity to 0.5 m round a colonist, solid at 0.9 m, and 0.9 m to 1.4 m round the cursor.

### Other things Kevin said

- "note in your mock that the storage box is overlapping the wall, which is incorrect." The spec's draw order puts walls in the depth-strip sort placed items use, so a box against the inside of a south wall is covered by that wall's cap and a shelf against a north wall draws over it.
- "note that in your mocks the angle joins look awful. we'll need to do those better." The mock drew each wall as separate overlapping pieces. The spec builds cap and base from the joined footprint the plan already uses, so a joint clean in plan is clean with height, and lists the join cases a build must show.
- "yes, walls need to be in the draw order." Walls sort with colonists, items, and trees by depth strips, as placed items do.
- "its by design that most items are taller than the short wall view." The short-wall view lifts walls 0.08 per metre and items keep 0.35, so an item flush inside a north wall overlaps that wall's cap once its top is above 0.20 / 0.35 = 0.57 m, and rises past the whole wall above (0.20 + thickness) / 0.35 = 1.00 / 1.14 / 1.43 m for Light / Standard / Heavy walls (0.15 / 0.20 / 0.30 m). A workbench (0.8 m worktop, 1.0 m at its toolbox) overlaps the cap; a 1.5 m shelf clears the wall. This is the look of that view. It supersedes, for the short-wall view, the line quoted in the rotatable placed items design, "it can't look like the station is taller than the walls".
- "and we should have a max item height constant for putting things inside. all our furnature and almost everything for now should be under that hight." Shipped placed items: Storage Box 0.5 m, Workbench 1.0 m, Shelf 1.5 m, Crafting Area flat; TestTallBox, a test asset, is 2.0 m.
- "the max item height and the wall height are the same constant and it should be 2.5m". One config constant, `wallHeight`, 2.5 m, is every wall's height and the most anything placed indoors may stand; an item may be exactly as tall as the wall. No shipped item exceeds it. The mocks were drawn with 2.4 m walls, and every figure in the spec is recomputed for 2.5 m.

### Rules written as design that await Kevin

These are the orchestrating session's calls, written into the spec and tracked on the epic:

- The outline and highlight values: the placed-item part outline reused, and a highlight 0.04 m wide, the cap colour lightened about 18%, inset 0.03 m, on cap edges facing the light (measured from the approved mock).
- Small sizes: no stroke under one screen pixel, and faces under one pixel not drawn.
- Openings: on the face in every view, on the cap only in the short-wall view; door sill 0 and head 2.0 m, window sill 0.9 m and head 2.0 m (mock values); a door's leaf fills its opening on the face, and a colonist standing in a door's opening draws in front of the leaf and the face there, up to the head, and behind the wall above the head.
- The taper band draws with the ground, and the rest of the wall sorts as its depth strips.
- Unbuilt walls draw flat; tools act on the plan footprint; the player visibility cover draws over walls.
- The 0.66 m of shadow per metre of height is stated in the wall look for walls; placed-item shadows belong to the shadows work.
- An item taller than the wall height is an outdoor item which says so in its definition, and asset validation reports one that does not.

### Docs that now disagree, left alone

- `docs/design/game-systems/world/rotatable-placed-items.md` and `docs/technical/rendering/rotatable-placed-items.md` assign the wall look to another ticket, and the design says a 0.8 m workbench never looks taller than a 2.4 m wall.
- `docs/technical/rendering/world-depth-sorting.md` draws walls in the ground layer under every upright.
- `docs/technical/building-construction-architecture.md` draws wall tops below colonists and items.

### Undecided

- How the enclosed-room shade (one plan layer bounded by wall centrelines, per `building-construction.md`) meets a lifted cap and inward faces is not designed; the spec is silent on it.

### Known gaps

- The mock's joins were poor (overlapping pieces with seams); the spec states the requirement, not what the mock did.

### Prior art

A survey of store pages and wikis, not verified play, grouped by how each game shows wall height:

| Family | Games |
|---|---|
| Flat cap and outline | Dwarf Fortress, Rise to Ruins, Hotline Miami, Door Kickers, Songs of Syx |
| Cap plus cast shadow | RimWorld (also a thin darker strip along the south edge of east to west walls), Clanfolk, Prison Architect, Dungeondraft |
| Cap plus extruded south face | Factorio, Amazing Cultivation Simulator, Necesse, Core Keeper, Judgment: Apocalypse Survival Simulation, Stardew Valley |
| Splayed or radial | The Legend of Zelda: A Link to the Past, Teleglitch |
| Cutaway | The Sims, Space Haven |
| Fade on occlusion | Project Zomboid |
| Roofs on and off | Clanfolk, Going Medieval, Project Zomboid |

The chosen look sits between the second and third families: a cap and a cast shadow, with a short extruded face on every side that faces the viewer.

### Files

- Created `docs/design/game-systems/world/wall-look.md`.
- Indexed in `docs/design/INDEX.md`; in `docs/design/game-systems/world/building-construction.md` the Visuals view paragraph now points at the wall look, and "Wall south-face rendering" left its out-of-scope list.

## Related Documentation

- [Wall look](../../design/game-systems/world/wall-look.md)
- [Building & Construction](../../design/game-systems/world/building-construction.md)
- [Rotatable placed items](../../design/game-systems/world/rotatable-placed-items.md) and its [technical design](../../technical/rendering/rotatable-placed-items.md)
- [Roofs](../../design/game-systems/world/roofs.md)
- [Sight softening](../../technical/sight-softening.md)

## Next Steps

- Kevin to pick between the local reveal (F2) and the alternatives (F3, F4).
- Kevin to confirm the rules written as design above.
- Decide where the three-state view setting lives in the interface.
