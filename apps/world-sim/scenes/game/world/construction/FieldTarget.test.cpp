// Drawing a field with the shared tools: what is refused and in which words, which way its rows run, and what a click
// leaves on the ground.

#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/DrawingSystemFixture.test.h"
#include "scenes/game/world/construction/FieldClearing.h"
#include "scenes/game/world/construction/FieldGeometryCache.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/DrawnAreas.h>
#include <ecs/EntityPosition.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/systems/ConstructionSystem.h>
#include <fields/FieldConfig.h>
#include <fields/FieldEntity.h>
#include <fields/FieldStore.h>
#include <polygon/Polygon.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/MadeUpGround.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using world_sim::testing::kViewportHeight;
using world_sim::testing::kViewportWidth;

namespace {

	using Toast = std::pair<std::string, std::string>;

	class FieldTargetTest : public world_sim::testing::DrawingVisibilityTest {
	  protected:
		void SetUp() override {
			DrawingVisibilityTest::SetUp();
			if (!drawing) {
				return;
			}
			areas.emplace(drawing->world(), store);
			drawing->setFields(store, *areas);
		}
		void TearDown() override {
			drawing.reset();
			DrawingVisibilityTest::TearDown();
		}

		// With Alt held, so no snap moves a point.
		void place(std::initializer_list<glm::vec2> corners) {
			for (const glm::vec2 corner : corners) {
				const glm::vec2 screen = seen.screenOf(corner);
				drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			}
		}
		void press(glm::vec2 corner) {
			const glm::vec2 screen = seen.screenOf(corner);
			drawing->handlePress(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		}
		void dragTo(glm::vec2 corner) {
			const glm::vec2 screen = seen.screenOf(corner);
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		}
		void drawRectangle(glm::vec2 from, glm::vec2 to) {
			press(from);
			place({to});
		}
		// The Paint tool on, for a field, with this brush.
		void pickPaint(geometry::BrushShape shape, float widthMeters) {
			world_sim::UserSettings::Get().drawing.brushShape = shape;
			world_sim::UserSettings::Get().drawing.brushWidthMeters = widthMeters;
			drawing->pickAreaTool(drawing->fields(), assets::DrawingMode::Paint);
		}
		// Pressed at the first place and dragged through the rest, the button still held.
		void hold(const std::vector<glm::vec2>& path) {
			press(path.front());
			for (const glm::vec2 at : path) {
				dragTo(at);
			}
		}
		[[nodiscard]] double areaOfOnlyField() const {
			return store.all().size() == 1 ? geometry::signedAreaSquareMeters(store.all().front().ring) : 0.0;
		}
		[[nodiscard]] Toast lastToast() const { return toasts.empty() ? Toast{} : toasts.back(); }

		fields::FieldStore store{
			fields::loadFieldConfig(test_support::repoRoot() / "assets" / "config" / "fields" / "fields.xml").config
		};
		std::optional<construction::DrawnAreas> areas;
	};

} // namespace

TEST_F(FieldTargetTest, ARectangleBecomesAFieldWithItsNameAndItsEntity) {
	drawing->pickAreaTool(drawing->fields(), assets::DrawingMode::Rectangle);
	EXPECT_EQ(world_sim::UserSettings::Get().drawing.fieldMode, assets::DrawingMode::Rectangle);
	drawRectangle({-6.0F, -4.0F}, {6.0F, 4.0F});
	ASSERT_EQ(store.all().size(), 1U);
	const fields::Field& field = store.all().front();
	EXPECT_NEAR(geometry::signedAreaSquareMeters(field.ring), 96.0, 0.1);
	EXPECT_TRUE(seen.world.isAlive(field.entity));
	EXPECT_EQ(lastToast(), Toast("Field placed", "Field 1"));
	EXPECT_TRUE(drawing->world().foundations().empty());
	EXPECT_EQ(drawing->status().use, world_sim::AreaUse::Field) << "ready for the next one";
	EXPECT_EQ(drawing->fields().modify(), nullptr) << "no Modify to offer";
}

TEST_F(FieldTargetTest, APointIsRefusedAsSoonAsItIsWrong) {
	drawing->activateAreaTool(drawing->fields(), assets::DrawingMode::Freeform);
	place({{-6.0F, -4.0F}, {-5.8F, -4.0F}});
	EXPECT_EQ(lastToast(), Toast("Invalid point", "points too close"));
	place({{6.0F, 4.0F}, {6.0F, -4.0F}, {-6.0F, 4.0F}});
	EXPECT_EQ(lastToast(), Toast("Invalid point", "shape crosses itself"));
	EXPECT_EQ(drawing->status().pointCount, 3);
	place({world_sim::testing::kUnseenPoint});
	EXPECT_EQ(lastToast(), Toast("Can't put a field here", "the area is unexplored"));
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_TRUE(store.all().empty());
}

TEST_F(FieldTargetTest, AShapeIsRefusedForItsSizeAndForWhatItOverlaps) {
	drawing->activateAreaTool(drawing->fields(), assets::DrawingMode::Rectangle);
	drawRectangle({0.0F, 0.0F}, {1.0F, 1.0F});
	EXPECT_EQ(lastToast(), Toast("Cannot place", "area too small"));
	drawing->cancel();
	drawRectangle({-8.0F, -8.0F}, {-2.0F, -2.0F});
	ASSERT_EQ(store.all().size(), 1U);
	drawRectangle({-4.0F, -4.0F}, {4.0F, 4.0F});
	EXPECT_EQ(lastToast(), Toast("Cannot place", "overlaps Field 1"));
	drawing->cancel();

	ASSERT_TRUE(construction::test::commitFoundation(
					drawing->world(), construction::test::pointsAtMeters({{2.0F, 2.0F}, {8.0F, 2.0F}, {8.0F, 8.0F}, {2.0F, 8.0F}}), "Wood"
	).ok());
	drawRectangle({0.0F, 0.0F}, {5.0F, 5.0F});
	EXPECT_EQ(lastToast(), Toast("Cannot place", "overlaps a foundation"));
	EXPECT_EQ(store.all().size(), 1U);
}

// Without it the strip counts for a shape the click would refuse, or gives a wrong number where a chunk isn't placed.
TEST_F(FieldTargetTest, TheStripCountsWhatTheShapeWouldClear) {
	auto&					registry = assets::AssetRegistry::Get();
	assets::AssetDefinition tree;
	tree.defName = "Test_StripTree";
	tree.noun = {.one = "tree", .other = "trees"};
	tree.capabilities.harvestable = assets::HarvestableCapability{};
	registry.registerTestDefinition(std::move(tree));
	for (const glm::vec2 at : {glm::vec2{-3.5F, -3.5F}, glm::vec2{2.0F, 0.0F}}) {
		const ecs::EntityID standing = seen.world.createEntity();
		ecs::setPosition(seen.world, standing, ecs::test::pointFromLanding(at));
		seen.world.addComponent<ecs::Appearance>(standing, ecs::Appearance{.defName = "Test_StripTree"});
	}
	auto& construction = seen.world.registerSystem<ecs::ConstructionSystem>();
	drawing->activateAreaTool(drawing->fields(), assets::DrawingMode::Rectangle);
	press({-4.0F, -4.0F});
	EXPECT_EQ(drawing->status().clears, "") << "no shape yet";
	dragTo({4.0F, 4.0F});
	EXPECT_EQ(drawing->status().clears, "2 trees");
	dragTo({0.0F, 4.0F});
	EXPECT_EQ(drawing->status().clears, "1 tree");
	dragTo({-3.0F, -3.0F});
	EXPECT_EQ(drawing->status().clears, "") << "too small to place";

	world::globe::test_support::MadeUpGround unplaced(world::WorldGrid::active().planet());
	assets::PlacementExecutor				 executor(registry);
	construction.setPlacementData(&executor, &unplaced.keeper());
	dragTo({4.0F, 3.0F});
	EXPECT_EQ(drawing->status().clears, "") << "not known";
	registry.clearDefinitions();
}

// A click is one dab. Its corners are 0.3 m apart, nearer than two points placed by hand may be.
TEST_F(FieldTargetTest, AClickPaintsOneDab) {
	pickPaint(geometry::BrushShape::Circle, 3.0F);
	press({1.0F, 1.0F});
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	EXPECT_TRUE(store.all().empty()) << "nothing before the release";
	place({{1.0F, 1.0F}});
	EXPECT_NEAR(areaOfOnlyField(), 7.02, 0.05) << lastToast().second;
	EXPECT_EQ(lastToast(), Toast("Field placed", "Field 1"));
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Paint) << "ready for the next one";
	EXPECT_FALSE(drawing->hasPendingPress());
}

