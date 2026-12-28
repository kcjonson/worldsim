#include "ConstructionSystem.h"
#include <construction/ConstructionPoints.test.h>
#include <construction/CourtyardFloor.test.h>

#include "../GoalTaskRegistry.h"
#include "../ShippedConfig.test.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>

#include <construction/BuilderSpots.h>
#include <construction/ConstructionWorld.h>

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <predicates/Predicates.h>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <limits>
#include <string>
#include <tuple>
#include <vector>
#include <ecs/LandingPoints.test.h>
#include <ecs/PlaceRounding.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;
using ecs::test::kPlaceRoundingMeters;

using namespace ecs;

namespace {
	StructureBlueprint makeBlueprint(StructureBlueprint::BuildPhase phase) {
		StructureBlueprint bp;
		bp.phase = phase;
		bp.required = {{"Wood", 100}};
		bp.workTotal = 50.0F;
		return bp;
	}

	size_t countOfType(const std::vector<const GoalTask*>& goals, GoalType type) {
		return static_cast<size_t>(std::count_if(goals.begin(), goals.end(), [type](const GoalTask* g) { return g->type == type; }));
	}
} // namespace

// ============================================================================
// decideConstructionPhase: the pure phase-decision + goal-emission logic.
// One measured fact each: footprint clear?, nothing left to carry off?, materials complete?
// ============================================================================

TEST(ConstructionSystemTests, BlockedFootprintStaysClearingAndHoldsTheMaterials) {
	auto bp = makeBlueprint(StructureBlueprint::BuildPhase::Clearing);
	auto decision = decideConstructionPhase(bp, /*footprintClear=*/false, /*footprintBare=*/true, /*materialsComplete=*/false);

	EXPECT_EQ(decision.nextPhase, StructureBlueprint::BuildPhase::Clearing);
	EXPECT_TRUE(decision.materialsHeld);
	EXPECT_FALSE(decision.emitMaterialGoals);
	EXPECT_FALSE(decision.emitBuildGoal);
}

TEST(ConstructionSystemTests, ClearSiteAdvancesToAwaitingMaterialsAndEmitsMaterialGoals) {
	// A blueprint with a clear site but outstanding materials advances to AwaitingMaterials.
	auto bp = makeBlueprint(StructureBlueprint::BuildPhase::Clearing);
	auto decision = decideConstructionPhase(bp, /*footprintClear=*/true, /*footprintBare=*/true, /*materialsComplete=*/false);

	EXPECT_EQ(decision.nextPhase, StructureBlueprint::BuildPhase::AwaitingMaterials);
	EXPECT_FALSE(decision.materialsHeld);
	EXPECT_TRUE(decision.emitMaterialGoals);
	EXPECT_FALSE(decision.emitBuildGoal);
}

TEST(ConstructionSystemTests, DeliveredEqualsRequiredAdvancesToUnderConstructionAndEmitsBuild) {
	// Clear site, materials complete -> UnderConstruction, emit a Build goal.
	auto bp = makeBlueprint(StructureBlueprint::BuildPhase::AwaitingMaterials);
	auto decision = decideConstructionPhase(bp, /*footprintClear=*/true, /*footprintBare=*/true, /*materialsComplete=*/true);

	EXPECT_EQ(decision.nextPhase, StructureBlueprint::BuildPhase::UnderConstruction);
	EXPECT_FALSE(decision.materialsHeld);
	EXPECT_FALSE(decision.emitMaterialGoals);
	EXPECT_TRUE(decision.emitBuildGoal);
}

TEST(ConstructionSystemTests, SomethingLeftToCarryOffHoldsBuildingAloneAndNotTheMaterials) {
	auto bp = makeBlueprint(StructureBlueprint::BuildPhase::Clearing);
	auto decision = decideConstructionPhase(bp, /*footprintClear=*/true, /*footprintBare=*/false, /*materialsComplete=*/false);
	EXPECT_EQ(decision.nextPhase, StructureBlueprint::BuildPhase::AwaitingMaterials);
	EXPECT_TRUE(decision.emitMaterialGoals);

	bp = makeBlueprint(StructureBlueprint::BuildPhase::AwaitingMaterials);
	decision = decideConstructionPhase(bp, /*footprintClear=*/true, /*footprintBare=*/false, /*materialsComplete=*/true);
	EXPECT_EQ(decision.nextPhase, StructureBlueprint::BuildPhase::AwaitingMaterials);
	EXPECT_FALSE(decision.emitBuildGoal);
}

TEST(ConstructionSystemTests, CompletePhaseEmitsNothing) {
	auto bp = makeBlueprint(StructureBlueprint::BuildPhase::Complete);
	auto decision = decideConstructionPhase(bp, /*footprintClear=*/true, /*footprintBare=*/true, /*materialsComplete=*/true);

	EXPECT_EQ(decision.nextPhase, StructureBlueprint::BuildPhase::Complete);
	EXPECT_FALSE(decision.materialsHeld);
	EXPECT_FALSE(decision.emitMaterialGoals);
	EXPECT_FALSE(decision.emitBuildGoal);
}

TEST(ConstructionSystemTests, ClearingGateTakesPriorityOverMaterials) {
	// Even with materials complete, a blocked footprint keeps the blueprint Clearing:
	// the clear gate is checked first.
	auto bp = makeBlueprint(StructureBlueprint::BuildPhase::Clearing);
	auto decision = decideConstructionPhase(bp, /*footprintClear=*/false, /*footprintBare=*/true, /*materialsComplete=*/true);

	EXPECT_EQ(decision.nextPhase, StructureBlueprint::BuildPhase::Clearing);
	EXPECT_TRUE(decision.materialsHeld);
	EXPECT_FALSE(decision.emitBuildGoal);
}

TEST(ConstructionSystemTests, AnArrivalWhileAwaitingMaterialsHoldsThemWithoutGoingBackToClearing) {
	auto bp = makeBlueprint(StructureBlueprint::BuildPhase::AwaitingMaterials);
	auto decision = decideConstructionPhase(bp, /*footprintClear=*/false, /*footprintBare=*/true, /*materialsComplete=*/false);

	EXPECT_EQ(decision.nextPhase, StructureBlueprint::BuildPhase::AwaitingMaterials);
	EXPECT_TRUE(decision.materialsHeld);
	EXPECT_FALSE(decision.emitMaterialGoals);
	EXPECT_FALSE(decision.emitBuildGoal);
}

namespace {
	// A footprint read and answered in metres from the landing, as these cases are written.
	struct MetersFootprint {
		explicit MetersFootprint(const geometry::Ring& millimeters)
			: bounds(construction::test::points(millimeters)),
			  ring(millimeters),
			  min(world::offset(kLanding, bounds.frame.point(bounds.lowest))),
			  max(world::offset(kLanding, bounds.frame.point(bounds.highest))) {}
		[[nodiscard]] bool		contains(glm::vec2 meters) const { return bounds.contains(kLanding + meters); }
		[[nodiscard]] glm::vec2 nearestOutside(glm::vec2 meters, float margin) const {
			return world::offset(kLanding, bounds.nearestOutside(kLanding + meters, margin));
		}

		FootprintBounds bounds;
		geometry::Ring	ring;
		glm::vec2		min;
		glm::vec2		max;
	};
} // namespace

// An L's notch lies inside its bounding box but is not footprint; the ring's boundary is.
TEST(FootprintBoundsTests, AnLsNotchIsOutsideItsFootprint) {
	const MetersFootprint footprint{geometry::Ring{{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}}};
	EXPECT_LE(glm::distance(footprint.min, glm::vec2(0.0F, 0.0F)), kPlaceRoundingMeters);
	EXPECT_LE(glm::distance(footprint.max, glm::vec2(8.0F, 8.0F)), kPlaceRoundingMeters);
	EXPECT_TRUE(footprint.contains({2.0F, 6.0F}));
	EXPECT_TRUE(footprint.contains({6.0F, 2.0F}));
	EXPECT_TRUE(footprint.contains({6.0F, 4.0F - kPlaceRoundingMeters})) << "at the inner edge";
	EXPECT_FALSE(footprint.contains({6.0F, 4.0F + kPlaceRoundingMeters})) << "just past it";
	EXPECT_FALSE(footprint.contains({6.0F, 6.0F}));
	EXPECT_TRUE(footprint.bounds.contains(footprint.bounds.interiorPoint()));
	EXPECT_EQ(footprint.bounds.nearestOutside(fromLanding(6.0F, 6.0F), 0.5F), fromLanding(6.0F, 6.0F)) << "already outside";
}

TEST(FootprintBoundsTests, MetersToEdgeIsToTheNearestOutlineOrHole) {
	const FootprintBounds bounds(
		construction::test::points(geometry::Ring{{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}}),
		std::vector<world::PointRing>{construction::test::points(geometry::Ring{{3000, 3000}, {3000, 5000}, {5000, 5000}, {5000, 3000}})}
	);
	EXPECT_NEAR(bounds.metersToEdge(fromLanding(0.1F, 4.0F)), 0.1F, 2.0F * kPlaceRoundingMeters);
	EXPECT_NEAR(bounds.metersToEdge(fromLanding(-0.7F, 4.0F)), 0.7F, 2.0F * kPlaceRoundingMeters) << "outside";
	EXPECT_NEAR(bounds.metersToEdge(fromLanding(2.6F, 4.0F)), 0.4F, 2.0F * kPlaceRoundingMeters) << "by the hole";
}

// A point just outside the edge, where a felled trunk standing over it lies, is pushed the margin out too: a pile
// dropped there would otherwise lie across the edge, under a wall along it. One the margin out stays.
TEST(FootprintBoundsTests, NearestOutsideTakesAPointJustOutsideTheMarginOut) {
	const MetersFootprint footprint{geometry::Ring{{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}}};
	const glm::vec2		  out = footprint.nearestOutside({8.1F, 4.0F}, 0.5F);
	EXPECT_NEAR(out.x, 8.5F, kPlaceRoundingMeters);
	EXPECT_NEAR(out.y, 4.0F, kPlaceRoundingMeters);
	EXPECT_EQ(footprint.bounds.nearestOutside(fromLanding(8.6F, 4.0F), 0.5F), fromLanding(8.6F, 4.0F));
}

// A courtyard is not footprint, and out of the floor its edge is as near a way as the outline's, wherever it stands.
TEST(FootprintBoundsTests, ACourtyardIsOutsideTheFootprintAndAWayOutOfIt) {
	for (const world::test::TestPlace& place : world::test::kTestPlaces) {
		SCOPED_TRACE(place.name);
		const world::Frame	   frame = world::Frame::at(construction::test::buildableAt(place));
		const world::PointRing outline = frame.ring(construction::test::kCourtyardOutline);
		const FootprintBounds  footprint{outline, std::vector<world::PointRing>{frame.ring(construction::test::kCourtyardOpen)}};
		const auto			   at = [&](double x, double y) {
			return frame.point(glm::dvec2(x, y));
		};
		EXPECT_TRUE(footprint.contains(at(2.0, 6.0)));
		EXPECT_TRUE(footprint.contains(at(3.99, 6.0)));
		EXPECT_FALSE(footprint.contains(at(4.01, 6.0)));
		EXPECT_FALSE(footprint.contains(at(6.0, 6.0)));
		EXPECT_TRUE(footprint.contains(footprint.interiorPoint()));

		const auto expectOut = [&](glm::dvec2 from, glm::dvec2 to) {
			EXPECT_LE(world::distanceMeters(footprint.nearestOutside(frame.point(from), 0.5F), frame.point(to)), kPlaceRoundingMeters)
				<< "from " << from.x << ", " << from.y;
		};
		expectOut({3.0, 6.0}, {4.5, 6.0});
		expectOut({1.0, 6.0}, {-0.5, 6.0});
		expectOut({4.1, 6.0}, {4.5, 6.0});
		expectOut({6.0, 9.0}, {6.0, 7.5});
		expectOut({6.0, 6.0}, {6.0, 6.0});

		// Across a hole narrower than the margin is floor again, so the way out is past the outline.
		const FootprintBounds slotted{
			outline, std::vector<world::PointRing>{frame.ring({{5850, 5850}, {5850, 6150}, {6150, 6150}, {6150, 5850}})}
		};
		EXPECT_LE(world::distanceMeters(slotted.nearestOutside(at(5.5, 6.0), 0.5F), at(-0.5, 6.0)), kPlaceRoundingMeters);

		EXPECT_TRUE(footprint.sameOutline(footprint));
		EXPECT_FALSE(footprint.sameOutline(slotted));
		EXPECT_FALSE(footprint.sameOutline(FootprintBounds{outline}));
	}
}

