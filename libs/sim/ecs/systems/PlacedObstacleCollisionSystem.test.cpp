#include "PlacedObstacleCollisionSystem.h"

#include "NavigationSystem.h"
#include "OpenLand.test.h"
#include "PlacedNothing.test.h"
#include "TimeSystem.h"

#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/Location.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>

#include <nav/NavInputBuilder.h>
#include <nav/PlacedObstacle.h>

#include <predicates/Predicates.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/NearPlaces.test.h>

using ecs::test::fromLanding;
using ecs::test::isNear;
using ecs::test::kLanding;
using ecs::test::kPlaceRoundingMeters;

using namespace ecs;
using assets::AssetDefinition;
using assets::AssetRegistry;
using assets::CollisionShapeType;
using assets::PlacedEntity;
using assets::PlacementExecutor;
using assets::SpatialIndex;

namespace {

	// The pad nav puts round a Rect collider, in metres.
	constexpr float kPadMeters = static_cast<float>(nav::kPlacedObstaclePadMm) / 1000.0F;

	world::PointRing ringOf(const std::vector<glm::vec2>& points) {
		world::PointRing ring;
		for (const glm::vec2 point : points) {
			ring.push_back(kLanding + point);
		}
		return ring;
	}

	// The axis-aligned box about `center`, corners in the order nav builds a rect's.
	world::PointRing boxRing(glm::vec2 center, glm::vec2 half) {
		return ringOf({center + glm::vec2{-half.x, -half.y}, center + glm::vec2{half.x, -half.y}, center + glm::vec2{half.x, half.y},
					   center + glm::vec2{-half.x, half.y}});
	}

	// Metres from the ring's boundary, less than none inside it.
	double metersOutside(world::WorldPoint point, const world::PointRing& ring) {
		double nearest = std::numeric_limits<double>::max();
		bool   inside  = false;
		for (std::size_t i = 0; i < ring.size(); ++i) {
			const glm::dvec2 from  = world::offsetExact(point, ring[i]);
			const glm::dvec2 along = world::offsetExact(point, ring[(i + 1) % ring.size()]) - from;
			nearest				   = std::min(nearest, glm::length(from + along * std::clamp(-glm::dot(from, along) / glm::dot(along, along), 0.0, 1.0)));
			if ((from.y > 0.0) != (from.y + along.y > 0.0) && from.x - along.x * from.y / along.y > 0.0) {
				inside = !inside;
			}
		}
		return inside ? -nearest : nearest;
	}

	std::vector<glm::dvec2> metersIn(const world::Frame& frame, const world::PointRing& ring) {
		std::vector<glm::dvec2> corners;
		for (const world::WorldPoint& corner : ring) {
			corners.push_back(frame.metersExact(corner));
		}
		return corners;
	}

	std::optional<glm::vec2> resolve(glm::vec2 center, const world::PointRing& ring) {
		const world::WorldPoint point = kLanding + center;
		if (const std::optional<world::WorldPoint> pushed = resolveCenterAgainstOutline(world::Frame::at(point), point, ring)) {
			return world::offset(kLanding, *pushed);
		}
		return std::nullopt;
	}

	// A U, 4 m by 2 m about its pivot, notched 1 m wide and 1 m deep from its top edge: concave, with
	// two reflex corners at (+-0.5, 0).
	const std::vector<glm::vec2> kNotchedPoints{{-2.0F, -1.0F}, {2.0F, -1.0F}, {2.0F, 1.0F}, {0.5F, 1.0F},
												{0.5F, 0.0F},	{-0.5F, 0.0F}, {-0.5F, 1.0F}, {-2.0F, 1.0F}};

	// A simple (SVG) obstacle 6 m by 1 m, pivot at its centre, whose 0.2 m square collider is at its
	// east end, kFarColliderOffset from the pivot: past the 2 m the query used to reach.
	constexpr const char* kFarColliderDefName = "Test_FarCollider";
	constexpr glm::vec2	  kFarColliderOffset{2.7F, 0.0F};
	constexpr float		  kFarColliderHalfExtent = 0.1F;

	// Loads the def from a temporary folder and returns its template id.
	std::uint32_t loadFarColliderDef(AssetRegistry& registry) {
		const test_support::TempFolder temporary("placed-obstacle-collision");
		const std::filesystem::path&   root = temporary.path();
		const std::filesystem::path folder = root / kFarColliderDefName;
		std::filesystem::create_directories(folder);
		std::ofstream(folder / "shape.svg") << "<?xml version=\"1.0\"?>"
											   "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 600 100\" width=\"600\" height=\"100\">"
											   "<metadata><collision><shape type=\"aabb\" min=\"560,40\" max=\"580,60\"/></collision></metadata>"
											   "<path d=\"M0,0 L600,0 L600,100 L0,100 Z\" fill=\"#777777\"/>"
											   "</svg>";
		std::ofstream(folder / (std::string(kFarColliderDefName) + ".xml")) << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef>"
																			   "<defName>"
																			<< kFarColliderDefName
																			<< "</defName>"
																			   "<assetType>simple</assetType>"
																			   "<svgPath>shape.svg</svgPath>"
																			   "<worldHeight>1.0</worldHeight>"
																			   "</AssetDef></AssetDefinitions>";
		registry.loadDefinitionsFromFolder(root.string(), assets::AssetChecks::Game);
		const std::uint32_t templateId = registry.templateId(kFarColliderDefName, {});
		return templateId;
	}

} // namespace

// --- Pure helper: resolveCenterAgainstOutline -------------------------------

// A center well outside the outline is not touched.
TEST(PlacedObstacleResolveTest, OutsideReturnsNullopt) {
	EXPECT_FALSE(resolve({5.0F, 5.0F}, boxRing({0.0F, 0.0F}, {0.35F, 0.35F})).has_value());
}

// A center just inside a box's +X face goes to the face, y unchanged.
TEST(PlacedObstacleResolveTest, JustInsidePlusXPushedToBoundary) {
	const std::optional<glm::vec2> corrected = resolve({0.34F, 0.0F}, boxRing({0.0F, 0.0F}, {0.35F, 0.35F}));
	ASSERT_TRUE(corrected.has_value());
	EXPECT_NEAR(corrected->x, 0.35F, kPlaceRoundingMeters);
	EXPECT_NEAR(corrected->y, 0.0F, kPlaceRoundingMeters);
}

