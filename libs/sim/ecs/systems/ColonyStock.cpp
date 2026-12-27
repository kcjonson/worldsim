#include "ColonyStock.h"

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "GoalSystemHelpers.h"
#include "PlacedItemSystem.h"

#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../LoosePileIndex.h"
#include "../Ownership.h"
#include "../PlaceKey.h"
#include "../UniqueItems.h"
#include "../WhereItGoes.h"
#include "../World.h"
#include "../components/ChainProgress.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Packaged.h"
#include "../components/StorageConfiguration.h"
#include "../components/UniqueItem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/PriorityConfig.h>

#include <algorithm>
#include <limits>

namespace ecs {

	namespace {

		/// Whether a colony member remembers the `item` that lies in `pile`.
		[[nodiscard]] bool isRemembered(World& world, EntityID pile, uint32_t item) {
			const auto* at = world.getComponent<Location>(pile);
			for (auto [colonist, memory, member] : colonyMemories(world)) {
				if (at != nullptr && memory.knowsWorldEntity(at->point, item)) {
					return true;
				}
			}
			return false;
		}

	} // namespace

	bool leavesMinimum(const World& world, uint64_t rootGoalId) {
		if (rootGoalId == 0) {
			return false;
		}
		const GoalTask* root = GoalTaskRegistry::Get().getGoal(rootGoalId);
		return root == nullptr ||
			   (root->owner == GoalOwner::StorageGoalSystem && ownerOf(world, root->destinationEntity) == kInvalidEntity);
	}

	uint32_t unitsAboveMinimum(
		const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item, uint32_t held,
		const ItemsClaimed& claimed, std::optional<CategoryTotals>* totals
	) {
		if (ownerOf(world, storageContainer) != kInvalidEntity || !world.hasComponent<StorageConfiguration>(storageContainer)) {
			return held;
		}
		const StorageLevel level = storageLevelOf(world, registry, storageContainer, item, totals);
		return std::min(held, level.spare(claimedByIdIn(world, registry, level, storageContainer, item, claimed)));
	}

	bool isBeyondMinimum(
		const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, EntityID item, const ItemsClaimed& claimed
	) {
		if (ownerOf(world, storageContainer) != kInvalidEntity) {
			return true;
		}
		const auto* thing = world.getComponent<UniqueItem>(item);
		if (thing == nullptr || !world.hasComponent<StorageConfiguration>(storageContainer)) {
			return thing != nullptr;
		}
		const uint32_t	   kind = registry.getDefNameId(thing->defName);
		const StorageLevel level = storageLevelOf(world, registry, storageContainer, kind);
		return level.spare(claimed.index != nullptr ? leavingFrom(world, registry, *claimed.index, level, storageContainer, kind, claimed.self).units
													: Moving{}) > 0;
	}

	bool isNamedByRule(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item) {
		const auto* config = world.getComponent<StorageConfiguration>(storageContainer);
		const auto* definition = registry.getDefinitionById(item);
		return config != nullptr && definition != nullptr && config->seeksItem(definition->defName, definition->category);
	}

	bool mayPull(
		const World& world, const assets::AssetRegistry& registry, EntityID source, uint8_t sourceLevel, EntityID destination, uint8_t destinationRank,
		uint32_t item
	) {
		if (ownerOf(world, source) != kInvalidEntity) {
			return true;
		}
		const bool refills = destinationRank >= kStoragePriorityLevels;
		return sourceLevel < destinationRank && (refills || isNamedByRule(world, registry, destination, item));
	}

	float
	storageWorth(const World& world, const assets::AssetRegistry& registry, EntityID thing, EntityID container, world::WorldPoint from) {
		const auto*	   item = world.getComponent<UniqueItem>(thing);
		const auto*	   definition = item != nullptr ? registry.getDefinition(item->defName) : nullptr;
		const auto*	   config = world.getComponent<StorageConfiguration>(container);
		const auto*	   at = world.getComponent<Location>(container);
		const EntityID owner = ownerOf(world, container);
		if (definition == nullptr || config == nullptr || at == nullptr) {
			return -std::numeric_limits<float>::infinity();
		}
		const assets::PriorityConfig& tuning = assets::PriorityConfig::Get();
		const int					  level =
			static_cast<int>(config->getPriorityFor(definition->defName, definition->category)) * tuning.getStoragePriorityWeight();
		const int ownBonus = owner != kInvalidEntity && owner == ownerOf(world, thing) ? tuning.getOwnContainerWeight() : 0;
		return static_cast<float>(level + ownBonus) + tuning.calculateDistanceFactor(metersApart(from, at->point));
	}

