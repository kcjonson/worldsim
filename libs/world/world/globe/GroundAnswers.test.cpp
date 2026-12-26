#include "GroundAnswers.h"
#include "GroundSamples.test.h"
#include "GroundTestWorld.h"
#include "ShorePoints.h"

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <random>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

using geometry::globe::Frame;
using geometry::globe::GroundPatch;
using geometry::globe::Place;
using geometry::globe::Planet;
using namespace world::globe;

namespace {

	// Places of a chunk, a third of them within a few metres of its border.
	std::vector<Place> placesIn(const GroundChunks& chunks, ChunkName name, std::size_t count, std::mt19937& random) {
		const Frame								   frame = chunks.frame(name);
		const std::vector<MeshPoint>			   border = chunks.border(name);
		std::uniform_real_distribution<double>	   share(0.0, 1.0);
		std::uniform_real_distribution<double>	   few(-4.0, 4.0);
		std::uniform_int_distribution<std::size_t> any(0, border.size() - 1);
		std::vector<Place>						   out;
		for (std::size_t tries = 0; out.size() < count && tries < 40 * count; ++tries) {
			const glm::dvec2 rim = frame.toMeters(chunks.mesh().place(border[any(random)]));
			const glm::dvec2 flat = tries % 3 == 0 ? rim + glm::dvec2(few(random), few(random)) : rim * std::sqrt(share(random));
			const Place		 place = frame.toPlace(flat);
			if (chunks.chunkAt(place) == name) {
				out.push_back(place);
			}
		}
		return out;
	}

	// Places of a chunk within a few metres of a shore.
	std::vector<Place>
	placesBeside(const std::vector<geometry::globe::ShoreLink>& shores, const GroundChunks& chunks, ChunkName name, std::mt19937& random) {
		const Frame							   frame = chunks.frame(name);
		std::uniform_real_distribution<double> few(-6.0, 6.0);
		std::vector<Place>					   out;
		for (const geometry::globe::ShoreLink& shore : shores) {
			const Place place = frame.toPlace(frame.toMeters(shore.from) + glm::dvec2(few(random), few(random)));
			if (chunks.chunkAt(place) == name) {
				out.push_back(place);
			}
		}
		return out;
	}

	double metersFrom(const std::vector<geometry::globe::ShoreLink>& shores, const Frame& frame, const glm::dvec2& at) {
		double nearest = std::numeric_limits<double>::infinity();
		for (const geometry::globe::ShoreLink& shore : shores) {
			const glm::dvec2 from = frame.toMeters(shore.from);
			const glm::dvec2 along = frame.toMeters(shore.to) - from;
			const double	 part = std::clamp(glm::dot(at - from, along) / glm::dot(along, along), 0.0, 1.0);
			nearest = std::min(nearest, glm::length(at - from - along * part));
		}
		return nearest;
	}

	const world::SurfaceFieldParams kField = world::defaultSurfaceFieldParams();

} // namespace

// The three points weighed give the spot back, and are joined in the mesh, beside a pole and longitude 0 too.
TEST(MeshTriangle, HasTheSpotAskedFor) {
	std::mt19937 random(7);
	for (const Planet& planet : world::globe::testing::planets()) {
		const GroundChunks chunks(planet);
		const GroundMesh&  mesh = chunks.mesh();
		for (const ChunkName name : world::globe::testing::chunkSamples(chunks)) {
			SCOPED_TRACE(::testing::Message() << "band " << name.band << " number " << name.number);
			const Frame frame = chunks.frame(name);
			for (const Place& place : placesIn(chunks, name, 400, random)) {
				const MeshTriangle triangle = meshTriangleAt(mesh, glm::dvec3(directionOf(place)));
				glm::dvec2		   sum(0.0);
				double			   total = 0.0;
				for (std::size_t i = 0; i < 3; ++i) {
					const glm::dvec2 corner = frame.toMeters(mesh.place(triangle.points[i]));
					ASSERT_LT(glm::length(corner - frame.toMeters(place)), 1.8);
					ASSERT_GE(triangle.weights[i], 0.0);
					sum += triangle.weights[i] * corner;
					total += triangle.weights[i];
				}
				ASSERT_NEAR(total, 1.0, 1e-9);
				// Rows are curves, which only shows where one is a few metres round.
				const bool isByPole = std::abs(roughSpot(mesh.rows().radiusMeters(), glm::dvec3(directionOf(place))).northMeters) >
									  mesh.rows().poleMeters() - 30.0;
				ASSERT_LT(glm::length(sum - frame.toMeters(place)), isByPole ? 0.3 : 0.01);
			}
		}
	}
}

