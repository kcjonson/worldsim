#include "scenes/game/world/construction/CommittedGeometryCache.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <string>

namespace {

	using construction::ConstructionWorld;
	using construction::FoundationState;
	using construction::SegmentId;
	using geometry::Vec2i64;
	using world_sim::CommittedGeometryCache;
	using world_sim::FlatWallGeom;

	std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	class CommittedGeometryCacheTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load(constructionConfigFolder()));
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		// Each wall gets a stand-in ECS mirror entity, the handle the cache carries
		// over, so the tests can tell its geometry apart.
		static ecs::EntityID entityOf(SegmentId segment) { return 1000 + segment; }

		SegmentId wall(Vec2i64 from, Vec2i64 to, FoundationState state) {
			const construction::SegmentCommitResult result =
				world.commitSegment(from, to, "Wood", "Standard", construction::kInvalidFoundation, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, state);
			world.setSegmentEntity(result.id, entityOf(result.id));
			return result.id;
		}

		const FlatWallGeom* geometryOf(SegmentId segment) const {
			for (const FlatWallGeom& wallGeometry : cache.flatWalls()) {
				if (wallGeometry.entity == entityOf(segment)) {
					return &wallGeometry;
				}
			}
			return nullptr;
		}

		ConstructionWorld	   world;
		CommittedGeometryCache cache;
	};

	TEST_F(CommittedGeometryCacheTest, RejectedGraphFallsBackAloneAndOthersKeepTheirBands) {
		const SegmentId first = wall({0, 0}, {4000, 0}, FoundationState::Blueprint);
		const SegmentId second = wall({4000, 0}, {4000, 3000}, FoundationState::Blueprint);
		// A 50 mm leg off a corner: the corner's trim (half the 200 mm thickness)
		// overruns it, so the offsetter rejects this graph.
		const SegmentId longLeg = wall({10000, 0}, {11000, 0}, FoundationState::Blueprint);
		const SegmentId shortLeg = wall({11000, 0}, {11000, 50}, FoundationState::Blueprint);

		cache.refresh(world, {});

		EXPECT_EQ(cache.fallbackCenterlines().size(), 2u);
		EXPECT_EQ(geometryOf(longLeg), nullptr);
		EXPECT_EQ(geometryOf(shortLeg), nullptr);
		ASSERT_NE(geometryOf(first), nullptr);
		ASSERT_NE(geometryOf(second), nullptr);
		EXPECT_FALSE(geometryOf(first)->fillIndices.empty());
		EXPECT_FALSE(geometryOf(second)->fillIndices.empty());
		EXPECT_FALSE(geometryOf(first)->outline.empty());
		EXPECT_FALSE(geometryOf(second)->outline.empty());

		// A built wall is drawn with height, not here; the blueprint beside it keeps its band and outline.
		world.setSegmentState(first, FoundationState::Built);
		cache.refresh(world, {});
		EXPECT_EQ(geometryOf(first), nullptr);
		ASSERT_NE(geometryOf(second), nullptr);
		EXPECT_FALSE(geometryOf(second)->outline.empty());
	}

	TEST_F(CommittedGeometryCacheTest, GraphWithoutAViewDrawsAsRejected) {
		// A built room whose wall view could not be built: it draws flat as a rejected graph, centrelines and its opening,
		// and goes back to the views once they can draw it.
		const SegmentId north = wall({0, 0}, {4000, 0}, FoundationState::Built);
		const SegmentId east = wall({4000, 0}, {4000, 3000}, FoundationState::Built);
		const construction::OpeningId door = world.addOpening(north, 0.5F, "Door", "Wood");
		ASSERT_NE(door, construction::kInvalidOpening);
		world.setOpeningState(door, FoundationState::Built);

		cache.refresh(world, {});
		EXPECT_TRUE(cache.fallbackCenterlines().empty());
		EXPECT_TRUE(cache.openings().empty()) << "an opening on a built wall draws with the wall view";

		const std::vector<SegmentId> undrawable{north, east};
		cache.refresh(world, undrawable);
		EXPECT_EQ(cache.fallbackCenterlines().size(), 2u);
		EXPECT_EQ(cache.openings().size(), 1u);
		EXPECT_TRUE(cache.flatWalls().empty());

		cache.refresh(world, {});
		EXPECT_TRUE(cache.fallbackCenterlines().empty());
		EXPECT_TRUE(cache.openings().empty());
	}

} // namespace
