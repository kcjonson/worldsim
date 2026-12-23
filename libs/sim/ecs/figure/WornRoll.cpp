#include "WornRoll.h"

#include "ecs/RandomDraw.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureGarments.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace ecs {

	namespace {

		bool overrides(const assets::OutfitWearDef& wear, const std::string& color) {
			return std::ranges::any_of(wear.colors, [&](const assets::GarmentColorDef& override) { return override.name == color; });
		}

	} // namespace

	WornLooks wornOutfit(const assets::OutfitDef& outfit, const assets::AssetRegistry& registry) {
		WornLooks worn;
		for (const assets::OutfitWearDef& wear : outfit.wears) {
			const assets::AssetDefinition* def = registry.getDefinition(wear.garment);
			if (def == nullptr || def->garment == nullptr) {
				continue; // reported when the defs loaded (checkFigureReferences)
			}
			WornLooks::Garment garment{.defName = wear.garment, .colors = assets::wornGarment(*def->garment, wear).colors};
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
		for (const assets::WardrobeDyeDef& dye : wardrobe.dyes) {
			const cedar::Color value = dye.values[drawIndex(rng, dye.values.size())];
			const auto		   garment = std::ranges::find(worn.garments, dye.garment, &WornLooks::Garment::defName);
			if (garment == worn.garments.end()) {
				continue;
			}
			const assets::OutfitWearDef& wear = *std::ranges::find(outfit->wears, dye.garment, &assets::OutfitWearDef::garment);
			const assets::GarmentDef&	 def = *registry.getDefinition(dye.garment)->garment;
			const std::optional<size_t>	 color = def.colorIndex(dye.color);
			const std::optional<size_t>	 shade = dye.shade.empty() ? std::nullopt : def.colorIndex(dye.shade);
			if (!color.has_value() || overrides(wear, dye.color)) {
				continue;
			}
			garment->colors[*color] = value;
			assets::followMain(def, wear.colors, garment->colors);
			if (shade.has_value() && !overrides(wear, dye.shade)) {
				garment->colors[*shade] = {value.r * dye.shadeFactor, value.g * dye.shadeFactor, value.b * dye.shadeFactor, value.a};
			}
		}
		return worn;
	}

} // namespace ecs
