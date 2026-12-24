# 2026-12-22 - Clothing: places and layers

## Summary

Each garment now says which places on the body it covers, which layer it is worn on, and what kind of thing it is. From that the game knows which garments can be worn together, what comes off when one is put on, and which is drawn over which. The Traveller's shirt is tucked in like everybody else's.

## Details

### The rule

Two garments clash when they share a place on one layer. The back and the belt have no layers and hold one thing each. Places are stated and never worked out from the pieces: trousers have a waistband on the torso and cover only the legs, and boots reach up the shin and cover only the feet.

`assets::clashingPlace`, `assets::wornInside`, and `assets::putOn` in `FigureGarments.h` are the only code that knows it. `ecs::putOn` is the same for a colonist's `Worn`, and returns the garments that came off with their colours.

### Order

What is worn is kept innermost first by layer, then on one layer by place: body, legs, feet, hands, neck, face, head. The design settles only legs over body. Feet come after legs because boots have always been drawn over trousers; the rest is a fixed order so that no two garments tie. The order an outfit is written in meant this before, and now means nothing. The Traveller's wears are still written trousers first.

### What went

`armor="true"`. The Armour layer says it, and an Armour garment is what comes off to sleep.

### Errors

A garment with no kind, places, or layer, or with a word that is none of them, does not load. An outfit whose garments clash is an error naming both garments and the place. Garment and outfit errors now carry the file they are in.

## Related Documentation

- `docs/design/game-systems/colonists/clothing/README.md` ("What can be worn together")
- `docs/public/data/garments.md`
- `docs/technical/rendering/skeleton-figures.md` (4.7, 4.8, 4.13, 5.5)

## Next Steps

An outfit may still have only one `<hang>`, so a dress can't be worn under a long coat until a figure can draw two.