// Every move between two frames is painted, not a straight sweep from where one frame found the pointer to the next.
TEST_F(FieldTargetTest, AFastStrokeGoesWhereThePointerWent) {
	pickPaint(geometry::BrushShape::Square, 2.0F);
	press({-4.0F, -4.0F});
	const glm::vec2 corner = seen.screenOf({-4.0F, 4.0F});
	drawing->paintTo(corner.x, corner.y, kViewportWidth, kViewportHeight);
	drawing->refreshStroke();
	EXPECT_NEAR(drawing->status().areaSquareMeters, 20.0, 0.1) << "seen before the release, wherever the pointer went on to";
	place({{4.0F, 4.0F}});
	EXPECT_NEAR(areaOfOnlyField(), 36.0, 0.3) << lastToast().second;
}

// As GameScene zooms while painting. The view's middle is over other ground, so without it a band would be painted.
TEST_F(FieldTargetTest, AZoomWhilePaintingPaintsNoBand) {
	pickPaint(geometry::BrushShape::Square, 2.0F);
	hold({{-4.0F, 0.0F}, {4.0F, 0.0F}});
	const double	painted = drawing->status().areaSquareMeters;
	const glm::vec2 pointer = seen.screenOf({4.0F, 0.0F});
	for (const std::size_t index : {std::size_t{5}, std::size_t{11}, world::kDefaultZoomIndex}) {
		ASSERT_TRUE(seen.camera.zoomAbout(pointer, index, kViewportWidth, kViewportHeight, world::kBasePixelsPerMeter, {}));
		drawing->followZoom();
		drawing->handleMouseMove(pointer.x, pointer.y, kViewportWidth, kViewportHeight, false);
		EXPECT_NEAR(drawing->status().areaSquareMeters, painted, 0.05) << seen.camera.zoom();
	}
	dragTo({4.0F, 4.0F});
	EXPECT_NEAR(drawing->status().areaSquareMeters, painted + 8.0, 0.1) << "and goes on from there";
	place({{4.0F, 4.0F}});
	EXPECT_NEAR(areaOfOnlyField(), painted + 8.0, 0.1) << lastToast().second;
}

