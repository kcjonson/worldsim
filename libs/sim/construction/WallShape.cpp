#include "construction/WallShape.h"

#include "construction/OpeningGeometry.h"
#include "construction/SeamClosure.h"
#include "construction/StructureFrame.h"
#include "construction/StructureJoins.h"

#include <assets/ConstructionRegistry.h>
#include <boolean/RingBoolean.h>
#include <cedar/utils/Log.h>
#include <core/BoxTree.h>
#include <core/Vec2i64.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <compare>
#include <numeric>
#include <set>
#include <span>
#include <string>
#include <tuple>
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

		/// Whether a closure that closes an end (end to end, or against a wall's side) has what its seam ends are read
		/// from: its one link, its two walls, the closing wall's end that it names, and end to end the partner's free
		/// end. Any other closure has none to name. seamClosures gives no closure without them; one that came without would
		/// have its link read from an empty list, so it is passed over whole and its walls stay as they are alone.
		bool namesItsEnds(const ConstructionWorld& world, const SeamClosure& closure) {
			if (closure.shape != SeamClosureShape::EndToEnd && closure.shape != SeamClosureShape::EndToWallSide) {
				return true;
			}
			const WallSegment* closing = world.getSegment(closure.wall);
			const WallSegment* across = world.getSegment(closure.partner);
			if (closure.links.empty() || closing == nullptr || across == nullptr || (closure.end != closing->v0 && closure.end != closing->v1)) {
				return false;
			}
			const Vertex* partnerEnd = world.getVertex(closure.partnerEnd);
			return closure.shape != SeamClosureShape::EndToEnd || partnerEnd == nullptr || partnerEnd->segments.size() != 1 ||
				   closure.partnerEnd == across->v0 || closure.partnerEnd == across->v1;
		}

		bool thickEnough(const geometry::Ring& ring) {
			double outline = 0.0;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				outline += lengthMm(ring[corner], ring[(corner + 1) % ring.size()]);
			}
			return outline > 0.0 && geometry::signedAreaDoubled(ring).toDouble() >= kLeastFillThicknessMm * outline;
		}

		geometry::TreeBox boxOf(const geometry::Ring& ring) {
			geometry::TreeBox box{
				static_cast<double>(ring.front().x), static_cast<double>(ring.front().y), static_cast<double>(ring.front().x),
				static_cast<double>(ring.front().y)
			};
			for (const geometry::Vec2i64& point : ring) {
				box.lowX = std::min(box.lowX, static_cast<double>(point.x));
				box.lowY = std::min(box.lowY, static_cast<double>(point.y));
				box.highX = std::max(box.highX, static_cast<double>(point.x));
				box.highY = std::max(box.highY, static_cast<double>(point.y));
			}
			return box;
		}

		/// The closures the walls are drawn joined by: the built walls' own, which rooms and nav go by, and then those
		/// that count a blueprint, so a wall not yet built is drawn joined to the wall it will close against.
		std::vector<SeamClosure> drawnClosures(const ConstructionWorld& world, const StructureGroup& structure) {
			using Key = std::tuple<SeamClosureShape, SegmentId, SegmentId, VertexId, VertexId, geometry::Ring>;
			const auto keyOf = [](const SeamClosure& closure) {
				// Two walls of joined structures can have several pieces between them.
				return Key{closure.shape, closure.wall, closure.partner, closure.end, closure.partnerEnd, closure.acrossStructures ? closure.fill : geometry::Ring{}};
			};
			std::vector<SeamClosure> closures = seamClosures(world, structure, SeamWalls::Built);
			std::set<Key>			 held;
			for (const SeamClosure& closure : closures) {
				held.insert(keyOf(closure));
			}
			for (SeamClosure& closure : seamClosures(world, structure, SeamWalls::Every)) {
				if (held.insert(keyOf(closure)).second) {
					closures.push_back(std::move(closure));
				}
			}
			// Corner to corner first. Where two seams cross, its ground is the middle the others' slots run into, cut
			// from the corners of the walls themselves; the slots are then cut back to it. The other way round the
			// middle is what three or four slots leave, each rounded its own way.
			std::stable_partition(closures.begin(), closures.end(), [](const SeamClosure& closure) {
				return closure.shape == SeamClosureShape::CornerToCorner;
			});
			return closures;
		}

		/// A wall: its graph, and its place among that graph's segments.
		struct Place {
			std::size_t graph = 0;
			std::size_t member = 0;

			[[nodiscard]] bool operator==(const Place&) const = default;
			[[nodiscard]] auto operator<=>(const Place&) const = default;
		};

		/// A closure's ground between the graphs it joins, before the graphs are one shape.
		struct PendingFill {
			geometry::Ring	   ring;
			std::vector<Place> walls;
		};
		struct PendingSeamEnd {
			Place			  wall;
			bool			  atB = false;
			std::size_t		  fill = 0; // into the pending fills
			geometry::Vec2i64 reachTo;
		};

		/// A band or a junction of a graph, among every ring a closure's ground may be cut against.
		struct GroundRing {
			std::size_t graph = 0;
			bool		junction = false;
			std::size_t index = 0;
		};

		/// The walls connected through shared vertices, with their bands.
		struct WallGraph {
			std::vector<SegmentId>			   segments;		 // ascending
			std::vector<geometry::WallSegment> geometrySegments; // in step with segments
			geometry::WallBands				   bands;
		};

		/// Every set of walls connected through shared vertices, by smallest segment id, with no seam closure read.
		std::vector<WallGraph> wallGraphs(const ConstructionWorld& world, const StructureGroup& structure) {
			const world::Frame&				   frame = structure.frame;
			const std::vector<WallSegment>&	   records = world.segments(); // ascending id
			std::vector<std::size_t>		   usable;
			std::vector<geometry::WallSegment> usableSegments;
			for (std::size_t index = 0; index < records.size(); ++index) {
				const WallSegment& record = records[index];
				const auto		   start = vertexInFrame(frame, world, record.v0);
				const auto		   end = vertexInFrame(frame, world, record.v1);
				const std::int64_t half = halfThicknessMm(record);
				if (start && end && half > 0 && structure.holdsWall(record.id)) {
					const geometry::WallSegment wall{*start, *end, half};
					if (wall.a != wall.b) {
						usable.push_back(index);
						usableSegments.push_back(wall);
					}
				}
			}
			const std::unordered_map<SegmentId, OpeningGaps> openings = openingGapsBySegment(world, {});
			std::vector<WallGraph> graphs;
			for (const std::vector<std::size_t>& members : geometry::connectedWallGraphs(usableSegments)) {
				WallGraph graph;
				for (const std::size_t member : members) {
					graph.segments.push_back(records[usable[member]].id);
					graph.geometrySegments.push_back(usableSegments[member]);
				}
				graph.bands = wallBandsClearOfOpenings(graph.geometrySegments, graph.segments, openings);
				graphs.push_back(std::move(graph));
			}
			return graphs;
		}

		/// The bands of graphs that share no vertex, as resolveWallBands gives them resolved together: each graph's
		/// own, a segment at its place in the shape, and the junctions in the order of their vertices.
		geometry::WallBands bandsTogether(
			std::vector<WallGraph>& graphs, std::span<const std::size_t> parts, const std::vector<std::vector<std::size_t>>& memberInShape, std::size_t count
		) {
			geometry::WallBands bands;
			bands.bands.resize(count);
			bands.trimAtA.resize(count);
			bands.trimAtB.resize(count);
			struct Junction {
				geometry::Vec2i64 vertex;
				std::size_t		  graph = 0;
				std::size_t		  index = 0;
			};
			std::vector<Junction> junctions;
			for (const std::size_t part : parts) {
				geometry::WallBands& own = graphs[part].bands;
				for (std::size_t member = 0; member < own.bands.size(); ++member) {
					const std::size_t place = memberInShape[part][member];
					bands.bands[place] = std::move(own.bands[member]);
					bands.trimAtA[place] = own.trimAtA[member];
					bands.trimAtB[place] = own.trimAtB[member];
				}
				for (std::size_t junction = 0; junction < own.junctions.size(); ++junction) {
					junctions.push_back({own.junctionVertices[junction].front(), part, junction});
				}
			}
			std::sort(junctions.begin(), junctions.end(), [](const Junction& left, const Junction& right) { return left.vertex < right.vertex; });
			for (const Junction& junction : junctions) {
				geometry::WallBands& own = graphs[junction.graph].bands;
				bands.junctions.push_back(std::move(own.junctions[junction.index]));
				std::vector<std::size_t> meeting;
				for (const std::size_t member : own.junctionSegments[junction.index]) {
					meeting.push_back(memberInShape[junction.graph][member]);
				}
				bands.junctionSegments.push_back(std::move(meeting));
				bands.junctionVertices.push_back(std::move(own.junctionVertices[junction.index]));
			}
			return bands;
		}

	} // namespace

	std::vector<WallGraphShape>
	wallGraphShapes(const ConstructionWorld& world, const StructureGroup& structure, double taperFraction, WallShapeWork* work) {
		const world::Frame&					 frame = structure.frame;
		std::vector<WallGraph>				 graphs = wallGraphs(world, structure);
		const std::size_t					 ownGraphs = graphs.size();
		std::unordered_map<SegmentId, Place> placeOf;
		for (std::size_t graph = 0; graph < graphs.size(); ++graph) {
			for (std::size_t member = 0; member < graphs[graph].segments.size(); ++member) {
				placeOf.emplace(graphs[graph].segments[member], Place{graph, member});
			}
		}

		// Section 5.7: a closure's ground is its fill between the walls it joins (within the hull of their bands and
		// the junctions at their ends, so not the sliver the fill reaches past a wall's outer face to the foundation's
		// edge), less every band and junction that stands in it (the walls' own, and a third wall's where three
		// foundations meet at the corner) and less the ground of the closures before it, so the pieces tile with the
		// walls. Graphs a closure joins are one shape. Only the rings whose boxes meet the fill's are cut from it,
		// found in a tree, so a closure costs what stands beside it and no more.
		const std::vector<SeamClosure> closures = drawnClosures(world, structure);
		// The walls of a joined structure bound the ground between the two and are cut from it. They come after this
		// one's own, and are in no shape here.
		if (std::ranges::any_of(closures, &SeamClosure::acrossStructures)) {
			StructureGroup others = joinedWith(world, structure);
			others.frame = frame;
			std::erase_if(others.walls, [&structure](SegmentId wall) { return structure.holdsWall(wall); });
			for (WallGraph& graph : wallGraphs(world, others)) {
				for (std::size_t member = 0; member < graph.segments.size(); ++member) {
					placeOf.emplace(graph.segments[member], Place{graphs.size(), member});
				}
				graphs.push_back(std::move(graph));
			}
		}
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
		if (!closures.empty()) {
			std::vector<GroundRing>							   ground;
			std::vector<geometry::TreeBox>					   groundBoxes;
			std::vector<std::vector<std::vector<std::size_t>>> junctionsAt(graphs.size()); // per graph and segment
			for (std::size_t graph = 0; graph < graphs.size(); ++graph) {
				const geometry::WallBands& bands = graphs[graph].bands;
				junctionsAt[graph].resize(bands.bands.size());
				for (std::size_t band = 0; band < bands.bands.size(); ++band) {
					if (bands.bands[band].empty()) {
						continue; // a wall its junction holds whole
					}
					ground.push_back({.graph = graph, .junction = false, .index = band});
					groundBoxes.push_back(boxOf(bands.bands[band]));
				}
				for (std::size_t junction = 0; junction < bands.junctions.size(); ++junction) {
					ground.push_back({.graph = graph, .junction = true, .index = junction});
					groundBoxes.push_back(boxOf(bands.junctions[junction]));
					for (const std::size_t member : bands.junctionSegments[junction]) {
						junctionsAt[graph][member].push_back(junction);
					}
				}
			}
			const geometry::BoxTree groundTree(std::move(groundBoxes));
			// Walls end to end, where the wall across the seam ends at a corner or runs on from there: the walls of that
			// corner. The closing wall stands against them, not against an end.
			const auto cornerWalls = [&](const SeamClosure& closure) {
				std::vector<Place> walls;
				const Vertex*	   corner = closure.shape == SeamClosureShape::EndToEnd ? world.getVertex(closure.partnerEnd) : nullptr;
				if (corner != nullptr && corner->segments.size() >= 2) {
					for (const SegmentId id : corner->segments) {
						if (const auto found = placeOf.find(id); found != placeOf.end()) {
							walls.push_back(found->second);
						}
					}
				}
				return walls;
			};
			// What a closure's ground is cut from: its fill, which for walls end to end is the hull of the two ends'
			// caps. Against a corner that hull leaves a notch beside the closing wall's face, so there the ground
			// reaches square across to each wall of the corner as it does against a wall's side: to the feet of the
			// closing wall's cap corners on that wall's centre line, where they fall on the wall or within its half
			// thickness past its end (and the seam's slack), which is the corner's own ground. Whether a wall level with
			// a corner is called end to end with it or end against its side goes by the rounding of a millimetre, and
			// is drawn the same.
			const auto cutFromOf = [&](const SeamClosure& closure) {
				geometry::Ring			 fill = closure.fill;
				const std::vector<Place> corner = cornerWalls(closure);
				const auto				 closing = placeOf.find(closure.wall);
				const std::optional<geometry::Vec2i64> end = vertexInFrame(frame, world, closure.end);
				if (corner.empty() || closing == placeOf.end() || !end) {
					return fill;
				}
				const geometry::WallSegment& closer = graphs[closing->second.graph].geometrySegments[closing->second.member];
				geometry::Ring				 cap = graphs[closing->second.graph].bands.bands[closing->second.member];
				if (cap.empty()) {
					cap = geometry::band(closer.a, closer.b, closer.halfThicknessMm);
				}
				std::sort(cap.begin(), cap.end(), [&](const geometry::Vec2i64& left, const geometry::Vec2i64& right) {
					return lengthMm(left, *end) < lengthMm(right, *end);
				});
				cap.resize(std::min<std::size_t>(cap.size(), 2));
				for (const Place& wall : corner) {
					const geometry::WallSegment& across = graphs[wall.graph].geometrySegments[wall.member];
					const double				 runX = static_cast<double>(across.b.x - across.a.x);
					const double				 runY = static_cast<double>(across.b.y - across.a.y);
					const double				 length = std::hypot(runX, runY);
					const double past = static_cast<double>(across.halfThicknessMm + kSeamSlackMm) / length;
					for (const geometry::Vec2i64& point : cap) {
						const double share =
							(static_cast<double>(point.x - across.a.x) * runX + static_cast<double>(point.y - across.a.y) * runY) / (length * length);
						if (share >= -past && share <= 1.0 + past) {
							fill.push_back({across.a.x + geometry::roundHalfUp(runX * share), across.a.y + geometry::roundHalfUp(runY * share)});
						}
					}
				}
				return geometry::convexHull(std::move(fill));
			};
			// The closures with ground, by the boxes of what it is cut from: a closure's ground lies within that.
			std::vector<geometry::Ring>	   cutFromFills(closures.size());
			std::vector<std::size_t>	   boxed;
			std::vector<geometry::TreeBox> closureBoxes;
			for (std::size_t index = 0; index < closures.size(); ++index) {
				if (closures[index].fill.size() >= 3) {
					cutFromFills[index] = cutFromOf(closures[index]);
					boxed.push_back(index);
					closureBoxes.push_back(boxOf(cutFromFills[index]));
				}
			}
			const geometry::BoxTree							 closureTree(std::move(closureBoxes));
			std::vector<std::pair<std::size_t, std::size_t>> piecesOf(closures.size(), {0, 0}); // a range of the pending fills

			for (std::size_t index = 0; index < closures.size(); ++index) {
				const SeamClosure& closure = closures[index];
				std::vector<Place> walls;
				const auto		   take = [&](SegmentId id) {
					const auto found = placeOf.find(id);
					if (found != placeOf.end() && std::find(walls.begin(), walls.end(), found->second) == walls.end()) {
						walls.push_back(found->second);
					}
					return found != placeOf.end();
				};
				if (!take(closure.wall) || !take(closure.partner)) {
					continue;
				}
				if (!namesItsEnds(world, closure)) {
					// Said once: every later call would say it again, and the shapes are built each time the walls change.
					static std::atomic_flag said;
					if (!said.test_and_set()) {
						LOG_ERROR(
							Engine,
							"[Construction] The seam closure of wall %llu against wall %llu has no link or names no end of its wall, and is not drawn",
							static_cast<unsigned long long>(closure.wall),
							static_cast<unsigned long long>(closure.partner)
						);
					}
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
				if (closure.fill.size() < 3) {
					continue;
				}
				std::vector<std::size_t>	   seen; // the graphs it joins, ascending
				std::vector<geometry::Vec2i64> between;
				const auto					   standsBetween = [&](const Place& wall) {
					const geometry::WallBands& bands = graphs[wall.graph].bands;
					between.insert(between.end(), bands.bands[wall.member].begin(), bands.bands[wall.member].end());
					for (const std::size_t junction : junctionsAt[wall.graph][wall.member]) {
						between.insert(between.end(), bands.junctions[junction].begin(), bands.junctions[junction].end());
					}
				};
				for (const Place& wall : walls) {
					standsBetween(wall);
				}
				std::erase_if(walls, [ownGraphs](const Place& wall) { return wall.graph >= ownGraphs; });
				for (const Place& wall : walls) {
					if (seen.empty() || seen.back() != wall.graph) {
						seen.push_back(wall.graph);
					}
				}
				// The walls of a corner the closing wall stands against are of the partner's graph, and bound the ground
				// with it. The ground stays the closure's two walls', which its height and its look go by.
				for (const Place& wall : cornerWalls(closure)) {
					standsBetween(wall);
				}
				// What is cut from it, in a set order: the tree gives what it finds in none.
				const geometry::TreeBox	 reach = boxOf(cutFromFills[index]);
				std::vector<std::size_t> near;
				groundTree.each(reach, [&](std::size_t ring) { near.push_back(ring); });
				std::sort(near.begin(), near.end());
				std::vector<geometry::Ring> solid;
				for (const std::size_t ring : near) {
					const geometry::WallBands& bands = graphs[ground[ring].graph].bands;
					solid.push_back(ground[ring].junction ? bands.junctions[ground[ring].index] : bands.bands[ground[ring].index]);
				}
				std::vector<std::size_t> before;
				closureTree.each(reach, [&](std::size_t other) {
					if (boxed[other] < index) {
						before.push_back(boxed[other]);
					}
				});
				std::sort(before.begin(), before.end());
				for (const std::size_t other : before) {
					for (std::size_t piece = piecesOf[other].first; piece < piecesOf[other].second; ++piece) {
						solid.push_back(pendingFills[piece].ring);
					}
				}
				if (work != nullptr) {
					++work->closures;
					work->ringsCutFrom += solid.size();
					work->mostRingsCutFrom = std::max(work->mostRingsCutFrom, solid.size());
				}
				const std::size_t					firstPiece = pendingFills.size();
				const std::array<geometry::Ring, 2> cutFrom{std::move(cutFromFills[index]), geometry::convexHull(std::move(between))};
				for (const geometry::RegionPolygon& piece : geometry::regionOfFills(
						 std::vector<std::vector<geometry::Ring>>{{cutFrom[0]}, {cutFrom[1]}}, std::vector<std::vector<geometry::Ring>>{std::move(solid)}
					 )) {
					for (geometry::Ring& ring : geometry::wallFillRings(piece, cutFrom)) {
						if (thickEnough(ring)) {
							pendingFills.push_back({.ring = std::move(ring), .walls = walls});
						}
					}
				}
				piecesOf[index] = {firstPiece, pendingFills.size()};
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
				// The closure's one link runs from the closing wall's free end to the wall across the seam: to that
				// wall's end, or to the link's foot on its centre line. The line stops half that wall's thickness short
				// of the foot, which is on its near face: seamClosures takes a foot square across from the end and
				// between the wall's two ends (WallSeamEnd). namesItsEnds holds the link and the two walls.
				const SeamLink&	   link = closure.links.front();
				const WallSegment* closing = world.getSegment(closure.wall);
				const WallSegment* across = world.getSegment(closure.partner);
				geometry::Vec2i64  reachTo = link.to;
				if (closure.shape == SeamClosureShape::EndToWallSide) {
					const double length = lengthMm(link.from, link.to);
					const double share = length > 0.0 ? std::max(0.0, length - static_cast<double>(halfThicknessMm(*across))) / length : 0.0;
					reachTo = world::rounded(
						link.from, {static_cast<double>(link.to.x - link.from.x) * share, static_cast<double>(link.to.y - link.from.y) * share}
					);
				}
				pendingEnds.push_back({.wall = placeOf.at(closure.wall), .atB = closing->v1 == closure.end, .fill = firstPiece, .reachTo = reachTo});
				// The closing wall's end is free. The wall across the seam may end at a corner of its own, which is no seam end.
				const Vertex* partnerEnd = world.getVertex(closure.partnerEnd);
				if (closure.shape == SeamClosureShape::EndToEnd && partnerEnd != nullptr && partnerEnd->segments.size() == 1) {
					pendingEnds.push_back(
						{.wall = placeOf.at(closure.partner), .atB = across->v1 == closure.partnerEnd, .fill = firstPiece, .reachTo = link.from}
					);
				}
			}
		}

		// The shapes: each set of joined graphs, with the fills and seam ends that are its own.
		std::vector<std::vector<std::size_t>> shapeGraphs(graphs.size());
		for (std::size_t graph = 0; graph < ownGraphs; ++graph) {
			shapeGraphs[shapeOf(graph)].push_back(graph);
		}
		std::vector<std::vector<std::size_t>> fillsOf(graphs.size());
		std::vector<std::vector<std::size_t>> endsOf(graphs.size());
		std::vector<std::size_t>			  fillInShape(pendingFills.size());
		for (std::size_t pending = 0; pending < pendingFills.size(); ++pending) {
			std::vector<std::size_t>& fills = fillsOf[shapeOf(pendingFills[pending].walls.front().graph)];
			fillInShape[pending] = fills.size();
			fills.push_back(pending);
		}
		for (std::size_t pending = 0; pending < pendingEnds.size(); ++pending) {
			endsOf[shapeOf(pendingEnds[pending].wall.graph)].push_back(pending);
		}
		const std::unordered_map<SegmentId, OpeningGaps> gapsBySegment = openingGapsBySegment(world, {});
		std::vector<std::vector<std::size_t>>			 memberInShape(graphs.size()); // per graph, each segment's place in its shape

		// A root is the lowest graph of its shape, so the shapes come out by their smallest segment ids.
		std::vector<WallGraphShape> shapes;
		for (std::size_t root = 0; root < graphs.size(); ++root) {
			const std::vector<std::size_t>& parts = shapeGraphs[root];
			if (parts.empty()) {
				continue;
			}
			WallGraphShape shape;
			if (parts.size() == 1) {
				memberInShape[root].resize(graphs[root].segments.size());
				std::iota(memberInShape[root].begin(), memberInShape[root].end(), std::size_t{0});
				shape.segments = std::move(graphs[root].segments);
				shape.geometrySegments = std::move(graphs[root].geometrySegments);
				shape.bands = std::move(graphs[root].bands);
			} else {
				std::vector<std::pair<SegmentId, Place>> members;
				for (const std::size_t part : parts) {
					memberInShape[part].resize(graphs[part].segments.size());
					for (std::size_t member = 0; member < graphs[part].segments.size(); ++member) {
						members.emplace_back(graphs[part].segments[member], Place{part, member});
					}
				}
				std::sort(members.begin(), members.end());
				for (const auto& [id, place] : members) {
					memberInShape[place.graph][place.member] = shape.segments.size();
					shape.segments.push_back(id);
					shape.geometrySegments.push_back(graphs[place.graph].geometrySegments[place.member]);
				}
				shape.bands = bandsTogether(graphs, parts, memberInShape, members.size());
			}
			for (std::size_t member = 0; member < shape.segments.size(); ++member) {
				const WallSegment& record = *world.getSegment(shape.segments[member]);
				shape.taperMm.push_back(geometry::roundHalfUp(taperFraction * static_cast<double>(2 * shape.geometrySegments[member].halfThicknessMm)));
				shape.built.push_back(isBuilt(record) ? 1 : 0);
			}
			for (const std::size_t pending : fillsOf[root]) {
				geometry::WallFill fill{.ring = std::move(pendingFills[pending].ring), .segments = {}};
				for (const Place& wall : pendingFills[pending].walls) {
					fill.segments.push_back(memberInShape[wall.graph][wall.member]);
				}
				shape.fills.push_back(std::move(fill));
			}
			for (const std::size_t pending : endsOf[root]) {
				const PendingSeamEnd& end = pendingEnds[pending];
				shape.seamEnds.push_back(
					{.segment = memberInShape[end.wall.graph][end.wall.member], .atB = end.atB, .fill = fillInShape[end.fill], .reachTo = end.reachTo}
				);
			}

			std::uint64_t shapeHash = foundation::kFnvOffset;
			for (std::size_t member = 0; member < shape.segments.size(); ++member) {
				const WallSegment& record = *world.getSegment(shape.segments[member]);
				shapeHash = foundation::hashCombine(shapeHash, record.id);
				shapeHash = hashText(shapeHash, record.material);
				shapeHash = foundation::hashCombine(shapeHash, static_cast<std::uint64_t>(shape.taperMm[member]));
				shapeHash = foundation::hashCombine(shapeHash, shape.built[member]);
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
												  static_cast<std::uint64_t>(end.fill)}) {
					shapeHash = foundation::hashCombine(shapeHash, value);
				}
				shapeHash = hashPoint(shapeHash, end.reachTo);
			}

			shape.footprint = geometry::wallPiecesAndOutline(shape.geometrySegments, {}, shape.bands, shape.fills).outline;
			// Bands have an outline. Were it ever empty the shape would have no view (buildWallView), and its origin is a
			// wall's end.
			shape.origin = shape.footprint.empty() ? shape.geometrySegments.front().a : shape.footprint.front().from;
			std::uint64_t footprintHash = foundation::kFnvOffset;
			for (const geometry::OutlineEdge& edge : shape.footprint) {
				shape.origin = std::min(shape.origin, edge.from);
				footprintHash = hashPoint(hashPoint(footprintHash, edge.from), edge.to);
			}
			shape.originPoint = frame.point(shape.origin);
			shape.footprintHash = footprintHash;
			shapeHash = foundation::hashCombine(shapeHash, footprintHash);

			for (std::size_t member = 0; member < shape.segments.size(); ++member) {
				const SegmentId id = shape.segments[member];
				const auto		gaps = gapsBySegment.find(id);
				if (gaps == gapsBySegment.end()) {
					continue;
				}
				const OpeningGaps& openings = gaps->second;
				for (std::size_t index = 0; index < openings.gaps.size(); ++index) {
					const Opening* opening = world.getOpening(openings.openings[index]);
					WallNotchSpec  notch;
					notch.opening = openings.openings[index];
					notch.segment = id;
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
			shape.shapeHash = shapeHash;
			shapes.push_back(std::move(shape));
		}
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
