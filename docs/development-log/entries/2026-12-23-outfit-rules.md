# 2026-12-23 - Outfits, conditions, and choosing clothes by weight

## Summary

The rules that say what a colonist would wear. This is WOR-1644, "Rework the outfit rules: plain outfits, conditions that trigger them, and choosing by weight". Nothing in the game uses them yet: no colonist changes, and there are no screens.

## Details

- `libs/sim/outfits` holds the colony's outfits, its ordered conditions, and each colonist's own setup, with what the clothing screens need to change them.
- A clothing condition is a definition in `assets/config/outfits/conditions`, and what sets it off is written in the same words behaviors and thoughts use. The game ships four: always, doing work, asleep, and time of day.
- A garment they were told to wear goes on first, what clashes with it comes off, and the rest is chosen around it. What was asked for is settled from the top down: types ticked by hand, the assigned outfit, then the conditions in order. The rest is one sum in metres of walking. The numbers are in `assets/config/outfits/weights.xml`.
- Nothing is a box in every slot's list. A slot's ticks are an "or", so "the heavy coat or nothing" lets it come off in the heat, and the heavy coat alone doesn't.
- The order gives way only in extreme cold: about 42 degrees short for a condition, about 47 for what was ticked by hand or assigned. Heat never takes off what was asked for.
- A garment that went on for a condition remembers which, and comes off once that no longer asks for it, unless they need its warmth or have nothing else. What went on for cold or heat stays, and so does what they had on already.
- A garment can say it isn't everyday wear (`everyday="false"`). Nobody wears a nightshirt by day to save a walk or to be a little cooler. No shipped garment says it yet.
- `chooseClothes` chooses again as if they had changed until the answer settles, so nobody changes out of something and straight back into it.
- What somebody would have on is judged as a whole, so a sweater under a coat can be enough, and a dress makes way for a shirt only with trousers to go with it.
- A garment has `<effect>` numbers and a material's item `<effect>` factors. Warmth is on the shipped clothes, wool, and linen. Being too cold at all counts on top of each degree, so somebody a degree short fetches a coat nobody owns. No condition reads it until the game has air temperature.

## Related Documentation

- [Outfits](../../technical/outfits.md)
- [Conditions](../../design/game-systems/colonists/clothing/conditions.md) and [Dressing](../../design/game-systems/colonists/clothing/dressing.md)
- [Garments](../../public/data/garments.md)
