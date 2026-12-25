#pragma once

// Seen ground on the planet for the tests of the flat sight code, all of it asked about in one frame.

#include "../globe/Frame.h"
#include "../globe/PatchableMesh.h"
#include "../globe/SeenGround.h"

#include <vector>

namespace geometry::nav::testing {

	struct SeenRecord {
		globe::Planet			 planet{6'371'000'000};
		globe::Frame			 frame{planet, globe::placeAtLatitudeLongitude(planet, 45.0, 10.0)};
		globe::PatchableMesh	 mesh{planet, {.onlyGrows = true}};
		globe::SeenEdgesRead	 edgesRead;
		globe::SeenGroundInFrame ground{mesh, frame, edgesRead};

		SeenRecord() = default;
		SeenRecord(const SeenRecord&) = delete;
		SeenRecord& operator=(const SeenRecord&) = delete;

		void add(const std::vector<Vec2i64>& shape) {
			globe::NavOutline outline{.ring = {}, .blocked = false, .provenanceId = -3};
			for (const Vec2i64& corner : shape) {
				outline.ring.push_back(frame.toPlace(corner));
			}
			mesh.applyPatch({.adds = {outline}});
		}
	};

} // namespace geometry::nav::testing
