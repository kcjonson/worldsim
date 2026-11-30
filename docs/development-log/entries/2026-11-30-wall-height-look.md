# 2026-11-30 - Wall look: walls with height

## Summary

Walls were drawn as flat plan bands with no height, beside placed items that now stand up as boxes in a planometric oblique view. Kevin's brief: "the key item here is that walls need to visually have a height." Approaches were mocked in rounds and the result is the design spec [Wall look](../../design/game-systems/world/wall-look.md): a wall is a tapered prism (a base at the blueprint's width, a lifted cap inset by a taper of 0.2 of the wall's thickness a side, faces between), a default short-wall view with a lift of 0.08 per metre of height, a full-height view at the placed items' 0.35, and a full-height view with roofs, plus shadows from one light, depth-strip sorting, and a joins requirement. How colonists hidden behind tall things are shown is a follow-up spec. Docs only; nothing was built. Kevin's words below are dated 2026-11-30.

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

The side strips became a taper between base and cap, so every face shows `taper + lift * n.y` across its edge, which covers south faces, both sides of a north to south wall, and every angle between with one rule. The mocks and the first drafts drew the base offset outward 0.08 m past the footprint; Kevin later turned the taper inward (see Decided after the figures).

Reveal options, for tall things in front of colonists:

| Mock | What it was | Outcome |
|---|---|---|
| F2 | Local reveal: a soft circle round each covered colonist and the cursor thins the tall thing | Kevin's own proposal: "I think there is another option like F but also on top of the of the wall fading, colonists and the cursor increase visibility around them. we'll need this for when colonists walk behind trees" |
| F3 | The whole wall or crown fades | Not compared |
| F4 | A colonist's silhouette drawn through what covers it | Not compared |

The reveal is out of the wall look. Kevin: "followup spec, not part of this yet."

### Numbers from the mock

The mock drew a 0.22 m wood wall, 2.4 m tall, lifting 0.19 m (`wallLift` 0.08), with a 0.08 m taper (0.38 m at the ground). Wood colours: cap #C8915A, face toward the light #AF7E49 (0.875 of the cap), south face #6F4D2D (0.555), face away from the light #583D24 (0.44). These became the spec's shade anchors 0.88, 0.56, and 0.44. Shadows ran 0.66 m per metre of height (2.4 m wall 1.6 m, 1.5 m shelf 1.0 m, 0.5 m box 0.33 m), shorter than the true 1.19 m at 40 degrees of elevation so they don't fill the rooms. The reveal ran 10% opacity to 0.5 m round a colonist, solid at 0.9 m, and 0.9 m to 1.4 m round the cursor.

### Other things Kevin said

- "note in your mock that the storage box is overlapping the wall, which is incorrect." The spec's draw order puts walls in the depth-strip sort placed items use, so a box against the inside of a south wall is covered by that wall's cap and a shelf against a north wall draws over it.
- "note that in your mocks the angle joins look awful. we'll need to do those better." The mock drew each wall as separate overlapping pieces. The spec builds cap and base from the joined footprint the plan already uses, so a joint clean in plan is clean with height, and lists the join cases a build must show.
- "yes, walls need to be in the draw order." Walls sort with colonists, items, and trees by depth strips, as placed items do.
- "its by design that most items are taller than the short wall view." The short-wall view lifts walls 0.08 per metre and items keep 0.35, so an item flush inside a north wall, whose top's back edge draws 0.35 x its height up the screen from the wall's inner face, overlaps that wall's cap once that rise passes the cap's south edge, one taper (0.2 x thickness) in from the inner face and lifted 0.20 m: above (0.20 + 0.2 x thickness) / 0.35 = 0.66 / 0.69 / 0.74 m. It rises past the whole wall once it passes the cap's north edge, the thickness less one taper (0.8 x thickness) from the inner face: above (0.20 + 0.8 x thickness) / 0.35 = 0.91 / 1.03 / 1.26 m, for Light / Standard / Heavy walls (0.15 / 0.20 / 0.30 m), with the inward taper and 2.5 m walls. A workbench (0.8 m worktop, 1.0 m at its toolbox) overlaps the cap of every wall and rises past a Light wall's at its toolbox; a 1.5 m shelf clears every wall. This is the look of that view. It supersedes, for the short-wall view, the line quoted in the rotatable placed items design, "it can't look like the station is taller than the walls".
- "and we should have a max item height constant for putting things inside. all our furnature and almost everything for now should be under that hight." Shipped placed items: Storage Box 0.5 m, Workbench 1.0 m, Shelf 1.5 m, Crafting Area flat; TestTallBox, a test asset, is 2.0 m.
- "the max item height and the wall height are the same constant and it should be 2.5m". One config constant, `wallHeight`, 2.5 m, is every wall's height and the most anything placed indoors may stand; an item may be exactly as tall as the wall. No shipped item exceeds it. The mocks were drawn with 2.4 m walls, and every figure in the spec is recomputed for 2.5 m.