// A center deep inside a box goes out the NEAREST face, along it only.
TEST(PlacedObstacleResolveTest, DeepInsidePushedNearestFace) {
	const std::optional<glm::vec2> corrected = resolve({0.2F, 0.05F}, boxRing({0.0F, 0.0F}, {0.35F, 0.35F}));
	ASSERT_TRUE(corrected.has_value());
	EXPECT_NEAR(corrected->x, 0.35F, kPlaceRoundingMeters);
	EXPECT_NEAR(corrected->y, 0.05F, kPlaceRoundingMeters);
}

// Inside a convex hexagon near a slanted edge, the center goes onto that edge along its normal: on the
// boundary, the move square to the edge.
TEST(PlacedObstacleResolveTest, ConvexPolygonPushesAlongTheEdgeNormal) {
	const glm::vec2		 a{1.0F, 0.0F};
	const glm::vec2		 b{0.5F, 0.866F};
	const world::PointRing hexagon = ringOf({a, b, {-0.5F, 0.866F}, {-1.0F, 0.0F}, {-0.5F, -0.866F}, {0.5F, -0.866F}});
	const glm::vec2		 start	 = (a + b) * 0.5F - glm::vec2{0.866F, 0.5F} * 0.1F; // 0.1 m in from the edge's middle
	const std::optional<glm::vec2> corrected = resolve(start, hexagon);
	ASSERT_TRUE(corrected.has_value());
	EXPECT_LE(std::abs(metersOutside(kLanding + *corrected, hexagon)), kPlaceRoundingMeters);
	const glm::vec2 move = *corrected - start;
	EXPECT_NEAR(glm::length(move), 0.1F, kPlaceRoundingMeters);
	EXPECT_NEAR(glm::dot(move, glm::normalize(b - a)), 0.0F, kPlaceRoundingMeters);
}

// Inside a concave U's arm beside the notch, the nearest way out is INTO the notch, not out the arm's
// far side; beside a reflex corner it is the corner itself, equally near both its edges, and still a
// finite point.
TEST(PlacedObstacleResolveTest, ConcaveNotchPushesIntoTheNotchAndOntoTheCorner) {
	const world::PointRing notched = ringOf(kNotchedPoints);

	const std::optional<glm::vec2> beside = resolve({0.6F, 0.05F}, notched);
	ASSERT_TRUE(beside.has_value());
	EXPECT_NEAR(beside->x, 0.5F, kPlaceRoundingMeters);
	EXPECT_NEAR(beside->y, 0.05F, kPlaceRoundingMeters);

	const std::optional<glm::vec2> nearCorner = resolve({0.53F, -0.03F}, notched);
	ASSERT_TRUE(nearCorner.has_value());
	EXPECT_NEAR(nearCorner->x, 0.5F, kPlaceRoundingMeters);
	EXPECT_NEAR(nearCorner->y, 0.0F, kPlaceRoundingMeters);
}

// A center exactly on an edge, or on a corner, is not inside: no push and no NaN.
TEST(PlacedObstacleResolveTest, CenterOnTheBoundaryIsLeftAlone) {
	const world::PointRing box = boxRing({0.0F, 0.0F}, {0.35F, 0.35F});
	EXPECT_FALSE(resolve({0.35F, 0.35F}, box).has_value());
	world::PointRing withACornerOnTheEdge = box;
	withACornerOnTheEdge.insert(withACornerOnTheEdge.begin() + 2, kLanding + glm::vec2{0.35F, 0.1F});
	EXPECT_FALSE(resolve({0.35F, 0.1F}, withACornerOnTheEdge).has_value());
}

// A center exactly at a shape's centroid, every edge of a wide box or a square equally near on some
// axis, resolves deterministically onto the boundary at the least depth: the first of the nearest
// edges in ring order.
TEST(PlacedObstacleResolveTest, CenterAtTheCentroidResolvesDeterministically) {
	const world::PointRing		   wide		 = boxRing({0.0F, 0.0F}, {0.45F, 0.25F});
	const std::optional<glm::vec2> corrected = resolve({0.0F, 0.0F}, wide);
	ASSERT_TRUE(corrected.has_value());
	EXPECT_NEAR(corrected->x, 0.0F, kPlaceRoundingMeters);
	EXPECT_NEAR(std::abs(corrected->y), 0.25F, kPlaceRoundingMeters);
	EXPECT_EQ(resolve({0.0F, 0.0F}, wide), corrected);

	const std::optional<glm::vec2> square = resolve({0.0F, 0.0F}, boxRing({0.0F, 0.0F}, {0.3F, 0.3F}));
	ASSERT_TRUE(square.has_value());
	EXPECT_NEAR(glm::length(*square), 0.3F, kPlaceRoundingMeters);
}

namespace {

	// A pivot-frame ring turned, scaled and placed.
	world::PointRing placedRing(const std::vector<glm::vec2>& local, glm::vec2 at, float rotation, float scale) {
		const assets::InstanceTransform transform(at, rotation, scale);
		std::vector<glm::vec2>			ring;
		for (const glm::vec2 point : local) {
			ring.push_back(transform.toWorld(point));
		}
		return ringOf(ring);
	}

	// Points `depths` metres in from every edge of a counter-clockwise ring along its length (out from
	// it for a negative depth), and in along each corner's bisector.
	std::vector<world::WorldPoint> startsBeside(const world::PointRing& ring, std::initializer_list<float> depths) {
		const std::vector<glm::vec2>   corners = ecs::test::metersFromLanding(ring);
		const std::size_t			   count   = corners.size();
		std::vector<world::WorldPoint> starts;
		for (std::size_t i = 0; i < count; ++i) {
			const glm::vec2 from  = corners[i];
			const glm::vec2 to	  = corners[(i + 1) % count];
			const glm::vec2 along = glm::normalize(to - from);
			const glm::vec2 inward{-along.y, along.x}; // left of a counter-clockwise edge
			for (const float t : {0.05F, 0.2F, 0.37F, 0.5F, 0.63F, 0.8F, 0.95F}) {
				for (const float depth : depths) {
					starts.push_back(kLanding + (from + (to - from) * t + inward * depth));
				}
			}
			const glm::vec2 bisector = glm::normalize(corners[(i + count - 1) % count] - from) + along;
			if (glm::length(bisector) > 1e-6F) {
				for (const float depth : depths) {
					starts.push_back(kLanding + (from + glm::normalize(bisector) * depth));
				}
			}
		}
		return starts;
	}

