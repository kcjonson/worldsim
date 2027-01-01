#pragma once

// Test helpers for world points (docs/technical/world-coordinates.md section 12).
// A fixture installs a planet for its length, then builds points in metres from a test
// origin so literals stay readable:
//
//     world::WorldGrid::Scope grid{world::test::earth()};
//     const world::test::TestPoints at{world::test::origin()};
//     const world::WorldPoint wellhead = at(12.0, 8.0);
//
// What holds at one place must hold at all of kTestPlaces, so a test of anything laid on the ground runs at each.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"

#include <globe/Place.h>
#include <worldgen/data/PhysicalConstants.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <ostream>
#include <vector>

namespace world::test {

	inline WorldGrid earth() {
		return WorldGrid::planet(worldgen::kEarthRadiusMeters).value();
	}

	// The smallest planet the game makes, where the ground bends the most.
	inline WorldGrid smallPlanet() {
		return WorldGrid::planet(0.1 * worldgen::kEarthRadiusMeters).value();
	}

	struct TestPlace {
		const char* name;
		double		latitude;
		double		longitude;

		friend std::ostream& operator<<(std::ostream& out, const TestPlace& place) { return out << place.name; }
	};

	// On Earth, a tenth of a degree is 11.1 km.
	inline constexpr TestPlace				  kLandingPlace{"At14Degrees", 14.3, 23.1};
	inline constexpr std::array<TestPlace, 7> kTestPlaces{{
		kLandingPlace,
		{"OnTheEquatorAtLongitude0", 0.0, 0.0},
		{"At45DegreesByACubesCorner", 35.26, 45.0},
		{"At60DegreesSouth", -60.0, -100.0},
		{"AcrossLongitude180", 47.0, 180.0},
		{"FiftyOneKilometresFromTheNorthPole", 89.5413, 77.0},
		{"AHundredMetresFromTheSouthPole", -89.9991, 200.0},
	}};

	inline WorldPoint pointAt(const TestPlace& place) {
		return geometry::globe::placeAtLatitudeLongitude(WorldGrid::active().planet(), place.latitude, place.longitude);
	}

	// The middle of a chunk.
	inline WorldPoint origin(ChunkCoordinate chunk) {
		return WorldPoint::fromMiddle(chunk);
	}

	// The place this run of the tests is at: WORLD_TEST_PLACE's in kTestPlaces, by its number, else the first.
	inline const TestPlace& testPlace() {
		static const TestPlace& chosen = [] () -> const TestPlace& {
#ifdef _MSC_VER
			char*		text = nullptr;
			std::size_t length = 0;
			_dupenv_s(&text, &length, "WORLD_TEST_PLACE");
#else
			const char* text = std::getenv("WORLD_TEST_PLACE");
#endif
			const TestPlace& place = kTestPlaces.at(text != nullptr ? static_cast<std::size_t>(std::atoi(text)) : 0);
#ifdef _MSC_VER
			std::free(text);
#endif
			return place;
		}();
		return chosen;
	}

	// Whether it is one of these by number, for a test that fails there alone for a fault of the game's.
	inline bool isAtPlace(std::initializer_list<std::ptrdiff_t> numbers) {
		return std::ranges::find(numbers, &testPlace() - kTestPlaces.data()) != numbers.end();
	}

	// The test origin: the middle of the chunk at the test place.
	inline WorldPoint origin() {
		return origin(pointAt(testPlace()).chunk());
	}

	// The chunk about so many chunks east and south of the test origin's, or of `from`: a chunk is some 512 m on a side.
	inline ChunkCoordinate chunkFrom(ChunkCoordinate from, std::int32_t east, std::int32_t south) {
		constexpr double kSideMeters = 512.0;
		return (origin(from) + glm::dvec2(east, south) * kSideMeters).chunk();
	}
	inline ChunkCoordinate chunkAt(std::int32_t east, std::int32_t south) {
		return chunkFrom(origin().chunk(), east, south);
	}

	// `center` and all as near as so many steps from one chunk to those that touch it.
	inline std::vector<ChunkCoordinate> chunksAround(ChunkCoordinate center, std::int32_t steps) {
		std::vector<ChunkCoordinate> chunks{center};
		for (std::size_t next = 0; steps > 0; --steps) {
			for (const std::size_t end = chunks.size(); next < end; ++next) {
				for (const ChunkCoordinate& beside : WorldGrid::active().neighbors(chunks[next])) {
					if (std::find(chunks.begin(), chunks.end(), beside) == chunks.end()) {
						chunks.push_back(beside);
					}
				}
			}
		}
		return chunks;
	}

	struct TestPoints {
		WorldPoint origin;

		WorldPoint operator()(double eastMeters, double southMeters) const { return origin + glm::dvec2(eastMeters, southMeters); }
	};

} // namespace world::test
