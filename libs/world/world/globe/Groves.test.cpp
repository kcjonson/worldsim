#include "Groves.h"
#include "GroundTestWorld.h"
#include "PlantCells.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <numbers>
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

// Against every cell by a side or an end of a chunk, each worked out here on its own. Rounding takes some over the end of their band,
// and near a pole the sides are not quite where the cells have them.
TEST(PlantCells, NoneIsLostByABorder) {
	constexpr std::uint64_t kSeed = 11;
	const GroundChunks		chunks(kEarth);
	const PlantCells		cells({.chunks = chunks, .spacingMeters = 1.0, .seed = kSeed});
	const RowLattice		rows(kEarth, 1.0);
	const auto				mixed = [](std::uint64_t value) {
		 value = (value ^ value >> 30U) * 0xBF58476D1CE4E5B9U;
		 value = (value ^ value >> 27U) * 0x94D049BB133111EBU;
		 return value ^ value >> 31U;
	};
	const auto unitOf = [](std::uint64_t roll) {
		return static_cast<double>(roll >> 11U) / 9007199254740992.0;
	};
	std::size_t checked = 0;
	std::size_t overTheEnd = 0;
	for (const ChunkName name : {ChunkName{.band = 0, .number = 4}, ChunkName{.band = chunks.lastBand() - 3, .number = 2}}) {
		std::map<std::uint64_t, Place> given;
		for (const PlantCells::Spot& spot : cells.in(name)) {
			ASSERT_TRUE(given.emplace(spot.roll, spot.place).second);
		}
		const double west = static_cast<double>(name.number) / chunks.chunksIn(name.band);
		const double east = static_cast<double>(name.number + 1) / chunks.chunksIn(name.band);
		for (std::int64_t row = chunks.firstRow(name.band) - 2; row < chunks.lastRow(name.band) + 2; ++row) {
			const std::int64_t count = (rows.pointsIn(row) + rows.pointsIn(row + 1)) / 2;
			const auto		   first = static_cast<std::int64_t>(west * static_cast<double>(count));
			const auto		   last = static_cast<std::int64_t>(east * static_cast<double>(count));
			const bool		   isByEnd = row < chunks.firstRow(name.band) + 2 || row >= chunks.lastRow(name.band) - 2;
			for (std::int64_t cell = first - 3; cell <= last + 3; ++cell) {
				if (!isByEnd && cell == first + 4) {
					cell = last - 3;
				}
				const std::uint64_t roll = mixed(
					mixed(kSeed ^ static_cast<std::uint64_t>(row) * 0x9E3779B97F4A7C15U) +
					static_cast<std::uint64_t>((cell + count) % count)
				);
				const double latitude = (static_cast<double>(row) + unitOf(mixed(roll ^ 1U))) / test_support::kEarthRadiusMeters;
				const double longitude =
					2.0 * std::numbers::pi * (static_cast<double>(cell) + unitOf(mixed(roll ^ 2U))) / static_cast<double>(count);
				const Place place = placeToward(
					kEarth,
					glm::dvec3(std::cos(latitude) * std::cos(longitude), std::cos(latitude) * std::sin(longitude), std::sin(latitude))
				);
				ASSERT_EQ(given.contains(roll), chunks.chunkAt(place) == name) << "row " << row << " cell " << cell;
				if (given.contains(roll)) {
					ASSERT_LT(geometry::globe::groundDistanceMeters(kEarth, given.at(roll), place), 0.002);
					++checked;
					overTheEnd += row < chunks.firstRow(name.band) || row >= chunks.lastRow(name.band) ? 1 : 0;
				}
			}
		}
	}
	EXPECT_GT(checked, 8'000U);
	EXPECT_GE(overTheEnd, 1U);
}
