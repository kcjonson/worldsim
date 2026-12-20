#pragma once

// What a figure is drawn as until colonists have bodies and outfits of their own (skeleton-figures.md, sections 4.3
// and 4.8): its def's base body in its def's first outfit. The game's colonists and the asset manager's previews
// draw this one look.

#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"
#include "assets/figure/FigureLoft.h"

#include <memory>
#include <optional>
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

	/// A figure def's look: its base body in its first outfit. A garment def's: the figure it fits, wearing it and
	/// nothing else. None for any other def, and for a garment whose figure is not loaded.
	[[nodiscard]] std::optional<FigureLook> figureLook(const AssetDefinition& def, const AssetRegistry& registry);

} // namespace assets
