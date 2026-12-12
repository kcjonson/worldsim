#include "scenes/game/world/construction/CommittedGeometryCache.h"

#include <assets/ConstructionRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <predicates/Predicates.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace {

	using construction::ConstructionWorld;
	using construction::FoundationState;
	using construction::SegmentId;
	using geometry::Vec2i64;
	using world_sim::CommittedGeometryCache;
	using world_sim::FlatWallGeom;
	using world_sim::FoundationGeom;

	std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	class CommittedGeometryCacheTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load(constructionConfigFolder()));
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(test_support::repoRoot() / "assets" / "config", "rendering/view.xml"));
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

		// The step inputs of a camera at `pixelsPerMeter`, under the shipped configs.
		static world_sim::FoundationStepInputs stepAt(float pixelsPerMeter) {
			const assets::GameViewConfig& view = assets::GameViewConfig::Get();
			return {
				.detailLevel = assets::detailLevelFor(view.config().walls.detailLevels, pixelsPerMeter),
				.viewRevision = view.revision(),
				.foundationHeightMeters = assets::ConstructionRegistry::Get().constraints().foundationHeightMeters,
			};
		}

		construction::FoundationId foundation(Vec2i64 least, Vec2i64 most, FoundationState state) {
			const construction::CommitResult result =
				world.commitFoundation(geometry::Ring{least, {most.x, least.y}, most, {least.x, most.y}}, "Wood");
			EXPECT_TRUE(result.ok());
			world.setState(result.id, state);
			return result.id;
		}

		const FoundationGeom* foundationGeometry(construction::FoundationId id) const {
			for (const FoundationGeom& geometry : cache.foundations()) {
				if (geometry.id == id) {
					return &geometry;
				}
			}
			return nullptr;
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

		cache.refresh(world, {}, stepAt(24.0F));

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
		cache.refresh(world, {}, stepAt(24.0F));
		EXPECT_EQ(geometryOf(first), nullptr);
		ASSERT_NE(geometryOf(second), nullptr);
		EXPECT_FALSE(geometryOf(second)->outline.empty());
	}

	TEST_F(CommittedGeometryCacheTest, GraphWithoutAViewDrawsAsRejected) {
		// A built room whose wall view could not be built: it draws flat as a rejected graph, centrelines and its opening,
		// and goes back to the views once they can draw it.
		const SegmentId north = wall({0, 0}, {4000, 0}, FoundationState::Built);
		const SegmentId east = wall({4000, 0}, {4000, 3000}, FoundationState::Built);
		const construction::OpeningId door = world.addOpening(north, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		world.setOpeningState(door, FoundationState::Built);

		cache.refresh(world, {}, stepAt(24.0F));
		EXPECT_TRUE(cache.fallbackCenterlines().empty());
		EXPECT_TRUE(cache.openings().empty()) << "an opening on a built wall draws with the wall view";

		const std::vector<SegmentId> undrawable{north, east};
		cache.refresh(world, undrawable, stepAt(24.0F));
		EXPECT_EQ(cache.fallbackCenterlines().size(), 2u);
		EXPECT_EQ(cache.openings().size(), 1u);
		EXPECT_TRUE(cache.flatWalls().empty());

		cache.refresh(world, {}, stepAt(24.0F));
		EXPECT_TRUE(cache.fallbackCenterlines().empty());
		EXPECT_TRUE(cache.openings().empty());
	}

	TEST_F(CommittedGeometryCacheTest, BlueprintStepLines) {
		// A 9 by 7 m blueprint: below its south edge (y 7) the step's lower edge and the two short lines at its ends.
		const construction::FoundationId blueprint = foundation({0, 0}, {9000, 7000}, FoundationState::Blueprint);
		cache.refresh(world, {}, stepAt(24.0F));
		const FoundationGeom* geometry = foundationGeometry(blueprint);
		ASSERT_NE(geometry, nullptr);
		ASSERT_EQ(geometry->stepLines.size(), 3U);
		int lowerEdges = 0;
		int endLines = 0;
		for (const auto& line : geometry->stepLines) {
			const float alongX = std::abs(line[1].x - line[0].x);
			const float alongY = std::abs(line[1].y - line[0].y);
			if (alongY == 0.0F) {
				++lowerEdges;
				EXPECT_NEAR(alongX, 9.0F, 1e-4F);
				EXPECT_NEAR(line[0].y, 7.053F, 1e-4F);
			} else {
				++endLines;
				EXPECT_EQ(alongX, 0.0F);
				EXPECT_NEAR(alongY, 0.053F, 1e-4F);
				EXPECT_NEAR(std::min(line[0].y, line[1].y), 7.0F, 1e-4F);
			}
		}
		EXPECT_EQ(lowerEdges, 1);
		EXPECT_EQ(endLines, 2);

		// A zoom within the 24 level finds nothing again; one to the 16 level finds the lines once; at 8, where a face
		// is under a pixel, there are none.
		const std::uint64_t builds = cache.stepLineBuilds();
		cache.refresh(world, {}, stepAt(30.0F));
		EXPECT_EQ(cache.stepLineBuilds(), builds);
		cache.refresh(world, {}, stepAt(16.0F));
		EXPECT_EQ(cache.stepLineBuilds(), builds + 1);
		cache.refresh(world, {}, stepAt(17.0F));
		EXPECT_EQ(cache.stepLineBuilds(), builds + 1);
		cache.refresh(world, {}, stepAt(8.0F));
		EXPECT_TRUE(foundationGeometry(blueprint)->stepLines.empty());

		// A built floor against its south edge covers the face, and is itself not in the flat drawing.
		const construction::FoundationId built = foundation({0, 7000}, {9000, 12000}, FoundationState::Built);
		cache.refresh(world, {}, stepAt(24.0F));
		ASSERT_NE(foundationGeometry(blueprint), nullptr);
		EXPECT_TRUE(foundationGeometry(blueprint)->stepLines.empty());
		EXPECT_EQ(foundationGeometry(built), nullptr);
		EXPECT_EQ(cache.foundations().size(), 1U);
	}

	TEST_F(CommittedGeometryCacheTest, BlueprintFillIsTheFloorOnly) {
		// An L, so the fill is a real tessellation: every triangle's corners and centre lie on or in the ring, none in
		// the step's face below a south edge.
		const geometry::Ring			   ring{{0, 0}, {9000, 0}, {9000, 4000}, {5000, 4000}, {5000, 7000}, {0, 7000}};
		const construction::CommitResult result = world.commitFoundation(ring, "Wood");
		ASSERT_TRUE(result.ok());
		cache.refresh(world, {}, stepAt(24.0F));
		const FoundationGeom* geometry = foundationGeometry(result.id);
		ASSERT_NE(geometry, nullptr);
		ASSERT_FALSE(geometry->stepLines.empty());
		ASSERT_GE(geometry->fillIndices.size(), 3U);
		const construction::Foundation* record = world.get(result.id);
		ASSERT_NE(record, nullptr);
		const auto inFloor = [&](cedar::Vec2 point) {
			const Vec2i64 quantized{std::llround(static_cast<double>(point.x) * 1000.0), std::llround(static_cast<double>(point.y) * 1000.0)};
			return geometry::pointInPolygon(quantized, record->ring) != geometry::PointInPolygon::Outside;
		};
		for (std::size_t index = 0; index + 2 < geometry->fillIndices.size(); index += 3) {
			const cedar::Vec2 first = geometry->fillVertices[geometry->fillIndices[index]];
			const cedar::Vec2 second = geometry->fillVertices[geometry->fillIndices[index + 1]];
			const cedar::Vec2 third = geometry->fillVertices[geometry->fillIndices[index + 2]];
			EXPECT_TRUE(inFloor(first) && inFloor(second) && inFloor(third));
			EXPECT_TRUE(inFloor({(first.x + second.x + third.x) / 3.0F, (first.y + second.y + third.y) / 3.0F}));
		}
	}

} // namespace
