#include "OpeningGeometry.h"

#include "LeastDistance.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <offset/WallOffset.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace construction {

	namespace {
		using Trims = std::pair<std::int64_t, std::int64_t>;

		// Segment length in mm between its two vertices, 0 if a vertex is missing.
		double segmentLengthMm(const Vertex* v0, const Vertex* v1) {
			if (v0 == nullptr || v1 == nullptr) {
				return 0.0;
			}
			const geometry::Vec2i64 run = v1->millimeters - v0->millimeters;
			const auto				dx = static_cast<double>(run.x);
			const auto				dy = static_cast<double>(run.y);
			return std::sqrt(dx * dx + dy * dy);
		}

		// The world's walls and vertices by id, one pass over each, so walking a wall graph
		// does not scan the world again for every wall and vertex it reaches.
		struct WallIndex {
			std::unordered_map<SegmentId, const WallSegment*> segments;
			std::unordered_map<VertexId, const Vertex*>		  vertices;
			const ConstructionWorld&						  world;

			explicit WallIndex(const ConstructionWorld& indexed)
				: world(indexed) {
				segments.reserve(world.segments().size());
				for (const WallSegment& wall : world.segments()) {
					segments.emplace(wall.id, &wall);
				}
				vertices.reserve(world.vertices().size());
				for (const Vertex& vertex : world.vertices()) {
					vertices.emplace(vertex.id, &vertex);
				}
			}

			[[nodiscard]] const WallSegment* segment(SegmentId id) const {
				const auto found = segments.find(id);
				return found == segments.end() ? nullptr : found->second;
			}
			[[nodiscard]] const Vertex* vertex(VertexId id) const {
				const auto found = vertices.find(id);
				return found == vertices.end() ? nullptr : found->second;
			}
		};

		// A wall as the renderer feeds it to the offsetter, in `frame`'s millimetres, or nothing for a wall it
		// leaves out (a missing vertex, no thickness, out of the frame's reach).
		std::optional<geometry::WallSegment> drawnWall(const WallIndex& index, const world::Frame& frame, const WallSegment& wall) {
			const Vertex*	   v0 = index.vertex(wall.v0);
			const Vertex*	   v1 = index.vertex(wall.v1);
			const std::int64_t half = halfThicknessMm(wall);
			if (v0 == nullptr || v1 == nullptr || half <= 0) {
				return std::nullopt;
			}
			const std::optional<geometry::Vec2i64> start = inFrame(frame, index.world, *v0);
			const std::optional<geometry::Vec2i64> end = inFrame(frame, index.world, *v1);
			return start && end ? std::optional<geometry::WallSegment>({*start, *end, half}) : std::nullopt;
		}

		// A stored wall with its place in the frame it is worked in.
		struct DrawnWall {
			const WallSegment*	  wall = nullptr;
			geometry::WallSegment drawn;
		};

		// Every drawn wall chained through shared vertices to the ones `walls` starts with, added to it: every drawn
		// wall, or with `builtOnly` the built ones. Vertices are merged by exact position, so this is the group
		// geometry::connectedWallGraphs gives the renderer and nav.
		void addConnectedWalls(const WallIndex& index, const world::Frame& frame, bool builtOnly, std::vector<DrawnWall>& walls) {
			std::unordered_set<SegmentId> reached;
			for (const DrawnWall& start : walls) {
				reached.insert(start.wall->id);
			}
			for (std::size_t next = 0; next < walls.size(); ++next) {
				const WallSegment& from = *walls[next].wall;
				for (const VertexId end : {from.v0, from.v1}) {
					for (const SegmentId id : index.vertex(end)->segments) {
						if (!reached.insert(id).second) {
							continue;
						}
						const WallSegment* other = index.segment(id);
						if (other == nullptr || (builtOnly && !isBuilt(*other))) {
							continue;
						}
						if (const std::optional<geometry::WallSegment> drawn = drawnWall(index, frame, *other)) {
							walls.push_back({other, *drawn});
						}
					}
				}
			}
		}

		struct WallGraph {
			std::vector<geometry::WallSegment> walls; // `wall` first
			bool							   othersBuilt = true;
		};

		// The connected wall graph holding `wall` (which has a band): every drawn wall, or with `builtOnly` the
		// built ones and `wall` itself.
		WallGraph wallGraph(const WallIndex& index, const world::Frame& frame, const WallSegment& wall, geometry::WallSegment own, bool builtOnly) {
			std::vector<DrawnWall> members{{&wall, own}};
			addConnectedWalls(index, frame, builtOnly, members);
			WallGraph graph;
			graph.walls.reserve(members.size());
			for (const DrawnWall& member : members) {
				graph.walls.push_back(member.drawn);
				graph.othersBuilt = graph.othersBuilt && (member.wall == &wall || isBuilt(*member.wall));
			}
			return graph;
		}

		// The first wall's trims at its a and b ends.
		Trims firstWallTrims(const std::vector<geometry::WallSegment>& walls) {
			const geometry::WallBands bands = geometry::resolveWallBands(walls, geometry::kDefaultMiterLimit);
			return Trims{bands.trimAtA.front(), bands.trimAtB.front()};
		}

		// The trims of `wall`'s band at its v0 and v1 ends that openingRange measures from
		// (OpeningGeometry.h): the larger of the drawn graph's and nav's built graph's, worked in its structure's frame.
		Trims openingTrims(const WallIndex& index, const WallSegment& wall) {
			const Vertex* v0 = index.vertex(wall.v0);
			if (v0 == nullptr) {
				return Trims{0, 0};
			}
			const world::Frame						   frame = index.world.structureFrame(v0->structure);
			const std::optional<geometry::WallSegment> own = drawnWall(index, frame, wall);
			if (!own) {
				return Trims{0, 0};
			}
			const WallGraph drawn = wallGraph(index, frame, wall, *own, false);
			const Trims		drawnTrims = firstWallTrims(drawn.walls);
			if (drawn.othersBuilt) {
				return drawnTrims;
			}
			const Trims builtTrims = firstWallTrims(wallGraph(index, frame, wall, *own, true).walls);
			return Trims{std::max(drawnTrims.first, builtTrims.first), std::max(drawnTrims.second, builtTrims.second)};
		}
	} // namespace

	std::int64_t halfThicknessMm(const WallSegment& wall) {
		const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset(wall.material, wall.thicknessPreset);
		return preset != nullptr ? preset->halfThicknessMm : 0;
	}

	bool openingFitsWall(const assets::OpeningThickness& thickness, const WallSegment& wall) {
		const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset(wall.material, wall.thicknessPreset);
		return preset == nullptr || thickness.thicknessMm <= preset->thicknessMm;
	}

	std::optional<OpeningRange>
	openingRange(const ConstructionWorld& world, SegmentId segment, double widthMeters, double marginMeters) {
		const WallIndex	   index(world);
		const WallSegment* wall = index.segment(segment);
		if (wall == nullptr) {
			return std::nullopt;
		}
		const double lengthMm = segmentLengthMm(index.vertex(wall->v0), index.vertex(wall->v1));
		if (lengthMm <= 0.0) {
			return std::nullopt;
		}
		const Trims	 trims = openingTrims(index, *wall);
		const auto	 mmPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
		OpeningRange range;
		range.lengthMeters = lengthMm / mmPerMeter;
		range.trimAtV0Meters = static_cast<double>(trims.first) / mmPerMeter;
		range.trimAtV1Meters = static_cast<double>(trims.second) / mmPerMeter;
		const double halfWidth = widthMeters / 2.0;
		double		 first = range.trimAtV0Meters + marginMeters + halfWidth;
		double		 last = range.lengthMeters - range.trimAtV1Meters - marginMeters - halfWidth;
		// A wall drawn just long enough: in the middle, it is short of each margin by half of what the rounding took.
		if (first > last && last - first >= leastMeasuredMeters(0.0)) {
			first = last = (first + last) / 2.0;
		}
		range.minT = static_cast<float>(first / range.lengthMeters);
		range.maxT = static_cast<float>(last / range.lengthMeters);
		return range;
	}

	JoinRoom roomForJoins(
		const ConstructionWorld&				world,
		const world::Frame&						frame,
		const std::vector<geometry::WallSegment>& newPieces,
		const std::vector<WallContact>&			contacts
	) {
		const WallIndex		   index(world);
		std::vector<DrawnWall> standing;
		for (const WallContact& contact : contacts) {
			if (contact.meeting != WallMeeting::Joined) {
				continue;
			}
			const WallSegment* wall = index.segment(contact.wall);
			if (const std::optional<geometry::WallSegment> drawn = drawnWall(index, frame, *wall)) {
				standing.push_back({wall, *drawn});
			}
		}
		addConnectedWalls(index, frame, false, standing);

		enum class Piece { WholeWall, OfALongerWall, CutHere };
		std::vector<geometry::WallSegment> walls = newPieces;
		std::vector<Piece>				   pieces(newPieces.size(), newPieces.size() > 1 ? Piece::CutHere : Piece::WholeWall);
		// The joined walls as they stand, and which of them each piece is of.
		constexpr std::size_t			   kNewWall = static_cast<std::size_t>(-1);
		std::vector<geometry::WallSegment> before;
		std::vector<std::size_t>		   pieceOf(newPieces.size(), kNewWall);
		for (const DrawnWall& member : standing) {
			// Contacts are in segments() order, which is ascending id.
			const auto			  contact = std::ranges::lower_bound(contacts, member.wall->id, {}, &WallContact::wall);
			const geometry::Vec2i64 joint = contact->meetingPoint;
			if (contact->meeting == WallMeeting::Joined && joint != member.drawn.a && joint != member.drawn.b) {
				walls.push_back({member.drawn.a, joint, member.drawn.halfThicknessMm});
				walls.push_back({joint, member.drawn.b, member.drawn.halfThicknessMm});
				pieces.insert(pieces.end(), 2, Piece::CutHere);
				pieceOf.insert(pieceOf.end(), 2, before.size());
				before.push_back(member.drawn);
				continue;
			}
			const auto endsAt = [&index, &wall = *member.wall](const geometry::Vec2i64& lineEnd) {
				return index.vertex(wall.v0)->millimeters == lineEnd || index.vertex(wall.v1)->millimeters == lineEnd;
			};
			walls.push_back(member.drawn);
			pieces.push_back(endsAt(member.wall->lineStart) && endsAt(member.wall->lineEnd) ? Piece::WholeWall : Piece::OfALongerWall);
			pieceOf.push_back(before.size());
			before.push_back(member.drawn);
		}

		const geometry::WallBands bands = geometry::resolveWallBands(walls, geometry::kDefaultMiterLimit);
		if (geometry::everyCornerFits(bands)) {
			return JoinRoom::Enough;
		}
		const geometry::WallBands bandsBefore = geometry::resolveWallBands(before, geometry::kDefaultMiterLimit);
		std::vector<std::size_t>  outOfRoom = bands.segmentsWithoutBand;
		std::erase_if(outOfRoom, [&](std::size_t piece) {
			return pieceOf[piece] != kNewWall && std::ranges::binary_search(bandsBefore.segmentsWithoutBand, pieceOf[piece]);
		});
		if (outOfRoom.empty() && std::ranges::includes(bandsBefore.brokenJunctions, bands.brokenJunctions)) {
			return JoinRoom::Enough;
		}

		const auto joined = [&walls](std::size_t piece, const geometry::Vec2i64& end, std::size_t firstOther = 0) {
			for (std::size_t other = firstOther; other < walls.size(); ++other) {
				if (other != piece && (walls[other].a == end || walls[other].b == end)) {
					return true;
				}
			}
			return false;
		};
		JoinRoom room = JoinRoom::WallTooShort;
		for (const std::size_t piece : outOfRoom) {
			const bool betweenJoins = joined(piece, walls[piece].a) && joined(piece, walls[piece].b);
			// The rest of its wall can be gone: with no standing wall on it, what is left is a whole wall.
			const bool leftAlone = pieces[piece] == Piece::OfALongerWall && !joined(piece, walls[piece].a, newPieces.size()) &&
								   !joined(piece, walls[piece].b, newPieces.size());
			if (pieces[piece] == Piece::WholeWall || leftAlone) {
				return JoinRoom::WallTooShort;
			}
			if (betweenJoins) {
				room = JoinRoom::JoinsTooClose;
			} else if (room != JoinRoom::JoinsTooClose) {
				room = JoinRoom::WallEndTooClose;
			}
		}
		return room;
	}

	geometry::Vec2i64 pointAlong(geometry::Vec2i64 from, geometry::Vec2i64 to, std::int64_t distanceMm) {
		const double runX = static_cast<double>(to.x - from.x);
		const double runY = static_cast<double>(to.y - from.y);
		const double length = std::hypot(runX, runY);
		const double fraction = length > 0.0 ? static_cast<double>(distanceMm) / length : 0.0;
		return world::rounded(from, {runX * fraction, runY * fraction});
	}

	namespace {

		/// An opening's clear width along its wall `lengthMm` long, in whole millimetres from the wall's first end
		/// and kept on the wall: the one span its gap, its notch, and both its footprints are cut from.
		geometry::WallGap clearSpanMm(const Opening& opening, const assets::OpeningTypeDef& type, double lengthMm) {
			const double centre = static_cast<double>(opening.t) * lengthMm;
			const double half = static_cast<double>(type.widthMm) * 0.5;
			return {geometry::roundHalfUp(std::clamp(centre - half, 0.0, lengthMm)), geometry::roundHalfUp(std::clamp(centre + half, 0.0, lengthMm))};
		}

		/// The opening's clear width along its wall, `halfThick` to each side of the centreline.
		geometry::Ring footprintAcross(
			const ConstructionWorld& world, const world::Frame& frame, const Opening& opening, const WallSegment* wall, std::int64_t halfThick
		) {
			if (wall == nullptr) {
				return {};
			}
			const Vertex* v0 = world.getVertex(wall->v0);
			const Vertex* v1 = world.getVertex(wall->v1);
			if (v0 == nullptr || v1 == nullptr) {
				return {};
			}
			// Its wall's own numbers: read through places the opening could stand a millimetre off the wall.
			const std::optional<geometry::Vec2i64> from = vertexInFrame(frame, world, wall->v0);
			const std::optional<geometry::Vec2i64> to = vertexInFrame(frame, world, wall->v1);
			if (!from || !to) {
				return {};
			}
			const auto* type = assets::ConstructionRegistry::Get().getOpeningType(opening.type);
			if (type == nullptr || type->widthMm <= 0) {
				return {};
			}
			if (halfThick <= 0) {
				return {};
			}
			const double lengthMm = segmentLengthMm(v0, v1);
			if (lengthMm <= 0.0) {
				return {};
			}

			const geometry::WallGap span = clearSpanMm(opening, *type, lengthMm);
			return geometry::band(pointAlong(*from, *to, span.fromMm), pointAlong(*from, *to, span.toMm), halfThick);
		}

	} // namespace

	bool isDoor(const Opening& opening) {
		const auto* type = assets::ConstructionRegistry::Get().getOpeningType(opening.type);
		return type != nullptr && type->pathable;
	}

	world::WorldPoint openingMiddle(const ConstructionWorld& world, const Opening& opening) {
		const WallSegment* wall = world.getSegment(opening.segment);
		if (wall == nullptr) {
			return {};
		}
		const glm::dvec2 from(world.getVertex(wall->v0)->millimeters.x, world.getVertex(wall->v0)->millimeters.y);
		const glm::dvec2 to(world.getVertex(wall->v1)->millimeters.x, world.getVertex(wall->v1)->millimeters.y);
		return world.structureFrame(wall->structure).point(glm::mix(from, to, static_cast<double>(opening.t)) / 1000.0);
	}

	geometry::Ring openingFootprint(const ConstructionWorld& world, const world::Frame& frame, const Opening& opening) {
		const WallSegment* wall = world.getSegment(opening.segment);
		return wall == nullptr ? geometry::Ring{} : footprintAcross(world, frame, opening, wall, halfThicknessMm(*wall));
	}

	std::int64_t openingHalfThicknessMm(const Opening& opening) {
		const auto* thickness = assets::ConstructionRegistry::Get().getOpeningThickness(opening.thicknessPreset);
		return thickness == nullptr ? 0 : thickness->halfThicknessMm;
	}

	geometry::Ring openingLeafFootprint(const ConstructionWorld& world, const world::Frame& frame, const Opening& opening) {
		return footprintAcross(world, frame, opening, world.getSegment(opening.segment), openingHalfThicknessMm(opening));
	}

	namespace {
		// The opening's span on its wall `lengthMm` long into `gaps`, when the filter reads it.
		void addGap(const Opening& opening, double lengthMm, OpeningGapFilter filter, OpeningGaps& gaps) {
			if (filter.builtOnly && opening.state != FoundationState::Built) {
				return;
			}
			const auto* type = assets::ConstructionRegistry::Get().getOpeningType(opening.type);
			if (type == nullptr || type->widthMm <= 0 || (filter.doorsOnly && !type->pathable)) {
				return;
			}
			gaps.gaps.push_back(clearSpanMm(opening, *type, lengthMm));
			gaps.openings.push_back(opening.id);
			gaps.types.push_back(type);
		}
	} // namespace

	std::unordered_map<SegmentId, OpeningGaps> openingGapsBySegment(const ConstructionWorld& world, OpeningGapFilter filter) {
		std::unordered_map<SegmentId, OpeningGaps> result;
		for (const Opening& opening : world.openings()) {
			const WallSegment* segment = world.getSegment(opening.segment);
			if (segment == nullptr) {
				continue;
			}
			const Vertex* v0 = world.getVertex(segment->v0);
			const Vertex* v1 = world.getVertex(segment->v1);
			if (v0 == nullptr || v1 == nullptr) {
				continue;
			}
			addGap(opening, segmentLengthMm(v0, v1), filter, result[segment->id]);
		}
		return result;
	}

	geometry::WallBands wallBandsClearOfOpenings(
		const std::vector<geometry::WallSegment>&		   walls,
		std::span<const SegmentId>						   ids,
		const std::unordered_map<SegmentId, OpeningGaps>& openings
	) {
		assert(ids.size() == walls.size());
		std::vector<std::vector<geometry::WallGap>> gaps(walls.size());
		for (std::size_t index = 0; index < ids.size(); ++index) {
			if (const auto found = openings.find(ids[index]); found != openings.end()) {
				gaps[index] = found->second.gaps;
			}
		}
		return geometry::resolveWallBands(walls, geometry::kDefaultMiterLimit, gaps);
	}

} // namespace construction
