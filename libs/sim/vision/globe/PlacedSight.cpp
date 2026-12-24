#include "PlacedSight.h"

#include "../SightPoints.h"

#include <predicates/Predicates.h>

#include <glm/geometric.hpp>

#include <algorithm>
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

	} // namespace

	SightBody PlacedOccluder::sightBody(const Frame& eye, std::int64_t arrival) const {
		SightBody out{
			.source = SightBody::Source::Placed,
			.kind = kind,
			.id = serial,
			.diameterMm = diameterMm,
			.centre = eye.toMillimeters(centre),
			.defName = defName,
			.arrival = arrival,
		};
		Ring corners;
		std::ranges::transform(outline, std::back_inserter(corners), [&](const Place& corner) { return eye.toMillimeters(corner); });
		const auto many = static_cast<std::uint32_t>(corners.size());
		for (std::uint32_t corner = 0; corner < many; ++corner) {
			out.edges.push_back({corners[corner], corners[(corner + 1) % many]});
			out.previousEdge.push_back((corner + many - 1) % many);
		}
		if (kind == BodyKind::Opaque) {
			out.faces = facesOf(out.edges, out.previousEdge);
		}
		return out;
	}

	geometry::ForestBody PlacedOccluder::forestBody(const Frame& eye, std::int64_t arrival, const geometry::ForestTunables& forest) const {
		return {
			.centre = eye.toMillimeters(centre),
			.widthFactor = geometry::forestWidthFactor(perimeterMm, forest),
			.arrival = arrival,
		};
	}

	PlacedSight::PlacedSight(const geometry::globe::Planet& planet, geometry::globe::SightBodies& bodies)
		: planet(planet),
		  bodies(bodies) {}

	void PlacedSight::add(const Key& key, std::span<const Ring> outlines, const std::string& defName, std::int64_t clockMs) {
		remove(key);
		std::vector<Ring>	 rings;
		std::vector<Vec2i64> corners;
		bool				 isAnyConcave = false;
		for (const Ring& outline : outlines) {
			if (outline.size() < 3) {
				continue;
			}
			const Ring& ring = rings.emplace_back(counterClockwise(outline));
			corners.insert(corners.end(), ring.begin(), ring.end());
			isAnyConcave = isAnyConcave || isConcave(ring);
		}
		if (rings.empty()) {
			return;
		}
		const geometry::Int128 bodyDiameterSquared = diameterSquared(corners);
		const Frame			   frame(planet, key.place);
		for (const Ring& ring : rings) {
			Vec2i64		 sum{0, 0};
			std::int64_t perimeterMm = 0;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const Vec2i64 side = ring[(corner + 1) % ring.size()] - ring[corner];
				sum = sum + ring[corner];
				perimeterMm += wholeSquareRoot(geometry::dot(side, side));
			}
			const Vec2i64  centre = meanOf(sum, static_cast<std::int64_t>(ring.size()));
			PlacedOccluder occluder{
				.serial = nextSerial++,
				.outline = {},
				.centre = frame.toPlace(centre),
				.perimeterMm = perimeterMm,
				.diameterMm = wholeSquareRoot(diameterSquared(ring)),
				.bodyDiameterSquared = bodyDiameterSquared,
				.isBodyConcave = isAnyConcave,
				.arrivedMs = clockMs,
				.defName = defName,
			};
			for (const Vec2i64& corner : ring) {
				// Two millimetres more, for what the places are rounded by.
				occluder.reachMm = std::max(occluder.reachMm, wholeSquareRoot(geometry::dot(corner - centre, corner - centre)) + 3);
				occluder.outline.push_back(frame.toPlace(corner));
			}
			occluder.kind = kindFor(occluder);
			stand(occluder);
			if (freeSlots.empty()) {
				freeSlots.push_back(static_cast<std::int32_t>(occluders.size()));
				occluders.emplace_back();
			}
			const std::int32_t slot = freeSlots.back();
			freeSlots.pop_back();
			grid.insert(slot, geometry::globe::boxRound(planet, occluder.outline));
			occluders[static_cast<std::size_t>(slot)] = std::move(occluder);
			slotsOf[key].push_back(slot);
			++count;
		}
	}

	void PlacedSight::remove(const Key& key) {
		const auto found = slotsOf.find(key);
		if (found == slotsOf.end()) {
			return;
		}
		for (const std::int32_t slot : found->second) {
			std::optional<PlacedOccluder>& occluder = occluders[static_cast<std::size_t>(slot)];
			if (occluder->kind == BodyKind::Opaque) {
				bodies.remove(occluder->body);
			}
			grid.erase(slot);
			occluder.reset();
			freeSlots.push_back(slot);
			--count;
		}
		slotsOf.erase(found);
	}

	BodyKind PlacedSight::kindFor(const PlacedOccluder& occluder) const {
		return occluder.isBodyConcave ? BodyKind::Opaque : kindOf(occluder.bodyDiameterSquared, opaqueLeastMm);
	}

	// Among the walls, when it is opaque.
	void PlacedSight::stand(PlacedOccluder& occluder) {
		if (occluder.kind != BodyKind::Opaque) {
			return;
		}
		geometry::globe::SightBody drawn;
		for (std::size_t corner = 0; corner < occluder.outline.size(); ++corner) {
			drawn.edges.push_back({occluder.outline[corner], occluder.outline[(corner + 1) % occluder.outline.size()]});
		}
		occluder.body = bodies.add(std::move(drawn));
	}

	void PlacedSight::setOpaqueLeastDiameterMm(std::int64_t leastMm) {
		if (leastMm == opaqueLeastMm) {
			return;
		}
		opaqueLeastMm = leastMm;
		for (std::optional<PlacedOccluder>& occluder : occluders) {
			if (!occluder.has_value() || occluder->kind == kindFor(*occluder)) {
				continue;
			}
			if (occluder->kind == BodyKind::Opaque) {
				bodies.remove(occluder->body);
			}
			occluder->kind = kindFor(*occluder);
			stand(*occluder);
		}
	}

	bool PlacedSight::isWithin(const PlacedOccluder& occluder, const Frame& eye, std::int64_t radiusMm) const {
		// Its corners are read only when its middle can't tell: a wood has hundreds in reach.
		const glm::dvec2 middle = eye.toMeters(occluder.centre) * 1000.0;
		const double	 squared = glm::dot(middle, middle);
		const auto		 surely = static_cast<double>(radiusMm - occluder.reachMm);
		const auto		 atMost = static_cast<double>(radiusMm + occluder.reachMm);
		if (squared > atMost * atMost) {
			return false;
		}
		if (surely > 0.0 && squared < surely * surely) {
			return true;
		}
		Vec2i64 previous = eye.toMillimeters(occluder.outline.back());
		return std::ranges::any_of(occluder.outline, [&](const Place& corner) {
			const Vec2i64 from = std::exchange(previous, eye.toMillimeters(corner));
			return geometry::withinDistanceOfSegment({0, 0}, from, previous, radiusMm);
		});
	}

	void PlacedSight::within(const Frame& eye, std::int64_t radiusMm, std::vector<const PlacedOccluder*>& out) const {
		out.clear();
		if (radiusMm < 0) {
			return;
		}
		const geometry::globe::SpaceBox spot = geometry::globe::boxAt(planet, geometry::globe::directionOf(eye.origin()));
		std::vector<std::int32_t>		near;
		grid.find(spot.grown(radiusMm + 1), near);
		for (const std::int32_t slot : near) {
			const PlacedOccluder& occluder = *occluders[static_cast<std::size_t>(slot)];
			if (isWithin(occluder, eye, radiusMm)) {
				out.push_back(&occluder);
			}
		}
		std::ranges::sort(out, {}, &PlacedOccluder::serial);
		out.erase(std::ranges::unique(out).begin(), out.end());
	}

} // namespace vision::globe
