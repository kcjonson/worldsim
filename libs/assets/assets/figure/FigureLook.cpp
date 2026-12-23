#include "assets/figure/FigureLook.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/figure/FigureGarments.h"

#include <algorithm>
#include <utility>

namespace assets {

	namespace {

		// What has no material, or one with no colour, is drawn in: undyed cloth.
		constexpr cedar::Color kUndyed{0.78F, 0.74F, 0.65F, 1.0F};

		cedar::Color materialColor(const AssetRegistry& registry, const std::string& material) {
			const AssetDefinition* item = registry.getDefinition(material);
			const bool			   colored = item != nullptr && item->itemProperties.has_value() && item->itemProperties->color.has_value();
			return colored ? item->itemProperties->color->value : kUndyed;
		}

	} // namespace

	std::vector<std::string> startingMaterials(const AssetRegistry& registry, const std::string& garment) {
		const AssetDefinition* def = registry.getDefinition(garment);
		if (def == nullptr || def->garment == nullptr) {
			return {};
		}
		if (const AssetDefinition* fits = registry.getDefinition(def->garment->fits); fits != nullptr && fits->figure != nullptr) {
			const std::vector<WardrobeMaterialsDef>& listed = fits->figure->wardrobe.materials;
			if (const auto row = std::ranges::find(listed, garment, &WardrobeMaterialsDef::garment); row != listed.end()) {
				return row->values;
			}
		}
		std::vector<std::string> members = registry.getGroupMembers(def->garment->materialGroup);
		std::ranges::sort(members);
		return members;
	}

	std::vector<cedar::Color> garmentColors(const AssetRegistry& registry, const std::string& garment, const std::string& material) {
		const AssetDefinition* def = registry.getDefinition(garment);
		return def != nullptr && def->garment != nullptr ? wornGarment(*def->garment, materialColor(registry, material)).colors : std::vector<cedar::Color>{};
	}

	void wearGarment(FigureLook& look, const AssetRegistry& registry, const std::string& garment, const std::string& material) {
		const AssetDefinition* def = registry.getDefinition(garment);
		if (def == nullptr || def->garment == nullptr) {
			return;
		}
		look.garments.push_back(def->garment);
		putOn(look.outfit, wornGarment(*def->garment, materialColor(registry, material)));
	}

	std::optional<FigureLook> figureLook(const AssetDefinition& def, const AssetRegistry& registry) {
		FigureLook look;
		const auto wear = [&](const std::string& garment, std::string material) {
			if (material.empty()) {
				const std::vector<std::string> usual = startingMaterials(registry, garment);
				material = usual.empty() ? std::string{} : usual.front();
			}
			wearGarment(look, registry, garment, material);
		};
		if (def.figure != nullptr) {
			look.figure = def.figure;
			if (!def.figure->outfits.empty()) {
				for (const OutfitWearDef& worn : def.figure->outfits.front().wears) {
					wear(worn.garment, worn.material);
				}
			}
		} else if (def.garment != nullptr) {
			const AssetDefinition* fits = registry.getDefinition(def.garment->fits);
			if (fits == nullptr || fits->figure == nullptr) {
				return std::nullopt;
			}
			look.figure = fits->figure;
			wear(def.defName, {});
		} else {
			return std::nullopt;
		}
		look.body = resolveBody(*look.figure, look.figure->body.base);
		return look;
	}

} // namespace assets
