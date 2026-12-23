#include "assets/figure/FigureLook.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/figure/FigureGarments.h"

#include <utility>

#include <algorithm>

namespace assets {

	void wearGarment(FigureLook& look, const AssetRegistry& registry, std::string_view garment, std::span<const cedar::Color> colors) {
		const AssetDefinition* def = registry.getDefinition(std::string(garment));
		if (def == nullptr || def->garment == nullptr) {
			return;
		}
		FigureWorn worn = wornGarment(*def->garment, {.garment = std::string(garment), .colors = {}});
		if (colors.size() == worn.colors.size()) {
			worn.colors.assign(colors.begin(), colors.end());
		}
		look.garments.push_back(def->garment);
		putOn(look.outfit, std::move(worn));
	}

	std::optional<FigureLook> figureLook(const AssetDefinition& def, const AssetRegistry& registry) {
		FigureLook look;
		const auto wear = [&](const OutfitWearDef& worn) {
			const AssetDefinition* garment = registry.getDefinition(worn.garment);
			if (garment == nullptr || garment->garment == nullptr) {
				return; // reported when the defs loaded (checkFigureReferences)
			}
			look.garments.push_back(garment->garment);
			putOn(look.outfit, wornGarment(*garment->garment, worn));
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
			const auto under = std::ranges::find_if(look.figure->outfits, &OutfitDef::under);
			if (under != look.figure->outfits.end()) {
				for (const OutfitWearDef& worn : under->wears) {
					if (worn.garment != def.defName) {
						wear(worn);
					}
				}
			}
			wear({.garment = def.defName, .colors = {}});
		} else {
			return std::nullopt;
		}
		look.body = resolveBody(*look.figure, look.figure->body.base);
		return look;
	}

} // namespace assets
