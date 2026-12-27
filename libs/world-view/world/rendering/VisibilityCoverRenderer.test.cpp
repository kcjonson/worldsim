// The player visibility cover's logic, on the null backend but for the pixels at the end: the record split into meshes at
// the 16-bit index limit, uploaded only where it changes, and the layers a frame gathers from
// the record's pending shapes and the colonists' sight.

#include "world/rendering/VisibilityCoverRenderer.h"

#include "assets/AssetRegistry.h"
#include "assets/PartsAsset.test.h"
#include "assets/placement/RenderContext.h"

#include "BaseShader.h"
#include "world/rendering/DrawnFrame.test.h"
#include "world/rendering/GlTest.test.h"
#include <cedar/backend/NullBackend.h>
#include <cedar/backend/gl/GLBackend.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/resources/RenderTarget.h>
#include <ecs/EntityPosition.h>

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ColonyMembership.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Location.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>
#include <test-support/RepoRoot.h>
#include <vision/SeenRules.h>
#include <vision/globe/LaidGround.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <predicates/Predicates.h>
#include <visibility/SightPolygon.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <ecs/TestPlanetClock.test.h>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

	using geometry::Vec2i64;
	using worldview::VisibilityCoverRenderer;

	constexpr int	kViewportWidth = 800;
	constexpr int	kViewportHeight = 600;
	constexpr float kPixelsPerMeter = 8.0F;

	// Places in these tests are metres from the landing.
	const world::WorldPoint kLanding = ecs::test::kLanding;
	constexpr const char*	kTrunkDefName = "Test_Trunk";
	constexpr double		kRounding = static_cast<double>(vision::globe::testing::kRoundingMm);

	// A point of the frame at the landing, in millimetres.
	world::WorldPoint fromLanding(glm::dvec2 millimeters) {
		return world::Frame::at(kLanding).point(millimeters / 1000.0);
	}

	// Triangles a metre wide along a row, wrapping back every 400 m.
	std::vector<geometry::globe::FlatTriangle> triangleStrip(std::size_t count) {
		std::vector<geometry::globe::FlatTriangle> triangles;
		triangles.reserve(count);
		for (std::size_t index = 0; index < count; ++index) {
			const std::int64_t x = static_cast<std::int64_t>(index % 400) * 1000;
			triangles.push_back({Vec2i64{x, 0}, Vec2i64{x + 1000, 0}, Vec2i64{x, 1000}});
		}
		return triangles;
	}

	// A trunk is procedural, so tall (sight-softening.md 2.2).
	void registerTrunk() {
		assets::AssetDefinition trunk;
		trunk.defName = kTrunkDefName;
		assets::AssetRegistry::Get().registerTestDefinition(trunk);
	}

	// A square trunk `sideMeters` wide round `centre`, square to the frame `ground`, placed long ago.
	void placeTrunk(ecs::VisionSystem& vision, const world::Frame& ground, glm::dvec2 centre, double sideMeters, std::int64_t kind) {
		const world::Frame own = world::Frame::at(ground.point(centre));
		geometry::Ring	   outline;
		for (const glm::dvec2 corner : {glm::dvec2{-0.5, -0.5}, glm::dvec2{0.5, -0.5}, glm::dvec2{0.5, 0.5}, glm::dvec2{-0.5, 0.5}}) {
			outline.push_back(own.millimeters(ground.point(centre + corner * sideMeters)));
		}
		const ecs::NavigationSystem::SolidChange trunk{
			.key = {own.origin().place(), kind}, .isIn = true, .defName = kTrunkDefName, .outlines = {outline}
		};
		vision.takeSolids({&trunk, 1}, -1000000000);
	}

	// A colony on the null backend: vision every frame, the landing round the origin, and the camera
	// over it at the game's default zoom.
	class VisibilityCoverTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
			cedar::Primitives::setViewport(kViewportWidth, kViewportHeight);
			registerTrunk();
			vision.setUpdateInterval(1);
			visibility.revealLanding(kLanding + glm::vec2{0.0F, 0.0F}, 150.0F);
			camera.setCenter(kLanding + glm::vec2(0.0F, 0.0F));
		}

		void TearDown() override {
			cover.reset(); // its meshes go while the backend is there
			cedar::Primitives::shutdown();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		ecs::EntityID addColonist(glm::vec2 at) {
			const ecs::EntityID colonist = world.createEntity();
			ecs::setPosition(world, colonist, kLanding + at);
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Test"});
			ecs::joinColony(world, colonist);
			world.addComponent<ecs::Memory>(colonist, ecs::Memory{});
			world.getComponent<ecs::Memory>(colonist)->owner = colonist;
			world.addComponent<ecs::AgentRadius>(colonist, ecs::AgentRadius{});
			return colonist;
		}

		void walk(ecs::EntityID colonist, glm::vec2 to, float stepMeters) {
			const glm::vec2 from = world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point);
			const int		steps = static_cast<int>(std::ceil(glm::length(to - from) / stepMeters));
			for (int step = 1; step <= steps; ++step) {
				ecs::setPosition(world, colonist, kLanding + (from + (to - from) * (static_cast<float>(step) / static_cast<float>(steps))));
				world.update(0.016F);
			}
		}

		void frame(float pixelsPerMeter = kPixelsPerMeter) {
			worldview::test::showNow(world, movers);
			frameAsShown(pixelsPerMeter);
		}

		// With the movers as the record shows them, and not as they are now.
		void frameAsShown(float pixelsPerMeter = kPixelsPerMeter) {
			cedar::Primitives::beginFrameStats();
			cedar::Primitives::beginFrame();
			cover->render(world, movers, camera, kViewportWidth, kViewportHeight, pixelsPerMeter, 1.0F / 60.0F, worldview::WallLook::ShortWalls);
			cedar::Primitives::endFrame();
			// A rect whose mask cedar refuses is never drawn.
			EXPECT_EQ(cedar::Primitives::getStats().instanceCount, cover->layers().drawn ? 2U : 0U) << "the tint and the unseen fill";
		}

		void place(glm::vec2 centre, float sideMeters) {
			placeTrunk(vision, world::Frame::at(kLanding), centre, static_cast<double>(sideMeters), nextTrunk++);
		}

		ecs::World								 world;
		ecs::TimeSystem&						 clock = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		ecs::VisionSystem&						 vision = world.registerSystem<ecs::VisionSystem>();
		ecs::NavigationSystem&					 navigation = world.registerSystem<ecs::NavigationSystem>();
		ecs::PlayerVisibilitySystem&			 visibility = world.registerSystem<ecs::PlayerVisibilitySystem>();
		std::int64_t							 nextTrunk = 1;
		worldview::DrawnMovers					 movers;
		world::WorldCamera						 camera;
		std::unique_ptr<VisibilityCoverRenderer> cover = std::make_unique<VisibilityCoverRenderer>();
	};

} // namespace

TEST(VisibilityCoverMeshes, SplitAtTheSixteenBitLimit) {
	constexpr std::size_t kTrianglesInOneMesh = worldview::kSeenMeshVertexLimit / 3;

	const std::vector<cedar::TessellatedMesh> whole = worldview::seenMeshes(triangleStrip(kTrianglesInOneMesh));
	ASSERT_EQ(whole.size(), 1U);
	EXPECT_EQ(whole[0].vertices.size(), worldview::kSeenMeshVertexLimit);

	const std::vector<geometry::globe::FlatTriangle> triangles = triangleStrip((2 * kTrianglesInOneMesh) + 5);
	const std::vector<cedar::TessellatedMesh>		 split = worldview::seenMeshes(triangles);
	ASSERT_EQ(split.size(), 3U);
	std::size_t triangleIndex = 0;
	for (const cedar::TessellatedMesh& mesh : split) {
		ASSERT_LE(mesh.vertices.size(), worldview::kSeenMeshVertexLimit);
		ASSERT_EQ(mesh.colors.size(), mesh.vertices.size());
		ASSERT_EQ(mesh.indices.size() % 3, 0U);
		for (std::size_t corner = 0; corner < mesh.indices.size(); ++corner) {
			ASSERT_LT(mesh.indices[corner], mesh.vertices.size());
			const Vec2i64&	expected = triangles[triangleIndex + (corner / 3)][corner % 3];
			const glm::vec2 meters = mesh.vertices[mesh.indices[corner]];
			ASSERT_NEAR(meters.x, static_cast<float>(expected.x) / 1000.0F, 0.01F);
			ASSERT_NEAR(meters.y, static_cast<float>(expected.y) / 1000.0F, 0.01F);
		}
		triangleIndex += mesh.indices.size() / 3;
	}
	EXPECT_EQ(triangleIndex, triangles.size()) << "every triangle in exactly one mesh";
	EXPECT_TRUE(worldview::seenMeshes({}).empty());
}

// Two triangles that share an edge across the split into two meshes give the shared corners the same float in both: the
// record has no cracks to show unseen ground through.
TEST(VisibilityCoverMeshes, SharedCornersRoundAlikeAcrossMeshes) {
	constexpr std::size_t					   kTrianglesInOneMesh = worldview::kSeenMeshVertexLimit / 3;
	const Vec2i64							   low{31667, 7777};
	const Vec2i64							   high{32111, 9999};
	std::vector<geometry::globe::FlatTriangle> triangles = triangleStrip(kTrianglesInOneMesh - 1);
	triangles.push_back({low, high, Vec2i64{27000, 9000}}); // the last of the first mesh
	triangles.push_back({high, low, Vec2i64{37000, 8000}}); // the first of the second

	const std::vector<cedar::TessellatedMesh> meshes = worldview::seenMeshes(triangles);
	ASSERT_EQ(meshes.size(), 2U);
	const cedar::TessellatedMesh& west = meshes[0];
	const cedar::TessellatedMesh& east = meshes[1];
	const std::size_t			  lastWest = west.indices.size() - 3;
	const glm::vec2				  westLow = west.vertices[west.indices[lastWest]];
	const glm::vec2				  westHigh = west.vertices[west.indices[lastWest + 1]];
	const glm::vec2				  eastHigh = east.vertices[east.indices[0]];
	const glm::vec2				  eastLow = east.vertices[east.indices[1]];
	EXPECT_EQ(std::bit_cast<std::uint64_t>(westLow), std::bit_cast<std::uint64_t>(eastLow));
	EXPECT_EQ(std::bit_cast<std::uint64_t>(westHigh), std::bit_cast<std::uint64_t>(eastHigh));
}