// Out of a long diagonal strip, a point goes across the strip's near side, not to its bounding box's edge.
TEST(FootprintBoundsTests, NearestOutsideADiagonalStripCrossesItsNearSide) {
	const MetersFootprint footprint{geometry::Ring{{0, 0}, {2000, 0}, {22000, 20000}, {20000, 20000}}};
	const glm::vec2		  inside{11.0F, 10.0F};
	ASSERT_TRUE(footprint.contains(inside));
	const glm::vec2 out = footprint.nearestOutside(inside, 0.5F);
	EXPECT_FALSE(footprint.contains(out)) << "at (" << out.x << ", " << out.y << ")";
	EXPECT_LT(glm::distance(out, inside), 1.3F) << "the strip is two metres wide across x, about 1.4 across its edges";
}

// A notch narrower than the margin: past the nearest edge is back on the floor, so the next edge is taken.
TEST(FootprintBoundsTests, NearestOutsideSkipsAnEdgeWhoseSpotLandsBackInside) {
	// A U whose slot is 0.4 m wide, between x 4 and 4.4, from y 2 to the top.
	const MetersFootprint footprint{geometry::Ring{{0, 0}, {8400, 0}, {8400, 8000}, {4400, 8000}, {4400, 2000}, {4000, 2000}, {4000, 8000}, {0, 8000}}};
	const glm::vec2		  inside{3.9F, 5.0F};
	const glm::vec2		  out = footprint.nearestOutside(inside, 1.0F);
	EXPECT_FALSE(footprint.contains(out)) << "at (" << out.x << ", " << out.y << ")";
}

// Just inside an L's inner corner two edges tie as nearest; the drop leaves by the corner into the notch, not across the floor.
TEST(FootprintBoundsTests, NearestOutsideNearAReflexCornerStaysNearTheCorner) {
	const MetersFootprint footprint{geometry::Ring{{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}}};
	const glm::vec2		  inside{3.9F, 3.9F};
	ASSERT_TRUE(footprint.contains(inside));
	const glm::vec2 out = footprint.nearestOutside(inside, 0.5F);
	EXPECT_FALSE(footprint.contains(out)) << "at (" << out.x << ", " << out.y << ")";
	EXPECT_LT(glm::distance(out, glm::vec2(4.0F, 4.0F)), 0.75F) << "at (" << out.x << ", " << out.y << ")";
}

TEST(FootprintBoundsTests, NearestOutsideFromOtherSpotsOnTheFloor) {
	const MetersFootprint footprint{geometry::Ring{{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}}};
	const auto			  expectOutsideNear = [&](glm::vec2 from, float within, const char* what) {
		ASSERT_TRUE(footprint.contains(from)) << what;
		const glm::vec2 out = footprint.nearestOutside(from, 0.5F);
		EXPECT_FALSE(footprint.contains(out)) << what << " at (" << out.x << ", " << out.y << ")";
		EXPECT_LT(glm::distance(out, from), within) << what << " at (" << out.x << ", " << out.y << ")";
	};
	expectOutsideNear({0.2F, 4.0F}, 1.0F, "near the west edge");
	expectOutsideNear({6.0F, 4.0F - kPlaceRoundingMeters}, 1.0F, "at the inner edge");
	expectOutsideNear({8.0F, 0.0F}, 1.0F, "on a convex vertex");
	expectOutsideNear({1.0F, 1.0F}, 1.6F, "near the outer corner");
}

TEST(FootprintBoundsTests, NearestOutsideIsTheSameForAClockwiseRing) {
	const MetersFootprint counterClockwise{geometry::Ring{{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}}};
	const MetersFootprint clockwise{geometry::Ring{{0, 8000}, {4000, 8000}, {4000, 4000}, {8000, 4000}, {8000, 0}, {0, 0}}};
	for (const glm::vec2 from : {glm::vec2{3.9F, 3.9F}, glm::vec2{1.0F, 1.0F}, glm::vec2{6.0F, 2.0F}}) {
		EXPECT_EQ(clockwise.nearestOutside(from, 0.5F), counterClockwise.nearestOutside(from, 0.5F)) << from.x << ", " << from.y;
	}
}

// Where the nearest spot is a reflex vertex and the position lies on the line of one of its edges, the drop still goes
// into the notch, not along that edge to the far side of the ring.
TEST(FootprintBoundsTests, NearestOutsideOnTheLineOfAReflexCornersEdgeGoesIntoTheNotch) {
	const MetersFootprint footprint{geometry::Ring{{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}}};
	for (const glm::vec2 from : {glm::vec2{4.0F, 3.999F}, glm::vec2{3.999F, 4.0F}, glm::vec2{4.0F, 4.0F}}) {
		ASSERT_TRUE(footprint.contains(from));
		const glm::vec2 out = footprint.nearestOutside(from, 0.5F);
		EXPECT_FALSE(footprint.contains(out)) << "from (" << from.x << ", " << from.y << ") at (" << out.x << ", " << out.y << ")";
		EXPECT_LT(glm::distance(out, glm::vec2(4.0F, 4.0F)), 0.75F) << "from (" << from.x << ", " << from.y << ") at (" << out.x << ", " << out.y << ")";
	}
	const glm::vec2 corner = footprint.nearestOutside({4.0F, 4.0F}, 0.5F);
	EXPECT_NEAR(corner.x, 4.0F + 0.5F * 0.70710678F, 0.002F);
	EXPECT_NEAR(corner.y, 4.0F + 0.5F * 0.70710678F, 0.002F);
}

namespace {
	// Positions in a ring: an eighth-metre grid (which lands on edges and on whole-metre vertices) and the
	// 5 by 5 millimetre neighbourhood of every vertex.
	std::vector<glm::vec2> positionsInside(const MetersFootprint& footprint) {
		std::vector<glm::vec2> positions;
		const auto			   keep = [&](glm::vec2 candidate) {
			  if (footprint.contains(candidate)) {
				  positions.push_back(candidate);
			  }
		};
		for (float y = footprint.min.y; y <= footprint.max.y; y += 0.125F) {
			for (float x = footprint.min.x; x <= footprint.max.x; x += 0.125F) {
				keep({x, y});
			}
		}
		for (const geometry::Vec2i64& vertex : footprint.ring) {
			for (std::int64_t offsetY = -2; offsetY <= 2; ++offsetY) {
				for (std::int64_t offsetX = -2; offsetX <= 2; ++offsetX) {
					const auto meters = geometry::dequantize({vertex.x + offsetX, vertex.y + offsetY});
					keep({meters.x, meters.y});
				}
			}
		}
		return positions;
	}

	double metersToBoundary(const MetersFootprint& footprint, glm::vec2 position) {
		const geometry::Vec2i64 point = geometry::quantize({position.x, position.y});
		double					nearestMm = std::numeric_limits<double>::max();
		for (std::size_t index = 0; index < footprint.ring.size(); ++index) {
			const auto nearest = geometry::closestOnSegment(point, footprint.ring[index], footprint.ring[(index + 1) % footprint.ring.size()]);
			nearestMm = std::min(nearestMm, nearest.distanceMm);
		}
		return nearestMm / static_cast<double>(geometry::kMillimetersPerMeter);
	}
} // namespace

// Wherever in a ring a thing lies, it is set down outside the ring, no farther than the boundary plus the margin.
TEST(FootprintBoundsTests, NearestOutsideIsOutsideAndNearForEveryPositionInEveryShape) {
	const std::vector<std::pair<const char*, geometry::Ring>> shapes{
		{"L", {{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}}},
		{"U", {{0, 0}, {9000, 0}, {9000, 8000}, {6000, 8000}, {6000, 3000}, {3000, 3000}, {3000, 8000}, {0, 8000}}},
		{"T", {{3000, 0}, {6000, 0}, {6000, 5000}, {9000, 5000}, {9000, 8000}, {0, 8000}, {0, 5000}, {3000, 5000}}},
		{"plus", {{3000, 0}, {6000, 0}, {6000, 3000}, {9000, 3000}, {9000, 6000}, {6000, 6000}, {6000, 9000}, {3000, 9000}, {3000, 6000}, {0, 6000}, {0, 3000}, {3000, 3000}}},
	};
	std::size_t checked = 0;
	for (const auto& [name, ring] : shapes) {
		const MetersFootprint footprint{ring};
		const auto			  positions = positionsInside(footprint);
		ASSERT_GT(positions.size(), 1000U) << name;
		for (const float margin : {0.1F, 0.5F, 1.0F}) {
			for (const glm::vec2 from : positions) {
				const glm::vec2 out = footprint.nearestOutside(from, margin);
				++checked;
				ASSERT_FALSE(footprint.contains(out)) << name << " margin " << margin << " from (" << from.x << ", " << from.y << ") at (" << out.x << ", " << out.y << ")";
				const double limit = metersToBoundary(footprint, from) + static_cast<double>(margin) + 0.01;
				ASSERT_LE(static_cast<double>(glm::distance(out, from)), limit)
					<< name << " margin " << margin << " from (" << from.x << ", " << from.y << ") at (" << out.x << ", " << out.y << ")";
			}
		}
	}
	EXPECT_GT(checked, 10000U);
}

// A slot narrower than the margin leaves no spot beside the nearest edge; every position still ends up outside.
TEST(FootprintBoundsTests, NearestOutsideIsOutsideForEveryPositionAroundASlotNarrowerThanTheMargin) {
	const MetersFootprint footprint{geometry::Ring{{0, 0}, {8400, 0}, {8400, 8000}, {4400, 8000}, {4400, 2000}, {4000, 2000}, {4000, 8000}, {0, 8000}}};
	for (const glm::vec2 from : positionsInside(footprint)) {
		const glm::vec2 out = footprint.nearestOutside(from, 1.0F);
		ASSERT_FALSE(footprint.contains(out)) << "from (" << from.x << ", " << from.y << ") at (" << out.x << ", " << out.y << ")";
	}
}

// ============================================================================
// Goal-graph emission: drive the live update() path against a real
// GoalTaskRegistry and assert the umbrella + per-material children coexist.
//
// This is the regression the pure-helper tests above cannot catch: before the
// umbrella refactor, each material's parent-less Harvest and Haul goals (plus a
// second material's) collided on the registry's single-top-level-goal-per-
// destination guard and clobbered each other. With the umbrella, every phase
// goal is a child and the whole set coexists, and survives repeated refreshes.
// ============================================================================

namespace {
	class ConstructionGoalEmissionTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			auto& assets = assets::AssetRegistry::Get();
			assets.clearDefinitions();

			// Two distinct materials so the multi-material collision is exercised. Both must have
			// non-zero defNameIds or requestMaterials skips them. Wood carries the real 2.5 kg
			// mass so the per-trip harvest bound (carryCapacityKg / mass) is the game's 14, and a
			// 40 stack size so a colonist's backpack holds more than one trip's worth.
			for (const char* name : {"Wood", "Stone"}) {
				assets::AssetDefinition def;
				def.defName = name;
				def.label = name;
				assets::ItemProperties item;
				item.massKg = std::string(name) == "Wood" ? 2.5F : 1.0F;
				item.stackSize = 40;
				def.itemProperties = item;
				assets.registerTestDefinition(std::move(def));
			}

