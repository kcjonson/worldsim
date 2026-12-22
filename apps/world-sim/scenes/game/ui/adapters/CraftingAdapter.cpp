#include "CraftingAdapter.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/ColonyHarvest.h>

#include <algorithm>
#include <sstream>
#include <utility>

namespace world_sim {

namespace {

	void addSources(ObtainableMaterials& materials, const std::unordered_set<uint32_t>& sources) {
		materials.obtainable.insert(sources.begin(), sources.end());
		std::erase_if(materials.missingTool, [&](const auto& entry) { return materials.obtainable.contains(entry.first); });
	}

	bool holdsColonyStock(const ecs::World& world, ecs::EntityID holder) {
		return ecs::isColonyMember(world, holder) || world.hasComponent<ecs::StorageConfiguration>(holder) ||
			   world.hasComponent<ecs::WorkQueue>(holder);
	}

} // namespace

ObtainableMaterials collectMemorySources(ecs::World& world) {
	ecs::ColonyHarvest			 harvest = ecs::collectColonyHarvest(world, assets::AssetRegistry::Get());
	ObtainableMaterials			 materials{.obtainable = std::move(harvest.cuttable), .missingTool = std::move(harvest.missingTool)};
	std::unordered_set<uint32_t> loose;
	for (auto [colonist, memory, member] : ecs::colonyMemories(world)) {
		const auto carryables = memory.definitionsWith(assets::CapabilityType::Carryable);
		loose.insert(carryables.begin(), carryables.end());
	}
	addSources(materials, loose);
	return materials;
}

std::unordered_set<uint32_t> collectInventorySources(
	ecs::World& world, const std::function<bool(ecs::EntityID, const ecs::Inventory&)>& accept
) {
	auto&						 registry = assets::AssetRegistry::Get();
	std::unordered_set<uint32_t> obtainable;

	// Already-held stock: items in any inventory (storage or colonist backpack), plus items
	// actively held in hand (unless the hands carry a packaged entity, which is furniture in
	// transit, not a raw material). An inventory only contributes when `accept` admits it.
	for (auto [entity, inventory] : world.view<ecs::Inventory>()) {
		if (!accept(entity, inventory)) {
			continue;
		}
		for (const auto& stack : inventory.items) {
			if (stack.quantity == 0) {
				continue;
			}
			const uint32_t id = registry.getDefNameId(stack.defName);
			if (id != 0) {
				obtainable.insert(id);
			}
		}
		if (!inventory.carryingPackagedEntity.has_value()) {
			for (const ecs::ItemStack* hand : {inventory.getLeftHand(), inventory.getRightHand()}) {
				if (hand != nullptr && hand->quantity > 0) {
					const uint32_t id = registry.getDefNameId(hand->defName);
					if (id != 0) {
						obtainable.insert(id);
					}
				}
			}
		}
	}

	return obtainable;
}

ObtainableMaterials collectObtainableMaterials(ecs::World& world) {
	ObtainableMaterials materials = collectMemorySources(world);
	addSources(materials, collectInventorySources(world, [&](ecs::EntityID holder, const ecs::Inventory&) { return holdsColonyStock(world, holder); }));
	return materials;
}

bool isStorageSourceKnown(
	ecs::World& world, const ObtainableMaterials& memorySources, ecs::ColonyStorageKnowledge& storageKnowledge,
	ecs::EntityID destinationContainer, const std::string& itemDefName
) {
	auto&		   registry = assets::AssetRegistry::Get();
	const uint32_t itemId = registry.getDefNameId(itemDefName);
	if (itemId == 0) {
		return false;
	}

	// A loose pile or a yield a colonist can cut satisfies the pull straight from Memory.
	if (memorySources.obtainable.count(itemId) > 0) {
		return true;
	}

	// Otherwise the engine pull only sources from a STRICTLY-lower-priority storage container the colony KNOWS.
	// Mirror the pull's source gate exactly: same item, strict-< getPriorityFor on the
	// item's category, ColonyStorageKnowledge. getPriorityFor falls back to Low for an
	// unconfigured storage container, so an unknown-priority storage container holding the item is a valid lower source.
	const auto* itemDef = registry.getDefinition(itemDefName);
	if (itemDef == nullptr) {
		return false;
	}
	const assets::ItemCategory category = itemDef->category;

	const auto* destConfig = world.getComponent<ecs::StorageConfiguration>(destinationContainer);
	if (destConfig == nullptr) {
		return false;
	}
	const ecs::StoragePriority destPriority = destConfig->getPriorityFor(itemDefName, category);

	const auto known = collectInventorySources(
		world,
		[&](ecs::EntityID source, const ecs::Inventory& inv) {
			if (source == destinationContainer) {
				return false;
			}
			if (inv.getQuantity(itemDefName) == 0) {
				return false;
			}
			const auto* srcConfig = world.getComponent<ecs::StorageConfiguration>(source);
			if (srcConfig == nullptr) {
				return false;
			}
			const ecs::StoragePriority srcPriority = srcConfig->getPriorityFor(itemDefName, category);
			if (!(static_cast<uint8_t>(srcPriority) < static_cast<uint8_t>(destPriority))) {
				return false;
			}
			// Mirror the engine's drainable gate: a storage container pinned exactly at its configured
			// minimum has nothing to give, so it must not show as a valid source.
			if (inv.getQuantity(itemDefName) <= srcConfig->getMinAmountFor(itemDefName, category)) {
				return false;
			}
			return storageKnowledge.knows(world, registry, source);
		}
	);
	return known.count(itemId) > 0;
}

bool isMaterialObtainable(const ObtainableMaterials& materials, const std::string& itemDefName) {
	const uint32_t id = assets::AssetRegistry::Get().getDefNameId(itemDefName);
	return id != 0 && materials.obtainable.count(id) > 0;
}

const std::string& missingToolFor(const ObtainableMaterials& materials, const std::string& itemDefName) {
	static const std::string kNone;
	const auto				 found = materials.missingTool.find(assets::AssetRegistry::Get().getDefNameId(itemDefName));
	return found != materials.missingTool.end() ? found->second : kNone;
}

std::vector<UnobtainableItem> unobtainableInputs(const ObtainableMaterials& materials, const assets::RecipeDef& recipe) {
	std::vector<UnobtainableItem> missing;
	for (const auto& input : recipe.inputs) {
		if (!isMaterialObtainable(materials, input.defName)) {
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
			const auto				 missing = unobtainableInputs(collectObtainableMaterials(world), *recipe);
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
						.header = "No known source for",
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
