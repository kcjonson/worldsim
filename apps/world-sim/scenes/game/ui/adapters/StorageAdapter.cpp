#include "StorageAdapter.h"

#include <assets/AssetRegistry.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/StorageLevels.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace world_sim::adapters {

	StorageFullness storageFullness(const ecs::World& world, ecs::EntityID container) {
		const auto* inventory = world.getComponent<ecs::Inventory>(container);
		return inventory != nullptr ? StorageFullness{.usedSlots = inventory->usedSlots(), .slots = inventory->maxCapacity} : StorageFullness{};
	}

	namespace {
		constexpr double kCountIntervalMs = 200.0;

		std::vector<StorageSlot::Held> heldIn(const assets::AssetRegistry& registry, const ecs::Inventory& inventory) {
			std::map<std::string, std::uint32_t> counts;
			for (const ecs::ItemStack& stack : inventory.items) {
				counts[stack.defName] += stack.quantity;
			}
			std::vector<StorageSlot::Held> held;
			held.reserve(counts.size());
			for (const auto& [defName, count] : counts) {
				held.push_back({.defName = defName, .label = registry.labelOf(defName), .count = count});
			}
			std::ranges::sort(held, [](const StorageSlot::Held& first, const StorageSlot::Held& second) {
				return std::tie(second.count, first.label, first.defName) < std::tie(first.count, second.label, second.defName);
			});
			return held;
		}

		/// What `container` is short of, by name: each item below a minimum of its own while neither its own maximum nor its
		/// category's keeps more out, and each category whose total is below its minimum.
		std::vector<StorageSlot::Wanted> wantedBy(
			const ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID container, const ecs::StorageConfiguration& config
		) {
			std::vector<StorageSlot::Wanted>   wanted;
			std::optional<ecs::CategoryTotals> totals;
			for (const ecs::StorageRule& rule : config.rules) {
				const assets::AssetDefinition* definition = registry.getDefinition(rule.defName);
				if (definition == nullptr) {
					continue;
				}
				const ecs::StorageLevel level = ecs::storageLevelOf(world, registry, container, registry.getDefNameId(rule.defName), &totals);
				if (level.ownShortage() > 0) {
					wanted.push_back(
						{.defName = rule.defName, .label = registry.labelOf(rule.defName), .held = level.held, .minimum = level.minimum}
					);
				}
			}
			for (const ecs::StorageLevel& level : ecs::categoriesKept(world, registry, container, &totals)) {
				if (level.categoryShort() > 0) {
					wanted.push_back({
						.category = level.category,
						.label = assets::itemCategoryLabel(level.category),
						.held = level.categoryHeld,
						.minimum = level.categoryMinimum,
					});
				}
			}
			std::ranges::sort(wanted, [](const StorageSlot::Wanted& first, const StorageSlot::Wanted& second) {
				return std::tie(first.label, first.defName) < std::tie(second.label, second.defName);
			});
			return wanted;
		}
	} // namespace

	void StorageArrivals::refresh(ecs::World& world, ecs::EntityID container, bool isAnyShort, double nowMs) {
		if (!isAnyShort) {
			root = 0;
			counted = ecs::kInvalidEntity;
			return;
		}
		static const std::vector<ecs::ItemStack> kNothing;
		const auto*								 inventory = world.getComponent<ecs::Inventory>(container);
		const std::vector<ecs::ItemStack>&		 stacks = inventory != nullptr ? inventory->items : kNothing;
		// One just installed still has its placement goal, and nothing is on its way to it yet.
		const ecs::GoalTask* goal = ecs::GoalTaskRegistry::Get().getGoalByDestination(container);
		root = goal != nullptr && goal->owner == ecs::GoalOwner::StorageGoalSystem ? goal->id : 0;

		const auto fifth = static_cast<std::int64_t>(nowMs / kCountIntervalMs);
		const bool isSame = std::ranges::equal(stacks, seen, [](const ecs::ItemStack& stack, const SeenStack& before) {
			return stack.defName == before.defName && stack.quantity == before.quantity;
		});
		if (container == counted && fifth == countedFifth && isSame) {
			return;
		}
		counted = container;
		countedFifth = fifth;
		seen.clear();
		for (const ecs::ItemStack& stack : stacks) {
			seen.push_back({.defName = stack.defName, .quantity = stack.quantity});
		}
		if (root != 0) {
			claims.rebuild(world);
		}
	}

	std::uint32_t StorageArrivals::ofItem(const assets::AssetRegistry& registry, const std::string& defName) const {
		return root != 0 ? claims.inFlight(root, registry.getDefNameId(defName), ecs::ClaimExclusion{}) : 0U;
	}

	std::uint32_t StorageArrivals::ofCategory(const assets::AssetRegistry& registry, assets::ItemCategory category) const {
		return root != 0 ? claims.inFlightOf(
							   root, ecs::ClaimExclusion{},
							   [&](std::uint32_t item) {
								   const assets::AssetDefinition* definition = registry.getDefinitionById(item);
								   return definition != nullptr && definition->category == category;
							   }
						   )
						 : 0U;
	}

	StorageSlot
	StorageSummaryModel::refresh(ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID container, double nowMs) {
		StorageSlot summary{.fullness = storageFullness(world, container)};
		if (const auto* inventory = world.getComponent<ecs::Inventory>(container); inventory != nullptr) {
			summary.current = heldIn(registry, *inventory);
		}
		const auto* config = world.getComponent<ecs::StorageConfiguration>(container);
		if (config != nullptr && ecs::ownerOf(world, container) == ecs::kInvalidEntity) {
			summary.callingFor = wantedBy(world, registry, container, *config);
		}
		arrivals.refresh(world, container, !summary.callingFor.empty(), nowMs);
		for (StorageSlot::Wanted& item : summary.callingFor) {
			item.onTheWay = item.defName.empty() ? arrivals.ofCategory(registry, item.category) : arrivals.ofItem(registry, item.defName);
		}
		return summary;
	}

} // namespace world_sim::adapters