			world = std::make_unique<World>();
			construction = &world->registerSystem<ConstructionSystem>();
			// No ConstructionWorld/placement wired: RegionClearing finds the site clear, so the
			// blueprint advances straight to AwaitingMaterials and emits material goals.
		}

		void TearDown() override {
			world.reset();
			GoalTaskRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		/// A two-material foundation blueprint that is clear of blockers but has no materials yet.
		EntityID createTwoMaterialFoundation(glm::vec2 pos = {5.0F, 7.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + pos);
			world->addComponent<Structure>(entity, Structure{StructureKind::Foundation, /*graphId=*/0});
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::Clearing;
			bp.required = {{"Wood", 30}, {"Stone", 20}};
			bp.workTotal = 100.0F;
			world->addComponent<StructureBlueprint>(entity, bp);
			return entity;
		}

		/// A clear single-material foundation whose Wood manifest exceeds one carry stack
		/// (the bug case: 313 Wood with a 99 stack size).
		EntityID createLargeWoodFoundation(uint32_t woodNeeded, glm::vec2 pos = {5.0F, 7.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + pos);
			world->addComponent<Structure>(entity, Structure{StructureKind::Foundation, /*graphId=*/0});
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::Clearing;
			bp.required = {{"Wood", woodNeeded}};
			bp.workTotal = 100.0F;
			world->addComponent<StructureBlueprint>(entity, bp);
			return entity;
		}

		/// An opening blueprint (door/window) per the F1b entity contract: starts at
		/// AwaitingMaterials (no clear phase), single-material manifest, graphId = openingId.
		EntityID createOpeningBlueprint(uint64_t openingId, glm::vec2 pos = {5.0F, 7.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + pos);
			world->addComponent<Structure>(entity, Structure{StructureKind::Opening, openingId});
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
			bp.required = {{"Wood", 10}};
			bp.workTotal = 20.0F;
			world->addComponent<StructureBlueprint>(entity, bp);
			return entity;
		}

		/// A BUILT structure (phase Complete, work fully done, manifest delivered) flagged for
		/// demolition. graphId 0 + no ConstructionWorld means the cascade gate is ungated, so its
		/// Deconstruct goal goes Available immediately. kind selects the structural role.
		EntityID createBuiltDemolishing(StructureKind kind, glm::vec2 pos = {5.0F, 7.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + pos);
			world->addComponent<Structure>(entity, Structure{kind, /*graphId=*/0});
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::Complete;
			bp.required = {{"Wood", 30}};
			bp.delivered = {{"Wood", 30}};
			bp.workTotal = 100.0F;
			bp.workDone = 100.0F;
			bp.demolishing = true;
			world->addComponent<StructureBlueprint>(entity, bp);
			return entity;
		}

		/// A colonist carrying `woodCarried` Wood in its backpack (spilled across 40-unit stacks).
		/// NeedsComponent marks it a colonist like a real one.
		EntityID createColonistCarryingWood(uint32_t woodCarried) {
			auto entity = world->createEntity();
			world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
			auto inv = Inventory::createForColonist();
			addItem(inv, "Wood", woodCarried); // 10 slots x 40 stack holds well over one trip's worth
			world->addComponent<Inventory>(entity, std::move(inv));
			return entity;
		}

		static const GoalTask* findChild(uint64_t umbrellaId, GoalType type) {
			for (const auto* g : GoalTaskRegistry::Get().getChildGoals(umbrellaId)) {
				if (g->type == type) {
					return g;
				}
			}
			return nullptr;
		}

		/// Runs the updates from one pass of ConstructionSystem to the next.
		void refresh() {
			for (std::uint32_t i = 0; i < ConstructionSystem::kUpdateFrameInterval; ++i) {
				world->update(0.016F);
			}
		}

		std::unique_ptr<World> world;
		ConstructionSystem*	   construction = nullptr;
	};
} // namespace

TEST_F(ConstructionGoalEmissionTest, TwoMaterialsEmitUmbrellaPlusAllChildrenAndSurviveSecondRefresh) {
	auto  foundation = createTwoMaterialFoundation();
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	// The blueprint advanced to AwaitingMaterials (footprint clear, materials outstanding).
	const auto* bp = world->getComponent<StructureBlueprint>(foundation);
	ASSERT_NE(bp, nullptr);
	EXPECT_EQ(bp->phase, StructureBlueprint::BuildPhase::AwaitingMaterials);

	// One umbrella (the top-level Build goal owning the destination slot), Blocked while awaiting.
	const auto* umbrella = registry.getGoalByDestination(foundation);
	ASSERT_NE(umbrella, nullptr);
	EXPECT_EQ(umbrella->type, GoalType::Build);
	EXPECT_FALSE(umbrella->parentGoalId.has_value());
	EXPECT_EQ(umbrella->status, GoalStatus::Blocked);

	// One child per material, both parented to the umbrella, coexisting; the umbrella accepts both
	// materials. Nobody knows where to get either, so each waits on a source and no cut is open.
	auto children = registry.getChildGoals(umbrella->id);
	EXPECT_EQ(countOfType(children, GoalType::Haul), 2U);
	EXPECT_EQ(countOfType(children, GoalType::Harvest), 0U);
	EXPECT_EQ(umbrella->acceptedDefNameIds.size(), 2U);
	for (const auto* child : children) {
		ASSERT_TRUE(child->parentGoalId.has_value());
		EXPECT_EQ(child->parentGoalId.value(), umbrella->id);
		EXPECT_EQ(child->destinationEntity, foundation);
		EXPECT_EQ(child->status, GoalStatus::NoSource);
	}

	// Whole owned set: 1 umbrella + 2 children.
	EXPECT_EQ(registry.goalCount(GoalOwner::ConstructionGoalSystem), 3U);

	const uint64_t umbrellaId = umbrella->id;

	// A SECOND refresh must NOT clobber any of them (the original collision bug). The umbrella id
	// is stable, and both materials still have their child.
	refresh();

	const auto* umbrella2 = registry.getGoalByDestination(foundation);
	ASSERT_NE(umbrella2, nullptr);
	EXPECT_EQ(umbrella2->id, umbrellaId) << "umbrella id must stay stable across refreshes";

	auto children2 = registry.getChildGoals(umbrellaId);
	EXPECT_EQ(countOfType(children2, GoalType::Haul), 2U) << "both materials' children must survive";
	EXPECT_EQ(registry.goalCount(GoalOwner::ConstructionGoalSystem), 3U);
}

// A foundation reshaped in place drops its goal tree; the next tick rebuilds it at the
// entity's new position and against its new manifest.
TEST_F(ConstructionGoalEmissionTest, LettingGoOfABlueprintRebuildsItsTreeFromTheNewFootprint) {
	auto  foundation = createTwoMaterialFoundation();
	auto  other = createLargeWoodFoundation(10, {40.0F, 40.0F});
	auto& registry = GoalTaskRegistry::Get();
	refresh();
	ASSERT_NE(registry.getGoalByDestination(foundation), nullptr);
	const std::size_t otherGoals = registry.getChildGoals(registry.getGoalByDestination(other)->id).size() + 1;

	construction->letGoOf(foundation);
	EXPECT_EQ(registry.getGoalByDestination(foundation), nullptr);
	EXPECT_EQ(registry.goalCount(GoalOwner::ConstructionGoalSystem), otherGoals) << "only the reset blueprint's goals go";

	// The resize moved the site and dropped Stone from the manifest.
	ecs::setPosition(*world, foundation, fromLanding(12.0F, 3.0F));
	world->getComponent<StructureBlueprint>(foundation)->required = {{"Wood", 12}};
	refresh();

	const auto* umbrella = registry.getGoalByDestination(foundation);
	ASSERT_NE(umbrella, nullptr);
	EXPECT_EQ(umbrella->destinationPosition, fromLanding(12.0F, 3.0F));
	auto children = registry.getChildGoals(umbrella->id);
	EXPECT_EQ(countOfType(children, GoalType::Haul), 1U);
	for (const auto* child : children) {
		EXPECT_EQ(child->destinationPosition, fromLanding(12.0F, 3.0F));
	}
}

// ============================================================================
// Deconstruct (work-driven demolish): a demolishing blueprint emits a top-level
// Deconstruct goal instead of nothing. With no ConstructionWorld wired the cascade
// gate is ungated, so a built structure's Deconstruct goal goes Available at once. A
// Build umbrella parked on the entity from before the demolish order is replaced.
// ============================================================================

TEST_F(ConstructionGoalEmissionTest, DemolishingBuiltStructureEmitsAvailableDeconstructGoal) {
	auto  foundation = createBuiltDemolishing(StructureKind::Foundation);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	const auto* goal = registry.getGoalByDestination(foundation);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, GoalType::Deconstruct);
	EXPECT_EQ(goal->status, GoalStatus::Available) << "no dependents (ungated) -> Deconstruct goal Available";
	EXPECT_FALSE(goal->parentGoalId.has_value()) << "the Deconstruct goal is top-level, not a child";
	EXPECT_EQ(registry.goalCount(GoalOwner::ConstructionGoalSystem), 1U) << "one Deconstruct goal, no children";
}

TEST_F(ConstructionGoalEmissionTest, NoWorkDemolishingStructureIsRemovedImmediatelyViaCallback) {
	// A demolishing blueprint with workDone <= 0 (an unbuilt blueprint, nothing to undo) can't be
	// work-deconstructed (the `<work>` guards refuse it). It must fire the deconstructed callback
	// immediately and emit NO Deconstruct goal.
	auto entity = world->createEntity();
	ecs::setPosition(*world, entity, fromLanding(1.0F, 2.0F));
	world->addComponent<Structure>(entity, Structure{StructureKind::Foundation, /*graphId=*/0});
	StructureBlueprint bp;
	bp.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
	bp.required = {{"Wood", 30}};
	bp.workTotal = 100.0F;
	bp.workDone = 0.0F; // no work invested
	bp.demolishing = true;
	world->addComponent<StructureBlueprint>(entity, bp);

	EntityID removed = kInvalidEntity;
	construction->setStructureDeconstructedCallback([&](EntityID e) { removed = e; });

	refresh();

	EXPECT_EQ(removed, entity) << "a no-work demolishing blueprint must fire the deconstructed callback";
	EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(entity), nullptr) << "no Deconstruct goal for a no-work structure";
}

TEST_F(ConstructionGoalEmissionTest, DemolishOrderReplacesAnExistingBuildUmbrella) {
	// A structure mid-build (Build umbrella + children) is then marked for demolition: the next
	// refresh must drop the Build tree and leave a single Deconstruct goal on the destination.
	auto  foundation = createTwoMaterialFoundation();
	auto& registry = GoalTaskRegistry::Get();
	refresh();
	ASSERT_EQ(registry.getGoalByDestination(foundation)->type, GoalType::Build);
	ASSERT_GT(registry.goalCount(GoalOwner::ConstructionGoalSystem), 1U);

	// Mark it demolishing with work invested so it takes the worked path (not the no-work edge).
	auto* bp = world->getComponent<StructureBlueprint>(foundation);
	bp->workDone = 10.0F;
	bp->demolishing = true;
	refresh();

	const auto* goal = registry.getGoalByDestination(foundation);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, GoalType::Deconstruct) << "Build umbrella replaced by a Deconstruct goal";
	EXPECT_EQ(registry.goalCount(GoalOwner::ConstructionGoalSystem), 1U) << "Build children gone, only the Deconstruct goal";
}

