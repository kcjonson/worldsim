#include "CraftingGoalSystem.h"

#include "ColonySupply.h"
#include "CraftMaterials.h"
#include "GoalSystemHelpers.h"
#include "PlacedItemSystem.h"
#include "TimeSystem.h"

#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../Ownership.h"
#include "../PlaceKey.h"
#include "../StoreOrDrop.h"
#include "../World.h"
#include "../WorkingStation.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/ResourceStack.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecs {

	namespace {
		/// How far from a station what it puts out may land, a crowded floor included.
		constexpr float kLandsWithinMeters = 10.0F;
		/// How long a station waits for somebody to come upon goods, before what it holds is of more use on the ground too.
		constexpr double kWaitsForUnseenSeconds = kSimulationSecondsPerGameDay;

		[[nodiscard]] double secondsNow(const World& world) {
			const auto* time = world.tryGetSystem<TimeSystem>();
			return time != nullptr ? time->simulationSeconds() : 0.0;
		}
	} // namespace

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
		const auto willDo = [&](uint32_t item) { return materials.enough(station, recipe, item); };
		if (const uint32_t settled = job.settledMaterial; settled != 0) {
			const bool begun = job.workDone > 0.0F || holds(settled) || materials.claims().inFlight(craftGoalId, settled, ClaimExclusion{}) > 0;
			if (begun && materials.enough(station, recipe, settled)) {
				return;
			}
			// Whether there is a way changes with the ground, so letting go for that alone would carry the same goods in and out.
			if (begun && std::ranges::none_of(choice->items, willDo) && materials.enoughOnceReached(station, recipe, settled)) {
				return;
			}
			job.unsettle();
		}
		std::ranges::copy_if(choice->items, std::back_inserter(job.openMaterials), willDo);
		if (const auto held = std::ranges::find_if(job.openMaterials, holds); held != job.openMaterials.end()) {
			settleMaterial(*world, station, *held);
		}
	}

	void CraftingGoalSystem::putOut(
		EntityID station, world::WorldPoint position, const assets::RecipeDef* recipe, uint32_t material, CraftMaterials& materials
	) {
		auto* store = world->getComponent<Inventory>(station);
		if (!onDropResource || store == nullptr || store->items.empty()) {
			return;
		}
		const auto&						registry = assets::AssetRegistry::Get();
		const ItemsClaimed				claimed{.index = &materials.claims(), .self = {}};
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
			const uint32_t itemId = registry.getDefNameId(item);
			materials.puttingOut(itemId, quantity);
			const uint32_t stored = storeOrDrop(*world, removeShared(*world, *store, item, quantity, claimed), position, onDropResource);
			if (quantity > stored) {
				unseen.push_back({.item = itemId, .quantity = quantity - stored, .at = position, .since = secondsNow(*world)});
			}
		}
	}

	void CraftingGoalSystem::checkUnseenGoods() {
		if (unseen.empty()) {
			return;
		}
		const auto& registry = assets::AssetRegistry::Get();
		const auto	known = [this](PlaceKey pile) {
			 for (auto [colonist, memory, member] : colonyMemories(*world)) {
				 if (memory.getWorldEntity(pile) != nullptr) {
					 return true;
				 }
			 }
			 return false;
		};
		std::unordered_map<EntityID, uint32_t> counted; // a pile two stations' goods may lie in counts once
		for (UnseenGoods& goods : unseen) {
			uint32_t lying = 0;
			for (auto [pile, stack, appearance, location] : world->view<ResourceStack, Appearance, Location>()) {
				const uint32_t left = stack.quantity - std::min(stack.quantity, counted[pile]);
				if (left == 0 || registry.getDefNameId(appearance.defName) != goods.item || !mayTake(*world, kInvalidEntity, stack.uniqueItem) ||
					metersApart(location.point, goods.at) > kLandsWithinMeters || known(placeKey(location.point, goods.item))) {
					continue;
				}
				const uint32_t taken = std::min(left, goods.quantity - lying);
				counted[pile] += taken;
				lying += taken;
			}
			goods.quantity = lying;
		}
		const double now = secondsNow(*world);
		std::erase_if(unseen, [now](const UnseenGoods& goods) { return goods.quantity == 0 || now - goods.since > kWaitsForUnseenSeconds; });
	}

	void CraftingGoalSystem::update(float /*deltaTime*/) {
		if (world == nullptr) {
			return;
		}

		// Throttle: only update every N frames
		frameCounter++;
		if (frameCounter < updateFrameInterval) {
			if (!craftedStations.empty()) {
				ColonySupply   supply(*world);
				CraftMaterials materials(*world);
				for (const EntityID station : craftedStations) {
					keepStationGoals(station, supply, materials);
				}
				craftedStations.clear();
			}
			return;
		}
		frameCounter = 0;
		craftedStations.clear();
		checkUnseenGoods();

		auto& goalRegistry = GoalTaskRegistry::Get();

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

		for ([[maybe_unused]] auto [station, workQueue, location] : world->view<WorkQueue, Location>()) {
			if (isWorkingStation(*world, station)) {
				activeGoalCount += keepStationGoals(station, supply, materials) ? 1U : 0U;
				stationsWithGoals.erase(station);
			}
		}

		// Remove goals for stations that no longer exist, have no WorkQueue, are in a crate, or are ordered taken apart. A
		// placing or deconstruct goal that has the station's slot is another system's.
		for (EntityID oldStation : stationsWithGoals) {
			const auto* existingGoal = goalRegistry.getGoalByDestination(oldStation);
			if (existingGoal != nullptr && existingGoal->owner == GoalOwner::CraftingGoalSystem) {
				goalRegistry.removeGoalWithChildren(existingGoal->id);
			}
		}
	}

	bool CraftingGoalSystem::keepStationGoals(EntityID station, ColonySupply& supply, CraftMaterials& materials) {
		// One gone, crated, or ordered taken apart since its craft ended is the poll's to clear up.
		auto*		queue = world->isAlive(station) && isWorkingStation(*world, station) ? world->getComponent<WorkQueue>(station) : nullptr;
		const auto* location = queue != nullptr ? world->getComponent<Location>(station) : nullptr;
		if (location == nullptr) {
			return false;
		}
		const world::WorldPoint position = location->point;
		auto&					goalRegistry = GoalTaskRegistry::Get();
		const auto*				existingGoal = goalRegistry.getGoalByDestination(station);
		// The placement goal of a station just installed stays until BuildGoalSystem retires it.
		if (existingGoal != nullptr && existingGoal->owner != GoalOwner::CraftingGoalSystem) {
			return false;
		}
		CraftingJob*			nextJob = queue->getNextJob();
		const auto*				recipe = nextJob != nullptr ? assets::RecipeRegistry::Get().getRecipe(nextJob->recipeDefName) : nullptr;
		if (recipe == nullptr) {
			// No pending work, or an invalid recipe: no goal and no children.
			if (existingGoal != nullptr) {
				goalRegistry.removeGoalWithChildren(existingGoal->id);
			}
			putOut(station, position, nullptr, 0, materials);
			return false;
		}

		uint64_t craftId = 0;
		if (existingGoal != nullptr) {
			craftId = existingGoal->id;
		} else {
			GoalTask craftGoal;
			craftGoal.type = GoalType::Craft;
			craftGoal.owner = GoalOwner::CraftingGoalSystem;
			craftGoal.destinationEntity = station;
			craftGoal.destinationPosition = position;
			craftGoal.status = GoalStatus::Blocked;
			craftId = goalRegistry.createGoal(std::move(craftGoal));
		}

		// Every input the station store still lacks is asked for, so the goals of a job gone by close with it. A
		// station with nowhere to stand (rotatable-placed-items 12) has its craft NowhereToStand, as its supply is, in
		// place of what its own state says, so nothing for it is offered; its bills stay on its WorkQueue, and the next
		// poll after room returns writes its own state again.
		chooseMaterial(station, craftId, *nextJob, *recipe, materials);
		putOut(station, position, recipe, nextJob->material(), materials);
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
		const GoalStatus craftStatus = nowhereToStand(*world, station) ? GoalStatus::NowhereToStand
									   : allStaged					   ? GoalStatus::Available
																	   : GoalStatus::Blocked;
		goalRegistry.updateGoal(craftId, [craftStatus](GoalTask& goal) { goal.status = craftStatus; });
		return true;
	}

} // namespace ecs
