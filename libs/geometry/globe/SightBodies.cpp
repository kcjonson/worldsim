#include "SightBodies.h"

#include "../core/Int128.h"
#include "../predicates/Predicates.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <utility>

namespace geometry::globe {

	namespace {

		constexpr Vec2i64 kEye{0, 0};

		// computeVisibilityPolygon needs the back faces for an eye this near an edge's line: its rays along the edge snap onto
		// it, and what stops them can be the face behind.
		bool isGrazed(const OccluderSegment& edge) {
			const Vec2i64 along = edge.b - edge.a;
			return Int128::compareSquareToProduct(cross(along, kEye - edge.a), Int128(1), dot(along, along)) <= 0;
		}

		// Whether some of an edge is within the radius of the eye. One end nearly always tells, and the exact test is slow.
		bool isWithin(const OccluderSegment& edge, std::int64_t radiusMillimeters) {
			const auto isSurely = [&](const Vec2i64& point) {
				const auto x = static_cast<double>(point.x);
				const auto y = static_cast<double>(point.y);
				const auto radius = static_cast<double>(radiusMillimeters);
				return x * x + y * y < radius * radius * (1.0 - 1e-9);
			};
			return isSurely(edge.a) || isSurely(edge.b) || withinDistanceOfSegment(kEye, edge.a, edge.b, radiusMillimeters);
		}

	} // namespace

	SightBodies::SightBodies(const Planet& planet)
		: planet(planet) {}

	std::int32_t SightBodies::add(SightBody body) {
		if (freeBodies.empty()) {
			freeBodies.push_back(static_cast<std::int32_t>(bodies.size()));
			bodies.emplace_back();
		}
		const std::int32_t id = freeBodies.back();
		freeBodies.pop_back();
		Body&			   made = bodies[static_cast<std::size_t>(id)].emplace();
		made.drawn = std::move(body);
		std::vector<Place> corners;
		for (const Segment& line : made.drawn.edges) {
			if (freeEdges.empty()) {
				freeEdges.push_back(static_cast<std::int32_t>(edges.size()));
				edges.push_back({line});
			}
			const std::int32_t edge = freeEdges.back();
			freeEdges.pop_back();
			edges[static_cast<std::size_t>(edge)] = {line, id};
			edgeGrid.insert(edge, boxRound(planet, std::array{line.start, line.end}));
			made.edges.push_back(edge);
			corners.push_back(line.start);
			countContacts(edge, 1);
		}
		if (made.drawn.isOpaque && !corners.empty()) {
			opaqueGrid.insert(id, boxRound(planet, corners));
		}
		cover(id, true);
		return id;
	}

	void SightBodies::remove(std::int32_t id) {
		const Body& body = *bodies[static_cast<std::size_t>(id)];
		cover(id, false);
		if (body.drawn.isOpaque && !body.edges.empty()) {
			opaqueGrid.erase(id);
		}
		for (const std::int32_t edge : body.edges) {
			countContacts(edge, -1);
			edgeGrid.erase(edge);
			freeEdges.push_back(edge);
		}
		bodies[static_cast<std::size_t>(id)].reset();
		freeBodies.push_back(id);
	}

	std::optional<OccluderSegment> SightBodies::inFrame(const Frame& frame, const Segment& line) {
		const OccluderSegment edge{frame.toMillimeters(line.start), frame.toMillimeters(line.end)};
		return edge.a == edge.b ? std::nullopt : std::optional(edge);
	}

	void SightBodies::cover(std::int32_t id, bool isIn) {
		const Body& body = *bodies[static_cast<std::size_t>(id)];
		if (!body.drawn.letInto.has_value() || !bodies[static_cast<std::size_t>(*body.drawn.letInto)].has_value() ||
			!body.drawn.isOpaque || !bodies[static_cast<std::size_t>(*body.drawn.letInto)]->drawn.isOpaque) {
			return;
		}
		for (const std::int32_t mine : body.edges) {
			Edge& edge = edges[static_cast<std::size_t>(mine)];
			for (const std::int32_t theirs : bodies[static_cast<std::size_t>(*body.drawn.letInto)]->edges) {
				Edge& other = edges[static_cast<std::size_t>(theirs)];
				if (other.line.start == edge.line.end && other.line.end == edge.line.start) {
					edge.coveredBy = isIn ? other.body : kNone;
					other.coveredBy = isIn ? id : kNone;
				}
			}
		}
	}

	bool SightBodies::isLetInto(std::int32_t body, std::int32_t other) const {
		return bodies[static_cast<std::size_t>(body)]->drawn.letInto == other;
	}

	bool SightBodies::touch(std::int32_t firstId, std::int32_t secondId) const {
		const Edge&	first = edges[static_cast<std::size_t>(firstId)];
		const Edge&	second = edges[static_cast<std::size_t>(secondId)];
		const auto	hasEnd = [](const Segment& line, const Place& place) {
			return line.start == place || line.end == place;
		};
		if (first.body == second.body && (hasEnd(first.line, second.line.start) || hasEnd(first.line, second.line.end))) {
			return false;
		}
		if (isLetInto(first.body, second.body) || isLetInto(second.body, first.body)) {
			return false;
		}
		return intersectSegments(planet, first.line, second.line).relation != SegmentRelation::Disjoint;
	}