TEST_F(ConstructionGoalEmissionTest, GoalsAreCleanedUpWhenBlueprintCompletes) {
	auto  foundation = createTwoMaterialFoundation();
	auto& registry = GoalTaskRegistry::Get();

	refresh();
	ASSERT_EQ(registry.goalCount(GoalOwner::ConstructionGoalSystem), 3U);

	// Flip the blueprint to Complete: the next refresh leaves it in the stale set and the cleanup
	// pass drops the umbrella and every child via removeGoalWithChildren.
	world->getComponent<StructureBlueprint>(foundation)->phase = StructureBlueprint::BuildPhase::Complete;
	refresh();

	EXPECT_EQ(registry.goalCount(GoalOwner::ConstructionGoalSystem), 0U);
	EXPECT_EQ(registry.getGoalByDestination(foundation), nullptr);
}

// A manifest larger than one carry trip: the umbrella accepts the whole shortfall and its child
// stays open however much a colonist carries. What is carried is delivered by carry-in from
// possession, and how much more to cut is the root's remaining need net of in-flight, so the goal
// graph no longer guesses at carried stock (the old per-trip harvest demand and its stall).
TEST_F(ConstructionGoalEmissionTest, LargeManifestAcceptsTheWholeShortfallWhateverIsCarried) {
	auto foundation = createLargeWoodFoundation(/*woodNeeded=*/313);
	createColonistCarryingWood(/*woodCarried=*/200);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	const auto* umbrella = registry.getGoalByDestination(foundation);
	ASSERT_NE(umbrella, nullptr);
	ASSERT_NE(findChild(umbrella->id, GoalType::Haul), nullptr);
	EXPECT_EQ(registry.remainingNeed(*world, umbrella->id, assets::AssetRegistry::Get().getDefNameId("Wood"), NeedBasis::Stock), 313U);
}

// A LARGE single-material foundation (200 Wood, far more than one 40-stack) must record its
// whole delivery onto delivered[] and COMPLETE its material gate, reaching UnderConstruction.
// delivered[] is the authoritative tracker now (no on-site Inventory); recordDelivery is the
// single accumulation path a real Deposit drives.
TEST_F(ConstructionGoalEmissionTest, LargeFoundationAccumulatesWoodAndBuilds) {
	auto foundation = createLargeWoodFoundation(/*woodNeeded=*/200);

	// Record all 200 Wood directly onto the manifest, as a real haul deposit would (one trip's
	// worth at a time sums to the same total). The whole 200 is required, so it all records.
	StructureBlueprint* bp = world->getComponent<StructureBlueprint>(foundation);
	ASSERT_NE(bp, nullptr);
	const uint32_t recorded = bp->recordDelivery("Wood", 200);
	ASSERT_EQ(recorded, 200U) << "the whole 200 is required, so the whole delivery records";
	EXPECT_EQ(bp->remaining("Wood"), 0U) << "manifest satisfied";

	refresh();

	// Materials complete -> the blueprint advanced to UnderConstruction (the build gate opened).
	bp = world->getComponent<StructureBlueprint>(foundation);
	ASSERT_NE(bp, nullptr);
	EXPECT_TRUE(bp->materialsComplete()) << "200 delivered >= 200 required";
	EXPECT_EQ(bp->phase, StructureBlueprint::BuildPhase::UnderConstruction)
		<< "a large foundation must leave AwaitingMaterials once its wood is staged";
}

// Cancelling a partially-delivered blueprint (no build work done) dumps the materials already
// hauled to the site to the ground via the drop callback, then clears delivered[]. This is the
// no-work deconstruct branch: the materials are loose at the site, not baked into a built structure.
TEST_F(ConstructionGoalEmissionTest, CancelledPartiallyDeliveredSiteDumpsDeliveredToGround) {
	auto foundation = createLargeWoodFoundation(/*woodNeeded=*/200);

	// Stage a partial delivery (50 of 200) onto the manifest, as in-flight hauls would have, then
	// cancel: workDone is still 0, so this takes the no-work removal path that dumps + clears.
	auto* bp = world->getComponent<StructureBlueprint>(foundation);
	ASSERT_NE(bp, nullptr);
	ASSERT_EQ(bp->recordDelivery("Wood", 50), 50U);
	bp->demolishing = true;

	// Capture ground-pile drops the system requests, and accept the no-work removal so the branch
	// runs to completion (a null deconstructed callback would only warn).
	std::vector<std::tuple<std::string, float, float, uint32_t>> drops;
	construction->setDropResourceCallback(countedDrops([&](const std::string& defName, world::WorldPoint at, uint32_t qty, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
		drops.emplace_back(defName, x, y, qty);
	}));
	bool removed = false;
	construction->setStructureDeconstructedCallback([&](EntityID e) {
		if (e == foundation) {
			removed = true;
		}
	});

	refresh();

	// The 50 staged Wood was dumped at the site (one call per material; the GameScene helper splits
	// it into stacks), and the removal callback fired.
	ASSERT_EQ(drops.size(), 1U) << "one drop call for the single staged material";
	EXPECT_EQ(std::get<0>(drops.front()), "Wood");
	EXPECT_EQ(std::get<3>(drops.front()), 50U) << "the whole staged quantity is dumped";
	EXPECT_TRUE(removed) << "the no-work blueprint was removed";

	// delivered[] is cleared so the manifest never re-dumps on a later tick.
	bp = world->getComponent<StructureBlueprint>(foundation);
	ASSERT_NE(bp, nullptr);
	EXPECT_TRUE(bp->delivered.empty()) << "delivered[] cleared after the dump";
}

// A two-material site completes its material gate only once BOTH manifests are filled. Recording a
// partial Wood delivery leaves it incomplete; recording the Stone plus the rest of the Wood fills
// it, and the next refresh advances the blueprint out of AwaitingMaterials into UnderConstruction.
// recordDelivery is the single accumulation path a real deposit drives, one trip at a time.
TEST_F(ConstructionGoalEmissionTest, MultiMaterialSiteCompletesViaDeposits) {
	auto foundation = createTwoMaterialFoundation(); // requires Wood 30, Stone 20

	auto* bp = world->getComponent<StructureBlueprint>(foundation);
	ASSERT_NE(bp, nullptr);

	// Partial Wood only: the Stone manifest is untouched and Wood is short, so the gate is open.
	ASSERT_EQ(bp->recordDelivery("Wood", 18), 18U);
	EXPECT_FALSE(bp->materialsComplete()) << "Wood still short and no Stone delivered yet";
	EXPECT_GT(bp->remaining("Wood"), 0U);
	EXPECT_EQ(bp->remaining("Stone"), 20U);

	// Deliver all the Stone and the rest of the Wood: every manifest is now satisfied.
	ASSERT_EQ(bp->recordDelivery("Stone", 20), 20U);
	ASSERT_EQ(bp->recordDelivery("Wood", 12), 12U) << "12 finishes the 30 Wood (18 + 12)";
	EXPECT_TRUE(bp->materialsComplete()) << "both Wood (30/30) and Stone (20/20) delivered";

	refresh();

	// Materials complete + clear footprint -> the blueprint leaves AwaitingMaterials for
	// UnderConstruction (the build gate opens).
	bp = world->getComponent<StructureBlueprint>(foundation);
	ASSERT_NE(bp, nullptr);
	EXPECT_EQ(bp->phase, StructureBlueprint::BuildPhase::UnderConstruction)
		<< "a multi-material site advances to UnderConstruction once every manifest is filled";
}

// Demolishing a BUILT structure must NOT drop its salvage at the demolish-order tick: the structure
// is still standing then, and its tear-down is work a colonist drives down. The worked branch leaves
// delivered[] intact (no drop, no clear) so the deconstructed-COMPLETION hook (GameScene, fired when
// the work finishes and the structure is removed) can read it and dump refundPercent% then. This
// fixture has no ActionSystem/colonist to drive the work to completion, so the completion-side drop
// is proved at the BuildAction layer (DeconstructSalvagesRefundPercentAtCompletion); here we pin the
// engine half: no order-tick drop, delivered[] preserved for the hook.
TEST_F(ConstructionGoalEmissionTest, BuiltStructureDemolishDoesNotDropSalvageAtOrderTick) {
	auto foundation = createBuiltDemolishing(StructureKind::Foundation); // built, delivered Wood 30

	std::vector<std::tuple<std::string, float, float, uint32_t>> drops;
	construction->setDropResourceCallback(countedDrops([&](const std::string& defName, world::WorldPoint at, uint32_t qty, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
		drops.emplace_back(defName, x, y, qty);
	}));

	refresh();

	// No drop at the demolish-order tick (the salvage waits for tear-down completion), even across the
	// per-tick Deconstruct refreshes while the goal sits Available.
	EXPECT_TRUE(drops.empty()) << "a built structure salvages on tear-down completion, NOT at the order tick";

	// delivered[] is left intact so the completion hook can read the manifest and salvage from it.
	const auto* bp = world->getComponent<StructureBlueprint>(foundation);
	ASSERT_NE(bp, nullptr);
	ASSERT_EQ(bp->delivered.size(), 1U) << "delivered[] preserved for the completion hook";
	EXPECT_EQ(bp->delivered.front().first, "Wood");
	EXPECT_EQ(bp->delivered.front().second, 30U) << "the full manifest is still recorded";

	// A worked/built teardown still emits a Deconstruct goal for a colonist to work down.
	const auto* goal = GoalTaskRegistry::Get().getGoalByDestination(foundation);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, GoalType::Deconstruct) << "the built structure is torn down by work, salvage aside";
}

// ============================================================================
// Openings (doors/windows): same gated lifecycle as walls but one level up. An
// opening waits on its host wall SEGMENT being Built, has no clear phase, and then
// hauls + builds through the shared loop. The null-world case (this fixture wires
// no ConstructionWorld) proves the headless ungate: isOpeningHostSegmentBuilt
// returns true, so the opening immediately hauls its material.
// ============================================================================

TEST_F(ConstructionGoalEmissionTest, OpeningWithNoWorldIsUngatedAndHaulsImmediately) {
	// No ConstructionWorld wired -> isOpeningHostSegmentBuilt is true (headless ungate),
	// so the opening flows straight into AwaitingMaterials and emits haul goals.
	auto  opening = createOpeningBlueprint(/*openingId=*/1);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	const auto* umbrella = registry.getGoalByDestination(opening);
	ASSERT_NE(umbrella, nullptr);
	EXPECT_EQ(umbrella->type, GoalType::Build);
	EXPECT_EQ(umbrella->status, GoalStatus::Blocked) << "umbrella Blocked while materials outstanding";

	auto children = registry.getChildGoals(umbrella->id);
	EXPECT_EQ(countOfType(children, GoalType::Haul), 1U);
}

TEST_F(ConstructionGoalEmissionTest, AnOpeningMarksNothing) {
	// An opening sits on a built wall: it has no clear phase, so even on first sight it
	// marks nothing. (Its only child is the per-material one.)
	auto  opening = createOpeningBlueprint(/*openingId=*/1);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	const auto* umbrella = registry.getGoalByDestination(opening);
	ASSERT_NE(umbrella, nullptr);
	for (const auto* child : registry.getChildGoals(umbrella->id)) {
		EXPECT_NE(child->type, GoalType::Marked) << "an opening marks nothing to clear";
	}
}

// ============================================================================
// Opening host-segment gate, driven through a real ConstructionWorld. The gate
// holds the opening at a Blocked umbrella with NO haul/build goals while its host
// segment is Blueprint, and releases it (haul, then build) once the segment is Built.
// ============================================================================

namespace {
	namespace cw = construction;

	class OpeningHostGateTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			auto& assets = assets::AssetRegistry::Get();
			assets.clearDefinitions();
			assets::AssetDefinition def;
			def.defName = "Wood";
			def.label = "Wood";
			assets.registerTestDefinition(std::move(def));

