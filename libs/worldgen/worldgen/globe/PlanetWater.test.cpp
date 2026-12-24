#include "PlanetWater.test.h"

#include <globe/WaterOutline.h>

#include <gtest/gtest.h>

#include <bit>
#include <map>
#include <numeric>
#include <ranges>
#include <set>
#include <utility>

using namespace worldgen;
using namespace worldgen::globe;
using namespace worldgen::globe::testing;
using geometry::globe::Frame;
using geometry::globe::GroundPatch;
using geometry::globe::placeToward;

namespace {

	using Loop = std::vector<Place>;

	std::vector<glm::dvec2> flat(const Frame& frame, const Loop& loop) {
		std::vector<glm::dvec2> out;
		for (const Place& place : loop) {
			out.push_back(frame.toMeters(place));
		}
		return out;
	}

	// Counter-clockwise seen from above, y being south.
	double areaOf(const std::vector<glm::dvec2>& loop) {
		double sum = 0.0;
		for (std::size_t i = 0; i < loop.size(); ++i) {
			sum -= cross(loop[i], loop[(i + 1) % loop.size()]) / 2.0;
		}
		return sum;
	}

	bool isSimple(const std::vector<glm::dvec2>& loop) {
		for (std::size_t i = 0; i < loop.size(); ++i) {
			for (std::size_t j = i + 2; j < loop.size(); ++j) {
				if (isCrossed(loop[i], loop[i + 1], loop[j], loop[(j + 1) % loop.size()])) {
					return false;
				}
			}
		}
		return true;
	}

	std::vector<const GroundPatch*> allPatches(const WaterNear& water) {
		std::vector<const GroundPatch*> out;
		for (const auto* patches : {&water.deep, &water.waded}) {
			for (const GroundPatch& patch : *patches) {
				out.push_back(&patch);
			}
		}
		return out;
	}

	std::set<std::pair<bool, Loop>> loopsOf(const WaterNear& water) {
		std::set<std::pair<bool, Loop>> out;
		for (const GroundPatch& patch : water.deep) {
			out.emplace(false, patch.loops.front());
		}
		for (const GroundPatch& patch : water.waded) {
			out.emplace(true, patch.loops.front());
		}
		return out;
	}

	bool touches(const Planet& planet, const Loop& loop, const Place& middle, double meters) {
		return std::ranges::any_of(loop, [&](const Place& place) { return groundDistanceMeters(planet, middle, place) <= meters; });
	}

	// The widths of a river's stretches from cut to cut, and how far it goes.
	struct Measured {
		double		sum = 0.0;
		double		narrowest = 1.0e9; // by the points of the line
		double		widest = 0.0;
		double		fineWander = 0.0; // what a cut's width differs by from those a metre each way, and 5 m
		double		wideWander = 0.0;
		double		length = 0.0;
		double		along = 0.0;
		std::size_t cuts = 0;
	};

	Measured measureRiver(const PlanetWater& planet, const glm::dvec3& middle, double reach) {
		const WaterNear water = planet.riversAround({.middle = middle, .reachMeters = reach});
		Measured		out;
		for (const RiverLine& line : water.rivers) {
			if (line.kind != RiverKind::River) {
				continue;
			}
			for (std::size_t i = 0; i < line.points.size(); ++i) {
				const double width = 2.0 * static_cast<double>(line.points[i].halfWidthMeters);
				out.narrowest = std::min(out.narrowest, width);
				out.widest = std::max(out.widest, width);
				if (i > 0) {
					out.length += groundDistanceMeters(planet.planet(), line.points[i - 1].place, line.points[i].place);
					out.along += line.points[i].alongMeters - line.points[i - 1].alongMeters;
				}
			}
		}
		for (const GroundPatch& patch : water.deep) {
			const Loop&		  loop = patch.loops.front();
			const std::size_t half = loop.size() / 2;
			if (loop.size() % 2 != 0) {
				continue; // a source
			}
			std::vector<double> widths;
			for (std::size_t i = 0; i < half; ++i) {
				widths.push_back(groundDistanceMeters(planet.planet(), loop[i], loop[loop.size() - 1 - i]));
			}
			if (std::ranges::max(widths) < 7.0) {
				continue; // a stream
			}
			const auto wander = [&](std::size_t apart) {
				double sum = 0.0;
				for (std::size_t i = apart; i + apart < half; ++i) {
					sum += std::abs(widths[i] - (widths[i - apart] + widths[i + apart]) / 2.0) / static_cast<double>(half - 2 * apart);
				}
				return sum * static_cast<double>(half);
			};
			out.sum += std::accumulate(widths.begin(), widths.end(), 0.0);
			out.fineWander += half > 2 ? wander(1) : 0.0;
			out.wideWander += half > 10 ? wander(5) : 0.0;
			out.cuts += half;
		}
		return out;
	}

