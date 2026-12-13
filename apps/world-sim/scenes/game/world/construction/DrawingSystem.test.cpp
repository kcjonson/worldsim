#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/DrawingStatusHint.h"

#include "scenes/game/world/CreekWorldFixture.test.h"
#include "scenes/game/world/PlayerVisibilityFixture.test.h"
#include "scenes/game/world/WorldPointer.h"
#include "UserSettings.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/RoomDetection.h>
#include <construction/SeamClosure.h>
#include <construction/SnapEngine.h>
#include <construction/WallHostInvariant.test.h>
#include <nav/NavInputBuilder.h>
#include <nav/NavMesh.h>
#include <nav/PathQuery.h>
#include <ecs/GoalTaskRegistry.h>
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
#include <ecs/systems/ChainWiring.test.h>
#include <ecs/systems/ConstructionSystem.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

	using world_sim::testing::kSeenPoint;
	using world_sim::testing::kUnseenPoint;
	using world_sim::testing::kViewportHeight;
	using world_sim::testing::kViewportWidth;

	std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	// The zoom these cases draw at, 48 px per metre (kPixelsPerMeter 8 times 6): the closest band's, where Round
	// lengths rounds to 0.1 m. The catch distances are their screen pixels there.
	constexpr float kDrawingZoom = 6.0F;

	// The drawing settings these cases are written against, set explicitly so they don't follow
	// the player's defaults: angle steps, align to existing buildings, world-axis guides, and
	// crossings on, lengths unrounded.
	world_sim::DrawingSettings testedSettings() {
		return world_sim::DrawingSettings{
			.angleSteps = true,
			.alignToExistingBuildings = true,
			.guidesFromWorldAxes = true,
			.guideCrossings = true,
		};
	}

	class DrawingVisibilityTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load(constructionConfigFolder()));
			playerSettings = world_sim::UserSettings::Get().drawing;
			world_sim::UserSettings::Get().drawing = testedSettings();
			seen.camera.setZoom(kDrawingZoom);
			drawing = std::make_unique<world_sim::DrawingSystem>(world_sim::DrawingSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.navigation = nullptr,
				.callbacks = {.onToast = [this](const std::string& title, const std::string& message) { toasts.emplace_back(title, message); }}
			});
		}
		void TearDown() override {
			world_sim::UserSettings::Get().drawing = playerSettings;
			assets::ConstructionRegistry::Get().clear();
		}

		bool click(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			return drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		}
		void hover(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		}
		[[nodiscard]] bool lastToastSaysUnexplored() const {
			return !toasts.empty() && toasts.back().second.find("unexplored") != std::string::npos;
		}

		// A 30 m by 20 m foundation across the edge of what is seen, and a built wall along its middle.
		void buildAcrossTheEdge() {
			construction::ConstructionWorld& built = drawing->world();
			const auto foundation = built.commitFoundation(std::vector<cedar::Vec2>{{30.0F, -10.0F}, {60.0F, -10.0F}, {60.0F, 10.0F}, {30.0F, 10.0F}}, "Wood");
			ASSERT_TRUE(foundation.ok());
			built.setState(foundation.id, construction::FoundationState::Built);
			const auto wall = built.commitSegment(
				geometry::quantize(cedar::Vec2{32.0F, 0.0F}),
				geometry::quantize(cedar::Vec2{58.0F, 0.0F}),
				"Wood",
				"Standard",
				foundation.id,
				built.version()
			);
			ASSERT_TRUE(wall.ok());
			for (const construction::SegmentId id : wall.createdSegments) {
				built.setSegmentState(id, construction::FoundationState::Built);
			}
		}

		world_sim::testing::SeenWorld							   seen;
		world_sim::DrawingSettings								   playerSettings;
		std::vector<std::pair<std::string, std::string>>		   toasts;
		std::unique_ptr<world_sim::DrawingSystem> drawing;
	};

} // namespace

TEST_F(DrawingVisibilityTest, FoundationPointOnUnseenGroundIsRefusedAsUnexplored) {
	drawing->activateFoundationTool();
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
	drawing->activateFoundationTool();
	for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{8.0F, 0.0F}, glm::vec2{8.0F, 8.0F}, glm::vec2{0.0F, 8.0F}}) {
		click(corner);
	}
	click({0.0F, 0.0F});
	EXPECT_EQ(drawing->world().foundations().size(), 1U) << (toasts.empty() ? "no toast" : toasts.back().second);
}

// No foundation is placed in a material the registry does not hold: the dev foundation verb answers a 400 with
// "foundation: " and this refusal, and the tool refuses the close with the same words.
TEST_F(DrawingVisibilityTest, AFoundationInAnUnknownMaterialIsRefused) {
	EXPECT_EQ(world_sim::foundationMaterialRefusal("Wood"), "");
	EXPECT_EQ(world_sim::foundationMaterialRefusal("Driftglass"), "unknown material 'Driftglass'");

	drawing->setActiveMaterial("Driftglass");
	drawing->activateFoundationTool();
	for (const glm::vec2 corner : {glm::vec2{0.0F, 0.0F}, glm::vec2{8.0F, 0.0F}, glm::vec2{8.0F, 8.0F}, glm::vec2{0.0F, 8.0F}}) {
		click(corner);
	}
	click({0.0F, 0.0F});
	EXPECT_TRUE(drawing->world().foundations().empty());
	ASSERT_FALSE(toasts.empty());
	EXPECT_EQ(toasts.back().first + ": " + toasts.back().second, "Can't build here: foundation: unknown material 'Driftglass'");
}

// The pointer on and near the first point: the click closes and commits a valid shape, so the
// preview reads valid and draws the halo, though the point the pointer is on would be refused.
TEST_F(DrawingVisibilityTest, AClosePreviewReadsTheShapeTheClickCommits) {
	drawing->activateFoundationTool();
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
	const auto floor = built.commitFoundation(std::vector<cedar::Vec2>{{8.0F, -2.0F}, {12.0F, -2.0F}, {12.0F, 2.0F}, {8.0F, 2.0F}}, "Wood");
	ASSERT_TRUE(floor.ok());
	built.setState(floor.id, construction::FoundationState::Built);
	drawing->activateFoundationTool();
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
	drawing->activateFoundationTool();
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
		// The viewport's centre, which maps to the camera's position (the world origin)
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
	drawing->activateFoundationTool();
	hover(kSeenPoint);
	const std::uint64_t first = drawing->snapEvaluationCount();
	EXPECT_EQ(first, 1U);
	hover(kSeenPoint);
	hover(kSeenPoint);
	EXPECT_EQ(drawing->snapEvaluationCount(), first);
}

TEST_F(DrawingSnapMemoTest, ACursorMoveRecomputes) {
	drawing->activateFoundationTool();
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint + glm::vec2{1.0F, 0.0F}), before + 1);
}

TEST_F(DrawingSnapMemoTest, PlacingOrRemovingAPointRecomputes) {
	drawing->activateFoundationTool();
	hover(kSeenPoint);
	click(kSeenPoint);
	ASSERT_EQ(drawing->status().pointCount, 1);
	const std::uint64_t placed = drawing->snapEvaluationCount();
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), placed + 1);
	ASSERT_TRUE(drawing->removeLastPoint());
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), placed + 2);
}

TEST_F(DrawingSnapMemoTest, ChangingAnAidRecomputes) {
	drawing->activateFoundationTool();
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	world_sim::UserSettings::Get().drawing.angleSteps = !world_sim::UserSettings::Get().drawing.angleSteps;
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 1);
}

TEST_F(DrawingSnapMemoTest, ADisplayOnlySettingDoesNotRecompute) {
	drawing->activateFoundationTool();
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	world_sim::UserSettings::Get().drawing.guideDistances = !world_sim::UserSettings::Get().drawing.guideDistances;
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before);
}

TEST_F(DrawingSnapMemoTest, AConstructionWorldChangeRecomputes) {
	drawing->activateFoundationTool();
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	ASSERT_TRUE(drawing->world()
					.commitFoundation(std::vector<cedar::Vec2>{{-30.0F, -30.0F}, {-25.0F, -30.0F}, {-25.0F, -25.0F}, {-30.0F, -25.0F}}, "Wood")
					.ok());
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 1);
}

TEST_F(DrawingSnapMemoTest, AZoomChangeRecomputes) {
	drawing->activateFoundationTool();
	hoverCentre();
	const std::uint64_t before = drawing->snapEvaluationCount();
	seen.camera.setZoom(2.0F);
	hoverCentre();
	hoverCentre();
	EXPECT_EQ(drawing->snapEvaluationCount(), before + 1);
}

TEST_F(DrawingSnapMemoTest, HoldingAltRecomputes) {
	drawing->activateFoundationTool();
	hoverCentre();
	const std::uint64_t before = drawing->snapEvaluationCount();
	hoverCentre(/*freeform=*/true);
	hoverCentre(/*freeform=*/true);
	EXPECT_EQ(drawing->snapEvaluationCount(), before + 1);
}

TEST_F(DrawingSnapMemoTest, SwitchingToolsRecomputes) {
	drawing->activateFoundationTool();
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	drawing->activateWallTool();
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 1);
	drawing->setActiveThicknessPreset("Heavy");
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 2);
}

TEST_F(DrawingSnapMemoTest, SwitchingToolsRecomputesWhenNothingElseInTheKeyChanged) {
	drawing->activateFoundationTool();
	drawing->setActiveThicknessPreset("NoSuchPreset");
	hover(kSeenPoint);
	const std::uint64_t before = drawing->snapEvaluationCount();
	drawing->activateWallTool();
	EXPECT_EQ(evaluationsAfterHoveringTwice(kSeenPoint), before + 1);
}

namespace {

	// The wall tool drawing a room inside a built foundation on seen ground, through mouse input
	// with the ordinary snaps on.
	class DrawingWallChainTest : public DrawingVisibilityTest {
	  protected:
		static constexpr glm::vec2 kRoom[] = {{-8.0F, -8.0F}, {8.0F, -8.0F}, {8.0F, 8.0F}, {-8.0F, 8.0F}};

		static construction::FoundationId hostFoundation(world_sim::DrawingSystem& tool) {
			const auto foundation = tool.world().commitFoundation(
				std::vector<cedar::Vec2>{{-20.0F, -15.0F}, {20.0F, -15.0F}, {20.0F, 15.0F}, {-20.0F, 15.0F}}, "Wood"
			);
			EXPECT_TRUE(foundation.ok());
			tool.world().setState(foundation.id, construction::FoundationState::Built);
			return foundation.id;
		}
		bool clickWith(world_sim::DrawingSystem& tool, glm::vec2 meters) const {
			const glm::vec2 screen = seen.screenOf(meters);
			return tool.handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		}
		void clickFreeform(glm::vec2 meters) const {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		}
		void hoverFreeform(glm::vec2 meters) const {
			const glm::vec2 screen = seen.screenOf(meters);
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		}
		void clickRoomCorners(world_sim::DrawingSystem& tool) const {
			for (const glm::vec2 corner : kRoom) {
				clickWith(tool, corner);
			}
		}

		// Vertex positions and segment end positions, each sorted, so two worlds compare by shape alone.
		struct Topology {
			std::vector<geometry::Vec2i64>									   vertices;
			std::vector<std::pair<geometry::Vec2i64, geometry::Vec2i64>> segments;
			bool operator==(const Topology&) const = default;
		};
		static Topology topologyOf(const construction::ConstructionWorld& built) {
			Topology topology;
			for (const construction::Vertex& vertex : built.vertices()) {
				topology.vertices.push_back(vertex.pos);
			}
			for (const construction::WallSegment& segment : built.segments()) {
				const geometry::Vec2i64 a = built.getVertex(segment.v0)->pos;
				const geometry::Vec2i64 b = built.getVertex(segment.v1)->pos;
				topology.segments.emplace_back(std::min(a, b), std::max(a, b));
			}
			std::sort(topology.vertices.begin(), topology.vertices.end());
			std::sort(topology.segments.begin(), topology.segments.end());
			return topology;
		}
		static void buildEverySegment(construction::ConstructionWorld& built) {
			std::vector<construction::SegmentId> ids;
			for (const construction::WallSegment& segment : built.segments()) {
				ids.push_back(segment.id);
			}
			for (const construction::SegmentId id : ids) {
				built.setSegmentState(id, construction::FoundationState::Built);
			}
		}
		[[nodiscard]] std::string lastToast() const {
			return toasts.empty() ? "no toast" : toasts.back().first + ": " + toasts.back().second;
		}
	};

} // namespace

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

