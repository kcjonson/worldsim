#pragma once

// What a stack of items is called on screen: its definition's label, and for an item that is its own thing what it is
// made of and whose it is: "Long Coat, Woven Cloth (Ana's)".

#include <assets/AssetRegistry.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/UniqueItem.h>

#include <string>

namespace world_sim {

	/// The name of the colonist who owns `entity`, or the item in it when it is a pile; empty when it is shared.
	inline std::string ownerName(const ecs::World& world, ecs::EntityID entity) {
		const auto* owner = world.getComponent<ecs::Colonist>(ecs::ownerOf(world, entity));
		return owner != nullptr ? owner->name : std::string{};
	}

	/// The label of what the unique item `item` is made of; empty for one made of several things, and for no item.
	inline std::string materialLabel(const ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID item) {
		const auto* data = world.getComponent<ecs::UniqueItem>(item);
		return data != nullptr && !data->material.empty() ? registry.labelOf(data->material) : std::string{};
	}

	inline std::string itemLabel(const ecs::World& world, const assets::AssetRegistry& registry, const ecs::ItemStack& stack) {
		std::string label = registry.labelOf(stack.defName);
		if (const std::string material = materialLabel(world, registry, stack.uniqueItem); !material.empty()) {
			label += ", " + material;
		}
		if (const std::string owner = ownerName(world, stack.uniqueItem); !owner.empty()) {
			label += " (" + owner + "'s)";
		}
		return label;
	}

} // namespace world_sim