// Against the shores themselves, one by one, and the neighbours' own past the border.
TEST(GroundAnswers, WaterIsWhereItsOutlineIs) {
	const Planet						planet{geometry::globe::testing::kEarthRadiusMillimeters};
	const GroundChunks					chunks{planet};
	const worldgen::globe::PlanetBiomes patchwork{test_support::makePatchwork(planet)};
	const worldgen::globe::PlanetBiomes grass{test_support::makeUniform(planet, worldgen::Biome::TemperateGrassland)};
	std::mt19937						random(11);
	std::size_t							wet = 0;
	std::size_t							beside = 0;
	std::size_t							overBorder = 0;
	std::size_t							inSea = 0;
	const auto							samples = world::globe::testing::chunkSamples(chunks);
	const std::pair						shoreCase{&patchwork, test_support::nextShoreChunk(chunks, patchwork, samples[0])};
	for (const auto& [biomesHere, name] : {shoreCase, std::pair{&grass, samples[2]}, std::pair{&grass, samples[5]}}) {
		const worldgen::globe::PlanetBiomes& biomes = *biomesHere;
		SCOPED_TRACE(::testing::Message() << "band " << name.band << " number " << name.number);
		const Frame					 frame = chunks.frame(name);
		const std::vector<MeshPoint> border = chunks.border(name);
		// It winds along a side, and so over it again and again.
		const std::vector<GroundPatch> river =
			test_support::makeRiver({.planet = planet, .middle = chunks.mesh().place(border[border.size() / 8]), .heading = 0.0});
		const ChunkGround						ground = makeChunkGround({.chunks = chunks, .planet = biomes, .water = river, .name = name});
		const GroundAnswers						answers(chunks, ground, kField);
		std::vector<geometry::globe::ShoreLink> all = ground.water.shores;
		for (const ChunkName near : chunks.neighbours(name)) {
			const ChunkWater theirs = makeChunkWater({.chunks = chunks, .planet = biomes, .water = river, .name = near});
			all.insert(all.end(), theirs.outline.shores.begin(), theirs.outline.shores.end());
		}
		std::vector<Place>						places = placesIn(chunks, name, 300, random);
		std::vector<geometry::globe::ShoreLink> some;
		for (std::size_t i = 0; i < ground.water.shores.size(); i += 20) {
			some.push_back(ground.water.shores[i]);
		}
		for (int times = 0; times < 8; ++times) {
			some.insert(some.end(), ground.water.shoresBeyond.begin(), ground.water.shoresBeyond.end());
		}
		std::ranges::copy(placesBeside(some, chunks, name, random), std::back_inserter(places));
		for (const Place& place : places) {
			const glm::dvec2 flat = frame.toMeters(place);
			const double	 toShore = metersFrom(all, frame, flat);
			const bool		 isWet = answers.isInsideWater(place);
			// The mesh knows the sea by its own points.
			if (toShore > 1.5 && world::isBiomeWater(answers.biomeAt(place).value())) {
				EXPECT_TRUE(isWet);
				++inSea;
			}
			wet += isWet ? 1 : 0;
			constexpr double kSearch = 5.0;
			const double	 meters = answers.metersToWater(place, kSearch);
			if (isWet) {
				EXPECT_EQ(meters, 0.0);
			} else if (toShore < kSearch - 0.05) {
				EXPECT_NEAR(meters, toShore, 2.0 * geometry::globe::kShoreToleranceMeters);
				++beside;
				overBorder += metersFrom(ground.water.shores, frame, flat) > toShore + 0.1 ? 1 : 0;
			} else if (toShore > kSearch + 0.05) {
				EXPECT_EQ(meters, std::numeric_limits<double>::infinity());
			}
			world::SurfaceSpeedModifiers land{};
			land.fill(1.0F);
			EXPECT_EQ(answers.speedModifierAt(place, land, 0.25F), isWet ? 0.25F : 1.0F);
		}
		// In the middle of the river there is water.
		for (const GroundPatch& patch : river) {
			const auto&		 loop = patch.loops.front();
			const glm::dvec2 middle = 0.5 * (frame.toMeters(loop[8]) + frame.toMeters(loop[loop.size() - 9]));
			if (chunks.chunkAt(frame.toPlace(middle)) == name) {
				EXPECT_TRUE(answers.isInsideWater(frame.toPlace(middle)));
			}
		}
	}
	EXPECT_GT(wet, 100U);
	EXPECT_GT(beside, 20U);
	EXPECT_GT(overBorder, 5U);
	EXPECT_GT(inSea, 100U);
}

