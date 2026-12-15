#include "ChainSplice.h"

#include "../offset/WallOffset.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <vector>

namespace geometry {

	namespace {

		// The outline a splice keeps drops chain points left on a straight line, within this distance.
		constexpr std::int64_t kCollinearToleranceMm = 1;

		// Where an end of the chain lands on the ring: on a corner, or on the inside of an edge.
		struct Attach {
			std::size_t edge = 0; // the corner's index, or the edge's first corner
			bool		corner = false;
			Vec2i64		point;
		};

		bool withinToleranceOfPoint(const Vec2i64& point, const Vec2i64& corner) {
			const std::int64_t dx = point.x - corner.x;
			const std::int64_t dy = point.y - corner.y;
			if (std::llabs(dx) > kChainAttachToleranceMm || std::llabs(dy) > kChainAttachToleranceMm) {
				return false;
			}
			return dx * dx + dy * dy <= kChainAttachToleranceMm * kChainAttachToleranceMm;
		}

		std::optional<Attach> locate(const Ring& ring, const Vec2i64& point) {
			const std::size_t count = ring.size();
			for (std::size_t index = 0; index < count; ++index) {
				if (withinToleranceOfPoint(point, ring[index])) {
					return Attach{.edge = index, .corner = true, .point = ring[index]};
				}
			}
			for (std::size_t index = 0; index < count; ++index) {
				if (withinDistanceOfSegment(point, ring[index], ring[(index + 1) % count], kChainAttachToleranceMm)) {
					return Attach{.edge = index, .corner = false, .point = point};
				}
			}
			return std::nullopt;
		}

		// `ring` with each attach inserted, and where each landed in it. Two attaches on one edge go in
		// along the edge's direction.
		struct InsertedRing {
			Ring					 ring;
			std::vector<std::size_t> indices;
		};

		InsertedRing insertAttaches(const Ring& ring, const std::vector<Attach>& attaches) {
			InsertedRing	  inserted;
			const std::size_t count = ring.size();
			inserted.ring.reserve(count + attaches.size());
			inserted.indices.assign(attaches.size(), 0);
			for (std::size_t edge = 0; edge < count; ++edge) {
				inserted.ring.push_back(ring[edge]);
				std::vector<std::size_t> along;
				for (std::size_t which = 0; which < attaches.size(); ++which) {
					if (attaches[which].edge != edge) {
						continue;
					}
					if (attaches[which].corner) {
						inserted.indices[which] = inserted.ring.size() - 1;
					} else {
						along.push_back(which);
					}
				}
				const Vec2i64 direction = ring[(edge + 1) % count] - ring[edge];
				std::sort(along.begin(), along.end(), [&](std::size_t first, std::size_t second) {
					return dot(attaches[first].point - ring[edge], direction) < dot(attaches[second].point - ring[edge], direction);
				});
				for (const std::size_t which : along) {
					inserted.ring.push_back(attaches[which].point);
					inserted.indices[which] = inserted.ring.size() - 1;
				}
			}
			return inserted;
		}

		// How a chain meets the ring anywhere but where its ends attach (chain[0] at ring[*start], the
		// last point at ring[*end]): not at all, crossing it, or touching it.
		enum class Contact {
			None,
			Touches,
			Crosses,
		};

		Contact
		chainMeetsRing(const Ring& ring, std::span<const Vec2i64> chain, std::optional<std::size_t> start, std::optional<std::size_t> end) {
			const std::size_t count = ring.size();
			const std::size_t lastSegment = chain.size() - 2;
			auto			  touchesCorner = [count](std::size_t edge, std::size_t corner) {
				 return edge == corner || (edge + 1) % count == corner;
			};
			Contact contact = Contact::None;
			for (std::size_t segment = 0; segment + 1 < chain.size(); ++segment) {
				const Vec2i64& from = chain[segment];
				const Vec2i64& to = chain[segment + 1];
				for (std::size_t edge = 0; edge < count; ++edge) {
					const SegmentRelation relation = intersectSegments(from, to, ring[edge], ring[(edge + 1) % count]).relation;
					if (relation == SegmentRelation::Disjoint) {
						continue;
					}
					if (relation == SegmentRelation::ProperCrossing) {
						return Contact::Crosses;
					}
					if (relation == SegmentRelation::EndpointTouch) {
						const bool atStart = segment == 0 && start && touchesCorner(edge, *start) && from == ring[*start];
						const bool atEnd = segment == lastSegment && end && touchesCorner(edge, *end) && to == ring[*end];
						if (atStart || atEnd) {
							continue;
						}
					}
					contact = Contact::Touches;
				}
			}
			return contact;
		}

		// Which side of `ring` the chain runs on, judged at the middle of its first segment and at each
		// point between its ends: a point on the ring touches it, a point on the other side has crossed it.
		struct Side {
			Contact					 contact = Contact::None;
			std::optional<ChainSide> side;
		};