// A wall ending on a door's span would split its wall through the door: the strip, the preview, the
// verdict and the click's toast all say so, a click places nothing, and an end past the margin places.
TEST_F(DrawingWallChainTest, AWallEndOnADoorsSpanIsRefusedEverywhereTheVerdictIsRead) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	clickRoomCorners(*drawing);
	clickWith(*drawing, kRoom[0]);
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	const construction::SegmentId south = drawing->world().segments().front().id;
	ASSERT_NE(drawing->world().addOpening(south, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);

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
	const construction::SegmentId south = drawing->world().segments().front().id;
	ASSERT_NE(drawing->world().addOpening(south, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);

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
	const construction::SegmentId south = drawing->world().segments().front().id;
	ASSERT_NE(drawing->world().addOpening(south, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);

	const auto skipped = drawing->devCommitWalls({{0.0F, 4.0F}, {0.0F, -8.0F}}, "Wood", "Standard", host, false);
	EXPECT_EQ(skipped.committed, 0);
	EXPECT_EQ(skipped.skippedOnOpening, 1);
	const auto placed = drawing->devCommitWalls({{-3.0F, 4.0F}, {-3.0F, -8.0F}}, "Wood", "Standard", host, false);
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
	EXPECT_EQ(toasts.back().second, construction::validationReason(construction::ValidationCode::SelfIntersects));
}

namespace {

	// A built 2 m wall along y = 0 inside the host, and chains drawn freeform around it.
	class DrawingWallCloseTest : public DrawingWallChainTest {
	  protected:
		void SetUp() override {
			DrawingWallChainTest::SetUp();
			const construction::FoundationId host = hostFoundation(*drawing);
			const auto wall = drawing->world().commitSegment(
				geometry::quantize(cedar::Vec2{-1.0F, 0.0F}),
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
	placeFreeform({{1.6F, 1.2F}, {1.6F, -0.8F}, {-0.6F, -1.1F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({1.6F, 1.2F});
	const world_sim::DrawingSystem::PreviewVerdict verdict = drawing->previewVerdict();
	EXPECT_FALSE(verdict.closeHalo);
	EXPECT_FALSE(verdict.valid);
	EXPECT_TRUE(verdict.markerInvalid);
	EXPECT_FALSE(drawing->status().valid);
	const std::string crossing = construction::validationReason(construction::ValidationCode::XCrossing);
	EXPECT_EQ(drawing->status().message, "wall: " + crossing);
	clickWith(*drawing, {1.6F, 1.2F});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_EQ(segmentCount(), 1U);
	EXPECT_EQ(lastToast(), "Invalid point: " + crossing);
	ASSERT_TRUE(drawing->finishChain());
	EXPECT_EQ(segmentCount(), 1U + 2U) << lastToast();
	EXPECT_EQ(lastToast(), "Wall placed: 2 segments (Wood)");
}

// A segment drawn across a wall, or along one, reads red with the reason the end of the chain would
// skip it for, and its click places nothing.
TEST_F(DrawingWallCloseTest, ASegmentAcrossOrAlongAWallIsRefusedAsDrawn) {
	struct Case {
		const char*					   name;
		glm::vec2					   start;
		glm::vec2					   end;
		construction::ValidationCode code;
	};
	for (const Case& round : {Case{"across", {0.0F, 1.5F}, {0.0F, -1.5F}, construction::ValidationCode::XCrossing},
							  Case{"along", {-2.0F, 0.1F}, {2.0F, 0.1F}, construction::ValidationCode::WallsOverlap}}) {
		SCOPED_TRACE(round.name);
		const std::string reason = construction::validationReason(round.code);
		placeFreeform({round.start});
		ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
		hoverFreeform(round.end);
		EXPECT_FALSE(drawing->previewVerdict().valid);
		EXPECT_FALSE(drawing->status().valid);
		EXPECT_EQ(drawing->status().message, reason);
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
						geometry::quantize(cedar::Vec2{2.0F, -0.5F}), geometry::quantize(cedar::Vec2{4.0F, -0.5F}), "Wood", "Standard", host,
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

// The same mid-chain commit, then the chain closed on its first point: the close verdict reads red, the closing pair
// itself passes, so the click closes, builds the rest, and tells what it did not build.
TEST_F(DrawingWallCloseTest, AClosedChainTellsTheSegmentAWallWasCommittedAcross) {
	placeFreeform({{3.0F, 1.0F}, {3.0F, -2.0F}, {6.0F, -1.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	const construction::FoundationId host = drawing->world().foundations().front().id;
	ASSERT_TRUE(drawing->world()
					.commitSegment(
						geometry::quantize(cedar::Vec2{2.0F, -0.5F}), geometry::quantize(cedar::Vec2{4.0F, -0.5F}), "Wood", "Standard", host,
						drawing->world().version()
					)
					.ok());
	hover({3.0F, 1.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	toasts.clear();
	clickWith(*drawing, {3.0F, 1.0F});
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(segmentCount(), 2U + 2U);
	ASSERT_EQ(toasts.size(), 2U) << lastToast();
	EXPECT_EQ(toasts[0].first + ": " + toasts[0].second, "Wall placed: 2 segments (Wood)");
	EXPECT_EQ(lastToast(), "Wall not built: 1 segment: " + construction::validationReason(construction::ValidationCode::XCrossing));
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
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
		geometry::quantize(cedar::Vec2{4.5F, 1.0F}),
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
	EXPECT_EQ(drawing->devCommitWalls(loop, "Wood", "Standard", host, true).committed, 4);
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
	ASSERT_EQ(drawing->devCommitWalls(loop, "Wood", "Standard", host, false).committed, 4);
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
			return 20.0F - tool.status().totalLengthMeters;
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
	EXPECT_NEAR(drawing->status().segmentLengthMeters, -firstY, 1e-3F);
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
	EXPECT_NEAR(drawing->status().segmentLengthMeters, -outside.y, 1e-3F);
	clickWith(*drawing, outside);
	EXPECT_EQ(drawing->status().pointCount, 5) << lastToast();
	EXPECT_TRUE(drawing->world().segments().empty());
}

TEST_F(DrawingWallEdgeChainTest, AltClickNearTheFirstPointAddsAnOrdinaryPoint) {
	hostFoundation(*drawing);
	drawing->activateWallTool();
	const float firstY = clickEdgeStartedRoom(*drawing);
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	const glm::vec2 nearFirst{0.0F, firstY + originCloseRadiusMeters() - 0.1F};
	hoverFreeform(nearFirst);
	EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	EXPECT_NEAR(drawing->status().segmentLengthMeters, -nearFirst.y, 1e-3F);
	clickFreeform(nearFirst);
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
	clickFreeform({-7.5F, -7.4F});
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

	// Two built foundations that meet, walled round their own corners as a player aims at them (WOR-902).
	// The pair is turned about the origin, where the camera looks.
	class DrawingWallNeighboursTest : public DrawingWallChainTest {
	  protected:
		enum class Meeting { WholeEdge, PartOfAnEdge, OffsetEdges, Corner };

		// The pair by shape, whichever was placed first: `first` west of where they meet, `second` east.
		struct Pair {
			construction::FoundationId first = construction::kInvalidFoundation;
			construction::FoundationId second = construction::kInvalidFoundation;
		};

		// A click the tool refused, with a toast or silently (it proposed nothing): the toast, or "Silent: "
		// and the verdict's reason; whether the point it showed was one of the walled foundation's own inset
		// corners, on a chain hosted there; the foundation the chain showed on; and the foundation the pointer
		// named (construction::pointedFoundation).
		struct Refusal {
			std::string				   text;
			bool					   onOwnCorner = false;
			construction::FoundationId shownHost = construction::kInvalidFoundation;
			construction::FoundationId pointerNamed = construction::kInvalidFoundation;
		};

		// A foundation walled one edge at a time, each edge a chain of its own: which edges (ring edge i runs
		// from corner i to corner i + 1) got their wall, hosted there and flush to both inset corners; the
		// clicks the tool refused; and whether every new wall ends on that foundation's inset corners.
		struct EdgeWalls {
			std::vector<bool>	 built;
			std::vector<Refusal> refusals;
			bool				 onOwnCorners = true;
		};

		// One foundation walled: the clicks the tool refused; whether the last click closed the loop into one
		// wall a corner, each hosted on that foundation; and whether every point the chain kept (the new
		// walls' ends, or an open chain's points) is one of that foundation's inset corners.
		struct Loop {
			std::vector<Refusal> refusals;
			bool				 closed = false;
			bool				 onOwnCorners = true;
		};

		// Where a player's aim lands round a corner, in screen pixels: on it, 2 px along an axis, and 2.83 px
		// (2 px on each axis) on a diagonal.
		static constexpr glm::vec2 kAimPixels[] = {
			{0.0F, 0.0F}, {2.0F, 0.0F}, {-2.0F, 0.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}, {2.0F, 2.0F}, {-2.0F, -2.0F}, {2.0F, -2.0F}, {-2.0F, 2.0F}, {1.0F, -1.0F},
		};
		static constexpr std::size_t kAimCount = std::size(kAimPixels);

		void freshTool(float pixelsPerMeter) {
			seen.camera.setZoom(pixelsPerMeter / world_sim::testing::kPixelsPerMeter);
			toasts.clear();
			drawing = std::make_unique<world_sim::DrawingSystem>(world_sim::DrawingSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.navigation = nullptr,
				.callbacks = {.onToast = [this](const std::string& title, const std::string& message) { toasts.emplace_back(title, message); }}
			});
		}

		static std::vector<glm::vec2> rectangle(float x, float y, float width, float height) {
			return {{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}};
		}

		static glm::vec2 turned(glm::vec2 point, float degrees) {
			const float radians = glm::radians(degrees);
			return {point.x * std::cos(radians) - point.y * std::sin(radians), point.x * std::sin(radians) + point.y * std::cos(radians)};
		}

		// The millimetre nearest `point` that is not inside `ring`, as a corner snapped onto a neighbour's
		// slanted edge lands.
		static geometry::Vec2i64 besideRing(glm::vec2 point, const geometry::Ring& ring) {
			const geometry::Vec2i64			 nearest = geometry::quantize(cedar::Vec2{point.x, point.y});
			std::optional<geometry::Vec2i64> best;
			double							 bestDistance = 0.0;
			for (std::int64_t dx = -1; dx <= 1; ++dx) {
				for (std::int64_t dy = -1; dy <= 1; ++dy) {
					const geometry::Vec2i64 candidate{nearest.x + dx, nearest.y + dy};
					if (geometry::pointInPolygon(candidate, ring) == geometry::PointInPolygon::Inside) {
						continue;
					}
					const cedar::Vec2 at = geometry::dequantize(candidate);
					const double	  distance = std::hypot(static_cast<double>(at.x - point.x), static_cast<double>(at.y - point.y));
					if (!best || distance < bestDistance) {
						best = candidate;
						bestDistance = distance;
					}
				}
			}
			return *best;
		}

		Pair buildPair(Meeting meeting, float degrees, bool secondPlacedFirst = false) {
			std::vector<glm::vec2> first;
			std::vector<glm::vec2> second;
			switch (meeting) {
				case Meeting::WholeEdge:
					first = rectangle(-6.0F, -2.0F, 6.0F, 4.0F);
					second = rectangle(0.0F, -2.0F, 5.0F, 4.0F);
					break;
				case Meeting::PartOfAnEdge:
					first = rectangle(-6.0F, -3.0F, 6.0F, 6.0F);
					second = rectangle(0.0F, -1.0F, 4.0F, 2.0F);
					break;
				case Meeting::OffsetEdges:
					first = rectangle(-6.0F, -3.0F, 6.0F, 4.0F);
					second = rectangle(0.0F, -1.0F, 5.0F, 4.0F);
					break;
				case Meeting::Corner:
					first = rectangle(-6.0F, -4.0F, 6.0F, 4.0F);
					second = rectangle(0.0F, 0.0F, 5.0F, 4.0F);
					break;
			}
			geometry::Ring firstRing;
			for (const glm::vec2 corner : first) {
				const glm::vec2 at = turned(corner, degrees);
				firstRing.push_back(geometry::quantize(cedar::Vec2{at.x, at.y}));
			}
			geometry::Ring secondRing;
			for (const glm::vec2 corner : second) {
				secondRing.push_back(besideRing(turned(corner, degrees), firstRing));
			}
			construction::ConstructionWorld& built = drawing->world();
			const auto						 place = [&](const geometry::Ring& ring) {
				 const auto foundation = built.commitFoundation(ring, "Wood");
				 EXPECT_TRUE(foundation.ok());
				 built.setState(foundation.id, construction::FoundationState::Built);
				 return foundation.id;
			};
			Pair pair;
			if (secondPlacedFirst) {
				pair.second = place(secondRing);
				pair.first = place(firstRing);
			} else {
				pair.first = place(firstRing);
				pair.second = place(secondRing);
			}
			return pair;
		}

		[[nodiscard]] bool onInsetCorner(construction::FoundationId foundation, geometry::Vec2i64 point) const {
			const geometry::Ring& ring = drawing->world().get(foundation)->ring;
			const std::int64_t	  halfThicknessMm =
				assets::ConstructionRegistry::Get().getThicknessPreset("Wood", drawing->status().thicknessPreset)->halfThicknessMm;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const geometry::Vec2i64 inset = construction::outerFaceFlushCorner(ring, corner, halfThicknessMm);
				if (std::abs(inset.x - point.x) <= 2 && std::abs(inset.y - point.y) <= 2) {
					return true;
				}
			}
			return false;
		}

		// Hovers and clicks `aimed`, adding the refusals it toasts to `refusals`.
		void clickRecording(construction::FoundationId foundation, glm::vec2 aimed, std::vector<Refusal>& refusals) {
			hover(aimed);
			const world_sim::DrawingSnapshot shown = drawing->snapshot();
			const std::size_t				 toastsBefore = toasts.size();
			clickWith(*drawing, aimed);
			const assets::SnappingConfig snapping =
				assets::snappingAtScale(assets::ConstructionRegistry::Get().snapping(), world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
			const Refusal refused{
				.onOwnCorner = shown.wallHost == foundation && onInsetCorner(foundation, geometry::quantize(shown.snap->point)),
				.shownHost = shown.wallHost,
				.pointerNamed = construction::pointedFoundation(drawing->world(), cedar::Vec2{aimed.x, aimed.y}, snapping, {}),
			};
			if (toasts.size() == toastsBefore && !shown.verdict.proposed) {
				refusals.push_back(refused);
				refusals.back().text = "Silent: " + shown.verdict.reason;
			}
			for (std::size_t index = toastsBefore; index < toasts.size(); ++index) {
				if (toasts[index].first != "Wall placed") {
					refusals.push_back(refused);
					refusals.back().text = toasts[index].first + ": " + toasts[index].second;
				}
			}
		}

		// Walls `foundation` one edge at a time, from corner `start` round in `step` (1 or -1): a click at each
		// end of the edge, then Enter. Click n aims kAimPixels[(aim + 3n) % kAimCount] off its corner.
		EdgeWalls wallEachEdge(construction::FoundationId foundation, std::size_t start, int step, std::size_t aim) {
			const geometry::Ring ring = drawing->world().get(foundation)->ring;
			const std::size_t	 count = ring.size();
			const float			 metersPerPixel = 1.0F / (world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
			EdgeWalls			 walls;
			walls.built.assign(count, false);
			drawing->activateWallTool();
			std::size_t click = 0;
			for (std::size_t edge = 0; edge < count; ++edge) {
				const std::size_t from = step > 0 ? (start + edge) % count : (start + count - edge % count) % count;
				const std::size_t to = step > 0 ? (from + 1) % count : (from + count - 1) % count;
				std::vector<construction::SegmentId> before;
				for (const construction::WallSegment& wall : drawing->world().segments()) {
					before.push_back(wall.id);
				}
				for (const std::size_t corner : {from, to}) {
					const cedar::Vec2 at = geometry::dequantize(ring[corner]);
					clickRecording(foundation, glm::vec2{at.x, at.y} + kAimPixels[(aim + click * 3) % kAimCount] * metersPerPixel, walls.refusals);
					++click;
				}
				drawing->finishChain();
				const std::int64_t halfThicknessMm =
					assets::ConstructionRegistry::Get().getThicknessPreset("Wood", drawing->status().thicknessPreset)->halfThicknessMm;
				const geometry::Vec2i64 fromInset = construction::outerFaceFlushCorner(ring, from, halfThicknessMm);
				const geometry::Vec2i64 toInset = construction::outerFaceFlushCorner(ring, to, halfThicknessMm);
				const auto				near = [](geometry::Vec2i64 one, geometry::Vec2i64 other) {
					   return std::abs(one.x - other.x) <= 2 && std::abs(one.y - other.y) <= 2;
				};
				for (const construction::WallSegment& wall : drawing->world().segments()) {
					if (std::ranges::find(before, wall.id) != before.end()) {
						continue;
					}
					const geometry::Vec2i64 wallStart = drawing->world().getVertex(wall.v0)->pos;
					const geometry::Vec2i64 wallEnd = drawing->world().getVertex(wall.v1)->pos;
					walls.onOwnCorners = walls.onOwnCorners && wall.hostFoundation == foundation && onInsetCorner(foundation, wallStart) &&
										 onInsetCorner(foundation, wallEnd);
					if (wall.hostFoundation == foundation &&
						((near(wallStart, fromInset) && near(wallEnd, toInset)) || (near(wallStart, toInset) && near(wallEnd, fromInset)))) {
						walls.built[step > 0 ? from : to] = true;
					}
				}
			}
			drawing->deactivate();
			return walls;
		}

		// Walls `foundation` with one click at each of its corners, from corner `start` round in `step` (1 or
		// -1) and back to `start`. Click n aims kAimPixels[(aim + 3n) % kAimCount] off its corner; with no
		// aim, every click is on its corner exactly.
		Loop wallRound(construction::FoundationId foundation, std::size_t start, int step, std::optional<std::size_t> aim) {
			const geometry::Ring				 ring = drawing->world().get(foundation)->ring;
			const std::size_t					 count = ring.size();
			const float							 metersPerPixel = 1.0F / (world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
			std::vector<construction::SegmentId> before;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				before.push_back(wall.id);
			}
			Loop loop;
			drawing->activateWallTool();
			for (std::size_t click = 0; click <= count; ++click) {
				const std::size_t corner = step > 0 ? (start + click) % count : (start + count - click % count) % count;
				const cedar::Vec2 at = geometry::dequantize(ring[corner]);
				const glm::vec2	  offset = aim ? kAimPixels[(*aim + click * 3) % kAimCount] * metersPerPixel : glm::vec2{0.0F, 0.0F};
				const glm::vec2	  aimed = glm::vec2{at.x, at.y} + offset;
				clickRecording(foundation, aimed, loop.refusals);
			}
			std::size_t added = 0;
			bool		hostedThere = true;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				if (std::ranges::find(before, wall.id) == before.end()) {
					++added;
					hostedThere = hostedThere && wall.hostFoundation == foundation;
					loop.onOwnCorners = loop.onOwnCorners && onInsetCorner(foundation, drawing->world().getVertex(wall.v0)->pos) &&
										onInsetCorner(foundation, drawing->world().getVertex(wall.v1)->pos);
				}
			}
			const world_sim::DrawingSnapshot open = drawing->snapshot();
			if (!open.points.empty()) {
				loop.onOwnCorners = loop.onOwnCorners && open.wallHost == foundation;
				for (const cedar::Vec2 point : open.points) {
					loop.onOwnCorners = loop.onOwnCorners && onInsetCorner(foundation, geometry::quantize(point));
				}
			}
			loop.closed = open.points.empty() && added == count && hostedThere;
			drawing->deactivate();
			return loop;
		}
	};

} // namespace

// The pointer's side of a shared corner shows the first point on that side; a later point only the
// other foundation can take moves the chain there, and the loop builds on it.
TEST_F(DrawingWallNeighboursTest, AChainStartedOnTheNeighboursSideOfASharedCornerMovesToTheFoundationItWalls) {
	freshTool(96.0F);
	const Pair	pair = buildPair(Meeting::WholeEdge, 0.0F);
	const float hair = 1.0F / 96.0F;
	drawing->activateWallTool();
	clickWith(*drawing, {-hair, -2.0F + hair}); // the shared corner (0, -2), a pixel inside the first foundation
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	EXPECT_EQ(drawing->snapshot().wallHost, pair.first);
	EXPECT_LT(drawing->snapshot().points.front().x, 0.0F);
	hover({5.0F, -2.0F});
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	EXPECT_GT(drawing->snapshot().points.front().x, 0.0F);
	for (const glm::vec2 corner : {glm::vec2{5.0F, -2.0F}, glm::vec2{5.0F, 2.0F}, glm::vec2{0.0F, 2.0F}, glm::vec2{-hair, -2.0F + hair}}) {
		clickWith(*drawing, corner);
	}
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	for (const construction::WallSegment& wall : drawing->world().segments()) {
		EXPECT_EQ(wall.hostFoundation, pair.second);
	}
	EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
}

// Two clicks at the ends of the shared edge leave the chain open to both foundations. A third at the second
// foundation's far corner settles it there; Backspace removes that point, both are open again, and the chain
// goes on round the first.
TEST_F(DrawingWallNeighboursTest, BackspaceReopensTheFoundationsTheEarlierPointsLeftOpen) {
	freshTool(96.0F);
	const Pair pair = buildPair(Meeting::WholeEdge, 0.0F);
	drawing->activateWallTool();
	clickWith(*drawing, {0.0F, -2.0F});
	clickWith(*drawing, {0.0F, 2.0F});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	clickWith(*drawing, {5.0F, 2.0F});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	hover({-6.0F, 2.0F});
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	ASSERT_TRUE(drawing->removeLastPoint());
	hover({-6.0F, 2.0F});
	EXPECT_EQ(drawing->snapshot().wallHost, pair.first);
	clickWith(*drawing, {-6.0F, 2.0F});
	clickWith(*drawing, {-6.0F, -2.0F});
	clickWith(*drawing, {0.0F, -2.0F});
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	ASSERT_EQ(drawing->world().segments().size(), 4U) << lastToast();
	for (const construction::WallSegment& wall : drawing->world().segments()) {
		EXPECT_EQ(wall.hostFoundation, pair.first);
	}
}

// The same clicks, exactly on the corners, wall the same foundation to the same points whichever of the pair
// was placed first, though an exact tie between them goes to the lower id.
TEST_F(DrawingWallNeighboursTest, ThePlacementOrderOfThePairChangesNoHostAndNoPoint) {
	std::vector<Topology> shapes;
	for (const bool secondPlacedFirst : {false, true}) {
		freshTool(96.0F);
		const Pair pair = buildPair(Meeting::WholeEdge, 28.7F, secondPlacedFirst);
		EXPECT_EQ(pair.first < pair.second, !secondPlacedFirst);
		for (const construction::FoundationId foundation : {pair.first, pair.second}) {
			const Loop loop = wallRound(foundation, 1, 1, std::nullopt);
			EXPECT_TRUE(loop.onOwnCorners) << "foundation " << foundation;
		}
		for (const construction::WallSegment& wall : drawing->world().segments()) {
			const geometry::Vec2i64 start = drawing->world().getVertex(wall.v0)->pos;
			const geometry::Vec2i64 end = drawing->world().getVertex(wall.v1)->pos;
			const construction::FoundationId west = onInsetCorner(pair.first, start) && onInsetCorner(pair.first, end) ? pair.first : pair.second;
			EXPECT_EQ(wall.hostFoundation, west);
		}
		shapes.push_back(topologyOf(drawing->world()));
	}
	EXPECT_FALSE(shapes.front().segments.empty());
	EXPECT_EQ(shapes.front(), shapes.back());
}

// A pointer exactly on the shared edge is on both foundations, so the tie goes to the lower id, here the
// second, placed first: the point shows on its side, and the click hosts the chain there. With the chain on
// the other foundation, the verdict the pointer shows on the shared edge is the one the click gets.
TEST_F(DrawingWallNeighboursTest, APointerExactlyOnASharedEdgeIsJudgedOnClickAsItWasShown) {
	freshTool(96.0F);
	const Pair		pair = buildPair(Meeting::WholeEdge, 0.0F, /*secondPlacedFirst=*/true);
	const glm::vec2 onSharedEdge{0.0F, 0.0F};
	drawing->activateWallTool();
	hoverFreeform(onSharedEdge);
	ASSERT_EQ(drawing->snapshot().pointer->x, 0.0F);
	EXPECT_GT(drawing->snapshot().snap->point.x, 0.0F);
	const world_sim::DrawingSnapshot::Verdict first = drawing->snapshot().verdict;
	ASSERT_TRUE(first.valid && first.proposed) << first.reason;
	clickFreeform(onSharedEdge);
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	drawing->deactivate();

	drawing->activateWallTool();
	clickWith(*drawing, {-6.0F, 2.0F});
	ASSERT_EQ(drawing->snapshot().wallHost, pair.first);
	hoverFreeform(onSharedEdge);
	const world_sim::DrawingSnapshot::Verdict later = drawing->snapshot().verdict;
	toasts.clear();
	clickFreeform(onSharedEdge);
	EXPECT_LT(drawing->snapshot().snap->point.x, 0.0F);
	if (later.valid) {
		EXPECT_EQ(drawing->status().pointCount, 2) << lastToast();
	} else {
		EXPECT_EQ(drawing->status().pointCount, 1);
		EXPECT_EQ(lastToast(), "Invalid point: " + later.reason);
	}
}

// With the chain on the first foundation and the pointer over the neighbour, a guide or the angle step
// carries the point off the chain's foundation, and it stays there: it never settles onto the neighbour's
// wall end or inset corner.
TEST_F(DrawingWallNeighboursTest, AHelperOverTheNeighbourNeverSettlesOntoItsWalls) {
	freshTool(96.0F);
	const Pair pair = buildPair(Meeting::WholeEdge, 0.0F);
	ASSERT_TRUE(wallRound(pair.second, 0, 1, std::nullopt).closed);
	geometry::Vec2i64 neighbourCorner{};
	for (const construction::Vertex& vertex : drawing->world().vertices()) {
		if (vertex.pos.x > 4000 && vertex.pos.y > 1000) {
			neighbourCorner = vertex.pos;
		}
	}
	ASSERT_GT(neighbourCorner.x, 4000);
	drawing->activateWallTool();
	clickWith(*drawing, {-6.0F, -2.0F});
	clickWith(*drawing, {-6.0F, 2.0F});
	ASSERT_EQ(drawing->snapshot().wallHost, pair.first);
	const cedar::Vec2 corner = geometry::dequantize(neighbourCorner);
	hover({corner.x + 0.02F, corner.y - 0.03F});
	const world_sim::DrawingSnapshot shown = drawing->snapshot();
	ASSERT_TRUE(shown.snap.has_value());
	EXPECT_NE(shown.snap->kind, construction::SnapKind::None) << "a helper took the point";
	EXPECT_NE(shown.snap->kind, construction::SnapKind::WallEndpoint);
	EXPECT_NE(geometry::quantize(shown.snap->point), neighbourCorner);
	EXPECT_EQ(shown.wallHost, pair.first);
	EXPECT_FALSE(shown.verdict.valid);
}

// For each pair, one foundation walled whole while its neighbour has none, then the neighbour walled one
// edge at a time with the first's walls standing; each foundation of the pair goes first in its own world.
// It covers 4 meetings, 3 rotations, 2 pairings of zoom and thickness (24 px/m with Light, 160 px/m with
// Heavy), and 2 starts (corner 0 forward, corner 1 backward): 96 worlds, each one loop and four edges. The
// aim moves round kAimPixels from click to click. A foundation walled alone takes every click and closes.
// Where the two share an edge, whole or in part, its neighbour is walled whole too, every wall closing
// against the first's across the seam (SeamClosure.h). Meeting at a corner alone, the two walls at the shared
// corner can close against nothing there: each is refused, "doesn't meet the neighbour's wall", and the
// neighbour's other two edges are walled. The only other refusal it may meet is "walls overlap" on a chain
// showing on the walled foundation the pointer names, where the click lands on that foundation's wall. A
// click refused silently fails it.
TEST_F(DrawingWallNeighboursTest, EachFoundationOfAPairIsWalledWholeAndItsNeighbourClosesAgainstItsWalls) {
	// Ring edges run south, east, north, west. Meeting at a corner, the east foundation's south and west edges
	// meet it, and the west foundation's east and north.
	struct Walled {
		Meeting				meeting;
		std::array<bool, 4> east;
		std::array<bool, 4> west;
	};
	static constexpr Walled kWalled[] = {
		{Meeting::WholeEdge, {true, true, true, true}, {true, true, true, true}},
		{Meeting::PartOfAnEdge, {true, true, true, true}, {true, true, true, true}},
		{Meeting::OffsetEdges, {true, true, true, true}, {true, true, true, true}},
		{Meeting::Corner, {false, true, true, false}, {true, false, false, true}},
	};
	int worlds = 0;
	for (const Walled& expected : kWalled) {
		for (const float degrees : {0.0F, 28.7F, 68.0F}) {
			for (const auto& [pixelsPerMeter, thickness] : {std::pair{24.0F, "Light"}, std::pair{160.0F, "Heavy"}}) {
				for (const auto& [start, step] : {std::pair{std::size_t{0}, 1}, std::pair{std::size_t{1}, -1}}) {
					for (const bool secondWalledFirst : {false, true}) {
						const std::size_t aim = static_cast<std::size_t>(worlds) % kAimCount;
						SCOPED_TRACE(
							::testing::Message() << "meeting " << static_cast<int>(expected.meeting) << ", " << degrees << " degrees, " << pixelsPerMeter
												 << " px/m, " << thickness << ", start " << start << ", step " << step << ", aim " << aim
												 << (secondWalledFirst ? ", second walled first" : ", first walled first")
						);
						++worlds;
						freshTool(pixelsPerMeter);
						drawing->setActiveThicknessPreset(thickness);
						const Pair						 pair = buildPair(expected.meeting, degrees);
						const construction::FoundationId alone = secondWalledFirst ? pair.second : pair.first;
						const construction::FoundationId beside = secondWalledFirst ? pair.first : pair.second;

						const Loop walledAlone = wallRound(alone, start, step, aim);
						EXPECT_TRUE(walledAlone.refusals.empty()) << walledAlone.refusals.front().text;
						EXPECT_TRUE(walledAlone.closed);
						EXPECT_TRUE(walledAlone.onOwnCorners);

						const EdgeWalls			   walledBeside = wallEachEdge(beside, start, step, aim);
						const std::array<bool, 4>& walled = secondWalledFirst ? expected.west : expected.east;
						for (std::size_t edge = 0; edge < 4; ++edge) {
							EXPECT_EQ(walledBeside.built[edge], walled[edge]) << "edge " << edge;
						}
						EXPECT_TRUE(walledBeside.onOwnCorners);
						for (const Refusal& refusal : walledBeside.refusals) {
							const bool atTheCorner = expected.meeting == Meeting::Corner &&
													 refusal.text == "Invalid point: doesn't meet the neighbour's wall" && refusal.shownHost == beside;
							const bool onTheWalledOne =
								refusal.text == "Invalid point: walls overlap" && refusal.shownHost == alone && refusal.pointerNamed == alone;
							EXPECT_TRUE(atTheCorner || onTheWalledOne) << refusal.text;
						}
						EXPECT_TRUE(construction::wall_host_test::wallsInsideHostsAndOpeningsOnWalls(drawing->world()));
						EXPECT_TRUE(construction::unclosedSeamPairs(
										drawing->world(),
										construction::seamClosures(drawing->world(), construction::SeamWalls::Every),
										construction::SeamWalls::Every,
										assets::ConstructionRegistry::Get().constraints().minParallelClearanceMm
						)
										.empty())
							<< "no two walls across the seam within the clearance with nothing closing the gap";
					}
				}
			}
		}
	}
	EXPECT_EQ(worlds, 96);
}
namespace {

	// Two 4 m square foundations sharing the edge x = 0 (the owner's case of WOR-1350), each walled through the
	// tool as a player draws it, then built, so rooms and nav read them.
	class DrawingSeamRoomTest : public DrawingWallNeighboursTest {
	  protected:
		Pair squares() {
			freshTool(96.0F);
			construction::ConstructionWorld& built = drawing->world();
			const auto place = [&built](std::vector<cedar::Vec2> corners) {
				const auto foundation = built.commitFoundation(corners, "Wood");
				EXPECT_TRUE(foundation.ok());
				built.setState(foundation.id, construction::FoundationState::Built);
				return foundation.id;
			};
			return {
				.first = place({{-4.0F, -2.0F}, {0.0F, -2.0F}, {0.0F, 2.0F}, {-4.0F, 2.0F}}),
				.second = place({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}}),
			};
		}

		// Clicks each corner in turn as a chain, in `thickness`, then Enter; the toasts of any click refused.
		std::vector<std::string> chain(std::initializer_list<glm::vec2> corners, const char* thickness = "Standard") {
			drawing->setActiveThicknessPreset(thickness);
			drawing->activateWallTool();
			std::vector<std::string> refused;
			for (const glm::vec2 corner : corners) {
				hover(corner);
				const bool		  proposed = drawing->snapshot().verdict.proposed;
				const std::string reason = drawing->snapshot().verdict.reason;
				const std::size_t toastsBefore = toasts.size();
				clickWith(*drawing, corner);
				if (toasts.size() == toastsBefore && !proposed) {
					refused.push_back("Silent: " + reason);
				}
				for (std::size_t index = toastsBefore; index < toasts.size(); ++index) {
					if (toasts[index].first != "Wall placed") {
						refused.push_back(toasts[index].first + ": " + toasts[index].second);
					}
				}
			}
			drawing->finishChain();
			drawing->deactivate();
			return refused;
		}

		// The west square's three walls away from the seam, and the east square's.
		std::vector<std::string> threeWallsEach(const char* westThickness = "Standard", const char* eastThickness = "Standard") {
			std::vector<std::string> refused = chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}}, westThickness);
			for (const std::string& text : chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}}, eastThickness)) {
				refused.push_back(text);
			}
			return refused;
		}

		void buildEverything() {
			construction::ConstructionWorld& built = drawing->world();
			for (const construction::WallSegment& wall : std::vector(built.segments())) {
				built.setSegmentState(wall.id, construction::FoundationState::Built);
			}
			for (const construction::Opening& opening : std::vector(built.openings())) {
				built.setOpeningState(opening.id, construction::FoundationState::Built);
			}
		}

		[[nodiscard]] geometry::nav::NavMesh mesh() const {
			geometry::nav::NavMeshInput input;
			input.polygons.push_back(nav::borderRing({-7000, -5000}, {7000, 5000}));
			nav::extractWalls(drawing->world(), assets::ConstructionRegistry::Get(), input.polygons, input.doors);
			nav::appendSeamClosures(drawing->world(), input.polygons);
			return geometry::nav::buildNavMesh(input);
		}

		[[nodiscard]] static bool reachable(const geometry::nav::NavMesh& navMesh, geometry::Vec2i64 from, geometry::Vec2i64 to) {
			return geometry::nav::pathThrough(navMesh, from, to, 1).reachable;
		}

		// The wall whose centre line runs nearest `point`.
		[[nodiscard]] construction::SegmentId wallNear(glm::vec2 point) const {
			const construction::ConstructionWorld& built = drawing->world();
			construction::SegmentId				   nearest = construction::kInvalidSegment;
			double								   best = 0.0;
			for (const construction::WallSegment& wall : built.segments()) {
				const cedar::Vec2 start = geometry::dequantize(built.getVertex(wall.v0)->pos);
				const cedar::Vec2 end = geometry::dequantize(built.getVertex(wall.v1)->pos);
				const glm::vec2	  middle{(start.x + end.x) / 2.0F, (start.y + end.y) / 2.0F};
				const double	  distance = glm::length(middle - point);
				if (nearest == construction::kInvalidSegment || distance < best) {
					nearest = wall.id;
					best = distance;
				}
			}
			return nearest;
		}

		static constexpr geometry::Vec2i64 kOutside{0, 3500};
		static constexpr geometry::Vec2i64 kWest{-2000, 0};
		static constexpr geometry::Vec2i64 kEast{2000, 0};
	};

} // namespace

// Three walls on each square, drawn through the tool: every click taken, one room across the seam, and no way out
// through the two gaps where the top and bottom walls end 0.204 m apart.
TEST_F(DrawingSeamRoomTest, ThreeWallsOnEachSquareMakeOneSealedRoom) {
	squares();
	const std::vector<std::string> refused = threeWallsEach();
	EXPECT_TRUE(refused.empty()) << refused.front();
	ASSERT_EQ(drawing->world().segments().size(), 6U) << lastToast();
	buildEverything();
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 1U);
	const geometry::nav::NavMesh navMesh = mesh();
	EXPECT_TRUE(reachable(navMesh, kWest, kEast));
	EXPECT_FALSE(reachable(navMesh, kWest, kOutside));
	EXPECT_FALSE(reachable(navMesh, kEast, geometry::Vec2i64{0, -3500}));
}

// The west square walled whole and the east on three sides: two sealed rooms, a door in the seam wall joins them,
// and no door where the east walls' ends close against it. A light west wall and heavy east walls, so those
// ends meet the seam wall clear of its corners.
TEST_F(DrawingSeamRoomTest, OneSquareWalledOnTheSeamMakesTwoRoomsADoorJoins) {
	squares();
	std::vector<std::string> refused =
		chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}}, "Light");
	for (const std::string& text : chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}}, "Heavy")) {
		refused.push_back(text);
	}
	EXPECT_TRUE(refused.empty()) << refused.front();
	buildEverything();
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 2U);
	EXPECT_FALSE(reachable(mesh(), kWest, kEast));
	EXPECT_FALSE(reachable(mesh(), kEast, kOutside));

	const construction::SegmentId		seamWall = wallNear({0.0F, 0.0F});
	const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), drawing->world());
	const auto verdict = [&](float t) { return validator.validateOpening(seamWall, t, "Door", "Wood", "Regular"); };
	const bool runsUp = drawing->world().getVertex(drawing->world().getSegment(seamWall)->v0)->pos.y < 0;
	EXPECT_EQ(construction::validationReason(verdict(runsUp ? 0.765F : 0.235F).code), "opens onto a wall");
	ASSERT_TRUE(verdict(0.5F).ok()) << construction::validationReason(verdict(0.5F).code);
	ASSERT_NE(drawing->world().addOpening(seamWall, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
	buildEverything();
	const geometry::nav::NavMesh doored = mesh();
	EXPECT_TRUE(reachable(doored, kWest, kEast));
	EXPECT_FALSE(reachable(doored, kEast, kOutside));
}

// Both squares walled whole, back to back on the seam: two sealed rooms, the slot between the seam walls solid,
// and no door or window on the stretch they share, whether the opening or the second wall comes first.
TEST_F(DrawingSeamRoomTest, BothSquaresWalledOnTheSeamLeaveNoSlotAndNoOpeningBetween) {
	squares();
	std::vector<std::string> refused = chain({{0.0F, -2.0F}, {-4.0F, -2.0F}, {-4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}});
	ASSERT_TRUE(refused.empty()) << refused.front();
	const construction::SegmentId westSeamWall = wallNear({-0.1F, 0.0F});
	ASSERT_NE(drawing->world().addOpening(westSeamWall, 0.5F, "Window", "Wood", "Regular"), construction::kInvalidOpening);
	refused = chain({{0.0F, -2.0F}, {4.0F, -2.0F}, {4.0F, 2.0F}, {0.0F, 2.0F}, {0.0F, -2.0F}});
	EXPECT_NE(std::ranges::find(refused, "Invalid point: an opening is in the way"), refused.end()) << "the east seam wall faces the window";
	for (const construction::Opening& opening : std::vector(drawing->world().openings())) {
		drawing->world().removeOpening(opening.id);
	}
	refused = chain({{0.0F, 2.0F}, {0.0F, -2.0F}});
	EXPECT_TRUE(refused.empty()) << refused.front();
	buildEverything();
	EXPECT_EQ(construction::detectRooms(drawing->world()).size(), 2U);

	const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), drawing->world());
	for (const construction::SegmentId seamWall : {westSeamWall, wallNear({0.1F, 0.0F})}) {
		for (const char* type : {"Door", "Window"}) {
			EXPECT_EQ(construction::validationReason(validator.validateOpening(seamWall, 0.5F, type, "Wood", "Regular").code), "opens onto a wall");
		}
	}
	const geometry::nav::NavMesh navMesh = mesh();
	EXPECT_FALSE(reachable(navMesh, kWest, kEast));
	for (const geometry::Vec2i64 elsewhere : {kWest, kEast, kOutside}) {
		EXPECT_FALSE(reachable(navMesh, {0, 0}, elsewhere)) << "the slot is solid";
	}
}
// With the chain on the small foundation of a part-of-an-edge pair, a click along the shared edge that
// neither foundation takes is refused on the side the pointer is on: a pixel inside the small one, against
// the small one, the chain staying put; a pixel over the big one, against the big one's wall, where the
// chain shows while the pointer is there.
TEST_F(DrawingWallNeighboursTest, AClickNoFoundationTakesIsRefusedOnThePointersSide) {
	freshTool(96.0F);
	const Pair pair = buildPair(Meeting::PartOfAnEdge, 0.0F);
	ASSERT_TRUE(wallRound(pair.first, 0, 1, std::nullopt).closed);
	const float pixel = 1.0F / 96.0F;
	drawing->activateWallTool();
	clickWith(*drawing, {pixel, -1.0F + pixel}); // the small one's shared corner, a pixel inside it
	ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
	ASSERT_EQ(drawing->snapshot().wallHost, pair.second);

	hover({pixel, 1.0F - pixel}); // its other shared corner, a pixel inside it
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	EXPECT_GT(drawing->snapshot().points.front().x, 0.0F);
	EXPECT_EQ(drawing->snapshot().verdict.reason, "walls too close");
	clickWith(*drawing, {pixel, 1.0F - pixel});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_EQ(lastToast(), "Invalid point: walls too close");

	hover({-pixel, 1.0F - pixel}); // the same corner, a pixel over the big one
	EXPECT_EQ(drawing->snapshot().wallHost, pair.first);
	EXPECT_EQ(drawing->snapshot().verdict.reason, "walls overlap");
	clickWith(*drawing, {-pixel, 1.0F - pixel});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_EQ(lastToast(), "Invalid point: walls overlap");

	hover({4.0F, 1.0F}); // the small one's far corner, which only it takes
	EXPECT_EQ(drawing->snapshot().wallHost, pair.second);
	EXPECT_TRUE(drawing->snapshot().verdict.valid) << drawing->snapshot().verdict.reason;
}