TEST_F(VisibilityCoverTest, UploadsOnlyWhereTheRecordChanges) {
	camera.setCenter(kLanding + glm::vec2(150.0F, 0.0F));
	frame();
	const std::uint64_t landing = cover->uploads();
	EXPECT_GE(landing, 1U);
	EXPECT_LE(landing, 4U) << "the blocks the view meets";
	frame();
	frame();
	EXPECT_EQ(cover->uploads(), landing) << "the record did not change";

	const ecs::EntityID colonist = addColonist({140.0F, 0.0F});
	walk(colonist, {200.0F, 0.0F}, 0.1F);
	world.destroyEntity(colonist); // ends his leg, which is committed within the budget
	const std::uint64_t before = visibility.epoch();
	for (int tick = 0; tick < 10 && visibility.seenArea().shapesPending() > 0; ++tick) {
		world.update(0.016F);
	}
	ASSERT_NE(visibility.epoch(), before);
	frame();
	const std::uint64_t walked = cover->uploads();
	EXPECT_GT(walked, landing);
	EXPECT_LE(walked, landing + 4U);
	frame();
	EXPECT_EQ(cover->uploads(), walked);
}

TEST_F(VisibilityCoverTest, LayersFromSightAndPendingShapes) {
	frame();
	EXPECT_TRUE(cover->layers().drawn);
	EXPECT_EQ(cover->layers().brightShapes, 0U) << "nobody in sight yet";
	EXPECT_EQ(cover->layers().pendingShapes, 0U);

	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	walk(colonist, {5.0F, 0.0F}, 0.1F);
	frame();
	ASSERT_EQ(cover->layers().brightShapes, 1U);
	ASSERT_EQ(cover->colonists().size(), 1U);
	EXPECT_EQ(cover->colonists()[0].bright->size(), static_cast<std::size_t>(geometry::kSightSides));
	EXPECT_EQ(cover->layers().pendingShapes, 1U) << "his open leg";

	// The bright disc is round where he is drawn, with him a metre further on too.
	const double drawnMm = static_cast<double>(vision::drawnVisibleRadiusMm(30000));
	const auto	 expectRoundFiveMetersEast = [&] {
		  ASSERT_EQ(cover->colonists().size(), 1U);
		  const Vec2i64 middle = cover->colonists()[0].frame.millimeters(kLanding + glm::vec2{5.0F, 0.0F});
		  for (const Vec2i64& point : *cover->colonists()[0].bright) {
			  const Vec2i64 from = point - middle;
			  EXPECT_LE(std::hypot(static_cast<double>(from.x), static_cast<double>(from.y)), drawnMm + kRounding);
		  }
	};
	expectRoundFiveMetersEast();
	const double before = movers.latest();
	walk(colonist, {6.0F, 0.0F}, 0.1F);
	world.addComponent<ecs::Velocity>(colonist, ecs::Velocity{{1.0F, 0.0F}});
	movers.record(world, 1.0);
	movers.showAt(before);
	frameAsShown();
	expectRoundFiveMetersEast();
	world.removeComponent<ecs::Velocity>(colonist);

	// A colonist far off the view adds nothing to the frame's layers.
	const ecs::EntityID faraway = addColonist({2000.0F, 0.0F});
	walk(faraway, {2005.0F, 0.0F}, 0.1F);
	frame();
	EXPECT_EQ(cover->layers().brightShapes, 1U);
	EXPECT_EQ(cover->layers().pendingShapes, 1U);
}

TEST_F(VisibilityCoverTest, NothingWhileRevealed) {
	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	walk(colonist, {5.0F, 0.0F}, 0.1F);
	visibility.setRevealed(true);
	frame();
	EXPECT_FALSE(cover->layers().drawn);
	EXPECT_EQ(cover->layers().brightShapes, 0U);
	EXPECT_EQ(cover->layers().pendingShapes, 0U);
	EXPECT_EQ(cover->uploads(), 0U);

	visibility.setRevealed(false);
	frame();
	EXPECT_TRUE(cover->layers().drawn);
	EXPECT_GT(cover->uploads(), 0U);
	EXPECT_EQ(cover->layers().brightShapes, 1U);
}

namespace {

	double greatestAt(const std::vector<worldview::ValueTriangle>& pieces, glm::dvec2 point) {
		double greatest = 0.0;
		for (const worldview::ValueTriangle& piece : pieces) {
			for (std::size_t corner = 1; corner + 1 < piece.points.size(); ++corner) {
				const glm::dvec2 origin = piece.points[0];
				const glm::dvec2 near = piece.points[corner];
				const glm::dvec2 far = piece.points[corner + 1];
				const double	 area = (near.x - origin.x) * (far.y - origin.y) - (near.y - origin.y) * (far.x - origin.x);
				if (area == 0.0) {
					continue;
				}
				const double first = ((near.x - point.x) * (far.y - point.y) - (near.y - point.y) * (far.x - point.x)) / area;
				const double second = ((far.x - point.x) * (origin.y - point.y) - (far.y - point.y) * (origin.x - point.x)) / area;
				const double third = 1.0 - first - second;
				if (first >= -1e-9 && second >= -1e-9 && third >= -1e-9) {
					greatest =
						std::max(greatest, first * piece.values[0] + second * piece.values[corner] + third * piece.values[corner + 1]);
				}
			}
		}
		return greatest;
	}

	// The greatest value at a place of a colonist's drawn shadows, soft and hard.
	double shadowAt(const worldview::DrawnShadows& shadows, world::WorldPoint place) {
		const glm::dvec2 point = shadows.frame().metersExact(place) * 1000.0;
		double			 darkness = greatestAt(shadows.bandPieces(), point);
		for (const worldview::DrawnShadows::Ring& ring : shadows.rings()) {
			darkness = std::max(darkness, greatestAt(ring.pieces, point));
		}
		return darkness;
	}

	// The tint's value by 7.4's rule over the frame's colonists, at a point told in millimetres from the landing: the least
	// over them of 0 on a solid thing he sees, 1 outside his bright shape, and inside it the greatest of his pieces over 0.
	double tintAt(const VisibilityCoverRenderer& cover, glm::dvec2 millimeters) {
		const world::WorldPoint place = fromLanding(millimeters);
		double					least = 1.0;
		for (const VisibilityCoverRenderer::ColonistCover& colonist : cover.colonists()) {
			if (std::ranges::any_of(*colonist.bodies, [&](const geometry::Ring& body) {
					return geometry::pointInPolygon(colonist.frame.millimeters(place), body) != geometry::PointInPolygon::Outside;
				})) {
				return 0.0;
			}
			if (geometry::pointInPolygon(colonist.frame.millimeters(place), *colonist.bright) == geometry::PointInPolygon::Outside) {
				continue;
			}
			double darkness = greatestAt(*colonist.feather, colonist.frame.metersExact(place) * 1000.0);
			if (colonist.shadows != nullptr) {
				darkness = std::max(darkness, shadowAt(*colonist.shadows, place));
			}
			least = std::min(least, darkness);
		}
		return least;
	}

} // namespace

// Several colonists (7.4): one group a colonist, darkened in, every piece clipped to its own bright
// shape, so one colonist's fade never darkens ground another lights fully, the ground both leave
// out is tinted whole, and each bright shape fades a feather in from its rim.
TEST_F(VisibilityCoverTest, SeveralColonistsComposeAsTheLeastDarkness) {
	const ecs::EntityID west = addColonist({0.0F, 0.0F});
	const ecs::EntityID east = addColonist({20.0F, 0.0F});
	walk(west, {1.0F, 0.0F}, 0.05F);
	walk(east, {21.0F, 0.0F}, 0.05F);
	frame();
	ASSERT_EQ(cover->colonists().size(), 2U);
	EXPECT_EQ(cover->tintShape().groups, 2U);
	EXPECT_TRUE(cover->tintShape().everyGroupDarkens);
	EXPECT_TRUE(cover->tintShape().everyPieceInsideItsBrightShape);
	for (const VisibilityCoverRenderer::ColonistCover& colonist : cover->colonists()) {
		EXPECT_EQ(colonist.rimSides, colonist.bright->size()) << "in the open every side is rim";
		EXPECT_EQ(colonist.feather->size(), 2 * colonist.bright->size()) << "a convex shape: a rectangle a side and no fan";
	}

	const double rimMm = static_cast<double>(vision::drawnVisibleRadiusMm(30000) - 400);
	EXPECT_NEAR(tintAt(*cover, {1000.0 - rimMm + 750.0, 0.0}), 0.5, 0.02) << "the west one's fade, half way in";
	EXPECT_NEAR(tintAt(*cover, {1000.0 + rimMm - 750.0, 0.0}), 0.0, 1e-9) << "his fade is lit fully by the east one";
	EXPECT_NEAR(tintAt(*cover, {11000.0, 0.0}), 0.0, 1e-9) << "both cores";
	EXPECT_EQ(tintAt(*cover, {-40000.0, 0.0}), 1.0) << "out of both sights";
}

// A solid thing in sight is lit whole in the tint, in its colonist's own group, and the ground it hides is not.
TEST_F(VisibilityCoverTest, ASolidThingInSightIsLitWhole) {
	place({5.0F, 0.0F}, 1.6F);
	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	frame();
	walk(colonist, {1.0F, 0.0F}, 0.05F);
	frame();
	ASSERT_EQ(cover->colonists().size(), 1U);
	EXPECT_EQ(cover->tintShape().groups, 1U);
	EXPECT_EQ(cover->tintShape().bodies, 1U);
	EXPECT_TRUE(cover->tintShape().everyPieceInsideItsBrightShape);
	EXPECT_EQ(tintAt(*cover, {5000.0, 0.0}), 0.0) << "its middle";
	EXPECT_EQ(tintAt(*cover, {5790.0, 0.0}), 0.0) << "its far side";
	EXPECT_EQ(tintAt(*cover, {7000.0, 0.0}), 1.0) << "the ground it hides";
}

// A colonist who stands still, once his rim's ease has ended, builds and uploads nothing a frame.
TEST_F(VisibilityCoverTest, AStillColonistBuildsNothingOnceSettled) {
	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	walk(colonist, {3.0F, 0.0F}, 0.05F);
	frame();
	EXPECT_GT(cover->counts().piecesBuilt, 0U);
	for (int settle = 0; settle < 10; ++settle) {
		world.update(0.016F);
		frame();
	}
	for (int still = 0; still < 20; ++still) {
		world.update(0.016F);
		frame();
		EXPECT_EQ(cover->counts().piecesBuilt, 0U) << "frame " << still;
		EXPECT_EQ(cover->counts().meshUploads, 0U) << "frame " << still;
	}
}

