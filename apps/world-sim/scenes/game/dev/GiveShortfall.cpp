#include "scenes/game/dev/GiveShortfall.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/figure/FigureLook.h>
#include <ecs/InventoryMass.h>
#include <ecs/components/Inventory.h>

#include <algorithm>
#include <string>
#include <vector>

namespace world_sim {

	std::string giveShortfallReason(const ecs::Inventory& inventory, const std::string& material, const std::string& slot) {
		if (slot == "belt") {
			return "the belt has no free slot";
		}
		if (slot != "hands") {
			return "no room for more " + material;
		}
		std::string others;
		for (const auto* hand : {&inventory.leftHand, &inventory.rightHand}) {
			// A two-hand item is one stack mirrored in both hands: name it once.
			if (hand->has_value() && (*hand)->defName != material && others != (*hand)->defName) {
				others += (others.empty() ? "" : " and ") + (*hand)->defName;
			}
		}
		if (!others.empty()) {
			return "hands occupied by " + others;
		}
		// Empty hands take any one-hand item, so only an armful comes up short here, and only on weight.
		if (!inventory.leftHand.has_value() && !inventory.rightHand.has_value()) {
			return "no " + material + " fits under his carry weight";
		}
		return "the hands hold all the " + material + " they can";
	}

	std::uint32_t giveRoom(const ecs::Inventory& inventory, const std::string& material, const std::string& slot) {
		if (slot == "belt") {
			return static_cast<std::uint32_t>(std::ranges::count_if(inventory.belt, [](const auto& held) { return !held.has_value(); }));
		}
		if (slot != "hands") {
			return inventory.addableCount(material);
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		if (!ecs::itemIsTwoHand(registry, material)) {
			return inventory.freeHandCount();
		}
		const bool grows = inventory.leftHand.has_value() && inventory.leftHand->defName == material;
		return grows || inventory.hasHandsFree(2)
				   ? ecs::armfulRoom(inventory, registry, material, ecs::carriedCargoMassKg(inventory, registry))
				   : 0U;
	}

	std::string giveMadeOfRefusal(const assets::AssetDefinition& definition, const assets::AssetDefinition* madeOf, const std::string& name) {
		if (name.empty()) {
			return {};
		}
		if (!definition.isUniqueItem()) {
			return "madeOf= is for an item with stackSize 1, and " + definition.defName + " is counted";
		}
		if (std::string refusal = giveMaterialRefusal(madeOf, name); !refusal.empty()) {
			return refusal;
		}
		if (definition.garment != nullptr && std::ranges::find(madeOf->placement.groups, definition.garment->materialGroup) == madeOf->placement.groups.end()) {
			return definition.defName + " is made of something of the group " + definition.garment->materialGroup + ", and " + name + " is none";
		}
		return {};
	}

	std::string materialGiven(const std::string& defName, const std::string& madeOf) {
		if (!madeOf.empty()) {
			return madeOf;
		}
		const std::vector<std::string> usual = assets::startingMaterials(assets::AssetRegistry::Get(), defName);
		return usual.empty() ? std::string{} : usual.front();
	}

	std::string giveMaterialRefusal(const assets::AssetDefinition* definition, const std::string& material) {
		if (definition == nullptr) {
			return "unknown asset '" + material + "'";
		}
		if (!definition->itemProperties.has_value()) {
			return "'" + material + "' is not an item";
		}
		return {};
	}

	std::string storageHoldsRefusal(const assets::AssetDefinition* container, const std::string& item, assets::ItemCategory category) {
		if (container == nullptr) {
			return "the storage container has no definition";
		}
		if (container->capabilities.storageHolds(category)) {
			return {};
		}
		const std::string asked = item != "*" ? "item '" + item + "'" : std::string("category ") + assets::itemCategoryName(category);
		return asked + " is not something a " + container->defName + " holds";
	}

} // namespace world_sim