// Zoomed far out, a pointer just past a foundation's edge catch, over the end of a wall on that edge's
// inset line, snaps to the wall end, and the first click starts the chain on the foundation the end is on.
TEST_F(DrawingWallNeighboursTest, AFirstClickSnappedOntoAWallEndFromOutsideTheFoundationStartsTheChain) {
	const float pixelsPerMeter = 4.0F;
	freshTool(pixelsPerMeter);
	construction::ConstructionWorld& built = drawing->world();
	const auto						 foundation = built.commitFoundation(std::vector<cedar::Vec2>{{-20.0F, -10.0F}, {20.0F, -10.0F}, {20.0F, 10.0F}, {-20.0F, 10.0F}}, "Wood");
	ASSERT_TRUE(foundation.ok());
	built.setState(foundation.id, construction::FoundationState::Built);
	const std::int64_t inset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm + 2;
	ASSERT_TRUE(built.commitSegment({-5000, -10000 + inset}, {5000, -10000 + inset}, "Wood", "Standard", foundation.id, built.version()).ok());
	const glm::vec2 pointer{5.0F, -10.0F - 13.0F / pixelsPerMeter}; // 13 px past the edge, outside its 12 px catch
	drawing->activateWallTool();
	hover(pointer);
	ASSERT_EQ(drawing->snapshot().snap->kind, construction::SnapKind::WallEndpoint);
	EXPECT_TRUE(drawing->snapshot().verdict.proposed);
	clickWith(*drawing, pointer);
	EXPECT_EQ(drawing->status().pointCount, 1) << lastToast();
	EXPECT_EQ(drawing->snapshot().wallHost, foundation.id);
}

