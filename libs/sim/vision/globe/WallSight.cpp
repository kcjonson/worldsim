#include "WallSight.h"

#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <iterator>
#include <utility>

namespace vision::globe {

	using geometry::OccluderSegment;
	using geometry::Vec2i64;
	using geometry::globe::Frame;
	using geometry::globe::Place;

	WallSight::WallSight(const geometry::globe::Planet& planet, geometry::globe::SightBodies& bodies)
		: planet(planet),
		  bodies(bodies) {}

	void WallSight::set(StructureKey key, const Frame& frame, StructureOutline outline) {
		Structure  before{.origin = frame.origin(), .outline = {}, .bodies = {}, .openings = {}};
		const auto found = structures.find(key);
		if (found != structures.end()) {
			if (found->second.origin == frame.origin() && found->second.outline == outline) {
				return;
			}
			before = std::move(found->second);
			structures.erase(found);
		}
		Structure structure{.origin = frame.origin(), .outline = std::move(outline), .bodies = {}, .openings = {}};
		// A body that is as it was stays: putting them all in again shows in a frame, and most changes are to one of many.
		const std::size_t graphsBefore = before.outline.graphs.size();
		const auto		  keep = [&](const auto& shapes, const auto& shapesBefore, std::size_t firstBefore) {
			   for (const auto& shape : shapes) {
				   std::int32_t& body = structure.bodies.emplace_back(kNoBody);
				   for (std::size_t old = 0; old < shapesBefore.size() && body == kNoBody && before.origin == structure.origin; ++old) {
					   if (before.bodies[firstBefore + old] != kNoBody && shapesBefore[old] == shape) {
						   body = std::exchange(before.bodies[firstBefore + old], kNoBody);
					   }
				   }
			   }
		};
		keep(structure.outline.graphs, before.outline.graphs, 0);
		keep(structure.outline.joins, before.outline.joins, graphsBefore);
		keepOpenings(structure, before);
		take(before);
		auto body = structure.bodies.begin();
		for (const std::vector<StructureOutline::Edge>& graph : structure.outline.graphs) {
			*body = *body == kNoBody ? addBody(frame, graph, false) : *body;
			++body;
		}
		for (const geometry::Ring& join : structure.outline.joins) {
			*body = *body == kNoBody ? addFiller(frame, join) : *body;
			++body;
		}
		for (std::size_t index = 0; index < structure.outline.openings.size(); ++index) {
			const StructureOutline::Opening& opening = structure.outline.openings[index];
			std::int32_t&					 slot = structure.openings[index];
			if (slot != kNoOpening) {
				openings[static_cast<std::size_t>(slot)]->index = index;
				continue;
			}
			slot = addOpening(frame, opening, key, index);
			if (!opening.leaf.empty()) {
				openings[static_cast<std::size_t>(slot)]->leaf = addLeaf(frame, structure, opening);
			}
		}
		structures.emplace(key, std::move(structure));
		++changes;
	}

	void WallSight::keepOpenings(Structure& structure, Structure& before) const {
		structure.openings.assign(structure.outline.openings.size(), kNoOpening);
		if (before.origin != structure.origin) {
			return;
		}
		std::unordered_map<construction::OpeningId, std::size_t> indexBefore;
		for (std::size_t index = 0; index < before.outline.openings.size(); ++index) {
			indexBefore.emplace(before.outline.openings[index].id, index);
		}
		for (std::size_t index = 0; index < structure.openings.size(); ++index) {
			const StructureOutline::Opening& opening = structure.outline.openings[index];
			const auto						 found = indexBefore.find(opening.id);
			if (found == indexBefore.end() || before.outline.openings[found->second] != opening) {
				continue;
			}
			std::int32_t& slot = before.openings[found->second];
			if (const std::int32_t leaf = openings[static_cast<std::size_t>(slot)]->leaf; leaf != kNoBody) {
				const std::optional<std::int32_t> wall = bodies.body(leaf).letInto;
				if (!wall.has_value() || std::ranges::find(structure.bodies, *wall) == structure.bodies.end()) {
					continue;
				}
			}
			structure.openings[index] = std::exchange(slot, kNoOpening);
		}
		std::erase(before.openings, kNoOpening);
	}

