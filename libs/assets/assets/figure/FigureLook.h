#pragma once

// A figure def's own look (skeleton-figures.md, sections 4.3 and 4.8): its base body in its first outfit. The asset
// manager's previews draw it, and the game starts from it for a colonist, whose rolled body replaces the base one.

#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"
#include "assets/figure/FigureLoft.h"

#include <cedar/graphics/Color.h>

#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace assets {

	class AssetRegistry;
	struct AssetDefinition;

	struct FigureLook {
		std::shared_ptr<const FigureDef>			   figure;
		FigureBody									   body;
		std::vector<std::shared_ptr<const GarmentDef>> garments; ///< kept for `outfit`, which points into them
		std::vector<FigureWorn>						   outfit;	 ///< innermost first
	};

	/// Puts `garment` on `look` (putOn, FigureGarments.h), in `colors` when they are as many as the garment's own, else
	/// in its own. A name that is no garment def is left off.
	void wearGarment(FigureLook& look, const AssetRegistry& registry, std::string_view garment, std::span<const cedar::Color> colors);

	/// A figure def's look: its base body in its first outfit. A garment def's: the figure it fits, wearing it
	/// over the figure's `under` outfit. None for any other def, and for a garment whose figure is not loaded.
	[[nodiscard]] std::optional<FigureLook> figureLook(const AssetDefinition& def, const AssetRegistry& registry);

} // namespace assets
