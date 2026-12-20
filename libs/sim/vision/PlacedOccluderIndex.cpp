#include "PlacedOccluderIndex.h"

#include <core/IntegerDivision.h>
#include <core/Period.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cassert>

namespace vision {

	namespace {
		// The bucket column or row holding `coordinate`.
		std::int64_t bucketOf(std::int64_t coordinate) { return geometry::floorDiv(coordinate, kOccluderBucketMm); }

		// Twice the ring's signed area: positive counter-clockwise.
		geometry::Int128 doubledArea(const geometry::Ring& ring) {
			geometry::Int128 sum(0);
			for (std::size_t index = 0; index < ring.size(); ++index) {
				sum = sum + geometry::cross(ring[index], ring[(index + 1) % ring.size()]);
			}
			return sum;
		}

		// Whether a counter-clockwise ring turns clockwise at any corner.
		bool concave(const geometry::Ring& ring) {
			for (std::size_t index = 0; index < ring.size(); ++index) {
				const geometry::Vec2i64& previous = ring[(index + ring.size() - 1) % ring.size()];
				const geometry::Vec2i64& next	  = ring[(index + 1) % ring.size()];
				if (geometry::cross(ring[index] - previous, next - ring[index]).sign() < 0) {
					return true;
				}
			}
			return false;
		}

		BodyKind placedKind(const PlacedOccluder& entry, std::int64_t opaqueLeastMm) {
			return entry.bodyConcave ? BodyKind::Opaque : kindOf(entry.bodyDiameterSquared, opaqueLeastMm);
		}

		geometry::Ring counterClockwise(const geometry::Ring& outline) {
			geometry::Ring ring = outline;
			if (doubledArea(ring).sign() < 0) {
				std::reverse(ring.begin(), ring.end());
			}
			return ring;
		}
	} // namespace

	bool PlacedOccluder::within(geometry::Vec2i64 point, std::int64_t radiusMm, std::int64_t periodMm) const {
		point = geometry::lift(point, centre, periodMm);
		if (point.x + radiusMm < low.x || point.x - radiusMm > high.x || point.y + radiusMm < low.y || point.y - radiusMm > high.y) {
			return false;
		}
		for (std::size_t index = 0; index < outline.size(); ++index) {
			if (geometry::withinDistanceOfSegment(point, outline[index], outline[(index + 1) % outline.size()], radiusMm)) {
				return true;
			}
		}
		return false;
	}

