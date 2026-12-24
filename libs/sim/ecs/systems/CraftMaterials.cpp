#include "CraftMaterials.h"

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainClaims.h"
#include "ColonyStock.h"
#include "GoalSystemHelpers.h"
#include "PlacedItemSystem.h"

#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../LoosePileIndex.h"
#include "../Ownership.h"
#include "../PlaceKey.h"
#include "../WorkingStation.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/ResourceStack.h"
#include "../components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecs {

	namespace {
		/// Units of `item` a unit made of `material` still lacks in `station`'s store.
		[[nodiscard]] uint32_t lackingAt(const World& world, EntityID station, const assets::RecipeDef& recipe, uint32_t item, uint32_t material) {
			const uint32_t wanted = recipe.countOf(item, material);
			const auto*	   store = world.getComponent<Inventory>(station);
			const uint32_t held =
				wanted > 0 && store != nullptr ? sharedQuantity(world, *store, assets::AssetRegistry::Get().getDefName(item)) : 0U;
			return wanted > held ? wanted - held : 0U;
		}
	} // namespace

	CraftMaterials::CraftMaterials(World& ecsWorld)
		: world(ecsWorld) {
		claimIndex.rebuild(world);
	}

	bool CraftMaterials::enough(EntityID station, const assets::RecipeDef& recipe, uint32_t item) {
		const uint32_t lacking = lackingAt(world, station, recipe, item, item);
		if (lacking == 0) {
			return true;
		}
		if (!harvest.has_value()) {
			harvest = collectColonyHarvest(world, assets::AssetRegistry::Get());
		}
		return harvest->cuttable.contains(item) || units(item).reached >= lacking + promisedElsewhere(station, item);
	}

	bool CraftMaterials::enoughOnceReached(EntityID station, const assets::RecipeDef& recipe, uint32_t item) {
		const Units& all = units(item);
		return all.reached + all.outOfReach >= lackingAt(world, station, recipe, item, item) + promisedElsewhere(station, item);
	}

	const CraftMaterials::Units& CraftMaterials::units(uint32_t item) {
		const auto [found, first] = unitsOf.try_emplace(item);
		Units& total = found->second;
		if (!first) {
			return total;
		}
		const auto&		   registry = assets::AssetRegistry::Get();
		const std::string& name = registry.getDefName(item);
		const ItemsClaimed claimedById{.index = &claimIndex, .self = {}};

		const auto*								decisions = world.tryGetSystem<AIDecisionSystem>();
		std::vector<AIDecisionSystem::Fetcher> fetchers;
		if (decisions != nullptr) {
			decisions->listFetchers(item, fetchers);
		}
		const auto count = [&](uint32_t quantity, const PlaceKey& key, world::WorldPoint at, bool stored) {
			// With nobody let carry it, the ground isn't what keeps it from the station.
			const bool canFetch = decisions == nullptr || fetchers.empty() || decisions->someoneCanFetch(fetchers, key, at, stored);
			(canFetch ? total.reached : total.outOfReach) += quantity;
		};

		std::unordered_set<PlaceKey> piles;
		if (const auto* actions = world.tryGetSystem<ActionSystem>()) {
			for (auto [colonist, memory, member] : colonyMemories(world)) {
				for (const PlaceKey key : memory.worldEntitiesOfDef(item)) {
					if (!piles.insert(key).second) {
						continue;
					}
					const world::WorldPoint at = memory.getWorldEntity(key)->position;
					const EntityID			pile = actions->loosePiles().find(world, item, at, kInvalidEntity, claimedById);
					if (pile != kInvalidEntity) {
						count(world.getComponent<ResourceStack>(pile)->quantity, key, at, false);
					}
				}
			}
		}

		if (!stores.has_value()) {
			stores = collectReachableStores(world, registry);
		}
		for (const queries::KnownStorageContainer& stored : *stores) {
			if (stored.item == item) {
				count(
					sharedQuantity(world, *world.getComponent<Inventory>(stored.storageContainer), name, claimedById), stored.key, stored.position, true
				);
			}
		}

		if (!carriedAsOwn(registry.getDefinitionById(item))) {
			for (auto [colonist, inventory, member] : world.view<Inventory, ColonyMember>()) {
				const std::optional<Inventory> dressed = withLaidByPacks(world, colonist, inventory);
				total.reached += sharedQuantity(world, dressed.has_value() ? *dressed : inventory, name, claimedById);
			}
		}
		return total;
	}

	uint32_t CraftMaterials::promisedElsewhere(EntityID station, uint32_t item) const {
		uint32_t promised = 0;
		for (auto [other, queue] : world.view<WorkQueue>()) {
			const CraftingJob*		 job = other != station && isWorkingStation(world, other) ? queue.getNextJob() : nullptr;
			const assets::RecipeDef* recipe = job != nullptr ? assets::RecipeRegistry::Get().getRecipe(job->recipeDefName) : nullptr;
			if (recipe != nullptr && !nowhereToStand(world, other)) {
				promised += lackingAt(world, other, *recipe, item, job->material());
			}
		}
		const auto& goals = GoalTaskRegistry::Get();
		goals.forEachGoalOfType(GoalType::Build, [&](const GoalTask& site) {
			promised += goals.remainingNeed(world, site.id, item, NeedBasis::Stock);
		});
		return promised;
	}

	void settleMaterial(World& world, EntityID station, uint32_t item) {
		auto*		 queue = world.getComponent<WorkQueue>(station);
		CraftingJob* job = queue != nullptr ? queue->getNextJob() : nullptr;
		if (job == nullptr || job->material() != 0 || std::ranges::find(job->openMaterials, item) == job->openMaterials.end()) {
			return;
		}
		job->settledMaterial = item;
		job->openMaterials.clear();
		for (auto [other, otherQueue] : world.view<WorkQueue>()) {
			if (CraftingJob* waiting = otherQueue.getNextJob()) {
				std::erase(waiting->openMaterials, item);
			}
		}
	}

} // namespace ecs
