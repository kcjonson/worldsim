# 2026-12-23 - Outfits, conditions, and choosing clothes by weight

## Summary

The rules that say what a colonist would wear. This is WOR-1644, "Rework the outfit rules: plain outfits, conditions that trigger them, and choosing by weight". Nothing in the game uses them yet: no colonist changes, and there are no screens.

## Details

- `libs/sim/outfits` holds the colony's outfits, its ordered conditions, and each colonist's own setup, with what the clothing screens need to change them.
- A clothing condition is a definition in `assets/config/outfits/conditions`, and what sets it off is written in the same words behaviors and thoughts use. The game ships four: always, doing work, asleep, and time of day.
- The choice is one sum in metres of walking. The numbers are in `assets/config/outfits/weights.xml`.
- What somebody would have on is judged as a whole, so a sweater under a coat can be enough, and a dress makes way for a shirt only with trousers to go with it.
- A garment has `<effect>` numbers and a material's item `<effect>` factors. Warmth is on the shipped clothes, wool, and linen. No condition reads it until the game has air temperature.

## Related Documentation

- [Outfits](../../technical/outfits.md)
- [Conditions](../../design/game-systems/colonists/clothing/conditions.md) and [Dressing](../../design/game-systems/colonists/clothing/dressing.md)
- [Garments](../../public/data/garments.md)