			world = std::make_unique<World>();
			construction = &world->registerSystem<ConstructionSystem>();
			construction->setConstructionWorld(&topology);
		}

		void TearDown() override {
			world.reset();
			GoalTaskRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		/// Commit a host foundation + wall segment, attach an opening at t=0.5, and return
		/// the opening id. The segment starts Blueprint.
		cw::OpeningId makeOpeningOnSegment() {
			// CCW integer-mm box (1000 mm == 1 m), the proven host-foundation shape.
			geometry::Ring	 ring{{-10000, -10000}, {100000, -10000}, {100000, 100000}, {-10000, 100000}};
			cw::CommitResult host = construction::test::commitFoundation(topology, construction::test::points(std::move(ring)), "wood");
			EXPECT_TRUE(host.ok());
			cw::SegmentCommitResult seg = topology.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", host.id, topology.version());
			EXPECT_TRUE(seg.ok());
			hostFoundation = host.id;
			hostSegment = seg.id;
			return topology.addOpening(seg.id, 0.5F, "door", "wood", "Regular");
		}

		EntityID createOpeningBlueprint(uint64_t openingId, glm::vec2 pos = {1.0F, 1.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + pos);
			world->addComponent<Structure>(entity, Structure{StructureKind::Opening, openingId});
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
			bp.required = {{"Wood", 10}};
			bp.workTotal = 20.0F;
			world->addComponent<StructureBlueprint>(entity, bp);
			return entity;
		}

		/// A BUILT structure (full work invested) flagged for demolition, linked to a real
		/// topology node by graphId, so the cascade gate queries the live ConstructionWorld.
		EntityID createBuiltDemolishing(StructureKind kind, uint64_t graphId, glm::vec2 pos = {1.0F, 1.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + pos);
			world->addComponent<Structure>(entity, Structure{kind, graphId});
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::Complete;
			bp.required = {{"Wood", 10}};
			bp.delivered = {{"Wood", 10}};
			bp.workTotal = 20.0F;
			bp.workDone = 20.0F;
			bp.demolishing = true;
			world->addComponent<StructureBlueprint>(entity, bp);
			return entity;
		}

		void refresh() {
			for (std::uint32_t i = 0; i < ConstructionSystem::kUpdateFrameInterval; ++i) {
				world->update(0.016F);
			}
		}

		cw::ConstructionWorld  topology;
		cw::FoundationId	   hostFoundation = cw::kInvalidFoundation;
		cw::SegmentId		   hostSegment = cw::kInvalidSegment;
		std::unique_ptr<World> world;
		ConstructionSystem*	   construction = nullptr;
	};
} // namespace

TEST_F(OpeningHostGateTest, BlueprintSegmentGatesOpeningAtBlockedUmbrellaWithNoGoals) {
	const cw::OpeningId opening = makeOpeningOnSegment();
	ASSERT_NE(opening, cw::kInvalidOpening);
	auto  blueprint = createOpeningBlueprint(opening);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	// Host segment is still Blueprint: the opening holds a Blocked umbrella, NO children,
	// and stays AwaitingMaterials.
	const auto* bp = world->getComponent<StructureBlueprint>(blueprint);
	ASSERT_NE(bp, nullptr);
	EXPECT_EQ(bp->phase, StructureBlueprint::BuildPhase::AwaitingMaterials);

	const auto* umbrella = registry.getGoalByDestination(blueprint);
	ASSERT_NE(umbrella, nullptr);
	EXPECT_EQ(umbrella->type, GoalType::Build);
	EXPECT_EQ(umbrella->status, GoalStatus::Blocked);
	EXPECT_TRUE(registry.getChildGoals(umbrella->id).empty()) << "gated opening must emit no haul/build child goals";
}

TEST_F(OpeningHostGateTest, BuiltSegmentReleasesOpeningToHaulThenBuild) {
	const cw::OpeningId opening = makeOpeningOnSegment();
	ASSERT_NE(opening, cw::kInvalidOpening);
	auto  blueprint = createOpeningBlueprint(opening);
	auto& registry = GoalTaskRegistry::Get();

	// Flip the host segment to Built: the gate opens.
	ASSERT_TRUE(topology.setSegmentState(hostSegment, cw::FoundationState::Built));

	refresh();

	// Materials are due: the umbrella accepts them and each has its child.
	const auto* umbrella = registry.getGoalByDestination(blueprint);
	ASSERT_NE(umbrella, nullptr);
	auto children = registry.getChildGoals(umbrella->id);
	EXPECT_EQ(countOfType(children, GoalType::Haul), 1U);
	EXPECT_FALSE(umbrella->acceptedDefNameIds.empty());

	// Record the materials onto the blueprint's manifest, then refresh: the opening advances
	// to UnderConstruction and the umbrella flips Available (the Build goal).
	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);
	refresh();

	const auto* bp = world->getComponent<StructureBlueprint>(blueprint);
	ASSERT_NE(bp, nullptr);
	EXPECT_EQ(bp->phase, StructureBlueprint::BuildPhase::UnderConstruction);

	const auto* umbrella2 = registry.getGoalByDestination(blueprint);
	ASSERT_NE(umbrella2, nullptr);
	EXPECT_EQ(umbrella2->status, GoalStatus::Available) << "materials staged -> umbrella Build goal Available";
}

TEST_F(OpeningHostGateTest, UnknownOpeningStaysGated) {
	// graphId points at no opening in the topology: the gate stays closed (Blocked, no goals).
	auto  blueprint = createOpeningBlueprint(/*openingId=*/9999);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	const auto* umbrella = registry.getGoalByDestination(blueprint);
	ASSERT_NE(umbrella, nullptr);
	EXPECT_EQ(umbrella->status, GoalStatus::Blocked);
	EXPECT_TRUE(registry.getChildGoals(umbrella->id).empty()) << "an opening with no topology node stays gated";
}

// ============================================================================
// Deconstruct cascade gate (driven through a real ConstructionWorld): a demolishing
// foundation stays Blocked while a wall is hosted on it; a demolishing wall stays
// Blocked while an opening sits on it; each goes Available once its dependent is gone.
// This is what orders a whole-building teardown: openings -> walls -> foundation.
// ============================================================================

TEST_F(OpeningHostGateTest, DemolishingFoundationGatedWhileWallStands) {
	const cw::OpeningId opening = makeOpeningOnSegment();
	ASSERT_NE(opening, cw::kInvalidOpening);
	auto  foundationBp = createBuiltDemolishing(StructureKind::Foundation, hostFoundation);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	// A wall is still hosted on the foundation: its Deconstruct goal is Blocked.
	const auto* goal = registry.getGoalByDestination(foundationBp);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, GoalType::Deconstruct);
	EXPECT_EQ(goal->status, GoalStatus::Blocked) << "foundation must wait for its walls";

	// Remove the wall (and its opening): the gate opens and the goal goes Available.
	topology.removeSegment(hostSegment);
	refresh();

	const auto* goal2 = registry.getGoalByDestination(foundationBp);
	ASSERT_NE(goal2, nullptr);
	EXPECT_EQ(goal2->status, GoalStatus::Available) << "no walls left -> foundation Deconstruct Available";
}

TEST_F(OpeningHostGateTest, DemolishingWallGatedWhileOpeningStands) {
	const cw::OpeningId opening = makeOpeningOnSegment();
	ASSERT_NE(opening, cw::kInvalidOpening);
	auto  wallBp = createBuiltDemolishing(StructureKind::Wall, hostSegment);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	// An opening still sits on the wall: its Deconstruct goal is Blocked.
	const auto* goal = registry.getGoalByDestination(wallBp);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, GoalType::Deconstruct);
	EXPECT_EQ(goal->status, GoalStatus::Blocked) << "wall must wait for its openings";

	// Remove the opening: the gate opens and the wall's goal goes Available.
	topology.removeOpening(opening);
	refresh();

	const auto* goal2 = registry.getGoalByDestination(wallBp);
	ASSERT_NE(goal2, nullptr);
	EXPECT_EQ(goal2->status, GoalStatus::Available) << "no openings left -> wall Deconstruct Available";
}

// Cancelling a wall blueprint takes the opening blueprints on it with it: the wall is removed this
// tick, each opening is marked and removed too, and the materials already delivered to an opening
// return to the ground instead of vanishing with its topology record.
TEST_F(OpeningHostGateTest, CancellingABlueprintWallCancelsItsOpeningBlueprintAndReturnsItsMaterials) {
	const cw::OpeningId opening = makeOpeningOnSegment();
	ASSERT_NE(opening, cw::kInvalidOpening);
	auto openingEntity = createOpeningBlueprint(opening);
	ASSERT_EQ(world->getComponent<StructureBlueprint>(openingEntity)->recordDelivery("Wood", 4), 4U);
	topology.setOpeningEntity(opening, openingEntity);

	auto wallEntity = world->createEntity();
	ecs::setPosition(*world, wallEntity, fromLanding(1.0F, 1.0F));
	world->addComponent<Structure>(wallEntity, Structure{StructureKind::Wall, hostSegment});
	StructureBlueprint wallBlueprint;
	wallBlueprint.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
	wallBlueprint.required = {{"Wood", 10}};
	wallBlueprint.workTotal = 20.0F;
	wallBlueprint.demolishing = true;
	world->addComponent<StructureBlueprint>(wallEntity, wallBlueprint);

	std::vector<std::pair<std::string, uint32_t>> drops;
	construction->setDropResourceCallback(countedDrops([&](const std::string& defName, world::WorldPoint, uint32_t qty, world::WorldPoint) { drops.emplace_back(defName, qty); }));
	std::vector<EntityID> removed;
	construction->setStructureDeconstructedCallback([&](EntityID entity) { removed.push_back(entity); });

	// One refresh is one pass. The opening entity comes first in the view, so on this pass it is not
	// yet marked: only the wall's cancel can return its Wood.
	refresh();
	ASSERT_EQ(drops.size(), 1U) << "the wall's cancel returns the opening's delivered Wood in the same pass";
	refresh();

	EXPECT_NE(std::find(removed.begin(), removed.end(), wallEntity), removed.end()) << "the wall blueprint is removed";
	EXPECT_NE(std::find(removed.begin(), removed.end(), openingEntity), removed.end()) << "its opening blueprint goes with it";
	ASSERT_EQ(drops.size(), 1U) << "the opening's delivered Wood is dropped once";
	EXPECT_EQ(drops.front().first, "Wood");
	EXPECT_EQ(drops.front().second, 4U);
	EXPECT_TRUE(world->getComponent<StructureBlueprint>(openingEntity)->demolishing);
}

// A worked wall (work done) demolished with an opening blueprint that holds delivered materials: the
// wall's pass marks the opening but returns nothing (the wall is torn down by work, not removed at
// once). The opening keeps its Wood until its own pass, where, having no work to undo, it cancels
// itself: the Wood returns to the ground then and the opening is removed. The wall's Deconstruct goal
// stays Blocked until the opening's record leaves the topology.
TEST_F(OpeningHostGateTest, ADemolishedWorkedWallMarksAnOpeningAndLeavesItsMaterialsToItsOwnCancel) {
	const cw::OpeningId opening = makeOpeningOnSegment();
	ASSERT_NE(opening, cw::kInvalidOpening);
	auto openingEntity = createOpeningBlueprint(opening);
	ASSERT_EQ(world->getComponent<StructureBlueprint>(openingEntity)->recordDelivery("Wood", 4), 4U);
	topology.setOpeningEntity(opening, openingEntity);
	auto wallEntity = createBuiltDemolishing(StructureKind::Wall, hostSegment);

	std::vector<std::pair<std::string, uint32_t>> drops;
	construction->setDropResourceCallback(countedDrops([&](const std::string& defName, world::WorldPoint, uint32_t qty, world::WorldPoint) { drops.emplace_back(defName, qty); }));
	std::vector<EntityID> removed;
	construction->setStructureDeconstructedCallback([&](EntityID entity) { removed.push_back(entity); });

	refresh();

	EXPECT_TRUE(world->getComponent<StructureBlueprint>(openingEntity)->demolishing);
	EXPECT_TRUE(drops.empty()) << "a worked wall's pass returns nothing";
	EXPECT_EQ(world->getComponent<StructureBlueprint>(openingEntity)->delivered.size(), 1U);
	const auto* wallGoal = GoalTaskRegistry::Get().getGoalByDestination(wallEntity);
	ASSERT_NE(wallGoal, nullptr);
	EXPECT_EQ(wallGoal->status, GoalStatus::Blocked);

	refresh();

	ASSERT_EQ(drops.size(), 1U) << "the opening's own cancel returns its Wood";
	EXPECT_EQ(drops.front().second, 4U);
	EXPECT_NE(std::find(removed.begin(), removed.end(), openingEntity), removed.end());
}