### Decided in the question round

Kevin answered the open proposals on 2026-11-30. Free-text answers are quoted; the rest were picks from written options.

- Items over the wall height: "over 2.5m means outdoor only, but that's derived data not its own setting." An item taller than `wallHeight` stands only outdoors by its height alone; nothing in its definition marks it, and there is no validation report for it.
- The reveal: "followup spec, not part of this yet." Removed from the spec.
- Shading: "shared for now. may change together when we add weather and daytime/nightime effects." Kevin chose the B3b wall tones for the shared rule: wall faces and placed-item sides take one tone by plan bearing (west 0.88, south 0.56, south-east 0.44, east 0.44). This changes placed-item side shading from the rule now in the rendering view config (`sideShading`, west 0.985, south and east 0.66) and section 7 of the technical rotatable placed items doc, neither edited here.
- Unbuilt walls: Kevin chose height growing with progress. A blueprint draws flat; a wall's drawn height is `wallHeight` times its build progress; deconstruction runs it down.
- Openings: Kevin chose what was written, on the face in every view and on the cap in the short-wall view only, with door sill 0 and head 2.0 m, window sill 0.9 m and head 2.0 m.
- Doors: Kevin chose doors that open and close, as its own piece of work. The wall look states only the wall's side: a closed door's leaf fills its opening and casts as wall, and an open door leaves its opening clear to its head and lets light through by the window rule with a sill of 0. `building-construction.md` says doors have no open/close simulation; doors opening and closing is new work.
- The taper band draws with the ground, under everything standing: Kevin chose what was written. Superseded by the inward taper below, which leaves no part of a wall outside its footprint, so the whole wall sorts as its depth strips.
- The view setting: Kevin chose a HUD control that steps through the three states, plus a hotkey. Superseded below: no key.
- Tools act on the plan footprint, and the player visibility cover draws over lifted walls: Kevin chose what was written.
- The enclosed-room shade, told that how it meets a lifted cap was not designed: "I think the room shade is just a slight darker tint in inclosed areas." It stays the one plan layer `building-construction.md` describes. A cap or face is tinted where it draws over the enclosed area and clear where it does not, and no rule for lifted walls is added. Two earlier drafts of a special rule (never shade walls; shade the cap's inner half) were dropped.

### Figures in the spec

The standing rule is no mock renders or screenshots in `docs/`. Kevin made an exception here: "there is a look that we're working towards here. this might be a small exception. I approved a particular visual." The spec opens with three figures of the approved look, one per view, under `docs/design/game-systems/world/mocks/`.

The figures are not the boards Kevin approved pixel for pixel. Before they went in, the three views were redrawn with 2.5 m walls (the approved boards had 2.4 m), with the cap of each connected run drawn as one shape with one outline and mitred faces where the angled yard wall meets the house and turns its corner (the approved boards drew those as overlapping pieces, the joins Kevin called awful), and with the two angled faces toned by the bearing rule. Trees, placed items, and colonists in them are hand copies, not game art.

The figures were redrawn again for the inward taper: the cap 0.6 of the wall's width, the base at the blueprint's width.

### Decided from the figures

Kevin's corrections once the figures were on screen, in order:

- "weird triangle there", at the yard wall's corner in the full-height figure. A draw-order mistake in the figure (the long wall's face drawn over the wall standing in front of it); no rule changed.
- Windows in the short-wall view: "I expect in the top low wall version, the window does not go to the ground, there is some wall below it and the window just barely starts at where the wall cuts." Asked whether that made the short wall a cut wall and not a compressed one: "this is purely visual. this window goes all the way to the ground and it should not." The compressed wall stands; the opening rule for the short-wall view was rewritten.
- Opening thickness: "doors and windows should not inherit the wall thickness. they should be inset a bit." Then "they should have their own thickness as part of their asset def.", then "or maybe not asset def, but perhaps a couple options like walls themselves. so you could put a thin window in a thick wall". An opening has its own thickness, picked from a few presets as wall thickness is. Kevin gave no preset values at that point. Centring the opening in the wall, and never letting it be thicker than its wall, were added while the spec was written and are not Kevin's.
- The notch: with openings drawn as thin bands on a full-width wall, "these still visually read as the window and door being the same thickness as the wall. I expected a notch inwards". The wall's outline now steps in to the opening's thickness on both sides, with jamb faces. Shown that, Kevin confirmed it: "Yes, that's it".
- The same inset on the other two views: "same inset needs to be visualized here too on full walls", "(and roofs)". There the wall runs on above the head, so the notch is the recess from sill to head: a door's leaf set back with a threshold in front of it, a window's glass set back with its sill in front.
- Detail level: "that inset should be LOD aware, so we don't draw it when far away." The notch draws only in close views; farther out the opening spans the wall's whole thickness.
- Side strips at the default zoom: with the inward taper a Standard wall's side strip is 0.96 px at 24 px a metre, under the one-pixel face rule. Shown the default zoom rendered both ways, strips held at one pixel and strips dropped, Kevin picked "A, keep strips": a face narrower than a pixel draws a pixel wide while the cap beside it keeps at least two pixels, and otherwise the wall is its cap at full width and its outline.

