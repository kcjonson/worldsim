#include "ChunkGround.h"
#include "GroundAnswers.h"
#include "GroundRules.h"
#include "GroundSamples.test.h"
#include "GroundTestWorld.h"
#include "WaterDepth.h"

#include "world/coordinates/WorldPointTestSupport.h"
#include "world/generation/BiomeDispatcher.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <random>
#include <set>
#include <tuple>

using geometry::globe::Frame;
using geometry::globe::GroundPatch;
using geometry::globe::Place;
using geometry::globe::Planet;
using namespace world::globe;

namespace {

	constexpr std::size_t kGrounds = kGroundSurfaces.size();

	// Where lines come to the border or meet: each place where a chunk's lines don't just go on, with what lies either side,
	// and whether the line comes in or goes out there.
	using LineEnd = std::tuple<Place, bool, int, int>;

	std::vector<LineEnd> looseEnds(const std::vector<LineEnd>& ends) {
		std::map<Place, int> count;
		for (const LineEnd& end : ends) {
			++count[std::get<0>(end)];
		}
		std::vector<LineEnd> out;
		std::ranges::copy_if(ends, std::back_inserter(out), [&](const LineEnd& end) { return count[std::get<0>(end)] == 1; });
		return out;
	}

	std::vector<LineEnd> groundLineEnds(const ChunkGround& ground) {
		std::vector<LineEnd> ends;
		for (const GroundEdges::Run& run : ground.edges.runs) {
			Place last = run.start;
			ground.edges.eachPlace(run, [&](const Place& place) { last = place; });
			if (last != run.start) {
				ends.emplace_back(run.start, false, run.left, run.right);
				ends.emplace_back(last, true, run.left, run.right);
			}
		}
		return looseEnds(ends);
	}

	std::vector<LineEnd> shoreEnds(const ChunkGround& ground) {
		std::vector<LineEnd> ends;
		for (const geometry::globe::ShoreLink& shore : ground.water.shores) {
			ends.emplace_back(shore.from, false, 0, 0);
			ends.emplace_back(shore.to, true, 0, 0);
		}
		return looseEnds(ends);
	}

	// Metres from a place to the nearest part of some lines, in a frame.
	double distanceTo(const std::vector<std::pair<glm::dvec2, glm::dvec2>>& lines, const glm::dvec2& at) {
		double nearest = 1.0e9;
		for (const auto& [from, to] : lines) {
			const glm::dvec2 along = to - from;
			const double	 share = std::clamp(glm::dot(at - from, along) / glm::dot(along, along), 0.0, 1.0);
			nearest = std::min(nearest, glm::length(at - from - along * share));
		}
		return nearest;
	}

	// The part of the first chunk's border that the second has too.
	std::vector<std::pair<glm::dvec2, glm::dvec2>>
	sharedBorder(const GroundChunks& chunks, const Frame& frame, ChunkName one, ChunkName other) {
		const std::vector<MeshPoint>				   border = chunks.border(one);
		const std::vector<MeshPoint>				   others = chunks.border(other);
		const std::set<MeshPoint>					   theirs(others.begin(), others.end());
		std::vector<std::pair<glm::dvec2, glm::dvec2>> out;
		for (std::size_t i = 0; i < border.size(); ++i) {
			const MeshPoint& next = border[(i + 1) % border.size()];
			if (theirs.contains(border[i]) && theirs.contains(next)) {
				out.emplace_back(frame.toMeters(chunks.mesh().place(border[i])), frame.toMeters(chunks.mesh().place(next)));
			}
		}
		return out;
	}

	world::Biome biomeOf(const ChunkGround& ground, const MeshPoint& point) {
		return ground.biomes.at(point);
	}

	// All that is kept of a chunk's ground.
	std::size_t bytesOf(const GroundChunks& chunks, const ChunkGround& ground) {
		return ground.bytes() + GroundAnswers(chunks, ground, world::defaultSurfaceFieldParams(1)).bytes();
	}

	class ChunkGroundTests : public ::testing::TestWithParam<std::int64_t> {
	  protected:
		Planet						  planet{GetParam()};
		GroundChunks				  chunks{planet};
		worldgen::globe::PlanetBiomes biomes{test_support::makePatchwork(planet)};