// Whatever is given as one is drawn as a building, and every place asked for on the screen is held against its outline.
TEST_F(FieldTargetTest, AFieldBeingDrawnIsNoBuildingToTheView) {
	pickPaint(geometry::BrushShape::Circle, 4.0F);
	hold({{-4.0F, 0.0F}, {4.0F, 0.0F}});
	EXPECT_TRUE(drawing->previewOutline().empty());
	drawing->cancel();
	drawing->pickMode(assets::DrawingMode::Rectangle);
	press({-4.0F, -4.0F});
	dragTo({4.0F, 4.0F});
	EXPECT_TRUE(drawing->previewOutline().empty());
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	press({-4.0F, -4.0F});
	dragTo({4.0F, 4.0F});
	EXPECT_EQ(drawing->previewOutline().size(), 4U);
}

TEST_F(FieldTargetTest, EscDropsWhatIsBeingPainted) {
	pickPaint(geometry::BrushShape::Circle, 4.0F);
	hold({{-4.0F, 0.0F}, {4.0F, 0.0F}});
	EXPECT_TRUE(drawing->cancel());
	place({{4.0F, 0.0F}});
	EXPECT_TRUE(store.all().empty()) << "the release of a dropped stroke";
	EXPECT_TRUE(toasts.empty());
	EXPECT_TRUE(drawing->isActive());
	EXPECT_TRUE(drawing->cancel());
	EXPECT_FALSE(drawing->isActive()) << "a second Esc leaves the tool";
}

