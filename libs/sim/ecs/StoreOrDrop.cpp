#include "StoreOrDrop.h"

#include "ColonyClothing.h"
#include "EntityPosition.h"
#include "InventoryMass.h"
#include "Ownership.h"
#include "StorageChanges.h"
#include "UniqueItems.h"
#include "WhereItGoes.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Packaged.h"
#include "components/StorageConfiguration.h"
#include "components/Transform.h"
#include "components/WorkQueue.h"
#include "systems/NavigationSystem.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	uint32_t storageRoomFor(
		const StorageConfiguration& config,
		const Inventory&			inventory,
		const std::string&			defName,
		assets::ItemCategory		category
	) {
		if (!config.acceptsItem(defName, category)) {
			return 0;
		}
		const uint32_t physical = inventory.addableCount(defName);
		const uint32_t maxAmount = config.getMaxAmountFor(defName, category);
		if (maxAmount == 0) {
			return physical;
		}
		const uint32_t held = inventory.getQuantity(defName);
		const uint32_t underMax = maxAmount > held ? maxAmount - held : 0U;
		return std::min(physical, underMax);
	}

	uint32_t storeOrDrop(
		World& world, Goods goods, world::WorldPoint position, const DropResourceCallback& drop,
		const std::function<void(EntityID container)>& stored
	) {
		if (goods.empty()) {
			return 0;
		}

		const std::string defName = goods.defName();
		const uint32_t	  quantity = goods.quantity();
		// Reach is a straight arm's length, so a built wall between the colonist and the storage container
		// rules the storage container out. A built door or window is a gap in one.
		const auto* navigation = world.tryGetSystem<NavigationSystem>();
		const auto	behindWall = [&](world::WorldPoint at) {
			 return navigation != nullptr && navigation->wallBlocksReach(position, at);
		};
		const auto putIn = [&](EntityID container, Goods some) {
			const uint32_t				offered = some.quantity();
			const std::vector<EntityID> items(some.uniqueItems().begin(), some.uniqueItems().end());
			Goods						left = world.getComponent<Inventory>(container)->addItem(std::move(some));
			if (left.quantity() < offered) {
				storageChanged(world);
				for (const EntityID item : items) {
					garmentMoved(world, item);
					rememberOwnTool(world, item);
				}
				if (stored) {
					stored(container);
				}
			}
			LOG_DEBUG(
				Engine,
				"[Action] Stored %u x %s in storage %llu within reach",
				offered - left.quantity(),
				defName.c_str(),
				static_cast<unsigned long long>(container)
			);
			return left;
		};
		const auto* def = assets::AssetRegistry::Get().getDefinition(defName);
		if (anyOwned(world, goods)) {
			Goods nowhere;
			while (!goods.empty()) {
				Goods		   one = goods.split(1);
				const EntityID container =
					bestStorageFor(world, one.uniqueItems().front(), kInvalidEntity, position, kStoreWithinReachMeters, [&](EntityID each) {
						return !behindWall(world.getComponent<Location>(each)->point);
					});
				nowhere.join(container != kInvalidEntity ? putIn(container, std::move(one)) : std::move(one));
			}
			goods.join(std::move(nowhere));
		} else if (def != nullptr) {
			struct Candidate {
				float	 meters = 0.0F;
				EntityID entity = kInvalidEntity;
				uint32_t room = 0;
			};
			std::vector<Candidate> inReach;
			for (auto [entity, config, inventory, location] : world.view<StorageConfiguration, Inventory, Location>()) {
				// A packaged storage container isn't set down yet and a station's store only takes its recipe's bill.
				if (world.hasComponent<Packaged>(entity) || world.hasComponent<WorkQueue>(entity) || ownerOf(world, entity) != kInvalidEntity) {
					continue;
				}
				const float meters = metersApart(position, location.point);
				if (meters > kStoreWithinReachMeters) {
					continue;
				}
				if (behindWall(location.point)) {
					continue;
				}
				const uint32_t room = storageRoomFor(config, inventory, defName, def->category);
				if (room > 0) {
					inReach.push_back({meters, entity, room});
				}
			}
			std::sort(inReach.begin(), inReach.end(), [](const Candidate& a, const Candidate& b) {
				return a.meters != b.meters ? a.meters < b.meters : a.entity < b.entity;
			});
			for (const Candidate& container : inReach) {
				if (goods.empty()) {
					break;
				}
				goods.join(putIn(container.entity, goods.split(container.room)));
			}
		}

		const uint32_t remaining = goods.quantity();
		if (remaining > 0) {
			if (drop) {
				drop(std::move(goods), position, position);
			} else {
				LOG_WARNING(Engine, "[Action] Cannot drop %u x %s - drop callback not configured (lost)", remaining, defName.c_str());
				spend(world, std::move(goods));
			}
		}
		return quantity - remaining;
	}

	bool partWithSpareTool(
		World&										   world,
		EntityID									   colonist,
		world::WorldPoint							   position,
		const DropResourceCallback&					   drop,
		EntityID									   lifted,
		const std::function<void(EntityID container)>& stored
	) {
		Inventory&	   inventory = *world.getComponent<Inventory>(colonist);
		const EntityID spare = toolToPartWith(world, colonist, inventory, lifted);
		if (spare == kInvalidEntity) {
			return false;
		}
		LOG_INFO(
			Engine,
			"[Action] Entity %llu parts with item %llu, a spare, for its slot",
			static_cast<unsigned long long>(colonist),
			static_cast<unsigned long long>(spare)
		);
		storeOrDrop(world, takeItem(inventory, spare), position, drop, stored);
		return true;
	}

	void storeOrDropHeld(
		World&										   world,
		EntityID									   colonist,
		Goods										   goods,
		world::WorldPoint							   position,
		const DropResourceCallback&					   drop,
		const std::function<void(EntityID container)>& stored
	) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const auto*					 def = registry.getDefinition(goods.defName());
		Inventory&					 holder = *world.getComponent<Inventory>(colonist);
		const EntityID				 item = goods.uniqueItems().empty() ? kInvalidEntity : goods.uniqueItems().front();
		const bool					 garment = def != nullptr && def->garment != nullptr;
		const bool ownTool = def != nullptr && def->category == assets::ItemCategory::Tool && !itemIsTwoHand(registry, goods.defName()) &&
							 item != kInvalidEntity && ownerOf(world, item) == colonist;
		if (garment || ownTool) {
			if (!holder.hasSpace()) {
				if (const auto slot = slotToMakeWay(holder, registry)) {
					storeOrDrop(world, holder.takeFromSlot(*slot, holder.items[*slot].quantity), position, drop, stored);
				} else if (partWithSpareTool(world, colonist, position, drop, item, stored)) {
					goods = holder.stowToBelt(std::move(goods));
				}
			}
			goods = holder.addItem(std::move(goods));
		}
		if (garment) {
			goods = holder.pickUp(std::move(goods));
			assert(goods.empty() && "the hand it came from is free");
		}
		storeOrDrop(world, std::move(goods), position, drop, stored);
	}

} // namespace ecs