		ChunkGround make(ChunkName name, std::span<const GroundPatch> water) const {
			return makeChunkGround({.chunks = chunks, .planet = biomes, .water = water, .name = name});
		}
	};

} // namespace

INSTANTIATE_TEST_SUITE_P(
	Planets,
	ChunkGroundTests,
	::testing::Values(
		geometry::globe::testing::kEarthRadiusMillimeters / 10,
		geometry::globe::testing::kEarthRadiusMillimeters,
		geometry::globe::kLargestPlanetRadiusMillimeters
	)
);

// Each made on its own, with a river over the corner they share. At every point both have, the amounts are the same bytes,
// and every line that reaches the common border goes on from the same place on the other side, between the same grounds.
TEST_P(ChunkGroundTests, NeighboursHaveTheSameBorder) {
	std::size_t crossings = 0;
	std::size_t shoreCrossings = 0;
	std::size_t turn = 0;
	for (const ChunkName sample : world::globe::testing::chunkSamples(chunks)) {
		const ChunkName name = test_support::nextShoreChunk(chunks, biomes, sample);
		const Frame		frame = chunks.frame(name);
		// By turns one north, south, east, and west, of those with more than a corner in common.
		std::vector<ChunkName> neighbours = chunks.neighbours(name);
		std::erase_if(neighbours, [&](ChunkName near) { return sharedBorder(chunks, frame, name, near).size() < 100; });
		const ChunkName other = neighbours[turn++ % neighbours.size()];
		SCOPED_TRACE(
			::testing::Message() << "band " << name.band << " number " << name.number << " with " << other.band << " " << other.number
		);

		const auto	border = sharedBorder(chunks, frame, name, other);
		const Place corner = frame.toPlace(border.empty() ? glm::dvec2(0.0) : border.front().first);
		const auto	river = test_support::makeRiver({.planet = planet, .middle = corner});

		const ChunkGround mine = make(name, river);
		const ChunkGround theirs = make(other, river);
		EXPECT_LE(std::max(bytesOf(chunks, mine), bytesOf(chunks, theirs)), 3'300'000U);
		EXPECT_LE(std::max(mine.noiseSamples, theirs.noiseSamples), 1'430'000);

		std::size_t shared = 0;
		for (const MeshPoint& point : chunks.border(name)) {
			if (theirs.points.has(point)) {
				++shared;
				ASSERT_EQ(biomeOf(mine, point), biomeOf(theirs, point)) << "row " << point.row << " index " << point.index;
				for (std::size_t ground = 0; ground < kGrounds; ++ground) {
					ASSERT_EQ(
						mine.amounts[mine.points.number(point) * kGrounds + ground],
						theirs.amounts[theirs.points.number(point) * kGrounds + ground]
					) << "row "
					  << point.row << " index " << point.index << " ground " << ground;
				}
			}
		}
		EXPECT_GE(shared, 1U);

		// A curve crosses a border near the mesh edge it was found on, not to the millimetre. Shores are cut on it.
		const auto goesOn = [&](const std::vector<LineEnd>& ends, const std::vector<LineEnd>& others, double near) {
			const std::set<LineEnd> there(others.begin(), others.end());
			std::size_t				count = 0;
			for (const auto& [place, comesIn, left, right] : ends) {
				if (!border.empty() && distanceTo(border, frame.toMeters(place)) < near) {
					// By a corner of the chunk it can be a third one's.
					const bool byCorner = glm::length(frame.toMeters(place) - border.front().first) < 2.0 ||
										  glm::length(frame.toMeters(place) - border.back().second) < 2.0;
					if (!byCorner) {
						EXPECT_TRUE(there.contains({place, !comesIn, left, right})) << place.x << " " << place.y << " " << place.z;
						++count;
					}
				}
			}
			return count;
		};
		crossings += goesOn(groundLineEnds(mine), groundLineEnds(theirs), 0.2);
		crossings += goesOn(groundLineEnds(theirs), groundLineEnds(mine), 0.2);
		shoreCrossings += goesOn(shoreEnds(mine), shoreEnds(theirs), 0.002);
		shoreCrossings += goesOn(shoreEnds(theirs), shoreEnds(mine), 0.002);
	}
	EXPECT_GE(crossings, 40U);
	EXPECT_GE(shoreCrossings, 8U);
}

