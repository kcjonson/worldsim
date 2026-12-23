#include "CraftingAdapter.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/Ownership.h>
#include <ecs/WorkServices.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Task.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/ChainClaims.h>
#include <ecs/systems/ColonyHarvest.h>
#include <ecs/systems/ColonyStock.h>

#include <algorithm>
#include <sstream>
#include <utility>

namespace world_sim {

ObtainableMaterials collectObtainableMaterials(ecs::World& world, ecs::EntityID station) {
	const auto&			registry = assets::AssetRegistry::Get();
	ecs::ColonyHarvest	harvest = ecs::collectColonyHarvest(world, registry);
	ObtainableMaterials materials{.obtainable = std::move(harvest.cuttable), .staged = {}, .missingTool = std::move(harvest.missingTool)};
	materials.obtainable.merge(ecs::collectColonyStock(world, registry));

	const auto*	   craft = ecs::GoalTaskRegistry::Get().getGoalByDestination(station);
	const uint64_t root = craft != nullptr ? craft->id : 0U;
	for (auto [colonist, member, task, inventory] : world.view<ecs::ColonyMember, ecs::Task, ecs::Inventory>()) {
		const auto note = [&](const ecs::ItemStack& stack) {
			const uint32_t item = registry.getDefNameId(stack.defName);
			const uint32_t held = ecs::sharedQuantity(world, inventory, stack.defName);
			const uint32_t boundElsewhere = ecs::cargoClaimed(task, item) - ecs::claimedCargo(task, root, item);
			const uint32_t left = held > boundElsewhere ? held - boundElsewhere : 0U;
			if (item != 0 && ecs::cargoToward(task, root, item, left, ecs::carriedAsOwn(registry.getDefinitionById(item))) > 0) {
				materials.obtainable.insert(item);
			}
		};
		for (const auto& stack : inventory.items) {
			note(stack);
		}
		// Hands on a packaged thing hold furniture on its way, not a material.
		if (!inventory.carryingPackagedEntity.has_value()) {
			for (const ecs::ItemStack* hand : {inventory.getLeftHand(), inventory.getRightHand()}) {
				if (hand != nullptr) {
					note(*hand);
				}
			}
		}
	}
	if (const auto* store = world.getComponent<ecs::Inventory>(station); store != nullptr) {
		for (const auto& stack : store->items) {
			if (ecs::mayTake(world, ecs::kInvalidEntity, stack.uniqueItem)) {
				materials.staged[registry.getDefNameId(stack.defName)] += stack.quantity;
			}
		}
	}
	std::erase_if(materials.missingTool, [&](const auto& entry) { return materials.obtainable.contains(entry.first); });
	return materials;
}

bool isHaulSourceKnown(
	const ecs::World& world, const std::unordered_set<uint32_t>& looseSources, std::span<const queries::KnownStorageContainer> stores,
	ecs::EntityID destinationContainer, const std::string& itemDefName
) {
	const auto&	   registry = assets::AssetRegistry::Get();
	const uint32_t itemId = registry.getDefNameId(itemDefName);
	const auto*	   itemDef = registry.getDefinition(itemDefName);
	const auto*	   destination = world.getComponent<ecs::StorageConfiguration>(destinationContainer);
	if (itemId == 0) {
		return false;
	}
	if (looseSources.contains(itemId)) {
		return true;
	}
	if (itemDef == nullptr || destination == nullptr) {
		return false;
	}
	const bool	  refills = ecs::unitsBelowMinimum(world, registry, destinationContainer, itemId) > 0;
	const uint8_t rank = ecs::destinationRank(destination->getPriorityFor(itemDefName, itemDef->category), refills);
	return std::ranges::any_of(stores, [&](const queries::KnownStorageContainer& stored) {
		return stored.item == itemId && stored.storageContainer != destinationContainer && stored.priority < rank;
	});
}

bool isMaterialObtainable(const ObtainableMaterials& materials, const std::string& itemDefName, uint32_t count) {
	const uint32_t id = assets::AssetRegistry::Get().getDefNameId(itemDefName);
	if (id == 0) {
		return false;
	}
	const auto staged = materials.staged.find(id);
	return materials.obtainable.contains(id) || (staged != materials.staged.end() && staged->second >= count);
}

const std::string& missingToolFor(const ObtainableMaterials& materials, const std::string& itemDefName) {
	static const std::string kNone;
	const auto				 found = materials.missingTool.find(assets::AssetRegistry::Get().getDefNameId(itemDefName));
	return found != materials.missingTool.end() ? found->second : kNone;
}

std::vector<UnobtainableItem> unobtainableInputs(const ObtainableMaterials& materials, const assets::RecipeDef& recipe) {
	std::vector<UnobtainableItem> missing;
	for (const auto& input : recipe.inputs) {
		if (!isMaterialObtainable(materials, input.defName, input.count)) {
			missing.push_back({.defName = input.defName, .missingTool = missingToolFor(materials, input.defName)});
		}
	}
	return missing;
}

std::string blockedReason(const std::vector<UnobtainableItem>& missing) {
	if (missing.empty()) {
		return {};
	}
	const bool unknownSource = std::any_of(missing.begin(), missing.end(), [](const UnobtainableItem& input) {
		return input.missingTool.empty();
	});
	return unknownSource ? "no materials found nearby" : "needs a tool";
}

std::string missingToolText(const UnobtainableItem& item) {
	return assets::AssetRegistry::Get().labelOf(item.defName) + ": " + item.missingTool;
}

PanelContent adaptCraftingStatus(ecs::World& world, ecs::EntityID entityId, const std::string& stationDefName) {
	PanelContent content;
	content.title = assets::AssetRegistry::Get().labelOf(stationDefName);

	// Get work queue
	const auto* workQueue = world.getComponent<ecs::WorkQueue>(entityId);
	if (workQueue == nullptr) {
		content.slots.push_back(
			TextSlot{
				.label = "Status",
				.value = "No work queue",
			}
		);
		return content;
	}

	// Show status based on queue state
	if (!workQueue->hasPendingWork()) {
		content.slots.push_back(
			TextSlot{
				.label = "Status",
				.value = "Idle",
			}
		);
	} else {
		// Show current job
		const auto* currentJob = workQueue->getNextJob();
		if (currentJob != nullptr) {
			// Show what's being crafted
			std::ostringstream jobStream;
			jobStream << assets::RecipeRegistry::Get().labelOf(currentJob->recipeDefName);
			const auto* recipe			 = assets::RecipeRegistry::Get().getRecipe(currentJob->recipeDefName);
			const float recipeWorkAmount = recipe != nullptr ? recipe->workAmount : 0.0F;
			jobStream << " (" << currentJob->completed << "/" << currentJob->quantity << ")";
			content.slots.push_back(
				TextSlot{
					.label = "Crafting",
					.value = jobStream.str(),
				}
			);

			// Show progress bar for current item
			content.slots.push_back(
				ProgressBarSlot{
					.label = "Progress",
					.value = currentJob->progress(recipeWorkAmount),
				}
			);
		}

		// Show total pending if more than current job
		uint32_t totalPending = workQueue->totalPending();
		if (totalPending > 1 || (currentJob != nullptr && workQueue->jobs.size() > 1)) {
			std::ostringstream queueStream;
			queueStream << totalPending << " items in queue";
			content.slots.push_back(
				TextSlot{
					.label = "Queue",
					.value = queueStream.str(),
				}
			);
		}
	}

	// Warn when the current job can't be worked because its materials have no known source, or
	// only sources that need a tool no colonist holds. Without this the order silently sits at
	// 0/N while colonists wander, since they only act on materials they've discovered and can cut.
	if (const auto* currentJob = workQueue->getNextJob(); currentJob != nullptr) {
		const auto* recipe = assets::RecipeRegistry::Get().getRecipe(currentJob->recipeDefName);
		if (recipe != nullptr) {
			const auto				 missing = unobtainableInputs(collectObtainableMaterials(world, entityId), *recipe);
			std::vector<std::string> unknown;
			std::vector<std::string> needingTool;
			for (const auto& input : missing) {
				if (input.missingTool.empty()) {
					unknown.push_back(assets::AssetRegistry::Get().labelOf(input.defName));
				} else {
					needingTool.push_back(missingToolText(input));
				}
			}
			if (!missing.empty()) {
				content.slots.push_back(
					TextSlot{
						.label = "Blocked",
						.value = blockedReason(missing),
					}
				);
			}
			if (!unknown.empty()) {
				content.slots.push_back(
					TextListSlot{
						.header = kUnknownSourceHeading,
						.items = std::move(unknown),
					}
				);
			}
			if (!needingTool.empty()) {
				content.slots.push_back(
					TextListSlot{
						.header = kMissingToolHeading,
						.items = std::move(needingTool),
					}
				);
			}
		}
	}

	// Show all queued jobs as a list
	if (!workQueue->jobs.empty()) {
		std::vector<std::string> jobStrings;
		jobStrings.reserve(workQueue->jobs.size());
		for (const auto& job : workQueue->jobs) {
			std::ostringstream itemStream;
			itemStream << assets::RecipeRegistry::Get().labelOf(job.recipeDefName) << " x" << job.remaining();
			if (job.completed > 0) {
				itemStream << " (" << job.completed << " done)";
			}
			jobStrings.push_back(itemStream.str());
		}

		content.slots.push_back(
			TextListSlot{
				.header = "Work Orders",
				.items = std::move(jobStrings),
			}
		);
	}

	return content;
}

} // namespace world_sim
