# 2026-12-21 - Skeleton colonists, stage 2: every colonist his own body

## Summary

A colonist is rolled a body when he is made: height, leg share, shoulders, hips, girth, muscle, chest, head size, a skin, and a hair colour. Six colonists side by side differ in height, build, and colouring, and each is that person whatever he does. Stage 1 drew everyone as the one base human. This is stage 2 of "WOR-1487, Skeleton colonists". Hair style stays the bun and nobody has a beard; those are stage 5.

## Details

### Data

`assets/world/creatures/Human/body.xml` gains `<ranges>` (one element a number: `from`, `to`, an optional `power` that leans the draws toward `from`, and for shoulders and hips a term of the muscle or girth drawn) and two `<palette>`s, skin and hair. `FigureLoader` reads and checks them with the rest of the body (`assets::BodyRanges`, `BodyDef::skins`, `BodyDef::hairColors`); a figure with no ranges or an empty palette does not load. No range is in the code.

### The roll

`ecs::Body` (`libs/sim/ecs/components/Body.h`) is the component: the eight numbers and three places (skin, hair colour, hair style) into the figure's lists, plus the beard. `ecs::rollBody` (`libs/sim/ecs/figure/BodyRoll.h`) draws it with `ecs/RandomDraw.h`, girth and muscle first since shoulders and hips take a term of them, ten draws whatever comes out. It lives in sim, not beside the figure code in assets, because it draws with sim's `RandomDraw.h` and makes a sim component, and assets links neither. `GameScene::spawnColonist` rolls it from the colonist's generator after his attributes and traits, so those are who they were.

The design had `hairStyle` as an interned name. There is no interner for style names, and a place in the figure's own list of styles is the same thing in a byte, so that is what the component holds.

### Drawing

`FigureDrawing` kept one look a figure def. It now keeps one a person (the def and his `ecs::Body`, or the def alone for an entity with none) and numbers each body it meets. That number is in `FigureKey` and in the key a cover's cloth is kept by, so two people never share a mesh or a blanket and two entities of one body still do. A number is never given twice, so a mesh left in the table after its look is gone is never drawn as someone else. Looks are a few kilobytes each and are let go past 256 when no figure of the frame has them.

Nothing that reads a figure's size needed its own change, because each already asked the figure as drawn: the selection outline and the click shape are built from the held figure's look, the marker stands on the mesh's crown, and the cover script is handed the sleeper posed in his own body. The one fix was `shapeOf`, which found the look by figure def and now takes the held figure's.

### What a body each costs

The mesh table's bound is unchanged, 128 MiB, and it is by size, so it holds whatever the bodies are. What changes is that nothing is shared: N colonists walking fill it N times as fast and a cold table takes N times the builds. Read in the game (Debug, counts not times): a mesh at the default zoom is about 60 KiB and at 96 px/m about 385 KiB; thirteen bodies walking at zoom 12 took the table to the bound, it fell back to about 100 MiB, and climbed again, with a few figures or none waiting on a build at any read. `/api/state?what=uprights` gained `figures.bodies`.

### Dev tools

`/api/dev/colonist` takes any of the eight numbers and `skin` and `hairColor`, each replacing what the roll gave, refuses one outside what its range can roll, and answers the new `entities`. `/api/state?what=colonists` reads each colonist's `body` back.

### Hands on a bench top

Stage 1's pinned hands were a two-bone reach clamped to the arm's length, under the clip's 5 degree lean. A worktop is at one height for everybody and a shoulder rises with the body faster than an arm lengthens, so for most bodies the target was past reach: the arm went straight along the line from the shoulder to the target and the hand stopped short of it, in the air over the top (about 0.07 m over it for the base human, 0.17 m for the tallest). `poseFigure` now leans such a figure from the hips by the least that brings the target inside his reach, his legs left as the clip stood them, 45 degrees at most. Over the corners of the ranges at the Workbench that is 10 to 36 degrees, and every body's hands are on the top. Bringing the hands back toward him instead was tried first and dropped: near the limit of reach they end at his own belt, off the bench.

### Left as it is

- Sight does not follow the body. Every colonist's eye is at the one height (`vision::kEyeHeightMm`).
- The enlarged head still makes a figure read taller than its height (design section 9). Against a 2.5 m wall the 1.92 m body's bun comes a little past halfway up the face as drawn, standing 0.15 m in front of it.

## Related Documentation

- [Skeleton figures](../../technical/rendering/skeleton-figures.md), sections 4.3, 4.13, 5.1, 5.14, and stage 2 in section 8
- [Figures](../../public/data/figures.md), the body file's `ranges` and `palette`
- [Scenario 39: Colonist bodies](../../testing/scenarios/39-colonist-bodies.md)

## Next Steps

Stage 3 (garments and outfits, `ecs::Worn`) puts the outfit in the key beside the body.
