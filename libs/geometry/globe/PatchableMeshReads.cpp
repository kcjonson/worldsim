#include "../nav/CorridorWidth.h"
#include "ApexView.h"
#include "Cutting.h"
#include "Frame.h"
#include "PatchableMesh.h"
#include "Spots.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <map>
#include <span>
#include <string>
#include <utility>

// What a PatchableMesh keeps for its readers beside the triangles: corridor widths, door tags, component labels, and what
// lies along the edge of its ground.

namespace geometry::globe {

	using nav::DoorId;
	using nav::NavTriangle;
	using nav::RingId;

	namespace {

		constexpr auto kMillimeters = static_cast<double>(kMillimetersPerMeter);

		double cross(const glm::dvec2& first, const glm::dvec2& second) {
			return first.x * second.y - first.y * second.x;
		}

		struct FlatLine {
			glm::dvec2 from;
			glm::dvec2 to;
		};

		// The part of `line` within `reach` of `edge`, as a stretch of 0 to 1 along it; an empty one ends before it starts.
		std::pair<double, double> stretchNear(const FlatLine& line, const FlatLine& edge, double reach) {
			const glm::dvec2 way = line.to - line.from;
			const double	 squared = glm::dot(way, way);
			double			 low = 1.0;
			double			 high = 0.0;
			const auto		 take = [&](double first, double second) {
				  first = std::max(first, 0.0);
				  second = std::min(second, 1.0);
				  if (first <= second) {
					  low = std::min(low, first);
					  high = std::max(high, second);
				  }
			};
			for (const glm::dvec2& end : {edge.from, edge.to}) {
				const glm::dvec2 gap = end - line.from;
				const double	 middle = glm::dot(gap, way) / squared;
				const double	 aside = cross(way, gap) / std::sqrt(squared);
				if (std::abs(aside) <= reach) {
					const double half = std::sqrt((reach * reach - aside * aside) / squared);
					take(middle - half, middle + half);
				}
			}
			// The band along the edge: where the distance from the edge's line and the way along it are both in range.
			const glm::dvec2 along = edge.to - edge.from;
			const double	 edgeLength = std::sqrt(glm::dot(along, along));
			double			 first = 0.0;
			double			 second = 1.0;
			const auto		 clip = [&](double start, double slope, double least, double most) {
				  if (slope == 0.0) {
					  if (start < least || start > most) {
						  second = -1.0;
					  }
					  return;
				  }
				  const double at = (least - start) / slope;
				  const double other = (most - start) / slope;
				  first = std::max(first, std::min(at, other));
				  second = std::min(second, std::max(at, other));
			};
			if (edgeLength > 0.0) {
				const glm::dvec2 unit = along / edgeLength;
				clip(cross(unit, line.from - edge.from), cross(unit, way), -reach, reach);
				clip(glm::dot(unit, line.from - edge.from), glm::dot(unit, way), 0.0, edgeLength);
				if (first <= second) {
					take(first, second);
				}
			}
			return {low, high};
		}

		// An outline whose edges are found by where they are.
		class NearbyEdges {
		  public:
			NearbyEdges(const Planet& planet, const std::vector<Place>& corners)
				: planet(planet),
				  corners(corners),
				  outline(planet, corners) {
				for (std::size_t edge = 0; edge < corners.size(); ++edge) {
					grid.insert(static_cast<std::int32_t>(edge), boxRound(planet, std::array{corners[edge], next(edge)}));
				}
			}

			const Place& next(std::size_t edge) const { return corners[(edge + 1) % corners.size()]; }

			// A spot in the middle of every stretch of `line` that is inside the outline and more than `reach` from its edge.
			std::vector<Place> insideAlong(const Frame& frame, const FlatLine& line, const SpaceBox& box, double reach) const {
				std::vector<std::pair<double, double>> taken;
				for (const std::int32_t edge : grid.idsIn(box.grown(static_cast<std::int64_t>(reach) + 1))) {
					const auto at = static_cast<std::size_t>(edge);
					const auto stretch =
						stretchNear(line, {frame.toMeters(corners[at]) * kMillimeters, frame.toMeters(next(at)) * kMillimeters}, reach);
					if (stretch.first <= stretch.second) {
						taken.push_back(stretch);
					}
				}
				taken.emplace_back(1.0, 1.0);
				std::ranges::sort(taken);
				std::vector<Place> middles;
				double			   reached = 0.0;
				for (const auto& [first, second] : taken) {
					if (first > reached) {
						const Place middle = frame.toPlace((line.from + (line.to - line.from) * ((reached + first) / 2)) / kMillimeters);
						if (outline.middleOf(corners, middle, middle, middle).inside) {
							middles.push_back(middle);
						}
					}
					reached = std::max(reached, second);
				}
				return middles;
			}

