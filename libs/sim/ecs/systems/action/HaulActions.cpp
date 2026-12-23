#include "../ActionSystem.h"

#include "../../GoalTaskRegistry.h"
#include "../../InventoryMass.h"
#include "../../StorageChanges.h"
#include "../../PointText.h"
#include "../../SetDown.h"
#include "../../StoreOrDrop.h"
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
#include <optional>
#include <utility>

namespace ecs {

	bool ActionSystem::applyPut(const Action& action, world::WorldPoint colonistPosition, Inventory& inventory) {
		if (!action.hasPutReceiver()) {
			return refuseWithoutTarget(action, "put");
		}
		const auto& receiver = action.putReceiver();

		auto&		   registry = assets::AssetRegistry::Get();
		const bool	   twoHand = ecs::itemIsTwoHand(registry, receiver.itemDefName);
		const uint32_t inHandsBefore = ecs::handHeldQuantity(inventory, receiver.itemDefName);
		// What the target does not take goes back to the colonist and never out of the world: to the hands it
		// left, then the pack, then any free hand, and what fits nowhere on him is put in storage within reach or
		// dropped where he stands.
		const auto giveBack = [&](uint32_t leftover) {
			uint32_t returned = 0;
			if (twoHand) {
				returned = ecs::addArmful(inventory, registry, receiver.itemDefName, leftover);
			} else {
				const uint32_t inHandsNow = ecs::handHeldQuantity(inventory, receiver.itemDefName);
				const uint32_t toHands = std::min(leftover, inHandsBefore > inHandsNow ? inHandsBefore - inHandsNow : 0U);
				while (returned < toHands && inventory.pickUp(receiver.itemDefName)) {
					++returned;
				}
				returned += inventory.addItem(receiver.itemDefName, leftover - returned);
				while (returned < leftover && inventory.pickUp(receiver.itemDefName)) {
					++returned;
				}
			}
			if (returned < leftover) {
				ecs::storeOrDrop(*world, receiver.itemDefName, leftover - returned, colonistPosition, m_onDropResource);
			}
		};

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

			// Meter the deposit to the station's REMAINING recipe need (same invariant as a build
			// site's StructureBlueprint::remaining()): the store only ever accumulates up to exactly
			// the recipe's bill of materials, never a surplus. A colonist who cut more than the recipe
			// needs (a Reed yields up to 3 Plant Fiber, the recipe wants 1) deposits only the
			// shortfall and keeps the rest on himself. Banking the excess would masquerade as
			// available stock for later crafts and mis-route their provisioning.
			const uint32_t carried = ecs::availableQuantity(inventory, receiver.itemDefName);
			const uint32_t toDeposit =
				std::min({receiver.quantity, carried, craftStationNeed(*world, stationEntity, registry.getDefNameId(receiver.itemDefName))});
			if (toDeposit == 0) {
				// Station already holds the full requirement for this input; keep the surplus carried.
				LOG_DEBUG(Engine, "[Action] Craft deposit skipped: station %llu already has enough %s",
					static_cast<unsigned long long>(stationEntity), receiver.itemDefName.c_str());
				return false;
			}
			const uint32_t removed = ecs::removeAvailable(inventory, receiver.itemDefName, toDeposit);
			if (removed == 0) {
				LOG_WARNING(Engine, "[Action] Craft deposit failed: %s not in inventory", receiver.itemDefName.c_str());
				return false;
			}

			// removed is already capped to the remaining recipe need, so the store has room for all
			// of it (createForStorage gives ample slots); add and credit exactly that.
			uint32_t added = stationInv->addItem(receiver.itemDefName, removed);
			if (added < removed) {
				// Defensive: store slot-limited below the metered amount. Keep the surplus carried.
				giveBack(removed - added);
				LOG_WARNING(Engine, "[Action] Craft station full: deposited %u of %u x %s", added, removed, receiver.itemDefName.c_str());
			}

			LOG_INFO(
				Engine,
				"[Action] Delivered %u x %s into crafting station %llu (now in station store)",
				added,
				receiver.itemDefName.c_str(),
				static_cast<unsigned long long>(receiver.receiverEntityId)
			);
			return added > 0;
		}

