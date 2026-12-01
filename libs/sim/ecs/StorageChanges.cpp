#include "StorageChanges.h"

#include "World.h"
#include "systems/AIDecisionSystem.h"

namespace ecs {

	void storageChanged(World& world) {
		if (auto* decisions = world.tryGetSystem<AIDecisionSystem>()) {
			decisions->storageChanged();
		}
	}

} // namespace ecs