// A window that has a whole row by a pole can have it begin anywhere in it, and what is kept of it run round its end.
TEST(PointBiomesTests, KeptRunsGoRoundTheEndOfAWholeRow) {
	const MeshWindow		  window(0, {{.first = 0, .count = 10, .points = 10}, {.first = 0, .count = 10, .points = 10}});
	const MeshWindow		  kept(0, {{.first = 7, .count = 6, .points = 10}, {.first = 0, .count = 10, .points = 10}});
	std::vector<world::Biome> biomes;
	for (int i = 0; i < 20; ++i) {
		biomes.push_back(static_cast<world::Biome>(i));
	}
	const PointBiomes points(window, kept, biomes);
	for (const std::int64_t index : {7, 8, 9, 0, 1, 2}) {
		EXPECT_EQ(points.at({.row = 0, .index = index}), biomes[static_cast<std::size_t>(index)]) << index;
	}
}

// Small tiles, a biome for each, and three rivers side by side, on a shore.
TEST(ChunkGroundBytes, AFullChunkFits) {
	const Planet						planet{geometry::globe::testing::kEarthRadiusMillimeters / 10};
	const GroundChunks					chunks{planet};
	const worldgen::globe::PlanetBiomes biomes{test_support::makePatchwork(planet)};
	const ChunkName						name{.band = 1147, .number = 113};
	const Frame							frame = chunks.frame(name);
	std::vector<GroundPatch>			water;
	for (int i = 0; i < 3; ++i) {
		const auto river =
			test_support::makeRiver({.planet = planet, .middle = frame.toPlace(glm::dvec2(0.0, 90.0 * (i - 1))), .heading = 0.1 * i});
		water.insert(water.end(), river.begin(), river.end());
	}
	const ChunkGround ground = makeChunkGround({.chunks = chunks, .planet = biomes, .water = water, .name = name});
	EXPECT_GT(ground.water.shores.size(), 3'000U);
	EXPECT_LE(bytesOf(chunks, ground), 3'300'000U);
}

// The slope is worked out for a block of a row at a time, of which the values it goes by may not all be there yet.
TEST(ChunkGroundSlopes, AreOnlyWorkedOutFromWhatIsReady) {
	for (const auto& [radius, one, other] :
		 {std::tuple(4'650'000, ChunkName{.band = -11, .number = 11}, ChunkName{.band = -11, .number = 12}),
		  std::tuple(40'000'000, ChunkName{.band = -28, .number = 407}, ChunkName{.band = -28, .number = 408})}) {
		SCOPED_TRACE(radius);
		const Planet						planet{radius};
		const GroundChunks					chunks{planet};
		const worldgen::globe::PlanetBiomes biomes{test_support::makePatchwork(planet)};
		const ChunkGround					mine = makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = one});
		const ChunkGround					theirs = makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = other});
		std::size_t							shared = 0;
		for (const MeshPoint& point : chunks.border(one)) {
			if (theirs.points.has(point)) {
				++shared;
				const auto* amounts = &mine.amounts[mine.points.number(point) * kGrounds];
				ASSERT_TRUE(std::equal(amounts, amounts + kGrounds, &theirs.amounts[theirs.points.number(point) * kGrounds]))
					<< "row " << point.row << " index " << point.index;
			}
		}
		EXPECT_GE(shared, 100U);
	}
}

