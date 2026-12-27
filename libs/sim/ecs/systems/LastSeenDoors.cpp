#include "LastSeenDoors.h"

#include "DoorSystem.h"

#include <cstddef>

namespace ecs {

	void LastSeenDoors::see(construction::OpeningId door, bool isOpenNow) {
		const bool changed = isOpenNow ? open.insert(door).second : open.erase(door) > 0;
		if (changed) {
			++changes;
		}
	}

	void LastSeenDoors::forgetGone(const DoorSystem& doors) {
		const std::size_t gone = std::erase_if(open, [&doors](construction::OpeningId door) { return !doors.stateOf(door).has_value(); });
		if (gone > 0) {
			++changes;
		}
	}

} // namespace ecs