	// A 1 m square notched 3 mm wide, half a metre deep, from its top edge: the narrowest notch the
	// registry lets through, with walls whose landings must stop inside the notch.
	const std::vector<glm::vec2> kSlotPoints{{-0.5F, -0.5F},	{0.5F, -0.5F}, {0.5F, 0.5F},	 {0.0015F, 0.5F},
											 {0.0015F, 0.0F}, {-0.0015F, 0.0F}, {-0.0015F, 0.5F}, {-0.5F, 0.5F}};

	// Nearer the ring than this, which side a place is on is the doubles' rounding.
	constexpr double kOnRingMeters = 2e-6;

	// Resolves every start that is inside and checks the landing: outside; resolved again, untouched; within `nearMeters` of
	// the ring; and no farther from the start than its depth plus `nearMeters`, so a hop across a thin wall shows. One outside
	// is left alone, however near. Returns how many starts were pushed.
	int checkLandings(const world::PointRing& ring, const std::vector<world::WorldPoint>& starts, double nearMeters) {
		int pushed = 0;
		for (const world::WorldPoint& start : starts) {
			const world::Frame					   frame   = world::Frame::at(start);
			const double						   outside = metersOutside(start, ring);
			const std::optional<world::WorldPoint> landing = resolveCenterAgainstOutline(frame, start, ring);
			if (std::abs(outside) < kOnRingMeters) {
				continue;
			}
			EXPECT_EQ(landing.has_value(), outside < 0.0) << outside;
			if (!landing.has_value()) {
				continue;
			}
			++pushed;
			EXPECT_GT(metersOutside(*landing, ring), 0.0);
			EXPECT_LE(metersOutside(*landing, ring), nearMeters);
			EXPECT_FALSE(resolveCenterAgainstOutline(world::Frame::at(*landing), *landing, ring).has_value());
			EXPECT_LE(world::distanceMeters(start, *landing), nearMeters - outside + kPlaceRoundingMeters / 2.0F); // the landing rounded along the edge
		}
		return pushed;
	}

} // namespace

// A push lands on a place outside the ring, so it is never pushed again and the forward snap never takes it for standing in
// the obstacle. Checked on slanted edges, where the nearest boundary point is off the places' lattice: a
// turned, scaled, notched polygon, a turned rect, and a turned square with a 3 mm notch, with centres
// a mm to 5 mm in from every edge along its length, and in from every corner.
TEST(PlacedObstacleResolveTest, PushLandsStrictlyOutsideAfterRounding) {
	const std::vector<world::PointRing> rings{
		placedRing(kNotchedPoints, {123.4F, -56.7F}, 0.6F, 1.5F),
		placedRing({{-0.35F, -0.2F}, {0.35F, -0.2F}, {0.35F, 0.2F}, {-0.35F, 0.2F}}, {10.3F, 7.9F}, 0.4F, 0.9F),
		placedRing(kSlotPoints, {-7.2F, 3.1F}, 0.3F, 1.0F),
	};
	int pushed = 0;
	for (const world::PointRing& ring : rings) {
		pushed += checkLandings(ring, startsBeside(ring, {0.0002F, 0.0007F, 0.0013F, 0.005F}), 0.002);
	}
	EXPECT_GT(pushed, 200) << "most starts should have been inside";
}

// A centre a hair outside a slanted edge stays where it is, and one that rounding to a place took a hair inside goes out.
TEST(PlacedObstacleResolveTest, ACentreAHairFromTheEdgeIsTakenForTheSideItIsOn) {
	const std::vector<world::PointRing> rings{
		placedRing(kNotchedPoints, {123.4F, -56.7F}, 0.6F, 1.5F),
		placedRing({{-0.35F, -0.2F}, {0.35F, -0.2F}, {0.35F, 0.2F}, {-0.35F, 0.2F}}, {10.3F, 7.9F}, 0.4F, 0.9F),
		placedRing(kSlotPoints, {-7.2F, 3.1F}, 0.3F, 1.0F),
	};
	int			pushed = 0;
	std::size_t count  = 0;
	for (const world::PointRing& ring : rings) {
		const std::vector<world::WorldPoint> starts = startsBeside(ring, {-0.0001F, -0.0002F, -0.0003F, -0.0004F, -0.0005F, -0.0006F});
		count += starts.size();
		pushed += checkLandings(ring, starts, 0.002);
	}
	EXPECT_GT(pushed, 10) << "some starts outside should round inside";
	EXPECT_LT(static_cast<std::size_t>(pushed) + 10, count) << "and some not";
}

// When the straight walk can't get out (here it is sent inward, so every step stays inside), the grid
// round the boundary point supplies the nearest place outside: 1 mm past the right edge, or 2 by the rounding.
TEST(PlacedObstacleResolveTest, LandingFallsBackToTheGrid) {
	const world::Frame					   frame = world::Frame::at(kLanding);
	const world::PointRing				   square  = boxRing({0.0F, 0.0F}, {1.0F, 1.0F});
	const std::vector<glm::dvec2>		   corners = metersIn(frame, square);
	const std::optional<world::WorldPoint> landing = landOutside(frame, {1.0, 0.0}, {-1.0, 0.0}, corners);
	ASSERT_TRUE(landing.has_value());
	EXPECT_GT(metersOutside(*landing, square), 0.0);
	EXPECT_TRUE(isNear(*landing, glm::vec2{1.001F, 0.0F}));
}

// With no place outside within the walk or the grid (a boundary point given deep inside,
// 4 mm of walk and grid all inside), there is no landing rather than one inside.
TEST(PlacedObstacleResolveTest, NoLandingInReachIsNullopt) {
	const world::Frame	   frame = world::Frame::at(kLanding);
	EXPECT_FALSE(landOutside(frame, {0.0, 0.0}, {1.0, 0.0}, metersIn(frame, boxRing({0.0F, 0.0F}, {1.0F, 1.0F}))).has_value());
}

// --- System integration ----------------------------------------------------

