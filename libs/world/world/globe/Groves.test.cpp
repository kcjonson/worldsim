#include "Groves.h"
#include "GroundSamples.test.h"
#include "GroundTestWorld.h"
#include "PlantCells.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldPointTestSupport.h"
#include "world/generation/GroveField.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <map>
#include <numbers>
#include <random>
#include <set>
#include <utility>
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

	// Chunks and all of theirs two borders away, which has every chunk within a few tens of metres.
	std::vector<ChunkName> withThoseRound(const GroundChunks& chunks, ChunkName name) {
		std::set<ChunkName> all{name};
		for (int step = 0; step < 2; ++step) {
			for (const ChunkName each : std::vector(all.begin(), all.end())) {
				const std::vector<ChunkName> beside = chunks.neighbours(each);
				all.insert(beside.begin(), beside.end());
			}
		}
		return {all.begin(), all.end()};
	}

	// A chunk's border, for how far spots are from it.
	class Border {
	  public:
		Border(const GroundChunks& chunks, ChunkName name)
			: frame(chunks.frame(name)) {
			for (const MeshPoint& point : chunks.border(name)) {
				points.push_back(frame.toMeters(chunks.mesh().place(point)));
				low = glm::min(low, points.back());
				high = glm::max(high, points.back());
			}
		}

		// Or more than `most`, if it is.
		double metersTo(const Place& place, double most) const {
			const glm::dvec2 at = frame.toMeters(place);
			if (glm::any(glm::greaterThan(at, high + most)) || glm::any(glm::lessThan(at, low - most))) {
				return std::numeric_limits<double>::infinity();
			}
			double squared = std::numeric_limits<double>::infinity();
			for (const glm::dvec2& point : points) {
				squared = std::min(squared, glm::dot(point - at, point - at));
			}
			return std::sqrt(squared);
		}

	  private:
		geometry::globe::Frame	frame;
		std::vector<glm::dvec2> points;
		glm::dvec2				low{0.0};
		glm::dvec2				high{0.0};
	};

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

namespace {

	// How much the straight stretches of a field's edges favour some direction and the one at right angles to it, and how much
	// three directions 60 degrees apart: 0 for none, 1 where all of them go one way.
	struct Lean {
		double toOne = 0.0;
		double toThree = 0.0;
	};
	template <typename Field>
	Lean leanOf(const Field& field, double latitude, double longitude, double stepMeters, double edge) {
		constexpr int				 kSide = 330;
		constexpr int				 kAround = 7;
		const geometry::globe::Frame frame(kEarth, geometry::globe::placeAtLatitudeLongitude(kEarth, latitude, longitude));
		std::vector<double>			 values;
		values.reserve(std::size_t{kSide} * kSide);
		for (int i = 0; i < kSide * kSide; ++i) {
			const glm::dvec2 at = (glm::dvec2(i % kSide, i / kSide) - 0.5 * kSide) * stepMeters;
			values.push_back(
				static_cast<double>(field(frame.up() * test_support::kEarthRadiusMeters + frame.east() * at.x + frame.south() * at.y))
			);
		}
		const auto valueAt = [&](int column, int row) {
			return values[static_cast<std::size_t>(row * kSide + column)];
		};
		glm::dvec2 one(0.0);
		glm::dvec2 three(0.0);
		double	   count = 0.0;
		for (int row = kAround + 1; row < kSide - kAround - 1; row += 3) {
			for (int column = kAround + 1; column < kSide - kAround - 1; column += 3) {
				if (std::abs(valueAt(column, row) - edge) > 0.03) {
					continue;
				}
				glm::dvec2 doubled(0.0); // the slopes round it, at twice their angles, so that both ways along an edge are one
				double	   sum = 0.0;
				for (int y = row - kAround; y <= row + kAround; ++y) {
					for (int x = column - kAround; x <= column + kAround; ++x) {
						if (std::abs(valueAt(x, y) - edge) < 0.06) {
							const glm::dvec2 slope(valueAt(x + 1, y) - valueAt(x - 1, y), valueAt(x, y + 1) - valueAt(x, y - 1));
							doubled += glm::dvec2(slope.x * slope.x - slope.y * slope.y, 2.0 * slope.x * slope.y);
							sum += glm::dot(slope, slope);
						}
					}
				}
				if (const double length = glm::length(doubled); length > 0.5 * sum) {
					const double angle = std::atan2(doubled.y, doubled.x);
					one += doubled / length;
					three += glm::dvec2(std::cos(3.0 * angle), std::sin(3.0 * angle));
					count += 1.0;
				}
			}
		}
		EXPECT_GT(count, 200.0);
		return {.toOne = glm::length(one) / count, .toThree = glm::length(three) / count};
	}

} // namespace