// Ctrl+click exactly on a shared edge fills the edge of the foundation with the lower id, the tie every
// other wall tool click takes.
TEST_F(DrawingWallNeighboursTest, EdgeFillOnASharedEdgeFillsTheLowerIdFoundation) {
	freshTool(96.0F);
	const Pair pair = buildPair(Meeting::WholeEdge, 0.0F);
	ASSERT_LT(pair.first, pair.second);
	drawing->activateWallTool();
	const glm::vec2 onSharedEdge = seen.screenOf({0.0F, 0.0F});
	drawing->handleClick(onSharedEdge.x, onSharedEdge.y, kViewportWidth, kViewportHeight, false, /*ctrl=*/true);
	ASSERT_EQ(drawing->world().segments().size(), 1U) << lastToast();
	const construction::WallSegment& wall = drawing->world().segments().front();
	EXPECT_EQ(wall.hostFoundation, pair.first);
	EXPECT_LT(drawing->world().getVertex(wall.v0)->pos.x, 0);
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
			seen.camera.setZoom(kDrawingZoom);
			navigation = &world_sim::testing::meshCreekWorld(seen.world, emptyPlacement);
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

		void hostFoundation(float southY, float northY) {
			const auto foundation =
				drawing->world().commitFoundation(std::vector<cedar::Vec2>{{4.0F, southY}, {16.0F, southY}, {16.0F, northY}, {4.0F, northY}}, "Wood");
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
	seen.world.addComponent<ecs::Position>(trunk, ecs::Position{trunkAt});
	seen.world.addComponent<ecs::Appearance>(trunk, ecs::Appearance{kTrunk});
	seen.world.update(0.016F);
	navigation->finishPendingBuilds();
	ASSERT_FALSE(navigation->isAreaBuildableNow({glm::vec2{15.9F, trunkAt.y}})) << "the trunk's hole reaches the wall's centreline";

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
	seen.world.addComponent<ecs::Position>(crate, ecs::Position{{5.0F, kCreekY - 13.0F}});
	seen.world.addComponent<ecs::Appearance>(crate, ecs::Appearance{kCrateItem});
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{.targetPosition = glm::vec2{10.0F, kCreekY - 8.0F}});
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
	seen.world.addComponent<ecs::Position>(crate, ecs::Position{{5.0F, kCreekY - 13.0F}});
	seen.world.addComponent<ecs::Appearance>(crate, ecs::Appearance{kCrateItem});
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{.targetPosition = glm::vec2{10.0F, kCreekY - 8.0F}});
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
	EXPECT_EQ(verdict.modifyReason, "not on buildable ground");
	EXPECT_FALSE(drawing->status().valid);
	EXPECT_EQ(drawing->status().message, "not on buildable ground");
	click({14.0F, kCreekY - 2.0F});
	EXPECT_EQ(lastToast(), "Can't modify foundation: not on buildable ground");
	EXPECT_EQ(drawing->status().pointCount, 3);
}

// The dev verb's path refuses the same addition, with no tool and no close verdict before it.
TEST_F(DrawingFordTest, AnAdditionAcrossTheCreekIsRefusedThroughTheDevVerb) {
	hostFoundation(kCreekY - 14.0F, kCreekY - 2.0F);
	const construction::FoundationId						target = drawing->world().foundations().front().id;
	const world_sim::DrawingSystem::FoundationModifyOutcome outcome = drawing->applyModify(
		target, {{6.0F, kCreekY - 2.0F}, {6.0F, kCreekY + 3.0F}, {14.0F, kCreekY + 3.0F}, {14.0F, kCreekY - 2.0F}}, false
	);
	EXPECT_FALSE(outcome.ok);
	EXPECT_EQ(outcome.reason, "not on buildable ground");
	EXPECT_EQ(drawing->world().foundations().size(), 1U);
}