namespace {

	class PlacedObstacleCollisionSystemTest : public ::testing::Test {
	  protected:
		void TearDown() override { AssetRegistry::Get().clearDefinitions(); }

		EntityID spawnAgent(World& world, glm::vec2 pos, float radius = 0.3F) {
			EntityID e = world.createEntity();
			ecs::setPosition(world, e, kLanding + pos);
			world.addComponent<AgentRadius>(e, AgentRadius{radius, 1.0F});
			return e;
		}

		// In the frame at `thing`.
		EntityID spawnBeside(World& world, world::WorldPoint thing, glm::vec2 meters) {
			return spawnAgent(world, world::offset(kLanding, thing + meters));
		}
		static glm::vec2 metersFrom(const World& world, world::WorldPoint thing, EntityID agent) {
			return world::offset(thing, world.getComponent<Location>(agent)->point);
		}

		// A NavigationSystem over `executor`'s flora, settled, so the trees round the world's movers
		// are in the nav mesh. The collision system pushes only out of those. It is not ticked, so the
		// forward snap has not moved anyone and each test sees the push alone.
		static PlacedObstacleCollisionSystem& wire(World& world, PlacementExecutor& executor) {
			world.registerSystem<TimeSystem>(testPlanetClock());
			auto& nav = world.registerSystem<NavigationSystem>();
			nav.setGround(ecs::testing::openLand());
			placeNothingElsewhere(executor);
			nav.setPlacementData(&executor);
			nav.finishPendingBuilds();
			auto& sys = world.registerSystem<PlacedObstacleCollisionSystem>();
			sys.setPlacementData(&executor);
			sys.setDetailSource(&nav);
			return sys;
		}
	};

} // namespace

// update() with no placement wired is a safe no-op.
TEST_F(PlacedObstacleCollisionSystemTest, UnwiredUpdateIsNoOp) {
	World world;
	const glm::vec2 start{1.0F, 1.0F};
	EntityID		agent = spawnAgent(world, start);

	world.registerSystem<TimeSystem>(testPlanetClock());
	auto& sys = world.registerSystem<PlacedObstacleCollisionSystem>();
	// Deliberately wire neither placement nor detail.
	sys.update(0.0F);

	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);
	EXPECT_EQ(location->point, kLanding + start);
}

// A rect collider: an agent whose CENTER is inside the rect padded by 0.05 m is pushed out
// to that padded boundary; an agent far away is untouched.
TEST_F(PlacedObstacleCollisionSystemTest, AgentInsideRectIsPushedOut) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition tree;
	tree.defName					 = "Test_PlacedRectTree";
	tree.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
	reg.registerTestDefinition(tree);

	PlacementExecutor executor(reg);

	const glm::vec2					   treeAt{20.0F, 20.0F};
	const world::ChunkCoordinate coord = (kLanding + glm::vec2(treeAt.x, treeAt.y)).chunk();
	SpatialIndex					   index;
	PlacedEntity					   pe;
	pe.defName	= "Test_PlacedRectTree";
	pe.offset = assets::ChunkOffset::of(kLanding + treeAt);
	index.insert(pe);
	assets::AsyncChunkPlacementResult result{};
	result.coord		= coord;
	result.spatialIndex = std::move(index);
	executor.storeChunkResult(std::move(result));

	World world;
	// Agent center just inside the rect (offset slightly off-axis so it's clearly
	// interior, not on a face).
	const glm::vec2 inside{treeAt.x + 0.1F, treeAt.y + 0.05F};
	EntityID		near = spawnAgent(world, inside);
	const glm::vec2 farStart{5.0F, 5.0F};
	EntityID		far = spawnAgent(world, farStart);

	wire(world, executor).update(0.0F);

	// Near agent: now outside the rect inflated by clearance. The rect is axis
	// aligned, so check the agent escaped the inflated AABB.
	auto* nearPos = world.getComponent<Location>(near);
	ASSERT_NE(nearPos, nullptr);
	const float ex	  = tree.collisionFor(0).halfExtentsMeters.x + kPadMeters;
	const float ey	  = tree.collisionFor(0).halfExtentsMeters.y + kPadMeters;
	const float dx	  = std::abs(world::offset(kLanding, nearPos->point).x - treeAt.x);
	const float dy	  = std::abs(world::offset(kLanding, nearPos->point).y - treeAt.y);
	EXPECT_TRUE(dx >= ex - kPlaceRoundingMeters || dy >= ey - kPlaceRoundingMeters) << "agent center still inside inflated rect";

	// Far agent: untouched.
	auto* farPos = world.getComponent<Location>(far);
	ASSERT_NE(farPos, nullptr);
	EXPECT_EQ(farPos->point, kLanding + farStart);
}

// The rect an agent hits is the one of the entity's age class: an agent 0.2 m off the trunk is
// clear of a sapling's rect (half-extent 0.1 m) and inside a mature tree's (0.3 m).
TEST_F(PlacedObstacleCollisionSystemTest, RectFollowsAgeClass) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition tree;
	tree.defName	= "Test_PlacedRectAged";
	tree.ageClasses = {{.name = "sapling", .weight = 0.5F, .variants = 1}, {.name = "mature", .weight = 0.5F, .variants = 1}};
	tree.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.1F, 0.1F}});
	tree.setCollision(1, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
	reg.registerTestDefinition(tree);

	for (const uint8_t ageClass : {uint8_t{0}, uint8_t{1}}) {
		PlacementExecutor executor(reg);
		const glm::vec2					   treeAt{20.0F, 20.0F};
		const world::ChunkCoordinate coord = (kLanding + glm::vec2(treeAt.x, treeAt.y)).chunk();
		SpatialIndex					   index;
		PlacedEntity					   pe;
		pe.defName		= "Test_PlacedRectAged";
		pe.offset		= assets::ChunkOffset::of(kLanding + treeAt);
		pe.traits.ageClass = ageClass;
		index.insert(pe);
		assets::AsyncChunkPlacementResult result{};
		result.coord		= coord;
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));

		World			world;
		const glm::vec2 start{treeAt.x + 0.2F, treeAt.y};
		EntityID		agent = spawnAgent(world, start);
		wire(world, executor).update(0.0F);

		const world::WorldPoint end = world.getComponent<ecs::Location>(agent)->point;
		if (ageClass == 0) {
			EXPECT_EQ(end, kLanding + start);
		} else {
			EXPECT_GT(world::offset(kLanding, end).x, start.x + 0.1F);
		}
	}
}

