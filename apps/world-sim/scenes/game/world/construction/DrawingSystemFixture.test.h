#pragma once

// The drawing tool fixtures the drawing test files share: the tool over a seen world at the drawing zoom, and the
// wall tool drawing in a built foundation.

#include "scenes/game/world/construction/DrawingSystem.h"
#include <construction/ConstructionPoints.test.h>

#include "UserSettings.h"
#include "scenes/game/world/PlayerVisibilityFixture.test.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace world_sim::testing {

	// Each of `meters` (east and north of the landing) as a point, for the dev and test hooks that take points.
	inline std::vector<world::WorldPoint> fromLandingPoints(const std::vector<cedar::Vec2>& meters) {
		std::vector<world::WorldPoint> points;
		points.reserve(meters.size());
		for (const cedar::Vec2 point : meters) {
			points.push_back(fromLandingPoint(point));
		}
		return points;
	}

	// The frame at the landing, where the drawing cases' shapes are.
	inline world::Frame landingFrame() {
		return world::Frame::at(world::WorldPoint{});
	}

	// A place the drawing snapshot holds (metres in its frame), as metres east and north of the landing.
	inline glm::vec2 landingMeters(const world_sim::DrawingSnapshot& shot, cedar::Vec2 frameMeters) {
		return world::offset(world::WorldPoint{}, shot.frame.point(frameMeters));
	}

	inline std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	// The zoom these cases draw at, 48 px per metre (kPixelsPerMeter 8 times 6): the closest band's, where Round
	// lengths rounds to 0.1 m. The catch distances are their screen pixels there.
	constexpr float kDrawingZoom = 6.0F;

	// The drawing settings these cases are written against, set explicitly so they don't follow
	// the player's defaults: angle steps, align to existing buildings, world-axis guides, and
	// crossings on, lengths unrounded.
	inline world_sim::DrawingSettings testedSettings() {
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
			restartDrawing();
		}
		// The tool reads the drawing settings when it is made, so a test that changes them starts a new one.
		void restartDrawing() {
			toasts.clear();
			drawing = std::make_unique<world_sim::DrawingSystem>(world_sim::DrawingSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.navigation = nullptr,
				.callbacks = {.onToast = [this](const std::string& title, const std::string& message) {
					toasts.emplace_back(title, message);
				}}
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
			const auto						 foundation =
				built.commitFoundation(construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{30.0F, -10.0F}, {60.0F, -10.0F}, {60.0F, 10.0F}, {30.0F, 10.0F}}), "Wood");
			ASSERT_TRUE(foundation.ok());
			built.setState(foundation.id, construction::FoundationState::Built);
			const auto wall = built.commitSegment(
				construction::test::at(geometry::quantize(cedar::Vec2{32.0F, 0.0F})),
				construction::test::at(geometry::quantize(cedar::Vec2{58.0F, 0.0F})),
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

		world_sim::testing::SeenWorld					 seen;
		world_sim::DrawingSettings						 playerSettings;
		std::vector<std::pair<std::string, std::string>> toasts;
		std::unique_ptr<world_sim::DrawingSystem>		 drawing;
	};

	// The wall tool drawing a room inside a built foundation on seen ground, through mouse input
	// with the ordinary snaps on.
	class DrawingWallChainTest : public DrawingVisibilityTest {
	  protected:
		static constexpr glm::vec2 kRoom[] = {{-8.0F, -8.0F}, {8.0F, -8.0F}, {8.0F, 8.0F}, {-8.0F, 8.0F}};

		static construction::FoundationId hostFoundation(world_sim::DrawingSystem& tool) {
			const auto foundation = tool.world().commitFoundation(
				construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{-20.0F, -15.0F}, {20.0F, -15.0F}, {20.0F, 15.0F}, {-20.0F, 15.0F}}), "Wood"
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
			std::vector<geometry::Vec2i64>								 vertices;
			std::vector<std::pair<geometry::Vec2i64, geometry::Vec2i64>> segments;
			bool														 operator==(const Topology&) const = default;
		};
		static Topology topologyOf(const construction::ConstructionWorld& built) {
			Topology topology;
			for (const construction::Vertex& vertex : built.vertices()) {
				topology.vertices.push_back(construction::test::millimeters(vertex.point));
			}
			for (const construction::WallSegment& segment : built.segments()) {
				const geometry::Vec2i64 a = construction::test::millimeters(built.getVertex(segment.v0)->point);
				const geometry::Vec2i64 b = construction::test::millimeters(built.getVertex(segment.v1)->point);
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

} // namespace world_sim::testing
