#include "scenes/game/dev/CameraStateJson.h"
#include "scenes/game/dev/DevCoordinate.h"

#include <ecs/LandingPoints.test.h>
#include <ecs/PlaceRounding.test.h>
#include <world/camera/WorldCamera.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace {

	class CameraStateJsonTest : public ::testing::Test {
	  protected:
		const world_sim::DevLanding landing{ecs::test::kLanding};
	};

	constexpr float kPixelsPerMeter = 16.0F;
	constexpr int	kWindowWidth = 1280;
	constexpr int	kWindowHeight = 720;

	world::WorldCamera cameraAt(float x, float y, float zoom) {
		world::WorldCamera camera;
		camera.setCenter(ecs::test::pointFromLanding(glm::vec2(x, y)));
		camera.setZoom(zoom);
		return camera;
	}

} // namespace

// Straight north of the landing, where the view's axes are the landing's own.
TEST_F(CameraStateJsonTest, ReportsTheCenterZoomScaleWindowAndVisibleRectangle) {
	const std::string json = world_sim::cameraStateJson(cameraAt(0.0F, -40.0F, 2.0F), kPixelsPerMeter, kWindowWidth, kWindowHeight);
	ASSERT_TRUE(nlohmann::json::accept(json)) << json;
	const auto parsed = nlohmann::json::parse(json);
	EXPECT_NEAR(parsed.at("center").at("x").get<double>(), 0.0, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(parsed.at("center").at("y").get<double>(), -40.0, ecs::test::kPlaceRoundingMeters);
	const world::ChunkCoordinate chunk = ecs::test::pointFromLanding({0.0F, -40.0F}).chunk();
	EXPECT_EQ(parsed.at("center").at("point").at("chunk"), nlohmann::json::array({chunk.band, chunk.number}));
	EXPECT_NEAR(parsed.at("center").at("point").at("fromLanding").at(0).get<double>(), 0.0, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(parsed.at("center").at("point").at("fromLanding").at(1).get<double>(), -40.0, ecs::test::kPlaceRoundingMeters);
	EXPECT_DOUBLE_EQ(parsed.at("zoom").get<double>(), 2.0);
	EXPECT_DOUBLE_EQ(parsed.at("pixelsPerMeter").get<double>(), 32.0);
	EXPECT_EQ(parsed.at("window").at("width").get<int>(), 1280);
	EXPECT_EQ(parsed.at("window").at("height").get<int>(), 720);
	EXPECT_NEAR(parsed.at("visible").at("minX").get<double>(), -20.0, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(parsed.at("visible").at("maxX").get<double>(), 20.0, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(parsed.at("visible").at("minY").get<double>(), -51.25, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(parsed.at("visible").at("maxY").get<double>(), -28.75, ecs::test::kPlaceRoundingMeters);
}

// The README's two formulas, with y running down the screen as it does in the world:
// pixelX = width / 2 + (worldX - centerX) * pixelsPerMeter, pixelY = height / 2 + (worldY - centerY) * pixelsPerMeter.
TEST_F(CameraStateJsonTest, TheReadmeFormulasMatchTheCamerasOwnTransform) {
	const world::WorldCamera camera = cameraAt(0.0F, -40.0F, 2.0F);
	const auto	 parsed = nlohmann::json::parse(world_sim::cameraStateJson(camera, kPixelsPerMeter, kWindowWidth, kWindowHeight));
	const double scale = parsed.at("pixelsPerMeter").get<double>();
	const double centerX = parsed.at("center").at("x").get<double>();
	const double centerY = parsed.at("center").at("y").get<double>();
	const double width = parsed.at("window").at("width").get<double>();
	const double height = parsed.at("window").at("height").get<double>();
	const double pixelX = width / 2.0 + (3.5 - centerX) * scale;
	const double pixelY = height / 2.0 + (-45.25 - centerY) * scale;
	const auto	 screen = camera.worldToScreen(ecs::test::pointFromLanding(glm::vec2(3.5F, -45.25F)), kWindowWidth, kWindowHeight, kPixelsPerMeter);
	EXPECT_NEAR(pixelX, screen.x, ecs::test::kPlaceRoundingMeters * scale);
	EXPECT_NEAR(pixelY, screen.y, ecs::test::kPlaceRoundingMeters * scale);
	const auto world =
		ecs::test::metersFromLanding(camera.screenToWorld(static_cast<float>(pixelX), static_cast<float>(pixelY), kWindowWidth, kWindowHeight, kPixelsPerMeter));
	EXPECT_NEAR(centerX + (pixelX - width / 2.0) / scale, world.x, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(centerY + (pixelY - height / 2.0) / scale, world.y, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(world.x, 3.5, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(world.y, -45.25, ecs::test::kPlaceRoundingMeters);
}

// Far off the camera stands turned from the landing's frame, and the formulas miss; the pixel asked for is the one drawn.
TEST_F(CameraStateJsonTest, APlacesPixelIsTrueHoweverFarTheLandingIs) {
	const char* const far = world::test::testPlace().latitude < 0.0 ? "latlon:45,-150" : "latlon:-60,-150";
	world::WorldCamera camera;
	camera.setCenter(*world_sim::parseDevPoint(far, {}).point);
	camera.setZoom(2.0F);
	const world::WorldPoint place = *world_sim::parseDevPoint(std::string("3.5,-5.25@") + far, {}).point;
	const auto				answer = nlohmann::json::parse(world_sim::cameraPixelJson(camera, place, kPixelsPerMeter, kWindowWidth, kWindowHeight));
	const double			tolerance = ecs::test::kPlaceRoundingMeters * 32.0 + 0.01;
	EXPECT_NEAR(answer.at("pixel").at(0).get<double>(), 640.0 + 3.5 * 32.0, tolerance);
	EXPECT_NEAR(answer.at("pixel").at(1).get<double>(), 360.0 - 5.25 * 32.0, tolerance);
	EXPECT_TRUE(answer.at("inWindow").get<bool>());
	EXPECT_EQ(answer.at("point").at("chunk"), nlohmann::json::array({place.chunk().band, place.chunk().number}));

	const world::WorldPoint outside = *world_sim::parseDevPoint(std::string("300,0@") + far, {}).point;
	EXPECT_FALSE(nlohmann::json::parse(world_sim::cameraPixelJson(camera, outside, kPixelsPerMeter, kWindowWidth, kWindowHeight)).at("inWindow").get<bool>());
}