	void WallSight::remove(StructureKey key) {
		const auto found = structures.find(key);
		if (found == structures.end()) {
			return;
		}
		take(found->second);
		structures.erase(found);
		++changes;
	}

	void WallSight::take(Structure& structure) {
		// The leaves before the walls they are let into.
		for (const std::int32_t opening : structure.openings) {
			if (const std::int32_t leaf = openings[static_cast<std::size_t>(opening)]->leaf; leaf != kNoBody) {
				removeBody(leaf);
			}
			openingGrid.erase(opening);
			// It may be in another structure by now.
			if (const auto found = slotOf.find(openings[static_cast<std::size_t>(opening)]->id); found != slotOf.end() && found->second == opening) {
				slotOf.erase(found);
			}
			openings[static_cast<std::size_t>(opening)].reset();
			freeOpenings.push_back(opening);
		}
		for (const std::int32_t body : structure.bodies) {
			if (body != kNoBody) {
				removeBody(body);
			}
		}
	}

	void WallSight::removeBody(std::int32_t body) {
		bodies.remove(body);
		wallBodies[static_cast<std::size_t>(body)].reset();
	}

	void WallSight::setOpenDoors(const std::function<bool(construction::OpeningId)>& isOpen) {
		for (std::optional<Opening>& opening : openings) {
			if (opening.has_value() && opening->hasLeaf) {
				setOpen(*opening, isOpen(opening->id));
			}
		}
	}

	void WallSight::setDoorOpen(construction::OpeningId door, bool isOpen) {
		const auto found = slotOf.find(door);
		if (found == slotOf.end()) {
			return;
		}
		Opening& opening = *openings[static_cast<std::size_t>(found->second)];
		if (opening.hasLeaf) {
			setOpen(opening, isOpen);
		}
	}

	void WallSight::setOpen(Opening& opening, bool isOpen) {
		if (isOpen && opening.leaf != kNoBody) {
			removeBody(std::exchange(opening.leaf, kNoBody));
		} else if (!isOpen && opening.leaf == kNoBody) {
			const Structure& structure = structures.at(opening.structure);
			opening.leaf = addLeaf(Frame(planet, structure.origin), structure, structure.outline.openings[opening.index]);
		}
	}

	std::int32_t WallSight::addFiller(const Frame& frame, const geometry::Ring& ring, std::optional<std::int32_t> letInto) {
		std::vector<StructureOutline::Edge> edges;
		for (std::size_t corner = 0; corner < ring.size(); ++corner) {
			edges.push_back({.from = ring[corner], .to = ring[(corner + 1) % ring.size()]});
		}
		return addBody(frame, edges, true, letInto);
	}

	std::int32_t WallSight::addLeaf(const Frame& frame, const Structure& structure, const StructureOutline::Opening& opening) {
		std::optional<std::int32_t> wallBody;
		for (std::size_t graph = 0; graph < structure.outline.graphs.size() && !wallBody.has_value(); ++graph) {
			if (std::ranges::find(structure.outline.graphs[graph], opening.wall, &StructureOutline::Edge::wall) !=
				structure.outline.graphs[graph].end()) {
				wallBody = structure.bodies[graph];
			}
		}
		return addFiller(frame, opening.leaf, wallBody);
	}

