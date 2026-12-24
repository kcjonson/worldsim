#include "scenes/game/dev/OutfitCommand.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/GarmentTypes.h>
#include <ecs/ColonyClothing.h>
#include <ecs/components/Colonist.h>
#include <outfits/ColonyOutfits.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <sstream>
#include <vector>

namespace world_sim {

	namespace {

		std::vector<std::string> split(const std::string& text, char by) {
			std::vector<std::string> parts;
			std::istringstream		 stream(text);
			for (std::string part; std::getline(stream, part, by);) {
				parts.push_back(part);
			}
			return parts;
		}

		/// Ticks one place, "Outerwear/Coats/LongCoat"; false when there is none by that name.
		bool tick(outfits::BySlot<outfits::TypeTicks>& slots, const std::string& place) {
			const std::vector<std::string> names = split(place, '/');
			if (names.empty()) {
				return false;
			}
			const auto slotName = std::ranges::find(assets::kClothingSlotNames, names.front());
			if (slotName == assets::kClothingSlotNames.end()) {
				return false;
			}
			const auto			index = static_cast<std::size_t>(std::distance(assets::kClothingSlotNames.begin(), slotName));
			outfits::TypeTicks& ticks = slots[index];
			if (names.size() == 2 && names.back() == "Nothing") {
				ticks.setNothing(true);
				return true;
			}
			const assets::GarmentType  types = assets::garmentTypes(assets::AssetRegistry::Get(), static_cast<assets::ClothingSlot>(index));
			const assets::GarmentType* at = &types;
			outfits::TypePath		   path;
			for (std::size_t step = 1; step < names.size(); ++step) {
				const auto next = std::ranges::find_if(at->children, [&](const assets::GarmentType& child) {
					return names[step] == (child.garment.empty() ? child.name : child.garment);
				});
				if (next == at->children.end()) {
					return false;
				}
				at = &*next;
				if (at->garment.empty()) {
					path.branches.push_back(at->name);
				} else {
					path.garment = at->garment;
				}
			}
			ticks.set(path, true, types);
			return true;
		}

	} // namespace

	std::string tickOutfit(ecs::World& world, const std::string& name, const std::string& types, std::optional<ecs::EntityID> colonist) {
		if (colonist.has_value() && world.getComponent<ecs::Colonist>(*colonist) == nullptr) {
			return "outfit: no colonist #" + std::to_string(*colonist);
		}
		outfits::ColonyOutfits&				colony = *ecs::colonyOutfits(world);
		const auto							made = std::ranges::find(colony.outfits(), name, &outfits::Outfit::name);
		const bool							isMade = made != colony.outfits().end();
		outfits::BySlot<outfits::TypeTicks> slots;
		if (isMade) {
			slots = made->slots;
		}
		for (const std::string& place : split(types, ',')) {
			if (!tick(slots, place)) {
				return "outfit: no '" + place + "' in the trees of types";
			}
		}
		const outfits::OutfitId id = isMade ? made->id : colony.createOutfit(name);
		for (std::size_t slot = 0; slot < slots.size(); ++slot) {
			colony.setSlot(id, static_cast<assets::ClothingSlot>(slot), slots[slot]);
		}
		if (colonist.has_value()) {
			colony.assign(*colonist, id);
		}
		return {};
	}

} // namespace world_sim
