#include "CraftMaterials.h"

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainClaims.h"
#include "ColonyStock.h"
#include "CraftingGoalSystem.h"
#include "GoalSystemHelpers.h"
#include "PlacedItemSystem.h"

#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../LoosePileIndex.h"
#include "../Ownership.h"
#include "../PlaceKey.h"
#include "../WorkingStation.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/ResourceStack.h"
#include "../components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>
#include <iterator>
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
		if (harvest->cuttable.contains(item)) {
			return true;
		}
		const Units& all = units(station, placeOf(world, station), item);
		return all.reached >= lacking && all.reached >= lacking + promisedElsewhere(station, item, &all);
	}

	bool CraftMaterials::enoughOnceReached(EntityID station, const assets::RecipeDef& recipe, uint32_t item) {
		const Units& all = units(station, placeOf(world, station), item);
		return all.reached + all.outOfReach >= lackingAt(world, station, recipe, item, item) + promisedElsewhere(station, item, nullptr);
	}

	void CraftMaterials::puttingOut(uint32_t item, uint32_t quantity) {
		goods(item).push_back({.quantity = quantity, .key = {}, .at = {}, .noWay = true});
		for (Crew& each : crews) {
			each.unitsOf.erase(item);
		}
	}

	std::vector<CraftMaterials::Goods>& CraftMaterials::goods(uint32_t item) {
		const auto [found, first] = goodsOf.try_emplace(item);
		std::vector<Goods>& all = found->second;
		if (!first) {
			return all;
		}
		const auto&		   registry = assets::AssetRegistry::Get();
		const std::string& name = registry.getDefName(item);
		const ItemsClaimed claimedById{.index = &claimIndex, .self = {}};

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
						all.push_back({.quantity = world.getComponent<ResourceStack>(pile)->quantity, .key = key, .at = at});
					}
				}
			}
		}

		if (!stores.has_value()) {
			stores = collectReachableStores(world, registry);
		}
		for (const queries::KnownStorageContainer& stored : *stores) {
			if (stored.item == item) {
				const uint32_t held = sharedQuantity(world, *world.getComponent<Inventory>(stored.storageContainer), name, claimedById);
				all.push_back({.quantity = held, .key = stored.key, .at = stored.position, .everyoneKnows = true});
			}
		}

		if (!carriedAsOwn(registry.getDefinitionById(item))) {
			if (!packs.has_value()) {
				packs.emplace();
				for (auto [colonist, inventory, member] : world.view<Inventory, ColonyMember>()) {
					for (const LaidByAt& laidBy : laidByPacks(world, colonist)) {
						packs->push_back({.colonist = colonist, .pack = laidBy.pack, .noWay = !hasWayToPack(world, colonist, laidBy)});
					}
				}
			}
			const auto add = [&](EntityID colonist, const Inventory& held, bool noWay) {
				if (const uint32_t quantity = sharedQuantity(world, held, name, claimedById); quantity > 0) {
					all.push_back({.quantity = quantity, .key = {}, .at = {}, .carrier = colonist, .noWay = noWay});
				}
			};
			for (auto [colonist, inventory, member] : world.view<Inventory, ColonyMember>()) {
				add(colonist, inventory, false);
			}
			for (const Pack& each : *packs) {
				if (const auto* laidBy = world.getComponent<LaidByPack>(each.pack)) {
					add(each.colonist, laidBy->goods, each.noWay);
				}
			}
		}

		if (const auto* stations = world.tryGetSystem<CraftingGoalSystem>()) {
			for (const CraftingGoalSystem::UnseenGoods& unseen : stations->unseenGoods()) {
				if (unseen.item == item) {
					all.push_back({.quantity = unseen.quantity, .key = {}, .at = {}, .noWay = true});
				}
			}
		}
		return all;
	}

	CraftMaterials::Crew& CraftMaterials::crew(EntityID destination, world::WorldPoint at) {
		const auto [found, first] = crewOf.try_emplace(destination);
		if (first) {
			std::vector<EntityID> members;
			if (const auto* decisions = world.tryGetSystem<AIDecisionSystem>()) {
				decisions->listWhoCanSupply(destination, at, members);
			}
			const auto same = std::ranges::find(crews, members, &Crew::members);
			found->second = static_cast<std::size_t>(std::ranges::distance(crews.begin(), same));
			if (same == crews.end()) {
				crews.push_back({.members = std::move(members), .unitsOf = {}});
			}
		}
		return crews[found->second];
	}

	const CraftMaterials::Units& CraftMaterials::units(EntityID destination, world::WorldPoint at, uint32_t item) {
		Crew& able = crew(destination, at);
		const auto [found, first] = able.unitsOf.try_emplace(item);
		Units& total = found->second;
		if (!first) {
			return total;
		}
		const auto isAble = [&](EntityID colonist) { return std::ranges::binary_search(able.members, colonist); };
		const auto*							   decisions = world.tryGetSystem<AIDecisionSystem>();
		std::vector<AIDecisionSystem::Fetcher> fetchers;
		if (decisions != nullptr) {
			decisions->listFetchers(item, fetchers);
		}
		// With nobody let carry it, the ground isn't what keeps it from the station.
		const bool nobodyMay = fetchers.empty();
		std::erase_if(fetchers, [&](const AIDecisionSystem::Fetcher& fetcher) { return !isAble(fetcher.colonist); });

		std::vector<AIDecisionSystem::Fetcher> closeBy;
		const auto							   canBring = [&](const Goods& each) {
			if (each.noWay) {
				return false;
			}
			if (decisions == nullptr) {
				return true;
			}
			if (each.carrier != kInvalidEntity) {
				return isAble(each.carrier);
			}
			if (nobodyMay) {
				return true;
			}
			closeBy.clear();
			std::ranges::copy_if(fetchers, std::back_inserter(closeBy), [&](const AIDecisionSystem::Fetcher& fetcher) {
				return metersApart(fetcher.position, each.at) <= kWorkDistanceLimitMeters;
			});
			return !closeBy.empty() && decisions->someoneCanFetch(closeBy, each.key, each.at, each.everyoneKnows);
		};
		for (const Goods& each : goods(item)) {
			const bool reached = canBring(each);
			(reached ? total.reached : total.outOfReach) += each.quantity;
			total.which.push_back(reached);
		}
		return total;
	}

	uint32_t CraftMaterials::promisedElsewhere(EntityID station, uint32_t item, const Units* from) {
		// Two others may count on the same goods out of this one's reach, so what one takes of them is gone for the next.
		std::vector<uint32_t> left;
		std::ranges::transform(goods(item), std::back_inserter(left), &Goods::quantity);
		const auto drawnFromThem = [&](EntityID destination, world::WorldPoint at, uint32_t lacking) {
			if (from == nullptr) {
				return lacking;
			}
			const std::vector<bool>& theirs = units(destination, at, item).which;
			bool					 shares = false;
			for (std::size_t index = 0; index < theirs.size(); ++index) {
				if (theirs[index] && from->which[index]) {
					shares = true;
				} else if (theirs[index]) {
					const uint32_t taken = std::min(lacking, left[index]);
					left[index] -= taken;
					lacking -= taken;
				}
			}
			return shares ? lacking : 0U;
		};
		uint32_t promised = 0;
		for (auto [other, queue] : world.view<WorkQueue>()) {
			const CraftingJob*		 job = other != station && isWorkingStation(world, other) ? queue.getNextJob() : nullptr;
			const assets::RecipeDef* recipe = job != nullptr ? assets::RecipeRegistry::Get().getRecipe(job->recipeDefName) : nullptr;
			const uint32_t			 lacking = recipe != nullptr && !nowhereToStand(world, other) ? lackingAt(world, other, *recipe, item, job->material()) : 0U;
			if (lacking > 0) {
				promised += drawnFromThem(other, placeOf(world, other), lacking);
			}
		}
		const auto& goals = GoalTaskRegistry::Get();
		goals.forEachGoalOfType(GoalType::Build, [&](const GoalTask& site) {
			const uint32_t lacking = goals.remainingNeed(world, site.id, item, NeedBasis::Stock);
			if (lacking > 0) {
				promised += drawnFromThem(site.destinationEntity, site.destinationPosition, lacking);
			}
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
