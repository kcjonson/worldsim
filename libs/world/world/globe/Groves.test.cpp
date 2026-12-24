#include "Groves.h"
#include "GroundTestWorld.h"
#include "PlantCells.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <cmath>
#include <set>
#include <vector>

using geometry::globe::Place;
using geometry::globe::Planet;
using namespace world::globe;

namespace {

	const Planet kEarth = Planet::ofRadiusMeters(test_support::kEarthRadiusMeters);

	// Chunks along a circle, far enough apart that no two share a glade.
	std::vector<ChunkName> along(const GroundChunks& chunks, double latitude, int count) {
		std::vector<ChunkName> out;
		for (int i = 0; i < count; ++i) {
			out.push_back(chunks.chunkAt(geometry::globe::placeAtLatitudeLongitude(kEarth, latitude, 360.0 * i / count - 170.0)));
		}
		return out;
	}

	double hectaresOf(const GroundChunks& chunks, ChunkName name) {
		const geometry::globe::Frame frame = chunks.frame(name);
		const std::vector<MeshPoint> border = chunks.border(name);
		double						 sum = 0.0;
		for (std::size_t i = 0; i < border.size(); ++i) {
			const glm::dvec2 from = frame.toMeters(chunks.mesh().place(border[i]));
			const glm::dvec2 to = frame.toMeters(chunks.mesh().place(border[(i + 1) % border.size()]));
			sum += 0.5 * (from.y * to.x - from.x * to.y);
		}
		return sum / 10'000.0;
	}

} // namespace

TEST(Groves, AWoodIsAsThickAt70DegreesAsAt10) {
	constexpr std::uint64_t kSeed = 424242;
	constexpr double		kSpacing = 10.0;
	const GroundChunks		chunks(kEarth);
	const Groves			groves(chunks.mesh().rows().radiusMeters(), kSeed);
	const PlantCells		cells({.chunks = chunks, .spacingMeters = kSpacing, .seed = kSeed});
	const auto				toTheHectare = [&](double latitude) {
		 double hectares = 0.0;
		 double spots = 0.0;
		 double trees = 0.0;
		 for (const ChunkName name : along(chunks, latitude, 60)) {
			 hectares += hectaresOf(chunks, name);
			 for (const PlantCells::Spot& spot : cells.in(name)) {
				 const glm::dvec3 direction(directionOf(spot.place));
				 spots += 1.0;
				 trees += static_cast<double>(groves.spawnScale(groves.standAt(direction), direction));
			 }
		 }
		 return glm::dvec2(spots, trees) / hectares;
	};
	const glm::dvec2 low = toTheHectare(10.0);
	const glm::dvec2 high = toTheHectare(70.0);
	const glm::dvec2 pole = toTheHectare(-89.99);
	EXPECT_NEAR(low.x, 10'000.0 / (kSpacing * kSpacing), 0.5);
	EXPECT_NEAR(high.x, low.x, 0.5);
	EXPECT_NEAR(pole.x, low.x, 1.0);
	EXPECT_NEAR(high.y / low.y, 1.0, 0.03);

	// And as thick as today's.
	const world::WorldGrid&				sheet = world::test::earthSheet();
	const world::grove::SheetGroveField today(sheet, kSeed);
	double								newSum = 0.0;
	double								todaysSum = 0.0;
	constexpr std::int64_t				kSide = 250;
	for (std::int64_t i = 0; i < kSide * kSide; ++i) {
		const glm::i64vec2 meters = glm::i64vec2(i % kSide, i / kSide) * std::int64_t{97};
		const glm::i64vec2 nanometers = meters * world::nanometers::kPerMeter;
		const glm::dvec3   direction{test_support::kEarthRadiusMeters, glm::dvec2(meters)};
		newSum += static_cast<double>(groves.spawnScale(groves.standAt(direction), direction));
		todaysSum += static_cast<double>(today.spawnScale(today.groveValue(nanometers.x, nanometers.y), nanometers.x, nanometers.y));
	}
	EXPECT_NEAR(newSum / todaysSum, 1.0, 0.04);
}

// Each spot is in one chunk alone, and beside a pole and longitude 0 none is left out.
TEST(PlantCells, EverySpotHasOneChunk) {
	const GroundChunks chunks(kEarth);
	const PlantCells   cells({.chunks = chunks, .spacingMeters = 7.0, .seed = 3});
	for (const ChunkName name : {ChunkName{.band = chunks.lastBand(), .number = 1}, ChunkName{.band = 9'000, .number = 0}}) {
		std::set<Place>		   places;
		std::size_t			   count = 0;
		double				   hectares = 0.0;
		std::vector<ChunkName> all = chunks.neighbours(name);
		all.push_back(name);
		for (const ChunkName each : all) {
			for (const PlantCells::Spot& spot : cells.in(each)) {
				ASSERT_EQ(chunks.chunkAt(spot.place), each);
				places.insert(spot.place);
				++count;
			}
			hectares += hectaresOf(chunks, each);
		}
		EXPECT_EQ(places.size(), count);
		EXPECT_NEAR(static_cast<double>(count) / hectares, 10'000.0 / 49.0, 1.5);
	}
}