// Well inside a ground it is that one, and an edge is moved by no more than it wobbles.
TEST(GroundAnswers, GroundIsWhatTheAmountsSay) {
	const Planet						planet{geometry::globe::testing::kEarthRadiusMillimeters};
	const GroundChunks					chunks{planet};
	const worldgen::globe::PlanetBiomes biomes{test_support::makeUniform(planet, worldgen::Biome::AlpineTundra)};
	const ChunkName						name = world::globe::testing::chunkSamples(chunks)[2];
	const ChunkGround					ground = makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = name});
	EXPECT_TRUE(ground.biomes.isOne());
	EXPECT_EQ(ground.biomes.first(), world::Biome::AlpineTundra);
	const GroundAnswers			  answers(chunks, ground, kField);
	const float					  reach = GroundWobble(planet.radiusMillimeters() / 1000.0, kField).reachMeters();
	std::map<world::Surface, int> seen;
	std::int64_t				  moved = 0;
	std::int64_t				  nearEdge = 0;
	for (std::int64_t row = ground.points.firstRow(); row <= ground.points.lastRow(); row += 3) {
		ground.points.eachIn(row, [&](std::int64_t index, double, std::size_t number) {
			const auto*			 amounts = &ground.amounts[number * kGroundSurfaces.size()];
			const auto*			 most = std::max_element(amounts, amounts + kGroundSurfaces.size());
			const world::Surface here = kGroundSurfaces[static_cast<std::size_t>(most - amounts)];
			const world::Surface answer = answers.surfaceAt(chunks.mesh().place({.row = row, .index = index})).value();
			if (metersOf(*most) > reach + 0.01F) {
				ASSERT_EQ(answer, here);
				++seen[here];
			} else {
				++nearEdge;
				moved += answer != here ? 1 : 0;
			}
		});
	}
	EXPECT_GE(seen.size(), 2U);
	EXPECT_GT(moved, nearEdge / 50);
	EXPECT_LT(moved, nearEdge / 2);
}

