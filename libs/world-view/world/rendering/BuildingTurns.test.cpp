// A building in a view whose places each stand turned by their own (world::GroundTurn): one answer, which every drawer
// and every click gives. What each drawer hands cedar is read back from the null backend.

#include "world/rendering/Buildings.h"
#include "world/rendering/ChunkRenderer.h"
#include "world/rendering/FloorViews.h"
#include "world/rendering/GroundcoverRenderer.h"
#include "world/rendering/InstancedEntityRenderer.h"
#include "world/rendering/RenderBudgets.h"
#include "world/rendering/RoomFillCache.h"
#include "world/rendering/ViewFrame.h"
#include "world/rendering/VisibilityCoverRenderer.h"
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
#include <construction/FloorShape.h>
#include <construction/WallShape.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>
#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>
#include <test-support/RepoRoot.h>
#include <vision/SightPoints.h>
#include <world/camera/WorldCamera.h>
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
#include <utility>
#include <vector>

namespace {

	using namespace assets::parts_fixtures;
	using cedar::backend::NullBackend;
	using geometry::Vec2i64;

	const world::WorldPoint kLanding = world::test::earthOrigin();
	constexpr double		kDegree = std::numbers::pi / 180.0;
	constexpr double		kEarthRadius = 6'371'000.0;
	constexpr int			kWidth = 3072;
	constexpr int			kHeight = 1728;

	/// A rectangle of floor in metres from the landing.
	world::PointRing rectangle(glm::dvec2 low, glm::dvec2 size) {
		return {kLanding + low, kLanding + (low + glm::dvec2(size.x, 0.0)), kLanding + (low + size), kLanding + (low + glm::dvec2(0.0, size.y))};
	}

	/// Every place turned as on Earth at a latitude, by how far east of the middle of the view it is.
	void onEarthAt(double latitude, world::WorldCamera& camera) {
		camera.setOwnTurns([&camera, perMeter = -std::tan(latitude * kDegree) / kEarthRadius](world::WorldPoint place) {
			return world::offsetExact(camera.center(), place).x * perMeter;
		});
	}

	constexpr double kNearPole = 90.0 - 51'000.0 / (kEarthRadius * kDegree); // 51 km from it

	/// The buildings alone: where the view has every corner of them, with nothing drawn.
	class BuildingsTest : public ::testing::Test {
	  protected:
		void SetUp() override { camera.setBuildings(&buildings); }

		construction::FoundationId floor(glm::dvec2 low, glm::dvec2 size) {
			const construction::CommitResult made = world.commitFoundation(rectangle(low, size), "Wood");
			EXPECT_TRUE(made.ok());
			buildings.sync(world);
			return made.id;
		}

		[[nodiscard]] glm::dvec2 onScreen(world::WorldPoint place) const {
			return glm::dvec2(camera.worldToScreen(place, kWidth, kHeight, world::kBasePixelsPerMeter));
		}

