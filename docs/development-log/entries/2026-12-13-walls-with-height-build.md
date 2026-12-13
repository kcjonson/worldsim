# 2026-12-13 - Walls with height: the build

## Summary

The wall look designed on 2026-11-30 ([entry](./2026-11-30-wall-height-look.md)) is built, in twelve slices over 2026-12-11 to 2026-12-13 (WOR-1226). Built walls draw as tapered prisms in a short-wall view by default, with a HUD button that switches to full-height walls. Walls rise and fall with work, foundations stand a step above the ground, doors and windows notch into their walls, and walls sort with colonists, items, and trees by depth strips. The flat wall drawing is deleted. The roofed view is not built; it waits on roofs.

## Details

### What each slice built

- Walls 1 (WOR-1247, PR 619): a scripted test base, a fixed town of buildings placed by a dev verb, and a `town` perf view. The verb is all-or-error on a fixed set of cells so the base is the same on every launch.
- Walls 2 (WOR-1248, PR 618): one face tone rule by plan bearing, shared by placed-item sides and wall faces.
- Walls 3 (WOR-1249, PR 615): one drawer for doors and windows, replacing two copies, with no change to the pixels.
- Walls 4 (WOR-1250, PR 625): short walls at the default zoom, cap and faces cut to the footprint, and live reload of the view config.
- Walls 5 (WOR-1251, PR 643): detail levels and small sizes. A wall has up to eight level meshes, built on a worker thread from a snapshot and uploaded under a budget on the main thread.
- Walls 6 (WOR-1252, PR 654): walls in the draw order, cut into depth strips by the same cutter placed items use.
- Walls 7 (WOR-1253, PR 663): walls rise and fall with work. A wall under work draws at the height its progress has earned, with a wireframe of the finished wall above it; one being taken down has no wireframe.
- Walls 8 (WOR-1254, PR 662): the full-height view and the HUD button that steps between views.
- Walls 9 (WOR-1255, PR 653): opening thickness presets (Thin, Regular, Thick) stored on the opening, with a picker in the tool strip.
- Walls 10 (WOR-1256, PR 656): the wall's outline steps in at a door or window, with jamb faces, slabs, and sills.
- Walls 11 (WOR-1257, PR 633): the indoor height rule, one `wallHeight` of 2.5 m for every wall and for the tallest thing placed indoors.
- Walls 12 (WOR-1305, PR 647): foundations get a step of height, a floor colour (#A8764B), and floorboards, with the spec in PR 627.

Bugs fixed along the way: wall ends flush at corners (WOR-1284, PR 614), a Light wall with no visible height (WOR-1313, PR 634), ragged edges at an angle (WOR-1314, PR 640), the view build growing with the square of a graph's size in the common case (WOR-1309, folded into PR 643), and walls too heavy when zoomed out (WOR-1326, PR 652). Door and window figures in the design spec were redrawn to match (PR 658), and the unbuilt opening outline was fixed (WOR-1368, PR 670).

### Decisions and whose they were

Kevin's look calls, in the order they came:

- Light walls: "that wall needs depth, looks broken", then "the rule about 'too thin' was meant to mean way thinner than that." A Light wall keeps its prism with strips down to 3 px wide. Shown a labelled sheet he picked the prism with strips, and that a free wall end has no taper: "These look fine" for square north ends.
- Edges: "we're a vector engine, so these walls need to look like it." Stroke edges carry a baked feather one view pixel wide. A coverage term in the engine's instanced vertex would fix it at every zoom; that work is in separate draft PRs in the engine repos and is not part of this build.
- Far zooms: "Far zooms to heavy", then "Ship D" from a sheet of variants, then "B, 0.60" for the line tone. A wall under 3 px wide draws as one line in a mid wood tone (`lineOutlineMix` 0.60), and strokes on standing walls under 24 px a metre are capped to a fraction of the wall's width. Floors take the same rule.
- Foundations: "foundations need a very very slight height (visually as well) just like the amount of a single step, less than a foot." Only the edge is lifted; nothing standing on a foundation is. Floor colour and texture were his ask, #A8764B was his pick over the proposal, joints only (not three tones), boards along the longest edge.
- Blueprints: "blueprints are meant to be a wireframe of the final object", and walls too ("Yes, walls too"). A blueprint foundation keeps its faint progress fill as a stated exception.
- Doors and windows: the notch threshold is 1 px (`walls notchMinimumPixels`), so the wall steps in at a door or window at the default zoom. Kevin picked "A, step in" from a sheet asked in what the player sees; the design had said 2.
- Full-height view: after seeing four open look questions (the line wall's look at far zoom, no line across a door's head, the button naming the view shown, a door in a north-south far-zoom wall not showing) he said "They're fine continue". The rising-wall frames were accepted the same way.
- Merging: "Merge as you go along" applied to each slice once its reviews closed and CI was green.

Calls made without him, for him to check: a cancelled blueprint takes no wireframe (follows the design's sentence about walls being taken down); a blueprint line wall in the full view is the line at the finished lift plus an outline of each face; joins sharper than the old 30 degrees keep the clip and are swept from 10 to 175 degrees without tightening what the tool allows.

### Technical choices worth remembering

- Depth strips. A wall's view is cut into strips along its depth, one cutter (`assets::cutDepthStrips`, `libs/assets/assets/DepthStrips.*`) shared with placed items, and a strip's pieces are drawn as ranged runs of the instanced stream. Inside one strip the order is side by side, meeting, nearer over farther, then one region's own lift order. The order is a graph of pairwise rules; a ring (a cycle) gives up one rule, a meeting pair's before a nearer-over-farther one, so a strip always has an order.
- A diagonal wall costs far more once cut: a Standard wall at 37 degrees with three openings went from 2.0 ms and 760 vertices to 4.0 ms and 14,577 vertices at 12 m (48 px a metre, test binary, RelWithDebInfo). Welding shared vertices is open work.
- Height is quantised by `heightStepMeters` (0.05). A wall under work changes view only at a step. The new view for a step is built on the worker thread while the standing view keeps drawing; at 240 walls a step change on the main thread went from 27.6 ms to 0.134 ms. A wall finishing still rebuilds on the main thread.
- Blueprints draw from the same prism output as built walls, as wireframes of the finished thing.
- The flat wall drawing is deleted: `EntityRenderer::drawWalls`, `WallViews::draw`, and the item view's private cutter. One path.
- Every look value is a config key with a row in the spec's tunables table, and view config reloads live. The face tone anchors, lift, taper, and stroke rules are in `view.xml`.
- Floor groups: touching foundations form one group whose floor view is built whole; the step's faces and board joints are one view per group.

## Verification

- An acceptance sweep over wall shapes: 76,500 views at the last round of slice 7 (angles, lengths to 200 m, thicknesses, origins to 1,000,000 m, every opening pairing), every counter 0. Earlier slices ran their own sweeps; the opening notch sweep failed 25,545 of 56,160 openings on its first form and 0 after the fix.
- Nine test suites pass at the last merge: assets 575, geometry 579, world-view 241, sim 2374, world 215, theme 7, planet-view 20, world-sim 562, worldgen 291 (counts from the slice 7 round). CI was green on every PR's head before it merged.
- Scenario 31 (`docs/testing/scenarios/31-wall-look.md`) covers the look end to end, and each slice added its steps.
- The regression pass of 2026-12-13 ran on main's code (f77d3650) at the written sites moved west of the Quick Start river: scenario 31 passed 175 steps with 0 failed and 19 not run (the config-edit steps); 26, 16, and 15 passed 24 of 24; 03, 04, and 30 passed about 125 with one failure (04 step 8, where the creek the scenario fords is now deep water, a scenario problem); 20 passed 138 and failed 2 (steps 125 and 126), with 16 not run. Step 125 is a wall tool snap to an edge at (-33.28, -15.826) at zoom 3 instead of the room's inset corner; at zoom 20 it passes. The fault is the scenario's, not the game's, and not from this work: the step's written pointer sits 1.5 mm outside the wall tool's 0.5 m edge catch at zoom 3, so input sent as the exact fractional pixel snaps to the room's inset corner as written, and input rounded to the whole pixel falls inside the edge catch and snaps to the edge. The snap engine was not changed by the walls work. It is recorded on WOR-1366 for the scenario to be corrected.
- The unbuilt opening outline defect (WOR-1368) was found in scenario 31 step 51 and fixed the same day in PR 670. An unbuilt door or window drew a closed, mitred line round its quad on each wall face; off an east-west wall the lift shears that quad into a sliver with very sharp corners, and the mitres stood out as spikes (from the notches slice, PR 656, on walls at 45, 90, 100, and 301.3 degrees). An outline with a corner turning past 120 degrees is now opened and cut square there, and a sharp-cornered outline is drawn only where its long sides are at least four line widths apart with no spike at its corners; otherwise the face is one line midway, or no line where the opening reaches the cap. Two tests bound how far an unbuilt opening's lines reach.
- Scenario 31's written site was moved 60 m west, off the river, in PR 670. The 19 config-edit steps the regression tester did not run (9 to 14, 40 to 42, 55 to 74) were run at the written points by the fix's author and passed.

### Not verified

No timed perf was taken on an idle machine or against main for any slice. The full-height view's cost (zoom 1 GPU 7.39 to 9.10 ms in the town view) was measured while the capture was unconfirmed, and the strip-cut costs above are test-binary numbers. Nothing here is a perf result.

## Related Documentation

- [Wall look](../../design/game-systems/world/wall-look.md) (the design)
- [Walls with height](../../technical/rendering/walls-with-height.md) (the technical design, build order in section 14)
- [World depth sorting](../../technical/rendering/world-depth-sorting.md)
- [Scenario 31](../../testing/scenarios/31-wall-look.md)

## Next steps

Open follow-ups:

- WOR-1315: a join sharper than 30 degrees leaves a sliver of ground at its inner corner, and mirrored joins are untested.
- WOR-1325: the view build still grows with the square of the graph when most joins are sharp.
- WOR-1343: a floor group made by a foundation edit builds whole on the main thread with no bound.
- WOR-1348: a colonist against the north side of a wall is drawn over it.
- WOR-1354: weld shared vertices in the strip cut and time the town view.
- WOR-1367: three leftovers from the last read of PR 663 (a kept build request outliving a config reload, the strip order pick, one rule missing from the spec).
- WOR-1366: still covers scenarios 03, 04, and 20, which need new sites and a new fordable creek rather than a shift (and 20 steps 125 and 126 corrected); 26, 16, 15, and 31 are moved.
- The roofed view. The spec adds a third `WallLook` value when roofs draw, and the button steps between the first two until then; roofs, shadows, and the hidden-colonist reveal are other work that no slice here waits on.
