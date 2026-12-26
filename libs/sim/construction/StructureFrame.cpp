#include "StructureFrame.h"

#include <globe/StructureJoin.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>
#include <numeric>
#include <tuple>
#include <utility>

namespace construction {

	namespace {

		// A box in a frame's millimetres.
		struct Box {
			geometry::Vec2i64 low;
			geometry::Vec2i64 high;

			explicit Box(const geometry::Ring& points)
				: low(points.front()),
				  high(points.front()) {
				for (const geometry::Vec2i64& point : points) {
					low = {std::min(low.x, point.x), std::min(low.y, point.y)};
					high = {std::max(high.x, point.x), std::max(high.y, point.y)};
				}
			}

			// How far apart the two are along the axis they are farther apart on; 0 where they meet.
			[[nodiscard]] std::int64_t gapTo(const Box& other) const {
				return std::max({std::int64_t{0}, other.low.x - high.x, low.x - other.high.x, other.low.y - high.y, low.y - other.high.y});
			}
		};

		std::optional<geometry::RegionPolygon>
		regionInFrame(const world::Frame& frame, const world::PointRing& outer, const std::vector<world::PointRing>& holes) {
			std::optional<geometry::Ring> ring = inFrame(frame, outer);
			if (!ring) {
				return std::nullopt;
			}
			geometry::RegionPolygon region{std::move(*ring), {}};
			for (const world::PointRing& hole : holes) {
				ring = inFrame(frame, hole);
				if (!ring) {
					return std::nullopt;
				}
				region.holes.push_back(std::move(*ring));
			}
			return region;
		}

	} // namespace

	std::int64_t gapBetweenBoxes(const geometry::Ring& ring, const geometry::Ring& other) {
		return Box(ring).gapTo(Box(other));
	}

	bool withinStructureReach(const geometry::Ring& points) {
		constexpr double kReachMillimeters = geometry::globe::kStructureReachMeters * static_cast<double>(geometry::kMillimetersPerMeter);
		return std::ranges::all_of(points, [](const geometry::Vec2i64& point) {
			return geometry::dot(point, point).toDouble() <= kReachMillimeters * kReachMillimeters;
		});
	}

	std::vector<StructureId> structuresNear(const ConstructionWorld& world, const world::Frame& frame, const geometry::Ring& points) {
		const Box				box(points);
		const geometry::Vec2i64 middle{std::midpoint(box.low.x, box.high.x), std::midpoint(box.low.y, box.high.y)};
		const geometry::Vec2i64 corner = box.high - middle;
		// Apart by the join's length on both axes is apart by its diagonal.
		constexpr double kSpareMillimeters = 1'000.0;
		const double	 reach = std::hypot(static_cast<double>(corner.x), static_cast<double>(corner.y)) +
							 std::numbers::sqrt2 * static_cast<double>(kStructureJoinMillimeters) + kSpareMillimeters;
		const world::WorldPoint about = frame.point(middle);
		const double			reachMeters = reach / static_cast<double>(geometry::kMillimetersPerMeter);
		// How near it is matters only beside another structure's.
		const bool alone = world.structuresAbout(about, reachMeters).size() == 1;

		std::vector<std::pair<StructureId, std::int64_t>> gaps;
		const auto										  take = [&](StructureId structure, const geometry::Ring& piece) {
			   if (const std::int64_t gap = box.gapTo(Box(piece)); gap <= kStructureJoinMillimeters) {
				   gaps.emplace_back(structure, gap);
			   }
		};
		const auto takeWall = [&](const WallSegment& wall) {
			if (const std::optional<WallInFrame> ends = inFrame(frame, world, wall)) {
				take(wall.structure, {ends->start, ends->end});
			}
		};
		world.visitPiecesNear(about, reachMeters, [&](const Foundation* foundation, const WallSegment* wall) {
			if (wall != nullptr) {
				takeWall(*wall);
			} else if (world.structureFrame(foundation->structure) == frame) {
				take(foundation->structure, foundation->ringMillimeters);
			} else if (const std::optional<geometry::Ring> ring = inFrame(frame, foundation->ring)) {
				take(foundation->structure, *ring);
			} else {
				// The walls it covers were left to it, and the frame may reach one of them.
				for (const WallSegment& covered : world.segments()) {
					if (covered.hostFoundation == foundation->id) {
						takeWall(covered);
					}
				}
			}
			return alone && !gaps.empty();
		});
		std::ranges::sort(gaps);
		const auto farther = std::ranges::unique(gaps, {}, &std::pair<StructureId, std::int64_t>::first);
		gaps.erase(farther.begin(), farther.end());
		std::vector<std::tuple<std::int64_t, bool, StructureId>> ranked;
		for (const auto& [structure, gap] : gaps) {
			ranked.emplace_back(gap, world.structureFrame(structure) != frame, structure);
		}
		std::ranges::sort(ranked);
		std::vector<StructureId> nearest;
		for (const auto& [gap, elsewhere, structure] : ranked) {
			nearest.push_back(structure);
		}
		return nearest;
	}

	std::optional<geometry::Ring> movedToFrame(const world::Frame& from, const world::Frame& to, const geometry::Ring& points) {
		return from == to ? std::optional<geometry::Ring>(points) : inFrame(to, from.ring(points));
	}

