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
		// Pan east and a little north for two seconds, with the camera easing behind.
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

	class EarthSheetCameraTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope	   grid{test::earthSheet()};
		const test::TestPoints at{test::origin()};
	};

	class SmallSheetCameraTest : public ::testing::Test {
	  protected:
		WorldGrid::Scope grid{test::smallWrappingSheet()};
	};

} // namespace

TEST_F(EarthSheetCameraTest, TheScreenCentreIsTheCameraCentre) {
	WorldCamera camera;
	camera.setCenter(at(120.25, -40.5));
	EXPECT_EQ(camera.screenToWorld(640.0F, 360.0F, kViewportWidth, kViewportHeight, kPixelsPerMeter), at(120.25, -40.5));
	const cedar::Vec2 screen = camera.worldToScreen(at(120.25, -40.5), kViewportWidth, kViewportHeight, kPixelsPerMeter);
	EXPECT_FLOAT_EQ(screen.x, 640.0F);
	EXPECT_FLOAT_EQ(screen.y, 360.0F);
}

TEST_F(EarthSheetCameraTest, ScreenToWorldAndBackRoundTrip) {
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

TEST_F(EarthSheetCameraTest, TheVisibleGroundIsUnderTheScreensCorners) {
	WorldCamera camera;
	camera.setCenter(at(300.0, -75.5));
	camera.setZoom(2.0F);
	EXPECT_EQ(camera.currentChunk(), ChunkCoordinate(Sheet::Main, 0, -1));
	// 16 px a metre: 80 m by 45 m, centred on the camera.
	const VisibleGround visible = camera.visibleGround(kViewportWidth, kViewportHeight, kPixelsPerMeter);
	EXPECT_EQ(visible.corners[0], camera.screenToWorld(0.0F, 0.0F, kViewportWidth, kViewportHeight, kPixelsPerMeter));
	EXPECT_EQ(visible.corners[0], at(260.0, -98.0));
	EXPECT_EQ(visible.corners[1], at(340.0, -98.0));
	EXPECT_EQ(visible.corners[2], at(340.0, -53.0));
	EXPECT_EQ(visible.corners[3], at(260.0, -53.0));
}

// Longitude 0 runs down the middle of this view, and the last place is half way round the world from it, where the
// short way to the view's west side and to its east side go opposite ways.
TEST_F(EarthSheetCameraTest, TheVisibleGroundsBoxIsWholeWhereverItIsMeasuredFrom) {
	WorldCamera camera;
	camera.setCenter(at(0.0, 0.0));
	camera.setZoom(2.0F);
	const VisibleGround visible = camera.visibleGround(kViewportWidth, kViewportHeight, kPixelsPerMeter);
	const GroundBox		fromNearby = visible.boxFrom(at(-10.0, 5.0));
	EXPECT_EQ(fromNearby.low, glm::dvec2(-30.0, -27.5));
	EXPECT_EQ(fromNearby.size, glm::dvec2(80.0, 45.0));
	const double halfWorld = static_cast<double>(WorldGrid::active().widthNanometers()) * 0.5e-9;
	const GroundBox fromFarSide = visible.boxFrom(at(halfWorld, 0.0));
	EXPECT_EQ(fromFarSide.low, glm::dvec2(halfWorld - 40.0, -22.5));
	EXPECT_EQ(fromFarSide.size, glm::dvec2(80.0, 45.0));
}

// The corners past the map's edge stop at it, and the chunks are still asked for as far as the farther side reaches.
TEST_F(EarthSheetCameraTest, AtTheMapsEdgeTheCentredSizeReachesAsFarAsTheFartherSide) {
	WorldCamera camera;
	camera.setZoom(2.0F);
	for (const double pastTheEdge : {-1.0e8, 1.0e8}) {
		camera.setCenter(at(0.0, pastTheEdge));
		const GroundBox box = camera.visibleGround(kViewportWidth, kViewportHeight, kPixelsPerMeter).boxFrom(camera.center());
		EXPECT_NEAR(box.size.y, 22.5, 1e-6);
		EXPECT_NEAR(box.centredSize().x, 80.0, 1e-6);
		EXPECT_NEAR(box.centredSize().y, 45.0, 1e-6);
	}
}

// A view turned against north still gives the box that holds all of it.
TEST_F(EarthSheetCameraTest, ATurnedGroundsBoxHoldsEveryCorner) {
	const VisibleGround turned{.corners = {at(0.0, -30.0), at(40.0, 0.0), at(10.0, 40.0), at(-30.0, 10.0)}};
	const GroundBox		box = turned.boxFrom(at(0.0, 0.0));
	EXPECT_EQ(box.low, glm::dvec2(-30.0, -30.0));
	EXPECT_EQ(box.size, glm::dvec2(70.0, 70.0));
}

// The point under a still pointer stops changing once a pan has eased out, whichever way the pan went.
TEST_F(EarthSheetCameraTest, TheCameraComesToRestOnItsTargetAfterAPan) {
	for (const float direction : {1.0F, -1.0F}) {
		WorldCamera camera;
		camera.setCenter(at(37.125, -12.75));
		camera.move(direction, 0.5F * direction, kFrameSeconds);
		const float		 step = direction * camera.panSpeed() / camera.zoom() * kFrameSeconds;
		const WorldPoint target = at(37.125, -12.75) + glm::vec2(step, 0.5F * step);
		for (int frame = 0; frame < 60; ++frame) {
			camera.update(kFrameSeconds);
		}
		EXPECT_EQ(camera.center(), target) << "panned " << direction;
	}
}

// Rule 1: the same pan, zoom, and pointer sequence gives the same offsets wherever it runs.
TEST_F(EarthSheetCameraTest, PanZoomAndPointerAreTheSameThousandsOfKilometresAway) {
	const Session home = runSession(at(37.125, -12.75));
	const Session far = runSession(at(37.125 + 4'000'000.0, -12.75 - 2'500'000.0));
	expectSameOffsets(home, far);
	EXPECT_NE(home.centers.back(), glm::vec2(0.0F)) << "the session moved the camera";
}

TEST_F(SmallSheetCameraTest, PanZoomAndPointerAreTheSameAcrossTheWrap) {
	const WorldPoint nearZero = test::origin(ChunkCoordinate(Sheet::Main, 40, 3)) + glm::dvec2(37.125, 100.0);
	// Two metres short of the seam meridian, so the pan east carries the centre and the pointer across it.
	const WorldPoint nearSeam = test::origin(ChunkCoordinate(Sheet::Main, test::kSmallSheetColumns - 1, 3)) + glm::dvec2(510.0, 100.0);
	const Session	 home = runSession(nearZero);
	const Session	 seam = runSession(nearSeam);
	expectSameOffsets(home, seam);
	EXPECT_EQ(seam.endChunk.column(), 0) << "the centre crossed the seam meridian into column 0";
}
