#include "SnapShapes.h"

#include "ConstructionWorld.h"
#include "StructureFrame.h"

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

} // namespace construction
