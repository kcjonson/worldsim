#pragma once

// A strip of a field with ground left to work (StripSystem keeps them, and a query picks one).

#include "EntityPosition.h"

#include <fields/StripKey.h>
#include <world/coordinates/WorldPoint.h>

namespace ecs {

	struct OpenStrip {
		fields::StripKey  key;
		world::WorldPoint firstEnd; // of its open ground along the row, in the middle of it across
		world::WorldPoint lastEnd;
		bool			  isWorkedToFirst = false; // work on the strip stopped at that end
		bool			  isWorkedToLast = false;
		float			  squareMeters = 0.0F;	// of its open ground
		float			  firstSquareMeters = 0.0F; // of the one piece of it that ends there
		float			  lastSquareMeters = 0.0F;
		float			  storageMeters = 0.0F; // from the nearer end to the nearest shared storage container; 0 with none
		bool			  isPastRipe = false;	// to reap alone: what stands there is losing its yield

		/// Where somebody at `from` begins: where work on the strip stopped, and at the nearer end when that is at neither or both.
		[[nodiscard]] const world::WorldPoint& startFor(const world::WorldPoint& from) const {
			if (isWorkedToFirst != isWorkedToLast) {
				return isWorkedToFirst ? firstEnd : lastEnd;
			}
			return metersApart(from, lastEnd) < metersApart(from, firstEnd) ? lastEnd : firstEnd;
		}

		/// What whoever begins at `end`, one of its two, comes to before something lies in the way.
		[[nodiscard]] float squareMetersFrom(const world::WorldPoint& end) const { return end == firstEnd ? firstSquareMeters : lastSquareMeters; }
	};

} // namespace ecs
