// The gate for the placed-entity index and the chunk walks over it (docs/technical/world-coordinates.md section 10): things
// filed round a corner of the chunks at any place on the planet are found by point and by box as a look at each finds them,
// where they stand, and are taken out by the point they hold. An offset is in reach of its chunk or it is refused (section 5).

#include "PlacementExecutor.h"
#include "SpatialIndex.h"

#include <assets/AssetRegistry.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace assets {
	namespace {

		// In metres from a corner where chunks meet, on every side of it.
		struct Placed {
			const char* defName;
			glm::vec2	at;
		};
		const std::vector<Placed> kPlaced{
			{"Test_GateTree", {0.25F, 0.5F}},	  {"Test_GateTree", {3.75F, 3.75F}},  {"Test_GateBush", {4.0F, 0.0F}},
			{"Test_GateBush", {-1.5F, 2.0F}},	  {"Test_GateTree", {-4.0F, -0.25F}}, {"Test_GateBush", {-0.25F, -0.25F}},
			{"Test_GateTree", {-8.0F, 8.0F}},	  {"Test_GateBush", {7.75F, -7.5F}},  {"Test_GateTree", {-12.5F, 0.0F}},
			{"Test_GateTree", {-8.0F, 0.0F}},
			{"Test_GateBush", {511.75F, 511.75F}}, {"Test_GateTree", {2.0F, -511.75F}},
		};

		// The corner of the test place's chunk that is nearest, where at least three chunks meet.
		world::WorldPoint cornerOf(world::ChunkCoordinate chunk) {
			std::vector<world::ChunkCoordinate> meeting;
			for (const world::WorldPoint& corner : world::WorldGrid::active().outline(chunk)) {
				meeting.clear();
				world::WorldGrid::active().chunksNear(corner, 0.5F, meeting);
				if (meeting.size() >= 3) {
					return corner;
				}
			}
			ADD_FAILURE() << "test setup: no corner";
			return world::WorldPoint::fromMiddle(chunk);
		}

		class PlacedTranslationGate : public ::testing::TestWithParam<world::test::TestPlace> {
		  protected:
			// Each entity filed as the game files it, in the chunk it lies in.
			void SetUp() override {
				std::map<world::ChunkCoordinate, AsyncChunkPlacementResult> byChunk;
				for (const Placed& placed : kPlaced) {
					const world::WorldPoint point = corner + placed.at;
					points.push_back(point);
					AsyncChunkPlacementResult& result = byChunk.try_emplace(point.chunk(), AsyncChunkPlacementResult{.coord = point.chunk()}).first->second;
					result.add({.defName = placed.defName, .offset = ChunkOffset::of(point)});
				}
				ASSERT_GE(byChunk.size(), 3U) << "test setup: on every side of the corner";
				for (auto& [chunk, result] : byChunk) {
					executor.storeChunkResult(std::move(result));
				}
			}

			// Which of kPlaced were hit, checking that each is held where it stands.
			std::set<std::size_t> found(const std::vector<PlacementExecutor::PlacedHit>& hits) const {
				std::set<std::size_t> out;
				for (const PlacementExecutor::PlacedHit& hit : hits) {
					const auto point = std::ranges::find(points, hit.point);
					if (point == points.end()) {
						ADD_FAILURE() << hit.entity->defName << " isn't where it was put";
						continue;
					}
					const auto index = static_cast<std::size_t>(point - points.begin());
					EXPECT_EQ(hit.entity->defName, kPlaced[index].defName);
					EXPECT_EQ(hit.chunk, hit.point.chunk());
					EXPECT_TRUE(out.insert(index).second) << "found twice";
				}
				return out;
			}

			std::set<std::size_t> within(world::WorldPoint center, double meters) const {
				std::set<std::size_t> out;
				for (std::size_t index = 0; index < points.size(); ++index) {
					if (world::distanceMeters(center, points[index]) <= meters) {
						out.insert(index);
					}
				}
				return out;
			}

			std::set<std::size_t> inBox(world::WorldPoint low, glm::vec2 size) const {
				std::set<std::size_t> out;
				for (std::size_t index = 0; index < points.size(); ++index) {
					const glm::vec2 at = world::offset(low, points[index]);
					if (at.x >= 0.0F && at.y >= 0.0F && at.x <= size.x && at.y <= size.y) {
						out.insert(index);
					}
				}
				return out;
			}

			world::WorldPoint			   corner = cornerOf(world::test::pointAt(GetParam()).chunk());
			std::vector<world::WorldPoint> points; // as kPlaced
			PlacementExecutor			   executor{AssetRegistry::Get()};
		};

		INSTANTIATE_TEST_SUITE_P(
			Places,
			PlacedTranslationGate,
			::testing::ValuesIn(world::test::kTestPlaces),
			[](const ::testing::TestParamInfo<world::test::TestPlace>& place) { return std::string(place.param.name); }
		);

	} // namespace

	TEST_P(PlacedTranslationGate, ThingsAreFoundAcrossChunksAnywhere) {
		// The bush at (4, 0) is 3.70135 m from (0.3, 0.1): in by 3 mm at 3.7043 m, and out by as much at 3.6983 m
		const std::vector<std::pair<glm::vec2, float>> circles{
			{{0.5F, 0.25F}, 6.0F}, {{-1.0F, 1.0F}, 13.0F}, {{0.3F, 0.1F}, 3.7043F}, {{0.3F, 0.1F}, 3.6983F}, {{0.0F, 0.0F}, 600.0F}
		};
		for (const auto& [from, meters] : circles) {
			const std::set<std::size_t> near = found(executor.placedNear(corner + from, meters));
			EXPECT_FALSE(near.empty());
			EXPECT_EQ(near, within(corner + from, meters)) << meters << " m";
		}
		const std::vector<std::pair<glm::vec2, glm::vec2>> boxes{
			{{-8.1F, -7.6F}, {15.95F, 15.7F}}, {{-1.0F, -600.0F}, {600.0F, 1200.0F}}, {{-20.0F, -20.0F}, {40.0F, 40.0F}}
		};
		for (const auto& [low, size] : boxes) {
			const std::set<std::size_t> held = found(executor.placedIn(corner + low, size));
			EXPECT_FALSE(held.empty());
			EXPECT_EQ(held, inBox(corner + low, size)) << size.x << " by " << size.y;
		}

		// Take one out by the point it holds, and ask again
		const std::vector<PlacementExecutor::PlacedHit> first = executor.placedNear(corner + glm::vec2(0.25F, 0.5F), 0.1F);
		ASSERT_EQ(first.size(), 1U);
		const PlacementExecutor::PlacedHit hit = first.front();
		ASSERT_TRUE(executor.removeEntity(hit.chunk, hit.point, std::string(hit.entity->defName)));
		std::set<std::size_t> rest = within(corner, 13.0);
		EXPECT_EQ(rest.erase(0), 1U);
		EXPECT_EQ(found(executor.placedNear(corner, 13.0F)), rest);
	}

	// An offset goes as far as any chunk does, to the nearest micrometre, or there is none.
	TEST(ChunkOffsetTest, OnePastAnyChunkIsRefused) {
		EXPECT_EQ(ChunkOffset::fromMeters({1.0000019, -1.0000019})->xMicrometers(), 1'000'002);
		EXPECT_EQ(ChunkOffset::fromMeters({1.0000019, -1.0000019})->yMicrometers(), -1'000'002);
		for (const glm::dvec2 outside : {
				 glm::dvec2(3'000.0, 3.0), glm::dvec2(3.0, -3'000.0), glm::dvec2(std::numeric_limits<double>::quiet_NaN(), 3.0),
				 glm::dvec2(3.0, std::numeric_limits<double>::infinity()),
			 }) {
			EXPECT_FALSE(ChunkOffset::fromMeters(outside).has_value()) << outside.x << ", " << outside.y;
		}
	}

	// A point's offset in its chunk gives back the very point, on every side of a corner of chunks.
	TEST_P(PlacedTranslationGate, AnOffsetGivesBackItsVeryPlace) {
		for (const world::WorldPoint& point : points) {
			const PlacedEntity entity{.defName = "Test_GateTree", .offset = ChunkOffset::of(point)};
			EXPECT_EQ(entity.point(point.chunk()), point);
		}
	}

} // namespace assets