	// The first river tile whose straight way on crosses a latitude, and where.
	glm::dvec3 spotOnRiver(const GeneratedWorld& world, double latitude, double longitudeFrom, double longitudeTo) {
		for (TileId tile = 0; tile < world.grid->tileCount(); ++tile) {
			double tileLatitude = 0.0;
			double tileLongitude = 0.0;
			world.grid->latLonOf(tile, tileLatitude, tileLongitude);
			if (isRiver(world, tile) && std::abs(tileLatitude - latitude) < 3.0 && tileLongitude > longitudeFrom &&
				tileLongitude < longitudeTo) {
				const TileId next = downstreamOf(world, tile);
				if (next != kInvalidTile && isRiver(world, next)) {
					return glm::normalize(middleOf(world, tile) + middleOf(world, next));
				}
			}
		}
		ADD_FAILURE() << "no river at " << latitude;
		return {1.0, 0.0, 0.0};
	}

	// How far a river's line turns at most from one step to the next, as the cosine.
	double sharpestTurn(const Frame& frame, const std::vector<RiverPoint>& points) {
		double sharpest = 1.0;
		for (std::size_t i = 2; i < points.size(); ++i) {
			const glm::dvec2 before = frame.toMeters(points[i - 1].place) - frame.toMeters(points[i - 2].place);
			const glm::dvec2 after = frame.toMeters(points[i].place) - frame.toMeters(points[i - 1].place);
			sharpest = std::min(sharpest, glm::dot(glm::normalize(before), glm::normalize(after)));
		}
		return sharpest;
	}