// Uploads go by what changed: a settled colonist who steps 150 mm, past the nearest ring's cadence
// (100 mm) and short of the next (360 mm), rebuilds and uploads that ring alone, not his far trunks.
TEST_F(VisibilityCoverTest, AStepUploadsTheNearRingAlone) {
	place({2.5F, 1.0F}, 0.4F);
	for (float x = 10.0F; x <= 26.0F; x += 4.0F) {
		place({x, 5.0F}, 0.4F);
		place({x, -5.0F}, 0.4F);
	}
	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	for (int settle = 0; settle < 20; ++settle) {
		world.update(0.016F);
		frame();
	}
	ASSERT_EQ(cover->colonists().size(), 1U);
	ASSERT_GT(cover->colonists()[0].shadows->rings()[0].pieces.size(), 0U);
	ecs::setPosition(world, colonist, world.getComponent<ecs::Location>(colonist)->point + glm::vec2{0.15F, 0.0F});
	world.update(0.016F);
	frame();
	EXPECT_EQ(cover->counts().softRingsBuilt, 1U);
	EXPECT_EQ(cover->colonists()[0].shadows->counts().softChangedRings, 1U) << "the nearest ring";
	EXPECT_LE(cover->counts().meshUploads, 2U) << "that ring, and at most his feather and bands";
}

namespace {

	// How dark a colonist's drawn shadows are round him, frame by frame, as he walks east past a wall and four trunks at
	// `middle`, shuffles in steps too short to rebuild his sight, walks on, and comes back.
	std::vector<double> shadowsOnAWalk(world::WorldPoint middle) {
		const world::Frame ground = world::Frame::at(middle);
		const auto		   at = [&](double x, double y) {
			return ground.point(glm::dvec2(x, y));
		};
		construction::ConstructionWorld			walls;
		const construction::SegmentCommitResult wall =
			walls.commitSegment(ground, {-1500, 1500}, {-600, 1500}, "Wood", "Standard", construction::kInvalidFoundation, walls.version());
		EXPECT_TRUE(wall.ok());
		for (const construction::SegmentId id : wall.createdSegments) {
			walls.setSegmentState(id, construction::FoundationState::Built);
		}
		ecs::World world;
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		ecs::VisionSystem& vision = world.registerSystem<ecs::VisionSystem>();
		world.registerSystem<ecs::NavigationSystem>();
		ecs::PlayerVisibilitySystem& visibility = world.registerSystem<ecs::PlayerVisibilitySystem>();
		world::WorldCamera			 camera;
		VisibilityCoverRenderer		 cover;
		vision.setUpdateInterval(1);
		vision.setConstructionWorld(&walls);
		visibility.revealLanding(middle, 150.0F);
		camera.setCenter(middle);
		std::int64_t trunk = 1;
		for (const glm::dvec2 centre : {glm::dvec2{0.8, 1.0}, glm::dvec2{-0.8, -1.0}, glm::dvec2{2.0, -1.5}, glm::dvec2{-2.0, -1.5}}) {
			placeTrunk(vision, ground, centre, 0.4, trunk++);
		}
		const ecs::EntityID colonist = world.createEntity();
		ecs::setPosition(world, colonist, at(-1.2, 0.0));
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Test"});
		ecs::joinColony(world, colonist);
		world.addComponent<ecs::Memory>(colonist, ecs::Memory{});
		world.getComponent<ecs::Memory>(colonist)->owner = colonist;
		world.addComponent<ecs::AgentRadius>(colonist, ecs::AgentRadius{});
		worldview::DrawnMovers movers;

		std::vector<double> told;
		const auto			frame = [&](double x) {
			 ecs::setPosition(world, colonist, at(x, 0.0));
			 world.update(0.016F);
			 worldview::test::showNow(world, movers);
			 cedar::Primitives::beginFrame();
			 cover.render(world, movers, camera, kViewportWidth, kViewportHeight, kPixelsPerMeter, 1.0F / 60.0F, worldview::WallLook::ShortWalls);
			 cedar::Primitives::endFrame();
			 ASSERT_EQ(cover.colonists().size(), 1U);
			 ASSERT_NE(cover.colonists().front().shadows, nullptr) << "a frame drew no shadows";
			 for (double range = 1.0; range < 9.0; range += 1.3) {
				 for (int step = 0; step < 60; ++step) {
					 const double angle = 2.0 * std::numbers::pi * (step + 0.3) / 60.0;
					 told.push_back(shadowAt(*cover.colonists().front().shadows, at(x + range * std::cos(angle), range * std::sin(angle))));
				 }
			 }
		};
		for (int settle = 0; settle < 20; ++settle) {
			frame(-1.2);
		}
		for (double x = -1.2; x < -0.15; x += 0.25) {
			frame(x);
		}
		for (int step = 0; step <= 10; ++step) {
			frame(-0.15 + (0.03 * step));
		}
		for (double x = 0.15; x <= 1.5; x += 0.25) {
			frame(x);
		}
		for (double x = 1.5; x >= -1.2; x -= 0.25) {
			frame(x);
		}
		return told;
	}

	class VisibilityCoverPlacesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string())
			);
			registerTrunk();
			cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
			cedar::Primitives::setViewport(kViewportWidth, kViewportHeight);
		}
		void TearDown() override {
			cedar::Primitives::shutdown();
			assets::AssetRegistry::Get().clearDefinitions();
			assets::ConstructionRegistry::Get().clear();
		}
	};

} // namespace

// His shadows are worked in the frame at his build's eye and carried into the next build's, so the same walk darkens the
// same ground wherever it is: every shadow, band, and running ease, over the pole and where three faces of the places' cube
// meet too. A point on a shadow's straight edge may fall to either side of it by a millimetre.
TEST_F(VisibilityCoverPlacesTest, ShadowsAreTheSameEverywhere) {
	const std::vector<double> landing = shadowsOnAWalk(world::test::pointAt(world::test::kLandingPlace));
	ASSERT_FALSE(HasFatalFailure());
	ASSERT_GT(std::ranges::count_if(landing, [](double value) { return value > 0.05; }), 1000);
	std::vector<world::WorldPoint> places;
	for (const world::test::TestPlace& place : world::test::kTestPlaces) {
		places.push_back(world::test::pointAt(place));
	}
	const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
	places.emplace_back(geometry::globe::placeAtLatitudeLongitude(planet, 90.0, 0.0));
	places.emplace_back(geometry::globe::placeAtLatitudeLongitude(planet, 35.2643897, 45.0));
	for (std::size_t index = 0; index < places.size(); ++index) {
		SCOPED_TRACE(index);
		const std::vector<double> there = shadowsOnAWalk(places[index]);
		ASSERT_EQ(there.size(), landing.size());
		std::size_t apart = 0;
		for (std::size_t sample = 0; sample < there.size(); ++sample) {
			apart += std::abs(there[sample] - landing[sample]) > 0.02 ? 1 : 0;
		}
		EXPECT_LE(apart, there.size() / 1000);
	}
}

namespace {

	// The pieces of the union's boundary every cluster in view holds, sorted.
	std::vector<worldview::DirectedEdge> boundaryOf(const worldview::SeenFeather& feather) {
		constexpr std::int64_t				 kTwiceFeatherMm = 3000;
		std::vector<worldview::DirectedEdge> edges;
		for (const worldview::SeenFeather::Cluster* cluster : feather.clustersInView()) {
			std::ranges::copy_if(cluster->boundary, std::back_inserter(edges), [&](const worldview::DirectedEdge& edge) {
				return std::ranges::any_of(cluster->cut, [&](const worldview::SeenFeather::Cluster::Shape& shape) {
					const geometry::Ring& ring = shape.inCluster;
					for (std::size_t side = 0; side < ring.size(); ++side) {
						const Vec2i64& next = ring[(side + 1) % ring.size()];
						if (geometry::withinDistanceOfSegment(ring[side], edge.first, edge.second, kTwiceFeatherMm) ||
							geometry::withinDistanceOfSegment(edge.first, ring[side], next, kTwiceFeatherMm) ||
							geometry::withinDistanceOfSegment(edge.second, ring[side], next, kTwiceFeatherMm)) {
							return true;
						}
					}
					return false;
				});
			});
		}
		std::ranges::sort(edges);
		return edges;
	}

} // namespace

// The pending cut redone only round what changed is the cut made whole (7.2): three colonists walk out
// of the landing into unexplored ground, turn, and walk back along its edge, and every frame the cover's
// cut pieces are those of a cut made from nothing over the same record and shapes, so no record edge
// ahead of a moving leg is lost from it.
TEST_F(VisibilityCoverTest, ThePendingCutRedoneWhereItChangedIsTheWholeCut) {
	std::vector<ecs::EntityID> colonists;
	for (int index = 0; index < 3; ++index) {
		colonists.push_back(addColonist({140.0F, static_cast<float>(index) * 1.5F}));
	}
	camera.setCenter(kLanding + glm::vec2(150.0F, 0.0F));
	const auto stepAll = [&](glm::vec2 step) {
		for (const ecs::EntityID colonist : colonists) {
			ecs::setPosition(world, colonist, world.getComponent<ecs::Location>(colonist)->point + (step));
		}
		world.update(1.0F / 60.0F);
		frame(2.0F); // so that no shape is out of the view
		worldview::SeenFeather			whole;
		const geometry::globe::Place	middle = camera.center().place();
		const geometry::globe::SpaceBox view =
			geometry::globe::boxAt(visibility.seenArea().globe(), geometry::globe::directionOf(middle)).grown(400000);
		whole.update(visibility.seenArea(), {}, view, middle, 1500);
		ASSERT_EQ(boundaryOf(cover->seenFeather()), boundaryOf(whole));
	};
	for (int step = 0; step < 300; ++step) {
		stepAll({2.0F / 60.0F, 0.0F});
	}
	for (int step = 0; step < 240; ++step) {
		stepAll({0.0F, 2.0F / 60.0F});
	}
	for (int step = 0; step < 300; ++step) {
		stepAll({-2.0F / 60.0F, 0.0F});
	}
	EXPECT_GT(cover->seenFeather().counts().cut.recordEdges + boundaryOf(cover->seenFeather()).size(), 0U);
}

// In a forest stand his reach follows his eased bright rim, which moves on most frames he walks; it re-dues
// only the rings holding a trunk it takes in or leaves out, so over 4 m of walk the ring from 16 m on is
// built a few times for its cadence (1,440 mm) and the trunks his rim crosses, not every frame.
TEST_F(VisibilityCoverTest, AnEasedRimInForestReDuesOnlyWhatItCrosses) {
	for (float x = -30.0F; x <= 40.0F; x += 3.5F) {
		for (float y = -30.0F; y <= 30.0F; y += 3.5F) {
			if (std::abs(y) > 1.5F) {
				place({x, y}, 0.5F);
			}
		}
	}
	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	for (int settle = 0; settle < 30; ++settle) {
		world.update(1.0F / 60.0F);
		frame();
	}
	int farBuilds = 0;
	int rimMoves = 0;
	for (int step = 0; step < 120; ++step) {
		ecs::setPosition(world, colonist, world.getComponent<ecs::Location>(colonist)->point + glm::vec2{2.0F / 60.0F, 0.0F});
		world.update(1.0F / 60.0F);
		frame();
		ASSERT_EQ(cover->colonists().size(), 1U);
		farBuilds += (cover->colonists()[0].shadows->counts().softChangedRings & (1U << 3U)) != 0U ? 1 : 0;
		rimMoves += cover->colonists()[0].rimMovedMm > 0 ? 1 : 0;
	}
	EXPECT_GT(rimMoves, 60) << "the rim eases on most frames";
	EXPECT_LE(farBuilds, 30);
}