TEST_F(DrawingFordTest, FoundationCloseAcrossTheCreekIsRefused) {
	drawing->activateFoundationTool();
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

// A rectangle whose first corner lands in the creek, then closed 0.2 m off its first placed
// corner: every refused click toasts once.
TEST_F(DrawingFordTest, ARefusedClickToastsOnce) {
	drawing->activateFoundationTool();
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
	drawing->activateRectangleTool();
	const glm::vec2 inCreek = seen.screenOf({6.0F, kCreekY});
	drawing->handleMouseMove(inCreek.x, inCreek.y, kViewportWidth, kViewportHeight, false);
	EXPECT_TRUE(drawing->previewVerdict().markerInvalid);
	const world_sim::DrawingFeedbackInput input = drawing->feedbackInput(
		assets::ConstructionRegistry::Get().rendering().preview, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText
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
	drawing->activateRectangleTool();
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
			const auto floor = drawing->world().commitFoundation(ring, "Wood");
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
			drawing->activateFoundationTool();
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

// An addition to a built floor: the chain starts on its edge, takes points outside, and the point
// back on the edge commits it as an extension blueprint, whose merge once built leaves the outline
// the strip read. No halo (Modify never closes on its first point), and the tool stays on.
TEST_F(DrawingCloseTest, AnAdditionToABuiltFloorPlacesAnExtensionThatMergesIntoTheOutline) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	const geometry::Ring			 before = drawing->world().get(target)->ring;
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform({8.0F, 6.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_TRUE(drawing->previewVerdict().valid);
	EXPECT_TRUE(drawing->previewVerdict().modifyReason.empty());
	EXPECT_TRUE(drawing->pointerPreview().trialOutline);
	EXPECT_NEAR(drawing->status().areaSquareMeters, 80.0F, 1e-3F);
	EXPECT_NEAR(drawing->status().areaDeltaSquareMeters, 16.0F, 1e-3F);
	place({{8.0F, 6.0F}});
	EXPECT_EQ(drawing->status().pointCount, 0) << lastToast();
	EXPECT_EQ(toasts.back().first, "Extension placed") << lastToast();
	EXPECT_EQ(drawing->activeTool(), world_sim::ToolKind::FoundationModify) << "each commit is one change; the tool stays on";

	const construction::FoundationId extension = drawing->world().pendingExtensionOf(target);
	ASSERT_NE(extension, construction::kInvalidFoundation);
	EXPECT_NEAR(drawing->world().areaSquareMeters(extension), 16.0F, 1e-3F);
	EXPECT_EQ(drawing->world().get(target)->ring, before) << "the built outline is never touched for the extension";
	drawing->world().setState(extension, construction::FoundationState::Built);
	EXPECT_NE(drawing->mergeExtension(extension), ecs::kInvalidEntity);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 80.0F, 1e-3F);
	EXPECT_EQ(drawing->world().get(target)->ring.size(), 8U) << "no corner left on a straight line";
}

// A cancelled extension leaves the built foundation as it was, corner for corner.
TEST_F(DrawingCloseTest, ACancelledExtensionLeavesTheBuiltFoundationAsItWas) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	const geometry::Ring			 before = drawing->world().get(target)->ring;
	drawing->activateModifyTool(target);
	// Round the corner (8, 8), one end 0.6 m from it.
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 12.0F}, {7.4F, 12.0F}, {7.4F, 8.0F}});
	ASSERT_EQ(toasts.back().first, "Extension placed") << lastToast();
	const construction::FoundationId extension = drawing->world().pendingExtensionOf(target);
	ASSERT_NE(extension, construction::kInvalidFoundation);
	ASSERT_TRUE(drawing->world().removeFoundation(extension));
	EXPECT_EQ(drawing->world().get(target)->ring, before);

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
		EXPECT_NEAR(drawing->snapshot().snap->point.y, 0.0F, 1e-4F) << beside.y;
		EXPECT_TRUE(drawing->status().valid) << drawing->status().message;
	}
	place({{8.0F, 0.3F}, {12.0F, 0.3F}, {12.0F, 4.0F}, {8.0F, 4.0F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area added");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F + 15.4F, 1e-2F) << "the piece runs from the corner (8, 0) to (12, 0.3)";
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

// The target goes (demolished, merged away) while Modify is on it: the next move leaves the tool.
// 40 km out a float's step is about 4 mm, so an end landed just beyond a corner's spacing would come
// back from its float inside it, or off the edge. The chain keeps the millimetre each end landed on:
// no landed end is refused, and a chain from one commits.
TEST_F(DrawingCloseTest, FarFromTheOriginAnEndIsJudgedWhereItLanded) {
	seen.visibility.setRevealed(true);
	seen.camera.setPosition({40005.0F, 40000.0F});
	const auto far = drawing->world().commitFoundation(
		geometry::Ring{{40000000, 40000000}, {40010000, 40001000}, {40010000, 40010000}, {40000000, 40010000}}, "Wood"
	);
	ASSERT_TRUE(far.ok());
	drawing->spawnBlueprintEntity(far.id);
	drawing->activateModifyTool(far.id);
	int refused = 0;
	for (int millimetres = 480; millimetres <= 540; ++millimetres) {
		const float along = static_cast<float>(millimetres) / 1000.0F;
		hoverFreeform({40000.0F + along * 0.995F, 40000.0F + along * 0.0995F});
		refused += drawing->status().valid ? 0 : 1;
	}
	EXPECT_EQ(refused, 0) << "the last refusal: " << drawing->status().message;
	place({{40002.0F, 40000.2F}, {40002.0F, 39998.0F}, {40005.0F, 39998.0F}, {40005.0F, 40000.5F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area added");
}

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
	ASSERT_TRUE(drawing->world()
					.commitFoundation(std::vector<cedar::Vec2>{{13.0F, 0.0F}, {17.0F, 0.0F}, {17.0F, 8.0F}, {13.0F, 8.0F}}, "Wood")
					.ok());
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.5F, 2.0F}, {12.5F, 6.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hoverFreeform({8.0F, 6.0F});
	EXPECT_EQ(drawing->previewVerdict().modifyReason, "too close to another foundation");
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
	EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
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

// A refused commit's reason draws beside the pointer. At twice the interface size it draws twice as
// large and twice as far off the pointer, and the snap labels keep off the box it draws in.
TEST_F(DrawingCloseTest, TheBoxTheLabelsKeepOffIsWhereTheReasonDrawsAtTheUiScale) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	hoverFreeform({8.0F, 6.0F});
	ASSERT_EQ(drawing->previewVerdict().modifyReason, "must attach to the foundation from inside");

	constexpr float kUiScale = 2.0F;
	const auto		measure = [](const std::string& text, float sizePx, world_sim::FeedbackTextWeight /*weight*/) {
		 return cedar::Vec2{0.5F * sizePx * static_cast<float>(text.size()), 1.25F * sizePx};
	};
	const std::optional<world_sim::DrawingSystem::ModifyReason> reason =
		drawing->modifyReason(kViewportWidth, kViewportHeight, kUiScale, measure);
	ASSERT_TRUE(reason.has_value());
	const glm::vec2 pointer = seen.screenOf({8.0F, 6.0F});
	EXPECT_FLOAT_EQ(reason->position.x, pointer.x + 14.0F * kUiScale);
	EXPECT_FLOAT_EQ(reason->position.y, pointer.y - 22.0F * kUiScale);
	EXPECT_FLOAT_EQ(reason->textScale, 0.8F * kUiScale);

	const world_sim::DrawingFeedbackInput input = drawing->feedbackInput(
		assets::ConstructionRegistry::Get().rendering().preview, kViewportWidth, kViewportHeight, kUiScale, measure
	);
	EXPECT_FLOAT_EQ(input.uiScale, kUiScale);
	ASSERT_TRUE(input.keepClear.has_value());
	const cedar::Vec2 drawnSize = measure(reason->text, reason->textScale * world_sim::kRendererFontBaseSizePx, world_sim::FeedbackTextWeight::Regular);
	constexpr float		   kShadowPx = 1.0F;
	EXPECT_FLOAT_EQ(input.keepClear->left, reason->position.x);
	EXPECT_FLOAT_EQ(input.keepClear->top, reason->position.y);
	EXPECT_FLOAT_EQ(input.keepClear->right, reason->position.x + drawnSize.x + kShadowPx);
	EXPECT_FLOAT_EQ(input.keepClear->bottom, reason->position.y + drawnSize.y + kShadowPx);
	EXPECT_FALSE(input.canClose) << "Modify's chain never closes on its first point";
}

TEST_F(DrawingCloseTest, AnAdditionOntoUnexploredGroundIsRefused) {
	seen.visibility.revealLanding({60.0F, 0.0F}, 15.0F);
	const construction::FoundationId target = builtFloor({{20.0F, -5.0F}, {30.0F, -5.0F}, {30.0F, 5.0F}, {20.0F, 5.0F}});
	drawing->activateModifyTool(target);
	place({{30.0F, -2.0F}, {65.0F, -2.0F}, {65.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3) << lastToast();
	hover({30.0F, 2.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	EXPECT_FALSE(drawing->previewVerdict().trialOutlineValid);
	EXPECT_EQ(drawing->previewVerdict().modifyReason, "the area is unexplored");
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
	ASSERT_TRUE(drawing->world()
					.commitRemoval(
						target,
						{{6000, 0}, {8000, 0}, {8000, 2000}, {6000, 2000}},
						{{0, 0}, {6000, 0}, {6000, 2000}, {8000, 2000}, {8000, 8000}, {0, 8000}}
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
	EXPECT_EQ(drawing->previewVerdict().modifyReason, "must attach to the foundation from outside");
	place({{8.0F, 4.0F}});
	EXPECT_EQ(lastToast(), "Can't modify foundation: must attach to the foundation from outside");
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F);

	ASSERT_TRUE(drawing->cancel());
	drawing->setSubtractToggle(true);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << "points outside, in Subtract: " << lastToast();
	hoverFreeform({8.0F, 6.0F});
	EXPECT_EQ(drawing->previewVerdict().modifyReason, "must attach to the foundation from inside");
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
	EXPECT_EQ(drawing->previewVerdict().modifyReason, "must attach to the foundation at two points");
	place({{8.0F, 2.0F}});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F);
}

TEST_F(DrawingCloseTest, ACutFromABlueprintReshapesIt) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	drawing->setSubtractToggle(true);
	place({{4.0F, 0.0F}, {4.0F, 4.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	hover({8.0F, 4.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
	EXPECT_NEAR(drawing->status().areaSquareMeters, 48.0F, 1e-3F);
	EXPECT_NEAR(drawing->status().areaDeltaSquareMeters, -16.0F, 1e-3F);
	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, 1e-3F);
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
	EXPECT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;

	hoverHolding({8.0F, 4.0F}, false);
	EXPECT_FALSE(drawing->status().modifySubtract) << "a Ctrl release with the mouse still";
	EXPECT_EQ(drawing->previewVerdict().modifyReason, "must attach to the foundation from outside");
	clickHolding({8.0F, 4.0F}, false);
	EXPECT_EQ(lastToast(), "Can't modify foundation: must attach to the foundation from outside");
	EXPECT_EQ(drawing->status().pointCount, 2);

	clickHolding({8.0F, 4.0F}, true);
	EXPECT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, 1e-3F);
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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
	drawing->setSubtractToggle(true);
	EXPECT_EQ(drawing->previewVerdict().modifyReason, "must attach to the foundation from inside");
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
	EXPECT_NEAR(drawing->snapshot().snap->point.y, 2.0F, 1e-4F) << "snapped onto the angle step";
	hoverHolding(offTheStep, false, true);
	EXPECT_NEAR(drawing->snapshot().snap->point.y, 2.3F, 1e-4F) << "Alt alone: the raw pointer";
	hoverHolding(offTheStep, true, false);
	EXPECT_TRUE(drawing->status().modifySubtract);
	EXPECT_NEAR(drawing->snapshot().snap->point.y, 2.0F, 1e-4F);
}

// Esc drops what is in progress and stays on; with nothing in progress it leaves Modify.
TEST_F(DrawingCloseTest, EscDropsTheChainThenLeavesModify) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	ASSERT_TRUE(drawing->cancel());
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(drawing->activeTool(), world_sim::ToolKind::FoundationModify);
	ASSERT_TRUE(drawing->cancel());
	EXPECT_FALSE(drawing->activeTool().has_value());
}

// Each commit is one change: after one, the tool stays on the same target for the next.
TEST_F(DrawingCloseTest, ModifyStaysOnAfterACommitForTheNextChange) {
	const construction::FoundationId target = blueprintFloor();
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}, {8.0F, 6.0F}});
	ASSERT_EQ(lastToast(), "Foundation reshaped: area added");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 80.0F, 1e-3F);
	EXPECT_EQ(drawing->activeTool(), world_sim::ToolKind::FoundationModify);
	drawing->setSubtractToggle(true);
	place({{0.0F, 2.0F}, {2.0F, 2.0F}, {2.0F, 4.0F}, {0.0F, 4.0F}});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 76.0F, 1e-3F);
}

// Only the closing segment reaches past what is seen.
TEST_F(DrawingCloseTest, WallCloseWhoseClosingSegmentAloneIsUnexploredIsRefused) {
	seen.visibility.revealLanding({50.0F, 0.0F}, 15.0F);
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
	seen.visibility.revealLanding({50.0F, 0.0F}, 15.0F);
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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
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
	drawing->activateFoundationTool();
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	hover({0.0F, 0.0F});
	ASSERT_TRUE(drawing->previewVerdict().closeHalo);
	ASSERT_TRUE(drawing->world().commitFoundation(std::vector<cedar::Vec2>{{2.0F, 2.0F}, {4.0F, 2.0F}, {4.0F, 4.0F}, {2.0F, 4.0F}}, "Wood").ok());
	hover({0.0F, 0.0F});
	EXPECT_FALSE(drawing->previewVerdict().closeHalo);
	EXPECT_FALSE(drawing->status().valid);
	click({0.0F, 0.0F});
	EXPECT_EQ(lastToast(), "Cannot close: " + construction::validationReason(construction::ValidationCode::OverlapsExisting));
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
	drawing->activateFoundationTool();
	const glm::vec2 firstCorner{0.0F, 0.0F};
	place({firstCorner, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	hoverFreeform(firstCorner + kPastTheCatch);
	ASSERT_TRUE(drawing->previewVerdict().closeHalo) << "the rescue reaches the pointer: " << drawing->status().message;
	ASSERT_TRUE(drawing->world().commitFoundation(std::vector<cedar::Vec2>{{2.0F, 2.0F}, {4.0F, 2.0F}, {4.0F, 4.0F}, {2.0F, 4.0F}}, "Wood").ok());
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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
	auto* blueprint = seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().get(target)->entity);
	ASSERT_NE(blueprint, nullptr);
	blueprint->workDone = 1.0F;
	place({{8.0F, 6.0F}});
	EXPECT_EQ(drawing->status().pointCount, 3);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F);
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
			construction.setDropResourceCallback([this](const std::string& defName, float x, float y, uint32_t quantity, glm::vec2) {
				drops.push_back({defName, quantity, {x, y}});
			});
			construction.setStructureDeconstructedCallback([this](ecs::EntityID entity) {
				const auto* structure = seen.world.getComponent<ecs::Structure>(entity);
				if (structure->kind == ecs::StructureKind::Wall) {
					drawing->world().removeSegment(structure->graphId);
				} else if (structure->kind == ecs::StructureKind::Opening) {
					drawing->world().removeOpening(structure->graphId);
				} else if (structure->kind == ecs::StructureKind::FloorRemoval) {
					drawing->completeRemoval(structure->graphId);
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

		void runConstruction(int frames) {
			auto& construction = seen.world.getSystem<ecs::ConstructionSystem>();
			for (int frame = 0; frame < frames; ++frame) {
				construction.update(0.016F);
			}
		}

		construction::SegmentId wallBlueprint(construction::FoundationId host, glm::vec2 from, glm::vec2 to) {
			EXPECT_EQ(drawing->devCommitWalls({{from.x, from.y}, {to.x, to.y}}, "Wood", "Standard", host, false).committed, 1);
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

		std::vector<Drop> drops;
	};

} // namespace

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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
	EXPECT_EQ(drawing->status().modifyTakes, "Cancels 2 wall blueprints, 1 door");
	const world_sim::StatusHint hint = world_sim::statusHint(drawing->status());
	EXPECT_EQ(hint.text, "Cancels 2 wall blueprints, 1 door");
	EXPECT_EQ(hint.tone, world_sim::StatusHintTone::Warn);
	EXPECT_EQ(drawing->world().segments().size(), 3U) << "nothing goes before the click";

	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Foundation reshaped: area removed");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, 1e-3F);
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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
	EXPECT_TRUE(drawing->status().modifyTakes.empty());
	EXPECT_EQ(world_sim::statusHint(drawing->status()).text, "Click the edge to finish");
	click({0.0F, 2.0F});
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 44.0F, 1e-3F) << lastToast();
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
	ASSERT_EQ(drawing->devCommitWalls({{5.0F, 1.0F}, {7.0F, 1.0F}}, "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId inCut = drawing->world().segments().back().id;
	ASSERT_EQ(drawing->devCommitWalls({{5.0F, 4.05F}, {7.5F, 4.05F}}, "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId straddling = drawing->world().segments().back().id;
	const construction::OpeningId door = drawing->devCommitOpening(straddling, 0.5F, "Door", "Regular", true);
	ASSERT_NE(door, construction::kInvalidOpening);
	const construction::SegmentId plan = wallBlueprint(target, {5.0F, 2.5F}, {7.0F, 2.5F});
	ASSERT_EQ(drawing->devCommitWalls({{1.0F, 6.0F}, {4.0F, 6.0F}}, "Wood", "Standard", target, true).committed, 1);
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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
	EXPECT_EQ(drawing->status().modifyTakes, "Demolishes 2 wall segments, 1 door; cancels 1 wall blueprint");

	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Removal placed: the part goes once its walls are down");
	EXPECT_FALSE(drawing->activeTool().has_value()) << "nothing more can change the foundation until the removal is done";
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F) << "the outline is whole until the floor goes";
	const construction::RemovalId removal = drawing->world().pendingRemovalOf(target);
	ASSERT_NE(removal, construction::kInvalidRemoval);
	const ecs::EntityID order = drawing->world().getRemoval(removal)->entity;
	ASSERT_NE(order, ecs::kInvalidEntity);
	const auto* orderKind = seen.world.getComponent<ecs::Structure>(order);
	ASSERT_NE(orderKind, nullptr);
	EXPECT_EQ(orderKind->kind, ecs::StructureKind::FloorRemoval);
	EXPECT_EQ(orderKind->graphId, removal);
	EXPECT_TRUE(
		ecs::FootprintBounds(drawing->world().getRemoval(removal)->piece).contains(seen.world.getComponent<ecs::Position>(order)->value)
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

	runConstruction(30);
	const auto* goal = ecs::GoalTaskRegistry::Get().getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->type, ecs::GoalType::Deconstruct);
	EXPECT_EQ(goal->status, ecs::GoalStatus::Blocked) << "the walls go first";
	EXPECT_TRUE(seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getOpening(door)->entity)->demolishing)
		<< "the door on a wall coming down follows it";

	// The door and the walls taken down, as their demolition work leaves them.
	ASSERT_TRUE(drawing->world().removeSegment(straddling));
	ASSERT_TRUE(drawing->world().removeSegment(inCut));
	runConstruction(30);
	goal = ecs::GoalTaskRegistry::Get().getGoalByDestination(order);
	ASSERT_NE(goal, nullptr);
	EXPECT_EQ(goal->status, ecs::GoalStatus::Available) << "the wall on the kept floor does not hold it";

	const float refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
	const auto	wholeSalvage = site().salvage(refundPercent);
	const auto	partSalvage = drawing->completeRemoval(removal);
	ASSERT_TRUE(partSalvage.has_value());
	EXPECT_FALSE(drawing->completeRemoval(removal).has_value()) << "it completes once; the scene drops and destroys only then";
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, 1e-3F);
	EXPECT_EQ(drawing->world().pendingRemovalOf(target), construction::kInvalidRemoval);
	EXPECT_EQ(site().required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(48.0F)}}));
	EXPECT_EQ(site().delivered, site().required) << "the floor keeps exactly its own share";
	EXPECT_NEAR(site().workTotal, workBefore * 0.75F, 1e-3F);
	EXPECT_EQ(site().workDone, site().workTotal);
	EXPECT_NEAR(seen.world.getComponent<ecs::StructureHealth>(drawing->world().get(target)->entity)->maxHp, hitPointsBefore * 0.75F, 1e-2F);
	EXPECT_TRUE(
		ecs::FootprintBounds(drawing->world().get(target)->ring)
			.contains(seen.world.getComponent<ecs::Position>(drawing->world().get(target)->entity)->value)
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

// A floor removal never completes while a wall stands over its part, however it got there: nothing is refunded, the floor
// keeps its outline and manifest, and the order waits again with its work to do. With the wall gone it completes.
TEST_F(DrawingCutTest, ARemovalDoesNotCompleteUnderAWall) {
	const construction::FoundationId target = builtSite();
	const auto						 outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	auto* order = seen.world.getComponent<ecs::StructureBlueprint>(outcome.entity);
	order->workDone = 0.0F;
	// A wall over the part, committed past the tools as only a dev verb or an older save could.
	const auto wall =
		drawing->world().commitSegment(geometry::quantize({5.0F, 1.0F}), geometry::quantize({7.0F, 1.0F}), "Wood", "Standard", target, 0);
	ASSERT_TRUE(wall.ok());
	EXPECT_FALSE(drawing->completeRemoval(outcome.removal).has_value());
	EXPECT_NE(drawing->world().getRemoval(outcome.removal), nullptr);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F);
	order = seen.world.getComponent<ecs::StructureBlueprint>(outcome.entity);
	EXPECT_EQ(order->workDone, order->workTotal) << "back to waiting, its work to do again";
	EXPECT_EQ(siteOf(target).required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(64.0F)}}));
	ASSERT_TRUE(drawing->world().removeSegment(wall.id));
	EXPECT_TRUE(drawing->completeRemoval(outcome.removal).has_value());
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 48.0F, 1e-3F);
}

// Demolish lands in the tick the order's work could finish: the cancel empties the order, so a colonist mid-action has
// nothing to finish, its salvage reads empty, and completing it fails; the floor's own teardown refunds the whole once.
TEST_F(DrawingCutTest, ACancelledOrderHasNothingLeftToFinishOrSalvage) {
	const construction::FoundationId target = builtSite();
	const auto						 outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	auto* order = seen.world.getComponent<ecs::StructureBlueprint>(outcome.entity);
	order->workDone = order->workTotal / 2.0F;
	order->teardownBegun = true;

	EXPECT_EQ(drawing->cancelRemoval(target), outcome.entity);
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
		drawing->world().commitSegment(geometry::quantize({5.0F, 1.0F}), geometry::quantize({7.0F, 1.0F}), "Wood", "Standard", target, 0);
	ASSERT_TRUE(wall.ok());
	const auto outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
	ASSERT_TRUE(drawing->world().commitExtension(target, {{8000, 2000}, {12000, 2000}, {12000, 6000}, {8000, 6000}}).ok());
	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Can't modify foundation: finish the pending extension first");
	EXPECT_TRUE(drawing->world().removals().empty());
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F);
}