// The points are a metre apart, and what is narrower than that between them would be specks and thorns.
TEST(GroundAnswers, NoPatchIsASpeckAndFewEndInAThorn) {
	const Planet	   planet{geometry::globe::testing::kEarthRadiusMillimeters};
	const GroundChunks chunks{planet};
	constexpr double   kStep = 0.2;
	constexpr int	   kSide = 700;
	int				   specks = 0;
	int				   atEdges = 0;
	int				   thorns = 0;
	for (const worldgen::Biome biome :
		 {worldgen::Biome::TemperateGrassland, worldgen::Biome::BorealForest, worldgen::Biome::AlpineTundra, worldgen::Biome::SemiDesert}) {
		const worldgen::globe::PlanetBiomes biomes{test_support::makeUniform(planet, biome)};
		const ChunkName						name = world::globe::testing::chunkSamples(chunks)[2];
		const ChunkGround					ground = makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = name});
		const GroundAnswers					answers(chunks, ground, kField);
		const Frame							frame = chunks.frame(name);
		const auto							groundAt = [&](const glm::dvec2& cell) {
			 return answers.surfaceAt(frame.toPlace((cell - 0.5 * kSide) * kStep)).value();
		};
		const auto numberOf = [](int column, int row) {
			return static_cast<std::size_t>(row * kSide + column);
		};
		std::vector<world::Surface> cells(numberOf(0, kSide));
		for (int row = 0; row < kSide; ++row) {
			for (int column = 0; column < kSide; ++column) {
				cells[numberOf(column, row)] = groundAt({column, row});
			}
		}

		std::vector<bool>		isSeen(cells.size(), false);
		std::vector<glm::ivec2> patch;
		for (int row = 0; row < kSide; ++row) {
			for (int column = 0; column < kSide; ++column) {
				if (isSeen[numberOf(column, row)]) {
					continue;
				}
				const world::Surface	 own = cells[numberOf(column, row)];
				std::set<world::Surface> round;
				bool					 isWhole = true;
				patch.assign(1, {column, row});
				isSeen[numberOf(column, row)] = true;
				for (std::size_t next = 0; next < patch.size(); ++next) {
					const glm::ivec2 at = patch[next];
					for (const glm::ivec2 beside :
						 {at + glm::ivec2(1, 0), at - glm::ivec2(1, 0), at + glm::ivec2(0, 1), at - glm::ivec2(0, 1)}) {
						if (beside.x < 0 || beside.y < 0 || beside.x >= kSide || beside.y >= kSide) {
							isWhole = false;
						} else if (cells[numberOf(beside.x, beside.y)] != own) {
							round.insert(cells[numberOf(beside.x, beside.y)]);
						} else if (!isSeen[numberOf(beside.x, beside.y)]) {
							isSeen[numberOf(beside.x, beside.y)] = true;
							patch.push_back(beside);
						}
					}
				}
				specks += isWhole && round.size() == 1 && static_cast<double>(patch.size()) * kStep * kStep < 0.35 ? 1 : 0;
			}
		}

		// On an edge half of what is round a spot is either ground's, and in a corner of less than 45 degrees an eighth.
		for (int row = 0; row < kSide; ++row) {
			for (int column = 0; column + 1 < kSide; ++column) {
				const world::Surface west = cells[numberOf(column, row)];
				if (west == cells[numberOf(column + 1, row)]) {
					continue;
				}
				double from = column;
				double to = column + 1.0;
				for (int halving = 0; halving < 6; ++halving) {
					const double middle = 0.5 * (from + to);
					(groundAt({middle, row}) == west ? from : to) = middle;
				}
				constexpr int kSpots = 24;
				int			  onWest = 0;
				for (int i = 0; i < kSpots; ++i) {
					const double turn = 2.0 * std::numbers::pi * i / kSpots;
					onWest += groundAt(glm::dvec2(from, row) + glm::dvec2(std::cos(turn), std::sin(turn)) * (0.4 / kStep)) == west ? 1 : 0;
				}
				++atEdges;
				thorns += std::min(onWest, kSpots - onWest) <= kSpots / 8 ? 1 : 0;
			}
		}
	}
	EXPECT_EQ(specks, 0);
	EXPECT_GT(atEdges, 10'000);
	EXPECT_LT(thorns, atEdges / 3000);
}