	bool mayPull(
		const World&				 world,
		const assets::AssetRegistry& registry,
		EntityID					 thing,
		EntityID					 source,
		EntityID					 destination,
		bool						 refills,
		const ItemsClaimed&			 claimed
	) {
		const auto* item = world.getComponent<UniqueItem>(thing);
		const auto* definition = item != nullptr ? registry.getDefinition(item->defName) : nullptr;
		const auto* to = world.getComponent<StorageConfiguration>(destination);
		if (definition == nullptr || to == nullptr || source == destination || !to->acceptsItem(definition->defName, definition->category)) {
			return false;
		}
		const EntityID owner = ownerOf(world, thing);
		const EntityID sourceOwner = ownerOf(world, source);
		const EntityID destinationOwner = ownerOf(world, destination);
		if (destinationOwner != kInvalidEntity && destinationOwner != owner) {
			return false;
		}
		const auto* from = world.getComponent<StorageConfiguration>(source);
		if (from == nullptr || !from->acceptsItem(definition->defName, definition->category) ||
			(sourceOwner != kInvalidEntity && sourceOwner != owner)) {
			return true;
		}
		const StoragePriority sourceLevel = from->getPriorityFor(definition->defName, definition->category);
		const StoragePriority level = to->getPriorityFor(definition->defName, definition->category);
		// A colonist's own containers are never refilled, so only their levels count between them.
		if (sourceOwner != kInvalidEntity) {
			return destinationOwner != kInvalidEntity && level > sourceLevel;
		}
		// Somebody's own container should generally always win over a shared one, so it takes their things out of one of any
		// level, by a rule for their category too, and down past its minimum: the shared one then calls for another. The
		// distance is all that holds a move back, where the shared one is Critical and theirs Low and far.
		if (destinationOwner != kInvalidEntity) {
			const auto* at = world.getComponent<Location>(source);
			return at != nullptr &&
				   storageWorth(world, registry, thing, destination, at->point) > storageWorth(world, registry, thing, source, at->point);
		}
		return isBeyondMinimum(world, registry, source, thing, claimed) && mayPull(
																	  world,
																	  registry,
																	  source,
																	  static_cast<uint8_t>(sourceLevel),
																	  destination,
																	  destinationRank(level, refills),
																	  registry.getDefNameId(definition->defName)
																  );
	}

	OpenStorage::OpenStorage(
		World& storageWorld, const assets::AssetRegistry& definitions, StorageContainerRoomCache& roomCache, const ClaimIndex& claimIndex,
		ClaimExclusion asker, const ChainGoal* runningGoal
	)
		: world(storageWorld),
		  registry(definitions),
		  rooms(roomCache),
		  claims(claimIndex),
		  self(asker),
		  running(runningGoal) {}

	const OpenStorage::Room& OpenStorage::roomIn(EntityID container, uint32_t item) {
		const auto [at, isNew] = asked.try_emplace({container, item});
		Room& room = at->second;
		if (!isNew) {
			return room;
		}
		const GoalTask* root = GoalTaskRegistry::Get().getGoalByDestination(container);
		if (root == nullptr || root->owner != GoalOwner::StorageGoalSystem || root->status != GoalStatus::Available ||
			world.hasComponent<Packaged>(container)) {
			return room;
		}
		const StorageLevel level = storageLevelOf(world, registry, container, item);
		const Moving	   arriving = arrivingAt(claims, registry, level, root->id, item, self);
		if (level.room(arriving) > 0 && rooms.roomNetOfInbound(world, registry, claims, self, container, item) > 0) {
			room.root = root;
			// Somebody's own container asks nothing of the colony.
			room.isShort = ownerOf(world, container) == kInvalidEntity && level.shortage(arriving) > 0;
			room.missingShare = room.isShort ? level.missingShare(arriving) : 0.0F;
		}
		return room;
	}