// Dev verbs keep the rules the tools keep for a part being removed: no wall on it, no wall splitting a wall marked for
// demolition, no opening on such a wall.
TEST_F(DrawingCutTest, TheDevVerbsKeepOffAPartBeingRemoved) {
	const construction::FoundationId target = builtSite();
	ASSERT_EQ(drawing->devCommitWalls({{1.0F, 6.0F}, {7.0F, 6.0F}}, "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId bar = drawing->world().segments().back().id;
	const auto					  outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->demolishing = true;

	const auto onPart = drawing->devCommitWalls({{5.0F, 1.0F}, {7.0F, 1.0F}}, "Wood", "Standard", target, false);
	EXPECT_EQ(onPart.committed, 0);
	EXPECT_EQ(onPart.skippedOnRemoval, 1);
	const auto join = drawing->devCommitWalls({{3.0F, 2.0F}, {3.0F, 6.0F}}, "Wood", "Standard", target, false);
	EXPECT_EQ(join.committed, 0);
	EXPECT_EQ(join.skippedOnRemoval, 1) << "it would split the wall being demolished";
	EXPECT_EQ(drawing->devCommitOpening(bar, 0.5F, "Door", "Regular", false), construction::kInvalidOpening);
	const auto kept = drawing->devCommitWalls({{1.0F, 2.0F}, {3.0F, 2.0F}}, "Wood", "Standard", target, false);
	EXPECT_EQ(kept.committed, 1) << "the floor that stays takes a wall";
}

// Edge fill keeps the same rules: along an edge whose band reaches the part, or ending in the middle of a wall being
// demolished, it is refused.
TEST_F(DrawingCutTest, EdgeFillKeepsOffAPartBeingRemovedAndAWallBeingDemolished) {
	const construction::FoundationId target = builtSite();
	const auto						 outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	drawing->activateWallTool();
	clickHolding({6.0F, 0.05F}, true);
	EXPECT_EQ(lastToast(), "Edge fill rejected: being removed");

	// An L whose reflex corner sits on the middle of a wall marked for demolition.
	const auto l = drawing->world().commitFoundation(
		std::vector<cedar::Vec2>{{20.0F, 0.0F}, {30.0F, 0.0F}, {30.0F, 4.0F}, {24.0F, 4.0F}, {24.0F, 10.0F}, {20.0F, 10.0F}}, "Wood"
	);
	ASSERT_TRUE(l.ok());
	ASSERT_TRUE(drawing->world().setState(l.id, construction::FoundationState::Built));
	const geometry::Ring& lRing = drawing->world().get(l.id)->ring;
	const auto			  reflex = std::find(lRing.begin(), lRing.end(), geometry::Vec2i64{24000, 4000});
	ASSERT_NE(reflex, lRing.end());
	const cedar::Vec2 fillEnd = geometry::dequantize(construction::outerFaceFlushCorner(
		lRing,
		static_cast<std::size_t>(reflex - lRing.begin()),
		assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm
	));
	ASSERT_EQ(drawing->devCommitWalls({{fillEnd.x, 1.0F}, {fillEnd.x, 8.0F}}, "Wood", "Standard", l.id, true).committed, 1);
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
			EXPECT_GT(drawing->devCommitWalls(chain, "Wood", "Standard", target, false).committed, 0);
			EXPECT_EQ(drawing->world().getSegment(slant), nullptr);
		}

		// Every piece cut from the slant, by the line it was drawn as.
		std::vector<const ecs::StructureBlueprint*> pieces() {
			const geometry::Vec2i64						from = geometry::quantize(cedar::Vec2{kSlantFrom.x, kSlantFrom.y});
			const geometry::Vec2i64						to = geometry::quantize(cedar::Vec2{kSlantTo.x, kSlantTo.y});
			std::vector<const ecs::StructureBlueprint*> found;
			for (const construction::WallSegment& wall : drawing->world().segments()) {
				if (wall.lineStart == from && wall.lineEnd == to) {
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
		EXPECT_GT(drawing->devCommitWalls({{4.0F, y - 0.4F}, {4.0F, y}}, "Wood", "Standard", target, false).committed, 0);
		ASSERT_EQ(drawing->world().getSegment(bar), nullptr) << "split";
		for (const construction::WallSegment& wall : drawing->world().segments()) {
			if (wall.lineStart.y != geometry::quantize(cedar::Vec2{0.0F, y}).y || wall.lineEnd.y != wall.lineStart.y) {
				continue;
			}
			const bool	   lowerPiece = std::min(drawing->world().getVertex(wall.v0)->pos.x, drawing->world().getVertex(wall.v1)->pos.x) == 1000;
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
		ASSERT_EQ(drawing->devCommitWalls({geometry::dequantize(from), geometry::dequantize(to)}, "Wood", "Standard", target, false).committed, 1);
		const construction::SegmentId bar = drawing->world().segments().back().id;
		seen.world.getComponent<ecs::StructureBlueprint>(drawing->world().getSegment(bar)->entity)->required = {{"Wood", 7}};
		const geometry::Vec2i64 partitionStart{joint.x - 1000, joint.y};
		EXPECT_GT(drawing->devCommitWalls({geometry::dequantize(partitionStart), geometry::dequantize(joint)}, "Wood", "Standard", target, false).committed, 0);
		ASSERT_EQ(drawing->world().getSegment(bar), nullptr) << "split";
		int pieces = 0;
		for (const construction::WallSegment& wall : drawing->world().segments()) {
			if (wall.lineStart != from || wall.lineEnd != to) {
				continue;
			}
			++pieces;
			const bool	   topPiece = std::max(drawing->world().getVertex(wall.v0)->pos.y, drawing->world().getVertex(wall.v1)->pos.y) == top.y;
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
		if (wall.lineStart == geometry::quantize(cedar::Vec2{kSlantFrom.x, kSlantFrom.y})) {
			ids.push_back(wall.id);
		}
	}
	for (const construction::SegmentId id : ids) {
		EXPECT_TRUE(drawing->demolishWall(id).given);
	}
}


// Demolishing the foundation, or the building, cancels its pending removal outright: the order is dropped with its goals
// and handed back to be destroyed, and the floor keeps its whole manifest, so its own teardown refunds it once.
TEST_F(DrawingCutTest, CancellingARemovalLeavesTheWholeFloorToItsOwnTeardown) {
	const construction::FoundationId target = builtSite();
	const auto						 outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	ASSERT_NE(outcome.removal, construction::kInvalidRemoval);
	runConstruction(30);
	ASSERT_NE(ecs::GoalTaskRegistry::Get().getGoalByDestination(outcome.entity), nullptr);

	EXPECT_EQ(drawing->cancelRemoval(target), outcome.entity);
	EXPECT_EQ(drawing->world().pendingRemovalOf(target), construction::kInvalidRemoval);
	EXPECT_EQ(ecs::GoalTaskRegistry::Get().getGoalByDestination(outcome.entity), nullptr);
	EXPECT_EQ(drawing->cancelRemoval(target), ecs::kInvalidEntity) << "nothing left to cancel";
	EXPECT_TRUE(drops.empty()) << "the order's share was never delivered to it; nothing drops";
	const ecs::StructureBlueprint& site = siteOf(target);
	EXPECT_EQ(site.required, (std::vector<std::pair<std::string, uint32_t>>{{"Wood", requiredFor(64.0F)}}));
	EXPECT_EQ(site.delivered, site.required);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F);

	seen.world.destroyEntity(outcome.entity);
	runConstruction(30);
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
			target = builtSite();
			inCut = builtWall({5.0F, 1.0F}, {7.0F, 1.0F});
			straddling = builtWall({5.0F, 4.05F}, {7.5F, 4.05F});
			door = drawing->devCommitOpening(straddling, 0.5F, "Door", "Regular", true);
			ASSERT_NE(door, construction::kInvalidOpening);
			playerOrdered = builtWall({5.0F, 2.5F}, {7.0F, 2.5F});
			blueprintOf(drawing->world().getSegment(playerOrdered)->entity).demolishing = true;

			const auto outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
			ASSERT_TRUE(outcome.ok) << outcome.reason;
			removal = outcome.removal;
			order = outcome.entity;
			runConstruction(30);
			ASSERT_TRUE(demolishing(wallEntity(inCut)));
			ASSERT_TRUE(demolishing(wallEntity(straddling)));
			ASSERT_TRUE(demolishing(openingEntity(door))) << "the door on a wall coming down follows it";
		}

		construction::SegmentId builtWall(glm::vec2 from, glm::vec2 to) {
			EXPECT_EQ(drawing->devCommitWalls({{from.x, from.y}, {to.x, to.y}}, "Wood", "Standard", target, true).committed, 1);
			return drawing->world().segments().back().id;
		}

		ecs::StructureBlueprint& blueprintOf(ecs::EntityID entity) { return *seen.world.getComponent<ecs::StructureBlueprint>(entity); }
		[[nodiscard]] ecs::EntityID wallEntity(construction::SegmentId id) const { return drawing->world().getSegment(id)->entity; }
		[[nodiscard]] ecs::EntityID openingEntity(construction::OpeningId id) const { return drawing->world().getOpening(id)->entity; }
		bool demolishing(ecs::EntityID entity) { return blueprintOf(entity).demolishing; }
		[[nodiscard]] static const ecs::GoalTask* goalOn(ecs::EntityID entity) {
			return ecs::GoalTaskRegistry::Get().getGoalByDestination(entity);
		}

		// A colonist at `structure` taking it down on the shipped deconstruct chain, as his teardown option starts it.
		// The action system's finish drops the salvage and removes the topology, as the scene's does.
		ecs::ActionSystem& teardownBy(ecs::EntityID structure) {
			auto& actions = seen.world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions(), 7U);
			ecs::testing::wireChains(seen.world, ecs::testing::shippedEntries(), shippedChains());
			actions.setStructureDeconstructedCallback([this](ecs::EntityID entity) {
				const float refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
				for (const auto& [defName, quantity] : seen.world.getComponent<ecs::StructureBlueprint>(entity)->salvage(refundPercent)) {
					drops.push_back({defName, quantity, seen.world.getComponent<ecs::Position>(entity)->value});
				}
				const auto* structure = seen.world.getComponent<ecs::Structure>(entity);
				if (structure->kind == ecs::StructureKind::Wall) {
					drawing->world().removeSegment(structure->graphId);
				} else if (structure->kind == ecs::StructureKind::Opening) {
					drawing->world().removeOpening(structure->graphId);
				}
			});

			const glm::vec2		at = seen.world.getComponent<ecs::Position>(structure)->value;
			const ecs::EntityID colonist = seen.world.createEntity();
			seen.world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{.name = "Mara"});
			seen.world.addComponent<ecs::Position>(colonist, ecs::Position{at});
			seen.world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
			seen.world.addComponent<ecs::Memory>(colonist, ecs::Memory{});
			seen.world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
			seen.world.addComponent<ecs::Task>(colonist, ecs::Task{});
			seen.world.addComponent<ecs::Action>(colonist, ecs::Action{});
			ecs::ChainTarget destination;
			destination.kind = ecs::ChainTarget::Kind::Entity;
			destination.entity = structure;
			destination.position = at;
			destination.goal = at;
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
			return actions;
		}

		// The shipped chains, wired once for every test: they outlive each test's world, whose actions read them.
		static ecs::testing::WiredChains& shippedChains() {
			static ecs::testing::WiredChains chains = ecs::testing::WiredChains::of(
				ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
			);
			return chains;
		}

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
	runConstruction(60);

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
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F);

	const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), drawing->world());
	EXPECT_TRUE(validator.validateModifyTarget(target, true, drawing->foundationBlueprint(target)).ok()) << "Modify is offered again";
	EXPECT_EQ(drawing->world().removalAt(geometry::quantize({6.0F, 3.5F})), construction::kInvalidRemoval)
		<< "nothing reads the part as being removed: items stand on it again";
	EXPECT_EQ(drawing->devCommitWalls({{5.0F, 3.3F}, {7.0F, 3.3F}}, "Wood", "Standard", target, false).committed, 1)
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
	blueprintOf(order).workDone -= 1.0F;
	blueprintOf(order).teardownBegun = true;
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
	runConstruction(30);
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
	runConstruction(30);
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
	const auto again = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
	ASSERT_TRUE(again.ok) << again.reason;
	EXPECT_NE(again.removal, removal);
	EXPECT_NE(again.entity, order);
	ASSERT_EQ(drawing->world().removals().size(), 1U);
	const construction::FloorRemoval* record = drawing->world().getRemoval(again.removal);
	EXPECT_EQ(record->wallsOrderedDown, (std::vector<construction::SegmentId>{inCut, straddling}));
	EXPECT_EQ(record->openingsOrderedDown, (std::vector<construction::OpeningId>{door}));
	runConstruction(30);
	EXPECT_TRUE(demolishing(wallEntity(inCut)));
	EXPECT_TRUE(demolishing(openingEntity(door)));

	ASSERT_EQ(drawing->cancelRemovalForPlayer(again.removal), again.entity);
	runConstruction(30);
	EXPECT_TRUE(drawing->world().removals().empty());
	for (const ecs::EntityID entity : {wallEntity(inCut), wallEntity(straddling), openingEntity(door)}) {
		EXPECT_FALSE(demolishing(entity));
		EXPECT_EQ(goalOn(entity), nullptr);
	}
	EXPECT_TRUE(demolishing(wallEntity(playerOrdered)));
	EXPECT_TRUE(drops.empty());
}