	std::int32_t WallSight::addBody(
		const Frame&							frame,
		std::span<const StructureOutline::Edge> edges,
		bool									isFiller,
		std::optional<std::int32_t>				letInto
	) {
		std::vector<Vec2i64>			 corners;
		std::vector<OccluderSegment>	 flat;
		std::map<Vec2i64, std::uint32_t> edgeEndingAt;
		Vec2i64							 sum{0, 0};
		geometry::globe::SightBody		 drawn;
		for (const StructureOutline::Edge& edge : edges) {
			edgeEndingAt.emplace(edge.to, static_cast<std::uint32_t>(corners.size()));
			corners.push_back(edge.from);
			flat.push_back({edge.from, edge.to});
			drawn.edges.push_back({frame.toPlace(edge.from), frame.toPlace(edge.to)});
			sum = sum + edge.from;
		}
		Body body{
			.wallOfEdge = {},
			.previousEdge = {},
			.faces = {},
			.centre = frame.toPlace(meanOf(sum, static_cast<std::int64_t>(corners.size()))),
			.diameterSquared = diameterSquared(corners),
			.isFiller = isFiller,
		};
		body.diameterMm = wholeSquareRoot(body.diameterSquared);
		for (const StructureOutline::Edge& edge : edges) {
			body.wallOfEdge.push_back(edge.wall);
			const auto previous = edgeEndingAt.find(edge.from);
			assert(previous != edgeEndingAt.end());
			body.previousEdge.push_back(previous->second);
		}
		const auto indexOf = [&flat](auto end, const Vec2i64& corner) {
			return static_cast<std::uint32_t>(std::ranges::find(flat, corner, end) - flat.begin());
		};
		for (const vision::Face& face : facesOf(flat, body.previousEdge)) {
			body.faces.push_back({indexOf(&OccluderSegment::a, face.from), indexOf(&OccluderSegment::b, face.to)});
		}
		drawn.isOpaque = isFiller || kindOf(body.diameterSquared, opaqueLeastMm) == BodyKind::Opaque;
		drawn.letInto = letInto;
		const std::int32_t id = bodies.add(std::move(drawn));
		if (wallBodies.size() <= static_cast<std::size_t>(id)) {
			wallBodies.resize(static_cast<std::size_t>(id) + 1);
		}
		wallBodies[static_cast<std::size_t>(id)] = std::move(body);
		return id;
	}

	std::int32_t WallSight::addOpening(const Frame& frame, const StructureOutline::Opening& opening, StructureKey key, std::size_t index) {
		if (freeOpenings.empty()) {
			freeOpenings.push_back(static_cast<std::int32_t>(openings.size()));
			openings.emplace_back();
		}
		const std::int32_t slot = freeOpenings.back();
		freeOpenings.pop_back();
		const auto faceOf = [&](const StructureOutline::Opening::Face& face) {
			return Face{frame.toPlace(face.start), frame.toPlace(face.end)};
		};
		const Opening made{
			.id = opening.id,
			.left = faceOf(opening.left),
			.right = faceOf(opening.right),
			.hasLeaf = !opening.leaf.empty(),
			.leaf = kNoBody,
			.structure = key,
			.index = index
		};
		openingGrid.insert(
			slot, geometry::globe::boxRound(planet, std::array{made.left.from, made.left.to, made.right.from, made.right.to})
		);
		openings[static_cast<std::size_t>(slot)] = made;
		slotOf[made.id] = slot;
		return slot;
	}

	void WallSight::setOpaqueLeastDiameterMm(std::int64_t leastMm) {
		if (leastMm == opaqueLeastMm) {
			return;
		}
		opaqueLeastMm = leastMm;
		++changes;
		for (auto& [key, structure] : structures) {
			// The leaves come out first and go back last: each is let into a wall that may be put in again.
			std::vector<std::int32_t> shut;
			for (const std::int32_t slot : structure.openings) {
				if (std::int32_t& leaf = openings[static_cast<std::size_t>(slot)]->leaf; leaf != kNoBody) {
					removeBody(std::exchange(leaf, kNoBody));
					shut.push_back(slot);
				}
			}
			for (std::int32_t& id : structure.bodies) {
				geometry::globe::SightBody drawn = bodies.body(id);
				const bool isOpaque = bodyOf(id).isFiller || kindOf(bodyOf(id).diameterSquared, opaqueLeastMm) == BodyKind::Opaque;
				if (drawn.isOpaque == isOpaque) {
					continue;
				}
				drawn.isOpaque = isOpaque;
				bodies.remove(id);
				[[maybe_unused]] const std::int32_t again = bodies.add(std::move(drawn));
				assert(again == id); // the one just given back is the next one handed out
			}
			for (const std::int32_t slot : shut) {
				setOpen(*openings[static_cast<std::size_t>(slot)], false);
			}
		}
	}

	std::vector<std::int32_t> WallSight::within(const Frame& eye, std::int64_t radiusMm) const {
		std::vector<std::int32_t> found = bodies.within(eye, radiusMm);
		std::erase_if(found, [this](std::int32_t id) { return !isWall(id); });
		return found;
	}

