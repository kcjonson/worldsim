// The player visibility cover's logic, on the null backend but for the pixels at the end: the record split into meshes at
// the 16-bit index limit, uploaded only when its epoch moves, and the layers a frame gathers from
// the record's pending shapes and the colonists' sight.

#include "world/rendering/VisibilityCoverRenderer.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/RenderContext.h"

#include "BaseShader.h"
#include "world/rendering/GlTest.test.h"
#include <ecs/EntityPosition.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/backend/gl/GLBackend.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/resources/RenderTarget.h>

#include <ecs/World.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Location.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>
#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>
#include <nav/NavCoords.h>
#include <test-support/RepoRoot.h>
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
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>

namespace {

	using geometry::Vec2i64;
	using worldview::VisibilityCoverRenderer;

	constexpr int	kViewportWidth = 800;
	constexpr int	kViewportHeight = 600;
	constexpr float kPixelsPerMeter = 8.0F;

	// Places in these tests are metres from the landing.
	const world::WorldPoint kLanding = world::test::earthOrigin();

	// Triangles a metre wide along a row of one seen-box cell, from `origin`, wrapping back every 400 m so they stay in it.
	std::vector<vision::SeenArea::Triangle> triangleStrip(std::size_t count, Vec2i64 origin = {0, 0}) {
		std::vector<vision::SeenArea::Triangle> triangles;
		triangles.reserve(count);
		for (std::size_t index = 0; index < count; ++index) {
			const std::int64_t x = origin.x + (static_cast<std::int64_t>(index % 400) * 1000);
			const std::int64_t y = origin.y;
			triangles.push_back({.corners = {{Vec2i64{x, y}, Vec2i64{x + 1000, y}, Vec2i64{x, y + 1000}}}});
		}
		return triangles;
	}

	// A colony on the null backend: vision every frame, the landing round the origin, and the camera
	// over it at the game's default zoom.
	class VisibilityCoverTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
			cedar::Primitives::setViewport(kViewportWidth, kViewportHeight);
			vision.setUpdateInterval(1);
			visibility.revealLanding(kLanding + glm::vec2{0.0F, 0.0F}, 150.0F);
			camera.setCenter(kLanding + glm::vec2(0.0F, 0.0F));
		}

		void TearDown() override {
			cover.reset(); // its meshes go while the backend is there
			cedar::Primitives::shutdown();
		}

		ecs::EntityID addColonist(glm::vec2 at) {
			const ecs::EntityID colonist = world.createEntity();
			ecs::setPosition(world, colonist, kLanding + at);
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Test"});
			ecs::joinColony(world, colonist);
			world.addComponent<ecs::Memory>(colonist, ecs::Memory{});
			world.getComponent<ecs::Memory>(colonist)->owner = colonist;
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

		void frame() {
			cedar::Primitives::beginFrame();
			cover->render(world, camera, kViewportWidth, kViewportHeight, kPixelsPerMeter, 1.0F / 60.0F);
			cedar::Primitives::endFrame();
		}

		// A square trunk `sideMeters` wide round `centre`, placed long ago.
		void place(glm::vec2 centre, float sideMeters) {
			const Vec2i64	   middle = nav::sheetMillimeters(kLanding + centre);
			const std::int64_t half	  = std::llround(sideMeters * 500.0F);
			navigation.placedOccluders().add(
				nextRing++,
				{middle + Vec2i64{-half, -half}, middle + Vec2i64{half, -half}, middle + Vec2i64{half, half}, middle + Vec2i64{-half, half}},
				"Test_Trunk",
				-1000000000
			);
		}

		ecs::World								 world;
		ecs::TimeSystem& clock = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		ecs::VisionSystem&						 vision = world.registerSystem<ecs::VisionSystem>();
		ecs::NavigationSystem&					 navigation = world.registerSystem<ecs::NavigationSystem>();
		ecs::PlayerVisibilitySystem&			 visibility = world.registerSystem<ecs::PlayerVisibilitySystem>();
		geometry::nav::RingId					 nextRing = 1;
		world::WorldCamera						 camera;
		std::unique_ptr<VisibilityCoverRenderer> cover = std::make_unique<VisibilityCoverRenderer>();
	};

} // namespace

