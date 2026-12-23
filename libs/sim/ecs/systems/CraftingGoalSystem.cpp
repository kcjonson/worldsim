#include "CraftingGoalSystem.h"

#include "ColonySupply.h"
#include "CraftMaterials.h"
#include "PlacedItemSystem.h"

#include "../GoalTaskRegistry.h"
#include "../Ownership.h"
#include "../StoreOrDrop.h"
#include "../World.h"
#include "../WorkingStation.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace ecs {

	void CraftingGoalSystem::chooseMaterial(
		EntityID station, uint64_t craftGoalId, CraftingJob& job, const assets::RecipeDef& recipe, CraftMaterials& materials
	) {
		job.openMaterials.clear();
		const assets::RecipeInput* choice = recipe.choice();
		if (choice == nullptr || job.onlyMaterial != 0) {
			return;
		}
		const auto* store = world->getComponent<Inventory>(station);
		// What a line naming the item takes is no part of the choice.
		const auto holds = [&](uint32_t item) {
			return store != nullptr && sharedQuantity(*world, *store, assets::AssetRegistry::Get().getDefName(item)) > recipe.countOf(item, 0);
		};
		if (const uint32_t settled = job.settledMaterial; settled != 0) {
			const bool begun = job.workDone > 0.0F || holds(settled) || materials.claims().inFlight(craftGoalId, settled, ClaimExclusion{}) > 0;
			if (begun && materials.enough(station, recipe, settled)) {
				return;
			}
			job.unsettle();
		}
		std::ranges::copy_if(choice->items, std::back_inserter(job.openMaterials), [&](uint32_t item) {
			return materials.enough(station, recipe, item);
		});
		if (const auto held = std::ranges::find_if(job.openMaterials, holds); held != job.openMaterials.end()) {
			settleMaterial(*world, station, *held);
		}
	}

	void CraftingGoalSystem::putOut(
		EntityID station, world::WorldPoint position, const assets::RecipeDef* recipe, uint32_t material, const ClaimIndex& claims
	) {
		auto* store = world->getComponent<Inventory>(station);
		if (!onDropResource || store == nullptr || store->items.empty()) {
			return;
		}
		const auto&						registry = assets::AssetRegistry::Get();
		const ItemsClaimed				claimed{.index = &claims, .self = {}};
		std::vector<EntityID>			owned;
		std::map<std::string, uint32_t> surplus;
		for (const ItemStack& stack : store->items) {
			if (!mayTake(*world, kInvalidEntity, stack.uniqueItem)) {
				if (!claimed.holderOf(stack.uniqueItem).has_value()) {
					owned.push_back(stack.uniqueItem);
				}
				continue;
			}
			const uint32_t wanted = recipe != nullptr ? recipe->countOf(registry.getDefNameId(stack.defName), material) : 0U;
			const uint32_t held = sharedQuantity(*world, *store, stack.defName, claimed);
			if (held > wanted) {
				surplus[stack.defName] = held - wanted;
			}
		}
		for (const EntityID item : owned) {
			storeOrDrop(*world, takeItem(*store, item), position, onDropResource);
		}
		for (const auto& [item, quantity] : surplus) {
			storeOrDrop(*world, removeShared(*world, *store, item, quantity, claimed), position, onDropResource);
		}
	}

	void CraftingGoalSystem::update(float /*deltaTime*/) {
		if (world == nullptr) {
			return;
		}

		// Throttle: only update every N frames
		frameCounter++;
		if (frameCounter < updateFrameInterval) {
			return;
		}
		frameCounter = 0;

		auto& goalRegistry = GoalTaskRegistry::Get();
		auto& recipeRegistry = assets::RecipeRegistry::Get();

		// Track existing Craft goals to detect removed stations
		std::unordered_set<EntityID> stationsWithGoals;
		for (const auto* goal : goalRegistry.getGoalsByOwner(GoalOwner::CraftingGoalSystem)) {
			if (goal->type == GoalType::Craft) {
				stationsWithGoals.insert(goal->destinationEntity);
			}
		}

		activeGoalCount = 0;

		ColonySupply   supply(*world);
		CraftMaterials materials(*world);

		for (auto [entity, workQueue, location] : world->view<WorkQueue, Location>()) {
			const world::WorldPoint position = location.point;
			if (!isWorkingStation(*world, entity)) {
				continue;
			}
			CraftingJob* nextJob = workQueue.getNextJob();
			const auto*	 recipe = nextJob != nullptr ? recipeRegistry.getRecipe(nextJob->recipeDefName) : nullptr;
			if (recipe == nullptr) {
				// No pending work, or an invalid recipe: no goal and no children.
				if (const auto* existingGoal = goalRegistry.getGoalByDestination(entity)) {
					goalRegistry.removeGoalWithChildren(existingGoal->id);
				}
				stationsWithGoals.erase(entity);
				putOut(entity, position, nullptr, 0, materials.claims());
				continue;
			}

			uint64_t craftId = 0;
			if (const auto* existingGoal = goalRegistry.getGoalByDestination(entity)) {
				craftId = existingGoal->id;
			} else {
				GoalTask craftGoal;
				craftGoal.type = GoalType::Craft;
				craftGoal.owner = GoalOwner::CraftingGoalSystem;
				craftGoal.destinationEntity = entity;
				craftGoal.destinationPosition = position;
				craftGoal.status = GoalStatus::Blocked;
				craftId = goalRegistry.createGoal(std::move(craftGoal));
			}

			// Every input the station store still lacks is asked for, so the goals of a job gone by close with it. A
			// station with nowhere to stand (rotatable-placed-items 12) has its craft NowhereToStand, as its supply is, in
			// place of what its own state says, so nothing for it is offered; its bills stay on its WorkQueue, and the next
			// poll after room returns writes its own state again.
			chooseMaterial(entity, craftId, *nextJob, *recipe, materials);
			putOut(entity, position, recipe, nextJob->material(), materials.claims());
			std::vector<uint32_t> inputs = nextJob->openMaterials;
			for (const assets::RecipeItem& input : recipe->itemsFor(nextJob->material())) {
				if (std::ranges::find(inputs, input.item) == inputs.end()) {
					inputs.push_back(input.item);
				}
			}
			// A unit with a choice waits, and nothing is brought, until there is enough of one material to finish it.
			const bool waitsForEnough = !recipe->isSettledBy(nextJob->material()) && nextJob->openMaterials.empty();
			const auto anyOf = waitsForEnough && recipe->choice() != nullptr ? std::span<const uint32_t>(recipe->choice()->items) : std::span<const uint32_t>{};
			const bool		 allStaged = supply.keepGoals(craftId, inputs, anyOf);
			const GoalStatus craftStatus = nowhereToStand(*world, entity) ? GoalStatus::NowhereToStand
										   : allStaged					  ? GoalStatus::Available
																		  : GoalStatus::Blocked;
			goalRegistry.updateGoal(craftId, [craftStatus](GoalTask& goal) { goal.status = craftStatus; });
			stationsWithGoals.erase(entity);
			activeGoalCount++;
		}

		// Remove goals for stations that no longer exist, have no WorkQueue, or are in a crate
		for (EntityID oldStation : stationsWithGoals) {
			if (const auto* existingGoal = goalRegistry.getGoalByDestination(oldStation)) {
				goalRegistry.removeGoalWithChildren(existingGoal->id);
			}
		}
	}

} // namespace ecs
