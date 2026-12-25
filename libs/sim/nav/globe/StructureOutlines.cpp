#include "StructureOutlines.h"

#include <utility>

namespace nav::globe {

	StructureOutlines outlinesOf(
		const geometry::globe::Frame&					frame,
		std::span<const geometry::nav::NavInputPolygon> walls,
		std::span<const geometry::nav::DoorPortal>		doors
	) {
		StructureOutlines out;
		out.walls.reserve(walls.size());
		for (const geometry::nav::NavInputPolygon& wall : walls) {
			geometry::globe::NavOutline outline{
				.ring = {},
				.blocked = wall.blocked,
				.provenanceId = wall.provenanceId,
				.openingId = wall.openingId,
				.holeCapable = wall.holeCapable,
				.coverOnly = wall.coverOnly,
				.blockerGroup = wall.blockerGroup,
			};
			outline.ring.reserve(wall.ring.size());
			for (const geometry::Vec2i64& corner : wall.ring) {
				outline.ring.push_back(frame.toPlace(corner));
			}
			out.walls.push_back(std::move(outline));
		}
		out.doors.reserve(doors.size());
		for (const geometry::nav::DoorPortal& door : doors) {
			out.doors.push_back({door.openingId, frame.toPlace(door.a), frame.toPlace(door.b), door.clearWidthMm});
		}
		return out;
	}

} // namespace nav::globe
