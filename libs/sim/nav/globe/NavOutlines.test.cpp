#include "NavOutlines.h"

#include "../NavInputBuilder.h"

#include <core/Vec2i64.h>
#include <ecs/LandingPoints.test.h>
#include <globe/Frame.h>
#include <globe/PatchableMesh.h>
#include <globe/PathQuery.h>
#include <predicates/Predicates.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/ChunksNear.h>
#include <world/globe/GroundTestWorld.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

namespace nav::globe {
	namespace {

		using geometry::Ring;
		using geometry::Vec2i64;
		using geometry::globe::Frame;
		using geometry::globe::GroundPatch;
		using geometry::globe::PatchableMesh;
		using geometry::globe::Place;
		using world::globe::ChunkName;

		constexpr double kMeshedMeters = 90.0;

		// In whole metres of the site's frame.
		struct Box {
			std::int64_t west = 0;
			std::int64_t north = 0;
			std::int64_t east = 0;
			std::int64_t south = 0;

			bool holds(double x, double y) const {
				return x > static_cast<double>(west) && x < static_cast<double>(east) && y > static_cast<double>(north) && y < static_cast<double>(south);
			}
		};

		// Ground about a chunk's border, with the water of every chunk there in one mesh.
		class NavWaterTest : public ::testing::Test {
		  protected:
			geometry::globe::Planet				 planet = world::WorldGrid::active().planet();
			world::globe::GroundChunks			 chunks{planet};
			worldgen::globe::PlanetBiomes		 biomes{world::globe::test_support::makeUniform(planet, worldgen::Biome::TemperateGrassland)};
			Frame								 frame{planet, onABorder()};
			std::vector<GroundPatch>			 deep;
			std::vector<GroundPatch>			 waded;
			PatchableMesh						 mesh{planet};
			std::size_t							 chunksWithWater = 0;

			// Where the ground east of the landing's chunk's middle becomes another's.
			Place onABorder() const {
				const world::WorldPoint middle = world::test::origin();
				const ChunkName			own = chunks.chunkAt(middle.place());
				for (double east = 1.0; east < 1000.0; east += 1.0) {
					if (const Place place = (middle + glm::dvec2(east, 0.0)).place(); chunks.chunkAt(place) != own) {
						return place;
					}
				}
				ADD_FAILURE() << "a chunk a kilometre wide";
				return middle.place();
			}

			// Counter-clockwise seen from above, or the other way round for a hole.
			std::vector<Place> loop(const Box& box, bool isHole = false) const {
				const std::array<Vec2i64, 4> corners{{{box.west, box.south}, {box.east, box.south}, {box.east, box.north}, {box.west, box.north}}};
				std::vector<Place>			 out;
				for (std::size_t corner = 0; corner < 4; ++corner) {
					const Vec2i64	   from = corners[corner];
					const Vec2i64	   along = corners[(corner + 1) % 4] - from;
					const std::int64_t steps = std::max(std::abs(along.x), std::abs(along.y));
					for (std::int64_t step = 0; step < steps; ++step) {
						out.push_back(frame.toPlace(Vec2i64{(from.x + along.x * step / steps) * 1000, (from.y + along.y * step / steps) * 1000}));
					}
				}
				if (isHole) {
					std::ranges::reverse(out);
				}
				return out;
			}

			void meshAll() {
				geometry::globe::PatchEdits edits;
				edits.adds.push_back(groundRound(planet, frame.origin(), kMeshedMeters));
				const std::array<Place, 1> middle{frame.origin()};
				for (const world::globe::ChunkNear& near : world::globe::chunksNear(chunks, middle, kMeshedMeters + 5.0)) {
					const std::size_t before = edits.adds.size();
					appendChunkWater(
						world::globe::makeChunkGround({.chunks = chunks, .planet = biomes, .water = deep, .name = near.name, .wadedWater = waded}), edits.adds
					);
					chunksWithWater += edits.adds.size() > before ? 1 : 0;
				}
				EXPECT_EQ(mesh.applyPatch(edits).refused, 0);
				mesh.refreshWidths();
				EXPECT_EQ(mesh.validate(), "");
			}

			Place at(double x, double y) const { return frame.toPlace(glm::dvec2(x, y)); }

			bool isLand(double x, double y) const {
				const std::int32_t triangle = mesh.locate(at(x, y));
				return triangle >= 0 && geometry::nav::terrainTraversable(mesh.triangles()[static_cast<std::size_t>(triangle)]);
			}

