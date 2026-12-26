#include "CraftingAdapter.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/Ownership.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorkServices.h>
#include <ecs/components/Colonist.h>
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
	ObtainableMaterials materials{
		.obtainable = std::move(harvest.cuttable),
		.staged = {},
		.missingTool = std::move(harvest.missingTool),
		.station = station,
		.choices = ecs::CraftMaterials(world),
		.world = &world,
	};
	materials.obtainable.merge(ecs::collectColonyStock(world, registry, ecs::collectKnownGone(world)));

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
		return stored.item == itemId && stored.storageContainer != destinationContainer &&
			   ecs::mayPull(world, registry, stored.storageContainer, stored.priority, destinationContainer, rank, itemId);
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

std::string inputLabel(const assets::RecipeInput& input, uint32_t onlyMaterial) {
	const auto& registry = assets::AssetRegistry::Get();
	return onlyMaterial != 0 && input.itemOf(onlyMaterial) != 0 ? registry.labelOf(registry.getDefName(input.itemOf(onlyMaterial)))
																: assets::RecipeRegistry::labelOf(input);
}

std::optional<UnobtainableItem>
unobtainable(ObtainableMaterials& materials, const assets::RecipeDef& recipe, const assets::RecipeInput& input, uint32_t onlyMaterial) {
	const auto&			  registry = assets::AssetRegistry::Get();
	const std::string	  label = inputLabel(input, onlyMaterial);
	const auto			  whose = [&](const std::string& tool) -> std::string {
		if (tool.empty() || materials.world == nullptr) {
			return {};
		}
		return toolOwnedOnce(*materials.world, materials.toolOwned, tool);
	};
	if (const uint32_t item = input.itemOf(onlyMaterial); item != 0) {
		const std::string& name = registry.getDefName(item);
		if (isMaterialObtainable(materials, name, input.count)) {
			return std::nullopt;
		}
		const std::string& tool = missingToolFor(materials, name);
		return UnobtainableItem{.label = label, .missingTool = tool, .tooFewOfOne = {}, .toolOwned = whose(tool)};
	}
	if (std::ranges::any_of(input.items, [&](uint32_t item) { return materials.choices.enough(materials.station, recipe, item); })) {
		return std::nullopt;
	}
	UnobtainableItem missing{.label = label, .missingTool = {}, .tooFewOfOne = {}};
	for (const uint32_t item : input.items) {
		if (isMaterialObtainable(materials, registry.getDefName(item), 1)) {
			missing.missingTool.clear();
			missing.tooFewOfOne = input.group;
			break;
		}
		if (missing.missingTool.empty()) {
			missing.missingTool = missingToolFor(materials, registry.getDefName(item));
		}
	}
	missing.toolOwned = whose(missing.missingTool);
	return missing;
}

std::vector<UnobtainableItem>
unobtainableInputs(ObtainableMaterials& materials, const assets::RecipeDef& recipe, uint32_t onlyMaterial) {
	std::vector<UnobtainableItem> missing;
	for (const auto& input : recipe.inputs) {
		if (auto item = unobtainable(materials, recipe, input, onlyMaterial)) {
			missing.push_back(std::move(*item));
		}
	}
	return missing;
}

std::string blockedReason(const std::vector<UnobtainableItem>& missing) {
	if (missing.empty()) {
		return {};
	}
	if (std::ranges::any_of(missing, [](const UnobtainableItem& input) { return input.missingTool.empty() && input.tooFewOfOne.empty(); })) {
		return "no materials found nearby";
	}
	const auto tooFew = std::ranges::find_if(missing, [](const UnobtainableItem& input) { return !input.tooFewOfOne.empty(); });
	if (tooFew != missing.end()) {
		return tooFewOfOneText(tooFew->tooFewOfOne);
	}
	// All that is left are tool waits: each owner's clause once, then the bare words for a tool that isn't somebody's.
	std::string waits;
	bool		unowned = false;
	for (const UnobtainableItem& input : missing) {
		if (input.toolOwned.empty()) {
			unowned = true;
		} else if (waits.find(input.toolOwned) == std::string::npos) {
			waits += (waits.empty() ? "" : ", ") + input.toolOwned;
		}
	}
	if (unowned) {
		waits += waits.empty() ? "needs a tool" : ", needs a tool";
	}
	return waits;
}

