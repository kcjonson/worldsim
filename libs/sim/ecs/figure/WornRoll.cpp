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

	std::vector<Worn::Garment> putOn(Worn& worn, Worn::Garment garment, const assets::AssetRegistry& registry) {
		return assets::putOn(worn.garments, std::move(garment), [&](const Worn::Garment& other) -> const assets::GarmentDef* {
			const assets::AssetDefinition* def = registry.getDefinition(other.defName);
			return def != nullptr ? def->garment.get() : nullptr;
		});
	}

	Worn wornOutfit(const assets::OutfitDef& outfit, const assets::AssetRegistry& registry) {
		Worn worn;
		for (const assets::OutfitWearDef& wear : outfit.wears) {
			const assets::AssetDefinition* def = registry.getDefinition(wear.garment);
			if (def == nullptr || def->garment == nullptr) {
				continue; // reported when the defs loaded (checkFigureReferences)
			}
			Worn::Garment garment{.defName = wear.garment, .colors = {}};
			for (const assets::GarmentColorDef& color : def->garment->colors) {
				garment.colors.push_back(color.value);
			}
			for (const assets::GarmentColorDef& override : wear.colors) {
				if (const std::optional<size_t> index = def->garment->colorIndex(override.name); index.has_value()) {
					garment.colors[*index] = override.value;
				}
			}
			// What comes off is dropped: only an outfit whose garments clash, a load error, has any, and its later garment wins.
			static_cast<void>(putOn(worn, std::move(garment), registry));
		}
		return worn;
	}

	Worn rollWorn(const assets::FigureDef& figure, const assets::AssetRegistry& registry, std::mt19937& rng) {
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
		Worn worn = outfit != nullptr ? wornOutfit(*outfit, registry) : Worn{};
		for (const assets::WardrobeDyeDef& dye : wardrobe.dyes) {
			const cedar::Color value = dye.values[drawIndex(rng, dye.values.size())];
			const auto		   garment = std::ranges::find(worn.garments, dye.garment, &Worn::Garment::defName);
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
			if (shade.has_value() && !overrides(wear, dye.shade)) {
				garment->colors[*shade] = {value.r * dye.shadeFactor, value.g * dye.shadeFactor, value.b * dye.shadeFactor, value.a};
			}
		}
		return worn;
	}

} // namespace ecs