	std::optional<geometry::RegionPolygon>
	movedToFrame(const world::Frame& from, const world::Frame& to, const geometry::RegionRings& region) {
		std::optional<geometry::Ring> ring = movedToFrame(from, to, region.outer());
		if (!ring) {
			return std::nullopt;
		}
		geometry::RegionPolygon moved{std::move(*ring), {}};
		for (const geometry::Ring& hole : region.holes()) {
			ring = movedToFrame(from, to, hole);
			if (!ring) {
				return std::nullopt;
			}
			moved.holes.push_back(std::move(*ring));
		}
		return moved;
	}

	StructureGroup piecesInReach(const ConstructionWorld& world, const world::Frame& frame) {
		StructureGroup group{.id = kInvalidStructure, .frame = frame, .foundations = {}, .walls = {}, .removals = {}};
		for (const Foundation& foundation : world.foundations()) {
			if (inFrame(frame, world, foundation)) {
				group.foundations.push_back(foundation.id);
			}
		}
		for (const WallSegment& wall : world.segments()) {
			if (inFrame(frame, world, wall)) {
				group.walls.push_back(wall.id);
			}
		}
		for (const FloorRemoval& removal : world.removals()) {
			if (inFrame(frame, world, removal)) {
				group.removals.push_back(removal.id);
			}
		}
		return group;
	}

	bool StructureGroup::holdsFoundation(FoundationId foundation) const {
		return std::ranges::binary_search(foundations, foundation);
	}

	bool StructureGroup::holdsWall(SegmentId wall) const {
		return std::ranges::binary_search(walls, wall);
	}

	bool StructureGroup::holdsRemoval(RemovalId removal) const {
		return std::ranges::binary_search(removals, removal);
	}

	world::Frame ringFrame(const world::PointRing& ring) {
		assert(!ring.empty() && "a ring of places has a first vertex");
		return world::Frame::at(ring.front());
	}

	std::optional<geometry::Vec2i64> inFrame(const world::Frame& frame, const world::WorldPoint& point) {
		if (!frame.reaches(point)) {
			return std::nullopt;
		}
		return frame.millimeters(point);
	}

	std::optional<geometry::Ring> inFrame(const world::Frame& frame, const world::PointRing& ring) {
		geometry::Ring result;
		result.reserve(ring.size());
		for (const world::WorldPoint& vertex : ring) {
			if (!frame.reaches(vertex)) {
				return std::nullopt;
			}
			result.push_back(frame.millimeters(vertex));
		}
		return result;
	}

	std::optional<geometry::RegionPolygon> inFrame(const world::Frame& frame, const ConstructionWorld& world, const Foundation& foundation) {
		if (world.structureFrame(foundation.structure) == frame) {
			return foundation.region().copy();
		}
		return regionInFrame(frame, foundation.ring, foundation.holes);
	}

	std::optional<RemovalInFrame> inFrame(const world::Frame& frame, const ConstructionWorld& world, const FloorRemoval& removal) {
		if (world.structureFrame(removal.structure) == frame) {
			return RemovalInFrame{removal.pieceRegion().copy(), removal.outlineRegion().copy()};
		}
		std::optional<geometry::RegionPolygon> piece = regionInFrame(frame, removal.piece, removal.pieceHoles);
		std::optional<geometry::RegionPolygon> outline = regionInFrame(frame, removal.outline, removal.outlineHoles);
		if (!piece || !outline) {
			return std::nullopt;
		}
		return RemovalInFrame{std::move(*piece), std::move(*outline)};
	}

	std::optional<geometry::Vec2i64> inFrame(const world::Frame& frame, const ConstructionWorld& world, const Vertex& vertex) {
		if (world.structureFrame(vertex.structure) == frame) {
			return vertex.millimeters;
		}
		return inFrame(frame, vertex.point);
	}

	std::optional<WallInFrame> inFrame(const world::Frame& frame, const ConstructionWorld& world, const WallSegment& wall) {
		const Vertex* first = world.getVertex(wall.v0);
		const Vertex* last = world.getVertex(wall.v1);
		if (first == nullptr || last == nullptr) {
			return std::nullopt;
		}
		const world::Frame& own = world.structureFrame(wall.structure); // the vertices' too
		if (own == frame) {
			return WallInFrame{.start = first->millimeters, .end = last->millimeters, .lineStart = wall.lineStart, .lineEnd = wall.lineEnd};
		}
		const std::optional<geometry::Vec2i64> start = inFrame(frame, first->point);
		const std::optional<geometry::Vec2i64> end = inFrame(frame, last->point);
		const std::optional<geometry::Vec2i64> lineStart = inFrame(frame, own.point(wall.lineStart));
		const std::optional<geometry::Vec2i64> lineEnd = inFrame(frame, own.point(wall.lineEnd));
		if (!start || !end || !lineStart || !lineEnd) {
			return std::nullopt;
		}
		return WallInFrame{.start = *start, .end = *end, .lineStart = *lineStart, .lineEnd = *lineEnd};
	}

	std::optional<geometry::Vec2i64> vertexInFrame(const world::Frame& frame, const ConstructionWorld& world, VertexId id) {
		const Vertex* vertex = world.getVertex(id);
		if (vertex == nullptr) {
			return std::nullopt;
		}
		return inFrame(frame, world, *vertex);
	}

	geometry::Vec2i64 millimetersBetween(const world::WorldPoint& from, const world::WorldPoint& to) {
		const glm::dvec2 meters = world::offsetExact(from, to);
		return {
			geometry::roundHalfUp(meters.x * static_cast<double>(geometry::kMillimetersPerMeter)),
			geometry::roundHalfUp(meters.y * static_cast<double>(geometry::kMillimetersPerMeter)),
		};
	}

} // namespace construction
