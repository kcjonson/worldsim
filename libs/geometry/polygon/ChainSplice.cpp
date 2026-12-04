#include "ChainSplice.h"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <vector>

namespace geometry {

	namespace {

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

		// Whether a point or segment of `chain` meets `ring` anywhere but where its ends attach:
		// chain[0] at ring[*start], and the chain's last point at ring[*end].
		bool
		chainMeetsRing(const Ring& ring, std::span<const Vec2i64> chain, std::optional<std::size_t> start, std::optional<std::size_t> end) {
			const std::size_t count = ring.size();
			const std::size_t lastSegment = chain.size() - 2;
			auto			  touchesCorner = [count](std::size_t edge, std::size_t corner) {
				 return edge == corner || (edge + 1) % count == corner;
			};
			for (std::size_t segment = 0; segment + 1 < chain.size(); ++segment) {
				const Vec2i64& from = chain[segment];
				const Vec2i64& to = chain[segment + 1];
				for (std::size_t edge = 0; edge < count; ++edge) {
					const SegmentRelation relation = intersectSegments(from, to, ring[edge], ring[(edge + 1) % count]).relation;
					if (relation == SegmentRelation::Disjoint) {
						continue;
					}
					if (relation == SegmentRelation::EndpointTouch) {
						const bool atStart = segment == 0 && start && touchesCorner(edge, *start) && from == ring[*start];
						const bool atEnd = segment == lastSegment && end && touchesCorner(edge, *end) && to == ring[*end];
						if (atStart || atEnd) {
							continue;
						}
					}
					return true;
				}
			}
			return false;
		}

		// Which side of `ring` the chain runs on, judged at the middle of its first segment and at each
		// point between its ends; nullopt when any of them is on the ring.
		std::optional<ChainSide> sideOf(const Ring& ring, std::span<const Vec2i64> chain, std::size_t interiorPoints) {
			Ring doubled;
			doubled.reserve(ring.size());
			for (const Vec2i64& corner : ring) {
				doubled.push_back(corner * 2);
			}
			const PointInPolygon middle = pointInPolygon(chain[0] + chain[1], doubled);
			if (middle == PointInPolygon::OnBoundary) {
				return std::nullopt;
			}
			for (std::size_t index = 1; index <= interiorPoints; ++index) {
				if (pointInPolygon(chain[index], ring) != middle) {
					return std::nullopt;
				}
			}
			return middle == PointInPolygon::Inside ? ChainSide::Inside : ChainSide::Outside;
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
		if (chainMeetsRing(inserted.ring, attached, inserted.indices[0], std::nullopt)) {
			return {.status = ChainSpliceStatus::TouchesOutline};
		}
		const std::optional<ChainSide> side = sideOf(inserted.ring, attached, attached.size() - 1);
		if (!side) {
			return {.status = ChainSpliceStatus::TouchesOutline};
		}
		return {.status = ChainSpliceStatus::Ok, .side = *side};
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
		if (chainMeetsRing(spliced, attached, startIndex, endIndex)) {
			return splice;
		}
		const std::optional<ChainSide> side = sideOf(spliced, attached, attached.size() - 2);
		if (!side) {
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

		splice.status = ChainSpliceStatus::Ok;
		splice.side = *side;
		splice.ring = spliced;
		splice.outline = counterClockwise(forwardIsLarger ? std::move(forward) : std::move(backward));
		splice.piece = counterClockwise(forwardIsLarger ? std::move(backward) : std::move(forward));
		return splice;
	}

} // namespace geometry
