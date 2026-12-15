#include "world/camera/WorldCamera.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <vector>

using namespace world;

namespace {

	constexpr int	kViewportWidth = 1280;
	constexpr int	kViewportHeight = 720;
	constexpr float kPixelsPerMeter = 8.0F;
	constexpr float kFrameSeconds = 1.0F / 60.0F;

	// What one camera session hands out, measured from where it started: the centre after each step and the
	// points under a few pointer positions.
	struct Session {
		std::vector<glm::vec2> centers;
		std::vector<glm::vec2> pointers;
		ChunkCoordinate		   endChunk;
	};

	Session runSession(WorldPoint start) {
		WorldCamera camera;
		camera.setCenter(start);
		Session session;
		const auto record = [&] {
			session.centers.push_back(offset(start, camera.center()));
			for (const glm::vec2 pixel : {glm::vec2(0.0F, 0.0F), glm::vec2(640.0F, 360.0F), glm::vec2(1279.0F, 13.5F)}) {
				const WorldPoint under = camera.screenToWorld(pixel.x, pixel.y, kViewportWidth, kViewportHeight, kPixelsPerMeter);
				session.pointers.push_back(offset(start, under));
			}
		};
		// Pan east and a little south for two seconds, with the camera easing behind.
		for (int frame = 0; frame < 120; ++frame) {
			camera.move(1.0F, -0.3F, kFrameSeconds);
			camera.update(kFrameSeconds);
		}
		record();
		camera.zoomIn();
		camera.zoomIn();
		record();
		// Let the easing settle, zoomed out, then pan west.
		camera.zoomOut();
		for (int frame = 0; frame < 90; ++frame) {
			camera.move(-0.7F, 0.7F, kFrameSeconds);
			camera.update(kFrameSeconds);
		}
		record();
		session.endChunk = camera.currentChunk();
		return session;
	}

	void expectSameOffsets(const Session& here, const Session& there) {
		ASSERT_EQ(here.centers.size(), there.centers.size());
		ASSERT_EQ(here.pointers.size(), there.pointers.size());
		for (size_t index = 0; index < here.centers.size(); ++index) {
			EXPECT_EQ(here.centers[index], there.centers[index]) << "centre " << index;
		}
		for (size_t index = 0; index < here.pointers.size(); ++index) {
			EXPECT_EQ(here.pointers[index], there.pointers[index]) << "pointer " << index;
		}
	}

	class LandingLaidCameraTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope	   grid{WorldGrid::landingLaid()};
		const test::TestPoints at{test::origin()};
	};

	class SmallSheetCameraTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope grid{test::smallWrappingSheet()};
	};

} // namespace

TEST_F(LandingLaidCameraTest, TheScreenCentreIsTheCameraCentre) {
	WorldCamera camera;
	camera.setCenter(at(120.25, -40.5));
	EXPECT_EQ(camera.screenToWorld(640.0F, 360.0F, kViewportWidth, kViewportHeight, kPixelsPerMeter), at(120.25, -40.5));
	const cedar::Vec2 screen = camera.worldToScreen(at(120.25, -40.5), kViewportWidth, kViewportHeight, kPixelsPerMeter);
	EXPECT_FLOAT_EQ(screen.x, 640.0F);
	EXPECT_FLOAT_EQ(screen.y, 360.0F);
}

TEST_F(LandingLaidCameraTest, ScreenToWorldAndBackRoundTrip) {
	WorldCamera camera;
	camera.setCenter(at(10.0, 20.0));
	camera.setZoom(2.0F);
	// 16 px a metre: the top left corner is 40 m west and 22.5 m up the screen, which is y less.
	const WorldPoint topLeft = camera.screenToWorld(0.0F, 0.0F, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	EXPECT_EQ(topLeft, at(-30.0, -2.5));
	const WorldPoint  under = camera.screenToWorld(1000.0F, 100.0F, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	const cedar::Vec2 back = camera.worldToScreen(under, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	EXPECT_NEAR(back.x, 1000.0F, 1e-3F);
	EXPECT_NEAR(back.y, 100.0F, 1e-3F);
}

TEST_F(LandingLaidCameraTest, ThePlayFrameFormsAgreeWithThePointForms) {
	WorldCamera camera;
	camera.setPosition({300.0F, -75.5F});
	EXPECT_EQ(camera.center(), at(300.0, -75.5));
	EXPECT_EQ(camera.position(), (WorldPosition{300.0F, -75.5F}));
	EXPECT_EQ(camera.currentChunk(), ChunkCoordinate(0, -1));
	const WorldPoint  under = camera.screenToWorld(200.0F, 500.0F, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	const glm::vec2	  meters = offset(WorldPoint{}, under);
	const cedar::Vec2 fromPoint = camera.worldToScreen(under, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	const cedar::Vec2 fromFloats = camera.worldToScreen(meters.x, meters.y, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	EXPECT_NEAR(fromPoint.x, fromFloats.x, 1e-3F);
	EXPECT_NEAR(fromPoint.y, fromFloats.y, 1e-3F);
}

// Rule 1: the same pan, zoom, and pointer sequence gives the same offsets wherever it runs.
TEST_F(LandingLaidCameraTest, PanZoomAndPointerAreTheSameThousandsOfKilometresAway) {
	const Session home = runSession(at(37.125, -12.75));
	const Session far = runSession(at(37.125 + 4'000'000.0, -12.75 - 2'500'000.0));
	expectSameOffsets(home, far);
	EXPECT_NE(home.centers.back(), glm::vec2(0.0F)) << "the session moved the camera";
}

TEST_F(SmallSheetCameraTest, PanZoomAndPointerAreTheSameAcrossTheWrap) {
	const WorldPoint nearZero = test::origin(ChunkCoordinate(40, 3)) + glm::dvec2(37.125, 100.0);
	// Two metres short of the seam meridian, so the pan east carries the centre and the pointer across it.
	const WorldPoint nearSeam = test::origin(ChunkCoordinate(test::kSmallSheetColumns - 1, 3)) + glm::dvec2(510.0, 100.0);
	const Session	 home = runSession(nearZero);
	const Session	 seam = runSession(nearSeam);
	expectSameOffsets(home, seam);
	EXPECT_EQ(seam.endChunk.x, 0) << "the centre crossed the seam meridian into column 0";
}
