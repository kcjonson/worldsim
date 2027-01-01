#pragma once

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace geometry::globe {

	// How far some ground reaches from a place in each of 16 directions round it: the sides of a polygon that holds all of it.
	class GroundExtent {
	  public:
		using Reaches = std::array<std::int64_t, 16>;

		// To hold this too, in metres of the frame at the place. What order the ground comes in changes nothing.
		void add(glm::dvec2 meters) {
			for (std::size_t at = 0; at < reaches.size(); ++at) {
				reaches[at] = std::max(reaches[at], static_cast<std::int64_t>(std::ceil(glm::dot(meters, direction(at)) * 1000.0)));
			}
		}

		// Whether what lies there is farther than `margin` past the polygon's sides, so past the ground by more than that.
		[[nodiscard]] bool isPast(glm::dvec2 meters, double margin) const {
			for (std::size_t at = 0; at < reaches.size(); ++at) {
				if (glm::dot(meters, direction(at)) > static_cast<double>(reaches[at]) * 0.001 + margin) {
					return true;
				}
			}
			return false;
		}

		[[nodiscard]] const Reaches& millimeters() const { return reaches; }

	  private:
		// Written out: every machine must come to the same extent.
		static constexpr glm::dvec2 direction(std::size_t at) {
			constexpr std::array<double, 16> kCosines{1.0,	0.92388,  0.70711,	0.38268,  0.0, -0.38268, -0.70711, -0.92388,
													  -1.0, -0.92388, -0.70711, -0.38268, 0.0, 0.38268,	 0.70711,  0.92388};
			return {kCosines[at], kCosines[(at + 12) % 16]};
		}

		Reaches reaches{};
	};

} // namespace geometry::globe
