#include "assets/figure/FigureLook.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/figure/FigureGarments.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <set>
#include <utility>

#include <algorithm>

namespace assets {

	namespace {

		// A garment with no material, or one with no colour, is a fault, so it is drawn in a colour no cloth has.
		constexpr cedar::Color kNoMaterial{0.95F, 0.1F, 0.8F, 1.0F};

		/// Once for each load of the definitions, so one still broken after a reload is logged again.
		void logNoMaterialOnce(const AssetRegistry& registry, const std::string& garment, const std::string& material) {
			static std::mutex									 mutex;
			static std::set<std::pair<std::string, std::string>> logged;
			static uint64_t										 loggedGeneration = 0;
			const uint64_t										 generation = registry.generation();
			const std::scoped_lock								 lock(mutex);
			if (generation != loggedGeneration) {
				logged.clear();
				loggedGeneration = generation;
			}
			if (logged.emplace(garment, material).second) {
				const std::string madeOf = material.empty() ? "nothing" : "'" + material + "', which is no item with a <color>";
				LOG_WARNING(Engine, "%s is made of %s, so it is drawn magenta", garment.c_str(), madeOf.c_str());
			}
		}

		cedar::Color materialColor(const AssetRegistry& registry, const std::string& garment, const std::string& material) {
			const AssetDefinition* item = registry.getDefinition(material);
			if (item != nullptr && item->itemProperties.has_value() && item->itemProperties->color.has_value()) {
				return item->itemProperties->color->value;
			}
			logNoMaterialOnce(registry, garment, material);
			return kNoMaterial;
		}

	} // namespace

	std::string usualMaterial(const AssetRegistry& registry, const std::string& garment) {
		const AssetDefinition* def = registry.getDefinition(garment);
		if (def == nullptr || def->garment == nullptr) {
			return {};
		}
		if (const AssetDefinition* fits = registry.getDefinition(def->garment->fits); fits != nullptr && fits->figure != nullptr) {
			const std::vector<WardrobeMaterialsDef>& listed = fits->figure->wardrobe.materials;
			if (const auto row = std::ranges::find(listed, garment, &WardrobeMaterialsDef::garment); row != listed.end()) {
				return row->values.front();
			}
		}
		const std::string& group = def->garment->materialGroup;
		std::string		   first;
		for (const std::string& name : registry.getGroupMembers(group)) {
			if ((first.empty() || name < first) && registry.getDefinition(name)->isMaterialOf(group)) {
				first = name;
			}
		}
		return first;
	}

	std::vector<cedar::Color> garmentColors(const AssetRegistry& registry, const std::string& garment, const std::string& material) {
		const AssetDefinition* def = registry.getDefinition(garment);
		return def != nullptr && def->garment != nullptr ? wornGarment(*def->garment, materialColor(registry, garment, material)).colors : std::vector<cedar::Color>{};
	}

	void wearGarment(FigureLook& look, const AssetRegistry& registry, const std::string& garment, const std::string& material) {
		const AssetDefinition* def = registry.getDefinition(garment);
		if (def == nullptr || def->garment == nullptr) {
			return;
		}
		look.garments.push_back(def->garment);
		putOn(look.outfit, wornGarment(*def->garment, materialColor(registry, garment, material)));
	}

	std::optional<FigureLook> figureLook(const AssetDefinition& def, const AssetRegistry& registry) {
		FigureLook look;
		const auto wear = [&](const std::string& garment, const std::string& material) {
			wearGarment(look, registry, garment, material.empty() ? usualMaterial(registry, garment) : material);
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
			const auto under = std::ranges::find_if(look.figure->outfits, &OutfitDef::under);
			if (under != look.figure->outfits.end()) {
				for (const OutfitWearDef& worn : under->wears) {
					if (worn.garment != def.defName) {
						wear(worn.garment, worn.material);
					}
				}
			}
			wear(def.defName, {});
		} else {
			return std::nullopt;
		}
		look.body = resolveBody(*look.figure, look.figure->body.base);
		return look;
	}

} // namespace assets
