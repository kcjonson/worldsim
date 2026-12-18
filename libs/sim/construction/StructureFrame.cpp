#include "StructureFrame.h"

#include <ecs/EntityPosition.h>
#include <world/coordinates/Nanometers.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <initializer_list>

namespace construction {

	std::int64_t structureSpanMillimeters() {
		using namespace world::nanometers;
		return (world::WorldGrid::active().frameReachNanometers() - kPerChunk) / kPerMillimeter;
	}

	namespace {

		// A box in millimetres from a point.
		struct Box {
			geometry::Vec2i64 low{0, 0};
			geometry::Vec2i64 high{0, 0};

			void take(const geometry::Vec2i64& point) {
				low = {std::min(low.x, point.x), std::min(low.y, point.y)};
				high = {std::max(high.x, point.x), std::max(high.y, point.y)};
			}
			void take(const Box& other, const geometry::Vec2i64& shift) {
				take(other.low + shift);
				take(other.high + shift);
			}
			[[nodiscard]] bool withinSpan(std::int64_t span) const { return high.x - low.x <= span && high.y - low.y <= span; }
		};

		// A box around `points`, in millimetres from the first.
		Box boxFrom(const world::WorldPoint& first, std::initializer_list<const world::PointRing*> rings) {
			Box box;
			for (const world::PointRing* ring : rings) {
				for (const world::WorldPoint& point : *ring) {
					box.take(millimetersBetween(first, point));
				}
			}
			return box;
		}

		enum class PieceKind { Foundation, Wall, Removal, Candidate };

		struct Piece {
			PieceKind		  kind = PieceKind::Candidate;
			std::uint64_t	  id = 0;
			world::WorldPoint first;
			Box				  box;
			FoundationId	  joins = kInvalidFoundation; // a wall's host, a removal's target
		};

		// The store's pieces in the order structures take their anchors from (foundations, walls, removals), less
		// foundations `ignoreA` and `ignoreB`.
		std::vector<Piece> piecesOf(const ConstructionWorld& world, FoundationId ignoreA, FoundationId ignoreB) {
			std::vector<Piece> pieces;
			for (const Foundation& foundation : world.foundations()) {
				if (foundation.ring.empty() || foundation.id == ignoreA || foundation.id == ignoreB) {
					continue;
				}
				pieces.push_back({PieceKind::Foundation, foundation.id, foundation.ring.front(), boxFrom(foundation.ring.front(), {&foundation.ring}), kInvalidFoundation});
			}
			for (const WallSegment& wall : world.segments()) {
				const Vertex* start = world.getVertex(wall.v0);
				const Vertex* end = world.getVertex(wall.v1);
				if (start == nullptr || end == nullptr) {
					continue;
				}
				const world::PointRing ends{start->point, end->point, wall.lineStart, wall.lineEnd};
				pieces.push_back({PieceKind::Wall, wall.id, start->point, boxFrom(start->point, {&ends}), wall.hostFoundation});
			}
			for (const FloorRemoval& removal : world.removals()) {
				if (removal.piece.empty()) {
					continue;
				}
				pieces.push_back({PieceKind::Removal, removal.id, removal.piece.front(), boxFrom(removal.piece.front(), {&removal.piece}), removal.target});
			}
			return pieces;
		}

		// Each piece's first point in millimetres from the first piece on its sheet: exact for every piece one could
		// join, as a joined pair lies within two spans of each other.
		std::vector<geometry::Vec2i64> placesOf(const std::vector<Piece>& pieces) {
			std::vector<geometry::Vec2i64> places;
			places.reserve(pieces.size());
			for (const Piece& piece : pieces) {
				const auto reference = std::ranges::find_if(pieces, [&](const Piece& other) { return other.first.sheet() == piece.first.sheet(); });
				places.push_back(millimetersBetween(reference->first, piece.first));
			}
			return places;
		}

