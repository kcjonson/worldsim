#include "StorageGoalSystem.h"

#include "AIDecisionSystem.h"
#include "ColonyHarvest.h"
#include "PlacedItemSystem.h"

#include "../ClothesChange.h"
#include "../GoalTaskRegistry.h"
#include "../Ownership.h"
#include "../StorageLevels.h"
#include "../TakeApart.h"
#include "../UniqueItems.h"
#include "../WhereItGoes.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/Location.h"
#include "../components/MinimumsBeingMet.h"
#include "../components/Owner.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
#include "../components/StorageConfiguration.h"
#include "../components/Transform.h"

#include <assets/AssetRegistry.h>
#include <assets/PriorityConfig.h>

#include <algorithm>
#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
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

		/// Goods lying shared in a storage container nobody owns.
		struct StoredKind {
			uint32_t item = 0;
			EntityID container = kInvalidEntity;

			auto operator<=>(const StoredKind&) const = default;
		};

		/// Every one of them, by item in order. A packaged storage container is no source.
		[[nodiscard]] std::vector<StoredKind> sharedGoodsInSharedStorage(World& world, const assets::AssetRegistry& registry) {
			std::vector<StoredKind> stored;
			for (auto [container, config, store] : world.view<StorageConfiguration, Inventory>()) {
				if (world.hasComponent<Packaged>(container) || ownerOf(world, container) != kInvalidEntity) {
					continue;
				}
				for (const ItemStack& stack : store.items) {
					const uint32_t item = mayTake(world, kInvalidEntity, stack.uniqueItem) ? registry.getDefNameId(stack.defName) : 0U;
					if (item != 0) {
						stored.push_back({.item = item, .container = container});
					}
				}
			}
			std::ranges::sort(stored);
			stored.erase(std::ranges::unique(stored).begin(), stored.end());
			return stored;
		}

		/// Whether any category has a minimum, whether or not the category is ticked: an item of it taken by name fills it.
		[[nodiscard]] bool keepsCategoryMinimum(const StorageConfiguration& config) {
			const auto keeps = [](const StorageRule& rule) { return rule.isWildcard() && rule.keptMinimum() > 0; };
			return std::ranges::any_of(config.rules, keeps) || std::ranges::any_of(config.untakenCategories, keeps);
		}

		/// The minimums `container` is being refilled to now, `before` being those at the last poll.
		[[nodiscard]] MinimumsBeingMet minimumsBeingMet(
			const World&				 world,
			const assets::AssetRegistry& registry,
			EntityID					 container,
			const StorageConfiguration&	 config,
			const MinimumsBeingMet*		 before
		) {
			MinimumsBeingMet met;
			const auto		 keep = [&](MinimumsBeingMet::Minimum minimum) {
				  if (minimum.mostMissing <= 0.0F) {
					  return;
				  }
				  bool begun = minimum.mostMissing >= assets::PriorityConfig::Get().getRefillStartsAt();
				  for (const MinimumsBeingMet::Minimum& known :
					   before != nullptr ? std::span(before->minimums) : std::span<const MinimumsBeingMet::Minimum>()) {
					  if (known.item == minimum.item && known.category == minimum.category && known.units == minimum.units) {
						  begun = true;
						  minimum.mostMissing = std::max(minimum.mostMissing, known.mostMissing);
					  }
				  }
				  if (begun) {
					  met.minimums.push_back(minimum);
				  }
			};
			const auto share = [](uint32_t lacking, uint32_t kept) {
				return static_cast<float>(lacking) / static_cast<float>(kept);
			};
			std::optional<CategoryTotals> totals;
			for (const StorageRule& rule : config.rules) {
				const uint32_t item = rule.isWildcard() || rule.keptMinimum() == 0 ? 0U : registry.getDefNameId(rule.defName);
				if (item != 0) {
					keep(
						{.item = item,
						 .category = rule.category,
						 .units = rule.keptMinimum(),
						 .mostMissing = share(storageLevelOf(world, registry, container, item, &totals).itemShort(), rule.keptMinimum())}
					);
				}
			}
			for (const StorageLevel& level : categoriesKept(world, registry, container, &totals)) {
				keep(
					{.category = level.category,
					 .units = level.categoryMinimum,
					 .mostMissing = share(level.categoryShort(), level.categoryMinimum)}
				);
			}
			return met;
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
		noteMinimums();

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
		// What lies in the shared ones, listed at the first with a category's minimum.
		std::optional<std::vector<StoredKind>> storedKinds;

		// Query all entities with StorageConfiguration + Inventory + Location
		for ([[maybe_unused]] auto [entity, config, inventory, position] :
			 world->view<StorageConfiguration, Inventory, Location>()) {
			// A storage container with no rules, or one that wants nothing (packaged, being placed or moved, or ordered taken
			// apart), has no storage goal
			if (!config.hasRules() || world->hasComponent<Packaged>(entity) || isOrderedApart(*world, entity)) {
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
			// A category rule pulls nothing out of storage (mayPull) but what has to leave somebody's own, and, while the category
			// is short of its minimum, what other storage containers hold of it.
			const auto accept = [&](uint32_t item) {
				if (std::ranges::find(acceptedDefNameIds, item) == acceptedDefNameIds.end()) {
					acceptedDefNameIds.push_back(item);
				}
			};
			for (const uint32_t item : toMoveOut) {
				const assets::AssetDefinition* definition = assetRegistry.getDefinitionById(item);
				if (shared && config.acceptsItem(definition->defName, definition->category)) {
					accept(item);
				}
			}
			if (shared && keepsCategoryMinimum(config)) {
				if (!storedKinds.has_value()) {
					storedKinds = sharedGoodsInSharedStorage(*world, assetRegistry);
				}
				std::optional<CategoryTotals> totals;
				uint32_t					  weighed = 0;
				for (const auto& [item, holder] : *storedKinds) {
					if (item == weighed || holder == entity) {
						continue;
					}
					weighed = item;
					if (storageLevelOf(*world, assetRegistry, entity, item, &totals).shortage() > 0) {
						accept(item);
					}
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

	void StorageGoalSystem::noteMinimums() {
		const assets::AssetRegistry&					   registry = assets::AssetRegistry::Get();
		std::vector<std::pair<EntityID, MinimumsBeingMet>> changed;
		for (auto [container, config, store] : world->view<StorageConfiguration, Inventory>()) {
			const auto*		 before = world->getComponent<MinimumsBeingMet>(container);
			MinimumsBeingMet now = world->hasComponent<Packaged>(container) ? MinimumsBeingMet{}
																			: minimumsBeingMet(*world, registry, container, config, before);
			if (before != nullptr ? now != *before : !now.minimums.empty()) {
				changed.emplace_back(container, std::move(now));
			}
		}
		for (auto& [container, now] : changed) {
			if (now.minimums.empty()) {
				world->removeComponent<MinimumsBeingMet>(container);
			} else if (auto* known = world->getComponent<MinimumsBeingMet>(container)) {
				*known = std::move(now);
			} else {
				world->addComponent<MinimumsBeingMet>(container, std::move(now));
			}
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
						  const bool isShort = storageLevelOf(*world, registry, container, item).shortage() > 0;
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
			std::erase_if(choices, [](const StorageChoice& choice) { return !isInHaulingReach(choice.meters, choice.isShort); });
			if (!choices.empty()) {
				hauls.push_back({.item = stack.uniqueItem, .from = {.holder = stack.holder, .place = stack.place}, .choices = std::move(choices)});
			}
		});
	}

	void StorageGoalSystem::reconcileStockingHarvests(
		GoalTaskRegistry& registry, const assets::AssetRegistry& assetRegistry, const StorageConfiguration& config, uint64_t umbrellaId,
		std::optional<ColonyHarvest>& harvestThisPoll
	) {
		// A child only marks that cutting is open for its item; how much more to cut is the umbrella's remaining need toward
		// the minimums, net of in-flight.
		const EntityID				  container = registry.getGoal(umbrellaId)->destinationEntity;
		std::optional<CategoryTotals> totals;
		struct Yield {
			uint32_t			 item = 0;
			assets::ItemCategory category = assets::ItemCategory::None;
			bool				 itemShort = false; // of its own minimum
		};
		std::vector<Yield> yields; // those the container is short of, the items its rules name first
		const auto		   weigh = [&](uint32_t item) {
			if (item == 0 || std::ranges::find(yields, item, &Yield::item) != yields.end()) {
				return;
			}
			const RootNeed need = registry.rootNeed(*world, umbrellaId, item, &totals);
			if (need.storage.has_value() && need.left(NeedBasis::Harvest) > 0) {
				yields.push_back({.item = item, .category = need.storage->category, .itemShort = need.storage->ownShortage() > 0});
			}
		};
		for (const StorageRule& rule : config.rules) {
			weigh(!rule.isWildcard() && rule.keptMinimum() > 0 ? assetRegistry.getDefNameId(rule.defName) : 0U);
		}
		const bool fillsCategory = ownerOf(*world, container) == kInvalidEntity && keepsCategoryMinimum(config);
		if (!harvestThisPoll.has_value() && (!yields.empty() || fillsCategory)) {
			harvestThisPoll = collectColonyHarvest(*world, assetRegistry);
		}
		if (fillsCategory) {
			std::vector<uint32_t> known(harvestThisPoll->cuttable.begin(), harvestThisPoll->cuttable.end());
			for (const auto& [item, tool] : harvestThisPoll->missingTool) {
				known.push_back(item);
			}
			std::ranges::sort(known);
			std::ranges::for_each(known, weigh);
		}

		std::vector<uint32_t> wanted;
		for (const Yield& yield : yields) {
			const auto otherCanBeCut = [&](const Yield& other) {
				return other.category == yield.category && harvestThisPoll->cuttable.contains(other.item);
			};
			if (harvestThisPoll->cuttable.contains(yield.item) ||
				(harvestThisPoll->knows(yield.item) && (yield.itemShort || std::ranges::none_of(yields, otherCanBeCut)))) {
				wanted.push_back(yield.item);
			}
		}
		const auto isWanted = [&](uint32_t item) { return std::ranges::find(wanted, item) != wanted.end(); };

		std::vector<uint32_t> stocked;
		std::vector<uint64_t> retired;
		for (const auto* child : registry.getChildGoals(umbrellaId)) {
			if (child->type == GoalType::Harvest && isWanted(child->yieldDefNameId) &&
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
		for (const uint32_t itemDefNameId : wanted) {
			if (std::ranges::find(stocked, itemDefNameId) != stocked.end()) {
				continue;
			}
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