// Ground that leaves the view and comes back is not uploaded again.
TEST_F(VisibilityCoverTest, LeavingTheViewKeepsTheRecord) {
	frame();
	const std::uint64_t uploaded = cover->uploads();
	ASSERT_GT(uploaded, 0U);
	camera.setCenter(kLanding + glm::vec2(2000.0F, 0.0F));
	frame();
	EXPECT_EQ(cover->uploads(), uploaded) << "nothing is seen there";
	camera.setCenter(kLanding);
	frame();
	EXPECT_EQ(cover->uploads(), uploaded);
}

// A colonist who leaves the view and comes back builds nothing for it: his pieces and meshes are kept
// while he lives.
TEST_F(VisibilityCoverTest, LeavingTheViewKeepsHisPieces) {
	place({6.0F, 2.0F}, 0.4F);
	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	walk(colonist, {3.0F, 0.0F}, 0.05F);
	for (int settle = 0; settle < 10; ++settle) {
		world.update(0.016F);
		frame();
	}
	ASSERT_EQ(cover->colonists().size(), 1U);
	ASSERT_GT(cover->colonists()[0].shadows->softPieceCount(), 0U);
	camera.setCenter(kLanding + glm::vec2(400.0F, 0.0F));
	frame();
	EXPECT_EQ(cover->colonists().size(), 0U);
	camera.setCenter(kLanding + glm::vec2(0.0F, 0.0F));
	frame();
	ASSERT_EQ(cover->colonists().size(), 1U);
	EXPECT_EQ(cover->counts().piecesBuilt, 0U);
	EXPECT_EQ(cover->counts().meshUploads, 0U);
}

// Moved while out of view, by less than an ease's walk and across a face's line: back in view, his shadow edges
// start at their own corners.
TEST_F(VisibilityCoverTest, AMoveOutOfViewStartsNoEase) {
	place({6.0F, 0.0F}, 3.0F);
	const ecs::EntityID colonist = addColonist({0.0F, 1.2F});
	const auto			settle = [&] {
		 for (int i = 0; i < 10; ++i) {
			 world.update(0.016F);
			 frame();
		 }
	};
	const auto apices = [&] {
		std::vector<glm::dvec2> told;
		for (const worldview::DrawnShadows::EdgeDrawn& edge : cover->colonists().at(0).shadows->edges()) {
			EXPECT_EQ(edge.ease, 1.0);
			told.push_back(edge.band.apex);
		}
		return told;
	};
	settle();
	const std::vector<glm::dvec2> before = apices();
	ASSERT_EQ(before.size(), 2U);
	camera.setCenter(kLanding + glm::vec2(400.0F, 0.0F));
	frame();
	ecs::setPosition(world, colonist, kLanding + glm::vec2(0.0F, 1.9F));
	world.update(0.016F);
	camera.setCenter(kLanding);
	frame();
	const std::vector<glm::dvec2> after = apices();
	ASSERT_EQ(after.size(), 2U);
	EXPECT_GT(std::max(glm::length(after[0] - before[0]), glm::length(after[1] - before[1])), 2000.0) << "a corner switched";
}

// Fifty colonists walking 2 m/s through trunks 4 m apart: no frame builds more soft pieces than
// kDrawnShadowPiecesPerFrame and one body's, a frame that leaves bodies due spends the budget, the
// longest due waits a bounded time, and every walker gets builds in turn.
TEST_F(VisibilityCoverTest, FiftyWalkingKeepToTheBudgetAndEveryOneIsBuilt) {
	for (float x = -38.0F; x <= 62.0F; x += 4.0F) {
		for (float y = -32.0F; y <= 32.0F; y += 4.0F) {
			place({x, y}, 0.5F);
		}
	}
	std::vector<ecs::EntityID> walkers;
	for (int index = 0; index < 50; ++index) {
		walkers.push_back(addColonist({static_cast<float>(index % 10) * 4.0F - 20.0F, static_cast<float>(index / 10) * 4.0F - 10.0F}));
	}
	// One more, who walks with them and stops at kStopFrame: his rings, due with no turn, are built where
	// he stands within kStoppedMostFrames however long the walkers' queue.
	const ecs::EntityID			 stopper = addColonist({-22.0F, -12.0F});
	constexpr int				 kStopFrame = 70;
	constexpr int				 kStoppedMostFrames = 30;
	int							 stoppedBuiltFrame = -1;
	constexpr std::size_t		 kOneRingMostPieces = 2500;
	constexpr int				 kFrames = 150;
	constexpr int				 kWarmFrames = 60;
	std::map<ecs::EntityID, int> builtLate;
	std::size_t					 backlogFrames = 0;
	for (int step = 0; step < kFrames; ++step) {
		for (const ecs::EntityID walker : walkers) {
			ecs::setPosition(world, walker, world.getComponent<ecs::Location>(walker)->point + glm::vec2{2.0F / 60.0F, 0.0F});
		}
		if (step < kStopFrame) {
			ecs::setPosition(world, stopper, world.getComponent<ecs::Location>(stopper)->point + glm::vec2{2.0F / 60.0F, 0.0F});
		}
		world.update(1.0F / 60.0F);
		frame();
		const VisibilityCoverRenderer::Counts& counts = cover->counts();
		ASSERT_EQ(counts.colonists, 51U);
		if (step > kStopFrame && stoppedBuiltFrame < 0) {
			const world::WorldPoint standing = world.getComponent<ecs::Location>(stopper)->point;
			for (const VisibilityCoverRenderer::ColonistCover& colonist : cover->colonists()) {
				if (colonist.colonist != stopper) {
					continue;
				}
				const glm::dvec2 there = colonist.shadows->frame().metersExact(standing) * 1000.0;
				if (std::ranges::all_of(colonist.shadows->rings(), [&](const worldview::DrawnShadows::Ring& ring) {
						return glm::length(ring.builtFrom - there) <= kRounding;
					})) {
					stoppedBuiltFrame = step;
				}
			}
		}
		// The budget lets in the longest due ring whatever its size, and others while they fit.
		if (counts.softRingsBuilt > 1) {
			EXPECT_LE(counts.softPiecesBuilt, worldview::kDrawnShadowPiecesPerFrame + kOneRingMostPieces) << "frame " << step;
		}
		// The next body is let in by its last count of pieces, so the budget left unspent is at most one
		// body's.
		if (counts.softRingsDue > counts.softRingsBuilt) {
			++backlogFrames;
			EXPECT_GE(counts.softPiecesBuilt + kOneRingMostPieces, worldview::kDrawnShadowPiecesPerFrame)
				<< "frame " << step << ": bodies wait, budget unspent";
		}
		if (step >= kWarmFrames) {
			EXPECT_LE(counts.softOldestDueFrames, 60U) << "frame " << step;
			for (const VisibilityCoverRenderer::ColonistCover& colonist : cover->colonists()) {
				builtLate[colonist.colonist] += colonist.shadows->counts().ringsBuilt > 0 ? 1 : 0;
			}
		}
	}
	EXPECT_GT(backlogFrames, 0U) << "fifty in forest outrun one frame's budget";
	ASSERT_GE(stoppedBuiltFrame, 0) << "the stopped colonist's rings were never built where he stands";
	EXPECT_LE(stoppedBuiltFrame - kStopFrame, kStoppedMostFrames);
	builtLate.erase(stopper);
	ASSERT_EQ(builtLate.size(), 50U);
	for (const auto& [walker, frames] : builtLate) {
		EXPECT_GE(frames, 3) << "walker " << walker << ": 3 m of walk past trunks 4 m apart";
	}
}

// The bright shape lies inside seen ground, and the seen area's own fade lies inside it: the landing's
// edge fades a feather into the landing and the cells draw nothing deep inside it.
TEST_F(VisibilityCoverTest, TheBrightShapeIsSeenAndTheSeenEdgeFadesInside) {
	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	walk(colonist, {3.0F, 0.0F}, 0.05F);
	camera.setCenter(kLanding + glm::vec2(140.0F, 0.0F));
	frame();
	camera.setCenter(kLanding + glm::vec2(0.0F, 0.0F));
	frame();
	ASSERT_EQ(cover->colonists().size(), 1U);
	for (const Vec2i64& vertex : *cover->colonists()[0].bright) {
		EXPECT_TRUE(visibility.isSeen(cover->colonists()[0].frame.point(vertex)));
	}

	camera.setCenter(kLanding + glm::vec2(140.0F, 0.0F));
	frame();
	ASSERT_FALSE(cover->seenFeather().cellsInView().empty());
	const auto cellsAt = [&](glm::dvec2 millimeters) {
		double greatest = 0.0;
		for (const worldview::SeenFeather::Cell* cell : cover->seenFeather().cellsInView()) {
			greatest = std::max(greatest, greatestAt(cell->pieces, cell->frame.metersExact(fromLanding(millimeters)) * 1000.0));
		}
		return greatest;
	};
	// The landing is the sight polygon of 150 m, its sides 14.7 m long: on a side's middle, along its normal.
	const double inradius = 150000.0 * std::cos(std::numbers::pi / static_cast<double>(geometry::kSightSides));
	const double normal = std::numbers::pi / static_cast<double>(geometry::kSightSides);
	const auto	 inward = [&](double depth) {
		  return glm::dvec2{std::cos(normal), std::sin(normal)} * (inradius - depth);
	};
	EXPECT_NEAR(cellsAt(inward(750.0)), 0.5, 0.02);
	EXPECT_NEAR(cellsAt(inward(10.0)), 1.0, 0.02);
	EXPECT_EQ(cellsAt(inward(5000.0)), 0.0);
}