// The window has lost the focus, and the release that follows is not the player's.
TEST_F(FieldTargetTest, AReleaseAfterTheStrokeWasDroppedPlacesNothing) {
	pickPaint(geometry::BrushShape::Circle, 4.0F);
	for (const bool onTheWorld : {true, false}) {
		hold({{-4.0F, 0.0F}, {4.0F, 0.0F}});
		drawing->cancelPress();
		EXPECT_FALSE(drawing->hasPendingPress());
		if (onTheWorld) {
			place({{4.0F, 0.0F}});
		} else {
			drawing->releaseStroke();
		}
		EXPECT_TRUE(store.all().empty()) << onTheWorld;
		EXPECT_TRUE(toasts.empty()) << onTheWorld;
	}
	EXPECT_TRUE(drawing->isActive());

	hold({{-4.0F, 0.0F}, {4.0F, 0.0F}});
	drawing->turnRows(1, false);
	EXPECT_NE(drawing->status().rowMillidegrees, 0);
	drawing->cancelPress();
	hold({{-4.0F, 0.0F}, {4.0F, 0.0F}});
	EXPECT_EQ(drawing->status().rowMillidegrees, 0) << "a dropped stroke takes its turn with it";
}

// The button comes up over the interface or outside the window, where the tool is paused.
TEST_F(FieldTargetTest, AStrokeLetGoOffTheWorldIsPlacedAsShown) {
	pickPaint(geometry::BrushShape::Square, 2.0F);
	hold({{-4.0F, 0.0F}, {4.0F, 0.0F}});
	drawing->pause();
	EXPECT_TRUE(drawing->status().valid);
	drawing->releaseStroke();
	EXPECT_NEAR(areaOfOnlyField(), 20.0, 0.1) << lastToast().second;
	drawing->releaseStroke();
	EXPECT_EQ(store.all().size(), 1U) << "with nothing held";
}

// What a colonist has seen since the last move counts, though nothing drawn on the ground has changed.
TEST_F(FieldTargetTest, AStrokeHeldStillIsJudgedAgainBeforeAndAsItIsLetGo) {
	pickPaint(geometry::BrushShape::Circle, 4.0F);
	hold({{35.0F, 0.0F}, {42.0F, 0.0F}});
	ASSERT_EQ(drawing->status().message, "the area is unexplored");
	seen.visibility.revealLanding(ecs::test::fromLanding(0.0, 0.0), 60.0F);
	drawing->refreshStroke(std::chrono::steady_clock::now() + std::chrono::milliseconds{300});
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	drawing->cancel();

	hold({{95.0F, 0.0F}, {102.0F, 0.0F}});
	ASSERT_EQ(drawing->status().message, "the area is unexplored");
	seen.visibility.revealLanding(ecs::test::fromLanding(60.0, 0.0), 60.0F);
	drawing->releaseStroke();
	EXPECT_EQ(store.all().size(), 1U) << lastToast().second;
}

TEST_F(FieldTargetTest, APaintedRingIsRefusedUntilItsMiddleIsPainted) {
	const std::vector<glm::vec2> ring{{-3.0F, -3.0F}, {3.0F, -3.0F}, {3.0F, 3.0F}, {-3.0F, 3.0F}, {-3.0F, -3.0F}};
	pickPaint(geometry::BrushShape::Square, 2.0F);
	hold(ring);
	EXPECT_FALSE(drawing->status().valid);
	place({ring.back()});
	EXPECT_EQ(lastToast(), Toast("Can't put a field here", "would enclose a hole"));
	EXPECT_TRUE(store.all().empty());

	hold(ring);
	for (const glm::vec2 at : {glm::vec2{-3.0F, -1.0F}, glm::vec2{3.0F, -1.0F}, glm::vec2{3.0F, 1.0F}}) {
		dragTo(at);
	}
	EXPECT_EQ(drawing->status().message, "would enclose a hole");
	dragTo({-3.0F, 1.0F});
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	place({{-3.0F, 1.0F}});
	EXPECT_NEAR(areaOfOnlyField(), 64.0, 0.3) << lastToast().second;
}