// A cancel in the caller's frame, as a foundation cut cancels the walls it takes: the wall and the opening
// on it leave the topology before any tick, the deliveries to both drop once, and the work done on the wall
// is lost with it. Ticks before the deferred destroy find both already removed and do nothing again.
TEST_F(OpeningHostGateTest, CancelBlueprintRemovesAWallAndItsOpeningsAtOnce) {
	const cw::OpeningId opening = makeOpeningOnSegment();
	ASSERT_NE(opening, cw::kInvalidOpening);
	const EntityID openingEntity = createOpeningBlueprint(opening);
	ASSERT_EQ(world->getComponent<StructureBlueprint>(openingEntity)->recordDelivery("Wood", 4), 4U);
	topology.setOpeningEntity(opening, openingEntity);
	const EntityID wallEntity = createOpeningBlueprint(cw::kInvalidOpening);
	world->getComponent<Structure>(wallEntity)->kind = StructureKind::Wall;
	world->getComponent<Structure>(wallEntity)->graphId = hostSegment;
	auto* wallBlueprint = world->getComponent<StructureBlueprint>(wallEntity);
	ASSERT_EQ(wallBlueprint->recordDelivery("Wood", 3), 3U);
	wallBlueprint->workDone = 5.0F;
	topology.setSegmentEntity(hostSegment, wallEntity);

	std::vector<std::pair<std::string, uint32_t>> drops;
	construction->setDropResourceCallback(countedDrops([&](const std::string& defName, world::WorldPoint, uint32_t qty, world::WorldPoint) {
		drops.emplace_back(defName, qty);
	}));
	// What GameScene's deconstructed callback does with the topology; the entities stay alive, as they do
	// until the deferred destroy.
	std::vector<EntityID> removed;
	construction->setStructureDeconstructedCallback([&](EntityID entity) {
		removed.push_back(entity);
		const auto* structure = world->getComponent<Structure>(entity);
		if (structure->kind == StructureKind::Wall) {
			topology.removeSegment(structure->graphId);
		} else if (structure->kind == StructureKind::Opening) {
			topology.removeOpening(structure->graphId);
		}
	});

	construction->cancelBlueprint(wallEntity);
	EXPECT_EQ(topology.getSegment(hostSegment), nullptr);
	EXPECT_TRUE(topology.openings().empty());
	EXPECT_EQ(removed, std::vector<EntityID>{wallEntity});
	EXPECT_EQ(drops, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", 4}, {"Wood", 3}})) << "the opening's, then the wall's";
	EXPECT_TRUE(world->getComponent<StructureBlueprint>(openingEntity)->demolishing);

	refresh();
	EXPECT_EQ(removed.size(), 1U) << "nothing is removed twice";
	EXPECT_EQ(drops.size(), 2U) << "nothing is dropped twice";
	EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(wallEntity), nullptr) << "the worked wall gets no teardown goal";
	EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(openingEntity), nullptr);
}

// A blueprint keeps what it still needs and drops the rest where it is told, through the cancel's drop.
TEST_F(OpeningHostGateTest, DropDeliveredBeyondRequiredKeepsTheNeedAndDropsTheRest) {
	const EntityID site = createOpeningBlueprint(cw::kInvalidOpening);
	auto*		   blueprint = world->getComponent<StructureBlueprint>(site);
	ASSERT_EQ(blueprint->recordDelivery("Wood", 10), 10U);
	blueprint->required = {{"Wood", 6}};
	std::vector<std::pair<std::string, uint32_t>> drops;
	world::WorldPoint							  droppedAt = kLanding;
	construction->setDropResourceCallback(countedDrops([&](const std::string& defName, world::WorldPoint at, uint32_t qty, world::WorldPoint) {
		drops.emplace_back(defName, qty);
		droppedAt = at;
	}));

	construction->dropDeliveredBeyondRequired(site, fromLanding(5.0F, 7.0F));
	EXPECT_EQ(drops, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", 4}}));
	EXPECT_EQ(droppedAt, fromLanding(5.0F, 7.0F));
	EXPECT_EQ(blueprint->delivered, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", 6}}));
	EXPECT_TRUE(blueprint->materialsComplete());

	drops.clear();
	construction->dropDeliveredBeyondRequired(site, fromLanding(5.0F, 7.0F));
	EXPECT_TRUE(drops.empty()) << "nothing beyond the need is left";
}

// A built wall's demolition marks an opening blueprint on it too, so the wall's Deconstruct goal is
// never left Blocked on an opening nobody marked.
TEST_F(OpeningHostGateTest, DemolishingABuiltWallMarksTheOpeningBlueprintsOnIt) {
	const cw::OpeningId opening = makeOpeningOnSegment();
	ASSERT_NE(opening, cw::kInvalidOpening);
	auto openingEntity = createOpeningBlueprint(opening);
	topology.setOpeningEntity(opening, openingEntity);
	createBuiltDemolishing(StructureKind::Wall, hostSegment);

	refresh();

	EXPECT_TRUE(world->getComponent<StructureBlueprint>(openingEntity)->demolishing);
}

TEST_F(OpeningHostGateTest, DemolishingFoundationGatedWhileExtensionPending) {
	geometry::Ring	 ring{{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}};
	cw::CommitResult target = construction::test::commitFoundation(topology, construction::test::points(std::move(ring)), "wood");
	ASSERT_TRUE(target.ok());
	ASSERT_TRUE(topology.setState(target.id, cw::FoundationState::Built));
	cw::CommitResult extension = construction::test::commitExtension(topology, target.id, construction::test::points({{4000, 0}, {7000, 0}, {7000, 4000}, {4000, 4000}}));
	ASSERT_TRUE(extension.ok());

	auto  targetBp = createBuiltDemolishing(StructureKind::Foundation, target.id);
	auto& registry = GoalTaskRegistry::Get();

	refresh();

	const auto* goal = registry.getGoalByDestination(targetBp);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, GoalType::Deconstruct);
	EXPECT_EQ(goal->status, GoalStatus::Blocked) << "target must wait for its pending extension";

	topology.removeFoundation(extension.id);
	refresh();

	const auto* goal2 = registry.getGoalByDestination(targetBp);
	ASSERT_NE(goal2, nullptr);
	EXPECT_EQ(goal2->status, GoalStatus::Available) << "extension gone -> target Deconstruct Available";
}

// A floor removal (a cut on a built foundation) waits on every wall of its foundation that reaches over the part, the
// stretch of such a wall on the kept floor included; a wall wholly on the kept floor does not hold it. Once none is left
// its Deconstruct goal goes Available. A pile and a crate nothing could have carried off (no mark system here) neither hold
// it nor move.
TEST_F(OpeningHostGateTest, AFloorRemovalWaitsOnTheWallsOverItsPart) {
	const cw::CommitResult target = construction::test::commitFoundation(topology, construction::test::points(geometry::Ring{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}), "wood");
	ASSERT_TRUE(target.ok());
	ASSERT_TRUE(topology.setState(target.id, cw::FoundationState::Built));
	const cw::SegmentId across = topology.commitSegment(construction::test::landingFrame(), {1000, 2000}, {9000, 2000}, "wood", "thin", target.id, topology.version()).id;
	ASSERT_TRUE(topology.commitSegment(construction::test::landingFrame(), {1000, 8000}, {9000, 8000}, "wood", "thin", target.id, topology.version()).ok());
	const cw::RemovalCommitResult removal = construction::test::commitRemoval(
		topology, target.id,
		construction::test::points({{7000, 0}, {10000, 0}, {10000, 4000}, {7000, 4000}}),
		construction::test::points({{0, 0}, {7000, 0}, {7000, 4000}, {10000, 4000}, {10000, 10000}, {0, 10000}})
	);
	ASSERT_TRUE(removal.ok());
	const EntityID order = createBuiltDemolishing(StructureKind::FloorRemoval, removal.id, {8.5F, 2.0F});

	std::vector<std::pair<std::string, glm::vec2>> drops;
	construction->setDropResourceCallback(countedDrops([&](const std::string& defName, world::WorldPoint at, uint32_t, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
		drops.emplace_back(defName, glm::vec2{x, y});
	}));
	std::vector<glm::vec2> setDowns;
	construction->setPackagedSetDownCallback([&](world::WorldPoint at) {
		setDowns.push_back(world::offset(kLanding, at));
		return at;
	});
	const EntityID pile = world->createEntity();
	ecs::setPosition(*world, pile, fromLanding(9.0F, 1.0F));
	world->addComponent<Appearance>(pile, Appearance{"Wood", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	makeLoosePile(*world, pile, assets::AssetRegistry::Get().getDefNameId("Wood"), fromLanding(9.0F, 1.0F), 3);
	const EntityID crate = world->createEntity();
	ecs::setPosition(*world, crate, fromLanding(8.0F, 3.0F));
	world->addComponent<Appearance>(crate, Appearance{"Wood"});
	world->addComponent<Packaged>(crate, Packaged{});

	auto& registry = GoalTaskRegistry::Get();
	refresh();
	const auto* goal = registry.getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, GoalType::Deconstruct);
	EXPECT_EQ(goal->status, GoalStatus::Blocked) << "a wall reaches over the part";

	topology.removeSegment(across);
	refresh();
	goal = registry.getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->status, GoalStatus::Available) << "the wall on the kept floor does not hold it";

	refresh();
	EXPECT_TRUE(world->isAlive(pile));
	EXPECT_EQ(world->getComponent<Location>(crate)->point, fromLanding(8.0F, 3.0F));
	EXPECT_TRUE(drops.empty() && setDowns.empty()) << "nothing moves by itself";
}

// A floor with no work to undo (a material with no work rate) still waits on the wall over its part, paused or not,
// and is never dumped as a cancelled site: it completes through the deconstructed callback once the wall is gone.
TEST_F(OpeningHostGateTest, AFloorRemovalWithNoWorkStillWaitsOnItsWall) {
	const cw::CommitResult target = construction::test::commitFoundation(topology, construction::test::points(geometry::Ring{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}), "wood");
	ASSERT_TRUE(target.ok());
	ASSERT_TRUE(topology.setState(target.id, cw::FoundationState::Built));
	const cw::SegmentId over = topology.commitSegment(construction::test::landingFrame(), {8000, 1000}, {8000, 3000}, "wood", "thin", target.id, topology.version()).id;
	const cw::RemovalCommitResult removal = construction::test::commitRemoval(
		topology, target.id,
		construction::test::points({{7000, 0}, {10000, 0}, {10000, 4000}, {7000, 4000}}),
		construction::test::points({{0, 0}, {7000, 0}, {7000, 4000}, {10000, 4000}, {10000, 10000}, {0, 10000}})
	);
	ASSERT_TRUE(removal.ok());
	const EntityID order = createBuiltDemolishing(StructureKind::FloorRemoval, removal.id, {8.5F, 2.0F});
	auto*		   orderSite = world->getComponent<StructureBlueprint>(order);
	orderSite->workDone = 0.0F;
	orderSite->workTotal = 0.0F;
	std::vector<EntityID> completed;
	std::size_t			  drops = 0;
	construction->setStructureDeconstructedCallback([&](EntityID entity) { completed.push_back(entity); });
	construction->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) { ++drops; }));

	refresh();
	EXPECT_TRUE(completed.empty()) << "the wall over the part goes first";
	const auto* goal = GoalTaskRegistry::Get().getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->status, GoalStatus::Blocked);

	topology.removeSegment(over);
	refresh();
	ASSERT_EQ(completed.size(), 1U);
	EXPECT_EQ(completed.front(), order);
	EXPECT_EQ(drops, 0U) << "its share is salvaged by the callback, not dumped whole";
}

