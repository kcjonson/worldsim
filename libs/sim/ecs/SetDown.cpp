#include "SetDown.h"

#include "EntityPosition.h"
#include "PointText.h"
#include "StorageChanges.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Packaged.h"

#include <cedar/utils/Log.h>

namespace ecs {

	void setDownPackage(World& world, Inventory& inventory, world::WorldPoint at, const SetDownSpotCallback& spot) {
		if (!inventory.carryingPackagedEntity.has_value()) {
			return;
		}
		const auto				packaged = static_cast<EntityID>(*inventory.carryingPackagedEntity);
		const world::WorldPoint setDownAt = spot ? spot(at) : at;
		if (world.hasComponent<Location>(packaged)) {
			setPosition(world, packaged, setDownAt);
			storageChanged(world);
		}
		if (auto* state = world.getComponent<Packaged>(packaged)) {
			state->beingCarried = false;
		}
		inventory.carryingPackagedEntity.reset();
		inventory.leftHand.reset();
		inventory.rightHand.reset();
		LOG_INFO(Engine, "Set down packaged entity %llu at %s", static_cast<unsigned long long>(packaged), pointText(setDownAt).c_str());
	}

} // namespace ecs
