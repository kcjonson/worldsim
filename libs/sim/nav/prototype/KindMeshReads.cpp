#include <nav/CorridorWidth.h>
#include "KindWidths.h"
#include <globe/Cutting.h>
#include <globe/Frame.h>
#include "KindMesh.h"
#include <globe/Spots.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

// What a KindMesh keeps for its readers beside the triangles: corridor widths, door tags, component labels, and what
// lies along the edge of its ground.

namespace geometry::globe {

	using nav::DoorId;
	using nav::NavTriangle;
	using nav::RingId;

	namespace {

		constexpr auto kMillimeters = static_cast<double>(kMillimetersPerMeter);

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

	// Of detailed ground alone, the sparse triangles read as gone, so labels made from it stop at its edge.
	LabelledGround KindMesh::ground(bool detailedOnly) const {
		return {
			.triangles = TrianglePages::Reader(tris),
			.live = FlagPages::Reader(detailedOnly ? detailedLive : live),
			.slots = static_cast<std::int32_t>(tris.size()),
		};
	}

	KindView KindMesh::view() const {
		return {.ground = ground(false), .detailed = FlagPages::Reader(detailedLive), .mesh = this};
	}

	void KindMesh::settle(const PatchReport& report) {
		for (const auto& [triangle, why] : report.changes) {
			if (!triangleLive(triangle) || (why & nav::kTriangleCreated) == 0) {
				continue;
			}
			freshWidthTriangles.push_back(triangle);
			if (!doorBook->at.empty()) {
				applyDoorTags(triangle);
			}
		}
		patchEpoch = nav::nextMeshGeneration();
	}

	void KindMesh::updateLabels(const PatchReport& report, LabelScratch& scratch) {
		labels.update(ground(false), report.changes, report.opens, scratch);
		if (hasSparseGround) {
			detailedLabels.update(ground(true), report.changes, report.opens, scratch);
		}
	}

	void KindMesh::finish(const PatchReport& report, KindWorkspace& scratch) {
		if (!widthsCurrent()) {
			throw std::logic_error("KindMesh: finished with widths that are out of date");
		}
		updateLabels(report, scratch.labels);
		patchEpoch = nav::nextMeshGeneration();
		workspace.reset();
		recountBytes();
		writer->seal();
	}

