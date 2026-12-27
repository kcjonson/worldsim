#include "StorageGoalSystem.h"

#include "AIDecisionSystem.h"
#include "ColonyHarvest.h"
#include "PlacedItemSystem.h"

#include "../ClothesChange.h"
#include "../GoalTaskRegistry.h"
#include "../Ownership.h"
#include "../UniqueItems.h"
#include "../WhereItGoes.h"
#include "../WorkServices.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/Location.h"
#include "../components/Owner.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
#include "../components/StorageConfiguration.h"
#include "../components/Transform.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		/// The items, by defNameId in order, that lie shared in a storage container somebody owns. A packaged one is no source.
		[[nodiscard]] std::vector<uint32_t> sharedGoodsInOwnedStorage(World& world, const assets::AssetRegistry& registry) {
			std::vector<uint32_t> items;
			for (auto [container, config, store, owner] : world.view<StorageConfiguration, Inventory, Owner>()) {
				if (world.hasComponent<Packaged>(container)) {
					continue;
				}
				for (const ItemStack& stack : store.items) {
					const uint32_t item = mayTake(world, kInvalidEntity, stack.uniqueItem) ? registry.getDefNameId(stack.defName) : 0U;
					if (item != 0) {
						items.push_back(item);
					}
				}
			}
			std::ranges::sort(items);
			items.erase(std::ranges::unique(items).begin(), items.end());
			return items;
		}
	} // namespace

	bool isStillToHaul(const World& world, const OwnedHaul& haul) {
		const EntityID owner = ownerOf(world, haul.item);
		if (owner == kInvalidEntity || isInClothesSteps(world, owner, haul.item)) {
			return false;
		}
		if (haul.from.place == ItemPlace::Pile) {
			const auto* pile = world.getComponent<ResourceStack>(haul.from.holder);
			return pile != nullptr && pile->quantity > 0 && pile->uniqueItem == haul.item;
		}
		const Inventory* store = goodsAt(world, haul.from.holder);
		return store != nullptr && holdsItem(*store, haul.item);
	}

	void StorageGoalSystem::update(float /*deltaTime*/) {
		if (world == nullptr) {
			return;
		}

		// Throttle: only update every N frames
		frameCounter++;
		const uint64_t owners = world->revisionOf<Owner>();
		if (frameCounter < updateFrameInterval && owners == ownersSeen) {
			return;
		}
		frameCounter = 0;
		ownersSeen = owners;
		listOwnedHauls();

		auto& registry = GoalTaskRegistry::Get();
		auto& assetRegistry = assets::AssetRegistry::Get();

		// Track existing goals to detect removed storages
		// Using ownership: only track goals that StorageGoalSystem created
		std::unordered_set<EntityID> storagesWithGoals;
		for (const auto* goal : registry.getGoalsByOwner(GoalOwner::StorageGoalSystem)) {
			storagesWithGoals.insert(goal->destinationEntity);
		}

		activeGoalCount = 0;

		// What the colony can cut, worked out at the first storage container short of a minimum.
		std::optional<ColonyHarvest> harvest;

		// Cascade-remove a storage's umbrella Haul goal AND its stocking Harvest children, which
		// hang off the umbrella. A plain removeGoalByDestination drops only the top-level Haul and
		// would orphan the children. Another system's goal on the storage container (a placement goal) is not ours.
		auto removeStorageGoalTree = [&registry](EntityID storage) {
			const auto* goal = registry.getGoalByDestination(storage);
			if (goal != nullptr && goal->owner == GoalOwner::StorageGoalSystem) {
				registry.removeGoalWithChildren(goal->id);
			}
		};

		const std::vector<uint32_t> toMoveOut = sharedGoodsInOwnedStorage(*world, assetRegistry);

		// Query all entities with StorageConfiguration + Inventory + Location
		for ([[maybe_unused]] auto [entity, config, inventory, position] :
			 world->view<StorageConfiguration, Inventory, Location>()) {
			// A storage container with no rules, or a packaged one (being placed or moved, it wants nothing), has no storage goal
			if (!config.hasRules() || world->hasComponent<Packaged>(entity)) {
				removeStorageGoalTree(entity);
				storagesWithGoals.erase(entity);
				continue;
			}

			// The placement goal of a storage container just installed stays until BuildGoalSystem retires it at its next poll
			const auto* existingGoal = registry.getGoalByDestination(entity);
			if (existingGoal != nullptr && existingGoal->owner != GoalOwner::StorageGoalSystem) {
				continue;
			}

			// The umbrella stays while the storage container has rules, full or not, so goods on their way keep counting
			// toward it and a suspended record of them stays adoptable. How much of each item it wants is
			// its remaining need (GoalTaskRegistry::remainingNeed), counted in items against its rules and
			// its room, so a full storage container simply wants nothing.
			// The goal accepts what every rule accepts: each item a rule names and each category a category rule takes.
			std::vector<uint32_t>			  acceptedDefNameIds;
			std::vector<assets::ItemCategory> acceptedCategories;
			const bool						  shared = ownerOf(*world, entity) == kInvalidEntity;
			for (const auto& rule : config.rules) {
				if (!shared) {
					break; // the colony never stocks somebody's own
				}
				if (rule.isWildcard()) {
					if (std::ranges::find(acceptedCategories, rule.category) == acceptedCategories.end()) {
						acceptedCategories.push_back(rule.category);
					}
				} else if (const uint32_t defNameId = assetRegistry.getDefNameId(rule.defName); defNameId != 0) {
					acceptedDefNameIds.push_back(defNameId);
				}
			}
			// A category rule pulls nothing out of storage (mayPull) but what has to leave somebody's own.
			for (const uint32_t item : toMoveOut) {
				const assets::AssetDefinition* definition = assetRegistry.getDefinitionById(item);
				if (shared && config.acceptsItem(definition->defName, definition->category) &&
					std::ranges::find(acceptedDefNameIds, item) == acceptedDefNameIds.end()) {
					acceptedDefNameIds.push_back(item);
				}
			}

			// Given to somebody, it is another goal, so goods on their way to the colony's go elsewhere at once.
			if (!shared && existingGoal != nullptr &&
				!(existingGoal->acceptedDefNameIds.empty() && existingGoal->acceptedCategories.empty())) {
				removeStorageGoalTree(entity);
				existingGoal = nullptr;
			}

			uint64_t umbrellaId = 0;
			if (existingGoal != nullptr) {
				umbrellaId = existingGoal->id;
				registry.updateGoal(existingGoal->id, [&](GoalTask& goal) {
					goal.acceptedDefNameIds = acceptedDefNameIds;
					goal.acceptedCategories = acceptedCategories;
				});
			} else {
				GoalTask goal;
				goal.type = GoalType::Haul;
				goal.owner = GoalOwner::StorageGoalSystem;
				goal.destinationEntity = entity;
				goal.destinationPosition = position.point;
				goal.acceptedDefNameIds = acceptedDefNameIds;
				goal.acceptedCategories = acceptedCategories;
				umbrellaId = registry.createGoal(std::move(goal));
			}

			reconcileStockingHarvests(registry, assetRegistry, config, umbrellaId, harvest);

			// A storage container with nowhere to stand (rotatable-placed-items 12): the umbrella and its children NowhereToStand, so
			// nothing is hauled into it or cut for it, until a poll after room returns.
			const GoalStatus status = nowhereToStand(*world, entity) ? GoalStatus::NowhereToStand : GoalStatus::Available;
			const auto		 write = [status](GoalTask& goal) { goal.status = status; };
			registry.updateGoal(umbrellaId, write);
			std::vector<uint64_t> children;
			for (const auto* child : registry.getChildGoals(umbrellaId)) {
				children.push_back(child->id);
			}
			for (const uint64_t child : children) {
				registry.updateGoal(child, write);
			}

			storagesWithGoals.erase(entity);
			activeGoalCount++;
		}

		// Remove goals (and stocking children) for storages that no longer exist
		for (EntityID oldStorage : storagesWithGoals) {
			removeStorageGoalTree(oldStorage);
		}
	}

	void StorageGoalSystem::listOwnedHauls() {
		hauls.clear();
		thingsWeighed = 0;
		// The highest level at which a kind of thing is taken in its owner's own storage containers, and the highest rank
		// (destinationRank) in the shared ones: one already there has nowhere better, however near another is (mayPull).
		struct Best {
			std::optional<StoragePriority> own;
			uint8_t						   sharedRank = 0;
		};
		const assets::AssetRegistry&					 registry = assets::AssetRegistry::Get();
		std::map<std::pair<EntityID, uint32_t>, Best> bests;
		const auto										 bestFor = [&](EntityID owner, const assets::AssetDefinition& definition) -> const Best& {
			  const uint32_t item = registry.getDefNameId(definition.defName);
			  const auto [at, isNew] = bests.try_emplace({owner, item});
			  if (isNew) {
				  world->visitEach<StorageConfiguration>([&](EntityID container, const StorageConfiguration& config) {
					  const EntityID whose = ownerOf(*world, container);
					  if (!config.acceptsItem(definition.defName, definition.category) || (whose != kInvalidEntity && whose != owner)) {
						  return true;
					  }
					  const StoragePriority level = config.getPriorityFor(definition.defName, definition.category);
					  if (whose == owner) {
						  at->second.own = std::max(at->second.own.value_or(level), level);
					  } else {
						  const bool isShort = unitsBelowMinimum(*world, registry, container, item) > 0;
						  at->second.sharedRank = std::max(at->second.sharedRank, destinationRank(level, isShort));
					  }
					  return true;
				  });
			  }
			  return at->second;
		};
		const auto isWellPlaced = [&](const PlacedStack& stack, EntityID owner) {
			const auto*	   config = stack.place != ItemPlace::Pile ? world->getComponent<StorageConfiguration>(stack.holder) : nullptr;
			const auto*	   definition = registry.getDefinition(stack.defName);
			const EntityID whose = ownerOf(*world, stack.holder);
			if (config == nullptr || definition == nullptr || !config->acceptsItem(definition->defName, definition->category) ||
				(whose != kInvalidEntity && whose != owner)) {
				return false;
			}
			const StoragePriority level = config->getPriorityFor(definition->defName, definition->category);
			const Best&			  best = bestFor(owner, *definition);
			return whose == owner ? level >= best.own : !best.own.has_value() && static_cast<uint8_t>(level) >= best.sharedRank;
		};
		forEachPlacedStack(*world, [&](const PlacedStack& stack) {
			const auto* at = world->getComponent<Location>(stack.holder);
			const bool	rests = stack.place == ItemPlace::Pile || world->hasComponent<StorageConfiguration>(stack.holder);
			const EntityID owner = ownerOf(*world, stack.uniqueItem);
			if (owner == kInvalidEntity || at == nullptr || !rests || world->hasComponent<LaidByPack>(stack.uniqueItem) ||
				isInClothesSteps(*world, owner, stack.uniqueItem) || isWellPlaced(stack, owner)) {
				return;
			}
			++thingsWeighed;
			const EntityID source = stack.place == ItemPlace::Pile ? kInvalidEntity : stack.holder;
			std::vector<StorageChoice> choices = storageFor(*world, stack.uniqueItem, source, at->point, kWorkDistanceLimitMeters);
			if (!choices.empty()) {
				hauls.push_back({.item = stack.uniqueItem, .from = {.holder = stack.holder, .place = stack.place}, .choices = std::move(choices)});
			}
		});
	}

	void StorageGoalSystem::reconcileStockingHarvests(
		GoalTaskRegistry& registry, const assets::AssetRegistry& assetRegistry, const StorageConfiguration& config, uint64_t umbrellaId,
		std::optional<ColonyHarvest>& harvestThisPoll
	) {
		// One Harvest child per specific-item rule whose minimum the storage container lacks, while a colonist knows
		// a harvestable that yields the item. The child only marks that cutting is open for the item;
		// how much more to cut is the umbrella's remaining need toward the minimum, net of in-flight.
		// The need to cut is 0 for an item the container doesn't seek (StorageConfiguration::seeksItem).
		const auto stocksItem = [&](uint32_t itemDefNameId) {
			if (registry.remainingNeed(*world, umbrellaId, itemDefNameId, NeedBasis::Harvest) == 0) {
				return false;
			}
			if (!harvestThisPoll.has_value()) {
				harvestThisPoll = collectColonyHarvest(*world, assetRegistry);
			}
			return harvestThisPoll->knows(itemDefNameId);
		};

		std::vector<uint32_t> stocked;
		std::vector<uint64_t> retired;
		for (const auto* child : registry.getChildGoals(umbrellaId)) {
			if (child->type == GoalType::Harvest && stocksItem(child->yieldDefNameId) &&
				std::find(stocked.begin(), stocked.end(), child->yieldDefNameId) == stocked.end()) {
				stocked.push_back(child->yieldDefNameId);
			} else {
				retired.push_back(child->id);
			}
		}
		for (uint64_t id : retired) {
			registry.removeGoal(id);
		}

		const auto* umbrella = registry.getGoal(umbrellaId);
		for (const auto& rule : config.rules) {
			const uint32_t itemDefNameId = rule.isWildcard() ? 0U : assetRegistry.getDefNameId(rule.defName);
			if (itemDefNameId == 0 || std::find(stocked.begin(), stocked.end(), itemDefNameId) != stocked.end() || !stocksItem(itemDefNameId)) {
				continue;
			}
			stocked.push_back(itemDefNameId);
			GoalTask harvest;
			harvest.type = GoalType::Harvest;
			harvest.owner = GoalOwner::StorageGoalSystem;
			harvest.destinationEntity = umbrella->destinationEntity;
			harvest.destinationPosition = umbrella->destinationPosition;
			harvest.acceptedDefNameIds = {itemDefNameId};
			harvest.parentGoalId = umbrellaId;
			harvest.yieldDefNameId = itemDefNameId;
			registry.createGoal(std::move(harvest));
		}
	}

} // namespace ecs
