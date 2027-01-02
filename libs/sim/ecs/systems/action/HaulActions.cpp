#include "../ActionSystem.h"
#include "../ConstructionSystem.h"
#include "../CraftMaterials.h"

#include "../../ColonyClothing.h"
#include "../../GoalTaskRegistry.h"
#include "../../InventoryMass.h"
#include "../../Ownership.h"
#include "../../StorageChanges.h"
#include "../../PointText.h"
#include "../../SetDown.h"
#include "../../StoreOrDrop.h"
#include "../../TakeApart.h"
#include "../../UniqueItems.h"
#include "../../WorkServices.h"
#include "../../WhereItGoes.h"
#include "../../ChunkHolding.h"
#include "../../EntityPosition.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Appearance.h"
#include "../../components/Inventory.h"
#include "../../components/Location.h"
#include "../../components/Packaged.h"
#include "../../components/StorageConfiguration.h"
#include "../../components/StructureBlueprint.h"
#include "../../components/Transform.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	bool ActionSystem::applyPut(EntityID putter, const Action& action, Inventory& inventory) {
		if (!action.hasPutReceiver()) {
			return refuseWithoutTarget(action, "put");
		}
		const auto& receiver = action.putReceiver();

		// One thing by its id goes whole, whoever's it is, and stays whose it was.
		if (receiver.uniqueItem != kInvalidEntity) {
			const auto container = static_cast<EntityID>(receiver.receiverEntityId);
			if (!holdsItem(inventory, receiver.uniqueItem) || !containerTakes(*world, container, receiver.uniqueItem)) {
				LOG_DEBUG(Engine, "[Action] %s was not put away: it is gone, or its storage container no longer takes it", receiver.itemDefName.c_str());
				return false;
			}
			Goods thing = takeItem(inventory, receiver.uniqueItem);
			thing.askedFor = false;
			[[maybe_unused]] const Goods left = world->getComponent<Inventory>(container)->addItem(std::move(thing));
			assert(left.empty() && "a storage container that takes it has room");
			storageChanged(*world);
			garmentMoved(*world, receiver.uniqueItem);
			rememberOwnTool(*world, receiver.uniqueItem);
			LOG_INFO(
				Engine, "[Action] Put %s away in storage %llu", receiver.itemDefName.c_str(), static_cast<unsigned long long>(receiver.receiverEntityId)
			);
			return true;
		}

		const auto& registry = assets::AssetRegistry::Get();
		// The goods come from wherever the colonist carries them, the pack before the hands: every reader that sized this
		// put counted both. Somebody's own item of the same kind is no part of it. Only what the receiver takes leaves him, so the rest stays in the hand or slot it is in.
		const uint32_t carried = std::min(receiver.quantity, sharedQuantity(*world, inventory, receiver.itemDefName));

		// Craft-material delivery, mirroring the build-site path: the material is MOVED from the
		// colonist's pack/hands into the crafting station's own Inventory store. The colonist's
		// pack empties; the station holds the staged materials, and the Craft action later
		// consumes them from the station (not from the colonist). What lands in the store is what the
		// Craft root's remaining need reads, so once every input is present the goal system lifts the
		// Craft goal out of Blocked, exactly as construction gates on materialsComplete().
		if (receiver.deliverToCraftStation) {
			const auto stationEntity = static_cast<EntityID>(receiver.receiverEntityId);
			auto*	   stationInv = world->getComponent<Inventory>(stationEntity);
			if (stationInv == nullptr) {
				LOG_WARNING(
					Engine,
					"[Action] Craft delivery of %s: station %llu has no Inventory store, items kept in pack",
					receiver.itemDefName.c_str(),
					static_cast<unsigned long long>(receiver.receiverEntityId)
				);
				return false;
			}
			if (isOrderedApart(*world, stationEntity)) {
				return false;
			}

			// Meter the deposit to the station's REMAINING recipe need (same invariant as a build
			// site's StructureBlueprint::remaining()): the store only ever accumulates up to exactly
			// the recipe's bill of materials, never a surplus. A colonist who cut more than the recipe
			// needs (a Reed yields up to 3 Plant Fiber, the recipe wants 1) deposits only the
			// shortfall and keeps the rest on himself. Banking the excess would masquerade as
			// available stock for later crafts and mis-route their provisioning.
			const uint32_t added = std::min(
				{carried,
				 craftStationNeed(*world, stationEntity, registry.getDefNameId(receiver.itemDefName)),
				 stationInv->addableCount(receiver.itemDefName)}
			);
			if (added == 0) {
				LOG_DEBUG(Engine, "[Action] Craft deposit skipped: no %s carried, or station %llu has no need of it or no room for it",
					receiver.itemDefName.c_str(), static_cast<unsigned long long>(stationEntity));
				return false;
			}
			Goods goods = removeShared(*world, inventory, receiver.itemDefName, added);
			goods.askedFor = false;
			static_cast<void>(stationInv->addItem(std::move(goods)));
			settleMaterial(*world, stationEntity, registry.getDefNameId(receiver.itemDefName));

			LOG_INFO(
				Engine,
				"[Action] Delivered %u x %s into crafting station %llu (now in station store)",
				added,
				receiver.itemDefName.c_str(),
				static_cast<unsigned long long>(receiver.receiverEntityId)
			);
			return true;
		}

		if (carried == 0) {
			LOG_WARNING(Engine, "[Action] Deposit failed: %s not in inventory", receiver.itemDefName.c_str());
			return false;
		}
		const auto storageEntity = static_cast<EntityID>(receiver.receiverEntityId);

		// A build site (blueprint) holds no Inventory: the material is recorded straight onto
		// the blueprint's delivered[] manifest, capped at its requirement. A storage container
		// owns an Inventory and the goods land there. These are the only two deposit targets.
		if (auto* blueprint = world->getComponent<StructureBlueprint>(storageEntity)) {
			// A cancelled plan's entity outlives its cancel to the end of the update, and what it took by then would go with it.
			// A building being torn down gives back only part of what it holds.
			if (blueprint->demolishing) {
				LOG_DEBUG(
					Engine, "[Action] Build site %llu is cancelled or ordered down, so %s stays carried",
					static_cast<unsigned long long>(receiver.receiverEntityId), receiver.itemDefName.c_str()
				);
				return false;
			}
			const uint32_t recorded = blueprint->recordDelivery(receiver.itemDefName, carried);
			spend(*world, removeShared(*world, inventory, receiver.itemDefName, recorded));
			if (auto* sites = world->tryGetSystem<ConstructionSystem>(); sites != nullptr && recorded > 0 && blueprint->materialsComplete()) {
				sites->materialsDelivered(storageEntity);
			}
			LOG_INFO(
				Engine,
				"[Action] Delivered %u x %s to build site %llu (recorded on manifest)",
				recorded,
				receiver.itemDefName.c_str(),
				static_cast<unsigned long long>(receiver.receiverEntityId)
			);
			return recorded > 0;
		}
		if (ownerOf(*world, storageEntity) != kInvalidEntity) {
			LOG_DEBUG(
				Engine, "[Action] Storage container %llu is somebody's now, so %s stays carried",
				static_cast<unsigned long long>(receiver.receiverEntityId), receiver.itemDefName.c_str()
			);
			return false;
		}
		if (auto* storageInv = world->getComponent<Inventory>(storageEntity)) {
			// A storage container takes what its configuration still wants, never past an item's configured max, and
			// what fits; the colonist keeps the rest.
			uint32_t added = std::min(carried, storageInv->addableCount(receiver.itemDefName));
			if (const auto* config = world->getComponent<StorageConfiguration>(storageEntity)) {
				const auto* itemDef = registry.getDefinition(receiver.itemDefName);
				added = std::min(
					added,
					storageRoomFor(
						*config, *storageInv, receiver.itemDefName, itemDef != nullptr ? itemDef->category : assets::ItemCategory::None
					)
				);
			}
			if (added > 0) {
				Goods						goods = removeShared(*world, inventory, receiver.itemDefName, added);
				const std::vector<EntityID> items(goods.uniqueItems().begin(), goods.uniqueItems().end());
				goods.askedFor = false;
				static_cast<void>(storageInv->addItem(std::move(goods)));
				storageChanged(*world);
				for (const EntityID item : items) {
					garmentMoved(*world, item);
				}
			}
			LOG_INFO(
				Engine,
				"[Action] Deposited %u of %u x %s into storage %llu",
				added,
				carried,
				receiver.itemDefName.c_str(),
				static_cast<unsigned long long>(receiver.receiverEntityId)
			);
			return added > 0;
		}
		LOG_DEBUG(
			Engine, "[Action] Deposit target %llu not found, the goods stay carried", static_cast<unsigned long long>(receiver.receiverEntityId)
		);
		return false;
	}

	bool ActionSystem::liftPackaged(EntityID taker, const Action& action, Inventory& inventory) {
		const auto& lifted = action.packagedThing();
		const auto	packagedEntity = static_cast<EntityID>(lifted.packagedEntityId);
		const auto* packaged = world->getComponent<Packaged>(packagedEntity);
		// It can be ordered taken apart while he is lifting it.
		if (packaged == nullptr || packaged->beingCarried || isOrderedApart(*world, packagedEntity)) {
			return false;
		}

		// Hand clearing: stow items to backpack, drop if can't fit
		clearHandsForTwoHandedPickup(taker, inventory, action.targetPosition);
		if (!inventory.hasHandsFree(2)) {
			LOG_DEBUG(Engine, "[Action] No room for the clothes in hand, so the crate stays");
			return false;
		}

		// Mark the entity as being carried, so nobody else lifts it or takes it to lie there; fetched again, since clearing
		// the hands may have put goods into the world.
		world->getComponent<Packaged>(packagedEntity)->beingCarried = true;
		inventory.carryingPackagedEntity = lifted.packagedEntityId;

		// Put the entity's defName in both hands (for UI display)
		auto* appearance = world->getComponent<Appearance>(packagedEntity);
		if (appearance != nullptr && !appearance->defName.empty()) {
			inventory.leftHand = ItemStack{appearance->defName, 1};
			inventory.rightHand = ItemStack{appearance->defName, 1};
			LOG_INFO(
				Engine,
				"[Action] Picked up %s (entity %llu) - now carrying in both hands",
				appearance->defName.c_str(),
				static_cast<unsigned long long>(lifted.packagedEntityId)
			);
		} else {
			LOG_WARNING(
				Engine,
				"[Action] Could not set hands: appearance=%p, defName=%s",
				static_cast<void*>(appearance),
				appearance ? appearance->defName.c_str() : "(null)"
			);
		}
		return true;
	}

	bool ActionSystem::applyInstall(const Action& action, Inventory& inventory) {
		if (!action.hasPackagedThing()) {
			return refuseWithoutTarget(action, "install");
		}
		const auto& installed = action.packagedThing();

		// Get the packaged entity
		auto packagedEntity = static_cast<EntityID>(installed.packagedEntityId);

		// Release the thing from the hands only when this colonist carried it. One already standing at its spot is not
		// fetched (the placing chain's `have` is met), so the hands never held it and may hold something else (an axe),
		// which survives the install. carryingPackagedEntity, set only by a lift, is the authoritative carry state.
		const bool carried = inventory.carryingPackagedEntity.has_value()
							 && inventory.carryingPackagedEntity.value() == installed.packagedEntityId;

		// The player took its spot back, or chose another spot or turn, while he was setting it up: it stays a crate, beside
		// him if he carried it, and a new placement is offered as any is.
		if (const auto* packaged = world->getComponent<Packaged>(packagedEntity);
			packaged != nullptr && (packaged->targetPosition != installed.targetPosition || packaged->targetRotation != installed.targetRotation)) {
			if (carried) {
				setDownPackage(*world, inventory, action.startPosition, onSetDownSpot);
			}
			return false;
		}
		// Something was put on its spot meanwhile: it waits as a crate until that is carried off.
		if (auto* constructionSystem = world->tryGetSystem<ConstructionSystem>(); constructionSystem != nullptr &&
			world->hasComponent<Packaged>(packagedEntity) && !constructionSystem->followPlacement(packagedEntity)) {
			if (carried) {
				setDownPackage(*world, inventory, action.startPosition, onSetDownSpot);
			}
			return false;
		}
		if (carried) {
			if (!inventory.leftHand.has_value() && !inventory.rightHand.has_value()) {
				LOG_WARNING(
					Engine,
					"[Action] Colonist installed a packaged thing he carried, but his hands were already empty - its lift may have failed"
				);
			}
			inventory.carryingPackagedEntity.reset();
			inventory.leftHand.reset();
			inventory.rightHand.reset();
		}

		// A package gone, or already placed by someone else, is not placed again.
		if (!world->hasComponent<Packaged>(packagedEntity)) {
			LOG_WARNING(
				Engine,
				"[Action] Packaged entity %llu is gone or already placed at placement time",
				static_cast<unsigned long long>(installed.packagedEntityId)
			);
			return false;
		}
		install(*world, packagedEntity, installed.targetPosition, installed.targetRotation);
		LOG_INFO(
			Engine,
			"[Action] Placed entity %llu at %s",
			static_cast<unsigned long long>(installed.packagedEntityId),
			pointText(installed.targetPosition).c_str()
		);
		return true;
	}

	void ActionSystem::clearHandItem(
		EntityID				  colonist,
		std::optional<ItemStack>& handSlot,
		Inventory&				  inventory,
		world::WorldPoint		  dropPosition,
		const char*				  handName
	) {
		if (!handSlot.has_value()) {
			return;
		}

		// Check if item can go in backpack (1-handed items only)
		const std::string itemName = handSlot->defName;
		const bool		  canBackpack = !ecs::itemIsTwoHand(assets::AssetRegistry::Get(), itemName);
		Goods			  held = liftFrom(handSlot, handSlot->quantity);
		const uint32_t	  quantity = held.quantity();

		if (canBackpack) {
			// One-hand item: a tool or a garment tries the belt first, then the backpack, then drop.
			// A single belt slot holds one item; only attempt it for the common quantity-1 hand stack.
			if (quantity == 1 && ecs::hangsOnBelt(assets::AssetRegistry::Get(), itemName)) {
				held = inventory.stowToBelt(std::move(held));
				if (held.empty()) {
					LOG_DEBUG(Engine, "[Action] Stowed %s from %s hand to belt", itemName.c_str(), handName);
					return;
				}
			}

			// Try to stow in backpack
			held = inventory.addItem(std::move(held));
			if (held.empty()) {
				LOG_DEBUG(Engine, "[Action] Stowed %u x %s from %s hand to backpack", quantity, itemName.c_str(), handName);
				return;
			}
		}
		// The backpack is full, or a 2-handed item that can't be packed: put away or drop what is left
		LOG_DEBUG(
			Engine, "[Action] Got rid of %u x %s from %s hand (%s)", held.quantity(), itemName.c_str(), handName,
			canBackpack ? "backpack full" : "2-handed item"
		);
		ecs::storeOrDropHeld(*world, colonist, std::move(held), dropPosition, m_onDropResource);
	}

	void ActionSystem::stowHeldToolsForArmful(EntityID colonist, Inventory& inventory, world::WorldPoint dropPosition) {
		// A held one-hand tool blocks a two-hand armful (both hands needed). Move it out of the way
		// (belt -> pack -> storage within reach -> drop). A tool is quantity 1, so a drop is a
		// single loose axe at the colonist's feet.
		ecs::stowHeldOneHandItemsToFreeHands(inventory, assets::AssetRegistry::Get(), [this, colonist, dropPosition](Goods goods) {
			ecs::storeOrDropHeld(*world, colonist, std::move(goods), dropPosition, m_onDropResource);
		});
	}

	void ActionSystem::setDownForSleep(const ChainActor& actor) {
		Inventory& inventory = actor.inventory;
		setDownPackage(*world, inventory, actor.position, onSetDownSpot);
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		if (!inventory.leftHand.has_value() || !ecs::itemIsTwoHand(registry, inventory.leftHand->defName)) {
			return;
		}
		const std::string armful = inventory.leftHand->defName;
		Goods			  goods = inventory.putDown(armful);
		goods.boundFor = containerBoundFor(actor.task, registry.getDefNameId(armful));
		ecs::storeOrDrop(*world, std::move(goods), actor.position, m_onDropResource);
		actor.task.discardRecord(registry.getDefNameId(armful));
	}

	void ActionSystem::clearHandsForTwoHandedPickup(EntityID colonist, Inventory& inventory, world::WorldPoint dropPosition) {
		// A two-hand armful mirrors one stack across both hands; clearing each hand
		// independently would get rid of it twice. Handle the mirror once: put the whole
		// armful away (or drop it as one loose pile), free both hands.
		if (inventory.leftHand.has_value() && inventory.rightHand.has_value()
			&& inventory.leftHand->defName == inventory.rightHand->defName
			&& ecs::itemIsTwoHand(assets::AssetRegistry::Get(), inventory.leftHand->defName)) {
			const uint32_t item = assets::AssetRegistry::Get().getDefNameId(inventory.leftHand->defName);
			Goods		   armful = inventory.putDown();
			if (const Task* task = world->getComponent<Task>(colonist)) {
				armful.boundFor = containerBoundFor(*task, item);
			}
			ecs::storeOrDrop(*world, std::move(armful), dropPosition, m_onDropResource);
			return;
		}
		clearHandItem(colonist, inventory.leftHand, inventory, dropPosition, "left");
		clearHandItem(colonist, inventory.rightHand, inventory, dropPosition, "right");
	}

} // namespace ecs
