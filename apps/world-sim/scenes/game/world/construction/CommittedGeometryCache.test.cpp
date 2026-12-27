#include "scenes/game/world/construction/CommittedGeometryCache.h"
#include <construction/ConstructionPoints.test.h>
#include <construction/CourtyardFloor.test.h>

#include <assets/ConstructionRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <ecs/PlaceRounding.test.h>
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

		SegmentId wall(Vec2i64 from, Vec2i64 to, FoundationState state) {
			const construction::SegmentCommitResult result =
				world.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, world.version());
			EXPECT_TRUE(result.ok());
			world.setSegmentState(result.id, state);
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
				construction::test::commitFoundation(world, construction::test::points(geometry::Ring{least, {most.x, least.y}, most, {least.x, most.y}}), "Wood");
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

		ConstructionWorld	   world;
		CommittedGeometryCache cache;
	};

	TEST_F(CommittedGeometryCacheTest, OnlyWallsWithNoViewDrawFlat) {
		// The wall views draw every wall and opening, blueprint or built, a leg too short for its corner included.
		const SegmentId north = wall({0, 0}, {4000, 0}, FoundationState::Blueprint);
		const SegmentId east = wall({4000, 0}, {4000, 50}, FoundationState::Blueprint);
		ASSERT_NE(world.addOpening(north, 0.5F, "Window", "Wood", "Regular"), construction::kInvalidOpening);
		const SegmentId apart = wall({10000, 0}, {13000, 0}, FoundationState::Built);
		ASSERT_NE(world.addOpening(apart, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
		cache.refresh(world, {}, stepAt(24.0F));
		EXPECT_TRUE(cache.fallbackCenterlines().empty());
		EXPECT_TRUE(cache.openings().empty());

		// Walls whose wall view could not be built draw flat, centrelines and openings, and no other wall does.
		const std::vector<SegmentId> undrawable{north, east};
		cache.refresh(world, undrawable, stepAt(24.0F));
		EXPECT_EQ(cache.fallbackCenterlines().size(), 2u);
		ASSERT_EQ(cache.openings().size(), 1u);
		EXPECT_TRUE(cache.openings().front().window);
		EXPECT_FALSE(cache.openings().front().built);

		// They go back to the views once those can draw them.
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
			if (alongY <= ecs::test::kPlaceRoundingMeters) {
				++lowerEdges;
				EXPECT_NEAR(alongX, 9.0F, ecs::test::kPlaceRoundingMeters);
				EXPECT_NEAR(line[0].y, 7.053F, ecs::test::kPlaceRoundingMeters);
			} else {
				++endLines;
				EXPECT_LE(alongX, ecs::test::kPlaceRoundingMeters);
				EXPECT_NEAR(alongY, 0.053F, 1e-4F);
				EXPECT_NEAR(std::min(line[0].y, line[1].y), 7.0F, ecs::test::kPlaceRoundingMeters);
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
		const construction::CommitResult result = construction::test::commitFoundation(world, construction::test::points(ring), "Wood");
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
			return geometry::pointInPolygon(quantized, construction::test::millimeters(record->ring)) != geometry::PointInPolygon::Outside;
		};
		for (std::size_t index = 0; index + 2 < geometry->fillIndices.size(); index += 3) {
			const cedar::Vec2 first = geometry->fillVertices[geometry->fillIndices[index]];
			const cedar::Vec2 second = geometry->fillVertices[geometry->fillIndices[index + 1]];
			const cedar::Vec2 third = geometry->fillVertices[geometry->fillIndices[index + 2]];
			EXPECT_TRUE(inFloor(first) && inFloor(second) && inFloor(third));
			EXPECT_TRUE(inFloor({(first.x + second.x + third.x) / 3.0F, (first.y + second.y + third.y) / 3.0F}));
		}
	}

	// A floor with a hole, not built, and the part of a built one coming off round its hole: each hands over the hole to
	// outline, and fills nothing in it. The step shows below the hole's north side as below the floor's south.
	TEST_F(CommittedGeometryCacheTest, HolesAreOutlinedAndLeftOpen) {
		const geometry::RegionPolygon	 region{construction::test::kCourtyardOutline, {construction::test::kCourtyardOpen}};
		const construction::FoundationId blueprint = foundation({0, 0}, {12000, 12000}, FoundationState::Blueprint);
		ASSERT_EQ(world.reshapeFoundation(blueprint, construction::test::landingFrame(), region), construction::CommitStatus::Ok);
		const auto expectOpen = [](const auto& geometry, double& area) {
			area = 0.0;
			ASSERT_EQ(geometry.holes.size(), 1U);
			EXPECT_EQ(geometry.holes.front().size(), 4U);
			for (std::size_t index = 0; index + 2 < geometry.fillIndices.size(); index += 3) {
				const cedar::Vec2 first = geometry.fillVertices[geometry.fillIndices[index]];
				const cedar::Vec2 second = geometry.fillVertices[geometry.fillIndices[index + 1]];
				const cedar::Vec2 third = geometry.fillVertices[geometry.fillIndices[index + 2]];
				area +=
					std::abs(static_cast<double>((second.x - first.x) * (third.y - first.y) - (third.x - first.x) * (second.y - first.y))) *
					0.5;
				const cedar::Vec2 centre{(first.x + second.x + third.x) / 3.0F, (first.y + second.y + third.y) / 3.0F};
				EXPECT_FALSE(centre.x > 4.0F && centre.x < 8.0F && centre.y > 4.0F && centre.y < 8.0F) << centre.x << ", " << centre.y;
			}
		};
		cache.refresh(world, {}, stepAt(24.0F));
		const FoundationGeom* geometry = foundationGeometry(blueprint);
		ASSERT_NE(geometry, nullptr);
		double area = 0.0;
		expectOpen(*geometry, area);
		EXPECT_NEAR(area, 128.0, 0.1);
		EXPECT_EQ(geometry->stepLines.size(), 4U) << "three below the south edge, and one across the hole, whose sides are outline already";
		EXPECT_EQ(std::ranges::count_if(geometry->stepLines, [](const auto& line) { return line[0].y < 5.0F; }), 1);

		world.setState(blueprint, FoundationState::Built);
		ASSERT_TRUE(
			world
				.commitRemoval(
					blueprint,
					construction::test::landingFrame(),
					geometry::RegionPolygon{construction::test::boxRing({2000, 0}, {12000, 12000}), {construction::test::kCourtyardOpen}},
					construction::test::boxRing({0, 0}, {2000, 12000})
				)
				.ok()
		);
		cache.refresh(world, {}, stepAt(24.0F));
		ASSERT_EQ(cache.removals().size(), 1U);
		expectOpen(cache.removals().front(), area);
		EXPECT_NEAR(area, 104.0, 0.1);
	}

} // namespace
