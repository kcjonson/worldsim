#include "WhereItGoes.h"

#include "EntityPosition.h"
#include "InventoryMass.h"
#include "Ownership.h"
#include "StoreOrDrop.h"
#include "TakeApart.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/ClothesChange.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Packaged.h"
#include "components/ResourceStack.h"
#include "components/StorageConfiguration.h"
#include "components/UniqueItem.h"
#include "components/WorkQueue.h"
#include "systems/AIDecisionSystem.h"
#include "systems/ColonyStock.h"
#include "systems/PlacedItemSystem.h"
#include "systems/StripSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/PriorityConfig.h>
#include <assets/figure/FigureGarments.h>

#include <algorithm>
#include <tuple>

namespace ecs {

	namespace {
		[[nodiscard]] const assets::GarmentDef* garmentOf(const World& world, EntityID item) {
			const auto* thing = world.getComponent<UniqueItem>(item);
			const auto* definition = thing != nullptr ? assets::AssetRegistry::Get().getDefinition(thing->defName) : nullptr;
			return definition != nullptr ? definition->garment.get() : nullptr;
		}

		/// Whether something else `colonist` carries, wears, or is to put on fills a slot `item` does.
		[[nodiscard]] bool slotTaken(const World& world, EntityID colonist, const Inventory& inventory, EntityID item) {
			const assets::GarmentDef* garment = garmentOf(world, item);
			const auto				  clashes = [&](EntityID other) {
				   const assets::GarmentDef* otherGarment = other != item ? garmentOf(world, other) : nullptr;
				   return garment != nullptr && otherGarment != nullptr && assets::clashingPlace(*garment, *otherGarment).has_value();
			};
			bool taken = false;
			forEachStackIn(colonist, inventory, [&](const PlacedStack& stack) { taken = taken || clashes(stack.uniqueItem); });
			const auto* change = world.getComponent<ClothesChange>(colonist);
			return taken || (change != nullptr && std::ranges::any_of(change->steps, [&](const ClothesStep& step) {
								 return step.kind == ClothesStep::Kind::PutOn && clashes(step.item);
							 }));
		}

		/// Whether the pack has a slot for `item` and they can bear its weight; one on the belt stays there.
		[[nodiscard]] bool roomOnThem(const Inventory& inventory, EntityID item, const std::string& defName) {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			const auto					 isIt = [item](const auto& slot) { return slot.has_value() && slot->uniqueItem == item; };
			if (std::ranges::any_of(inventory.belt, isIt)) {
				return true;
			}
			const bool inPack = std::ranges::find(inventory.items, item, &ItemStack::uniqueItem) != inventory.items.end();
			if (!inPack && !inventory.canAdd(defName)) {
				return false;
			}
			// What is in the hands or the pack is in the weight they carry already.
			const bool counted = inPack || isIt(inventory.leftHand) || isIt(inventory.rightHand);
			return carriedCargoMassKg(inventory, registry) + (counted ? 0.0F : registry.getItemMassKg(defName)) <= inventory.carryCapacityKg;
		}

		/// Its id last, so the pick doesn't hang on the order they are walked in.
		[[nodiscard]] std::tuple<float, float, EntityID> byWorth(const StorageChoice& choice) {
			return {-choice.worth, choice.meters, choice.container};
		}

		/// Whether `container` is set down, set to take `defName`, and has room for it, whoever's the two are.
		[[nodiscard]] bool hasRoomFor(const World& world, EntityID container, const std::string& defName) {
			const auto* config = world.getComponent<StorageConfiguration>(container);
			const auto* store = world.getComponent<Inventory>(container);
			// A packaged storage container isn't set down yet, one ordered taken apart is emptied, and a station's store only
			// takes its recipe's bill.
			if (config == nullptr || store == nullptr || world.hasComponent<Packaged>(container) || isOrderedApart(world, container) ||
				world.hasComponent<WorkQueue>(container)) {
				return false;
			}
			const auto* definition = assets::AssetRegistry::Get().getDefinition(defName);
			return definition != nullptr && storageRoomFor(*config, *store, defName, definition->category) > 0;
		}
	} // namespace

	bool containerTakes(const World& world, EntityID container, EntityID item) {
		const auto* thing = world.getComponent<UniqueItem>(item);
		const EntityID owner = ownerOf(world, container);
		return thing != nullptr && (owner == kInvalidEntity || owner == ownerOf(world, item)) && hasRoomFor(world, container, thing->defName);
	}

	bool isAwaitedInStorage(const World& world, const ResourceStack& pile, uint32_t defNameId) {
		const auto* strips = world.tryGetSystem<StripSystem>();
		return pile.askedFor || (strips != nullptr && strips->isSeedAwaited(defNameId));
	}

