#include "assets/figure/GarmentTypes.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <tuple>

namespace assets {

	namespace {

		/// By ClothingSlot: the branch that is everything worn there.
		constexpr std::array<std::string_view, kClothingSlotNames.size()> kAllOfSlot = {
			"All underwear", "All tops",	 "All bottoms",	 "All footwear", "All midlayers", "All belts",
			"All outerwear", "All handwear", "All neckwear", "All facewear", "All eyewear",	  "All headwear",
		};

		std::vector<GarmentType>& childrenUnder(std::vector<GarmentType>& siblings, const std::string& branch) {
			auto found = std::ranges::find_if(siblings, [&](const GarmentType& type) { return type.garment.empty() && type.name == branch; });
			if (found == siblings.end()) {
				found = siblings.insert(found, GarmentType{.name = branch, .garment = {}, .children = {}});
			}
			return found->children;
		}

		void sortByName(std::vector<GarmentType>& types) {
			std::ranges::sort(types, {}, [](const GarmentType& type) { return std::tuple(!type.garment.empty(), std::string_view(type.name), std::string_view(type.garment)); });
			for (GarmentType& type : types) {
				sortByName(type.children);
			}
		}

	} // namespace

	GarmentType garmentTypes(const AssetRegistry& registry, ClothingSlot slot) {
		GarmentType all{.name = std::string(kAllOfSlot[static_cast<size_t>(slot)]), .garment = {}, .children = {}};
		for (const std::string& defName : registry.getDefinitionNames()) {
			const AssetDefinition* def = registry.getDefinition(defName);
			if (def == nullptr || def->garment == nullptr || std::ranges::find(def->garment->wornIn, slot) == def->garment->wornIn.end()) {
				continue;
			}
			std::vector<GarmentType>* siblings = &all.children;
			for (const std::string& branch : def->garment->type) {
				siblings = &childrenUnder(*siblings, branch);
			}
			siblings->push_back({.name = def->label.empty() ? defName : def->label, .garment = defName, .children = {}});
		}
		sortByName(all.children);
		return all;
	}

} // namespace assets
