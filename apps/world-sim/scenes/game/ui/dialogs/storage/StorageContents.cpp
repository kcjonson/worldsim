#include "StorageContents.h"

#include "scenes/game/ui/adapters/ItemLabel.h"

#include <ecs/Ownership.h>
#include <ecs/UniqueItems.h>
#include <ecs/components/Inventory.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <numeric>
#include <tuple>
#include <utility>

namespace world_sim {

	std::uint32_t ContentsCategory::count() const {
		return std::accumulate(rows.begin(), rows.end(), 0U, [](std::uint32_t sum, const ContentsRow& row) { return sum + row.count; });
	}

	bool StorageContents::refresh(
		const ecs::World&			 world,
		const assets::AssetRegistry& registry,
		ecs::EntityID				 container,
		const std::string&			 containerDefName
	) {
		static const std::vector<ecs::ItemStack> kNothing;
		const auto*								 inventory = world.getComponent<ecs::Inventory>(container);
		const std::vector<ecs::ItemStack>&		 stacks = inventory != nullptr ? inventory->items : kNothing;
		const bool sameStacks = std::ranges::equal(stacks, seen, [&world](const ecs::ItemStack& stack, const SeenStack& before) {
			return stack.defName == before.defName && stack.quantity == before.quantity && stack.uniqueItem == before.item &&
				   ecs::ownerOf(world, stack.uniqueItem) == before.owner;
		});
		if (sameStacks && container == seenContainer && registry.generation() == seenGeneration) {
			return false;
		}
		seenContainer = container;
		seenGeneration = registry.generation();
		seen.clear();

		std::map<ContentsKey, ContentsRow> rows;
		for (const ecs::ItemStack& stack : stacks) {
			const ecs::EntityID owner = ecs::ownerOf(world, stack.uniqueItem);
			seen.push_back({.defName = stack.defName, .quantity = stack.quantity, .item = stack.uniqueItem, .owner = owner});
			ContentsKey key{.defName = stack.defName, .material = materialOf(world, stack.uniqueItem), .owner = owner};
			auto [row, added] = rows.try_emplace(key);
			if (added) {
				const assets::AssetDefinition* definition = registry.getDefinition(key.defName);
				row->second = {
					.key = key,
					.label = registry.labelOf(key.defName),
					.material = key.material.empty() ? std::string{} : registry.labelOf(key.material),
					.owner = ownerName(world, stack.uniqueItem),
					.isGarment = definition != nullptr && definition->assetType == assets::AssetType::Garment,
					.opens = ecs::canHaveOwner(definition) ? stack.uniqueItem : ecs::kInvalidEntity,
				};
			}
			row->second.count += stack.quantity;
		}

		std::vector<ContentsCategory> now;
		if (const assets::AssetDefinition* definition = registry.getDefinition(containerDefName);
			definition != nullptr && definition->capabilities.storage.has_value()) {
			for (const assets::ItemCategory category : definition->capabilities.storage->categories()) {
				now.push_back({.category = category});
			}
		}
		for (auto& [key, row] : rows) {
			const assets::AssetDefinition* definition = registry.getDefinition(key.defName);
			const assets::ItemCategory	   category = definition != nullptr ? definition->category : assets::ItemCategory::None;
			auto						   under = std::ranges::find(now, category, &ContentsCategory::category);
			if (under == now.end()) {
				under = now.insert(now.end(), {.category = category});
			}
			under->rows.push_back(std::move(row));
		}
		std::erase_if(now, [](const ContentsCategory& category) { return category.rows.empty(); });
		for (ContentsCategory& category : now) {
			std::ranges::sort(category.rows, {}, [](const ContentsRow& row) {
				return std::tie(row.label, row.material, row.owner, row.key);
			});
		}
		if (now == listed) {
			return false;
		}
		listed = std::move(now);
		return true;
	}

	std::vector<ContentsColumn> StorageContents::columns() const {
		std::vector<ContentsColumn> shown;
		std::ranges::copy_if(kContentsColumns, std::back_inserter(shown), [this](const ContentsColumn& column) {
			return std::ranges::any_of(listed, [&column](const ContentsCategory& category) {
				return std::ranges::any_of(category.rows, [&column](const ContentsRow& row) { return !(row.*column.cell).empty(); });
			});
		});
		return shown;
	}

} // namespace world_sim
