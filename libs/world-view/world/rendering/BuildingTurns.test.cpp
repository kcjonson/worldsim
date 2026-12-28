// A building in a view whose places each stand turned by their own (world::GroundTurn): one answer, which every drawer
// and every click gives. What each drawer hands cedar is read back from the null backend.

#include "world/rendering/Buildings.h"
#include "world/rendering/FloorViews.h"
#include "world/rendering/GroundcoverRenderer.h"
#include "world/rendering/InstancedEntityRenderer.h"
#include "world/rendering/RenderBudgets.h"
#include "world/rendering/RoomFillCache.h"
#include "world/rendering/TurnedView.test.h"
#include "world/rendering/ViewFrame.h"
#include "world/rendering/WallViews.h"

#include "BaseShader.h"
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.test.h>
#include <assets/ViewConfig.h>
#include <assets/placement/DrawBound.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/RenderFrame.h>
#include <assets/placement/WorldDepthSort.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/InstanceData.h>
#include <cedar/primitives/Primitives.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/CourtyardFloor.test.h>
#include <construction/FloorShape.h>
#include <construction/WallShape.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <test-support/RepoRoot.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <ostream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {

	using namespace assets::parts_fixtures;
	using cedar::backend::NullBackend;
	using ecs::test::kPlaceRoundingMeters;
	using worldview::test::kDegree;
	using worldview::test::kTurningPlace;
	using world::test::TestPlace;

	const world::WorldPoint kLanding = ecs::test::kLanding;
	constexpr int			kWidth = 3072;
	constexpr int			kHeight = 1728;

	constexpr TestPlace kNearPole{"FiftyOneKilometresFromTheNorthPole", 89.5413, 77.0};

	/// By the north-west corner of a chunk there, so that what stands some 500 m east or south of it is over a border.
	world::WorldPoint cornerNear(const TestPlace& place) {
		return world::test::origin(world::test::pointAt(place).chunk()) + glm::dvec2(-256.0);
	}

	/// A rectangle of floor in metres of a frame.
	world::PointRing rectangle(const world::Frame& frame, glm::dvec2 low, glm::dvec2 size) {
		return {frame.point(low), frame.point(low + glm::dvec2(size.x, 0.0)), frame.point(low + size), frame.point(low + glm::dvec2(0.0, size.y))};
	}
	/// One that is square to north where it begins, in metres from the landing.
	world::PointRing rectangle(glm::dvec2 low, glm::dvec2 size) { return rectangle(world::Frame::at(kLanding + low), glm::dvec2(0.0), size); }

	/// The buildings alone: where the view has every corner of them, with nothing drawn.
	class BuildingsTest : public ::testing::Test {
	  protected:
		void SetUp() override { camera.setBuildings(&buildings); }

		construction::FoundationId floor(glm::dvec2 low, glm::dvec2 size) {
			const construction::CommitResult made = construction::test::commitFoundation(world, rectangle(frameOf(low), glm::dvec2(0.0), size), "Wood");
			EXPECT_TRUE(made.ok());
			buildings.sync(world);
			return made.id;
		}

		/// The axes of a building begun so far from `start`.
		[[nodiscard]] world::Frame frameOf(glm::dvec2 low) const { return world::Frame::at(start + low); }

		[[nodiscard]] glm::dvec2 onScreen(world::WorldPoint place) const {
			return glm::dvec2(camera.worldToScreen(place, kWidth, kHeight, world::kBasePixelsPerMeter));
		}

		/// How far off square a rectangle's sides stand, in pixels, measured over what of each is on the screen, past what the
		/// rounding of its corners makes.
		[[nodiscard]] double offSquare(glm::dvec2 low, glm::dvec2 size) const {
			const double		   scale = static_cast<double>(world::kBasePixelsPerMeter * camera.zoom());
			const glm::dvec2	   half = glm::dvec2(kWidth, kHeight) * (0.5 / scale);
			const world::Frame	   frame = frameOf(low);
			const glm::dvec2	   middle = frame.metersExact(camera.center());
			const glm::dvec2	   from = glm::clamp(glm::dvec2(0.0), middle - half, middle + half);
			const glm::dvec2	   to = glm::clamp(size, middle - half, middle + half);
			const world::PointRing corners = rectangle(frame, from, to - from);
			const auto			   at = [&](std::size_t corner) { return onScreen(corners[corner]); };
			const double		   most =
				std::max({std::abs(at(0).y - at(1).y), std::abs(at(2).y - at(3).y), std::abs(at(0).x - at(3).x), std::abs(at(1).x - at(2).x)});
			return most - static_cast<double>(kPlaceRoundingMeters) * scale;
		}

		world::WorldPoint				start = kLanding;
		construction::ConstructionWorld world;
		worldview::Buildings			buildings;
		world::WorldCamera				camera;
	};

	struct Sized {
		glm::dvec2 low;
		glm::dvec2 size;
		int		   town = 1; ///< houses of 10 m, 70 m apart, west of it
	};

	// The owner's rule: a square building panned from edge to edge has no turn at all almost everywhere, however long the
	// town it ends and however long it is itself.
	TEST_F(BuildingsTest, ASquareBuildingStaysSquareWhateverStandsBesideIt) {
		for (const Sized& building : {Sized{{0, 100}, {10, 10}}, Sized{{0, 100}, {50, 50}}, Sized{{0, 100}, {10, 10}, 29}, Sized{{0, 100}, {10, 10}, 200},
									  Sized{{0, 100}, {500, 10}}, Sized{{0, 5}, {10, 500}}}) {
			const auto worstAt = [&](double latitude) {
				start = cornerNear({"", latitude, 23.1});
				world = construction::ConstructionWorld{};
				buildings = worldview::Buildings{};
				floor(building.low, building.size);
				for (int house = 1; house < building.town; ++house) {
					floor(building.low - glm::dvec2(70.0 * house, 0.0), {10, 10});
				}
				double worst = 0.0;
				for (const float zoom : world::kZoomLevels) {
					camera.setZoom(zoom);
					const double halfScreen = 0.5 * kWidth / static_cast<double>(world::kBasePixelsPerMeter * zoom);
					for (int step = -12; step <= 12; ++step) {
						const glm::dvec2 seen = building.size * 0.5 + glm::dvec2((halfScreen + building.size.x * 0.5) * step / 12.0, 0.0);
						camera.setCenter(frameOf(building.low).point(seen));
						worst = std::max(worst, offSquare(building.low, building.size));
					}
				}
				return worst;
			};
			for (const double latitude : {0.0, 28.7, 45.0, 60.0, 70.0, 80.0}) {
				EXPECT_LE(worstAt(latitude), 0.1) << building.size.x << " by " << building.size.y << " m, town of " << building.town << ", at " << latitude;
			}
			EXPECT_LT(worstAt(82.0), 1.0) << building.size.x << " by " << building.size.y << " m, town of " << building.town;
		}
	}

	// Near a pole, where houses do turn: a pan moves every corner as it moves the ground, with no jump as the turn comes in,
	// as the middle comes over a house, or at a border of chunks; and a neighbour built or taken down moves nothing.
	TEST_F(BuildingsTest, NothingJumps) {
		start = cornerNear(kNearPole);
		const std::array<Sized, 3> houses{Sized{{490, 90}, {10, 10}}, Sized{{530, 60}, {50, 50}}, Sized{{505, 480}, {10, 50}}};
		for (const Sized& house : houses) {
			floor(house.low, house.size);
		}
		for (const float zoom : world::kZoomLevels) {
			camera.setZoom(zoom);
			const double				  scale = static_cast<double>(world::kBasePixelsPerMeter * zoom);
			const double				  halfScreen = 0.5 * kWidth / scale;
			for (const Sized& house : houses) {
				const world::Frame		frame = frameOf(house.low);
				const world::PointRing	corners = rectangle(frame, glm::dvec2(0.0), house.size);
				std::vector<glm::dvec2> before;
				world::WorldPoint		middleBefore;
				constexpr int			kSteps = 3000;
				const double			stride = 2.4 * halfScreen / kSteps;
				for (int step = 0; step <= kSteps; ++step) {
					camera.setCenter(frame.point(glm::dvec2(-1.2 * halfScreen + stride * step, 7.0)));
					const glm::dvec2 panned = step == 0 ? glm::dvec2(0.0) : world::offsetExact(middleBefore, camera.center());
					middleBefore = camera.center();
					for (std::size_t corner = 0; corner < corners.size(); ++corner) {
						const glm::dvec2 at = onScreen(corners[corner]);
						if (step == 0) {
							before.push_back(at);
							continue;
						}
						const glm::dvec2 moved = at - before[corner] + panned * scale;
						ASSERT_LT(glm::length(moved), 0.05) << "zoom " << zoom << ", step " << step << ", house at " << house.low.x;
						before[corner] = at;
					}
				}
			}
		}

		camera.setZoom(1.0F);
		camera.setCenter(start + glm::dvec2(400.0, 100.0));
		const world::PointRing			  corners = rectangle(frameOf(houses[1].low), glm::dvec2(0.0), houses[1].size);
		const glm::dvec2				  stood = onScreen(corners[2]);
		const construction::FoundationId neighbour = floor({582, 60}, {10, 10});
		EXPECT_EQ(onScreen(corners[2]), stood);
		EXPECT_TRUE(world.removeFoundation(neighbour));
		buildings.sync(world);
		EXPECT_EQ(onScreen(corners[2]), stood);
	}

	// Floors that touch are one building, planned or built, with the walls on them; one a step away is another. What is
	// being drawn against a building stands as it does.
	TEST_F(BuildingsTest, FloorsThatTouchAreOneBuildingWithTheirWalls) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		const construction::FoundationId first = floor({0, 0}, {10, 10});
		floor({10, 2}, {5, 5});
		floor({17, 0}, {5, 5});
		ASSERT_TRUE(world.commitSegment(world::Frame::at(kLanding), {0, 0}, {10000, 0}, "Wood", "Standard", first, world.version()).ok());
		buildings.sync(world);
		EXPECT_EQ(buildings.count(), 2U);
		const world::GroundPiece* const whole = buildings.at(kLanding + glm::dvec2(3.0, 3.0));
		ASSERT_NE(whole, nullptr);
		EXPECT_LT(glm::distance(whole->size, glm::dvec2(15.0, 10.0)), static_cast<double>(kPlaceRoundingMeters));
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(14.0, 4.0)), whole);
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(5.0, -0.2)), whole) << "the outer face of its wall";
		EXPECT_NE(buildings.at(kLanding + glm::dvec2(18.0, 4.0)), whole);
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(5.0, -2.0)), nullptr);

		buildings.setPreview(rectangle({-8, 0}, {8, 10}));
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(-7.0, 9.0)), whole);
		buildings.setPreview(rectangle({-40, 0}, {8, 10}));
		ASSERT_NE(buildings.at(kLanding + glm::dvec2(-39.0, 9.0)), nullptr);
		EXPECT_LT(glm::distance(buildings.at(kLanding + glm::dvec2(-39.0, 9.0))->size, glm::dvec2(8.0, 10.0)), static_cast<double>(kPlaceRoundingMeters));
		buildings.setPreview({});
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(-39.0, 9.0)), nullptr);

		// Walls that meet at a corner and stand on no floor.
		const world::Frame		axes = world::Frame::at(kLanding);
		const world::WorldPoint corner = axes.point(glm::dvec2(60.0, 0.0));
		ASSERT_TRUE(world
						.commitSegment(
							axes, {51000, 0}, {60000, 0}, "Wood", "Standard", construction::kInvalidFoundation, world.version()
						)
						.ok());
		ASSERT_TRUE(
			world
				.commitSegment(axes, {60000, 0}, {60000, 9000}, "Wood", "Standard", construction::kInvalidFoundation, world.version())
				.ok()
		);
		buildings.sync(world);
		EXPECT_EQ(buildings.count(), 3U);
		ASSERT_NE(buildings.at(corner + glm::dvec2(-8.0, 0.0)), nullptr);
		EXPECT_EQ(buildings.at(corner + glm::dvec2(-8.0, 0.0)), buildings.at(corner + glm::dvec2(0.0, 8.0)));
		EXPECT_LT(glm::distance(buildings.at(corner + glm::dvec2(-8.0, 0.0))->size, glm::dvec2(9.0, 9.0)), static_cast<double>(kPlaceRoundingMeters));
	}

	// The open ground of a courtyard is no part of the building round it. A floor standing there is a building of its own
	// until one touches the floor round it.
	TEST_F(BuildingsTest, ACourtyardIsNotTheBuildings) {
		for (const TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place.name);
			start = construction::test::buildableAt(place);
			world = construction::ConstructionWorld{};
			buildings = worldview::Buildings{};
			const world::Frame frame = world::Frame::at(start);
			(void)construction::test::floorRoundACourtyard(world, frame);
			buildings.sync(world);
			ASSERT_EQ(buildings.count(), 1U);
			const auto at = [&](double x, double y) {
				return buildings.at(frame.point(glm::dvec2(x, y)));
			};
			const world::GroundPiece* const whole = at(2.0, 6.0);
			ASSERT_NE(whole, nullptr);
			EXPECT_EQ(at(10.0, 6.0), whole);
			EXPECT_EQ(at(6.0, 6.0), nullptr);

			const auto stand = [&](glm::dvec2 low, glm::dvec2 size) {
				ASSERT_TRUE(construction::test::commitFoundation(world, rectangle(frame, low, size), "Stone").ok());
				buildings.sync(world);
			};
			stand({5.0, 5.0}, {1.0, 1.0});
			EXPECT_EQ(buildings.count(), 2U);
			ASSERT_NE(at(5.5, 5.5), nullptr);
			EXPECT_NE(at(5.5, 5.5), at(2.0, 6.0));
			stand({6.5, 6.5}, {1.5, 1.0});
			EXPECT_EQ(buildings.count(), 2U);
			EXPECT_EQ(at(7.0, 7.0), at(2.0, 6.0));
		}
	}

	// A click on a turned building is on the place drawn there.
	TEST_F(BuildingsTest, APlaceOnABuildingRoundTrips) {
		start = cornerNear(kNearPole);
		floor({500, 90}, {30, 20});
		camera.setCenter(start + glm::dvec2(100.0, 80.0));
		EXPECT_GT(std::abs(camera.ground().at(start + glm::dvec2(512.0, 100.0))), 0.4 * kDegree);
		for (const glm::dvec2 place : {glm::dvec2(500.1, 90.1), glm::dvec2(512.0, 100.0), glm::dvec2(529.0, 109.0), glm::dvec2(470.0, 70.0)}) {
			const glm::dvec2		pixel = onScreen(start + place);
			const world::WorldPoint back = camera.screenToWorld(static_cast<float>(pixel.x), static_cast<float>(pixel.y), kWidth, kHeight, world::kBasePixelsPerMeter);
			EXPECT_LT(world::distanceMeters(back, start + place), static_cast<double>(kPlaceRoundingMeters)) << place.x;
		}
	}

	/// A thing as a drawer handed it over: where a place of it is on the screen, and how it stands turned there.
	struct Drawn {
		glm::dvec2 at{0.0};
		double	   turn = 0.0;
	};

	class DrawersTest;

	struct Drawer {
		const char* name;
		/// Draws, and answers the thing's place and what was handed over.
		std::function<std::pair<world::WorldPoint, Drawn>(DrawersTest&)> draw;
		/// How the thing should stand, when not as its place does.
		std::function<world::Footing(DrawersTest&)> footing;
		bool										upright = false; ///< it stands up whatever its ground does
	};

	void PrintTo(const Drawer& drawer, std::ostream* out) { *out << drawer.name; }

	/// Where a house stands, and the middle of the view in metres from its north-west corner.
	struct Stand {
		TestPlace  place;
		glm::dvec2 middle{0.0};
	};

	void PrintTo(const Stand& stand, std::ostream* out) { *out << stand.place.name; }

	class DrawersTest : public PartsTest, public ::testing::WithParamInterface<std::tuple<Drawer, Stand>> {
	  public:
		using PartsTest::folder;
		using PartsTest::load;
		using PartsTest::writeDef;

		void SetUp() override {
			PartsTest::SetUp();
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			auto null = std::make_unique<NullBackend>();
			backend = null.get();
			cedar::Primitives::init(std::move(null), base_shader::source());
			cedar::Primitives::setViewport(kWidth, kHeight);

			stand(kTurningPlace);
			camera.setBuildings(&buildings);
			camera.setCenter(house.point(glm::dvec2(-30.0, 20.0)));
			camera.setZoom(3.0F);
		}

		void TearDown() override {
			cedar::Primitives::shutdown();
			assets::ConstructionRegistry::Get().clear();
			PartsTest::TearDown();
		}

		void stand(const TestPlace& place) {
			house = world::Frame::at(cornerNear(place) + kHouse);
			build(kFlush);
		}

		/// The house alone, its walls' middles this far in from the foundation's edge.
		void build(double inset) {
			world = construction::ConstructionWorld{};
			buildings = worldview::Buildings{};
			const construction::CommitResult made = construction::test::commitFoundation(world, rectangle(house, glm::dvec2(0.0), glm::dvec2(kSide)), "Wood");
			ASSERT_TRUE(made.ok());
			world.setState(made.id, construction::FoundationState::Built);
			const world::PointRing corners = rectangle(house, glm::dvec2(inset), glm::dvec2(kSide - 2.0 * inset));
			const world::Frame	   frame = world::Frame::at(corners.front());
			for (std::size_t corner = 0; corner < corners.size(); ++corner) {
				const construction::SegmentCommitResult wall = world.commitSegment(
					frame, frame.millimeters(corners[corner]), frame.millimeters(corners[(corner + 1) % corners.size()]), "Wood", "Standard", made.id, world.version()
				);
				ASSERT_TRUE(wall.ok());
				world.setSegmentState(wall.id, construction::FoundationState::Built);
			}
			buildings.sync(world);
		}

		void turnBy(double degrees) {
			// From past the side that then is the nearest, as a view over the house has it square.
			camera.setCenter(worldview::test::middleTurning(house.point(glm::dvec2(degrees > 0.0 ? kSide : 0.0, 0.5 * kSide)), degrees));
		}

		[[nodiscard]] assets::RenderFrame frame() const { return {camera, kWidth, kHeight, world::kBasePixelsPerMeter}; }

		/// The first instance of the last draw, as cedar places it: turned, moved, and seen by the draw's camera.
		[[nodiscard]] Drawn lastInstance() const {
			const NullBackend::RecordedDraw& draw = backend->draws().back();
			const std::span<const uint8_t>	 bytes = backend->bufferContents(backend->geometry(draw.call.geometry)->instances);
			cedar::InstanceData				 instance;
			std::memcpy(&instance, bytes.data() + draw.call.firstInstance * sizeof(instance), sizeof(instance));
			const cedar::Vec2 axes = draw.uniforms.cameraTurn;
			world::ViewTurn	  turn;
			turn.cosine = static_cast<double>(axes.x);
			turn.sine = static_cast<double>(axes.y);
			return {
				.at = turn.toView(glm::dvec2(instance.worldPosition - draw.uniforms.cameraPosition)) * scale() + screenMiddle(),
				.turn = std::atan2(turn.sine, turn.cosine) + static_cast<double>(instance.rotation)
			};
		}

		[[nodiscard]] double scale() const { return static_cast<double>(world::kBasePixelsPerMeter * camera.zoom()); }
		static glm::dvec2	 screenMiddle() { return glm::dvec2(kWidth, kHeight) * 0.5; }

		/// The first place of two as drawn, and the turn from the one to the other.
		[[nodiscard]] static Drawn between(glm::dvec2 first, glm::dvec2 second, glm::dvec2 onGround) {
			const glm::dvec2 across = second - first;
			return {.at = first, .turn = world::turnPast(std::atan2(onGround.y, onGround.x), std::atan2(across.y, across.x))};
		}

		static constexpr glm::dvec2 kHouse{490.0, 180.0}; // over a border of chunks
		static constexpr double		kSide = 50.0;
		static constexpr double		kFlush = 0.102; // half a wall and the snap's 2 mm: its outer face on the foundation's edge
		static constexpr double		kInset = 1.0;

		world::Frame					house; // at its north-west corner
		construction::ConstructionWorld world;
		worldview::Buildings			buildings;
		world::WorldCamera				camera;
		NullBackend*					backend = nullptr;
	};

	void syncWalls(worldview::WallViews& views, const DrawersTest& test, const assets::RenderFrame& frame) {
		views.sync(
			{.world = test.world,
			 .config = assets::GameViewConfig::Get().config(),
			 .viewRevision = 1,
			 .renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
			 .frame = &frame}
		);
	}

	std::pair<world::WorldPoint, Drawn> drawWalls(DrawersTest& test) {
		worldview::WallViews	  views;
		const assets::RenderFrame frame = test.frame();
		syncWalls(views, test, frame);
		worldview::UploadBudget uploads;
		for (const assets::WallStretch& stretch : views.beginFrame({.frame = frame, .uploads = uploads})) {
			for (const assets::Upright& upright : stretch.uprights) {
				if (views.strip(upright.wallGraph, upright.strip) != nullptr) {
					views.drawStrips(upright.wallGraph, upright.strip, 1, frame.camera(), stretch.origin + upright.position);
				}
			}
		}
		const Drawn drawn = test.lastInstance();
		views.endFrame();
		return {
			construction::wallGraphShapes(
				test.world, test.world.structures().front(), assets::GameViewConfig::Get().config().walls.taperFraction
			)
				.front()
				.originPoint,
			drawn
		};
	}

	std::pair<world::WorldPoint, Drawn> drawInsetWalls(DrawersTest& test) {
		test.build(DrawersTest::kInset);
		return drawWalls(test);
	}

	void syncFloors(worldview::FloorViews& views, const DrawersTest& test, const assets::RenderFrame& frame) {
		views.sync({
			.world = test.world, .config = assets::GameViewConfig::Get().config(), .viewRevision = 1,
			.patternRevision = assets::ConstructionRegistry::Get().floorPatternRevision(), .frame = &frame
		});
	}

	std::pair<world::WorldPoint, Drawn> drawFloors(DrawersTest& test) {
		worldview::FloorViews	  views;
		const assets::RenderFrame frame = test.frame();
		syncFloors(views, test, frame);
		worldview::UploadBudget uploads;
		views.draw({.frame = frame, .uploads = uploads});
		return {construction::floorGroups(test.world, test.world.structures().front(), 0).front().originPoint, test.lastInstance()};
	}

	/// A box on the floor, as DynamicEntityRenderSystem makes its records.
	std::pair<world::WorldPoint, Drawn> drawItem(DrawersTest& test) {
		test.writeDef("Box", "<parts>" + block("box", -0.6F, -0.3F, 0.6F, 0.3F, 0.0F, 0.8F) + "</parts><placements>" + place("box") + "</placements>");
		EXPECT_NE(test.load("Box"), nullptr);
		assets::AssetRegistry&	  registry = assets::AssetRegistry::Get();
		const world::WorldPoint	  stands = test.house.point(glm::dvec2(5.0, 30.0));
		const assets::RenderFrame frame = test.frame();
		const worldview::ViewFrame	  view(frame.anchor(), test.camera.ground());
		const worldview::StandingView seen = view.at(stands);
		const std::uint32_t			  box = registry.templateId("Box", {});
		const assets::ItemLayout*	  layout = registry.stripLayout(box, seen.itemTurn(0));
		assets::EntitySprite		  record;
		record.templateId = box;
		record.position = seen.position();
		record.rotation = seen.itemRest();
		record.itemLayout = layout;
		record.layoutGeneration = registry.generation();
		std::vector<assets::Upright>	   uprights;
		std::vector<assets::DepthSortItem> items;
		for (record.strip = 0; record.strip < layout->layout.strips.size(); ++record.strip) {
			uprights.push_back(assets::uprightOf(record));
		}
		for (const assets::Upright& upright : uprights) {
			items.push_back({.anchorY = record.position.y, .upright = &upright, .position = record.position});
		}
		const std::vector<assets::EntitySprite> none;
		const assets::PlacementExecutor			executor(registry);
		const assets::DrawBound					bound = assets::DrawBound::everywhere();
		const assets::RenderContext context{.executor = executor, .viewChunks = {}, .dynamicEntities = &none, .frame = frame, .drawBound = bound};
		worldview::InstancedEntityRenderer renderer;
		worldview::WallViews			   walls;
		worldview::RenderStats			   stats;
		worldview::UploadBudget			   uploads;
		renderer.emitSorted(items, static_cast<std::uint32_t>(items.size()), context, stats, uploads, walls);
		return {stands, test.lastInstance()};
	}

	std::pair<world::WorldPoint, Drawn> drawRoom(DrawersTest& test) {
		ecs::RoomDetectionSystem::RoomRecord room;
		room.roomId = 1;
		room.frame = test.house;
		room.ring = room.frame.millimeters(rectangle(test.house, glm::dvec2(0.1), glm::dvec2(49.8)));
		worldview::RoomFillCache fills;
		fills.sync({room});
		const worldview::RoomFill& fill = *fills.find(1);
		std::vector<cedar::Vec2>   screen;
		worldview::projectFill(fill, test.camera, kWidth, kHeight, world::kBasePixelsPerMeter, screen);
		return {fill.placeOf(fill.mesh.vertices[0]), DrawersTest::between(screen[0], screen[2], glm::dvec2(fill.mesh.vertices[2] - fill.mesh.vertices[0]))};
	}

	std::pair<world::WorldPoint, Drawn> drawOutline(DrawersTest& test) {
		const world::PointRing corners = rectangle(test.house, glm::dvec2(-0.2), glm::dvec2(50.4));
		const auto			   at = [&](std::size_t corner) { return glm::dvec2(test.camera.worldToScreen(corners[corner], kWidth, kHeight, world::kBasePixelsPerMeter)); };
		return {corners[0], DrawersTest::between(at(0), at(2), {1.0, 1.0})};
	}

	/// A place of the open ground in view, beside the house.
	world::WorldPoint openGround(const DrawersTest& test) { return test.camera.center() + glm::dvec2(0.0, 12.0); }

	world::Footing standsAsTheChunk(DrawersTest& test) { return test.camera.ground().footing(openGround(test).chunk()); }

	std::pair<world::WorldPoint, Drawn> drawTufts(DrawersTest& test) {
		test.folder.write("Tuft/tuft.svg", svg(0.4F, 0.4F));
		assets::AssetRegistry&	registry = assets::AssetRegistry::Get();
		assets::AssetDefinition tuft;
		tuft.defName = "Tuft";
		tuft.assetType = assets::AssetType::Simple;
		tuft.role = assets::AssetRole::Groundcover;
		tuft.svgPaths = {"tuft.svg"};
		tuft.baseFolder = test.folder.root / "Tuft";
		tuft.worldHeight = 0.4F;
		registry.registerTestDefinition(std::move(tuft));
		assets::PlacementExecutor executor(registry);
		assets::PlacedEntity	  placed;
		const world::WorldPoint grows = openGround(test);
		placed.defName = "Tuft";
		placed.offset = assets::ChunkOffset::of(grows);
		assets::AsyncChunkPlacementResult result{};
		result.coord = grows.chunk();
		result.spatialIndex.insert(placed);
		executor.storeChunkResult(std::move(result));
		const std::vector<world::ChunkCoordinate> chunks{grows.chunk()};
		const std::vector<assets::EntitySprite>	  none;
		const assets::DrawBound					  bound = assets::DrawBound::everywhere();
		const assets::RenderFrame				  frame = test.frame();
		worldview::GroundcoverRenderer			  renderer(executor);
		worldview::RenderStats					  stats;
		renderer.render({.executor = executor, .viewChunks = chunks, .dynamicEntities = &none, .frame = frame, .drawBound = bound}, stats);
		if (test.backend->draws().empty()) {
			ADD_FAILURE() << "no tuft drew";
			return {};
		}
		return {grows, test.lastInstance()};
	}

	TEST_P(DrawersTest, StandsWhereAndAsItsGroundDoes) {
		const auto& [drawer, where] = GetParam();
		stand(where.place);
		camera.setCenter(house.point(where.middle));
		const auto [place, drawn] = drawer.draw(*this);
		const world::Footing footing = drawer.footing ? drawer.footing(*this) : camera.ground().footing(place);
		const glm::dvec2	 expected = footing.meters(place) * scale() + screenMiddle();
		EXPECT_LT(glm::distance(drawn.at, expected), static_cast<double>(kPlaceRoundingMeters) * scale());
		if (drawer.upright) {
			EXPECT_NEAR(drawn.turn, 0.0, 0.5 * kDegree);
			return;
		}
		EXPECT_EQ(std::abs(footing.turn) > 0.3 * kDegree, std::string(where.place.name) == kTurningPlace.name);
		EXPECT_NEAR(drawn.turn, footing.turn, 2e-5) << "a fiftieth of a pixel over the house";
	}

	INSTANTIATE_TEST_SUITE_P(
		Everything,
		DrawersTest,
		::testing::Combine(
			::testing::Values(
				Drawer{"Walls", drawWalls}, Drawer{"InsetWalls", drawInsetWalls}, Drawer{"Floors", drawFloors}, Drawer{"Items", drawItem},
				Drawer{"Rooms", drawRoom}, Drawer{"Outlines", drawOutline}, Drawer{"Tufts", drawTufts, standsAsTheChunk, true}
			),
			::testing::Values(
				Stand{{"OnTheEquator", 0.0, 0.0}, {-30.0, 20.0}}, Stand{world::test::kLandingPlace, {-30.0, 20.0}},
				Stand{{"At60DegreesNorth", 60.0, -100.0}, {-30.0, 20.0}}, Stand{kNearPole, {-30.0, 20.0}},
				Stand{{"FiftyOneKilometresFromTheSouthPole", -89.5413, 180.0}, {80.0, 20.0}}, Stand{kTurningPlace, {-7.0, 20.0}}
			)
		),
		[](const ::testing::TestParamInfo<std::tuple<Drawer, Stand>>& drawn) {
			return std::string(std::get<0>(drawn.param).name) + std::get<1>(drawn.param).place.name;
		}
	);

	// Walls flush with the foundation's edge or in from it, the floor, and its south face turn as one: each corner of the
	// foundation is one place on the screen whichever of them says where.
	TEST_F(DrawersTest, WallsAndTheirFloorPartNowhere) {
		for (const double inset : {kFlush, kInset}) {
			build(inset);
			for (const double degrees : {0.0, 0.1, 0.4}) {
				turnBy(degrees);
				const auto [wallPlace, walls] = drawWalls(*this);
				const auto [floorPlace, floor] = drawFloors(*this);
				for (const world::WorldPoint& corner : rectangle(house, glm::dvec2(0.0), glm::dvec2(kSide))) {
					const auto by = [&](world::WorldPoint place, const Drawn& drawn) {
						return drawn.at + world::ViewTurn(drawn.turn).toView(house.metersExact(corner) - house.metersExact(place)) * scale();
					};
					EXPECT_LT(glm::distance(by(wallPlace, walls), by(floorPlace, floor)), static_cast<double>(kPlaceRoundingMeters) * scale()) << inset << " m in, at " << degrees;
				}
			}
		}
	}

	// Between two layings a wall's place in the order moves down the screen with it.
	TEST_F(DrawersTest, ATurnedWallSortsWhereItStands) {
		worldview::WallViews views;
		for (const double degrees : {0.0, 0.45}) {
			turnBy(degrees);
			const assets::RenderFrame frame = this->frame();
			syncWalls(views, *this, frame);
			worldview::UploadBudget uploads;
			const auto				stretches = views.beginFrame({.frame = frame, .uploads = uploads});
			ASSERT_EQ(stretches.size(), 1U);
			const world::WorldPoint origin =
				construction::wallGraphShapes(world, world.structures().front(), assets::GameViewConfig::Get().config().walls.taperFraction)
					.front()
					.originPoint;
			const world::WorldPoint middle = house.point(glm::dvec2(kSide * 0.5));
			const double			key = static_cast<double>(stretches[0].origin.y + stretches[0].turnedDown) + origin.metersFromMiddle().y +
							   house.metersExact(middle).y - house.metersExact(origin).y;
			EXPECT_NEAR(key, static_cast<double>(frame.meters(camera.ground().footing(origin), middle).y), 0.005) << degrees;
			views.endFrame();
		}
		EXPECT_EQ(views.laidAgain(), 0U);
	}

	// After a jump of the view a level laid for a turn far off gives way to the reference level; one near it stays.
	TEST_F(DrawersTest, ALevelLaidFarOffIsNotDrawn) {
		// So near that the house stays in view through turns of several degrees.
		stand({"AHundredMetresFromTheNorthPole", 89.9991, 77.0});
		turnBy(0.0);
		camera.setZoom(1.0F); // the reference level is the default zoom's
		worldview::WallViews  walls;
		worldview::FloorViews floors;
		const auto			  draw = [&] {
			   const assets::RenderFrame frame = this->frame();
			   syncWalls(walls, *this, frame);
			   syncFloors(floors, *this, frame);
			   worldview::UploadBudget uploads;
			   (void)walls.beginFrame({.frame = frame, .uploads = uploads});
			   walls.endFrame();
			   floors.draw({.frame = frame, .uploads = uploads});
		};
		const auto drawnAtTheCamerasLevel = [&] {
			return std::pair{
				walls.report().graphs.front().level == walls.report().level, floors.report().groups.front().level == walls.report().level
			};
		};
		constexpr std::pair kBoth{true, true};
		const auto			drawUntil = [&](const auto& done) {
			 for (int waited = 0; waited < 5000 && !done(); ++waited) {
				 std::this_thread::sleep_for(std::chrono::milliseconds(1));
				 draw();
			 }
			 return done();
		};
		draw();
		ASSERT_NE(drawnAtTheCamerasLevel(), kBoth);
		ASSERT_TRUE(drawUntil([&] { return drawnAtTheCamerasLevel() == kBoth; }));

		const double kept = worldview::kKeptTurnRadians / kDegree;
		turnBy(kept - 0.1);
		draw();
		EXPECT_EQ(drawnAtTheCamerasLevel(), kBoth);
		// What the turn had laid again has all come before the jump.
		ASSERT_TRUE(drawUntil([&] { return walls.report().stepsBehind == 0 && walls.report().pending == 0; }));

		turnBy(3.0 * kept);
		draw();
		EXPECT_FALSE(drawnAtTheCamerasLevel().second);
		// The walls' reference is laid again off this thread: from the frame it lands in, nothing of the old laying draws.
		ASSERT_TRUE(drawUntil([&] { return walls.report().stepsBehind == 0; }));
		EXPECT_LT(std::abs(static_cast<double>(walls.drawnTurn(0))), worldview::kKeptTurnRadians);
	}

	TEST_F(DrawersTest, AFloorIsLaidAgainPastAStep) {
		worldview::FloorViews views;
		for (const auto& [degrees, laidAgain] : {std::pair{0.0, 0U}, std::pair{0.4, 0U}, std::pair{0.6, 1U}}) {
			turnBy(degrees);
			syncFloors(views, *this, frame());
			EXPECT_EQ(views.laidAgain(), laidAgain) << degrees;
		}
	}

	// A turn that would move no corner by a pixel: everything on the building draws square, on whole pixels.
	TEST_F(DrawersTest, EverythingOnABuildingIsSquareUnderAPixel) {
		turnBy(0.03);
		using Draw = std::pair<const char*, std::pair<world::WorldPoint, Drawn> (*)(DrawersTest&)>;
		for (const auto& [name, draw] : {Draw{"walls", drawWalls}, Draw{"floors", drawFloors}, Draw{"items", drawItem}}) {
			EXPECT_EQ(static_cast<float>(draw(*this).second.turn), 0.0F) << name;
		}
	}

} // namespace
