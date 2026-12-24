#include "SightJoins.h"

#include "OpeningGeometry.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <globe/Frame.h>
#include <globe/Place.h>
#include <globe/StructureJoin.h>
#include <offset/WallOffset.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <utility>

namespace construction {

	namespace {

		// Walls that share corners, as solid rings, each with the wall it is of.
		struct Solids {
			std::vector<geometry::Ring> rings;
			std::vector<SegmentId>		walls;

			void add(geometry::Ring ring, SegmentId wall) {
				if (ring.size() >= 3) {
					rings.push_back(std::move(ring));
					walls.push_back(wall);
				}
			}
		};

		// The parts of `structure`'s built walls that stop sight, one for each wall graph.
		std::vector<Solids> solidsOf(const ConstructionWorld& world, const StructureGroup& structure) {
			std::vector<geometry::WallSegment> segments;
			std::vector<SegmentId>			   ids;
			for (const SegmentId id : structure.walls) {
				const WallSegment&				 wall = *world.getSegment(id);
				const std::optional<WallInFrame> ends = inFrame(structure.frame, world, wall);
				const std::int64_t				 half = halfThicknessMm(wall);
				if (isBuilt(wall) && ends && half > 0 && ends->start != ends->end) {
					segments.push_back({ends->start, ends->end, half});
					ids.push_back(id);
				}
			}
			const std::unordered_map<SegmentId, OpeningGaps> every = openingGapsBySegment(world, {});
			const std::unordered_map<SegmentId, OpeningGaps> cut = openingGapsBySegment(world, {.builtOnly = true});

			std::vector<Solids> graphs;
			for (const std::vector<std::size_t>& graph : geometry::connectedWallGraphs(segments)) {
				std::vector<geometry::WallSegment>			members;
				std::vector<SegmentId>						memberIds;
				std::vector<std::vector<geometry::WallGap>> open;
				for (const std::size_t index : graph) {
					members.push_back(segments[index]);
					memberIds.push_back(ids[index]);
					std::vector<geometry::WallGap>& gaps = open.emplace_back();
					if (const auto openings = cut.find(ids[index]); openings != cut.end()) {
						for (std::size_t opening = 0; opening < openings->second.gaps.size(); ++opening) {
							const assets::OpeningTypeDef& type = *openings->second.types[opening];
							if (type.pathable || type.transparentToSight) {
								gaps.push_back(openings->second.gaps[opening]);
							}
						}
					}
				}
				const geometry::WallBands					 bands = wallBandsClearOfOpenings(members, memberIds, every);
				Solids&										 solids = graphs.emplace_back();
				std::vector<std::vector<geometry::WallSpan>> spans = geometry::wallSpans(members, open, bands);
				for (std::size_t member = 0; member < members.size(); ++member) {
					for (geometry::WallSpan& span : spans[member]) {
						if (span.gap == geometry::kSolidSpan) {
							solids.add(std::move(span.ring), memberIds[member]);
						}
					}
				}
				for (std::size_t junction = 0; junction < bands.junctions.size(); ++junction) {
					solids.add(bands.junctions[junction], memberIds[std::ranges::min(bands.junctionSegments[junction])]);
				}
			}
			return graphs;
		}

	} // namespace

	std::vector<SightJoin> sightJoins(const ConstructionWorld& world, const StructureGroup& structure) {
		// joinPieces works on a planet, and the flat map's frames have none of their own: on the largest one, at its
		// equator, a frame is flat to under a tenth of a millimetre over a structure.
		const geometry::globe::Planet planet(geometry::globe::kLargestPlanetRadiusMillimeters);
		const geometry::globe::Frame  ground(planet, geometry::globe::placeAtLatitudeLongitude(planet, 0.0, 0.0));
		const std::vector<Solids>	  graphs = solidsOf(world, structure);
		std::vector<SightJoin>		  joins;
		for (std::size_t first = 0; first < graphs.size(); ++first) {
			for (std::size_t second = first + 1; second < graphs.size(); ++second) {
				for (const geometry::globe::JoinPiece& piece : geometry::globe::joinPieces(
						 planet, {.frame = ground, .rings = graphs[first].rings}, {.frame = ground, .rings = graphs[second].rings}
					 )) {
					geometry::Ring ring;
					for (const geometry::globe::Place& corner : piece.corners) {
						const geometry::Vec2i64 point = ground.toMillimeters(corner);
						if (ring.empty() || (ring.back() != point && ring.front() != point)) {
							ring.push_back(point);
						}
					}
					joins.push_back(
						{.firstWall = graphs[first].walls[piece.firstRing],
						 .secondWall = graphs[second].walls[piece.secondRing],
						 .ring = std::move(ring)}
					);
				}
			}
		}
		return joins;
	}

} // namespace construction
