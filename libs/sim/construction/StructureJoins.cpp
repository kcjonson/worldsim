#include "StructureJoins.h"

#include "OpeningGeometry.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <globe/Frame.h>
#include <globe/Place.h>
#include <globe/StructureJoin.h>
#include <offset/WallOffset.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace construction {

	namespace {

		using geometry::Vec2i64;

		constexpr std::int64_t kJoinGapMm = geometry::globe::kJoinGapMillimeters;

		enum class Reader : std::uint8_t { Nav, Sight };

		struct Box {
			Vec2i64 low;
			Vec2i64 high;

			[[nodiscard]] bool within(const Box& other, std::int64_t gap) const {
				return low.x - gap <= other.high.x && other.low.x - gap <= high.x && low.y - gap <= other.high.y && other.low.y - gap <= high.y;
			}
		};

		Box boxOf(const geometry::Ring& ring) {
			Box box{ring.front(), ring.front()};
			for (const Vec2i64& point : ring) {
				box.low = {std::min(box.low.x, point.x), std::min(box.low.y, point.y)};
				box.high = {std::max(box.high.x, point.x), std::max(box.high.y, point.y)};
			}
			return box;
		}

		// Walls that share corners, as solid rings in their structure's millimetres, each with the wall it is of.
		struct Solids {
			std::vector<geometry::Ring> rings;
			std::vector<SegmentId>		walls;
			std::vector<bool>			runOns; // whether it is what a free end would run on by, no part of the wall

			void add(geometry::Ring ring, SegmentId wall, bool runOn = false) {
				if (ring.size() >= 3) {
					rings.push_back(std::move(ring));
					walls.push_back(wall);
					runOns.push_back(runOn);
				}
			}
		};

		// How far from `from` along the unit vector `way` the outline is crossed, the nearest crossing.
		double distanceToOutline(const geometry::Vec2d& from, const geometry::Vec2d& way, const geometry::Ring& outline) {
			double nearest = std::numeric_limits<double>::max();
			for (std::size_t edge = 0; edge < outline.size(); ++edge) {
				const Vec2i64&		  start = outline[edge];
				const Vec2i64&		  end = outline[(edge + 1) % outline.size()];
				const geometry::Vec2d run{static_cast<double>(end.x - start.x), static_cast<double>(end.y - start.y)};
				const geometry::Vec2d to{static_cast<double>(start.x) - from.x, static_cast<double>(start.y) - from.y};
				const double		  denominator = way.x * run.y - way.y * run.x;
				if (denominator == 0.0) {
					continue;
				}
				const double distance = (to.x * run.y - to.y * run.x) / denominator;
				const double share = (to.x * way.y - to.y * way.x) / denominator;
				if (distance >= 0.0 && share >= 0.0 && share <= 1.0) {
					nearest = std::min(nearest, distance);
				}
			}
			return nearest;
		}

		// The ground between the free end of a wall at `end`, running from `from`, and its floor's edge, where the end is as
		// near the edge as a flush corner puts it; empty for any other end. It holds a little of the wall too.
		geometry::Ring runOnOf(const Vec2i64& end, const Vec2i64& from, std::int64_t half, const geometry::Ring& floor) {
			const geometry::Vec2d run{static_cast<double>(end.x - from.x), static_cast<double>(end.y - from.y)};
			const double		  length = std::hypot(run.x, run.y);
			const geometry::Vec2d way{run.x / length, run.y / length};
			const auto			  halfWidth = static_cast<double>(half);
			double				  toEdge = std::numeric_limits<double>::max();
			for (const double side : {-halfWidth, 0.0, halfWidth}) {
				toEdge = std::min(
					toEdge, distanceToOutline({static_cast<double>(end.x) - way.y * side, static_cast<double>(end.y) + way.x * side}, way, floor)
				);
			}
			const auto safety = static_cast<double>(snap_guides::kFlushInsetSafetyMm);
			if (toEdge <= safety || toEdge > halfWidth + safety + static_cast<double>(kSeamSlackMm)) {
				return {};
			}
			const double hold = std::min(static_cast<double>(geometry::globe::kJoinOverlapMillimeters), length);
			const double past = toEdge - safety;
			return geometry::band(world::rounded(end, {-way.x * hold, -way.y * hold}), world::rounded(end, {way.x * past, way.y * past}), half);
		}

		// Whether solids hold what their free ends would run on by, for joining to another structure.
		enum class FreeEnds : std::uint8_t { AsDrawn, RunOn };

		// The solid parts of `structure`'s walls to `reader`, one for each wall graph.
		std::vector<Solids> solidsOf(
			const ConstructionWorld& world, const StructureGroup& structure, Reader reader, SeamWalls which, SegmentId takenAsBuilt, FreeEnds freeEnds
		) {
			const auto stands = [&](const WallSegment& wall) { return which == SeamWalls::Every || isBuilt(wall) || wall.id == takenAsBuilt; };
			std::vector<geometry::WallSegment> segments;
			std::vector<SegmentId>			   ids;
			for (const SegmentId id : structure.walls) {
				const WallSegment& wall = *world.getSegment(id);
				if (!stands(wall)) {
					continue;
				}
				const std::optional<WallInFrame> ends = inFrame(structure.frame, world, wall);
				const std::int64_t				 half = halfThicknessMm(wall);
				if (ends && half > 0 && ends->start != ends->end) {
					segments.push_back({ends->start, ends->end, half});
					ids.push_back(id);
				}
			}
			const std::unordered_map<SegmentId, OpeningGaps> every = openingGapsBySegment(world, {});
			const std::unordered_map<SegmentId, OpeningGaps> cut = openingGapsBySegment(world, {.builtOnly = which == SeamWalls::Built});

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
							if (type.pathable || (reader == Reader::Sight && type.transparentToSight)) {
								gaps.push_back(openings->second.gaps[opening]);
							}
						}
					}
				}
				const geometry::WallBands bands = wallBandsClearOfOpenings(members, memberIds, every);
				Solids&					  solids = graphs.emplace_back();
				std::vector<std::vector<geometry::WallSpan>> spans = geometry::wallSpans(members, open, bands);
				for (std::size_t member = 0; member < members.size(); ++member) {
					for (geometry::WallSpan& span : spans[member]) {
						if (span.gap == geometry::kSolidSpan) {
							solids.add(std::move(span.ring), memberIds[member]);
						}
					}
					if (freeEnds == FreeEnds::AsDrawn) {
						continue;
					}
					const WallSegment&					wall = *world.getSegment(memberIds[member]);
					const Foundation*					host = world.get(wall.hostFoundation);
					const std::optional<geometry::Ring> floor = host != nullptr ? inFrame(structure.frame, world, *host) : std::nullopt;
					const geometry::WallSegment&		drawn = members[member];
					for (const auto& [vertex, end, from] : {std::tuple{wall.v0, drawn.a, drawn.b}, std::tuple{wall.v1, drawn.b, drawn.a}}) {
						const bool free = std::ranges::none_of(world.getVertex(vertex)->segments, [&](SegmentId other) {
							return other != wall.id && stands(*world.getSegment(other));
						});
						if (free && floor) {
							solids.add(runOnOf(end, from, drawn.halfThicknessMm, *floor), wall.id, true);
						}
					}
				}
				for (std::size_t junction = 0; junction < bands.junctions.size(); ++junction) {
					solids.add(bands.junctions[junction], memberIds[std::ranges::min(bands.junctionSegments[junction])]);
				}
			}
			return graphs;
		}

		// Where two structures' frames stand on the ground, for joinPieces, which works on a planet: on the largest one,
		// at its equator, flat and square to each other to under a tenth of a millimetre over any two structures that
		// touch. The flat map's frames have no planet of their own.
		class JoinGround {
		  public:
			JoinGround(const world::Frame& firstFrame, const world::Frame& secondFrame)
				: planet(geometry::globe::kLargestPlanetRadiusMillimeters),
				  first(planet, geometry::globe::placeAtLatitudeLongitude(planet, 0.0, 0.0)),
				  second(planet, first.toPlace(firstFrame.millimeters(secondFrame.point(Vec2i64{0, 0})))) {}

			// The pieces between the rings of `one` and of `other` that come near each other, in the first frame's
			// millimetres.
			void join(const Solids& one, const Solids& other, const world::Frame& from, const world::Frame& to, bool opaque, std::vector<StructureJoin>& out)
				const {
				const std::vector<std::size_t> near = ringsNear(one, from, other, to);
				if (near.empty()) {
					return;
				}
				const std::vector<std::size_t> far = ringsNear(other, to, one, from);
				const std::vector<geometry::Ring> firstRings = pick(one, near);
				const std::vector<geometry::Ring> secondRings = pick(other, far);
				for (const geometry::globe::JoinPiece& piece :
					 geometry::globe::joinPieces(planet, {.frame = first, .rings = firstRings}, {.frame = second, .rings = secondRings})) {
					geometry::Ring ring;
					for (const geometry::globe::Place& corner : piece.corners) {
						const Vec2i64 point = first.toMillimeters(corner);
						if (ring.empty() || (ring.back() != point && ring.front() != point)) {
							ring.push_back(point);
						}
					}
					for (const auto& [solids, index] : {std::pair{&one, near[piece.firstRing]}, std::pair{&other, far[piece.secondRing]}}) {
						if (solids->runOns[index]) {
							const std::optional<geometry::Ring> runOn = movedToFrame(solids == &one ? from : to, from, solids->rings[index]);
							ring.insert(ring.end(), runOn->begin(), runOn->end());
							ring = geometry::convexHull(std::move(ring));
						}
					}
					out.push_back(
						{.firstWall = one.walls[near[piece.firstRing]],
						 .secondWall = other.walls[far[piece.secondRing]],
						 .ring = std::move(ring),
						 .opaque = opaque}
					);
				}
			}

		  private:
			static std::vector<geometry::Ring> pick(const Solids& solids, const std::vector<std::size_t>& chosen) {
				std::vector<geometry::Ring> rings;
				for (const std::size_t index : chosen) {
					rings.push_back(solids.rings[index]);
				}
				return rings;
			}

			// The rings of `solids` whose boxes come near one of `others`.
			static std::vector<std::size_t>
			ringsNear(const Solids& solids, const world::Frame& frame, const Solids& others, const world::Frame& othersFrame) {
				std::vector<Box> boxes;
				for (const geometry::Ring& ring : others.rings) {
					if (const std::optional<geometry::Ring> moved = movedToFrame(othersFrame, frame, ring)) {
						boxes.push_back(boxOf(*moved));
					}
				}
				std::vector<std::size_t> near;
				for (std::size_t index = 0; index < solids.rings.size(); ++index) {
					const Box box = boxOf(solids.rings[index]);
					if (std::ranges::any_of(boxes, [&box](const Box& other) { return box.within(other, kJoinGapMm + 2); })) {
						near.push_back(index);
					}
				}
				return near;
			}

			geometry::globe::Planet planet;
			geometry::globe::Frame	first;
			geometry::globe::Frame	second;
		};

		// Whether some foundation of `first` and one of `second` come near enough for walls on them to be joined.
		bool foundationsNear(const ConstructionWorld& world, const StructureGroup& first, const StructureGroup& second) {
			std::vector<std::pair<Box, geometry::Ring>> others;
			for (const FoundationId id : second.foundations) {
				if (std::optional<geometry::Ring> ring = inFrame(first.frame, world, *world.get(id))) {
					const Box box = boxOf(*ring);
					others.emplace_back(box, std::move(*ring));
				}
			}
			return std::ranges::any_of(first.foundations, [&](FoundationId id) {
				const geometry::Ring& ring = world.get(id)->ringMillimeters;
				const Box			  box = boxOf(ring);
				return std::ranges::any_of(others, [&](const auto& other) {
					return box.within(other.first, kJoinGapMm + 2) && bandsCloserThan(ring, other.second, kJoinGapMm + 2);
				});
			});
		}

		// For each structure, the index of the first it is joined with.
		std::vector<std::size_t> joinedRoots(const ConstructionWorld& world, const std::vector<StructureGroup>& structures) {
			std::vector<std::size_t> parent(structures.size());
			std::iota(parent.begin(), parent.end(), std::size_t{0});
			const auto root = [&parent](std::size_t index) {
				while (parent[index] != index) {
					index = parent[index];
				}
				return index;
			};
			for (std::size_t first = 0; first < structures.size(); ++first) {
				for (std::size_t second = first + 1; second < structures.size(); ++second) {
					const std::size_t one = root(first);
					const std::size_t other = root(second);
					if (one != other && foundationsNear(world, structures[first], structures[second])) {
						parent[std::max(one, other)] = std::min(one, other);
					}
				}
			}
			for (std::size_t index = 0; index < parent.size(); ++index) {
				parent[index] = root(index);
			}
			return parent;
		}

		StructureGroup gathered(const std::vector<StructureGroup>& structures, const std::vector<std::size_t>& roots, std::size_t root) {
			StructureGroup group = structures[root];
			for (std::size_t index = root + 1; index < structures.size(); ++index) {
				if (roots[index] != root) {
					continue;
				}
				const StructureGroup& other = structures[index];
				group.foundations.insert(group.foundations.end(), other.foundations.begin(), other.foundations.end());
				group.walls.insert(group.walls.end(), other.walls.begin(), other.walls.end());
				group.removals.insert(group.removals.end(), other.removals.begin(), other.removals.end());
			}
			std::ranges::sort(group.foundations);
			std::ranges::sort(group.walls);
			std::ranges::sort(group.removals);
			return group;
		}

		// The pieces between each structure `held` holds and every one begun after it, in `held`'s frame.
		std::vector<StructureJoin>
		joinsFrom(const ConstructionWorld& world, const StructureGroup& held, Reader reader, SeamWalls which, SegmentId takenAsBuilt) {
			std::vector<StructureJoin>		   joins;
			const std::vector<StructureGroup>& structures = world.structures();
			if (structures.size() < 2) {
				return joins;
			}
			std::unordered_map<StructureId, std::vector<Solids>> solids;
			const auto											 of = [&](const StructureGroup& structure) -> const std::vector<Solids>& {
				const auto found = solids.find(structure.id);
				return found != solids.end() ? found->second
											 : solids.emplace(structure.id, solidsOf(world, structure, reader, which, takenAsBuilt, FreeEnds::RunOn)).first->second;
			};
			for (std::size_t first = 0; first < structures.size(); ++first) {
				const StructureGroup& one = structures[first];
				if (one.walls.empty() || !held.holdsWall(one.walls.front())) {
					continue;
				}
				for (std::size_t second = first + 1; second < structures.size(); ++second) {
					const StructureGroup& other = structures[second];
					if (other.walls.empty() || !foundationsNear(world, one, other)) {
						continue;
					}
					const JoinGround		   ground(one.frame, other.frame);
					std::vector<StructureJoin> between;
					for (const Solids& oneGraph : of(one)) {
						for (const Solids& otherGraph : of(other)) {
							ground.join(oneGraph, otherGraph, one.frame, other.frame, reader == Reader::Sight, between);
						}
					}
					for (StructureJoin& join : between) {
						if (std::optional<geometry::Ring> ring = movedToFrame(one.frame, held.frame, join.ring)) {
							join.ring = std::move(*ring);
							joins.push_back(std::move(join));
						}
					}
				}
			}
			return joins;
		}

	} // namespace

	std::vector<StructureJoin>
	navJoins(const ConstructionWorld& world, const StructureGroup& structure, SeamWalls walls, SegmentId takenAsBuilt) {
		return joinsFrom(world, structure, Reader::Nav, walls, takenAsBuilt);
	}

	std::vector<StructureJoin> sightJoins(const ConstructionWorld& world, const StructureGroup& structure) {
		std::vector<StructureJoin> joins = joinsFrom(world, structure, Reader::Sight, SeamWalls::Built, kInvalidSegment);
		const std::vector<Solids>  graphs = solidsOf(world, structure, Reader::Sight, SeamWalls::Built, kInvalidSegment, FreeEnds::AsDrawn);
		const JoinGround		   ground(structure.frame, structure.frame);
		for (std::size_t first = 0; first < graphs.size(); ++first) {
			for (std::size_t second = first + 1; second < graphs.size(); ++second) {
				ground.join(graphs[first], graphs[second], structure.frame, structure.frame, true, joins);
			}
		}
		return joins;
	}

	std::vector<StructureGroup> joinedStructures(const ConstructionWorld& world) {
		const std::vector<StructureGroup>& structures = world.structures();
		const std::vector<std::size_t>	   roots = joinedRoots(world, structures);
		std::vector<StructureGroup>		   groups;
		for (std::size_t index = 0; index < structures.size(); ++index) {
			if (roots[index] == index) {
				groups.push_back(gathered(structures, roots, index));
			}
		}
		return groups;
	}

	StructureGroup joinedWith(const ConstructionWorld& world, const StructureGroup& structure) {
		const std::vector<StructureGroup>& structures = world.structures();
		const auto						   found = std::ranges::find(structures, structure.id, &StructureGroup::id);
		if (structures.size() < 2 || found == structures.end()) {
			return structure;
		}
		const std::vector<std::size_t> roots = joinedRoots(world, structures);
		return gathered(structures, roots, roots[static_cast<std::size_t>(std::distance(structures.begin(), found))]);
	}

} // namespace construction
