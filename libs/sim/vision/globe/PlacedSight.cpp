#include "PlacedSight.h"

#include <predicates/Predicates.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <iterator>
#include <ranges>
#include <utility>

namespace vision::globe {

	using geometry::OccluderSegment;
	using geometry::Ring;
	using geometry::Vec2i64;
	using geometry::globe::Frame;
	using geometry::globe::Place;

	namespace {

		Ring counterClockwise(Ring ring) {
			geometry::Int128 doubled(0);
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				doubled = doubled + geometry::cross(ring[corner], ring[(corner + 1) % ring.size()]);
			}
			if (doubled.sign() < 0) {
				std::ranges::reverse(ring);
			}
			return ring;
		}

		bool isConcave(const Ring& ring) {
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const Vec2i64& at = ring[(corner + 1) % ring.size()];
				if (geometry::cross(at - ring[corner], ring[(corner + 2) % ring.size()] - at).sign() < 0) {
					return true;
				}
			}
			return false;
		}

		glm::dvec2 exactMillimeters(const Frame& eye, const Place& place) {
			return eye.toMeters(place) * 1000.0;
		}

		void layOut(const std::vector<Place>& outline, const Frame& eye, SightBody& out) {
			const auto many = static_cast<std::uint32_t>(outline.size());
			out.edges.resize(many);
			out.previousEdge.resize(many);
			for (std::uint32_t corner = 0; corner < many; ++corner) {
				const std::uint32_t previous = (corner + many - 1) % many;
				out.edges[corner].a = eye.toMillimeters(outline[corner]);
				out.edges[previous].b = out.edges[corner].a;
				out.previousEdge[corner] = previous;
			}
		}

	} // namespace

	SightBody PlacedSight::sightBody(const RingInReach& found, const Frame& eye, std::int64_t arrival) const {
		const PlacedRing&  placed = ring(found.slot);
		const PlacedShape& placedShape = shape(found.slot);
		SightBody		   out{
					 .source = SightBody::Source::Placed,
					 .kind = placed.kind,
					 .id = placed.serial,
					 .diameterMm = placed.diameterMm,
					 .centre = found.centre,
					 .defName = placedShape.defName,
					 .arrival = arrival,
		 };
		layOut(placedShape.outline, eye, out);
		if (placed.kind == BodyKind::Opaque) {
			out.faces = facesOf(out.edges, out.previousEdge);
		}
		return out;
	}

	geometry::ForestBody PlacedSight::forestBody(const RingInReach& found, std::int64_t arrival, const geometry::ForestTunables& forest) const {
		return {
			.centre = found.centre,
			.widthFactor = geometry::forestWidthFactor(ring(found.slot).perimeterMm, forest),
			.arrival = arrival,
		};
	}

	void PlacedSight::outlineOf(const SoftRing& soft, const Frame& eye, SightBody& out) const {
		out.source = SightBody::Source::Placed;
		out.kind = BodyKind::Soft;
		out.id = soft.serial;
		out.faces.clear();
		out.diameterMm = soft.diameterMm;
		out.centre = soft.centre;
		out.arrival = soft.arrival;
		// Its slot may be another's by now.
		if (ring(soft.slot).serial == soft.serial) {
			out.defName = shape(soft.slot).defName;
			layOut(shape(soft.slot).outline, eye, out);
			return;
		}
		const auto found = std::ranges::find(gone, soft.serial, &GoneRing::serial);
		assert(found != gone.end());
		out.defName = found->defName;
		layOut(found->outline, eye, out);
	}

	void PlacedSight::forgetGone(std::uint64_t seenTo) {
		std::erase_if(gone, [seenTo](const GoneRing& ring) { return ring.goneAt <= seenTo; });
	}

	PlacedSight::PlacedSight(const geometry::globe::Planet& planet, geometry::globe::SightBodies& bodies)
		: planet(planet),
		  bodies(bodies) {}

	void PlacedSight::add(const Key& key, std::span<const Ring> outlines, const std::string& defName, std::int64_t clockMs) {
		remove(key);
		std::vector<Ring>	 wound;
		std::vector<Vec2i64> corners;
		bool				 isAnyConcave = false;
		for (const Ring& outline : outlines) {
			if (outline.size() < 3) {
				continue;
			}
			const Ring& ring = wound.emplace_back(counterClockwise(outline));
			corners.insert(corners.end(), ring.begin(), ring.end());
			isAnyConcave = isAnyConcave || isConcave(ring);
		}
		if (wound.empty()) {
			return;
		}
		const geometry::Int128 bodyDiameterSquared = diameterSquared(corners);
		const Frame			   frame(planet, key.place);
		for (const Ring& ring : wound) {
			Vec2i64		 sum{0, 0};
			std::int64_t perimeterMm = 0;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const Vec2i64 side = ring[(corner + 1) % ring.size()] - ring[corner];
				sum = sum + ring[corner];
				perimeterMm += wholeSquareRoot(geometry::dot(side, side));
			}
			const Vec2i64 centre = meanOf(sum, static_cast<std::int64_t>(ring.size()));
			PlacedRing	  placed{
				   .serial = nextSerial++,
				   .centre = frame.toPlace(centre),
				   .perimeterMm = perimeterMm,
				   .diameterMm = wholeSquareRoot(diameterSquared(ring)),
				   .arrivedMs = clockMs,
			   };
			PlacedShape placedShape{
				.outline = {},
				.bodyDiameterSquared = bodyDiameterSquared,
				.isBodyConcave = isAnyConcave,
				.defName = defName,
			};
			for (const Vec2i64& corner : ring) {
				// Two millimetres more, for what the places are rounded by.
				placed.reachMm = std::max(placed.reachMm, wholeSquareRoot(geometry::dot(corner - centre, corner - centre)) + 3);
				placedShape.outline.push_back(frame.toPlace(corner));
			}
			placed.kind = kindFor(placedShape);
			stand(placed.kind, placedShape);
			if (freeSlots.empty()) {
				freeSlots.push_back(static_cast<std::int32_t>(rings.size()));
				rings.push_back(placed);
				shapes.emplace_back();
			}
			const std::int32_t slot = freeSlots.back();
			freeSlots.pop_back();
			grid.insert(slot, geometry::globe::boxRound(planet, placedShape.outline));
			rings[static_cast<std::size_t>(slot)] = placed;
			shapes[static_cast<std::size_t>(slot)] = std::move(placedShape);
			slotsOf[key].push_back(slot);
			++count;
			++changes;
		}
	}

	void PlacedSight::remove(const Key& key) {
		const auto found = slotsOf.find(key);
		if (found == slotsOf.end()) {
			return;
		}
		for (const std::int32_t slot : found->second) {
			PlacedRing&	 placed = rings[static_cast<std::size_t>(slot)];
			PlacedShape& placedShape = shapes[static_cast<std::size_t>(slot)];
			if (placed.kind == BodyKind::Opaque) {
				bodies.remove(placedShape.body);
			}
			// An opaque one too: it may have been soft in somebody's last look.
			gone.push_back({placed.serial, changes + 1, std::move(placedShape.outline), std::move(placedShape.defName)});
			grid.erase(slot);
			placed.serial = 0;
			placedShape = {};
			freeSlots.push_back(slot);
			--count;
		}
		slotsOf.erase(found);
		++changes;
	}

	BodyKind PlacedSight::kindFor(const PlacedShape& shape) const {
		return shape.isBodyConcave ? BodyKind::Opaque : kindOf(shape.bodyDiameterSquared, opaqueLeastMm);
	}

	// Among the walls, when it is opaque.
	void PlacedSight::stand(BodyKind kind, PlacedShape& shape) {
		if (kind != BodyKind::Opaque) {
			return;
		}
		geometry::globe::SightBody drawn;
		for (std::size_t corner = 0; corner < shape.outline.size(); ++corner) {
			drawn.edges.push_back({shape.outline[corner], shape.outline[(corner + 1) % shape.outline.size()]});
		}
		shape.body = bodies.add(std::move(drawn));
	}

	void PlacedSight::setOpaqueLeastDiameterMm(std::int64_t leastMm) {
		if (leastMm == opaqueLeastMm) {
			return;
		}
		opaqueLeastMm = leastMm;
		for (std::size_t slot = 0; slot < rings.size(); ++slot) {
			PlacedRing&	 placed = rings[slot];
			PlacedShape& placedShape = shapes[slot];
			if (placed.serial == 0) {
				continue;
			}
			const BodyKind kind = kindFor(placedShape);
			if (placed.kind == kind) {
				continue;
			}
			if (placed.kind == BodyKind::Opaque) {
				bodies.remove(placedShape.body);
			}
			placed.kind = kind;
			stand(kind, placedShape);
			++changes;
		}
	}

	bool PlacedSight::isWithin(const RingInReach& found, const Frame& eye, std::int64_t radiusMm) const {
		return isWithin(found.slot, found.distanceSquared, eye, radiusMm);
	}

	bool PlacedSight::isWithin(std::int32_t slot, const Frame& eye, std::int64_t radiusMm) const {
		const glm::dvec2 middle = exactMillimeters(eye, ring(slot).centre);
		return isWithin(slot, glm::dot(middle, middle), eye, radiusMm);
	}

	bool PlacedSight::isWithin(std::int32_t slot, double distanceSquared, const Frame& eye, std::int64_t radiusMm) const {
		// Its corners are read only when its middle can't tell: a wood has hundreds in reach.
		const std::int64_t reachMm = ring(slot).reachMm;
		const auto		   surely = static_cast<double>(radiusMm - reachMm);
		const auto		   atMost = static_cast<double>(radiusMm + reachMm);
		if (distanceSquared > atMost * atMost) {
			return false;
		}
		if (surely > 0.0 && distanceSquared < surely * surely) {
			return true;
		}
		const std::vector<Place>& outline = shape(slot).outline;
		Vec2i64					  previous = eye.toMillimeters(outline.back());
		return std::ranges::any_of(outline, [&](const Place& corner) {
			const Vec2i64 from = std::exchange(previous, eye.toMillimeters(corner));
			return geometry::withinDistanceOfSegment({0, 0}, from, previous, radiusMm);
		});
	}

	void PlacedSight::within(const Frame& eye, std::int64_t radiusMm, std::vector<RingInReach>& out) const {
		out.clear();
		if (radiusMm < 0) {
			return;
		}
		const geometry::globe::SpaceBox spot = geometry::globe::boxAt(planet, geometry::globe::directionOf(eye.origin()));
		grid.any(spot.grown(radiusMm + 1), [&](std::int32_t slot) {
			const glm::dvec2 middle = exactMillimeters(eye, ring(slot).centre);
			const double	 distanceSquared = glm::dot(middle, middle);
			if (isWithin(slot, distanceSquared, eye, radiusMm)) {
				out.push_back({ring(slot).serial, slot, {geometry::roundHalfUp(middle.x), geometry::roundHalfUp(middle.y)}, distanceSquared});
			}
			return false;
		});
		// The grid can give one twice.
		std::ranges::sort(out, {}, &RingInReach::serial);
		out.erase(std::ranges::unique(out, {}, &RingInReach::serial).begin(), out.end());
	}

} // namespace vision::globe