		  private:
			const Planet&			  planet;
			const std::vector<Place>& corners;
			SnappedOutline			  outline;
			SpaceGrid				  grid;
		};

	} // namespace

	nav::TriangleTable PatchableMesh::triangleTable() const {
		nav::TriangleTable table;
		table.triangles.of(tris);
		table.live.of(live);
		return table;
	}

	NavView PatchableMesh::view() const {
		return {triangleTable(), this};
	}

	void PatchableMesh::settle(PatchReport& report) {
		for (const auto& [triangle, why] : report.changes) {
			if (!triangleLive(triangle)) {
				continue;
			}
			if ((why & nav::kTriangleCreated) != 0) {
				freshWidthTriangles.push_back(triangle);
				if (!doorsAt.empty()) {
					applyDoorTags(triangle);
				}
				continue;
			}
			for (int edge = 0; edge < 3; ++edge) {
				if (tris[index(triangle)].neighbor[index(edge)] < 0) {
					widthBorders.push_back(3 * triangle + edge);
				}
			}
		}
		patchEpoch = nav::nextMeshGeneration();
		labels.update(triangleTable(), report);
	}

	// A corner's width is how near an obstacle comes between the triangle's two sides there. The way to that obstacle crosses
	// only edges nearer than it, so where the obstacle is new or gone, the way crosses an edge between what changed and what
	// didn't, and all of it on this side of that edge is within the width of the edge. Going outward from those edges through
	// all that is within the largest width finds every such corner.
	void PatchableMesh::findStaleCorners(std::vector<std::int32_t>& stale) {
		constexpr std::uint8_t kFresh = 1;
		constexpr std::uint8_t kReached = 2;
		// A stored width is rounded down, so what set it can be a millimetre further.
		constexpr double kSlackMillimeters = 2.0;
		const auto		 reach = static_cast<double>(maxClearance) + kSlackMillimeters;

		std::vector<std::int32_t> reached;
		NearLines				  rim;
		const auto				  start = [&](std::int32_t triangle, int edge) {
			   rim.add({spotOf(planet, corner(triangle, edge)), spotOf(planet, corner(triangle, next3(edge)))});
			   if (marks[index(triangle)] == 0) {
				   marks[index(triangle)] = kReached;
				   reached.push_back(triangle);
			   }
		};
		for (const std::int32_t triangle : freshWidthTriangles) {
			marks[index(triangle)] = kFresh;
		}
		for (const std::int32_t triangle : freshWidthTriangles) {
			for (const std::int32_t neighbor : tris[index(triangle)].neighbor) {
				if (neighbor >= 0 && marks[index(neighbor)] != kFresh) {
					const std::array<std::int32_t, 3>& back = tris[index(neighbor)].neighbor;
					start(neighbor, static_cast<int>(std::ranges::find(back, triangle) - back.begin()));
				}
			}
		}
		for (const std::int32_t border : widthBorders) {
			if (triangleLive(border / 3) && marks[index(border / 3)] != kFresh) {
				start(border / 3, border % 3);
			}
		}

		struct Corner {
			std::uint32_t vertex;
			PlainVector3  spot;
			double		  distance; // to the rim
		};
		std::vector<Corner> met;
		const auto			cornerOf = [&](std::uint32_t vertex) {
			 std::int32_t& at = scratchAt[vertex];
			 if (at < 0) {
				 at = static_cast<std::int32_t>(met.size());
				 const PlainVector3 spot = spotOf(planet, places[vertex]);
				 met.push_back({vertex, spot, rim.distanceTo(spot, reach)});
			 }
			 return met[index(at)];
		};
		for (std::size_t head = 0; head < reached.size(); ++head) {
			const std::int32_t			triangle = reached[head];
			const NavTriangle&			at = tris[index(triangle)];
			const std::array<Corner, 3> corners{cornerOf(at.v[0]), cornerOf(at.v[1]), cornerOf(at.v[2])};
			for (int apex = 0; apex < 3; ++apex) {
				const Corner& here = corners[index(apex)];
				const auto	  widest = static_cast<double>(std::max(at.edgePairWidthMm[index(apex)], at.edgePairWallWidthMm[index(apex)]));
				const double  width = std::min(widest + kSlackMillimeters, reach);
				if (here.distance < width &&
					rim.anyBetween(here.spot, corners[index(next3(apex))].spot, corners[index(next3(next3(apex)))].spot, width)) {
					stale.push_back(3 * triangle + apex);
				}
				const std::int32_t neighbor = at.neighbor[index(apex)];
				if (neighbor < 0 || marks[index(neighbor)] != 0) {
					continue;
				}
				const Corner& next = corners[index(next3(apex))];
				if (here.distance < reach || next.distance < reach || rim.isWithin({here.spot, next.spot}, reach)) {
					marks[index(neighbor)] = kReached;
					reached.push_back(neighbor);
				}
			}
		}
		for (const Corner& corner : met) {
			scratchAt[corner.vertex] = -1;
		}
		for (const std::vector<std::int32_t>* marked : {&freshWidthTriangles, &reached}) {
			for (const std::int32_t triangle : *marked) {
				marks[index(triangle)] = 0;
			}
		}
	}

