#include "SightBodies.h"

#include "../core/Int128.h"
#include "../predicates/Predicates.h"

#include <algorithm>
#include <array>
#include <utility>

namespace geometry::globe {

	namespace {

		// An edge's end moves by up to 0.71 mm on its way into a frame, so two edges this near can meet in one.
		constexpr std::int64_t kTouchMillimeters = 3;

		constexpr Vec2i64 kEye{0, 0};

		// computeVisibilityPolygon needs the back faces for an eye this near an edge's line: its rays along the edge snap onto
		// it, and what stops them can be the face behind.
		bool isGrazed(const OccluderSegment& edge) {
			const Vec2i64 along = edge.b - edge.a;
			return Int128::compareSquareToProduct(cross(along, kEye - edge.a), Int128(1), dot(along, along)) <= 0;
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
			opaqueGrid.insert(id, boxRound(planet, corners).grown(kTouchMillimeters));
		}
		return id;
	}

	void SightBodies::remove(std::int32_t id) {
		const Body& body = *bodies[static_cast<std::size_t>(id)];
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

	bool SightBodies::touch(std::int32_t firstId, std::int32_t secondId) const {
		const Segment& first = edges[static_cast<std::size_t>(firstId)].line;
		const Segment& second = edges[static_cast<std::size_t>(secondId)].line;
		const bool	   sameBody = edges[static_cast<std::size_t>(firstId)].body == edges[static_cast<std::size_t>(secondId)].body;
		if (sameBody && (first.start == second.start || first.start == second.end || first.end == second.start || first.end == second.end)) {
			return intersectSegments(planet, first, second).relation != SegmentRelation::EndpointTouch;
		}
		// The same answer whichever comes first.
		const Frame	  frame(planet, std::min({first.start, first.end, second.start, second.end}));
		const Vec2i64 firstStart = frame.toMillimeters(first.start);
		const Vec2i64 firstEnd = frame.toMillimeters(first.end);
		const Vec2i64 secondStart = frame.toMillimeters(second.start);
		const Vec2i64 secondEnd = frame.toMillimeters(second.end);
		return withinDistanceOfSegment(firstStart, secondStart, secondEnd, kTouchMillimeters) ||
			   withinDistanceOfSegment(firstEnd, secondStart, secondEnd, kTouchMillimeters) ||
			   withinDistanceOfSegment(secondStart, firstStart, firstEnd, kTouchMillimeters) ||
			   withinDistanceOfSegment(secondEnd, firstStart, firstEnd, kTouchMillimeters) ||
			   intersectSegments(firstStart, firstEnd, secondStart, secondEnd).relation != SegmentRelation::Disjoint;
	}

	void SightBodies::countContacts(std::int32_t edge, std::int32_t change) {
		Edge&	   at = edges[static_cast<std::size_t>(edge)];
		const auto isOpaque = [&](std::int32_t body) {
			return bodies[static_cast<std::size_t>(body)]->drawn.isOpaque;
		};
		if (!isOpaque(at.body)) {
			return;
		}
		for (const std::int32_t other : edgeGrid.idsIn(edgeGrid.boxOf(edge).grown(kTouchMillimeters))) {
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
				withinDistanceOfSegment(kEye, eye.toMillimeters(edge.line.start), eye.toMillimeters(edge.line.end), radiusMillimeters)) {
				found.push_back(edge.body);
			}
		}
		std::ranges::sort(found);
		return found;
	}

	SightBodies::Occluders SightBodies::facing(const Frame& eye, std::int64_t radiusMillimeters) const {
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
			if (!bodies[static_cast<std::size_t>(edge.body)]->drawn.isOpaque) {
				continue;
			}
			const std::optional<OccluderSegment> flat = inFrame(eye, edge.line);
			if (!flat || !withinDistanceOfSegment(kEye, flat->a, flat->b, radiusMillimeters)) {
				continue;
			}
			out.edges.push_back(*flat);
			backsNeeded = backsNeeded || edge.contacts > 0 || isGrazed(*flat);
		}
		out.backsHidden = !out.edges.empty() && !backsNeeded && !insideSolid(eye.origin());
		if (out.backsHidden) {
			std::erase_if(out.edges, facesAway);
		}
		return out;
	}

	bool SightBodies::insideSolid(const Place& place) const {
		const Frame frame(planet, place);
		int			winding = 0;
		for (const std::int32_t id : opaqueGrid.idsIn(boxAt(planet, directionOf(place)))) {
			for (const Segment& line : bodies[static_cast<std::size_t>(id)]->drawn.edges) {
				const std::optional<OccluderSegment> edge = inFrame(frame, line);
				if (!edge) {
					continue;
				}
				const int side = cross(edge->b - edge->a, kEye - edge->a).sign();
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
		return cross(edge.b - edge.a, kEye - edge.a).sign() > 0;
	}

} // namespace geometry::globe
