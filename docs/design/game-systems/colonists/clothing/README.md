# Clothing

**Status:** Design
**Created:** 2026-12-22, split into parts 2026-12-23

Colonists wear real clothes. A shirt is woven, sewn, carried home, put on, taken off, and put away in somebody's own box, and it stays the same shirt the whole way: the same material, the same colour, the same owner. Colonists dress themselves, and the player can lean on that choice as much or as little as they like.

## The parts

| Doc | Covers |
|---|---|
| [Slots](./slots.md) | what goes where on a body, what can be worn together, and the tree of types |
| [Dressing](./dressing.md) | what colonists do by themselves: too cold, too hot, swapping, putting away |
| [Outfits](./outfits.md) | named sets of clothing the player makes |
| [Conditions](./conditions.md) | what triggers an outfit, for everyone or for one colonist |
| [Scenarios](./scenarios.md) | what a player sets out to do, basic to advanced |
| [Screens](./screens.md) | what the player can do, and where |
| [Garments](./garments.md) | a garment as a thing, its material and colour, making it, and starting clothes |
| [Drawing garments](./garment-art.md) | how an artist or a modder makes one |
| [Garment proofs](./garment-proofs.md) | what the drawing asks of the engine, and the tests behind it |

They build on each other in that order. Slots are used by dressing, outfits, and the screens. Conditions trigger outfits, and outfits add weight to how colonists dress. Nothing else in the design depends on how a garment is drawn.

## First version, and what waits

**In:** slots; garments as things with a material and an owner; storing, wearing, and swapping; improvised clothes, the loom, and the tailoring bench; slots on Auto or on ticked types; telling someone to wear one garment; outfits; and conditions, with activity, sleep, and time first.

Drawing garments on slots comes in with the first version once its proofs pass. The limit of one hanging garment is gone, so a dress or a Nightshirt goes under a coat.

**Waits:**

- Warmth, "I'm cold" and "I'm hot", lighter clothes, and temperature and weather conditions, for air temperature and heated buildings in the game ([Weather](../../world/weather.md)). Clothes then shift a colonist's comfort band, by material and garment.
- Combat conditions and protection, for combat.
- Wear and repair, [wetness](../../world/wetness.md), and quality.
- Leather, dyed cloth, and learning better clothing.
- What clothes do for mood and work speed. A nice shirt should lift mood quietly for as long as it's worn ([Mood](../mood.md)).

Until warmth lands, clothes change how colonists look and give the colony something to make, and little else.

## Related documents

- [Ownership](../ownership.md): whose garment it is, and where it goes when it comes off
- [Heads](../heads.md): the head shapes a helmet has to fit
- [Equipment](../equipment.md): hands, belt, and pack
- [Work priorities](../work-priorities.md): the tree of work that activity conditions name
- [Needs](../needs.md): the comfort band
- [Skeleton figures](../../../../technical/rendering/skeleton-figures.md): how garments are drawn
- [Garments data](../../../../public/data/garments.md): the definition as the game reads it today

## Decisions

Kevin, 2026-12-22, agreed: SVG is artwork laid onto a garment, not whole garments (replaced the same day by [drawing slots](./garment-art.md)); new shapes come from a Lua script; places and layers (since replaced by [slots](./slots.md)); and a first version of making, storing, wearing, and swapping, with warmth designed but waiting on air temperature.

Kevin, 2026-12-22, on the rules still marked draft: "Continue as you see fit". The rest were settled on that word as written, all but two, answered the same day. A choice of tucked or loose shirts: "Too much detail. No", and then "Shirts are always tucked." A separate order to wear one garment: "There is a whole system of controls for how outfits work planned. This is included in those requirements". The next day that became types ticked for a slot ([Slots](./slots.md#the-tree-of-types)), with no way to name one actual garment. Kevin brought that back later the same day: [select a coat and force someone to wear it](./dressing.md#told-to-wear-one-thing).

## Prior work

- **RimWorld** uses places and layers with the same clash rule, and mods add garments and layers to it freely. Its base game has no gloves or boots, trousers don't show, and players report parkas in heatwaves.
- **Going Medieval** has one head slot, so a cap and a helmet evict each other. Swapped clothes were dropped on the spot and forbidden. Seasonal outfits came in 1.0 after years of requests.
- **Project Zomboid** lists clashes in pairs, hundreds of them, in one file that mods fight over. Its people are 3D models in a 2D world: modders supply a male and a female model for a garment, and masks hide the clothes underneath so they don't poke through.
- **Dwarf Fortress** adds up bulk against a limit, which players can't predict, and owned rags pile up because nobody lets go of them.
- **The Sims 4** has the player build outfits and the game switch them. The common complaint is that people don't change back, or freeze before they change.