// More water than it needs, in another order, changes nothing. At a pole, where a wedge is reached from all sides.
TEST_P(ChunkGroundTests, OnlyWaterNearAChunkMatters) {
	const ChunkName			 name{.band = chunks.firstBand(), .number = 1};
	const Frame				 frame = chunks.frame(name);
	std::vector<GroundPatch> all = test_support::makeRiver({.planet = planet, .middle = frame.origin(), .lengthMeters = 3000.0});
	std::vector<GroundPatch> near;
	const MeshWindow		 reach = chunks.window(name, static_cast<std::int64_t>(kChunkWaterMeters));
	for (const GroundPatch& patch : all) {
		if (std::ranges::any_of(patch.loops.front(), [&](const Place& place) {
				const std::int64_t row = chunks.mesh().rowUnder(place);
				const double	   turn = roughSpot(chunks.mesh().rows().radiusMeters(), glm::dvec3(directionOf(place))).turn;
				return reach.has(
					{.row = row, .index = static_cast<std::int64_t>(turn * static_cast<double>(chunks.mesh().rows().pointsIn(row)))}
				);
			})) {
			near.push_back(patch);
		}
	}
	EXPECT_LT(near.size(), all.size());
	std::ranges::reverse(all);
	const ChunkGround one = make(name, near);
	const ChunkGround other = make(name, all);
	EXPECT_FALSE(one.water.shores.empty());
	EXPECT_EQ(one.amounts, other.amounts);
	EXPECT_EQ(one.edges, other.edges);
	EXPECT_EQ(one.water.shores, other.water.shores);
	EXPECT_EQ(one.water.coveredBorder, other.water.coveredBorder);
	EXPECT_EQ(one.bytes(), other.bytes());
}

// Rivers and a pond all over the planet, the far side of it included.
TEST_P(ChunkGroundTests, WaterRightRoundThePlanetChangesNothing) {
	std::vector<GroundPatch>						   far;
	constexpr std::array<std::pair<double, double>, 5> kPlaces = {{{50.0, 20.0}, {-50.0, -160.0}, {0.0, 110.0}, {-89.0, 0.0}, {10.0, -70.0}}
	};
	for (const auto& [latitude, longitude] : kPlaces) {
		const auto river = test_support::makeRiver({.planet = planet, .middle = placeAtLatitudeLongitude(planet, latitude, longitude)});
		far.insert(far.end(), river.begin(), river.end());
	}
	const Frame pond(planet, placeAtLatitudeLongitude(planet, 30.0, 30.0));
	far.push_back(
		{.loops = {{pond.toPlace(glm::dvec2(0.0, 0.0)), pond.toPlace(glm::dvec2(0.0, -40.0)), pond.toPlace(glm::dvec2(-40.0, 0.0))}}}
	);

	for (const double longitude : {-160.0, 20.0}) {
		SCOPED_TRACE(longitude);
		const ChunkName name = chunks.chunkAt(placeAtLatitudeLongitude(planet, -48.0, longitude));
		const auto		river = test_support::makeRiver({.planet = planet, .middle = chunks.frame(name).origin()});
		auto			all = far;
		all.insert(all.end(), river.begin(), river.end());
		const ChunkGround dry = make(name, {});
		const ChunkGround sameDry = make(name, far);
		EXPECT_EQ(dry.amounts, sameDry.amounts);
		EXPECT_EQ(dry.water.shores, sameDry.water.shores);
		const ChunkGround wet = make(name, river);
		const ChunkGround sameWet = make(name, all);
		EXPECT_FALSE(wet.water.shores.empty());
		EXPECT_EQ(wet.amounts, sameWet.amounts);
		EXPECT_EQ(wet.edges, sameWet.edges);
		EXPECT_EQ(wet.water.shores, sameWet.water.shores);
		EXPECT_EQ(wet.water.coveredBorder, sameWet.water.coveredBorder);
	}
}

