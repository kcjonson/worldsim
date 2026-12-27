#include "SnapShapes.h"

#include "ConstructionWorld.h"
#include "DrawnAreas.h"
#include "StructureFrame.h"

#include <globe/StructureJoin.h>

#include <algorithm>
#include <utility>

namespace construction {

	const SnapShape* SnapShapes::find(const ShapeKey& key) const {
		const auto found = std::ranges::find(shapes, key, &SnapShape::key);
		return found != shapes.end() ? &*found : nullptr;
	}

	SnapShapes foundationSnapShapes(const ConstructionWorld& world, const world::Frame& frame) {
		SnapShapes result{.frame = frame, .shapes = {}};
		result.shapes.reserve(world.foundations().size());
		for (const Foundation& foundation : world.foundations()) {
			const world::Frame&					   own = world.structureFrame(foundation.structure);
			std::optional<geometry::RegionPolygon> moved;
			if (own != frame) {
				moved = inFrame(frame, world, foundation);
				if (!moved) {
					continue;
				}
			}
			result.shapes.push_back(
				SnapShape{
					.key = {.kind = ShapeKind::Foundation, .id = foundation.id},
					.frame = own,
					.own = foundation.region().copy(),
					.moved = std::move(moved),
					.placementOrder = foundation.placementOrder,
				}
			);
		}
		return result;
	}

	SnapShapes areaSnapShapes(const ConstructionWorld& world, const DrawnAreas& areas, const world::Frame& frame) {
		SnapShapes result = foundationSnapShapes(world, frame);
		for (const DrawnArea* area : areas.areasNear(frame.origin(), geometry::globe::kStructureReachMeters)) {
			if (area->kind != AreaKind::Field) {
				continue;
			}
			std::optional<geometry::RegionPolygon> moved;
			if (*area->frame != frame) {
				moved = movedToFrame(*area->frame, frame, area->rings);
				if (!moved) {
					continue;
				}
			}
			result.shapes.push_back(
				SnapShape{
					.key = {.kind = ShapeKind::Field, .id = area->id},
					.frame = *area->frame,
					.own = area->rings.copy(),
					.moved = std::move(moved),
					// Newest first among fields; nothing tells whether a field or a foundation is the newer.
					.placementOrder = area->id,
				}
			);
		}
		return result;
	}

} // namespace construction