	// A bit of a number from 0 for each side of the tile that a river comes from.
	void expectRiversPastPole(GeneratedWorld& world, const PlanetWater& planet, TileId pole, unsigned mostArrivals) {
		std::array<TileId, 6> around{};
		ASSERT_EQ(world.grid->neighbors(pole, around), 5U);
		const Frame frame(planet.planet(), placeToward(planet.planet(), middleOf(world, pole)));
		const auto	wayFrom = [&](TileId from, TileId to) {
			 std::array<TileId, 6> beside{};
			 world.grid->neighbors(from, beside);
			 return static_cast<std::uint8_t>(std::ranges::find(beside, to) - beside.begin());
		};
		for (const float flow : {1.0F, 10'000.0F}) {
			std::ranges::fill(world.data.flowAccum, flow);
			for (unsigned arrivals = 0; arrivals < mostArrivals; ++arrivals) {
				const bool isEnd = (arrivals & 1U) != 0; // one comes from where the pole's own would go
				SCOPED_TRACE(::testing::Message() << "flow " << flow << ", from " << arrivals);
				world.data.flags[pole] = isEnd ? 0 : kFlagRiver;
				world.data.downhill[pole] = isEnd ? std::uint8_t{0xFF} : std::uint8_t{0};
				for (unsigned side = 0; side < 5; ++side) {
					const bool comes = (arrivals >> side & 1U) != 0;
					world.data.flags[around[side]] = comes ? kFlagRiver : 0;
					world.data.downhill[around[side]] = comes ? wayFrom(around[side], pole) : std::uint8_t{0xFF};
				}
				const WaterNear water = planet.riversAround({.middle = middleOf(world, pole), .reachMeters = 300.0});
				double			nearest = 1.0e9;
				for (const GroundPatch* patch : allPatches(water)) {
					const auto loop = flat(frame, patch->loops.front());
					double	   turns = 0.0;
					for (std::size_t i = 0; i < loop.size(); ++i) {
						const glm::dvec2& from = loop[i];
						const glm::dvec2& to = loop[(i + 1) % loop.size()];
						const glm::dvec2  along = to - from;
						const double	  share = std::clamp(-glm::dot(from, along) / glm::dot(along, along), 0.0, 1.0);
						nearest = std::min(nearest, glm::length(from + along * share));
						turns += std::atan2(cross(from, to), glm::dot(from, to));
					}
					EXPECT_LT(std::abs(turns), 1.0) << "over the pole";
				}
				EXPECT_GE(nearest, kDryRoundPoleMeters);
				EXPECT_LT(nearest, 200.0);
				std::map<Place, int> ends; // rivers all meet in one
				for (const RiverLine& line : water.rivers) {
					EXPECT_GT(sharpestTurn(frame, line.points), 0.99);
					if (line.kind == RiverKind::River) {
						++ends[line.points.front().place];
						++ends[line.points.back().place];
					}
				}
				EXPECT_EQ(std::ranges::max(ends | std::views::values), std::popcount(arrivals) + (isEnd ? 0 : 1));
			}
		}
	}

} // namespace

class PlanetWaterSizes : public ::testing::TestWithParam<double> {};
INSTANTIATE_TEST_SUITE_P(Earths, PlanetWaterSizes, ::testing::Values(0.1, 1.0, 10.0));

// Pools make a river 1.13 times as wide as its flow alone, and the banks of its bends a little wider than that.
TEST_P(PlanetWaterSizes, ARiverIsAsWideAtEveryLatitude) {
	constexpr float	  kFlow = 400.0F;
	const double	  radius = GetParam() * kEarthMeters;
	const auto		  world = makeCrossings(radius, kFlow);
	const PlanetWater planet(world);
	const double	  width = PlanetWater::widthMeters(kFlow);
	EXPECT_NEAR(width, 22.0, 0.01);

	const std::vector<std::pair<const char*, glm::dvec3>> spots = {
		{"0", spotOnRiver(*world, 0.0, 12.0, 48.0)},
		{"45", spotOnRiver(*world, 45.0, 12.0, 48.0)},
		{"60", spotOnRiver(*world, 60.0, 12.0, 48.0)},
		{"80", spotOnRiver(*world, 78.0, 80.0, 120.0)},
		{"51 km from the pole", spotNearThePole(*world)},
		{"longitude 180", spotOnRiver(*world, 20.0, 176.0, 181.0)},
		{"the pole", middleOf(*world, world->grid->northPole())},
	};
	for (const auto& [name, spot] : spots) {
		SCOPED_TRACE(name);
		const Measured measured = measureRiver(planet, spot, 5'000.0);
		ASSERT_GT(measured.cuts, 9'000U);
		EXPECT_NEAR(measured.sum / static_cast<double>(measured.cuts) / width, 1.17, 0.05);
		// It winds, by no more than it does anywhere.
		EXPECT_GT(measured.length, measured.along);
		EXPECT_LT(measured.length, measured.along * 1.5);
		EXPECT_GT(measured.widest, 1.8 * measured.narrowest); // riffles and pools
		EXPECT_GT(measured.fineWander / static_cast<double>(measured.cuts) / width, 0.005);
		EXPECT_GT(measured.wideWander / static_cast<double>(measured.cuts) / width, 0.047);
		RecordProperty(name, std::to_string(measured.sum / static_cast<double>(measured.cuts)));
	}
}

TEST_P(PlanetWaterSizes, PondsAreAsLargeAndAsManyAtEveryLatitude) {
	constexpr double  kReach = 10'000.0;
	const double	  radius = GetParam() * kEarthMeters;
	const PlanetWater planet(makeGrassland(radius, 16));
	const double	  polar = 90.0 - 51'000.0 / radius * 180.0 / std::numbers::pi;
	// By today's chances in grassland with 900 mm of rain: of rain's own, or else of a spring's.
	constexpr double kOfRain = 0.4 * 0.42 * (0.35 + 0.65 * 0.5);
	const double	 expected = std::numbers::pi * kReach * kReach / (380.0 * 380.0) * (kOfRain + (1.0 - kOfRain) * 0.1);
	double			 total = 0.0;
	for (const auto& [latitude, longitude] :
		 {std::pair(0.0, 0.0),
		  std::pair(45.0, 180.0),
		  std::pair(-60.0, 20.0),
		  std::pair(80.0, -90.0),
		  std::pair(polar, 33.0),
		  std::pair(-90.0, 0.0)}) {
		SCOPED_TRACE(latitude);
		const glm::dvec3 middle = toward(latitude, longitude);
		const WaterNear	 water = planet.around({.middle = middle, .reachMeters = kReach});
		ASSERT_EQ(water.ponds.size(), water.deep.size());
		std::set<Place> middles;
		int				inside = 0;
		for (std::size_t i = 0; i < water.ponds.size(); ++i) {
			const Pond& pond = water.ponds[i];
			middles.insert(pond.middle);
			inside += groundDistanceMeters(planet.planet(), placeToward(planet.planet(), middle), pond.middle) <= kReach ? 1 : 0;
			if (i % 4 != 0) {
				continue;
			}
			EXPECT_EQ(planet.around({.middle = unitToward(pond.middle), .reachMeters = 1.0}).ponds.size(), 1U) << "not there by itself";
			const Frame	 frame(planet.planet(), pond.middle);
			const auto	 loop = flat(frame, water.deep[i].loops.front());
			const double area = ::areaOf(loop);
			ASSERT_TRUE(isSimple(loop));
			const double measured = std::sqrt(area / std::numbers::pi);
			EXPECT_NEAR(measured / static_cast<double>(pond.radiusMeters), 1.03, 0.04);
			for (const Place& place : water.deep[i].loops.front()) {
				const double rim = groundDistanceMeters(planet.planet(), pond.middle, place);
				ASSERT_GT(rim, 0.6 * static_cast<double>(pond.radiusMeters));
				ASSERT_LT(rim, 1.4 * static_cast<double>(pond.radiusMeters));
			}
		}
		EXPECT_EQ(middles.size(), water.ponds.size()) << "one there twice";
		EXPECT_NEAR(inside / expected, 1.0, 0.12);
		total += inside / expected;
	}
	EXPECT_NEAR(total / 6.0, 1.0, 0.06);
}

TEST(PlanetWater, PondsAreAsManyAsTheBiomeHas) {
	constexpr double  kReach = 12'000.0;
	const auto		  world = makeGrassland(kEarthMeters, 4);
	const PlanetWater planet(world);
	const double	  cells = std::numbers::pi * kReach * kReach / (380.0 * 380.0);
	for (const auto& [biome, likelihood, springs] :
		 {std::tuple(Biome::TemperateDeciduousForest, 0.50, 0.1),
		  std::tuple(Biome::TropicalRainforest, 0.70, 0.0),
		  std::tuple(Biome::HotDesert, 0.02, 0.1)}) {
		std::ranges::fill(world->data.biome, static_cast<std::uint8_t>(biome));
		const double ofRain = likelihood * 0.42 * (0.35 + 0.65 * 0.5);
		const auto	 ponds = planet.around({.middle = toward(30.0, 30.0), .reachMeters = kReach}).ponds.size();
		EXPECT_NEAR(static_cast<double>(ponds) / (cells * (ofRain + (1.0 - ofRain) * springs)), 1.0, 0.12) << biomeToString(biome);
	}
}

// However it is asked, from whichever side, and by whichever object.
TEST_P(PlanetWaterSizes, TheSameWaterFromEverywhere) {
	const auto		  world = makeDrained(GetParam() * kEarthMeters, 40);
	const PlanetWater planet(world);
	const PlanetWater other(world);
	int				  compared = 0;
	for (TileId tile = 0; tile < world->grid->tileCount(); tile += 211) {
		if (!isRiver(*world, tile)) {
			continue;
		}
		const Place middle = placeToward(planet.planet(), middleOf(*world, tile));
		const Frame frame(planet.planet(), middle);
		const auto	here = loopsOf(planet.around({.middle = unitToward(middle), .reachMeters = 500.0}));
		for (const glm::dvec2& step : {glm::dvec2(700.0, 100.0), glm::dvec2(-300.0, 650.0), glm::dvec2(-100.0, -800.0)}) {
			const Place aside = frame.toPlace(step);
			const auto	there = loopsOf(other.around({.middle = unitToward(aside), .reachMeters = 500.0}));
			for (const auto& entry : here) {
				if (touches(planet.planet(), entry.second, aside, 500.0)) {
					ASSERT_TRUE(there.contains(entry));
					++compared;
				}
			}
			for (const auto& entry : there) {
				if (touches(planet.planet(), entry.second, middle, 500.0)) {
					ASSERT_TRUE(here.contains(entry));
				}
			}
		}
	}
	EXPECT_GT(compared, 200);
}

// None is folded, on small tiles with their sharp turns and wide rivers, and on large ones.
TEST(PlanetWater, PatchesAreSimpleAndCounterClockwise) {
	for (const auto& world : {makeSmallTiles(), makeDrained(kEarthMeters, 24), makeWideOnTinyTiles()}) {
		const PlanetWater planet(world);
		int				  patches = 0;
		int				  folded = 0;
		for (TileId tile = 0; tile < world->grid->tileCount(); tile += 97) {
			if (!isRiver(*world, tile)) {
				continue;
			}
			const WaterNear water = planet.around({.middle = middleOf(*world, tile), .reachMeters = 300.0});
			for (const GroundPatch* patch : allPatches(water)) {
				const Loop& loop = patch->loops.front();
				const auto	corners = flat(Frame(planet.planet(), loop.front()), loop);
				folded += ::areaOf(corners) > 0.0 && isSimple(corners) ? 0 : 1;
				++patches;
			}
		}
		EXPECT_EQ(folded, 0) << "of " << patches;
		EXPECT_GT(patches, 400);
	}
}

// A river goes on through a tile's middle by one cut that both stretches have, and in one direction.
TEST(PlanetWater, ARiverRunsOnThroughATile) {
	const auto		  world = makeCrossings(kEarthMeters, 60.0F);
	const PlanetWater planet(world);
	int				  joints = 0;
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		if (!isRiver(*world, tile) || arrivalsAt(*world, tile) != 1 || !isRiver(*world, downstreamOf(*world, tile)) ||
			tile == world->grid->northPole() || tile == world->grid->southPole()) {
			continue;
		}
		const Place					  middle = placeToward(planet.planet(), middleOf(*world, tile));
		const Frame					  frame(planet.planet(), middle);
		const WaterNear				  water = planet.riversAround({.middle = unitToward(middle), .reachMeters = 60.0});
		std::vector<const RiverLine*> before;
		std::vector<const RiverLine*> after;
		for (const RiverLine& line : water.rivers) {
			if (line.kind != RiverKind::River) {
				continue;
			}
			if (line.points.back().place == middle) {
				before.push_back(&line);
			}
			if (line.points.front().place == middle) {
				after.push_back(&line);
			}
		}
		ASSERT_EQ(before.size(), 1U);
		ASSERT_EQ(after.size(), 1U);
		const glm::dvec2 in = -frame.toMeters(before.front()->points.end()[-2].place);
		const glm::dvec2 on = frame.toMeters(after.front()->points[1].place);
		EXPECT_GT(glm::dot(glm::normalize(in), glm::normalize(on)), 0.995);

		std::set<std::pair<Place, Place>> links;
		for (const GroundPatch* patch : allPatches(water)) {
			const Loop& loop = patch->loops.front();
			for (std::size_t i = 0; i < loop.size(); ++i) {
				links.emplace(loop[i], loop[(i + 1) % loop.size()]);
			}
		}
		int cuts = 0;
		for (const auto& [from, to] : links) {
			const glm::dvec2 a = frame.toMeters(from);
			const glm::dvec2 b = frame.toMeters(to);
			const bool		 isWide = glm::distance(a, b) > 5.0; // not a stream's
			const bool		 isThrough = isWide && std::abs(cross(b - a, a)) < 0.01 * glm::distance(a, b) && glm::length(a + b) < 6.0;
			cuts += isThrough && links.contains({to, from}) ? 1 : 0;
		}
		EXPECT_EQ(cuts, 2);
		++joints;
	}
	EXPECT_GT(joints, 20);
}

// The rock is there. Rivers of the least and the most width, by every way they can come to a pole's tile and leave it.
// Also on tiles of 375 m, the smallest a player can ask for. There the widest rivers on all five sides would be too much.
TEST(PlanetWater, RiversGoPastAPole) {
	for (const double radius : {14'900.0, 0.1 * kEarthMeters}) {
		SCOPED_TRACE(radius);
		const auto		  world = makeGrassland(radius, 48);
		const PlanetWater planet(world);
		for (const TileId pole : {world->grid->northPole(), world->grid->southPole()}) {
			expectRiversPastPole(*world, planet, pole, radius < 20'000.0 ? 30 : 32);
		}
	}
}

TEST(PlanetWater, ARiverBeginsAtTwoSprings) {
	const auto world = makeCrossings(kEarthMeters, 4.0F); // too narrow for other streams
	TileId	   source = kInvalidTile;
	for (TileId tile = 0; tile < world->grid->tileCount() && source == kInvalidTile; ++tile) {
		source = isRiver(*world, tile) && arrivalsAt(*world, tile) == 0 ? tile : kInvalidTile;
	}
	const TileId next = downstreamOf(*world, source);
	world->data.elevation[source] = 900.0F;
	const PlanetWater planet(world);
	const Place		  middle = placeToward(planet.planet(), middleOf(*world, source));
	const Frame		  frame(planet.planet(), middle);
	const WaterNear	  water = planet.riversAround({.middle = unitToward(middle), .reachMeters = 100.0});
	const glm::dvec2  ahead = glm::normalize(frame.toMeters(placeToward(planet.planet(), middleOf(*world, next))));
	const double	  slope = 400.0 / groundDistanceMeters(planet.planet(), middle, placeToward(planet.planet(), middleOf(*world, next)));
	int				  streams = 0;
	for (const RiverLine& line : water.rivers) {
		EXPECT_NEAR(static_cast<double>(line.points.back().slope), slope, 0.01 * slope);
		if (line.kind == RiverKind::Stream) {
			const glm::dvec2 mouth = frame.toMeters(line.points.back().place);
			EXPECT_LT(glm::length(mouth), 3.0);
			EXPECT_LT(glm::dot(frame.toMeters(line.points.front().place) - mouth, ahead), 0.0);
			++streams;
		}
	}
	EXPECT_EQ(water.rivers.size(), 3U);
	EXPECT_EQ(streams, 2);
}

// By the last of each that isn't under the sea. Riffles and pools make up a tenth or two of it.
TEST(PlanetWater, ARiverWidensAtItsMouth) {
	const auto		  world = makeSmallTiles();
	const PlanetWater planet(world);
	double			  wider = 0.0;
	int				  mouths = 0;
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		const TileId next = isRiver(*world, tile) ? downstreamOf(*world, tile) : kInvalidTile;
		if (next == kInvalidTile || (world->data.flags[next] & kFlagOcean) == 0) {
			continue;
		}
		const WaterNear water =
			planet.riversAround({.middle = glm::normalize(middleOf(*world, tile) + middleOf(*world, next)), .reachMeters = 400.0});
		for (const RiverLine& line : water.rivers) {
			if (line.kind == RiverKind::River && line.points.size() > 200) {
				const auto& last = line.points.back();
				wider += 2.0 * static_cast<double>(last.halfWidthMeters) / PlanetWater::widthMeters(world->data.flowAccum[tile]);
				++mouths;
			}
		}
	}
	EXPECT_GT(mouths, 10);
	EXPECT_GT(wider / mouths, 1.7);
}

// At its spring, what a wide ask has there is there. On tiles that a stream goes right across, and on others where its mouth
// is far along the river.
TEST(PlanetWater, AStreamIsThereFarFromItsRiver) {
	for (const auto& [world, reach] : {std::pair(makeDrained(10'000.0, 32), 6'000.0), std::pair(makeSmallTiles(), 10'000.0)}) {
		const PlanetWater planet(world);
		const Place		  middle = placeToward(planet.planet(), toward(0.0, 0.0));
		const WaterNear	  wide = planet.riversAround({.middle = unitToward(middle), .reachMeters = reach});
		int				  streams = 0;
		for (const RiverLine& line : wide.rivers) {
			const Place& spring = line.points.front().place;
			if (line.kind != RiverKind::Stream || line.points.size() < 600 ||
				groundDistanceMeters(planet.planet(), middle, spring) > 0.8 * reach) {
				continue;
			}
			const WaterNear small = planet.riversAround({.middle = unitToward(spring), .reachMeters = 5.0});
			EXPECT_TRUE(std::ranges::any_of(small.rivers, [&](const RiverLine& other) { return other.points.front().place == spring; }));
			++streams;
		}
		EXPECT_GT(streams, 3);
	}
}

// A river that ends on dry land, at each length its last course may have: rounding once put its end past itself.
TEST(PlanetWater, ARiverMayEndOnLand) {
	const auto world = makeGrassland(0.1 * kEarthMeters, 48);
	int		   ends = 0;
	for (TileId tile = 0; tile < world->grid->tileCount(); tile += 101) {
		world->data.flags[tile] |= kFlagRiver;
		world->data.downhill[tile] = 0;
		world->data.flowAccum[tile] = 60.0F;
	}
	const PlanetWater planet(world);
	for (TileId tile = 0; tile < world->grid->tileCount(); tile += 101) {
		const TileId next = downstreamOf(*world, tile);
		if (isRiver(*world, next) || next == world->grid->northPole() || next == world->grid->southPole()) {
			continue;
		}
		const Place		end = placeToward(planet.planet(), middleOf(*world, next));
		const WaterNear water = planet.riversAround({.middle = middleOf(*world, next), .reachMeters = 50.0});
		const auto		river = std::ranges::find(water.rivers, RiverKind::River, &RiverLine::kind);
		ASSERT_NE(river, water.rivers.end());
		const RiverPoint& last = river->points.back();
		EXPECT_LT(groundDistanceMeters(planet.planet(), last.place, end), 0.01);
		EXPECT_LT(last.halfWidthMeters, 0.01F);
		++ends;
	}
	EXPECT_GT(ends, 200);
}

TEST(PlanetWater, StreamsTooNarrowToStopAWalkerAreToldApart) {
	const auto		  world = makeSmallTiles();
	const PlanetWater planet(world);
	const WaterNear	  water = planet.riversAround({.middle = toward(10.0, 10.0), .reachMeters = 6'000.0});
	ASSERT_FALSE(water.deep.empty());
	ASSERT_FALSE(water.waded.empty());
	for (const GroundPatch& patch : water.waded) {
		const Loop& loop = patch.loops.front();
		for (std::size_t i = 0; i < loop.size() / 2; ++i) {
			// What a bend and the banks add is no deeper.
			ASSERT_LT(groundDistanceMeters(planet.planet(), loop[i], loop[loop.size() - 1 - i]), 1.75 * kWadedWidthMeters);
		}
	}
	for (const RiverLine& line : water.rivers) {
		for (std::size_t i = 0; i < line.points.size(); ++i) {
			ASSERT_GE(line.points[i].slope, 0.0F);
			ASSERT_TRUE(i == 0 || line.points[i].alongMeters > line.points[i - 1].alongMeters);
		}
	}
	const auto isStream = [](const RiverLine& line) {
		return line.kind == RiverKind::Stream;
	};
	EXPECT_TRUE(std::ranges::any_of(water.rivers, isStream));
	EXPECT_FALSE(std::ranges::all_of(water.rivers, isStream));
}

TEST(PlanetWater, NeedsAPlanetWithRivers) {
	const auto world = makeGrassland(kEarthMeters, 4);
	world->validFields &= ~static_cast<std::uint32_t>(WorldField::FlowAccum);
	EXPECT_THROW(PlanetWater{world}, std::invalid_argument);
}