	bool isInHaulingReach(float meters, bool isNeeded) {
		return meters <= (isNeeded ? kWorkDistanceLimitMeters : assets::PriorityConfig::Get().getStockingMeters());
	}

	std::vector<StorageTaking> storageTaking(const World& world, uint32_t defNameId) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const std::string&			 defName = registry.getDefName(defNameId);
		std::vector<StorageTaking>	 places;
		world.visitEach<StorageConfiguration>([&](EntityID container, const StorageConfiguration&) {
			const auto* at = world.getComponent<Location>(container);
			if (at != nullptr && ownerOf(world, container) == kInvalidEntity && hasRoomFor(world, container, defName) &&
				!nowhereToStand(world, container)) {
				places.push_back({
					.container = container,
					.at = at->point,
					.isShort = storageLevelOf(world, registry, container, defNameId).shortage() > 0,
				});
			}
			return true;
		});
		return places;
	}

	void rankStorage(std::vector<StorageChoice>& choices) {
		std::ranges::sort(choices, {}, [](const StorageChoice& choice) {
			return std::tuple(!choice.own, !choice.own && !choice.isShort, byWorth(choice));
		});
		std::vector<StorageChoice> ranked;
		ranked.reserve(choices.size());
		const auto firstShared = std::ranges::find(choices, false, &StorageChoice::own);
		auto	   own = choices.begin();
		auto	   shared = firstShared;
		while (own != firstShared || shared != choices.end()) {
			const bool ownNext = shared == choices.end() || (own != firstShared && byWorth(*own) < byWorth(*shared));
			ranked.push_back(ownNext ? *own++ : *shared++);
		}
		choices = std::move(ranked);
	}

	std::vector<StorageChoice> storageFor(const World& world, EntityID item, EntityID source, world::WorldPoint from, float within) {
		std::vector<StorageChoice> choices;
		const auto*				   thing = world.getComponent<UniqueItem>(item);
		if (thing == nullptr) {
			return choices;
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const uint32_t				 kind = registry.getDefNameId(thing->defName);
		world.visitEach<StorageConfiguration>([&](EntityID container, const StorageConfiguration&) {
			const auto* at = world.getComponent<Location>(container);
			const float meters = at != nullptr ? metersApart(from, at->point) : 0.0F;
			if (at == nullptr || meters > within || !containerTakes(world, container, item) || nowhereToStand(world, container)) {
				return true;
			}
			const bool isShort = storageLevelOf(world, registry, container, kind).shortage() > 0;
			if (mayPull(world, registry, item, source, container, isShort)) {
				choices.push_back({
					.container = container,
					.worth = storageWorth(world, registry, item, container, from),
					.meters = meters,
					.own = ownerOf(world, container) != kInvalidEntity,
					.isShort = isShort,
				});
			}
			return true;
		});
		rankStorage(choices);
		return choices;
	}

	EntityID
	bestStorageFor(const World& world, EntityID item, EntityID source, world::WorldPoint from, float within, const ContainerReach& admits) {
		const std::vector<StorageChoice> choices = storageFor(world, item, source, from, within);
		const auto best = std::ranges::find_if(choices, [&](const StorageChoice& choice) { return !admits || admits(choice.container); });
		return best != choices.end() ? best->container : kInvalidEntity;
	}

	PutAwayPlace whereItGoes(const World& world, EntityID colonist, EntityID item, float within, const ContainerReach& canReach) {
		const auto* inventory = world.getComponent<Inventory>(colonist);
		const auto* thing = world.getComponent<UniqueItem>(item);
		const auto* standing = world.getComponent<Location>(colonist);
		if (inventory == nullptr || thing == nullptr || standing == nullptr) {
			return {};
		}
		const bool room = ownerOf(world, item) == colonist && roomOnThem(*inventory, item, thing->defName);
		if (room && !slotTaken(world, colonist, *inventory, item)) {
			return {.kind = PutAwayPlace::Kind::OnThem};
		}
		const auto* memory = world.getComponent<Memory>(colonist);
		const auto	admits = [&](EntityID container) {
			 const auto* at = world.getComponent<Location>(container);
			 const auto* appearance = world.getComponent<Appearance>(container);
			 const bool	 known = ownerOf(world, container) != kInvalidEntity ||
								(memory != nullptr && appearance != nullptr &&
								 memory->knowsWorldEntity(at->point, assets::AssetRegistry::Get().getDefNameId(appearance->defName)));
			 return known && (!canReach || canReach(container));
		};
		if (const EntityID container = bestStorageFor(world, item, kInvalidEntity, standing->point, within, admits);
			container != kInvalidEntity) {
			return {.kind = PutAwayPlace::Kind::Container, .container = container};
		}
		return {.kind = room ? PutAwayPlace::Kind::OnThem : PutAwayPlace::Kind::Ground};
	}

} // namespace ecs
