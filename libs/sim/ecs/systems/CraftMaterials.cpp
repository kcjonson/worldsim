#include "CraftMaterials.h"

#include "ActionSystem.h"
#include "ChainClaims.h"
#include "ColonyStock.h"
#include "GoalSystemHelpers.h"
#include "PlacedItemSystem.h"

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
#include "../components/SourceReachMemo.h"
#include "../components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>
#include <string>
#include <unordered_set>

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

		[[nodiscard]] bool foundNoWay(const World& world, EntityID colonist, PlaceKey key) {
			const auto* reach = world.getComponent<SourceReachMemo>(colonist);
			return reach != nullptr && reach->hasVerdict(key);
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
		return harvest->cuttable.contains(item) || units(item) >= lacking + promisedElsewhere(station, item);
	}

	uint32_t CraftMaterials::units(uint32_t item) {
		const auto [found, first] = unitsOf.try_emplace(item, 0U);
		uint32_t& total = found->second;
		if (!first) {
			return total;
		}
		const auto&		   registry = assets::AssetRegistry::Get();
		const std::string& name = registry.getDefName(item);
		const ItemsClaimed claimedById{.index = &claimIndex, .self = {}};

		const auto* actions = world.tryGetSystem<ActionSystem>();
		std::unordered_set<PlaceKey> counted;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			for (const PlaceKey key : memory.worldEntitiesOfDef(item)) {
				if (actions == nullptr || foundNoWay(world, colonist, key) || !counted.insert(key).second) {
					continue;
				}
				const EntityID pile =
					actions->loosePiles().find(world, item, memory.getWorldEntity(key)->position, kInvalidEntity, claimedById);
				total += pile != kInvalidEntity ? world.getComponent<ResourceStack>(pile)->quantity : 0U;
			}
		}

		if (!stores.has_value()) {
			stores = collectReachableStores(world, registry);
		}
		for (const queries::KnownStorageContainer& stored : *stores) {
			if (stored.item != item) {
				continue;
			}
			bool reachable = false;
			for (auto [colonist, member] : world.view<ColonyMember>()) {
				reachable = reachable || !foundNoWay(world, colonist, stored.key);
			}
			total += reachable ? sharedQuantity(world, *world.getComponent<Inventory>(stored.storageContainer), name, claimedById) : 0U;
		}

		if (!carriedAsOwn(registry.getDefinitionById(item))) {
			for (auto [colonist, inventory, member] : world.view<Inventory, ColonyMember>()) {
				total += sharedQuantity(world, inventory, name, claimedById);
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