TEST(VisibilityCoverMeshes, SplitAtTheSixteenBitLimit) {
	constexpr std::size_t kTrianglesInOneMesh = worldview::kSeenMeshVertexLimit / 3;

	const std::vector<cedar::TessellatedMesh> whole = worldview::seenMeshes(triangleStrip(kTrianglesInOneMesh), {0, 0});
	ASSERT_EQ(whole.size(), 1U);
	EXPECT_EQ(whole[0].vertices.size(), worldview::kSeenMeshVertexLimit);

	const std::vector<vision::SeenArea::Triangle> triangles = triangleStrip((2 * kTrianglesInOneMesh) + 5);
	const std::vector<cedar::TessellatedMesh>	  split		= worldview::seenMeshes(triangles, {0, 0});
	ASSERT_EQ(split.size(), 3U);
	std::size_t triangleIndex = 0;
	for (const cedar::TessellatedMesh& mesh : split) {
		ASSERT_LE(mesh.vertices.size(), worldview::kSeenMeshVertexLimit);
		ASSERT_EQ(mesh.colors.size(), mesh.vertices.size());
		ASSERT_EQ(mesh.indices.size() % 3, 0U);
		for (std::size_t corner = 0; corner < mesh.indices.size(); ++corner) {
			ASSERT_LT(mesh.indices[corner], mesh.vertices.size());
			const Vec2i64&	expected = triangles[triangleIndex + (corner / 3)].corners[corner % 3];
			const glm::vec2 meters = mesh.vertices[mesh.indices[corner]];
			ASSERT_NEAR(meters.x, static_cast<float>(expected.x) / 1000.0F, 0.01F);
			ASSERT_NEAR(meters.y, static_cast<float>(expected.y) / 1000.0F, 0.01F);
		}
		triangleIndex += mesh.indices.size() / 3;
	}
	EXPECT_EQ(triangleIndex, triangles.size()) << "every triangle in exactly one mesh";
	EXPECT_TRUE(worldview::seenMeshes({}, {0, 0}).empty());
}

// Two triangles sharing an edge across a cell border, and across the split into two meshes, give the shared corners
// the same float in both: the record has no cracks to show unseen ground through. Far out, where a float metre is
// coarse, as near the anchor.
TEST(VisibilityCoverMeshes, SharedCornersRoundAlikeAcrossCellsAndMeshes) {
	constexpr std::int64_t kCell = vision::kSeenBoxCellMm;
	constexpr std::size_t  kTrianglesInOneMesh = worldview::kSeenMeshVertexLimit / 3;
	for (const Vec2i64 anchor : {Vec2i64{0, 0}, Vec2i64{6003 * kCell, -1998 * kCell}}) {
		// The shared edge runs from (cell - 0.333 m, 7.777 m) to (cell + 0.111 m, 9.999 m): odd millimetres either side
		// of the cell border, which rounding about two different anchors would put a hair apart.
		const Vec2i64 low = anchor + Vec2i64{kCell - 333, 7777};
		const Vec2i64 high = anchor + Vec2i64{kCell + 111, 9999};
		std::vector<vision::SeenArea::Triangle> triangles = triangleStrip(kTrianglesInOneMesh - 1, anchor + Vec2i64{-kCell, 0});
		triangles.push_back({.corners = {{low, high, anchor + Vec2i64{kCell - 5000, 9000}}}});	// the last of the first mesh, its first corner west of the border
		triangles.push_back({.corners = {{high, low, anchor + Vec2i64{kCell + 5000, 8000}}}});	// the first of the second, east of it

		const std::vector<cedar::TessellatedMesh> meshes = worldview::seenMeshes(triangles, anchor);
		ASSERT_EQ(meshes.size(), 2U);
		const cedar::TessellatedMesh& west = meshes[0];
		const cedar::TessellatedMesh& east = meshes[1];
		const std::size_t			  lastWest = west.indices.size() - 3;
		const glm::vec2				  westLow = west.vertices[west.indices[lastWest]];
		const glm::vec2				  westHigh = west.vertices[west.indices[lastWest + 1]];
		const glm::vec2				  eastHigh = east.vertices[east.indices[0]];
		const glm::vec2				  eastLow = east.vertices[east.indices[1]];
		EXPECT_EQ(std::bit_cast<std::uint64_t>(westLow), std::bit_cast<std::uint64_t>(eastLow)) << "anchor x " << anchor.x;
		EXPECT_EQ(std::bit_cast<std::uint64_t>(westHigh), std::bit_cast<std::uint64_t>(eastHigh)) << "anchor x " << anchor.x;
		EXPECT_NEAR(westLow.x, static_cast<float>(kCell - 333) / 1000.0F, 0.001F) << "metres from the one anchor";
	}
}

