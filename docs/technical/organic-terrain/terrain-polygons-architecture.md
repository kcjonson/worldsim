# Terrain polygons

**Status:** built. The shapes and how they are made are in [World Coordinates](../world-coordinates.md), section 2. This document holds the rules they follow, how a shore should look, and the look's tunables.

Water and the edges between grounds are outlines, never tiles or pixels. One set of outlines a chunk is the truth about where the water is, and everything that asks reads it: nav, sight, placement, building, drinking, and the picture.

---

## 1. Rules

- **Polygons are the truth.** Whoever needs "is this water", "where is the shore", or "how far is the water" asks the chunk's outlines through `GroundAnswers`. Nothing keeps a second, coarser answer. So the water a player sees is the water a colonist can't cross.
- **A fordable stream is waded, and never built on.** A channel under 1.2 m wide (`kWadedWidthMeters`) is left out of nav's obstacles, but it is still water to everything else, and one can drink from it.
- **No edge is drawn on a grid.** A land edge follows the same rule as a shore. The simulation answers with the ground that the picture shows.
- **Everything comes from the place and the planet's seed alone.** Not from which chunk asks, what else is loaded, the order of work, or the number of threads.
- **Edges between lands are looks and speeds only.** They never block anyone.

## 2. Who makes and who reads them

| What | Where |
|---|---|
| Rivers, streams, and ponds, from the planet's own rivers and rain | `worldgen::globe::PlanetWater` |
| Seas, lakes, and wetlands, from the biomes at each mesh point | `world::globe::makeChunkGround` |
| All of it joined into one outline, and its shores thinned | `geometry::globe::waterOutline` |
| What the ground is at a place, and how far the water is | `world::globe::GroundAnswers` |
| Where one can stand to drink: a spot about every metre, 0.3 m onto the land | `world::globe::shorePoints` |
| Nav's water | `nav::globe::NavFeed` |
| What the water is drawn from | `worldview::globe::ShorePicture` |
| The water's shader | `globe_water.glsl` |

## 3. The order of the lands

Where two lands meet, the one higher in the stack is drawn over the other, and its asset says how the edge looks ([Ground Textures](../ground-textures.md)). From the bottom: Mud, Sand, Dirt, GrassShort, Grass, GrassMeadow, GrassTall, Rock, Snow. Water isn't in the stack.

## 4. How the water is drawn

The picture is painted for each pixel from the distance to the shore, in metres, below 0 in the water. So it is smooth at any zoom, and a river's mouth has no line across it.

`ShorePicture` keeps three things, in squares of 8 m, and only in those where any of it shows:

| What | How fine | Holds |
|---|---|---|
| Distances | 4 to a metre | Metres to the shore, up to 16 either way |
| Looks | One each 2 m | The shore's slope, how open to the sea it is, its sand, and its mud |
| Channels | One a metre | Metres along the river, the distance from its middle in half widths, riffle or pool, and its half width |

Distances half as fine made a stream under a metre wide look like a string of beads.

What the shader does with them:

- **Bands on the land:** dry sand, wet sand, mud. Each is as wide as the slope, the ground, and a slow wave along the shore make it, and fades over its own tail.
- **The line at the shore** is wider and darker on a steep shore, and nearly gone on a gentle one.
- **Depth** goes by the distance and the slope: a gentle shore has wide shallows, through which the bed shows.
- **Rivers** are deepest along their middle line, which swings to the outside of a bend. Riffles glint and run downstream, pools lie dark and still.
- **Open water** has pale bars and dark weed in patches, away from the shore, and a shimmer.
- **Foam** only where a shore is open to the sea.
- Where a pixel is wider than `lodBandM` the wobble, patches, riffles, and shimmer are left out.

Shimmer and foam change in place rather than drift, because on a globe there is no one way for a pattern to drift.

## 5. A shore must never read as a stroke

Bands of one width along the whole shore look like a thick line round the water. A real shore varies along its length in kind, not only in wobble. So nothing about a shore is the same all along it: every width, weight, colour, and density goes by the place.

- **Slope** sets the width of every band, and how strong the shore's line is.
- **The ground beside it** picks the bands: sand, mud, or grass to the water's edge.
- **How open it is** decides on foam, and leans the ground toward sand on open stretches and mud in bays.
- **A slow wave** swells and shrinks every width by about a third.
- **The two banks of a river never look alike.** Its deep line isn't its middle, its width changes, and its bends are uneven.
- The shore itself wanders at more than one scale: about 26 m for bays and headlands, 6 m for the bank.

### Rules from nature

