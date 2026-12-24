#include "Frame.h"

#include <glm/geometric.hpp>

#include <cassert>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace geometry::globe {

	namespace {

		constexpr auto kMillimeters = static_cast<double>(kMillimetersPerMeter);

	} // namespace

	Frame::Frame(const Planet& planet, const Place& origin)
		: planet(planet),
		  originPlace(origin) {
		const glm::dvec3 outward(directionOf(origin));
		upAxis = outward / std::sqrt(glm::dot(outward, outward));
		const double fromAxis = std::sqrt(outward.x * outward.x + outward.y * outward.y);
		eastAxis = fromAxis > 0.0 ? glm::dvec3{-outward.y / fromAxis, outward.x / fromAxis, 0.0} : glm::dvec3{0.0, 1.0, 0.0};
		southAxis = glm::cross(eastAxis, upAxis);
	}

	glm::dvec2 Frame::toMeters(const Place& place) const {
		// The origin has no part along east or south, so taking it off changes nothing but how much the doubles must hold.
		const glm::dvec3 gap(directionOf(place) - directionOf(originPlace));
		const double	 height = glm::dot(glm::dvec3(directionOf(place)), upAxis);
		if (height <= 0.0) {
			return glm::dvec2{std::numeric_limits<double>::infinity()};
		}
		const double scale = static_cast<double>(planet.radiusMillimeters()) / height / kMillimeters;
		return {glm::dot(gap, eastAxis) * scale, glm::dot(gap, southAxis) * scale};
	}

	Vec2i64 Frame::toMillimeters(const Place& place) const {
		const glm::dvec2 meters = toMeters(place);
		assert(std::isfinite(meters.x));
		return {roundHalfUp(meters.x * kMillimeters), roundHalfUp(meters.y * kMillimeters)};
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
		const glm::dvec3 gap(directionOf(to) - directionOf(frame.origin()));
		const glm::dvec2 flat{glm::dot(gap, frame.east()), glm::dot(gap, frame.south())};
		const double	 length = std::sqrt(glm::dot(flat, flat));
		if (length > 0.0) {
			return flat / length;
		}
		return to == frame.origin() ? glm::dvec2{0.0} : glm::dvec2{0.0, 1.0};
	}

	MoverPosition moved(const Planet& planet, const MoverPosition& from, const glm::dvec2& stepMeters) {
		const Frame		 frame(planet, from.place);
		const auto		 radius = static_cast<double>(planet.radiusMillimeters());
		const glm::dvec3 step = from.remainder + (frame.east() * stepMeters.x + frame.south() * stepMeters.y) * kMillimeters;
		if (!(glm::dot(step, step) < radius * radius)) {
			throw std::invalid_argument("moved: the step isn't finite or is longer than the planet's radius");
		}

		// The same step out where the place is on the cube, in 2^20ths of a millimetre.
		constexpr double   kParts = 1 << 20;
		const glm::i64vec3 start = directionOf(from.place);
		const glm::dvec3   outward(start);
		const glm::i64vec3 parts(step * (std::sqrt(glm::dot(outward, outward)) / radius * kParts));
		const Place		   place = placeToward(planet, start * static_cast<std::int64_t>(kParts) + parts);

		// The step's end seen from the new place, brought back down to the ground. The two can be at different heights, on a
		// face that leans, so the part of the gap that points up is taken out.
		const glm::dvec3 newOutward(directionOf(place));
		const double	 newLength = std::sqrt(glm::dot(newOutward, newOutward));
		const glm::dvec3 up = newOutward / newLength;
		const glm::dvec3 gap = glm::dvec3(start - directionOf(place)) + glm::dvec3(parts) / kParts;
		const double	 rise = glm::dot(gap, up);
		return {.place = place, .remainder = (gap - up * rise) * (radius / (newLength + rise))};
	}

} // namespace geometry::globe