// The draw bound holds the seen ground in view and nothing well past it, which is as far as one of the boxes seen ground is
// noted by can reach: 64 m a side along the planet's own axes, so 111 m corner to corner. A view over the landing's edge
// meets it on the seen side only, a view over unseen ground meets nothing, a colonist walking past the record holds his open
// leg, and with reveal on it holds everything.
TEST_F(VisibilityCoverTest, DrawBoundHoldsWhatTheCoverLeavesShowing) {
	// A view's bound, asked about boxes 10 m high given in metres from the landing.
	struct ViewBound {
		assets::DrawBound bound;
		glm::vec2		  landing;

		assets::VisibleBounds region(float minX, float maxX) const {
			return {landing.x + minX, landing.x + maxX, landing.y - 5.0F, landing.y + 5.0F};
		}
		bool meets(float minX, float maxX) const { return bound.meets(region(minX, maxX)); }
	};
	constexpr float kWidePixelsPerMeter = 2.0F;
	constexpr float kBoxReach = 111.0F;
	constexpr float kMargin = worldview::kDrawBoundMarginPixels / kWidePixelsPerMeter + 1.0F;
	const auto		boundAt = [this](glm::vec2 centre) {
		 camera.setCenter(kLanding + centre);
		 const assets::RenderFrame frame(camera, kViewportWidth, kViewportHeight, kWidePixelsPerMeter);
		 return ViewBound{.bound = worldview::coverDrawBound(world, frame), .landing = frame.meters(kLanding + centre) - centre};
	};

	const ViewBound overLanding = boundAt({0.0F, 0.0F});
	EXPECT_TRUE(overLanding.meets(-10.0F, 10.0F));

	const ViewBound overEdge = boundAt({150.0F, 0.0F});
	EXPECT_TRUE(overEdge.meets(140.0F, 145.0F));
	EXPECT_FALSE(overEdge.meets(150.0F + kBoxReach + kMargin, 350.0F)) << "the landing is 150 m round the drop";
	const std::optional<assets::VisibleBounds> cut = overEdge.bound.within(overEdge.region(100.0F, 350.0F));
	ASSERT_TRUE(cut.has_value());
	EXPECT_LT(cut->maxX - overEdge.landing.x, 150.0F + kBoxReach + kMargin);

	const ViewBound overUnseen = boundAt({1000.0F, 0.0F});
	EXPECT_FALSE(overUnseen.meets(900.0F, 1100.0F));

	// A colonist past the record: his open leg is held, round where he walked and no farther.
	const ecs::EntityID colonist = addColonist({1000.0F, 0.0F});
	walk(colonist, {1005.0F, 0.0F}, 0.1F);
	const ViewBound overColonist = boundAt({1000.0F, 0.0F});
	EXPECT_TRUE(overColonist.meets(1028.0F, 1029.0F));
	const auto			 canShow = worldview::groundThatCanShow(world, kWidePixelsPerMeter);
	const world::Frame	 there = world::Frame::at(kLanding + glm::vec2(1000.0F, 0.0F));
	const geometry::globe::SpaceBox box =
		geometry::globe::boxAt(world::WorldGrid::active().planet(), geometry::globe::directionOf(there.origin().place()));
	EXPECT_FALSE(canShow.lasting(box));
	EXPECT_TRUE(canShow.passing(box)) << "his walk isn't in the record yet";
	EXPECT_FALSE(overColonist.meets(1035.0F + kBoxReach + kMargin, 1200.0F));

	visibility.setRevealed(true);
	const ViewBound							   revealed = boundAt({5000.0F, 0.0F});
	const assets::VisibleBounds				   shown = revealed.region(4900.0F, 5100.0F);
	const std::optional<assets::VisibleBounds> whole = revealed.bound.within(shown);
	ASSERT_TRUE(whole.has_value());
	EXPECT_EQ(whole->minX, shown.minX);
	EXPECT_EQ(whole->maxX, shown.maxX);
	EXPECT_EQ(whole->minY, shown.minY);
	EXPECT_EQ(whole->maxY, shown.maxY);
}

namespace {
	using GroundThatCanShowTest = assets::parts_fixtures::PartsTest;
}

// Seen ground, the farthest a thing on the chunk's ground leans over it, and the lead a colonist's walk needs.
TEST_F(GroundThatCanShowTest, ReachesPastSeenGroundByTheTallestThingAndTheLead) {
	using assets::parts_fixtures::block;
	writeDef("Mast", "<parts>" + block("mast", -0.3F, -0.3F, 0.3F, 0.3F, 0.0F, 18.0F) + "</parts><placements>" + assets::parts_fixtures::place("mast") + "</placements>");
	ASSERT_NE(load("Mast"), nullptr);
	ASSERT_NE(assets::AssetRegistry::Get().templateId("Mast", {}), 0U);
	const double tallest = static_cast<double>(assets::AssetRegistry::Get().maxReachMeters());
	ASSERT_GT(tallest, 4.0);

	constexpr double kSeenMeters = 150.0;
	const auto		 canShow = worldview::groundThatCanShow(kLanding, static_cast<float>(kSeenMeters), kPixelsPerMeter);
	const auto		 showsAt = [&](double meters) {
		  geometry::globe::SpaceBox box =
			  geometry::globe::boxAt(world::WorldGrid::active().planet(), geometry::globe::directionOf(kLanding.place()));
		  box.low.x += std::llround(meters * 1000.0);
		  box.high.x += std::llround(meters * 1000.0);
		  return canShow.lasting(box);
	};
	const double reach = kSeenMeters + tallest + worldview::kSeenLeadMeters;
	EXPECT_TRUE(showsAt(reach));
	EXPECT_FALSE(showsAt(reach + 1.0));
}

// The boxes seen ground is noted by stop at planes across the planet's own axes. 26.7 km from a pole the ground meets one so
// nearly level that a tenth of a millimetre of its height is 25 mm of its length, and the draw bound leaves no gap there,
// though more is seen to one side of the plane than to the other and the boxes' middles lie apart.
TEST_F(VisibilityCoverTest, DrawBoundHasNoGapWhereTheGroundIsNearlyLevelWithABoxsEnd) {
	constexpr float				   kClosePixelsPerMeter = 400.0F;
	const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
	const auto					   radius = static_cast<double>(planet.radiusMillimeters());
	constexpr auto				   kBox = static_cast<double>(geometry::globe::SeenGround::kCellMillimeters);
	const double				   latitude = std::asin(std::floor(radius / kBox) * kBox / radius) * 180.0 / std::numbers::pi;
	for (int longitude = 5; longitude < 360; longitude += 30) {
		const world::WorldPoint middle = geometry::globe::placeAtLatitudeLongitude(planet, latitude, longitude);
		visibility.revealLanding(middle, 3.0F);
		visibility.revealLanding(middle + glm::vec2(0.0F, 25.0F), 20.0F);
		camera.setCenter(middle);
		const assets::RenderFrame frame(camera, kViewportWidth, kViewportHeight, kClosePixelsPerMeter);
		const assets::DrawBound	  bound = worldview::coverDrawBound(world, frame);
		int						  left = 0;
		for (int step = -300; step <= 300; ++step) {
			const glm::vec2 at = frame.meters(middle) + glm::vec2(0.0F, 0.002F * static_cast<float>(step));
			left += bound.meets({at.x, at.x, at.y, at.y}) ? 0 : 1;
		}
		EXPECT_EQ(left, 0) << "of 601 points, 2 mm apart, at longitude " << longitude;
	}
}

namespace {

	// The cover as GL draws it over white.
	class VisibilityCoverPixelsTest : public VisibilityCoverTest {
	  protected:
		static constexpr int kSide = 640;

		void SetUp() override {
			failure = worldsim::test::startGlfw();
			if (failure.empty()) {
				window = worldsim::test::createHiddenWindow(64, "visibility-cover-test", failure);
			}
			if (window != nullptr) {
				glfwMakeContextCurrent(window);
				std::unique_ptr<cedar::backend::gl::GLBackend> backend = cedar::backend::gl::GLBackend::create();
				ok = backend != nullptr;
				failure = ok ? "" : "GLBackend::create failed";
				if (ok) {
					cedar::Primitives::init(std::move(backend), base_shader::source());
				}
			}
			SKIP_OR_FAIL_WITHOUT_GL(*this);
			vision.setUpdateInterval(1);
			camera.setZoom(1.0F);
		}
		void TearDown() override {
			if (ok) {
				VisibilityCoverTest::TearDown();
			}
			if (window != nullptr) {
				glfwDestroyWindow(window);
			}
		}