// With no topology wired (headless), a zero-work removal order passes as every structure does there and completes
// through the callback, with no part to clear and nothing read from a world that isn't there.
TEST(ConstructionSystemTests, AZeroWorkRemovalOrderCompletesHeadless) {
	GoalTaskRegistry::Get().clear();
	World				  world;
	auto&				  construction = world.registerSystem<ConstructionSystem>();
	std::vector<EntityID> completed;
	construction.setStructureDeconstructedCallback([&](EntityID entity) { completed.push_back(entity); });
	const EntityID order = world.createEntity();
	ecs::setPosition(world, order, fromLanding(1.0F, 1.0F));
	world.addComponent<Structure>(order, Structure{StructureKind::FloorRemoval, 1});
	StructureBlueprint blueprint;
	blueprint.phase = StructureBlueprint::BuildPhase::Complete;
	blueprint.demolishing = true;
	world.addComponent<StructureBlueprint>(order, blueprint);
	for (std::uint32_t frame = 0; frame < ConstructionSystem::kUpdateFrameInterval; ++frame) {
		world.update(0.016F);
	}
	ASSERT_EQ(completed.size(), 1U);
	EXPECT_EQ(completed.front(), order);
	GoalTaskRegistry::Get().clear();
}

// An order whose record is gone (its foundation removed under it) keeps no goal, so nothing can work or finish it.
TEST_F(OpeningHostGateTest, AnOrderWithNoRecordKeepsNoGoal) {
	const cw::CommitResult target = construction::test::commitFoundation(topology, construction::test::points(geometry::Ring{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}), "wood");
	ASSERT_TRUE(target.ok());
	ASSERT_TRUE(topology.setState(target.id, cw::FoundationState::Built));
	const cw::RemovalCommitResult removal = construction::test::commitRemoval(
		topology, target.id,
		construction::test::points({{7000, 0}, {10000, 0}, {10000, 4000}, {7000, 4000}}),
		construction::test::points({{0, 0}, {7000, 0}, {7000, 4000}, {10000, 4000}, {10000, 10000}, {0, 10000}})
	);
	ASSERT_TRUE(removal.ok());
	const EntityID order = createBuiltDemolishing(StructureKind::FloorRemoval, removal.id, {8.5F, 2.0F});
	refresh();
	ASSERT_NE(GoalTaskRegistry::Get().getGoalByDestination(order), nullptr);
	ASSERT_EQ(GoalTaskRegistry::Get().getGoalByDestination(order)->status, GoalStatus::Available);

	ASSERT_TRUE(topology.removeFoundation(target.id));
	refresh();
	EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(order), nullptr);
}

// A cut that takes no wall is open to work at once.
TEST_F(OpeningHostGateTest, AFloorRemovalThatTakesNoWallIsAvailableAtOnce) {
	const cw::CommitResult target = construction::test::commitFoundation(topology, construction::test::points(geometry::Ring{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}), "wood");
	ASSERT_TRUE(target.ok());
	ASSERT_TRUE(topology.setState(target.id, cw::FoundationState::Built));
	const cw::RemovalCommitResult removal = construction::test::commitRemoval(
		topology, target.id,
		construction::test::points({{7000, 0}, {10000, 0}, {10000, 4000}, {7000, 4000}}),
		construction::test::points({{0, 0}, {7000, 0}, {7000, 4000}, {10000, 4000}, {10000, 10000}, {0, 10000}})
	);
	ASSERT_TRUE(removal.ok());
	const EntityID order = createBuiltDemolishing(StructureKind::FloorRemoval, removal.id, {8.5F, 2.0F});
	refresh();
	const auto* goal = GoalTaskRegistry::Get().getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->status, GoalStatus::Available);
}

// ============================================================================
// Builder spots (WOR-509): a foundation's Build umbrella takes its candidate work spots as it turns
// Available and keeps them unchanged while it stays Available; walls and openings get none.
// ============================================================================

namespace {
	class BuilderSpotEmissionTest : public OpeningHostGateTest {
	  protected:
		void TearDown() override {
			OpeningHostGateTest::TearDown();
			assets::ConstructionRegistry::Get().clear();
		}

		/// A blueprint of `kind` on topology node `graphId` whose Wood manifest is still due.
		EntityID createBlueprint(StructureKind kind, uint64_t graphId) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, fromLanding(2.0F, 2.5F));
			world->addComponent<Structure>(entity, Structure{kind, graphId});
			StructureBlueprint bp;
			bp.phase = kind == StructureKind::Foundation ? StructureBlueprint::BuildPhase::Clearing
														 : StructureBlueprint::BuildPhase::AwaitingMaterials;
			bp.required = {{"Wood", 10}};
			bp.workTotal = 20.0F;
			world->addComponent<StructureBlueprint>(entity, bp);
			return entity;
		}

		/// A 4 m x 5 m foundation: 20 m2, so base 1 + floor(20 * 0.1) = 3 builders.
		cw::FoundationId commitTwentySquareMeterFoundation() {
			cw::CommitResult foundation = construction::test::commitFoundation(topology, construction::test::points(geometry::Ring{{0, 0}, {4000, 0}, {4000, 5000}, {0, 5000}}), "wood");
			EXPECT_TRUE(foundation.ok());
			return foundation.id;
		}
	};
} // namespace

TEST_F(BuilderSpotEmissionTest, AFoundationsUmbrellaTakesItsSpotsAsItTurnsAvailable) {
	const cw::FoundationId foundationId = commitTwentySquareMeterFoundation();
	auto				   blueprint = createBlueprint(StructureKind::Foundation, foundationId);
	auto&				   registry = GoalTaskRegistry::Get();

	refresh();
	const auto* blocked = registry.getGoalByDestination(blueprint);
	ASSERT_NE(blocked, nullptr);
	EXPECT_EQ(blocked->status, GoalStatus::Blocked);
	EXPECT_TRUE(blocked->builderSpots.empty()) << "no spots while materials are due";

	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);
	refresh();

	const auto* available = registry.getGoalByDestination(blueprint);
	ASSERT_NE(available, nullptr);
	ASSERT_EQ(available->status, GoalStatus::Available);
	ASSERT_EQ(available->builderSpots.size(), 3U);
	const FootprintBounds footprint{topology.get(foundationId)->ring};
	for (const world::WorldPoint& spot : available->builderSpots) {
		EXPECT_TRUE(footprint.contains(spot)) << "spot (" << world::offset(kLanding, spot).x << ", " << world::offset(kLanding, spot).y << ") is off the footprint";
	}
}

TEST_F(BuilderSpotEmissionTest, AFoundationsSpotsDoNotChangeWhileItsUmbrellaStaysAvailable) {
	const cw::FoundationId foundationId = commitTwentySquareMeterFoundation();
	auto				   blueprint = createBlueprint(StructureKind::Foundation, foundationId);
	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);
	auto& registry = GoalTaskRegistry::Get();

	refresh();
	const auto* goal = registry.getGoalByDestination(blueprint);
	ASSERT_NE(goal, nullptr);
	ASSERT_EQ(goal->status, GoalStatus::Available);
	const uint64_t				 goalId = goal->id;
	const std::vector<world::WorldPoint> spots = goal->builderSpots;
	ASSERT_EQ(spots.size(), 3U);

	refresh();
	refresh();

	const auto* later = registry.getGoalByDestination(blueprint);
	ASSERT_NE(later, nullptr);
	EXPECT_EQ(later->id, goalId);
	EXPECT_EQ(later->status, GoalStatus::Available);
	EXPECT_EQ(later->builderSpots, spots);
}

TEST_F(BuilderSpotEmissionTest, AReshapeBeforeDeliveryKeepsTheUmbrellaAndItsSpotsFollowTheNewRing) {
	const cw::FoundationId foundationId = commitTwentySquareMeterFoundation();
	auto				   blueprint = createBlueprint(StructureKind::Foundation, foundationId);
	auto&				   registry = GoalTaskRegistry::Get();

	refresh();
	const auto* blocked = registry.getGoalByDestination(blueprint);
	ASSERT_NE(blocked, nullptr);
	ASSERT_EQ(blocked->status, GoalStatus::Blocked);
	const uint64_t blockedId = blocked->id;

	// The edit the game makes while nothing is delivered: the ring grows to 4 m x 10 m and the
	// blueprint's goals follow it, as DrawingSystem's resize has them do.
	ASSERT_TRUE(world->getComponent<StructureBlueprint>(blueprint)->shapeEditable());
	ASSERT_EQ(construction::test::reshapeFoundation(topology, foundationId, construction::test::points({{0, 0}, {4000, 0}, {4000, 10000}, {0, 10000}})), cw::CommitStatus::Ok);
	construction->followReshapedFoundation(blueprint);
	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);
	refresh();

	const auto* available = registry.getGoalByDestination(blueprint);
	ASSERT_NE(available, nullptr);
	EXPECT_EQ(available->id, blockedId) << "the umbrella keeps its identity";
	ASSERT_EQ(available->status, GoalStatus::Available);
	ASSERT_EQ(available->builderSpots.size(), 5U) << "40 m2: base 1 + floor(40 * 0.1)";
	const FootprintBounds footprint{topology.get(foundationId)->ring};
	bool				  anyOnTheAddedHalf = false;
	for (const world::WorldPoint& spot : available->builderSpots) {
		EXPECT_TRUE(footprint.contains(spot)) << "spot (" << world::offset(kLanding, spot).x << ", " << world::offset(kLanding, spot).y << ") is off the footprint";
		anyOnTheAddedHalf = anyOnTheAddedHalf || world::offset(kLanding, spot).y > 5.0F;
	}
	EXPECT_TRUE(anyOnTheAddedHalf) << "the spots are placed round the new ring";
}

// 12 m square round a 4 m courtyard: the count is by the floor's 128 m2, and no spot is in the courtyard.
TEST_F(BuilderSpotEmissionTest, AFloorRoundACourtyardHasNoSpotInIt) {
	const cw::CommitResult floor =
		topology.commitFoundation(construction::test::landingFrame(), construction::test::kCourtyardOutline, "wood");
	ASSERT_TRUE(floor.ok());
	ASSERT_EQ(
		topology.reshapeFoundation(
			floor.id,
			construction::test::landingFrame(),
			geometry::RegionPolygon{construction::test::kCourtyardOutline, {construction::test::kCourtyardOpen}}
		),
		cw::CommitStatus::Ok
	);
	const EntityID blueprint = createBlueprint(StructureKind::Foundation, floor.id);
	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);
	refresh();
	const GoalTask* umbrella = GoalTaskRegistry::Get().getGoalByDestination(blueprint);
	ASSERT_NE(umbrella, nullptr);
	ASSERT_EQ(umbrella->status, GoalStatus::Available);
	EXPECT_EQ(umbrella->builderSpots.size(), 13U) << "base 1 + floor(128 * 0.1)";
	for (const world::WorldPoint& spot : umbrella->builderSpots) {
		EXPECT_TRUE(topology.isOnFoundation(floor.id, spot));
	}
}

