#include "WhereItGoes.h"

#include "InventoryMass.h"
#include "Ownership.h"
#include "StoreOrDrop.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/ClothesChange.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Packaged.h"
#include "components/StorageConfiguration.h"
#include "components/UniqueItem.h"
#include "components/WorkQueue.h"

#include <assets/AssetRegistry.h>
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
	} // namespace

	bool containerTakes(const World& world, EntityID colonist, EntityID container, EntityID item) {
		const auto* thing = world.getComponent<UniqueItem>(item);
		const auto* config = world.getComponent<StorageConfiguration>(container);
		const auto* store = world.getComponent<Inventory>(container);
		// A packaged storage container isn't set down yet, and a station's store only takes its recipe's bill.
		if (thing == nullptr || config == nullptr || store == nullptr || world.hasComponent<Packaged>(container) ||
			world.hasComponent<WorkQueue>(container)) {
			return false;
		}
		if (const EntityID owner = ownerOf(world, container); owner != kInvalidEntity && (owner != colonist || ownerOf(world, item) != owner)) {
			return false;
		}
		const auto* definition = assets::AssetRegistry::Get().getDefinition(thing->defName);
		return definition != nullptr && storageRoomFor(world, *config, *store, thing->defName, definition->category) > 0;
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
		// Theirs before shared, then the nearest, then by id so the pick doesn't hang on the order they are walked in.
		const auto*						  memory = world.getComponent<Memory>(colonist);
		const assets::AssetRegistry&	  registry = assets::AssetRegistry::Get();
		std::tuple<bool, float, EntityID> best{true, 0.0F, kInvalidEntity};
		world.visitEach<StorageConfiguration>([&](EntityID container, const StorageConfiguration&) {
			const auto* at = world.getComponent<Location>(container);
			const auto* appearance = world.getComponent<Appearance>(container);
			if (at == nullptr) {
				return true;
			}
			const bool	shared = ownerOf(world, container) == kInvalidEntity;
			const auto	apart = static_cast<float>(world::distanceMeters(standing->point, at->point));
			const bool	known = !shared || (memory != nullptr && appearance != nullptr &&
											memory->knowsWorldEntity(at->point, registry.getDefNameId(appearance->defName)));
			const std::tuple<bool, float, EntityID> candidate{shared, apart, container};
			const bool nearer = std::get<EntityID>(best) == kInvalidEntity || candidate < best;
			if (apart <= within && known && nearer && containerTakes(world, colonist, container, item) && (!canReach || canReach(container))) {
				best = candidate;
			}
			return true;
		});
		if (const EntityID container = std::get<EntityID>(best); container != kInvalidEntity) {
			return {.kind = PutAwayPlace::Kind::Container, .container = container};
		}
		return {.kind = room ? PutAwayPlace::Kind::OnThem : PutAwayPlace::Kind::Ground};
	}

} // namespace ecs