	// A corner's width is how near an obstacle comes between the triangle's two sides there. The way to that obstacle crosses
	// only edges nearer than it, so where the obstacle is new or gone, the way crosses an edge between what changed and what
	// didn't, and all of it on this side of that edge is within the width of the edge. Going outward from those edges through
	// all that is within the largest width finds every such corner.
	void KindMesh::findStaleCorners(std::vector<std::int32_t>& stale) {
		constexpr std::uint8_t kFresh = 1;
		constexpr std::uint8_t kReached = 2;
		// A stored width is rounded down, so what set it can be a millimetre further.
		constexpr double kSlackMillimeters = 2.0;
		const auto		 reach = static_cast<double>(maxClearance) + kSlackMillimeters;

		growWorkspace();
		std::vector<std::uint8_t>& marks = workspace->marks;
		std::vector<std::int32_t>& scratchAt = workspace->scratchAt;
		std::vector<std::int32_t>  reached;
		NearLines				   rim;
		for (const std::int32_t triangle : freshWidthTriangles) {
			marks[index(triangle)] = kFresh;
		}
		for (const std::int32_t triangle : freshWidthTriangles) {
			for (const std::int32_t neighbor : tris[index(triangle)].neighbor) {
				if (neighbor < 0 || marks[index(neighbor)] == kFresh) {
					continue;
				}
				const std::array<std::int32_t, 3>& back = tris[index(neighbor)].neighbor;
				const auto						   edge = static_cast<int>(std::ranges::find(back, triangle) - back.begin());
				rim.add({spotOf(planet, corner(neighbor, edge)), spotOf(planet, corner(neighbor, next3(edge)))});
				if (marks[index(neighbor)] == 0) {
					marks[index(neighbor)] = kReached;
					reached.push_back(neighbor);
				}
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

	PatchReport KindMesh::refreshWidths() {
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
		const KindView read = view();
		nav::WidthSearch& widthSearch = workspace->widthSearch;
		widthSearch.visited.growTo(tris.size());
		for (std::size_t first = 0; first < stale.size();) {
			const std::uint32_t vertex = vertexOf(stale[first]);
			const KindApex		apex(read, vertex);
			for (; first < stale.size() && vertexOf(stale[first]) == vertex; ++first) {
				const std::int32_t		  triangle = stale[first] / 3;
				const int				  corner = stale[first] % 3;
				const nav::CorridorWidths widths = kindWidths(KindAtApex{apex}, widthSearch, triangle, corner, maxClearance);
				if (!nav::storesCorridorWidths(tris[index(triangle)], corner, widths)) {
					nav::storeCorridorWidths(tris.write(index(triangle)), corner, widths);
					report.changes.push_back({triangle, nav::kTriangleWidths});
				}
			}
		}
		std::ranges::sort(report.changes, {}, &nav::ChangedTriangle::id);
		report.changes.erase(std::ranges::unique(report.changes, {}, &nav::ChangedTriangle::id).begin(), report.changes.end());
		for (const nav::ChangedTriangle& change : report.changes) {
			const SpaceBox& box = triangleGrid.boxOf(change.id);
			const auto		beside = std::ranges::find_if(report.changedGround, [&box](const SpaceBox& other) { return other.meets(box); });
			if (beside != report.changedGround.end()) {
				*beside = beside->with(box);
			} else {
				report.changedGround.push_back(box);
			}
		}
		freshWidthTriangles.clear();
		return report;
	}

	bool KindMesh::applyDoorTags(std::int32_t triangle) {
		bool changed = false;
		for (int edge = 0; edge < 3; ++edge) {
			const auto		   found = doorBook->at.find(std::minmax(corner(triangle, edge), corner(triangle, next3(edge))));
			const DoorPortal*  door = found != doorBook->at.end() ? &*doorBook->doors[index(found->second.front())] : nullptr;
			const std::int64_t opening = door != nullptr ? door->openingId : nav::kNoOpening;
			const std::int64_t width = door != nullptr ? door->clearWidthMm : nav::kUnconstrainedWidth;
			if (const NavTriangle& at = tris[index(triangle)];
				at.edgeOpening[index(edge)] != opening || at.edgeClearWidthMm[index(edge)] != width) {
				NavTriangle& changes = tris.write(index(triangle));
				changes.edgeOpening[index(edge)] = opening;
				changes.edgeClearWidthMm[index(edge)] = width;
				changed = true;
			}
		}
		return changed;
	}

	std::vector<KindMesh::LinkEnds> KindMesh::edgesOf(const DoorPortal& door) const {
		std::vector<LinkEnds> edges;
		for (const CutLink& link : cutLines(planet, std::array{GroundLine{door.a, door.b}}).links) {
			edges.emplace_back(link.from, link.to);
		}
		return edges;
	}

	void KindMesh::editDoors(const PatchEdits& edits, PatchReport& report) {
		if (edits.doorRemoves.empty() && edits.doorAdds.empty()) {
			return;
		}
		auto& [doors, freeDoors, doorsAt] = doorBook.write(*writer);
		std::vector<SpaceBox> edited;
		for (const DoorId id : edits.doorRemoves) {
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
			edited.push_back(boxRound(planet, std::array{door.a, door.b}));
		}
		for (const DoorPortal& door : edits.doorAdds) {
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
			report.doorsAdded.push_back(id);
			edited.push_back(boxRound(planet, std::array{door.a, door.b}));
		}
		// Once every door is in or out, so that one changed for the same changes no triangle.
		for (const SpaceBox& box : edited) {
			bool changed = false;
			for (const std::int32_t triangle : trianglesNear(box)) {
				if (applyDoorTags(triangle)) {
					report.changes.push_back({triangle, nav::kTriangleWidths});
					changed = true;
				}
			}
			if (changed) {
				report.changedGround.push_back(box);
			}
		}
	}

	const std::vector<std::int64_t>* KindMesh::blockerGroup(std::int64_t tag) const {
		const RingId found = groupOutlines.find(keyOfGroup(tag), [&](RingId ring) { return outline(ring).provenanceId == tag; });
		return found < 0 ? nullptr : &outline(found).blockerGroup;
	}

	// By the triangles, one for each such link: by the outlines' lines, a link along a wall would come once for every line on it.
	std::vector<std::int32_t> KindMesh::edgeLinksNear(const SpaceBox& box) const {
		std::vector<std::int32_t> found;
		triangleGrid.any(box, [&](std::int32_t triangle) {
			for (const std::int32_t id : edgeLinks[index(triangle)]) {
				if (id < 0) {
					continue;
				}
				const Link& link = links[index(id)];
				if (link.detailedLeft != link.detailedRight && boxRound(planet, std::array{link.from, link.to}).meets(box)) {
					found.push_back(id);
				}
			}
			return false;
		});
		std::ranges::sort(found);
		found.erase(std::ranges::unique(found).begin(), found.end()); // a triangle near an edge of the cube can come twice
		return found;
	}

	std::vector<Segment> KindMesh::meshEdgesNear(const SpaceBox& box) const {
		std::vector<Segment> edges;
		for (const std::int32_t link : edgeLinksNear(box)) {
			const Link& at = links[index(link)];
			edges.push_back(at.detailedLeft ? Segment{at.from, at.to} : Segment{at.to, at.from});
		}
		return edges;
	}

	bool KindMesh::groundCovers(const std::vector<Place>& corners) const {
		if (!SnappedOutline::canHold(corners)) {
			return false;
		}
		const NearbyEdges edges(planet, corners);
		// A little way in from every edge first: ground that isn't covered mostly fails here, without a look at every triangle
		// in it.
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
					if (locateDetailed(spot) < 0) {
						return false;
					}
				}
			}
		}
		if (!any) {
			return false;
		}
		// Where no edge of the ground runs through it, all of it is ground or none is, on either side of a neck too narrow to
		// count.
		for (const Segment& ground : meshEdgesNear(boxRound(planet, corners))) {
			const Frame	   frame(planet, placeToward(planet, directionOf(ground.start) + directionOf(ground.end)));
			const FlatLine line{frame.toMeters(ground.start) * kMillimeters, frame.toMeters(ground.end) * kMillimeters};
			if (!edges.insideAlong(frame, line, boxRound(planet, std::array{ground.start, ground.end}), kCoverSlackMillimeters).empty()) {
				return false;
			}
		}
		return true;
	}