TEST_F(VisibilityCoverTest, UploadsOnlyWhenTheEpochMoves) {
	frame();
	EXPECT_EQ(cover->uploads(), 1U);
	EXPECT_EQ(cover->meshCount(), 1U) << "the landing, in one mesh";
	EXPECT_EQ(cover->meshAnchor(), (Vec2i64{0, 0})) << "about the camera's cell";
	frame();
	frame();
	EXPECT_EQ(cover->uploads(), 1U) << "the record did not change";

	const ecs::EntityID colonist = addColonist({140.0F, 0.0F});
	walk(colonist, {200.0F, 0.0F}, 0.1F);
	world.destroyEntity(colonist); // ends his leg, which is committed within the budget
	const std::uint64_t before = visibility.epoch();
	for (int tick = 0; tick < 10 && visibility.seenArea().shapesPending() > 0; ++tick) {
		world.update(0.016F);
	}
	ASSERT_NE(visibility.epoch(), before);
	frame();
	EXPECT_EQ(cover->uploads(), 2U);
	frame();
	EXPECT_EQ(cover->uploads(), 2U);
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

	// The bright disc is drawn round where he stands.
	const double drawnMm = static_cast<double>(vision::drawnVisibleRadiusMm(30000));
	for (const Vec2i64& point : *cover->colonists()[0].bright) {
		EXPECT_LE(std::hypot(static_cast<double>(point.x) - 5000.0, static_cast<double>(point.y)), drawnMm + 1.0);
	}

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
	EXPECT_EQ(cover->uploads(), 1U);
	EXPECT_EQ(cover->layers().brightShapes, 1U);
}

namespace {

	double greatestAt(const std::vector<worldview::ValueTriangle>& pieces, glm::dvec2 point) {
		double greatest = 0.0;
		for (const worldview::ValueTriangle& piece : pieces) {
			for (std::size_t corner = 1; corner + 1 < piece.points.size(); ++corner) {
				const glm::dvec2 origin = piece.points[0];
				const glm::dvec2 near	= piece.points[corner];
				const glm::dvec2 far	= piece.points[corner + 1];
				const double	 area	= (near.x - origin.x) * (far.y - origin.y) - (near.y - origin.y) * (far.x - origin.x);
				if (area == 0.0) {
					continue;
				}
				const double first	= ((near.x - point.x) * (far.y - point.y) - (near.y - point.y) * (far.x - point.x)) / area;
				const double second = ((far.x - point.x) * (origin.y - point.y) - (far.y - point.y) * (origin.x - point.x)) / area;
				const double third	= 1.0 - first - second;
				if (first >= -1e-9 && second >= -1e-9 && third >= -1e-9) {
					greatest = std::max(greatest, first * piece.values[0] + second * piece.values[corner] + third * piece.values[corner + 1]);
				}
			}
		}
		return greatest;
	}