TEST_F(FieldTargetTest, APaintedFieldIsRefusedOverAnotherAndAlongItsEdge) {
	drawing->pickAreaTool(drawing->fields(), assets::DrawingMode::Rectangle);
	drawRectangle({-8.0F, -8.0F}, {-2.0F, -2.0F});
	ASSERT_EQ(store.all().size(), 1U);
	pickPaint(geometry::BrushShape::Square, 3.0F);
	press({-0.6F, -5.0F});
	EXPECT_EQ(drawing->status().message, "overlaps Field 1") << "by 0.1 m";
	place({{-0.6F, -5.0F}});
	EXPECT_EQ(lastToast(), Toast("Cannot place", "overlaps Field 1"));
	EXPECT_EQ(store.all().size(), 1U);
	press({-0.5F, -5.0F});
	place({{-0.5F, -5.0F}});
	EXPECT_EQ(lastToast(), Toast("Cannot place", "overlaps Field 1")) << "along the edge";
	EXPECT_EQ(store.all().size(), 1U);
	press({-0.4F, -5.0F});
	place({{-0.4F, -5.0F}});
	EXPECT_EQ(store.all().size(), 2U) << lastToast().second;
}

TEST_F(FieldTargetTest, AStrokeOfTooManyPointsPlacesNothingAndSaysSo) {
	fields::FieldConfig few = store.config();
	few.outline.maxPoints = 40;
	fields::FieldStore			   small(few);
	const construction::DrawnAreas smallAreas(drawing->world(), small);
	drawing->setFields(small, smallAreas);
	pickPaint(geometry::BrushShape::Circle, 1.0F);
	const glm::vec2 middle{0.0F, 0.0F};
	hold({middle, {7.0F, 0.0F}, middle, {0.0F, 7.0F}, middle, {-7.0F, 0.0F}, middle, {0.0F, -7.0F}});
	EXPECT_EQ(drawing->status().message, "too complex");
	place({{0.0F, -7.0F}});
	EXPECT_EQ(lastToast(), Toast("Cannot place", "Shape too complex: 40 points at most"));
	EXPECT_TRUE(small.all().empty());
	EXPECT_FALSE(drawing->hasPendingPress());
	drawing->setFields(store, *areas);
}

// A bend has no straight edge to speak of: its rows run the way it lies, and a round dab's to the east.
TEST_F(FieldTargetTest, APaintedBendsRowsRunAlongIt) {
	pickPaint(geometry::BrushShape::Circle, 4.0F);
	std::vector<glm::vec2> bend;
	for (int degrees = 15; degrees <= 75; degrees += 2) {
		const float radians = static_cast<float>(degrees) * std::numbers::pi_v<float> / 180.0F;
		bend.push_back(glm::vec2{-5.6F, -5.6F} + 8.0F * glm::vec2{std::cos(radians), std::sin(radians)});
	}
	hold(bend);
	ASSERT_TRUE(drawing->status().rowMillidegrees.has_value());
	EXPECT_NEAR(*drawing->status().rowMillidegrees, 135'000, 2000);
	drawing->cancel();
	press({0.0F, 0.0F});
	EXPECT_EQ(drawing->status().rowMillidegrees, 0);
}

TEST_F(FieldTargetTest, TheBrushStaysAsItWasPressed) {
	using geometry::BrushShape;
	pickPaint(BrushShape::Circle, 4.0F);
	EXPECT_TRUE(drawing->stepBrush(true));
	EXPECT_NEAR(drawing->status().brushWidthMeters, 4.4F, 1e-4F);
	EXPECT_TRUE(drawing->pickBrushShape(BrushShape::Square));
	EXPECT_FALSE(drawing->pickBrushShape(BrushShape::Square)) << "it is that already";
	press({0.0F, 0.0F});
	EXPECT_FALSE(drawing->stepBrush(true));
	EXPECT_FALSE(drawing->pickBrushShape(BrushShape::Circle));
	EXPECT_NEAR(drawing->status().brushWidthMeters, 4.4F, 1e-4F);
	EXPECT_EQ(drawing->status().brushShape, BrushShape::Square);
	drawing->cancel();
	EXPECT_TRUE(drawing->stepBrush(false));
	drawing->pickMode(assets::DrawingMode::Rectangle);
	EXPECT_FALSE(drawing->stepBrush(false)) << "no brush in hand";
}

TEST_F(FieldTargetTest, AFoundationIsNeverPainted) {
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	EXPECT_FALSE(drawing->status().offersPaint);
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Paint);
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Freeform);
	EXPECT_EQ(world_sim::UserSettings::Get().drawing.foundationMode, assets::DrawingMode::Freeform);
	drawing->pickAreaTool(drawing->fields(), assets::DrawingMode::Freeform);
	EXPECT_TRUE(drawing->status().offersPaint);
}