// The ground doesn't change faster over longitude 180, a band's edge, or a pole than anywhere else.
TEST_P(ChunkGroundTests, NothingShowsWhereRowsAndLapsBegin) {
	const auto stepsOf = [&](ChunkName name, const auto& isSpecial) {
		const ChunkGround ground = make(name, {});
		double			  special = 0.0;
		double			  ordinary = 0.0;
		std::int64_t	  specials = 0;
		std::int64_t	  ordinaries = 0;
		for (std::int64_t row = ground.points.firstRow(); row < ground.points.lastRow(); ++row) {
			const MeshWindow::Run& south = ground.points.run(row);
			const MeshWindow::Run& north = ground.points.run(row + 1);
			const auto			   compare = [&](const MeshPoint& a, const MeshPoint& b) {
				double change = 0.0;
				for (std::size_t kind = 0; kind < kGrounds; ++kind) {
					change += std::abs(
						ground.amounts[ground.points.number(a) * kGrounds + kind] -
						ground.amounts[ground.points.number(b) * kGrounds + kind]
					);
				}
				(isSpecial(a, b) ? special : ordinary) += change;
				++(isSpecial(a, b) ? specials : ordinaries);
			};
			GroundMesh::eachTriangle(
				{.row = row,
				 .southPoints = south.points,
				 .northPoints = north.points,
				 .southFrom = south.first,
				 .southTo = south.first + south.count - 1,
				 .northFrom = north.first,
				 .northTo = north.first + north.count - 1},
				[&](const MeshPoint& a, const MeshPoint& b, const MeshPoint& c, bool) {
					compare(a, b);
					compare(b, c);
				}
			);
		}
		EXPECT_GE(specials, 6);
		return special / static_cast<double>(specials) / (ordinary / static_cast<double>(ordinaries));
	};
	// Both sides of the band's southern edge, near 60 degrees, on ordinary dry ground.
	worldgen::globe::PlanetBiomes grass(test_support::makeUniform(planet, worldgen::Biome::TemperateGrassland));
	std::swap(biomes, grass);
	const std::int32_t band = chunks.lastBand() * 2 / 3;
	EXPECT_LT(
		stepsOf(
			{.band = band, .number = 5},
			[&](const MeshPoint& a, const MeshPoint& b) { return std::min(a.row, b.row) == chunks.firstRow(band); }
		),
		1.4
	);

	// The lap's half, in whichever chunk it falls, and longitude 0 beside its side.
	const std::int32_t count = chunks.chunksIn(band);
	const auto		   isBeside = [&](std::int64_t part, std::int64_t whole) {
		return [this, part, whole](const MeshPoint& a, const MeshPoint& b) {
			const std::int64_t middle = Meridian{.part = part, .whole = whole}.nearestPoint(chunks.mesh().rows().pointsIn(a.row));
			return a.row == b.row && std::abs(a.index - middle) <= 1;
		};
	};
	EXPECT_LT(stepsOf({.band = band, .number = count / 2}, isBeside(1, 2)), 1.4);
	EXPECT_LT(stepsOf({.band = band, .number = 0}, isBeside(0, 1)), 1.4);
	EXPECT_LT(stepsOf({.band = band, .number = count - 1}, isBeside(1, 1)), 1.4);

	// Within ten metres of the pole.
	EXPECT_LT(
		stepsOf(
			{.band = chunks.lastBand(), .number = 0},
			[&](const MeshPoint& a, const MeshPoint& b) { return std::min(a.row, b.row) > chunks.mesh().rows().northPole() - 10; }
		),
		2.0
	);
	std::swap(biomes, grass);
}

// Told apart or not, it is the same water, and the deep part is what there is without the rest.
TEST(ChunkGroundWater, WhatCanBeWadedIsToldApart) {
	const Planet						planet{637'100'000};
	const GroundChunks					chunks{planet};
	const worldgen::globe::PlanetBiomes biomes{test_support::makePatchwork(planet)};
	const auto							make = [&](ChunkName name, std::span<const GroundPatch> water) {
		 return makeChunkGround({.chunks = chunks, .planet = biomes, .water = water, .name = name});
	};
	const ChunkName name = test_support::nextShoreChunk(chunks, biomes, world::globe::testing::chunkSamples(chunks).front());
	const Place		middle = chunks.frame(name).origin();
	const auto		river = test_support::makeRiver({.planet = planet, .middle = middle, .lengthMeters = 300.0});
	const auto		stream =
		test_support::makeRiver({.planet = planet, .middle = middle, .lengthMeters = 300.0, .widthMeters = 1.0, .heading = 2.0});
	std::vector<GroundPatch> both = river;
	both.insert(both.end(), stream.begin(), stream.end());

	const ChunkGround apart = makeChunkGround({.chunks = chunks, .planet = biomes, .water = river, .name = name, .wadedWater = stream});
	const ChunkGround together = make(name, both);
	const ChunkGround deep = make(name, river);
	EXPECT_EQ(apart.amounts, together.amounts);
	EXPECT_EQ(apart.water.shores, together.water.shores);
	EXPECT_EQ(apart.deepWater.shores, deep.water.shores);
	EXPECT_EQ(apart.deepWater.coveredBorder, deep.water.coveredBorder);
	EXPECT_FALSE(apart.wadedWater.shores.empty());
	EXPECT_TRUE(deep.wadedWater.shores.empty() && deep.deepWater.shores.empty());
}