// A colonist starts a wall while the game is paused and the player cancels before time runs: nothing came off it, so
// it and every other wall stay built with no order, and he lets it go.
TEST_F(DrawingRemovalCancelTest, AWallStartedWhilePausedStaysWhenTheRemovalIsCancelled) {
	const float wallWork = blueprintOf(wallEntity(inCut)).workTotal;
	auto&		actions = teardownBy(wallEntity(inCut));
	actions.update(0.0F);
	ASSERT_FALSE(blueprintOf(wallEntity(inCut)).teardownBegun);

	EXPECT_EQ(drawing->cancelRemovalForPlayer(removal), order);
	for (int tick = 0; tick < 30; ++tick) {
		actions.update(0.1F);
	}
	runConstruction(30);
	for (const ecs::EntityID entity : {wallEntity(inCut), wallEntity(straddling), openingEntity(door)}) {
		EXPECT_FALSE(demolishing(entity));
		EXPECT_FALSE(blueprintOf(entity).teardownBegun);
		EXPECT_EQ(goalOn(entity), nullptr);
	}
	EXPECT_EQ(blueprintOf(wallEntity(inCut)).workDone, wallWork);
	EXPECT_NE(drawing->world().getSegment(inCut), nullptr);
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
	auto& actions = teardownBy(wallEntity(inCut));
	actions.update(0.1F);
	ASSERT_TRUE(blueprintOf(wallEntity(inCut)).teardownBegun);

	EXPECT_EQ(drawing->cancelRemovalForPlayer(removal), order);
	runConstruction(30);
	EXPECT_TRUE(demolishing(wallEntity(inCut)));
	EXPECT_FALSE(demolishing(wallEntity(straddling)));
	EXPECT_FALSE(demolishing(openingEntity(door)));

	for (int tick = 0; tick < 400 && drawing->world().getSegment(inCut) != nullptr; ++tick) {
		actions.update(0.1F);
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
	ecs::StructureBlueprint& doorway = blueprintOf(openingEntity(door));
	doorway.workDone = doorway.workTotal / 2.0F;
	doorway.teardownBegun = true;

	drawing->cancelRemovalForPlayer(removal);
	runConstruction(30);
	EXPECT_TRUE(demolishing(openingEntity(door)));
	ASSERT_NE(goalOn(openingEntity(door)), nullptr);
	EXPECT_EQ(goalOn(openingEntity(door))->status, ecs::GoalStatus::Available);
	EXPECT_FALSE(demolishing(wallEntity(straddling)));

	blueprintOf(openingEntity(door)).workDone = 0.0F;
	runConstruction(30);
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
	ASSERT_EQ(drawing->devCommitWalls({{5.0F, 1.0F}, {7.0F, 1.0F}}, "Wood", "Standard", target, true).committed, 1);
	const construction::SegmentId wall = drawing->world().segments().back().id;
	const auto					  outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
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
	ASSERT_EQ(drawing->devCommitWalls({{1.0F, 6.0F}, {7.0F, 6.0F}}, "Wood", "Standard", target, true).committed, 1);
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
	const world_sim::DrawingSystem::DevWallCommit outcome = drawing->devCommitWalls(kPartitionOntoSlant, "Wood", "Standard", target, false);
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
			const geometry::Vec2i64 start = world.getVertex(segment.v0)->pos;
			const geometry::Vec2i64 end = world.getVertex(segment.v1)->pos;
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
	ASSERT_EQ(drawing->devCommitWalls({{1.0F, 2.0F}, {3.0F, 2.0F}, {3.0F, 7.0F}}, "Wood", "Standard", target, false).committed, 2);
	const construction::SegmentId shortLeg = segmentBetween(drawing->world(), {1.0F, 2.0F}, {3.0F, 2.0F});
	const construction::SegmentId longLeg = segmentBetween(drawing->world(), {3.0F, 2.0F}, {3.0F, 7.0F});
	ASSERT_NE(shortLeg, construction::kInvalidSegment);
	ASSERT_NE(longLeg, construction::kInvalidSegment);
	const construction::OpeningId door = drawing->devCommitOpening(longLeg, 0.6F, "Door", "Regular", false);
	ASSERT_NE(door, construction::kInvalidOpening);
	const float doorAlong = drawing->world().getOpening(door)->t;

	const auto outcome = drawing->applyModify(target, {{0.0F, 1.0F}, {2.0F, 1.0F}, {2.0F, 3.0F}, {0.0F, 3.0F}}, true);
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
	ASSERT_EQ(drawing->devCommitWalls({{1.0F, 5.0F}, {5.0F, 5.0F}}, "Wood", "Standard", target, false).committed, 1);
	drawing->devCommitWalls({{3.0F, 5.0F}, {3.0F, 7.5F}}, "Wood", "Standard", target, false);
	ASSERT_EQ(drawing->world().segments().size(), 3U) << "the stem and the bar's two halves";
	const construction::SegmentId westHalf = segmentBetween(drawing->world(), {1.0F, 5.0F}, {3.0F, 5.0F});
	const construction::SegmentId eastHalf = segmentBetween(drawing->world(), {3.0F, 5.0F}, {5.0F, 5.0F});
	const construction::SegmentId stem = segmentBetween(drawing->world(), {3.0F, 5.0F}, {3.0F, 7.5F});
	ASSERT_NE(westHalf, construction::kInvalidSegment) << "the bar is split at the stem";
	ASSERT_NE(eastHalf, construction::kInvalidSegment);
	ASSERT_NE(stem, construction::kInvalidSegment);
	const construction::OpeningId window = drawing->devCommitOpening(eastHalf, 0.5F, "Window", "Regular", false);
	ASSERT_NE(window, construction::kInvalidOpening);

	const auto outcome = drawing->applyModify(target, {{0.0F, 4.0F}, {2.0F, 4.0F}, {2.0F, 6.0F}, {0.0F, 6.0F}}, true);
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
// need, nothing drops, and the next construction pass moves it on to building and bares its site: a pile
// lying on the floor is moved off it.
TEST_F(DrawingCutTest, ACutThatLeavesTheDeliveriesEnoughStartsTheBuildOnTheNextPass) {
	const construction::FoundationId target = blueprintFloor();
	ecs::StructureBlueprint&		 site = siteOf(target);
	site.phase = ecs::StructureBlueprint::BuildPhase::AwaitingMaterials;
	site.delivered = {{"Wood", requiredFor(48.0F)}};
	ASSERT_FALSE(site.materialsComplete());
	const ecs::EntityID pile = seen.world.createEntity();
	seen.world.addComponent<ecs::Position>(pile, ecs::Position{{2.0F, 6.0F}});
	seen.world.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{5});
	seen.world.addComponent<ecs::Appearance>(pile, ecs::Appearance{.defName = "Wood"});

	const auto outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	EXPECT_TRUE(site.materialsComplete());
	EXPECT_TRUE(drops.empty()) << "it holds no more than the smaller floor needs";
	EXPECT_EQ(site.phase, ecs::StructureBlueprint::BuildPhase::AwaitingMaterials);

	auto& constructionSystem = seen.world.getSystem<ecs::ConstructionSystem>();
	// It passes every 30 frames: two passes.
	for (int frame = 0; frame < 60; ++frame) {
		constructionSystem.update(0.016F);
	}
	EXPECT_EQ(site.phase, ecs::StructureBlueprint::BuildPhase::UnderConstruction);
	EXPECT_FALSE(seen.world.isAlive(pile)) << "the pile on the floor is moved off it";
	ASSERT_EQ(drops.size(), 1U);
	EXPECT_EQ(drops.front().quantity, 5U);
	const ecs::FootprintBounds footprint{drawing->world().get(target)->ring};
	EXPECT_FALSE(footprint.contains(drops.front().at));
}

// A cut on a floor being built keeps its goal tree, so the builders' claims on it stay good: the same
// umbrella, at the new site, with the spots of the smaller ring, all on what is left.
TEST_F(DrawingCutTest, ACutWhileBuildingKeepsTheSitesGoalsAndMovesTheirSpots) {
	const construction::FoundationId target = blueprintFloor();
	ecs::StructureBlueprint&		 site = siteOf(target);
	site.delivered = site.required;
	site.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
	auto& constructionSystem = seen.world.getSystem<ecs::ConstructionSystem>();
	// It passes every 30 frames: two passes.
	for (int frame = 0; frame < 60; ++frame) {
		constructionSystem.update(0.016F);
	}
	const ecs::EntityID siteEntity = drawing->world().get(target)->entity;
	const auto*			umbrella = ecs::GoalTaskRegistry::Get().getGoalByDestination(siteEntity);
	ASSERT_NE(umbrella, nullptr);
	ASSERT_EQ(umbrella->status, ecs::GoalStatus::Available);
	const uint64_t	  umbrellaId = umbrella->id;
	const std::size_t spotsBefore = umbrella->builderSpots.size();

	const auto outcome = drawing->applyModify(target, {{4.0F, 0.0F}, {4.0F, 4.0F}, {8.0F, 4.0F}}, true);
	ASSERT_TRUE(outcome.ok) << outcome.reason;
	const auto* followed = ecs::GoalTaskRegistry::Get().getGoalByDestination(siteEntity);
	ASSERT_NE(followed, nullptr);
	EXPECT_EQ(followed->id, umbrellaId) << "the same umbrella";
	EXPECT_LT(followed->builderSpots.size(), spotsBefore);
	EXPECT_FALSE(followed->builderSpots.empty());
	const ecs::FootprintBounds footprint{drawing->world().get(target)->ring};
	for (const glm::vec2 spot : followed->builderSpots) {
		EXPECT_TRUE(footprint.contains(spot)) << "spot (" << spot.x << ", " << spot.y << ") is off what is left";
	}
	const auto* position = seen.world.getComponent<ecs::Position>(siteEntity);
	EXPECT_EQ(followed->destinationPosition, position->value);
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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;

	site.phase = ecs::StructureBlueprint::BuildPhase::Complete;
	ASSERT_TRUE(drawing->world().setState(target, construction::FoundationState::Built));
	click({8.0F, 4.0F});
	EXPECT_EQ(lastToast(), "Removal placed: the part goes once its walls are down");
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F) << "the floor stays until the work is done";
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
	ASSERT_TRUE(drawing->previewVerdict().valid) << drawing->previewVerdict().modifyReason;
	const std::uint64_t evaluations = drawing->snapEvaluationCount();

	siteOf(target).demolishing = true;
	hoverFreeform({8.0F, 4.0F});
	EXPECT_EQ(drawing->snapEvaluationCount(), evaluations);
	EXPECT_FALSE(drawing->previewVerdict().valid);
	EXPECT_EQ(drawing->status().message, "being demolished");
	place({{8.0F, 4.0F}});
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_NEAR(drawing->world().areaSquareMeters(target), 64.0F, 1e-3F);
	EXPECT_EQ(lastToast(), "Can't modify foundation: being demolished");
}

// The strip's words: counts with their plurals, openings by type in the order of their names.
TEST(DrawingCutText, CountsTheWallsAndTheOpeningsByType) {
	construction::ConstructionWorld world;
	const auto						host =
		world.commitFoundation(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}}, "Wood");
	ASSERT_TRUE(host.ok());
	const auto wall = world.commitSegment({1000, 1000}, {9000, 1000}, "Wood", "Standard", host.id, world.version());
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
		world.commitFoundation(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {20.0F, 0.0F}, {20.0F, 20.0F}, {0.0F, 20.0F}}, "Wood");
	ASSERT_TRUE(host.ok());
	const auto built = world.commitSegment({1000, 1000}, {9000, 1000}, "Wood", "Standard", host.id, world.version());
	const auto alsoBuilt = world.commitSegment({1000, 4000}, {9000, 4000}, "Wood", "Standard", host.id, world.version());
	const auto planned = world.commitSegment({1000, 7000}, {9000, 7000}, "Wood", "Standard", host.id, world.version());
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
	drawing->activateFoundationTool();
	const glm::vec2 firstCorner{0.0F, 0.0F};
	place({firstCorner, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_EQ(drawing->status().pointCount, 4) << lastToast();
	const assets::PreviewStyle& style = assets::ConstructionRegistry::Get().rendering().preview;
	const auto					input = [&] {
		 return drawing->feedbackInput(style, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText);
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
			drawing->activateRectangleTool();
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
			return foundations.size() == 1 ? foundations.front().ring : std::vector<geometry::Vec2i64>{};
		}
		static std::vector<geometry::Vec2i64> ringOf(std::initializer_list<cedar::Vec2> corners) {
			std::vector<geometry::Vec2i64> ring;
			for (const cedar::Vec2 corner : corners) {
				ring.push_back(geometry::quantize(corner));
			}
			return ring;
		}
	};

} // namespace

// The first corner is the pointer's, and the second's sides round to 0.1 m from it.
TEST_F(DrawingRectangleTest, TwoClicksCommitTheRectangleWithItsSidesRoundedFromTheFirstCorner) {
	clickCorner({2.37F, 0.83F});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(drawing->world().foundations().empty());
	clickCorner({6.41F, 4.22F});
	EXPECT_EQ(onlyFoundationRing(), ringOf({{2.37F, 0.83F}, {6.37F, 0.83F}, {6.37F, 4.23F}, {2.37F, 4.23F}})) << lastToast();
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_TRUE(drawing->isRectangleTool()) << "the tool stays on for the next one";
}

TEST_F(DrawingRectangleTest, ADragCommitsTheRectangle) {
	drag({2.0F, 1.0F}, {6.0F, 4.0F});
	EXPECT_EQ(onlyFoundationRing(), ringOf({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}})) << lastToast();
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
	EXPECT_EQ(onlyFoundationRing(), ringOf({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}})) << lastToast();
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
	EXPECT_EQ(onlyFoundationRing(), ringOf({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}})) << lastToast();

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
	drawing->activateRectangleTool();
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
	EXPECT_EQ(onlyFoundationRing(), ringOf({{raw.x, raw.y}, {6.0F, raw.y}, {6.0F, 4.0F}, {raw.x, 4.0F}})) << lastToast();
}

TEST_F(DrawingRectangleTest, OnlyTheRectangleToolTakesAPress) {
	const glm::vec2 corner = seen.screenOf({2.0F, 1.0F});
	drawing->activateFoundationTool();
	EXPECT_FALSE(drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false));
	drawing->activateWallTool();
	EXPECT_FALSE(drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false));
	EXPECT_EQ(drawing->status().pointCount, 0);
	drawing->activateRectangleTool();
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

// A right release reaches cancel(), as Esc does (drawingPointerAction). Mid-drag it drops the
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
		  return drawing->feedbackInput(style, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText).rectangleSnap;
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
		static assets::FoundationTool& foundationToolSetting() { return world_sim::UserSettings::Get().drawing.foundationTool; }

		// What Build > Foundation does.
		void pickFoundationEntry() { drawing->pickFoundationTool(foundationToolSetting()); }
	};

} // namespace

TEST_F(DrawingFoundationPickTest, TheFoundationEntryOpensTheToolTheSettingNames) {
	pickFoundationEntry();
	EXPECT_EQ(drawing->status().foundationTool, assets::FoundationTool::Rectangle) << "the default";
	drawing->deactivate();
	foundationToolSetting() = assets::FoundationTool::Freeform;
	pickFoundationEntry();
	EXPECT_EQ(drawing->status().foundationTool, assets::FoundationTool::Freeform) << "as a preset or the file left it";
}

// The strip's card writes the setting, even for the tool already on (a preset may have named the other
// since); activating a tool directly does not.
TEST_F(DrawingFoundationPickTest, AfterPickingFreeformTheFoundationEntryOpensFreeform) {
	pickFoundationEntry();
	drawing->pickFoundationTool(assets::FoundationTool::Freeform);
	EXPECT_EQ(drawing->status().foundationTool, assets::FoundationTool::Freeform);
	foundationToolSetting() = assets::FoundationTool::Rectangle;
	drawing->pickFoundationTool(assets::FoundationTool::Freeform);
	EXPECT_EQ(foundationToolSetting(), assets::FoundationTool::Freeform) << "the card for the tool already on";
	drawing->deactivate();
	drawing->activateWallTool();
	drawing->deactivate();
	pickFoundationEntry();
	EXPECT_EQ(drawing->status().foundationTool, assets::FoundationTool::Freeform);
	drawing->activateRectangleTool();
	drawing->deactivate();
	EXPECT_EQ(foundationToolSetting(), assets::FoundationTool::Freeform) << "activating a tool leaves the setting alone";
}

// Back from Settings, a foundation tool with nothing placed becomes the one a preset named; one with a
// corner or a point keeps its shape and its tool.
TEST_F(DrawingFoundationPickTest, AToolWithNothingPlacedFollowsTheSettingAndOneWithAShapeKeepsIt) {
	drawing->pickFoundationTool(assets::FoundationTool::Rectangle);
	foundationToolSetting() = assets::FoundationTool::Freeform;
	drawing->followFoundationToolSetting();
	EXPECT_EQ(drawing->status().foundationTool, assets::FoundationTool::Freeform);

	place({{0.0F, 0.0F}, {6.0F, 0.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	foundationToolSetting() = assets::FoundationTool::Rectangle;
	drawing->followFoundationToolSetting();
	EXPECT_EQ(drawing->status().foundationTool, assets::FoundationTool::Freeform);
	EXPECT_EQ(drawing->status().pointCount, 2);

	drawing->pickFoundationTool(assets::FoundationTool::Rectangle);
	const glm::vec2 corner = seen.screenOf({2.0F, 1.0F});
	drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false);
	drawing->handleClick(corner.x, corner.y, kViewportWidth, kViewportHeight, false);
	ASSERT_EQ(drawing->status().pointCount, 1);
	foundationToolSetting() = assets::FoundationTool::Freeform;
	drawing->followFoundationToolSetting();
	EXPECT_TRUE(drawing->isRectangleTool()) << "the first corner keeps its tool";
	EXPECT_EQ(drawing->status().pointCount, 1);

	drawing->deactivate();
	drawing->activateWallTool();
	drawing->followFoundationToolSetting();
	EXPECT_TRUE(drawing->status().wall) << "only a foundation tool follows";
}

// Switching tools drops the shape in progress, as the prototype's tool buttons do; picking the
// tool already on keeps it.
TEST_F(DrawingFoundationPickTest, ThePickerSwitchesToolsAndDropsTheShapeInProgress) {
	drawing->pickFoundationTool(assets::FoundationTool::Rectangle);
	const glm::vec2 corner = seen.screenOf({2.0F, 1.0F});
	drawing->handlePress(corner.x, corner.y, kViewportWidth, kViewportHeight, false);
	drawing->handleClick(corner.x, corner.y, kViewportWidth, kViewportHeight, false);
	ASSERT_EQ(drawing->status().pointCount, 1);
	drawing->pickFoundationTool(assets::FoundationTool::Rectangle);
	EXPECT_EQ(drawing->status().pointCount, 1) << "the same tool keeps its corner";

	drawing->pickFoundationTool(assets::FoundationTool::Freeform);
	EXPECT_EQ(drawing->status().foundationTool, assets::FoundationTool::Freeform);
	EXPECT_EQ(drawing->status().pointCount, 0);
	place({{0.0F, 0.0F}, {6.0F, 0.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	drawing->pickFoundationTool(assets::FoundationTool::Freeform);
	EXPECT_EQ(drawing->status().pointCount, 2);

	drawing->pickFoundationTool(assets::FoundationTool::Rectangle);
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
		drawing->activateRectangleTool();
		clickCorner(rectangle.first);
		ASSERT_EQ(drawing->status().pointCount, 1) << lastToast();
		hover(rectangle.second);
		EXPECT_FALSE(drawing->previewVerdict().valid);
		EXPECT_FALSE(drawing->previewVerdict().closeHalo);
		EXPECT_FALSE(drawing->status().valid);
		const std::string shown = drawing->status().message;
		EXPECT_FALSE(shown.empty());
		const std::size_t toastsBefore = toasts.size();
		clickCorner(rectangle.second);
		EXPECT_EQ(drawing->world().foundations().size(), 1U);
		EXPECT_EQ(drawing->status().pointCount, 1);
		ASSERT_EQ(toasts.size(), toastsBefore + 1);
		EXPECT_EQ(toasts.back().second, shown);
	}
	drawing->activateRectangleTool();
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
	drawing->activateFoundationTool();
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
		drawing->activateFoundationTool();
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
// (10, 1) lands the second point at (10, 0) on the 0 degree step; the still pointer then snaps to
// (10, 1), a valid point on the 90 degree step, which the strip reads valid and the click places.
// Alt leaves the pointer where it is, with the same result.
TEST_F(DrawingStripVerdictTest, AFreeformPointerRestingOnAValidSnappedPointProposesItAndTheClickPlacesIt) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.angleSteps = true, .roundLengths = true, .showKeyGuide = true};
	for (const bool freeform : {false, true}) {
		SCOPED_TRACE(::testing::Message() << "Alt " << freeform);
		drawing->activateFoundationTool();
		const glm::vec2 origin{0.0F, 0.0F};
		const glm::vec2 pointer{10.0F, 1.0F};
		ASSERT_TRUE(click(origin));
		ASSERT_TRUE(click(pointer));
		ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();

		const glm::vec2 screen = seen.screenOf(pointer);
		drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform);
		expectTheStripReadsThePreview();
		ASSERT_TRUE(drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, freeform));
		EXPECT_EQ(drawing->status().pointCount, 3) << lastToast();
		EXPECT_FLOAT_EQ(drawing->status().areaSquareMeters, 5.0F);
	}
}

// The rest belongs to the point just placed, so once that point is removed the same pointer is
// judged afresh and its too-close refusal shows.
TEST_F(DrawingStripVerdictTest, AfterBackspaceTheRestNoLongerHidesATooCloseRefusal) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.roundLengths = true, .showKeyGuide = true};
	drawing->activateFoundationTool();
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
			EXPECT_TRUE(drawing->previewVerdict().modifyReason.empty()) << drawing->previewVerdict().modifyReason;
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