	SightBody WallSight::sightBody(std::int32_t id, const Frame& eye) const {
		const Body&						  body = bodyOf(id);
		const geometry::globe::SightBody& drawn = bodies.body(id);
		SightBody						  out{
									.source = SightBody::Source::Wall,
									.kind = drawn.isOpaque ? BodyKind::Opaque : BodyKind::Soft,
									.id = static_cast<std::uint64_t>(id),
									.edges = {},
									.previousEdge = body.previousEdge,
									.faces = {},
									.diameterMm = body.diameterMm,
									.centre = eye.toMillimeters(body.centre),
		};
		out.edges.reserve(drawn.edges.size());
		for (std::size_t edge = 0; edge < drawn.edges.size(); ++edge) {
			// Most start where the one before ends.
			const bool	  runsOn = edge > 0 && drawn.edges[edge].start == drawn.edges[edge - 1].end;
			const Vec2i64 start = runsOn ? out.edges.back().b : eye.toMillimeters(drawn.edges[edge].start);
			out.edges.push_back({start, eye.toMillimeters(drawn.edges[edge].end)});
		}
		if (drawn.isOpaque) {
			out.faces.reserve(body.faces.size());
			std::ranges::transform(body.faces, std::back_inserter(out.faces), [&out](const EdgeRun& face) {
				return vision::Face{out.edges[face.first].a, out.edges[face.last].b};
			});
		}
		return out;
	}

	std::vector<WallSight::WallEdge> WallSight::wallEdges(std::span<const SightBody> near, std::int64_t radiusMm) const {
		std::vector<WallEdge> out;
		for (const SightBody& body : near) {
			if (body.source != SightBody::Source::Wall) {
				continue;
			}
			const Body& walls = bodyOf(static_cast<std::int32_t>(body.id));
			for (std::size_t edge = 0; edge < body.edges.size() && !walls.isFiller; ++edge) {
				if (geometry::withinDistanceOfSegment({0, 0}, body.edges[edge].a, body.edges[edge].b, radiusMm)) {
					out.push_back({walls.wallOfEdge[edge], body.edges[edge]});
				}
			}
		}
		std::ranges::stable_sort(out, {}, &WallEdge::wall);
		return out;
	}

	std::vector<WallSight::OpeningSeen> WallSight::openingsWithin(const Frame& eye, std::int64_t radiusMm) const {
		std::vector<OpeningSeen> out;
		const auto				 flat = [&](const Face& face) {
			  return OccluderSegment{eye.toMillimeters(face.from), eye.toMillimeters(face.to)};
		};
		const auto isNear = [&](const OccluderSegment& face) {
			return geometry::withinDistanceOfSegment({0, 0}, face.a, face.b, radiusMm);
		};
		const geometry::globe::SpaceBox spot = geometry::globe::boxAt(planet, geometry::globe::directionOf(eye.origin()));
		for (const std::int32_t slot : openingGrid.idsIn(spot.grown(radiusMm + 1))) {
			const Opening&	  opening = *openings[static_cast<std::size_t>(slot)];
			const OpeningSeen seen{
				.id = opening.id,
				.left = flat(opening.left),
				.right = flat(opening.right),
				.hasLeaf = opening.hasLeaf,
				.isShut = opening.leaf != kNoBody
			};
			if (isNear(seen.left) || isNear(seen.right)) {
				out.push_back(seen);
			}
		}
		std::ranges::sort(out, {}, &OpeningSeen::id);
		return out;
	}

	std::vector<std::int32_t> WallSight::leavesOf(std::span<const construction::OpeningId> doors) const {
		std::vector<std::int32_t> leaves;
		for (const construction::OpeningId door : doors) {
			const auto found = slotOf.find(door);
			if (found != slotOf.end() && openings[static_cast<std::size_t>(found->second)]->leaf != kNoBody) {
				leaves.push_back(openings[static_cast<std::size_t>(found->second)]->leaf);
			}
		}
		return leaves;
	}

	std::size_t WallSight::edgeCount() const {
		std::size_t count = 0;
		for (const std::optional<Body>& body : wallBodies) {
			count += body.has_value() ? body->previousEdge.size() : 0;
		}
		return count;
	}

} // namespace vision::globe
