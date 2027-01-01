#include "world/camera/WorldCamera.h"

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

using namespace world;

namespace {

	constexpr int	 kViewportWidth = 1280;
	constexpr int	 kViewportHeight = 720;
	constexpr float	 kPixelsPerMeter = 8.0F;
	constexpr float	 kFrameSeconds = 1.0F / 60.0F;
	constexpr double kMillimetre = 0.0011; // a place's own rounding

	constexpr CoveredEdges kBars{.top = 52.0F, .bottom = 60.0F}; // the game's, at an interface scale of 1

	double radiansOf(double degrees) {
		return degrees * std::numbers::pi / 180.0;
	}

	WorldPoint under(const WorldCamera& camera, glm::vec2 pixel) {
		return camera.screenToWorld(pixel.x, pixel.y, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	}
	cedar::Vec2 pixelOf(const WorldCamera& camera, WorldPoint point) {
		return camera.worldToScreen(point, kViewportWidth, kViewportHeight, kPixelsPerMeter);
	}
	void expectNear(cedar::Vec2 pixel, glm::vec2 expected, float pixels) {
		EXPECT_NEAR(pixel.x, expected.x, pixels);
		EXPECT_NEAR(pixel.y, expected.y, pixels);
	}

	// One building, wherever it is asked for within its box.
	class OneBuilding : public GroundPieces {
	  public:
		explicit OneBuilding(GroundPiece piece)
			: building(piece) {}

		const GroundPiece* at(WorldPoint place) const override {
			const glm::dvec2 from = building.frame.metersExact(place) - building.low;
			const bool		 inside = from.x >= -0.01 && from.y >= -0.01 && from.x <= building.size.x + 0.01 && from.y <= building.size.y + 0.01;
			return inside ? &building : nullptr;
		}

	  private:
		GroundPiece building;
	};

	class WorldCameraAt : public ::testing::TestWithParam<test::TestPlace> {
	  protected:
		WorldGrid::Scope	   grid{test::earth()};
		const test::TestPoints at{test::pointAt(GetParam())};
	};

	INSTANTIATE_TEST_SUITE_P(Places, WorldCameraAt, ::testing::ValuesIn(test::kTestPlaces), [](const auto& place) { return place.param.name; });

} // namespace

TEST_P(WorldCameraAt, TheScreenCentreIsTheCameraCentre) {
	WorldCamera camera;
	camera.setCenter(at.origin);
	EXPECT_EQ(under(camera, {640.0F, 360.0F}), at.origin);
	EXPECT_EQ(pixelOf(camera, at.origin), cedar::Vec2(640.0F, 360.0F));
	EXPECT_EQ(camera.currentChunk(), at.origin.chunk());
}

TEST_P(WorldCameraAt, NorthIsUpAndAPixelsPlaceIsDrawnThere) {
	WorldCamera camera;
	camera.setCenter(at.origin);
	camera.setZoom(2.0F);
	// 16 px a metre: the top left corner is 40 m west and 22.5 m north.
	EXPECT_LT(distanceMeters(under(camera, {0.0F, 0.0F}), at(-40.0, -22.5)), kMillimetre);
	expectNear(pixelOf(camera, at(10.0, -5.0)), {800.0F, 280.0F}, 0.05F);
	for (const glm::vec2 pixel : {glm::vec2(0.0F, 0.0F), glm::vec2(1279.0F, 13.5F), glm::vec2(1000.0F, 100.0F), glm::vec2(201.0F, 700.0F)}) {
		expectNear(pixelOf(camera, under(camera, pixel)), pixel, 0.05F);
	}
}

TEST_P(WorldCameraAt, AZoomAboutThePointerKeepsItsGround) {
	WorldCamera camera;
	camera.setCenter(at.origin);
	const glm::vec2	 pointer{1200.0F, 90.0F};
	const WorldPoint place = under(camera, pointer);
	const bool		 nearPole = std::abs(GetParam().latitude) > 89.9;
	for (const std::size_t index : {std::size_t{12}, std::size_t{3}, std::size_t{0}, kDefaultZoomIndex}) {
		const WorldPoint center = camera.center();
		const float		 zoom = camera.zoom();
		if (!camera.zoomAbout(pointer, index, kViewportWidth, kViewportHeight, kPixelsPerMeter, kBars)) {
			EXPECT_TRUE(nearPole) << index;
			EXPECT_EQ(camera.zoom(), zoom);
			EXPECT_EQ(camera.center(), center);
		}
		EXPECT_LT(distanceMeters(under(camera, pointer), place), 0.015) << camera.zoom(); // up to 3 mm each
	}
	EXPECT_FALSE(camera.zoomAbout(pointer, camera.zoomIndex(), kViewportWidth, kViewportHeight, kPixelsPerMeter, kBars)) << "the same zoom";
}

// Zooming out there would push the view off the pole, and the ground out from under the pointer.
TEST(WorldCameraTest, AZoomThatCannotKeepThePointersGroundIsLeftOut) {
	const WorldGrid::Scope grid{test::earth()};
	WorldCamera			   camera;
	camera.setCenter(test::pointAt({.name = "", .latitude = 89.9999, .longitude = 0.0}));
	camera.keepOffPoles(kViewportHeight, kPixelsPerMeter, kBars);
	const WorldPoint center = camera.center();
	const float		 zoom = camera.zoom();
	EXPECT_FALSE(camera.zoomAbout({640.0F, 300.0F}, kDefaultZoomIndex - 1, kViewportWidth, kViewportHeight, kPixelsPerMeter, kBars));
	EXPECT_EQ(camera.zoom(), zoom);
	EXPECT_EQ(camera.center(), center);
	EXPECT_TRUE(camera.zoomAbout({640.0F, 300.0F}, kDefaultZoomIndex + 1, kViewportWidth, kViewportHeight, kPixelsPerMeter, kBars)) << "closer there is room";
}

TEST_P(WorldCameraAt, TheVisibleGroundIsUnderTheScreensCorners) {
	WorldCamera camera;
	camera.setCenter(at.origin);
	camera.setZoom(2.0F);
	const VisibleGround				visible = camera.visibleGround(kViewportWidth, kViewportHeight, kPixelsPerMeter);
	const std::array<glm::dvec2, 4> corners{{{-40.0, -22.5}, {40.0, -22.5}, {40.0, 22.5}, {-40.0, 22.5}}};
	for (std::size_t i = 0; i < corners.size(); ++i) {
		EXPECT_LT(distanceMeters(visible.corners[i], at(corners[i].x, corners[i].y)), kMillimetre);
	}
	// The box is along the axes at the place it is measured from.
	const GroundBox box = visible.boxFrom(at.origin);
	EXPECT_LT(glm::length(box.low - corners[0]), 0.003);
	EXPECT_LT(glm::length(box.size - glm::dvec2(80.0, 45.0)), 0.005);
}

// The point under a still pointer stops changing once a pan has eased out, whichever way the pan went.
TEST_P(WorldCameraAt, TheCameraComesToRestWhereThePanTookIt) {
	for (const float direction : {1.0F, -1.0F}) {
		std::vector<WorldPoint> rests;
		for (const float seconds : {1.0F / 30.0F, 1.0F / 60.0F, 1.0F / 1000.0F}) {
			WorldCamera camera;
			camera.setCenter(at.origin);
			camera.move(direction, 0.5F * direction, kFrameSeconds);
			for (float spent = 0.0F; spent < 2.0F; spent += seconds) {
				camera.update(seconds);
			}
			rests.push_back(camera.center());
			camera.update(seconds);
			EXPECT_EQ(camera.center(), rests.back()) << "panned " << direction;
			// Along a circle of latitude and a meridian, which beside a pole is not quite as the flat ground has it.
			const double meters = glm::length(camera.speedFor(direction, 0.5F * direction)) * kFrameSeconds;
			EXPECT_NEAR(distanceMeters(at.origin, rests.back()), meters, 0.01 * meters);
		}
		EXPECT_EQ(rests[0], rests[1]);
		EXPECT_EQ(rests[0], rests[2]) << "as far at any frame rate";
	}
}

// A pan east keeps to its circle of latitude and comes back to where it began.
TEST(WorldCameraTest, APanEastBesideAPoleGoesRoundIt) {
	const WorldGrid::Scope grid{test::earth()};
	const WorldPoint	   start = test::pointAt({.name = "", .latitude = 89.9991, .longitude = 10.0});
	const WorldPoint	   pole = test::pointAt({.name = "", .latitude = 90.0, .longitude = 0.0});
	const double		   ring = distanceMeters(start, pole);
	WorldCamera			   camera;
	camera.setCenter(start);
	const double lap = 2.0 * std::numbers::pi * ring / camera.speedFor(1.0F, 0.0F).x;
	double		 farthest = 0.0;
	for (int step = 0; step < 400; ++step) {
		camera.move(1.0F, 0.0F, static_cast<float>(lap / 400.0));
		camera.update(1.0F);
		EXPECT_NEAR(distanceMeters(camera.center(), pole), ring, 0.2);
		farthest = std::max(farthest, distanceMeters(camera.center(), start));
	}
	EXPECT_NEAR(farthest, 2.0 * ring, 0.1);
	EXPECT_LT(distanceMeters(camera.center(), start), 0.2);
}

TEST(WorldCameraTest, AViewStopsWithThePoleAtItsEdge) {
	const WorldGrid::Scope grid{test::earth()};
	const WorldPoint	   pole = test::pointAt({.name = "", .latitude = 90.0, .longitude = 0.0});
	WorldCamera			   camera;
	camera.setCenter(test::pointAt({.name = "", .latitude = 89.9991, .longitude = 10.0}));
	for (int frame = 0; frame < 600; ++frame) {
		camera.move(0.0F, -1.0F, kFrameSeconds);
		camera.keepOffPoles(kViewportHeight, kPixelsPerMeter, kBars);
		camera.update(kFrameSeconds);
	}
	// Zoom 3 shows 30 m from top to bottom.
	EXPECT_NEAR(distanceMeters(camera.center(), pole), 11.4, 0.01);
	EXPECT_NEAR(pixelOf(camera, pole).y, 86.4F, 1.0F);
	camera.setCenter(test::origin());
	camera.keepOffPoles(kViewportHeight, kPixelsPerMeter, kBars);
	EXPECT_EQ(camera.center(), test::origin());
}

// At every zoom, window, and interface size, by either pole and from the pole itself: the pole near the edge, the rock whole
// and clear of the bars, and north up.
TEST(WorldCameraTest, TheStopFollowsTheZoomAndTheBars) {
	for (const WorldGrid& planet : {test::earth(), test::smallPlanet()}) {
		const WorldGrid::Scope grid{planet};
		for (const double latitude : {90.0, -90.0}) {
			const WorldPoint pole = test::pointAt({.name = "", .latitude = latitude, .longitude = 0.0});
			WorldCamera		 camera;
			camera.setCenter(pole);
			for (std::size_t zoom = 0; zoom < kZoomLevels.size(); ++zoom) {
				camera.setZoomIndex(zoom);
				const float rock = kPixelsPerMeter * kZoomLevels[zoom]; // a metre from its middle to its edge
				for (const int windowHeight : {600, 720, 1080, 2160}) {
					for (const float scale : {1.0F, 1.2F, 2.0F}) {
						SCOPED_TRACE(::testing::Message() << "zoom " << kZoomLevels[zoom] << " height " << windowHeight << " scale " << scale);
						const CoveredEdges bars{.top = kBars.top * scale, .bottom = kBars.bottom * scale};
						for (int frame = 0; frame < 300; ++frame) {
							camera.move(0.3F, latitude > 0.0 ? -1.0F : 1.0F, kFrameSeconds);
							camera.keepOffPoles(windowHeight, kPixelsPerMeter, bars);
							camera.update(kFrameSeconds);
						}
						const cedar::Vec2 pixel = camera.worldToScreen(pole, kViewportWidth, windowHeight, kPixelsPerMeter);
						const float		  height = static_cast<float>(windowHeight);
						const float		  fromEdge = latitude > 0.0 ? pixel.y : height - pixel.y;
						const float		  bar = latitude > 0.0 ? bars.top : bars.bottom;
						EXPECT_GT(fromEdge - rock, bar);
						EXPECT_NEAR(fromEdge, std::min(std::max(0.12F * height, bar + 1.2F * rock), 0.5F * height), 1.5F);
						EXPECT_NEAR(pixel.x, kViewportWidth / 2.0F, 1.0F);
					}
				}
			}
		}
	}
}

// Held into the stop and east, then east alone, the view turns about the pole no faster than 45 degrees a second at any zoom,
// and goes as fast as that lets it.
TEST(WorldCameraTest, APanRoundAPoleTurnsTheViewSlowly) {
	for (const WorldGrid& planet : {test::earth(), test::smallPlanet()}) {
		const WorldGrid::Scope grid{planet};
		for (const double latitude : {90.0, -90.0}) {
			const WorldPoint pole = test::pointAt({.name = "", .latitude = latitude, .longitude = 0.0});
			for (const float zoom : kZoomLevels) {
				WorldCamera camera;
				camera.setZoom(zoom);
				camera.setCenter(test::pointAt({.name = "", .latitude = latitude > 0.0 ? 89.9999 : -89.9999, .longitude = 10.0}));
				const Frame	 round = Frame::at(pole);
				double		 fastest = 0.0;
				double		 turned = 0.0;
				const auto	 pan = [&](float down) {
					  const glm::dvec2 before = round.metersExact(camera.center());
					  camera.move(1.0F, down, kFrameSeconds);
					  camera.keepOffPoles(kViewportHeight, kPixelsPerMeter, kBars);
					  camera.update(kFrameSeconds);
					  const glm::dvec2 after = round.metersExact(camera.center());
					  const double	   turn = std::abs(std::atan2(before.x * after.y - before.y * after.x, glm::dot(before, after)));
					  turned += turn;
					  fastest = std::max(fastest, turn);
				};
				for (int frame = 0; frame < 120; ++frame) {
					pan(latitude > 0.0 ? -1.0F : 1.0F);
				}
				const double ring = distanceMeters(camera.center(), pole);
				turned = 0.0;
				for (int frame = 0; frame < 60; ++frame) {
					pan(0.0F);
				}
				EXPECT_LT(fastest, radiansOf(45.0) * kFrameSeconds + 2.0 * kMillimetre / ring) << "zoom " << zoom << ", but for the rounding of places";
				EXPECT_NEAR(turned, std::min(radiansOf(45.0), 500.0 / zoom / ring), radiansOf(1.0)) << "zoom " << zoom;
			}
		}
	}
}

// Away from a pole a pan goes at its own speed, and it slows without a jump where the bound begins, east and west alike.
TEST(WorldCameraTest, ThePansBoundComesInSmoothly) {
	const WorldGrid::Scope grid{test::earth()};
	WorldCamera			   camera;
	const double		   full = static_cast<double>(500.0F / 3.0F);
	double				   before = full;
	for (double fromPole = 0.01; fromPole > 0.0; fromPole -= 0.00002) {
		camera.setCenter(test::pointAt({.name = "", .latitude = 90.0 - fromPole, .longitude = 0.0}));
		const glm::dvec2 speed = camera.speedFor(1.0F, 0.0F);
		EXPECT_EQ(camera.speedFor(-1.0F, 0.0F).x, -speed.x);
		EXPECT_NEAR(camera.speedFor(0.0F, 1.0F).y, full, 0.001) << "north and south are not held back";
		EXPECT_LE(speed.x, before);
		EXPECT_LT(before - speed.x, 2.0);
		if (fromPole > 0.002) {
			EXPECT_NEAR(speed.x, full, 0.001);
		}
		before = speed.x;
	}
	EXPECT_LT(before, 5.0);
}

// A chunk stands by its own axes, and where it says a point of it is, the point is.
TEST_P(WorldCameraAt, AChunksFootingPutsItsPlacesWhereTheyAre) {
	WorldCamera camera;
	camera.setCenter(at.origin);
	for (const ChunkCoordinate& chunk : test::chunksAround(at.origin.chunk(), 1)) {
		const Footing footing = camera.ground().footing(chunk);
		for (const glm::dvec2 away : {glm::dvec2(0.0), glm::dvec2(30.0, 12.0), glm::dvec2(-25.0, -14.0)}) {
			EXPECT_LT(glm::length(footing.meters(at(away.x, away.y)) - away), 0.03);
			EXPECT_LT(distanceMeters(footing.place(away), at(away.x, away.y)), 0.03);
		}
	}
}

// Its corners keep the shape they have in its own frame, and a click on it finds the place drawn there.
TEST_P(WorldCameraAt, ABuildingStandsAsOneRigidPiece) {
	const WorldPoint			  low = at(300.0, 200.0);
	const Frame					  own = Frame::at(low);
	const OneBuilding			  building({.frame = own, .size = {12.0, 8.0}});
	WorldCamera					  camera;
	const std::array<glm::dvec2, 4> corners{{{0.0, 0.0}, {12.0, 0.0}, {12.0, 8.0}, {0.0, 8.0}}};
	camera.setBuildings(&building);
	for (const glm::dvec2 away : {glm::dvec2(6.0, 4.0), glm::dvec2(-20.0, 10.0), glm::dvec2(18.0, -3.0)}) {
		camera.setCenter(low + away);
		for (std::size_t i = 0; i < corners.size(); ++i) {
			const WorldPoint one = own.point(corners[i]);
			const WorldPoint other = own.point(corners[(i + 1) % corners.size()]);
			const float		 drawn = glm::length(glm::vec2(pixelOf(camera, one) - pixelOf(camera, other)));
			EXPECT_NEAR(drawn, 24.0 * glm::length(corners[i] - corners[(i + 1) % corners.size()]), 0.06);
			// Nothing is built within 50 km of a pole, where a corner is drawn some way off the ground's own place.
			if (std::abs(GetParam().latitude) < 89.55) {
				EXPECT_LT(distanceMeters(under(camera, pixelOf(camera, one)), one), 0.003);
			}
		}
	}
	camera.setBuildings(nullptr);
}

// A building's own axes stand where it was begun, which near a pole is a turn away from its other end. All of it is still one
// piece there: along a side of 500 m every corner is where the first one and the side's turn have it.
TEST_P(WorldCameraAt, ALongBuildingIsStraightFromEndToEnd) {
	const Frame					  own = Frame::at(at(20.0, 10.0));
	const OneBuilding			  building({.frame = own, .size = {500.0, 8.0}});
	WorldCamera					  camera;
	camera.setBuildings(&building);
	camera.setZoom(20.0F);
	for (const double under : {0.0, 250.0, 500.0, 530.0}) {
		camera.setCenter(own.point(glm::dvec2(under, 4.0)));
		const glm::dvec2 first = camera.ground().fromMiddle(own.point(glm::dvec2(0.0)));
		const Footing	 footing = camera.ground().footing(own.point(glm::dvec2(250.0, 4.0)));
		for (const glm::dvec2 corner : {glm::dvec2(250.0, 8.0), glm::dvec2(500.0, 0.0), glm::dvec2(500.0, 8.0)}) {
			const glm::dvec2 drawn = camera.ground().fromMiddle(own.point(corner));
			EXPECT_LT(glm::length(drawn - first - footing.axes.toView(corner)), 0.002) << under;
		}
	}
	camera.setBuildings(nullptr);
}

// What is drawn for one direction of the screen is laid for the whole half degrees of its turn, stays so until it has
// turned half a degree past, and lies square again with nothing left over.
TEST(WorldCameraTest, AThingIsLaidAgainAStepAtATime) {
	const GroundTurn ground;
	double			 laid = 0.0;
	const auto		 laidAt = [&](double degrees) {
		  if (ground.redrawDue(radiansOf(degrees), laid)) {
			  laid = ground.laidFor(radiansOf(degrees));
		  }
		  return laid / radiansOf(1.0);
	};
	EXPECT_EQ(laidAt(0.0), 0.0);
	EXPECT_EQ(laidAt(0.49), 0.0);
	EXPECT_NEAR(laidAt(0.9), 0.5, 1e-9);
	EXPECT_NEAR(laidAt(0.39), 0.5, 1e-9);
	EXPECT_EQ(laidAt(0.0), 0.0) << "square again after 0.9 and 0.39";
	EXPECT_NEAR(laidAt(90.0), 90.0, 1e-9) << "a jump turns at once";
	EXPECT_NEAR(laidAt(179.9), 179.5, 1e-9);
	EXPECT_NEAR(laidAt(-179.9), -179.5, 1e-9) << "over the half turn";
	EXPECT_NEAR(turnPast(radiansOf(179.5), radiansOf(-179.9)), radiansOf(0.6), 1e-12);
}
