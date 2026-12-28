#pragma once

// The closed shapes a drawing tool snaps to: SnapEngine's polygon half, the rectangle's corner, the guides, and the
// common lengths read this list and nothing else of what it was made from. Walls and openings read the
// ConstructionWorld beside it.

#include <polygon/Region.h>
#include <world/coordinates/Frame.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace construction {

	class ConstructionWorld;
	class DrawnAreas;

	/// What a snap hit or a guide came from: a closed shape by its kind, or a single wall segment.
	enum class ShapeKind { Foundation, Field, WallSegment };

	struct ShapeKey {
		ShapeKind	  kind = ShapeKind::Foundation;
		std::uint64_t id = 0;

		bool operator==(const ShapeKey&) const = default;
	};

	/// One closed shape. It holds its own numbers, so a list outlives a change to, or the replacement of, the store it
	/// was read from.
	struct SnapShape {
		ShapeKey							   key;
		world::Frame						   frame;			   // the shape's own: a guide runs along an edge as it was drawn
		geometry::RegionPolygon				   own;				   // its rings in that frame's millimetres
		std::optional<geometry::RegionPolygon> moved;			   // and in the drawing's, where that is another
		std::uint64_t						   placementOrder = 0; // what common lengths rank by

		/// The rings in the drawing's millimetres, in the order of `own`'s.
		[[nodiscard]] geometry::RegionRings drawn() const { return moved ? *moved : own; }
	};

	struct SnapShapes {
		world::Frame		   frame;  // the drawing's
		std::vector<SnapShape> shapes; // ties between snaps break on this order

		[[nodiscard]] const SnapShape* find(const ShapeKey& key) const;
	};

	/// Every foundation `frame` reaches whole, blueprints included, in foundations() order.
	[[nodiscard]] SnapShapes foundationSnapShapes(const ConstructionWorld& world, const world::Frame& frame);

	/// What a drawn area snaps to: the foundations in foundationSnapShapes' order, then the fields in id order, those that may
	/// come within `reachMeters` of the frame's origin. Infinity takes all the frame reaches. `areas` reads `world`.
	[[nodiscard]] SnapShapes
	areaSnapShapes(const ConstructionWorld& world, const DrawnAreas& areas, const world::Frame& frame, double reachMeters);

} // namespace construction
