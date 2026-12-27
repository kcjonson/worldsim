# Scenario 06: asset-manager browse

**Status:** draft  
**Last verified:** 2026-12-22 (Debug), steps 1 to 73 by injected input, the look read from screenshots. 2026-12-23 (RelWithDebInfo): steps 74 to 77 by injected input, all pass. Step 79: the lint at both sizes, though the window stopped at its smallest size, 1582 by 891; the small size was run before the garment pages changed. Steps 74 to 78 once more with the clothing slots (step 78: Human opens, not his controls), the lint at the full size. 2026-12-23 (Debug): step 8 with Shift held; of steps 52 and 53, the names and paths wrapping, the summaries and the lint, not the active row or the mark. 2026-12-26 (Debug): steps 2, 9 (a mistake in `rendering.xml`), 11 with its wheel, 13, 17, 26, 27, and 35, and the wheel in the tree and the right columns

asset-manager on salal's ui: the tree, search, selection and the detail pane.

---

## Steps

Launch `asset-manager`; the dev server is on its usual port.

1. Look at the window: a top bar with search, Reload and a summary (`N assets - E errors, W warnings`), a tree of categories on the left, each row with its asset drawn small beside the name.
2. `/api/ui/lint`: `"count":0`.
3. Click a category header: its rows collapse and the chevron points right; click again to expand.
4. Click an asset row: the row shows selected and the right pane fills with its kicker, name, badge, preview and XML. The preview shows the asset, not an empty frame, with the collider outlined in cyan over it, or "no collider" in its corner.
5. Pick a procedural asset other than a crop: six variant previews under Randomize, every one drawn; click Randomize and the previews change.
6. Pick Groundcover_Grass, whose XML is long: the top bar keeps its height with search and Reload inside it, and `/api/ui/lint` is `"count":0`.
7. Type part of a name in search: the tree narrows to matching assets. Type `zzz`: the tree reads `No assets match` and `/api/ui/lint` is `"count":0`, on World and after clicking Sandbox. Click World and empty the search: the whole tree is back.
8. Scroll the XML well and the tree (an injected `scroll` goes where the pointer last moved, so send `ev=move,x,y` first): both scroll on their own, the XML sideways too with Shift held (`ev=keydown,shift` before the scroll, `ev=keyup,shift` after), since its lines don't wrap.
9. Click Reload: the summary and tree rebuild, the selection kept when it still exists. Select TestPartsBox, change `heightRatio` in `assets/config/rendering/view.xml` to 0.7 and click Reload: the box's front is drawn twice as tall. Put it back and click Reload. Change the first `lineWidth` in `assets/config/construction/rendering.xml` to `thick` and click Reload: the summary turns red with `1 error`, and LIBRARY at the top of the tree names the file, `lineWidth`, and `thick`. Put it back and click Reload: `0 errors`.
10. Close asset-manager, delete `%LOCALAPPDATA%\kcjonson\world-sim\cache\ground\` (the game's ground bake cache, which asset-manager shares) and launch it again. Select Ground_Grass and pick Bake: the log says `no bake of Ground_Grass under its current key`, the status counts through generating and baking the variants, then the pane shows the mips, the zoom strip and the report; the log's `Ground bake Ground_Grass` line gives the time and the paths, render and filter split.
11. Close and relaunch, open Ground_Grass's Bake again: it shows at once, and the log line says `from the cache`. Scroll with the pointer over the first mip, then over the empty space right of the small ones: the pane scrolls both times.
12. Add a comment line to `assets/shared/scripts/ground_grass.lua`, click Reload: the log says there's no bake of Ground_Grass under its current key, and it bakes again; the cache folder now holds two `Ground_Grass-` files. Take the comment out and click Reload: Ground_Grass's Bake shows at once, from the first file. Keep the file's line endings when editing (a Windows checkout with `core.autocrlf` has CRLF): the key hashes the script's bytes, so an editor that rewrites them as LF makes a third key and a fresh bake.

## Parts items

Preconditions: asset-manager running with World selected and the search box empty. `TestPartsAreas` (`assets/world/misc`) has three named use areas, `front` an XML rect, `side` drawn, and `back` two separate circles, and a clearance of a 0.1 m margin and a drawn apron clear of it; `TestPartsBox` has detail levels 8, 24 and 80 px/m with corner dots only at 80; the Workbench is under Sandbox.

13. Type `TestParts` in search: the tree shows TestPartsAreas, TestPartsBox, TestPartsCrate, and TestPartsStation, the box's row drawn front-down.
14. Click TestPartsBox: the badge reads PARTS, in grey, and the pane shows the turn controls, the level picker at 80 px/m, the overlay toggles, a large view, and 24 small views labelled 0 to 345.
15. Click `8 px/m`: the corner dots go from the large view and every small one, and the right column reads `level  8 px/m`.
16. Click `80 px/m`: the corner dots come back and the right column reads `level  80 px/m, the finest`.
17. Click TestPartsAreas: under the box lie three blue areas, `front`, `side` and `back` (two circles), each name on a dark plate inside its area.
18. Look at the clearance: the apron before the box and the margin round it are two hatched pieces with dashed edges, and the cyan collider outlines the box.
19. Click `+15`: the entry reads 15.00 and the large view and its overlays turn clockwise together.
20. Click the entry, replace its text with `271` and press Enter: the view shows the left end and a sliver of the front.
21. Replace the entry's text with `12abc` and press Enter: the entry goes back to 271.00.
22. Click the large view, then press Right: 286.00.
23. Press Left: 271.00.
24. Click the Clearance checkbox, then press Right: the turn stays 271.00.
25. Click the small view labelled 90: the entry reads 90.00 and the large view matches it.
26. Untick Use areas: the blue areas go from the large view and every small one.
27. Tick Footprints and untick Collider, whose cyan line lies over the same outline: the box's footprint is outlined in violet.
28. Read the right column's USE AREAS AND CLEARANCE - METRES, each shape on a line of its own: `front` reads `rect (-0.6,0.4) to (0.6,1.2)`, `side` reads `drawing side-use.svg over ...`, `back` two `circle` lines, and `clearance` reads `margin 0.1` and `drawing clear.svg over ...`.
29. Read DRAWINGS: `clear.svg` and `side-use.svg` each with what it maps onto, its size in metres, and `ok` with its proportions in green.
30. Read VALIDATION: `box` and `item` read `no issues`.
31. In `clear.svg`, change the path's `L130 100 L30 100` to `L80 100`, then click Reload: the apron is a hatched triangle in the large view and every small one.
32. Put `clear.svg` back and click Reload: the apron is a trapezoid again.
33. Type `CraftingArea` in search and click it: the right column has PARTS - METRES, with one `part` row reading `patch`.
34. Read the patch's rows: `footprint` reads `round (0,0) radius 0.75, 24 sides` and `1.487 x 1.487 across`, `height` reads `bottom 0, top 0, flat`, `outline` reads `none`, `place` reads `x 0, y 0`, and `top` reads `patch-top.svg, 1.487 x 1.487`, with no face rows under it.
35. Clear the search, click Sandbox, then Workbench: the level picker offers 8, 24, 48, and 60 px/m with 60 picked, and the vise and toolbox stand on the worktop in every small view.
36. Read PARTS - METRES: four `part` rows, `carcass`, `worktop`, `vise` and `toolbox`, each followed by `footprint`, `height`, one `place`, `top`, and the faces `back`, `right`, `front` and `left`.
37. Read the carcass's rows: `footprint` reads `rect (-1.42,-0.42) to (1.42,0.42)` and `2.84 x 0.84 across`, `height` reads `bottom 0, top 0.72`, `place` reads `x 0, y 0`, `top` reads `plain #9A6A3F, 2.84 x 0.84` with a brown swatch after it, and `front` reads `carcass-front.svg, 2.84 x 0.72`.
38. Read the worktop's `back` and `front`, `plain #B38654, 3 x 0.08`, and the vise's `place`, `x 1.18, y 0.39`: every value in the list starts at the same x.
39. `/api/ui/lint`: `"count":0`.
40. Click the `part` row reading `vise` (`am_part_2` in `/api/ui/tree`): the row shows selected, its node's `state.active` is `true` and no other `am_part_` or `am_placement_` node's is, and the vise is washed in violet with a heavy violet edge in the large view and every small one.
41. Look at the footprints, ticked since step 27: every part's footprint is outlined on the ground in a thin violet line, and the vise's mark stands apart from them, washed and with the heavier edge, in the large view and the small ones.
42. Untick Footprints, then click `+15`: the mark turns with the item.
43. Click the carcass's `place` row, `x 0, y 0` (`am_placement_0`): it is the one active row, and the mark moves to the carcass, showing through the worktop over it.
44. Click `8 px/m`: `am_placement_0` is still active and the carcass still marked.
45. Click `am_placement_0` again: no row is active and nothing is marked.
46. Change `carcass-front.svg`'s viewBox to `0 0 300 72` and click Reload: the summary turns red with `1 error`.
47. Read PARTS: the carcass's `front` reads `carcass-front.svg, 2.84 x 0.72` and `not drawn: see the drawings`, in red.
48. Read DRAWINGS: `carcass-front.svg` reads `off` in red with `5.6% off`.
49. Read VALIDATION: the proportion error is listed under `carcass`, and nothing else is listed.
50. Put `carcass-front.svg` back and click Reload: `0 errors`.
51. Click the `part` row reading `vise` (`am_part_2`): it is the one active row and the vise is marked.
52. In the sandbox's `Workbench.xml`, delete the `carcass` part and its `<place part="carcass"/>`, then click Reload: the list starts at `worktop`, the `part` row reading `vise` is now `am_part_1` and is still the one active row, and the vise is still marked. The summary reads `0 errors, 3 warnings`, the carcass's three drawings now unused; their paths wrap inside the tree under LIBRARY, and `/api/ui/lint` is `"count":0`.
53. Put `Workbench.xml` back, give the vise a 60-character name with no spaces (its `<part>` and its `<place>`) and click Reload: the name breaks onto more lines inside its column in PARTS and VALIDATION, and `/api/ui/lint` is `"count":0`. Put the file back and click Reload: `0 errors, 0 warnings`, the `part` row reading `vise` is `am_part_2` again, still the one active row, and the vise still marked.

