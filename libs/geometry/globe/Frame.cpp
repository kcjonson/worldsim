#include "Frame.h"

#include <glm/geometric.hpp>

#include <cassert>
#include <cmath>

namespace geometry::globe {

	namespace {

		constexpr auto kMillimeters = static_cast<double>(kMillimetersPerMeter);

	} // namespace

	Frame::Frame(const Planet& planet, const Place& origin)
		: planet(planet),
		  originPlace(origin) {
		const glm::dvec3 outward(fromCentre(origin));
		upAxis = outward / std::sqrt(glm::dot(outward, outward));
		const double fromAxis = std::sqrt(outward.x * outward.x + outward.y * outward.y);
		eastAxis = fromAxis > 0.0 ? glm::dvec3{-outward.y / fromAxis, outward.x / fromAxis, 0.0} : glm::dvec3{0.0, 1.0, 0.0};
		southAxis = glm::cross(eastAxis, upAxis);
	}

	glm::dvec2 Frame::toMeters(const Place& place) const {
		const glm::dvec3 gap(place - originPlace);
		const double	 height = glm::dot(glm::dvec3(fromCentre(place)), upAxis);
		assert(height > 0.0);
		const double scale = static_cast<double>(planet.radiusMillimeters()) / height / kMillimeters;
		return {glm::dot(gap, eastAxis) * scale, glm::dot(gap, southAxis) * scale};
	}

	Place Frame::toPlace(const glm::dvec2& meters) const {
		return toPlaceFromMillimeters(meters.x * kMillimeters, meters.y * kMillimeters);
	}

	Place Frame::toPlace(const Vec2i64& millimeters) const {
		return toPlaceFromMillimeters(static_cast<double>(millimeters.x), static_cast<double>(millimeters.y));
	}

	Place Frame::toPlaceFromMillimeters(double eastMillimeters, double southMillimeters) const {
		const auto radius = static_cast<double>(planet.radiusMillimeters());
		return placeToward(planet, upAxis * radius + (eastAxis * eastMillimeters + southAxis * southMillimeters));
	}

	glm::dvec2 groundDirection(const Frame& frame, const Place& to) {
		const glm::dvec3 gap(to - frame.origin());
		const glm::dvec2 flat{glm::dot(gap, frame.east()), glm::dot(gap, frame.south())};
		const double	 length = std::sqrt(glm::dot(flat, flat));
		return length > 0.0 ? flat / length : glm::dvec2{0.0};
	}

	MoverPosition moved(const Planet& planet, const MoverPosition& from, const glm::dvec2& stepMeters) {
		const Frame		 frame(planet, from.place);
		const glm::dvec3 step = from.remainder + (frame.east() * stepMeters.x + frame.south() * stepMeters.y) * kMillimeters;

		// How far the step's end moves when it is brought back to the ground. The place's own distance off the ground is
		// taken in whole numbers, since doubles this far from the centre are too coarse for it.
		const glm::i64vec3 start = fromCentre(from.place);
		const auto		   radius = static_cast<double>(planet.radiusMillimeters());
		const double	   startUnder =
			(Int128::product(planet.radiusMillimeters(), planet.radiusMillimeters()) - Int128::product(start.x, start.x) -
			 Int128::product(start.y, start.y) - Int128::product(start.z, start.z))
				.toDouble();
		const glm::dvec3 end = glm::dvec3(start) + step;
		const double	 length = std::sqrt(glm::dot(end, end));
		const double	 under = startUnder - (2.0 * glm::dot(glm::dvec3(start), step) + glm::dot(step, step));
		const glm::dvec3 onGround = step + end * (under / (length * (radius + length)));

		constexpr double   kParts = 1 << 20;
		const glm::i64vec3 parts(onGround * kParts);
		const Place		   place = placeToward(planet, start * static_cast<std::int64_t>(kParts) + parts);
		return {.place = place, .remainder = onGround - glm::dvec3(place - from.place)};
	}

} // namespace geometry::globe