		// The goods come from wherever the colonist carries them, the pack before the hands: every reader that
		// sized this deposit counted both (availableQuantity).
		const uint32_t removed = ecs::removeAvailable(inventory, receiver.itemDefName, receiver.quantity);
		if (removed == 0) {
			LOG_WARNING(Engine, "[Action] Deposit failed: %s not in inventory", receiver.itemDefName.c_str());
			return false;
		}
		const auto storageEntity = static_cast<EntityID>(receiver.receiverEntityId);

		// A build site (blueprint) holds no Inventory: the material is recorded straight onto
		// the blueprint's delivered[] manifest, capped at its requirement. A storage container
		// owns an Inventory and the goods land there. These are the only two deposit targets.
		if (auto* blueprint = world->getComponent<StructureBlueprint>(storageEntity)) {
			const uint32_t recorded = blueprint->recordDelivery(receiver.itemDefName, removed);
			if (recorded < removed) {
				// Over the requirement: bounce the surplus back to the colonist rather than overfilling
				// the manifest.
				giveBack(removed - recorded);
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
		if (auto* storageInv = world->getComponent<Inventory>(storageEntity)) {
			// A storage container takes what its configuration still wants, never past an item's configured max, and
			// what fits; the colonist keeps the rest.
			uint32_t takes = removed;
			if (const auto* config = world->getComponent<StorageConfiguration>(storageEntity)) {
				const auto* itemDef = registry.getDefinition(receiver.itemDefName);
				takes = std::min(
					removed,
					storageRoomFor(*config, *storageInv, receiver.itemDefName, itemDef != nullptr ? itemDef->category : assets::ItemCategory::None)
				);
			}
			const uint32_t added = storageInv->addItem(receiver.itemDefName, takes);
			if (added > 0) {
				storageChanged(*world);
			}
			if (added < removed) {
				giveBack(removed - added);
				LOG_DEBUG(Engine, "[Action] Storage took %u of %u x %s; the rest stays carried", added, removed, receiver.itemDefName.c_str());
			} else {
				LOG_INFO(
					Engine,
					"[Action] Deposited %u x %s into storage %llu",
					added,
					receiver.itemDefName.c_str(),
					static_cast<unsigned long long>(receiver.receiverEntityId)
				);
			}
			return added > 0;
		}
		// Target is neither a build site nor a storage container (destroyed/gone): put the items back.
		giveBack(removed);
		LOG_WARNING(
			Engine, "[Action] Deposit target %llu not found, items returned to inventory", static_cast<unsigned long long>(receiver.receiverEntityId)
		);
		return false;
	}

	bool ActionSystem::liftPackaged(const Action& action, Inventory& inventory) {
		const auto& lifted = action.packagedThing();
		const auto	packagedEntity = static_cast<EntityID>(lifted.packagedEntityId);
		const auto* packaged = world->getComponent<Packaged>(packagedEntity);
		if (packaged == nullptr || packaged->beingCarried) {
			return false;
		}

		// Hand clearing: stow items to backpack, drop if can't fit
		clearHandsForTwoHandedPickup(inventory, action.targetPosition);

		// Mark the entity as being carried (hides from world rendering); fetched again, since clearing the hands
		// may have put goods into the world.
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
		// Position and turn both come from the task's copy of the target, so a crate re-targeted since is installed
		// at one target, never half of each.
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
		std::optional<ItemStack>& handSlot,
		Inventory&				  inventory,
		world::WorldPoint		  dropPosition,
		const char*				  handName
	) {
		if (!handSlot.has_value()) {
			return;
		}

		const auto& itemName = handSlot->defName;
		uint32_t	quantity = handSlot->quantity;

		// Check if item can go in backpack (1-handed items only)
		bool canBackpack = !ecs::itemIsTwoHand(assets::AssetRegistry::Get(), itemName);

		if (canBackpack) {
			// One-hand item: try the belt first (quick-draw tool slot), then the backpack, then drop.
			// A single belt slot holds one item; only attempt it for the common quantity-1 hand stack.
			if (quantity == 1 && inventory.stowToBelt(itemName)) {
				LOG_DEBUG(Engine, "[Action] Stowed %s from %s hand to belt", itemName.c_str(), handName);
				handSlot.reset();
				return;
			}

			// Try to stow in backpack
			uint32_t added = inventory.addItem(itemName, quantity);
			if (added == quantity) {
				LOG_DEBUG(Engine, "[Action] Stowed %u x %s from %s hand to backpack", quantity, itemName.c_str(), handName);
			} else {
				// Backpack full - put away or drop what couldn't fit
				const uint32_t toDispose = quantity - added;
				ecs::storeOrDrop(*world, itemName, toDispose, dropPosition, m_onDropResource);
				LOG_DEBUG(Engine, "[Action] Got rid of %u x %s from %s hand (backpack full)", toDispose, itemName.c_str(), handName);
			}
		} else {
			// 2-handed item in hand - can't be packed, so put away or drop
			ecs::storeOrDrop(*world, itemName, quantity, dropPosition, m_onDropResource);
			LOG_DEBUG(Engine, "[Action] Got rid of %u x %s from %s hand (2-handed item)", quantity, itemName.c_str(), handName);
		}

		handSlot.reset();
	}

	void ActionSystem::stowHeldToolsForArmful(Inventory& inventory, world::WorldPoint dropPosition) {
		// A held one-hand tool blocks a two-hand armful (both hands needed). Move it out of the way
		// (belt -> pack -> storage within reach -> drop). A tool is quantity 1, so a drop is a
		// single loose axe at the colonist's feet.
		ecs::stowHeldOneHandItemsToFreeHands(
			inventory,
			assets::AssetRegistry::Get(),
			[this, dropPosition](const std::string& defName, uint32_t count) {
				ecs::storeOrDrop(*world, defName, count, dropPosition, m_onDropResource);
			}
		);
	}

	void ActionSystem::setDownForSleep(const ChainActor& actor) {
		Inventory& inventory = actor.inventory;
		setDownPackage(*world, inventory, actor.position, onSetDownSpot);
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		if (!inventory.leftHand.has_value() || !ecs::itemIsTwoHand(registry, inventory.leftHand->defName)) {
			return;
		}
		const std::optional<ItemStack> armful = inventory.putDown(inventory.leftHand->defName);
		if (!armful.has_value()) {
			return;
		}
		ecs::storeOrDrop(*world, armful->defName, armful->quantity, actor.position, m_onDropResource);
		if (actor.task.suspended && actor.task.suspended->itemDefNameId == registry.getDefNameId(armful->defName)) {
			actor.task.discardSuspended();
		}
	}

	void ActionSystem::clearHandsForTwoHandedPickup(Inventory& inventory, world::WorldPoint dropPosition) {
		// A two-hand armful mirrors one stack across both hands; clearing each hand
		// independently would get rid of it twice. Handle the mirror once: put the whole
		// armful away (or drop it as one loose pile), free both hands.
		if (inventory.leftHand.has_value() && inventory.rightHand.has_value()
			&& inventory.leftHand->defName == inventory.rightHand->defName
			&& ecs::itemIsTwoHand(assets::AssetRegistry::Get(), inventory.leftHand->defName)) {
			const std::string defName  = inventory.leftHand->defName;
			const uint32_t	  quantity = inventory.leftHand->quantity;
			ecs::storeOrDrop(*world, defName, quantity, dropPosition, m_onDropResource);
			inventory.leftHand.reset();
			inventory.rightHand.reset();
			return;
		}
		clearHandItem(inventory.leftHand, inventory, dropPosition, "left");
		clearHandItem(inventory.rightHand, inventory, dropPosition, "right");
	}

} // namespace ecs
