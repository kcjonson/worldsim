#include "world/Surface.h"

namespace world {

	int surfaceStackLevel(uint8_t surfaceId) {
		for (size_t level = 0; level < kSurfacesByLevel.size(); ++level) {
			if (static_cast<uint8_t>(kSurfacesByLevel[level]) == surfaceId) {
				return static_cast<int>(level) + 1;
			}
		}
		return 0;
	}

} // namespace world
