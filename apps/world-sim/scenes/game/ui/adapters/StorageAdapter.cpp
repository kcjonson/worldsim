#include "StorageAdapter.h"

#include <assets/AssetRegistry.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorkServices.h>
#include <ecs/World.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>

#include <algorithm>
#include <cstdint>
#include <map>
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

		/// The items `container` is called on to be brought, by name: those with a rule of their own. One that follows its
		/// category is left out, since the category's minimum is a total (WOR-1854) and no item's own.
		std::vector<StorageSlot::Wanted> wantedBy(
			const ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID container, const ecs::StorageConfiguration& config
		) {
			std::vector<StorageSlot::Wanted> wanted;
			for (const ecs::StorageRule& rule : config.rules) {
				const assets::AssetDefinition* definition = registry.getDefinition(rule.defName);
				if (definition == nullptr || !config.seeksItem(rule.defName, definition->category)) {
					continue;
				}
				const std::uint32_t missing = ecs::unitsBelowMinimum(world, registry, container, registry.getDefNameId(rule.defName));
				if (missing > 0) {
					const std::uint32_t minimum = config.getMinAmountFor(rule.defName, definition->category);
					wanted.push_back(
						{.defName = rule.defName, .label = registry.labelOf(rule.defName), .held = minimum - missing, .minimum = minimum}
					);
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
				item.onTheWay = claims.inFlight(root->id, registry.getDefNameId(item.defName), ecs::ClaimExclusion{});
			}
		}
		return summary;
	}

} // namespace world_sim::adapters
