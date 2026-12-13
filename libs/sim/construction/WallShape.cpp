#include "construction/WallShape.h"

#include "construction/OpeningGeometry.h"
#include "construction/SeamClosure.h"

#include <assets/ConstructionRegistry.h>
#include <boolean/RingBoolean.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace construction {

	namespace {

		std::uint64_t hashPoint(std::uint64_t hash, const geometry::Vec2i64& point) {
			return foundation::hashCombine(foundation::hashCombine(hash, static_cast<std::uint64_t>(point.x)), static_cast<std::uint64_t>(point.y));
		}

		std::uint64_t hashText(std::uint64_t hash, const std::string& text) {
			return foundation::hashCombine(hash, foundation::hashBytes(text.data(), text.size()));
		}

		/// A piece of a closure's ground thinner than this (twice its area over its outline's length) is the rounding of
		/// the closure's corners against the bands' and is not drawn.
		constexpr double kLeastFillThicknessMm = 1.0;

		double lengthMm(const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
			return std::hypot(static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y));
		}

		bool thickEnough(const geometry::Ring& ring) {
			double outline = 0.0;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				outline += lengthMm(ring[corner], ring[(corner + 1) % ring.size()]);
			}
			return outline > 0.0 && geometry::signedAreaDoubled(ring).toDouble() >= kLeastFillThicknessMm * outline;
		}

		/// The closures the walls are drawn joined by: the built walls' own, which rooms and nav go by, and then those
		/// that count a blueprint, so a wall not yet built is drawn joined to the wall it will close against.
		std::vector<SeamClosure> drawnClosures(const ConstructionWorld& world) {
			std::vector<SeamClosure> closures = seamClosures(world, SeamWalls::Built);
			const std::size_t		 builtCount = closures.size();
			for (SeamClosure& closure : seamClosures(world, SeamWalls::Every)) {
				const bool held = std::any_of(closures.begin(), closures.begin() + static_cast<std::ptrdiff_t>(builtCount), [&](const SeamClosure& built) {
					return built.shape == closure.shape && built.wall == closure.wall && built.partner == closure.partner &&
						   built.end == closure.end && built.partnerEnd == closure.partnerEnd;
				});
				if (!held) {
					closures.push_back(std::move(closure));
				}
			}
			return closures;
		}

		/// One topological graph: its members as indices into the usable segments, by segment id, and its bands.
		struct TopologicalGraph {
			std::vector<std::size_t>		   members;
			std::vector<geometry::WallSegment> segments;
			geometry::WallBands				   bands;
		};

		/// A closure's ground between the graphs it joins, before the graphs are one shape.
		struct PendingFill {
			geometry::Ring			 ring;
			std::vector<std::size_t> walls; // usable indices
		};
		struct PendingSeamEnd {
			std::size_t	 wall = 0; // usable index
			bool		 atB = false;
			std::size_t	 fill = 0; // into the pending fills
			std::int64_t reachMm = 0;
		};

	} // namespace

	std::vector<WallGraphShape> wallGraphShapes(const ConstructionWorld& world, double taperFraction) {
		const std::vector<WallSegment>&	   records = world.segments();
		std::vector<std::size_t>		   usable;
		std::vector<geometry::WallSegment> usableSegments;
		std::unordered_map<SegmentId, std::size_t> usableOf;
		for (std::size_t index = 0; index < records.size(); ++index) {
			const WallSegment& record = records[index];
			const Vertex*	   start = world.getVertex(record.v0);
			const Vertex*	   end = world.getVertex(record.v1);
			const std::int64_t half = halfThicknessMm(record);
			if (start != nullptr && end != nullptr && half > 0) {
				usableOf.emplace(record.id, usable.size());
				usable.push_back(index);
				usableSegments.push_back({start->pos, end->pos, half});
			}
		}
		const std::unordered_map<SegmentId, OpeningGaps> gapsBySegment = openingGapsBySegment(world, {});

		std::vector<TopologicalGraph> graphs;
		std::vector<std::size_t>	  graphOf(usable.size(), 0);
		std::vector<std::size_t>	  placeInGraph(usable.size(), 0);
		for (std::vector<std::size_t>& members : geometry::connectedWallGraphs(usableSegments)) {
			std::sort(members.begin(), members.end(), [&](std::size_t left, std::size_t right) {
				return records[usable[left]].id < records[usable[right]].id;
			});
			TopologicalGraph graph;
			for (const std::size_t member : members) {
				graphOf[member] = graphs.size();
				placeInGraph[member] = graph.segments.size();
				graph.segments.push_back(usableSegments[member]);
			}
			graph.members = std::move(members);
			graph.bands = geometry::resolveWallBands(graph.segments, geometry::kDefaultMiterLimit);
			graphs.push_back(std::move(graph));
		}

		// Section 5.7: a closure's ground is its fill between the walls it joins (within the hull of their bands and
		// the junctions at their ends, so not the sliver the fill reaches past a wall's outer face to the foundation's
		// edge), less the bands and junctions of the graphs it joins and less the ground of the closures before it, so
		// the pieces tile with the walls. Graphs a closure joins are one shape.
		std::vector<PendingFill>	pendingFills;
		std::vector<PendingSeamEnd> pendingEnds;
		std::vector<std::size_t>	joined(graphs.size());
		std::iota(joined.begin(), joined.end(), std::size_t{0});
		const auto shapeOf = [&](std::size_t graph) {
			while (joined[graph] != graph) {
				graph = joined[graph] = joined[joined[graph]];
			}
			return graph;
		};
		for (const SeamClosure& closure : drawnClosures(world)) {
			std::vector<std::size_t> walls;
			const auto				 take = [&](SegmentId id) {
				  const auto found = usableOf.find(id);
				  if (found != usableOf.end() && std::find(walls.begin(), walls.end(), found->second) == walls.end()) {
					  walls.push_back(found->second);
				  }
				  return found != usableOf.end();
			};
			if (!take(closure.wall) || !take(closure.partner)) {
				continue;
			}
			if (closure.shape == SeamClosureShape::CornerToCorner) {
				// Every wall at either corner: the closure's fill lies against each of them.
				for (const VertexId corner : {closure.end, closure.partnerEnd}) {
					if (const Vertex* vertex = world.getVertex(corner)) {
						for (const SegmentId id : vertex->segments) {
							take(id);
						}
					}
				}
			}
			std::sort(walls.begin(), walls.end());
			const bool accepted = std::all_of(walls.begin(), walls.end(), [&](std::size_t wall) {
				return geometry::bandsAccepted(graphs[graphOf[wall]].bands);
			});
			if (!accepted || closure.fill.size() < 3) {
				continue; // a rejected graph has no bands to join, and keeps its own drawing
			}
			std::vector<geometry::Ring>	   solid;
			std::vector<std::size_t>	   seen;
			std::vector<geometry::Vec2i64> between;
			for (const std::size_t wall : walls) {
				const std::size_t		   graph = graphOf[wall];
				const geometry::WallBands& bands = graphs[graph].bands;
				between.insert(between.end(), bands.bands[placeInGraph[wall]].begin(), bands.bands[placeInGraph[wall]].end());
				for (std::size_t junction = 0; junction < bands.junctions.size(); ++junction) {
					const std::vector<std::size_t>& meeting = bands.junctionSegments[junction];
					if (std::find(meeting.begin(), meeting.end(), placeInGraph[wall]) != meeting.end()) {
						between.insert(between.end(), bands.junctions[junction].begin(), bands.junctions[junction].end());
					}
				}
				if (std::find(seen.begin(), seen.end(), graph) != seen.end()) {
					continue;
				}
				seen.push_back(graph);
				solid.insert(solid.end(), graphs[graph].bands.bands.begin(), graphs[graph].bands.bands.end());
				solid.insert(solid.end(), graphs[graph].bands.junctions.begin(), graphs[graph].bands.junctions.end());
			}
			for (const PendingFill& before : pendingFills) {
				solid.push_back(before.ring);
			}
			const std::size_t firstPiece = pendingFills.size();
			for (geometry::RegionPolygon& piece : geometry::regionOfFills(
					 std::vector<std::vector<geometry::Ring>>{{closure.fill}, {geometry::convexHull(std::move(between))}},
					 std::vector<std::vector<geometry::Ring>>{solid}
				 )) {
				if (thickEnough(piece.outer)) {
					pendingFills.push_back({.ring = std::move(piece.outer), .walls = walls});
				}
			}
			if (pendingFills.size() == firstPiece) {
				continue; // the bands meet already
			}
			// The lower graph is the root, so the shapes stay in the order of their smallest segment ids.
			for (const std::size_t graph : seen) {
				const std::size_t first = std::min(shapeOf(graph), shapeOf(seen.front()));
				const std::size_t second = std::max(shapeOf(graph), shapeOf(seen.front()));
				joined[second] = first;
			}
			if (closure.shape != SeamClosureShape::EndToEnd && closure.shape != SeamClosureShape::EndToWallSide) {
				continue;
			}
			// The closure's one link runs from the closing wall's free end to the wall across the seam.
			const SeamLink&	   link = closure.links.front();
			const double	   length = lengthMm(link.from, link.to);
			const std::size_t  wall = usableOf.at(closure.wall);
			const std::size_t  partner = usableOf.at(closure.partner);
			// The closing wall's end is free. The wall across the seam may end at a corner of its own, which is no seam end.
			pendingEnds.push_back(
				{.wall = wall,
				 .atB = records[usable[wall]].v1 == closure.end,
				 .fill = firstPiece,
				 .reachMm = closure.shape == SeamClosureShape::EndToEnd
								? std::llround(length)
								: std::max<std::int64_t>(0, std::llround(length) - usableSegments[partner].halfThicknessMm)}
			);
			const Vertex* partnerEnd = world.getVertex(closure.partnerEnd);
			if (closure.shape == SeamClosureShape::EndToEnd && partnerEnd != nullptr && partnerEnd->segments.size() == 1) {
				pendingEnds.push_back(
					{.wall = partner, .atB = records[usable[partner]].v1 == closure.partnerEnd, .fill = firstPiece, .reachMm = std::llround(length)}
				);
			}
		}

		// The shapes: each set of joined graphs, its members by segment id.
		std::vector<std::vector<std::size_t>> shapeGraphs(graphs.size());
		for (std::size_t graph = 0; graph < graphs.size(); ++graph) {
			shapeGraphs[shapeOf(graph)].push_back(graph);
		}

		std::vector<WallGraphShape> shapes;
		for (std::size_t root = 0; root < graphs.size(); ++root) {
			if (shapeGraphs[root].empty()) {
				continue;
			}
			const bool				 alone = shapeGraphs[root].size() == 1;
			std::vector<std::size_t> graph;
			for (const std::size_t part : shapeGraphs[root]) {
				graph.insert(graph.end(), graphs[part].members.begin(), graphs[part].members.end());
			}
			std::sort(graph.begin(), graph.end(), [&](std::size_t left, std::size_t right) {
				return records[usable[left]].id < records[usable[right]].id;
			});
			WallGraphShape shape;
			std::unordered_map<std::size_t, std::size_t> memberOf; // usable index to its place in the shape
			for (const std::size_t usableIndex : graph) {
				const WallSegment& record = records[usable[usableIndex]];
				memberOf.emplace(usableIndex, shape.segments.size());
				shape.segments.push_back(record.id);
				shape.geometrySegments.push_back(usableSegments[usableIndex]);
				shape.taperMm.push_back(std::llround(taperFraction * static_cast<double>(2 * usableSegments[usableIndex].halfThicknessMm)));
				shape.built.push_back(isBuilt(record) ? 1 : 0);
			}
			// Joined graphs share no vertex, so their bands resolved together are each graph's own.
			shape.bands = alone ? std::move(graphs[root].bands) : geometry::resolveWallBands(shape.geometrySegments, geometry::kDefaultMiterLimit);
			std::vector<std::size_t> fillOf(pendingFills.size(), pendingFills.size());
			for (std::size_t pending = 0; pending < pendingFills.size(); ++pending) {
				if (shapeOf(graphOf[pendingFills[pending].walls.front()]) != root) {
					continue;
				}
				fillOf[pending] = shape.fills.size();
				geometry::WallFill fill{.ring = pendingFills[pending].ring, .segments = {}};
				for (const std::size_t wall : pendingFills[pending].walls) {
					fill.segments.push_back(memberOf.at(wall));
				}
				shape.fills.push_back(std::move(fill));
			}
			for (const PendingSeamEnd& end : pendingEnds) {
				if (fillOf[end.fill] != pendingFills.size()) {
					shape.seamEnds.push_back({.segment = memberOf.at(end.wall), .atB = end.atB, .fill = fillOf[end.fill], .reachMm = end.reachMm});
				}
			}

			std::uint64_t shapeHash = foundation::kFnvOffset;
			for (std::size_t member = 0; member < graph.size(); ++member) {
				const WallSegment& record = records[usable[graph[member]]];
				shapeHash = foundation::hashCombine(shapeHash, record.id);
				shapeHash = hashText(shapeHash, record.material);
				shapeHash = foundation::hashCombine(shapeHash, static_cast<std::uint64_t>(shape.taperMm[member]));
				shapeHash = foundation::hashCombine(shapeHash, shape.built[member]);
				// A rejected graph has no footprint to hash, and its centrelines come from these.
				const geometry::WallSegment& segment = shape.geometrySegments[member];
				shapeHash = hashPoint(hashPoint(shapeHash, segment.a), segment.b);
				shapeHash = foundation::hashCombine(shapeHash, static_cast<std::uint64_t>(segment.halfThicknessMm));
			}

			for (const geometry::WallFill& fill : shape.fills) {
				shapeHash = foundation::hashCombine(shapeHash, fill.ring.size());
				for (const geometry::Vec2i64& corner : fill.ring) {
					shapeHash = hashPoint(shapeHash, corner);
				}
				for (const std::size_t wall : fill.segments) {
					shapeHash = foundation::hashCombine(shapeHash, wall);
				}
			}
			for (const WallSeamEnd& end : shape.seamEnds) {
				for (const std::uint64_t value : {static_cast<std::uint64_t>(end.segment), static_cast<std::uint64_t>(end.atB ? 1 : 0),
												  static_cast<std::uint64_t>(end.fill), static_cast<std::uint64_t>(end.reachMm)}) {
					shapeHash = foundation::hashCombine(shapeHash, value);
				}
			}

			if (shape.accepted()) {
				shape.footprint = geometry::wallPiecesAndOutline(shape.geometrySegments, {}, shape.bands, shape.fills).outline;
				shape.origin = shape.footprint.front().from;
				std::uint64_t footprintHash = foundation::kFnvOffset;
				for (const geometry::OutlineEdge& edge : shape.footprint) {
					shape.origin = std::min(shape.origin, edge.from);
					footprintHash = hashPoint(hashPoint(footprintHash, edge.from), edge.to);
				}
				shape.footprintHash = footprintHash;
				shapeHash = foundation::hashCombine(shapeHash, footprintHash);

				for (std::size_t member = 0; member < graph.size(); ++member) {
					const WallSegment& record = records[usable[graph[member]]];
					const auto		   gaps = gapsBySegment.find(record.id);
					if (gaps == gapsBySegment.end()) {
						continue;
					}
					const OpeningGaps& openings = gaps->second;
					for (std::size_t index = 0; index < openings.gaps.size(); ++index) {
						const Opening* opening = world.getOpening(openings.openings[index]);
						WallNotchSpec  notch;
						notch.opening = openings.openings[index];
						notch.segment = record.id;
						const geometry::WallSegment& wall = shape.geometrySegments[member];
						notch.from = pointAlong(wall.a, wall.b, openings.gaps[index].fromMm);
						notch.to = pointAlong(wall.a, wall.b, openings.gaps[index].toMm);
						notch.wallHalfMm = shape.geometrySegments[member].halfThicknessMm;
						notch.openingHalfMm = opening != nullptr ? openingHalfThicknessMm(*opening) : 0;
						notch.sillMm = openings.types[index]->sillMm;
						notch.headMm = openings.types[index]->headMm;
						notch.door = openings.types[index]->pathable;
						notch.built = opening != nullptr && opening->state == FoundationState::Built;
						shape.notches.push_back(notch);
						shapeHash = foundation::hashCombine(shapeHash, notch.opening);
						shapeHash = hashPoint(hashPoint(shapeHash, notch.from), notch.to);
						shapeHash = foundation::hashCombine(shapeHash, (notch.door ? 2U : 0U) | (notch.built ? 1U : 0U));
						for (const std::int64_t value : {notch.openingHalfMm, notch.sillMm, notch.headMm}) {
							shapeHash = foundation::hashCombine(shapeHash, static_cast<std::uint64_t>(value));
						}
						if (opening != nullptr) {
							shapeHash = hashText(hashText(shapeHash, opening->type), opening->material);
						}
					}
				}
			}
			shape.shapeHash = shapeHash;
			shapes.push_back(std::move(shape));
		}
		std::sort(shapes.begin(), shapes.end(), [](const WallGraphShape& left, const WallGraphShape& right) {
			return left.segments.front() < right.segments.front();
		});
		return shapes;
	}

	std::vector<WallRegion> wallRegions(const WallGraphShape& shape, std::span<const std::uint16_t> heightSteps, std::span<const std::uint8_t> takenDown) {
		const std::size_t count = shape.geometrySegments.size();
		const auto		  goingDown = [&](std::size_t index) { return !takenDown.empty() && takenDown[index] != 0U; };
		std::vector<std::size_t> parent(count);
		std::iota(parent.begin(), parent.end(), std::size_t{0});
		const auto root = [&](std::size_t index) {
			while (parent[index] != index) {
				index = parent[index] = parent[parent[index]];
			}
			return index;
		};
		for (std::size_t first = 0; first < count; ++first) {
			const geometry::WallSegment& one = shape.geometrySegments[first];
			for (std::size_t second = first + 1; second < count; ++second) {
				const geometry::WallSegment& other = shape.geometrySegments[second];
				const bool					 touch = one.a == other.a || one.a == other.b || one.b == other.a || one.b == other.b;
				if (touch && heightSteps[first] == heightSteps[second] && shape.built[first] == shape.built[second] && goingDown(first) == goingDown(second)) {
					parent[root(second)] = root(first);
				}
			}
		}
		// Walls a fill joins meet through it as walls at a vertex do.
		for (const geometry::WallFill& fill : shape.fills) {
			for (const std::size_t first : fill.segments) {
				for (const std::size_t second : fill.segments) {
					if (first < second && heightSteps[first] == heightSteps[second] && shape.built[first] == shape.built[second] &&
						goingDown(first) == goingDown(second)) {
						parent[root(second)] = root(first);
					}
				}
			}
		}
		std::vector<WallRegion>	 regions;
		std::vector<std::size_t> regionOfRoot(count, count);
		for (std::size_t index = 0; index < count; ++index) {
			const std::size_t top = root(index);
			if (regionOfRoot[top] == count) {
				regionOfRoot[top] = regions.size();
				regions.push_back(
					{.members = {}, .heightSteps = heightSteps[index], .blueprint = shape.built[index] == 0U, .takenDown = goingDown(index)}
				);
			}
			regions[regionOfRoot[top]].members.push_back(index);
		}
		return regions;
	}

	std::uint16_t wallFullHeightSteps(float wallHeightMeters, float heightStepMeters) {
		const double steps = std::round(static_cast<double>(wallHeightMeters) / static_cast<double>(heightStepMeters));
		return static_cast<std::uint16_t>(std::clamp(steps, 1.0, static_cast<double>(kMaxWallHeightSteps)));
	}

	std::uint16_t wallHeightSteps(float progress, std::uint16_t fullSteps) {
		if (!(progress > 0.0F)) {
			return 0; // none, and no number: lround of a NaN is undefined
		}
		const double share = std::clamp(static_cast<double>(progress), 0.0, 1.0);
		return static_cast<std::uint16_t>(std::lround(share * static_cast<double>(fullSteps)));
	}

} // namespace construction