	PatchReport PatchableMesh::refreshWidths() {
		std::ranges::sort(freshWidthTriangles);
		freshWidthTriangles.erase(std::ranges::unique(freshWidthTriangles).begin(), freshWidthTriangles.end());
		std::erase_if(freshWidthTriangles, [this](std::int32_t triangle) { return !triangleLive(triangle); });

		std::vector<std::int32_t> stale; // 3 * triangle + corner
		stale.reserve(6 * freshWidthTriangles.size());
		for (const std::int32_t triangle : freshWidthTriangles) {
			stale.insert(stale.end(), {3 * triangle, 3 * triangle + 1, 3 * triangle + 2});
		}
		findStaleCorners(stale);
		// Those at one vertex together, as they are measured in one frame.
		const auto vertexOf = [this](std::int32_t at) {
			return tris[index(at / 3)].v[index(at % 3)];
		};
		std::ranges::sort(stale, {}, [&](std::int32_t at) { return std::pair(vertexOf(at), at); });

		PatchReport	  report;
		const NavView read = view();
		widthSearch.visited.growTo(tris.size());
		for (std::size_t first = 0; first < stale.size();) {
			const std::uint32_t vertex = vertexOf(stale[first]);
			const ApexView		apex(read, vertex);
			for (; first < stale.size() && vertexOf(stale[first]) == vertex; ++first) {
				const std::int32_t		  triangle = stale[first] / 3;
				const int				  corner = stale[first] % 3;
				const nav::CorridorWidths widths = nav::corridor::storedWidths(AtApex{apex}, widthSearch, triangle, corner, maxClearance);
				if (nav::storeCorridorWidths(tris[index(triangle)], corner, widths)) {
					report.changes.push_back({triangle, nav::kTriangleWidths});
				}
			}
		}
		std::ranges::sort(report.changes, {}, &nav::ChangedTriangle::id);
		report.changes.erase(std::ranges::unique(report.changes, {}, &nav::ChangedTriangle::id).begin(), report.changes.end());
		freshWidthTriangles.clear();
		widthBorders.clear();
		return report;
	}

	void PatchableMesh::applyDoorTags(std::int32_t triangle) {
		NavTriangle& at = tris[index(triangle)];
		for (int edge = 0; edge < 3; ++edge) {
			const auto found = doorsAt.find(std::minmax(corner(triangle, edge), corner(triangle, next3(edge))));
			const bool tagged = found != doorsAt.end();
			at.edgeOpening[index(edge)] = tagged ? doors[index(found->second.front())]->openingId : nav::kNoOpening;
			at.edgeClearWidthMm[index(edge)] = tagged ? doors[index(found->second.front())]->clearWidthMm : nav::kUnconstrainedWidth;
		}
	}