// Same setup run twice yields an identical corrected position (determinism).
TEST_F(PlacedObstacleCollisionSystemTest, DeterministicCorrection) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition tree;
	tree.defName					 = "Test_PlacedRectTreeDet";
	tree.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
	reg.registerTestDefinition(tree);

	auto buildExecutor = [&](PlacementExecutor& executor) {
		const glm::vec2					   treeAt{20.0F, 20.0F};
		const world::ChunkCoordinate coord = (kLanding + glm::vec2(treeAt.x, treeAt.y)).chunk();
		SpatialIndex					   index;
		PlacedEntity					   pe;
		pe.defName	= "Test_PlacedRectTreeDet";
		pe.offset = assets::ChunkOffset::of(kLanding + treeAt);
		index.insert(pe);
		assets::AsyncChunkPlacementResult result{};
		result.coord		= coord;
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
	};

	const glm::vec2 inside{20.1F, 20.05F};

	auto runOnce = [&]() -> world::WorldPoint {
		PlacementExecutor executor(reg);
		buildExecutor(executor);
		World	 world;
		EntityID agent = spawnAgent(world, inside);
		wire(world, executor).update(0.0F);
		return world.getComponent<ecs::Location>(agent)->point;
	};

	const world::WorldPoint once = runOnce();
	EXPECT_NE(once, kLanding + inside);
	EXPECT_EQ(once, runOnce());
}

// --- Non-unit scale regression (the bug guard) --------------------------------

// Before the fix, the collision box scaled the half-extent THEN added the unscaled
// 0.05 m pad, producing world boundary = scale*halfExtent + 0.05. The nav built
// scale*(halfExtent + 0.05). At scale 0.8 the collision boundary was 0.01 m OUTSIDE
// the nav boundary, spuriously pushing agents on valid nav routes. After the fix
// both read nav::placedObstacleOutline, scale*(halfExtent + 0.05), so boundaries coincide.
//
// Rect halfExtents {0.3, 0.3}, scale 0.8:
//   expected boundary = 0.8 * (0.3 + 0.05) = 0.28 m from center on each axis.
TEST_F(PlacedObstacleCollisionSystemTest, NonUnitScaleRegressionJustOutside) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition tree;
	tree.defName					 = "Test_ScaleRect_JustOutside";
	tree.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
	reg.registerTestDefinition(tree);

	const glm::vec2					   treeAt{50.0F, 50.0F};
	const world::ChunkCoordinate coord = (kLanding + glm::vec2(treeAt.x, treeAt.y)).chunk();
	PlacementExecutor				   executor(reg);
	{
		SpatialIndex index;
		PlacedEntity pe;
		pe.defName	= "Test_ScaleRect_JustOutside";
		pe.offset = assets::ChunkOffset::of(kLanding + treeAt);
		pe.scale	= 0.8F;
		index.insert(pe);
		assets::AsyncChunkPlacementResult result{};
		result.coord		= coord;
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
	}

	// Expected boundary at scale 0.8: 0.8 * (0.3 + 0.05) = 0.28 m from tree center.
	const float boundary = 0.8F * (0.3F + kPadMeters);

	// (a) Agent just OUTSIDE the boundary (0.285 m along +X) must NOT be moved.
	World	 worldA;
	const glm::vec2 justOutside{treeAt.x + boundary + 0.005F, treeAt.y};
	EntityID agentA = spawnAgent(worldA, justOutside);
	wire(worldA, executor).update(0.0F);
	auto* posA = worldA.getComponent<Location>(agentA);
	ASSERT_NE(posA, nullptr);
	EXPECT_EQ(posA->point, kLanding + justOutside) << "agent just outside boundary was wrongly moved (scale-0.8 bug)";

	// (b) Agent just INSIDE (0.27 m along +X) must be pushed to exactly x = treeAt.x + boundary.
	World	 worldB;
	const glm::vec2 justInside{treeAt.x + boundary - 0.01F, treeAt.y};
	EntityID agentB = spawnAgent(worldB, justInside);
	wire(worldB, executor).update(0.0F);
	auto* posB = worldB.getComponent<Location>(agentB);
	ASSERT_NE(posB, nullptr);
	EXPECT_NEAR(world::offset(kLanding, posB->point).x, treeAt.x + boundary, kPlaceRoundingMeters) << "agent inside boundary not pushed to correct boundary (scale-0.8 bug)";
	EXPECT_NEAR(world::offset(kLanding, posB->point).y, treeAt.y, kPlaceRoundingMeters);
}

// An agent inside the query box but clearly OUTSIDE the inflated OBB is not moved.
TEST_F(PlacedObstacleCollisionSystemTest, AgentInQueryBoxButOutsideObbNotMoved) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition tree;
	tree.defName					 = "Test_ScaleRect_InBox";
	tree.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
	reg.registerTestDefinition(tree);

	const glm::vec2					   treeAt{30.0F, 30.0F};
	const world::ChunkCoordinate coord = (kLanding + glm::vec2(treeAt.x, treeAt.y)).chunk();
	PlacementExecutor				   executor(reg);
	{
		SpatialIndex index;
		PlacedEntity pe;
		pe.defName	= "Test_ScaleRect_InBox";
		pe.offset = assets::ChunkOffset::of(kLanding + treeAt);
		index.insert(pe);
		assets::AsyncChunkPlacementResult result{};
		result.coord		= coord;
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
	}

	// Place agent 0.6 m from the tree center: clearly beyond the 0.35 m inflated face
	// but well within the 2 m query box -- this is the case the earlier "far" agent
	// in AgentInsideRectIsPushedOut did NOT exercise (that one was 15 m away).
	const glm::vec2 start{treeAt.x + 0.6F, treeAt.y};
	World	 world;
	EntityID agent = spawnAgent(world, start);
	wire(world, executor).update(0.0F);
	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);
	EXPECT_EQ(location->point, kLanding + start);
}

namespace {