// The edges of woods and of the gaps in them go every way alike. With one wave alone they run along its lattice, most where its
// cells are stretched, as they are at these places.
TEST(Groves, WoodsHaveNoFavouredDirection) {
	const Groves groves(test_support::kEarthRadiusMeters, 424242);
	const auto	 standAt = [&](const glm::dvec3& direction) {
		  return groves.standAt(direction);
	};
	const auto gapAt = [&](const glm::dvec3& direction) {
		return groves.gapAt(direction);
	};
	Lean woods;
	Lean gaps;
	for (const glm::dvec2 place : {glm::dvec2(30.0, 10.0), glm::dvec2(-45.0, 200.0), glm::dvec2(60.0, 108.0)}) {
		const Lean wood = leanOf(standAt, place.x, place.y, 8.0, 0.45);
		const Lean gap = leanOf(gapAt, place.x, place.y, 1.7, 0.34);
		woods.toOne += wood.toOne / 3.0;
		woods.toThree += wood.toThree / 3.0;
		gaps.toOne += gap.toOne / 3.0;
		gaps.toThree += gap.toThree / 3.0;
	}
	EXPECT_LT(woods.toOne, 0.25);
	EXPECT_LT(woods.toThree, 0.10);
	EXPECT_LT(gaps.toOne, 0.35);
	EXPECT_LT(gaps.toThree, 0.15);
}

