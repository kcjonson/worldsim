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

	/// Whose `entity` is, after its name: "(Ana's)"; empty when it is shared.
	inline std::string ownerMark(const ecs::World& world, ecs::EntityID entity) {
		const std::string owner = ownerName(world, entity);
		return owner.empty() ? std::string{} : "(" + owner + "'s)";
	}

	/// The defName of what the unique item `item` is made of; empty for one made of several things, and for no item.
	inline std::string materialOf(const ecs::World& world, ecs::EntityID item) {
		const auto* data = world.getComponent<ecs::UniqueItem>(item);
		return data != nullptr ? data->material : std::string{};
	}

	/// "Shirt, Reed Cloth": a `defName` made of `material`, or the definition's label alone for no material.
	inline std::string kindLabel(const assets::AssetRegistry& registry, const std::string& defName, const std::string& material) {
		return registry.labelOf(defName) + (material.empty() ? "" : ", " + registry.labelOf(material));
	}

	/// An item's label in its two parts, for a row that cuts a long one short: what it is, and whose.
	struct ItemName {
		std::string kind;  ///< kindLabel's
		std::string owner; ///< "(Ana's)"; empty when it is shared

		bool operator==(const ItemName&) const = default;
	};

	inline ItemName itemName(const ecs::World& world, const assets::AssetRegistry& registry, const ecs::ItemStack& stack) {
		return {.kind = kindLabel(registry, stack.defName, materialOf(world, stack.uniqueItem)), .owner = ownerMark(world, stack.uniqueItem)};
	}

	/// itemName where `colonist`'s own things are listed, which only names the owner of what is somebody else's.
	inline ItemName
	itemNameFor(const ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID colonist, const ecs::ItemStack& stack) {
		ItemName name = itemName(world, registry, stack);
		if (ecs::ownerOf(world, stack.uniqueItem) == colonist) {
			name.owner.clear();
		}
		return name;
	}

	/// An item's label whole.
	inline std::string oneLine(const ItemName& name) {
		return name.kind + (name.owner.empty() ? "" : " " + name.owner);
	}

} // namespace world_sim
