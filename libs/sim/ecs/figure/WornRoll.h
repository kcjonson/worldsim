#pragma once

// Dresses a colonist (docs/technical/rendering/skeleton-figures.md, sections 4.8 and 4.13): one garment put on, one of
// its figure's outfits as the def writes it, or the starting outfit and colours a new colonist is rolled from the
// figure's <wardrobe>. In sim beside the body roll, for the same reason: it draws with ecs/RandomDraw.h and makes an ecs
// component.

#include "ecs/components/Worn.h"

#include <assets/figure/FigureDef.h>

#include <random>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	/// Puts `garment` on: whatever it clashes with comes off (assets::clashingPlace) and is returned, and what is worn
	/// stays innermost first. A garment the registry has no def for clashes with nothing.
	[[nodiscard]] std::vector<Worn::Garment> putOn(Worn& worn, Worn::Garment garment, const assets::AssetRegistry& registry);

	/// `outfit` as its def writes it: each garment's own colours with the wear's overrides. A garment the registry
	/// has no def for is left out.
	[[nodiscard]] Worn wornOutfit(const assets::OutfitDef& outfit, const assets::AssetRegistry& registry);

	/// What a new colonist starts in, from `rng`: one draw for the outfit, by the wardrobe's weights, then one index
	/// draw a dye in the order they are written, whether or not the outfit has the garment, so a seed's later draws do
	/// not depend on what it wears. A dye colours the garment of its name, unless its wear sets that colour. A figure
	/// with no wardrobe starts in its first outfit and draws nothing.
	[[nodiscard]] Worn rollWorn(const assets::FigureDef& figure, const assets::AssetRegistry& registry, std::mt19937& rng);

} // namespace ecs