// Old stands and young growth are as much of the ground, and as wide across, at any latitude, and today's.
TEST(Groves, PlantsAreAsOldAt70DegreesAsAt10) {
	const Groves groves(test_support::kEarthRadiusMeters, 424242);
	struct Spread {
		double young = 0.0; // the share under a third
		double mean = 0.0;
		double old = 0.0;	 // the share over two thirds
		double change = 0.0; // from one spot to one 10 m away
	};
	constexpr int kSpots = 60'000;
	const auto	  spreadOf = [&](const auto& ageOf) {
		   Spread out;
		   for (int i = 0; i < kSpots; ++i) {
			   const auto  east = static_cast<double>(i % 300) * 97.0;
			   const auto  south = static_cast<double>(i / 300) * 97.0;
			   const float age = ageOf(east, south);
			   EXPECT_TRUE(age >= 0.0F && age <= 1.0F);
			   out.young += (age < 0.333F ? 1.0 : 0.0) / kSpots;
			   out.old += (age > 0.667F ? 1.0 : 0.0) / kSpots;
			   out.mean += static_cast<double>(age) / kSpots;
			   out.change +=
				   static_cast<double>(std::abs(ageOf(east + 10.0, south) - age) + std::abs(ageOf(east, south + 10.0) - age)) / kSpots;
		   }
		   return out;
	};
	const auto at = [&](double latitude) {
		const geometry::globe::Frame frame(kEarth, geometry::globe::placeAtLatitudeLongitude(kEarth, latitude, 33.0));
		return spreadOf([&](double east, double south) {
			return groves.ageAt(glm::dvec3(directionOf(frame.toPlace(glm::dvec2(east, south)))));
		});
	};
	const auto expectAlike = [](const Spread& one, const Spread& other) {
		EXPECT_NEAR(one.young, other.young, 0.02);
		EXPECT_NEAR(one.old, other.old, 0.02);
		EXPECT_NEAR(one.mean, other.mean, 0.01);
		EXPECT_NEAR(one.change / other.change, 1.0, 0.05);
	};
	const Spread low = at(10.0);
	expectAlike(at(70.0), low);
	expectAlike(at(-89.99), low);
	EXPECT_GT(low.young, 0.05);

	const world::Lattice today = world::test::earthSheet().lattice(static_cast<float>(kAgeMeters), world::grove::kClosingMultiple);
	expectAlike(low, spreadOf([&](double east, double south) {
					const auto nanometers = [](double meters) {
						return static_cast<std::int64_t>(meters) * world::nanometers::kPerMeter;
					};
					return world::grove::warpedNoise(today, nanometers(east), nanometers(south), 7);
				}));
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

// What a chunk is told of the plants past its border is what the chunks there have, and all of it.
TEST(PlantCells, AChunkSeesItsNeighboursOwnSpots) {
	constexpr double kReach = 19.25; // the longest any relationship and clump reach together
	std::size_t		 seen = 0;
	for (const std::int64_t radius : std::initializer_list<std::int64_t>{637'100'000, 6'371'000'000}) {
		const GroundChunks chunks{Planet(radius)};
		for (const ChunkName name : world::globe::testing::chunkSamples(chunks)) {
			const Border border(chunks, name);
			for (const auto& [spacing, mostChance] : {std::pair{2.0, 0.05}, {4.0, 0.3}, {10.0, 1.0}}) {
				const PlantCells cells({.chunks = chunks, .spacingMeters = spacing, .seed = 77, .mostChance = mostChance});
				std::map<Place, PlantCells::SpotBeyond> given;
				for (const PlantCells::SpotBeyond& beyond : cells.beyond(name, kReach)) {
					ASSERT_NE(beyond.chunk, name);
					ASSERT_LT(beyond.spot.chance, mostChance);
					ASSERT_TRUE(given.emplace(beyond.spot.place, beyond).second);
					ASSERT_LT(border.metersTo(beyond.spot.place, 100.0), 1.5 * (kReach + 2.0 * spacing + 2.0));
				}
				std::size_t known = 0;
				for (const ChunkName other : withThoseRound(chunks, name)) {
					if (other == name) {
						continue;
					}
					for (const PlantCells::Spot& spot : cells.in(other)) {
						const auto found = given.find(spot.place);
						if (found == given.end()) {
							ASSERT_GT(border.metersTo(spot.place, kReach), kReach) << other.band << ", " << other.number;
							continue;
						}
						EXPECT_EQ(found->second.chunk, other);
						EXPECT_EQ(found->second.spot.roll, spot.roll);
						EXPECT_EQ(found->second.spot.chance, spot.chance);
						EXPECT_EQ(found->second.spot.number, spot.number);
						++known;
					}
				}
				EXPECT_EQ(known, given.size());
				seen += known;
			}
		}
	}
	EXPECT_GT(seen, 2'000U);
}

TEST(PlantCells, NoTwoSpotsOfAChunkHaveOneNumber) {
	for (const std::int64_t radius : std::initializer_list<std::int64_t>{637'100'000, 6'371'000'000}) {
		const GroundChunks chunks{Planet(radius)};
		for (const ChunkName name : world::globe::testing::chunkSamples(chunks)) {
			for (const double spacing : {1.0, 4.0}) {
				std::vector<std::uint32_t> numbers;
				for (const PlantCells::Spot& spot : PlantCells({.chunks = chunks, .spacingMeters = spacing, .seed = 5}).in(name)) {
					numbers.push_back(spot.number);
				}
				std::ranges::sort(numbers);
				EXPECT_EQ(std::ranges::adjacent_find(numbers), numbers.end()) << name.band << ", " << name.number;
				EXPECT_LT(numbers.back(), spacing == 1.0 ? 1U << 20U : 1U << 16U);
			}
		}
	}
}

// Passing cells over by their chance leaves the rest as they were.
TEST(PlantCells, ALowChanceTakesItsShare) {
	const GroundChunks chunks(kEarth);
	const ChunkName	   name{.band = 9'000, .number = 40};
	const auto		   spotsWith = [&](double mostChance) {
		return PlantCells({.chunks = chunks, .spacingMeters = 4.0, .seed = 5, .mostChance = mostChance}).in(name);
	};
	std::vector<PlantCells::Spot> all = spotsWith(1.0);
	const std::size_t			  count = all.size();
	std::erase_if(all, [](const PlantCells::Spot& spot) { return spot.chance >= 0.2; });
	EXPECT_NEAR(static_cast<double>(all.size()) / static_cast<double>(count), 0.2, 0.01);
	const std::vector<PlantCells::Spot> few = spotsWith(0.2);
	EXPECT_TRUE(std::ranges::equal(few, all, {}, &PlantCells::Spot::place, &PlantCells::Spot::place));
}

// Two kinds, one that keeps its distance from its own and one that keeps clear of the first. Each chunk works out its plants
// with nothing but its own spots and those beyond its border, in whatever order the chunks come; together they are what all
// the ground's spots give at once.
TEST(PlantCells, PlantsAreTheSameWhateverOrderChunksLoadIn) {
	constexpr double kApart = 6.0;
	constexpr double kClear = 15.0;
	std::mt19937	 random(3);
	std::size_t		 byABorder = 0;
	for (const Planet& planet : {Planet(637'100'000), kEarth}) {
		const GroundChunks chunks(planet);
		const PlantCells   wide({.chunks = chunks, .spacingMeters = 5.0, .seed = 1, .mostChance = 0.03});
		const PlantCells   small({.chunks = chunks, .spacingMeters = 4.0, .seed = 2, .mostChance = 0.2});
		const auto		   placesIn = [](const auto& spots) {
			std::vector<PlantCells::Spot> out;
			for (const auto& spot : spots) {
				if constexpr (requires { spot.spot; }) {
					out.push_back(spot.spot);
				} else {
					out.push_back(spot);
				}
			}
			return out;
		};
		const auto isNear = [&](const PlantCells::Spot& one, const PlantCells::Spot& other, double meters) {
			constexpr std::int64_t kFar = 60'000; // in a place's numbers, over twice as far as anything here asks
			return std::abs(one.place.x - other.place.x) < kFar && std::abs(one.place.y - other.place.y) < kFar &&
				   std::abs(one.place.z - other.place.z) < kFar &&
				   geometry::globe::groundDistanceMeters(planet, one.place, other.place) < meters;
		};
		// The lowest roll of those too close together stands, which no order changes.
		const auto stands = [&](const PlantCells::Spot& spot, const std::vector<PlantCells::Spot>& wideSpots) {
			return std::ranges::none_of(wideSpots, [&](const PlantCells::Spot& other) {
				return other.roll < spot.roll && isNear(spot, other, kApart);
			});
		};
		const auto plantsOf = [&](ChunkName name) {
			std::vector<PlantCells::Spot> wideSpots = wide.in(name);
			const std::size_t			  own = wideSpots.size();
			const auto					  beyond = placesIn(wide.beyond(name, kClear + kApart));
			wideSpots.insert(wideSpots.end(), beyond.begin(), beyond.end());
			std::vector<PlantCells::Spot> standing;
			std::set<Place>				  out;
			for (std::size_t i = 0; i < wideSpots.size(); ++i) {
				if (stands(wideSpots[i], wideSpots)) {
					standing.push_back(wideSpots[i]);
					if (i < own) {
						out.insert(wideSpots[i].place);
					}
				}
			}
			for (const PlantCells::Spot& spot : small.in(name)) {
				if (std::ranges::none_of(standing, [&](const PlantCells::Spot& other) { return isNear(spot, other, kClear); })) {
					out.insert(spot.place);
				}
			}
			return out;
		};
		for (const double latitude : {60.0, 89.54, 90.0}) {
			const ChunkName		   middle = chunks.chunkAt(geometry::globe::placeAtLatitudeLongitude(planet, latitude, 0.0001));
			std::vector<ChunkName> loaded = chunks.neighbours(middle);
			loaded.push_back(middle);
			std::ranges::sort(loaded);
			loaded.erase(std::ranges::unique(loaded).begin(), loaded.end());
			for (std::size_t i = loaded.size() - 1; i > 0; --i) {
				std::swap(loaded[i], loaded[random() % (i + 1)]);
			}
			std::map<ChunkName, std::set<Place>> plants;
			for (const ChunkName name : loaded) {
				plants[name] = plantsOf(name);
			}

			// The middle one's again, from everything round it.
			std::vector<PlantCells::Spot> every;
			for (const ChunkName name : loaded) {
				const auto spots = wide.in(name);
				every.insert(every.end(), spots.begin(), spots.end());
			}
			std::erase_if(every, [&, all = every](const PlantCells::Spot& spot) { return !stands(spot, all); });
			std::set<Place> expected;
			for (const PlantCells::Spot& spot : every) {
				if (chunks.chunkAt(spot.place) == middle) {
					expected.insert(spot.place);
				}
			}
			for (const PlantCells::Spot& spot : small.in(middle)) {
				const auto by = std::ranges::find_if(every, [&](const PlantCells::Spot& other) { return isNear(spot, other, kClear); });
				if (by == every.end()) {
					expected.insert(spot.place);
				} else if (chunks.chunkAt(by->place) != middle) {
					++byABorder;
				}
			}
			EXPECT_EQ(plants.at(middle), expected) << latitude;
		}
	}
	EXPECT_GT(byABorder, 20U);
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
