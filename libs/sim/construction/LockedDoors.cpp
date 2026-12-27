#include "LockedDoors.h"

#include "OpeningGeometry.h"

#include <algorithm>

namespace construction {

	void LockedDoors::refresh(const ConstructionWorld& world) {
		if (isCurrent(world)) {
			return;
		}
		version = world.version();
		settingVersion = world.doorSettingVersion();
		doors.clear();
		for (const Opening& opening : world.openings()) {
			if (opening.setting == DoorSetting::LockedClosed && opening.state == FoundationState::Built && isDoor(opening)) {
				doors.push_back(opening.id);
			}
		}
		std::ranges::sort(doors);
	}

} // namespace construction
