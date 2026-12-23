#pragma once

// What a colonist is dressed in (docs/technical/rendering/skeleton-figures.md, sections 4.8 and 4.13): one of its
// figure's outfits as the def writes it, or the starting outfit and materials a new colonist is rolled from the figure's
// <wardrobe>. Looks alone: dressIn (Wearing.h) makes the garments. In sim beside the body roll, for the same reason: it
// draws with ecs/RandomDraw.h.

#include "ecs/figure/WornLooks.h"

#include <assets/figure/FigureDef.h>

#include <random>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	/// `outfit`, each garment made of what its wear says, else the first of its assets::startingMaterials. A garment the
	/// registry has no def for is left out.
	[[nodiscard]] WornLooks wornOutfit(const assets::OutfitDef& outfit, const assets::AssetRegistry& registry);

	/// What a new colonist starts in, from `rng`: one draw for the outfit, by the wardrobe's weights, then one index
	/// draw a <materials> with more than one, in the order they are written, whether or not the outfit has the garment, so
	/// a seed's later draws do not depend on what it wears. What is drawn is what the garment is made of, unless its wear
	/// says. A figure with no wardrobe starts in its first outfit and draws nothing.
	[[nodiscard]] WornLooks rollWorn(const assets::FigureDef& figure, const assets::AssetRegistry& registry, std::mt19937& rng);

} // namespace ecs