## Figures

Preconditions: asset-manager running with World selected, a fresh launch, and the search box empty.

54. Search `Human` and click it: the badge reads FIGURE, the view picker reads `Front`, and he stands in the middle of the view facing you, seen level from head to feet, in a shirt, trousers, and shoes, hair in a bun.
55. Read the right column: LOOK with outfit, hair, and beard, BODY with eight sliders, each its value beside it, and FIGURE with triangles, vertices, and `order loops  0`.
56. Pick `In game`: he is seen from above, big-headed and short-legged, as a colonist in the game is. Pick `Front`: he is as he was in step 54.
57. Drag the turn slider from end to end: he turns clockwise through a full turn, the same size at every heading and never past the view's edge.
58. Set turn back to 0, then drag every body slider to its left end: he is slight and short.
59. Drag every body slider to its right end: he is broad and tall, and still inside the view.
60. Click Base body: he is as he was in step 54.
61. Open the outfit picker: Settler, Underclothes, Coat, Jacket, Guard, and Traveller. Pick each but Settler in turn: a chest band and shorts on bare skin, a long coat, a quilted jacket, plate and a helmet, and straps at his shoulders with the pack behind him. In every one with a shirt and trousers showing at the waist the belt is over the shirt.
62. Pick Settler, then each hair style: the hair changes, and with the bun, the short parted hair, the bob, and the long hair no scalp shows above the hair.
63. Pick beard `stubble`, then `full`: a shadow on the jaw, then a beard under his chin. Pick `none`.
64. Pick each posture: content, tired (slumped), upset (hands on hips, scowling), hurt (doubled over), and joyful (arms up, all of both hands inside the view). Pick `none`.
65. Pick clip `walk`: he walks on the spot. Untick Play: he stops mid-stride. Tick it: he goes on.
66. Pick `workAtSurface`, then `sit`, `carry`, and `hold`: he takes each pose alone, and `shown with` names the item and says it is drawn in the in-game view only. Pick `In game` for the next three steps.
67. Pick `workAtSurface`: he leans over a Workbench. Set turn to about 135: his hands are on its top. Set it back to 0.
68. Pick `sit` and turn him through a full turn: he sits on a Wooden Chair that turns with him, its back before him when he faces away, with no line down his body.
69. Pick `carry`, then `hold`: he has a crated chair against his chest, walking, then standing.
70. Pick `Front`, then `sleep`: he lies on his back, and the posture picker is greyed.
71. Pick `stand`, set turn to about 45, and tick True joints and Drawn joints: a pink skeleton lies over him, on top of the cyan one. Pick `In game`: the two are a little apart at the hands and feet. Pick `Front`.
72. Click `4 PX/M`, then each level up to `96 PX/M`: he goes from flat shapes to full detail at one size, and the triangle count rises.
73. Pick outfit Jacket and click Reload: he is still in the Jacket at the same turn, with both skeletons on.
74. Select LongCoat: under a GARMENT badge the coat lies by itself, from the front, nobody in it: arms held out a little, and the inside of its back dark where it opens. There are no controls. Its small picture in the tree is the same.
75. Read the right column, scrolling it: `fits`, `worn in` (Outerwear), `type` (Coats), and `made of`, then DEFINITION with the whole of `LongCoat.xml`.
76. Select each other garment: each is alone, whole, and outlined in its own colours, a shirt with its collar, pocket, and buttons, trousers with a belt and fly, a helmet with no head in it, a pair of boots from the front, and the Backpack from behind. `/api/ui/lint`: `"count":0`.
77. In the checkout the asset manager was built from, in `assets/world/garments/Shirt/`, move `body-back.svg` out and put one line in `notes.lua`, click Reload, and select Shirt: under the XML are DRAWING - BODY-FRONT.SVG and SCRIPT - NOTES.LUA, each with the file's text, and above the XML a warning says there is no `body-back.svg` to go with the front. Put the drawing back, take the script out, and click Reload: the warning and the script are gone.
78. Select Human again: he is as step 73 left him.
79. `/api/ui/lint`: `"count":0`. Make the window about 1280 by 750: the controls and the view still fit, and the count is still 0.

## Crops

80. Search `CropOne` and click CropOne: in place of Randomize is a row for each stage, Sprouted, Growing, Flowering, Ripening, Ripe, and PastRipe, with three pictures each and four for Ripe, all at one scale, so the sprouts are small. No two in a row are the same, and the facts on the right say how wide a stand is.
81. `/api/ui/lint`: `"count":0`.
