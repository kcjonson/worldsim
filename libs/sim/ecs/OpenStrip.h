#pragma once

// A strip of a field with ground left to work (StripSystem keeps them, and a query picks one).

#include <fields/StripKey.h>
#include <world/coordinates/WorldPoint.h>

namespace ecs {

	struct OpenStrip {
		fields::StripKey  key;
		world::WorldPoint firstEnd; // of its open ground along the row, in the middle of it across
		world::WorldPoint lastEnd;
		float			  squareMeters = 0.0F;	// of its open ground
		float			  storageMeters = 0.0F; // from the nearer end to the nearest shared storage container; 0 with none
	};

} // namespace ecs