	constexpr const char* kNotchedDefName = "Test_NotchedPolygon";
	constexpr glm::vec2	  kNotchedAt{40.0F, 40.0F};
	constexpr float		  kNotchedRotation = 0.6F;
	constexpr float		  kNotchedScale	   = 1.5F;

	// The notched U, turned and scaled, placed at kNotchedAt.
	PlacedEntity placeNotched(PlacementExecutor& executor) {
		AssetDefinition notched;
		notched.defName = kNotchedDefName;
		notched.setCollision(0, {.type = CollisionShapeType::Polygon, .pointsMeters = kNotchedPoints});
		notched.placement.scale.max = kNotchedScale;
		AssetRegistry::Get().registerTestDefinition(notched);

		PlacedEntity pe;
		pe.defName	= kNotchedDefName;
		pe.offset = assets::ChunkOffset::of(kLanding + kNotchedAt);
		pe.rotation = kNotchedRotation;
		pe.scale	= kNotchedScale;
		SpatialIndex index;
		index.insert(pe);
		assets::AsyncChunkPlacementResult result{};
		result.coord		= (kLanding + glm::vec2(kNotchedAt.x, kNotchedAt.y)).chunk();
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
		return pe;
	}

} // namespace

// A turned and scaled concave polygon collider is pushed against like a rect: an agent in the U's arm
// beside the notch goes into the notch, to the point its pivot-frame (0.5, 0.05) lands on.
TEST_F(PlacedObstacleCollisionSystemTest, TurnedScaledConcavePolygonPushesOut) {
	PlacementExecutor				executor(AssetRegistry::Get());
	const PlacedEntity				placed = placeNotched(executor);
	const world::WorldPoint			at	   = kLanding + kNotchedAt;
	const assets::InstanceTransform transform({0.0F, 0.0F}, placed.rotation, placed.scale); // in the frame at it

	const world::WorldPoint start = at + transform.toWorld({0.6F, 0.05F});
	World					world;
	const EntityID			agent = spawnAgent(world, world::offset(kLanding, start));
	PlacedObstacleCollisionSystem& sys = wire(world, executor);
	ASSERT_FALSE(world.getSystem<NavigationSystem>().isValidPosition(start)) << "the polygon is in the mesh";
	sys.update(0.0F);

	const glm::vec2 expected = transform.toWorld({0.5F, 0.05F});
	const glm::vec2 end		 = world::offset(at, world.getComponent<ecs::Location>(agent)->point);
	EXPECT_NEAR(end.x, expected.x, kPlaceRoundingMeters);
	EXPECT_NEAR(end.y, expected.y, kPlaceRoundingMeters);
}

// Wherever in it he stood, he is pushed onto ground that is clear in the nav mesh, and stays there.
TEST_F(PlacedObstacleCollisionSystemTest, APushEndsOnClearGround) {
	PlacementExecutor	  executor(AssetRegistry::Get());
	const PlacedEntity	  placed = placeNotched(executor);
	const world::PointRing ring = nav::placedObstacleRing(kLanding + kNotchedAt, placed, AssetRegistry::Get().getDefinition(kNotchedDefName)->collisionFor(0));
	World				  world;
	// He brings the ground in, and the others come once it is there: each would bring in his own, all but the same.
	spawnAgent(world, kNotchedAt + glm::vec2{5.0F, 0.0F});
	std::vector<EntityID> agents;
	PlacedObstacleCollisionSystem& sys = wire(world, executor);
	const NavigationSystem&		   nav = world.getSystem<NavigationSystem>();
	for (const world::WorldPoint& start : startsBeside(ring, {0.0007F, 0.0013F, 0.005F, 0.1F, 0.3F})) {
		const double outside = metersOutside(start, ring);
		if (outside < -kOnRingMeters) {
			ASSERT_FALSE(nav.isValidPosition(start)) << "the obstacle is not in the mesh";
		}
		if (std::abs(outside) > kOnRingMeters) { // on it he is let be
			agents.push_back(spawnAgent(world, world::offset(kLanding, start)));
		}
	}
	EXPECT_GT(agents.size(), 300U);
	sys.update(0.0F);
	std::vector<world::WorldPoint> pushedTo;
	for (const EntityID agent : agents) {
		pushedTo.push_back(world.getComponent<ecs::Location>(agent)->point);
		EXPECT_TRUE(nav.isValidPosition(pushedTo.back())) << 1000.0 * metersOutside(pushedTo.back(), ring) << " mm outside it";
	}
	sys.update(0.0F);
	for (std::size_t index = 0; index < agents.size(); ++index) {
		EXPECT_EQ(world.getComponent<ecs::Location>(agents[index])->point, pushedTo[index]);
	}
}

// The outline collision pushes against is the ring the nav mesh cuts, point for point: the polygon's
// pivot-frame points put in the world by the instance transform, and the pushed agent stands on it.
TEST_F(PlacedObstacleCollisionSystemTest, CollisionOutlineIsTheNavRing) {
	PlacementExecutor				executor(AssetRegistry::Get());
	const PlacedEntity				placed = placeNotched(executor);
	const world::WorldPoint			at	   = kLanding + kNotchedAt;
	const assets::InstanceTransform transform({0.0F, 0.0F}, placed.rotation, placed.scale); // in the frame at it

	const geometry::globe::NavOutline cut = nav::placedObstacleNavOutline(at, placed, AssetRegistry::Get().getDefinition(kNotchedDefName)->collisionFor(0));
	world::PointRing				  ring;
	for (const geometry::globe::Place& corner : cut.ring) {
		ring.push_back(world::WorldPoint(corner));
	}
	ASSERT_EQ(ring.size(), kNotchedPoints.size());
	for (const glm::vec2 point : kNotchedPoints) {
		EXPECT_TRUE(std::ranges::any_of(ring, [&](const world::WorldPoint& corner) { return static_cast<bool>(isNear(world::offset(at, corner), transform.toWorld(point))); }))
			<< point.x << "," << point.y;
	}

	// Beside the reflex corner: pushed onto the corner, which is one of the ring's points.
	World		   world;
	const EntityID agent = spawnAgent(world, world::offset(kLanding, at + transform.toWorld({0.53F, -0.03F})));
	wire(world, executor).update(0.0F);
	const glm::vec2 end = world::offset(at, world.getComponent<ecs::Location>(agent)->point);
	EXPECT_LE(std::abs(metersOutside(world.getComponent<ecs::Location>(agent)->point, ring)), kPlaceRoundingMeters);
	EXPECT_LE(glm::length(end - transform.toWorld({0.5F, 0.0F})), kPlaceRoundingMeters);
}

