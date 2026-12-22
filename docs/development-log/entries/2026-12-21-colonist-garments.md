# 2026-12-21 - Skeleton colonists, stage 3: garments and outfits

## Summary

Colonists land in different clothes. There are ten garments and six outfits, a colonist is rolled one of four starting outfits and the colours of his shirt and trousers when he is made, and what he wears is his own data, drawn on his own body. Stages 1 and 2 dressed everyone in the one Settler outfit. This is stage 3 of "WOR-1487, Skeleton colonists".

## Details

### Data

Seven new garment defs under `assets/world/garments/`: Underclothes, Boots, LongCoat, PaddedJacket, Breastplate, Helmet, Backpack, with the numbers of the design's section 4.7 and `lod` tags on what drops out at a distance. `FigureLoader` reads the five elements a garment may have beyond pieces: `<hang>` (a skirt over both legs), `<cap>` (a pauldron), `<pack>`, `<shell>` (decals over whatever is worn: the pack's straps), and `<cover>` (a helmet, along a new `helmet` edge in `hair.xml`). `Human.xml` has the six outfits and a `<wardrobe>`, which the design did not have: `<start outfit weight>` lists the outfits a new colonist may land in, and `<dye garment color values>` the colours one of a garment's colours is drawn from. The Guard and Underclothes outfits have no start, so nobody lands in them. Every size of a pack's and a helmet's marks is in its garment's XML (`squareness`, `capTone`, `<ring>`, `<backLine>`; `<edgeLine>`, `<ridge>`, `<nasal>` with their widths), required, so a second pack or helmet differs without code.

### Fitting any body in any order

An outfit names a garment once and has one hang and one pack at most; the loader refuses the rest, since two hangs or two packs would be the same size and tie.

A piece stands off the body's own section, and a later garment's layer is pushed out past the earlier ones on the stretch they share, so pieces nested already. What stage 3 adds is sized the same way, from the body and what is under it (`figure/FigureGarments.cpp`):

- The hang is a part of its own with three rings: the trunk's at the hips, one at the knees, and one at the hem, the last two wide enough to hold both legs at that level wherever the pose has them. The design's rule (half the legs' spread plus a leg's radius plus the stand-off) is a box, and the ring is the trunk's rounded shape, whose corners are inside the box; at a long stride a knee came through. The ring is now grown until both legs' discs are inside its curve. The thighs, and the shins when the hem passes the knee, leave the part order and are drawn just before the skirt.
- A cap is grown, in its own shape, until it is wider than the arm at the shoulder with what the arm wears.
- A pack is set behind the back by what the back wears, sunk 0.012 m into it. In the part order it is of the trunk, so an arm is in front of both or behind both; without that a heavy, brawny walker's back-swung arm made an order loop at two turns.
- A shell stands off whatever the bone wears along its stretch.

### What is worn, and the key

`ecs::Worn` (`libs/sim/ecs/components/Worn.h`) is a list of garments, innermost first, each a def name and its colours. The design had a def name id and four fixed colours; the id is a number of one run's registry, and a garment has as many colours as its def says. `ecs::rollWorn` (`ecs/figure/WornRoll.h`) draws it in `GameScene::spawnColonist` straight after the body: one draw for the outfit, then one a dye whether or not the outfit has that garment, so nothing rolled before moves and nothing rolled after depends on what came up. A dye leaves a colour alone when the outfit's own `<wear>` sets it, which keeps the Traveller's drab shirt and trousers.

`FigureDrawing` numbered each distinct body. It now numbers each distinct person, a body in an outfit, and that number is in the mesh key and the cloth key, so one colonist in two outfits never shares a mesh and two entities alike in both still do. A figure is matched to the look it held last frame by comparing its components with it, so a frame copies no garment list. Past 256 looks the unused go, as before.

### A pack is put by to lie down

Stage 1 left a sleeper's pack under him, lumping the blanket. A garment with a `<pack>` is now not worn by a lying figure: neither the pack nor its straps are in his layers or his mesh, in a bed or on the ground. A pack drawn beside the bed waits for garments to be items. A helmet, a breastplate, and a coat stay on in bed.

### Dev tools and the Gear tab

`/api/dev/wear?colonist=<id>&outfit=<name>` dresses a colonist in one of the figure's outfits as the def writes it, and refuses a name that is not one with the list. `/api/state?what=colonists` gives each colonist's `worn`: the garments and their colours. The Gear tab's six empty worn slots are replaced by a list of what he wears, outermost first.

### Mesh sizes

The largest mesh of each outfit over the four ends of the body, four clips, and four turns is 12,115 to 15,631 vertices at 96 px/m and under 2,750 at the default zoom's level, against the 65,535 a mesh can index. The table is in the design's section 5.13 and `FigureGarments.test.cpp` prints and bounds it.

### Left as it is

- Ball pauldrons are balls. They read as shoulder armour at the play zooms.
- The coat's skirt is a second tier wider than the trunk above the belt, so from the front it reads as a short jacket over a bell.
- A sleeper keeps his helmet on.

## Related Documentation

- [Skeleton figures](../../technical/rendering/skeleton-figures.md), sections 4.7, 4.8, 4.13, 5.1, 5.5, 5.13, 5.14, 5.16, and stage 3 in section 8
- [Garments](../../public/data/garments.md) and [Figures](../../public/data/figures.md), the wardrobe
- [Scenario 39: Colonist bodies](../../testing/scenarios/39-colonist-bodies.md), steps 16 to 24

## Next Steps

Stage 4 (sitting on chairs), where a pack meets a chair's back.
