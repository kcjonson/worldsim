#include "WornRoll.h"

#include "ecs/RandomDraw.h"

#include <assets/AssetRegistry.h>

#include <algorithm>

namespace ecs {

	namespace {

		bool overrides(const assets::OutfitWearDef& wear, const std::string& color) {
			return std::ranges::any_of(wear.colors, [&](const assets::GarmentColorDef& override) { return override.name == color; });
		}

	} // namespace

	Worn wornOutfit(const assets::OutfitDef& outfit, const assets::AssetRegistry& registry) {
		Worn worn;
		for (const assets::OutfitWearDef& wear : outfit.wears) {
			const assets::AssetDefinition* def = registry.getDefinition(wear.garment);
			if (def == nullptr || def->garment == nullptr) {
				continue; // reported when the defs loaded (checkFigureReferences)
			}
			Worn::Garment& garment = worn.garments.emplace_back();
			garment.defName = wear.garment;
			for (const assets::GarmentColorDef& color : def->garment->colors) {
				garment.colors.push_back(color.value);
			}
			for (const assets::GarmentColorDef& override : wear.colors) {
				if (const std::optional<size_t> index = def->garment->colorIndex(override.name); index.has_value()) {
					garment.colors[*index] = override.value;
				}
			}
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
			const cedar::Color			   value = dye.values[drawIndex(rng, dye.values.size())];
			const assets::AssetDefinition* def = registry.getDefinition(dye.garment);
			if (outfit == nullptr || def == nullptr || def->garment == nullptr) {
				continue;
			}
			const std::optional<size_t> color = def->garment->colorIndex(dye.color);
			const std::optional<size_t> shade = dye.shade.empty() ? std::nullopt : def->garment->colorIndex(dye.shade);
			// The outfit's wears and the garments made from them run side by side, less the wears with no def.
			size_t made = 0;
			for (const assets::OutfitWearDef& wear : outfit->wears) {
				const assets::AssetDefinition* wornDef = registry.getDefinition(wear.garment);
				if (wornDef == nullptr || wornDef->garment == nullptr) {
					continue;
				}
				Worn::Garment& garment = worn.garments[made++];
				if (wear.garment != dye.garment || !color.has_value() || overrides(wear, dye.color)) {
					continue;
				}
				garment.colors[*color] = value;
				if (shade.has_value() && !overrides(wear, dye.shade)) {
					garment.colors[*shade] = {value.r * dye.shadeFactor, value.g * dye.shadeFactor, value.b * dye.shadeFactor, value.a};
				}
			}
		}
		return worn;
	}

} // namespace ecs
