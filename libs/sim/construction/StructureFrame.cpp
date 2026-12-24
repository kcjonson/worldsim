#include "StructureFrame.h"

#include <boolean/RingBoolean.h>
#include <globe/StructureJoin.h>
#include <polygon/ChainSplice.h>

#include <world/coordinates/Nanometers.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <map>
#include <tuple>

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

	} // namespace

	bool withinStructureReach(const geometry::Ring& points) {
		constexpr double kReachMillimeters = geometry::globe::kStructureReachMeters * static_cast<double>(geometry::kMillimetersPerMeter);
		return std::ranges::all_of(points, [](const geometry::Vec2i64& point) {
			return geometry::dot(point, point).toDouble() <= kReachMillimeters * kReachMillimeters;
		});
	}

	std::vector<StructureId> structuresNear(const ConstructionWorld& world, const world::Frame& frame, const geometry::Ring& points) {
		const Box						   box(points);
		std::map<StructureId, std::int64_t> gaps;
		const auto						   take = [&](StructureId structure, const geometry::Ring& piece) {
			  const std::int64_t gap = box.gapTo(Box(piece));
			  if (gap <= kStructureJoinMillimeters) {
				  const auto [entry, added] = gaps.try_emplace(structure, gap);
				  entry->second = std::min(entry->second, gap);
			  }
		};
		for (const Foundation& foundation : world.foundations()) {
			if (const std::optional<geometry::Ring> ring = inFrame(frame, world, foundation)) {
				take(foundation.structure, *ring);
			}
		}
		for (const WallSegment& wall : world.segments()) {
			if (const std::optional<WallInFrame> ends = inFrame(frame, world, wall)) {
				take(wall.structure, {ends->start, ends->end});
			}
		}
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

	bool sharesGround(const geometry::Ring& ring, const geometry::Ring& other, bool oneStructure) {
		if (oneStructure || !geometry::ringsInteriorOverlap(ring, other)) {
			return geometry::ringsInteriorOverlap(ring, other);
		}
		return geometry::ringsInteriorOverlap(geometry::withPointsOnOutline(ring, other), geometry::withPointsOnOutline(other, ring));
	}

	double turnBetween(const world::Frame& first, const world::Frame& second) {
		constexpr std::int64_t kReach = 1'000'000;
		const std::optional<geometry::Ring> axis = movedToFrame(second, first, {{0, 0}, {kReach, 0}});
		if (!axis) {
			return 0.0;
		}
		const geometry::Vec2i64 run = axis->back() - axis->front();
		return std::abs(std::atan2(static_cast<double>(run.y), static_cast<double>(run.x)));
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

	std::optional<geometry::Ring> inFrame(const world::Frame& frame, const ConstructionWorld& world, const Foundation& foundation) {
		if (world.structureFrame(foundation.structure) == frame) {
			return foundation.ringMillimeters;
		}
		return inFrame(frame, foundation.ring);
	}

	std::optional<RemovalInFrame> inFrame(const world::Frame& frame, const ConstructionWorld& world, const FloorRemoval& removal) {
		if (world.structureFrame(removal.structure) == frame) {
			return RemovalInFrame{removal.pieceMillimeters, removal.outlineMillimeters};
		}
		std::optional<geometry::Ring> piece = inFrame(frame, removal.piece);
		std::optional<geometry::Ring> outline = inFrame(frame, removal.outline);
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
		const std::optional<geometry::Vec2i64> start = vertexInFrame(frame, world, wall.v0);
		const std::optional<geometry::Vec2i64> end = vertexInFrame(frame, world, wall.v1);
		const std::optional<geometry::Ring>	   line = movedToFrame(world.structureFrame(wall.structure), frame, {wall.lineStart, wall.lineEnd});
		if (!start || !end || !line) {
			return std::nullopt;
		}
		return WallInFrame{.start = *start, .end = *end, .lineStart = line->front(), .lineEnd = line->back()};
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
			geometry::roundHalfUp(meters.x * static_cast<double>(world::nanometers::kPerMeter / world::nanometers::kPerMillimeter)),
			geometry::roundHalfUp(meters.y * static_cast<double>(world::nanometers::kPerMeter / world::nanometers::kPerMillimeter)),
		};
	}

} // namespace construction