		std::vector<std::uint8_t> drawn(float pixelsPerMeter, worldview::WallLook look = worldview::WallLook::FullHeight) {
			worldview::test::showNow(world, movers);
			cedar::RenderTarget target =
				cedar::RenderTarget::create(kSide, kSide, cedar::TextureFormat::Rgba8, cedar::RenderTarget::Attachments::ColourAndStencil);
			target.begin();
			cedar::Primitives::setViewport(kSide, kSide);
			runsMade = 0;
			piecesMade = 0;
			do {
				cedar::Primitives::clear(cedar::Color::white());
				cedar::Primitives::beginFrame();
				cover->render(world, movers, camera, kSide, kSide, pixelsPerMeter, 1.0F / 60.0F, look);
				cedar::Primitives::endFrame();
				runsMade += cover->counts().wallRuns;
				piecesMade += cover->counts().wallPieces;
			} while (cover->seenFeather().counts().cellsWaiting > 0);
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kSide) * kSide * 4);
			target.readPixels(pixels);
			target.end();
			return pixels;
		}

		// How many pixels were looked at of each kind.
		struct Told {
			int wrong = 0;
			int unseen = 0;
			int edge = 0;
			int deep = 0;
			int strays = 0;
		};
		// Every tenth pixel each way against the ground it is on, and every pixel lit beside a dark one, which seen ground a
		// feather's quarter from the edge is.
		Told tell(float pixelsPerMeter) {
			const std::vector<std::uint8_t> pixels = drawn(pixelsPerMeter);
			const assets::RenderFrame		renderFrame(camera, kSide, kSide, pixelsPerMeter);
			const assets::DrawBound			bound = worldview::coverDrawBound(world, renderFrame);
			const double					pixel = 1.0 / static_cast<double>(pixelsPerMeter);
			const double					feather = static_cast<double>(vision.sightTunables().sightFeatherMm) * 0.001;
			const auto						seenRound = [&](world::WorldPoint place, double radius) {
				 int seen = 0;
				 for (int step = 0; step < kSteps; ++step) {
					 const double angle = 2.0 * std::numbers::pi * step / kSteps;
					 seen += visibility.isSeen(place + glm::dvec2(std::cos(angle), std::sin(angle)) * radius) ? 1 : 0;
				 }
				 return seen;
			};
			const auto fromMiddle = [&](int x, int y) {
				return (glm::dvec2(x, y) + 0.5 - kSide * 0.5) * pixel;
			};
			const auto lightAt = [&](int x, int y) {
				return int{pixels[(static_cast<std::size_t>(kSide - 1 - y) * kSide + x) * 4]};
			};
			constexpr int kQuarterIn = 85; // a quarter of the fade in, a quarter of the light
			Told		  told;
			for (int y = 5; y < kSide; y += 10) {
				for (int x = 5; x < kSide; x += 10) {
					const world::WorldPoint place = camera.ground().placeFromMiddle(fromMiddle(x, y));
					const int				light = lightAt(x, y);
					const bool				seen = visibility.isSeen(place);
					bool					right = true;
					if (!seen && seenRound(place, 1.5 * pixel) == 0) {
						right = light <= 2;
						++told.unseen;
					} else if (seen && seenRound(place, 1.1 * feather + 1.5 * pixel) == kSteps) {
						const glm::vec2 at = renderFrame.meters(camera.center()) + glm::vec2(fromMiddle(x, y));
						right = light >= 125 && bound.meets({at.x, at.x, at.y, at.y}); // half the light, or all of it in sight
						++told.deep;
					} else if (seen && seenRound(place, 0.25 * feather) < kSteps) {
						right = light <= kQuarterIn;
						++told.edge;
					}
					if (!right && told.wrong++ < 5) {
						ADD_FAILURE() << "light " << light << " at " << x << ", " << y << (seen ? ", seen" : ", unseen");
					}
				}
			}
			for (int y = 1; y + 1 < kSide; ++y) {
				for (int x = 1; x + 1 < kSide; ++x) {
					if (lightAt(x, y) <= kQuarterIn ||
						std::min({lightAt(x - 1, y), lightAt(x + 1, y), lightAt(x, y - 1), lightAt(x, y + 1)}) > kQuarterIn) {
						continue;
					}
					const world::WorldPoint place = camera.ground().placeFromMiddle(fromMiddle(x, y));
					told.strays += !visibility.isSeen(place) || seenRound(place, 0.2 * feather) < kSteps ? 1 : 0;
				}
			}
			EXPECT_EQ(told.wrong, 0);
			EXPECT_EQ(told.strays, 0) << "lit pixels at the seen edge";
			return told;
		}

		// A built wall through the points, in millimetres from the landing; its segments.
		std::vector<construction::SegmentId> buildWall(
			std::span<const Vec2i64> points, const std::string& thickness = "Standard", construction::FoundationId foundation = construction::kInvalidFoundation
		) {
			std::vector<construction::SegmentId> segments;
			for (std::size_t side = 0; side + 1 < points.size(); ++side) {
				const auto built = walls.commitSegment(
					world::Frame::at(kLanding), points[side], points[side + 1], "Wood", thickness, foundation, walls.version()
				);
				EXPECT_TRUE(built.ok());
				for (const construction::SegmentId segment : built.createdSegments) {
					walls.setSegmentState(segment, construction::FoundationState::Built);
					segments.push_back(segment);
				}
			}
			return segments;
		}
		void startWalls() {
			const std::filesystem::path config = test_support::repoRoot() / "assets" / "config";
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((config / "construction").string()));
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(config, assets::kViewConfigFile));
			vision.setConstructionWorld(&walls);
			visibility.setConstructionWorld(&walls);
			camera.setCenter(kLanding);
			visibility.revealLanding(kLanding, 60.0F);
		}

		static constexpr int kSteps = 12;

		construction::ConstructionWorld walls;
		std::size_t runsMade = 0; // of walls, and pieces of them, by the last drawn()
		std::size_t piecesMade = 0;
		GLFWwindow* window = nullptr;
		bool		ok = false;
		std::string failure;
	};

} // namespace

// The landing and an open leg beside it, at the zooms the game has.
TEST_F(VisibilityCoverPixelsTest, TheSeenEdgeIsDrawnWhereItIs) {
	visibility.revealLanding(kLanding + glm::dvec2(14.0, 9.0), 30.0F);
	walk(addColonist({-17.0F, -5.0F}), {-20.0F, -5.0F}, 0.5F);
	camera.setCenter(kLanding + glm::dvec2(-4.0, 3.0));
	for (const float pixelsPerMeter : {4.0F, 6.0F, 9.7F}) {
		SCOPED_TRACE(pixelsPerMeter);
		const Told told = tell(pixelsPerMeter);
		ASSERT_EQ(cover->layers().pendingShapes, 1U);
		EXPECT_GT(told.unseen, 100);
		EXPECT_GT(told.edge, 10);
		EXPECT_GT(told.deep, 500);
	}
}

// Seen ground out of sight is as dim with a tall body in sight as with none, and the body is lit whole.
TEST_F(VisibilityCoverPixelsTest, SeenGroundIsDimWithATallBodyInSight) {
	constexpr float kScale = 6.0F;
	registerTrunk();
	camera.setCenter(kLanding);
	visibility.revealLanding(kLanding, 60.0F);
	const ecs::EntityID colonist = addColonist({0.0F, 0.0F});
	world.update(0.016F);
	const auto lightAt = [](const std::vector<std::uint8_t>& pixels, glm::vec2 meters) {
		const glm::ivec2 at(glm::vec2(kSide * 0.5F) + meters * kScale);
		return int{pixels[(static_cast<std::size_t>(kSide - 1 - at.y) * kSide + static_cast<std::size_t>(at.x)) * 4]};
	};
	const glm::vec2					outOfSight{0.0F, 45.0F};
	const std::vector<std::uint8_t> open = drawn(kScale);
	const int						dim = lightAt(open, outOfSight);
	ASSERT_LT(dim, 200);
	ASSERT_EQ(lightAt(open, {5.0F, 0.0F}), 255);

	place({5.0F, 0.0F}, 1.2F);
	world.update(0.016F);
	ASSERT_EQ(vision.sightBodies(colonist)->bodies->size(), 1U);
	const std::vector<std::uint8_t> shadowed = drawn(kScale);
	EXPECT_EQ(lightAt(shadowed, outOfSight), dim);
	EXPECT_EQ(lightAt(shadowed, {12.0F, 0.0F}), dim) << "behind it";
	EXPECT_EQ(lightAt(shadowed, {5.0F, 0.0F}), 255) << "on it";
	EXPECT_EQ(lightAt(shadowed, {-5.0F, 0.0F}), 255) << "the other way";
}

// A room 6 m by 4 m whose south wall, drawn over the floor behind it, has a window: the wall is lit or dark as one, from
// its foot to the top it is drawn at, by who sees it from which side, and the window is lit from inside too.
TEST_F(VisibilityCoverPixelsTest, AWallsFaceIsLitOrDarkAsOne) {
	startWalls();
	const std::vector<construction::SegmentId> built =
		buildWall(std::array<Vec2i64, 5>{{{-3000, 0}, {3000, 0}, {3000, -4000}, {-3000, -4000}, {-3000, 0}}});
	const construction::OpeningId window = walls.addOpening(built.front(), 0.5F, "Window", "Wood", "Regular");
	ASSERT_TRUE(walls.setOpeningState(window, construction::FoundationState::Built));
	constexpr float kScale = 60.0F;
	std::vector<std::uint8_t> pixels;
	const auto				  draw = [&] {
		   world.update(0.016F);
		   world.update(0.016F);
		   pixels = drawn(kScale);
	};
	const auto lightAt = [&pixels](glm::vec2 meters) {
		const glm::ivec2 at(glm::vec2(kSide * 0.5F) + meters * kScale);
		return int{pixels[(static_cast<std::size_t>(kSide - 1 - at.y) * kSide + static_cast<std::size_t>(at.x)) * 4]};
	};
	constexpr std::array kUpTheFace{0.0F, -0.2F, -0.45F, -0.7F};

	const ecs::EntityID inside = addColonist({0.0F, -2.0F});
	draw();
	const int dim = lightAt({3.8F, 1.0F});
	ASSERT_LT(dim, 200) << "the ground beside the house";
	EXPECT_EQ(cover->tintShape().walls, 8U) << "four walls and four corners";
	EXPECT_EQ(lightAt({1.0F, -1.2F}), 255) << "the floor";
	EXPECT_EQ(lightAt({1.0F, -0.87F}), 255) << "the wall's top";
	for (const float up : kUpTheFace) {
		EXPECT_EQ(lightAt({1.0F, up}), dim) << "its face, from inside alone, at " << up;
	}
	EXPECT_EQ(lightAt({0.0F, -0.45F}), 255) << "the window's glass";
	EXPECT_EQ(lightAt({0.0F, 0.0F}), dim) << "the wall under it";
	EXPECT_EQ(lightAt({0.0F, 0.6F}), 255) << "the ground seen through it";

	ecs::setPosition(world, inside, kLanding + glm::vec2(0.05F, -2.0F));
	draw();
	EXPECT_GT(cover->counts().wallReadings, 0U) << "a step, which leaves every wall as lit as it was,";
	EXPECT_EQ(cover->counts().wallPieces, 0U) << "builds none of them again";

	const ecs::EntityID outside = addColonist({0.0F, 3.0F});
	draw();
	for (const float up : kUpTheFace) {
		EXPECT_EQ(lightAt({1.0F, up}), 255) << "its face, from both sides, at " << up;
	}

	world.destroyEntity(inside);
	draw();
	for (const float up : kUpTheFace) {
		EXPECT_EQ(lightAt({1.0F, up}), 255) << "its face, from outside alone, at " << up;
	}
	EXPECT_EQ(lightAt({1.0F, -0.87F}), 255) << "its top";
	EXPECT_EQ(lightAt({1.0F, -1.2F}), dim) << "the floor just past its top";

	world.destroyEntity(outside);
	draw();
	EXPECT_EQ(lightAt({1.0F, -0.45F}), dim) << "with nobody left to see it";

	addColonist({0.0F, 3.0F});
	world.update(0.016F);
	for (const construction::SegmentId wall : built) {
		ASSERT_TRUE(walls.removeSegment(wall));
	}
	drawn(kScale);
	EXPECT_EQ(cover->tintShape().walls, 0U) << "every wall he last saw gone before the first frame that draws them";
	assets::ConstructionRegistry::Get().clear();
}