			geometry::globe::PathResult route(glm::dvec2 from, glm::dvec2 to) const {
				return geometry::globe::pathThrough(mesh.view(), at(from.x, from.y), at(to.x, to.y), 300);
			}

			// Every spot of the ground between, 40 cm apart and never on a shore, is water where `isWater` says.
			template <typename IsWater> void expectWaterWhere(const Box& ground, IsWater isWater) const {
				int wrong = 0;
				for (double y = static_cast<double>(ground.north) + 0.2; y < static_cast<double>(ground.south); y += 0.4) {
					for (double x = static_cast<double>(ground.west) + 0.2; x < static_cast<double>(ground.east); x += 0.4) {
						if (std::abs(x - std::round(x)) > 0.05 && std::abs(y - std::round(y)) > 0.05 && isLand(x, y) == isWater(x, y) && ++wrong <= 5) {
							ADD_FAILURE() << (isWater(x, y) ? "land at " : "water at ") << x << ", " << y;
						}
					}
				}
				EXPECT_EQ(wrong, 0);
			}
		};

	} // namespace

	// A lake over a chunk's border with an island, and a river through both, with another running into it and a pond over
	// the lake's corner: no gap where chunks meet and no hole where waters overlap.
	TEST_F(NavWaterTest, WatersOverABorderAndOverOneAnotherAreOneWithNoGap) {
		const Box lake{-40, -40, 40, 40};
		const Box island{-15, -15, 15, 15};
		const Box river{-4, -60, 4, 30};
		const Box feeder{-30, -56, 0, -50};
		const Box pond{35, 35, 50, 50};
		deep.push_back({.loops = {loop(lake), loop(island, true)}});
		for (const Box& box : {river, feeder, pond}) {
			deep.push_back({.loops = {loop(box)}});
		}
		meshAll();
		EXPECT_GE(chunksWithWater, 2U);
		expectWaterWhere({-60, -65, 60, 60}, [&](double x, double y) {
			return (lake.holds(x, y) && !island.holds(x, y)) || river.holds(x, y) || feeder.holds(x, y) || pond.holds(x, y);
		});
		EXPECT_FALSE(route({-10.0, 0.0}, {-50.0, 0.0}).reachable) << "nobody leaves the island";
		EXPECT_FALSE(route({-10.0, 0.0}, {10.0, 0.0}).reachable) << "nor crosses the river on it";
		EXPECT_TRUE(route({-50.0, 0.0}, {60.0, 0.0}).reachable);
	}

	// Water all over the ground there is but for an island.
	TEST_F(NavWaterTest, OnlyTheIslandOfALakeThatCoversAllIsLand) {
		const Box island{-20, -10, 10, 10};
		deep.push_back({.loops = {loop({-130, -130, 130, 130}), loop(island, true)}});
		meshAll();
		expectWaterWhere({-55, -55, 55, 55}, [&](double x, double y) { return !island.holds(x, y); });
		EXPECT_LT(mesh.locate(at(kMeshedMeters + 20.0, 0.0)), 0) << "ground nobody brought in";
	}

	// A river that can be waded from a point on: waded straight over there, and its bed told from its banks and from the
	// deep part.
	TEST_F(NavWaterTest, ARiverIsWadedWhereItIsShallow) {
		deep.push_back({.loops = {loop({-50, -5, 0, 5})}});
		waded.push_back({.loops = {loop({0, -1, 50, 1})}});
		meshAll();
		expectWaterWhere({-60, -20, 60, 20}, [](double x, double y) { return Box{-50, -5, 0, 5}.holds(x, y); });
		const auto isFord = [&](double x, double y) { return isInFord(mesh, mesh.locate(at(x, y))); };
		EXPECT_TRUE(isFord(20.3, 0.3));
		EXPECT_FALSE(isFord(20.3, 2.3));
		EXPECT_FALSE(isFord(-20.3, 0.3));
		const auto across = route({25.0, -6.0}, {25.0, 6.0});
		ASSERT_TRUE(across.reachable);
		EXPECT_NEAR(across.cost / 1000.0, 12.0, 0.01) << "straight across";
		const auto round = route({-10.0, -10.0}, {-10.0, 10.0});
		ASSERT_TRUE(round.reachable);
		EXPECT_GT(round.cost / 1000.0, 30.0) << "round by the shallow part";
	}

} // namespace nav::globe