std::string tooFewOfOneText(const std::string& group) {
	std::string words = group;
	std::ranges::replace_if(words, [](char letter) { return letter == '-' || letter == '_'; }, ' ');
	return "not enough of one " + words;
}

std::string missingToolText(const UnobtainableItem& item) {
	return item.label + ": " + (item.toolOwned.empty() ? item.missingTool : item.toolOwned);
}

std::string ownedText(const ecs::World& world, const std::string& label, const std::vector<ecs::EntityID>& owners) {
	const auto* colonist = world.getComponent<ecs::Colonist>(owners.front());
	const bool	oneOwner = colonist != nullptr && std::ranges::all_of(owners, [&](ecs::EntityID owner) { return owner == owners.front(); });
	return (owners.size() == 1 ? "the only " : "every ") + label + " is " + (oneOwner ? colonist->name : "somebody") + "'s";
}

std::string toolOwnedText(ecs::World& world, const assets::AssetRegistry& registry, const std::string& toolType) {
	// Only a definition with an item somewhere can have an owner to name.
	std::unordered_set<uint32_t> tools;
	std::unordered_set<uint32_t> sharedOnSomebody;
	ecs::forEachPlacedStack(world, [&](const ecs::PlacedStack& stack) {
		const uint32_t item = registry.getDefNameId(stack.defName);
		if (registry.getToolType(item) != toolType) {
			return;
		}
		tools.insert(item);
		if (world.hasComponent<ecs::ColonyMember>(stack.holder) && ecs::ownerOf(world, stack.uniqueItem) == ecs::kInvalidEntity) {
			sharedOnSomebody.insert(item);
		}
	});

	std::vector<ecs::EntityID> owners;
	std::vector<uint32_t>		   unowned; // none known, or one of them shared
	for (const uint32_t item : tools) {
		const std::vector<ecs::EntityID> ofItem = ecs::ownersOfEveryKnown(world, registry, item);
		if (ofItem.empty()) {
			unowned.push_back(item);
		}
		owners.insert(owners.end(), ofItem.begin(), ofItem.end());
	}
	if (owners.empty()) {
		return {};
	}
	// A shared tool of another definition makes "every Axe" untrue.
	if (!unowned.empty()) {
		const std::unordered_set<uint32_t> stock = ecs::collectColonyStock(world, registry, ecs::collectKnownGone(world));
		if (std::ranges::any_of(unowned, [&](uint32_t item) { return stock.contains(item) || sharedOnSomebody.contains(item); })) {
			return {};
		}
	}
	return ownedText(world, toolType, owners);
}

const std::string&
toolOwnedOnce(ecs::World& world, std::unordered_map<std::string, std::string>& answered, const std::string& toolType) {
	const auto [answer, added] = answered.try_emplace(toolType);
	if (added) {
		answer->second = toolOwnedText(world, assets::AssetRegistry::Get(), toolType);
	}
	return answer->second;
}

std::string orderLabel(const ecs::CraftingJob& job) {
	const auto&		  registry = assets::AssetRegistry::Get();
	const std::string label = assets::RecipeRegistry::Get().labelOf(job.recipeDefName);
	return job.onlyMaterial != 0 ? label + " in " + registry.labelOf(registry.getDefName(job.onlyMaterial)) : label;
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
			jobStream << orderLabel(*currentJob);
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
			ObtainableMaterials		 materials = collectObtainableMaterials(world, entityId);
			const auto				 missing = unobtainableInputs(materials, *recipe, currentJob->onlyMaterial);
			std::vector<std::string> unknown;
			std::vector<std::string> needingTool;
			for (const auto& input : missing) {
				if (!input.missingTool.empty()) {
					needingTool.push_back(missingToolText(input));
				} else if (input.tooFewOfOne.empty()) {
					unknown.push_back(input.label);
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
			itemStream << orderLabel(job) << " x" << job.remaining();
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