// Collision has no camera: two movers 650 m apart, each inside a tree its own disc meshed, one a
// colonist and one not, are both pushed out.
TEST_F(PlacedObstacleCollisionSystemTest, PushedOutOfAMeshedObstacleWhereverItIs) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition tree;
	tree.defName					 = "Test_PlacedRectTreeMeshed";
	tree.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
	reg.registerTestDefinition(tree);

	const world::WorldPoint nearTree = fromLanding(20.0F, 20.0F);
	const world::WorldPoint farTree	 = fromLanding(480.0F, 480.0F);
	PlacementExecutor executor(reg);
	for (const world::ChunkCoordinate chunk : {nearTree.chunk(), farTree.chunk()}) {
		SpatialIndex index;
		for (const world::WorldPoint& at : {nearTree, farTree}) {
			if (at.chunk() == chunk) {
				PlacedEntity pe;
				pe.defName = "Test_PlacedRectTreeMeshed";
				pe.offset  = assets::ChunkOffset::of(at);
				index.insert(pe);
			}
		}
		assets::AsyncChunkPlacementResult result{};
		result.coord		= chunk;
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
	}
	const glm::vec2 offset{0.1F, 0.05F};

	World		   world;
	const EntityID mover	= spawnBeside(world, nearTree, offset);
	const EntityID colonist = spawnBeside(world, farTree, offset);
	world.addComponent<Colonist>(colonist, Colonist{"Far"});
	PlacedObstacleCollisionSystem& sys = wire(world, executor);
	const NavigationSystem&	   nav = world.getSystem<NavigationSystem>();
	ASSERT_FALSE(nav.isValidPosition(nearTree + glm::vec2{0.0F, 0.1F})) << "the near tree is in the mesh";
	ASSERT_FALSE(nav.isValidPosition(farTree + glm::vec2{0.0F, 0.1F})) << "the far tree is in the mesh";
	sys.update(0.0F);

	EXPECT_NEAR(metersFrom(world, nearTree, mover).x, 0.3F + kPadMeters, kPlaceRoundingMeters) << "the mover wasn't pushed out";
	EXPECT_NEAR(metersFrom(world, farTree, colonist).x, 0.3F + kPadMeters, kPlaceRoundingMeters)
		<< "the colonist wasn't pushed out";
}

// A tree whose placement has landed but which is not in the nav mesh yet is not pushed out of, even
// where detail is on: the forward snap gets the first look once the mesh has it.
TEST_F(PlacedObstacleCollisionSystemTest, TreeNotYetInNavMeshIsNotPushed) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition tree;
	tree.defName					 = "Test_PlacedRectTreeLate";
	tree.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
	reg.registerTestDefinition(tree);

	const glm::vec2	  treeAt{20.0F, 20.0F};
	const glm::vec2	  inside{treeAt.x + 0.1F, treeAt.y + 0.05F};
	PlacementExecutor executor(reg);
	World			  world;
	EntityID		  agent = spawnAgent(world, inside);
	PlacedObstacleCollisionSystem& sys = wire(world, executor);

	SpatialIndex index;
	PlacedEntity pe;
	pe.defName	= "Test_PlacedRectTreeLate";
	pe.offset = assets::ChunkOffset::of(kLanding + treeAt);
	index.insert(pe);
	assets::AsyncChunkPlacementResult result{};
	result.coord		= (kLanding + glm::vec2(treeAt.x, treeAt.y)).chunk();
	result.spatialIndex = std::move(index);
	executor.storeChunkResult(std::move(result));
	sys.update(0.0F);
	EXPECT_EQ(world.getComponent<ecs::Location>(agent)->point, kLanding + inside);
}

// A tree mirrored by a negative scale is collided with like any other: its box is the same size
// (|scale| times the padded half extents), its offset mirrored through its position, the box the mesh
// ring nav cuts (nav::placedObstacleOutline).
TEST_F(PlacedObstacleCollisionSystemTest, MirroredTreeIsCollidedWith) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition tree;
	tree.defName					 = "Test_MirroredRect";
	tree.setCollision(0, {.type = CollisionShapeType::Rect, .offsetMeters = {0.5F, 0.0F}, .halfExtentsMeters = {0.3F, 0.3F}});
	reg.registerTestDefinition(tree);

	const glm::vec2				 treeAt{50.0F, 50.0F};
	const world::ChunkCoordinate coord = (kLanding + glm::vec2(treeAt.x, treeAt.y)).chunk();
	PlacementExecutor			 executor(reg);
	{
		SpatialIndex index;
		PlacedEntity pe;
		pe.defName	= "Test_MirroredRect";
		pe.offset = assets::ChunkOffset::of(kLanding + treeAt);
		pe.scale	= -1.0F;
		index.insert(pe);
		assets::AsyncChunkPlacementResult result{};
		result.coord		= coord;
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
	}

	// Mirrored, the box's centre is 0.5 m WEST of the tree; an agent 0.1 m east of that centre is
	// inside it and is pushed out east, to the box's side 0.35 m from its centre.
	const world::WorldPoint boxCentre = (kLanding + treeAt) + glm::vec2{-0.5F, 0.0F};
	World			world;
	const EntityID	agent = spawnBeside(world, boxCentre, {0.1F, 0.0F});
	wire(world, executor).update(0.0F);
	EXPECT_NEAR(metersFrom(world, boxCentre, agent).x, 0.3F + kPadMeters, kPlaceRoundingMeters)
		<< "the mirrored tree was not collided with";
}