// On a narrow band round a courtyard the spots off the outer edge and off the courtyard's lie along the same middle: they
// keep their spacing, so that each has ground a builder may stand on.
TEST_F(BuilderSpotEmissionTest, ANarrowFloorRoundACourtyardKeepsItsSpotsApart) {
	const world::Frame&	   frame = construction::test::landingFrame();
	const geometry::Ring   outline = construction::test::boxRing({0, 0}, {20000, 20000});
	const cw::CommitResult floor = topology.commitFoundation(frame, outline, "wood");
	ASSERT_TRUE(floor.ok());
	const EntityID blueprint = createBlueprint(StructureKind::Foundation, floor.id);
	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);
	refresh();
	const float spacing = assets::ConstructionRegistry::Get().constraints().builderSpotMinSpacingMeters;
	for (const std::int64_t band : {1000, 1200, 1700, 2500}) {
		SCOPED_TRACE(band);
		geometry::Ring open = construction::test::boxRing({band, band}, {20000 - band, 20000 - band});
		std::ranges::reverse(open);
		ASSERT_EQ(topology.reshapeFoundation(floor.id, frame, geometry::RegionPolygon{outline, {open}}), cw::CommitStatus::Ok);
		construction->followReshapedFoundation(blueprint);
		const cw::Foundation&				  placed = *topology.get(floor.id);
		const std::vector<world::WorldPoint>& spots = GoalTaskRegistry::Get().getGoalByDestination(blueprint)->builderSpots;
		EXPECT_EQ(spots.size(), 1U + static_cast<std::size_t>(geometry::regionAreaSquareMeters(placed.region()) / 10.0));
		for (std::size_t spot = 0; spot < spots.size(); ++spot) {
			EXPECT_GE(cw::builderSpotSlack(spots, spot), 0.5F * spacing - 0.001F) << "spot " << spot;
			EXPECT_TRUE(topology.isOnFoundation(floor.id, spots[spot]));
			EXPECT_TRUE(cw::standServesBuilderSpot(spots, spot, spots[spot], &placed.ring, spacing, placed.holes)) << "spot " << spot;
		}
	}
}

// A cut on a foundation being built, its umbrella Available with three spots on 20 m2: the umbrella keeps
// its identity, moves to the new site, and takes the spots of the 10 m2 ring left, all on it; the spots
// do not move again while it stays Available.
TEST_F(BuilderSpotEmissionTest, ACutWhileBuildingMovesTheSpotsOntoWhatIsLeft) {
	const cw::FoundationId foundationId = commitTwentySquareMeterFoundation();
	auto				   blueprint = createBlueprint(StructureKind::Foundation, foundationId);
	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);
	auto& registry = GoalTaskRegistry::Get();
	refresh();
	const auto* goal = registry.getGoalByDestination(blueprint);
	ASSERT_NE(goal, nullptr);
	ASSERT_EQ(goal->status, GoalStatus::Available);
	ASSERT_EQ(goal->builderSpots.size(), 3U);
	const uint64_t goalId = goal->id;

	ASSERT_EQ(construction::test::reshapeFoundation(topology, foundationId, construction::test::points({{0, 0}, {4000, 0}, {4000, 2500}, {0, 2500}})), cw::CommitStatus::Ok);
	ecs::setPosition(*world, blueprint, fromLanding(2.0F, 1.25F));
	construction->followReshapedFoundation(blueprint);

	const auto* followed = registry.getGoalByDestination(blueprint);
	ASSERT_NE(followed, nullptr);
	EXPECT_EQ(followed->id, goalId);
	EXPECT_EQ(followed->destinationPosition, fromLanding(2.0F, 1.25F));
	ASSERT_EQ(followed->builderSpots.size(), 2U) << "10 m2: base 1 + floor(10 * 0.1)";
	const FootprintBounds footprint{topology.get(foundationId)->ring};
	for (const world::WorldPoint& spot : followed->builderSpots) {
		EXPECT_TRUE(footprint.contains(spot)) << "spot (" << world::offset(kLanding, spot).x << ", " << world::offset(kLanding, spot).y << ") is off what is left";
	}
	const std::vector<world::WorldPoint> spots = followed->builderSpots;
	refresh();
	EXPECT_EQ(registry.getGoalByDestination(blueprint)->builderSpots, spots);
}

TEST_F(BuilderSpotEmissionTest, AWallsUmbrellaHasNoSpots) {
	const cw::FoundationId foundationId = commitTwentySquareMeterFoundation();
	ASSERT_TRUE(topology.setState(foundationId, cw::FoundationState::Built));
	cw::SegmentCommitResult segment = topology.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", foundationId, topology.version());
	ASSERT_TRUE(segment.ok());
	auto blueprint = createBlueprint(StructureKind::Wall, segment.id);
	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);

	refresh();

	const auto* goal = GoalTaskRegistry::Get().getGoalByDestination(blueprint);
	ASSERT_NE(goal, nullptr);
	ASSERT_EQ(goal->status, GoalStatus::Available);
	EXPECT_TRUE(goal->builderSpots.empty());
}

// A wall's umbrella carries the sides its builders may stand on, worked out again on the next frame once
// a wall completing beside it closes its loop, or the door that leads out of it is locked or unlocked.
TEST_F(BuilderSpotEmissionTest, AWallsUmbrellaTakesItsSidesAndFollowsTheWallsRoundIt) {
	const cw::FoundationId foundationId = commitTwentySquareMeterFoundation();
	ASSERT_TRUE(topology.setState(foundationId, cw::FoundationState::Built));
	cw::SegmentCommitResult segment = topology.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "wood", "thin", foundationId, topology.version());
	ASSERT_TRUE(segment.ok());
	auto blueprint = createBlueprint(StructureKind::Wall, segment.id);
	world->getComponent<StructureBlueprint>(blueprint)->recordDelivery("Wood", 10);

	refresh();

	const auto* goal = GoalTaskRegistry::Get().getGoalByDestination(blueprint);
	ASSERT_NE(goal, nullptr);
	ASSERT_EQ(goal->status, GoalStatus::Available);
	EXPECT_EQ(goal->wallStands.size(), 2U) << "a lone wall closes nothing: either side";

	cw::SegmentId last = cw::kInvalidSegment;
	for (const auto& [from, to] : {std::pair<geometry::Vec2i64, geometry::Vec2i64>{{4000, 0}, {4000, 5000}},
								   {{4000, 5000}, {0, 5000}},
								   {{0, 5000}, {0, 0}}}) {
		const cw::SegmentCommitResult other = topology.commitSegment(construction::test::landingFrame(), from, to, "wood", "thin", foundationId, topology.version());
		ASSERT_TRUE(other.ok());
		topology.setSegmentState(other.id, cw::FoundationState::Built);
		last = other.id;
	}
	world->update(0.016F);

	const auto* closing = GoalTaskRegistry::Get().getGoalByDestination(blueprint);
	ASSERT_EQ(closing->wallStands.size(), 1U) << "it now closes a doorless room";
	EXPECT_LT(closing->wallStands.front().outward.y, 0.0F) << "its builders stand outside the room, which lies at y > 0";

	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	const cw::OpeningId door = topology.addOpening(last, 0.5F, "Door", "Wood", "Regular");
	ASSERT_TRUE(topology.setOpeningState(door, cw::FoundationState::Built));
	const auto sidesNextFrame = [&] {
		world->update(0.016F);
		return GoalTaskRegistry::Get().getGoalByDestination(blueprint)->wallStands.size();
	};
	EXPECT_EQ(sidesNextFrame(), 2U) << "the door leads out";
	ASSERT_TRUE(topology.setDoorSetting(door, cw::DoorSetting::LockedClosed));
	EXPECT_EQ(sidesNextFrame(), 1U) << "locked";
	ASSERT_TRUE(topology.setDoorSetting(door, cw::DoorSetting::Ordinary));
	EXPECT_EQ(sidesNextFrame(), 2U) << "unlocked";
}

// ============================================================================
// constructionSiteFootprints: a blueprint's footprint is a site to keep off, a built foundation's is not,
// but a part of one pending removal is.
// ============================================================================

TEST(ConstructionSystemTests, ConstructionSitesAreTheFoundationsNotBuiltAndThePartsBeingRemoved) {
	construction::ConstructionWorld topology;
	const auto						blueprint = construction::test::commitFoundation(topology, construction::test::points(geometry::Ring{{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}), "wood");
	const auto						built = construction::test::commitFoundation(topology, construction::test::points(geometry::Ring{{10000, 0}, {14000, 0}, {14000, 4000}, {10000, 4000}}), "wood");
	ASSERT_TRUE(blueprint.ok());
	ASSERT_TRUE(built.ok());
	ASSERT_TRUE(topology.setState(built.id, construction::FoundationState::Built));

	const std::vector<FootprintBounds> sites = constructionSiteFootprints(topology);
	ASSERT_EQ(sites.size(), 1U);
	EXPECT_TRUE(anyFootprintContains(sites, fromLanding(2.0F, 2.0F))) << "inside the blueprint";
	EXPECT_FALSE(anyFootprintContains(sites, fromLanding(12.0F, 2.0F))) << "inside the built foundation";

	ASSERT_TRUE(construction::test::commitRemoval(
						topology, built.id,
						construction::test::points(geometry::Ring{{13000, 0}, {14000, 0}, {14000, 2000}, {13000, 2000}}),
						construction::test::points(geometry::Ring{{10000, 0}, {13000, 0}, {13000, 2000}, {14000, 2000}, {14000, 4000}, {10000, 4000}})
					)
					.ok());
	const std::vector<FootprintBounds> withRemoval = constructionSiteFootprints(topology);
	ASSERT_EQ(withRemoval.size(), 2U);
	EXPECT_TRUE(anyFootprintContains(withRemoval, fromLanding(13.5F, 1.0F))) << "the part being removed";
	EXPECT_FALSE(anyFootprintContains(withRemoval, fromLanding(12.0F, 2.0F))) << "the floor that stays";
}

// A part being removed with the courtyard in it: the open ground is no site, and a wall by the courtyard, on what
// goes, holds the work until it is down.
TEST_F(OpeningHostGateTest, ARemovalRoundACourtyardWaitsOnTheWallBesideIt) {
	const cw::FoundationId floor = construction::test::floorRoundACourtyard(topology, construction::test::landingFrame());
	const cw::SegmentId	   beside =
		topology.commitSegment(construction::test::landingFrame(), {4000, 3000}, {8000, 3000}, "wood", "thin", floor, topology.version())
			.id;
	const cw::RemovalCommitResult removal = topology.commitRemoval(
		floor,
		construction::test::landingFrame(),
		geometry::RegionPolygon{construction::test::boxRing({2000, 0}, {12000, 12000}), {construction::test::kCourtyardOpen}},
		construction::test::boxRing({0, 0}, {2000, 12000})
	);
	ASSERT_TRUE(removal.ok());
	const std::vector<FootprintBounds> sites = constructionSiteFootprints(topology);
	ASSERT_EQ(sites.size(), 1U);
	EXPECT_TRUE(anyFootprintContains(sites, fromLanding(10.0F, 6.0F)));
	EXPECT_FALSE(anyFootprintContains(sites, fromLanding(6.0F, 6.0F))) << "the courtyard";

	const EntityID order = createBuiltDemolishing(StructureKind::FloorRemoval, removal.id, {10.0F, 6.0F});
	refresh();
	const GoalTask* goal = GoalTaskRegistry::Get().getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->status, GoalStatus::Blocked);
	ASSERT_TRUE(topology.removeSegment(beside));
	refresh();
	goal = GoalTaskRegistry::Get().getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->status, GoalStatus::Available);
}
