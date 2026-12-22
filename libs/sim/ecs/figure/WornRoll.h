#pragma once

// Dresses a colonist (docs/technical/rendering/skeleton-figures.md, sections 4.8 and 4.13): one of its figure's
// outfits as the def writes it, or the starting outfit and colours a new colonist is rolled from the figure's
// <wardrobe>. In sim beside the body roll, for the same reason: it draws with ecs/RandomDraw.h and makes an ecs
// component.

#include "ecs/components/Worn.h"

#include <assets/figure/FigureDef.h>

#include <random>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	/// `outfit` as its def writes it: each garment's own colours with the wear's overrides. A garment the registry
	/// has no def for is left out.
	[[nodiscard]] Worn wornOutfit(const assets::OutfitDef& outfit, const assets::AssetRegistry& registry);

	/// What a new colonist starts in, from `rng`: one draw for the outfit, by the wardrobe's weights, then one index
	/// draw a dye in the order they are written, whether or not the outfit has the garment, so a seed's later draws do
	/// not depend on what it wears. A dye colours every garment of its name whose wear leaves that colour alone. A figure with no
	/// wardrobe starts in its first outfit and draws nothing.
	[[nodiscard]] Worn rollWorn(const assets::FigureDef& figure, const assets::AssetRegistry& registry, std::mt19937& rng);

} // namespace ecs