		Side sideOf(const Ring& ring, std::span<const Vec2i64> chain, std::size_t interiorPoints) {
			Ring doubled;
			doubled.reserve(ring.size());
			for (const Vec2i64& corner : ring) {
				doubled.push_back(corner * 2);
			}
			const PointInPolygon middle = pointInPolygon(chain[0] + chain[1], doubled);
			if (middle == PointInPolygon::OnBoundary) {
				return {.contact = Contact::Touches};
			}
			for (std::size_t index = 1; index <= interiorPoints; ++index) {
				const PointInPolygon where = pointInPolygon(chain[index], ring);
				if (where == PointInPolygon::OnBoundary) {
					return {.contact = Contact::Touches};
				}
				if (where != middle) {
					return {.contact = Contact::Crosses};
				}
			}
			return {.side = middle == PointInPolygon::Inside ? ChainSide::Inside : ChainSide::Outside};
		}

		// Whether every point of `chain` and the middle of every segment lie on the ring: the chain runs
		// along the outline and encloses nothing.
		bool liesOnOutline(const Ring& ring, std::span<const Vec2i64> chain) {
			Ring doubled;
			doubled.reserve(ring.size());
			for (const Vec2i64& corner : ring) {
				doubled.push_back(corner * 2);
			}
			for (std::size_t index = 0; index < chain.size(); ++index) {
				if (pointInPolygon(chain[index], ring) != PointInPolygon::OnBoundary) {
					return false;
				}
				if (index + 1 < chain.size() && pointInPolygon(chain[index] + chain[index + 1], doubled) != PointInPolygon::OnBoundary) {
					return false;
				}
			}
			return true;
		}

		ChainSpliceStatus statusOf(Contact contact) {
			return contact == Contact::Crosses ? ChainSpliceStatus::CrossesOutline : ChainSpliceStatus::TouchesOutline;
		}

		Ring counterClockwise(Ring ring) {
			ensureCounterClockwise(ring);
			return ring;
		}

		Int128 absoluteDoubledArea(const Ring& ring) {
			const Int128 area = signedAreaDoubled(ring);
			return area.sign() < 0 ? -area : area;
		}

	} // namespace

	bool pointOnOutline(const Ring& ring, const Vec2i64& point) {
		return ring.size() >= 3 && locate(ring, point).has_value();
	}

	std::optional<Vec2i64> attachPoint(const Ring& ring, const Vec2d& pointMm, double cornerCatchMm, double edgeCatchMm) {
		const std::size_t	   count = ring.size();
		std::optional<Vec2i64> foot;
		double				   nearestFootDistance = edgeCatchMm;
		for (std::size_t index = 0; index < count; ++index) {
			const SegmentPoint nearest = closestOnSegment(pointMm, ring[index], ring[(index + 1) % count]);
			if (nearest.distanceMm <= nearestFootDistance) {
				nearestFootDistance = nearest.distanceMm;
				// The edge's start plus the rounded difference, ties up: the same point wherever the ring is
				// measured from (docs/technical/world-coordinates.md section 4).
				const Vec2i64& from = ring[index];
				const Vec2i64  run = ring[(index + 1) % count] - from;
				foot = from + Vec2i64{
								  roundHalfUp(nearest.t * static_cast<double>(run.x)),
								  roundHalfUp(nearest.t * static_cast<double>(run.y)),
							  };
			}
		}
		if (!foot) {
			return std::nullopt;
		}
		// The corner is judged from the rounded foot, the point the outline would hold, so a foot that
		// rounds to just under the catch takes the corner.
		std::optional<std::size_t> nearestCorner;
		double					   nearestCornerSquared = cornerCatchMm * cornerCatchMm;
		for (std::size_t index = 0; index < count; ++index) {
			const Vec2i64 offset = ring[index] - *foot;
			const double  squared = dot(offset, offset).toDouble();
			if (squared < nearestCornerSquared) {
				nearestCornerSquared = squared;
				nearestCorner = index;
			}
		}
		if (nearestCorner) {
			return ring[*nearestCorner];
		}
		return *foot;
	}

	Ring withPointsOnOutline(const Ring& ring, std::span<const Vec2i64> points) {
		std::vector<Attach> onEdges;
		for (const Vec2i64& point : points) {
			const std::optional<Attach> attach = locate(ring, point);
			const bool already = std::any_of(onEdges.begin(), onEdges.end(), [&point](const Attach& kept) { return kept.point == point; });
			if (attach && !attach->corner && !already) {
				onEdges.push_back(*attach);
			}
		}
		return insertAttaches(ring, onEdges).ring;
	}

