#include "StoreOrDrop.h"

#include "ColonyClothing.h"
#include "InventoryMass.h"
#include "Ownership.h"
#include "StorageChanges.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Packaged.h"
#include "components/StorageConfiguration.h"
#include "components/Transform.h"
#include "components/WorkQueue.h"
#include "systems/VisionSystem.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>
#include <vision/SightPoints.h>
#include <visibility/Visibility.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	uint32_t storageRoomFor(
		const World& world, const StorageConfiguration& config, const Inventory& inventory, const std::string& defName, assets::ItemCategory category
	) {
		if (!config.acceptsItem(defName, category)) {
			return 0;
		}
		const uint32_t physical = inventory.addableCount(defName);
		const uint32_t maxAmount = config.getMaxAmountFor(defName, category);
		if (maxAmount == 0) {
			return physical;
		}
		const uint32_t held = sharedQuantity(world, inventory, defName);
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
		// Somebody's own goes to no shared storage: it is set down, and stays his.
		const auto* def = !anyOwned(world, goods) ? assets::AssetRegistry::Get().getDefinition(defName) : nullptr;
		if (def != nullptr) {
			struct Candidate {
				float	   distSq = 0.0F;
				EntityID   entity = kInvalidEntity;
				Inventory* inventory = nullptr;
				uint32_t   room = 0;
			};
			// Reach is a straight arm's length, so a built wall between the colonist and the storage container
			// rules the storage container out. Doors and windows are gaps in the occluders, as they are for sight. The walls
			// come in the copy of sight's millimetres nearest where he stands, and each container is read there too.
			const geometry::Vec2i64				   fromMm = vision::millimetersOf(position);
			const auto							   reachMm = static_cast<std::int64_t>(std::ceil(kStoreWithinReachMeters * 1000.0F)) + 1;
			std::vector<geometry::OccluderSegment> walls;
			if (const auto* vision = world.tryGetSystem<VisionSystem>()) {
				vision->geometry().queryOccluders(fromMm, reachMm, walls);
			}

			std::vector<Candidate> inReach;
			for (auto [entity, config, inventory, location] : world.view<StorageConfiguration, Inventory, Location>()) {
				// A packaged storage container isn't set down yet and a station's store only takes its recipe's bill.
				if (world.hasComponent<Packaged>(entity) || world.hasComponent<WorkQueue>(entity)) {
					continue;
				}
				const glm::vec2 apart = world::offset(position, location.point);
				const float		distSq = apart.x * apart.x + apart.y * apart.y;
				if (distSq > kStoreWithinReachMeters * kStoreWithinReachMeters) {
					continue;
				}
				if (!walls.empty() && !geometry::hasLineOfSight(fromMm, vision::nearestCopy(vision::millimetersOf(location.point), fromMm), reachMm, walls)) {
					continue;
				}
				const uint32_t room = storageRoomFor(world, config, inventory, defName, def->category);
				if (room > 0) {
					inReach.push_back({distSq, entity, &inventory, room});
				}
			}
			std::sort(inReach.begin(), inReach.end(), [](const Candidate& a, const Candidate& b) {
				return a.distSq != b.distSq ? a.distSq < b.distSq : a.entity < b.entity;
			});
			for (const Candidate& container : inReach) {
				if (goods.empty()) {
					break;
				}
				const uint32_t before = goods.quantity();
				Goods						some = goods.split(container.room);
				const std::vector<EntityID> items(some.uniqueItems().begin(), some.uniqueItems().end());
				goods.join(container.inventory->addItem(std::move(some)));
				const uint32_t added = before - goods.quantity();
				if (added > 0) {
					storageChanged(world);
					for (const EntityID item : items) {
						garmentMoved(world, item);
					}
					if (stored) {
						stored(container.entity);
					}
				}
				LOG_DEBUG(
					Engine, "[Action] Stored %u x %s in storage %llu within reach", added, defName.c_str(), static_cast<unsigned long long>(container.entity)
				);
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

	void storeOrDropHeld(
		World& world, Inventory& holder, Goods goods, world::WorldPoint position, const DropResourceCallback& drop,
		const std::function<void(EntityID container)>& stored
	) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const auto*					 def = registry.getDefinition(goods.defName());
		if (def == nullptr || def->garment == nullptr) {
			storeOrDrop(world, std::move(goods), position, drop, stored);
			return;
		}
		if (!holder.hasSpace()) {
			if (const auto slot = slotToMakeWay(holder, registry)) {
				storeOrDrop(world, holder.takeFromSlot(*slot, holder.items[*slot].quantity), position, drop, stored);
			}
		}
		[[maybe_unused]] const Goods left = holder.pickUp(holder.addItem(std::move(goods)));
		assert(left.empty() && "the hand it came from is free");
	}

} // namespace ecs