// The whole sum that globe_land.glsl does for a pixel by an edge, with nothing left out and its numbers written out here.
TEST(GroundAnswers, GroundIsWhatTheShaderDraws) {
	const Planet						planet{geometry::globe::testing::kEarthRadiusMillimeters};
	const GroundChunks					chunks{planet};
	const worldgen::globe::PlanetBiomes biomes{test_support::makeUniform(planet, worldgen::Biome::TemperateGrassland)};
	const ChunkName						name = world::globe::testing::chunkSamples(chunks)[2];
	const ChunkGround					ground = makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = name});
	const GroundAnswers					answers(chunks, ground, kField);
	const GlobeLattice					lattice(chunks.mesh().rows().radiusMeters(), 4.0);
	std::mt19937						random(5);
	int									nearEdge = 0;
	for (const Place& place : placesIn(chunks, name, 20'000, random)) {
		const glm::dvec3   direction(directionOf(place));
		const MeshTriangle triangle = meshTriangleAt(chunks.mesh(), direction);
		glm::dvec3		   noise(0.0);
		for (int wave = 0; wave < 3; ++wave) {
			const GlobeLattice::Triangle cell = lattice.triangleAt(direction, 1 + wave);
			const glm::dvec3			 smooth(smoothWeights(cell.weights));
			glm::dvec3					 sum(0.0);
			for (int corner = 0; corner < 3; ++corner) {
				const std::uint32_t hash =
					latticeHash(cell.names[static_cast<std::size_t>(corner)], 0x1A7D0001U + static_cast<std::uint32_t>(wave) * 101U);
				sum += smooth[corner] * glm::dvec3(hash & 0xFFU, hash >> 8U & 0xFFU, hash >> 16U & 0xFFU) / 255.0;
			}
			noise += (sum / (smooth.x + smooth.y + smooth.z) * 2.0 - 1.0) * std::pow(0.5, wave) / 1.75;
		}
		// Only what is one of the nearest two at a corner of the triangle can be drawn.
		std::map<double, world::Surface, std::greater<>> into;
		std::set<std::size_t>							 grounds;
		std::array<std::array<std::size_t, 2>, 3>		 nearest{};
		std::array<double, 3>							 meters{};
		for (std::size_t corner = 0; corner < 3; ++corner) {
			const auto*				 amounts = &ground.amounts[ground.points.number(triangle.points[corner]) * kGroundSurfaces.size()];
			std::vector<std::size_t> order(kGroundSurfaces.size());
			std::iota(order.begin(), order.end(), std::size_t{0});
			std::ranges::stable_sort(order, [&](std::size_t one, std::size_t other) { return amounts[one] > amounts[other]; });
			nearest[corner] = {order[0], order[1]};
			meters[corner] = (amounts[order[0]] - 127.5) * 4.0 / 127.5;
			grounds.insert({order[0], order[1]});
		}
		for (const std::size_t level : grounds) {
			const double	 height = 1.0 - (2.0 * static_cast<double>(level) + 1.0) / 9.0;
			const double	 turn = 2.399963229728653 * static_cast<double>(level);
			const double	 ring = std::sqrt(1.0 - height * height);
			const glm::dvec3 way(ring * std::cos(turn), ring * std::sin(turn), height);
			double			 sum = glm::dot(way, noise) * 0.55 * kField.warpFineM[static_cast<std::size_t>(kGroundSurfaces[level])];
			for (std::size_t corner = 0; corner < 3; ++corner) {
				sum += triangle.weights[corner] * (level == nearest[corner][0]	 ? meters[corner]
												   : level == nearest[corner][1] ? -meters[corner]
																				 : std::max(-meters[corner] - 0.75, -4.0));
			}
			into.emplace(sum, kGroundSurfaces[level]);
		}
		// Two that are as far in, but for the rounding of floats, may go either way.
		if (into.size() == 1 || into.begin()->first - std::next(into.begin())->first > 1e-4) {
			ASSERT_EQ(answers.surfaceAt(place), into.begin()->second);
		}
		nearEdge += into.size() > 1 && into.begin()->first < 1.0 ? 1 : 0;
	}
	EXPECT_GT(nearEdge, 3'000);
}

// Rounding leaves some places of a chunk outside the line of its border.
TEST(GroundAnswers, OpenWaterIsWetUpToTheBorder) {
	std::mt19937						   random(13);
	std::uniform_real_distribution<double> few(-0.002, 0.002);
	for (const Planet& planet : world::globe::testing::planets()) {
		const GroundChunks					chunks{planet};
		const worldgen::globe::PlanetBiomes sea{test_support::makeUniform(planet, worldgen::Biome::Ocean)};
		const ChunkName						name = world::globe::testing::chunkSamples(chunks)[3];
		const Frame							frame = chunks.frame(name);
		const ChunkGround					ground = makeChunkGround({.chunks = chunks, .planet = sea, .water = {}, .name = name});
		const GroundAnswers					answers(chunks, ground, kField);
		int									inChunk = 0;
		int									isDry = 0;
		int									isWetBeyond = 0;
		for (const MeshPoint& point : chunks.border(name)) {
			const glm::dvec2 rim = frame.toMeters(chunks.mesh().place(point));
			// 3 cm out from the middle is past any rounding.
			isWetBeyond += answers.isInsideWater(frame.toPlace(rim * (1.0 + 0.03 / glm::length(rim)))) ? 1 : 0;
			for (int i = 0; i < 10; ++i) {
				const Place place = frame.toPlace(frame.toMeters(chunks.mesh().place(point)) + glm::dvec2(few(random), few(random)));
				if (chunks.chunkAt(place) == name) {
					++inChunk;
					isDry += answers.isInsideWater(place) && answers.metersToWater(place, 1.0) == 0.0 ? 0 : 1;
				}
			}
		}
		EXPECT_GT(inChunk, 5'000);
		EXPECT_EQ(isDry, 0);
		EXPECT_EQ(isWetBeyond, 0);
	}
}

// Past its border a chunk says what the chunk there does.
TEST(GroundAnswers, BiomesPastTheBorderAreTheNeighbours) {
	const Planet						   planet{geometry::globe::testing::kEarthRadiusMillimeters / 10};
	const GroundChunks					   chunks{planet};
	const worldgen::globe::PlanetBiomes	   biomes{test_support::makePatchwork(planet)};
	std::mt19937						   random(17);
	std::uniform_real_distribution<double> turn(0.0, 2.0 * std::numbers::pi);
	std::set<world::Biome>				   seen;
	std::size_t							   beyond = 0;
	const auto							   samples = world::globe::testing::chunkSamples(chunks);
	for (const ChunkName name :
		 {test_support::nextShoreChunk(chunks, biomes, samples[0]), ChunkName{.band = 1147, .number = 113}, samples[5]}) {
		SCOPED_TRACE(::testing::Message() << "band " << name.band << " number " << name.number);
		const Frame						   frame = chunks.frame(name);
		const ChunkGround				   ground = makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = name});
		const GroundAnswers				   answers(chunks, ground, kField);
		std::map<ChunkName, ChunkGround>   grounds;
		std::map<ChunkName, GroundAnswers> others;
		for (const ChunkName near : chunks.neighbours(name)) {
			const ChunkGround& theirs =
				grounds.emplace(near, makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = near})).first->second;
			others.emplace(std::piecewise_construct, std::forward_as_tuple(near), std::forward_as_tuple(chunks, theirs, kField));
		}
		for (const MeshPoint& point : chunks.border(name)) {
			for (const double meters : {0.5, 7.0, 18.0, double{kBiomesBeyondMeters}}) {
				const double way = turn(random);
				const Place	 place =
					frame.toPlace(frame.toMeters(chunks.mesh().place(point)) + meters * glm::dvec2(std::cos(way), std::sin(way)));
				const auto there = others.find(chunks.chunkAt(place));
				if (there != others.end()) {
					const world::Biome biome = there->second.biomeAt(place).value();
					ASSERT_EQ(answers.biomeAt(place), biome) << meters;
					seen.insert(biome);
					++beyond;
				}
			}
		}
	}
	EXPECT_GT(beyond, 8'000U);
	EXPECT_GE(seen.size(), 4U);
}