// The rest silences only the refusal of being on what was just placed. Angle steps turn the pointer
// at 83 degrees from (20, 0) onto 90, so the point lands at (20, 34), inside the seen disc; the still
// pointer then snaps a 4.1 m step east from it, out of the disc, and that refusal shows.
TEST_F(DrawingStripVerdictTest, AFreeformPointerRestingWhereItsSnapIsUnexploredReadsTheRefusal) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.angleSteps = true, .roundLengths = true};
	drawing->activateFoundationTool();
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
	drawing->activateFoundationTool();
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
	EXPECT_NEAR(drawing->status().areaSquareMeters, 64.0F, 1e-3F) << "the target's own area until then";
	hoverFreeform({8.0F, 6.0F});
	EXPECT_TRUE(drawing->pointerPreview().trialOutline);
}

// The rest ends for good when the pointer leaves the point: back on it, the refusal shows.
TEST_F(DrawingStripVerdictTest, APointerThatLeavesThePointJustPlacedAndComesBackReadsTheRefusal) {
	drawing->activateFoundationTool();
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
			EXPECT_TRUE(verdict.modifyReason.empty()) << verdict.modifyReason;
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
				<< verdict.trialOutlineValid << " '" << verdict.modifyReason << "' drawn " << preview.snapFeedback << preview.trialOutline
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
		drawing->activateFoundationTool();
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
		drawing->activateRectangleTool();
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
		drawing->activateFoundationTool();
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
		drawing->activateFoundationTool();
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
		drawing->activateRectangleTool();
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
	EXPECT_EQ(onlyFoundationRing(), ringOf({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}})) << lastToast();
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
	EXPECT_EQ(onlyFoundationRing(), ringOf({{2.0F, 1.0F}, {6.0F, 1.0F}, {6.0F, 4.0F}, {2.0F, 4.0F}})) << lastToast();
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
				 drawing->activateFoundationTool();
				 place({{-10.0F, -10.0F}, {-2.0F, -10.0F}, {-2.0F, -2.0F}});
			 },
		 .pointer = {-10.0F, -10.0F}},
		{.name = "Freeform on unseen ground",
		 .start =
			 [this] {
				 drawing->activateFoundationTool();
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
				 drawing->activateRectangleTool();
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
		seen.camera.setPosition({0.0F, 0.0F});
		drawing->activateWallTool();
		click({-8.0F, -8.0F});
		click({8.0F, -8.0F});
		const glm::vec2 screen = seen.screenOf({8.0F, -8.0F});
		hover({8.0F, -8.0F});
		ASSERT_TRUE(drawing->status().valid) << drawing->status().message;

		const float pixelMeters = 1.0F / (world_sim::testing::kPixelsPerMeter * zoom);
		for (int tenths = 1; tenths <= 4; ++tenths) {
			seen.camera.setPosition({0.0F, static_cast<float>(tenths) * 0.1F * pixelMeters});
			drawing->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			EXPECT_TRUE(drawing->status().valid) << tenths << " tenths: " << drawing->status().message;
			EXPECT_FALSE(drawing->snapshot().verdict.proposed) << tenths << " tenths";
		}
		drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
		EXPECT_EQ(drawing->status().pointCount, 2);
		EXPECT_TRUE(toasts.empty()) << lastToast();

		seen.camera.setPosition({0.0F, pixelMeters});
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
		seen.camera.setPosition({0.0F, static_cast<float>(nudge) * 0.2F * pixelMeters});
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
	const float		targetX = seen.camera.position().x + seen.camera.panSpeed() / seen.camera.zoom() * kFrameSeconds;
	seen.camera.move(1.0F, 0.0F, kFrameSeconds);
	int frames = 0;
	while ((targetX - seen.camera.position().x) / pixelMeters >= 0.5F) {
		seen.camera.update(kFrameSeconds);
		ASSERT_LT(++frames, 600);
	}
	ASSERT_GT(seen.camera.position().x, 1.0F) << "the pan moved the world";
	ASSERT_GT(targetX - seen.camera.position().x, 0.0F) << "the camera is still settling";

	click({8.0F, -8.0F});
	ASSERT_EQ(drawing->status().pointCount, 2) << lastToast();
	const glm::vec2 screen = seen.screenOf({8.0F, -8.0F});
	float			settled = std::numeric_limits<float>::quiet_NaN();
	for (int frame = 0; frame < 600 && seen.camera.position().x != settled; ++frame) {
		settled = seen.camera.position().x;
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
		drawing->activateFoundationTool();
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
		static void expectPoint(cedar::Vec2 actual, cedar::Vec2 expected) {
			EXPECT_FLOAT_EQ(actual.x, expected.x);
			EXPECT_FLOAT_EQ(actual.y, expected.y);
		}
		static void expectNearPoint(cedar::Vec2 actual, cedar::Vec2 expected) {
			EXPECT_NEAR(actual.x, expected.x, 1e-4F);
			EXPECT_NEAR(actual.y, expected.y, 1e-4F);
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
	drawing->activateFoundationTool();
	place({{0.0F, 0.0F}, {4.0F, 0.0F}});
	hoverFreeform({4.0F, -4.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.tool, world_sim::ToolKind::Foundation);
	EXPECT_TRUE(shot.followingPointer);
	ASSERT_EQ(shot.points.size(), 2U);
	expectPoint(shot.points[0], {0.0F, 0.0F});
	expectPoint(shot.points[1], {4.0F, 0.0F});
	ASSERT_TRUE(shot.snap.has_value());
	expectPoint(shot.snap->point, {4.0F, -4.0F});
	EXPECT_EQ(shot.snap->kind, construction::SnapKind::None) << "Alt: the raw pointer";
	EXPECT_FALSE(shot.snap->closesShape);
	EXPECT_TRUE(shot.verdict.valid);
	EXPECT_TRUE(shot.verdict.proposed);
	EXPECT_EQ(shot.status.pointCount, 2);
}

TEST_F(DrawingSnapshotTest, ARefusedPointReportsTheReasonTheStripShows) {
	drawing->activateFoundationTool();
	place({kSeenPoint});
	hoverFreeform(kUnseenPoint);
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_FALSE(shot.verdict.valid);
	EXPECT_TRUE(shot.verdict.proposed);
	EXPECT_FALSE(shot.verdict.reason.empty());
	EXPECT_EQ(shot.verdict.reason, drawing->status().message);
	EXPECT_EQ(shot.status.message, drawing->status().message);
	EXPECT_NE(shot.verdict.reason.find("unexplored"), std::string::npos) << shot.verdict.reason;
}

TEST_F(DrawingSnapshotTest, TheRectangleToolReportsItsCornerAndThePendingRectangle) {
	{
		SCOPED_TRACE("before the first press");
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		EXPECT_EQ(shot.tool, world_sim::ToolKind::FoundationRectangle);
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
		expectNearPoint(shot.points.front(), {2.0F, 1.0F}); // the pointer, through the camera
	}
	hover({6.27F, 4.18F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	ASSERT_TRUE(shot.snap.has_value());
	expectNearPoint(shot.snap->point, {6.3F, 4.2F}); // the sides rounded to 0.1 m from the first corner, not the pointer
	EXPECT_EQ(shot.snap->rectangleKind, construction::RectangleSnapKind::Rounded);
	EXPECT_TRUE(shot.snap->closesShape) << "the next release commits the rectangle";
	ASSERT_EQ(shot.rectangleCorners.size(), 4U);
	expectPoint(shot.rectangleCorners[0], {2.0F, 1.0F});
	expectPoint(shot.rectangleCorners[1], {6.3F, 1.0F});
	expectPoint(shot.rectangleCorners[2], {6.3F, 4.2F});
	expectPoint(shot.rectangleCorners[3], {2.0F, 4.2F});
	EXPECT_FALSE(shot.rectangleLabel.empty());
	const world_sim::DrawingFeedbackInput feedback =
		drawing->feedbackInput(assets::PreviewStyle{}, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText);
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
	expectPoint(shot.snap->point, {-4.0F, 6.0F});
	EXPECT_TRUE(shot.status.wall);
	EXPECT_FLOAT_EQ(shot.status.segmentLengthMeters, 6.0F);
	EXPECT_FLOAT_EQ(shot.status.totalLengthMeters, 14.0F);
}

TEST_F(DrawingSnapshotTest, APausedToolProposesNothingButKeepsItsPlacedPoints) {
	drawing->activateFoundationTool();
	place({{0.0F, 0.0F}, {4.0F, 0.0F}});
	hoverFreeform({4.0F, -4.0F});
	drawing->pause();
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.tool, world_sim::ToolKind::Foundation);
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
		EXPECT_FLOAT_EQ(shot.status.wallCost, 0.0F);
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
			host = builtFloor({{-10.0F, -30.0F}, {10.0F, -30.0F}, {10.0F, -20.0F}, {-10.0F, -20.0F}});
			construction::ConstructionWorld& built = drawing->world();
			const auto						 placed = built.commitSegment(
				geometry::quantize(cedar::Vec2{1.0F, -26.0F}), geometry::quantize(cedar::Vec2{7.0F, -26.0F}), "Wood", "Standard", host, built.version()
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
	EXPECT_NEAR(shot.openingSnap->t, 0.5F, 1e-4F);
	expectPoint(shot.openingSnap->point, {4.0F, -26.0F});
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
	EXPECT_NEAR(shot.pointer->x, 4.2F, 1e-3F);
	EXPECT_NEAR(shot.pointer->y, -25.8F, 1e-3F);
	ASSERT_TRUE(shot.openingSnap.has_value());
	EXPECT_NEAR(shot.openingSnap->point.x, 4.2F, 1e-3F);
	EXPECT_NEAR(shot.openingSnap->point.y, -26.0F, 1e-3F);
}

TEST_F(DrawingSnapshotTest, AModifyCommitReportsItsTargetModeAndTheAreaItAdds) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	drawing->activateModifyTool(target);
	place({{8.0F, 2.0F}, {12.0F, 2.0F}, {12.0F, 6.0F}});
	hover({8.0F, 6.0F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	EXPECT_EQ(shot.tool, world_sim::ToolKind::FoundationModify);
	EXPECT_EQ(shot.modifyTarget, target);
	EXPECT_FALSE(shot.modifySubtract);
	ASSERT_TRUE(shot.snap.has_value());
	EXPECT_TRUE(shot.snap->closesShape) << "the next click commits";
	EXPECT_TRUE(shot.verdict.valid) << shot.verdict.reason;
	EXPECT_TRUE(shot.status.modify);
	EXPECT_NEAR(shot.status.areaDeltaSquareMeters, 16.0F, 1e-3F);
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
	EXPECT_EQ(shot.verdict.reason, drawing->previewVerdict().modifyReason);
}

TEST_F(DrawingSnapshotTest, ABuiltCutReportsItsModeAndTheReasonItIsRefused) {
	const construction::FoundationId target = builtFloor({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
	ASSERT_TRUE(drawing->world().commitExtension(target, {{8000, 2000}, {12000, 2000}, {12000, 6000}, {8000, 6000}}).ok());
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
		drawing->activateFoundationTool();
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
	drawing->activateFoundationTool();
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
		.angleSteps = true, .alignToExistingBuildings = true, .guidesFromWorldAxes = true, .guideCrossings = true, .roundLengths = true
	};
	drawing->activateFoundationTool();
	place({{0.0F, 0.0F}, {8.0F, 0.0F}});
	hover({8.2F, -4.1F});
	const world_sim::DrawingSnapshot shot = drawing->snapshot();
	ASSERT_TRUE(shot.snap.has_value());
	expectPoint(shot.snap->point, {8.0F, -4.1F});
	EXPECT_EQ(shot.snap->kind, construction::SnapKind::GuideLine);
	ASSERT_EQ(shot.snap->guides.size(), 1U);
	EXPECT_EQ(shot.snap->guides[0].source, construction::GuideSource::WorldAxes);
	EXPECT_EQ(shot.snap->guides[0].relation, construction::GuideRelation::Perpendicular);
	expectPoint(shot.snap->guides[0].from, {8.0F, 0.0F});
	EXPECT_NEAR(shot.snap->guides[0].distanceFromNodeMeters, 4.1F, 1e-3F);
	EXPECT_EQ(shot.snap->lengthSnap, construction::LengthSnapKind::Rounded);
	EXPECT_NEAR(shot.snap->lengthMeters, 4.1F, 1e-3F);
}

// The length step reports what it set; the segment's length is whatever the point makes it.
TEST_F(DrawingSnapshotTest, TheSegmentLengthIsMeasuredWhateverTheLengthStepDid) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{
		.angleSteps = true, .alignToExistingBuildings = true, .guidesFromWorldAxes = true, .guideCrossings = true, .roundLengths = true
	};
	drawing->activateFoundationTool();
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
	drawing->activateFoundationTool();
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
		EXPECT_NEAR(shot.pointer->x, 8.2F, 1e-3F);
		EXPECT_NEAR(shot.pointer->y, -4.1F, 1e-3F);
		ASSERT_TRUE(shot.snap.has_value());
		EXPECT_NEAR(shot.snap->point.x, 8.0F, 1e-3F) << "the guide moved the point";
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
	drawing->activateFoundationTool();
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
	drawing->activateFoundationTool();
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}});
	const assets::PreviewStyle& style = assets::ConstructionRegistry::Get().rendering().preview;
	for (const float zoom : {0.25F, 3.0F, 20.0F}) {
		SCOPED_TRACE(::testing::Message() << "zoom " << zoom);
		seen.camera.setZoom(zoom);
		hover({4.0F, 4.0F});
		const world_sim::DrawingFeedbackInput input =
			drawing->feedbackInput(style, kViewportWidth, kViewportHeight, 1.0F, world_sim::measureFeedbackText);
		EXPECT_FLOAT_EQ(input.closeRadiusMeters * world_sim::testing::kPixelsPerMeter * zoom, 20.0F);
	}
}

// Round lengths rounds to the zoom's band: 0.5 m at the default zoom, 0.1 m at the closest. The state
// view reads the increment in use.
TEST_F(DrawingSnapshotTest, ALengthRoundsToTheIncrementOfTheZoomsBand) {
	world_sim::UserSettings::Get().drawing = world_sim::DrawingSettings{.roundLengths = true};
	drawing->activateFoundationTool();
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
