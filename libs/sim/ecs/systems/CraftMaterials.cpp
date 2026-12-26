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
#include <utility>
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

		/// Goods shared out among takers, each only from those it reaches: who comes first never changes how much all of them
		/// have between them, since goods one took go to another when it can have others instead (a maximum flow).
		class Sharing {
		  public:
			explicit Sharing(std::vector<uint32_t> quantities)
				: left(std::move(quantities)) {}

			/// Units a new taker of `wanted` gets, by index the goods it `reaches`, with none before it left with less.
			uint32_t take(std::vector<bool> reaches, uint32_t wanted) {
				takers.push_back({.reaches = std::move(reaches), .taken = std::vector<uint32_t>(left.size())});
				uint32_t got = 0;
				while (got < wanted) {
					std::vector<bool> asked(left.size());
					const uint32_t	  more = find(takers.back(), wanted - got, asked);
					if (more == 0) {
						break;
					}
					got += more;
				}
				return got;
			}

		  private:
			struct Taker {
				std::vector<bool>	  reaches;
				std::vector<uint32_t> taken;
			};

			/// Up to `units` more for `taker` from one of the goods not `asked` about yet: what is left of them, or what another
			/// took and finds elsewhere.
			uint32_t find(Taker& taker, uint32_t units, std::vector<bool>& asked) {
				for (std::size_t index = 0; index < left.size(); ++index) {
					if (!taker.reaches[index] || asked[index]) {
						continue;
					}
					asked[index] = true;
					uint32_t found = std::min(units, left[index]);
					left[index] -= found;
					for (Taker& other : takers) {
						if (found == 0 && other.taken[index] > 0) {
							found = find(other, std::min(units, other.taken[index]), asked);
							other.taken[index] -= found;
						}
					}
					if (found > 0) {
						taker.taken[index] += found;
						return found;
					}
				}
				return 0;
			}

			std::vector<uint32_t> left;
			std::vector<Taker>	  takers;
		};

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
		return leftFor(station, item, lacking, false);
	}

	bool CraftMaterials::enoughOnceReached(EntityID station, const assets::RecipeDef& recipe, uint32_t item) {
		return leftFor(station, item, lackingAt(world, station, recipe, item, item), true);
	}

	bool CraftMaterials::leftFor(EntityID station, uint32_t item, uint32_t lacking, bool onceReached) {
		std::vector<bool>	  own = reached(station, placeOf(world, station), item);
		std::vector<uint32_t> quantities;
		std::ranges::transform(goods(item), std::back_inserter(quantities), &Goods::quantity);
		Sharing sharing(std::move(quantities));
		for (const auto& [theirs, wanted] : promisedElsewhere(station, item)) {
			std::vector<bool> reaches = *theirs;
			// What a way opens to for this one it may open to for them.
			for (std::size_t index = 0; onceReached && index < reaches.size(); ++index) {
				reaches[index] = reaches[index] || !own[index];
			}
			sharing.take(std::move(reaches), wanted);
		}
		if (onceReached) {
			own.assign(own.size(), true);
		}
		return sharing.take(std::move(own), lacking) == lacking;
	}

	void CraftMaterials::puttingOut(uint32_t item, uint32_t quantity) {
		goods(item).push_back({.quantity = quantity, .key = {}, .at = {}, .noWay = true});
		for (Crew& each : crews) {
			each.reachedOf.erase(item);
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
				crews.push_back({.members = std::move(members), .reachedOf = {}});
			}
		}
		return crews[found->second];
	}

	const std::vector<bool>& CraftMaterials::reached(EntityID destination, world::WorldPoint at, uint32_t item) {
		Crew& able = crew(destination, at);
		const auto [found, first] = able.reachedOf.try_emplace(item);
		std::vector<bool>& which = found->second;
		if (!first) {
			return which;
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
			which.push_back(canBring(each));
		}
		return which;
	}

	std::vector<CraftMaterials::Promise> CraftMaterials::promisedElsewhere(EntityID station, uint32_t item) {
		std::vector<Promise> promised;
		const auto			 promise = [&](EntityID destination, world::WorldPoint at, uint32_t lacking) {
			if (lacking == 0) {
				return;
			}
			const std::vector<bool>* theirs = &reached(destination, at, item);
			const auto				 same = std::ranges::find(promised, theirs, &Promise::reaches);
			if (same != promised.end()) {
				same->units += lacking;
			} else {
				promised.push_back({.reaches = theirs, .units = lacking});
			}
		};
		for (auto [other, queue] : world.view<WorkQueue>()) {
			const CraftingJob*		 job = other != station && isWorkingStation(world, other) ? queue.getNextJob() : nullptr;
			const assets::RecipeDef* recipe = job != nullptr ? assets::RecipeRegistry::Get().getRecipe(job->recipeDefName) : nullptr;
			if (recipe != nullptr && !nowhereToStand(world, other)) {
				promise(other, placeOf(world, other), lackingAt(world, other, *recipe, item, job->material()));
			}
		}
		const auto& goals = GoalTaskRegistry::Get();
		goals.forEachGoalOfType(GoalType::Build, [&](const GoalTask& site) {
			promise(site.destinationEntity, site.destinationPosition, goals.remainingNeed(world, site.id, item, NeedBasis::Stock));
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