	ChainProgress followChain(const Ring& ring, std::span<const Vec2i64> chain) {
		if (ring.size() < 3 || chain.empty()) {
			return {.status = ChainSpliceStatus::StartOffOutline};
		}
		const Ring					outline = counterClockwise(ring);
		const std::optional<Attach> start = locate(outline, chain[0]);
		if (!start) {
			return {.status = ChainSpliceStatus::StartOffOutline};
		}
		if (chain.size() == 1) {
			return {.status = ChainSpliceStatus::Ok};
		}
		const InsertedRing	 inserted = insertAttaches(outline, {*start});
		std::vector<Vec2i64> attached(chain.begin(), chain.end());
		attached.front() = start->point;
		// The last point is free, so every point after the first is between the ends.
		if (const Contact contact = chainMeetsRing(inserted.ring, attached, inserted.indices[0], std::nullopt); contact != Contact::None) {
			return {.status = statusOf(contact)};
		}
		const Side side = sideOf(inserted.ring, attached, attached.size() - 1);
		if (!side.side) {
			return {.status = statusOf(side.contact)};
		}
		return {.status = ChainSpliceStatus::Ok, .side = *side.side};
	}

	ChainSplice spliceChain(const Ring& ring, std::span<const Vec2i64> chain) {
		ChainSplice splice;
		if (ring.size() < 3 || chain.size() < 2) {
			return splice;
		}
		const Ring					outline = counterClockwise(ring);
		const std::optional<Attach> start = locate(outline, chain.front());
		if (!start) {
			splice.status = ChainSpliceStatus::StartOffOutline;
			return splice;
		}
		const std::optional<Attach> end = locate(outline, chain.back());
		if (!end) {
			splice.status = ChainSpliceStatus::EndOffOutline;
			return splice;
		}
		if (start->point == end->point) {
			splice.status = ChainSpliceStatus::AttachesAtOnePoint;
			return splice;
		}

		const InsertedRing	 inserted = insertAttaches(outline, {*start, *end});
		const Ring&			 spliced = inserted.ring;
		const std::size_t	 startIndex = inserted.indices[0];
		const std::size_t	 endIndex = inserted.indices[1];
		std::vector<Vec2i64> attached(chain.begin(), chain.end());
		attached.front() = start->point;
		attached.back() = end->point;
		if (liesOnOutline(spliced, attached)) {
			splice.status = ChainSpliceStatus::LiesOnOutline;
			return splice;
		}
		if (const Contact contact = chainMeetsRing(spliced, attached, startIndex, endIndex); contact != Contact::None) {
			splice.status = statusOf(contact);
			return splice;
		}
		const Side side = sideOf(spliced, attached, attached.size() - 2);
		if (!side.side) {
			splice.status = statusOf(side.contact);
			return splice;
		}

		// Forward: the chain, then the ring on from its last point round to its first. Backward: the
		// chain, then the ring back from its last point to its first.
		const std::size_t count = spliced.size();
		Ring			  forward(attached.begin(), attached.end());
		for (std::size_t index = (endIndex + 1) % count; index != startIndex; index = (index + 1) % count) {
			forward.push_back(spliced[index]);
		}
		Ring backward(attached.begin(), attached.end());
		for (std::size_t index = (endIndex + count - 1) % count; index != startIndex; index = (index + count - 1) % count) {
			backward.push_back(spliced[index]);
		}
		if (forward.size() < 3 || backward.size() < 3) {
			splice.status = ChainSpliceStatus::TouchesOutline;
			return splice;
		}

		const Int128 forwardArea = absoluteDoubledArea(forward);
		const Int128 backwardArea = absoluteDoubledArea(backward);
		bool		 forwardIsLarger = forwardArea > backwardArea;
		if (forwardArea == backwardArea) {
			// Only a cut can tie. Keep the half holding the ring's least corner that isn't an end.
			std::optional<std::size_t> least;
			for (std::size_t index = 0; index < count; ++index) {
				if (index == startIndex || index == endIndex) {
					continue;
				}
				const Vec2i64& corner = spliced[index];
				if (!least || corner.y < spliced[*least].y || (corner.y == spliced[*least].y && corner.x < spliced[*least].x)) {
					least = index;
				}
			}
			forwardIsLarger = false;
			for (std::size_t index = (endIndex + 1) % count; index != startIndex; index = (index + 1) % count) {
				forwardIsLarger = forwardIsLarger || index == least;
			}
		}

		// An addition must leave one of the target's corners on the outline: the kept stretch's own
		// corners, or an end that landed on a corner. Otherwise the chain has gone round the whole target.
		const bool keptStretchHasCorners = forwardIsLarger ? forward.size() > attached.size() : backward.size() > attached.size();
		if (*side.side == ChainSide::Outside && !keptStretchHasCorners && !start->corner && !end->corner) {
			splice.status = ChainSpliceStatus::WrapsAround;
			return splice;
		}

		splice.status = ChainSpliceStatus::Ok;
		splice.side = *side.side;
		splice.ring = spliced;
		splice.outline = counterClockwise(forwardIsLarger ? std::move(forward) : std::move(backward));
		splice.piece = counterClockwise(forwardIsLarger ? std::move(backward) : std::move(forward));
		simplifyRing(splice.outline, kCollinearToleranceMm);
		return splice;
	}

} // namespace geometry