// A collider 2.7 m from its entity's position, past where the query box used to reach, is still
// found: an agent on it is pushed out, and one at the entity's position, off the rect, is left alone.
TEST_F(PlacedObstacleCollisionSystemTest, ColliderFarFromItsPositionIsFound) {
	AssetRegistry& reg = AssetRegistry::Get();

	const glm::vec2				 rockAt{20.0F, 20.0F};
	const world::ChunkCoordinate coord = (kLanding + glm::vec2(rockAt.x, rockAt.y)).chunk();
	PlacementExecutor			 executor(reg);
	{
		SpatialIndex index;
		PlacedEntity pe;
		pe.defName	  = kFarColliderDefName;
		pe.templateId = loadFarColliderDef(reg);
		ASSERT_NE(pe.templateId, 0U);
		pe.offset = assets::ChunkOffset::of(kLanding + rockAt);
		index.insert(pe);
		assets::AsyncChunkPlacementResult result{};
		result.coord		= coord;
		result.spatialIndex = std::move(index);
		executor.storeChunkResult(std::move(result));
	}

	const world::WorldPoint boxCentre = (kLanding + rockAt) + kFarColliderOffset;
	const glm::vec2 atOrigin  = rockAt + glm::vec2{0.02F, 0.01F};
	World			world;
	const EntityID	onDrawing  = spawnBeside(world, boxCentre, {0.05F, 0.0F});
	const EntityID	onPosition = spawnAgent(world, atOrigin);
	wire(world, executor).update(0.0F);

	EXPECT_NEAR(metersFrom(world, boxCentre, onDrawing).x, kFarColliderHalfExtent + kPadMeters, kPlaceRoundingMeters) << "the far collider was not found";
	EXPECT_EQ(world.getComponent<ecs::Location>(onPosition)->point, kLanding + atOrigin);
}

// An ECS entity with a collider, as spawning makes it, is a body like a placed one once nav has it in
// the mesh: an agent inside it is pushed out. Moved, it is pushed against where it now stands and no
// longer where it stood; removed, nowhere.
TEST_F(PlacedObstacleCollisionSystemTest, AgentInsideAColliderEntityIsPushedOut) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition box;
	box.defName = "Test_SpawnedColliderBox";
	box.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.5F, 0.5F}});
	reg.registerTestDefinition(box);

	const world::WorldPoint boxAt	= fromLanding(20.0F, 20.0F);
	const world::WorldPoint movedTo = fromLanding(30.0F, 20.0F);
	const glm::vec2	  offset{0.1F, 0.05F};
	PlacementExecutor executor(reg);
	World			  world;
	const EntityID	  entity = world.createEntity();
	ecs::setPosition(world, entity, boxAt);
	world.addComponent<Rotation>(entity, Rotation{0.0F});
	world.addComponent<Appearance>(entity, Appearance{"Test_SpawnedColliderBox"});
	const EntityID				   inside = spawnBeside(world, boxAt, offset);
	PlacedObstacleCollisionSystem& sys	  = wire(world, executor);
	auto&						   nav	  = world.getSystem<NavigationSystem>();
	ASSERT_TRUE(nav.placedObstacleInNavMesh(entity));
	sys.update(0.0F);
	EXPECT_NEAR(metersFrom(world, boxAt, inside).x, 0.5F + kPadMeters, kPlaceRoundingMeters) << "not pushed out of the entity";

	ecs::setPosition(world, entity, movedTo);
	const EntityID atOld = spawnBeside(world, boxAt, offset);
	const EntityID atNew = spawnBeside(world, movedTo, offset);
	nav.finishPendingBuilds();
	sys.update(0.0F);
	EXPECT_TRUE(isNear(metersFrom(world, boxAt, atOld), offset)) << "pushed against where it stood";
	EXPECT_NEAR(metersFrom(world, movedTo, atNew).x, 0.5F + kPadMeters, kPlaceRoundingMeters) << "not pushed out where it stands";

	world.destroyEntity(entity);
	const EntityID afterRemoval = spawnBeside(world, movedTo, offset);
	nav.finishPendingBuilds();
	sys.update(0.0F);
	EXPECT_TRUE(isNear(metersFrom(world, movedTo, afterRemoval), offset)) << "pushed against a removed entity";
}

// A parts item's colliders are pushed against through the entity-keyed gate, each ring at the item's turn: an agent
// inside the second of two cabinets is pushed out of it, and one in the gap between them is left alone
// (rotatable-placed-items 11.2).
TEST_F(PlacedObstacleCollisionSystemTest, AgentInsideAPartsItemsSecondRingIsPushedOut) {
	AssetRegistry&	reg = AssetRegistry::Get();
	AssetDefinition pair;
	pair.defName   = "Test_PushedPartsPair";
	pair.assetType = assets::AssetType::Parts;
	pair.parts	   = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
	for (const float side : {-1.0F, 1.0F}) {
		const float near = side * 0.5F;
		const float far	 = side * 1.1F;
		pair.partsColliders.push_back({.type		 = CollisionShapeType::Polygon,
									   .pointsMeters = {{std::min(near, far), -0.3F}, {std::max(near, far), -0.3F}, {std::max(near, far), 0.3F}, {std::min(near, far), 0.3F}}});
	}
	reg.registerTestDefinition(pair);

	// A quarter turn stands the cabinets along y, the second (local +x) at +0.8 m.
	const world::WorldPoint pairAt = fromLanding(20.0F, 20.0F);
	PlacementExecutor executor(reg);
	World			  world;
	const EntityID	  entity = world.createEntity();
	ecs::setPosition(world, entity, pairAt);
	world.addComponent<Rotation>(entity, Rotation{std::numbers::pi_v<float> * 0.5F});
	world.addComponent<Appearance>(entity, Appearance{"Test_PushedPartsPair"});
	const EntityID				   inSecond = spawnBeside(world, pairAt, {0.05F, 0.75F});
	const EntityID				   inGap	= spawnBeside(world, pairAt, {0.05F, 0.0F});
	PlacedObstacleCollisionSystem& sys		= wire(world, executor);
	ASSERT_TRUE(world.getSystem<NavigationSystem>().placedObstacleInNavMesh(entity));
	sys.update(0.0F);
	const glm::vec2 pushed = metersFrom(world, pairAt, inSecond);
	EXPECT_TRUE(std::abs(pushed.x) >= 0.3F - kPlaceRoundingMeters || pushed.y <= 0.5F + kPlaceRoundingMeters ||
				pushed.y >= 1.1F - kPlaceRoundingMeters)
		<< "still inside the second cabinet at (" << pushed.x << ", " << pushed.y << ")";
	EXPECT_TRUE(isNear(metersFrom(world, pairAt, inGap), {0.05F, 0.0F})) << "the gap is open";
}