	void SightBodies::countContacts(std::int32_t edge, std::int32_t change) {
		Edge&	   at = edges[static_cast<std::size_t>(edge)];
		const auto isOpaque = [&](std::int32_t body) {
			return bodies[static_cast<std::size_t>(body)]->drawn.isOpaque;
		};
		if (!isOpaque(at.body) || (change < 0 && at.contacts == 0)) {
			return;
		}
		for (const std::int32_t other : edgeGrid.idsIn(edgeGrid.boxOf(edge))) {
			if (other != edge && isOpaque(edges[static_cast<std::size_t>(other)].body) && touch(edge, other)) {
				at.contacts += change;
				edges[static_cast<std::size_t>(other)].contacts += change;
			}
		}
	}

	std::vector<std::int32_t> SightBodies::within(const Frame& eye, std::int64_t radiusMillimeters) const {
		std::vector<std::int32_t> found;
		if (radiusMillimeters < 0) {
			return found;
		}
		for (const std::int32_t id : edgeGrid.idsIn(boxAt(planet, directionOf(eye.origin())).grown(radiusMillimeters + 1))) {
			const Edge& edge = edges[static_cast<std::size_t>(id)];
			if (std::ranges::find(found, edge.body) == found.end() &&
				isWithin({eye.toMillimeters(edge.line.start), eye.toMillimeters(edge.line.end)}, radiusMillimeters)) {
				found.push_back(edge.body);
			}
		}
		std::ranges::sort(found);
		return found;
	}

	SightBodies::Occluders
	SightBodies::facing(const Frame& eye, std::int64_t radiusMillimeters, std::span<const std::int32_t> leftOut) const {
		Occluders out;
		if (radiusMillimeters <= 0) {
			return out;
		}
		std::vector<std::int32_t> near;
		edgeGrid.find(boxAt(planet, directionOf(eye.origin())).grown(radiusMillimeters + 1), near, &out.boxesCompared);
		std::ranges::sort(near);
		near.erase(std::ranges::unique(near).begin(), near.end());
		bool backsNeeded = false;
		for (const std::int32_t id : near) {
			const Edge& edge = edges[static_cast<std::size_t>(id)];
			const auto	isLeftOut = [&leftOut](std::int32_t body) { return std::ranges::find(leftOut, body) != leftOut.end(); };
			if (!bodies[static_cast<std::size_t>(edge.body)]->drawn.isOpaque || isLeftOut(edge.body) ||
				(edge.coveredBy != kNone && !isLeftOut(edge.coveredBy))) {
				continue;
			}
			const std::optional<OccluderSegment> flat = inFrame(eye, edge.line);
			if (!flat || !isWithin(*flat, radiusMillimeters)) {
				continue;
			}
			out.edges.push_back(*flat);
			backsNeeded = backsNeeded || edge.contacts > 0 || isGrazed(*flat);
		}
		return withoutBacks(std::move(out), backsNeeded, eye, leftOut);
	}

	SightBodies::Occluders
	SightBodies::facing(const Frame& eye, std::int64_t radiusMillimeters, std::span<const Flat> near) const {
		Occluders out;
		if (radiusMillimeters <= 0) {
			return out;
		}
		bool backsNeeded = false;
		for (const Flat& flat : near) {
			const Body& body = *bodies[static_cast<std::size_t>(flat.body)];
			assert(body.drawn.isOpaque && body.edges.size() == flat.edges.size());
			for (std::size_t index = 0; index < flat.edges.size(); ++index) {
				const OccluderSegment& edge = flat.edges[index];
				const Edge&			   kept = edges[static_cast<std::size_t>(body.edges[index])];
				if (kept.coveredBy != kNone || edge.a == edge.b || !isWithin(edge, radiusMillimeters)) {
					continue;
				}
				out.edges.push_back(edge);
				backsNeeded = backsNeeded || kept.contacts > 0 || isGrazed(edge);
			}
		}
		return withoutBacks(std::move(out), backsNeeded, eye, {});
	}

	SightBodies::Occluders
	SightBodies::withoutBacks(Occluders found, bool backsNeeded, const Frame& eye, std::span<const std::int32_t> leftOut) const {
		found.backsHidden = !found.edges.empty() && !backsNeeded && !insideSolid(eye.origin(), leftOut);
		if (found.backsHidden) {
			std::erase_if(found.edges, facesAway);
		}
		return found;
	}

	bool SightBodies::insideSolid(const Place& place, std::span<const std::int32_t> leftOut) const {
		const Frame frame(planet, place);
		int			winding = 0;
		for (const std::int32_t id : opaqueGrid.idsIn(boxAt(planet, directionOf(place)))) {
			if (std::ranges::find(leftOut, id) != leftOut.end()) {
				continue;
			}
			for (const Segment& line : bodies[static_cast<std::size_t>(id)]->drawn.edges) {
				const std::optional<OccluderSegment> edge = inFrame(frame, line);
				if (!edge) {
					continue;
				}
				const int side = crossSign(edge->b - edge->a, kEye - edge->a);
				if (side == 0 && withinDistanceOfSegment(kEye, edge->a, edge->b, 0)) {
					return true;
				}
				if (edge->a.y <= 0 && edge->b.y > 0 && side > 0) {
					++winding;
				} else if (edge->a.y > 0 && edge->b.y <= 0 && side < 0) {
					--winding;
				}
			}
		}
		return winding != 0;
	}

	bool SightBodies::facesAway(const OccluderSegment& edge) {
		return crossSign(edge.b - edge.a, kEye - edge.a) > 0;
	}

} // namespace geometry::globe