// A room 6 m by 4 m with a door in its south wall and a colonist inside: the outer face of the doorway is dark as the wall
// round it while the door shows shut, and lit up to the door's head while it shows open. That takes none of the walls apart
// again, and a door out of the view, opened before somebody else, draws nothing here again.
TEST_F(VisibilityCoverPixelsTest, ADoorwayIsLitWhileItsDoorShowsOpen) {
	startWalls();
	world.registerSystem<ecs::DoorSystem>().setConstructionWorld(&walls);
	const auto roomAt = [&](std::int64_t x) {
		const std::vector<construction::SegmentId> built =
			buildWall(std::array<Vec2i64, 5>{{{x - 3000, 0}, {x + 3000, 0}, {x + 3000, -4000}, {x - 3000, -4000}, {x - 3000, 0}}});
		const construction::OpeningId door = walls.addOpening(built.front(), 0.5F, "Door", "Wood", "Regular");
		EXPECT_TRUE(walls.setOpeningState(door, construction::FoundationState::Built));
		return door;
	};
	const construction::OpeningId door = roomAt(0);
	const construction::OpeningId farDoor = roomAt(50000);
	addColonist({0.0F, -2.0F});
	addColonist({50.0F, -2.0F});

	constexpr float			  kScale = 60.0F;
	std::vector<std::uint8_t> pixels;
	const auto				  draw = [&] {
		   world.update(0.016F);
		   world.update(0.016F);
		   pixels = drawn(kScale);
	};
	const auto turn = [&](construction::OpeningId which, bool open) {
		ASSERT_TRUE(walls.setDoorSetting(which, open ? construction::DoorSetting::AlwaysOpen : construction::DoorSetting::LockedClosed));
		draw();
		ASSERT_EQ(ecs::PlayerVisibilitySystem::showsDoorOpen(world, which), open);
	};
	const auto lightAt = [&pixels](glm::dvec2 meters) {
		const glm::ivec2 at(glm::dvec2(kSide * 0.5) + meters * static_cast<double>(kScale));
		return int{pixels[(static_cast<std::size_t>(kSide - 1 - at.y) * kSide + static_cast<std::size_t>(at.x)) * 4]};
	};
	const double wallHeight = static_cast<double>(assets::ConstructionRegistry::Get().constraints().wallHeightMeters);
	const double lift =
		static_cast<double>(worldview::wallLiftFor(worldview::WallLook::FullHeight, assets::GameViewConfig::Get().config())) * wallHeight;
	const double head = static_cast<double>(assets::ConstructionRegistry::Get().getOpeningType("Door")->headMeters) / wallHeight;
	ASSERT_LT(head, 0.9);
	const auto onFace = [&](double along, double share) {
		return lightAt({along, 0.08 - lift * share});
	};
	const auto expectDoorway = [&](int light) {
		for (const double along : {-0.35, 0.0, 0.35}) {
			for (const double share : {0.05, 0.4, head - 0.1}) {
				EXPECT_EQ(onFace(along, share), light) << along << " along, " << share << " up";
			}
		}
	};

	draw();
	const int dim = lightAt({3.8, 1.0});
	ASSERT_LT(dim, 200) << "the ground beside the house";
	EXPECT_EQ(cover->colonists().size(), 1U) << "the other is out of the view";
	EXPECT_EQ(runsMade, 2U) << "both rooms, one structure being all that stands within 64 m";
	expectDoorway(dim);

	ASSERT_NO_FATAL_FAILURE(turn(door, true));
	EXPECT_EQ(runsMade, 0U);
	EXPECT_GT(piecesMade, 0U);
	expectDoorway(255);
	EXPECT_EQ(onFace(0.0, 0.93), dim) << "the wall over it";
	EXPECT_EQ(onFace(1.0, 0.4), dim) << "the wall beside it";

	for (int settle = 0; settle < 20 && piecesMade > 0; ++settle) {
		draw();
	}
	ASSERT_EQ(piecesMade, 0U);
	const std::uint64_t before = visibility.doorsSeenRevision();
	ASSERT_NO_FATAL_FAILURE(turn(farDoor, true));
	ASSERT_GT(visibility.doorsSeenRevision(), before);
	EXPECT_EQ(runsMade, 0U);
	EXPECT_EQ(piecesMade, 0U);

	ASSERT_NO_FATAL_FAILURE(turn(door, false));
	EXPECT_EQ(runsMade, 0U);
	EXPECT_GT(piecesMade, 0U);
	expectDoorway(dim);
	assets::ConstructionRegistry::Get().clear();
}

// Rooms turned to the screen, with sharp corners, with a wall ending on another, and with a few millimetres between their walls,
// and thick walls meeting thin ones, seen from inside and all round, full height and short: no pixel of their walls is dark, at a
// corner, along a foot, or where two pieces meet.
TEST_F(VisibilityCoverPixelsTest, NothingOfAWallSeenFromEverySideIsDark) {
	startWalls();
	struct Plan {
		const char*						  name;
		std::vector<std::vector<Vec2i64>> walls;
		std::vector<glm::vec2>			  inside;
		std::vector<std::string>		  thicknesses = {}; // Standard where it names none
		std::vector<std::vector<Vec2i64>> foundations = {}; // the one each wall is on, where they are on any
	};
	const auto turnedRoom = [](double degrees) {
		const double		 angle = degrees * std::numbers::pi / 180.0;
		std::vector<Vec2i64> room;
		for (const glm::dvec2 corner : {glm::dvec2{-2000, -1500}, {2000, -1500}, {2000, 1500}, {-2000, 1500}, {-2000, -1500}}) {
			room.emplace_back(
				std::llround(corner.x * std::cos(angle) - corner.y * std::sin(angle)), std::llround(corner.x * std::sin(angle) + corner.y * std::cos(angle))
			);
		}
		return room;
	};
	std::vector<Plan> plans;
	for (const double degrees : {0.0, 7.0, 13.0, 20.0, 45.0, 88.0}) {
		plans.push_back({.name = "a room", .walls = {turnedRoom(degrees)}, .inside = {{0.0F, 0.0F}}});
	}
	plans.push_back({.name = "a triangle", .walls = {{{-2200, -1500}, {2200, -1500}, {0, 2300}, {-2200, -1500}}}, .inside = {{0.0F, 0.0F}}});
	plans.push_back({.name = "a triangle point up", .walls = {{{-2200, 1500}, {2200, 1500}, {0, -2300}, {-2200, 1500}}}, .inside = {{0.0F, 0.0F}}});
	plans.push_back({.name = "a sharp triangle", .walls = {{{-2600, 300}, {2400, 1500}, {2000, -1500}, {-2600, 300}}}, .inside = {{1.0F, 0.0F}}});
	plans.push_back({.name = "a turned triangle", .walls = {{{-2506, -27}, {1334, 2121}, {1101, -1970}, {-2506, -27}}}, .inside = {{0.0F, 0.0F}}});
	plans.push_back({.name = "a triangle nearly on its side", .walls = {{{-907, -2336}, {-1473, 2028}, {2238, 291}, {-907, -2336}}}, .inside = {{0.0F, 0.0F}}});
	for (const std::int64_t slant : {100, 200, 300, 900, 1500}) {
		plans.push_back(
			{.name = "two rooms",
			 .walls = {{{-2500, -1500}, {2500, -1500}, {2500, 1500}, {-2500, 1500}, {-2500, -1500}}, {{slant, -1500}, {-slant, 1500}}},
			 .inside = {{-1.8F, 0.0F}, {1.8F, 0.0F}}}
		);
	}
	const auto turnedWall = [](std::vector<Vec2i64> wall, double degrees) {
		const double angle = degrees * std::numbers::pi / 180.0;
		for (Vec2i64& point : wall) {
			const glm::dvec2 at(static_cast<double>(point.x), static_cast<double>(point.y));
			point = {std::llround(at.x * std::cos(angle) - at.y * std::sin(angle)), std::llround(at.x * std::sin(angle) + at.y * std::cos(angle))};
		}
		return wall;
	};
	for (const double degrees : {0.0, 20.0, 90.0, 110.0, 160.0, 180.0, 255.0}) {
		const auto mixed = [&](const char* name, std::vector<Vec2i64> heavy, std::vector<Vec2i64> light) {
			plans.push_back(
				{.name = name,
				 .walls = {turnedWall(std::move(heavy), degrees), turnedWall(std::move(light), degrees)},
				 .inside = {},
				 .thicknesses = {"Heavy", "Light"}}
			);
		};
		mixed("thick straight into thin", {{-2000, 0}, {0, 0}}, {{0, 0}, {2000, 0}});
		mixed("thick bending a little into thin", {{-2000, 0}, {0, 0}}, {{0, 0}, {1992, 174}});
		mixed("thick bending into thin", {{-2000, 0}, {0, 0}}, {{0, 0}, {1956, 416}});
		mixed("a thick and a thin corner", {{-2000, 0}, {0, 0}}, {{0, 0}, {0, 2000}});
		mixed("a thick wall on a thin", {{0, 0}, {0, 2000}}, {{-2000, 0}, {2000, 0}});
		mixed("a thin wall on a thick", {{-2000, 0}, {2000, 0}}, {{0, 0}, {0, 2000}});
	}
	const auto towards = [](double degrees, double millimeters) {
		const double angle = degrees * std::numbers::pi / 180.0;
		return std::vector<Vec2i64>{{0, 0}, {std::llround(millimeters * std::cos(angle)), std::llround(millimeters * std::sin(angle))}};
	};
	for (const double degrees : {0.0, 30.0, 90.0, 160.0, 200.0, 270.0}) {
		plans.push_back(
			{.name = "thick becoming thin at a T",
			 .walls = {towards(degrees, 2000.0), towards(degrees + 180.0, 2000.0), towards(degrees + 90.0, 1500.0)},
			 .inside = {},
			 .thicknesses = {"Heavy", "Light", "Light"}}
		);
		plans.push_back(
			{.name = "four walls crossing at a skew",
			 .walls = {towards(degrees + 40.0, 2000.0), towards(degrees + 110.0, 2000.0), towards(degrees + 220.0, 2000.0), towards(degrees + 290.0, 2000.0)},
			 .inside = {},
			 .thicknesses = {"Light", "Standard", "Heavy", "Heavy"}}
		);
	}
	// Two rooms on foundations that touch, the one set along from the other: the seam between their walls is closed.
	struct Seam {
		double		along;
		double		degrees;
		const char* thickness;
		double		halfMm;
	};
	for (const Seam& seam : {Seam{0.0, 45.0, "Standard", 100.0}, {1300.0, 33.0, "Heavy", 150.0}}) {
		Plan plan{.name = "two rooms and a seam", .walls = {}, .inside = {}};
		for (const glm::dvec2 low : {glm::dvec2{-1500.0, -3000.0}, glm::dvec2{-1500.0 + seam.along, 0.0}}) {
			const auto room = [&](double inset) {
				const glm::dvec2 from = low + inset;
				const glm::dvec2 to = low + 3000.0 - inset;
				std::vector<Vec2i64> corners;
				for (const glm::dvec2 corner : {from, glm::dvec2{to.x, from.y}, to, glm::dvec2{from.x, to.y}, from}) {
					corners.emplace_back(std::llround(corner.x), std::llround(corner.y));
				}
				return turnedWall(std::move(corners), seam.degrees);
			};
			plan.walls.push_back(room(seam.halfMm + 2.0));
			plan.foundations.push_back(room(0.0));
			plan.foundations.back().pop_back();
			plan.thicknesses.emplace_back(seam.thickness);
			const Vec2i64 middle = turnedWall({{std::llround(low.x) + 1500, std::llround(low.y) + 1500}}, seam.degrees).front();
			plan.inside.push_back(glm::vec2(static_cast<float>(middle.x), static_cast<float>(middle.y)) * 0.001F);
		}
		plans.push_back(std::move(plan));
	}
	for (const glm::vec2 round : {glm::vec2{6.0F, 6.0F}, {-6.0F, 6.0F}, {6.0F, -6.0F}, {-6.0F, -6.0F}, {0.0F, 7.0F}, {0.0F, -7.0F}, {7.0F, 0.0F}, {-7.0F, 0.0F}}) {
		addColonist(round);
	}
	constexpr float kScale = 80.0F;
	for (const Plan& plan : plans) {
		std::vector<ecs::EntityID> insiders;
		std::vector<construction::FoundationId> foundations;
		for (const std::vector<Vec2i64>& outline : plan.foundations) {
			const auto foundation = walls.commitFoundation(world::Frame::at(kLanding), geometry::Ring(outline.begin(), outline.end()), "Wood");
			ASSERT_TRUE(foundation.ok());
			walls.setState(foundation.id, construction::FoundationState::Built);
			foundations.push_back(foundation.id);
		}
		for (std::size_t wall = 0; wall < plan.walls.size(); ++wall) {
			buildWall(
				plan.walls[wall], wall < plan.thicknesses.size() ? plan.thicknesses[wall] : "Standard",
				foundations.empty() ? construction::kInvalidFoundation : foundations[wall]
			);
		}
		for (const glm::vec2 at : plan.inside) {
			insiders.push_back(addColonist(at));
		}
		world.update(0.016F);
		world.update(0.016F);
		for (const worldview::WallLook look : {worldview::WallLook::FullHeight, worldview::WallLook::ShortWalls}) {
			const std::string				which = std::string(plan.name) + (look == worldview::WallLook::ShortWalls ? ", short" : ", full height");
			const std::vector<std::uint8_t> pixels = drawn(kScale, look);
			int								dark = 0;
			for (int y = 0; y < kSide; ++y) {
				for (int x = 0; x < kSide; ++x) {
					const int light = pixels[(static_cast<std::size_t>(kSide - 1 - y) * kSide + static_cast<std::size_t>(x)) * 4];
					if (light < 253 && dark++ < 4) {
						ADD_FAILURE() << which << ", from " << plan.walls[0][0].x << ", " << plan.walls[0][0].y << ": light " << light << " at "
									  << (x - kSide / 2) / kScale << ", " << (y - kSide / 2) / kScale;
					}
				}
			}
			EXPECT_EQ(dark, 0) << which << ", from " << plan.walls[0][0].x << ", " << plan.walls[0][0].y;
		}
		for (const ecs::EntityID insider : insiders) {
			world.destroyEntity(insider);
		}
		while (!walls.segments().empty()) {
			ASSERT_TRUE(walls.removeSegment(walls.segments().back().id));
		}
		for (const construction::FoundationId foundation : foundations) {
			walls.removeFoundation(foundation);
		}
	}
	assets::ConstructionRegistry::Get().clear();
}

