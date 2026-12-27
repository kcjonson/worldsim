#include "SnapShapes.h"

#include "ConstructionWorld.h"
#include "DrawnAreas.h"
#include "StructureFrame.h"

#include <algorithm>
#include <utility>

namespace construction {

	namespace {

		void addFoundation(SnapShapes& into, const ConstructionWorld& world, const Foundation& foundation) {
			const world::Frame&					   own = world.structureFrame(foundation.structure);
			std::optional<geometry::RegionPolygon> moved;
			if (own != into.frame) {
				moved = inFrame(into.frame, world, foundation);
				if (!moved) {
					return;
				}
			}
			into.shapes.push_back(
				SnapShape{
					.key = {.kind = ShapeKind::Foundation, .id = foundation.id},
					.frame = own,
					.own = foundation.region().copy(),
					.moved = std::move(moved),
					.placementOrder = foundation.placementOrder,
				}
			);
		}

		void addField(SnapShapes& into, const DrawnArea& field) {
			std::optional<geometry::RegionPolygon> moved;
			if (*field.frame != into.frame) {
				moved = movedToFrame(*field.frame, into.frame, field.rings);
				if (!moved) {
					return;
				}
			}
			into.shapes.push_back(
				SnapShape{
					.key = {.kind = ShapeKind::Field, .id = field.id},
					.frame = *field.frame,
					.own = field.rings.copy(),
					.moved = std::move(moved),
					// Newest first among fields; nothing tells whether a field or a foundation is the newer.
					.placementOrder = field.id,
				}
			);
		}

	} // namespace

	const SnapShape* SnapShapes::find(const ShapeKey& key) const {
		const auto found = std::ranges::find(shapes, key, &SnapShape::key);
		return found != shapes.end() ? &*found : nullptr;
	}

	SnapShapes foundationSnapShapes(const ConstructionWorld& world, const world::Frame& frame) {
		SnapShapes result{.frame = frame, .shapes = {}};
		result.shapes.reserve(world.foundations().size());
		for (const Foundation& foundation : world.foundations()) {
			addFoundation(result, world, foundation);
		}
		return result;
	}

	SnapShapes areaSnapShapes(const ConstructionWorld& world, const DrawnAreas& areas, const world::Frame& frame, double reachMeters) {
		SnapShapes result{.frame = frame, .shapes = {}};
		for (const DrawnArea* area : areas.areasNear(frame.origin(), reachMeters)) {
			if (area->kind == AreaKind::Field) {
				addField(result, *area);
			} else if (const Foundation* foundation = world.find(static_cast<FoundationId>(area->id))) {
				addFoundation(result, world, *foundation);
			}
		}
		return result;
	}

} // namespace construction
