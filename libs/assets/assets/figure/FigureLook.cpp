#include "assets/figure/FigureLook.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"

namespace assets {

	std::optional<FigureLook> figureLook(const AssetDefinition& def, const AssetRegistry& registry) {
		FigureLook look;
		const auto wear = [&](const OutfitWearDef& worn) {
			const AssetDefinition* garment = registry.getDefinition(worn.garment);
			if (garment == nullptr || garment->garment == nullptr) {
				return; // reported when the defs loaded (checkFigureReferences)
			}
			look.garments.push_back(garment->garment);
			look.outfit.push_back(wornGarment(*garment->garment, worn));
		};
		if (def.figure != nullptr) {
			look.figure = def.figure;
			if (!def.figure->outfits.empty()) {
				for (const OutfitWearDef& worn : def.figure->outfits.front().wears) {
					wear(worn);
				}
			}
		} else if (def.garment != nullptr) {
			const AssetDefinition* fits = registry.getDefinition(def.garment->fits);
			if (fits == nullptr || fits->figure == nullptr) {
				return std::nullopt;
			}
			look.figure = fits->figure;
			wear({.garment = def.defName, .colors = {}});
		} else {
			return std::nullopt;
		}
		look.body = resolveBody(*look.figure, look.figure->body.base);
		return look;
	}

} // namespace assets