From a survey of how rivers and shores form. The sources are in section 7. Those marked (ours) are our own inference. Not all are built: point bars on land, cut banks' dark strokes, and plants by the side of the bank they stand on aren't.

**Rivers** (w is the width there)

- A meander is 10 to 12 w long, its bends 2 to 3 w in radius, and the belt it wanders in 4 to 6 w wide.
- The outside of a bend is a cut bank: a crisp, darker edge with the deepest water against it.
- The inside is a point bar: light sand or gravel that grades into the water with no hard edge, about 0.4 w wide.
- Riffles lie where the river crosses from one bend to the next, every 5 to 7 w, and pools at the outside of bends. A riffle is rough, light, and wide; a pool is smooth, dark, and narrow.
- The banks are furthest apart at the top of a bend, and the water in it narrowest there (partly ours).
- Foam only at the head of a pool below a riffle, and along the outer bank.
- A tributary joins at a sharp angle. The river widens below it only if the tributary is at least 0.6 of its width (partly ours).
- A stream under 2 m is narrow, deep, and winding, and its edge is plants, not sand. It never splits into braids.
- Reeds grow only in shallow, calm water: inside bends, backwaters, sheltered bays. Eroding outer banks are bare. On straight, stable stretches grass comes to the edge.

**Lakes and seas**

- From land to water: dry sand, a dark line of wrack, wet sand, the wash, breakers, shallows, deep water.
- The slope sets how wide they are. Steep shores are narrow, gentle ones wide.
- Colour goes by depth: very pale under about 0.5 m, turquoise over sand for a few metres, then dark. The bed tints it.
- Foam only where waves break. None on a calm lake's shore.
- Reeds and cattails on sheltered shores with soft ground, in under 1.5 m of water. Open shores are bare sand or gravel.

## 6. What it costs

- [World Coordinates](../world-coordinates.md) section 2.6 has the texture reads for each pixel and the memory for each chunk, and section 13.1 the budget.
- The views it is timed at, a river, a coast, and a desert's edge, are those of `node scripts/perf.mjs capture` ([Testing](../../testing/README.md)). Hold the graphics card's clock when comparing two builds, as the script does: on a light view the driver slows it, and the ground's pass reads half as long again ([Ground Textures](../ground-textures.md#clock-state)).

### Tunables

The look can be changed while the game runs, by the tunables under `terrain/shore`, `terrain/water`, `terrain/river`, and `terrain/color`. `GroundLook.cpp` has them all, with the values they start from. Widths are in metres, never in pixels.

## 7. Sources

- Leopold and Wolman 1957, USGS PP 282-B, https://pubs.usgs.gov/publication/pp282B
- Williams 1986, USGS, https://pubs.usgs.gov/publication/70015687
- Wikipedia: Alluvial river, Cut bank, Point bar, Riffle-pool sequence, Riffle, Beach, Sea foam
- Southard, LibreTexts 5.9, meandering streams, https://geo.libretexts.org/Bookshelves/Geography_(Physical)/The_Environment_of_the_Earth's_Surface_(Southard)/05:_Rivers/5.09:_Morphology_and_Dynamics_of_Meandering_Streams
- River Habitat Survey manual, bank features, https://www.riverhabitatsurvey.org/RHSfiles/RHSmanual/MarginalBankFeatures.html
- Montgomery and Buffington 1995, pool spacing, https://fs.usda.gov/rm/pubs_journals/1995/rmrs_1995_montgomery_d001.pdf
- Benda and others 2004, confluences, https://agupubs.onlinelibrary.wiley.com/doi/full/10.1029/2003WR002583
- USDA Forest Service, stream simulation, chapter 5, https://www.fs.usda.gov/biology/nsaec/fishxing/publications/PDFs/AOP_PDFs/Chapter5.pdf
- Missouri Department of Conservation, stream edges, https://mdc.mo.gov/discover-nature/habitats/stream-edges
- LibreTexts 12.2, shoreline features, https://geo.libretexts.org/Bookshelves/Geology/Book:_An_Introduction_to_Geology_(Johnson_Affolter_Inkenbrandt_and_Mosher)/12:__Coastlines/12.02:_Shoreline_Features
- NOAA, sea foam, https://oceanservice.noaa.gov/facts/seafoam.html
- Minnesota DNR, where aquatic plants grow, https://www.dnr.state.mn.us/shorelandmgmt/apg/wheregrow.html
- Paris and others 2023, meandering rivers, https://github.com/aparis69/Meandering-rivers
- Génevaux and others 2013, terrain from hydrology, https://dl.acm.org/doi/10.1145/2461912.2461996
