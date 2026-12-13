# Terrain Relief

**Status:** Undecided. This page records the question and the options; nothing here is chosen yet.

How the shape of the land shows up in play: hills, mountains, ridgelines. The world is generated from a real height map ([Chunk Height Map](../../../technical/chunk-height-map.md)), but height itself is never shown to the player. What the player sees, and what blocks or helps them, is relief made from it. Which form that relief takes is a gameplay decision still to be made.

## What is decided

- **Height is never shown directly.** No height numbers, no elevation shading of the ground for its own sake.
- **Height shapes the world.** It decides where rivers, creeks, ponds, marshes and plants go, and the relief below.
- **Gameplay does not read height.** It reads the relief that height produced (rock, cliffs). The one exception would be levels, if they are chosen (below).
- **One world, no layers stacked.** True underground levels, as in Dwarf Fortress (stacked floors, caves, tunnels), are not on the table: the world is one surface, and every form below is drawn on it.

## The question

How is depth shown, and does it matter to play?

### Option 1: Rock masses

As in RimWorld. A place is open ground or impassable rock, drawn as solid. Mountains are walls the colony builds around, and later perhaps digs into. Simplest to read and to build.

### Option 2: Cliff lines

As in Factorio and Command & Conquer. Cliffs are thin impassable lines on the map, and the ground on both sides is ordinary ground. Depth comes from how the line is drawn: a lit top edge and a shaded face on the downhill side. Gaps in a line are the ways through, and a steep slope reads as stacked terraces.

### Option 3: Levels

As in StarCraft. Every place is on a level; cliffs sit where the level changes, and ramps are where it can be crossed. The level matters to play: high ground can block sight from below or give an edge in a fight. This is the only option where gameplay reads height (as a level).

### Mixing

The options combine by terrain: rock masses for large mountains, cliff lines on hilly ground, nothing on plains. Levels can sit under cliff lines if high ground should matter.

## What must hold whichever is chosen

- Rivers, creeks and the ground along them stay open, so valleys connect and no water is walled off.
- A landing always starts on open ground.
- Relief continues seamlessly across the whole world; it is never cut off at the edge of a loaded area.

## How it gets decided

By looking, not guessing. The height map is built and shown in the dev tools first, with previews of each option on real generated terrain: rock masses for adjustable rules and thresholds, and cliff lines for an adjustable spacing and steepness, with levels tinted. The choice is made from those previews and recorded here, and only then built for play.

## Open

- Which option, or which mix by terrain.
- Whether high ground matters to play.
- For rock masses: organic edges like the shorelines, or stepped edges along tiles.
- Whether rock can be dug into, and what that makes (rooms under rock, a rock roof).