	std::vector<OpenStorage::Way> OpenStorage::waysFor(EntityID thing, EntityID source, std::span<const StorageChoice> choices) {
		const uint32_t			   item = registry.getDefNameId(world.getComponent<UniqueItem>(thing)->defName);
		std::vector<StorageChoice> open;
		for (StorageChoice choice : choices) {
			const Room& room = roomIn(choice.container, item);
			if (room.root == nullptr) {
				continue;
			}
			const bool refilling = running != nullptr && running->uniqueItem == thing && running->rootGoalId == room.root->id && running->refills &&
								   ownerOf(world, choice.container) == kInvalidEntity;
			choice.isShort = room.isShort || refilling;
			choice.missingShare = room.missingShare;
			if (mayPull(world, registry, thing, source, choice.container, choice.isShort, {.index = &claims, .self = self})) {
				open.push_back(choice);
			}
		}
		rankStorage(open);
		std::vector<Way> ways;
		for (const StorageChoice& choice : open) {
			ways.push_back({.root = roomIn(choice.container, item).root, .choice = choice});
		}
		return ways;
	}

	std::vector<queries::KnownStorageContainer> collectReachableStores(World& world, const assets::AssetRegistry& registry) {
		ColonyStorageKnowledge						knowledge;
		std::vector<queries::KnownStorageContainer> stores;
		listStorageContainers(world, registry, knowledge, stores);
		std::erase_if(stores, [](const queries::KnownStorageContainer& stored) {
			return stored.owner != kInvalidEntity || stored.packaged || stored.nowhereToStand || stored.quantity == 0;
		});
		return stores;
	}

	std::vector<queries::KnownStorageContainer> collectPullableStores(World& world, const assets::AssetRegistry& registry) {
		std::vector<queries::KnownStorageContainer> stores = collectReachableStores(world, registry);
		// Container by container, so each one's categories are counted once.
		EntityID					  counted = kInvalidEntity;
		std::optional<CategoryTotals> totals;
		for (queries::KnownStorageContainer& stored : stores) {
			if (stored.storageContainer != counted) {
				counted = stored.storageContainer;
				totals.reset();
			}
			stored.quantity = unitsAboveMinimum(world, registry, stored.storageContainer, stored.item, stored.quantity, {}, &totals);
		}
		std::erase_if(stores, [](const queries::KnownStorageContainer& stored) { return stored.quantity == 0; });
		return stores;
	}

	void forgetGone(World& world, Memory& memory, world::WorldPoint at, uint32_t defNameId) {
		memory.forgetWorldEntity(at, defNameId);
		if (!assets::AssetRegistry::Get().hasCapability(defNameId, assets::CapabilityType::Carryable)) {
			return;
		}
		const auto remembered = [&](const PlaceKey& key) {
			for (auto [colonist, other, member] : colonyMemories(world)) {
				if (other.getWorldEntity(key) != nullptr) {
					return true;
				}
			}
			return false;
		};
		// Swept before the new one is noted, or at the cap one of no use would push out one that is.
		for (auto [holder, held, member] : colonyMemories(world)) {
			std::erase_if(held.knownGone, [&](const PlaceKey& key) { return !remembered(key); });
		}
		if (const PlaceKey key = placeKey(at, defNameId); remembered(key)) {
			memory.noteGone(key);
		}
	}

