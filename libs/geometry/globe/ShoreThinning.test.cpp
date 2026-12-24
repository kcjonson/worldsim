#include "ShoreThinning.h"

#include "PlacePredicates.h"
#include "PlaceSamples.test.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

namespace geometry::globe {
	namespace {

		using testing::kEarthRadiusMillimeters;

		constexpr std::int64_t kRadius = kEarthRadiusMillimeters;

		using Links = std::vector<ShoreLink>;

		// Near the middle of the +x face, where a place's other two numbers are millimetres east and north.
		Place at(std::int64_t east, std::int64_t north) {
			return {kRadius, east, north};
		}

		glm::dvec2 flat(const Place& place) {
			return {static_cast<double>(place.y), static_cast<double>(place.z)};
		}

		Links chain(const std::vector<Place>& places) {
			Links links;
			for (std::size_t i = 0; i + 1 < places.size(); ++i) {
				links.push_back({places[i], places[i + 1]});
			}
			return links;
		}

		Links thinned(const Links& shores, const Links& borders = {}) {
			Links links;
			for (const ThinnedLink& link : thinShores(shores, borders)) {
				links.push_back(link.link);
			}
			return links;
		}

		TEST(GlobeShoreThinning, ACornerOnTheNewLineKeepsTheOldOne) {
			// The ends are too far out to go, so only the middle corner can.
			const Links shores = chain({at(-3000, 0), at(0, 0), at(500, 8), at(1000, 0), at(4000, 0)});
			EXPECT_EQ(thinned(shores), chain({at(-3000, 0), at(0, 0), at(1000, 0), at(4000, 0)}));
			EXPECT_EQ(thinned(shores, {{at(500, 0), at(500, -500)}}), shores);
		}

		TEST(GlobeShoreThinning, EveryDroppedCornerStaysWithinTheTolerance) {
			constexpr double kStep = 100.0; // mm
			for (const double radius : {8'000.0, 20'000.0, 60'000.0}) {
				std::vector<Place> places;
				for (int i = 0; i <= 200; ++i) {
					const double angle = i * kStep / radius;
					places.push_back(at(std::llround(radius * std::sin(angle)), std::llround(radius * std::cos(angle))));
				}
				const Links shores = chain(places);
				const auto	links = thinShores(shores, {});
				ASSERT_LT(links.size(), shores.size() / 2);
				for (const ThinnedLink& link : links) {
					const glm::dvec2 from = flat(link.link.from);
					const glm::dvec2 line = flat(link.link.to) - from;
					for (std::size_t i = link.first; places[i] != link.link.to; ++i) {
						const glm::dvec2 spot = flat(places[i]) - from;
						const double	 share = std::clamp(glm::dot(spot, line) / glm::dot(line, line), 0.0, 1.0);
						ASSERT_LE(glm::distance(spot, line * share), kShoreToleranceMeters * 1000.0 + 0.001)
							<< "corner " << i << " of radius " << radius;
					}
				}
			}
		}

		TEST(GlobeShoreThinning, NoLineIsMadeLongerThanTheLimit) {
			std::vector<Place> places;
			for (int i = 0; i <= 200; ++i) {
				places.push_back(at(900 * i, 0)); // two lines can join, three are too long
			}
			const Links links = thinned(chain(places));
			ASSERT_LT(links.size(), 150U);
			for (const ShoreLink& link : links) {
				EXPECT_LE(glm::distance(flat(link.from), flat(link.to)), kLongestThinnedLineMeters * 1000.0 + 0.001);
			}
		}

		// Over an edge of the cube the new line bends in a place's numbers, and reaches past the box of the three corners.
		// Here it goes from one cube of numbers into the next, where the other corner is.
		TEST(GlobeShoreThinning, ACornerPastTheCornersNumbersOverACubeEdgeIsSeen) {
			constexpr std::int64_t kOff = 1'000;						 // of each end from the edge
			constexpr std::int64_t kUp = (kRadius * 9 / 10 >> 11) << 11; // where a cube of numbers starts
			constexpr std::int64_t kEnds = kUp - 300;
			const std::int64_t	   middle = std::llround(static_cast<double>(kEnds) * kRadius / (kRadius - kOff / 2));
			ASSERT_GT(middle - 4, kUp);
			const Place a{kRadius, kRadius - kOff, kEnds};
			const Place b{kRadius, kRadius - 900, kEnds + 31};
			const Place c{kRadius - kOff, kRadius, kEnds};
			const Place before{kRadius, kRadius - kOff, kEnds - 10'000};
			const Place after{kRadius - kOff, kRadius, kEnds - 10'000};
			const Place other{kRadius, kRadius, middle - 4};
			const Links shores = chain({before, a, b, c, after});
			const Links without = chain({before, a, c, after});

			ASSERT_EQ(thinned(shores), without);
			ASSERT_EQ(sideOf(a, c, other), sideOf(a, c, b));
			ASSERT_EQ(sideOf(a, b, other), sideOf(a, b, c));
			ASSERT_EQ(sideOf(b, c, other), sideOf(b, c, a));
			EXPECT_EQ(thinned(shores, {{other, {kRadius, kRadius, middle + 500}}}), shores);
		}

	} // namespace
} // namespace geometry::globe