	std::string KindMesh::validateLabels(bool isDetailedOnly) const {
		const KindLabels&							kept = isDetailedOnly ? detailedComponents() : labels;
		std::vector<nav::ComponentLabel>			flooded(tris.size(), nav::kNoComponent);
		std::map<nav::ComponentLabel, std::int32_t> sizes;
		std::vector<std::int32_t>					walk;
		const auto									isThere = [&](std::int32_t triangle) {
			   return triangleLive(triangle) && (!isDetailedOnly || isDetailed(triangle)) && kept.passable(tris[index(triangle)]);
		};
		for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(tris.size()); ++triangle) {
			if (!triangleLive(triangle)) {
				continue;
			}
			const auto wrong = [&](const char* what) {
				return "triangle " + std::to_string(triangle) + (isDetailedOnly ? ", of detailed ground: " : ": ") + what;
			};
			const nav::ComponentLabel label = kept.label(triangle);
			if (!isThere(triangle)) {
				if (label != nav::kNoComponent) {
					return wrong("is not to be crossed and has a label");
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
					if (next >= 0 && flooded[index(next)] == nav::kNoComponent && isThere(next)) {
						if (kept.label(next) != label) {
							return wrong("has another label than ground beside it");
						}
						flooded[index(next)] = label;
						walk.push_back(next);
					}
				}
			}
			if (size != kept.componentSize(label)) {
				return wrong("has a label that counts its triangles wrongly");
			}
		}
		return "";
	}

	std::string KindMesh::validateReads() const {
		const KindView								read = view();
		nav::WidthSearch							search;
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
				const auto		   found = doorBook->at.find(std::minmax(corner(triangle, edge), corner(triangle, next3(edge))));
				const DoorPortal*  door = found == doorBook->at.end() ? nullptr : &*doorBook->doors[index(found->second.front())];
				if (at.edgeOpening[index(edge)] != (door == nullptr ? nav::kNoOpening : door->openingId) ||
					at.edgeClearWidthMm[index(edge)] != (door == nullptr ? nav::kUnconstrainedWidth : door->clearWidthMm)) {
					return wrong("has the wrong door on an edge");
				}
				if (widthsCurrent() &&
					!nav::storesCorridorWidths(at, edge, kindWidths(KindAtApex{KindApex(read, at.v[index(edge)])}, search, triangle, edge, maxClearance))) {
					return wrong("has a width that isn't what the mesh now gives");
				}
			}
		}
		for (const bool isDetailedOnly : {false, true}) {
			if (std::string wrong = validateLabels(isDetailedOnly); !wrong.empty()) {
				return wrong;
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
		if (groupOutlines.size() != groups) {
			return "a blocker group's list outlived its outline";
		}
		return "";
	}

} // namespace geometry::globe