	std::unordered_set<PlaceKey> collectKnownGone(World& world) {
		std::unordered_set<PlaceKey> gone;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			gone.insert(memory.knownGone.begin(), memory.knownGone.end());
		}
		return gone;
	}

	std::unordered_set<uint32_t> collectLooseSources(World& world, const std::unordered_set<PlaceKey>& knownGone) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const auto*					 actions = world.tryGetSystem<ActionSystem>();
		const LoosePileIndex*		 piles = actions != nullptr ? &actions->loosePiles() : nullptr;
		std::unordered_set<uint32_t> loose;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			for (const uint32_t item : memory.definitionsWith(assets::CapabilityType::Carryable)) {
				if (loose.contains(item)) {
					continue;
				}
				// Counted goods are always shared. What he remembers and has gone still counts, as he will walk there for it.
				const bool ownable = piles != nullptr && canHaveOwner(registry.getDefinitionById(item));
				const bool shared = (!ownable && knownGone.empty()) || std::ranges::any_of(memory.rememberedOfDefinition(item)->keys, [&](const PlaceKey& key) {
					const world::WorldPoint at = memory.getWorldEntity(key)->position;
					if (knownGone.contains(key) && (piles == nullptr || piles->any(world, item, at) == kInvalidEntity)) {
						return false;
					}
					return !ownable || piles->mayHoldShared(world, item, at);
				});
				if (shared) {
					loose.insert(item);
				}
			}
		}
		return loose;
	}

	bool isKnownAt(World& world, const assets::AssetRegistry& registry, ColonyStorageKnowledge& knowledge, const ItemWhere& where, uint32_t item) {
		if (where.place == ItemPlace::Pile) {
			return isRemembered(world, where.holder, item);
		}
		return world.hasComponent<StorageConfiguration>(where.holder) && !world.hasComponent<Packaged>(where.holder) &&
			   knowledge.knows(world, registry, where.holder) && !nowhereToStand(world, where.holder);
	}

	std::unordered_set<uint32_t> collectOwnedToHaul(World& world, const assets::AssetRegistry& registry, EntityID destination) {
		std::unordered_set<uint32_t> items;
		ColonyStorageKnowledge		 knowledge;
		forEachPlacedStack(world, [&](const PlacedStack& stack) {
			const EntityID owner = ownerOf(world, stack.uniqueItem);
			if (owner == kInvalidEntity || world.hasComponent<LaidByPack>(stack.uniqueItem) || isInClothesSteps(world, owner, stack.uniqueItem) ||
				!containerTakes(world, destination, stack.uniqueItem)) {
				return;
			}
			const uint32_t item = registry.getDefNameId(stack.defName);
			const EntityID source = stack.place == ItemPlace::Pile ? kInvalidEntity : stack.holder;
			if (!items.contains(item) && isKnownAt(world, registry, knowledge, {.holder = stack.holder, .place = stack.place}, item) &&
				mayPull(world, registry, stack.uniqueItem, source, destination, storageLevelOf(world, registry, destination, item).shortage() > 0)) {
				items.insert(item);
			}
		});
		return items;
	}

	std::vector<EntityID> ownersOfEveryKnown(World& world, const assets::AssetRegistry& registry, uint32_t item) {
		const std::string&	   name = registry.getDefName(item);
		ColonyStorageKnowledge knowledge;
		std::vector<EntityID>  owners;
		bool				   anyShared = false;
		if (!canHaveOwner(registry.getDefinitionById(item))) {
			return owners;
		}
		const auto known = [&](const PlacedStack& stack) {
			if (stack.place == ItemPlace::Pile) {
				return isRemembered(world, stack.holder, item);
			}
			return world.hasComponent<ColonyMember>(stack.holder) || world.hasComponent<LaidByPack>(stack.holder) ||
				   (world.hasComponent<StorageConfiguration>(stack.holder) && knowledge.knows(world, registry, stack.holder));
		};
		forEachPlacedStack(world, [&](const PlacedStack& stack) {
			if (stack.defName == name && !anyShared && known(stack)) {
				const EntityID owner = ownerOf(world, stack.uniqueItem);
				anyShared = owner == kInvalidEntity;
				owners.push_back(owner);
			}
		});
		return anyShared ? std::vector<EntityID>{} : owners;
	}

	std::unordered_set<uint32_t> collectColonyStock(World& world, const assets::AssetRegistry& registry, const std::unordered_set<PlaceKey>& knownGone) {
		std::unordered_set<uint32_t> stock = collectLooseSources(world, knownGone);
		for (const queries::KnownStorageContainer& stored : collectReachableStores(world, registry)) {
			// Only what can be carried is fetched.
			if (registry.hasCapability(stored.item, assets::CapabilityType::Carryable)) {
				stock.insert(stored.item);
			}
		}
		return stock;
	}

} // namespace ecs