// While the brush is held the outline changes with every move, and what lies on it is counted a few times a second.
TEST(KeptLookTest, AHeldOutlineIsNotLookedOverOnEveryMove) {
	const auto outlineTo = [](float side) {
		return world::PointRing{
			ecs::test::pointFromLanding({0.0F, 0.0F}), ecs::test::pointFromLanding({side, 0.0F}), ecs::test::pointFromLanding({side, side})
		};
	};
	int		   looks = 0;
	const auto look = [&looks] {
		++looks;
		return ecs::FieldLeft{};
	};
	const std::chrono::steady_clock::time_point start{};
	world_sim::KeptLook							kept;
	const auto									looksAfter = [&](float side, bool held, int milliseconds) {
		 (void)kept.over(outlineTo(side), held, start + std::chrono::milliseconds{milliseconds}, look);
		 return looks;
	};
	EXPECT_EQ(looksAfter(4.0F, true, 0), 1);
	EXPECT_EQ(looksAfter(5.0F, true, 0), 1);
	EXPECT_EQ(looksAfter(6.0F, true, 249), 1);
	EXPECT_EQ(looksAfter(6.0F, true, 250), 2) << "the brush has stopped, and this is where";
	EXPECT_EQ(looksAfter(6.0F, true, 1249), 2);
	EXPECT_EQ(looksAfter(6.0F, true, 1250), 3) << "what lies there changes too";
	EXPECT_EQ(looksAfter(7.0F, false, 1250), 4) << "an outline not held is looked over as soon as it changes";
}