		// `to`'s place less `from`'s, the short way round on a sheet that wraps.
		geometry::Vec2i64 shiftBetween(const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
			geometry::Vec2i64		shift = to - from;
			const world::WorldGrid& grid = world::WorldGrid::active();
			if (grid.wraps()) {
				const std::int64_t width = grid.widthNanometers() / world::nanometers::kPerMillimeter;
				shift.x = world::nanometers::floorModulo(shift.x + width / 2, width) - width / 2;
			}
			return shift;
		}

		// Labels each piece with the lowest index of the pieces it is joined with, directly or through others.
		std::vector<std::size_t> joinPieces(const std::vector<Piece>& pieces) {
			const std::vector<geometry::Vec2i64> places = placesOf(pieces);
			std::vector<std::size_t>			 root(pieces.size());
			for (std::size_t index = 0; index < pieces.size(); ++index) {
				root[index] = index;
			}
			const auto find = [&](std::size_t index) {
				while (root[index] != index) {
					root[index] = root[root[index]];
					index = root[index];
				}
				return index;
			};
			const auto join = [&](std::size_t first, std::size_t second) {
				const std::size_t a = find(first);
				const std::size_t b = find(second);
				root[std::max(a, b)] = std::min(a, b);
			};
			for (std::size_t first = 0; first < pieces.size(); ++first) {
				for (std::size_t second = first + 1; second < pieces.size(); ++second) {
					const Piece& a = pieces[first];
					const Piece& b = pieces[second];
					if (a.first.sheet() != b.first.sheet()) {
						continue;
					}
					const bool named = (a.kind == PieceKind::Foundation && b.joins == a.id) || (b.kind == PieceKind::Foundation && a.joins == b.id);
					const geometry::Vec2i64 shift = shiftBetween(places[first], places[second]);
					const bool near = b.box.low.x + shift.x <= a.box.high.x + kStructureJoinMillimeters &&
									  a.box.low.x <= b.box.high.x + shift.x + kStructureJoinMillimeters &&
									  b.box.low.y + shift.y <= a.box.high.y + kStructureJoinMillimeters &&
									  a.box.low.y <= b.box.high.y + shift.y + kStructureJoinMillimeters;
					if (named || near) {
						join(first, second);
					}
				}
			}
			for (std::size_t index = 0; index < pieces.size(); ++index) {
				root[index] = find(index);
			}
			return root;
		}

	} // namespace

	bool withinStructureSpan(const world::PointRing& ring) {
		return ring.empty() || boxFrom(ring.front(), {&ring}).withinSpan(structureSpanMillimeters());
	}

	std::vector<StructureGroup> groupStructures(const ConstructionWorld& world) {
		const std::vector<Piece>		pieces = piecesOf(world, kInvalidFoundation, kInvalidFoundation);
		const std::vector<std::size_t>	root = joinPieces(pieces);
		std::vector<StructureGroup>		groups;
		std::vector<std::size_t>		groupOfRoot(pieces.size(), pieces.size());
		for (std::size_t index = 0; index < pieces.size(); ++index) {
			const Piece& piece = pieces[index];
			if (root[index] == index) {
				groupOfRoot[index] = groups.size();
				groups.push_back({.anchor = piece.first, .frame = world::Frame::at(piece.first), .foundations = {}, .walls = {}, .removals = {}});
			}
			StructureGroup& group = groups[groupOfRoot[root[index]]];
			switch (piece.kind) {
				case PieceKind::Foundation:
					group.foundations.push_back(piece.id);
					break;
				case PieceKind::Wall:
					group.walls.push_back(piece.id);
					break;
				case PieceKind::Removal:
					group.removals.push_back(piece.id);
					break;
				case PieceKind::Candidate:
					break;
			}
		}
		return groups;
	}

