#include "StorageAdapter.h"

#include <assets/AssetRegistry.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/StorageLevels.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorkRowStats.h>
#include <ecs/World.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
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

		/// The summary with nothing on its way.
		StorageSlot uncountedSummary(const ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID container) {
			StorageSlot summary{.fullness = storageFullness(world, container)};
			if (const auto* inventory = world.getComponent<ecs::Inventory>(container); inventory != nullptr) {
				summary.current = heldIn(registry, *inventory);
			}
			const auto* config = world.getComponent<ecs::StorageConfiguration>(container);
			if (config != nullptr && ecs::ownerOf(world, container) == ecs::kInvalidEntity) {
				summary.callingFor = wantedBy(world, registry, container, *config);
			}
			return summary;
		}
	} // namespace

	StorageSlot
	StorageSummaryModel::refresh(ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID container, double nowMs) {
		StorageSlot now = uncountedSummary(world, registry, container);
		if (container == counted && now == uncounted && nowMs - countedAtMs < kCountIntervalMs) {
			return summary;
		}
		counted = container;
		countedAtMs = nowMs;
		uncounted = std::move(now);
		summary = uncounted;
		// One just installed still has its placement goal, and nothing is on its way to it yet.
		const ecs::GoalTask* root = ecs::GoalTaskRegistry::Get().getGoalByDestination(container);
		if (!summary.callingFor.empty() && root != nullptr && root->owner == ecs::GoalOwner::StorageGoalSystem) {
			claims.rebuild(world);
			for (StorageSlot::Wanted& item : summary.callingFor) {
				if (item.defName.empty()) {
					const ecs::StorageLevel level{.category = item.category, .categoryMinimum = item.minimum};
					item.onTheWay = ecs::arrivingAt(claims, registry, level, root->id, 0, ecs::ClaimExclusion{}).ofCategory;
				} else {
					item.onTheWay = claims.inFlight(root->id, registry.getDefNameId(item.defName), ecs::ClaimExclusion{});
				}
			}
		}
		return summary;
	}

} // namespace world_sim::adapters