	// The tint's value at a point by 7.4's rule over the frame's colonists: the least over them of 1
	// outside his bright shape and inside it the greatest of his pieces over 0.
	double tintAt(const VisibilityCoverRenderer& cover, glm::dvec2 millimetres) {
		double least = 1.0;
		for (const VisibilityCoverRenderer::ColonistCover& colonist : cover.colonists()) {
			const Vec2i64 point{std::llround(millimetres.x), std::llround(millimetres.y)};
			if (geometry::pointInPolygon(point, *colonist.bright) == geometry::PointInPolygon::Outside) {
				continue;
			}
			const glm::dvec2 anchor{static_cast<double>(colonist.featherAnchor.x), static_cast<double>(colonist.featherAnchor.y)};
			double			 darkness = greatestAt(*colonist.feather, millimetres - anchor);
			if (colonist.shadows != nullptr) {
				std::vector<worldview::ValueTriangle> soft;
				for (const worldview::DrawnShadows::Ring& ring : colonist.shadows->rings()) {
					soft.insert(soft.end(), ring.pieces.begin(), ring.pieces.end());
				}
				const Vec2i64	 origin = colonist.shadows->origin();
				const glm::dvec2 fromOrigin = millimetres - glm::dvec2{static_cast<double>(origin.x), static_cast<double>(origin.y)};
				darkness = std::max({darkness, greatestAt(soft, fromOrigin), greatestAt(colonist.shadows->bandPieces(), fromOrigin)});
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

	// Where a value drawn from his build's eye lies from where he stands, to the hundredth of a millimetre.
	void pushFrom(std::vector<std::int64_t>& out, glm::dvec2 point, glm::dvec2 anchor) {
		out.push_back(std::llround((point.x - anchor.x) * 100.0));
		out.push_back(std::llround((point.y - anchor.y) * 100.0));
	}

	void pushPieces(std::vector<std::int64_t>& out, const std::vector<worldview::ValueTriangle>& pieces, glm::dvec2 anchor) {
		out.push_back(static_cast<std::int64_t>(pieces.size()));
		for (const worldview::ValueTriangle& piece : pieces) {
			for (std::size_t corner = 0; corner < piece.points.size(); ++corner) {
				pushFrom(out, piece.points[corner], anchor);
				out.push_back(std::llround(static_cast<double>(piece.values[corner]) * 1.0e6));
			}
		}
	}

	// What a colonist's drawn shadows hold, frame by frame, measured from where he stands in his build's copy, as he
	// walks across the meridian at the west edge of column `column` on `sheet` past a wall and four trunks: east in
	// steps that rebuild his sight, across the line in steps too short to, on east, and back west over it.
	std::vector<std::int64_t> shadowsAcrossTheLine(const world::WorldGrid& sheet, std::int32_t column) {
		const world::WorldGrid::Scope grid{sheet};
		const world::test::TestPoints at{world::test::origin({world::Sheet::Main, column, 0})};
		construction::ConstructionWorld walls;
		const construction::SegmentCommitResult wall =
			walls.commitSegment(at(-1.5, 1.5), at(-0.6, 1.5), "Wood", "Standard", construction::kInvalidFoundation, walls.version());
		EXPECT_TRUE(wall.ok());
		for (const construction::SegmentId id : wall.createdSegments) {
			walls.setSegmentState(id, construction::FoundationState::Built);
		}
		ecs::World					 world;
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		ecs::VisionSystem&			 vision		= world.registerSystem<ecs::VisionSystem>();
		ecs::NavigationSystem&		 navigation = world.registerSystem<ecs::NavigationSystem>();
		ecs::PlayerVisibilitySystem& visibility = world.registerSystem<ecs::PlayerVisibilitySystem>();
		world::WorldCamera			 camera;
		VisibilityCoverRenderer		 cover;
		vision.setUpdateInterval(1);
		vision.setConstructionWorld(&walls);
		visibility.revealLanding(at(0.0, 0.0), 150.0F);
		camera.setCenter(at(0.0, 0.0));
		geometry::nav::RingId ring = 1;
		for (const glm::dvec2 centre : {glm::dvec2{0.8, 1.0}, glm::dvec2{-0.8, -1.0}, glm::dvec2{2.0, -1.5}, glm::dvec2{-2.0, -1.5}}) {
			const Vec2i64		   middle = nav::sheetMillimeters(at(centre.x, centre.y));
			constexpr std::int64_t kHalf  = 200;
			navigation.placedOccluders().add(
				ring++, {middle + Vec2i64{-kHalf, -kHalf}, middle + Vec2i64{kHalf, -kHalf}, middle + Vec2i64{kHalf, kHalf}, middle + Vec2i64{-kHalf, kHalf}},
				"Test_Trunk", -1000000000
			);
		}
		const ecs::EntityID colonist = world.createEntity();
		ecs::setPosition(world, colonist, at(-1.2, 0.0));
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Test"});
		ecs::joinColony(world, colonist);
		world.addComponent<ecs::Memory>(colonist, ecs::Memory{});
		world.getComponent<ecs::Memory>(colonist)->owner = colonist;

		std::vector<std::int64_t> held;
		const auto				  frame = [&](double x) {
			 ecs::setPosition(world, colonist, at(x, 0.0));
			 world.update(0.016F);
			 cedar::Primitives::beginFrame();
			 cover.render(world, camera, kViewportWidth, kViewportHeight, kPixelsPerMeter, 1.0F / 60.0F);
			 cedar::Primitives::endFrame();
			 const VisibilityCoverRenderer::ColonistCover*		 drawn	= cover.colonists().empty() ? nullptr : &cover.colonists().front();
			 const std::optional<ecs::VisionSystem::SightBodies> bodies = vision.sightBodies(colonist);
			 if (drawn == nullptr || drawn->shadows == nullptr || !bodies.has_value()) {
				 held.push_back(-1);
				 return;
			 }
			 const Vec2i64	  standing = vision::nearestCopy(vision::millimetersOf(at(x, 0.0)), bodies->eyeCentre);
			 const worldview::DrawnShadows& shadows = *drawn->shadows;
			 const Vec2i64					fromOrigin = standing - shadows.origin();
			 const glm::dvec2				anchor{static_cast<double>(fromOrigin.x), static_cast<double>(fromOrigin.y)};
			 held.push_back(static_cast<std::int64_t>(shadows.softBodyCount()));
			 for (const worldview::DrawnShadows::Ring& soft : shadows.rings()) {
				 pushPieces(held, soft.pieces, anchor);
			 }
			 pushPieces(held, shadows.bandPieces(), anchor);
			 for (const worldview::DrawnShadows::EdgeDrawn& edge : shadows.edges()) {
				 held.push_back(std::llround(edge.ease * 1.0e6));
				 pushFrom(held, edge.band.apex, anchor);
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
		return held;
	}

	class VisibilityCoverSeamTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
			cedar::Primitives::setViewport(kViewportWidth, kViewportHeight);
		}
		void TearDown() override {
			cedar::Primitives::shutdown();
			assets::ConstructionRegistry::Get().clear();
		}
	};

} // namespace

// His shadows are worked in his build's copy, where his bodies are, measured from his build's eye. Over the seam
// meridian, shuffling with his build still short of it and walking with builds on both sides of it, every soft piece,
// band, and running ease, measured from where he stands, is that of the same walk at the half-width line, where sheet
// millimetres do not jump; and so on a sheet the size of the planet, where the half-width line is some 1.4e10 mm out.
TEST_F(VisibilityCoverSeamTest, ShadowsCarryOnAcrossTheSeam) {
	const world::WorldGrid			small = world::test::smallWrappingSheet();
	const std::vector<std::int64_t> half = shadowsAcrossTheLine(small, world::test::kSmallSheetColumns / 2);
	ASSERT_FALSE(half.empty());
	EXPECT_EQ(std::ranges::count(half, -1), 0) << "a frame drew no shadows";

	constexpr std::int32_t kPlanetColumns = 55296;
	const world::WorldGrid planet		  = world::WorldGrid::wrappingSheet(kPlanetColumns, 20480);
	for (const auto& [sheet, column, where] : {
			 std::tuple{&small, std::int32_t{0}, "the small sheet's seam"},
			 std::tuple{&planet, std::int32_t{0}, "the planet's seam"},
			 std::tuple{&planet, kPlanetColumns / 2, "half the planet round"},
		 }) {
		const std::vector<std::int64_t> walk = shadowsAcrossTheLine(*sheet, column);
		ASSERT_EQ(walk.size(), half.size()) << where;
		const auto differ = std::ranges::mismatch(walk, half);
		EXPECT_EQ(differ.in1, walk.end()) << where << ": first difference at " << (differ.in1 - walk.begin());
	}
}

namespace {

	// The pieces of the union's boundary every cluster in view holds, sorted.
	std::vector<worldview::DirectedEdge> boundaryOf(const worldview::SeenFeather& feather) {
		std::vector<worldview::DirectedEdge> edges;
		for (const worldview::SeenFeather::Cluster* cluster : feather.clustersInView()) {
			edges.insert(edges.end(), cluster->boundary.begin(), cluster->boundary.end());
		}
		std::ranges::sort(edges, [](const worldview::DirectedEdge& first, const worldview::DirectedEdge& second) {
			return std::tie(first.first.x, first.first.y, first.second.x, first.second.y) <
				   std::tie(second.first.x, second.first.y, second.second.x, second.second.y);
		});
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
		frame();
		worldview::SeenFeather whole;
		std::vector<vision::SeenArea::Box> none;
		whole.update(visibility.seenArea(), none, {-400000, -400000}, {400000, 400000}, 1500);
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
	int rimMoves  = 0;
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

// The record is uploaded again about the camera's cell once the camera has gone kSeenMeshReanchorMm from its anchor, and
// not before.
TEST_F(VisibilityCoverTest, ReanchorsTheRecordWhenTheCameraGoesFar) {
	frame();
	ASSERT_EQ(cover->uploads(), 1U);
	const float reanchorMeters = static_cast<float>(worldview::kSeenMeshReanchorMm) / 1000.0F;
	camera.setCenter(kLanding + glm::vec2(reanchorMeters - 10.0F, 0.0F));
	frame();
	EXPECT_EQ(cover->uploads(), 1U) << "still within reach of the anchor";
	camera.setCenter(kLanding + glm::vec2(reanchorMeters + 10.0F, -3.0F));
	frame();
	EXPECT_EQ(cover->uploads(), 2U);
	EXPECT_EQ(cover->meshAnchor(), (Vec2i64{worldview::kSeenMeshReanchorMm, -vision::kSeenBoxCellMm}));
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
	const ecs::EntityID		stopper				= addColonist({-22.0F, -12.0F});
	constexpr int			kStopFrame			= 70;
	constexpr int			kStoppedMostFrames	= 30;
	int						stoppedBuiltFrame	= -1;
	constexpr std::size_t kOneRingMostPieces = 2500;
	constexpr int		  kFrames			 = 150;
	constexpr int		  kWarmFrames		 = 60;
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
			const Vec2i64 standingMm = nav::sheetMillimeters(world.getComponent<ecs::Location>(stopper)->point);
			for (const VisibilityCoverRenderer::ColonistCover& colonist : cover->colonists()) {
				if (colonist.colonist != stopper) {
					continue;
				}
				const Vec2i64	 fromOrigin = standingMm - colonist.shadows->origin();
				const glm::dvec2 standing{static_cast<double>(fromOrigin.x), static_cast<double>(fromOrigin.y)};
				if (std::ranges::all_of(colonist.shadows->rings(), [&](const worldview::DrawnShadows::Ring& ring) { return ring.builtFrom == standing; })) {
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
			EXPECT_GE(counts.softPiecesBuilt + kOneRingMostPieces, worldview::kDrawnShadowPiecesPerFrame) << "frame " << step << ": bodies wait, budget unspent";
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
		EXPECT_TRUE(visibility.isSeen(nav::sheetPoint(world::Sheet::Main, vertex)));
	}

	camera.setCenter(kLanding + glm::vec2(140.0F, 0.0F));
	frame();
	std::vector<worldview::ValueTriangle> cells;
	for (const worldview::SeenFeather::Cell* cell : cover->seenFeather().cellsInView()) {
		for (worldview::ValueTriangle piece : cell->pieces) {
			for (glm::dvec2& point : piece.points) {
				point += glm::dvec2{static_cast<double>(cell->anchor.x), static_cast<double>(cell->anchor.y)};
			}
			cells.push_back(piece);
		}
	}
	ASSERT_FALSE(cells.empty());
	// The landing is the sight polygon of 150 m, its sides 14.7 m long: on a side's middle, along its normal.
	const double inradius = 150000.0 * std::cos(std::numbers::pi / static_cast<double>(geometry::kSightSides));
	const double normal	  = std::numbers::pi / static_cast<double>(geometry::kSightSides);
	const auto	 inward	  = [&](double depth) { return glm::dvec2{std::cos(normal), std::sin(normal)} * (inradius - depth); };
	EXPECT_NEAR(greatestAt(cells, inward(750.0)), 0.5, 0.02);
	EXPECT_NEAR(greatestAt(cells, inward(10.0)), 1.0, 0.02);
	EXPECT_EQ(greatestAt(cells, inward(5000.0)), 0.0);
}

// The draw bound holds the seen ground in view and nothing well past it: a view over the landing's
// edge meets it on the seen side only, a view over unseen ground meets nothing, a colonist walking
// past the record holds his open leg, and with reveal on it holds everything.
TEST_F(VisibilityCoverTest, DrawBoundHoldsWhatTheCoverLeavesShowing) {
	const auto boundAt = [this](glm::vec2 centre) {
		camera.setCenter(kLanding + glm::vec2(centre.x, centre.y));
		const assets::RenderFrame frame(camera, kViewportWidth, kViewportHeight, kPixelsPerMeter);
		const glm::vec2			  landing = frame.meters(kLanding);
		return worldview::coverDrawBound(world, frame).shifted(-landing.x, -landing.y);
	};
	const auto region = [](float minX, float maxX) { return assets::VisibleBounds{minX, maxX, -5.0F, 5.0F}; };

	const assets::DrawBound overLanding = boundAt({0.0F, 0.0F});
	EXPECT_TRUE(overLanding.meets(region(-10.0F, 10.0F)));

	const assets::DrawBound overEdge = boundAt({150.0F, 0.0F});
	EXPECT_TRUE(overEdge.meets(region(140.0F, 145.0F)));
	EXPECT_FALSE(overEdge.meets(region(152.0F, 190.0F))) << "the landing is 150 m round the drop";
	const std::optional<assets::VisibleBounds> cut = overEdge.within(region(100.0F, 190.0F));
	ASSERT_TRUE(cut.has_value());
	EXPECT_LT(cut->maxX, 151.0F);

	const assets::DrawBound overUnseen = boundAt({1000.0F, 0.0F});
	EXPECT_FALSE(overUnseen.meets(region(900.0F, 1100.0F)));

	// A colonist past the record: his open leg is held, round where he walked and no farther.
	const ecs::EntityID colonist = addColonist({1000.0F, 0.0F});
	walk(colonist, {1005.0F, 0.0F}, 0.1F);
	const assets::DrawBound overColonist = boundAt({1000.0F, 0.0F});
	EXPECT_TRUE(overColonist.meets(region(1028.0F, 1029.0F)));
	EXPECT_FALSE(overColonist.meets(region(1036.0F, 1100.0F)));

	visibility.setRevealed(true);
	const assets::DrawBound revealed = boundAt({5000.0F, 0.0F});
	const std::optional<assets::VisibleBounds> whole = revealed.within(region(4900.0F, 5100.0F));
	ASSERT_TRUE(whole.has_value());
	EXPECT_EQ(whole->minX, 4900.0F);
	EXPECT_EQ(whole->maxX, 5100.0F);
	EXPECT_EQ(whole->minY, -5.0F);
	EXPECT_EQ(whole->maxY, 5.0F);
}

// The camera loads a chunk whose things can show: one with seen ground, and one with none whose crowns
// reach seen ground in its neighbour (within the draw side's reach of its edge); one beyond that reach,
// or far off, it does not. With reveal on it loads every chunk.
TEST_F(VisibilityCoverTest, CameraLoadsChunksWithinReachOfSeenGround) {
	const float reach = assets::entityCullMarginMeters(assets::AssetRegistry::Get().maxReachMeters()) +
						worldview::drawBoundMarginMeters(camera, kPixelsPerMeter);
	constexpr float kRadius = 20.0F;
	const float		border	= 3.0F * world::kChunkWorldSize;
	const float		rowNear = 0.5F * world::kChunkWorldSize;
	const float		rowFar	= 2.5F * world::kChunkWorldSize;
	visibility.revealLanding(kLanding + glm::vec2{border - kRadius - (0.5F * reach), rowNear}, kRadius);
	visibility.revealLanding(kLanding + glm::vec2{border - kRadius - (2.0F * reach), rowFar}, kRadius);
	const auto loads = [this](int x, int y) {
		return worldview::cameraLoadsChunk(world, camera, kPixelsPerMeter, world::ChunkCoordinate(world::Sheet::Main, x, y));
	};

	EXPECT_TRUE(loads(0, 0)) << "the landing";
	EXPECT_TRUE(loads(2, 0)) << "its own seen ground";
	EXPECT_TRUE(loads(3, 0)) << "no seen ground, but the seen edge next door is within reach";
	EXPECT_TRUE(loads(2, 2));
	EXPECT_FALSE(loads(3, 2)) << "the seen edge next door is beyond reach";
	EXPECT_FALSE(loads(5, 0));

	visibility.setRevealed(true);
	EXPECT_TRUE(loads(3, 2));
	EXPECT_TRUE(loads(5, 0));
}

namespace {

	// The cover as GL draws it over white, on ground whose chunks stand turned past their neighbours.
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

		std::vector<std::uint8_t> drawn(float pixelsPerMeter) {
			cedar::RenderTarget target =
				cedar::RenderTarget::create(kSide, kSide, cedar::TextureFormat::Rgba8, cedar::RenderTarget::Attachments::ColourAndStencil);
			target.begin();
			cedar::Primitives::setViewport(kSide, kSide);
			do {
				cedar::Primitives::clear(cedar::Color::white());
				cedar::Primitives::beginFrame();
				cover->render(world, camera, kSide, kSide, pixelsPerMeter, 1.0F / 60.0F);
				cedar::Primitives::endFrame();
			} while (cover->seenFeather().counts().cellsWaiting > 0);
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kSide) * kSide * 4);
			target.readPixels(pixels);
			target.end();
			return pixels;
		}

		struct Told {
			int							   wrong = 0;
			std::set<world::ChunkCoordinate> unseen; // the chunks with a pixel of each kind
			std::set<world::ChunkCoordinate> edge;
			std::set<world::ChunkCoordinate> deep;
		};
		// Every tenth pixel each way against the ground it is on, as that ground's own chunk stands. Where two chunks' turns
		// lay one over the other, or part them, a pixel is on no one chunk's ground.
		Told tell(float pixelsPerMeter) {
			(void)drawn(pixelsPerMeter); // on the flat map, before the turns
			camera.setOwnTurns(turns);
			const std::vector<std::uint8_t> pixels = drawn(pixelsPerMeter);
			const assets::RenderFrame		renderFrame(camera, kSide, kSide, pixelsPerMeter);
			const assets::DrawBound			bound = worldview::coverDrawBound(world, renderFrame);
			const double					pixel = 1.0 / static_cast<double>(pixelsPerMeter);
			const double					feather = static_cast<double>(vision.sightTunables().sightFeatherMm) * 0.001;
			std::vector<std::pair<world::WorldPoint, world::Footing>> chunks;
			for (int north = -2; north < 2; ++north) {
				for (int east = -2; east < 2; ++east) {
					const world::WorldPoint corner = kLanding + glm::dvec2(east, north) * kChunk;
					chunks.emplace_back(corner, camera.ground().footing(corner.chunk()));
				}
			}
			const auto seenRound = [&](world::WorldPoint place, double radius) {
				int seen = 0;
				for (int step = 0; step < kSteps; ++step) {
					const double angle = 2.0 * std::numbers::pi * step / kSteps;
					seen += visibility.isSeen(place + glm::dvec2(std::cos(angle), std::sin(angle)) * radius) ? 1 : 0;
				}
				return seen;
			};
			Told told;
			for (int y = 5; y < kSide; y += 10) {
				for (int x = 5; x < kSide; x += 10) {
					const glm::dvec2				 fromMiddle = (glm::dvec2(x, y) + 0.5 - kSide * 0.5) * pixel;
					std::optional<world::WorldPoint> place;
					bool							 alone = true;
					for (const auto& [corner, footing] : chunks) {
						const world::WorldPoint there = footing.place(fromMiddle);
						const glm::dvec2		in = world::offsetExact(corner, there);
						const double			clear = std::min({in.x, in.y, kChunk - in.x, kChunk - in.y});
						alone = alone && std::abs(clear) > 2.0 * pixel && !(clear > 0.0 && place.has_value());
						place = clear > 0.0 ? there : place;
					}
					if (!alone || !place.has_value()) {
						continue;
					}
					const int  light = pixels[(static_cast<std::size_t>(kSide - 1 - y) * kSide + x) * 4];
					const bool seen = visibility.isSeen(*place);
					bool	   right = true;
					if (!seen && seenRound(*place, 1.5 * pixel) == 0) {
						right = light <= 2;
						told.unseen.insert(place->chunk());
					} else if (seen && seenRound(*place, 1.1 * feather + 1.5 * pixel) == kSteps) {
						const glm::vec2 at = renderFrame.meters(camera.center()) + glm::vec2(fromMiddle);
						right = light >= 125 && bound.meets({at.x, at.x, at.y, at.y}); // half the light, or all of it in sight
						told.deep.insert(place->chunk());
					} else if (seen && seenRound(*place, 0.25 * feather) < kSteps) {
						right = light <= 85; // a quarter of the fade in, a quarter of the light
						told.edge.insert(place->chunk());
					}
					if (!right && told.wrong++ < 5) {
						ADD_FAILURE() << "light " << light << " at " << x << ", " << y << (seen ? ", seen" : ", unseen");
					}
				}
			}
			EXPECT_EQ(told.wrong, 0);
			return told;
		}

		static constexpr double kChunk = world::kChunkWorldSize;
		static constexpr int	kSteps = 12;

		std::function<double(world::WorldPoint)> turns;
		GLFWwindow*								 window = nullptr;
		bool									 ok = false;
		std::string								 failure;
	};

} // namespace

// The landing and an open leg beside it, each over the corner of four chunks that stand 8 degrees apart.
TEST_F(VisibilityCoverPixelsTest, TheSeenEdgeStandsAsEachChunkUnderItDoes) {
	visibility.revealLanding(kLanding + glm::dvec2(14.0, 9.0), 30.0F);
	walk(addColonist({-17.0F, -5.0F}), {-20.0F, -5.0F}, 0.5F);
	camera.setCenter(kLanding + glm::dvec2(-4.0, 3.0));
	turns = [](world::WorldPoint place) {
		return (place.chunk().column() + place.chunk().row()) % 2 == 0 ? 0.0 : 8.0 * std::numbers::pi / 180.0;
	};
	const Told told = tell(6.0F);
	ASSERT_EQ(cover->layers().pendingShapes, 1U);
	EXPECT_EQ(told.unseen.size(), 4U);
	EXPECT_EQ(told.edge.size(), 4U);
	EXPECT_EQ(told.deep.size(), 4U);
}

// A chunk the box round the view's four corners misses, turned into the view at the far end of the one before it.
TEST_F(VisibilityCoverPixelsTest, SeenGroundTurnedIntoTheViewIsDrawn) {
	visibility.revealLanding(kLanding + glm::dvec2(430.0, 0.0), 60.0F);
	camera.setCenter(kLanding + glm::dvec2(-20.0, 580.0));
	turns = [](world::WorldPoint place) { return place.chunk().column() >= 0 ? 0.1 : 0.0; };
	EXPECT_TRUE(tell(kSide / 1120.0F).deep.contains((kLanding + glm::dvec2(430.0, -10.0)).chunk()));
}