	PlacedOccluderIndex::BucketKey PlacedOccluderIndex::bucketKey(std::int64_t column, std::int64_t row) {
		return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(column)) << 32) | static_cast<std::uint32_t>(row);
	}

	// The columns are the period's: a box past the seam reads the columns after it, and one as wide as the period
	// reads each column once.
	template <typename Visit> void PlacedOccluderIndex::eachBucket(geometry::Vec2i64 low, geometry::Vec2i64 high, Visit&& visit) const {
		assert(periodMm % kOccluderBucketMm == 0);
		const std::int64_t columnsAround = periodMm / kOccluderBucketMm;
		const std::int64_t firstColumn	 = bucketOf(low.x);
		const std::int64_t lastColumn	 = columnsAround == 0 ? bucketOf(high.x) : std::min(bucketOf(high.x), firstColumn + columnsAround - 1);
		for (std::int64_t column = firstColumn; column <= lastColumn; ++column) {
			const std::int64_t keyed = columnsAround == 0 ? column : column - geometry::floorDiv(column, columnsAround) * columnsAround;
			for (std::int64_t row = bucketOf(low.y); row <= bucketOf(high.y); ++row) {
				visit(bucketKey(keyed, row));
			}
		}
	}

	void PlacedOccluderIndex::add(geometry::nav::RingId ring, const geometry::Ring& outline, std::string defName, std::int64_t clockMs) {
		const BodyRing body{.ring = ring, .outline = &outline};
		addBody({&body, 1}, defName, clockMs);
	}

	void PlacedOccluderIndex::addBody(std::span<const BodyRing> rings, const std::string& defName, std::int64_t clockMs) {
		std::vector<geometry::Ring>	   outlines;
		std::vector<geometry::nav::RingId> ids;
		std::vector<geometry::Vec2i64> vertices;
		bool						   bodyConcave = false;
		for (const BodyRing& body : rings) {
			if (body.ring == geometry::nav::kNoRing || body.outline == nullptr || body.outline->size() < 3) {
				continue;
			}
			geometry::Ring& outline = outlines.emplace_back(counterClockwise(*body.outline));
			// Each ring is one piece from its first vertex; the body is one piece read from its first ring's.
			const std::int64_t shift = geometry::liftShift(outline.front().x, outlines.front().front().x, periodMm);
			for (geometry::Vec2i64& vertex : outline) {
				vertex.x += shift;
			}
			ids.push_back(body.ring);
			vertices.insert(vertices.end(), outline.begin(), outline.end());
			bodyConcave = bodyConcave || concave(outline);
		}
		const geometry::Int128 bodyDiameterSquared = diameterSquared(vertices);
		for (std::size_t index = 0; index < outlines.size(); ++index) {
			const geometry::nav::RingId ring = ids[index];
			// A ring id handed out again while still listed replaces its old entry, buckets and all.
			remove(ring);
			PlacedOccluder entry{
				.serial = nextSerial++, .ring = ring, .outline = std::move(outlines[index]), .arrivedMs = clockMs, .defName = defName
			};
			entry.bodyDiameterSquared = bodyDiameterSquared;
			entry.bodyConcave		  = bodyConcave;
			insert(std::move(entry));
		}
	}

	void PlacedOccluderIndex::insert(PlacedOccluder entry) {
		const geometry::nav::RingId ring = entry.ring;
		entry.low			  = entry.outline.front();
		entry.high			  = entry.outline.front();
		geometry::Vec2i64 sum{0, 0};
		for (std::size_t index = 0; index < entry.outline.size(); ++index) {
			const geometry::Vec2i64& corner = entry.outline[index];
			const geometry::Vec2i64	 side	= entry.outline[(index + 1) % entry.outline.size()] - corner;
			entry.low						= {std::min(entry.low.x, corner.x), std::min(entry.low.y, corner.y)};
			entry.high						= {std::max(entry.high.x, corner.x), std::max(entry.high.y, corner.y)};
			entry.perimeterMm += wholeSquareRoot(geometry::dot(side, side));
			sum = sum + corner;
		}
		const auto count	  = static_cast<std::int64_t>(entry.outline.size());
		entry.centre		  = meanOf(sum, count);
		entry.diameterSquared = diameterSquared(entry.outline);
		entry.diameterMm	  = wholeSquareRoot(entry.diameterSquared);
		entry.kind			  = placedKind(entry, opaqueLeastMm);
		eachBucket(entry.low, entry.high, [&](BucketKey key) { buckets[key].push_back(entry.serial); });
		serialOfRing.emplace(ring, entry.serial);
		bySerial.emplace(entry.serial, std::move(entry));
	}

	void PlacedOccluderIndex::remove(geometry::nav::RingId ring) {
		const auto found = serialOfRing.find(ring);
		if (found == serialOfRing.end()) {
			return;
		}
		const std::uint64_t	  serial = found->second;
		const PlacedOccluder& entry	 = bySerial.at(serial);
		eachBucket(entry.low, entry.high, [&](BucketKey key) {
			std::vector<std::uint64_t>& listed = buckets.at(key);
			std::erase(listed, serial);
			if (listed.empty()) {
				buckets.erase(key);
			}
		});
		bySerial.erase(serial);
		serialOfRing.erase(found);
	}

	void PlacedOccluderIndex::setOpaqueLeastDiameterMm(std::int64_t leastMm) {
		if (leastMm == opaqueLeastMm) {
			return;
		}
		opaqueLeastMm = leastMm;
		for (auto& [serial, entry] : bySerial) {
			entry.kind = placedKind(entry, opaqueLeastMm);
		}
	}

	void PlacedOccluderIndex::within(geometry::Vec2i64 point, std::int64_t radiusMm, std::vector<const PlacedOccluder*>& out) const {
		out.clear();
		if (radiusMm < 0 || bySerial.empty()) {
			return;
		}
		std::vector<std::uint64_t> serials;
		eachBucket({point.x - radiusMm, point.y - radiusMm}, {point.x + radiusMm, point.y + radiusMm}, [&](BucketKey key) {
			const auto bucket = buckets.find(key);
			if (bucket != buckets.end()) {
				serials.insert(serials.end(), bucket->second.begin(), bucket->second.end());
			}
		});
		std::ranges::sort(serials);
		const auto [duplicates, end] = std::ranges::unique(serials);
		serials.erase(duplicates, end);
		for (const std::uint64_t serial : serials) {
			const PlacedOccluder& entry = bySerial.at(serial);
			if (entry.within(point, radiusMm, periodMm)) {
				out.push_back(&entry);
			}
		}
	}

	const PlacedOccluder* PlacedOccluderIndex::byRing(geometry::nav::RingId ring) const {
		const auto found = serialOfRing.find(ring);
		return found != serialOfRing.end() ? &bySerial.at(found->second) : nullptr;
	}

} // namespace vision