	void PatchableMesh::retagEdge(const DoorPortal& door) {
		for (const std::int32_t triangle : trianglesNear(boxRound(planet, std::array{door.a, door.b}))) {
			applyDoorTags(triangle);
		}
	}

	std::vector<PatchableMesh::LinkEnds> PatchableMesh::edgesOf(const DoorPortal& door) const {
		std::vector<LinkEnds> edges;
		for (const CutLink& link : cutLines(planet, std::array{GroundLine{door.a, door.b}}).links) {
			edges.emplace_back(link.from, link.to);
		}
		return edges;
	}

	DoorId PatchableMesh::addDoor(const DoorPortal& door) {
		auto id = static_cast<DoorId>(doors.size());
		if (freeDoors.empty()) {
			doors.emplace_back(door);
		} else {
			id = freeDoors.back();
			freeDoors.pop_back();
			doors[index(id)].emplace(door);
		}
		for (const LinkEnds& edge : edgesOf(door)) {
			std::vector<DoorId>& named = doorsAt[edge];
			named.insert(std::ranges::lower_bound(named, id), id);
		}
		retagEdge(door);
		patchEpoch = nav::nextMeshGeneration();
		labels.noteOpening();
		return id;
	}

	void PatchableMesh::removeDoor(DoorId id) {
		assert(doors[index(id)]);
		const DoorPortal door = *doors[index(id)];
		for (const LinkEnds& edge : edgesOf(door)) {
			const auto at = doorsAt.find(edge);
			std::erase(at->second, id);
			if (at->second.empty()) {
				doorsAt.erase(at);
			}
		}
		doors[index(id)].reset();
		freeDoors.push_back(id);
		retagEdge(door);
		patchEpoch = nav::nextMeshGeneration();
		labels.noteOpening(); // whoever was too wide for it
	}

	const std::vector<std::int64_t>* PatchableMesh::blockerGroup(std::int64_t tag) const {
		const auto found = blockerGroupOutlines.find(tag);
		return found == blockerGroupOutlines.end() ? nullptr : &outline(found->second).blockerGroup;
	}

	std::vector<Segment> PatchableMesh::meshEdgesNear(const SpaceBox& box) const {
		std::vector<std::int32_t> found;
		for (const std::int32_t line : lineGrid.idsIn(box.grown(kGatherMillimeters))) {
			const Line&					 at = lines[index(line)];
			const Outline&				 ring = *outlines[index(at.ring)];
			const std::span<const Place> chain = ring.snapped.chain(ring.drawn.ring, index(at.edge));
			for (std::size_t step = 0; step + 1 < chain.size(); ++step) {
				if (chain[step] == chain[step + 1]) {
					continue;
				}
				const std::int32_t link = linkWith(std::minmax(chain[step], chain[step + 1]));
				if (links[index(link)].groundLeft != links[index(link)].groundRight &&
					boxRound(planet, std::array{chain[step], chain[step + 1]}).meets(box)) {
					found.push_back(link);
				}
			}
		}
		std::ranges::sort(found);
		found.erase(std::ranges::unique(found).begin(), found.end());
		std::vector<Segment> edges;
		for (const std::int32_t link : found) {
			const Link& at = links[index(link)];
			edges.push_back(at.groundLeft ? Segment{at.from, at.to} : Segment{at.to, at.from});
		}
		return edges;
	}