// Along the longest edge until the player turns them, then as turned, for that shape alone.
TEST_F(FieldTargetTest, RowsFollowTheLongestEdgeUntilTurned) {
	drawing->activateAreaTool(drawing->fields(), assets::DrawingMode::Rectangle);
	EXPECT_TRUE(drawing->turnRows(1, false)) << "taken, with no shape to turn";
	press({-4.0F, -4.0F});
	EXPECT_FALSE(drawing->status().rowMillidegrees.has_value());
	dragTo({4.0F, -1.0F});
	EXPECT_EQ(drawing->status().rowMillidegrees, 0);
	dragTo({-1.0F, 4.0F});
	EXPECT_EQ(drawing->status().rowMillidegrees, 90'000);
	drawing->turnRows(1, false);
	EXPECT_EQ(drawing->status().rowMillidegrees, 105'000);
	drawing->turnRows(-1, true);
	EXPECT_EQ(drawing->status().rowMillidegrees, 104'000);
	dragTo({4.0F, -1.0F});
	EXPECT_EQ(drawing->status().rowMillidegrees, 104'000) << "the shape changes and the player's turn stays";
	place({{4.0F, -1.0F}});
	ASSERT_EQ(store.all().size(), 1U) << lastToast().second;
	EXPECT_EQ(store.all().front().rowMillidegrees, 104'000);

	press({-4.0F, 1.0F});
	dragTo({4.0F, 4.0F});
	EXPECT_EQ(drawing->status().rowMillidegrees, 0);
	drawing->turnRows(1, false);
	drawing->cancel();
	press({-4.0F, 1.0F});
	dragTo({4.0F, 4.0F});
	EXPECT_EQ(drawing->status().rowMillidegrees, 0) << "a dropped shape takes its turn with it";

	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	EXPECT_FALSE(drawing->turnRows(1, false));
}

// Out from one corner of a foundation turned 20 degrees and back to the next: its edge is the field's, to the millimetre.
TEST_F(FieldTargetTest, AFieldIsDrawnFlushToATurnedFoundation) {
	const glm::vec2 west{-6.0F, 2.0F};
	const glm::vec2 along{0.93969F, 0.34202F};
	const glm::vec2 out{0.34202F, -0.93969F};
	const glm::vec2 east = west + 8.0F * along;
	ASSERT_TRUE(construction::test::commitFoundation(
					drawing->world(), construction::test::pointsAtMeters({west, east, east - 5.0F * out, west - 5.0F * out}), "Wood"
	).ok());
	const construction::Foundation& foundation = drawing->world().foundations().front();

	drawing->activateAreaTool(drawing->fields(), assets::DrawingMode::Freeform);
	click(east);
	place({east + 5.0F * out, west + 5.0F * out});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast().second;
	click(west);
	ASSERT_EQ(store.all().size(), 1U) << lastToast().second;
	const fields::Field& field = store.all().front();
	EXPECT_EQ(field.frame, drawing->world().frameAt(foundation.ring.front()));
	EXPECT_NEAR(geometry::signedAreaSquareMeters(field.ring), 40.0, 0.5);
	const auto shared = std::ranges::count_if(field.ring, [&foundation](const geometry::Vec2i64& corner) {
		return std::ranges::find(foundation.ringMillimeters, corner) != foundation.ringMillimeters.end();
	});
	EXPECT_EQ(shared, 2);
}

// Its corners along a painted neighbour are the neighbour's, which are nearer each other than placed points may be.
TEST_F(FieldTargetTest, AFieldIsFinishedAlongAPaintedOnesRoundEdge) {
	pickPaint(geometry::BrushShape::Circle, 4.0F);
	press({0.0F, 0.0F});
	place({{0.0F, 0.0F}});
	ASSERT_EQ(store.all().size(), 1U) << lastToast().second;

	drawing->activateAreaTool(drawing->fields(), assets::DrawingMode::Freeform);
	click({2.0F, 0.0F});
	place({{6.0F, 0.0F}, {6.0F, 4.0F}, {0.0F, 4.0F}});
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast().second;
	click({0.0F, 2.0F});
	ASSERT_EQ(store.all().size(), 2U) << lastToast().second;
	EXPECT_NEAR(geometry::signedAreaSquareMeters(store.all().back().ring), 24.0 - 3.12, 0.1) << "less a quarter of the round one";
}

// The ground pass works out a field again only when that field changed.
TEST_F(FieldTargetTest, OnlyAChangedFieldIsWorkedOutAgain) {
	drawing->activateAreaTool(drawing->fields(), assets::DrawingMode::Rectangle);
	drawRectangle({-8.0F, -8.0F}, {-2.0F, -4.0F});
	drawRectangle({2.0F, -8.0F}, {8.0F, -4.0F});
	ASSERT_EQ(store.all().size(), 2U);
	const fields::FieldId first = store.all().front().id;

	world_sim::FieldGeometryCache cache;
	cache.refresh(store, std::nullopt);
	ASSERT_EQ(cache.all().size(), 2U);
	EXPECT_EQ(cache.all().front().rowLines.size(), 3U);
	EXPECT_EQ(cache.outlineBuilds(), 2U);
	EXPECT_EQ(cache.rowBuilds(), 2U);

	ASSERT_EQ(store.rename(first, "By the creek"), "");
	cache.refresh(store, std::nullopt);
	EXPECT_EQ(cache.rowBuilds(), 2U) << "a name is not drawn on the ground";
	cache.refresh(store, world_sim::FieldRowTurn{.field = first, .rowMillidegrees = 90'000});
	EXPECT_EQ(cache.all().front().rowLines.size(), 5U);
	EXPECT_EQ(cache.rowBuilds(), 3U);
	cache.refresh(store, std::nullopt);
	EXPECT_EQ(cache.all().front().rowLines.size(), 3U) << "let go of without being set";
	EXPECT_EQ(cache.outlineBuilds(), 2U);

	ASSERT_EQ(fields::removeField(seen.world, store, first), "");
	cache.refresh(store, std::nullopt);
	ASSERT_EQ(cache.all().size(), 1U);
	EXPECT_NE(cache.all().front().id, first);
	EXPECT_EQ(cache.outlineBuilds(), 2U);
}