		/// How far off square a rectangle's sides stand, in pixels, measured over what of each is on the screen.
		[[nodiscard]] double offSquare(glm::dvec2 low, glm::dvec2 size) const {
			const glm::dvec2	   half = glm::dvec2(kWidth, kHeight) * (0.5 / static_cast<double>(world::kBasePixelsPerMeter * camera.zoom()));
			const glm::dvec2	   middle = world::offsetExact(kLanding, camera.center());
			const glm::dvec2	   from = glm::clamp(low, middle - half, middle + half);
			const glm::dvec2	   to = glm::clamp(low + size, middle - half, middle + half);
			const world::PointRing corners = rectangle(from, to - from);
			const auto			   at = [&](std::size_t corner) { return onScreen(corners[corner]); };
			return std::max({std::abs(at(0).y - at(1).y), std::abs(at(2).y - at(3).y), std::abs(at(0).x - at(3).x), std::abs(at(1).x - at(2).x)});
		}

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
			world = construction::ConstructionWorld{};
			buildings = worldview::Buildings{};
			floor(building.low, building.size);
			for (int house = 1; house < building.town; ++house) {
				floor(building.low - glm::dvec2(70.0 * house, 0.0), {10, 10});
			}
			const auto worstAt = [&](double latitude, double inTurn) {
				onEarthAt(latitude, camera);
				double worst = 0.0;
				for (const float zoom : world::kZoomLevels) {
					camera.setZoom(zoom);
					const double halfScreen = 0.5 * kWidth / static_cast<double>(world::kBasePixelsPerMeter * zoom);
					for (int step = -12; step <= 12; ++step) {
						const glm::dvec2 seen = building.low + building.size * 0.5 + glm::dvec2((halfScreen + building.size.x * 0.5) * step / 12.0, 0.0);
						camera.setCenter(kLanding + seen);
						worst = std::max(worst, offSquare(building.low, building.size));
						if (worst > inTurn) {
							return worst;
						}
					}
				}
				return worst;
			};
			for (const double latitude : {0.0, 28.7, 45.0, 60.0, 70.0, 80.0}) {
				EXPECT_LE(worstAt(latitude, 1e9), 0.1) << building.size.x << " by " << building.size.y << " m, town of " << building.town << ", at " << latitude;
			}
			double first = 80.0;
			while (first < 89.99 && worstAt(first, 1.0) < 1.0) {
				first += 0.05;
			}
			EXPECT_GT(first, 82.0);
		}
	}

	// Near a pole, where houses do turn: a pan moves every corner as it moves the ground, with no jump as the turn comes in,
	// as the middle comes over a house, or at a border of chunks; and a neighbour built or taken down moves nothing.
	TEST_F(BuildingsTest, NothingJumps) {
		onEarthAt(kNearPole, camera);
		const std::array<Sized, 3> houses{Sized{{490, 90}, {10, 10}}, Sized{{530, 60}, {50, 50}}, Sized{{505, 480}, {10, 50}}};
		for (const Sized& house : houses) {
			floor(house.low, house.size);
		}
		for (const float zoom : world::kZoomLevels) {
			camera.setZoom(zoom);
			const double				  scale = static_cast<double>(world::kBasePixelsPerMeter * zoom);
			const double				  halfScreen = 0.5 * kWidth / scale;
			for (const Sized& house : houses) {
				const world::PointRing corners = rectangle(house.low, house.size);
				std::vector<glm::dvec2> before;
				constexpr int			kSteps = 3000;
				const double			stride = 2.4 * halfScreen / kSteps;
				for (int step = 0; step <= kSteps; ++step) {
					camera.setCenter(kLanding + (house.low + glm::dvec2(-1.2 * halfScreen + stride * step, 7.0)));
					for (std::size_t corner = 0; corner < corners.size(); ++corner) {
						const glm::dvec2 at = onScreen(corners[corner]);
						if (step == 0) {
							before.push_back(at);
							continue;
						}
						const glm::dvec2 moved = at - before[corner] + glm::dvec2(stride * scale, 0.0);
						ASSERT_LT(glm::length(moved), 0.05) << "zoom " << zoom << ", step " << step << ", house at " << house.low.x;
						before[corner] = at;
					}
				}
			}
		}

		camera.setZoom(1.0F);
		camera.setCenter(kLanding + glm::dvec2(400.0, 100.0));
		const world::PointRing			  corners = rectangle(houses[1].low, houses[1].size);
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
		const construction::FoundationId first = floor({0, 0}, {10, 10});
		floor({10, 2}, {5, 5});
		floor({17, 0}, {5, 5});
		ASSERT_TRUE(world.commitSegment(kLanding, kLanding + glm::dvec2(10.0, 0.0), "Wood", "Standard", first, world.version()).ok());
		buildings.sync(world);
		EXPECT_EQ(buildings.count(), 2U);
		const world::GroundPiece* const whole = buildings.at(kLanding + glm::dvec2(3.0, 3.0));
		ASSERT_NE(whole, nullptr);
		EXPECT_EQ(whole->size, glm::dvec2(15.0, 10.0));
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(14.0, 4.0)), whole);
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(5.0, -0.2)), whole) << "the outer face of its wall";
		EXPECT_NE(buildings.at(kLanding + glm::dvec2(18.0, 4.0)), whole);
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(5.0, -2.0)), nullptr);

		buildings.setPreview(rectangle({-8, 0}, {8, 10}));
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(-7.0, 9.0)), whole);
		buildings.setPreview(rectangle({-40, 0}, {8, 10}));
		ASSERT_NE(buildings.at(kLanding + glm::dvec2(-39.0, 9.0)), nullptr);
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(-39.0, 9.0))->size, glm::dvec2(8.0, 10.0));
		buildings.setPreview({});
		EXPECT_EQ(buildings.at(kLanding + glm::dvec2(-39.0, 9.0)), nullptr);

		// Walls that meet at a corner and stand on no floor.
		const world::WorldPoint corner = kLanding + glm::dvec2(60.0, 0.0);
		ASSERT_TRUE(world
						.commitSegment(
							corner + glm::dvec2(-9.0, 0.0), corner, "Wood", "Standard", construction::kInvalidFoundation, world.version()
						)
						.ok());
		ASSERT_TRUE(
			world
				.commitSegment(corner, corner + glm::dvec2(0.0, 9.0), "Wood", "Standard", construction::kInvalidFoundation, world.version())
				.ok()
		);
		buildings.sync(world);
		EXPECT_EQ(buildings.count(), 3U);
		ASSERT_NE(buildings.at(corner + glm::dvec2(-8.0, 0.0)), nullptr);
		EXPECT_EQ(buildings.at(corner + glm::dvec2(-8.0, 0.0)), buildings.at(corner + glm::dvec2(0.0, 8.0)));
		EXPECT_EQ(buildings.at(corner + glm::dvec2(-8.0, 0.0))->size, glm::dvec2(9.0, 9.0));
	}

	// A click on a turned building is on the place drawn there.
	TEST_F(BuildingsTest, APlaceOnABuildingRoundTrips) {
		onEarthAt(kNearPole, camera);
		floor({500, 90}, {30, 20});
		camera.setCenter(kLanding + glm::dvec2(100.0, 80.0));
		EXPECT_GT(std::abs(camera.ground().at(kLanding + glm::dvec2(512.0, 100.0))), 0.4 * kDegree);
		for (const glm::dvec2 place : {glm::dvec2(500.1, 90.1), glm::dvec2(512.0, 100.0), glm::dvec2(529.0, 109.0), glm::dvec2(470.0, 70.0)}) {
			const glm::dvec2		pixel = onScreen(kLanding + place);
			const world::WorldPoint back = camera.screenToWorld(static_cast<float>(pixel.x), static_cast<float>(pixel.y), kWidth, kHeight, world::kBasePixelsPerMeter);
			EXPECT_LT(world::distanceMeters(back, kLanding + place), 1e-3) << place.x;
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
		/// Degrees every place is turned by.
		double degrees;
		/// Draws, and answers the thing's place and what was handed over.
		std::function<std::pair<world::WorldPoint, Drawn>(DrawersTest&)> draw;
		/// How the thing should stand, when not as its place does.
		std::function<world::Footing(DrawersTest&)> footing;
		bool										upright = false; ///< it stands up whatever its ground does
	};

	void PrintTo(const Drawer& drawer, std::ostream* out) { *out << drawer.name; }

	class DrawersTest : public PartsTest, public ::testing::WithParamInterface<Drawer> {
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

			build(kFlush);
			camera.setBuildings(&buildings);
			camera.setCenter(kLanding + (kHouse + glm::dvec2(-30.0, 20.0)));
			camera.setZoom(3.0F);
		}

		void TearDown() override {
			cedar::Primitives::shutdown();
			assets::ConstructionRegistry::Get().clear();
			PartsTest::TearDown();
		}

		/// The house alone, its walls' middles this far in from the foundation's edge.
		void build(double inset) {
			world = construction::ConstructionWorld{};
			const construction::CommitResult made = world.commitFoundation(rectangle(kHouse, glm::dvec2(kSide)), "Wood");
			ASSERT_TRUE(made.ok());
			world.setState(made.id, construction::FoundationState::Built);
			const world::PointRing corners = rectangle(kHouse + inset, glm::dvec2(kSide - 2.0 * inset));
			for (std::size_t corner = 0; corner < corners.size(); ++corner) {
				const construction::SegmentCommitResult wall = world.commitSegment(
					corners[corner], corners[(corner + 1) % corners.size()], "Wood", "Standard", made.id, world.version()
				);
				ASSERT_TRUE(wall.ok());
				world.setSegmentState(wall.id, construction::FoundationState::Built);
			}
			buildings.sync(world);
		}

		void turnBy(double degrees) {
			camera.setOwnTurns([degrees](world::WorldPoint) { return degrees * kDegree; });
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
		const world::WorldPoint	  stands = kLanding + (DrawersTest::kHouse + glm::dvec2(5.0, 30.0));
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
		const world::PointRing inside = rectangle(DrawersTest::kHouse + 0.1, glm::dvec2(49.8));
		room.frame = world::Frame::at(inside.front());
		room.ring = room.frame.millimeters(inside);
		worldview::RoomFillCache fills;
		fills.sync({room});
		const worldview::RoomFill& fill = *fills.find(1);
		std::vector<cedar::Vec2>   screen;
		worldview::projectFill(fill, test.camera, kWidth, kHeight, world::kBasePixelsPerMeter, screen);
		return {fill.origin + fill.mesh.vertices[0], DrawersTest::between(screen[0], screen[2], glm::dvec2(fill.mesh.vertices[2] - fill.mesh.vertices[0]))};
	}

	std::pair<world::WorldPoint, Drawn> drawOutline(DrawersTest& test) {
		const world::PointRing corners = rectangle(DrawersTest::kHouse - 0.2, glm::dvec2(50.4));
		const auto			   at = [&](std::size_t corner) { return glm::dvec2(test.camera.worldToScreen(corners[corner], kWidth, kHeight, world::kBasePixelsPerMeter)); };
		return {corners[0], DrawersTest::between(at(0), at(2), {1.0, 1.0})};
	}

	std::pair<world::WorldPoint, Drawn> drawCover(DrawersTest& test) {
		ecs::World entities;
		entities.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		entities.registerSystem<ecs::VisionSystem>().setUpdateInterval(1);
		entities.registerSystem<ecs::NavigationSystem>();
		auto&					visibility = entities.registerSystem<ecs::PlayerVisibilitySystem>();
		const world::WorldPoint stands = kLanding + (DrawersTest::kHouse + glm::dvec2(3.0, 20.0));
		visibility.revealLanding(stands, 150.0F);
		const ecs::EntityID colonist = entities.createEntity();
		ecs::setPosition(entities, colonist, stands);
		entities.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Test"});
		ecs::joinColony(entities, colonist);
		entities.addComponent<ecs::Memory>(colonist, ecs::Memory{}).owner = colonist;
		for (int frames = 0; frames < 5; ++frames) {
			entities.update(0.016F);
		}
		worldview::VisibilityCoverRenderer cover;
		cedar::Primitives::beginFrame();
		cover.render(entities, test.camera, kWidth, kHeight, world::kBasePixelsPerMeter, 1.0F / 60.0F);
		cedar::Primitives::endFrame();
		const auto&				colony = cover.colonists();
		if (colony.empty()) {
			ADD_FAILURE() << "nobody in sight";
			return {};
		}
		const std::vector<Vec2i64>& bright = *colony.front().bright;
		const auto&					screen = colony.front().brightOnScreen;
		const std::size_t			across = bright.size() / 2;
		return {vision::pointOf(bright[0]), DrawersTest::between(screen[0], screen[across], glm::dvec2((bright[across] - bright[0]).x, (bright[across] - bright[0]).y))};
	}

	world::Footing standsAtTheColonist(DrawersTest& test) { return test.camera.ground().footing(kLanding + (DrawersTest::kHouse + glm::dvec2(3.0, 20.0))); }

	/// An edge of the seen record, last drawn from 2 km west and now from here, by its ends' nearest drawn corners.
	std::pair<world::WorldPoint, Drawn> drawSeenEdge(DrawersTest& test) {
		ecs::World entities;
		entities.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		entities.registerSystem<ecs::VisionSystem>();
		entities.registerSystem<ecs::NavigationSystem>();
		auto& visibility = entities.registerSystem<ecs::PlayerVisibilitySystem>();
		visibility.revealLanding(kLanding + (DrawersTest::kHouse + glm::dvec2(-160.0, 20.0)), 150.0F);
		worldview::VisibilityCoverRenderer cover;
		const world::WorldPoint			   here = test.camera.center();
		for (const double west : {2000.0, 0.0}) {
			test.camera.setCenter(here + glm::dvec2(-west, 0.0));
			test.backend->clearRecord();
			cedar::Primitives::beginFrame();
			cover.render(entities, test.camera, kWidth, kHeight, world::kBasePixelsPerMeter, 1.0F / 60.0F);
			cedar::Primitives::endFrame();
		}
		std::vector<std::pair<Vec2i64, Vec2i64>> edges;
		const Vec2i64							 middle = vision::millimetersOf(here);
		visibility.seenArea().appendEdges(middle, middle + Vec2i64{30'000, 5'000}, edges);
		if (edges.empty()) {
			ADD_FAILURE() << "no edge in view";
			return {};
		}
		std::vector<glm::dvec2> corners; // the record's, as its draws have them on the screen
		for (const NullBackend::RecordedDraw& draw : test.backend->draws()) {
			if (draw.call.writes != cedar::backend::ChannelWrites::None || draw.uniforms.instanced != 1) {
				continue;
			}
			const cedar::backend::GeometryDesc& geometry = *test.backend->geometry(draw.call.geometry);
			const std::span<const uint8_t>		vertices = test.backend->bufferContents(geometry.vertices);
			const world::ViewTurn				turn = world::ViewTurn(
				  std::atan2(static_cast<double>(draw.uniforms.cameraTurn.y), static_cast<double>(draw.uniforms.cameraTurn.x))
			  );
			constexpr std::size_t kVertexBytes = sizeof(cedar::Vec2) + sizeof(cedar::Color);
			for (std::size_t at = 0; at + kVertexBytes <= vertices.size(); at += kVertexBytes) {
				cedar::Vec2 vertex;
				std::memcpy(&vertex, vertices.data() + at, sizeof(vertex));
				corners.push_back(
					turn.toView(glm::dvec2(vertex - draw.uniforms.cameraPosition)) * test.scale() + DrawersTest::screenMiddle()
				);
			}
		}
		if (corners.empty()) {
			ADD_FAILURE() << "no record drew";
			return {};
		}
		const auto drawnAt = [&](const Vec2i64& end) {
			const world::WorldPoint place = vision::pointOf(end);
			const glm::dvec2 due = test.camera.ground().footing(place.chunk()).meters(place) * test.scale() + DrawersTest::screenMiddle();
			return *std::ranges::min_element(corners, {}, [&](glm::dvec2 corner) { return glm::distance(corner, due); });
		};
		const auto& [from, to] = edges.front();
		return {vision::pointOf(from), DrawersTest::between(drawnAt(from), drawnAt(to), glm::dvec2((to - from).x, (to - from).y))};
	}

	const world::ChunkCoordinate kGroundChunk{world::Sheet::Main, 0, 0};
	constexpr glm::vec2			 kOnGround{450.0F, 230.0F};

	world::Footing standsAsTheChunk(DrawersTest& test) { return test.camera.ground().footing(kGroundChunk); }

	std::pair<world::WorldPoint, Drawn> drawGround(DrawersTest& test) {
		const std::optional<worldview::ChunkDraw> draw = worldview::chunkDraw(test.frame(), kGroundChunk, assets::DrawBound::everywhere(), kWidth, kHeight);
		if (!draw.has_value()) {
			ADD_FAILURE() << "the chunk is not in view";
			return {};
		}
		return {
			world::WorldPoint::fromCorner(kGroundChunk, glm::dvec2(kOnGround)),
			{.at = glm::dvec2(draw->turn.toView(draw->origin + kOnGround - draw->cameraPosition)) * test.scale() + DrawersTest::screenMiddle(),
			 .turn = std::atan2(draw->turn.sine, draw->turn.cosine)}
		};
	}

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
		const world::WorldPoint grows = world::WorldPoint::fromCorner(kGroundChunk, glm::dvec2(kOnGround));
		placed.defName = "Tuft";
		placed.offset = assets::ChunkOffset::of(grows);
		assets::AsyncChunkPlacementResult result{.grid = world::WorldGrid::active()};
		result.coord = kGroundChunk;
		result.spatialIndex.insert(placed);
		executor.storeChunkResult(std::move(result));
		const std::vector<world::ChunkCoordinate> chunks{kGroundChunk};
		const std::vector<assets::EntitySprite>	  none;
		const assets::DrawBound					  bound = assets::DrawBound::everywhere();
		const assets::RenderFrame				  frame = test.frame();
		worldview::GroundcoverRenderer			  renderer;
		worldview::RenderStats					  stats;
		renderer.render({.executor = executor, .viewChunks = chunks, .dynamicEntities = &none, .frame = frame, .drawBound = bound}, stats);
		if (test.backend->draws().empty()) {
			ADD_FAILURE() << "no tuft drew";
			return {};
		}
		return {grows, test.lastInstance()};
	}

	TEST_P(DrawersTest, StandsWhereAndAsItsGroundDoes) {
		const Drawer& drawer = GetParam();
		turnBy(drawer.degrees);
		const auto [place, drawn] = drawer.draw(*this);
		const world::Footing footing = drawer.footing ? drawer.footing(*this) : camera.ground().footing(place);
		const glm::dvec2	 expected = footing.meters(place) * scale() + screenMiddle();
		EXPECT_LT(glm::distance(drawn.at, expected), 0.05);
		if (drawer.upright) {
			EXPECT_NEAR(drawn.turn, 0.0, 0.5 * kDegree);
			return;
		}
		EXPECT_NEAR(footing.turn, drawer.degrees * kDegree, 1e-9);
		EXPECT_NEAR(drawn.turn, footing.turn, 2e-5) << "a fiftieth of a pixel over the house";
	}

	INSTANTIATE_TEST_SUITE_P(
		Everything,
		DrawersTest,
		::testing::Values(
			Drawer{"walls", 0.4, drawWalls},
			Drawer{"insetWalls", 0.4, drawInsetWalls},
			Drawer{"floors", 0.4, drawFloors},
			Drawer{"items", 0.4, drawItem},
			Drawer{"rooms", 0.4, drawRoom},
			Drawer{"outlines", 0.4, drawOutline},
			Drawer{"cover", 0.4, drawCover, standsAtTheColonist},
			Drawer{"seenEdge", 4.0, drawSeenEdge, standsAsTheChunk},
			Drawer{"ground", 4.0, drawGround, standsAsTheChunk},
			Drawer{"tufts", 4.0, drawTufts, standsAsTheChunk, true}
		),
		[](const ::testing::TestParamInfo<Drawer>& drawer) { return std::string(drawer.param.name); }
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
				for (const world::WorldPoint& corner : rectangle(kHouse, glm::dvec2(kSide))) {
					const auto by = [&](world::WorldPoint place, const Drawn& drawn) {
						return drawn.at + world::ViewTurn(drawn.turn).toView(world::offsetExact(place, corner)) * scale();
					};
					EXPECT_LT(glm::distance(by(wallPlace, walls), by(floorPlace, floor)), 0.05) << inset << " m in, at " << degrees;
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
			const world::WorldPoint middle = kLanding + (kHouse + kSide * 0.5);
			const double			key = static_cast<double>(stretches[0].origin.y + stretches[0].turnedDown) +
							   world::offsetExact(world::WorldPoint::fromCorner(origin.chunk()), middle).y;
			EXPECT_NEAR(key, static_cast<double>(frame.meters(camera.ground().footing(origin), middle).y), 0.005) << degrees;
			views.endFrame();
		}
		EXPECT_EQ(views.laidAgain(), 0U);
	}

	// After a jump of the view a level laid for a turn far off gives way to the reference level; one near it stays.
	TEST_F(DrawersTest, ALevelLaidFarOffIsNotDrawn) {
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
		for (const auto& [name, draw] : {std::pair{"walls", drawWalls}, std::pair{"floors", drawFloors}, std::pair{"items", drawItem}, std::pair{"cover", drawCover}}) {
			EXPECT_EQ(static_cast<float>(draw(*this).second.turn), 0.0F) << name;
		}
	}

} // namespace