### Decided after the figures

- The taper goes inward. Asked what a rising wall's base does: "Full with from the start. But it shouldn't be wider then than the blueprint. The blueprint needs to be its widest point then it tapers narrower from there". For every wall, built or rising, the base is the drawn outline (the blueprint's width) and the cap is that outline inset by the taper, then lifted. The offset rules move from the base to the cap, and they get simpler: every cap corner takes its mitre point with no limit, and an edge that vanishes under the inset drops. (A first draft clipped sharp corners at a limit distance; a reviewer showed that for an inward offset the clip crosses the outline at a sharp tip and wrongly cuts a sharp inside corner.) A rising wall is full width at the base from the first moment of work, and its cap insets in proportion to its height, so the faces keep one slope. For a Standard wall the south face is 0.24 m short and 0.915 m full-height, a side strip 0.04 m, gone at 11.5 and 2.6 degrees of turn, and the floor hidden behind a south wall 0.16 m and 0.835 m.
- Opening thickness presets: Kevin chose Thin 0.05 m, Regular 0.08 m, Thick 0.12 m, one set shared by doors and windows, Regular the default.
- An unbuilt door or window on a finished wall: "On the wall top and sides if they're visible. It's essentially a ghost of the window where it goes." It draws as a ghost on the cap and the visible faces, where the built opening will be, and sorts with the wall.
- The view control, asked which key: "No key. Just a ui button." The view changes with a button in the game HUD that steps through the views.

### Rules written as design that await Kevin

These were decided while the spec was written, are not Kevin's, and are tracked on the epic:

- The highlight line: a quarter of the cap's width, the cap colour lightened about 18%, its centre 0.3 of the cap's width in from the edge, on cap edges facing the light (fractions of the cap since the inward taper made caps narrow; a fixed 0.04 m line would fill a Light wall's 0.09 m cap); the placed-item part outline is reused.
- An opening thinner than its wall but wider than the cap beside it (a Thick opening in a Light wall): the cap ends at the jambs with no notch and the leaf or glass stands proud of it.
- Small sizes: the two-pixel floor for the cap, under which a wall's faces are not drawn and it is its cap at full width (holding faces at one pixel is Kevin's); no stroke under one screen pixel.
- The 0.66 m of shadow per metre of height, stated in the wall look for walls; placed-item shadows belong to the shadows work.
- The taper, 0.2 of the wall's thickness a side (cap 0.6 of the thickness).
- The roofs paragraph of the Views section.
- Opening thickness: centring an opening in its wall, and not offering a preset thicker than the wall.
- The notch's detail threshold: drawn while its depth is at least two screen pixels.

### Docs that now disagree, left alone

- `docs/design/game-systems/world/rotatable-placed-items.md` and `docs/technical/rendering/rotatable-placed-items.md` assign the wall look to another ticket, and the design says a 0.8 m workbench never looks taller than a 2.4 m wall.
- `docs/technical/rendering/world-depth-sorting.md` draws walls in the ground layer under every upright.
- `docs/technical/building-construction-architecture.md` draws wall tops below colonists and items.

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

- A follow-up spec for showing colonists hidden behind tall things (the reveal options above).
- Doors that open and close, as their own work.
- Kevin to confirm the rules still awaiting an answer above.
