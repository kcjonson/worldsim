#include "WornRoll.h"

#include "ecs/RandomDraw.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureGarments.h>
#include <assets/figure/FigureLook.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	WornLooks wornOutfit(const assets::OutfitDef& outfit, const assets::AssetRegistry& registry) {
		WornLooks worn;
		for (const assets::OutfitWearDef& wear : outfit.wears) {
			const assets::AssetDefinition* def = registry.getDefinition(wear.garment);
			if (def == nullptr || def->garment == nullptr) {
				continue; // reported when the defs loaded (checkFigureReferences)
			}
			WornLooks::Garment garment{.defName = wear.garment, .material = wear.material};
			if (garment.material.empty()) {
				const std::vector<std::string> materials = assets::startingMaterials(registry, wear.garment);
				garment.material = materials.empty() ? std::string{} : materials.front();
			}
			// What comes off is dropped: only an outfit whose garments clash, a load error, has any, and its later garment wins.
			static_cast<void>(assets::putOn(worn.garments, std::move(garment), [&](const WornLooks::Garment& other) {
				return registry.getDefinition(other.defName)->garment.get();
			}));
		}
		return worn;
	}

	WornLooks rollWorn(const assets::FigureDef& figure, const assets::AssetRegistry& registry, std::mt19937& rng) {
		const assets::WardrobeDef& wardrobe = figure.wardrobe;
		const assets::OutfitDef*   outfit = figure.outfits.empty() ? nullptr : &figure.outfits.front();
		if (!wardrobe.starts.empty()) {
			double total = 0.0;
			for (const assets::WardrobeStartDef& start : wardrobe.starts) {
				total += static_cast<double>(start.weight);
			}
			double		 left = drawUnit(rng) * total;
			const auto* picked = &wardrobe.starts.back();
			for (const assets::WardrobeStartDef& start : wardrobe.starts) {
				left -= static_cast<double>(start.weight);
				if (left < 0.0) {
					picked = &start;
					break;
				}
			}
			outfit = figure.outfit(picked->outfit);
		}
		WornLooks worn = outfit != nullptr ? wornOutfit(*outfit, registry) : WornLooks{};
		for (const assets::WardrobeMaterialsDef& materials : wardrobe.materials) {
			const std::string& material = materials.values[materials.values.size() > 1 ? drawIndex(rng, materials.values.size()) : 0];
			const auto		   garment = std::ranges::find(worn.garments, materials.garment, &WornLooks::Garment::defName);
			if (garment != worn.garments.end() && std::ranges::find(outfit->wears, materials.garment, &assets::OutfitWearDef::garment)->material.empty()) {
				garment->material = material;
			}
		}
		return worn;
	}

} // namespace ecs