	bool pieceFitsAStructure(const ConstructionWorld& world, const world::PointRing& points, FoundationId ignoreA, FoundationId ignoreB) {
		if (points.empty()) {
			return true;
		}
		std::vector<Piece> pieces = piecesOf(world, ignoreA, ignoreB);
		pieces.push_back({PieceKind::Candidate, 0, points.front(), boxFrom(points.front(), {&points}), kInvalidFoundation});
		const std::vector<std::size_t>		 root = joinPieces(pieces);
		const std::vector<geometry::Vec2i64> places = placesOf(pieces);
		const std::size_t					 candidate = pieces.size() - 1;
		Box									 joined = pieces[candidate].box;
		for (std::size_t index = 0; index < candidate; ++index) {
			if (root[index] == root[candidate]) {
				joined.take(pieces[index].box, shiftBetween(places[candidate], places[index]));
			}
		}
		return joined.withinSpan(structureSpanMillimeters());
	}

	StructureGroup piecesInReach(const ConstructionWorld& world, const world::Frame& frame) {
		StructureGroup group{.anchor = frame.point(geometry::Vec2i64{0, 0}), .frame = frame, .foundations = {}, .walls = {}, .removals = {}};
		for (const Foundation& foundation : world.foundations()) {
			if (!foundation.ring.empty() && inFrame(frame, foundation.ring)) {
				group.foundations.push_back(foundation.id);
			}
		}
		for (const WallSegment& wall : world.segments()) {
			if (inFrame(frame, world, wall)) {
				group.walls.push_back(wall.id);
			}
		}
		for (const FloorRemoval& removal : world.removals()) {
			if (!removal.piece.empty() && inFrame(frame, removal.piece) && inFrame(frame, removal.outline)) {
				group.removals.push_back(removal.id);
			}
		}
		std::ranges::sort(group.foundations);
		std::ranges::sort(group.walls);
		std::ranges::sort(group.removals);
		return group;
	}

	bool StructureGroup::holdsFoundation(FoundationId id) const {
		return std::ranges::binary_search(foundations, id);
	}

	bool StructureGroup::holdsWall(SegmentId id) const {
		return std::ranges::binary_search(walls, id);
	}

	bool StructureGroup::holdsRemoval(RemovalId id) const {
		return std::ranges::binary_search(removals, id);
	}

	world::Frame ringFrame(const world::PointRing& ring) {
		assert(!ring.empty() && "a stored ring has a first vertex");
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

} // namespace construction

namespace construction {

	std::optional<WallInFrame> inFrame(const world::Frame& frame, const ConstructionWorld& world, const WallSegment& wall) {
		const Vertex* from = world.getVertex(wall.v0);
		const Vertex* to = world.getVertex(wall.v1);
		if (from == nullptr || to == nullptr || !frame.reaches(from->point) || !frame.reaches(to->point) ||
			!frame.reaches(wall.lineStart) || !frame.reaches(wall.lineEnd)) {
			return std::nullopt;
		}
		return WallInFrame{
			.start = frame.millimeters(from->point),
			.end = frame.millimeters(to->point),
			.lineStart = frame.millimeters(wall.lineStart),
			.lineEnd = frame.millimeters(wall.lineEnd),
		};
	}

	std::optional<geometry::Vec2i64> vertexInFrame(const world::Frame& frame, const ConstructionWorld& world, VertexId id) {
		const Vertex* vertex = world.getVertex(id);
		if (vertex == nullptr) {
			return std::nullopt;
		}
		return inFrame(frame, vertex->point);
	}

	geometry::Vec2i64 millimetersBetween(const world::WorldPoint& from, const world::WorldPoint& to) {
		const glm::dvec2 meters = world::offsetExact(from, to);
		return {
			geometry::roundHalfUp(meters.x * static_cast<double>(world::nanometers::kPerMeter / world::nanometers::kPerMillimeter)),
			geometry::roundHalfUp(meters.y * static_cast<double>(world::nanometers::kPerMeter / world::nanometers::kPerMillimeter)),
		};
	}

	geometry::Vec2i64 playFrameOffsetMillimeters(const world::Frame& frame) {
		return ecs::playFrameMillimeters(frame.point(geometry::Vec2i64{0, 0}));
	}

} // namespace construction
