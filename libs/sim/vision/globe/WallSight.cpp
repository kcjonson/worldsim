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
		take(before);
		auto body = structure.bodies.begin();
		for (const std::vector<StructureOutline::Edge>& graph : structure.outline.graphs) {
			*body = *body == kNoBody ? addBody(frame, graph, false) : *body;
			++body;
		}
		for (const geometry::Ring& join : structure.outline.joins) {
			std::vector<StructureOutline::Edge> edges;
			for (std::size_t corner = 0; corner < join.size(); ++corner) {
				edges.push_back({.from = join[corner], .to = join[(corner + 1) % join.size()]});
			}
			*body = *body == kNoBody ? addBody(frame, edges, true) : *body;
			++body;
		}
		for (const StructureOutline::Opening& opening : structure.outline.openings) {
			structure.openings.push_back(addOpening(frame, opening));
		}
		structures.emplace(key, std::move(structure));
		++changes;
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
		for (const std::int32_t body : structure.bodies) {
			if (body == kNoBody) {
				continue;
			}
			bodies.remove(body);
			wallBodies[static_cast<std::size_t>(body)].reset();
		}
		for (const std::int32_t opening : structure.openings) {
			openingGrid.erase(opening);
			openings[static_cast<std::size_t>(opening)].reset();
			freeOpenings.push_back(opening);
		}
	}

	std::int32_t WallSight::addBody(const Frame& frame, std::span<const StructureOutline::Edge> edges, bool isJoin) {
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
			.isJoin = isJoin,
		};
		body.diameterMm = wholeSquareRoot(body.diameterSquared);
		for (const StructureOutline::Edge& edge : edges) {
			body.wallOfEdge.push_back(edge.wall);
			const auto previous = edgeEndingAt.find(edge.from);
			assert(previous != edgeEndingAt.end());
			body.previousEdge.push_back(previous->second);
		}
		for (const vision::Face& face : facesOf(flat, body.previousEdge)) {
			body.faces.push_back({frame.toPlace(face.from), frame.toPlace(face.to)});
		}
		drawn.isOpaque = isJoin || kindOf(body.diameterSquared, opaqueLeastMm) == BodyKind::Opaque;
		const std::int32_t id = bodies.add(std::move(drawn));
		if (wallBodies.size() <= static_cast<std::size_t>(id)) {
			wallBodies.resize(static_cast<std::size_t>(id) + 1);
		}
		wallBodies[static_cast<std::size_t>(id)] = std::move(body);
		return id;
	}

	std::int32_t WallSight::addOpening(const Frame& frame, const StructureOutline::Opening& opening) {
		if (freeOpenings.empty()) {
			freeOpenings.push_back(static_cast<std::int32_t>(openings.size()));
			openings.emplace_back();
		}
		const std::int32_t slot = freeOpenings.back();
		freeOpenings.pop_back();
		const auto faceOf = [&](const StructureOutline::Opening::Face& face) {
			return Face{frame.toPlace(face.start), frame.toPlace(face.end)};
		};
		const Opening made{opening.id, faceOf(opening.left), faceOf(opening.right)};
		openingGrid.insert(
			slot, geometry::globe::boxRound(planet, std::array{made.left.from, made.left.to, made.right.from, made.right.to})
		);
		openings[static_cast<std::size_t>(slot)] = made;
		return slot;
	}

	void WallSight::setOpaqueLeastDiameterMm(std::int64_t leastMm) {
		if (leastMm == opaqueLeastMm) {
			return;
		}
		opaqueLeastMm = leastMm;
		++changes;
		for (auto& [key, structure] : structures) {
			for (std::int32_t& id : structure.bodies) {
				geometry::globe::SightBody drawn = bodies.body(id);
				const bool isOpaque = bodyOf(id).isJoin || kindOf(bodyOf(id).diameterSquared, opaqueLeastMm) == BodyKind::Opaque;
				if (drawn.isOpaque == isOpaque) {
					continue;
				}
				drawn.isOpaque = isOpaque;
				bodies.remove(id);
				[[maybe_unused]] const std::int32_t again = bodies.add(std::move(drawn));
				assert(again == id); // the one just given back is the next one handed out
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
			std::ranges::transform(body.faces, std::back_inserter(out.faces), [&](const Face& face) {
				return vision::Face{eye.toMillimeters(face.from), eye.toMillimeters(face.to)};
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
			for (std::size_t edge = 0; edge < body.edges.size() && !walls.isJoin; ++edge) {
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
			const OpeningSeen seen{opening.id, flat(opening.left), flat(opening.right)};
			if (isNear(seen.left) || isNear(seen.right)) {
				out.push_back(seen);
			}
		}
		std::ranges::sort(out, {}, &OpeningSeen::id);
		return out;
	}

	std::size_t WallSight::edgeCount() const {
		std::size_t count = 0;
		for (const std::optional<Body>& body : wallBodies) {
			count += body.has_value() ? body->previousEdge.size() : 0;
		}
		return count;
	}

} // namespace vision::globe
