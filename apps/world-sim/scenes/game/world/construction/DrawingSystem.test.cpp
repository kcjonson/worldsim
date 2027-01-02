#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/DrawingStatusHint.h"
#include <construction/ConstructionPoints.test.h>
#include <construction/CourtyardFloor.test.h>

#include "scenes/game/world/CreekWorldFixture.test.h"
#include "scenes/game/world/PlayerVisibilityFixture.test.h"
#include "scenes/game/world/construction/DrawingSystemFixture.test.h"
#include "scenes/game/world/WorldPointer.h"
#include "UserSettings.h"

#include <ecs/ChunkHolds.h>
#include <ecs/EntityPosition.h>
#include <ticks/Tick.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/globe/MadeUpGround.h>
#include <ecs/components/Location.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/DrawnAreas.h>
#include <construction/RoomDetection.h>
#include <fields/FieldStore.h>
#include <construction/SeamClosure.h>
#include <construction/SnapEngine.h>
#include <construction/WallHostInvariant.test.h>
#include <nav/NavInputBuilder.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/NearPlaces.test.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/components/Action.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/StructureHealth.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/ChainWiring.test.h>
#include <ecs/systems/ConstructionSystem.h>

#include <globe/Place.h>

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <ecs/ItemCounts.test.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ecs/TestPlanetClock.test.h>
#include <fields/FieldTestSupport.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using world_sim::testing::constructionConfigFolder;
using world_sim::testing::DrawingVisibilityTest;
using world_sim::testing::DrawingWallChainTest;
using ecs::test::pointFromLanding;
using ecs::test::pointsFromLanding;
using world_sim::testing::landingFrame;
using world_sim::testing::landingMeters;
using world_sim::testing::kDrawingZoom;
using world_sim::testing::kSeenPoint;
using world_sim::testing::kUnseenPoint;
using world_sim::testing::kViewportHeight;
using world_sim::testing::kViewportWidth;
using world_sim::testing::testedSettings;

// What the rounding of its corners may make of the area of one of these floors, none longer than 40 m round.
constexpr float kFloorAreaRounding = 40.0F * ecs::test::kPlaceRoundingMeters;

TEST_F(DrawingVisibilityTest, FoundationPointOnUnseenGroundIsRefusedAsUnexplored) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	click(kSeenPoint);
	ASSERT_EQ(drawing->status().pointCount, 1);
	hover(kUnseenPoint);
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_TRUE(drawing->status().message.find("unexplored") != std::string::npos) << drawing->status().message;
	click(kUnseenPoint);
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(lastToastSaysUnexplored());
}

TEST_F(DrawingVisibilityTest, FoundationOnSeenGroundCommits) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{8.0F, 0.0F}, glm::vec2{8.0F, 8.0F}, glm::vec2{0.0F, 8.0F}}) {
		click(corner);
	}
	click({0.0F, 0.0F});
	EXPECT_EQ(drawing->world().foundations().size(), 1U) << (toasts.empty() ? "no toast" : toasts.back().second);
}

// Within 50 km of a pole nothing is built, so both foundation tools refuse the first corner there with the reason, their
// marker red before the click; just outside it they take one.
TEST_F(DrawingVisibilityTest, TheFirstCornerTooCloseToAPoleIsRefused) {
	seen.visibility.setRevealed(true);
	const auto atKilometers = [](double kilometers) {
		const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
		const double				   degrees = kilometers * 1e6 / static_cast<double>(planet.radiusMillimeters()) * 180.0 / std::numbers::pi;
		return world::WorldPoint(geometry::globe::placeAtLatitudeLongitude(planet, 90.0 - degrees, 31.0));
	};
	constexpr float middleX = static_cast<float>(kViewportWidth) * 0.5F;
	constexpr float middleY = static_cast<float>(kViewportHeight) * 0.5F;
	for (const bool rectangle : {true, false}) {
		SCOPED_TRACE(rectangle ? "rectangle" : "freeform");
		const auto place = [&](double kilometers) {
			restartDrawing();
			seen.camera.setCenter(atKilometers(kilometers));
			if (rectangle) {
				drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
			} else {
				drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
			}
			drawing->handleMouseMove(middleX, middleY, kViewportWidth, kViewportHeight, false);
		};
		const auto press = [&] {
			drawing->handlePress(middleX, middleY, kViewportWidth, kViewportHeight, false);
			drawing->handleClick(middleX, middleY, kViewportWidth, kViewportHeight, false);
		};
		place(49.9);
		EXPECT_TRUE(drawing->previewVerdict().markerInvalid);
		press();
		EXPECT_EQ(drawing->status().pointCount, 0);
		ASSERT_FALSE(toasts.empty());
		EXPECT_TRUE(toasts.back().second.ends_with(construction::validationReason(construction::ValidationCode::TooCloseToPole))) << toasts.back().second;

		place(50.1);
		EXPECT_FALSE(drawing->previewVerdict().markerInvalid);
		press();
		EXPECT_EQ(drawing->status().pointCount, 1);
	}
}

// No foundation is placed in a material the registry does not hold: the dev foundation verb answers a 400 with
// "foundation: " and this refusal, and the tool refuses the close with the same words.
TEST_F(DrawingVisibilityTest, AFoundationInAnUnknownMaterialIsRefused) {
	EXPECT_EQ(world_sim::foundationMaterialRefusal("Wood"), "");
	EXPECT_EQ(world_sim::foundationMaterialRefusal("Driftglass"), "unknown material 'Driftglass'");

	drawing->foundations().setMaterial("Driftglass");
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{8.0F, 0.0F}, glm::vec2{8.0F, 8.0F}, glm::vec2{0.0F, 8.0F}}) {
		click(corner);
	}
	click({0.0F, 0.0F});
	EXPECT_TRUE(drawing->world().foundations().empty());
	ASSERT_FALSE(toasts.empty());
	EXPECT_EQ(toasts.back().first + ": " + toasts.back().second, "Can't build here: foundation: unknown material 'Driftglass'");
}

// A material listed only under <Wall> has no floor to draw: no foundation is placed in it, and walls still are.
TEST_F(DrawingWallChainTest, AFoundationInAMaterialOnlyForWallsIsRefused) {
	const std::filesystem::path	   folder = constructionConfigFolder();
	std::ifstream				   shipped(folder / "materials.xml");
	std::string					   materials((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
	const std::size_t			   wallEnd = materials.find("</Wall>");
	ASSERT_NE(wallEnd, std::string::npos);
	materials.insert(wallEnd, R"(<Material name="Material One">
		<costRatePerSquareMeter>2.0</costRatePerSquareMeter><workRatePerSquareMeter>540.0</workRatePerSquareMeter><hp>40.0</hp>
		<flammability>0.8</flammability><beauty>1.0</beauty><speedModifier>1.0</speedModifier>
		<pattern><palette><color>#808080FF</color></palette></pattern>
		<Preset name="Standard"><thicknessMeters>0.20</thicknessMeters><workMultiplier>6.0</workMultiplier>
			<costMultiplier>1.0</costMultiplier><hpMultiplier>1.0</hpMultiplier><insulation>0.4</insulation></Preset>
	</Material>)");
	const test_support::TempFolder temporary("wall-only-material");
	std::ofstream(temporary.path() / "materials.xml") << materials;
	assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
	ASSERT_TRUE(registry.loadMaterials((temporary.path() / "materials.xml").string()));
	ASSERT_NE(registry.getWallMaterial("Material One"), nullptr);
	EXPECT_EQ(world_sim::foundationMaterialRefusal("Material One"), "Material One has no floor");

	drawing->foundations().setMaterial("Material One");
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{8.0F, 0.0F}, glm::vec2{8.0F, 8.0F}, glm::vec2{0.0F, 8.0F}, glm::vec2{0.0F, 0.0F}}) {
		click(corner);
	}
	EXPECT_TRUE(drawing->world().foundations().empty());
	EXPECT_EQ(lastToast(), "Can't build here: foundation: Material One has no floor");

	hostFoundation(*drawing);
	drawing->activateWallTool();
	drawing->setActiveThicknessPreset("Standard");
	clickFreeform({0.0F, 0.0F});
	clickFreeform({4.0F, 0.0F});
	ASSERT_TRUE(drawing->finishChain());
	EXPECT_EQ(lastToast(), "Wall placed: 1 segment (Material One)");
}

// The pointer on and near the first point: the click closes and commits a valid shape, so the
// preview reads valid and draws the halo, though the point the pointer is on would be refused.
TEST_F(DrawingVisibilityTest, AClosePreviewReadsTheShapeTheClickCommits) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{4.0F, 0.0F}, glm::vec2{4.0F, -4.0F}}) {
		click(corner);
	}
	ASSERT_EQ(drawing->status().pointCount, 3);
	for (const glm::vec2 pointer : {glm::vec2{0.0F, 0.0F}, glm::vec2{0.2F, -0.1F}}) {
		SCOPED_TRACE(::testing::Message() << "pointer at " << pointer.x << ", " << pointer.y);
		hover(pointer);
		const world_sim::DrawingSystem::PreviewVerdict verdict = drawing->previewVerdict();
		EXPECT_TRUE(verdict.closeHalo);
		EXPECT_TRUE(verdict.valid);
	}
	click({0.0F, 0.0F});
	EXPECT_EQ(drawing->world().foundations().size(), 1U) << (toasts.empty() ? "no toast" : toasts.back().second);
}

// The closing edge crosses a built floor: the click refuses the close, so no halo draws and
// the preview reads invalid.
TEST_F(DrawingVisibilityTest, AClosePreviewTheClickRefusesDrawsNoHaloAndReadsInvalid) {
	construction::ConstructionWorld& built = drawing->world();
	const auto floor = construction::test::commitFoundation(built, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{8.0F, -2.0F}, {12.0F, -2.0F}, {12.0F, 2.0F}, {8.0F, 2.0F}}), "Wood");
	ASSERT_TRUE(floor.ok());
	built.setState(floor.id, construction::FoundationState::Built);
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 corner : {glm::vec2{0.0F, -6.0F}, glm::vec2{20.0F, -6.0F}, glm::vec2{20.0F, 6.0F}}) {
		click(corner);
	}
	ASSERT_EQ(drawing->status().pointCount, 3) << (toasts.empty() ? "no toast" : toasts.back().second);
	hover({0.0F, -6.0F});
	const world_sim::DrawingSystem::PreviewVerdict verdict = drawing->previewVerdict();
	EXPECT_FALSE(verdict.closeHalo);
	EXPECT_FALSE(verdict.valid);
	EXPECT_TRUE(verdict.markerInvalid) << "the pointer is on good ground, but the close is refused";
	EXPECT_FALSE(drawing->status().valid) << "the strip reads the close, not the point";
	const std::string shown = drawing->status().message;
	click({0.0F, -6.0F});
	EXPECT_EQ(built.foundations().size(), 1U);
	ASSERT_FALSE(toasts.empty());
	EXPECT_EQ(toasts.back().first, "Cannot close");
	EXPECT_EQ(toasts.back().second, shown);
}

TEST_F(DrawingVisibilityTest, WallPointOnUnseenGroundIsRefusedAsUnexplored) {
	buildAcrossTheEdge();
	drawing->activateWallTool();
	click({36.0F, 4.0F});
	ASSERT_EQ(drawing->status().pointCount, 1);
	click({50.0F, 4.0F});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(lastToastSaysUnexplored());
}

TEST_F(DrawingVisibilityTest, OpeningOnUnseenGroundIsRefusedAsUnexplored) {
	buildAcrossTheEdge();
	drawing->activateOpeningTool("Door");
	click({35.0F, 0.0F});
	EXPECT_EQ(drawing->world().openings().size(), 1U) << (toasts.empty() ? "no toast" : toasts.back().second);
	click({55.0F, 0.0F});
	EXPECT_EQ(drawing->world().openings().size(), 1U);
	EXPECT_TRUE(lastToastSaysUnexplored());
}

TEST_F(DrawingVisibilityTest, AnUnexploredDemolishingWallIsRefusedAsUnexploredWhereverTheVerdictIsRead) {
	buildAcrossTheEdge();
	const ecs::EntityID wallEntity = seen.world.createEntity();
	ecs::StructureBlueprint demolishing;
	demolishing.demolishing = true;
	seen.world.addComponent<ecs::StructureBlueprint>(wallEntity, std::move(demolishing));
	ASSERT_TRUE(drawing->world().setSegmentEntity(drawing->world().segments().front().id, wallEntity));
	drawing->activateOpeningTool("Door");
	hover({55.0F, 0.0F});
	EXPECT_NE(drawing->status().message.find("unexplored"), std::string::npos) << drawing->status().message;
	click({55.0F, 0.0F});
	EXPECT_TRUE(drawing->world().openings().empty());
	EXPECT_TRUE(lastToastSaysUnexplored());
}

TEST_F(DrawingVisibilityTest, RevealTurnsTheRulesOff) {
	seen.visibility.setRevealed(true);
	buildAcrossTheEdge();
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	click(kUnseenPoint);
	EXPECT_EQ(drawing->status().pointCount, 1);
	drawing->activateWallTool();
	click({36.0F, 4.0F});
	click({50.0F, 4.0F});
	EXPECT_EQ(drawing->status().pointCount, 2);
	drawing->activateOpeningTool("Door");
	click({55.0F, 0.0F});
	EXPECT_EQ(drawing->world().openings().size(), 1U);
}

namespace {

	// The snap runs every frame while a tool is active; it is evaluated again only when
	// one of its inputs moved. Each case changes one input and counts evaluations.
	class DrawingSnapMemoTest : public DrawingVisibilityTest {
	  protected:
		// The viewport's centre, which maps to the camera's position (the landing)
		// at every zoom, so a zoom change moves nothing else.
		void hoverCentre(bool freeform = false) {
			drawing->handleMouseMove(kViewportWidth / 2.0F, kViewportHeight / 2.0F, kViewportWidth, kViewportHeight, freeform);
		}
		// Hover twice, so the count after it is one evaluation past `before` exactly when
		// the change forced one and the frame after it reused it.
		std::uint64_t evaluationsAfterHoveringTwice(glm::vec2 meters) {
			hover(meters);
			hover(meters);
			return drawing->snapEvaluationCount();
		}
	};

} // namespace

TEST_F(DrawingSnapMemoTest, AnUnchangedFrameReusesTheSnap) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover(kSeenPoint);
	const std::uint64_t first = drawing->snapEvaluationCount();
	EXPECT_EQ(first, 1U);
	hover(kSeenPoint);
	hover(kSeenPoint);
	EXPECT_EQ(drawing->snapEvaluationCount(), first);
}

TEST_F(DrawingSnapMemoTest, ACursorMoveRecomputes) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint + glm::vec2{1.0F, 0.0F}), before + 1);
}

TEST_F(DrawingSnapMemoTest, PlacingOrRemovingAPointRecomputes) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover(kSeenPoint);
	click(kSeenPoint);
	ASSERT_EQ(drawing->status().pointCount, 1);
	const std::uint64_t placed = drawing->snapEvaluationCount();
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), placed + 1);
	ASSERT_TRUE(drawing->removeLastPoint());
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), placed + 2);
}

TEST_F(DrawingSnapMemoTest, ChangingAnAidRecomputes) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	world_sim::UserSettings::Get().drawing.angleSteps = !world_sim::UserSettings::Get().drawing.angleSteps;
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 1);
}

TEST_F(DrawingSnapMemoTest, ADisplayOnlySettingDoesNotRecompute) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	world_sim::UserSettings::Get().drawing.guideDistances = !world_sim::UserSettings::Get().drawing.guideDistances;
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before);
}

TEST_F(DrawingSnapMemoTest, AConstructionWorldChangeRecomputes) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	ASSERT_TRUE(construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{-30.0F, -30.0F}, {-25.0F, -30.0F}, {-25.0F, -25.0F}, {-30.0F, -25.0F}}), "Wood")
					.ok());
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 1);
}

TEST_F(DrawingSnapMemoTest, AZoomChangeRecomputes) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hoverCentre();
	const std::uint64_t before = drawing->snapEvaluationCount();
	seen.camera.setZoom(2.0F);
	hoverCentre();
	hoverCentre();
	EXPECT_EQ(drawing->snapEvaluationCount(), before + 1);
}

TEST_F(DrawingSnapMemoTest, HoldingAltRecomputes) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hoverCentre();
	const std::uint64_t before = drawing->snapEvaluationCount();
	hoverCentre(/*freeform=*/true);
	hoverCentre(/*freeform=*/true);
	EXPECT_EQ(drawing->snapEvaluationCount(), before + 1);
}

TEST_F(DrawingSnapMemoTest, SwitchingToolsRecomputes) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	drawing->activateWallTool();
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 1);
	drawing->setActiveThicknessPreset("Heavy");
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 2);
}

TEST_F(DrawingSnapMemoTest, SwitchingToolsRecomputesWhenNothingElseInTheKeyChanged) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	drawing->setActiveThicknessPreset("NoSuchPreset");
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	drawing->activateWallTool();
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 1);
}

TEST_F(DrawingWallChainTest, ClickingTheFirstPointClosesAndCommitsTheLoop) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	hover(kRoom[0]);
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	EXPECT_TRUE(drawing->previewVerdict().valid);
	EXPECT_TRUE(drawing->previewVerdict().closeHalo);
	clickWith(*drawing, kRoom[0]);
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	EXPECT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	EXPECT_EQ(drawing->world().vertices().size(), 4U);
	buildEverySegment(drawing->world());
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 1U);
}

// Four walls flush in a foundation of five corners, beside a walled neighbour that shares one side of it: the close is caught
// by the corner the first point stands at rather than by the first point, and with it two walls stand too close. It is
// refused as any close is, before the click and by it, and the chain waits: no wall that was drawn goes missing.
TEST_F(DrawingWallChainTest, ACloseCaughtByACornerIsJudgedAsAnyClose) {
	seen.camera.setCenter(construction::test::drawing::at(0, 0));
	seen.camera.setZoom(10.0F);
	restartDrawing();
	const auto floor = [&](const geometry::Ring& ring) {
		return drawing->world().commitFoundation(construction::test::drawing::landingFrame(), ring, "Wood").id;
	};
	const construction::FoundationId neighbour = floor({{3491, 1492}, {81, 1492}, {81, -2948}, {3688, -2948}});
	floor({{-45, 4330}, {81, 1492}, {3491, 1492}, {4593, 1541}, {4459, 4552}});
	drawing->devCommitWalls(
		construction::test::drawing::points({{183, 1390}, {183, -2846}, {3581, -2846}, {3393, 1390}, {183, 1390}}), "Wood", "Standard", neighbour, true
	);
	ASSERT_EQ(drawing->world().segments().size(), 4U);

	const auto screenOf = [&](const geometry::Vec2i64& millimeters) {
		return seen.camera.worldToScreen(construction::test::drawing::at(millimeters), kViewportWidth, kViewportHeight, world_sim::testing::kPixelsPerMeter);
	};
	const auto clickAt = [&](const geometry::Vec2i64& millimeters) {
		const cedar::Vec2 screen = screenOf(millimeters);
		drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
	};
	drawing->activateWallTool();
	for (const geometry::Vec2i64& corner : {geometry::Vec2i64{95, 1347}, {-30, 4345}, {4445, 4537}, {4580, 1519}}) {
		clickAt(corner);
	}
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	const geometry::Vec2i64 close{97, 1333};
	drawing->handleMouseMove(screenOf(close).x, screenOf(close).y, kViewportWidth, kViewportHeight, false);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	clickAt(close);
	EXPECT_EQ(lastToast(), "Wall rejected: wall: " + construction::validationReason(construction::ValidationCode::WallClearanceTooSmall));
	EXPECT_EQ(drawing->status().pointCount, 4);
	EXPECT_EQ(drawing->world().segments().size(), 4U);
}

// A wall ending on a door's span would split its wall through the door: the strip, the preview, the
// verdict and the click's toast all say so, a click places nothing, and an end past the margin places.
TEST_F(DrawingWallChainTest, AWallEndOnADoorsSpanIsRefusedEverywhereTheVerdictIsRead) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	clickWith(*drawing, kRoom[0]);
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	const construction::SegmentId north = drawing->world().segments().front().id;
	ASSERT_NE(drawing->world().addOpening(north, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);

	drawing->activateWallTool();
	clickWith(*drawing, {0.0F, 4.0F});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	hover({0.0F, -8.0F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "an opening is in the way");
	EXPECT_FALSE(drawing->previewVerdict().valid);
	clickWith(*drawing, {0.0F, -8.0F});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_EQ(drawing->world().segments().size(), 4U);
	EXPECT_EQ(lastToast(), "Invalid point: an opening is in the way");

	hover({2.0F, -8.0F});
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	clickWith(*drawing, {2.0F, -8.0F});
	drawing->finishChain();
	EXPECT_EQ(drawing->world().segments().size(), 6U) << lastToast();
}

// A first click on a door's span places nothing, with the toast the other points give.
TEST_F(DrawingWallChainTest, AFirstClickOnADoorsSpanIsRefusedAndPlacesNothing) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	clickWith(*drawing, kRoom[0]);
	const construction::SegmentId north = drawing->world().segments().front().id;
	ASSERT_NE(drawing->world().addOpening(north, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);

	drawing->activateWallTool();
	hover({0.0F, -8.0F});
	EXPECT_EQ(drawing->status().message, "an opening is in the way");
	clickWith(*drawing, {0.0F, -8.0F});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(lastToast(), "Invalid point: an opening is in the way");

	clickWith(*drawing, {3.0F, -8.0F});
	EXPECT_EQ(drawing->status().pointCount, 1) << lastToast();
}

// The dev walls bypass keeps one soft check: a span that would leave an opening without its clearance
// is skipped and counted, the rest of the call still commits.
TEST_F(DrawingWallChainTest, TheDevWallsVerbSkipsASpanThatEndsOnADoor) {
	const construction::FoundationId host = hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	clickWith(*drawing, kRoom[0]);
	const construction::SegmentId north = drawing->world().segments().front().id;
	ASSERT_NE(drawing->world().addOpening(north, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);

	// The room's walls lie along its foundation's axes, so the spans end on the north wall itself.
	const construction::WallSegment& northWall = *drawing->world().getSegment(north);
	const world::Frame				 frame = drawing->world().structureFrame(northWall.structure);
	const glm::dvec2				 northWest = frame.metersExact(frame.point(northWall.lineStart));
	const glm::dvec2				 northEast = frame.metersExact(frame.point(northWall.lineEnd));
	const auto						 spanTo = [&](double along) {
		  const world::WorldPoint onWall = frame.point(glm::mix(northWest, northEast, along));
		  return std::vector<world::WorldPoint>{onWall + glm::dvec2(0.0, 12.0), onWall};
	};
	EXPECT_EQ(drawing->devCommitWalls(spanTo(0.3), "Wood", "NoSuchThickness", host, false).committed, 0);
	const auto skipped = drawing->devCommitWalls(spanTo(0.5), "Wood", "Standard", host, false);
	EXPECT_EQ(skipped.committed, 0);
	EXPECT_EQ(skipped.skippedOnOpening, 1);
	const auto placed = drawing->devCommitWalls(spanTo(0.3), "Wood", "Standard", host, false);
	EXPECT_GT(placed.committed, 0);
	EXPECT_EQ(placed.skippedOnOpening, 0);
}

TEST_F(DrawingWallChainTest, ClosedLoopMatchesTheTwoChainWorkaround) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	clickWith(*drawing, kRoom[0]);

	world_sim::DrawingSystem workaround(
		world_sim::DrawingSystem::Args{.world = &seen.world, .camera = &seen.camera, .navigation = nullptr}
	);
	hostFoundation(workaround);
	workaround.activateWallTool();
	clickRoomCorners(workaround);
	ASSERT_TRUE(workaround.finishChain());
	clickWith(workaround, kRoom[3]);
	clickWith(workaround, kRoom[0]);
	ASSERT_TRUE(workaround.finishChain());

	ASSERT_EQ(workaround.world().segments().size(), 4U);
	EXPECT_TRUE(topologyOf(drawing->world()) == topologyOf(workaround.world()));
}

TEST_F(DrawingWallChainTest, ClosingAcrossTheChainIsRefused) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	// The closing segment runs along y = 0 and crosses the third segment at x = 0.
	for (const glm::vec2 point : {glm::vec2{-10.0F, 0.0F}, glm::vec2{-10.0F, 8.0F}, glm::vec2{0.0F, 8.0F}, glm::vec2{0.0F, -8.0F},
								  glm::vec2{10.0F, -8.0F}, glm::vec2{10.0F, 0.0F}}) {
		clickWith(*drawing, point);
	}
	ASSERT_EQ(drawing->status().pointCount, 6) << lastToast();
	clickWith(*drawing, {-10.0F, 0.0F});
	EXPECT_EQ(drawing->status().pointCount, 6);
	EXPECT_TRUE(drawing->world().segments().empty());
	EXPECT_EQ(toasts.back().second, construction::validationReason(construction::ValidationCode::SelfIntersects));
}

TEST_F(DrawingWallChainTest, TwoPointChainClickedOnItsStartIsRefused) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickWith(*drawing, kRoom[0]);
	clickWith(*drawing, kRoom[1]);
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	clickWith(*drawing, kRoom[0]);
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_TRUE(drawing->world().segments().empty());
	EXPECT_EQ(toasts.back().second, construction::validationReason(construction::ValidationCode::AngleTooSharp));
}

TEST_F(DrawingWallChainTest, ClickingAMiddleVertexIsRefused) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	clickWith(*drawing, kRoom[1]);
	EXPECT_EQ(drawing->status().pointCount, 4);
	EXPECT_TRUE(drawing->world().segments().empty());
	// Which of the two it is depends on the side of the corner that the click's own millimetre is.
	const std::string& refusal = toasts.back().second;
	EXPECT_TRUE(
		refusal == construction::validationReason(construction::ValidationCode::SelfIntersects) || refusal == "walls overlap"
	) << refusal;
}

namespace {

	// A built 2 m wall along y = 0 inside the host, and chains drawn freeform around it.
	class DrawingWallCloseTest : public DrawingWallChainTest {
	  protected:
		void SetUp() override {
			DrawingWallChainTest::SetUp();
			if (IsSkipped()) {
				return;
			}
			const construction::FoundationId host = hostFoundation(*drawing);
			const auto wall = drawing->world().commitSegment(
				construction::test::landingFrame(), geometry::quantize(cedar::Vec2{-1.0F, 0.0F}),
				geometry::quantize(cedar::Vec2{1.0F, 0.0F}),
				"Wood",
				"Standard",
				host,
				drawing->world().version()
			);
			ASSERT_TRUE(wall.ok());
			buildEverySegment(drawing->world());
			drawing->activateWallTool();
		}
		void placeFreeform(std::initializer_list<glm::vec2> chain) const {
			for (const glm::vec2 point : chain) {
				clickFreeform(point);
			}
		}
		[[nodiscard]] std::size_t segmentCount() const { return drawing->world().segments().size(); }
	};

} // namespace

// The closing segment crosses the wall: no halo, the band reads invalid, and the click places nothing.
// Ending the chain builds the two placed segments.
TEST_F(DrawingWallCloseTest, ClosingSegmentAcrossAWallDrawsNoHaloAndTheClickPlacesNothing) {
	placeFreeform({{2.0F, 1.2F}, {2.0F, -1.0F}, {-0.6F, -1.3F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({2.0F, 1.2F});
	const world_sim::DrawingSystem::PreviewVerdict verdict = drawing->previewVerdict();
	EXPECT_FALSE(verdict.closeHalo);
	EXPECT_FALSE(verdict.valid);
	EXPECT_TRUE(verdict.markerInvalid);
	EXPECT_FALSE(drawing->status().valid);
	const std::string crossing = construction::validationReason(construction::ValidationCode::XCrossing);
	EXPECT_EQ(drawing->status().message, "wall: " + crossing);
	clickWith(*drawing, {2.0F, 1.2F});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_EQ(segmentCount(), 1U);
	EXPECT_EQ(lastToast(), "Invalid point: " + crossing);
	ASSERT_TRUE(drawing->finishChain());
	EXPECT_EQ(segmentCount(), 1U + 2U) << lastToast();
	EXPECT_EQ(lastToast(), "Wall placed: 2 segments (Wood)");
}

// A segment drawn across a wall, along one, or onto one where the join could not be drawn, reads red with the
// reason the end of the chain would skip it for, and its click places nothing.
TEST_F(DrawingWallCloseTest, ASegmentAWallIsInTheWayOfIsRefusedAsDrawn) {
	struct Case {
		const char*					   name;
		glm::vec2					   start;
		glm::vec2					   end;
		construction::ValidationCode code;
	};
	for (const Case& round : {Case{"across", {0.0F, 1.5F}, {0.0F, -1.5F}, construction::ValidationCode::XCrossing},
							  Case{"along", {-2.0F, 0.1F}, {2.0F, 0.1F}, construction::ValidationCode::WallsOverlap},
							  Case{"onto it at 8 degrees", {-3.0F, 0.422F}, {0.0F, 0.0F}, construction::ValidationCode::AngleTooSharp},
							  Case{"leaning over its end, 0.35 m from it", {3.65F, -1.767F}, {0.65F, 0.0F}, construction::ValidationCode::WallEndTooClose}}) {
		SCOPED_TRACE(round.name);
		const std::string reason = construction::validationReason(round.code);
		placeFreeform({round.start});
		ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
		hoverFreeform(round.end);
		EXPECT_FALSE(drawing->previewVerdict().valid);
		EXPECT_FALSE(drawing->status().valid);
		EXPECT_EQ(drawing->status().message, reason);
		EXPECT_EQ(drawing->previewVerdict().refusalReason, reason) << "beside the pointer";
		clickFreeform(round.end);
		EXPECT_EQ(drawing->status().pointCount, 1);
		EXPECT_EQ(lastToast(), "Invalid point: " + reason);
		ASSERT_TRUE(drawing->finishChain());
		EXPECT_EQ(segmentCount(), 1U);
	}
}

// A wall committed across a placed segment before the chain ends, with no move since: the end of the
// chain builds what still passes and tells how many it did not build, and why.
TEST_F(DrawingWallCloseTest, ASegmentRefusedAtTheEndOfTheChainIsToldNotDropped) {
	placeFreeform({{3.0F, 1.0F}, {3.0F, -2.0F}, {6.0F, -1.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	const construction::FoundationId host = drawing->world().foundations().front().id;
	ASSERT_TRUE(drawing->world()
					.commitSegment(
						construction::test::landingFrame(), geometry::quantize(cedar::Vec2{2.0F, -0.5F}), geometry::quantize(cedar::Vec2{3.4F, -0.5F}), "Wood", "Standard", host,
						drawing->world().version()
					)
					.ok());
	toasts.clear();
	ASSERT_TRUE(drawing->finishChain());
	EXPECT_EQ(segmentCount(), 2U + 1U);
	ASSERT_EQ(toasts.size(), 2U);
	EXPECT_EQ(toasts[0].first + ": " + toasts[0].second, "Wall placed: 1 segment (Wood)");
	EXPECT_EQ(lastToast(), "Wall not built: 1 segment: " + construction::validationReason(construction::ValidationCode::XCrossing));
}

// The same mid-chain commit, then a click on the chain's first point: the close reads red and the click is refused with
// the reason, the chain left as it was with nothing of it placed.
TEST_F(DrawingWallCloseTest, ARefusedClosePlacesNothingOfTheChain) {
	placeFreeform({{3.0F, 1.0F}, {3.0F, -2.0F}, {6.0F, -1.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	const construction::FoundationId host = drawing->world().foundations().front().id;
	ASSERT_TRUE(drawing->world()
					.commitSegment(
						construction::test::landingFrame(), geometry::quantize(cedar::Vec2{2.0F, -0.5F}), geometry::quantize(cedar::Vec2{3.4F, -0.5F}), "Wood", "Standard", host,
						drawing->world().version()
					)
					.ok());
	hover({3.0F, 1.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	toasts.clear();
	clickWith(*drawing, {3.0F, 1.0F});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_EQ(segmentCount(), 1U + 1U) << "the wall already there and the one across";
	ASSERT_EQ(toasts.size(), 1U) << lastToast();
	EXPECT_EQ(lastToast(), "Wall rejected: wall: " + construction::validationReason(construction::ValidationCode::XCrossing));
}

// Clear of the wall, the whole chain builds: the halo, and three new segments.
TEST_F(DrawingWallCloseTest, ChainClearOfTheWallDrawsTheHaloAndBuildsWhole) {
	placeFreeform({{3.0F, 1.0F}, {3.0F, -2.0F}, {6.0F, -1.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({3.0F, 1.0F});
	EXPECT_TRUE(drawing->previewVerdict().closeHalo);
	EXPECT_TRUE(drawing->previewVerdict().valid);
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	clickWith(*drawing, {3.0F, 1.0F});
	EXPECT_EQ(segmentCount(), 1U + 3U) << lastToast();
}

// A wall committed across the closing segment between two hovers at the same spot: the
// chain's segment checks are not reused from before it.
TEST_F(DrawingWallCloseTest, AWallAddedBetweenHoversDropsTheHalo) {
	placeFreeform({{3.0F, 1.0F}, {3.0F, -2.0F}, {6.0F, -1.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({3.0F, 1.0F});
	ASSERT_TRUE(drawing->previewVerdict().closeHalo);
	const construction::FoundationId host = drawing->world().foundations().front().id;
	const auto wall = drawing->world().commitSegment(
		construction::test::landingFrame(), geometry::quantize(cedar::Vec2{4.5F, 1.0F}),
		geometry::quantize(cedar::Vec2{4.5F, -1.0F}),
		"Wood",
		"Standard",
		host,
		drawing->world().version()
	);
	ASSERT_TRUE(wall.ok());
	hover({3.0F, 1.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_FALSE(drawing->status().valid);
}

TEST_F(DrawingWallChainTest, DevClosedLoopBuiltFormsARoom) {
	const construction::FoundationId host = hostFoundation(*drawing);
	std::vector<cedar::Vec2> loop;
	for (const glm::vec2 corner : kRoom) {
		loop.push_back({corner.x, corner.y});
	}
	loop.push_back(loop.front());
	EXPECT_EQ(drawing->devCommitWalls(pointsFromLanding(loop), "Wood", "Standard", host, true).committed, 4);
	EXPECT_EQ(drawing->world().vertices().size(), 4U);
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 1U);
}

TEST_F(DrawingWallChainTest, DevCommittedChainSharesOnePlacementOrderEqualToTheVersionBefore) {
	const construction::FoundationId host = hostFoundation(*drawing);
	std::vector<cedar::Vec2>	 loop;
	for (const glm::vec2 corner : kRoom) {
		loop.push_back({corner.x, corner.y});
	}
	loop.push_back(loop.front());
	const std::uint64_t versionBefore = drawing->world().version();
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding(loop), "Wood", "Standard", host, false).committed, 4);
	ASSERT_EQ(drawing->world().segments().size(), 4U);
	for (const construction::WallSegment& segment : drawing->world().segments()) {
		EXPECT_EQ(segment.placementOrder, versionBefore);
	}
}

TEST_F(DrawingWallChainTest, ToolDrawnChainSharesOnePlacementOrder) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	clickWith(*drawing, kRoom[0]);
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	const std::uint64_t order = drawing->world().segments().front().placementOrder;
	for (const construction::WallSegment& segment : drawing->world().segments()) {
		EXPECT_EQ(segment.placementOrder, order);
	}
}

TEST_F(DrawingWallChainTest, ToolDrawnChainsPlacementOrderIsTheVersionBeforeTheClosingClick) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	const std::uint64_t versionBefore = drawing->world().version();
	clickWith(*drawing, kRoom[0]);
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	for (const construction::WallSegment& segment : drawing->world().segments()) {
		EXPECT_EQ(segment.placementOrder, versionBefore);
	}
}

TEST_F(DrawingWallChainTest, ALaterChainTakesAGreaterPlacementOrder) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	clickWith(*drawing, kRoom[0]);
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	const std::uint64_t firstOrder = drawing->world().segments().front().placementOrder;

	for (const glm::vec2 point : {glm::vec2{-18.0F, -12.0F}, glm::vec2{-12.0F, -12.0F}, glm::vec2{-12.0F, -4.0F}}) {
		clickWith(*drawing, point);
	}
	ASSERT_TRUE(drawing->finishChain());
	ASSERT_EQ(drawing->world().segments().size(), 6U) << lastToast();
	std::size_t laterChain = 0;
	for (const construction::WallSegment& segment : drawing->world().segments()) {
		if (segment.placementOrder == firstOrder) {
			continue;
		}
		EXPECT_GT(segment.placementOrder, firstOrder);
		++laterChain;
	}
	EXPECT_EQ(laterChain, 2U);
}

namespace {

	// A chain started on a plain point of the host's bottom edge (y = -15), so its first point is the edge snap
	// inset by the wall's half-thickness, not a corner or a round number.
	class DrawingWallEdgeChainTest : public DrawingWallChainTest {
	  protected:
		static constexpr glm::vec2 kNearBottomEdge = {0.0F, -15.2F};

		// First point on the edge, then (10, firstY) on the same edge, (10, 0), and (0, 0). Returns firstY.
		float clickEdgeStartedRoom(world_sim::DrawingSystem& tool) const {
			for (const glm::vec2 point : {kNearBottomEdge, glm::vec2{10.0F, -15.2F}, glm::vec2{10.0F, 0.0F}, glm::vec2{0.0F, 0.0F}}) {
				clickWith(tool, point);
			}
			const world_sim::DrawingSnapshot shot = tool.snapshot();
			return shot.points.empty() ? 0.0F : landingMeters(shot, shot.points.front()).y;
		}

		// How far `at` is from the last point placed.
		float fromLastPoint(glm::vec2 at) const {
			const world_sim::DrawingSnapshot shot = drawing->snapshot();
			return glm::distance(landingMeters(shot, shot.points.back()), at);
		}

		// The close radius the tool uses at the fixture's zoom: its screen pixels in meters there.
		static float originCloseRadiusMeters() {
			const auto& registry = assets::ConstructionRegistry::Get();
			return assets::snappingAtScale(registry.snapping(), world_sim::testing::kPixelsPerMeter * kDrawingZoom).originCloseRadiusMeters;
		}
	};

} // namespace

TEST_F(DrawingWallEdgeChainTest, ClickNearTheFirstPointClosesTheLoop) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	const float firstY = clickEdgeStartedRoom(*drawing);
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	const glm::vec2 nearFirst{0.2F, -14.6F};
	ASSERT_LT(glm::length(nearFirst - glm::vec2{0.0F, firstY}), originCloseRadiusMeters());
	hover(nearFirst);
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	EXPECT_NEAR(drawing->status().segmentLengthMeters, fromLastPoint({0.0F, firstY}), ecs::test::kPlaceRoundingMeters);
	clickWith(*drawing, nearFirst);
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	EXPECT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	buildEverySegment(drawing->world());
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 1U);
}

TEST_F(DrawingWallEdgeChainTest, ClickJustOutsideTheRadiusAddsAPoint) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	const float firstY = clickEdgeStartedRoom(*drawing);
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	const glm::vec2 outside{0.0F, firstY + originCloseRadiusMeters() + 0.1F};
	hover(outside);
	EXPECT_NEAR(drawing->status().segmentLengthMeters, fromLastPoint(outside), ecs::test::kPlaceRoundingMeters);
	clickWith(*drawing, outside);
	EXPECT_EQ(drawing->status().pointCount, 5) << lastToast();
	EXPECT_TRUE(drawing->world().segments().empty());
}

// Alt near the first point doesn't close the loop: the point stays where the pointer is, an ordinary end a few tenths
// of a metre short of the first point, too near the first wall to close from (the wall back would be too short), so it
// is refused rather than closing.
TEST_F(DrawingWallEdgeChainTest, AltNearTheFirstPointDoesNotCloseTheLoop) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	const float firstY = clickEdgeStartedRoom(*drawing);
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	const glm::vec2 nearFirst{0.0F, firstY + originCloseRadiusMeters() - 0.1F};
	hoverFreeform(nearFirst);
	EXPECT_NEAR(drawing->status().segmentLengthMeters, fromLastPoint(nearFirst), ecs::test::kPlaceRoundingMeters);
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_NE(drawing->status().message.find("walls too close"), std::string::npos) << drawing->status().message;
	clickFreeform(nearFirst);
	EXPECT_EQ(drawing->status().pointCount, 4) << lastToast();
	EXPECT_TRUE(drawing->world().segments().empty());
}

// Alt inside the close ring places an ordinary point there and does not close: zoomed out, where the ring is wider
// than the clearance, a point 1.2 m short of the first point along the wall back to it keeps the clearance from the
// first wall, so it is green, and its click adds a point and commits nothing.
TEST_F(DrawingWallChainTest, AltInsideTheCloseRingPlacesAnOrdinaryPoint) {
	constexpr float kZoom = 2.0F;
	seen.camera.setZoom(kZoom);
	const float radius =
		assets::snappingAtScale(assets::ConstructionRegistry::Get().snapping(), world_sim::testing::kPixelsPerMeter * kZoom).originCloseRadiusMeters;
	hostFoundation(*drawing);
	drawing->activateWallTool();
	for (const glm::vec2 point : {glm::vec2{0.0F, 0.0F}, glm::vec2{6.0F, 0.0F}, glm::vec2{6.0F, 4.0F}, glm::vec2{0.0F, 4.0F}}) {
		clickFreeform(point);
	}
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	const glm::vec2 inside{0.0F, 1.2F};
	ASSERT_LT(glm::length(inside), radius);
	hover(inside);
	ASSERT_TRUE(drawing->previewVerdict().closeHalo) << "without Alt the pointer there closes the loop";
	hoverFreeform(inside);
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_NEAR(drawing->status().segmentLengthMeters, 2.8F, 1e-3F);
	clickFreeform(inside);
	EXPECT_EQ(drawing->status().pointCount, 5) << lastToast();
	EXPECT_TRUE(drawing->world().segments().empty());
}

TEST_F(DrawingWallChainTest, AltClickAfterARefusedCloseStillPlacesAPoint) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	// The closing segment would meet the first segment at under the minimum junction angle.
	for (const glm::vec2 point : {glm::vec2{-8.0F, -8.0F}, glm::vec2{8.0F, -8.0F}, glm::vec2{2.0F, -3.0F}}) {
		clickWith(*drawing, point);
	}
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	clickWith(*drawing, {-8.0F, -8.0F});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_EQ(toasts.back().second, construction::validationReason(construction::ValidationCode::AngleTooSharp));
	clickFreeform({-7.5F, -6.9F});
	EXPECT_EQ(drawing->status().pointCount, 4) << lastToast();
	EXPECT_TRUE(drawing->world().segments().empty());
}

TEST_F(DrawingWallEdgeChainTest, TwoPointChainDoesNotSnapToItsFirstPoint) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickWith(*drawing, kNearBottomEdge);
	clickWith(*drawing, {10.0F, -15.2F});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	const glm::vec2 nearFirst{0.4F, -14.2F};
	hover(nearFirst);
	// Snapped onto the first point, the rubber band would be the first segment's 10 m.
	EXPECT_LT(drawing->status().segmentLengthMeters, 9.9F);
	clickWith(*drawing, nearFirst);
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_TRUE(drawing->world().segments().empty());
}

namespace {

	using world_sim::testing::kCreekY;

	// The wall tool over a real nav mesh crossed by a fordable creek. A wall starts on a foundation,
	// and the foundation tool never lays one over a ford, so each test commits its host foundation
	// straight into the construction world: across the creek to reach the ford, on the bank to
	// reach dry ground. What these cover is the wall tool's own ground gate, at a vertex and at
	// commit; how a foundation came to span a ford is not theirs.
	class DrawingFordTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load(constructionConfigFolder()));
			playerSettings = world_sim::UserSettings::Get().drawing;
			world_sim::UserSettings::Get().drawing = testedSettings();
			if (construction::tooCloseToPole(ecs::test::kLanding)) {
				GTEST_SKIP() << "nobody builds this near a pole";
			}
			seen.camera.setZoom(kDrawingZoom);
			navigation = &meshTheWorld();
			drawing = std::make_unique<world_sim::DrawingSystem>(world_sim::DrawingSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.navigation = navigation,
				.callbacks = {.onToast = [this](const std::string& title, const std::string& message) { toasts.emplace_back(title, message); }}
			});
		}
		void TearDown() override {
			world_sim::UserSettings::Get().drawing = playerSettings;
			assets::ConstructionRegistry::Get().clear();
			// A test's own definitions go even when one of its assertions ended it early.
			assets::AssetRegistry::Get().clearDefinitions();
		}

		virtual ecs::NavigationSystem& meshTheWorld() { return world_sim::testing::meshCreekWorld(seen.world, emptyPlacement); }

		void hostFoundation(float northY, float southY) {
			const auto foundation =
				construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{4.0F, northY}, {16.0F, northY}, {16.0F, southY}, {4.0F, southY}}), "Wood");
			ASSERT_TRUE(foundation.ok());
			drawing->world().setState(foundation.id, construction::FoundationState::Built);
		}
		bool click(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			return drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		}
		void hover(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		}
		// With the snaps on, so a pointer on the first point snaps to it and closes.
		void hoverToClose(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		}
		void clickToClose(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		}
		[[nodiscard]] std::string lastToast() const {
			return toasts.empty() ? "no toast" : toasts.back().first + ": " + toasts.back().second;
		}
		[[nodiscard]] bool lastToastSaysNotBuildable() const {
			return !toasts.empty() && toasts.back().second.find("not on buildable ground") != std::string::npos;
		}

		world_sim::testing::SeenWorld							   seen;
		ecs::EmptyPlacement										   emptyPlacement;
		ecs::NavigationSystem*									   navigation = nullptr;
		world_sim::DrawingSettings								   playerSettings;
		std::vector<std::pair<std::string, std::string>>		   toasts;
		std::unique_ptr<world_sim::DrawingSystem> drawing;
	};

} // namespace

TEST_F(DrawingFordTest, WallVertexInTheCreekIsRefused) {
	hostFoundation(kCreekY - 6.0F, kCreekY + 6.0F);
	drawing->activateWallTool();
	click({10.0F, kCreekY - 3.0F});
	ASSERT_EQ(drawing->status().pointCount, 1) << (toasts.empty() ? "no toast" : toasts.back().second);
	hover({10.0F, kCreekY});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "not on buildable ground");
	click({10.0F, kCreekY});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(lastToastSaysNotBuildable());
}

// A segment across the creek is refused as it is placed, both its ends on the bank, so the segments
// placed before it are never lost with the chain when it ends (WOR-1205).
TEST_F(DrawingFordTest, AWallSegmentAcrossTheCreekIsRefusedWhenPlacedAndTheChainKeepsTheRest) {
	hostFoundation(kCreekY - 6.0F, kCreekY + 6.0F);
	drawing->activateWallTool();
	click({10.0F, kCreekY - 3.0F});
	click({14.0F, kCreekY - 3.0F});
	ASSERT_EQ(drawing->status().pointCount, 2) << (toasts.empty() ? "" : toasts.back().second);
	hover({14.0F, kCreekY + 3.0F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "not on buildable ground");
	click({14.0F, kCreekY + 3.0F});
	EXPECT_EQ(drawing->status().pointCount, 2) << "the far bank is buildable, the segment to it is not";
	EXPECT_TRUE(lastToastSaysNotBuildable()) << (toasts.empty() ? "no toast" : toasts.back().second);
	ASSERT_TRUE(drawing->rightClick());
	EXPECT_EQ(drawing->world().segments().size(), 1U) << (toasts.empty() ? "no toast" : toasts.back().second);
}

TEST_F(DrawingFordTest, WallChainOnTheBankIsCommitted) {
	hostFoundation(kCreekY - 14.0F, kCreekY - 2.0F);
	drawing->activateWallTool();
	click({10.0F, kCreekY - 11.0F});
	click({10.0F, kCreekY - 5.0F});
	ASSERT_EQ(drawing->status().pointCount, 2) << (toasts.empty() ? "no toast" : toasts.back().second);
	ASSERT_TRUE(drawing->finishChain());
	EXPECT_FALSE(drawing->world().segments().empty()) << (toasts.empty() ? "no toast" : toasts.back().second);
}

// A loop that would close over the creek never gets its far point: the segment to it is refused as it
// is placed, and the two placed points stay.
TEST_F(DrawingFordTest, AWallLoopCannotReachOverTheCreek) {
	hostFoundation(kCreekY - 6.0F, kCreekY + 6.0F);
	drawing->activateWallTool();
	for (const glm::vec2 point : {glm::vec2{6.0F, kCreekY - 3.0F}, glm::vec2{14.0F, kCreekY - 3.0F}, glm::vec2{10.0F, kCreekY + 3.0F}}) {
		click(point);
	}
	EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();
	EXPECT_EQ(lastToast(), "Can't build here: wall: not on buildable ground");
	EXPECT_TRUE(drawing->world().segments().empty());
}

TEST_F(DrawingFordTest, WallCloseOnTheBankIsAccepted) {
	hostFoundation(kCreekY - 14.0F, kCreekY - 2.0F);
	drawing->activateWallTool();
	for (const glm::vec2 point : {glm::vec2{6.0F, kCreekY - 12.0F}, glm::vec2{14.0F, kCreekY - 12.0F}, glm::vec2{10.0F, kCreekY - 4.0F}}) {
		click(point);
	}
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverToClose({6.0F, kCreekY - 12.0F});
	EXPECT_TRUE(drawing->previewVerdict().closeHalo);
	EXPECT_TRUE(drawing->previewVerdict().valid);
	clickToClose({6.0F, kCreekY - 12.0F});
	EXPECT_EQ(drawing->world().segments().size(), 3U) << lastToast();
}

namespace {

	// A rill from the west ending under the closing line of the room `DrawingRillTest` draws, clear of its walls.
	constexpr glm::vec2 kRillFrom{2.0F, 10.35F};
	constexpr glm::vec2 kRillTo{10.55F, 10.35F};
	constexpr float		kRillHalfWidthMeters = 0.2F;

	world::globe::GroundKeeper* rillGround() {
		static const std::unique_ptr<ecs::testing::LaidGround> ground = world_sim::testing::layStraightWater(
			{.from = kRillFrom, .to = kRillTo, .halfWidth = kRillHalfWidthMeters, .isFord = true}
		);
		return &ground->made.keeper();
	}

	// The wall tool over ground with a rill in it.
	class DrawingRillTest : public DrawingFordTest {
	  protected:
		ecs::NavigationSystem& meshTheWorld() override { return world_sim::testing::meshWorldOver(seen.world, emptyPlacement, rillGround()); }
	};

} // namespace

// A room whose last point stands 0.75 m from its first wall waits there only while the wall back to the first point
// would build. Beside the rill that wall would cross water, so the point is red; the same room 10 m away, its closing
// line on dry ground, is green there and closes.
TEST_F(DrawingRillTest, AnOpenEndWaitsOnlyForAClosingWallOnBuildableGround) {
	const auto foundation = construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{9.0F, 9.0F}, {27.0F, 9.0F}, {27.0F, 15.0F}, {9.0F, 15.0F}}), "Wood");
	ASSERT_TRUE(foundation.ok());
	drawing->world().setState(foundation.id, construction::FoundationState::Built);
	ASSERT_FALSE(navigation->isLineBuildableOnceCleared(std::vector<world::WorldPoint>{pointFromLanding({11.0F, 10.75F}), pointFromLanding({10.0F, 10.0F})})) << "the rill is under the closing line";
	ASSERT_TRUE(navigation->isLineBuildableOnceCleared(std::vector<world::WorldPoint>{pointFromLanding({10.0F, 10.0F}), pointFromLanding({16.0F, 10.0F})})) << "the rill is clear of the first wall";
	ASSERT_TRUE(navigation->isLineBuildableOnceCleared(std::vector<world::WorldPoint>{pointFromLanding({11.0F, 14.0F}), pointFromLanding({11.0F, 10.75F})})) << "the rill is clear of the last wall";
	for (const float east : {10.0F, 0.0F}) {
		SCOPED_TRACE(east == 0.0F ? "beside the rill" : "on dry ground");
		const glm::vec2 origin{10.0F + east, 10.0F};
		drawing->activateWallTool();
		for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{6.0F, 0.0F}, glm::vec2{6.0F, 4.0F}, glm::vec2{1.0F, 4.0F}}) {
			click(origin + corner);
		}
		ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
		const glm::vec2 openEnd = origin + glm::vec2{1.0F, 0.75F};
		hover(openEnd);
		if (east == 0.0F) {
			EXPECT_FALSE(drawing->status().valid);
			EXPECT_EQ(drawing->status().message, "walls too close");
			click(openEnd);
			EXPECT_EQ(drawing->status().pointCount, 4) << lastToast();
		} else {
			EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
			click(openEnd);
			ASSERT_EQ(drawing->status().pointCount, 5) << lastToast();
			clickToClose(origin);
			EXPECT_EQ(drawing->world().segments().size(), 5U) << lastToast();
		}
		drawing->deactivate();
	}
}

// The same room at the edge of what is seen: its last wall is on seen ground and the wall back to its first point
// crosses into unexplored ground, so the open end waits only while that ground is seen. The pointer holds still while
// the ground changes under the close, and the next move with it reads the ground as it is now.
TEST_F(DrawingVisibilityTest, AnOpenEndReadsTheClosingWallsGroundAsItIsNow) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{};
	const glm::vec2 origin{-world_sim::testing::kSeenRadiusMeters - 0.5F, 0.0F};
	seen.camera.setCenter(pointFromLanding(glm::vec2(origin.x + 3.0F, origin.y + 2.0F)));
	const auto foundation = construction::test::commitFoundation(
		drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{origin.x - 1.0F, origin.y - 1.0F}, {origin.x + 8.0F, origin.y - 1.0F}, {origin.x + 8.0F, origin.y + 6.0F}, {origin.x - 1.0F, origin.y + 6.0F}}),
		"Wood"
	);
	ASSERT_TRUE(foundation.ok());
	drawing->world().setState(foundation.id, construction::FoundationState::Built);
	seen.visibility.setRevealed(true);
	drawing->activateWallTool();
	for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{6.0F, 0.0F}, glm::vec2{6.0F, 4.0F}, glm::vec2{1.0F, 4.0F}}) {
		click(origin + corner);
	}
	ASSERT_EQ(drawing->status().pointCount, 4) << (toasts.empty() ? "" : toasts.back().second);
	const glm::vec2 openEnd = origin + glm::vec2{1.0F, 0.75F};
	ASSERT_TRUE(seen.visibility.isSeen(pointFromLanding(openEnd))) << "the last wall is on seen ground";
	ASSERT_FALSE(seen.visibility.isSeen(pointFromLanding(origin))) << "the closing wall reaches unexplored ground";

	hover(openEnd);
	EXPECT_TRUE(drawing->status().valid) << "all seen: " << drawing->status().message;
	seen.visibility.setRevealed(false);
	hover(openEnd);
	EXPECT_FALSE(drawing->status().valid) << "the close's ground no longer seen";
	EXPECT_EQ(drawing->status().message, "walls too close");
	seen.visibility.setRevealed(true);
	hover(openEnd);
	EXPECT_TRUE(drawing->status().valid) << "the close's ground seen again: " << drawing->status().message;
}

// A trunk standing just outside the foundation with its foot over the edge is the foundation's to clear, so a wall
// along that edge reads valid and is placed: only the terrain refuses a wall.
TEST_F(DrawingFordTest, AWallAlongAnEdgeATrunkReachesOverIsPlaced) {
	constexpr const char*	kTrunk = "Test_DrawingWallTrunk";
	assets::AssetDefinition tree;
	tree.defName = kTrunk;
	tree.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
	assets::AssetRegistry::Get().registerTestDefinition(tree);
	const glm::vec2		trunkAt{16.1F, kCreekY - 8.0F};
	const ecs::EntityID trunk = seen.world.createEntity();
	ecs::setPosition(seen.world, trunk, pointFromLanding(trunkAt));
	seen.world.addComponent<ecs::Appearance>(trunk, ecs::Appearance{kTrunk});
	seen.world.update(0.016F);
	navigation->finishPendingBuilds();
	ASSERT_FALSE(navigation->isAreaBuildableNow(std::vector<world::WorldPoint>{pointFromLanding(glm::vec2{15.9F, trunkAt.y})})) << "the trunk's hole reaches the wall's centreline";

	hostFoundation(kCreekY - 14.0F, kCreekY - 2.0F);
	drawing->activateWallTool();
	click({15.9F, kCreekY - 13.0F});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	hover({15.9F, kCreekY - 3.0F});
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	click({15.9F, kCreekY - 3.0F});
	EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();
	ASSERT_TRUE(drawing->finishChain());
	EXPECT_EQ(drawing->world().segments().size(), 1U) << lastToast();
}

// A wall's band may not meet a placed item's body or clearance, here a crate's install target, which is in no mesh
// (rotatable-placed-items 13): the segment reads invalid with the reason, and the click places nothing. Moved clear
// of the band, the wall goes in.
TEST_F(DrawingFordTest, AWallThroughAPlacedItemIsRefused) {
	constexpr const char* kCrateItem = "Test_DrawingWallCrateItem";
	assets::AssetDefinition item;
	item.defName = kCrateItem;
	item.assetType = assets::AssetType::Parts;
	assets::PartsAsset parts{.bodyTopMeters = 0.8F};
	parts.clearance.polygons.push_back({.outer = {{-0.3F, 0.3F}, {0.3F, 0.3F}, {0.3F, 0.8F}, {-0.3F, 0.8F}}});
	item.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
	item.partsColliders.push_back(
		{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.3F, -0.3F}, {0.3F, -0.3F}, {0.3F, 0.3F}, {-0.3F, 0.3F}}}
	);
	assets::AssetRegistry::Get().registerTestDefinition(item);
	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, pointFromLanding(glm::vec2{5.0F, kCreekY - 13.0F}));
	seen.world.addComponent<ecs::Appearance>(crate, ecs::Appearance{kCrateItem});
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{.targetPosition = pointFromLanding(glm::vec2{10.0F, kCreekY - 8.0F})});
	seen.world.update(0.016F);

	hostFoundation(kCreekY - 14.0F, kCreekY - 2.0F);
	drawing->activateWallTool();
	click({10.0F, kCreekY - 11.0F});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	hover({10.0F, kCreekY - 5.0F});
	EXPECT_FALSE(drawing->status().valid) << "through the body";
	EXPECT_EQ(drawing->status().message, "an item or its clearance is in the way");
	click({10.0F, kCreekY - 5.0F});
	EXPECT_EQ(drawing->status().pointCount, 1);

	// The clearance reaches 0.8 m south of the target: a 0.2 m wall with its centreline 0.85 m south of it has its band
	// in the clearance, and one 0.95 m south has its face on the clearance's edge.
	const auto across = [&](float southOfTarget) {
		drawing->deactivate();
		drawing->activateWallTool();
		click({6.0F, kCreekY - 8.0F + southOfTarget});
		hover({14.0F, kCreekY - 8.0F + southOfTarget});
		return drawing->status().valid;
	};
	EXPECT_FALSE(across(0.85F)) << "the centreline clear of the clearance, the band in it";
	EXPECT_TRUE(across(0.95F)) << drawing->status().message;
	assets::AssetRegistry::Get().clearDefinitions();
}

// The item a segment met is hauled away while the pointer stays still: the next move at the same spot reads the
// placed items again, and the click places the point.
TEST_F(DrawingFordTest, AnItemRemovedUnderAStillPointerNoLongerRefusesTheSegment) {
	constexpr const char* kCrateItem = "Test_DrawingWallRemovedCrate";
	assets::AssetDefinition item;
	item.defName = kCrateItem;
	item.assetType = assets::AssetType::Parts;
	item.parts = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
	item.partsColliders.push_back(
		{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.3F, -0.3F}, {0.3F, -0.3F}, {0.3F, 0.3F}, {-0.3F, 0.3F}}}
	);
	assets::AssetRegistry::Get().registerTestDefinition(item);
	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, pointFromLanding(glm::vec2{5.0F, kCreekY - 13.0F}));
	seen.world.addComponent<ecs::Appearance>(crate, ecs::Appearance{kCrateItem});
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{.targetPosition = pointFromLanding(glm::vec2{10.0F, kCreekY - 8.0F})});
	seen.world.update(0.016F);

	hostFoundation(kCreekY - 14.0F, kCreekY - 2.0F);
	drawing->activateWallTool();
	click({10.0F, kCreekY - 11.0F});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	hover({10.0F, kCreekY - 5.0F});
	ASSERT_EQ(drawing->status().message, "an item or its clearance is in the way");

	seen.world.destroyEntity(crate);
	seen.world.update(0.016F);
	hover({10.0F, kCreekY - 5.0F});
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	click({10.0F, kCreekY - 5.0F});
	EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();
	assets::AssetRegistry::Get().clearDefinitions();
}

// A courtyard round the creek: an addition can't build over it, and a cut, which builds nothing, may cross it.
TEST_F(DrawingFordTest, OverACourtyardsWaterACutPassesAndAnAdditionDoesNot) {
	const geometry::RegionPolygon region{
		geometry::Ring{
			geometry::quantize({2.0F, kCreekY - 9.0F}),
			geometry::quantize({18.0F, kCreekY - 9.0F}),
			geometry::quantize({18.0F, kCreekY + 9.0F}),
			geometry::quantize({2.0F, kCreekY + 9.0F})
		},
		{geometry::Ring{
			geometry::quantize({6.0F, kCreekY - 5.0F}),
			geometry::quantize({6.0F, kCreekY + 5.0F}),
			geometry::quantize({14.0F, kCreekY + 5.0F}),
			geometry::quantize({14.0F, kCreekY - 5.0F})
		}}
	};
	const construction::FoundationId target =
		construction::test::placeFloor(drawing->world(), construction::test::landingFrame(), region, construction::FoundationState::Built);
	drawing->activateModifyTool(target);
	click({6.0F, kCreekY - 3.0F});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	click({10.0F, kCreekY});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(lastToastSaysNotBuildable()) << lastToast();

	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	click({8.0F, kCreekY - 9.0F});
	click({8.0F, kCreekY});
	EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();
	click({12.0F, kCreekY});
	hover({12.0F, kCreekY - 9.0F});
	EXPECT_TRUE(drawing->previewVerdict().trialOutlineValid) << drawing->status().message;
}

// The addition's outline is valid, but the piece it adds would build across the creek: the outline
// reads invalid and the reason is drawn, as the strip says, and the click refuses it with the same words.
TEST_F(DrawingFordTest, AnAdditionAcrossTheCreekIsRefused) {
	hostFoundation(kCreekY - 14.0F, kCreekY - 2.0F);
	const construction::FoundationId target = drawing->world().foundations().front().id;
	drawing->activateModifyTool(target);
	for (const glm::vec2 point : {glm::vec2{6.0F, kCreekY - 2.0F}, glm::vec2{6.0F, kCreekY + 3.0F}, glm::vec2{14.0F, kCreekY + 3.0F}}) {
		click(point);
	}
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({14.0F, kCreekY - 2.0F});
	const world_sim::DrawingSystem::PreviewVerdict verdict = drawing->previewVerdict();
	EXPECT_FALSE(verdict.closeHalo);
	EXPECT_FALSE(verdict.valid);
	EXPECT_FALSE(verdict.trialOutlineValid);
	EXPECT_EQ(verdict.refusalReason, "not on buildable ground");
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "not on buildable ground");
	click({14.0F, kCreekY - 2.0F});
	EXPECT_EQ(lastToast(), "Can't modify foundation: not on buildable ground");
	EXPECT_EQ(drawing->status().pointCount, 3);
}

// The dev verb's path refuses the same addition, with no tool and no close verdict before it.
TEST_F(DrawingFordTest, AnAdditionAcrossTheCreekIsRefusedThroughTheDevVerb) {
	hostFoundation(kCreekY - 14.0F, kCreekY - 2.0F);
	const construction::FoundationId target = drawing->world().foundations().front().id;
	const world_sim::FoundationTarget::ModifyOutcome outcome = drawing->foundations().applyModify(
		target, pointsFromLanding({{6.0F, kCreekY - 2.0F}, {6.0F, kCreekY + 3.0F}, {14.0F, kCreekY + 3.0F}, {14.0F, kCreekY - 2.0F}}), false
	);
	EXPECT_FALSE(outcome.ok);
	EXPECT_EQ(outcome.reason, "not on buildable ground");
	EXPECT_EQ(drawing->world().foundations().size(), 1U);
}

TEST_F(DrawingFordTest, FoundationCloseAcrossTheCreekIsRefused) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 point :
		 {glm::vec2{4.0F, kCreekY - 3.0F}, glm::vec2{16.0F, kCreekY - 3.0F}, glm::vec2{16.0F, kCreekY + 3.0F}, glm::vec2{4.0F, kCreekY + 3.0F}}) {
		click(point);
	}
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	hoverToClose({4.0F, kCreekY - 3.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "foundation: not on buildable ground");
	clickToClose({4.0F, kCreekY - 3.0F});
	EXPECT_TRUE(drawing->world().foundations().empty());
	EXPECT_EQ(lastToast(), "Can't build here: foundation: not on buildable ground");
}

// A point beyond the nav mesh is refused for want of a visitor before the outline is ever judged, in both modes.
TEST_F(DrawingFordTest, APointOnSeenGroundNobodyHasBeenNearSaysSo) {
	const glm::vec2 farOff{500.0F, 500.0F};
	seen.visibility.revealLanding(ecs::test::pointFromLanding(farOff), world_sim::testing::kSeenRadiusMeters);
	seen.camera.setCenter(ecs::test::pointFromLanding(farOff));
	ASSERT_EQ(navigation->pointOnceCleared(ecs::test::pointFromLanding(farOff)), ecs::Buildability::NotMeshed);
	for (const assets::DrawingMode mode : {assets::DrawingMode::Freeform, assets::DrawingMode::Rectangle}) {
		drawing->activateAreaTool(drawing->foundations(), mode);
		toasts.clear();
		hover(farOff);
		EXPECT_FALSE(drawing->status().valid);
		EXPECT_EQ(drawing->status().message, "no colonist has been near enough");
		const glm::vec2 screen = seen.screenOf(farOff);
		drawing->handlePress(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		click(farOff);
		EXPECT_EQ(lastToast(), "Can't build here: foundation: no colonist has been near enough");
		EXPECT_EQ(toasts.size(), 1U);
		EXPECT_EQ(drawing->status().pointCount, 0);
	}
}

// A foundation is closed on no field, nor is one that stands added to over one, by the tool or by the dev verb.
TEST_F(DrawingFordTest, AFoundationOverAFieldIsRefusedByItsName) {
	fields::FieldStore			   store(fields::test::kRules);
	const construction::DrawnAreas areas(drawing->world(), store);
	drawing->foundations().setDrawnAreas(&areas);
	const std::uint64_t before = drawing->foundations().version();
	const auto			corner = [](float x, float y) { return geometry::quantize({x, y}); };
	const float			south = kCreekY - 4.0F;
	ASSERT_EQ(
		store.add(landingFrame(), {corner(8.0F, south - 6.0F), corner(12.0F, south - 6.0F), corner(12.0F, south), corner(8.0F, south)}, 0).refusal, ""
	);
	EXPECT_NE(drawing->foundations().version(), before) << "or the tool goes on with what it worked out before the field";

	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 point : {glm::vec2{4.0F, south - 3.0F}, glm::vec2{16.0F, south - 3.0F}, glm::vec2{16.0F, south + 1.0F}, glm::vec2{4.0F, south + 1.0F}}) {
		click(point);
	}
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	clickToClose({4.0F, south - 3.0F});
	EXPECT_TRUE(drawing->world().foundations().empty());
	EXPECT_EQ(lastToast(), "Cannot close: overlaps Field 1");

	hostFoundation(south - 16.0F, south - 6.0F);
	const world_sim::FoundationTarget::ModifyOutcome outcome = drawing->foundations().applyModify(
		drawing->world().foundations().front().id,
		pointsFromLanding({{6.0F, south - 6.0F}, {6.0F, south - 2.0F}, {14.0F, south - 2.0F}, {14.0F, south - 6.0F}}),
		false
	);
	EXPECT_FALSE(outcome.ok);
	EXPECT_EQ(outcome.reason, "overlaps Field 1");
	drawing->foundations().setDrawnAreas(nullptr);
}

// A foundation's corner lands on a field's edge, and a wall's doesn't: a field holds no wall.
TEST_F(DrawingFordTest, FoundationsSnapToFieldsAndWallsDoNot) {
	fields::FieldStore			   store(fields::test::kRules);
	const construction::DrawnAreas areas(drawing->world(), store);
	drawing->foundations().setDrawnAreas(&areas);
	const auto	corner = [](float x, float y) { return geometry::quantize({x, y}); };
	const float north = kCreekY - 14.0F;
	ASSERT_EQ(
		store.add(landingFrame(), {corner(8.0F, north), corner(18.0F, north), corner(18.0F, north + 6.0F), corner(8.0F, north + 6.0F)}, 0).refusal, ""
	);
	const glm::vec2 besideTheEdge{13.0F, north - 0.1F};

	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover(besideTheEdge);
	ASSERT_TRUE(drawing->snapshot().snap.has_value());
	EXPECT_EQ(drawing->snapshot().snap->kind, construction::SnapKind::Edge);

	drawing->activateWallTool();
	hover(besideTheEdge);
	ASSERT_TRUE(drawing->snapshot().snap.has_value());
	EXPECT_EQ(drawing->snapshot().snap->kind, construction::SnapKind::None);
	click(besideTheEdge);
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(lastToast(), "No foundation: walls must start on a foundation");
	drawing->foundations().setDrawnAreas(nullptr);
}

// No field over water, its corners on dry ground or not, and in a field's own words.
TEST_F(DrawingFordTest, AFieldAcrossTheCreekIsRefused) {
	fields::FieldStore			   store(fields::test::kRules);
	const construction::DrawnAreas areas(drawing->world(), store);
	drawing->setFields(store, areas);
	drawing->activateAreaTool(drawing->fields(), assets::DrawingMode::Freeform);
	click({10.0F, kCreekY});
	EXPECT_EQ(lastToast(), "Can't put a field here: not on buildable ground");
	EXPECT_EQ(drawing->status().pointCount, 0);
	for (const glm::vec2 point :
		 {glm::vec2{4.0F, kCreekY - 3.0F}, glm::vec2{16.0F, kCreekY - 3.0F}, glm::vec2{16.0F, kCreekY + 3.0F}, glm::vec2{4.0F, kCreekY + 3.0F}}) {
		click(point);
	}
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	clickToClose({4.0F, kCreekY - 3.0F});
	EXPECT_EQ(lastToast(), "Can't put a field here: not on buildable ground");
	EXPECT_TRUE(store.all().empty());
	drawing.reset();
}

// A rectangle whose first corner lands in the creek, then closed 0.2 m off its first placed
// corner: every refused click toasts once.
TEST_F(DrawingFordTest, ARefusedClickToastsOnce) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	const auto clickCountingToasts = [this](glm::vec2 point) {
		const std::size_t before = toasts.size();
		click(point);
		return toasts.size() - before;
	};
	EXPECT_EQ(clickCountingToasts({6.0F, kCreekY}), 1U) << "the corner in the creek";
	for (const glm::vec2 point : {glm::vec2{4.0F, kCreekY - 3.0F}, glm::vec2{16.0F, kCreekY - 3.0F}, glm::vec2{16.0F, kCreekY + 3.0F},
								  glm::vec2{4.0F, kCreekY + 3.0F}}) {
		EXPECT_EQ(clickCountingToasts(point), 0U) << lastToast();
	}
	const std::size_t before = toasts.size();
	clickToClose({4.2F, kCreekY - 3.0F});
	EXPECT_EQ(toasts.size() - before, 1U);
	EXPECT_EQ(lastToast(), "Can't build here: foundation: not on buildable ground");
}

// Over the creek the Rectangle tool's marker reads red before the press, and the press is
// refused: no first corner.
TEST_F(DrawingFordTest, ARectangleCornerInTheCreekIsRefusedOnThePress) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	const glm::vec2 inCreek = seen.screenOf({6.0F, kCreekY});
	drawing->handleMouseMove(inCreek.x, inCreek.y, kViewportWidth, kViewportHeight, false);
	EXPECT_TRUE(drawing->previewVerdict().markerInvalid);
	const world_sim::DrawingFeedbackInput input = drawing->feedbackInput(
		assets::ConstructionRegistry::Get().rendering().preview, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText, std::nullopt
	);
	EXPECT_TRUE(input.snappedPointInvalid);
	const world_sim::DrawingFeedbackPlan plan = world_sim::planSnapFeedback(input, world_sim::measureFeedbackText);
	ASSERT_FALSE(plan.dots.empty());
	EXPECT_EQ(plan.dots.front().fill.r, input.invalidColor.r);
	EXPECT_EQ(plan.dots.front().fill.g, input.invalidColor.g);

	drawing->handlePress(inCreek.x, inCreek.y, kViewportWidth, kViewportHeight, false);
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_FALSE(drawing->hasPendingPress());
	EXPECT_EQ(lastToast(), "Can't build here: foundation: not on buildable ground");
}

// Both corners on the banks, the rectangle across the creek: its whole footprint is judged, so it
// previews red with the reason and the release commits nothing.
TEST_F(DrawingFordTest, ARectangleAcrossTheCreekPreviewsRedAndDoesNotCommit) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	const glm::vec2 first = seen.screenOf({4.0F, kCreekY - 3.0F});
	const glm::vec2 second = seen.screenOf({16.0F, kCreekY + 3.0F});
	drawing->handlePress(first.x, first.y, kViewportWidth, kViewportHeight, false);
	drawing->handleClick(first.x, first.y, kViewportWidth, kViewportHeight, false);
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	drawing->handleMouseMove(second.x, second.y, kViewportWidth, kViewportHeight, false);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	EXPECT_TRUE(drawing->previewVerdict().markerInvalid);
	EXPECT_EQ(drawing->status().message, "foundation: not on buildable ground");
	drawing->handlePress(second.x, second.y, kViewportWidth, kViewportHeight, false);
	drawing->handleClick(second.x, second.y, kViewportWidth, kViewportHeight, false);
	EXPECT_TRUE(drawing->world().foundations().empty());
	EXPECT_EQ(lastToast(), "Can't build here: foundation: not on buildable ground");
}

namespace {

	// Closes with every tool on seen ground, and next to the edge of what is seen.
	class DrawingCloseTest : public DrawingVisibilityTest {
	  protected:
		void SetUp() override {
			DrawingVisibilityTest::SetUp();
			// Reshaping a blueprint resets its goals through the construction system.
			seen.world.registerSystem<ecs::ConstructionSystem>();
		}
		// The goals it posts outlive the world in the registry singleton.
		void TearDown() override {
			ecs::GoalTaskRegistry::Get().clear();
			DrawingVisibilityTest::TearDown();
		}

		construction::FoundationId builtFloor(const std::vector<cedar::Vec2>& ring) {
			const auto floor = construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(ring), "Wood");
			EXPECT_TRUE(floor.ok());
			drawing->world().setState(floor.id, construction::FoundationState::Built);
			return floor.id;
		}
		// Freeform, so no snap moves a point.
		void place(std::initializer_list<glm::vec2> corners) {
			for (const glm::vec2 corner : corners) {
				const glm::vec2 screen = seen.screenOf(corner);
				drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			}
		}
		void hoverFreeform(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		}
		// The pointer at `meters` with Ctrl held or not, and Alt, as GameScene hands over each frame's move.
		void hoverHolding(glm::vec2 meters, bool ctrl, bool alt = false) {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, alt, ctrl);
		}
		void clickHolding(glm::vec2 meters, bool ctrl, bool alt = false) {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, alt, ctrl);
		}
		// A blueprint foundation, 8 m square, drawn with the tool.
		construction::FoundationId blueprintFloor() {
			drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
			for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{8.0F, 0.0F}, glm::vec2{8.0F, 8.0F}, glm::vec2{0.0F, 8.0F}}) {
				click(corner);
			}
			click({0.0F, 0.0F});
			EXPECT_EQ(drawing->world().foundations().size(), 1U) << lastToast();
			return drawing->world().foundations().front().id;
		}
		[[nodiscard]] std::string lastToast() const {
			return toasts.empty() ? "no toast" : toasts.back().first + ": " + toasts.back().second;
		}
	};

} // namespace

// Beside the line 50 km from a pole every tool refuses the point itself on the pole's side, before anything is drawn, and
// takes one on the other. A floor that stands over the line may still be cut, and added to on the far side.
TEST_F(DrawingCloseTest, NoToolTakesAPointTooCloseToAPole) {
	seen.visibility.setRevealed(true);
	const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
	const double				   degrees = 50e6 / static_cast<double>(planet.radiusMillimeters()) * 180.0 / std::numbers::pi;
	for (const int sign : {1, -1}) {
		SCOPED_TRACE(sign > 0 ? "north" : "south");
		restartDrawing();
		const world::Frame line = world::Frame::at(geometry::globe::placeAtLatitudeLongitude(planet, sign * (90.0 - degrees), 31.0));
		seen.camera.setCenter(line.origin());
		// Metres along the line, and away from the pole.
		const auto pointAt = [&](double along, double away) { return line.point(glm::dvec2{along, sign * away}); };
		const auto screenAt = [&](double along, double away) {
			const cedar::Vec2 screen =
				seen.camera.worldToScreen(pointAt(along, away), kViewportWidth, kViewportHeight, world_sim::testing::kPixelsPerMeter);
			return glm::vec2{screen.x, screen.y};
		};
		const auto hoverAt = [&](double along, double away) {
			const glm::vec2 screen = screenAt(along, away);
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		};
		const auto clickAt = [&](double along, double away) {
			const glm::vec2 screen = screenAt(along, away);
			hoverAt(along, away);
			drawing->handlePress(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		};
		const auto expectRefused = [&](double along, double away, int pointsBefore) {
			toasts.clear();
			clickAt(along, away);
			EXPECT_EQ(drawing->status().pointCount, pointsBefore);
			EXPECT_FALSE(drawing->hasPendingPress());
			ASSERT_EQ(toasts.size(), 1U);
			EXPECT_NE(lastToast().find("the ground is unbuildable"), std::string::npos) << lastToast();
		};
		const auto expectTaken = [&](double along, double away, int pointsAfter) {
			clickAt(along, away);
			EXPECT_EQ(drawing->status().pointCount, pointsAfter) << lastToast();
		};

		{
			SCOPED_TRACE("rectangle");
			drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
			hoverAt(0.0, -2.0);
			EXPECT_TRUE(drawing->previewVerdict().markerInvalid);
			expectRefused(0.0, -2.0, 0);
			expectTaken(0.0, 2.0, 1);
			drawing->deactivate();
		}
		{
			SCOPED_TRACE("freeform");
			drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
			expectRefused(0.0, -2.0, 0);
			expectTaken(0.0, 2.0, 1);
			expectRefused(0.0, -2.0, 1);
			drawing->deactivate();
		}

		const auto floor = construction::test::commitFoundation(
			drawing->world(), std::vector<world::WorldPoint>{pointAt(-4.0, -3.0), pointAt(4.0, -3.0), pointAt(4.0, 5.0), pointAt(-4.0, 5.0)}, "Wood"
		);
		ASSERT_TRUE(floor.ok());
		drawing->world().setState(floor.id, construction::FoundationState::Built);
		{
			SCOPED_TRACE("wall");
			drawing->activateWallTool();
			expectRefused(0.0, -2.0, 0);
			expectTaken(0.0, 2.0, 1);
			expectRefused(0.0, -2.0, 1);
			drawing->deactivate();
		}
		{
			SCOPED_TRACE("modify");
			// Its corner nearest the pole cut off.
			drawing->activateModifyTool(floor.id);
			drawing->setSubtractToggle(true);
			expectTaken(-4.0, -1.0, 1);
			expectTaken(-2.0, -1.0, 2);
			hoverAt(-2.0, -3.0);
			EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->status().message;
			drawing->setSubtractToggle(false);
			drawing->deactivate();
			drawing->activateModifyTool(floor.id);
			expectTaken(4.0, 2.0, 1);
			expectRefused(7.0, -2.0, 1);
			expectTaken(7.0, 2.0, 2);
			expectTaken(7.0, 4.0, 3);
			clickAt(4.0, 4.0);
			EXPECT_NE(drawing->world().pendingExtensionOf(floor.id), construction::kInvalidFoundation) << lastToast();
			drawing->deactivate();
		}
	}
}

// An addition to a built floor: the chain starts on its edge, takes points outside, and the point
// back on the edge commits it as an extension blueprint, whose merge once built leaves the outline
// the strip read. No halo (Modify never closes on its first point), and the tool stays on.
TEST_F(DrawingCloseTest, AnAdditionToABuiltFloorPlacesAnExtensionThatMergesIntoTheOutline) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	const geometry::Ring			 before = construction::test::millimeters(drawing->world().get(target)->ring);
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform({8.0F, 6.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_TRUE(drawing->previewVerdict().valid);
	EXPECT_TRUE(drawing->previewVerdict().refusalReason.empty());
	EXPECT_TRUE(drawing->pointerPreview().trialOutline);
	EXPECT_NEAR(drawing->status().areaSquareMeters, 80.0F, kFloorAreaRounding);
	EXPECT_NEAR(drawing->status().areaDeltaSquareMeters, 16.0F, kFloorAreaRounding);
	place({{8.0F, 6.0F}});
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	EXPECT_EQ(toasts.back().first, "Extension placed") << lastToast();
	EXPECT_EQ(drawing->activeTool(), world_sim::ToolKind::Modify) << "each commit is one change; the tool stays on";

	const construction::FoundationId extension = drawing->world().pendingExtensionOf(target);
	ASSERT_NE(extension, construction::kInvalidFoundation);
	EXPECT_NEAR(drawing->world().areaSquareMeters(extension), 16.0F, kFloorAreaRounding);
	EXPECT_EQ(construction::test::millimeters(drawing->world().get(target)->ring), before) << "the built outline is never touched for the extension";
	drawing->world().setState(extension, construction::FoundationState::Built);
	drawing->mergeTouchingFloors();
	EXPECT_EQ(drawing->world().get(extension), nullptr);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 80.0F, kFloorAreaRounding);
	EXPECT_EQ(drawing->world().get(target)->ring.size(), 8U) << "no corner left on a straight line";
}

// Scenario 20's step 84: an extension that leaves a step of exactly the 1 m clearance at both ends is placed wherever the
// floor stands, however it is turned, snapped or freeform.
TEST_F(DrawingCloseTest, AnExtensionLeavingOneMetreStepsIsPlacedAnywhere) {
	for (int spot = 0; spot < 80; ++spot) {
		SCOPED_TRACE(spot);
		restartDrawing();
		const bool		freeform = spot >= 40;
		const double	turn = freeform ? 0.37 * spot : 0.0;
		const glm::vec2 corner{-3.0 + 0.1371 * (spot % 40), -5.0 + 0.0713 * (spot % 40)};
		const auto		at = [&](double x, double y) {
			 return corner + glm::vec2{std::cos(turn) * x - std::sin(turn) * y, std::sin(turn) * x + std::cos(turn) * y};
		};
		std::vector<cedar::Vec2> square;
		for (const glm::vec2 point : {at(0, 0), at(6, 0), at(6, 6), at(0, 6)}) {
			square.push_back({point.x, point.y});
		}
		const construction::FoundationId target = builtFloor(square);
		drawing->activateModifyTool(target);
		for (const glm::vec2 point : {at(6, 1), at(9, 1), at(9, 5), at(6, 5)}) {
			const glm::vec2 screen = seen.screenOf(point);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform);
		}
		const construction::FoundationId extension = drawing->world().pendingExtensionOf(target);
		ASSERT_NE(extension, construction::kInvalidFoundation) << lastToast();
		EXPECT_NEAR(drawing->world().areaSquareMeters(extension), 12.0F, 0.1F);
	}
}

// In an 8 m by 6 m walled floor a partition begun 2 m in reaches the far wall's face at a length the walls already have,
// their 5.796 m between faces: the length gives way and the partition joins the wall.
TEST_F(DrawingCloseTest, ACommonLengthThatEndsOnAWallsFaceJoinsTheWall) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{
		.angleSteps = true,
		.guidesFromShape = true,
		.alignToExistingBuildings = true,
		.guidesFromNorthAndSouth = true,
		.guideCrossings = true,
		.commonLengths = true,
		.roundLengths = true,
	};
	seen.camera.setZoom(8.0F);
	restartDrawing();
	const construction::FoundationId floor = builtFloor({{-4.0F, -3.0F}, {4.0F, -3.0F}, {4.0F, 3.0F}, {-4.0F, 3.0F}});
	construction::ConstructionWorld& built = drawing->world();
	const world::Frame				 frame = built.structureFrame(built.get(floor)->structure);
	const auto						 at = [&frame](float x, float y) {
		  return frame.millimeters(construction::test::at(geometry::quantize(cedar::Vec2{x, y})));
	};
	const std::vector<geometry::Vec2i64> corners{at(-3.898F, -2.898F), at(3.898F, -2.898F), at(3.898F, 2.898F), at(-3.898F, 2.898F)};
	for (std::size_t side = 0; side < corners.size(); ++side) {
		const auto wall = built.commitSegment(frame, corners[side], corners[(side + 1) % corners.size()], "Wood", "Standard", floor, built.version());
		ASSERT_TRUE(wall.ok());
		built.setSegmentState(wall.id, construction::FoundationState::Built);
	}
	drawing->activateWallTool();
	click({-2.0F, 0.0F});
	hover({3.7F, 0.0F});
	EXPECT_TRUE(drawing->previewVerdict().valid);
	click({3.7F, 0.0F});
	drawing->finishChain();
	ASSERT_EQ(built.segments().size(), 6U) << "the far wall split where the partition meets it";
	EXPECT_EQ(std::ranges::count_if(built.vertices(), [](const construction::Vertex& vertex) { return vertex.segments.size() == 3; }), 1);
}

// A cancelled extension leaves the built foundation as it was, corner for corner.
TEST_F(DrawingCloseTest, ACancelledExtensionLeavesTheBuiltFoundationAsItWas) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	const geometry::Ring			 before = construction::test::millimeters(drawing->world().get(target)->ring);
	drawing->activateModifyTool(target);
	// Round the corner (8, 8), one end 0.6 m from it.
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 12.0F}, {7.4F, 12.0F}, {7.4F, 8.0F}});
	ASSERT_EQ(toasts.back().first, "Extension placed") << lastToast();
	const construction::FoundationId extension = drawing->world().pendingExtensionOf(target);
	ASSERT_NE(extension, construction::kInvalidFoundation);
	ASSERT_TRUE(drawing->world().removeFoundation(extension));
	EXPECT_EQ(construction::test::millimeters(drawing->world().get(target)->ring), before);

	drawing->setSubtractToggle(false);
	place({{8.0F, 4.0F}, {10.0F, 4.0F}, {10.0F, 6.0F}, {8.0F, 6.0F}});
	EXPECT_EQ(toasts.back().first, "Extension placed") << "a later addition on that stretch: " << lastToast();
}

// An end on the edge within the minimum vertex spacing of a corner lands on the corner, so the
// outline never has two points too close together there.
TEST_F(DrawingCloseTest, AnEndBesideACornerLandsOnTheCorner) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	for (const glm::vec2 beside : {glm::vec2{8.0F, 0.3F}, glm::vec2{8.0F, 0.4F}}) {
		hoverFreeform(beside);
		ASSERT_TRUE(drawing->snapshot().snap.has_value());
		EXPECT_NEAR(landingMeters(drawing->snapshot(), drawing->snapshot().snap->point).y, 0.0F, ecs::test::kPlaceRoundingMeters) << beside.y;
		EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	}
	place({{8.0F, 0.3F}, {12.0F, 0.3F}, {12.0F, 4.0F}, {8.0F, 4.0F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area added");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F + 15.4F, 1e-2F) << "the piece runs from the corner (8, 0) to (12, 0.3)";
}

// The dev verb's chain is read where it lies, with no pointer near it: these floors stand in the chunks west and north
// of the one the tool's frame starts in.
TEST_F(DrawingCloseTest, AnAdditionThroughTheDevVerbNeedsNoPointerNearIt) {
	for (const glm::vec2 corner : {glm::vec2{-20.0F, 2.0F}, glm::vec2{2.0F, -20.0F}}) {
		SCOPED_TRACE(::testing::Message() << corner.x << ", " << corner.y);
		const auto at = [corner](float x, float y) { return cedar::Vec2{corner.x + x, corner.y + y}; };
		const construction::FoundationId						target = builtFloor({at(0.0F, 0.0F), at(8.0F, 0.0F), at(8.0F, 8.0F), at(0.0F, 8.0F)});
		const world_sim::FoundationTarget::ModifyOutcome outcome = drawing->foundations().applyModify(
			target, pointsFromLanding({at(8.0F, 2.0F), at(12.0F, 2.0F), at(12.0F, 6.0F), at(8.0F, 6.0F)}), false
		);
		EXPECT_TRUE(outcome.ok) << outcome.reason;
		EXPECT_NE(outcome.extension, construction::kInvalidFoundation);
	}
}

// A cut straight across through a third point leaves the same four corners a two-point cut does.
TEST_F(DrawingCloseTest, AStraightCutThroughAThirdPointLeavesNoCornerOnTheLine) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{6.0F, 0.0F}, {6.0F, 4.0F}, {6.0F, 8.0F}});
	ASSERT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_EQ(drawing->world().get(target)->ring.size(), 4U);
}

// As far out as a building reaches from where it began, where a float's step is the coarsest the tool draws with,
// an end landed just beyond a corner's spacing is judged on the millimetre it landed on: none is refused, and a
// chain from one commits.
TEST_F(DrawingCloseTest, AtABuildingsReachAnEndIsJudgedWhereItLanded) {
	seen.visibility.setRevealed(true);
	seen.camera.setCenter(pointFromLanding(glm::vec2(1405.0F, 1400.0F)));
	const auto far = drawing->world().commitFoundation(
		construction::test::drawing::landingFrame(),
		geometry::Ring{{1400000, 1400000}, {1410000, 1401000}, {1410000, 1410000}, {1400000, 1410000}},
		"Wood"
	);
	ASSERT_TRUE(far.ok());
	ASSERT_EQ(drawing->world().structures().front().frame, construction::test::drawing::landingFrame());
	drawing->foundations().spawnBlueprintEntity(far.id);
	drawing->activateModifyTool(far.id);
	int refused = 0;
	for (int millimetres = 480; millimetres <= 540; ++millimetres) {
		const float along = static_cast<float>(millimetres) / 1000.0F;
		hoverFreeform({1400.0F + along * 0.995F, 1400.0F + along * 0.0995F});
		refused += drawing->status().valid ? 0 : 1;
	}
	EXPECT_EQ(refused, 0) << "the last refusal: " << drawing->status().message;
	place({{1402.0F, 1400.2F}, {1402.0F, 1398.0F}, {1405.0F, 1398.0F}, {1405.0F, 1400.5F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area added");
}

// The target goes (demolished, merged away) while Modify is on it: the next move leaves the tool.
TEST_F(DrawingCloseTest, ModifyLeavesWhenItsTargetGoes) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}});
	ASSERT_TRUE(drawing->world().removeFoundation(target));
	hoverFreeform({10.0F, 2.0F});
	EXPECT_FALSE(drawing->activeTool().has_value());
}

// Drawn without a snap to within a sliver of another foundation, the addition is refused for the gap.
TEST_F(DrawingCloseTest, AnAdditionInASliverOfAnotherFoundationIsRefused) {
	const construction::FoundationId target = blueprintFloor();
	ASSERT_TRUE(construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{13.0F, 0.0F}, {17.0F, 0.0F}, {17.0F, 8.0F}, {13.0F, 8.0F}}), "Wood")
					.ok());
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.5F, 2.0F}, {12.5F, 6.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform({8.0F, 6.0F});
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "too close to another foundation");
}

// After an addition changes an edge, a chain starts on the new edge and the outline it judges is the
// one the addition left; a spike's apex is placed like any other point.
TEST_F(DrawingCloseTest, AChainOnAnEdgeAnEarlierCommitMadeIsJudgedOnTheNewOutline) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}, {8.0F, 6.0F}});
	ASSERT_EQ(lastToast(), "Foundation reshaped: area added");
	place({{12.0F, 3.0F}, {14.0F, 3.0F}, {14.0F, 5.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform({12.0F, 5.0F});
	EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	place({{12.0F, 5.0F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area added");

	place({{2.0F, 8.0F}});
	hoverFreeform({3.0F, 9.0F});
	EXPECT_TRUE(drawing->status().valid) << "the apex: " << drawing->status().message;
	place({{3.0F, 9.0F}});
	EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();
	place({{4.0F, 8.0F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area added");
}

// The first point must land on the target's edge: off it, the strip and the click refuse it.
TEST_F(DrawingCloseTest, AFirstPointOffTheEdgeIsRefused) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	drawing->activateModifyTool(target);
	hoverFreeform({20.0F, 0.0F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "start on the foundation's edge");
	EXPECT_EQ(world_sim::statusHint(drawing->status()).text, "start on the foundation's edge");
	place({{20.0F, 0.0F}});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(lastToast(), "Can't modify foundation: start on the foundation's edge");
	hoverFreeform({8.0F, 4.0F});
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	EXPECT_EQ(world_sim::statusHint(drawing->status()).text, "Start on the foundation's edge");
}

// A refused click's reason draws beside the snapped point, its text following the interface size, and
// the snap labels keep off its plate.
TEST_F(DrawingCloseTest, TheLabelsKeepOffTheRefusalLabelsPlate) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	hoverFreeform({8.0F, 6.0F});
	ASSERT_EQ(drawing->previewVerdict().refusalReason, "must attach to the foundation from inside");

	constexpr float kUiScale = 2.0F;
	const auto		measure = [](const std::string& text, float sizePx, world_sim::FeedbackTextWeight /*weight*/) {
		 return cedar::Vec2{0.5F * sizePx * static_cast<float>(text.size()), 1.25F * sizePx};
	};
	const std::optional<world_sim::FeedbackLabel> refusal =
		drawing->refusalLabel(kViewportWidth, kViewportHeight, kUiScale, measure);
	ASSERT_TRUE(refusal.has_value());
	EXPECT_EQ(refusal->text, "must attach to the foundation from inside");
	const glm::vec2 snapped = seen.screenOf({8.0F, 6.0F});
	EXPECT_NEAR(refusal->plate.right, snapped.x - 9.0F, 1e-2F) << "up left: up right runs off the screen";
	EXPECT_NEAR(refusal->plate.bottom, snapped.y - 9.0F, 1e-2F);
	EXPECT_FLOAT_EQ(refusal->sizePx, 12.0F * kUiScale);

	const world_sim::DrawingFeedbackInput input = drawing->feedbackInput(
		assets::ConstructionRegistry::Get().rendering().preview, kViewportWidth, kViewportHeight, kUiScale, measure, refusal
	);
	EXPECT_FLOAT_EQ(input.uiScale, kUiScale);
	ASSERT_TRUE(input.keepClear.has_value());
	EXPECT_FLOAT_EQ(input.keepClear->left, refusal->plate.left);
	EXPECT_FLOAT_EQ(input.keepClear->top, refusal->plate.top);
	EXPECT_FLOAT_EQ(input.keepClear->right, refusal->plate.right);
	EXPECT_FLOAT_EQ(input.keepClear->bottom, refusal->plate.bottom);
	EXPECT_FALSE(input.canClose) << "Modify's chain never closes on its first point";
}

TEST_F(DrawingCloseTest, AnAdditionOntoUnexploredGroundIsRefused) {
	seen.visibility.revealLanding(pointFromLanding(glm::vec2{60.0F, 0.0F}), 15.0F);
	const construction::FoundationId target = builtFloor({{20.0F, -5.0F}, {30.0F, -5.0F}, {30.0F, 5.0F}, {20.0F, 5.0F}});
	drawing->activateModifyTool(target);
	place({{30.0F, -2.0F}, {65.0F, -2.0F}, {65.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({30.0F, 2.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	EXPECT_FALSE(drawing->previewVerdict().trialOutlineValid);
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "the area is unexplored");
	click({30.0F, 2.0F});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_EQ(lastToast(), "Can't modify foundation: the area is unexplored");
}

// A cut on a built foundation with a removal pending is refused from the first point, in either mode: the state
// alone refuses it.
TEST_F(DrawingCloseTest, ABuiltFoundationWithARemovalPendingTakesNoChange) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	hoverFreeform({4.0F, 0.0F});
	EXPECT_TRUE(drawing->status().valid) << "a cut on a built floor starts: " << drawing->status().message;
	ASSERT_TRUE(construction::test::commitRemoval(
						drawing->world(), target,
						construction::test::points({{6000, 0}, {8000, 0}, {8000, 2000}, {6000, 2000}}),
						construction::test::points({{0, 0}, {6000, 0}, {6000, 2000}, {8000, 2000}, {8000, 8000}, {0, 8000}})
					)
					.ok());
	hoverFreeform({4.0F, 0.0F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "finish the pending removal first");
	place({{4.0F, 0.0F}});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(lastToast(), "Can't modify foundation: finish the pending removal first");
	drawing->setSubtractToggle(false);
	hoverFreeform({8.0F, 4.0F});
	EXPECT_EQ(drawing->status().message, "finish the pending removal first") << "an addition too";
}

// The side the chain runs on already tells an addition from a cut, so the mode confirms it: points go
// down on either side, and the commit click refuses a chain on the side the mode doesn't take.
TEST_F(DrawingCloseTest, TheCommitClickRefusesAChainOnTheSideTheModeDoesNotTake) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{4.0F, 0.0F}, {4.0F, 4.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << "points inside, in Add: " << lastToast();
	hoverFreeform({8.0F, 4.0F});
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "hold Ctrl to cut");
	place({{8.0F, 4.0F}});
	EXPECT_EQ(lastToast(), "Can't modify foundation: hold Ctrl to cut");
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding);

	ASSERT_TRUE(drawing->cancel());
	drawing->setSubtractToggle(true);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << "points outside, in Subtract: " << lastToast();
	hoverFreeform({8.0F, 6.0F});
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "must attach to the foundation from inside");
}

// A chain that meets the outline anywhere but its two ends never gets the point that would: a
// point across the outline is refused as it is placed, and a chain ending on its first point
// attaches at one point. Neither closes on the first point.
TEST_F(DrawingCloseTest, AChainMustAttachAtTwoPoints) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform({6.0F, 6.0F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "crosses the foundation's edge");
	place({{6.0F, 6.0F}});
	EXPECT_EQ(drawing->status().pointCount, 3);

	hoverFreeform({8.0F, 2.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo) << "no close on the first point";
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "must attach to the foundation at two points");
	place({{8.0F, 2.0F}});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding);
}

// A blueprint grown across a chunk border holds the chunk it now reaches, though its Location stays where it was: the
// reshape lays its footprint again, not only its position.
TEST_F(DrawingCloseTest, ABlueprintGrownAcrossAChunkBorderHoldsTheNewChunk) {
	world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
	seen.world.chunkHolds().attach(&ground.keeper());
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 corner : {glm::vec2{-12.0F, 2.0F}, glm::vec2{-4.0F, 2.0F}, glm::vec2{-4.0F, 10.0F}, glm::vec2{-12.0F, 10.0F}}) {
		click(corner);
	}
	click({-12.0F, 2.0F});
	ASSERT_EQ(drawing->world().foundations().size(), 1U) << lastToast();
	const construction::FoundationId target = drawing->world().foundations().front().id;
	const ecs::EntityID				 site = drawing->world().get(target)->entity;
	const world::ChunkCoordinate	 west = ecs::test::fromLanding(-4.0F, 4.0F).chunk();
	const world::ChunkCoordinate	 east = ecs::test::fromLanding(2.0F, 4.0F).chunk();
	ASSERT_NE(west, east);
	const auto holds = [&](world::ChunkCoordinate chunk) { return ground.keeper().loader().isHeldBy(chunk, world::HoldKind::Site); };
	ASSERT_EQ(seen.world.getComponent<ecs::ChunkHolder>(site)->kind, world::HoldKind::Site);
	EXPECT_TRUE(holds(west));
	EXPECT_FALSE(holds(east));

	const auto outcome =
		drawing->foundations().applyModify(target, pointsFromLanding({{-4.0F, 4.0F}, {2.0F, 4.0F}, {2.0F, 8.0F}, {-4.0F, 8.0F}}), false);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	ASSERT_EQ(seen.world.getComponent<ecs::Location>(site)->point.chunk(), west) << "its Location stays west of the border";
	EXPECT_TRUE(holds(east)) << "the grown part's chunk";
	EXPECT_TRUE(holds(west));
	EXPECT_TRUE(seen.world.chunkHolds().strayHolders(seen.world).empty());
	seen.world.chunkHolds().attach(nullptr);
}

// A foundation site 2 m short of a chunk border, where a trunk 4 m across could stand over the border with its foot on
// the site: the site's scan reads the chunk past the border, so the site holds it too, until it is built.
TEST_F(DrawingCloseTest, ASiteHoldsTheChunksItsScanReadsAndOnlyItsOutlineOnceBuilt) {
	assets::AssetDefinition trunk;
	trunk.defName = "Test_DrawingWideTrunk";
	trunk.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {2.0F, 2.0F}});
	assets::AssetRegistry::Get().registerTestDefinition(trunk);
	ASSERT_GT(ecs::siteScanReachMeters(), 2.0F);
	world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
	seen.world.chunkHolds().attach(&ground.keeper());
	const world::globe::ChunkLoader& loader = ground.keeper().loader();

	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	for (const glm::vec2 corner : {glm::vec2{-13.0F, 2.0F}, glm::vec2{-3.0F, 2.0F}, glm::vec2{-3.0F, 10.0F}, glm::vec2{-13.0F, 10.0F}}) {
		click(corner);
	}
	click({-13.0F, 2.0F});
	ASSERT_EQ(drawing->world().foundations().size(), 1U) << lastToast();
	const ecs::EntityID			 site = drawing->world().foundations().front().entity;
	const world::ChunkCoordinate east = ecs::test::fromLanding(2.0F, 4.0F).chunk();
	ASSERT_NE(ecs::test::fromLanding(-2.0F, 4.0F).chunk(), east);
	EXPECT_EQ(seen.world.getComponent<ecs::ChunkHolder>(site)->kind, world::HoldKind::Site);
	EXPECT_TRUE(loader.isHeldBy(east, world::HoldKind::Site)) << "the scan band crosses the border";

	// Built, it never scans again: it holds only the chunks under its plain outline.
	seen.world.getSystem<ecs::ConstructionSystem>().setFreeBuild(true);
	for (std::uint32_t frame = 0; frame < ecs::ConstructionSystem::kPassUpdates; ++frame) {
		seen.world.update(0.016F);
	}
	ASSERT_EQ(seen.world.getComponent<ecs::StructureBlueprint>(site)->phase, ecs::StructureBlueprint::BuildPhase::Complete);
	EXPECT_EQ(seen.world.getComponent<ecs::ChunkHolder>(site)->kind, world::HoldKind::Building);
	const std::vector<world::ChunkCoordinate> underOutline =
		world::WorldGrid::active().chunksCovering(ecs::test::fromLanding(-13.0F, 2.0F), glm::dvec2{10.0, 8.0});
	for (const world::ChunkCoordinate chunk : world::WorldGrid::active().chunksCovering(ecs::test::fromLanding(-600.0F, -600.0F), glm::dvec2(1200.0))) {
		EXPECT_EQ(loader.isHeldBy(chunk, world::HoldKind::Building), std::ranges::find(underOutline, chunk) != underOutline.end());
		EXPECT_FALSE(loader.isHeldBy(chunk, world::HoldKind::Site));
	}
	EXPECT_EQ(std::ranges::find(underOutline, east), underOutline.end()) << "built, the neighbour past the border is given back";
	EXPECT_TRUE(seen.world.chunkHolds().strayHolders(seen.world).empty());
	seen.world.chunkHolds().attach(nullptr);
	assets::AssetRegistry::Get().clearDefinitions();
}

// A wall across a chunk border holds the chunks on both sides; built, its site's hold becomes a Building's.
TEST_F(DrawingCloseTest, AWallAcrossABorderHoldsBothChunksAndIsABuildingOnceBuilt) {
	world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
	seen.world.chunkHolds().attach(&ground.keeper());
	const world::globe::ChunkLoader& loader = ground.keeper().loader();
	const construction::FoundationId host = builtFloor({{-10.0F, -10.0F}, {10.0F, -10.0F}, {10.0F, 10.0F}, {-10.0F, 10.0F}});
	ASSERT_GT(drawing->devCommitWalls(pointsFromLanding({{-6.0F, 4.0F}, {6.0F, 4.0F}}), "Wood", "Standard", host, false).committed, 0);
	ASSERT_EQ(drawing->world().segments().size(), 1U);
	const ecs::EntityID			 wall = drawing->world().segments().front().entity;
	const world::ChunkCoordinate west = ecs::test::fromLanding(-6.0F, 4.0F).chunk();
	const world::ChunkCoordinate east = ecs::test::fromLanding(6.0F, 4.0F).chunk();
	ASSERT_NE(west, east);
	const ecs::ChunkHolder* holder = seen.world.getComponent<ecs::ChunkHolder>(wall);
	ASSERT_NE(holder, nullptr);
	EXPECT_EQ(holder->kind, world::HoldKind::Site);
	EXPECT_TRUE(loader.isHeldBy(west, world::HoldKind::Site));
	EXPECT_TRUE(loader.isHeldBy(east, world::HoldKind::Site));
	const ecs::Footprint laid = holder->footprint;

	// Free build completes every blueprint on the system's next pass.
	seen.world.getSystem<ecs::ConstructionSystem>().setFreeBuild(true);
	for (std::uint32_t frame = 0; frame < ecs::ConstructionSystem::kPassUpdates; ++frame) {
		seen.world.update(0.016F);
	}
	ASSERT_EQ(seen.world.getComponent<ecs::StructureBlueprint>(wall)->phase, ecs::StructureBlueprint::BuildPhase::Complete);
	holder = seen.world.getComponent<ecs::ChunkHolder>(wall);
	EXPECT_EQ(holder->kind, world::HoldKind::Building);
	EXPECT_EQ(holder->footprint, laid);
	EXPECT_TRUE(loader.isHeldBy(west, world::HoldKind::Building));
	EXPECT_TRUE(loader.isHeldBy(east, world::HoldKind::Building));
	EXPECT_TRUE(seen.world.chunkHolds().strayHolders(seen.world).empty());
	seen.world.chunkHolds().attach(nullptr);
}

TEST_F(DrawingCloseTest, ACutFromABlueprintReshapesIt) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{4.0F, 0.0F}, {4.0F, 4.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	hover({8.0F, 4.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	EXPECT_NEAR(drawing->status().areaSquareMeters, 48.0F, kFloorAreaRounding);
	EXPECT_NEAR(drawing->status().areaDeltaSquareMeters, -16.0F, kFloorAreaRounding);
	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, kFloorAreaRounding);
}

// Ctrl's state at the commit click decides. Held at the click, the chain inside cuts; let go before
// it, the same chain is an addition drawn inside, and refused.
TEST_F(DrawingCloseTest, CtrlAtTheCommitClickDecides) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	hoverHolding({4.0F, 0.0F}, true);
	EXPECT_TRUE(drawing->status().modifySubtract);
	EXPECT_FALSE(drawing->status().subtractToggle) << "Ctrl leaves the toggle as it was";
	clickHolding({4.0F, 0.0F}, true);
	clickHolding({4.0F, 4.0F}, true);
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	hoverHolding({8.0F, 4.0F}, true);
	EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;

	hoverHolding({8.0F, 4.0F}, false);
	EXPECT_FALSE(drawing->status().modifySubtract) << "a Ctrl release with the mouse still";
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "hold Ctrl to cut");
	clickHolding({8.0F, 4.0F}, false);
	EXPECT_EQ(lastToast(), "Can't modify foundation: hold Ctrl to cut");
	EXPECT_EQ(drawing->status().pointCount, 2);

	clickHolding({8.0F, 4.0F}, true);
	EXPECT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, kFloorAreaRounding);
}

// The toggle subtracts without Ctrl, and Ctrl subtracts whatever it shows. It is session state, back
// on Add each time Modify starts.
TEST_F(DrawingCloseTest, TheToggleSubtractsAndResetsOnEachEntry) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	hoverHolding({4.0F, 0.0F}, false);
	EXPECT_FALSE(drawing->status().modifySubtract);
	EXPECT_EQ(world_sim::statusHint(drawing->status()).text, "Start on the foundation's edge");
	drawing->setSubtractToggle(true);
	hoverHolding({4.0F, 0.0F}, false);
	EXPECT_TRUE(drawing->status().modifySubtract);
	EXPECT_TRUE(drawing->status().subtractToggle);
	drawing->setSubtractToggle(false);
	hoverHolding({4.0F, 0.0F}, true);
	EXPECT_TRUE(drawing->status().modifySubtract) << "Ctrl, whatever the toggle shows";

	// Picked with the pointer resting on a commit, the verdict follows at once, with no move.
	drawing->setSubtractToggle(false);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}});
	hoverFreeform({8.0F, 6.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	drawing->setSubtractToggle(true);
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "must attach to the foundation from inside");
	drawing->setSubtractToggle(false);
	EXPECT_TRUE(drawing->previewVerdict().valid);

	drawing->setSubtractToggle(true);
	drawing->deactivate();
	drawing->activateModifyTool(target);
	EXPECT_FALSE(drawing->status().subtractToggle);
	EXPECT_FALSE(drawing->status().modifySubtract);
}

// Ctrl and Alt together are AltGr on many keyboards: neither is read. The mode follows the toggle and
// the point snaps; Alt alone turns snapping off, Ctrl alone cuts.
TEST_F(DrawingCloseTest, CtrlAndAltTogetherAreNeitherRead) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	// Off the 0 degree angle step by 0.3 m: snapping puts the point on it, Alt leaves it where it is.
	const glm::vec2 offTheStep{12.0F, 2.3F};
	hoverHolding(offTheStep, true, true);
	EXPECT_FALSE(drawing->status().modifySubtract);
	ASSERT_TRUE(drawing->snapshot().snap.has_value());
	EXPECT_NEAR(landingMeters(drawing->snapshot(), drawing->snapshot().snap->point).y, 2.0F, ecs::test::kPlaceRoundingMeters) << "snapped onto the angle step";
	hoverHolding(offTheStep, false, true);
	EXPECT_NEAR(landingMeters(drawing->snapshot(), drawing->snapshot().snap->point).y, 2.3F, ecs::test::kPlaceRoundingMeters) << "Alt alone: the raw pointer";
	hoverHolding(offTheStep, true, false);
	EXPECT_TRUE(drawing->status().modifySubtract);
	EXPECT_NEAR(landingMeters(drawing->snapshot(), drawing->snapshot().snap->point).y, 2.0F, ecs::test::kPlaceRoundingMeters);
}

// Esc drops what is in progress and stays on; with nothing in progress it leaves Modify.
TEST_F(DrawingCloseTest, EscDropsTheChainThenLeavesModify) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	ASSERT_TRUE(drawing->cancel());
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(drawing->activeTool(), world_sim::ToolKind::Modify);
	ASSERT_TRUE(drawing->cancel());
	EXPECT_FALSE(drawing->activeTool().has_value());
}

// Each commit is one change: after one, the tool stays on the same target for the next.
TEST_F(DrawingCloseTest, ModifyStaysOnAfterACommitForTheNextChange) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}, {8.0F, 6.0F}});
	ASSERT_EQ(lastToast(), "Foundation reshaped: area added");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 80.0F, kFloorAreaRounding);
	EXPECT_EQ(drawing->activeTool(), world_sim::ToolKind::Modify);
	drawing->setSubtractToggle(true);
	place({{0.0F, 2.0F}, {2.0F, 2.0F}, {2.0F, 4.0F}, {0.0F, 4.0F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 76.0F, kFloorAreaRounding);
}

// Only the closing segment reaches past what is seen.
TEST_F(DrawingCloseTest, WallCloseWhoseClosingSegmentAloneIsUnexploredIsRefused) {
	seen.visibility.revealLanding(pointFromLanding(glm::vec2{50.0F, 0.0F}), 15.0F);
	builtFloor({{20.0F, -5.0F}, {64.0F, -5.0F}, {64.0F, 30.0F}, {20.0F, 30.0F}});
	drawing->activateWallTool();
	place({{30.0F, 25.0F}, {38.0F, 0.0F}, {55.0F, 12.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({30.0F, 25.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	click({30.0F, 25.0F});
	EXPECT_EQ(lastToast(), "Can't build here: wall: the area is unexplored");
	EXPECT_TRUE(drawing->world().segments().empty());
}

// The ground checks read state the snap memo's key does not cover, so they run on every move:
// ground seen after the last move shows the halo on the next one, with the snap reused.
TEST_F(DrawingCloseTest, GroundSeenAfterAMoveReachesThePictureOnTheNext) {
	seen.visibility.revealLanding(pointFromLanding(glm::vec2{50.0F, 0.0F}), 15.0F);
	builtFloor({{20.0F, -5.0F}, {64.0F, -5.0F}, {64.0F, 30.0F}, {20.0F, 30.0F}});
	drawing->activateWallTool();
	place({{30.0F, 25.0F}, {38.0F, 0.0F}, {55.0F, 12.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({30.0F, 25.0F});
	ASSERT_FALSE(drawing->previewVerdict().closeHalo);
	const std::uint64_t evaluations = drawing->snapEvaluationCount();
	seen.visibility.setRevealed(true);
	hover({30.0F, 25.0F});
	EXPECT_EQ(drawing->snapEvaluationCount(), evaluations) << "the snap and the chain's segment checks were reused";
	EXPECT_TRUE(drawing->previewVerdict().closeHalo);
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
}

// Modify's commit reads the target's blueprint, which the memo's key does not cover: work done on
// the blueprint after the last move refuses the addition on the next one.
TEST_F(DrawingCloseTest, WorkOnTheBlueprintAfterAMoveReachesThePictureOnTheNext) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	hoverFreeform({8.0F, 6.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	const std::uint64_t evaluations = drawing->snapEvaluationCount();
	auto* blueprint = seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().get(target)->entity);
	ASSERT_NE(blueprint, nullptr);
	blueprint->workDone = 1.0F;
	hoverFreeform({8.0F, 6.0F});
	EXPECT_EQ(drawing->snapEvaluationCount(), evaluations);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	EXPECT_EQ(drawing->status().message, "materials already delivered");
}

// A foundation committed inside the drawn ring between two hovers at the same spot: the
// closed ring's check is not reused from before it.
TEST_F(DrawingCloseTest, AFoundationAddedBetweenHoversDropsTheHalo) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	hover({0.0F, 0.0F});
	ASSERT_TRUE(drawing->previewVerdict().closeHalo);
	ASSERT_TRUE(construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{2.0F, 2.0F}, {4.0F, 2.0F}, {4.0F, 4.0F}, {2.0F, 4.0F}}), "Wood").ok());
	hover({0.0F, 0.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_FALSE(drawing->status().valid);
	click({0.0F, 0.0F});
	EXPECT_EQ(lastToast(), "Cannot close: " + construction::validationReason(construction::ValidationCode::OverlapsExisting));
}

// WOR-1788: a Freeform shape that starts on a foundation's edge finishes on the click that lands on that edge again,
// with the edge between the two as its last side, round a corner of the foundation too, and on a courtyard's edge.
TEST_F(DrawingCloseTest, AFreeformShapeBackOnTheEdgeItStartedOnFinishesThere) {
	struct Case {
		const char*					 name;
		std::vector<glm::vec2>		 placed;
		glm::vec2					 finish;
		std::vector<glm::vec2>		 corners;
		float						 area;
		bool						 courtyard = false;
	};
	const std::vector<Case> cases = {
		{"square off one edge", {{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}}, {8.0F, 6.0F}, {{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}, {8.0F, 6.0F}}, 16.0F},
		{"a triangle", {{8.0F, 1.0F}, {12.0F, 4.0F}}, {8.0F, 7.0F}, {{8.0F, 1.0F}, {12.0F, 4.0F}, {8.0F, 7.0F}}, 12.0F},
		{"onto a corner", {{8.0F, 5.0F}, {11.0F, 5.0F}, {11.0F, 0.0F}}, {8.0F, 0.0F}, {{8.0F, 5.0F}, {11.0F, 5.0F}, {11.0F, 0.0F}, {8.0F, 0.0F}}, 15.0F},
		{"round a corner",
		 {{8.0F, 5.0F}, {11.0F, 5.0F}, {11.0F, -3.0F}, {5.0F, -3.0F}},
		 {5.0F, 0.0F},
		 {{8.0F, 5.0F}, {11.0F, 5.0F}, {11.0F, -3.0F}, {5.0F, -3.0F}, {5.0F, 0.0F}, {8.0F, 0.0F}},
		 33.0F},
		{"after a side along the edge",
		 {{8.0F, 3.0F}, {8.0F, 7.0F}, {12.0F, 7.0F}, {12.0F, 1.0F}},
		 {8.0F, 1.0F},
		 {{8.0F, 7.0F}, {12.0F, 7.0F}, {12.0F, 1.0F}, {8.0F, 1.0F}},
		 24.0F},
		{"in a courtyard",
		 {{4.0F, 5.0F}, {6.0F, 5.0F}, {6.0F, 8.0F}},
		 {4.0F, 8.0F},
		 {{4.0F, 5.0F}, {6.0F, 5.0F}, {6.0F, 8.0F}, {4.0F, 8.0F}},
		 6.0F,
		 true},
	};
	for (const Case& shape : cases) {
		SCOPED_TRACE(shape.name);
		restartDrawing();
		if (shape.courtyard) {
			construction::test::placeFloor(
				drawing->world(), construction::test::landingFrame(), construction::test::courtyardFloor(), construction::FoundationState::Built
			);
		} else {
			builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
		}
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
		for (const glm::vec2 point : shape.placed) {
			place({point});
		}
		ASSERT_EQ(drawing->status().pointCount, static_cast<int>(shape.placed.size())) << lastToast();
		hoverFreeform(shape.finish);
		EXPECT_TRUE(drawing->previewVerdict().closeHalo) << drawing->previewVerdict().refusalReason;
		EXPECT_TRUE(drawing->snapshot().snap->closesShape);
		EXPECT_NEAR(drawing->status().areaSquareMeters, shape.area, kFloorAreaRounding);
		EXPECT_EQ(world_sim::statusHint(drawing->status()).text, "Click the edge to finish");
		place({shape.finish});
		EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
		ASSERT_EQ(drawing->world().foundations().size(), 2U) << lastToast();
		const construction::Foundation& finished = drawing->world().foundations().back();
		EXPECT_NEAR(drawing->world().areaSquareMeters(finished.id), shape.area, kFloorAreaRounding);
		EXPECT_EQ(finished.ring.size(), shape.corners.size());
		for (const glm::vec2 corner : shape.corners) {
			EXPECT_TRUE(std::ranges::any_of(finished.ring, [corner](const world::WorldPoint& point) {
				return glm::distance(ecs::test::metersFromLanding(point), corner) < 0.005F;
			})) << corner.x << ", " << corner.y;
		}
	}
}

// A second point on the first one's edge encloses nothing, so it is a point like any other.
TEST_F(DrawingCloseTest, TwoPointsOnOneEdgeFinishNothing) {
	builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{8.0F, 2.0F}});
	hoverFreeform({8.0F, 6.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	place({{8.0F, 6.0F}});
	EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();
	EXPECT_EQ(drawing->world().foundations().size(), 1U);
}

// The finishing click refuses what the close refuses, and doesn't place the point in its stead.
TEST_F(DrawingCloseTest, AShapeTooSmallIsRefusedWhereItWouldFinishOnTheEdge) {
	builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{8.0F, 2.0F}, {9.0F, 2.0F}, {9.0F, 4.0F}});
	hoverFreeform({8.0F, 4.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	place({{8.0F, 4.0F}});
	EXPECT_EQ(lastToast(), "Cannot close: " + construction::validationReason(construction::ValidationCode::AreaTooSmall));
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_EQ(drawing->world().foundations().size(), 1U);
}

// Two foundations that touch are two until they are built: only then is the neighbour's edge the first point's too.
TEST_F(DrawingCloseTest, ANeighboursEdgeFinishesAShapeOnlyOnceTheTwoAreOne) {
	builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	const auto neighbour = construction::test::commitFoundation(
		drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 8.0F}, {8.0F, 8.0F}, {8.0F, 14.0F}, {0.0F, 14.0F}}), "Wood"
	);
	ASSERT_TRUE(neighbour.ok());
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{8.0F, 5.0F}, {12.0F, 5.0F}, {12.0F, 11.0F}, {8.0F, 11.0F}});
	EXPECT_EQ(drawing->status().pointCount, 4) << lastToast();
	EXPECT_EQ(drawing->world().foundations().size(), 2U);
	drawing->cancel();

	drawing->world().setState(neighbour.id, construction::FoundationState::Built);
	(void)drawing->world().mergeTouching({});
	ASSERT_EQ(drawing->world().foundations().size(), 1U);
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{8.0F, 5.0F}, {12.0F, 5.0F}, {12.0F, 11.0F}, {8.0F, 11.0F}});
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	ASSERT_EQ(drawing->world().foundations().size(), 2U);
	EXPECT_NEAR(drawing->world().areaSquareMeters(drawing->world().foundations().back().id), 24.0F, kFloorAreaRounding);
}

// Zoomed in, the close catch (20 px, 0.42 m at 48 px per metre) is smaller than the rescue's reach (1 m), so
// a pointer 0.8 m from the first corner, just outside the shape, is past the catch, refused as a point (its
// edge crosses the first edge), and inside the rescue's reach.
namespace {
	constexpr float		kRescueZoom = 6.0F;
	constexpr glm::vec2 kPastTheCatch{0.7F, -0.4F};
} // namespace

// The rescue closes only a shape that would close: once the ring takes in another foundation,
// the click refuses the point instead of closing.
TEST_F(DrawingCloseTest, TheFoundationRescueRefusesARingThatFailsItsCheck) {
	seen.camera.setZoom(kRescueZoom);
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	const glm::vec2 firstCorner{0.0F, 0.0F};
	place({firstCorner, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	hoverFreeform(firstCorner + kPastTheCatch);
	ASSERT_TRUE(drawing->previewVerdict().closeHalo) << "the rescue reaches the pointer: " << drawing->status().message;
	ASSERT_TRUE(construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{2.0F, 2.0F}, {4.0F, 2.0F}, {4.0F, 4.0F}, {2.0F, 4.0F}}), "Wood").ok());
	hoverFreeform(firstCorner + kPastTheCatch);
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	place({firstCorner + kPastTheCatch});
	EXPECT_EQ(drawing->status().pointCount, 4);
	EXPECT_EQ(drawing->world().foundations().size(), 1U);
	EXPECT_EQ(toasts.back().first, "Invalid point") << lastToast();
}

// A point on the edge commits, so a commit the target refuses is never placed as a point in its
// stead: the click refuses it and the chain stays as it was.
TEST_F(DrawingCloseTest, ARefusedCommitIsNeverPlacedAsAPoint) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	hoverFreeform({8.0F, 6.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	auto* blueprint = seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().get(target)->entity);
	ASSERT_NE(blueprint, nullptr);
	blueprint->workDone = 1.0F;
	place({{8.0F, 6.0F}});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding);
	EXPECT_EQ(lastToast(), "Can't modify foundation: materials already delivered");
}

namespace {

	// Cancels go as in the game: the construction system reads the drawing's world, its drops land in
	// `drops`, and its deconstructed callback takes a structure out of the topology as GameScene's does
	// (the entities stay until the test ends, as they stay until the deferred destroy).
	class DrawingCutTest : public DrawingCloseTest {
	  protected:
		struct Drop {
			std::string defName;
			uint32_t	quantity = 0;
			glm::vec2	at{0.0F, 0.0F};
		};

		void SetUp() override {
			DrawingCloseTest::SetUp();
			auto& construction = seen.world.getSystem<ecs::ConstructionSystem>();
			construction.setConstructionWorld(&drawing->world());
			construction.setDropResourceCallback(ecs::countedDrops([this](const std::string& defName, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
				drops.push_back({defName, quantity, ecs::test::metersFromLanding(at)});
			}));
			construction.setStructureDeconstructedCallback([this](ecs::EntityID entity) {
				const auto* structure = seen.world.getComponent<ecs::Structure>(entity);
				if (structure->kind == ecs::StructureKind::Wall) {
					drawing->world().removeSegment(structure->graphId);
				} else if (structure->kind == ecs::StructureKind::Opening) {
					drawing->world().removeOpening(structure->graphId);
				} else if (structure->kind == ecs::StructureKind::FloorRemoval) {
					drawing->completeRemoval(structure->graphId);
				} else if (structure->kind == ecs::StructureKind::Foundation) {
					drawing->world().removeFoundation(structure->graphId);
				}
			});
		}

		// The 8 m blueprint floor, built as the last build tick leaves it: everything delivered, all its work done.
		construction::FoundationId builtSite() {
			const construction::FoundationId target = blueprintFloor();
			ecs::StructureBlueprint&		 site = siteOf(target);
			site.delivered = site.required;
			site.workDone = site.workTotal;
			site.phase = ecs::StructureBlueprint::BuildPhase::Complete;
			EXPECT_TRUE(drawing->world().setState(target, construction::FoundationState::Built));
			return target;
		}

		/// Updates from one look at the sites to the next.
		static constexpr int kPoll = static_cast<int>(ecs::ConstructionSystem::kPassUpdates);

		void runConstruction(int updates) {
			auto& construction = seen.world.getSystem<ecs::ConstructionSystem>();
			for (int update = 0; update < updates; ++update) {
				construction.update(ticks::kSeconds);
			}
		}

		// All it needs, brought to a plan nobody has worked on. Returns how much of it there is.
		uint32_t supply(ecs::EntityID site) {
			auto& blueprint = *seen.world.getComponent<ecs::StructureBlueprint>(site);
			blueprint.delivered = blueprint.required;
			uint32_t brought = 0;
			for (const auto& [defName, quantity] : blueprint.delivered) {
				brought += quantity;
			}
			EXPECT_GT(brought, 0U);
			return brought;
		}
		[[nodiscard]] uint32_t dropped() const {
			uint32_t quantity = 0;
			for (const Drop& drop : drops) {
				quantity += drop.quantity;
			}
			return quantity;
		}

		construction::SegmentId wallBlueprint(construction::FoundationId host, glm::vec2 from, glm::vec2 to) {
			EXPECT_EQ(drawing->devCommitWalls(pointsFromLanding({{from.x, from.y}, {to.x, to.y}}), "Wood", "Standard", host, false).committed, 1);
			return drawing->world().segments().back().id;
		}

		ecs::StructureBlueprint& siteOf(construction::FoundationId foundation) {
			return *seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().get(foundation)->entity);
		}

		[[nodiscard]] uint32_t requiredFor(float areaSquareMeters) const {
			const auto* material = assets::ConstructionRegistry::Get().getMaterial("Wood");
			return static_cast<uint32_t>(
				std::ceil(static_cast<double>(areaSquareMeters) * static_cast<double>(material->costRatePerSquareMeter))
			);
		}

		[[nodiscard]] static const ecs::GoalTask* goalOn(ecs::EntityID entity) {
			return ecs::GoalTaskRegistry::Get().getGoalByDestination(entity);
		}

		// A colonist at `structure` taking it down on the shipped deconstruct chain, as his teardown option starts it.
		// The action system's finish drops the salvage and removes the topology, as the scene's does.
		// Returns the colonist; actions() runs him.
		ecs::EntityID teardownBy(ecs::EntityID structure) {
			seen.world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			auto& registered = seen.world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions());
			ecs::testing::wireChains(seen.world, ecs::testing::shippedEntries(), shippedChains());
			registered.setStructureDeconstructedCallback([this](ecs::EntityID entity) {
				const float refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
				for (const auto& [defName, quantity] : seen.world.getComponent<ecs::StructureBlueprint>(entity)->salvage(refundPercent)) {
					drops.push_back({defName, quantity, world::offset(world::test::origin(), seen.world.getComponent<ecs::Location>(entity)->point)});
				}
				const auto* structure = seen.world.getComponent<ecs::Structure>(entity);
				if (structure->kind == ecs::StructureKind::Wall) {
					drawing->world().removeSegment(structure->graphId);
				} else if (structure->kind == ecs::StructureKind::Opening) {
					drawing->world().removeOpening(structure->graphId);
				}
			});

			const glm::vec2		at = world::offset(world::test::origin(), seen.world.getComponent<ecs::Location>(structure)->point);
			const ecs::EntityID colonist = seen.world.createEntity();
			seen.world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{.name = "Mara"});
			ecs::setPosition(seen.world, colonist, pointFromLanding(at));
			seen.world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
			seen.world.addComponent<ecs::Memory>(colonist, ecs::Memory{});
			seen.world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
			seen.world.addComponent<ecs::Task>(colonist, ecs::Task{});
			seen.world.addComponent<ecs::Action>(colonist, ecs::Action{});
			ecs::ChainTarget destination;
			destination.identity = ecs::EntityKey{structure};
			destination.position = pointFromLanding(at);
			destination.goal = pointFromLanding(at);
			const ecs::GoalTask* goal = goalOn(structure);
			EXPECT_EQ(
				ecs::testing::startChainAt(
					seen.world, ecs::testing::shippedEntries(), colonist, "deconstruct", 0,
					{.destination = destination,
					 .goal = {.goalId = goal != nullptr ? goal->id : 0U},
					 .entryKind = ecs::ChainEntryKind::Work,
					 .work = ecs::testing::shippedEntries().findWork("deconstruct")}
				),
				ecs::ChainRun::Running
			);
			seen.world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Arrived;
			return colonist;
		}
		ecs::ActionSystem& actions() { return seen.world.getSystem<ecs::ActionSystem>(); }

		// The shipped chains, wired once for every test: they outlive each test's world, whose actions read them.
		static ecs::testing::WiredChains& shippedChains() {
			static ecs::testing::WiredChains chains = ecs::testing::WiredChains::of(
				ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
			);
			return chains;
		}

		std::vector<Drop> drops;
	};

} // namespace

// With no update between, so the same in a pause: it is gone as the order returns, another goes in its place, and what was
// brought to it is given back once, however many passes go over what is left of it.
TEST_F(DrawingCutTest, APlanNobodyHasWorkedOnIsGoneAsItIsCanceled) {
	const construction::ConstructionWorld& built = drawing->world();
	construction::FoundationId			   floor = blueprintFloor();
	uint32_t							   brought = supply(built.get(floor)->entity);
	EXPECT_TRUE(drawing->demolishFoundation(floor).given);
	EXPECT_EQ(built.get(floor), nullptr);
	EXPECT_EQ(dropped(), brought);

	floor = blueprintFloor();
	const auto wallOnIt = [&] { return wallBlueprint(floor, {1.0F, 4.0F}, {7.0F, 4.0F}); };
	const auto doorIn = [&](construction::SegmentId wall) {
		const construction::OpeningId door = drawing->devCommitOpening(wall, 0.5F, "Door", "Regular", false);
		EXPECT_NE(door, construction::kInvalidOpening);
		return door;
	};
	construction::SegmentId	wall = wallOnIt();
	construction::OpeningId	door = doorIn(wall);
	brought += supply(built.getOpening(door)->entity);
	EXPECT_TRUE(drawing->demolishOpening(door).given);
	EXPECT_EQ(built.getOpening(door), nullptr);
	EXPECT_NE(built.getSegment(wall), nullptr);
	EXPECT_EQ(dropped(), brought);

	door = doorIn(wall);
	brought += supply(built.getOpening(door)->entity) + supply(built.getSegment(wall)->entity);
	const world_sim::DrawingSystem::DemolitionOrder wallOrder = drawing->demolishWall(wall);
	EXPECT_TRUE(wallOrder.given);
	EXPECT_EQ(wallOrder.openings, 1U);
	EXPECT_TRUE(built.openings().empty());
	EXPECT_TRUE(built.segments().empty());
	EXPECT_EQ(dropped(), brought);

	wall = wallOnIt();
	door = doorIn(wall);
	const construction::SegmentId second = wallBlueprint(floor, {1.0F, 6.0F}, {7.0F, 6.0F});
	for (const ecs::EntityID site :
		 {built.get(floor)->entity, built.getSegment(wall)->entity, built.getSegment(second)->entity, built.getOpening(door)->entity}) {
		brought += supply(site);
	}
	const world_sim::DrawingSystem::DemolitionOrder whole = drawing->demolishBuilding(floor);
	EXPECT_TRUE(whole.given);
	EXPECT_EQ(whole.walls, 2U);
	EXPECT_EQ(whole.openings, 1U);
	EXPECT_TRUE(built.openings().empty());
	EXPECT_TRUE(built.segments().empty());
	EXPECT_TRUE(built.foundations().empty());
	EXPECT_EQ(dropped(), brought);

	runConstruction(2 * kPoll);
	EXPECT_EQ(dropped(), brought);
	blueprintFloor();
}

// Two rooms side by side on foundations of their own, all built: the two become one foundation holding what both cost,
// the two walls along the line one wall holding what both cost, and the tool's target, on the one gone, is the one left.
TEST_F(DrawingCutTest, BuiltFoundationsThatTouchBecomeOneHoldingWhatBothCost) {
	const auto floorAt = [this](float west, float east) {
		const auto floor = construction::test::commitFoundation(
			drawing->world(), construction::test::pointsAtMeters({{west, 0.0F}, {east, 0.0F}, {east, 4.0F}, {west, 4.0F}}), "Wood"
		);
		EXPECT_TRUE(floor.ok());
		drawing->foundations().spawnBlueprintEntity(floor.id);
		ecs::StructureBlueprint& site = siteOf(floor.id);
		site.delivered = site.required;
		site.workDone = site.workTotal;
		site.phase = ecs::StructureBlueprint::BuildPhase::Complete;
		EXPECT_TRUE(drawing->world().setState(floor.id, construction::FoundationState::Built));
		EXPECT_EQ(
			drawing->devCommitWalls(
				pointsFromLanding({{west + 0.102F, 0.102F}, {east - 0.102F, 0.102F}, {east - 0.102F, 3.898F}, {west + 0.102F, 3.898F}, {west + 0.102F, 0.102F}}),
				"Wood", "Standard", floor.id, true
			).committed,
			4
		);
		return floor.id;
	};
	const construction::FoundationId west = floorAt(0.0F, 5.0F);
	const construction::FoundationId east = floorAt(5.0F, 9.0F);
	const auto						 held = [this] {
		  struct Totals {
			  uint32_t required = 0;
			  uint32_t delivered = 0;
			  float	   work = 0.0F;
			  float	   health = 0.0F;
			  int	   structures = 0;
		  } totals;
		  for (auto [entity, blueprint, health] : seen.world.view<ecs::StructureBlueprint, ecs::StructureHealth>()) {
			  for (const auto& [defName, quantity] : blueprint.required) {
				  totals.required += quantity;
			  }
			  for (const auto& [defName, quantity] : blueprint.delivered) {
				  totals.delivered += quantity;
			  }
			  totals.work += blueprint.workDone;
			  totals.health += health.maxHp;
			  ++totals.structures;
		  }
		  return totals;
	};
	const auto before = held();
	ASSERT_EQ(before.structures, 10);
	drawing->activateModifyTool(east);
	drawing->mergeTouchingFloors();

	ASSERT_EQ(drawing->world().foundations().size(), 1U);
	EXPECT_EQ(drawing->world().foundations().front().id, west);
	EXPECT_EQ(drawing->world().segments().size(), 7U);
	const auto after = held();
	EXPECT_EQ(after.structures, 8);
	EXPECT_EQ(after.required, before.required);
	EXPECT_EQ(after.delivered, before.delivered);
	EXPECT_NEAR(after.work, before.work, 1.0F);
	EXPECT_NEAR(after.health, before.health, 0.5F);
	EXPECT_TRUE(drops.empty());
	EXPECT_EQ(drawing->snapshot().modifyTarget, west);
}

namespace {

	// Foundations side by side along x = 5, each piece with its site, merged by the tool as the game does it.
	class DrawingMergeTest : public DrawingCutTest {
	  protected:
		void SetUp() override {
			DrawingCutTest::SetUp();
			if (IsSkipped()) {
				return;
			}
			floors();
		}
		void floors() {
			west = floorAt(0.0F, 5.0F);
			east = floorAt(5.0F, 10.0F);
		}
		construction::FoundationId floorAt(float low, float high) {
			const construction::FoundationId floor = builtFloor({{low, 0.0F}, {high, 0.0F}, {high, 6.0F}, {low, 6.0F}});
			drawing->foundations().spawnBlueprintEntity(floor);
			return floor;
		}
		construction::SegmentId wall(construction::FoundationId host, glm::vec2 from, glm::vec2 to, bool built = true) {
			EXPECT_EQ(drawing->devCommitWalls(pointsFromLanding({from, to}), "Wood", "Standard", host, built).committed, 1);
			return drawing->world().segments().back().id;
		}
		ecs::StructureBlueprint& site(construction::SegmentId wall) {
			return *seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(wall)->entity);
		}
		ecs::StructureHealth& healthOf(construction::SegmentId wall) {
			return *seen.world.getComponent<ecs::StructureHealth>(drawing->world().getSegment(wall)->entity);
		}
		// The walls between the two foundations, wherever the merge put them.
		std::vector<construction::SegmentId> between() const {
			std::vector<construction::SegmentId> walls;
			for (const construction::WallSegment& segment : drawing->world().segments()) {
				const auto alongLine = [&](construction::VertexId end) { return std::abs(ecs::test::metersFromLanding(drawing->world().getVertex(end)->point).x - 5.0F) < 0.2F; };
				if (alongLine(segment.v0) && alongLine(segment.v1)) {
					walls.push_back(segment.id);
				}
			}
			return walls;
		}

		static constexpr glm::vec2 kWestTop{4.898F, 0.102F};
		static constexpr glm::vec2 kWestBottom{4.898F, 5.898F};
		static constexpr glm::vec2 kEastTop{5.102F, 0.102F};
		static constexpr glm::vec2 kEastBottom{5.102F, 5.898F};
		construction::FoundationId west = construction::kInvalidFoundation;
		construction::FoundationId east = construction::kInvalidFoundation;
	};

} // namespace

// Both pieces come down as the whole wall would have, however far that had got, and a damaged wall's are as damaged.
TEST_F(DrawingMergeTest, ThePiecesOfASplitWallKeepItsOrderAndItsDamage) {
	for (const bool ordered : {false, true}) {
		SCOPED_TRACE(ordered ? "ordered down" : "standing");
		restartDrawing();
		seen.world.getSystem<ecs::ConstructionSystem>().setConstructionWorld(&drawing->world());
		floors();
		const construction::SegmentId down = wall(west, kWestTop, kWestBottom);
		const float					  work = site(down).workTotal;
		healthOf(down).hp = healthOf(down).maxHp * 0.25F;
		if (ordered) {
			ASSERT_TRUE(drawing->demolishWall(down).given);
			teardownBy(drawing->world().getSegment(down)->entity);
			for (int tick = 0; tick < 2000 && site(down).workDone > work * 0.5F; ++tick) {
				actions().update(0.1F);
			}
			ASSERT_TRUE(site(down).teardownBegun);
			ASSERT_GT(site(down).workDone, 0.0F);
		}
		const float workLeft = site(down).workDone;
		wall(east, {5.102F, 3.0F}, {9.898F, 3.0F});
		drawing->mergeTouchingFloors();
		const std::vector<construction::SegmentId> pieces = between();
		ASSERT_EQ(pieces.size(), 2U);
		float left = 0.0F;
		for (const construction::SegmentId piece : pieces) {
			EXPECT_EQ(site(piece).demolishing, ordered);
			EXPECT_EQ(site(piece).teardownBegun, ordered);
			EXPECT_NEAR(healthOf(piece).hp, healthOf(piece).maxHp * 0.25F, 0.01F);
			left += site(piece).workDone;
		}
		EXPECT_NEAR(left, workLeft, work * 0.05F);
	}
}

// A wall ordered down beside another: what stays is the other, planned or built, as if the first had come down before the
// foundations joined, and what it was made of is given back. With both ordered down, the one left still is.
TEST_F(DrawingMergeTest, AWallOrderedDownGivesWayToTheOneBesideIt) {
	struct Round {
		const char* name;
		bool		otherBuilt;
		bool		otherOrdered;
	};
	for (const bool firstIsOrdered : {true, false}) {
		for (const Round& round : {Round{"a plan", false, false}, Round{"a standing wall", true, false}, Round{"one ordered down too", true, true}}) {
			SCOPED_TRACE(round.name);
			restartDrawing();
			seen.world.getSystem<ecs::ConstructionSystem>().setConstructionWorld(&drawing->world());
			drops.clear();
			floors();
			const bool					  downIsWest = firstIsOrdered;
			const construction::SegmentId down = downIsWest ? wall(west, kWestTop, kWestBottom) : wall(east, kEastTop, kEastBottom);
			const construction::SegmentId other =
				downIsWest ? wall(east, kEastTop, kEastBottom, round.otherBuilt) : wall(west, kWestTop, kWestBottom, round.otherBuilt);
			ASSERT_TRUE(drawing->demolishWall(down).given);
			if (round.otherOrdered) {
				ASSERT_TRUE(drawing->demolishWall(other).given);
			}
			drawing->mergeTouchingFloors();
			const std::vector<construction::SegmentId> left = between();
			ASSERT_EQ(left.size(), 1U);
			EXPECT_EQ(construction::isBuilt(*drawing->world().getSegment(left.front())), round.otherBuilt);
			EXPECT_EQ(site(left.front()).demolishing, round.otherOrdered);
			EXPECT_EQ(drops.empty(), round.otherBuilt) << "a built twin holds what both were made of";
		}
	}
}

TEST_F(DrawingMergeTest, OfTwoHalfBuiltWallsTheFurtherAlongStays) {
	for (const bool westIsFurther : {true, false}) {
		restartDrawing();
		seen.world.getSystem<ecs::ConstructionSystem>().setConstructionWorld(&drawing->world());
		floors();
		const construction::SegmentId westWall = wall(west, kWestTop, kWestBottom, false);
		const construction::SegmentId eastWall = wall(east, kEastTop, kEastBottom, false);
		for (const construction::SegmentId begun : {westWall, eastWall}) {
			ecs::StructureBlueprint& plan = site(begun);
			plan.delivered = plan.required;
			plan.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
			plan.workDone = plan.workTotal * ((begun == westWall) == westIsFurther ? 0.8F : 0.2F);
		}
		drawing->mergeTouchingFloors();
		const std::vector<construction::SegmentId> left = between();
		ASSERT_EQ(left.size(), 1U);
		EXPECT_NEAR(site(left.front()).progress(), 0.8F, 0.02F);
	}
}

namespace {

	// Houses round one corner, drawn first and built one by one. Where two of them join, short walls are planned between
	// theirs, and the next house to join moves the corner those stand at.
	class DrawingJoiningWallTest : public DrawingCutTest {
	  protected:
		struct House {
			std::vector<cedar::Vec2> corners;
			std::vector<bool>		 walled; // by the edge from each corner to the next
			const char*				 thickness;
		};
		using Goods = std::map<std::string, uint32_t>;

		void SetUp() override {
			DrawingCutTest::SetUp();
			assets::AssetDefinition wood;
			wood.defName = "Wood";
			assets::AssetRegistry::Get().registerTestDefinition(wood);
		}
		void TearDown() override {
			assets::AssetRegistry::Get().clearDefinitions();
			DrawingCutTest::TearDown();
		}

		// Draws every house with its walls flush along the edges, as the validator lets the tools, and brings the floors
		// their materials.
		void draw(const std::vector<House>& houses) {
			restartDrawing();
			seen.world.getSystem<ecs::ConstructionSystem>().setConstructionWorld(&drawing->world());
			drops.clear();
			floors.clear();
			construction::ConstructionWorld& world = drawing->world();
			const auto&						 rules = assets::ConstructionRegistry::Get().constraints();
			for (const House& house : houses) {
				const world::PointRing points = pointsFromLanding({house.corners.begin(), house.corners.end()});
				const world::Frame	   begun = world.frameAt(points.front());
				const geometry::Ring   ring = world.fitted(begun, begun.millimeters(points));
				ASSERT_TRUE(construction::ConstructionValidator(rules, world, begun).validateRing(ring, "Wood").ok());
				const auto floor = world.commitFoundation(begun, ring, "Wood");
				ASSERT_TRUE(floor.ok());
				floors.push_back(floor.id);
				drawing->foundations().spawnBlueprintEntity(floor.id);
				supplied(siteOf(floor.id));

				const world::Frame	 frame = world.structureFrame(world.get(floor.id)->structure);
				const geometry::Ring outline = world.get(floor.id)->ringMillimeters;
				const auto*			 preset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", house.thickness);
				for (std::size_t edge = 0; edge < outline.size(); ++edge) {
					if (!house.walled[edge]) {
						continue;
					}
					const geometry::Vec2i64 from = construction::outerFaceFlushCorner(outline, edge, preset->halfThicknessMm);
					const geometry::Vec2i64 to = construction::outerFaceFlushCorner(outline, (edge + 1) % outline.size(), preset->halfThicknessMm);
					const auto verdict = construction::ConstructionValidator(rules, world, frame).validateWallSegment(from, to, *preset, floor.id);
					ASSERT_TRUE(verdict.ok()) << "house " << floors.size() << ", edge " << edge << ": " << construction::validationReason(verdict.code);
					// In the frame's whole millimetres, as the tools do: by way of a place a corner can come back a millimetre off.
					ASSERT_TRUE(world.commitSegment(frame, from, to, "Wood", house.thickness, floor.id, world.version()).ok());
				}
			}
			ASSERT_TRUE(world.joinsWhole(floors));
			// One point draws no wall, and gives those above their sites.
			drawing->devCommitWalls({ecs::test::kLanding}, "Wood", "Standard", floors.front(), false);
		}

		static void supplied(ecs::StructureBlueprint& site) {
			site.delivered = site.required;
			site.workDone = site.workTotal;
			site.phase = ecs::StructureBlueprint::BuildPhase::Complete;
		}
		void buildFloor(std::size_t house) {
			ASSERT_TRUE(drawing->world().setState(floors[house], construction::FoundationState::Built));
			drawing->mergeTouchingFloors();
		}
		ecs::StructureBlueprint& wallSite(construction::SegmentId wall) {
			return *seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(wall)->entity);
		}
		void buildWall(construction::SegmentId wall) {
			supplied(wallSite(wall));
			ASSERT_TRUE(drawing->world().setSegmentState(wall, construction::FoundationState::Built));
		}
		// The short walls merges put in, with an end within half a metre of `corner`.
		[[nodiscard]] std::vector<construction::SegmentId> joiningWallsAt(glm::vec2 corner) const {
			std::vector<construction::SegmentId> walls;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				const auto isNear = [&](construction::VertexId end) {
					return glm::distance(ecs::test::metersFromLanding(drawing->world().getVertex(end)->point), corner) < 0.5F;
				};
				if (wall.madeByMerge && (isNear(wall.v0) || isNear(wall.v1))) {
					walls.push_back(wall.id);
				}
			}
			return walls;
		}
		[[nodiscard]] Goods dropped() const {
			Goods goods;
			for (const Drop& drop : drops) {
				goods[drop.defName] += drop.quantity;
			}
			return goods;
		}
		// Every unit there is, at a site or on the ground.
		[[nodiscard]] Goods allGoods() {
			Goods goods = dropped();
			for (auto [entity, blueprint] : seen.world.view<ecs::StructureBlueprint>()) {
				for (const auto& [defName, quantity] : blueprint.delivered) {
					goods[defName] += quantity;
				}
			}
			return goods;
		}

		// Draws a rectangle with the Rectangle tool and its walls with the Wall tool, `inset` metres in from its edges.
		void drawByHand(const House& house, float inset) {
			drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
			for (const std::size_t corner : {0U, 2U}) {
				const glm::vec2 at{house.corners[corner].x, house.corners[corner].y};
				const glm::vec2 screen = seen.screenOf(at);
				hover(at);
				drawing->handlePress(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
				click(at);
			}
			floors.push_back(drawing->world().foundations().back().id);
			supplied(siteOf(floors.back()));
			drawing->setActiveThicknessPreset(house.thickness);
			drawing->activateWallTool();
			const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", house.thickness);
			const float in = static_cast<float>(preset->halfThicknessMm) / 1000.0F + inset;
			for (const std::size_t corner : {0U, 1U, 2U, 3U, 0U}) {
				const glm::vec2 at{house.corners[corner].x + (corner % 3 == 0 ? in : -in), house.corners[corner].y + (corner < 2 ? in : -in)};
				hover(at);
				click(at);
			}
			drawing->finishChain();
		}
		// Builds every drawn wall that `which` takes, by its middle.
		void buildWalls(const std::function<bool(glm::vec2)>& which) {
			std::vector<construction::SegmentId> walls;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				const auto place = [&](construction::VertexId end) { return ecs::test::metersFromLanding(drawing->world().getVertex(end)->point); };
				if (!wall.madeByMerge && !construction::isBuilt(wall) && which((place(wall.v0) + place(wall.v1)) * 0.5F)) {
					walls.push_back(wall.id);
				}
			}
			for (const construction::SegmentId wall : walls) {
				ASSERT_NO_FATAL_FAILURE(buildWall(wall));
			}
		}

		// That `wall` is the work and has the hit points of one just drawn as long.
		void expectAsJustDrawn(construction::SegmentId wall) {
			const construction::WallSegment& segment = *drawing->world().getSegment(wall);
			const auto&						 registry = assets::ConstructionRegistry::Get();
			const auto*						 preset = registry.getThicknessPreset(segment.material, segment.thicknessPreset);
			const auto*						 material = registry.getMaterial(segment.material);
			const float area = preset->thicknessMeters * glm::distance(
				ecs::test::metersFromLanding(drawing->world().getVertex(segment.v0)->point), ecs::test::metersFromLanding(drawing->world().getVertex(segment.v1)->point)
			);
			const float work = area * material->workRatePerSquareMeter * preset->workMultiplier;
			const float hitPoints = area * material->hp * preset->hpMultiplier;
			const auto& health = *seen.world.getComponent<ecs::StructureHealth>(segment.entity);
			EXPECT_NEAR(wallSite(wall).workTotal, work, work * 0.02F) << "wall " << wall;
			EXPECT_NEAR(health.maxHp, hitPoints, hitPoints * 0.02F) << "wall " << wall;
			EXPECT_FLOAT_EQ(health.hp, health.maxHp) << "wall " << wall;
		}

		// A house of light walls and two of standard ones round a corner, and a fourth to come, the oldest.
		static std::vector<House> squareHouses() {
			const std::vector<bool> every(4, true);
			return {
				{{{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 5.0F}, {0.0F, 5.0F}}, every, "Standard"},
				{{{-3.0F, -5.0F}, {0.0F, -5.0F}, {0.0F, 0.0F}, {-3.0F, 0.0F}}, every, "Light"},
				{{{-3.0F, 0.0F}, {0.0F, 0.0F}, {0.0F, 5.0F}, {-3.0F, 5.0F}}, every, "Standard"},
				{{{0.0F, -5.0F}, {5.0F, -5.0F}, {5.0F, 0.0F}, {0.0F, 0.0F}}, every, "Standard"},
			};
		}

		std::vector<construction::FoundationId> floors;
	};

} // namespace

// Two short walls at one corner lead to nothing once the last house joins, so none is put in for them: what was brought to
// them lies where they were to stand.
TEST_F(DrawingJoiningWallTest, JoiningWallsThatWouldLeadToNothingAreLeftOut) {
	for (const auto& [first, second] : {std::pair{0U, 0U}, std::pair{1U, 0U}, std::pair{0U, 1U}, std::pair{1U, 1U}}) {
		SCOPED_TRACE(std::to_string(first) + " brought to one, " + std::to_string(second) + " to the other");
		ASSERT_NO_FATAL_FAILURE(draw(squareHouses()));
		for (const std::size_t house : {1U, 3U, 2U}) {
			ASSERT_NO_FATAL_FAILURE(buildFloor(house));
		}
		const std::vector<construction::SegmentId> old = joiningWallsAt({0.0F, 0.0F});
		ASSERT_EQ(old.size(), 2U);
		runConstruction(2 * kPoll + 1);
		for (const construction::SegmentId wall : old) {
			const auto* site = goalOn(drawing->world().getSegment(wall)->entity);
			ASSERT_NE(site, nullptr);
			EXPECT_FALSE(ecs::GoalTaskRegistry::Get().getChildGoals(site->id).empty()) << "colonists are asked to bring it wood";
			ASSERT_EQ(wallSite(wall).required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", 1U}}));
			if (const uint32_t brought = wall == old.front() ? first : second; brought > 0) {
				wallSite(wall).delivered.emplace_back("Wood", brought);
			}
		}
		const Goods before = allGoods();
		ASSERT_NO_FATAL_FAILURE(buildFloor(0));
		ASSERT_EQ(drawing->world().foundations().size(), 1U);
		EXPECT_EQ(allGoods(), before);
		EXPECT_TRUE(joiningWallsAt({0.0F, 0.0F}).empty());
		EXPECT_EQ(dropped(), first + second > 0 ? (Goods{{"Wood", first + second}}) : Goods{});
		for (const Drop& drop : drops) {
			EXPECT_LT(glm::length(drop.at), 0.3F) << "where the old ones were to stand";
		}
	}
}

// The same two built by then: one is put in for them that keeps what they cost, for nothing that stands is taken back.
TEST_F(DrawingJoiningWallTest, JoiningWallsThatStandAreNotTakenBack) {
	ASSERT_NO_FATAL_FAILURE(draw(squareHouses()));
	for (const std::size_t house : {1U, 3U, 2U}) {
		ASSERT_NO_FATAL_FAILURE(buildFloor(house));
	}
	const std::vector<construction::SegmentId> old = joiningWallsAt({0.0F, 0.0F});
	ASSERT_EQ(old.size(), 2U);
	for (const construction::SegmentId wall : old) {
		ASSERT_NO_FATAL_FAILURE(buildWall(wall));
	}
	const Goods before = allGoods();
	ASSERT_NO_FATAL_FAILURE(buildFloor(0));
	ASSERT_EQ(drawing->world().foundations().size(), 1U);
	EXPECT_EQ(allGoods(), before);
	EXPECT_EQ(joiningWallsAt({0.0F, 0.0F}).size(), 1U);
}

// Whatever of the walls stands by then: a joining wall between two that stand is built at once for nothing, so what was
// brought to a plan lies on the ground, and what is in a wall that stood stays in the one that stands.
TEST_F(DrawingJoiningWallTest, AJoiningWallPutInAfreshLosesNoGoodsWhateverIsBuilt) {
	const std::vector<bool>	 every(4, true);
	const std::vector<House> houses{
		{{{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 3.0F}, {0.0F, 3.0F}}, every, "Heavy"},
		{{{-6.0F, -4.0F}, {0.0F, -4.0F}, {0.0F, 0.0F}, {-6.0F, 0.0F}}, every, "Light"},
		{{{-6.0F, 0.0F}, {0.0F, 0.0F}, {0.0F, 3.0F}, {-6.0F, 3.0F}}, every, "Heavy"},
		{{{0.0F, -4.0F}, {5.0F, -4.0F}, {5.0F, 0.0F}, {0.0F, 0.0F}}, every, "Standard"},
	};
	for (const bool joiningBuilt : {false, true}) {
		for (const bool housesBuilt : {false, true}) {
			SCOPED_TRACE(std::string(joiningBuilt ? "joining wall" : "joining plan") + (housesBuilt ? ", walls built" : ", walls planned"));
			ASSERT_NO_FATAL_FAILURE(draw(houses));
			ASSERT_NO_FATAL_FAILURE(buildFloor(2));
			ASSERT_NO_FATAL_FAILURE(buildFloor(1));
			const std::vector<construction::SegmentId> old = joiningWallsAt({0.0F, 0.0F});
			ASSERT_EQ(old.size(), 1U);
			wallSite(old.front()).delivered = wallSite(old.front()).required;
			if (joiningBuilt) {
				ASSERT_NO_FATAL_FAILURE(buildWall(old.front()));
			} else {
				wallSite(old.front()).workDone = wallSite(old.front()).workTotal * 0.5F;
			}
			if (housesBuilt) {
				std::vector<construction::SegmentId> walls;
				for (const construction::WallSegment& wall : drawing->world().segments()) {
					if (!wall.madeByMerge) {
						walls.push_back(wall.id);
					}
				}
				for (const construction::SegmentId wall : walls) {
					ASSERT_NO_FATAL_FAILURE(buildWall(wall));
				}
			}
			const Goods before = allGoods();
			ASSERT_NO_FATAL_FAILURE(buildFloor(0));
			EXPECT_EQ(allGoods(), before);

			const std::vector<construction::SegmentId> afresh = joiningWallsAt({0.0F, 0.0F});
			ASSERT_FALSE(afresh.empty());
			uint32_t held = 0;
			float	 work = 0.0F;
			for (const construction::SegmentId wall : afresh) {
				EXPECT_NE(wall, old.front());
				EXPECT_EQ(construction::isBuilt(*drawing->world().getSegment(wall)), housesBuilt);
				const ecs::StructureBlueprint& site = wallSite(wall);
				EXPECT_LE(site.workDone, site.workTotal);
				expectAsJustDrawn(wall);
				work += site.workDone;
				for (const auto& [defName, quantity] : site.delivered) {
					held += quantity;
				}
			}
			EXPECT_GT(work, 0.0F);
			const bool onGround = housesBuilt && !joiningBuilt;
			EXPECT_EQ(held, onGround ? 0U : 1U);
			EXPECT_EQ(dropped(), onGround ? (Goods{{"Wood", 1U}}) : Goods{});

			// Another merge at the corner adds nothing to them.
			ASSERT_NO_FATAL_FAILURE(buildFloor(3));
			ASSERT_EQ(drawing->world().foundations().size(), 1U);
			EXPECT_EQ(allGoods(), before);
			const std::vector<construction::SegmentId> last = joiningWallsAt({0.0F, 0.0F});
			ASSERT_FALSE(last.empty());
			for (const construction::SegmentId wall : last) {
				expectAsJustDrawn(wall);
			}
		}
	}
}

// Four houses round a corner, drawn with the tools, the west ones with their walls built and the east ones planned. No joining
// wall stands that leads only to a plan, or it would stick out into the room. Once every wall is built, all of them stand.
TEST_F(DrawingJoiningWallTest, AJoiningWallThatLeadsToAPlanWaitsForIt) {
	const std::vector<House> houses{
		{{{-6.0F, 0.0F}, {0.0F, 0.0F}, {0.0F, 3.0F}, {-6.0F, 3.0F}}, {}, "Heavy"},
		{{{-6.0F, -4.0F}, {0.0F, -4.0F}, {0.0F, 0.0F}, {-6.0F, 0.0F}}, {}, "Light"},
		{{{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 3.0F}, {0.0F, 3.0F}}, {}, "Heavy"},
		{{{0.0F, -4.0F}, {5.0F, -4.0F}, {5.0F, 0.0F}, {0.0F, 0.0F}}, {}, "Standard"},
	};
	const std::vector<std::size_t> oldestEast{2U, 1U, 0U, 3U};
	for (const float inset : {0.0F, 0.5F}) {
		for (const std::size_t drawnFirst : {0U, 2U, 4U}) {
			SCOPED_TRACE("walls " + std::to_string(inset) + " m in, " + (drawnFirst == 0U ? "an east house the oldest" : std::to_string(drawnFirst) + " houses drawn before any is built"));
			const auto buildWest = [&](std::size_t south, std::size_t north) {
				ASSERT_NO_FATAL_FAILURE(buildFloor(south));
				ASSERT_NO_FATAL_FAILURE(buildFloor(north));
				ASSERT_NO_FATAL_FAILURE(buildWalls([](glm::vec2 middle) { return middle.x < 0.0F; }));
			};
			restartDrawing();
			world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.roundLengths = true};
			seen.world.getSystem<ecs::ConstructionSystem>().setConstructionWorld(&drawing->world());
			floors.clear();
			if (drawnFirst == 0U) {
				// All four drawn, one of the east ones first.
				for (const std::size_t house : oldestEast) {
					ASSERT_NO_FATAL_FAILURE(drawByHand(houses[house], inset));
				}
				ASSERT_NO_FATAL_FAILURE(buildWest(2, 1));
				ASSERT_NO_FATAL_FAILURE(buildFloor(0));
			} else {
				for (std::size_t house = 0; house < houses.size(); ++house) {
					if (house == drawnFirst) {
						ASSERT_NO_FATAL_FAILURE(buildWest(0, 1));
					}
					ASSERT_NO_FATAL_FAILURE(drawByHand(houses[house], inset));
				}
				if (drawnFirst == houses.size()) {
					ASSERT_NO_FATAL_FAILURE(buildWest(0, 1));
				}
				ASSERT_NO_FATAL_FAILURE(buildFloor(2));
			}
			ASSERT_NO_FATAL_FAILURE(buildFloor(3));
			ASSERT_EQ(drawing->world().foundations().size(), 1U) << lastToast();

			const auto joined = std::ranges::count_if(drawing->world().segments(), [](const construction::WallSegment& wall) {
				return wall.madeByMerge && construction::isBuilt(wall);
			});
			EXPECT_EQ(joined, inset > 0.0F ? 0 : 2) << "the west houses' walls are joined at both ends";

			ASSERT_NO_FATAL_FAILURE(buildWalls([](glm::vec2) { return true; }));
			drawing->mergeTouchingFloors();
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				EXPECT_TRUE(construction::isBuilt(wall)) << "wall " << wall.id;
			}
		}
	}
}

// Three houses, where one joining wall ends on another put in by the same merge: its pieces cost nobody anything either.
TEST_F(DrawingJoiningWallTest, AJoiningWallSplitInItsOwnMergeMakesNoWood) {
	ASSERT_NO_FATAL_FAILURE(draw({
		{{{0.0F, 0.0F}, {5.0F, 0.0F}, {5.0F, 4.0F}, {0.0F, 4.0F}}, {true, true, true, true}, "Standard"},
		{{{-7.0F, -5.0F}, {0.0F, -5.0F}, {0.0F, 0.0F}, {-7.0F, 0.0F}}, {true, true, true, true}, "Heavy"},
		{{{0.0F, -5.0F}, {5.0F, -5.0F}, {5.0F, 0.0F}, {0.0F, 0.0F}}, {true, true, true, false}, "Heavy"},
	}));
	ASSERT_NO_FATAL_FAILURE(buildFloor(0));
	ASSERT_NO_FATAL_FAILURE(buildFloor(1));
	ASSERT_NO_FATAL_FAILURE(buildWalls([](glm::vec2 middle) { return (middle.y > 0.5F) || (middle.x < -0.5F && middle.y > -4.5F); }));
	const Goods before = allGoods();
	ASSERT_NO_FATAL_FAILURE(buildFloor(2));
	ASSERT_EQ(drawing->world().foundations().size(), 1U);
	EXPECT_EQ(allGoods(), before);
	const std::vector<construction::SegmentId> joining = joiningWallsAt({0.0F, 0.0F});
	ASSERT_EQ(joining.size(), 3U) << "one of them split by the other's end";
}

// A wall a player ordered that the merge splits for a joining wall's end costs what it did, and keeps what was brought to it.
TEST_F(DrawingJoiningWallTest, AWallSplitForAJoiningWallCostsAsMuchAsBefore) {
	ASSERT_NO_FATAL_FAILURE(draw({
		{{{0.0864F, -5.8191F}, {4.072F, -6.0072F}, {3.8752F, -0.1269F}, {-0.0132F, -0.0012F}}, {true, true, false, true}, "Standard"},
		{{{-4.8434F, 0.0756F}, {-0.0132F, -0.0012F}, {-0.0798F, 7.1257F}, {-4.9796F, 6.7729F}}, {false, true, true, false}, "Light"},
		{{{-5.2493F, -6.0663F}, {0.0864F, -5.8191F}, {-0.0132F, -0.0012F}, {-4.8434F, 0.0756F}}, {true, true, true, false}, "Standard"},
	}));
	ASSERT_NO_FATAL_FAILURE(buildFloor(1));
	ASSERT_NO_FATAL_FAILURE(buildWalls([](glm::vec2 middle) { return middle.x > -0.5F && middle.y > 0.5F; }));
	ASSERT_NO_FATAL_FAILURE(buildFloor(2));
	ASSERT_NO_FATAL_FAILURE(buildWalls([](glm::vec2 middle) { return middle.y > 6.0F || (middle.y < -5.0F && middle.x < 0.0F); }));
	// The planned walls drawn along the line between the two west houses.
	const auto between = [this] {
		std::vector<construction::SegmentId> walls;
		for (const construction::WallSegment& wall : drawing->world().segments()) {
			const float from = ecs::test::metersFromLanding(drawing->world().getVertex(wall.v0)->point).y;
			const float to = ecs::test::metersFromLanding(drawing->world().getVertex(wall.v1)->point).y;
			if (!wall.madeByMerge && !construction::isBuilt(wall) && std::abs(from) < 0.2F && std::abs(to) < 0.2F) {
				walls.push_back(wall.id);
			}
		}
		return walls;
	};
	ASSERT_EQ(between().size(), 1U);
	wallSite(between().front()).delivered = wallSite(between().front()).required;
	const uint32_t cost = wallSite(between().front()).required.front().second;
	const Goods	   before = allGoods();
	ASSERT_NO_FATAL_FAILURE(buildFloor(0));
	ASSERT_EQ(drawing->world().foundations().size(), 1U);
	EXPECT_EQ(allGoods(), before);
	EXPECT_TRUE(dropped().empty());
	const std::vector<construction::SegmentId> pieces = between();
	ASSERT_EQ(pieces.size(), 2U);
	uint32_t required = 0;
	uint32_t delivered = 0;
	for (const construction::SegmentId piece : pieces) {
		for (const auto& [defName, quantity] : wallSite(piece).required) {
			required += quantity;
		}
		for (const auto& [defName, quantity] : wallSite(piece).delivered) {
			delivered += quantity;
		}
	}
	EXPECT_EQ(required, cost);
	EXPECT_EQ(delivered, cost);
}

// Four houses whose sides lean: the walls at their corner meet closely enough once the last joins that none is put in for
// the one that goes. A plan leaves all that was brought to it, and one that stood what tearing it down would.
TEST_F(DrawingJoiningWallTest, AJoiningWallThatNoneReplacesLeavesItsGoodsWhereItWas) {
	for (const bool built : {false, true}) {
		SCOPED_TRACE(built ? "built" : "planned");
		draw({
			{{{0.220F, 0.193F}, {6.914F, -0.097F}, {7.090F, 6.246F}, {-0.252F, 6.010F}}, {true, true, true, true}, "Light"},
			{{{-6.153F, 0.016F}, {0.220F, 0.193F}, {-0.252F, 6.010F}, {-6.053F, 5.804F}}, {false, false, false, true}, "Heavy"},
			{{{-0.024F, -6.194F}, {7.028F, -6.015F}, {6.914F, -0.097F}, {0.220F, 0.193F}}, {true, true, true, true}, "Light"},
			{{{-6.040F, -6.285F}, {-0.024F, -6.194F}, {0.220F, 0.193F}, {-6.153F, 0.016F}}, {true, true, true, true}, "Heavy"},
		});
		if (HasFatalFailure()) {
			return;
		}
		for (const std::size_t house : {0U, 3U, 1U}) {
			ASSERT_NO_FATAL_FAILURE(buildFloor(house));
		}
		const std::vector<construction::SegmentId> old = joiningWallsAt({0.22F, 0.19F});
		ASSERT_EQ(old.size(), 2U);
		for (const construction::SegmentId wall : old) {
			wallSite(wall).required = {{"Wood", 4U}};
			wallSite(wall).delivered = wallSite(wall).required;
			if (built) {
				ASSERT_NO_FATAL_FAILURE(buildWall(wall));
			}
		}
		const Goods before = allGoods();
		ASSERT_NO_FATAL_FAILURE(buildFloor(2));
		ASSERT_EQ(drawing->world().foundations().size(), 1U);
		EXPECT_EQ(std::ranges::count_if(old, [this](construction::SegmentId wall) { return drawing->world().getSegment(wall) == nullptr; }), 1);
		const auto returned = static_cast<uint32_t>(4.0F * assets::ConstructionRegistry::Get().constraints().refundPercent / 100.0F);
		EXPECT_EQ(dropped(), (Goods{{"Wood", built ? returned : 4U}}));
		EXPECT_EQ(allGoods().at("Wood"), before.at("Wood") - (built ? 4U - returned : 0U));
		for (const Drop& drop : drops) {
			EXPECT_LT(glm::distance(drop.at, {0.22F, 0.19F}), 0.6F);
		}
	}
}

// The 8 m blueprint floor with every material delivered and half its work done, two wall blueprints
// the notch x 4..8, y 0..4 leaves outside (one in it, one whose band straddles its top edge, with a
// door) and one wholly inside the rest. Before the click the strip lists what the cut takes; the click
// cancels those walls and the door in the same frame, keeps what the 48 m2 floor needs and drops the
// rest on the ground the cut freed, and keeps the work done on what remains.
TEST_F(DrawingCutTest, ACutOnASuppliedBlueprintCancelsTheWallsItTakesAndKeepsWhatTheRestNeeds) {
	const construction::FoundationId target = blueprintFloor();
	const construction::SegmentId	 inCut = wallBlueprint(target, {5.0F, 1.0F}, {7.0F, 1.0F});
	const construction::SegmentId	 straddling = wallBlueprint(target, {5.0F, 4.05F}, {7.5F, 4.05F});
	const construction::SegmentId	 kept = wallBlueprint(target, {1.0F, 6.0F}, {4.0F, 6.0F});
	ASSERT_NE(drawing->devCommitOpening(straddling, 0.5F, "Door", "Regular", false), construction::kInvalidOpening);

	ecs::StructureBlueprint& site = siteOf(target);
	ASSERT_EQ(site.required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(64.0F)}}));
	site.delivered = site.required;
	site.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
	const float workTotalBefore = site.workTotal;
	site.workDone = workTotalBefore / 2.0F;

	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{4.0F, 0.0F}, {4.0F, 4.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	hover({8.0F, 4.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	EXPECT_EQ(drawing->status().modifyTakes, "Cancels 2 wall blueprints, 1 door");
	const world_sim::StatusHint hint = world_sim::statusHint(drawing->status());
	EXPECT_EQ(hint.text, "Cancels 2 wall blueprints, 1 door");
	EXPECT_EQ(hint.tone, world_sim::StatusHintTone::Warn);
	EXPECT_EQ(drawing->world().segments().size(), 3U) << "nothing goes before the click";

	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, kFloorAreaRounding);
	EXPECT_EQ(drawing->world().getSegment(inCut), nullptr);
	EXPECT_EQ(drawing->world().getSegment(straddling), nullptr);
	EXPECT_NE(drawing->world().getSegment(kept), nullptr);
	EXPECT_TRUE(drawing->world().openings().empty());
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));

	EXPECT_EQ(site.required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(48.0F)}}));
	EXPECT_EQ(site.delivered, site.required) << "it keeps what the smaller floor needs";
	ASSERT_EQ(drops.size(), 1U) << "the walls and the door held nothing";
	EXPECT_EQ(drops.front().defName, "Wood");
	EXPECT_EQ(drops.front().quantity, requiredFor(64.0F) - requiredFor(48.0F));
	EXPECT_GT(drops.front().at.x, 4.0F);
	EXPECT_LT(drops.front().at.y, 4.0F) << "on the ground the cut freed";
	EXPECT_NEAR(site.workTotal, workTotalBefore * 0.75F, 1e-3F);
	EXPECT_NEAR(site.workDone, workTotalBefore * 0.5F * 0.75F, 1e-3F) << "the work on the removed quarter is lost";
	EXPECT_EQ(site.phase, ecs::StructureBlueprint::BuildPhase::UnderConstruction) << "the construction tick re-decides it";

	// A cut that takes no wall lists nothing and keeps the invariant too.
	place({{2.0F, 0.0F}, {2.0F, 2.0F}});
	hover({0.0F, 2.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	EXPECT_TRUE(drawing->status().modifyTakes.empty());
	EXPECT_EQ(world_sim::statusHint(drawing->status()).text, "Click the edge to finish");
	click({0.0F, 2.0F});
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 44.0F, kFloorAreaRounding) << lastToast();
	EXPECT_NE(drawing->world().getSegment(kept), nullptr);
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
}

// A cut on a built floor, the mirror of building it. Before the click the strip lists what it takes. The click places a
// pending removal and leaves the outline whole: the built walls over the part, the stretch of one on the kept floor too,
// are marked for demolition, and the wall blueprint there is cancelled at once. The order holds the part's share of the
// floor's materials and work, its work opening once no wall reaches over the part. When the floor work is done the outline
// is what the cut left, the floor keeps exactly the smaller floor's manifest, and the part's share and the rest each
// refund once.
TEST_F(DrawingCutTest, ABuiltCutPlacesARemovalThatTakesItsWallsDownThenTheFloor) {
	const construction::FoundationId target = builtSite();
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{5.0F, 1.0F}, {7.0F, 1.0F}}), "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId inCut = drawing->world().segments().back().id;
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{5.0F, 4.05F}, {7.5F, 4.05F}}), "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId straddling = drawing->world().segments().back().id;
	const construction::OpeningId door = drawing->devCommitOpening(straddling, 0.5F, "Door", "Regular", true);
	ASSERT_NE(door, construction::kInvalidOpening);
	const construction::SegmentId plan = wallBlueprint(target, {5.0F, 2.5F}, {7.0F, 2.5F});
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{1.0F, 6.0F}, {4.0F, 6.0F}}), "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId kept = drawing->world().segments().back().id;

	// Read afresh each time: spawning the order moves the component pools.
	const auto site = [&]() -> const ecs::StructureBlueprint& {
		return siteOf(target);
	};
	const float workBefore = site().workTotal;
	const float hitPointsBefore = seen.world.getComponent<ecs::StructureHealth>(drawing->world().get(target)->entity)->maxHp;

	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{4.0F, 0.0F}, {4.0F, 4.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	hover({8.0F, 4.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	EXPECT_EQ(drawing->status().modifyTakes, "Demolishes 2 wall segments, 1 door; cancels 1 wall blueprint");

	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Removal placed: the part goes once its walls are down");
	EXPECT_FALSE(drawing->activeTool().has_value()) << "nothing more can change the foundation until the removal is done";
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding) << "the outline is whole until the floor goes";
	const construction::RemovalId removal = drawing->world().pendingRemovalOf(target);
	ASSERT_NE(removal, construction::kInvalidRemoval);
	const ecs::EntityID order = drawing->world().getRemoval(removal)->entity;
	ASSERT_NE(order, ecs::kInvalidEntity);
	const auto* orderKind = seen.world.getComponent<ecs::Structure>(order);
	ASSERT_NE(orderKind, nullptr);
	EXPECT_EQ(orderKind->kind, ecs::StructureKind::FloorRemoval);
	EXPECT_EQ(orderKind->graphId, removal);
	EXPECT_TRUE(
		ecs::FootprintBounds(drawing->world().getRemoval(removal)->piece).contains(seen.world.getComponent<ecs::Location>(order)->point)
	);
	const ecs::StructureBlueprint orderSite = *seen.world.getComponent<ecs::StructureBlueprint>(order);
	const uint32_t				  share = requiredFor(64.0F) - requiredFor(48.0F);
	EXPECT_EQ(orderSite.required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", share}}));
	EXPECT_EQ(orderSite.delivered, orderSite.required);
	EXPECT_NEAR(orderSite.workTotal, workBefore * 0.25F, 1e-3F);
	EXPECT_EQ(orderSite.workDone, orderSite.workTotal);
	EXPECT_TRUE(orderSite.demolishing);
	EXPECT_EQ(orderSite.phase, ecs::StructureBlueprint::BuildPhase::Complete);

	const auto demolishing = [&](construction::SegmentId wall) {
		return seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(wall)->entity)->demolishing;
	};
	ASSERT_NE(drawing->world().getSegment(inCut), nullptr) << "a built wall comes down as work, not at the click";
	EXPECT_TRUE(demolishing(inCut));
	EXPECT_TRUE(demolishing(straddling)) << "the whole segment";
	EXPECT_FALSE(demolishing(kept));
	EXPECT_EQ(drawing->world().getSegment(plan), nullptr) << "the wall blueprint is cancelled at once";
	EXPECT_TRUE(drops.empty()) << "it held nothing";
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
	EXPECT_EQ(site().required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(64.0F)}}))
		<< "untouched until the floor goes";

	runConstruction(kPoll);
	const auto* goal = ecs::GoalTaskRegistry::Get().getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, ecs::GoalType::Deconstruct);
	EXPECT_EQ(goal->status, ecs::GoalStatus::Blocked) << "the walls go first";
	EXPECT_TRUE(seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getOpening(door)->entity)->demolishing)
		<< "the door on a wall coming down follows it";

	// The door and the walls taken down, as their demolition work leaves them.
	ASSERT_TRUE(drawing->world().removeSegment(straddling));
	ASSERT_TRUE(drawing->world().removeSegment(inCut));
	runConstruction(kPoll);
	goal = ecs::GoalTaskRegistry::Get().getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->status, ecs::GoalStatus::Available) << "the wall on the kept floor does not hold it";

	const float refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
	const auto	wholeSalvage = site().salvage(refundPercent);
	const auto	partSalvage = drawing->completeRemoval(removal);
	ASSERT_TRUE(partSalvage.has_value());
	EXPECT_FALSE(drawing->completeRemoval(removal).has_value()) << "it completes once; the scene drops and destroys only then";
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, kFloorAreaRounding);
	EXPECT_EQ(drawing->world().pendingRemovalOf(target), construction::kInvalidRemoval);
	EXPECT_EQ(site().required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(48.0F)}}));
	EXPECT_EQ(site().delivered, site().required) << "the floor keeps exactly its own share";
	EXPECT_NEAR(site().workTotal, workBefore * 0.75F, 1e-3F);
	EXPECT_EQ(site().workDone, site().workTotal);
	EXPECT_NEAR(seen.world.getComponent<ecs::StructureHealth>(drawing->world().get(target)->entity)->maxHp, hitPointsBefore * 0.75F, 1e-2F);
	EXPECT_TRUE(
		ecs::FootprintBounds(drawing->world().get(target)->ring)
			.contains(seen.world.getComponent<ecs::Location>(drawing->world().get(target)->entity)->point)
	);
	EXPECT_NE(drawing->world().getSegment(kept), nullptr);
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));

	const auto floorSalvage = site().salvage(refundPercent);
	ASSERT_EQ(partSalvage->size(), 1U);
	ASSERT_EQ(floorSalvage.size(), 1U);
	ASSERT_EQ(wholeSalvage.size(), 1U);
	EXPECT_EQ(floorSalvage.front().second, static_cast<uint32_t>(static_cast<float>(requiredFor(48.0F)) * refundPercent / 100.0F));
	EXPECT_EQ(partSalvage->front().second + floorSalvage.front().second, wholeSalvage.front().second)
		<< "the part's refund and the rest's sum to the whole floor's, no unit lost to rounding";
}

// The dev verb's chain is read in a frame at its own first point, never in the tool's, which follows the pointer: with
// the pointer moved out of chunk (0,0) first, the cut takes the same part it takes with the pointer at the landing.
TEST_F(DrawingCutTest, ADevCutReadsItsChainWhereverThePointerIs) {
	const construction::FoundationId target = builtSite();
	hover({-20.0F, 4.0F});
	hover({-30.0F, -6.0F});
	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	ASSERT_NE(outcome.removal, construction::kInvalidRemoval);
	EXPECT_NEAR(drawing->world().removalAreaSquareMeters(outcome.removal), 16.0F, kFloorAreaRounding);
}

// A floor removal never completes while a wall stands over its part, however it got there: nothing is refunded, the floor
// keeps its outline and manifest, and the order waits again with its work to do. With the wall gone it completes.
TEST_F(DrawingCutTest, ARemovalDoesNotCompleteUnderAWall) {
	const construction::FoundationId target = builtSite();
	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	auto* order = seen.world.getComponent<ecs::StructureBlueprint>(outcome.entity);
	order->workDone = 0.0F;
	// A wall over the part, committed past the tools as only a dev verb could.
	const auto wall =
		drawing->world().commitSegment(construction::test::landingFrame(), geometry::quantize({5.0F, 1.0F}), geometry::quantize({7.0F, 1.0F}), "Wood", "Standard", target, 0);
	ASSERT_TRUE(wall.ok());
	EXPECT_FALSE(drawing->completeRemoval(outcome.removal).has_value());
	EXPECT_NE(drawing->world().getRemoval(outcome.removal), nullptr);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding);
	order = seen.world.getComponent<ecs::StructureBlueprint>(outcome.entity);
	EXPECT_EQ(order->workDone, order->workTotal) << "back to waiting, its work to do again";
	EXPECT_EQ(siteOf(target).required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(64.0F)}}));
	ASSERT_TRUE(drawing->world().removeSegment(wall.id));
	EXPECT_TRUE(drawing->completeRemoval(outcome.removal).has_value());
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, kFloorAreaRounding);
}

// Demolish lands in the tick the order's work could finish: the cancel empties the order, so a colonist mid-action has
// nothing to finish, its salvage reads empty, and completing it fails; the floor's own teardown refunds the whole once.
TEST_F(DrawingCutTest, ACancelledOrderHasNothingLeftToFinishOrSalvage) {
	const construction::FoundationId target = builtSite();
	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	const ecs::EntityID colonist = teardownBy(outcome.entity);
	actions().update(0.1F);
	auto* order = seen.world.getComponent<ecs::StructureBlueprint>(outcome.entity);
	ASSERT_TRUE(order->teardownBegun);
	ASSERT_LT(order->workDone, order->workTotal);

	EXPECT_EQ(drawing->cancelRemoval(target), outcome.entity);
	actions().update(0.1F);
	EXPECT_FALSE(seen.world.getComponent<ecs::Action>(colonist)->isActive());
	order = seen.world.getComponent<ecs::StructureBlueprint>(outcome.entity);
	const float refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
	EXPECT_TRUE(order->salvage(refundPercent).empty());
	EXPECT_FALSE(ecs::ActionSystem::workMayStart(ecs::WorkRow{.down = true}, *order)) << "a worker's next tick ends";
	EXPECT_FALSE(drawing->completeRemoval(outcome.removal).has_value()) << "nothing to complete, nothing to drop or destroy twice";
	const auto floorSalvage = siteOf(target).salvage(refundPercent);
	ASSERT_EQ(floorSalvage.size(), 1U);
	EXPECT_EQ(floorSalvage.front().second, static_cast<uint32_t>(static_cast<float>(requiredFor(64.0F)) * refundPercent / 100.0F))
		<< "the whole floor, once, with the foundation's teardown";
}

// A target with no blueprint entity to share its manifest with: the cut is refused before any wall is taken, and no
// record is left behind. A refused commit says why.
TEST_F(DrawingCutTest, ARemovalWithNoSiteToWorkIsRefusedBeforeItsWallsGo) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	const auto						 wall =
		drawing->world().commitSegment(construction::test::landingFrame(), geometry::quantize({5.0F, 1.0F}), geometry::quantize({7.0F, 1.0F}), "Wood", "Standard", target, 0);
	ASSERT_TRUE(wall.ok());
	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	EXPECT_FALSE(outcome.ok);
	EXPECT_EQ(outcome.reason, "the foundation has no site to work");
	EXPECT_TRUE(drawing->world().removals().empty());
	EXPECT_NE(drawing->world().getSegment(wall.id), nullptr);
}

// A cut hovered as valid, then the foundation takes another change before the click: the click commits nothing, and says
// why in the validator's words.
TEST_F(DrawingCutTest, ACutHoveredBeforeAnotherChangeWentPendingPlacesNothing) {
	const construction::FoundationId target = builtSite();
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{4.0F, 0.0F}, {4.0F, 4.0F}});
	hover({8.0F, 4.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	ASSERT_TRUE(construction::test::commitExtension(drawing->world(), target, construction::test::points({{8000, 2000}, {12000, 2000}, {12000, 6000}, {8000, 6000}})).ok());
	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Can't modify foundation: finish the pending extension first");
	EXPECT_TRUE(drawing->world().removals().empty());
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding);
}

// A floor round a courtyard is modified on the courtyard's edge as on its own, as a plan and once built, and its site
// is never in the courtyard.
TEST_F(DrawingCutTest, ModifyWorksOnACourtyardsEdge) {
	const world::Frame&				 frame = construction::test::landingFrame();
	const construction::FoundationId target = construction::test::placeFloor(drawing->world(), frame, construction::test::courtyardFloor());
	drawing->foundations().spawnBlueprintEntity(target);
	const auto siteOnFloor = [&](construction::FoundationId floor) {
		const construction::Foundation& record = *drawing->world().get(floor);
		return drawing->world().foundationAt(seen.world.getComponent<ecs::Location>(record.entity)->point) == floor;
	};
	EXPECT_TRUE(siteOnFloor(target));
	EXPECT_EQ(siteOf(target).required.front().second, requiredFor(144.0F));

	drawing->activateModifyTool(target);
	hoverFreeform({4.05F, 5.0F});
	EXPECT_EQ(drawing->snapshot().snap->kind, construction::SnapKind::Edge);
	EXPECT_NEAR(landingMeters(drawing->snapshot(), drawing->snapshot().snap->point).x, 4.0F, ecs::test::kPlaceRoundingMeters);
	place({{4.0F, 5.0F}, {5.5F, 5.0F}, {5.5F, 8.0F}});
	hoverFreeform({4.0F, 8.0F});
	EXPECT_TRUE(drawing->previewVerdict().trialOutlineValid) << drawing->previewVerdict().refusalReason;
	place({{4.0F, 8.0F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area added");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 148.5F, kFloorAreaRounding);
	EXPECT_EQ(siteOf(target).required.front().second, requiredFor(148.5F));
	EXPECT_TRUE(siteOnFloor(target));

	siteOf(target).delivered = siteOf(target).required;
	siteOf(target).workDone = siteOf(target).workTotal;
	siteOf(target).phase = ecs::StructureBlueprint::BuildPhase::Complete;
	ASSERT_TRUE(drawing->world().setState(target, construction::FoundationState::Built));

	const auto across = drawing->foundations().applyModify(target, pointsFromLanding({{0.0F, 3.0F}, {4.0F, 4.5F}}), true);
	EXPECT_FALSE(across.ok);
	EXPECT_EQ(across.reason, "must end on the edge it started on");
	const auto inside =
		drawing->foundations().applyModify(target, pointsFromLanding({{1.0F, 1.0F}, {3.0F, 1.0F}, {3.0F, 3.0F}, {1.0F, 3.0F}}), true);
	EXPECT_FALSE(inside.ok);
	EXPECT_EQ(inside.reason, "start on the foundation's edge");

	// From the outer edge into the courtyard and back: the click on the courtyard's edge is one more point.
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{6.2F, 0.0F}, {6.2F, 4.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	place({{6.2F, 5.0F}, {8.0F, 5.0F}, {8.0F, 0.0F}});
	EXPECT_EQ(lastToast(), "Removal placed: the part goes once its walls are down");
	ASSERT_EQ(drawing->world().removals().size(), 1U);
	EXPECT_NEAR(drawing->world().removalAreaSquareMeters(drawing->world().removals().front().id), 7.2F, kFloorAreaRounding);
	ASSERT_TRUE(drawing->completeRemoval(drawing->world().removals().front().id).has_value());
	EXPECT_TRUE(drawing->world().get(target)->holes.empty()) << "open to the outside";
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 141.3F, kFloorAreaRounding);
	EXPECT_TRUE(siteOnFloor(target));
}

// Taken off with the floor round it, a courtyard is no place for the order's site.
TEST_F(DrawingCutTest, AnOrderTakingInACourtyardStandsOnItsFloor) {
	const construction::FoundationId target =
		construction::test::placeFloor(drawing->world(), construction::test::landingFrame(), construction::test::courtyardFloor());
	drawing->foundations().spawnBlueprintEntity(target);
	ASSERT_TRUE(drawing->world().setState(target, construction::FoundationState::Built));
	const auto outcome =
		drawing->foundations().applyModify(target, pointsFromLanding({{3.0F, 0.0F}, {3.0F, 11.0F}, {9.0F, 11.0F}, {9.0F, 0.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	const world::WorldPoint site = seen.world.getComponent<ecs::Location>(outcome.entity)->point;
	EXPECT_EQ(drawing->world().foundationAt(site), target);
	EXPECT_TRUE(drawing->completeRemoval(outcome.removal).has_value());
	EXPECT_NE(drawing->world().foundationAt(site), target) << "it stood on the part taken";
}

// Edge fill beside a courtyard walls the courtyard's edge, on the floor.
TEST_F(DrawingCutTest, EdgeFillWallsACourtyardsEdges) {
	const world::Frame&				 frame = construction::test::landingFrame();
	const construction::FoundationId target =
		construction::test::placeFloor(drawing->world(), frame, construction::test::courtyardFloor(), construction::FoundationState::Built);
	drawing->activateWallTool();
	for (const glm::vec2 beside : {glm::vec2{3.9F, 7.0F}, glm::vec2{6.0F, 10.1F}, glm::vec2{8.1F, 7.0F}, glm::vec2{6.0F, 3.9F}}) {
		clickHolding(beside, true);
		EXPECT_EQ(lastToast(), "Wall placed: edge fill (Wood)");
	}
	EXPECT_EQ(drawing->world().segments().size(), 4U);
	EXPECT_EQ(drawing->world().vertices().size(), 4U) << "joined at the courtyard's corners";
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
	for (const construction::Vertex& vertex : drawing->world().vertices()) {
		EXPECT_EQ(drawing->world().foundationAt(vertex.point), target);
	}
}

// Rectangle and Freeform drawn a little off a courtyard's corners fill it to its edges.
TEST_F(DrawingCutTest, AFloorDrawnInACourtyardFillsItToItsEdges) {
	for (const bool rectangle : {true, false}) {
		SCOPED_TRACE(rectangle ? "Rectangle" : "Freeform");
		restartDrawing();
		const construction::FoundationId target = construction::test::placeFloor(
			drawing->world(), construction::test::landingFrame(), construction::test::courtyardFloor(), construction::FoundationState::Built
		);
		if (rectangle) {
			drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
			for (const glm::vec2 corner : {glm::vec2{4.06F, 4.06F}, glm::vec2{7.95F, 9.93F}}) {
				const glm::vec2 screen = seen.screenOf(corner);
				drawing->handlePress(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
				click(corner);
			}
		} else {
			drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
			for (const glm::vec2 corner :
				 {glm::vec2{4.06F, 4.06F},
				  glm::vec2{7.95F, 4.05F},
				  glm::vec2{7.95F, 9.93F},
				  glm::vec2{4.05F, 9.94F},
				  glm::vec2{4.0F, 4.0F}}) {
				click(corner);
			}
		}
		ASSERT_EQ(drawing->world().foundations().size(), 2U) << lastToast();
		EXPECT_NEAR(drawing->world().areaSquareMeters(drawing->world().foundations().back().id), 24.0F, kFloorAreaRounding);
		drawing->world().setState(drawing->world().foundations().back().id, construction::FoundationState::Built);
		(void)drawing->world().mergeTouching({});
		ASSERT_EQ(drawing->world().foundations().size(), 1U);
		EXPECT_TRUE(drawing->world().get(target)->holes.empty());
		EXPECT_NEAR(drawing->world().areaSquareMeters(target), 168.0F, kFloorAreaRounding);
	}
}

// Dev verbs keep the rules the tools keep for a part being removed: no wall on it, no wall splitting a wall marked for
// demolition, no opening on such a wall.
TEST_F(DrawingCutTest, TheDevVerbsKeepOffAPartBeingRemoved) {
	const construction::FoundationId target = builtSite();
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{1.0F, 6.0F}, {7.0F, 6.0F}}), "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId bar = drawing->world().segments().back().id;
	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->demolishing = true;

	const auto onPart = drawing->devCommitWalls(pointsFromLanding({{5.0F, 1.0F}, {7.0F, 1.0F}}), "Wood", "Standard", target, false);
	EXPECT_EQ(onPart.committed, 0);
	EXPECT_EQ(onPart.skippedOnRemoval, 1);
	const auto join = drawing->devCommitWalls(pointsFromLanding({{3.0F, 2.0F}, {3.0F, 6.0F}}), "Wood", "Standard", target, false);
	EXPECT_EQ(join.committed, 0);
	EXPECT_EQ(join.skippedOnRemoval, 1) << "it would split the wall being demolished";
	EXPECT_EQ(drawing->devCommitOpening(bar, 0.5F, "Door", "Regular", false), construction::kInvalidOpening);
	const auto kept = drawing->devCommitWalls(pointsFromLanding({{1.0F, 2.0F}, {3.0F, 2.0F}}), "Wood", "Standard", target, false);
	EXPECT_EQ(kept.committed, 1) << "the floor that stays takes a wall";
}

// The pointer holds still where a wall would split another that is then ordered down, and back once the order is taken off.
TEST_F(DrawingCutTest, AStillPointerStopsOfferingAPointOnAWallOrderedDown) {
	const construction::FoundationId target = builtSite();
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{1.0F, 6.0F}, {7.0F, 6.0F}}), "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId bar = drawing->world().segments().back().id;
	const auto order = [&](bool down) {
		seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->demolishing = down;
	};
	drawing->activateWallTool();
	click({3.0F, 2.0F});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	const glm::vec2 still{3.0F, 6.0F};
	hover(still);
	ASSERT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
	order(true);
	hover(still);
	EXPECT_FALSE(drawing->snapshot().verdict.valid);
	EXPECT_EQ(drawing->snapshot().verdict.reason, "the wall is being demolished");
	order(false);
	hover(still);
	EXPECT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
}

// Edge fill keeps the same rules: along an edge whose band reaches the part, or ending in the middle of a wall being
// demolished, it is refused.
TEST_F(DrawingCutTest, EdgeFillKeepsOffAPartBeingRemovedAndAWallBeingDemolished) {
	const construction::FoundationId target = builtSite();
	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	drawing->activateWallTool();
	clickHolding({6.0F, 0.05F}, true);
	EXPECT_EQ(lastToast(), "Edge fill rejected: being removed");

	// An L whose reflex corner sits on the middle of a wall marked for demolition.
	const auto l = construction::test::commitFoundation(
		drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{20.0F, 0.0F}, {30.0F, 0.0F}, {30.0F, 4.0F}, {24.0F, 4.0F}, {24.0F, 10.0F}, {20.0F, 10.0F}}), "Wood"
	);
	ASSERT_TRUE(l.ok());
	ASSERT_TRUE(drawing->world().setState(l.id, construction::FoundationState::Built));
	const geometry::Ring& lRing = construction::test::millimeters(drawing->world().get(l.id)->ring);
	const auto			  reflex = std::ranges::find_if(lRing, [](const geometry::Vec2i64& corner) {
		 return ecs::test::isNear(geometry::dequantize(corner), {24.0F, 4.0F});
	 });
	ASSERT_NE(reflex, lRing.end());
	const cedar::Vec2 fillEnd = geometry::dequantize(construction::outerFaceFlushCorner(
		lRing,
		static_cast<std::size_t>(reflex - lRing.begin()),
		assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm
	));
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{fillEnd.x, 1.0F}, {fillEnd.x, 8.0F}}), "Wood", "Standard", l.id, true).committed, 1);
	const construction::SegmentId stem = drawing->world().segments().back().id;
	seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(stem)->entity)->demolishing = true;
	clickHolding({27.0F, 3.95F}, true);
	EXPECT_EQ(lastToast(), "Edge fill rejected: the wall is being demolished");
	ASSERT_NE(drawing->world().getSegment(stem), nullptr) << "not split";
}

namespace {

	// A wall on the 8 m built floor at about 28 degrees, from (1, 1) to (6, 3.7), and a partition ending on it at
	// (2.857, 2.003), a millimetre point 0.19 mm off the line between its ends.
	constexpr glm::vec2 kSlantFrom{1.0F, 1.0F};
	constexpr glm::vec2 kSlantTo{6.0F, 3.7F};
	const std::vector<cedar::Vec2> kPartitionOntoSlant{{2.144F, 3.323F}, {2.857F, 2.003F}};
	// A wall from the slant at three tenths along it, out and back to it at seven tenths: one commit landing on it twice.
	const std::vector<cedar::Vec2> kVeeOntoSlant{{2.5F, 1.81F}, {3.5F, 4.5F}, {4.5F, 2.89F}};

	using Manifest = std::vector<std::pair<std::string, uint32_t>>;

	uint32_t amountOf(const Manifest& manifest, const std::string& defName) {
		uint32_t amount = 0;
		for (const auto& [name, quantity] : manifest) {
			if (name == defName) {
				amount += quantity;
			}
		}
		return amount;
	}

	class DrawingWallSplitTest : public DrawingCutTest {
	  protected:
		void SetUp() override {
			DrawingCutTest::SetUp();
			if (IsSkipped()) {
				return;
			}
			target = builtSite();
			slant = wallBlueprint(target, kSlantFrom, kSlantTo);
		}

		ecs::StructureBlueprint& slantSite() { return *seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(slant)->entity); }

		void buildTheSlant() {
			slantSite().phase = ecs::StructureBlueprint::BuildPhase::Complete;
			slantSite().delivered = slantSite().required;
			slantSite().workDone = slantSite().workTotal;
			EXPECT_TRUE(drawing->world().setSegmentState(slant, construction::FoundationState::Built));
		}

		// Commit `chain`; the slant is gone, cut into pieces.
		void split(const std::vector<cedar::Vec2>& chain) {
			EXPECT_GT(drawing->devCommitWalls(pointsFromLanding(chain), "Wood", "Standard", target, false).committed, 0);
			EXPECT_EQ(drawing->world().getSegment(slant), nullptr);
		}

		// Every piece cut from the slant, by the line it was drawn as.
		std::vector<const ecs::StructureBlueprint*> pieces() {
			std::vector<const ecs::StructureBlueprint*> found;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				const auto [from, to] = construction::test::drawnLine(drawing->world(), wall);
				if (ecs::test::isNear(geometry::dequantize(from), kSlantFrom) && ecs::test::isNear(geometry::dequantize(to), kSlantTo)) {
					found.push_back(seen.world.getComponent<ecs::StructureBlueprint>(wall.entity));
				}
			}
			return found;
		}

		static uint32_t total(const std::vector<const ecs::StructureBlueprint*>& blueprints, const std::string& defName, bool delivered) {
			uint32_t sum = 0;
			for (const ecs::StructureBlueprint* blueprint : blueprints) {
				sum += amountOf(delivered ? blueprint->delivered : blueprint->required, defName);
			}
			return sum;
		}

		construction::FoundationId target = construction::kInvalidFoundation;
		construction::SegmentId	   slant = construction::kInvalidSegment;
	};

} // namespace

// A partition joining a wall under construction splits it into two pieces that need, between them, what the wall
// needed, and hold what was delivered to it and the work done on it; nothing drops and nothing is added.
TEST_F(DrawingWallSplitTest, AWallUnderConstructionKeepsItsMaterialsAndWorkInItsPieces) {
	const uint32_t required = amountOf(slantSite().required, "Wood");
	slantSite().delivered = {{"Wood", required * 3 / 5}};
	slantSite().workDone = slantSite().workTotal * 0.4F;
	const float workDone = slantSite().workDone;
	split(kPartitionOntoSlant);
	const auto cut = pieces();
	ASSERT_EQ(cut.size(), 2U);
	EXPECT_EQ(total(cut, "Wood", false), required);
	EXPECT_EQ(total(cut, "Wood", true), required * 3 / 5);
	EXPECT_NEAR(cut[0]->workDone + cut[1]->workDone, workDone, 1e-3F);
	EXPECT_TRUE(drops.empty());
}

// A wall with everything delivered splits into pieces with everything delivered: none waits for one more unit.
TEST_F(DrawingWallSplitTest, AFullyDeliveredWallSplitsIntoFullyDeliveredPieces) {
	const uint32_t required = amountOf(slantSite().required, "Wood");
	slantSite().delivered = slantSite().required;
	split(kPartitionOntoSlant);
	const auto cut = pieces();
	ASSERT_EQ(cut.size(), 2U);
	EXPECT_EQ(total(cut, "Wood", false), required);
	for (const ecs::StructureBlueprint* piece : cut) {
		EXPECT_EQ(amountOf(piece->delivered, "Wood"), amountOf(piece->required, "Wood"));
	}
	EXPECT_TRUE(drops.empty());
}

// Each material is shared on its own: the pieces need what the wall needed of each, and hold what was delivered of each.
TEST_F(DrawingWallSplitTest, AWallNeedingTwoMaterialsSharesEach) {
	slantSite().required = {{"Wood", 7}, {"Rock", 5}};
	slantSite().delivered = {{"Wood", 7}, {"Rock", 2}};
	split(kPartitionOntoSlant);
	const auto cut = pieces();
	ASSERT_EQ(cut.size(), 2U);
	EXPECT_EQ(total(cut, "Wood", false), 7U);
	EXPECT_EQ(total(cut, "Rock", false), 5U);
	EXPECT_EQ(total(cut, "Wood", true), 7U);
	EXPECT_EQ(total(cut, "Rock", true), 2U);
	for (const ecs::StructureBlueprint* piece : cut) {
		EXPECT_EQ(amountOf(piece->delivered, "Wood"), amountOf(piece->required, "Wood"));
		EXPECT_LE(amountOf(piece->delivered, "Rock"), amountOf(piece->required, "Rock"));
	}
	EXPECT_TRUE(drops.empty());
}

// One wall landing on the slant twice cuts it into three pieces, which need what it needed and hold what it held.
TEST_F(DrawingWallSplitTest, AWallLandingOnAWallTwiceInOneCommitSplitsItIntoThree) {
	const uint32_t required = amountOf(slantSite().required, "Wood");
	slantSite().delivered = {{"Wood", required - 1}};
	split(kVeeOntoSlant);
	const auto cut = pieces();
	ASSERT_EQ(cut.size(), 3U);
	EXPECT_EQ(total(cut, "Wood", false), required);
	EXPECT_EQ(total(cut, "Wood", true), required - 1);
	EXPECT_TRUE(drops.empty());
}

// A wall split at its middle shares an odd amount the same way whichever end it was drawn from: the odd unit
// goes to the piece with the lower corner.
TEST_F(DrawingWallSplitTest, AnEvenSplitSharesTheSameWayWhicheverEndTheWallWasDrawnFrom) {
	for (const bool reversed : {false, true}) {
		const float			y = reversed ? 7.3F : 6.5F;
		const glm::vec2		left{1.0F, y};
		const glm::vec2		right{7.0F, y};
		const construction::SegmentId bar = wallBlueprint(target, reversed ? right : left, reversed ? left : right);
		seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->required = {{"Wood", 7}};
		EXPECT_GT(drawing->devCommitWalls(pointsFromLanding({{4.0F, y - 0.4F}, {4.0F, y}}), "Wood", "Standard", target, false).committed, 0);
		ASSERT_EQ(drawing->world().getSegment(bar), nullptr) << "split";
		for (const construction::WallSegment& wall : drawing->world().segments()) {
			if (construction::test::drawnLine(drawing->world(), wall)[0].y != geometry::quantize(cedar::Vec2{0.0F, y}).y || construction::test::drawnLine(drawing->world(), wall)[1].y != construction::test::drawnLine(drawing->world(), wall)[0].y) {
				continue;
			}
			const bool	   lowerPiece = std::min(construction::test::millimeters(drawing->world().getVertex(wall.v0)->point).x, construction::test::millimeters(drawing->world().getVertex(wall.v1)->point).x) == 1000;
			const uint32_t wood = amountOf(seen.world.getComponent<ecs::StructureBlueprint>(wall.entity)->required, "Wood");
			EXPECT_EQ(wood, lowerPiece ? 4U : 3U) << (reversed ? "drawn right to left" : "drawn left to right");
		}
	}
	// A wall a millimetre off vertical, split half a millimetre off its line: both pieces have the same lower corner,
	// so the upper corners decide, and the odd unit goes to the top piece whichever end the wall was drawn from.
	for (const bool upward : {false, true}) {
		const geometry::Vec2i64 bottom = upward ? geometry::Vec2i64{7701, 500} : geometry::Vec2i64{7201, 4500};
		const geometry::Vec2i64 top = upward ? geometry::Vec2i64{7700, 3500} : geometry::Vec2i64{7200, 7500};
		const geometry::Vec2i64 joint{top.x, (top.y + bottom.y) / 2};
		const geometry::Vec2i64 from = upward ? bottom : top;
		const geometry::Vec2i64 to = upward ? top : bottom;
		ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({geometry::dequantize(from), geometry::dequantize(to)}), "Wood", "Standard", target, false).committed, 1);
		const construction::SegmentId bar = drawing->world().segments().back().id;
		seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->required = {{"Wood", 7}};
		const geometry::Vec2i64 partitionStart{joint.x - 1000, joint.y};
		EXPECT_GT(drawing->devCommitWalls(pointsFromLanding({geometry::dequantize(partitionStart), geometry::dequantize(joint)}), "Wood", "Standard", target, false).committed, 0);
		ASSERT_EQ(drawing->world().getSegment(bar), nullptr) << "split";
		int pieces = 0;
		for (const construction::WallSegment& wall : drawing->world().segments()) {
			if (construction::test::drawnLine(drawing->world(), wall)[0] != from || construction::test::drawnLine(drawing->world(), wall)[1] != to) {
				continue;
			}
			++pieces;
			const bool	   topPiece = std::max(construction::test::millimeters(drawing->world().getVertex(wall.v0)->point).y, construction::test::millimeters(drawing->world().getVertex(wall.v1)->point).y) == top.y;
			const uint32_t wood = amountOf(seen.world.getComponent<ecs::StructureBlueprint>(wall.entity)->required, "Wood");
			EXPECT_EQ(wood, topPiece ? 4U : 3U) << (upward ? "drawn upward" : "drawn downward");
		}
		EXPECT_EQ(pieces, 2);
	}
}

// A built wall splits into built pieces holding exactly what they need, which is what the wall needed.
TEST_F(DrawingWallSplitTest, ABuiltWallSplitsIntoTwoBuiltPieces) {
	const uint32_t required = amountOf(slantSite().required, "Wood");
	buildTheSlant();
	split(kPartitionOntoSlant);
	const auto cut = pieces();
	ASSERT_EQ(cut.size(), 2U);
	EXPECT_EQ(total(cut, "Wood", false), required);
	for (const ecs::StructureBlueprint* piece : cut) {
		EXPECT_EQ(piece->phase, ecs::StructureBlueprint::BuildPhase::Complete);
		EXPECT_EQ(piece->delivered, piece->required);
	}
	EXPECT_TRUE(drops.empty());
}

// Taking down both pieces of a split built wall returns no more than taking down the wall would have.
TEST_F(DrawingWallSplitTest, DemolishingThePiecesOfABuiltWallReturnsNoMoreThanTheWall) {
	buildTheSlant();
	const float	   refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
	const uint32_t wholeWall = amountOf(slantSite().salvage(refundPercent), "Wood");
	split(kPartitionOntoSlant);
	uint32_t returned = 0;
	for (const ecs::StructureBlueprint* piece : pieces()) {
		returned += amountOf(piece->salvage(refundPercent), "Wood");
	}
	EXPECT_LE(returned, wholeWall);
	std::vector<construction::SegmentId> ids;
	for (const construction::WallSegment& wall : drawing->world().segments()) {
		if (construction::test::drawnLine(drawing->world(), wall)[0] == geometry::quantize(cedar::Vec2{kSlantFrom.x, kSlantFrom.y})) {
			ids.push_back(wall.id);
		}
	}
	for (const construction::SegmentId id : ids) {
		EXPECT_TRUE(drawing->demolishWall(id).given);
	}
}

namespace {

	// Where a shape in whole metres is laid: metres from the landing, and turned.
	struct Laid {
		glm::vec2 at;
		float	  degrees;

		[[nodiscard]] glm::vec2 operator()(glm::vec2 meters) const {
			const float turn = glm::radians(degrees);
			return at + glm::vec2{meters.x * std::cos(turn) - meters.y * std::sin(turn), meters.x * std::sin(turn) + meters.y * std::cos(turn)};
		}
		[[nodiscard]] std::vector<glm::vec2> operator()(std::vector<glm::vec2> meters) const {
			std::ranges::transform(meters, meters.begin(), [this](glm::vec2 point) { return (*this)(point); });
			return meters;
		}
		[[nodiscard]] std::vector<glm::vec2> rectangle(glm::vec2 low, glm::vec2 high) const {
			return (*this)({low, {high.x, low.y}, high, {low.x, high.y}});
		}
	};

	constexpr Laid kLaid[] = {
		{{0.0F, 0.0F}, 0.0F}, {{57.3F, -41.7F}, 0.0F}, {{-58.25F, 43.61F}, 17.0F}, {{81.4F, 65.137F}, 45.0F}, {{-73.9F, -66.6F}, 73.3F}
	};

} // namespace

// The corners are rounded to places, wherever a floor lies and however it is turned, and that never costs an item: whole
// metres need what the flat sum says, drawn whole, cut as a plan, cut once built, and joined to another.
TEST_F(DrawingCutTest, WholeMetreFloorsAndCutsNeedWhatTheFlatSumSays) {
	seen.visibility.setRevealed(true);
	const auto floorAt = [this](const std::vector<glm::vec2>& corners) {
		const auto floor = construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(corners), "Wood");
		EXPECT_TRUE(floor.ok());
		drawing->foundations().spawnBlueprintEntity(floor.id);
		return floor.id;
	};
	const auto finish = [this](construction::FoundationId floor) {
		ecs::StructureBlueprint& site = siteOf(floor);
		site.delivered = site.required;
		site.workDone = site.workTotal;
		site.phase = ecs::StructureBlueprint::BuildPhase::Complete;
		EXPECT_TRUE(drawing->world().setState(floor, construction::FoundationState::Built));
	};
	const auto woodOf = [this](construction::FoundationId floor) { return amountOf(siteOf(floor).required, "Wood"); };
	for (const Laid& laid : kLaid) {
		SCOPED_TRACE(::testing::Message() << laid.at.x << ", " << laid.at.y << " turned " << laid.degrees);
		const construction::FoundationId plan = floorAt(laid.rectangle({0.0F, 0.0F}, {6.0F, 6.0F}));
		EXPECT_EQ(woodOf(plan), 72U);
		const auto planCut =
			drawing->foundations().applyModify(plan, pointsFromLanding(laid({{3.0F, 0.0F}, {3.0F, 3.0F}, {6.0F, 3.0F}})), true);
		ASSERT_TRUE(planCut.ok) << planCut.reason;
		EXPECT_EQ(woodOf(plan), 54U);

		const construction::FoundationId built = floorAt(laid.rectangle({10.0F, 0.0F}, {16.0F, 6.0F}));
		finish(built);
		const auto builtCut =
			drawing->foundations().applyModify(built, pointsFromLanding(laid({{13.0F, 0.0F}, {13.0F, 3.0F}, {16.0F, 3.0F}})), true);
		ASSERT_TRUE(builtCut.ok) << builtCut.reason;
		EXPECT_EQ(amountOf(seen.world.getComponent<ecs::StructureBlueprint>(builtCut.entity)->required, "Wood"), 18U);
		ASSERT_TRUE(drawing->completeRemoval(builtCut.removal).has_value());
		EXPECT_EQ(woodOf(built), 54U);

		const construction::FoundationId west = floorAt(laid.rectangle({0.0F, 10.0F}, {5.0F, 14.0F}));
		const construction::FoundationId east = floorAt(laid.rectangle({5.0F, 10.0F}, {9.0F, 14.0F}));
		finish(west);
		finish(east);
		drawing->mergeTouchingFloors();
		ASSERT_EQ(drawing->world().get(east), nullptr) << "the two are one";
		EXPECT_EQ(woodOf(west), 72U);
	}
	const construction::FoundationId sliver = floorAt({{0.0F, -20.0F}, {1.0F, -20.0F}, {1.0F, -19.99F}, {0.0F, -19.99F}});
	EXPECT_EQ(woodOf(sliver), 1U) << "whatever has any area needs an item";
}

// The same for walls, and the cost the strip shows while they are drawn is what they need once placed.
TEST_F(DrawingCutTest, WholeMetreWallsNeedWhatTheStripShowsAndTheFlatSumSays) {
	seen.visibility.setRevealed(true);
	for (const Laid& laid : kLaid) {
		SCOPED_TRACE(::testing::Message() << laid.at.x << ", " << laid.at.y << " turned " << laid.degrees);
		const construction::FoundationId host = builtFloor(laid.rectangle({-8.0F, -8.0F}, {8.0F, 8.0F}));
		const auto						 woodOnHost = [&] {
			uint32_t wood = 0;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				if (wall.hostFoundation == host) {
					wood += amountOf(seen.world.getComponent<ecs::StructureBlueprint>(wall.entity)->required, "Wood");
				}
			}
			return wood;
		};
		// 10 m, 5 m, and 3 m at 0.4 a metre: 4, 2, and 1.2, so 2.
		drawing->activateWallTool();
		place({laid({-5.0F, -5.0F}), laid({5.0F, -5.0F}), laid({5.0F, 0.0F})});
		ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
		hoverFreeform(laid({2.0F, 0.0F}));
		EXPECT_EQ(drawing->status().wallCost, 8U);
		place({laid({2.0F, 0.0F})});
		const uint32_t shown = drawing->status().wallCost;
		ASSERT_TRUE(drawing->finishChain()) << lastToast();
		EXPECT_EQ(shown, 8U);
		EXPECT_EQ(woodOnHost(), shown);

		ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding(laid({{-5.0F, 5.0F}, {5.0F, 5.0F}})), "Wood", "Heavy", host, false).committed, 1);
		EXPECT_EQ(woodOnHost(), shown + 9U);
	}
}

// Demolishing the foundation, or the building, cancels its pending removal outright: the order is dropped with its goals
// and handed back to be destroyed, and the floor keeps its whole manifest, so its own teardown refunds it once.
TEST_F(DrawingCutTest, CancellingARemovalLeavesTheWholeFloorToItsOwnTeardown) {
	const construction::FoundationId target = builtSite();
	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	ASSERT_NE(outcome.removal, construction::kInvalidRemoval);
	runConstruction(kPoll);
	ASSERT_NE(ecs::GoalTaskRegistry::Get().getGoalByDestination(outcome.entity), nullptr);

	EXPECT_EQ(drawing->cancelRemoval(target), outcome.entity);
	EXPECT_EQ(drawing->world().pendingRemovalOf(target), construction::kInvalidRemoval);
	EXPECT_EQ(ecs::GoalTaskRegistry::Get().getGoalByDestination(outcome.entity), nullptr);
	EXPECT_EQ(drawing->cancelRemoval(target), ecs::kInvalidEntity) << "nothing left to cancel";
	EXPECT_TRUE(drops.empty()) << "the order's share was never delivered to it; nothing drops";
	const ecs::StructureBlueprint& site = siteOf(target);
	EXPECT_EQ(site.required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(64.0F)}}));
	EXPECT_EQ(site.delivered, site.required);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding);

	seen.world.destroyEntity(outcome.entity);
	runConstruction(kPoll);
	std::size_t orders = 0;
	for (auto [entity, structure] : seen.world.view<ecs::Structure>()) {
		orders += structure.kind == ecs::StructureKind::FloorRemoval ? 1 : 0;
	}
	EXPECT_EQ(orders, 0U);
}

namespace {

	// The 8 m built floor with two built walls the notch x 4..8, y 0..4 takes, one in it and one across its top edge with
	// a built door, and a built wall the player ordered down before the cut; the cut placed, and a construction pass run,
	// so the door on the wall coming down is marked too.
	class DrawingRemovalCancelTest : public DrawingCutTest {
	  protected:
		void SetUp() override {
			DrawingCutTest::SetUp();
			if (IsSkipped()) {
				return;
			}
			target = builtSite();
			inCut = builtWall({5.0F, 1.0F}, {7.0F, 1.0F});
			straddling = builtWall({5.0F, 4.05F}, {7.5F, 4.05F});
			door = drawing->devCommitOpening(straddling, 0.5F, "Door", "Regular", true);
			ASSERT_NE(door, construction::kInvalidOpening);
			playerOrdered = builtWall({5.0F, 2.5F}, {7.0F, 2.5F});
			blueprintOf(drawing->world().getSegment(playerOrdered)->entity).demolishing = true;

			const auto outcome =
				drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
			ASSERT_TRUE(outcome.ok) << outcome.reason;
			removal = outcome.removal;
			order = outcome.entity;
			runConstruction(kPoll);
			ASSERT_TRUE(demolishing(wallEntity(inCut)));
			ASSERT_TRUE(demolishing(wallEntity(straddling)));
			ASSERT_TRUE(demolishing(openingEntity(door))) << "the door on a wall coming down follows it";
		}

		construction::SegmentId builtWall(glm::vec2 from, glm::vec2 to) {
			EXPECT_EQ(drawing->devCommitWalls(pointsFromLanding({{from.x, from.y}, {to.x, to.y}}), "Wood", "Standard", target, true).committed, 1);
			return drawing->world().segments().back().id;
		}

		ecs::StructureBlueprint& blueprintOf(ecs::EntityID entity) { return *seen.world.getComponent<ecs::StructureBlueprint>(entity); }
		[[nodiscard]] ecs::EntityID wallEntity(construction::SegmentId id) const { return drawing->world().getSegment(id)->entity; }
		[[nodiscard]] ecs::EntityID openingEntity(construction::OpeningId id) const { return drawing->world().getOpening(id)->entity; }
		bool demolishing(ecs::EntityID entity) { return blueprintOf(entity).demolishing; }
		construction::FoundationId target = construction::kInvalidFoundation;
		construction::SegmentId	   inCut = construction::kInvalidSegment;
		construction::SegmentId	   straddling = construction::kInvalidSegment;
		construction::SegmentId	   playerOrdered = construction::kInvalidSegment;
		construction::OpeningId	   door = construction::kInvalidOpening;
		construction::RemovalId	   removal = construction::kInvalidRemoval;
		ecs::EntityID			   order = ecs::kInvalidEntity;
	};

} // namespace

// The removal records what it ordered down, and only that: the wall the player ordered down before the cut is not its.
TEST_F(DrawingRemovalCancelTest, ARemovalRecordsTheOrdersItGaveAndNoOther) {
	const construction::FloorRemoval* record = drawing->world().getRemoval(removal);
	ASSERT_NE(record, nullptr);
	EXPECT_EQ(record->wallsOrderedDown, (std::vector<construction::SegmentId>{inCut, straddling}));
	EXPECT_EQ(record->openingsOrderedDown, (std::vector<construction::OpeningId>{door}));
}

// Cancelled before anyone started on a wall: every wall and opening it ordered down stays as it was, built with no
// order and no goal, through later construction passes; the order and its record are gone with nothing dropped; the
// floor takes a Modify again, and a wall on the part.
TEST_F(DrawingRemovalCancelTest, CancelledBeforeAnyWallWorkEveryWallAndOpeningStaysAsItWas) {
	const float wallWork = blueprintOf(wallEntity(inCut)).workTotal;
	EXPECT_EQ(drawing->cancelRemovalForPlayer(removal), order);
	runConstruction(2 * kPoll);

	for (const ecs::EntityID entity : {wallEntity(inCut), wallEntity(straddling), openingEntity(door)}) {
		const ecs::StructureBlueprint& kept = blueprintOf(entity);
		EXPECT_FALSE(kept.demolishing);
		EXPECT_FALSE(kept.teardownBegun);
		EXPECT_EQ(kept.phase, ecs::StructureBlueprint::BuildPhase::Complete);
		EXPECT_EQ(goalOn(entity), nullptr) << "no teardown offered";
	}
	EXPECT_EQ(blueprintOf(wallEntity(inCut)).workDone, wallWork) << "no work undone";
	EXPECT_TRUE(construction::isBuilt(*drawing->world().getSegment(inCut)));
	EXPECT_EQ(drawing->world().getOpening(door)->state, construction::FoundationState::Built);

	EXPECT_EQ(drawing->world().getRemoval(removal), nullptr);
	EXPECT_EQ(drawing->world().pendingRemovalOf(target), construction::kInvalidRemoval);
	EXPECT_EQ(goalOn(order), nullptr);
	EXPECT_TRUE(drops.empty()) << "nothing refunded, nothing dropped";
	EXPECT_EQ(siteOf(target).required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(64.0F)}}));
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding);

	const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), drawing->world(), landingFrame());
	EXPECT_TRUE(validator.validateModifyTarget(target, true, drawing->foundations().blueprintOf(target)).ok()) << "Modify is offered again";
	EXPECT_EQ(drawing->world().removalAt(construction::test::at(geometry::quantize({6.0F, 3.5F}))), construction::kInvalidRemoval)
		<< "nothing reads the part as being removed: items stand on it again";
	EXPECT_EQ(drawing->devCommitWalls(pointsFromLanding({{5.0F, 3.3F}, {7.0F, 3.3F}}), "Wood", "Standard", target, false).committed, 1)
		<< "a wall goes on the part again";
}

// The player's Cancel is refused once work has gone into the floor itself, its walls down: the removal stands.
// Demolishing the foundation still takes it.
TEST_F(DrawingRemovalCancelTest, ThePlayersCancelIsRefusedOnceTheFloorIsBeingTakenUp) {
	ASSERT_TRUE(drawing->world().removeOpening(door));
	for (const construction::SegmentId wall : {inCut, straddling, playerOrdered}) {
		ASSERT_TRUE(drawing->world().removeSegment(wall));
	}
	EXPECT_TRUE(world_sim::removalMayBeCancelled(seen.world, drawing->world(), removal));
	teardownBy(order);
	actions().update(0.1F);
	ASSERT_TRUE(blueprintOf(order).teardownBegun);
	EXPECT_FALSE(world_sim::removalMayBeCancelled(seen.world, drawing->world(), removal));
	EXPECT_EQ(drawing->cancelRemovalForPlayer(removal), ecs::kInvalidEntity);
	EXPECT_NE(drawing->world().getRemoval(removal), nullptr);
	EXPECT_TRUE(blueprintOf(order).demolishing);

	EXPECT_EQ(drawing->demolishBuilding(target).cancelledRemovalOrder, order);
	EXPECT_EQ(drawing->world().getRemoval(removal), nullptr);
	EXPECT_FALSE(world_sim::removalMayBeCancelled(seen.world, drawing->world(), removal)) << "nothing left to cancel";
	EXPECT_EQ(drawing->cancelRemovalForPlayer(removal), ecs::kInvalidEntity);
}

// The player's Demolish on a wall the removal ordered down, and on a door it ordered out, makes each his own order: the
// removal's cancel leaves them ordered. The wall he ordered down before the cut stays ordered too.
TEST_F(DrawingRemovalCancelTest, WhatThePlayerOrdersDownHimselfStaysOrdered) {
	EXPECT_TRUE(drawing->demolishWall(straddling).given);
	const construction::FloorRemoval* record = drawing->world().getRemoval(removal);
	EXPECT_EQ(record->wallsOrderedDown, (std::vector<construction::SegmentId>{inCut}));
	EXPECT_TRUE(record->openingsOrderedDown.empty()) << "the door on his wall is his too";

	drawing->cancelRemovalForPlayer(removal);
	runConstruction(kPoll);
	EXPECT_TRUE(demolishing(wallEntity(playerOrdered)));
	EXPECT_NE(goalOn(wallEntity(playerOrdered)), nullptr);
	EXPECT_TRUE(demolishing(wallEntity(straddling)));
	EXPECT_TRUE(demolishing(openingEntity(door)));
	EXPECT_FALSE(demolishing(wallEntity(inCut))) << "the one still the removal's is withdrawn";
}

TEST_F(DrawingRemovalCancelTest, ADoorThePlayerOrdersOutHimselfStaysOrdered) {
	EXPECT_TRUE(drawing->demolishOpening(door).given);
	EXPECT_TRUE(drawing->world().getRemoval(removal)->openingsOrderedDown.empty());
	drawing->cancelRemovalForPlayer(removal);
	runConstruction(kPoll);
	EXPECT_TRUE(demolishing(openingEntity(door)));
	EXPECT_FALSE(demolishing(wallEntity(straddling)));
}

// Demolish building with a removal pending cancels the removal first, then orders the whole building down: every wall
// and door the removal had ordered stays ordered, as the building's.
TEST_F(DrawingRemovalCancelTest, DemolishBuildingCancelsTheRemovalThenOrdersEverythingDown) {
	const world_sim::DrawingSystem::DemolitionOrder demolition = drawing->demolishBuilding(target);
	EXPECT_TRUE(demolition.given);
	EXPECT_EQ(demolition.cancelledRemovalOrder, order);
	EXPECT_EQ(demolition.walls, 3U);
	EXPECT_EQ(demolition.openings, 1U);
	EXPECT_EQ(drawing->world().getRemoval(removal), nullptr);
	const ecs::EntityID floor = drawing->world().get(target)->entity;
	for (const ecs::EntityID entity : {wallEntity(inCut), wallEntity(straddling), wallEntity(playerOrdered), openingEntity(door), floor}) {
		EXPECT_TRUE(demolishing(entity));
	}
}

// Demolish foundation is refused while walls stand, the removal left pending; on a floor with none it cancels the
// removal and orders the floor down.
TEST_F(DrawingRemovalCancelTest, DemolishFoundationWaitsOnWallsThenTakesTheRemovalWithIt) {
	const world_sim::DrawingSystem::DemolitionOrder refused = drawing->demolishFoundation(target);
	EXPECT_FALSE(refused.given);
	EXPECT_TRUE(refused.wallsStand);
	EXPECT_NE(drawing->world().getRemoval(removal), nullptr);

	for (const construction::SegmentId wall : {inCut, straddling, playerOrdered}) {
		ASSERT_TRUE(drawing->world().removeSegment(wall));
	}
	const world_sim::DrawingSystem::DemolitionOrder demolition = drawing->demolishFoundation(target);
	EXPECT_TRUE(demolition.given);
	EXPECT_EQ(demolition.cancelledRemovalOrder, order);
	EXPECT_EQ(drawing->world().getRemoval(removal), nullptr);
	EXPECT_TRUE(siteOf(target).demolishing);
}

// Cancel, the same cut again at once, and cancel again: each removal records the orders it gave, and each cancel
// withdraws them, leaving no record and no order behind.
TEST_F(DrawingRemovalCancelTest, CancelledThenCutAgainThenCancelledAgainKeepsItsRecordsStraight) {
	ASSERT_EQ(drawing->cancelRemovalForPlayer(removal), order);
	const auto again = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(again.ok) << again.reason;
	EXPECT_NE(again.removal, removal);
	EXPECT_NE(again.entity, order);
	ASSERT_EQ(drawing->world().removals().size(), 1U);
	const construction::FloorRemoval* record = drawing->world().getRemoval(again.removal);
	EXPECT_EQ(record->wallsOrderedDown, (std::vector<construction::SegmentId>{inCut, straddling}));
	EXPECT_EQ(record->openingsOrderedDown, (std::vector<construction::OpeningId>{door}));
	runConstruction(kPoll);
	EXPECT_TRUE(demolishing(wallEntity(inCut)));
	EXPECT_TRUE(demolishing(openingEntity(door)));

	ASSERT_EQ(drawing->cancelRemovalForPlayer(again.removal), again.entity);
	runConstruction(kPoll);
	EXPECT_TRUE(drawing->world().removals().empty());
	for (const ecs::EntityID entity : {wallEntity(inCut), wallEntity(straddling), openingEntity(door)}) {
		EXPECT_FALSE(demolishing(entity));
		EXPECT_EQ(goalOn(entity), nullptr);
	}
	EXPECT_TRUE(demolishing(wallEntity(playerOrdered)));
	EXPECT_TRUE(drops.empty());
}

// One wall a colonist has started taking down and one untouched: the begun wall keeps its order and finishes with one
// drop, and the untouched wall stays with no order.
TEST_F(DrawingRemovalCancelTest, AWallAlreadyComingDownFinishesAndAnUntouchedOneStays) {
	const float refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
	blueprintOf(wallEntity(inCut)).delivered = {{"Wood", 7}};
	const auto salvage = blueprintOf(wallEntity(inCut)).salvage(refundPercent);
	ASSERT_EQ(salvage.size(), 1U);
	ASSERT_LT(salvage.front().second, 7U);
	teardownBy(wallEntity(inCut));
	actions().update(0.1F);
	ASSERT_TRUE(blueprintOf(wallEntity(inCut)).teardownBegun);

	EXPECT_EQ(drawing->cancelRemovalForPlayer(removal), order);
	runConstruction(kPoll);
	EXPECT_TRUE(demolishing(wallEntity(inCut)));
	EXPECT_FALSE(demolishing(wallEntity(straddling)));
	EXPECT_FALSE(demolishing(openingEntity(door)));

	for (int tick = 0; tick < 2000 && drawing->world().getSegment(inCut) != nullptr; ++tick) {
		actions().update(0.1F);
	}
	EXPECT_EQ(drawing->world().getSegment(inCut), nullptr);
	ASSERT_EQ(drops.size(), 1U) << "once, and not the whole manifest";
	EXPECT_EQ(drops[0].defName, salvage.front().first);
	EXPECT_EQ(drops[0].quantity, salvage.front().second);
	ASSERT_NE(drawing->world().getSegment(straddling), nullptr);
	EXPECT_FALSE(demolishing(wallEntity(straddling)));
	EXPECT_EQ(goalOn(wallEntity(straddling)), nullptr);
}

// A door already being taken out of a wall nobody has started on: the door finishes and the wall stays, whole where the
// door was.
TEST_F(DrawingRemovalCancelTest, ADoorAlreadyComingOutFinishesAndItsUntouchedWallStays) {
	teardownBy(openingEntity(door));
	actions().update(0.1F);
	ASSERT_TRUE(blueprintOf(openingEntity(door)).teardownBegun);

	drawing->cancelRemovalForPlayer(removal);
	runConstruction(kPoll);
	EXPECT_TRUE(demolishing(openingEntity(door)));
	ASSERT_NE(goalOn(openingEntity(door)), nullptr);
	EXPECT_EQ(goalOn(openingEntity(door))->status, ecs::GoalStatus::Available);
	EXPECT_FALSE(demolishing(wallEntity(straddling)));

	for (int tick = 0; tick < 2000 && drawing->world().getOpening(door) != nullptr; ++tick) {
		actions().update(0.1F);
	}
	runConstruction(kPoll);
	EXPECT_EQ(drawing->world().getOpening(door), nullptr);
	ASSERT_NE(drawing->world().getSegment(straddling), nullptr);
	EXPECT_FALSE(demolishing(wallEntity(straddling)));
	EXPECT_EQ(goalOn(wallEntity(straddling)), nullptr);
}

// With no construction callbacks wired the cancel still withdraws the orders and drops the record.
TEST_F(DrawingCloseTest, ARemovalCancelsWithNoConstructionCallbacks) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_TRUE(drawing->world().setEntity(target, seen.world.createEntity()));
	seen.world.addComponent<ecs::StructureBlueprint>(
		drawing->world().get(target)->entity,
		ecs::StructureBlueprint{
			.phase = ecs::StructureBlueprint::BuildPhase::Complete, .required = {{"Wood", 40}}, .delivered = {{"Wood", 40}}
		}
	);
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{5.0F, 1.0F}, {7.0F, 1.0F}}), "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId wall = drawing->world().segments().back().id;
	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	EXPECT_EQ(drawing->cancelRemovalForPlayer(outcome.removal), outcome.entity);
	EXPECT_FALSE(seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(wall)->entity)->demolishing);
	EXPECT_TRUE(drawing->world().removals().empty());
}

// A wall drawn to end on the interior of a wall marked for demolition would split it, and the halves would come back
// unmarked with all their work: the join is refused in the preview and at the click, and at a slant for an end a
// fraction of a millimetre off the wall as for one exactly on it.
TEST_F(DrawingCutTest, AWallJoiningAWallBeingDemolishedIsRefused) {
	const construction::FoundationId target = builtSite();
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{1.0F, 6.0F}, {7.0F, 6.0F}}), "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId bar = drawing->world().segments().back().id;
	seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->demolishing = true;

	drawing->activateWallTool();
	place({{4.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	hoverFreeform({4.0F, 6.0F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "the wall is being demolished");
	place({{4.0F, 6.0F}});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_EQ(lastToast(), "Invalid point: the wall is being demolished");
	ASSERT_NE(drawing->world().getSegment(bar), nullptr) << "not split";
	EXPECT_TRUE(seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->demolishing);

	seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->demolishing = false;
	hoverFreeform({4.0F, 6.05F});
	hoverFreeform({4.0F, 6.0F});
	EXPECT_TRUE(drawing->status().valid) << "a wall standing takes the join: " << drawing->status().message;
	drawing->deactivate();

	const construction::SegmentId slant = wallBlueprint(target, kSlantFrom, kSlantTo);
	seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(slant)->entity)->demolishing = true;
	const world_sim::DrawingSystem::DevWallCommit outcome = drawing->devCommitWalls(pointsFromLanding(kPartitionOntoSlant), "Wood", "Standard", target, false);
	EXPECT_EQ(outcome.committed, 0);
	EXPECT_EQ(outcome.skippedOnRemoval, 1);
	EXPECT_NE(drawing->world().getSegment(slant), nullptr) << "not split";
}

// An addition to a blueprint with materials delivered stays refused, from the first point.
TEST_F(DrawingCutTest, AnAdditionToASuppliedBlueprintIsStillRefused) {
	const construction::FoundationId target = blueprintFloor();
	siteOf(target).delivered = {{"Wood", 1}};
	drawing->activateModifyTool(target);
	hoverFreeform({8.0F, 2.0F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "materials already delivered");
	place({{8.0F, 2.0F}});
	EXPECT_EQ(drawing->status().pointCount, 0);
	drawing->setSubtractToggle(true);
	hoverFreeform({8.0F, 2.0F});
	EXPECT_TRUE(drawing->status().valid) << "a cut from it is fine: " << drawing->status().message;
}

namespace {
	// A wall segment of `world` joining exactly these two ends, whichever way round.
	construction::SegmentId segmentBetween(const construction::ConstructionWorld& world, glm::vec2 from, glm::vec2 to) {
		const geometry::Vec2i64 first = geometry::quantize(cedar::Vec2{from.x, from.y});
		const geometry::Vec2i64 second = geometry::quantize(cedar::Vec2{to.x, to.y});
		for (const construction::WallSegment& segment : world.segments()) {
			const geometry::Vec2i64 start = construction::test::millimeters(world.getVertex(segment.v0)->point);
			const geometry::Vec2i64 end = construction::test::millimeters(world.getVertex(segment.v1)->point);
			if ((start == first && end == second) || (start == second && end == first)) {
				return segment.id;
			}
		}
		return construction::kInvalidSegment;
	}
} // namespace

// An L chain whose short leg the cut takes: the long leg stays, untouched, its door at the same place
// along it, and every wall left is on its host.
TEST_F(DrawingCutTest, ACutTakesOneLegOfAnLAndKeepsTheOther) {
	const construction::FoundationId target = blueprintFloor();
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{1.0F, 2.0F}, {3.0F, 2.0F}, {3.0F, 7.0F}}), "Wood", "Standard", target, false).committed, 2);
	const construction::SegmentId shortLeg = segmentBetween(drawing->world(), {1.0F, 2.0F}, {3.0F, 2.0F});
	const construction::SegmentId longLeg = segmentBetween(drawing->world(), {3.0F, 2.0F}, {3.0F, 7.0F});
	ASSERT_NE(shortLeg, construction::kInvalidSegment);
	ASSERT_NE(longLeg, construction::kInvalidSegment);
	const construction::OpeningId door = drawing->devCommitOpening(longLeg, 0.6F, "Door", "Regular", false);
	ASSERT_NE(door, construction::kInvalidOpening);
	const float doorAlong = drawing->world().getOpening(door)->t;

	const auto outcome =
		drawing->foundations().applyModify(target, pointsFromLanding({{0.0F, 1.0F}, {2.0F, 1.0F}, {2.0F, 3.0F}, {0.0F, 3.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	EXPECT_EQ(drawing->world().getSegment(shortLeg), nullptr);
	ASSERT_NE(drawing->world().getSegment(longLeg), nullptr);
	ASSERT_NE(drawing->world().getOpening(door), nullptr);
	EXPECT_EQ(drawing->world().getOpening(door)->segment, longLeg);
	EXPECT_EQ(drawing->world().getOpening(door)->t, doorAlong);
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
}

// A T: the bar is split at the stem. The cut takes the bar's west half and keeps the east half and the
// stem, which now meet at a corner; a window on the east half stays at the same place along it.
TEST_F(DrawingCutTest, ACutTakesOneHalfOfATsBarAndKeepsTheRest) {
	const construction::FoundationId target = blueprintFloor();
	ASSERT_EQ(drawing->devCommitWalls(pointsFromLanding({{1.0F, 5.0F}, {5.0F, 5.0F}}), "Wood", "Standard", target, false).committed, 1);
	drawing->devCommitWalls(pointsFromLanding({{3.0F, 5.0F}, {3.0F, 7.5F}}), "Wood", "Standard", target, false);
	ASSERT_EQ(drawing->world().segments().size(), 3U) << "the stem and the bar's two halves";
	const construction::SegmentId westHalf = segmentBetween(drawing->world(), {1.0F, 5.0F}, {3.0F, 5.0F});
	const construction::SegmentId eastHalf = segmentBetween(drawing->world(), {3.0F, 5.0F}, {5.0F, 5.0F});
	const construction::SegmentId stem = segmentBetween(drawing->world(), {3.0F, 5.0F}, {3.0F, 7.5F});
	ASSERT_NE(westHalf, construction::kInvalidSegment) << "the bar is split at the stem";
	ASSERT_NE(eastHalf, construction::kInvalidSegment);
	ASSERT_NE(stem, construction::kInvalidSegment);
	const construction::OpeningId window = drawing->devCommitOpening(eastHalf, 0.5F, "Window", "Regular", false);
	ASSERT_NE(window, construction::kInvalidOpening);

	const auto outcome =
		drawing->foundations().applyModify(target, pointsFromLanding({{0.0F, 4.0F}, {2.0F, 4.0F}, {2.0F, 6.0F}, {0.0F, 6.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	EXPECT_EQ(drawing->world().getSegment(westHalf), nullptr);
	EXPECT_NE(drawing->world().getSegment(eastHalf), nullptr);
	EXPECT_NE(drawing->world().getSegment(stem), nullptr);
	EXPECT_EQ(drawing->world().segments().size(), 2U);
	ASSERT_NE(drawing->world().getOpening(window), nullptr);
	EXPECT_EQ(drawing->world().getOpening(window)->t, 0.5F);
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
}

// A blueprint waiting for materials holds what a 48 m2 floor needs. Cut to 48 m2, what it holds meets the
// need, nothing drops, and the next construction pass moves it on to building: a pile on the ground the cut
// gave back holds nothing up and stays where it lies.
TEST_F(DrawingCutTest, ACutThatLeavesTheDeliveriesEnoughStartsTheBuildOnTheNextPass) {
	const construction::FoundationId target = blueprintFloor();
	ecs::StructureBlueprint&		 site = siteOf(target);
	site.phase = ecs::StructureBlueprint::BuildPhase::AwaitingMaterials;
	site.delivered = {{"Wood", requiredFor(48.0F)}};
	ASSERT_FALSE(site.materialsComplete());
	const ecs::EntityID pile = seen.world.createEntity();
	ecs::setPosition(seen.world, pile, pointFromLanding(glm::vec2{6.0F, 2.0F}));
	seen.world.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{5});
	seen.world.addComponent<ecs::Appearance>(pile, ecs::Appearance{.defName = "Wood"});

	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	EXPECT_TRUE(site.materialsComplete());
	EXPECT_TRUE(drops.empty()) << "it holds no more than the smaller floor needs";
	EXPECT_EQ(site.phase, ecs::StructureBlueprint::BuildPhase::AwaitingMaterials);

	auto& constructionSystem = seen.world.getSystem<ecs::ConstructionSystem>();
	// Two passes.
	for (std::uint32_t frame = 0; frame < 2 * ecs::ConstructionSystem::kPassUpdates; ++frame) {
		constructionSystem.update(0.016F);
	}
	EXPECT_EQ(site.phase, ecs::StructureBlueprint::BuildPhase::UnderConstruction);
	EXPECT_TRUE(seen.world.isAlive(pile));
	EXPECT_TRUE(drops.empty()) << "nothing is moved by itself";
}

// A cut on a floor being built keeps its goal tree, so the builders' claims on it stay good: the same
// umbrella, at the new site, with the spots of the smaller ring, all on what is left.
TEST_F(DrawingCutTest, ACutWhileBuildingKeepsTheSitesGoalsAndMovesTheirSpots) {
	const construction::FoundationId target = blueprintFloor();
	ecs::StructureBlueprint&		 site = siteOf(target);
	site.delivered = site.required;
	site.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
	auto& constructionSystem = seen.world.getSystem<ecs::ConstructionSystem>();
	// Two passes.
	for (std::uint32_t frame = 0; frame < 2 * ecs::ConstructionSystem::kPassUpdates; ++frame) {
		constructionSystem.update(0.016F);
	}
	const ecs::EntityID siteEntity = drawing->world().get(target)->entity;
	const auto*			umbrella = ecs::GoalTaskRegistry::Get().getGoalByDestination(siteEntity);
	ASSERT_NE(umbrella, nullptr);
	ASSERT_EQ(umbrella->status, ecs::GoalStatus::Available);
	const uint64_t	  umbrellaId = umbrella->id;
	const std::size_t spotsBefore = umbrella->builderSpots.size();

	const auto outcome = drawing->foundations().applyModify(target, pointsFromLanding({{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}), true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	const auto* followed = ecs::GoalTaskRegistry::Get().getGoalByDestination(siteEntity);
	ASSERT_NE(followed, nullptr);
	EXPECT_EQ(followed->id, umbrellaId) << "the same umbrella";
	EXPECT_LT(followed->builderSpots.size(), spotsBefore);
	EXPECT_FALSE(followed->builderSpots.empty());
	const ecs::FootprintBounds footprint{drawing->world().get(target)->ring};
	for (const world::WorldPoint& spot : followed->builderSpots) {
		EXPECT_TRUE(footprint.contains(spot)) << "spot (" << world::offset(world::test::origin(), spot).x << ", " << world::offset(world::test::origin(), spot).y << ") is off what is left";
	}
	const auto* position = seen.world.getComponent<ecs::Location>(siteEntity);
	EXPECT_EQ(followed->destinationPosition, position->point);
}

// A cut hovered on a blueprint being built, which is built before the click: the click lands as a cut on
// the built floor, a pending removal, and never as the removed piece extending it.
TEST_F(DrawingCutTest, ACutHoveredOnABlueprintBuiltBeforeTheClickPlacesARemoval) {
	const construction::FoundationId target = blueprintFloor();
	ecs::StructureBlueprint&		 site = siteOf(target);
	site.delivered = site.required;
	site.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{4.0F, 0.0F}, {4.0F, 4.0F}});
	hover({8.0F, 4.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;

	site.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	ASSERT_TRUE(drawing->world().setState(target, construction::FoundationState::Built));
	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Removal placed: the part goes once its walls are down");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding) << "the floor stays until the work is done";
	EXPECT_NE(drawing->world().pendingRemovalOf(target), construction::kInvalidRemoval);
	EXPECT_EQ(drawing->world().foundations().size(), 1U) << "no extension";
	EXPECT_EQ(drawing->world().pendingExtensionOf(target), construction::kInvalidFoundation);
}

// The cut's commit reads the target's blueprint, which the snap memo's key does not cover: a demolish order
// given after the last move refuses the cut on the next move at the same spot, and the click after it
// places no point and cuts nothing.
TEST_F(DrawingCutTest, AnOrderOnTheBlueprintAfterAMoveRefusesTheCutOnTheNext) {
	const construction::FoundationId target = blueprintFloor();
	siteOf(target).delivered = {{"Wood", 1}};
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{4.0F, 0.0F}, {4.0F, 4.0F}});
	hoverFreeform({8.0F, 4.0F});
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().refusalReason;
	const std::uint64_t evaluations = drawing->snapEvaluationCount();

	siteOf(target).demolishing = true;
	hoverFreeform({8.0F, 4.0F});
	EXPECT_EQ(drawing->snapEvaluationCount(), evaluations);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	EXPECT_EQ(drawing->status().message, "being demolished");
	place({{8.0F, 4.0F}});
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, kFloorAreaRounding);
	EXPECT_EQ(lastToast(), "Can't modify foundation: being demolished");
}

// The strip's words: counts with their plurals, openings by type in the order of their names.
TEST(DrawingCutText, CountsTheWallsAndTheOpeningsByType) {
	construction::ConstructionWorld world;
	const auto						host =
		construction::test::commitFoundation(world, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}}), "Wood");
	ASSERT_TRUE(host.ok());
	const auto wall = world.commitSegment(construction::test::landingFrame(), {1000, 1000}, {9000, 1000}, "Wood", "Standard", host.id, world.version());
	ASSERT_TRUE(wall.ok());
	construction::FoundationModifyResult cut;
	cut.subtract = true;
	cut.takenWalls = {wall.id};
	EXPECT_EQ(world_sim::cutTakesText(cut, world), "Cancels 1 wall blueprint");
	cut.takenWalls = {wall.id, wall.id};
	cut.takenOpenings = {
		world.addOpening(wall.id, 0.2F, "Window", "Wood", "Regular"),
		world.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular"),
		world.addOpening(wall.id, 0.8F, "Door", "Wood", "Regular")
	};
	EXPECT_EQ(world_sim::cutTakesText(cut, world), "Cancels 2 wall blueprints, 2 doors, 1 window");
	cut.takenOpenings.push_back(world.addOpening(wall.id, 0.65F, "SlidingDoor", "Wood", "Regular"));
	EXPECT_EQ(world_sim::cutTakesText(cut, world), "Cancels 2 wall blueprints, 2 doors, 1 sliding door, 1 window")
		<< "a name of two words reads as two";
	cut.takenOpenings.push_back(world.addOpening(wall.id, 0.35F, "XLDoor", "Wood", "Regular"));
	EXPECT_EQ(world_sim::cutTakesText(cut, world), "Cancels 2 wall blueprints, 2 doors, 1 sliding door, 1 window, 1 xl door")
		<< "a capital run reads as one word";
	cut.subtract = false;
	EXPECT_TRUE(world_sim::cutTakesText(cut, world).empty()) << "an addition takes nothing";
	EXPECT_TRUE(world_sim::cutTakesText(construction::FoundationModifyResult{.subtract = true}, world).empty());
}

// On a built floor what is built is demolished and what is not is cancelled, each list in its own clause.
TEST(DrawingCutText, ABuiltCutSaysWhatItDemolishesThenWhatItCancels) {
	construction::ConstructionWorld world;
	const auto						host =
		construction::test::commitFoundation(world, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}}), "Wood");
	ASSERT_TRUE(host.ok());
	const auto built = world.commitSegment(construction::test::landingFrame(), {1000, 1000}, {9000, 1000}, "Wood", "Standard", host.id, world.version());
	const auto alsoBuilt = world.commitSegment(construction::test::landingFrame(), {1000, 4000}, {9000, 4000}, "Wood", "Standard", host.id, world.version());
	const auto planned = world.commitSegment(construction::test::landingFrame(), {1000, 7000}, {9000, 7000}, "Wood", "Standard", host.id, world.version());
	ASSERT_TRUE(built.ok() && alsoBuilt.ok() && planned.ok());
	ASSERT_TRUE(world.setSegmentState(built.id, construction::FoundationState::Built));
	ASSERT_TRUE(world.setSegmentState(alsoBuilt.id, construction::FoundationState::Built));
	const construction::OpeningId door = world.addOpening(built.id, 0.5F, "Door", "Wood", "Regular");
	ASSERT_TRUE(world.setOpeningState(door, construction::FoundationState::Built));
	const construction::OpeningId plannedWindow = world.addOpening(alsoBuilt.id, 0.5F, "Window", "Wood", "Regular");

	construction::FoundationModifyResult cut;
	cut.subtract = true;
	cut.takenWalls = {built.id, alsoBuilt.id, planned.id};
	cut.takenOpenings = {door, plannedWindow};
	EXPECT_EQ(world_sim::cutTakesText(cut, world), "Demolishes 2 wall segments, 1 door; cancels 1 wall blueprint, 1 window");
	cut.takenWalls = {built.id};
	cut.takenOpenings = {door};
	EXPECT_EQ(world_sim::cutTakesText(cut, world), "Demolishes 1 wall segment, 1 door");
}

// The preview's input carries the scene's accent, the registry's merge distance, Alt as the
// snap had it, and the tool's own close, the near-start rescue included.
TEST_F(DrawingCloseTest, TheFeedbackInputCarriesTheAccentTheMergeDistanceAltAndTheToolsClose) {
	const cedar::Color accent{0.25F, 0.5F, 0.75F, 1.0F};
	drawing = std::make_unique<world_sim::DrawingSystem>(
		world_sim::DrawingSystem::Args{.world = &seen.world, .camera = &seen.camera, .navigation = nullptr, .accentColor = accent}
	);
	seen.camera.setZoom(kRescueZoom);
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	const glm::vec2 firstCorner{0.0F, 0.0F};
	place({firstCorner, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	const assets::PreviewStyle& style = assets::ConstructionRegistry::Get().rendering().preview;
	const auto					input = [&] {
		 return drawing->feedbackInput(style, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText, std::nullopt);
	};

	hover({4.0F, 4.0F});
	const world_sim::DrawingFeedbackInput open = input();
	EXPECT_EQ(open.accentColor.r, accent.r);
	EXPECT_EQ(open.accentColor.g, accent.g);
	EXPECT_EQ(open.accentColor.b, accent.b);
	EXPECT_EQ(open.accentColor.a, accent.a);
	EXPECT_GT(open.commonLengthMergeMeters, 0.0F);
	EXPECT_EQ(open.commonLengthMergeMeters, assets::ConstructionRegistry::Get().snapping().commonLengthMergeMeters);
	EXPECT_FALSE(open.freeform);
	EXPECT_FALSE(open.clickCloses);

	hoverFreeform(firstCorner + kPastTheCatch);
	ASSERT_TRUE(drawing->previewVerdict().closeHalo) << "the rescue reaches the pointer: " << drawing->status().message;
	const world_sim::DrawingFeedbackInput rescue = input();
	EXPECT_TRUE(rescue.freeform);
	EXPECT_NE(rescue.snap.kind, construction::SnapKind::Origin) << "the snap is off the first point";
	EXPECT_TRUE(rescue.clickCloses);
}

namespace {

	// The Rectangle tool through its input: presses and releases at screen points, as GameScene
	// hands them over. The player's drawing settings are the designed defaults: Round lengths on.
	class DrawingRectangleTest : public DrawingCloseTest {
	  protected:
		void SetUp() override {
			DrawingCloseTest::SetUp();
			world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.roundLengths = true, .showKeyGuide = true};
			drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
		}

		void pressAt(glm::vec2 screen) { drawing->handlePress(screen.x, screen.y, kViewportWidth, kViewportHeight, false); }
		void releaseAt(glm::vec2 screen) { drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, false); }
		void press(glm::vec2 meters) { pressAt(seen.screenOf(meters)); }
		void release(glm::vec2 meters) { releaseAt(seen.screenOf(meters)); }
		void clickCorner(glm::vec2 meters) {
			press(meters);
			release(meters);
		}
		void drag(glm::vec2 from, glm::vec2 to) {
			press(from);
			hover(to);
			release(to);
		}
		[[nodiscard]] std::vector<geometry::Vec2i64> onlyFoundationRing() const {
			const auto& foundations = drawing->world().foundations();
			return foundations.size() == 1 ? construction::test::millimeters(foundations.front().ring) : std::vector<geometry::Vec2i64>{};
		}
		// The only foundation there is, each corner within a place's rounding of these.
		void expectFoundation(std::initializer_list<cedar::Vec2> corners) const {
			const std::vector<geometry::Vec2i64> ring = onlyFoundationRing();
			ASSERT_EQ(ring.size(), corners.size()) << lastToast();
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				EXPECT_NEAR(static_cast<float>(ring[corner].x) / 1000.0F, corners.begin()[corner].x, ecs::test::kPlaceRoundingMeters) << corner;
				EXPECT_NEAR(static_cast<float>(ring[corner].y) / 1000.0F, corners.begin()[corner].y, ecs::test::kPlaceRoundingMeters) << corner;
			}
		}
	};

} // namespace

// The first corner is the pointer's, and the second's sides round to 0.1 m from it.
TEST_F(DrawingRectangleTest, TwoClicksCommitTheRectangleWithItsSidesRoundedFromTheFirstCorner) {
	clickCorner({2.37F, 0.83F});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(drawing->world().foundations().empty());
	clickCorner({6.41F, 4.22F});
	expectFoundation({{2.37F, 0.83F}, {6.37F, 0.83F}, {6.37F, 4.23F}, {2.37F, 4.23F}});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_TRUE(drawing->isRectangleTool()) << "the tool stays on for the next one";
}

// A rectangle drawn from the corner of a house turned from the tool, or a few centimetres off level with it (the pointer free,
// rounding off): it is placed to the millimetre as it was shown, and the two become one.
TEST_F(DrawingRectangleTest, WhatIsShownBesideAHouseIsPlaced) {
	constexpr float kDepth = 6.0F;
	for (const float degrees : {0.0F, 0.01F, 0.5F, 2.0F, -0.5F, -2.0F}) {
		for (const float off : {0.0F, 0.03F, -0.045F}) {
			SCOPED_TRACE(std::to_string(degrees) + " degrees, " + std::to_string(off) + " m off level");
			restartDrawing();
			seen.world.getSystem<ecs::ConstructionSystem>().setConstructionWorld(&drawing->world());
			world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{};
			const float turn = degrees * std::numbers::pi_v<float> / 180.0F;
			const auto	turned = [turn](float x, float y) {
				 return cedar::Vec2{x * std::cos(turn) - y * std::sin(turn), x * std::sin(turn) + y * std::cos(turn)};
			};
			builtFloor({turned(-8.0F, 0.0F), turned(0.0F, 0.0F), turned(0.0F, kDepth), turned(-8.0F, kDepth)});
			drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
			clickCorner({0.0F, 0.0F});
			hover({4.0F, kDepth + off});
			const world_sim::DrawingSnapshot shown = drawing->snapshot();
			EXPECT_TRUE(shown.verdict.valid) << shown.verdict.reason;
			world::PointRing preview;
			for (const cedar::Vec2 corner : shown.rectangleCorners) {
				preview.push_back(shown.frame.point(construction::nearestMillimeter(corner)));
			}
			clickCorner({4.0F, kDepth + off});
			ASSERT_EQ(drawing->world().foundations().size(), 2U) << lastToast();
			const construction::Foundation& placed = drawing->world().foundations().back();
			const world::Frame&				frame = drawing->world().structureFrame(placed.structure);
			ASSERT_EQ(preview.size(), 4U);
			for (std::size_t corner = 0; corner < preview.size(); ++corner) {
				EXPECT_LE(world::distanceMeters(preview[corner], frame.point(placed.ringMillimeters.at(corner))), ecs::test::kPlaceRoundingMeters) << corner;
			}
			drawing->world().setState(placed.id, construction::FoundationState::Built);
			drawing->mergeTouchingFloors();
			ASSERT_EQ(drawing->world().foundations().size(), 1U);
			EXPECT_EQ(drawing->world().foundations().front().ringMillimeters.size(), 4U);
		}
	}
}

// A house square to the tool and one turned from it, 5 m apart. What Modify adds to the first, its points put about where a
// square one's would be, takes the second's edge. Turned the least and the most two houses can be, and not at all.
TEST_F(DrawingRectangleTest, WhatIsAddedBesideATurnedHouseJoinsIt) {
	constexpr float kDepth = 6.0F;
	for (const float degrees : {0.0F, 0.01F, 0.5F, 1.0F, 2.0F, -0.5F, -2.0F}) {
		SCOPED_TRACE(degrees);
		restartDrawing();
		seen.world.getSystem<ecs::ConstructionSystem>().setConstructionWorld(&drawing->world());
		const construction::FoundationId west = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, kDepth}, {0.0F, kDepth}});
		const float						 turn = degrees * std::numbers::pi_v<float> / 180.0F;
		const auto						 turned = [turn](float x, float y) {
			  return cedar::Vec2{13.0F + x * std::cos(turn) - y * std::sin(turn), x * std::sin(turn) + y * std::cos(turn)};
		};
		builtFloor({turned(0.0F, 0.0F), turned(5.0F, 0.0F), turned(5.0F, kDepth), turned(0.0F, kDepth)});
		drawing->activateModifyTool(west);
		for (const glm::vec2 point : {glm::vec2{8.0F, 0.0F}, glm::vec2{13.0F, 0.0F}, glm::vec2{13.0F, kDepth}, glm::vec2{8.0F, kDepth}}) {
			hover(point);
			EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
			click(point);
		}
		ASSERT_EQ(drawing->world().foundations().size(), 3U) << lastToast();
		drawing->world().setState(drawing->world().foundations().back().id, construction::FoundationState::Built);
		drawing->mergeTouchingFloors();
		EXPECT_EQ(drawing->world().foundations().size(), 1U);
	}
}

TEST_F(DrawingRectangleTest, ADragCommitsTheRectangle) {
	drag({2.0F, 1.0F}, {6.0F, 4.0F});
	expectFoundation({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}});
	EXPECT_EQ(drawing->status().pointCount, 0);
}

// The press places the first corner, before any release; within doubleClickDistancePx of its
// press, the release is a click and the corner waits.
TEST_F(DrawingRectangleTest, APressReleasedInPlaceIsTheFirstClick) {
	const float		threshold = assets::ConstructionRegistry::Get().snapping().doubleClickDistancePx;
	const glm::vec2 corner = seen.screenOf({2.0F, 1.0F});
	pressAt(corner);
	EXPECT_EQ(drawing->status().pointCount, 1) << "the corner shows on the press";
	releaseAt(corner + glm::vec2{threshold, 0.0F});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(drawing->world().foundations().empty());
	EXPECT_TRUE(toasts.empty()) << "a click tries no rectangle: " << lastToast();
	clickCorner({6.0F, 4.0F});
	expectFoundation({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}});
}

// GameScene hands the tool no press that lands on the interface, so the release that follows
// ends no press: it places no corner, and with a corner waiting it commits nothing.
TEST_F(DrawingRectangleTest, AReleaseWhosePressTheToolNeverSawDoesNothing) {
	release({6.0F, 4.0F});
	EXPECT_EQ(drawing->status().pointCount, 0);
	clickCorner({2.0F, 1.0F});
	release({6.0F, 4.0F});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(drawing->world().foundations().empty());
}

// A drag released over the interface or outside the window commits nothing, and the corner its
// press placed waits for a later click, as a corner placed before the press does.
TEST_F(DrawingRectangleTest, AReleaseOffTheWorldKeepsTheFirstCorner) {
	press({2.0F, 1.0F});
	hover({6.0F, 4.0F});
	drawing->cancelPress();
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_FALSE(drawing->hasPendingPress());
	EXPECT_TRUE(drawing->world().foundations().empty());
	clickCorner({6.0F, 4.0F});
	expectFoundation({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}});

	clickCorner({10.0F, 1.0F});
	press({14.0F, 4.0F});
	drawing->cancelPress();
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_EQ(drawing->world().foundations().size(), 1U);
}

// Right after the first click the pointer is on the first corner, and a second corner level with
// it in one axis spans nothing: there is no rectangle, so nothing reads refused, and a release
// there places nothing and says nothing, by click or by a short drag that rounds back onto it.
TEST_F(DrawingRectangleTest, LevelCornersMakeNoRectangleSilently) {
	clickCorner({2.0F, 1.0F});
	for (const glm::vec2 level : {glm::vec2{2.0F, 1.0F}, glm::vec2{6.0F, 1.0F}, glm::vec2{2.0F, 4.0F}}) {
		SCOPED_TRACE(::testing::Message() << level.x << ", " << level.y);
		hover(level);
		EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
		EXPECT_TRUE(drawing->status().message.empty()) << drawing->status().message;
		EXPECT_TRUE(drawing->previewVerdict().valid);
		clickCorner(level);
		EXPECT_EQ(drawing->status().pointCount, 1);
	}
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	// Released 0.625 m on, past the click distance: a side that rounds to 0.6 m, and no depth.
	const glm::vec2 corner = seen.screenOf({1.6F, 1.0F});
	pressAt(corner);
	ASSERT_EQ(drawing->status().pointCount, 1);
	releaseAt(corner + glm::vec2{1.25F * assets::ConstructionRegistry::Get().snapping().doubleClickDistancePx, 0.0F});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(drawing->world().foundations().empty());
	EXPECT_TRUE(toasts.empty()) << lastToast();
}

// Past doubleClickDistancePx, and well inside twice it, a release ends a drag: the rectangle it
// spans, too small here, is tried and refused.
TEST_F(DrawingRectangleTest, AReleaseFourToEightPixelsFromThePressIsADrag) {
	const float		threshold = assets::ConstructionRegistry::Get().snapping().doubleClickDistancePx;
	const glm::vec2 corner = seen.screenOf({2.0F, 1.0F});
	const glm::vec2 released = corner + glm::vec2{threshold, threshold} * 1.1F;
	ASSERT_GT(glm::length(released - corner), threshold);
	ASSERT_LT(glm::length(released - corner), 2.0F * threshold);
	drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, true);
	drawing->handleClick(released.x, released.y, kViewportWidth, kViewportHeight, true);
	ASSERT_EQ(toasts.size(), 1U) << "the drag tried its rectangle";
	EXPECT_EQ(toasts.back().first, "Cannot place");
}

// Alt places the first corner at the pointer; the second's sides round from it.
TEST_F(DrawingRectangleTest, AltOnTheFirstPressPlacesTheRawPointer) {
	const glm::vec2 raw{2.3F, 0.8F};
	const glm::vec2 corner = seen.screenOf(raw);
	drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, true);
	drawing->handleClick(corner.x, corner.y, kViewportWidth, kViewportHeight, true);
	clickCorner({6.0F, 4.0F});
	expectFoundation({{raw.x, raw.y}, {6.0F, raw.y}, {6.0F, 4.0F}, {raw.x, 4.0F}});
}

TEST_F(DrawingRectangleTest, OnlyTheRectangleToolTakesAPress) {
	const glm::vec2 corner = seen.screenOf({2.0F, 1.0F});
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	EXPECT_FALSE(drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false));
	drawing->activateWallTool();
	EXPECT_FALSE(drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false));
	EXPECT_EQ(drawing->status().pointCount, 0);
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	EXPECT_TRUE(drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false));
}

TEST_F(DrawingRectangleTest, EscDropsTheFirstCornerAndASecondEscExits) {
	clickCorner({2.0F, 1.0F});
	ASSERT_EQ(drawing->status().pointCount, 1);
	drawing->cancel();
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_TRUE(drawing->isRectangleTool());
	drawing->cancel();
	EXPECT_FALSE(drawing->isActive());
	EXPECT_TRUE(drawing->world().foundations().empty());
}

// A right release reaches cancel(), as Esc does (toolPointerAction). Mid-drag it drops the
// corner the press placed, and the left release that ends the drag commits nothing.
TEST_F(DrawingRectangleTest, CancelMidDragDropsTheCornerAndTheReleaseCommitsNothing) {
	press({2.0F, 1.0F});
	hover({6.0F, 4.0F});
	drawing->cancel();
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_FALSE(drawing->hasPendingPress());
	EXPECT_TRUE(drawing->isRectangleTool());
	release({6.0F, 4.0F});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_TRUE(drawing->world().foundations().empty());
}

// The next click after Backspace places a first corner again, not the second.
TEST_F(DrawingRectangleTest, BackspaceDropsTheFirstCorner) {
	clickCorner({2.0F, 1.0F});
	EXPECT_TRUE(drawing->removeLastPoint());
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_TRUE(drawing->isRectangleTool());
	clickCorner({6.0F, 4.0F});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(drawing->world().foundations().empty());
}

// What placed either corner reaches the preview's plan, which rings an existing corner or edge: the
// freeform tool's adjacency snaps catch both corners before the rounding.
TEST_F(DrawingRectangleTest, TheFeedbackKnowsWhatPlacedTheCorner) {
	builtFloor({{20.0F, 0.0F}, {24.0F, 0.0F}, {24.0F, 4.0F}, {20.0F, 4.0F}});
	const assets::PreviewStyle style;
	const auto				   kindAt = [&](glm::vec2 meters, bool freeform) {
		  const glm::vec2 screen = seen.screenOf(meters);
		  drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform);
		  return drawing->feedbackInput(style, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText, std::nullopt).rectangleSnap;
	};
	EXPECT_EQ(kindAt({6.3F, 0.8F}, false), construction::RectangleSnapKind::None) << "the first corner: the pointer";
	EXPECT_EQ(kindAt({20.1F, 0.1F}, false), construction::RectangleSnapKind::Vertex);
	EXPECT_EQ(kindAt({22.3F, -0.1F}, false), construction::RectangleSnapKind::Edge);
	clickCorner({12.0F, 9.0F});
	ASSERT_EQ(drawing->status().pointCount, 1);
	EXPECT_EQ(kindAt({6.3F, 0.8F}, false), construction::RectangleSnapKind::Rounded);
	EXPECT_EQ(kindAt({20.1F, 0.1F}, false), construction::RectangleSnapKind::Vertex) << "the second corner too";
	EXPECT_EQ(kindAt({22.3F, -0.1F}, false), construction::RectangleSnapKind::Edge);
	EXPECT_EQ(kindAt({6.3F, 0.8F}, true), construction::RectangleSnapKind::None);
	EXPECT_EQ(kindAt({6.3F, 0.8F}, false), construction::RectangleSnapKind::Rounded) << "from the snap memo";
}

namespace {

	// The Build menu's Foundation entry and the strip's tool picker, with the Drawing Settings' foundation
	// tool at its default, Rectangle.
	class DrawingFoundationPickTest : public DrawingCloseTest {
	  protected:
		static assets::DrawingMode& modeSetting() { return world_sim::UserSettings::Get().drawing.foundationMode; }

		// What Build > Foundation does.
		void pickFoundationEntry() { drawing->pickAreaTool(drawing->foundations(), modeSetting()); }
	};

} // namespace

TEST_F(DrawingFoundationPickTest, TheFoundationEntryOpensTheToolTheSettingNames) {
	pickFoundationEntry();
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Rectangle) << "the default";
	drawing->deactivate();
	modeSetting() = assets::DrawingMode::Freeform;
	pickFoundationEntry();
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Freeform) << "as a preset or the file left it";
}

// The strip's card writes the setting, even for the tool already on (a preset may have named the other
// since); activating a tool directly does not.
TEST_F(DrawingFoundationPickTest, AfterPickingFreeformTheFoundationEntryOpensFreeform) {
	pickFoundationEntry();
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Freeform);
	modeSetting() = assets::DrawingMode::Rectangle;
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	EXPECT_EQ(modeSetting(), assets::DrawingMode::Freeform) << "the card for the tool already on";
	drawing->deactivate();
	drawing->activateWallTool();
	drawing->deactivate();
	pickFoundationEntry();
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Freeform);
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	drawing->deactivate();
	EXPECT_EQ(modeSetting(), assets::DrawingMode::Freeform) << "activating a tool leaves the setting alone";
}

// Back from Settings, a foundation tool with nothing placed becomes the one a preset named; one with a
// corner or a point keeps its shape and its tool.
TEST_F(DrawingFoundationPickTest, AToolWithNothingPlacedFollowsTheSettingAndOneWithAShapeKeepsIt) {
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	modeSetting() = assets::DrawingMode::Freeform;
	drawing->followModeSetting();
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Freeform);

	place({{0.0F, 0.0F}, {6.0F, 0.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	modeSetting() = assets::DrawingMode::Rectangle;
	drawing->followModeSetting();
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Freeform);
	EXPECT_EQ(drawing->status().pointCount, 2);

	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	const glm::vec2 corner = seen.screenOf({2.0F, 1.0F});
	drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false);
	drawing->handleClick(corner.x, corner.y, kViewportWidth, kViewportHeight, false);
	ASSERT_EQ(drawing->status().pointCount, 1);
	modeSetting() = assets::DrawingMode::Freeform;
	drawing->followModeSetting();
	EXPECT_TRUE(drawing->isRectangleTool()) << "the first corner keeps its tool";
	EXPECT_EQ(drawing->status().pointCount, 1);

	drawing->deactivate();
	drawing->activateWallTool();
	drawing->followModeSetting();
	EXPECT_TRUE(drawing->status().wall) << "only a foundation tool follows";
}

// The setting is Freeform by the time the button comes up, and Freeform takes a release for a click.
TEST_F(DrawingFoundationPickTest, TheReleaseOfAPressWhoseShapeWasDroppedPlacesNothing) {
	const glm::vec2 held = seen.screenOf({4.0F, 4.0F});
	for (const bool byBackspace : {false, true}) {
		SCOPED_TRACE(byBackspace ? "Backspace" : "Esc");
		drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
		const glm::vec2 corner = seen.screenOf({-4.0F, -4.0F});
		drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, true);
		drawing->handleClick(corner.x, corner.y, kViewportWidth, kViewportHeight, true);
		ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
		modeSetting() = assets::DrawingMode::Freeform;
		drawing->handlePress(held.x, held.y, kViewportWidth, kViewportHeight, true);
		ASSERT_TRUE(byBackspace ? drawing->removeLastPoint() : drawing->cancel());
		ASSERT_EQ(drawing->status().mode, assets::DrawingMode::Freeform);
		drawing->handleClick(held.x, held.y, kViewportWidth, kViewportHeight, true);
		EXPECT_EQ(drawing->status().pointCount, 0) << "the held press's release";
		drawing->handleClick(held.x, held.y, kViewportWidth, kViewportHeight, true);
		EXPECT_EQ(drawing->status().pointCount, 1) << "a click of its own";
		drawing->deactivate();
	}
}

// The release never came, over the interface say.
TEST_F(DrawingFoundationPickTest, AClickAfterADroppedPressWasLetGoElsewherePlacesAPoint) {
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	const glm::vec2 corner = seen.screenOf({-4.0F, -4.0F});
	drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, true);
	modeSetting() = assets::DrawingMode::Freeform;
	ASSERT_TRUE(drawing->cancel());
	drawing->leftButtonUp();
	place({{4.0F, 4.0F}});
	EXPECT_EQ(drawing->status().pointCount, 1);
}

// The tool that kept its shape takes the setting's once the shape ends, however it ends.
TEST_F(DrawingFoundationPickTest, AToolWhoseShapeEndsFollowsTheSetting) {
	const auto placeCorner = [&](glm::vec2 meters) {
		const glm::vec2 corner = seen.screenOf(meters);
		drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, true);
		drawing->handleClick(corner.x, corner.y, kViewportWidth, kViewportHeight, true);
	};
	const auto cancel = [&] { drawing->cancel(); };
	const auto removePoint = [&] { drawing->removeLastPoint(); };
	const std::vector<std::tuple<const char*, assets::DrawingMode, std::function<void()>>> ends{
		{"a freeform shape committed",
		 assets::DrawingMode::Freeform,
		 [&] {
			 place({{6.0F, 0.0F}, {6.0F, 6.0F}, {0.0F, 6.0F}});
			 click({0.0F, 0.0F});
			 EXPECT_EQ(drawing->world().foundations().size(), 1U) << lastToast();
		 }},
		{"a rectangle committed",
		 assets::DrawingMode::Rectangle,
		 [&] {
			 placeCorner({-4.0F, -4.0F});
			 EXPECT_EQ(drawing->world().foundations().size(), 2U) << lastToast();
		 }},
		{"a freeform shape cancelled", assets::DrawingMode::Freeform, cancel},
		{"a rectangle's corner cancelled", assets::DrawingMode::Rectangle, cancel},
		{"a freeform shape's last point removed", assets::DrawingMode::Freeform, removePoint},
		{"a rectangle's corner removed", assets::DrawingMode::Rectangle, removePoint},
	};
	for (const auto& [what, tool, end] : ends) {
		SCOPED_TRACE(what);
		const bool freeform = tool == assets::DrawingMode::Freeform;
		drawing->pickAreaTool(drawing->foundations(), tool);
		if (freeform) {
			place({{0.0F, 0.0F}});
		} else {
			placeCorner({-10.0F, -10.0F});
		}
		ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
		const assets::DrawingMode set = freeform ? assets::DrawingMode::Rectangle : assets::DrawingMode::Freeform;
		modeSetting() = set;
		end();
		EXPECT_EQ(drawing->status().pointCount, 0);
		EXPECT_EQ(drawing->status().mode, set);
		drawing->deactivate();
	}
}

// Switching tools drops the shape in progress, as the prototype's tool buttons do; picking the
// tool already on keeps it.
TEST_F(DrawingFoundationPickTest, ThePickerSwitchesToolsAndDropsTheShapeInProgress) {
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	const glm::vec2 corner = seen.screenOf({2.0F, 1.0F});
	drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false);
	drawing->handleClick(corner.x, corner.y, kViewportWidth, kViewportHeight, false);
	ASSERT_EQ(drawing->status().pointCount, 1);
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	EXPECT_EQ(drawing->status().pointCount, 1) << "the same tool keeps its corner";

	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Freeform);
	EXPECT_EQ(drawing->status().pointCount, 0);
	place({{0.0F, 0.0F}, {6.0F, 0.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	EXPECT_EQ(drawing->status().pointCount, 2);

	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	EXPECT_TRUE(drawing->isRectangleTool());
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_TRUE(drawing->world().foundations().empty());
}

// Each refused rectangle previews red with the strip's reason, and its release commits nothing
// and toasts that reason; the corner waits. The preview's verdict is what the release does.
TEST_F(DrawingRectangleTest, ARefusedRectanglePreviewsRedAndDoesNotCommit) {
	builtFloor({{20.0F, 0.0F}, {24.0F, 0.0F}, {24.0F, 4.0F}, {20.0F, 4.0F}});
	const struct {
		const char* what;
		glm::vec2	first;
		glm::vec2	second;
	} refused[] = {
		{"too small", {0.0F, 0.0F}, {1.0F, 1.0F}},
		{"over a building", {18.0F, 1.0F}, {22.0F, 3.0F}},
		{"onto unexplored ground", {30.0F, 0.0F}, {50.0F, 5.0F}},
	};
	for (const auto& rectangle : refused) {
		SCOPED_TRACE(rectangle.what);
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
		clickCorner(rectangle.first);
		ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
		hover(rectangle.second);
		EXPECT_FALSE(drawing->previewVerdict().valid);
		EXPECT_FALSE(drawing->previewVerdict().closeHalo);
		EXPECT_FALSE(drawing->status().valid);
		const std::string shown = drawing->status().message;
		EXPECT_FALSE(shown.empty());
		EXPECT_EQ(drawing->previewVerdict().refusalReason, shown) << "beside the pointer";
		const std::size_t toastsBefore = toasts.size();
		clickCorner(rectangle.second);
		EXPECT_EQ(drawing->world().foundations().size(), 1U);
		EXPECT_EQ(drawing->status().pointCount, 1);
		ASSERT_EQ(toasts.size(), toastsBefore + 1);
		EXPECT_EQ(toasts.back().second, shown);
	}
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
	clickCorner({0.0F, 0.0F});
	hover({4.0F, 3.0F});
	EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->status().message;
	EXPECT_FALSE(drawing->previewVerdict().closeHalo) << "a rectangle closes onto no first point";
	EXPECT_TRUE(drawing->status().valid);
	clickCorner({4.0F, 3.0F});
	EXPECT_EQ(drawing->world().foundations().size(), 2U) << lastToast();
}

namespace {

	// The strip reads what the preview reads: three corners of a 6 by 3 m rectangle placed and
	// the pointer on the fourth, with every helper off, so nothing closes the shape.
	class DrawingStripVerdictTest : public DrawingCloseTest {
	  protected:
		void SetUp() override {
			DrawingCloseTest::SetUp();
			world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{};
		}
		void expectTheStripReadsThePreview() {
			const world_sim::DrawingStatus status = drawing->status();
			EXPECT_TRUE(status.valid) << status.message;
			EXPECT_TRUE(status.message.empty()) << status.message;
			EXPECT_EQ(status.valid, drawing->previewVerdict().valid);
		}

		static constexpr glm::vec2 kThreeCorners[] = {{0.0F, 0.0F}, {6.0F, 0.0F}, {6.0F, 3.0F}};
		static constexpr glm::vec2 kFourthCorner{0.0F, 3.0F};
	};

} // namespace

// WOR-973: the three placed points alone make a 26.6 degree corner, but the band to the pointer
// is valid and the click places a point, so the strip reads valid.
TEST_F(DrawingStripVerdictTest, AFreeformStripReadsThePointNotTheOpenShape) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({kThreeCorners[0], kThreeCorners[1], kThreeCorners[2]});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform(kFourthCorner);
	expectTheStripReadsThePreview();
}

// After each click the pointer rests where it placed the point: nothing is proposed yet, so
// nothing reads refused, and a click there places nothing and says nothing. With Round lengths
// on, as a new player has it, the point placed is the pointer's rounded a few centimeters along,
// and the pointer's own spot, that close to it, is still no proposal; with Alt, the point is the
// pointer's.
TEST_F(DrawingStripVerdictTest, AFreeformPointerOnThePointJustPlacedProposesNothing) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.roundLengths = true, .showKeyGuide = true};
	for (const bool freeform : {false, true}) {
		SCOPED_TRACE(::testing::Message() << "Alt " << freeform);
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
		for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{6.03F, 0.02F}, glm::vec2{6.04F, 3.03F}}) {
			const glm::vec2 screen = seen.screenOf(corner);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform);
			const int placed = drawing->status().pointCount;
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform);
			expectTheStripReadsThePreview();
			EXPECT_FALSE(drawing->snapshot().verdict.proposed);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform);
			EXPECT_EQ(drawing->status().pointCount, placed);
		}
		EXPECT_EQ(drawing->status().pointCount, 3);
		EXPECT_TRUE(toasts.empty()) << lastToast();
	}
}

// The rest silences only a too-close refusal. With angle steps and Round lengths on, a pointer at
// (9.97, 1), 10.02 m away, lands the second point at (10, 0) on the 0 degree step; the still pointer then snaps to
// (10, 1), a valid point on the 90 degree step, which the strip reads valid and the click places.
// Alt leaves the pointer where it is, with the same result.
TEST_F(DrawingStripVerdictTest, AFreeformPointerRestingOnAValidSnappedPointProposesItAndTheClickPlacesIt) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.angleSteps = true, .roundLengths = true, .showKeyGuide = true};
	for (const bool freeform : {false, true}) {
		SCOPED_TRACE(::testing::Message() << "Alt " << freeform);
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
		const glm::vec2 origin{0.0F, 0.0F};
		const glm::vec2 pointer{9.97F, 1.0F};
		ASSERT_TRUE(click(origin));
		ASSERT_TRUE(click(pointer));
		ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();

		const glm::vec2 screen = seen.screenOf(pointer);
		drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform);
		expectTheStripReadsThePreview();
		ASSERT_TRUE(drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform));
		EXPECT_EQ(drawing->status().pointCount, 3) << lastToast();
		EXPECT_NEAR(drawing->status().areaSquareMeters, 5.0F, kFloorAreaRounding);
	}
}

// The rest belongs to the point just placed, so once that point is removed the same pointer is
// judged afresh and its too-close refusal shows.
TEST_F(DrawingStripVerdictTest, AfterBackspaceTheRestNoLongerHidesATooCloseRefusal) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.roundLengths = true, .showKeyGuide = true};
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	ASSERT_TRUE(click({0.0F, 0.0F}));
	ASSERT_TRUE(click({0.46F, 0.0F})); // rounds to 0.5 m, the closest a point may be
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	ASSERT_TRUE(drawing->removeLastPoint());
	hoverFreeform({0.46F, 0.0F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_FALSE(drawing->status().message.empty());
}

// Modify rests as the Freeform tool does: after each click, the pointer still on the point just
// placed proposes nothing, the strip and the reason beside the cursor refuse nothing, and a click
// there places nothing and says nothing. A move of a few centimeters brings the too-close refusal
// back, with its toast.
TEST_F(DrawingStripVerdictTest, AModifyPointerOnThePointJustPlacedProposesNothing) {
	const construction::FoundationId target = blueprintFloor();
	const glm::vec2					 corners[] = {{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}};
	for (const bool subtract : {false, true}) {
		SCOPED_TRACE(subtract ? "Subtract" : "Add");
		toasts.clear();
		drawing->activateModifyTool(target);
		drawing->setSubtractToggle(subtract);
		for (const glm::vec2 corner : corners) {
			const glm::vec2 screen = seen.screenOf(corner);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			const int placed = drawing->status().pointCount;
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			expectTheStripReadsThePreview();
			EXPECT_TRUE(drawing->previewVerdict().refusalReason.empty()) << drawing->previewVerdict().refusalReason;
			EXPECT_FALSE(drawing->snapshot().verdict.proposed);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			EXPECT_EQ(drawing->status().pointCount, placed);
		}
		ASSERT_EQ(drawing->status().pointCount, 3);
		EXPECT_TRUE(toasts.empty()) << lastToast();

		const glm::vec2 nudged = corners[2] + glm::vec2{0.2F, 0.0F};
		hoverFreeform(nudged);
		EXPECT_FALSE(drawing->status().valid);
		EXPECT_EQ(drawing->status().message, "points too close");
		EXPECT_TRUE(drawing->snapshot().verdict.proposed);
		const glm::vec2 screen = seen.screenOf(nudged);
		drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		EXPECT_EQ(drawing->status().pointCount, 3);
		EXPECT_EQ(lastToast(), "Can't modify foundation: points too close");
	}
}

// The click that places an extension on a built foundation leaves Modify on it, which then takes no
// other change: the pointer still where it clicked proposes nothing, and a move says why.
TEST_F(DrawingStripVerdictTest, AModifyPointerRestingWhereItPlacedAnExtensionProposesNothing) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}, {8.0F, 6.0F}});
	const std::string placed = "Extension placed: merges into the foundation once built";
	ASSERT_EQ(lastToast(), placed);

	hoverFreeform({8.0F, 6.0F});
	expectTheStripReadsThePreview();
	EXPECT_TRUE(drawing->previewVerdict().refusalReason.empty()) << drawing->previewVerdict().refusalReason;
	EXPECT_FALSE(drawing->snapshot().verdict.proposed);
	click({8.0F, 6.0F});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(lastToast(), placed);

	hoverFreeform({8.0F, 6.2F});
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "finish the pending extension first");
	EXPECT_EQ(drawing->status().message, "finish the pending extension first");
	EXPECT_TRUE(drawing->snapshot().verdict.proposed);
}

// The extension runs from one side of a chunk border to the other. Its points gone, the next move takes
// the tool's frame to the pointer's chunk, and the pointer still rests where it clicked.
TEST_F(DrawingStripVerdictTest, AModifyPointerRestingWhereItPlacedAnExtensionAcrossAChunkBorderProposesNothing) {
	const construction::FoundationId target = builtFloor({{-4.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 8.0F}, {-4.0F, 8.0F}});
	ASSERT_NE(ecs::test::fromLanding(-2.0F, 8.0F).chunk(), ecs::test::fromLanding(2.0F, 8.0F).chunk());
	drawing->activateModifyTool(target);
	place({{-2.0F, 8.0F}, {-2.0F, 12.0F}, {2.0F, 12.0F}, {2.0F, 8.0F}});
	const std::string placed = "Extension placed: merges into the foundation once built";
	ASSERT_EQ(lastToast(), placed);

	hoverFreeform({2.0F, 8.0F});
	expectTheStripReadsThePreview();
	EXPECT_TRUE(drawing->previewVerdict().refusalReason.empty()) << drawing->previewVerdict().refusalReason;
	EXPECT_FALSE(drawing->snapshot().verdict.proposed);
	click({2.0F, 8.0F});
	EXPECT_EQ(lastToast(), placed);

	hoverFreeform({2.0F, 8.2F});
	EXPECT_EQ(drawing->previewVerdict().refusalReason, "finish the pending extension first");
	EXPECT_TRUE(drawing->snapshot().verdict.proposed);
}

// The rest silences only the refusal of being on what was just placed. Angle steps turn the pointer
// at 83 degrees from (20, 0) onto 90, so the point lands at (20, 34), inside the seen disc; the still
// pointer then snaps a 4.1 m step east from it, out of the disc, and that refusal shows.
TEST_F(DrawingStripVerdictTest, AFreeformPointerRestingWhereItsSnapIsUnexploredReadsTheRefusal) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.angleSteps = true, .roundLengths = true};
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	const glm::vec2 pointer{24.14F, 33.75F};
	ASSERT_TRUE(click({20.0F, 0.0F}));
	ASSERT_TRUE(click(pointer));
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	ASSERT_TRUE(toasts.empty()) << lastToast();
	hover(pointer);
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "the area is unexplored");
	EXPECT_TRUE(drawing->snapshot().verdict.proposed);
	ASSERT_TRUE(click(pointer));
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_TRUE(lastToastSaysUnexplored()) << lastToast();
}

// The rest silences only the refusal of being on what was just placed. The chain runs (22, 25),
// (22, 0), (20, 0), and a pointer 1.7 m east of the line up from (20, 0) places its point on that
// line; the still pointer then snaps east of the point, close beside the first edge, and that
// refusal shows.
TEST_F(DrawingStripVerdictTest, AFreeformPointerRestingWhereItsSnapCrowdsAnEarlierEdgeReadsTheRefusal) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.angleSteps = true, .roundLengths = true};
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	const glm::vec2 pointer{21.7F, 20.0F};
	ASSERT_TRUE(click({22.0F, 25.0F}));
	ASSERT_TRUE(click({22.0F, 0.0F}));
	ASSERT_TRUE(click({20.0F, 0.0F}));
	ASSERT_TRUE(click(pointer));
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	ASSERT_TRUE(toasts.empty()) << lastToast();
	hover(pointer);
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "edges too close");
	EXPECT_TRUE(drawing->snapshot().verdict.proposed);
	ASSERT_TRUE(click(pointer));
	EXPECT_EQ(drawing->status().pointCount, 4);
	EXPECT_EQ(lastToast(), "Invalid point: " + drawing->status().message);
}

// The trial outline draws once the click would commit: the pointer back on the edge after a point off it.
TEST_F(DrawingStripVerdictTest, AModifyPointerOnTheEdgeDrawsTheTrialOutline) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	hoverFreeform({12.0F, 6.0F});
	EXPECT_FALSE(drawing->pointerPreview().trialOutline);
	EXPECT_NEAR(drawing->status().areaSquareMeters, 64.0F, kFloorAreaRounding) << "the target's own area until then";
	hoverFreeform({8.0F, 6.0F});
	EXPECT_TRUE(drawing->pointerPreview().trialOutline);
}

// The rest ends for good when the pointer leaves the point: back on it, the refusal shows.
TEST_F(DrawingStripVerdictTest, APointerThatLeavesThePointJustPlacedAndComesBackReadsTheRefusal) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({kThreeCorners[0], kThreeCorners[1]});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	hoverFreeform(kThreeCorners[2]);
	hoverFreeform(kThreeCorners[1]);
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "points too close");
}

TEST_F(DrawingStripVerdictTest, AWallStripReadsThePreview) {
	builtFloor({{-10.0F, -10.0F}, {10.0F, -10.0F}, {10.0F, 10.0F}, {-10.0F, 10.0F}});
	drawing->activateWallTool();
	place({kThreeCorners[0], kThreeCorners[1], kThreeCorners[2]});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform(kFourthCorner);
	expectTheStripReadsThePreview();
}

TEST_F(DrawingStripVerdictTest, AModifyStripReadsThePreview) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform({8.0F, 6.0F});
	expectTheStripReadsThePreview();
	EXPECT_EQ(world_sim::statusHint(drawing->status()).text, "Click the edge to finish");
}

namespace {

	// The pointer leaves the tool (GameScene pauses it) and comes back (the next move resumes it).
	// The Rectangle tool's input and the designed default settings, with a wall host 40 by 30 m.
	class DrawingPauseTest : public DrawingRectangleTest {
	  protected:
		void hostWalls() { builtFloor({{-20.0F, -15.0F}, {20.0F, -15.0F}, {20.0F, 15.0F}, {-20.0F, 15.0F}}); }

		// A left release on the world as GameScene hands it to the tool on: the wall double-click
		// decides whether it is a click or the end of the chain.
		void releaseWithTool(glm::vec2 meters, double timeSeconds) {
			const glm::vec2	   screen = seen.screenOf(meters);
			const auto&		   snapping = assets::ConstructionRegistry::Get().snapping();
			const std::optional<world_sim::ToolKind> tool = drawing->activeTool();
			ASSERT_TRUE(tool.has_value());
			const world_sim::ReleaseAction action = doubleClick.release(
				{.timeSeconds = timeSeconds, .position = screen},
				*tool,
				{.seconds = snapping.doubleClickSeconds, .pixels = snapping.doubleClickDistancePx}
			);
			if (action == world_sim::ReleaseAction::EndChain) {
				drawing->finishChain();
			} else {
				releaseAt(screen);
			}
		}

		// Nothing the pointer proposed shows: no halo, no red marker, no Modify reason, nothing drawn
		// that follows the pointer, and the strip refuses nothing, so it shows the tool's hint.
		void expectNothingProposed() {
			const world_sim::DrawingSystem::PreviewVerdict verdict = drawing->previewVerdict();
			EXPECT_TRUE(verdict.valid);
			EXPECT_FALSE(verdict.closeHalo);
			EXPECT_FALSE(verdict.markerInvalid);
			EXPECT_TRUE(verdict.refusalReason.empty()) << verdict.refusalReason;
			const world_sim::DrawingSystem::PointerPreview preview = drawing->pointerPreview();
			EXPECT_FALSE(preview.snapFeedback);
			EXPECT_FALSE(preview.trialOutline);
			EXPECT_FALSE(preview.openingGhost);
			EXPECT_TRUE(drawing->status().message.empty()) << drawing->status().message;
		}

		// Everything the strip and the preview read, to compare a frame before a pause with one after.
		[[nodiscard]] std::string proposal() const {
			const world_sim::DrawingStatus							 status = drawing->status();
			const world_sim::DrawingSystem::PreviewVerdict verdict = drawing->previewVerdict();
			const world_sim::DrawingSystem::PointerPreview preview = drawing->pointerPreview();
			std::ostringstream										 out;
			out << "strip " << status.valid << " '" << status.message << "' points " << status.pointCount << " area "
				<< status.areaSquareMeters << " delta " << status.areaDeltaSquareMeters << " segment " << status.segmentLengthMeters
				<< " total " << status.totalLengthMeters << "; preview " << verdict.valid << verdict.closeHalo << verdict.markerInvalid
				<< verdict.trialOutlineValid << " '" << verdict.refusalReason << "' drawn " << preview.snapFeedback << preview.trialOutline
				<< preview.openingGhost;
			return out.str();
		}

		world_sim::WallDoubleClick doubleClick;
	};

} // namespace

// Each tool with the pointer on a refused spot, then paused: the refusal goes with the pointer, and
// so do the snap feedback, Modify's trial outline, and the opening ghost.
TEST_F(DrawingPauseTest, APausedToolProposesNothing) {
	{
		SCOPED_TRACE("Modify");
		const construction::FoundationId target = blueprintFloor();
		drawing->activateModifyTool(target);
		place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 5.0F}});
		hoverFreeform({8.0F, 5.0F});
		ASSERT_TRUE(drawing->pointerPreview().trialOutline) << lastToast();
		hoverFreeform({6.0F, 6.0F});
		ASSERT_FALSE(drawing->status().valid);
		drawing->pause();
		expectNothingProposed();
		EXPECT_TRUE(drawing->status().valid);
	}
	{
		SCOPED_TRACE("Freeform");
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
		click(kSeenPoint);
		hover(kUnseenPoint);
		ASSERT_FALSE(drawing->status().valid);
		ASSERT_TRUE(drawing->pointerPreview().snapFeedback);
		drawing->pause();
		expectNothingProposed();
		EXPECT_TRUE(drawing->status().valid);
	}
	{
		SCOPED_TRACE("Rectangle");
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
		clickCorner({0.0F, 0.0F});
		hover({1.0F, 1.0F});
		ASSERT_FALSE(drawing->status().valid);
		drawing->pause();
		expectNothingProposed();
		EXPECT_TRUE(drawing->status().valid);
	}
	{
		SCOPED_TRACE("Wall");
		buildAcrossTheEdge();
		drawing->activateWallTool();
		click({36.0F, 4.0F});
		hover({50.0F, 4.0F});
		ASSERT_FALSE(drawing->status().valid);
		drawing->pause();
		expectNothingProposed();
		EXPECT_TRUE(drawing->status().valid);
		EXPECT_FLOAT_EQ(drawing->status().segmentLengthMeters, 0.0F);
	}
	{
		SCOPED_TRACE("Door");
		drawing->activateOpeningTool("Door");
		hover({55.0F, 0.0F});
		ASSERT_FALSE(drawing->status().message.empty());
		ASSERT_TRUE(drawing->pointerPreview().openingGhost);
		drawing->pause();
		expectNothingProposed();
		EXPECT_FALSE(drawing->status().valid) << "the strip's hint to hover a wall, not a refusal";
	}
}

// Paused with the pointer on a closing spot, the close's halo goes, and paused on a refused one,
// so does its red marker.
TEST_F(DrawingPauseTest, APauseOnAClosingSpotLeavesNoHaloAndNoRedMarker) {
	{
		SCOPED_TRACE("the close halo");
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
		place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}});
		hover({0.0F, 0.0F});
		ASSERT_TRUE(drawing->previewVerdict().closeHalo) << lastToast();
		drawing->pause();
		expectNothingProposed();
	}
	{
		SCOPED_TRACE("a refused close");
		const construction::FoundationId target = builtFloor({{0.0F, 20.0F}, {8.0F, 20.0F}, {8.0F, 28.0F}, {0.0F, 28.0F}});
		drawing->activateModifyTool(target);
		place({{8.0F, 22.0F}, {12.0F, 22.0F}, {12.0F, 26.0F}});
		hoverFreeform({8.0F, 22.0F});
		ASSERT_TRUE(drawing->previewVerdict().markerInvalid) << lastToast();
		drawing->pause();
		expectNothingProposed();
	}
}

// A tool starts paused: switched to while the last tool's pointer was on a refused spot, before
// any move it proposes nothing, and the strip shows its hint.
TEST_F(DrawingPauseTest, AToolStartsPausedUntilItsFirstMove) {
	const construction::FoundationId target = blueprintFloor();
	buildAcrossTheEdge();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 5.0F}});
	hoverFreeform({8.0F, 5.0F});
	ASSERT_TRUE(drawing->pointerPreview().trialOutline);
	hoverFreeform({12.2F, 5.0F});
	ASSERT_FALSE(drawing->status().valid);
	{
		SCOPED_TRACE("Door, after Modify");
		drawing->activateOpeningTool("Door");
		expectNothingProposed();
		EXPECT_FALSE(drawing->status().valid) << "the strip's hint to hover a wall, not a refusal";
	}
	hover({55.0F, 0.0F});
	ASSERT_TRUE(drawing->pointerPreview().openingGhost);
	{
		SCOPED_TRACE("Freeform, after Door");
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
		expectNothingProposed();
		EXPECT_TRUE(drawing->status().valid);
	}
	click(kSeenPoint);
	hover(kUnseenPoint);
	ASSERT_FALSE(drawing->status().valid);
	{
		SCOPED_TRACE("Wall, after Freeform");
		drawing->activateWallTool();
		expectNothingProposed();
		EXPECT_TRUE(drawing->status().valid);
	}
	click({36.0F, 4.0F});
	hover({50.0F, 4.0F});
	ASSERT_FALSE(drawing->status().valid);
	{
		SCOPED_TRACE("Rectangle, after Wall");
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
		expectNothingProposed();
		EXPECT_TRUE(drawing->status().valid);
	}
	clickCorner({0.0F, 0.0F});
	hover({1.0F, 1.0F});
	ASSERT_FALSE(drawing->status().valid);
	{
		SCOPED_TRACE("Modify, after Rectangle");
		drawing->activateModifyTool(target);
		expectNothingProposed();
		EXPECT_TRUE(drawing->status().valid);
	}
}

// The chain keeps its points through a pause, and the next move snaps from where the pointer is.
TEST_F(DrawingPauseTest, PlacedPointsSurviveAPauseAndTheToolResumesAtThePointer) {
	hostWalls();
	drawing->activateWallTool();
	click({-5.0F, 0.0F});
	click({0.0F, 0.0F});
	hover({0.0F, 3.0F});
	ASSERT_NEAR(drawing->status().segmentLengthMeters, 3.0F, 1e-3F) << lastToast();
	drawing->pause();
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_FLOAT_EQ(drawing->status().segmentLengthMeters, 0.0F);
	EXPECT_NEAR(drawing->status().totalLengthMeters, 5.0F, 1e-3F);
	hover({0.0F, 4.0F});
	EXPECT_NEAR(drawing->status().segmentLengthMeters, 4.0F, 1e-3F);
	click({0.0F, 4.0F});
	EXPECT_EQ(drawing->status().pointCount, 3) << lastToast();
}

// The Rectangle tool's first corner waits through a pause; the pending rectangle goes with the
// pointer and comes back with it, the same snap the memo held.
TEST_F(DrawingPauseTest, TheRectanglesWaitingCornerSurvivesAPause) {
	clickCorner({2.0F, 1.0F});
	hover({6.0F, 4.0F});
	ASSERT_FLOAT_EQ(drawing->status().areaSquareMeters, 12.0F);
	drawing->pause();
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_FLOAT_EQ(drawing->status().areaSquareMeters, 0.0F);
	hover({6.0F, 4.0F});
	EXPECT_FLOAT_EQ(drawing->status().areaSquareMeters, 12.0F);
	clickCorner({6.0F, 4.0F});
	expectFoundation({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}});
}

// A press-drag paused before its release keeps the press: the release, back at the same point,
// commits the rectangle it drags out.
TEST_F(DrawingPauseTest, APendingRectanglePressSurvivesAPause) {
	press({2.0F, 1.0F});
	hover({6.0F, 4.0F});
	ASSERT_TRUE(drawing->hasPendingPress());
	drawing->pause();
	EXPECT_TRUE(drawing->hasPendingPress());
	EXPECT_EQ(drawing->status().pointCount, 1);
	hover({6.0F, 4.0F});
	release({6.0F, 4.0F});
	expectFoundation({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}});
}

// Back at the same pointer after a pause, each tool proposes what it proposed before it.
TEST_F(DrawingPauseTest, ResumingAtTheSamePointerRestoresTheProposal) {
	buildAcrossTheEdge();
	builtFloor({{-30.0F, -30.0F}, {-14.0F, -30.0F}, {-14.0F, -14.0F}, {-30.0F, -14.0F}});
	const construction::FoundationId target = builtFloor({{0.0F, 20.0F}, {8.0F, 20.0F}, {8.0F, 28.0F}, {0.0F, 28.0F}});
	struct Case {
		const char*			  name;
		std::function<void()> start; // leaves the pointer where the round trip resumes
		glm::vec2			  pointer;
		bool				  freeform = false;
	};
	const std::vector<Case> cases{
		{.name = "Freeform on its close halo",
		 .start =
			 [this] {
				 drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
				 place({{-10.0F, -10.0F}, {-2.0F, -10.0F}, {-2.0F, -2.0F}});
			 },
		 .pointer = {-10.0F, -10.0F}},
		{.name = "Freeform on unseen ground",
		 .start =
			 [this] {
				 drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
				 click(kSeenPoint);
			 },
		 .pointer = kUnseenPoint},
		{.name = "Wall",
		 .start =
			 [this] {
				 drawing->activateWallTool();
				 click({-26.0F, -22.0F});
				 click({-21.0F, -22.0F});
			 },
		 .pointer = {-21.0F, -19.0F}},
		{.name = "Modify on its commit",
		 .start =
			 [this, target] {
				 drawing->activateModifyTool(target);
				 place({{8.0F, 22.0F}, {12.0F, 22.0F}, {12.0F, 26.0F}});
			 },
		 .pointer = {8.0F, 26.0F},
		 .freeform = true},
		{.name = "Door", .start = [this] { drawing->activateOpeningTool("Door"); }, .pointer = {55.0F, 0.0F}},
		{.name = "Rectangle",
		 .start =
			 [this] {
				 drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Rectangle);
				 clickCorner({-12.0F, 4.0F});
			 },
		 .pointer = {-8.0F, 7.0F}},
	};
	for (const Case& round : cases) {
		SCOPED_TRACE(round.name);
		round.start();
		const glm::vec2 screen = seen.screenOf(round.pointer);
		drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, round.freeform);
		const std::string before = proposal();
		drawing->pause();
		ASSERT_NE(proposal(), before);
		drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, round.freeform);
		EXPECT_EQ(proposal(), before);
	}
}

// A double-click's first click places the last point and its second ends the chain, as Enter does:
// the chain commits, and the second click, on the point just placed, places nothing and is not
// refused as a wall too short.
TEST_F(DrawingPauseTest, ADoubleClickEndsTheChainAsEnterDoes) {
	hostWalls();
	drawing->activateWallTool();
	releaseWithTool({-8.0F, -8.0F}, 1.0);
	releaseWithTool({8.0F, -8.0F}, 2.0);
	releaseWithTool({8.0F, 8.0F}, 3.0);
	releaseWithTool({8.0F, 8.0F}, 3.25);
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(drawing->world().segments().size(), 2U) << lastToast();
	ASSERT_EQ(toasts.size(), 1U) << lastToast();
	EXPECT_EQ(toasts.back().first, "Wall placed");
	EXPECT_TRUE(drawing->isWallTool() && drawing->isActive()) << "the tool stays on for the next chain";
}

// A right-click keeps every placed segment as a blueprint, drops the segment to the pointer, and leaves
// the wall tool, whatever was placed; Esc ends the chain and stays on.
TEST_F(DrawingPauseTest, ARightClickKeepsThePlacedSegmentsAndLeavesTheWallTool) {
	hostWalls();
	{
		SCOPED_TRACE("two segments");
		drawing->activateWallTool();
		releaseWithTool({-8.0F, -8.0F}, 1.0);
		releaseWithTool({8.0F, -8.0F}, 2.0);
		releaseWithTool({8.0F, 8.0F}, 3.0);
		hover({0.0F, 8.0F});
		ASSERT_TRUE(drawing->rightClick());
		EXPECT_EQ(drawing->world().segments().size(), 2U) << lastToast();
		EXPECT_EQ(toasts.back().first, "Wall placed");
		EXPECT_FALSE(drawing->isActive());
		doubleClick.forget();
	}
	const std::size_t walls = drawing->world().segments().size();
	{
		SCOPED_TRACE("the first point only");
		drawing->activateWallTool();
		releaseWithTool({-8.0F, 4.0F}, 5.0);
		ASSERT_TRUE(drawing->rightClick());
		EXPECT_EQ(drawing->world().segments().size(), walls);
		EXPECT_FALSE(drawing->isActive());
		doubleClick.forget();
	}
	{
		SCOPED_TRACE("nothing placed");
		drawing->activateWallTool();
		ASSERT_TRUE(drawing->rightClick());
		EXPECT_FALSE(drawing->isActive());
	}
	{
		SCOPED_TRACE("Esc stays on");
		drawing->activateWallTool();
		releaseWithTool({-8.0F, 4.0F}, 7.0);
		releaseWithTool({0.0F, 4.0F}, 8.0);
		ASSERT_TRUE(drawing->cancel());
		EXPECT_EQ(drawing->world().segments().size(), walls + 1U) << lastToast();
		EXPECT_TRUE(drawing->isWallTool() && drawing->isActive());
	}
}

// After each chain point, the first included, the pointer still on it proposes nothing: the band
// is not red, the strip shows the chain's hint, and a slow second click there places nothing and
// says nothing. A move a few centimeters off (under the shortest wall) brings "wall too short"
// back, with its toast.
TEST_F(DrawingPauseTest, AWallPointerOnThePointJustPlacedProposesNothing) {
	hostWalls();
	drawing->activateWallTool();
	for (const glm::vec2 corner : {glm::vec2{-8.0F, -8.0F}, glm::vec2{8.0F, -8.0F}, glm::vec2{8.0F, 8.0F}}) {
		SCOPED_TRACE(::testing::Message() << "at " << corner.x << ", " << corner.y);
		click(corner);
		const int placed = drawing->status().pointCount;
		hover(corner);
		const world_sim::DrawingStatus status = drawing->status();
		EXPECT_TRUE(status.valid) << status.message;
		EXPECT_TRUE(status.message.empty()) << status.message;
		EXPECT_EQ(world_sim::statusHint(status).text, "Right-click / Enter to finish");
		EXPECT_TRUE(drawing->previewVerdict().valid);
		EXPECT_FALSE(drawing->snapshot().verdict.proposed);
		click(corner);
		EXPECT_EQ(drawing->status().pointCount, placed);
	}
	ASSERT_EQ(drawing->status().pointCount, 3);
	EXPECT_TRUE(toasts.empty()) << lastToast();

	const glm::vec2 nudged{8.0F, 8.2F};
	const glm::vec2 screen = seen.screenOf(nudged);
	drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "wall too short");
	EXPECT_FALSE(drawing->previewVerdict().valid);
	drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_EQ(lastToast(), "Invalid point: wall too short");
}

// The camera panning under a still mouse moves the pointer in the world. Under half a screen pixel
// in all, at any zoom, the pointer still rests and a click there says nothing; a pixel ends the rest.
TEST_F(DrawingPauseTest, ACameraPanUnderAStillPointerEndsTheRest) {
	hostWalls();
	for (const float zoom : {1.0F, 3.0F}) {
		SCOPED_TRACE(::testing::Message() << "zoom " << zoom);
		toasts.clear();
		seen.camera.setZoom(zoom);
		seen.camera.setCenter(pointFromLanding(glm::vec2(0.0F, 0.0F)));
		drawing->activateWallTool();
		click({-8.0F, -8.0F});
		click({8.0F, -8.0F});
		const glm::vec2 screen = seen.screenOf({8.0F, -8.0F});
		hover({8.0F, -8.0F});
		ASSERT_TRUE(drawing->status().valid) << drawing->status().message;

		const float pixelMeters = 1.0F / (world_sim::testing::kPixelsPerMeter * zoom);
		for (int tenths = 1; tenths <= 4; ++tenths) {
			seen.camera.setCenter(pointFromLanding(glm::vec2(0.0F, static_cast<float>(tenths) * 0.1F * pixelMeters)));
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			EXPECT_TRUE(drawing->status().valid) << tenths << " tenths: " << drawing->status().message;
			EXPECT_FALSE(drawing->snapshot().verdict.proposed) << tenths << " tenths";
		}
		drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		EXPECT_EQ(drawing->status().pointCount, 2);
		EXPECT_TRUE(toasts.empty()) << lastToast();

		seen.camera.setCenter(pointFromLanding(glm::vec2(0.0F, pixelMeters)));
		drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		EXPECT_FALSE(drawing->status().valid);
		EXPECT_EQ(drawing->status().message, "wall too short");
		EXPECT_TRUE(drawing->snapshot().verdict.proposed);
		drawing->deactivate();
	}
}

// The rest is measured from where the pointer was at the click, not from the last frame: a camera
// creeping 0.2 px a frame stays at rest for the first two frames (0.4 px in all) and has ended it by
// the third (0.6 px), though no single step is half a pixel.
TEST_F(DrawingPauseTest, ACameraCreepingInSmallStepsEndsTheRestOnceTheTotalPassesHalfAPixel) {
	hostWalls();
	drawing->activateWallTool();
	click({-8.0F, -8.0F});
	click({8.0F, -8.0F});
	const glm::vec2 screen = seen.screenOf({8.0F, -8.0F});
	hover({8.0F, -8.0F});
	ASSERT_TRUE(drawing->status().valid) << drawing->status().message;

	const float pixelMeters = 1.0F / (world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
	for (int nudge = 1; nudge <= 6; ++nudge) {
		SCOPED_TRACE(::testing::Message() << nudge << " nudges, " << 0.2F * static_cast<float>(nudge) << " px in all");
		seen.camera.setCenter(pointFromLanding(glm::vec2(0.0F, static_cast<float>(nudge) * 0.2F * pixelMeters)));
		drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		const bool resting = !drawing->snapshot().verdict.proposed;
		EXPECT_EQ(resting, nudge <= 2);
		EXPECT_EQ(drawing->status().valid, nudge <= 2) << drawing->status().message;
	}
	EXPECT_EQ(drawing->status().message, "wall too short");
}

// A keyboard pan eases in, so the camera is still creeping a fraction of a pixel a frame after it
// looks still. A click in that tail rests, and goes on resting while the camera settles.
TEST_F(DrawingPauseTest, AClickWhileTheCameraSettlesFromAPanRests) {
	hostWalls();
	drawing->activateWallTool();
	click({-8.0F, -8.0F});

	constexpr float kFrameSeconds = 1.0F / 60.0F;
	const float		pixelMeters = 1.0F / (world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
	const float		targetX = ecs::test::metersFromLanding(seen.camera.center()).x + seen.camera.panSpeed() / seen.camera.zoom() * kFrameSeconds;
	seen.camera.move(1.0F, 0.0F, kFrameSeconds);
	int frames = 0;
	while ((targetX - ecs::test::metersFromLanding(seen.camera.center()).x) / pixelMeters >= 0.5F) {
		seen.camera.update(kFrameSeconds);
		ASSERT_LT(++frames, 600);
	}
	ASSERT_GT(ecs::test::metersFromLanding(seen.camera.center()).x, 1.0F) << "the pan moved the world";
	ASSERT_GT(targetX - ecs::test::metersFromLanding(seen.camera.center()).x, 0.0F) << "the camera is still settling";

	click({8.0F, -8.0F});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	const glm::vec2 screen = seen.screenOf({8.0F, -8.0F});
	float			settled = std::numeric_limits<float>::quiet_NaN();
	for (int frame = 0; frame < 600 && ecs::test::metersFromLanding(seen.camera.center()).x != settled; ++frame) {
		settled = ecs::test::metersFromLanding(seen.camera.center()).x;
		seen.camera.update(kFrameSeconds);
		drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		EXPECT_TRUE(drawing->status().valid) << "frame " << frame << ": " << drawing->status().message;
		EXPECT_FALSE(drawing->snapshot().verdict.proposed) << "frame " << frame;
	}
	drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_TRUE(toasts.empty()) << lastToast();
}

// A double-click as the first action places the point and drops it: no chain, no wall, no toast.
TEST_F(DrawingPauseTest, ADoubleClickAsTheFirstActionLeavesNothing) {
	hostWalls();
	drawing->activateWallTool();
	releaseWithTool({-8.0F, -8.0F}, 1.0);
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	releaseWithTool({-8.0F, -8.0F}, 1.25);
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_TRUE(drawing->world().segments().empty());
	EXPECT_TRUE(toasts.empty()) << lastToast();
}

// A first click on the chain's first point closes and commits the loop; the second click finds no
// chain in progress and places nothing, so no new chain starts there.
TEST_F(DrawingPauseTest, ADoubleClickOnTheFirstPointClosesOnItsFirstClick) {
	hostWalls();
	drawing->activateWallTool();
	double time = 1.0;
	for (const glm::vec2 corner : {glm::vec2{-8.0F, -8.0F}, glm::vec2{8.0F, -8.0F}, glm::vec2{8.0F, 8.0F}, glm::vec2{-8.0F, 8.0F}}) {
		releaseWithTool(corner, time);
		time += 1.0;
	}
	releaseWithTool({-8.0F, -8.0F}, time);
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	const std::size_t toastsAfterClose = toasts.size();
	releaseWithTool({-8.0F, -8.0F}, time + 0.25);
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(drawing->world().segments().size(), 4U);
	EXPECT_EQ(toasts.size(), toastsAfterClose) << lastToast();
}

// A first click the tool refuses places nothing; the second still ends the chain, which commits
// without it, as the prototype's double-click commits the chain it has.
TEST_F(DrawingPauseTest, ADoubleClickOnARefusedPointCommitsTheChainWithoutIt) {
	hostWalls();
	drawing->activateWallTool();
	releaseWithTool({-8.0F, 0.0F}, 1.0);
	releaseWithTool({0.0F, 0.0F}, 2.0);
	releaseWithTool({30.0F, 0.0F}, 3.0);
	ASSERT_EQ(drawing->status().pointCount, 2);
	ASSERT_EQ(toasts.back().first, "Off host foundation");
	releaseWithTool({30.0F, 0.0F}, 3.25);
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(drawing->world().segments().size(), 1U);
	EXPECT_EQ(toasts.back().first, "Wall placed");
}

// Every way GameScene ends a chain or breaks the pointer's continuity forgets the first click, so a
// quick click on the same spot after it is a click: Backspace, Enter, Esc, a tool switch, a pause.
TEST_F(DrawingPauseTest, WhatEndsAChainForgetsTheFirstClick) {
	hostWalls();
	const glm::vec2 first{-8.0F, -8.0F};
	const glm::vec2 second{8.0F, -8.0F};
	const glm::vec2 third{8.0F, 8.0F};
	{
		SCOPED_TRACE("Backspace, then the point again");
		drawing->activateWallTool();
		releaseWithTool(first, 1.0);
		releaseWithTool(second, 2.0);
		releaseWithTool(third, 3.0);
		doubleClick.forget();
		ASSERT_TRUE(drawing->removeLastPoint());
		releaseWithTool(third, 3.25);
		EXPECT_EQ(drawing->status().pointCount, 3) << lastToast();
		EXPECT_TRUE(drawing->world().segments().empty());
		drawing->deactivate();
		doubleClick.forget();
	}
	{
		SCOPED_TRACE("Enter, then a new chain where it ended");
		drawing->activateWallTool();
		releaseWithTool({-8.0F, 4.0F}, 1.0);
		releaseWithTool({8.0F, 4.0F}, 2.0);
		doubleClick.forget();
		drawing->finishChain();
		const std::size_t walls = drawing->world().segments().size();
		releaseWithTool({8.0F, 4.0F}, 2.25);
		EXPECT_EQ(drawing->status().pointCount, 1) << lastToast();
		EXPECT_EQ(drawing->world().segments().size(), walls);
		drawing->deactivate();
		doubleClick.forget();
	}
	{
		SCOPED_TRACE("Esc, then a new chain where it ended");
		drawing->activateWallTool();
		releaseWithTool({-8.0F, 10.0F}, 1.0);
		releaseWithTool({8.0F, 10.0F}, 2.0);
		doubleClick.forget();
		ASSERT_TRUE(drawing->cancel());
		releaseWithTool({8.0F, 10.0F}, 2.25);
		EXPECT_EQ(drawing->status().pointCount, 1) << lastToast();
		drawing->deactivate();
		doubleClick.forget();
	}
	{
		SCOPED_TRACE("a tool switch and back, then the same spot");
		drawing->activateWallTool();
		releaseWithTool({-12.0F, 0.0F}, 1.0);
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
		doubleClick.forget();
		drawing->activateWallTool();
		doubleClick.forget();
		releaseWithTool({-12.0F, 0.0F}, 1.25);
		EXPECT_EQ(drawing->status().pointCount, 1) << lastToast();
		drawing->deactivate();
		doubleClick.forget();
	}
	{
		SCOPED_TRACE("a pause, then the point just placed");
		drawing->activateWallTool();
		releaseWithTool({-12.0F, 2.0F}, 1.0);
		releaseWithTool({-4.0F, 2.0F}, 2.0);
		doubleClick.forget();
		drawing->pause();
		const std::size_t walls = drawing->world().segments().size();
		const std::size_t toastsBefore = toasts.size();
		releaseWithTool({-4.0F, 2.0F}, 2.25);
		EXPECT_EQ(drawing->status().pointCount, 2) << "the pointer rests on the point: nothing placed, the chain still in progress";
		EXPECT_EQ(drawing->world().segments().size(), walls);
		EXPECT_EQ(toasts.size(), toastsBefore) << lastToast();
	}
}

namespace {

	// The dev state view's snapshot: what the tool holds, read from the state the strip and the
	// preview read.
	class DrawingSnapshotTest : public DrawingRectangleTest {
	  protected:
		// `actual` is one of `shot`'s places; `expected` is metres east and south of the landing.
		static void expectPoint(const world_sim::DrawingSnapshot& shot, cedar::Vec2 actual, cedar::Vec2 expected) {
			const glm::vec2 meters = landingMeters(shot, actual);
			EXPECT_NEAR(meters.x, expected.x, ecs::test::kPlaceRoundingMeters);
			EXPECT_NEAR(meters.y, expected.y, ecs::test::kPlaceRoundingMeters);
		}
	};

} // namespace

TEST_F(DrawingSnapshotTest, NoToolHoldsNothing) {
	drawing->deactivate();
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_FALSE(shot.tool.has_value());
	EXPECT_FALSE(shot.followingPointer);
	EXPECT_TRUE(shot.points.empty());
	EXPECT_FALSE(shot.snap.has_value());
	EXPECT_FALSE(shot.status.active);
	EXPECT_FALSE(shot.verdict.proposed);
}

TEST_F(DrawingSnapshotTest, FreeformWithTwoPointsAndThePointerOnAThirdReportsTheProposal) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {4.0F, 0.0F}});
	hoverFreeform({4.0F, -4.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.tool, world_sim::ToolKind::Freeform);
	EXPECT_TRUE(shot.followingPointer);
	ASSERT_EQ(shot.points.size(), 2U);
	expectPoint(shot, shot.points[0], {0.0F, 0.0F});
	expectPoint(shot, shot.points[1], {4.0F, 0.0F});
	ASSERT_TRUE(shot.snap.has_value());
	expectPoint(shot, shot.snap->point, {4.0F, -4.0F});
	EXPECT_EQ(shot.snap->kind, construction::SnapKind::None) << "Alt: the raw pointer";
	EXPECT_FALSE(shot.snap->closesShape);
	EXPECT_TRUE(shot.verdict.valid);
	EXPECT_TRUE(shot.verdict.proposed);
	EXPECT_EQ(shot.status.pointCount, 2);
}

TEST_F(DrawingSnapshotTest, ARefusedPointReportsTheReasonTheStripShows) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({kSeenPoint});
	hoverFreeform(kUnseenPoint);
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_FALSE(shot.verdict.valid);
	EXPECT_TRUE(shot.verdict.proposed);
	EXPECT_FALSE(shot.verdict.reason.empty());
	EXPECT_EQ(shot.verdict.reason, drawing->status().message);
	EXPECT_EQ(shot.status.message, drawing->status().message);
	EXPECT_EQ(shot.verdict.reason, drawing->previewVerdict().refusalReason) << "beside the pointer";
	EXPECT_NE(shot.verdict.reason.find("unexplored"), std::string::npos) << shot.verdict.reason;
}

TEST_F(DrawingSnapshotTest, TheRectangleToolReportsItsCornerAndThePendingRectangle) {
	{
		SCOPED_TRACE("before the first press");
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		EXPECT_EQ(shot.tool, world_sim::ToolKind::Rectangle);
		EXPECT_TRUE(shot.points.empty());
		EXPECT_FALSE(shot.pressPending);
		EXPECT_FALSE(shot.snap.has_value()) << "no move yet";
	}
	press({2.0F, 1.0F});
	{
		SCOPED_TRACE("a press, before its release");
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		EXPECT_TRUE(shot.pressPending);
		ASSERT_EQ(shot.points.size(), 1U);
		expectPoint(shot, shot.points.front(), {2.0F, 1.0F}); // the pointer, through the camera
	}
	hover({6.27F, 4.18F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	ASSERT_TRUE(shot.snap.has_value());
	expectPoint(shot, shot.snap->point, {6.3F, 4.2F}); // the sides rounded to 0.1 m from the first corner, not the pointer
	EXPECT_EQ(shot.snap->rectangleKind, construction::RectangleSnapKind::Rounded);
	EXPECT_TRUE(shot.snap->closesShape) << "the next release commits the rectangle";
	ASSERT_EQ(shot.rectangleCorners.size(), 4U);
	expectPoint(shot, shot.rectangleCorners[0], {2.0F, 1.0F});
	expectPoint(shot, shot.rectangleCorners[1], {6.3F, 1.0F});
	expectPoint(shot, shot.rectangleCorners[2], {6.3F, 4.2F});
	expectPoint(shot, shot.rectangleCorners[3], {2.0F, 4.2F});
	EXPECT_FALSE(shot.rectangleLabel.empty());
	const world_sim::DrawingFeedbackInput feedback =
		drawing->feedbackInput(assets::PreviewStyle{}, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText, std::nullopt);
	EXPECT_EQ(shot.rectangleLabel, feedback.sizeLabel);
	EXPECT_NEAR(shot.status.areaSquareMeters, 13.76F, 1e-4F);
}

TEST_F(DrawingSnapshotTest, AWallChainReportsItsHostAndPoints) {
	const construction::FoundationId host = builtFloor({{-20.0F, -15.0F}, {20.0F, -15.0F}, {20.0F, 15.0F}, {-20.0F, 15.0F}});
	drawing->activateWallTool();
	place({{-12.0F, 0.0F}, {-4.0F, 0.0F}});
	hoverFreeform({-4.0F, 6.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.tool, world_sim::ToolKind::Wall);
	EXPECT_EQ(shot.wallHost, host);
	ASSERT_EQ(shot.points.size(), 2U);
	ASSERT_TRUE(shot.snap.has_value());
	expectPoint(shot, shot.snap->point, {-4.0F, 6.0F});
	EXPECT_TRUE(shot.status.wall);
	EXPECT_NEAR(shot.status.segmentLengthMeters, 6.0F, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(
		shot.status.totalLengthMeters, glm::distance(landingMeters(shot, shot.points[0]), landingMeters(shot, shot.points[1])) + shot.status.segmentLengthMeters,
		ecs::test::kPlaceRoundingMeters
	);
}

TEST_F(DrawingSnapshotTest, APausedToolProposesNothingButKeepsItsPlacedPoints) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {4.0F, 0.0F}});
	hoverFreeform({4.0F, -4.0F});
	drawing->pause();
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.tool, world_sim::ToolKind::Freeform);
	EXPECT_FALSE(shot.followingPointer);
	EXPECT_EQ(shot.points.size(), 2U);
	EXPECT_FALSE(shot.snap.has_value());
	EXPECT_FALSE(shot.verdict.proposed);
	EXPECT_TRUE(shot.verdict.reason.empty());
}

// A wall chain starts on a foundation: before the first point, a pointer off every one proposes
// nothing, and the strip, the preview and the click all agree (a neutral hint, no red, a toast, no point).
TEST_F(DrawingSnapshotTest, AWallToolProposesNothingOffAFoundationBeforeItsFirstPoint) {
	builtFloor({{-20.0F, -15.0F}, {20.0F, -15.0F}, {20.0F, 15.0F}, {-20.0F, 15.0F}});
	drawing->activateWallTool();
	hover({25.0F, 0.0F});
	const world_sim::DrawingSnapshot off = drawing->snapshot();
	EXPECT_FALSE(off.verdict.proposed);
	EXPECT_TRUE(off.verdict.valid);
	EXPECT_TRUE(off.verdict.reason.empty());
	EXPECT_EQ(off.wallHost, construction::kInvalidFoundation);
	EXPECT_TRUE(drawing->status().valid);
	EXPECT_TRUE(drawing->status().message.empty());
	EXPECT_TRUE(drawing->previewVerdict().valid);
	EXPECT_FALSE(drawing->previewVerdict().markerInvalid);
	click({25.0F, 0.0F});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(lastToast(), "No foundation: walls must start on a foundation");

	hover({0.0F, 0.0F});
	const world_sim::DrawingSnapshot on = drawing->snapshot();
	EXPECT_TRUE(on.verdict.proposed);
	EXPECT_TRUE(on.verdict.valid);
	click({0.0F, 0.0F});
	EXPECT_EQ(drawing->status().pointCount, 1);
}

TEST_F(DrawingSnapshotTest, WithNoToolOnlyWhatIsMeaningfulThenIsReportedWhateverToolWasLast) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	const auto expectNoToolExtras = [this] {
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		EXPECT_FALSE(shot.tool.has_value());
		EXPECT_FALSE(shot.status.active);
		EXPECT_FALSE(shot.status.wall);
		  EXPECT_FALSE(shot.status.modify);
		  EXPECT_FALSE(shot.status.opening);
		  EXPECT_TRUE(shot.status.thicknessPreset.empty());
		  EXPECT_FALSE(shot.status.subtractToggle);
		  EXPECT_TRUE(shot.status.openingType.empty());
		  EXPECT_FLOAT_EQ(shot.status.segmentLengthMeters, 0.0F);
		EXPECT_EQ(shot.status.wallCost, 0U);
		EXPECT_FLOAT_EQ(shot.status.wallWork, 0.0F);
		EXPECT_FLOAT_EQ(shot.status.areaDeltaSquareMeters, 0.0F);
		EXPECT_FLOAT_EQ(shot.status.openingWidthMeters, 0.0F);
		EXPECT_FALSE(shot.pointer.has_value());
	};
	{
		SCOPED_TRACE("after the wall tool");
		drawing->activateWallTool();
		hover({2.0F, 2.0F});
		drawing->deactivate();
		expectNoToolExtras();
	}
	{
		SCOPED_TRACE("after Modify");
		drawing->activateModifyTool(target);
		drawing->setSubtractToggle(true);
		hover({2.0F, 2.0F});
		drawing->deactivate();
		expectNoToolExtras();
	}
	{
		SCOPED_TRACE("after the opening tool");
		drawing->activateOpeningTool("Door");
		hover({2.0F, 2.0F});
		drawing->deactivate();
		expectNoToolExtras();
	}
}

namespace {

	// A built floor with a built wall from (1, -26) to (7, -26) on it.
	class DrawingOpeningSnapshotTest : public DrawingSnapshotTest {
	  protected:
		void SetUp() override {
			DrawingSnapshotTest::SetUp();
			if (IsSkipped()) {
				return;
			}
			host = builtFloor({{-10.0F, -30.0F}, {10.0F, -30.0F}, {10.0F, -20.0F}, {-10.0F, -20.0F}});
			construction::ConstructionWorld& built = drawing->world();
			const auto						 placed = built.commitSegment(
				construction::test::landingFrame(), geometry::quantize(cedar::Vec2{1.0F, -26.0F}), geometry::quantize(cedar::Vec2{7.0F, -26.0F}), "Wood", "Standard", host, built.version()
			);
			ASSERT_TRUE(placed.ok());
			wall = placed.id;
			built.setSegmentState(wall, construction::FoundationState::Built);
			drawing->activateOpeningTool("Door");
		}

		construction::FoundationId host = construction::kInvalidFoundation;
		construction::SegmentId	   wall = construction::kInvalidSegment;
	};

} // namespace

TEST_F(DrawingOpeningSnapshotTest, TheOpeningToolReportsItsTypeAndTheWallItSnapsTo) {
	hover({4.0F, -26.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.tool, world_sim::ToolKind::Opening);
	EXPECT_EQ(shot.openingType, "Door");
	ASSERT_TRUE(shot.openingSnap.has_value());
	EXPECT_TRUE(shot.openingSnap->valid);
	EXPECT_EQ(shot.openingSnap->segment, wall);
	EXPECT_NEAR(shot.openingSnap->t, 0.5F, ecs::test::kPlaceRoundingMeters / 6.0F) << "of 6 m";
	expectPoint(shot, shot.openingSnap->point, {4.0F, -26.0F});
	EXPECT_TRUE(shot.verdict.valid) << shot.verdict.reason;
	EXPECT_TRUE(shot.verdict.proposed);
	EXPECT_FALSE(shot.snap.has_value());
}

TEST_F(DrawingOpeningSnapshotTest, OffAnyWallThereIsNoSnapAndTheStripsReason) {
	hover({-8.0F, -22.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_FALSE(shot.openingSnap.has_value() && shot.openingSnap->valid);
	EXPECT_FALSE(shot.verdict.valid);
	EXPECT_TRUE(shot.verdict.proposed);
	EXPECT_EQ(shot.verdict.reason, "no wall in range");
	EXPECT_EQ(shot.verdict.reason, drawing->status().message);
	EXPECT_TRUE(drawing->previewVerdict().refusalReason.empty()) << "nothing to refuse, so nothing beside the pointer";
}

// A wall joined to a piece too short for its corner takes a door as any other does (WOR-1544).
TEST_F(DrawingOpeningSnapshotTest, AWallJoinedToAPieceTooShortForItsCornerTakesADoor) {
	construction::ConstructionWorld& built = drawing->world();
	const auto						 leaning = [&](cedar::Vec2 from, cedar::Vec2 to) {
		return built.commitSegment(construction::test::landingFrame(), geometry::quantize(from), geometry::quantize(to), "Wood", "Standard", host, built.version()).ok();
	};
	ASSERT_TRUE(leaning({7.0F, -26.0F}, {6.85F, -25.85F}));
	hover({4.0F, -26.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	ASSERT_TRUE(shot.openingSnap.has_value());
	EXPECT_EQ(shot.openingSnap->segment, wall);
	EXPECT_TRUE(shot.verdict.valid) << shot.verdict.reason;
	click({4.0F, -26.0F});
	EXPECT_EQ(drawing->world().openings().size(), 1U) << lastToast();
}

// The pointer moved a little along the wall from the door it just placed, still over it.
TEST_F(DrawingOpeningSnapshotTest, OnASpotAnOpeningOccupiesTheVerdictIsRefusedWithTheStripsReason) {
	click({4.0F, -26.0F});
	ASSERT_EQ(drawing->world().openings().size(), 1U) << lastToast();
	hover({4.3F, -26.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	ASSERT_TRUE(shot.openingSnap.has_value());
	EXPECT_TRUE(shot.openingSnap->valid);
	EXPECT_FALSE(shot.verdict.valid);
	EXPECT_TRUE(shot.verdict.proposed);
	EXPECT_EQ(shot.verdict.reason, "openings overlap");
	EXPECT_EQ(shot.verdict.reason, drawing->status().message);
	EXPECT_EQ(shot.verdict.reason, drawing->previewVerdict().refusalReason) << "beside the pointer";
	EXPECT_TRUE(drawing->pointerPreview().openingGhost);
	click({4.3F, -26.0F});
	EXPECT_EQ(drawing->world().openings().size(), 1U);
	EXPECT_EQ(lastToast(), "Invalid opening: openings overlap");
}

// The pointer still where it placed a door proposes nothing: no ghost (the door placed shows there),
// no reason, the strip's hint, and a second click places no second door and says nothing.
TEST_F(DrawingOpeningSnapshotTest, ThePointerRestingOnTheOpeningJustPlacedProposesNothing) {
	click({4.0F, -26.0F});
	ASSERT_EQ(drawing->world().openings().size(), 1U) << lastToast();
	const std::size_t toastsAfterPlacing = toasts.size();
	hover({4.0F, -26.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_TRUE(shot.verdict.valid);
	EXPECT_FALSE(shot.verdict.proposed);
	EXPECT_TRUE(shot.verdict.reason.empty()) << shot.verdict.reason;
	EXPECT_TRUE(shot.status.valid);
	EXPECT_EQ(world_sim::statusHint(shot.status).text, "Click a wall to place");
	EXPECT_FALSE(drawing->pointerPreview().openingGhost);
	click({4.0F, -26.0F});
	EXPECT_EQ(drawing->world().openings().size(), 1U);
	EXPECT_EQ(toasts.size(), toastsAfterPlacing) << lastToast();
}

// The record belongs to the tool that placed: the opening tool started again, or switched away
// from and back, judges the same still pointer afresh.
TEST_F(DrawingOpeningSnapshotTest, ARestartedOpeningToolDoesNotRestOnTheLastOpening) {
	click({4.0F, -26.0F});
	ASSERT_EQ(drawing->world().openings().size(), 1U) << lastToast();
	for (const bool switchAway : {false, true}) {
		SCOPED_TRACE(switchAway ? "the wall tool and back" : "started again");
		if (switchAway) {
			drawing->activateWallTool();
		}
		drawing->activateOpeningTool("Door");
		hover({4.0F, -26.0F});
		EXPECT_TRUE(drawing->snapshot().verdict.proposed);
		EXPECT_EQ(drawing->status().message, "openings overlap");
	}
}

// A wall on a foundation ordered down would be left on bare ground: refused where the pointer shows it, at a click, on
// edge fill, and at the end of a chain begun before the order. The order withdrawn, the wall goes in.
TEST_F(DrawingOpeningSnapshotTest, AWallOnAFoundationOrderedDownIsRefused) {
	const construction::FoundationId bare = builtFloor({{-10.0F, -15.0F}, {10.0F, -15.0F}, {10.0F, -5.0F}, {-10.0F, -5.0F}});
	const ecs::EntityID site = seen.world.createEntity();
	seen.world.addComponent<ecs::StructureBlueprint>(site, ecs::StructureBlueprint{});
	ASSERT_TRUE(drawing->world().setEntity(bare, site));
	drawing->activateWallTool();
	hover({1.0F, -10.0F});
	ASSERT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
	ASSERT_TRUE(drawing->demolishFoundation(bare).given);
	hover({1.0F, -10.0F});
	EXPECT_EQ(drawing->snapshot().verdict.reason, "being demolished") << "with the pointer held still";
	click({1.0F, -10.0F});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(lastToast(), "Invalid point: being demolished");
	const glm::vec2 edge = seen.screenOf({0.0F, -14.9F});
	drawing->handleClick(edge.x, edge.y, kViewportWidth, kViewportHeight, false, /*ctrl=*/true);
	EXPECT_EQ(lastToast(), "Edge fill rejected: being demolished");

	const auto order = [&](bool down) { seen.world.getComponent<ecs::StructureBlueprint>(site)->demolishing = down; };
	order(false);
	click({1.0F, -10.0F});
	click({7.0F, -10.0F});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	order(true);
	hover({7.0F, -7.0F});
	EXPECT_EQ(drawing->snapshot().verdict.reason, "being demolished");
	ASSERT_TRUE(drawing->finishChain());
	EXPECT_EQ(lastToast(), "Can't build here: wall: being demolished");
	EXPECT_TRUE(drawing->world().segmentsOnFoundation(bare).empty());

	order(false);
	click({1.0F, -10.0F});
	click({7.0F, -10.0F});
	ASSERT_TRUE(drawing->finishChain());
	EXPECT_EQ(drawing->world().segmentsOnFoundation(bare).size(), 1U) << lastToast();
}

TEST_F(DrawingOpeningSnapshotTest, ADoorOnAWallWhoseFloorHasGoneIsJudged) {
	const construction::FoundationId bare = builtFloor({{-10.0F, -15.0F}, {10.0F, -15.0F}, {10.0F, -5.0F}, {-10.0F, -5.0F}});
	drawing->activateWallTool();
	click({1.0F, -10.0F});
	click({7.0F, -10.0F});
	ASSERT_TRUE(drawing->finishChain());
	ASSERT_EQ(drawing->world().segmentsOnFoundation(bare).size(), 1U) << lastToast();
	ASSERT_TRUE(drawing->world().removeFoundation(bare));

	drawing->activateOpeningTool("Door");
	hover({4.0F, -10.0F});
	EXPECT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
}

TEST_F(DrawingOpeningSnapshotTest, ADoorClickOnABlueprintWallPlacesAnOpeningBlueprint) {
	ASSERT_TRUE(drawing->world().setSegmentState(wall, construction::FoundationState::Blueprint));
	hover({4.0F, -26.0F});
	EXPECT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
	EXPECT_EQ(drawing->status().message, "");
	EXPECT_EQ(world_sim::statusHint(drawing->status()).text, "Click a wall to place");
	click({4.0F, -26.0F});
	ASSERT_EQ(drawing->world().openings().size(), 1U) << lastToast();
	const construction::Opening& placed = drawing->world().openings().front();
	EXPECT_EQ(placed.segment, wall);
	EXPECT_EQ(placed.state, construction::FoundationState::Blueprint);
	EXPECT_EQ(lastToast(), "Opening placed: Door blueprint");

	drawing->activateOpeningTool("Window");
	click({2.4F, -26.0F});
	ASSERT_EQ(drawing->world().openings().size(), 2U) << lastToast();
	EXPECT_EQ(drawing->world().openings().back().type, "Window");
	EXPECT_EQ(drawing->world().openings().back().state, construction::FoundationState::Blueprint);
}

// One thickness pick serves the door and the window tools, and each places it. No shipped thickness is over a
// shipped wall's, so the refusal is seen with one more preset, 0.25 m, over the Standard wall's 0.20 m.
TEST_F(DrawingOpeningSnapshotTest, TheToolsPlaceThePickedThicknessAndRefuseOneThickerThanTheWall) {
	const std::filesystem::path	   folder = constructionConfigFolder();
	std::ifstream				   shipped(folder / "materials.xml");
	std::string					   materials((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
	const std::size_t			   firstType = materials.find("<Type");
	ASSERT_NE(firstType, std::string::npos);
	materials.insert(firstType, "<Thickness name=\"Vault\"><thicknessMeters>0.25</thicknessMeters></Thickness>");
	const test_support::TempFolder temporary("opening-thickness");
	std::ofstream(temporary.path() / "materials.xml") << materials;
	assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
	registry.clear();
	ASSERT_TRUE(registry.loadMaterials((temporary.path() / "materials.xml").string()));
	ASSERT_TRUE(registry.loadConstraints((folder / "constraints.xml").string()));
	ASSERT_TRUE(registry.loadSnapping((folder / "snapping.xml").string()));
	registry.loadRendering((folder / "rendering.xml").string());

	hover({4.0F, -26.0F});
	EXPECT_EQ(drawing->status().openingThickness, "Regular") << "the registry's default until the strip picks";
	EXPECT_EQ(drawing->status().openingThicknessesRefused, std::vector<std::string>{"Vault"});
	EXPECT_TRUE(drawing->status().valid);

	drawing->setActiveOpeningThickness("Thin");
	click({4.0F, -26.0F});
	ASSERT_EQ(drawing->world().openings().size(), 1U) << lastToast();
	EXPECT_EQ(drawing->world().openings().front().thicknessPreset, "Thin");

	drawing->activateOpeningTool("Window");
	EXPECT_EQ(drawing->status().openingThickness, "Thin");
	hover({2.4F, -26.0F});
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;

	// The pick is judged against the wall under the pointer at once, with no move between.
	drawing->setActiveOpeningThickness("Vault");
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "thicker than the wall");
	click({2.4F, -26.0F});
	EXPECT_EQ(drawing->world().openings().size(), 1U);
	EXPECT_EQ(lastToast(), "Invalid opening: thicker than the wall");

	hover({-8.0F, -22.0F});
	EXPECT_TRUE(drawing->status().openingThicknessesRefused.empty()) << "off a wall every preset is offered";

	drawing->setActiveOpeningThickness("Thick");
	click({2.4F, -26.0F});
	ASSERT_EQ(drawing->world().openings().size(), 2U) << lastToast();
	EXPECT_EQ(drawing->world().openings().back().type, "Window");
	EXPECT_EQ(drawing->world().openings().back().thicknessPreset, "Thick");
}

TEST_F(DrawingOpeningSnapshotTest, AWallMarkedForDemolitionTakesNoNewOpening) {
	ecs::World&		 ecsWorld = seen.world;
	const ecs::EntityID wallEntity = ecsWorld.createEntity();
	ecs::StructureBlueprint demolishing;
	demolishing.demolishing = true;
	ecsWorld.addComponent<ecs::StructureBlueprint>(wallEntity, std::move(demolishing));
	ASSERT_TRUE(drawing->world().setSegmentEntity(wall, wallEntity));
	hover({4.0F, -26.0F});
	EXPECT_FALSE(drawing->snapshot().verdict.valid);
	EXPECT_EQ(drawing->status().message, "the wall is being demolished");
	click({4.0F, -26.0F});
	EXPECT_TRUE(drawing->world().openings().empty());
	EXPECT_EQ(lastToast(), "Can't build here: opening: the wall is being demolished");
}

TEST_F(DrawingOpeningSnapshotTest, ThePointerIsReportedBeforeTheWallSnapsIt) {
	hover({4.2F, -25.8F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	ASSERT_TRUE(shot.pointer.has_value());
	EXPECT_NEAR(landingMeters(shot, *shot.pointer).x, 4.2F, 1e-3F);
	EXPECT_NEAR(landingMeters(shot, *shot.pointer).y, -25.8F, 1e-3F);
	ASSERT_TRUE(shot.openingSnap.has_value());
	EXPECT_NEAR(landingMeters(shot, shot.openingSnap->point).x, 4.2F, 1e-3F);
	EXPECT_NEAR(landingMeters(shot, shot.openingSnap->point).y, -26.0F, 1e-3F);
}

TEST_F(DrawingSnapshotTest, AModifyCommitReportsItsTargetModeAndTheAreaItAdds) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	hover({8.0F, 6.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.tool, world_sim::ToolKind::Modify);
	EXPECT_EQ(shot.modifyTarget, target);
	EXPECT_FALSE(shot.modifySubtract);
	ASSERT_TRUE(shot.snap.has_value());
	EXPECT_TRUE(shot.snap->closesShape) << "the next click commits";
	EXPECT_TRUE(shot.verdict.valid) << shot.verdict.reason;
	EXPECT_TRUE(shot.status.modify);
	EXPECT_NEAR(shot.status.areaDeltaSquareMeters, 16.0F, kFloorAreaRounding);
}

TEST_F(DrawingSnapshotTest, AModifyChainEndingOnItsFirstPointReportsTheReasonItIsRefused) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	hover({8.0F, 2.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_FALSE(shot.modifySubtract);
	ASSERT_TRUE(shot.snap.has_value());
	EXPECT_TRUE(shot.snap->closesShape);
	EXPECT_FALSE(shot.verdict.valid);
	EXPECT_EQ(shot.verdict.reason, "must attach to the foundation at two points");
	EXPECT_EQ(shot.verdict.reason, drawing->previewVerdict().refusalReason);
}

TEST_F(DrawingSnapshotTest, ABuiltCutReportsItsModeAndTheReasonItIsRefused) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_TRUE(construction::test::commitExtension(drawing->world(), target, construction::test::points({{8000, 2000}, {12000, 2000}, {12000, 6000}, {8000, 6000}})).ok());
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	hover({4.0F, 0.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.modifyTarget, target);
	EXPECT_TRUE(shot.modifySubtract);
	EXPECT_FALSE(shot.verdict.valid);
	EXPECT_EQ(shot.verdict.reason, "finish the pending extension first");
	EXPECT_EQ(shot.verdict.reason, drawing->status().message);
}

TEST_F(DrawingSnapshotTest, APointerOnTheFirstPointReportsTheOriginSnapThatClosesTheShape) {
	{
		SCOPED_TRACE("a freeform shape");
		drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
		place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}});
		hover({0.0F, 0.0F});
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_EQ(shot.snap->kind, construction::SnapKind::Origin);
		EXPECT_TRUE(shot.snap->closesShape);
		drawing->deactivate();
	}
	{
		SCOPED_TRACE("a wall chain");
		builtFloor({{-20.0F, -15.0F}, {20.0F, -15.0F}, {20.0F, 15.0F}, {-20.0F, 15.0F}});
		drawing->activateWallTool();
		place({{-12.0F, 0.0F}, {-4.0F, 0.0F}, {-4.0F, 6.0F}});
		hover({-12.0F, 0.0F});
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_EQ(shot.snap->kind, construction::SnapKind::Origin);
		EXPECT_TRUE(shot.snap->closesShape);
	}
}

TEST_F(DrawingSnapshotTest, ARescueCloseClosesTheShapeWithoutAnOriginSnap) {
	seen.camera.setZoom(kRescueZoom);
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	const glm::vec2 firstCorner{0.0F, 0.0F};
	place({firstCorner, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	hoverFreeform(firstCorner + kPastTheCatch);
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	ASSERT_TRUE(shot.snap.has_value());
	EXPECT_EQ(shot.snap->kind, construction::SnapKind::None);
	EXPECT_TRUE(shot.snap->closesShape);
}

TEST_F(DrawingSnapshotTest, AGuideAndARoundedLengthAreReportedWithWhatTheyCameFrom) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{
		.angleSteps = true, .alignToExistingBuildings = true, .guidesFromNorthAndSouth = true, .guideCrossings = true, .roundLengths = true
	};
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}});
	hover({8.2F, -4.1F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	ASSERT_TRUE(shot.snap.has_value());
	expectPoint(shot, shot.snap->point, {8.0F, -4.1F});
	EXPECT_EQ(shot.snap->kind, construction::SnapKind::GuideLine);
	ASSERT_EQ(shot.snap->guides.size(), 1U);
	EXPECT_EQ(shot.snap->guides[0].source, construction::GuideSource::NorthAndSouth);
	EXPECT_EQ(shot.snap->guides[0].relation, construction::GuideRelation::Perpendicular);
	expectPoint(shot, shot.snap->guides[0].from, {8.0F, 0.0F});
	EXPECT_NEAR(shot.snap->guides[0].distanceFromNodeMeters, 4.1F, 1e-3F);
	EXPECT_EQ(shot.snap->lengthSnap, construction::LengthSnapKind::Rounded);
	EXPECT_NEAR(shot.snap->lengthMeters, 4.1F, 1e-3F);
}

// The length step reports what it set; the segment's length is whatever the point makes it.
TEST_F(DrawingSnapshotTest, TheSegmentLengthIsMeasuredWhateverTheLengthStepDid) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{
		.angleSteps = true, .alignToExistingBuildings = true, .guidesFromNorthAndSouth = true, .guideCrossings = true, .roundLengths = true
	};
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	hover({3.0F, 2.0F});
	{
		SCOPED_TRACE("no placed point");
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_FALSE(shot.snap->segmentLengthMeters.has_value());
	}
	place({{0.0F, 0.0F}, {8.0F, 0.0F}});
	hover({12.2F, 0.1F});
	{
		SCOPED_TRACE("a length measured from the guide's node, not the last point");
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_EQ(shot.snap->lengthSnap, construction::LengthSnapKind::RoundedAlongGuide);
		EXPECT_NEAR(shot.snap->lengthMeters, 12.2F, 1e-3F);
		ASSERT_TRUE(shot.snap->segmentLengthMeters.has_value());
		EXPECT_NEAR(*shot.snap->segmentLengthMeters, 4.2F, 1e-3F);
	}
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{};
	hoverFreeform({8.0F, 4.0F});
	{
		SCOPED_TRACE("no length step ran");
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_EQ(shot.snap->lengthSnap, construction::LengthSnapKind::None);
		EXPECT_FLOAT_EQ(shot.snap->lengthMeters, 0.0F);
		ASSERT_TRUE(shot.snap->segmentLengthMeters.has_value());
		EXPECT_NEAR(*shot.snap->segmentLengthMeters, 4.0F, 1e-3F);
	}
}

TEST_F(DrawingSnapshotTest, ThePointerIsTheRawOneAndGoneWhileTheToolIsPaused) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	{
		SCOPED_TRACE("before any move");
		EXPECT_FALSE(drawing->snapshot().pointer.has_value());
	}
	world_sim::UserSettings::Get().drawing = testedSettings();
	place({{0.0F, 0.0F}, {8.0F, 0.0F}});
	hover({8.2F, -4.1F});
	{
		SCOPED_TRACE("after a move that snaps");
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		ASSERT_TRUE(shot.pointer.has_value());
		EXPECT_NEAR(landingMeters(shot, *shot.pointer).x, 8.2F, 1e-3F);
		EXPECT_NEAR(landingMeters(shot, *shot.pointer).y, -4.1F, 1e-3F);
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_NEAR(landingMeters(shot, shot.snap->point).x, 8.0F, 1e-3F) << "the guide moved the point";
	}
	drawing->pause();
	{
		SCOPED_TRACE("paused");
		EXPECT_FALSE(drawing->snapshot().pointer.has_value());
	}
}

// The catch distances are screen pixels: a pointer 14 px from an existing corner lands on it at every
// zoom, one 18 px away does not (the corner catch is 16 px).
TEST_F(DrawingSnapshotTest, ACornerCatchesAtTheSameScreenDistanceAtEveryZoom) {
	builtFloor({{1.0F, 0.0F}, {3.0F, 0.0F}, {3.0F, 2.0F}, {1.0F, 2.0F}});
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	const glm::vec2 corner{1.0F, 0.0F};
	const glm::vec2 outward = glm::normalize(glm::vec2{-1.0F, -1.0F});
	for (const float zoom : {1.0F, 3.0F, 8.0F}) {
		SCOPED_TRACE(::testing::Message() << "zoom " << zoom);
		seen.camera.setZoom(zoom);
		const float pixelsPerMeter = world_sim::testing::kPixelsPerMeter * zoom;
		hover(corner + outward * (14.0F / pixelsPerMeter));
		auto shot = drawing->snapshot();
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_EQ(shot.snap->kind, construction::SnapKind::Vertex);
		hover(corner + outward * (18.0F / pixelsPerMeter));
		shot = drawing->snapshot();
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_NE(shot.snap->kind, construction::SnapKind::Vertex);
	}
}

// The close catch is 20 px at every zoom, far out included: no floor of its own.
TEST_F(DrawingSnapshotTest, TheCloseRadiusIsTwentyPixelsAtEveryZoom) {
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}});
	const assets::PreviewStyle& style = assets::ConstructionRegistry::Get().rendering().preview;
	for (const float zoom : {0.25F, 3.0F, 20.0F}) {
		SCOPED_TRACE(::testing::Message() << "zoom " << zoom);
		seen.camera.setZoom(zoom);
		hover({4.0F, 4.0F});
		const world_sim::DrawingFeedbackInput input =
			drawing->feedbackInput(style, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText, std::nullopt);
		EXPECT_FLOAT_EQ(input.closeRadiusMeters * world_sim::testing::kPixelsPerMeter * zoom, 20.0F);
	}
}

// Round lengths rounds to the zoom's band: 0.5 m at the default zoom, 0.1 m at the closest. The state
// view reads the increment in use.
TEST_F(DrawingSnapshotTest, ALengthRoundsToTheIncrementOfTheZoomsBand) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.roundLengths = true};
	drawing->activateAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}});
	for (const auto& [zoom, increment, length] : {std::tuple{3.0F, 0.5F, 1.5F}, std::tuple{20.0F, 0.1F, 1.4F}}) {
		SCOPED_TRACE(::testing::Message() << "zoom " << zoom);
		seen.camera.setZoom(zoom);
		hover({1.37F, 0.3F}); // 1.40 m out
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		EXPECT_FLOAT_EQ(shot.lengthIncrementMeters, increment);
		ASSERT_TRUE(shot.snap.has_value() && shot.snap->segmentLengthMeters.has_value());
		EXPECT_NEAR(*shot.snap->segmentLengthMeters, length, 1e-3F);
	}
}

// The rectangle's sides round by the same function: 0.5 m at the default zoom.
TEST_F(DrawingSnapshotTest, TheRectanglesSidesRoundToTheZoomsBand) {
	seen.camera.setZoom(3.0F);
	clickCorner({0.0F, 0.0F});
	hover({4.37F, 3.12F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.rectangleLabel, "4.5 m x 3 m");
}

namespace {

	// The wall tool, Heavy, in the built foundation, started afresh for each drawing.
	class DrawingWallClearanceTest : public DrawingWallChainTest {
	  protected:
		void restart() {
			restartDrawing();
			hostFoundation(*drawing);
			drawing->activateWallTool();
			drawing->setActiveThicknessPreset("Heavy");
		}

		// Whether every pair of the stored walls keeps the clearance, judged as one set.
		[[nodiscard]] bool storedWallsKeepTheClearance() const {
			const construction::ConstructionWorld& built = drawing->world();
			std::vector<construction::AddedWall>   every;
			for (const construction::WallSegment& wall : built.segments()) {
				every.push_back({.start = construction::test::millimeters(built.getVertex(wall.v0)->point), .end = construction::test::millimeters(built.getVertex(wall.v1)->point), .host = wall.hostFoundation});
			}
			return construction::ConstructionValidator(assets::ConstructionRegistry::Get().constraints(), built, landingFrame()).checkWallClearance(built, every).ok();
		}

		[[nodiscard]] bool tooClose() const { return drawing->status().message.find("walls too close") != std::string::npos; }
	};

} // namespace

// An open end the chain could not close from right now is held to the clearance: the end 0.4 m from the first wall,
// where the closing wall back to the first point would meet it at 11 degrees, reads red as too close, and its click
// places nothing.
TEST_F(DrawingWallClearanceTest, AnOpenEndThatCannotCloseIsRefusedNearAWall) {
	restart();
	drawing->setActiveThicknessPreset("Standard");
	for (const glm::vec2 point : {glm::vec2{0.0F, 0.0F}, glm::vec2{6.0F, 0.0F}, glm::vec2{6.0F, 4.0F}, glm::vec2{2.0F, 4.0F}}) {
		clickFreeform(point);
	}
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	hoverFreeform({2.0F, 0.4F});
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_TRUE(tooClose()) << drawing->status().message;
	clickFreeform({2.0F, 0.4F});
	EXPECT_EQ(drawing->status().pointCount, 4) << lastToast();
}

// A sloppy last click 0.14 to 0.35 m short of the first point, Alt held so it doesn't close: the open end is within the
// clearance of the first wall and the wall back to the first point would be shorter than the shortest wall, so it reads
// red: overlapping where the last wall's end reaches into the first wall, too close everywhere else.
TEST_F(DrawingWallClearanceTest, ASloppyLastClickShortOfTheFirstPointIsRefused) {
	for (const std::string preset : {"Standard", "Heavy"}) {
		for (const glm::vec2 sloppy : {glm::vec2{0.0F, 0.14F}, glm::vec2{0.0F, 0.35F}, glm::vec2{0.2F, 0.25F}, glm::vec2{-0.15F, 0.2F}}) {
			restart();
			drawing->setActiveThicknessPreset(preset);
			for (const glm::vec2 point : {glm::vec2{0.0F, 0.0F}, glm::vec2{6.0F, 0.0F}, glm::vec2{6.0F, 4.0F}, glm::vec2{0.0F, 4.0F}}) {
				clickFreeform(point);
			}
			ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
			hoverFreeform(sloppy);
			EXPECT_FALSE(drawing->status().valid) << preset << " at " << sloppy.x << ", " << sloppy.y;
			// The last wall's band ends square at the open end: below the first wall's face it overlaps that wall.
			const float half = static_cast<float>(assets::ConstructionRegistry::Get().getThicknessPreset("Wood", preset)->halfThicknessMm) / 1000.0F;
			const std::string expected = sloppy.y < half ? construction::validationReason(construction::ValidationCode::WallsOverlap)
														 : construction::validationReason(construction::ValidationCode::WallClearanceTooSmall);
			EXPECT_EQ(drawing->status().message, expected) << preset << " at " << sloppy.x << ", " << sloppy.y;
		}
	}
}

// A Heavy room with one corner cut by a short wall, drawn from each of its six corners each way round: every click is
// taken, the open end beside the first wall included while the wall back to the first point would build, and the room
// closes whole. The same set of walls, whatever order it is drawn in.
TEST_F(DrawingWallClearanceTest, AHeavyRoomWithACutCornerClosesFromEveryStart) {
	const std::vector<glm::vec2> room{{0.69F, 0.0F}, {6.0F, 0.0F}, {6.0F, 5.0F}, {0.0F, 5.0F}, {0.0F, 0.69F}, {0.252F, 0.252F}};
	for (std::size_t start = 0; start < room.size(); ++start) {
		for (const bool reversed : {false, true}) {
			restart();
			std::vector<glm::vec2> order;
			for (std::size_t step = 0; step < room.size(); ++step) {
				order.push_back(room[reversed ? (start + room.size() - step) % room.size() : (start + step) % room.size()]);
			}
			const std::string label = "from corner " + std::to_string(start) + (reversed ? ", reversed" : "");
			for (std::size_t step = 0; step < order.size(); ++step) {
				clickFreeform(order[step]);
				ASSERT_EQ(drawing->status().pointCount, static_cast<int>(step + 1)) << label << ": " << lastToast();
			}
			clickWith(*drawing, order.front());
			EXPECT_EQ(drawing->world().segments().size(), room.size()) << label << ": " << lastToast();
			EXPECT_EQ(lastToast(), "Wall placed: 6 segments (Wood)") << label;
		}
	}
}

// A room with a notch half a metre wide in one side, its two walls side by side: drawn from each of its eight corners
// each way round, the notch is refused every time, and what is built keeps the clearance.
TEST_F(DrawingWallClearanceTest, ARoomWithASlotIsRefusedFromEveryStart) {
	const std::vector<glm::vec2> room{{0.0F, 0.0F}, {6.0F, 0.0F}, {6.0F, 4.0F}, {3.35F, 4.0F}, {3.35F, 1.0F}, {2.65F, 1.0F}, {2.65F, 4.0F}, {0.0F, 4.0F}};
	for (std::size_t start = 0; start < room.size(); ++start) {
		for (const bool reversed : {false, true}) {
			restart();
			drawing->setActiveThicknessPreset("Standard");
			std::vector<glm::vec2> order;
			for (std::size_t step = 0; step < room.size(); ++step) {
				order.push_back(room[reversed ? (start + room.size() - step) % room.size() : (start + step) % room.size()]);
			}
			int refused = 0;
			for (const glm::vec2 point : order) {
				const int before = drawing->status().pointCount;
				clickFreeform(point);
				refused += drawing->status().pointCount == before ? 1 : 0;
			}
			clickWith(*drawing, order.front());
			drawing->finishChain();
			const std::string label = "from corner " + std::to_string(start) + (reversed ? ", reversed" : "");
			EXPECT_GT(refused, 0) << label;
			EXPECT_LT(drawing->world().segments().size(), room.size()) << label;
			EXPECT_TRUE(storedWallsKeepTheClearance()) << label;
		}
	}
}

// What a commit stores keeps the clearance as a set: a Heavy chain whose last corners come close, closed on its first
// point through the real commit.
TEST_F(DrawingWallClearanceTest, WhatACommitStoresKeepsTheClearance) {
	restart();
	for (const glm::vec2 point : {glm::vec2{5.4F, 6.9F}, glm::vec2{1.0F, 6.4F}, glm::vec2{3.1F, 4.8F}, glm::vec2{3.6F, 2.7F}}) {
		clickFreeform(point);
	}
	clickWith(*drawing, {5.4F, 6.9F});
	drawing->finishChain();
	EXPECT_FALSE(drawing->world().segments().empty()) << lastToast();
	EXPECT_TRUE(storedWallsKeepTheClearance()) << lastToast();
}

// A room's corner reaching out to a wall that joins the room only round its far side: that way round closes nothing, so
// the ground between is refused however near, to where a colonist walks through.
TEST_F(DrawingWallClearanceTest, AWallPastARoomsCornerKeepsTheClearance) {
	for (const char* thickness : {"Light", "Heavy"}) {
		for (const float corner : {0.3F, 0.4F, 0.5F, 0.6F, 0.65F, 1.2F}) {
			restart();
			drawing->setActiveThicknessPreset(thickness);
			for (const glm::vec2 point : {glm::vec2{4.0F, 4.0F}, glm::vec2{4.0F, -corner}, glm::vec2{corner, -corner}, glm::vec2{corner, -4.0F}, glm::vec2{-4.0F, -4.0F}}) {
				clickFreeform(point);
			}
			drawing->finishChain();
			ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
			drawing->activateWallTool();
			clickFreeform({4.0F, 4.0F});
			clickFreeform({-4.0F, -4.0F});
			drawing->finishChain();
			EXPECT_EQ(drawing->world().segments().size(), corner > 1.0F ? 5U : 4U) << thickness << ", corner at " << corner << ": " << lastToast();
		}
	}
}

namespace {

	// A 6 by 4 m foundation centred on the origin, turned by `degrees`, with a Standard wall already standing along
	// its west side; each case draws chains on it with Alt held, point by point, reading the hover at each.
	class DrawingCutCornerTest : public DrawingWallChainTest {
	  protected:
		void setUpRoom(double degrees, glm::vec2 standingFrom, glm::vec2 standingTo) {
			turn = static_cast<float>(degrees * std::numbers::pi / 180.0);
			const auto foundation = construction::test::commitFoundation(
				drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{at({-3.0F, -2.0F}), at({3.0F, -2.0F}), at({3.0F, 2.0F}), at({-3.0F, 2.0F})}), "Wood"
			);
			ASSERT_TRUE(foundation.ok());
			drawing->world().setState(foundation.id, construction::FoundationState::Built);
			const auto standing = drawing->world().commitSegment(
				construction::test::landingFrame(), geometry::quantize(at(standingFrom)), geometry::quantize(at(standingTo)), "Wood", "Standard", foundation.id, drawing->world().version()
			);
			ASSERT_TRUE(standing.ok());
			drawing->activateWallTool();
		}
		[[nodiscard]] cedar::Vec2 at(glm::vec2 local) const {
			return {local.x * std::cos(turn) - local.y * std::sin(turn), local.x * std::sin(turn) + local.y * std::cos(turn)};
		}
		// Draws `points` as one chain and ends it; the hover verdict at each point after the first, "ok" for green.
		std::vector<std::string> drawChain(const std::vector<glm::vec2>& points) {
			std::vector<std::string> verdicts;
			for (std::size_t index = 0; index < points.size(); ++index) {
				const cedar::Vec2 point = at(points[index]);
				hoverFreeform({point.x, point.y});
				if (index > 0) {
					verdicts.push_back(drawing->status().valid ? "ok" : drawing->status().message);
				}
				clickFreeform({point.x, point.y});
			}
			drawing->finishChain();
			return verdicts;
		}
		float turn = 0.0F;
	};

} // namespace

// The corner of a room cut by a short wall, against a wall already standing along the room's west side, through the
// tool, at 0 and 28.7 degrees. With the standing wall ending where the cut meets it, the room builds started from that
// end (cut, south, east, north, back to the wall's other end) or with the cut drawn first; drawn the other way round,
// the point where the cut starts is 0.6 m from the standing wall and is refused (a short leg onto another wall gets no
// wait). With the standing wall running on past the cut, legs of 0.6 and 0.8 m leave a slot between its end and the
// south wall and are refused in any order; legs of 0.9 m and more build in either order.
TEST_F(DrawingCutCornerTest, ACutCornerBuildsFromTheStandingWallOrWithLongerLegs) {
	const glm::vec2 northWest{-2.898F, -1.898F};
	const glm::vec2 southWest{-2.898F, 1.898F};
	const glm::vec2 northEast{2.898F, -1.898F};
	const glm::vec2 southEast{2.898F, 1.898F};
	const std::vector<std::string> allGreen{"ok", "ok", "ok", "ok"};
	const std::string			   tooClose = construction::validationReason(construction::ValidationCode::WallClearanceTooSmall);
	for (const double degrees : {0.0, 28.7}) {
		const auto restart = [&](glm::vec2 standingTo) {
			restartDrawing();
			setUpRoom(degrees, northWest, standingTo);
		};
		for (const float leg : {0.6F, 0.8F, 0.9F, 1.0F}) {
			const glm::vec2	  alongSouth{northWest.x + leg, southWest.y};
			const glm::vec2	  upWest{northWest.x, southWest.y - leg};
			const std::string label = std::to_string(degrees) + " degrees, legs " + std::to_string(leg) + " m";

			restart(upWest);
			EXPECT_EQ(drawChain({upWest, alongSouth, southEast, northEast, northWest}), allGreen) << label << ": ending at the cut, from its end";
			EXPECT_EQ(drawing->world().segments().size(), 5U) << label;

			restart(upWest);
			std::vector<std::string> verdicts = drawChain({upWest, alongSouth});
			const std::vector<std::string> rest = drawChain({alongSouth, southEast, northEast, northWest});
			verdicts.insert(verdicts.end(), rest.begin(), rest.end());
			EXPECT_EQ(verdicts, allGreen) << label << ": ending at the cut, the cut first";
			EXPECT_EQ(drawing->world().segments().size(), 5U) << label;

			const bool slot = leg < 0.9F;
			restart(southWest);
			const std::vector<std::string> fromTheWall = drawChain({upWest, alongSouth, southEast, northEast, northWest});
			EXPECT_EQ(fromTheWall, slot ? (std::vector<std::string>{"ok", tooClose, "ok", "ok"}) : allGreen) << label << ": running on, from the wall";
			if (!slot) {
				// The standing wall split where the cut meets it, and the four new walls.
				EXPECT_EQ(drawing->world().segments().size(), 6U) << label;
			}
			restart(southWest);
			EXPECT_EQ(drawChain({northEast, southEast, alongSouth}), (std::vector<std::string>{"ok", slot ? tooClose : "ok"})) << label << ": running on, toward the wall";
		}
		// The tester's order with the standing wall ending at a 0.6 m cut: the cut's start is a short leg's turn.
		restart({northWest.x, southWest.y - 0.6F});
		EXPECT_EQ(drawChain({northEast, southEast, {northWest.x + 0.6F, southWest.y}}), (std::vector<std::string>{"ok", tooClose})) << degrees << " degrees";
	}
}

// The validator's short stub through the tool: a 0.7 m stub square to a standing wall hovers green at its second point
// and is built, drawn from open floor into the wall or out of the wall onto open floor, at three rotations. The open end
// of the stub drawn outward sits 0.6 m from the wall's face, beside the wall it joins only.
TEST_F(DrawingWallChainTest, AShortStubHoversGreenDrawnEitherWay) {
	for (const float degrees : {0.0F, 28.7F, 61.0F}) {
		const float turn = degrees * std::numbers::pi_v<float> / 180.0F;
		const auto	at = [&](float along, float across) {
			 return glm::vec2{along * std::cos(turn) - across * std::sin(turn), along * std::sin(turn) + across * std::cos(turn)};
		};
		for (const bool intoTheWall : {true, false}) {
			restartDrawing();
			const construction::FoundationId host = hostFoundation(*drawing);
			const glm::vec2					 wallStart = at(-8.0F, 0.0F);
			const glm::vec2					 wallEnd = at(8.0F, 0.0F);
			ASSERT_TRUE(drawing->world()
							.commitSegment(
								construction::test::landingFrame(), geometry::quantize(cedar::Vec2{wallStart.x, wallStart.y}),
								geometry::quantize(cedar::Vec2{wallEnd.x, wallEnd.y}),
								"Wood",
								"Standard",
								host,
								drawing->world().version()
							)
							.ok());
			const std::size_t walls = drawing->world().segments().size();
			const glm::vec2	  onTheFloor = at(0.0F, 0.7F);
			const glm::vec2	  onTheWall = at(0.0F, 0.0F);
			const std::string label = std::to_string(degrees) + " degrees, " + (intoTheWall ? "drawn into the wall" : "drawn out of it");
			drawing->activateWallTool();
			clickFreeform(intoTheWall ? onTheFloor : onTheWall);
			ASSERT_EQ(drawing->status().pointCount, 1) << label;
			hoverFreeform(intoTheWall ? onTheWall : onTheFloor);
			EXPECT_TRUE(drawing->status().valid) << label << ": " << drawing->status().message;
			clickFreeform(intoTheWall ? onTheWall : onTheFloor);
			drawing->finishChain();
			// The stub, and the standing wall split where it joins.
			EXPECT_EQ(drawing->world().segments().size(), walls + 2) << label;
		}
	}
}

// A bent chain whose last leg runs along a standing wall 0.8 m face to face, the least clearance, takes it
// as a straight wall at that offset does: the leg's corner and open end are judged as any wall's.
TEST_F(DrawingWallChainTest, ABentChainRunsAlongAStandingWallAtTheLeastClearance) {
	const auto foundation =
		construction::test::commitFoundation(drawing->world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{-16.0F, -11.0F}, {16.0F, -11.0F}, {16.0F, 11.0F}, {-16.0F, 11.0F}}), "Wood");
	ASSERT_TRUE(foundation.ok());
	drawing->world().setState(foundation.id, construction::FoundationState::Built);
	drawing->activateWallTool();
	// A 24 m by 14 m room on the 32 m by 22 m foundation, its walls' centrelines 0.102 m in from the room's edges.
	const float halfWidth = 11.898F;
	const float halfDepth = 6.898F;
	for (const glm::vec2 corner :
		 {glm::vec2{-halfWidth, -halfDepth}, glm::vec2{halfWidth, -halfDepth}, glm::vec2{halfWidth, halfDepth}, glm::vec2{-halfWidth, halfDepth},
		  glm::vec2{-halfWidth, -halfDepth}}) {
		clickFreeform(corner);
	}
	ASSERT_EQ(drawing->world().segments().size(), 4U);

	// The north wall's outer face is 0.1 m out from its centreline, and a Standard wall's is too: 1.0 m between
	// centrelines is 0.8 m face to face.
	const float alongTheWall = -halfDepth - 1.0F;
	const float farOut = -halfDepth - 2.7F;
	for (const glm::vec2 point : {glm::vec2{-2.0F, farOut}, glm::vec2{-2.0F, alongTheWall}, glm::vec2{3.0F, alongTheWall}}) {
		hoverFreeform(point);
		EXPECT_TRUE(drawing->status().valid) << point.x << ", " << point.y << ": " << drawing->status().message;
		clickFreeform(point);
	}
	drawing->finishChain();
	EXPECT_EQ(drawing->world().segments().size(), 6U) << lastToast();
}

// Where two foundations became one, the wall tool finds one edge: flush along it past where they met, no snap to the line
// that is gone, and flush to the corners and to a wall that came from either.
TEST_F(DrawingMergeTest, TheWallToolSnapsAcrossWhereFoundationsJoined) {
	wall(west, {0.102F, 0.102F}, {0.102F, 5.898F});
	wall(east, {9.898F, 0.102F}, {9.898F, 5.898F});
	drawing->mergeTouchingFloors();
	ASSERT_EQ(drawing->world().foundations().size(), 1U);
	drawing->activateWallTool();
	struct Aim {
		glm::vec2	 at;
		glm::vec2	 lands;
		construction::SnapKind kind;
	};
	for (const Aim& aim :
		 {Aim{{4.95F, 0.06F}, {4.95F, 0.102F}, construction::SnapKind::Edge},
		  Aim{{5.05F, 5.95F}, {5.05F, 5.898F}, construction::SnapKind::Edge},
		  Aim{{4.9F, 3.0F}, {4.9F, 3.0F}, construction::SnapKind::None}}) {
		hover(aim.at);
		const auto shot = drawing->snapshot();
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_EQ(shot.snap->kind, aim.kind) << aim.at.x << ", " << aim.at.y;
		const glm::vec2 landed = landingMeters(shot, shot.snap->point);
		EXPECT_NEAR(landed.x, aim.lands.x, 0.002F);
		EXPECT_NEAR(landed.y, aim.lands.y, 0.002F);
	}
	click({0.15F, 0.15F});
	click({9.85F, 0.05F});
	drawing->finishChain();
	const construction::WallSegment& drawn = drawing->world().segments().back();
	const auto						 from = construction::test::millimeters(drawing->world().getVertex(drawn.v0)->point);
	const auto						 to = construction::test::millimeters(drawing->world().getVertex(drawn.v1)->point);
	EXPECT_EQ(drawing->world().segments().size(), 3U) << lastToast();
	EXPECT_EQ(from.y, 102);
	EXPECT_EQ(to.y, 102);
	EXPECT_EQ(std::abs(to.x - from.x), 9796);
}