// A short thick wall running straight on into a longer thin one, seen from the north alone: the walls and what they hide are dark,
// and nothing of the ground he sees past their ends.
TEST_F(VisibilityCoverPixelsTest, AWallsDarkSideEndsWhereTheWallDoes) {
	startWalls();
	const glm::dvec2 along{std::cos(20.0 * std::numbers::pi / 180.0), std::sin(20.0 * std::numbers::pi / 180.0)};
	const auto		 end = [along](double millimeters) {
		  return Vec2i64{std::llround(along.x * millimeters), std::llround(along.y * millimeters)};
	};
	buildWall(std::array<Vec2i64, 2>{{{0, 0}, end(-800.0)}}, "Heavy");
	buildWall(std::array<Vec2i64, 2>{{{0, 0}, end(1700.0)}}, "Light");
	addColonist({0.3F, -8.0F});
	world.update(0.016F);
	world.update(0.016F);
	constexpr float kScale = 80.0F;
	for (const worldview::WallLook look : {worldview::WallLook::FullHeight, worldview::WallLook::ShortWalls}) {
		const std::vector<std::uint8_t> pixels = drawn(kScale, look);
		const auto						lightAt = [&pixels](glm::dvec2 meters) {
			 const glm::ivec2 at(glm::dvec2(kSide * 0.5) + meters * static_cast<double>(kScale));
			 return int{pixels[(static_cast<std::size_t>(kSide - 1 - at.y) * kSide + static_cast<std::size_t>(at.x)) * 4]};
		};
		EXPECT_LT(lightAt({0.0, 0.0}), 200) << "their south face";
		int dark = 0;
		// Clear of the thick wall's end and of all that is behind it, and as far to the other side.
		for (double x = -3.9; x < 3.9; x += 0.0125) {
			for (double y = -3.9; y < 3.9; y += 0.0125) {
				const bool isPastTheWest = x < -1.0 && y < -0.35;
				const bool isPastTheEast = x > 1.75 && y < 0.5;
				if ((isPastTheWest || isPastTheEast) && lightAt({x, y}) < 253 && dark++ < 4) {
					ADD_FAILURE() << "light " << lightAt({x, y}) << " at " << x << ", " << y;
				}
			}
		}
		EXPECT_EQ(dark, 0) << (look == worldview::WallLook::ShortWalls ? "short" : "full height");
	}
	assets::ConstructionRegistry::Get().clear();
}

// A house of two rooms with a colonist in the west one: the outer face of the south wall, which nobody sees, is dark along both
// rooms, where it is drawn over the floor he sees too.
TEST_F(VisibilityCoverPixelsTest, AnUnseenWallOverLitGroundIsDark) {
	startWalls();
	constexpr float kScale = 80.0F;
	for (const double degrees : {0.0, 20.0, -30.0}) {
		const double angle = degrees * std::numbers::pi / 180.0;
		const auto	 turned = [angle](glm::dvec2 meters) {
			  return glm::dvec2(meters.x * std::cos(angle) - meters.y * std::sin(angle), meters.x * std::sin(angle) + meters.y * std::cos(angle));
		};
		const auto build = [&](std::vector<glm::dvec2> points, const std::string& thickness) {
			std::vector<Vec2i64> corners;
			for (const glm::dvec2 point : points) {
				const glm::dvec2 at = turned(point) * 1000.0;
				corners.emplace_back(std::llround(at.x), std::llround(at.y));
			}
			buildWall(corners, thickness);
		};
		build({{-3.4, 0.0}, {-3.4, -4.2}, {3.4, -4.2}, {3.4, 0.0}}, "Light");
		build({{3.4, 0.0}, {-3.4, 0.0}}, "Heavy");
		build({{0.5, 0.0}, {0.5, -4.2}}, "Light");
		const ecs::EntityID inside = addColonist(glm::vec2(turned({-1.5, -2.4})));
		world.update(0.016F);
		world.update(0.016F);
		const std::vector<std::uint8_t> pixels = drawn(kScale);
		const double liftMeters = static_cast<double>(worldview::wallLiftFor(worldview::WallLook::FullHeight, assets::GameViewConfig::Get().config())) *
								  static_cast<double>(assets::ConstructionRegistry::Get().constraints().wallHeightMeters);
		int			 lit = 0;
		for (double along = -2.8; along <= 2.8; along += 0.0125) {
			for (double up = 0.08; up < 0.95; up += 0.03) {
				const glm::ivec2 at(glm::dvec2(kSide * 0.5) + (turned({along, 0.15 - 0.06 * up}) - glm::dvec2(0.0, liftMeters * up)) * static_cast<double>(kScale));
				const int		 light = pixels[(static_cast<std::size_t>(kSide - 1 - at.y) * kSide + static_cast<std::size_t>(at.x)) * 4];
				if (light > 145 && lit++ < 4) {
					ADD_FAILURE() << "light " << light << " at " << along << " along, " << up << " up, turned by " << degrees;
				}
			}
		}
		EXPECT_EQ(lit, 0) << "turned by " << degrees;
		world.destroyEntity(inside);
		while (!walls.segments().empty()) {
			ASSERT_TRUE(walls.removeSegment(walls.segments().back().id));
		}
	}
	assets::ConstructionRegistry::Get().clear();
}

// A room at the edge of the seen ground, with a wall running on from it out over ground nobody has seen: the wall is as black
// as that ground, though it is joined to walls the colonist inside sees.
TEST_F(VisibilityCoverPixelsTest, AnUnseenWallOverUnseenGroundIsHidden) {
	startWalls();
	buildWall(std::array<Vec2i64, 6>{{{59000, 0}, {59000, 2000}, {55000, 2000}, {55000, -2000}, {59000, -2000}, {59000, 0}}});
	buildWall(std::array<Vec2i64, 2>{{{59000, 0}, {63800, 0}}});
	addColonist({57.0F, 0.0F});
	camera.setCenter(kLanding + glm::dvec2(60.0, 0.0));
	world.update(0.016F);
	world.update(0.016F);
	constexpr float					kScale = 80.0F;
	const std::vector<std::uint8_t> pixels = drawn(kScale);
	const auto						pixelAt = [&](glm::dvec2 meters) {
		 const glm::ivec2 at(glm::dvec2(kSide * 0.5) + meters * static_cast<double>(kScale));
		 return std::span(pixels).subspan((static_cast<std::size_t>(kSide - 1 - at.y) * kSide + static_cast<std::size_t>(at.x)) * 4, 3);
	};
	ASSERT_GT(int{pixelAt({-3.0, 1.0})[0]}, 250) << "the room";
	EXPECT_LT(pixelAt({-0.6, 0.0})[0], 60) << "the wall over seen ground nobody sees, as dim as it";
	int shown = 0;
	for (double x = 1.5; x < 3.95; x += 0.0125) {
		for (double y = -2.0; y < 2.0; y += 0.0125) {
			shown += std::ranges::equal(pixelAt({x, y}), pixelAt({3.9, 3.9})) ? 0 : 1;
		}
	}
	EXPECT_EQ(shown, 0) << "pixels of the wall past the seen ground";
	assets::ConstructionRegistry::Get().clear();
}

// Seen ground far off the middle of a wide view, where each piece stands turned as its own ground does.
TEST_F(VisibilityCoverPixelsTest, SeenGroundFarFromTheMiddleIsDrawn) {
	visibility.revealLanding(kLanding + glm::dvec2(430.0, 0.0), 60.0F);
	camera.setCenter(kLanding + glm::dvec2(-20.0, 480.0));
	EXPECT_GT(tell(kSide / 1120.0F).deep, 10);
}
