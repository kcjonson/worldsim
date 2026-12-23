#pragma once

// A figure def's own look (skeleton-figures.md, sections 4.3 and 4.8): its base body in its first outfit. The asset
// manager's previews draw it, and the game starts from it for a colonist, whose rolled body replaces the base one.

#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureDef.h"
#include "assets/figure/FigureLoft.h"

#include <cedar/graphics/Color.h>

#include <memory>
#include <optional>
#include <string>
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

	/// The items `garment` may be made of when nothing says which: those the figure it fits lists for it in its
	/// <wardrobe>, else every member of its material group by name. Empty for no garment, or a group with no members.
	[[nodiscard]] std::vector<std::string> startingMaterials(const AssetRegistry& registry, const std::string& garment);

	/// The colours of `garment` made of `material`, in the def's order: main is that item's, or a plain undyed one for an
	/// item that has none. Empty for a name that is no garment def.
	[[nodiscard]] std::vector<cedar::Color> garmentColors(const AssetRegistry& registry, const std::string& garment, const std::string& material);

	/// Puts `garment` made of `material` on `look` (putOn, FigureGarments.h), in its garmentColors. A name that
	/// is no garment def is left off.
	void wearGarment(FigureLook& look, const AssetRegistry& registry, const std::string& garment, const std::string& material);

	/// A figure def's look: its base body in its first outfit. A garment def's: the figure it fits, wearing it and
	/// nothing else. None for any other def, and for a garment whose figure is not loaded.
	[[nodiscard]] std::optional<FigureLook> figureLook(const AssetDefinition& def, const AssetRegistry& registry);

} // namespace assets