// One ground has each point, and as much of it as the nearest other lacks. And an edge has the ground it says on each side.
TEST_P(ChunkGroundTests, EdgesDivideTheGroundsTheySay) {
	const ChunkName	  name = test_support::nextShoreChunk(chunks, biomes, world::globe::testing::chunkSamples(chunks).front());
	const ChunkGround ground = make(name, test_support::makeRiver({.planet = planet, .middle = chunks.frame(name).origin()}));
	const auto		  hereAt = [&](std::size_t number) {
		   const auto* amounts = &ground.amounts[number * kGrounds];
		   return static_cast<int>(std::max_element(amounts, amounts + kGrounds) - amounts);
	};
	for (std::size_t number = 0; number < ground.points.size(); ++number) {
		std::array<std::uint8_t, kGrounds> amounts{};
		std::copy_n(&ground.amounts[number * kGrounds], kGrounds, amounts.begin());
		std::ranges::sort(amounts, std::greater());
		ASSERT_GE(amounts[0], 128);
		ASSERT_EQ(amounts[0] + amounts[1], 255);
	}

	std::int64_t checked = 0;
	std::int64_t right = 0;
	for (const GroundEdges::Run& run : ground.edges.runs) {
		ASSERT_GT(run.left, run.right);
		Place last = run.start;
		ground.edges.eachPlace(run, [&](const Place& place) {
			if (place == last) {
				return;
			}
			const Frame		 frame(planet, last);
			const glm::dvec2 along = frame.toMeters(place);
			const glm::dvec2 leftward = glm::dvec2(along.y, -along.x) / glm::length(along) * 0.8;
			for (const double side : {1.0, -1.0}) {
				const RoughSpot rough =
					roughSpot(chunks.mesh().rows().radiusMeters(), glm::dvec3(directionOf(frame.toPlace(along * 0.5 + leftward * side))));
				const std::int64_t row = std::llround(rough.northMeters);
				const std::int64_t index = std::llround(rough.turn * static_cast<double>(chunks.mesh().rows().pointsIn(row)));
				if (ground.points.has({.row = row, .index = index})) {
					++checked;
					right += hereAt(ground.points.number({.row = row, .index = index})) == (side > 0.0 ? run.left : run.right) ? 1 : 0;
				}
			}
			last = place;
		});
	}
	EXPECT_GT(checked, 10'000);
	EXPECT_GT(static_cast<double>(right) / static_cast<double>(checked), 0.9);
}

// Each edge is thinned without a look at the others, so where they lie closest none may end up across another.
TEST_P(ChunkGroundTests, EdgesNeverCross) {
	const auto countCrossings = [&](const ChunkGround& ground) {
		struct Line {
			Place	   from;
			Place	   to;
			glm::dvec2 start;
			glm::dvec2 end;
		};
		const Frame										 frame = chunks.frame(ground.name);
		std::map<std::pair<int, int>, std::vector<Line>> byCell; // of 3 m, by their middles: no line is much over 2 m
		std::size_t										 lines = 0;
		for (const GroundEdges::Run& run : ground.edges.runs) {
			Place last = run.start;
			ground.edges.eachPlace(run, [&](const Place& place) {
				if (place != last) {
					const Line		 line{last, place, frame.toMeters(last), frame.toMeters(place)};
					const glm::dvec2 cell = glm::floor((line.start + line.end) / 6.0);
					byCell[{static_cast<int>(cell.x), static_cast<int>(cell.y)}].push_back(line);
					++lines;
				}
				last = place;
			});
		}
		EXPECT_GT(lines, 10'000U);

		const auto side = [](const Line& line, const glm::dvec2& at) {
			const glm::dvec2 along = line.end - line.start;
			const glm::dvec2 aside = at - line.start;
			return along.x * aside.y - along.y * aside.x;
		};
		const auto areCrossed = [&](const Line& one, const Line& other) {
			if (one.from == other.from || one.from == other.to || one.to == other.from || one.to == other.to) {
				return false;
			}
			return side(one, other.start) * side(one, other.end) < 0.0 && side(other, one.start) * side(other, one.end) < 0.0;
		};
		std::size_t crossings = 0; // each counted twice
		for (const auto& [cell, here] : byCell) {
			for (int x = cell.first - 1; x <= cell.first + 1; ++x) {
				for (int y = cell.second - 1; y <= cell.second + 1; ++y) {
					const auto near = byCell.find({x, y});
					if (near == byCell.end()) {
						continue;
					}
					for (const Line& one : here) {
						crossings += static_cast<std::size_t>(std::ranges::count_if(near->second, [&](const Line& other) {
							return areCrossed(one, other);
						}));
					}
				}
			}
		}
		return crossings;
	};

	const ChunkName shore = test_support::nextShoreChunk(chunks, biomes, world::globe::testing::chunkSamples(chunks).front());
	EXPECT_EQ(countCrossings(make(shore, {})), 0U);
	// The two with the most edges.
	for (const worldgen::Biome biome : {worldgen::Biome::TemperateGrassland, worldgen::Biome::AlpineTundra}) {
		const worldgen::globe::PlanetBiomes uniform(test_support::makeUniform(planet, biome));
		const ChunkName						name{.band = chunks.lastBand() / 3, .number = 77};
		EXPECT_EQ(countCrossings(makeChunkGround({.chunks = chunks, .planet = uniform, .water = {}, .name = name})), 0U);
	}
}

// Against the river's two banks alone, so none of the cuts between its stretches can show.
TEST_P(ChunkGroundTests, DepthIsFromTheBanksOnly) {
	const ChunkName				   name{.band = chunks.lastBand(), .number = 1};
	const Frame					   frame = chunks.frame(name);
	const std::vector<GroundPatch> river = test_support::makeRiver({.planet = planet, .middle = frame.origin(), .widthMeters = 12.0});
	std::vector<std::pair<glm::dvec2, glm::dvec2>> banks;
	for (const GroundPatch& patch : river) {
		const std::vector<Place>& loop = patch.loops.front();
		for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
			if (i + 1 != loop.size() / 2) {
				banks.emplace_back(frame.toMeters(loop[i]), frame.toMeters(loop[i + 1]));
			}
		}
	}
	const MeshWindow		 window = chunks.window(name, 5);
	const std::vector<float> depth = waterDepth(chunks.mesh(), window, river);
	std::int64_t			 inWater = 0;
	for (std::int64_t row = window.firstRow(); row <= window.lastRow(); row += 5) {
		window.eachIn(row, [&](std::int64_t index, double, std::size_t number) {
			if (index % 5 == 0) {
				const double nearest = distanceTo(banks, frame.toMeters(chunks.mesh().place({.row = row, .index = index})));
				ASSERT_NEAR(std::abs(depth[number]), std::min(nearest, double{kWaterDepthReach}), 0.01) << row << " " << index;
				ASSERT_TRUE(depth[number] < 0.0F || nearest < 6.1) << row << " " << index;
				inWater += depth[number] > 0.0F ? 1 : 0;
			}
		});
	}
	EXPECT_GT(inWater, 100);
}

// The generators' own answers for their own noise, tile by tile, are the list's.
TEST(GroundRulesTests, AreTheGeneratorsRules) {
	const world::generation::PatchNoise noise(world::test::earthSheet(), world::ChunkCoordinate{}, 12345);
	for (int biome = 0; biome < static_cast<int>(world::Biome::Count); ++biome) {
		const GroundRules& rules = groundRulesOf(static_cast<world::Biome>(biome));
		for (std::uint16_t y = 0; y < 512; y += 3) {
			for (std::uint16_t x = 0; x < 512; x += 3) {
				world::Surface expected = world::generation::BiomeDispatcher::generate(
					{.localX = x, .localY = y, .noise = &noise, .biome = static_cast<world::Biome>(biome)}
				);
				expected = expected == world::Surface::Water ? world::Surface::Sand : expected;
				world::Surface surface = rules.otherwise;
				for (const GroundPatchRule& rule : rules.patches()) {
					const float value = noise.at(rule.field, x, y);
					if (rule.above ? value > rule.threshold : value < rule.threshold) {
						surface = rule.surface;
						break;
					}
				}
				ASSERT_EQ(surface, expected) << "biome " << biome << " tile " << x << ", " << y;
			}
		}
	}
}
