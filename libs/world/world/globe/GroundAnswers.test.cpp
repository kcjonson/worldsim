#include "GroundAnswers.h"
#include "GroundSamples.test.h"
#include "GroundTestWorld.h"

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <random>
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

	const world::SurfaceFieldParams kField = world::defaultSurfaceFieldParams(1);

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
		const auto make = [&](ChunkName of) {
			return makeChunkGround({.chunks = chunks, .planet = biomes, .water = river, .name = of});
		};
		const ChunkGround						ground = make(name);
		const GroundAnswers						answers(chunks, ground, kField);
		std::vector<geometry::globe::ShoreLink> all = ground.water.shores;
		for (const ChunkName near : chunks.neighbours(name)) {
			const ChunkGround theirs = make(near);
			all.insert(all.end(), theirs.water.shores.begin(), theirs.water.shores.end());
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
			if (toShore > 1.5 && world::isBiomeWater(answers.biomeAt(place))) {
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
	EXPECT_EQ(ground.biomes, std::vector{world::Biome::AlpineTundra});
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
			const world::Surface answer = answers.surfaceAt(chunks.mesh().place({.row = row, .index = index}));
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