	bool PatchableMesh::groundCovers(const std::vector<Place>& corners) const {
		if (!SnappedOutline::canHold(corners)) {
			return false;
		}
		const NearbyEdges edges(planet, corners);
		// No edge of the ground runs through it, so all of it is ground or none is, on either side of a neck too narrow to
		// count.
		for (const Segment& ground : meshEdgesNear(boxRound(planet, corners))) {
			const Frame	   frame(planet, placeToward(planet, directionOf(ground.start) + directionOf(ground.end)));
			const FlatLine line{frame.toMeters(ground.start) * kMillimeters, frame.toMeters(ground.end) * kMillimeters};
			if (!edges.insideAlong(frame, line, boxRound(planet, std::array{ground.start, ground.end}), kCoverSlackMillimeters).empty()) {
				return false;
			}
		}
		// So it is enough to look a little way in from every edge.
		constexpr double kIn = kCoverSlackMillimeters + 1.0;
		bool			 any = false;
		for (std::size_t edge = 0; edge < corners.size(); ++edge) {
			const Place& next = edges.next(edge);
			if (corners[edge] == next) {
				continue;
			}
			const Frame		 frame(planet, placeToward(planet, directionOf(corners[edge]) + directionOf(next)));
			const glm::dvec2 from = frame.toMeters(corners[edge]) * kMillimeters;
			const glm::dvec2 to = frame.toMeters(next) * kMillimeters;
			const glm::dvec2 aside = glm::normalize(glm::dvec2{from.y - to.y, to.x - from.x}) * kIn;
			for (const glm::dvec2& in : {aside, -aside}) {
				const SpaceBox box = boxRound(planet, std::array{corners[edge], next}).grown(static_cast<std::int64_t>(kIn) + 1);
				for (const Place& spot : edges.insideAlong(frame, {from + in, to + in}, box, kCoverSlackMillimeters)) {
					any = true;
					if (locate(spot) < 0) {
						return false;
					}
				}
			}
		}
		return any;
	}

	std::string PatchableMesh::validateReads() const {
		const NavView								read = view();
		nav::WidthSearch							search;
		std::vector<nav::ComponentLabel>			flooded(tris.size(), nav::kNoComponent);
		std::map<nav::ComponentLabel, std::int32_t> sizes;
		std::vector<std::int32_t>					walk;
		search.visited.growTo(tris.size());
		for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(tris.size()); ++triangle) {
			if (triangleLive(triangle) != (coverIds[index(triangle)] >= 0)) {
				return "a triangle is live and has no cover, or the other way about";
			}
			if (!triangleLive(triangle)) {
				continue;
			}
			const auto wrong = [triangle](const char* what) {
				return "triangle " + std::to_string(triangle) + ": " + what;
			};
			const NavTriangle& at = tris[index(triangle)];
			for (int edge = 0; edge < 3; ++edge) {
				const auto		   found = doorsAt.find(std::minmax(corner(triangle, edge), corner(triangle, next3(edge))));
				const std::int64_t opening = found == doorsAt.end() ? nav::kNoOpening : doors[index(found->second.front())]->openingId;
				if (at.edgeOpening[index(edge)] != opening) {
					return wrong("has the wrong door on an edge");
				}
				if (widthsCurrent() &&
					!nav::storesCorridorWidths(at, edge, nav::corridor::storedWidths(read, search, triangle, edge, maxClearance))) {
					return wrong("has a width that isn't what the mesh now gives");
				}
			}
			const nav::ComponentLabel label = labels.label(triangle);
			if (!labels.passable(at)) {
				if (label != nav::kNoComponent) {
					return wrong("is blocked and has a label");
				}
				continue;
			}
			if (flooded[index(triangle)] != nav::kNoComponent) {
				continue;
			}
			if (label == nav::kNoComponent || sizes.contains(label)) {
				return wrong("has no label, or one that ground it can't be reached from has");
			}
			std::int32_t& size = sizes[label];
			flooded[index(triangle)] = label;
			walk.push_back(triangle);
			while (!walk.empty()) {
				const std::int32_t from = walk.back();
				walk.pop_back();
				++size;
				for (const std::int32_t next : tris[index(from)].neighbor) {
					if (next >= 0 && flooded[index(next)] == nav::kNoComponent && labels.passable(tris[index(next)])) {
						if (labels.label(next) != label) {
							return wrong("has another label than ground beside it");
						}
						flooded[index(next)] = label;
						walk.push_back(next);
					}
				}
			}
			if (size != labels.componentSize(label)) {
				return wrong("has a label that counts its triangles wrongly");
			}
		}
		std::size_t groups = 0;
		for (std::size_t ring = 0; ring < outlines.size(); ++ring) {
			if (outlines[ring] && nav::isBlockerGroupTag(outlines[ring]->drawn.provenanceId)) {
				++groups;
				if (blockerGroup(outlines[ring]->drawn.provenanceId) == nullptr) {
					return "a blocker group has no list";
				}
			}
		}
		if (blockerGroupOutlines.size() > groups) {
			return "a blocker group's list outlived its outline";
		}
		return "";
	}

} // namespace geometry::globe