// On every side and past every corner, and round a pole, for a chunk of one biome and of several.
TEST(GroundAnswers, FurtherOffThanItKnowsIsEmpty) {
	const Planet small{geometry::globe::testing::kEarthRadiusMillimeters / 10};
	// So small that the biomes change within a chunk by the pole.
	const Planet					   tiny{geometry::globe::testing::kEarthRadiusMillimeters / 1000};
	const world::SurfaceSpeedModifiers land{};
	for (const auto [isAtPole, isOne] : {std::pair{false, false}, {false, true}, {true, false}, {true, true}}) {
		SCOPED_TRACE(::testing::Message() << "at pole " << isAtPole << " of one biome " << isOne);
		const Planet&						planet = isAtPole ? tiny : small;
		const GroundChunks					chunks{planet};
		const worldgen::globe::PlanetBiomes biomes{
			isOne ? test_support::makeUniform(planet, worldgen::Biome::TemperateGrassland) : test_support::makePatchwork(planet)
		};
		const ChunkName		name = isAtPole ? ChunkName{.band = chunks.lastBand(), .number = 0} : ChunkName{.band = 1147, .number = 113};
		const Frame			frame = chunks.frame(name);
		const ChunkGround	ground = makeChunkGround({.chunks = chunks, .planet = biomes, .water = {}, .name = name});
		const GroundAnswers answers(chunks, ground, kField);
		ASSERT_EQ(ground.biomes.isOne(), isOne);
		glm::dvec2 low(0.0);
		glm::dvec2 high(0.0);
		for (const MeshPoint& point : chunks.border(name)) {
			const Place		 place = chunks.mesh().place(point);
			const glm::dvec2 rim = frame.toMeters(place);
			low = glm::min(low, rim);
			high = glm::max(high, rim);
			ASSERT_TRUE(answers.surfaceAt(place).has_value());
			ASSERT_TRUE(answers.speedModifierAt(place, land, 0.25F).has_value());
			for (int way = 0; way < 8; ++way) {
				const double	 turn = way * std::numbers::pi / 4.0;
				const glm::dvec2 off = double{kBiomesBeyondMeters} * glm::dvec2(std::cos(turn), std::sin(turn));
				ASSERT_TRUE(answers.biomeAt(frame.toPlace(rim + off)).has_value());
			}
		}
		for (const double meters : {2.0, 100.0, 1'000.0}) {
			for (const double east : {-1.0, 0.0, 1.0}) {
				for (const double south : {-1.0, 0.0, 1.0}) {
					if (east == 0.0 && south == 0.0) {
						continue;
					}
					const glm::dvec2 at(
						east < 0.0 ? low.x - meters : (east > 0.0 ? high.x + meters : 0.0),
						south < 0.0 ? low.y - meters : (south > 0.0 ? high.y + meters : 0.0)
					);
					SCOPED_TRACE(::testing::Message() << at.x << " " << at.y);
					const Place place = frame.toPlace(at);
					EXPECT_EQ(answers.surfaceAt(place), std::nullopt);
					EXPECT_EQ(answers.speedModifierAt(place, land, 0.25F), std::nullopt);
					if (meters >= 100.0) {
						EXPECT_EQ(answers.biomeAt(place), std::nullopt);
					}
				}
			}
		}
	}
}

// Land narrower than the spots stand off their shore has none: they would be in the water across it.
TEST(ShorePoints, NoneStandsOverAnotherShore) {
	const Planet planet{geometry::globe::testing::kEarthRadiusMillimeters};
	const Frame	 frame(planet, geometry::globe::placeAtLatitudeLongitude(planet, 10.0, 20.0));
	const auto	 spotsBetween = [&](double landMeters) {
		  // Water north of the line going east and south of the one going west.
		  geometry::globe::WaterOutline water;
		  water.shores = {
			  {.from = frame.toPlace(glm::dvec2(0.0, 0.0)), .to = frame.toPlace(glm::dvec2(10.0, 0.0))},
			  {.from = frame.toPlace(glm::dvec2(10.0, landMeters)), .to = frame.toPlace(glm::dvec2(0.0, landMeters))},
		  };
		  std::ranges::sort(water.shores, std::less(), &geometry::globe::ShoreLink::from);
		  return shorePoints(frame, water.shores, WaterIndex(frame, water)).size();
	};
	EXPECT_EQ(spotsBetween(1.0), 20U);
	EXPECT_EQ(spotsBetween(0.15), 0U);
}

// All along the shores of a chunk and those round it, where a river winds over a border again and again.
TEST(ShorePoints, AreEvenlySpacedOnLandAlongEveryShore) {
	const Planet						planet{geometry::globe::testing::kEarthRadiusMillimeters};
	const GroundChunks					chunks{planet};
	const worldgen::globe::PlanetBiomes biomes{test_support::makePatchwork(planet)};
	const auto							samples = world::globe::testing::chunkSamples(chunks);
	for (const std::size_t sample : {0, 2, 3}) {
		const ChunkName name = test_support::nextShoreChunk(chunks, biomes, samples[sample]);
		SCOPED_TRACE(::testing::Message() << "band " << name.band << " number " << name.number);
		const Frame					   frame = chunks.frame(name);
		const std::vector<MeshPoint>   border = chunks.border(name);
		const std::vector<GroundPatch> river =
			test_support::makeRiver({.planet = planet, .middle = chunks.mesh().place(border[border.size() / 8]), .heading = 0.0});
		std::vector<ChunkName> names = chunks.neighbours(name);
		names.push_back(name);
		std::map<ChunkName, ChunkGround>		grounds;
		std::map<ChunkName, GroundAnswers>		answers;
		std::vector<geometry::globe::ShoreLink> shores;
		std::vector<Place>						all;
		for (const ChunkName each : names) {
			ChunkWater		   water = makeChunkWater({.chunks = chunks, .planet = biomes, .water = river, .name = each});
			const ChunkGround& ground =
				grounds.emplace(each, world::globe::testing::waterAsGround(chunks, each, std::move(water))).first->second;
			answers.emplace(std::piecewise_construct, std::forward_as_tuple(each), std::forward_as_tuple(chunks, ground, kField));
			shores.insert(shores.end(), ground.water.shores.begin(), ground.water.shores.end());
			const std::vector<Place> theirs = answers.at(each).shorePointsNear(frame.origin(), 5'000.0);
			all.insert(all.end(), theirs.begin(), theirs.end());
		}
		EXPECT_EQ(std::set<Place>(all.begin(), all.end()).size(), all.size());

		std::vector<glm::dvec2> flat;
		for (const Place& point : all) {
			flat.push_back(frame.toMeters(point));
		}
		const auto nearestPoint = [&](const glm::dvec2& at) {
			double nearest = 1.0e9;
			for (const glm::dvec2& point : flat) {
				nearest = std::min(nearest, glm::length(point - at));
			}
			return nearest;
		};
		std::size_t own = 0;
		for (std::size_t i = 0; i < all.size(); ++i) {
			const ChunkName owner = chunks.chunkAt(all[i]);
			if (owner != name) {
				continue;
			}
			++own;
			ASSERT_FALSE(answers.at(name).isInsideWater(all[i]));
			const double meters = metersFrom(shores, frame, flat[i]);
			ASSERT_GT(meters, 0.08);
			ASSERT_LT(meters, kShorePointOffsetMeters + 0.002);
		}
		EXPECT_GT(own, 300U);
		EXPECT_GT(all.size(), own + 300U);
		// Asked for a short reach, it gives those within it and no others, from north to south.
		const std::vector<Place> mine = answers.at(name).shorePointsNear(frame.origin(), 5'000.0);
		for (std::size_t i = 0; i < mine.size(); i += 50) {
			const glm::dvec2   middle = frame.toMeters(mine[i]);
			std::vector<Place> within;
			std::ranges::copy_if(mine, std::back_inserter(within), [&](const Place& point) {
				return glm::length(frame.toMeters(point) - middle) <= 7.0;
			});
			ASSERT_EQ(answers.at(name).shorePointsNear(mine[i], 7.0), within);
		}
		EXPECT_TRUE(std::ranges::is_sorted(mine, std::less(), [&](const Place& point) { return frame.toMeters(point).y; }));
		std::size_t bare = 0;
		double		meters = 0.0;
		for (const geometry::globe::ShoreLink& shore : grounds.at(name).water.shores) {
			const glm::dvec2 from = frame.toMeters(shore.from);
			const glm::dvec2 to = frame.toMeters(shore.to);
			meters += glm::length(to - from);
			const glm::dvec2 middle = 0.5 * (from + to);
			if (nearestPoint(middle) <= 1.0) {
				continue;
			}
			++bare;
			// Only where the next water leaves no room to stand.
			const glm::dvec2 along = (to - from) / glm::length(to - from);
			const Place		 stand = frame.toPlace(middle + kShorePointOffsetMeters * glm::dvec2(-along.y, along.x));
			EXPECT_LT(answers.at(name).metersToWater(stand, 1.0), 0.15);
		}
		EXPECT_LT(bare, grounds.at(name).water.shores.size() / 50);
		EXPECT_NEAR(static_cast<double>(own) / meters, 1.0 / kShorePointSpacingMeters, 0.05);
	}
}
