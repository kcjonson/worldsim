#include "PlayerVisibilitySystem.h"

#include "DoorSystem.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include "../World.h"
#include "../ColonyMembership.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Colonist.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Transform.h"


#include <ecs/EntityPosition.h>
#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/OpaqueOpenings.test.h>
#include <globe/SeenCells.h>
#include <globe/SpaceGrid.h>
#include <predicates/Predicates.h>
#include <visibility/ForestShape.h>
#include <visibility/SightClip.h>
#include <visibility/SightPolygon.h>
#include <vision/globe/LaidGround.test.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>
#include <ticks/Tick.h>
#include <world/coordinates/WorldPointTestSupport.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

using namespace ecs;
using geometry::Vec2i64;
using vision::globe::testing::kRoundingMm;
using vision::globe::testing::nearerByRounding;

namespace {

	constexpr float kSight = kDefaultSightRadius;

	// Millimetres east and south of the landing, as every scene here is written.
	Vec2i64 fromLandingMm(const world::WorldPoint& point) {
		return construction::test::millimeters(point);
	}

	// Whether north turns so fast here that his sight's sides are others a step on. A leg then runs to more corners and ends
	// sooner, and what is told by side is taken over with up to 36 mm less at the sight's length (SightTurn::sides).
	bool northTurnsUnderHim() {
		return std::abs(world::test::testPlace().latitude) > 89.9;
	}

	// A bright shape there.
	struct DrawnOnTheGround {
		std::vector<Vec2i64> outline;
		std::vector<bool>	 rim;
	};
	std::optional<DrawnOnTheGround> onTheGround(const PlayerVisibilitySystem::DrawnShape* drawn) {
		if (drawn == nullptr) {
			return std::nullopt;
		}
		DrawnOnTheGround result{.rim = drawn->rim};
		for (const Vec2i64& vertex : drawn->outline) {
			result.outline.push_back(fromLandingMm(drawn->frame.point(vertex)));
		}
		return result;
	}

	// The ground drawn bright for him with the picture at the simulation's own time.
	template <typename AnyColony>
	const PlayerVisibilitySystem::DrawnShape* drawnNow(const AnyColony& colony, EntityID colonist) {
		return colony.visibility.drawnVisible(colonist, ecs::placeOf(colony.world, colonist));
	}

	std::optional<std::vector<Vec2i64>> outlineOf(const PlayerVisibilitySystem::DrawnShape* drawn) {
		std::optional<DrawnOnTheGround> shape = onTheGround(drawn);
		return shape.has_value() ? std::optional(std::move(shape->outline)) : std::nullopt;
	}

	// Vision every frame, so each frame's sight shape is the one this frame's position gives.
	struct Colony {
		World					world;
		TimeSystem& clock = world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem&			vision	   = world.registerSystem<VisionSystem>();
		PlayerVisibilitySystem& visibility = world.registerSystem<PlayerVisibilitySystem>();

		Colony() { vision.setUpdateInterval(1); }

		EntityID addColonist(glm::vec2 at) {
			const EntityID colonist = world.createEntity();
			ecs::setPosition(world, colonist, kLanding + at);
			world.addComponent<Colonist>(colonist, Colonist{"Test"});
			joinColony(world, colonist);
			world.addComponent<Memory>(colonist, Memory{});
			world.getComponent<Memory>(colonist)->owner = colonist;
			return colonist;
		}

		void tick() { world.update(0.016F); }

		void standAt(EntityID colonist, glm::vec2 at) {
			ecs::setPosition(world, colonist, kLanding + at);
			tick();
		}

		// Walks from where he stands to `to` in steps of `stepMeters`, one a frame.
		void walk(EntityID colonist, glm::vec2 to, float stepMeters) {
			const glm::vec2 from  = world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point);
			const int		steps = static_cast<int>(std::ceil(glm::distance(from, to) / stepMeters));
			for (int step = 1; step <= steps; ++step) {
				standAt(colonist, from + (to - from) * (static_cast<float>(step) / static_cast<float>(steps)));
			}
		}

		// Removes him, which ends his leg on the next frame, and lets the budget commit everything pending.
		void remove(EntityID colonist) {
			world.destroyEntity(colonist);
			tick();
			for (int frame = 0; frame < 5000 && (visibility.seenArea().shapesPending() > 0 || visibility.seenArea().sweepsWaiting() > 0); ++frame) {
				tick();
			}
			ASSERT_EQ(visibility.seenArea().shapesPending(), 0U);
		}
	};

	// Drawn in one frame, so that walls that meet are given the same end.
	void buildWall(construction::ConstructionWorld& walls, Vec2i64 from, Vec2i64 to) {
		const construction::SegmentCommitResult result =
			walls.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, walls.version());
		ASSERT_TRUE(result.ok());
		for (const construction::SegmentId segment : result.createdSegments) {
			walls.setSegmentState(segment, construction::FoundationState::Built);
		}
	}

	// Inside the sight polygon round the build of the shape's visibility polygon, by the 64-gon's
	// 36 mm sag and a margin: what of it the polygon holds is pending or in the record.
	bool withinSightOfBuild(const VisionSystem::SightShape& shape, const Vec2i64& point) {
		return shape.polygon == nullptr || geometry::withinDistanceOfSegment(shape.eye->millimeters(world::WorldPoint(construction::test::at(point))), {0, 0}, {0, 0}, std::llround(shape.radius * 1000.0F) - 50);
	}

	// The seen boxes hold everything the cover leaves showing (player-visibility.md 3.4): every point
	// of each committed triangle (its corners, edge midpoints and centre) and every vertex of each
	// pending outline lies in some box. Drawing culls to them, so a point outside would be lost.
	void expectSeenBoxesHoldWhatShows(const PlayerVisibilitySystem& visibility, int frame) {
		constexpr std::int64_t				  kAllMm = 200000;
		const geometry::globe::Planet&		  planet = world::WorldGrid::active().planet();
		const geometry::globe::Frame&		  ground = construction::test::landingFrame().globe();
		std::vector<geometry::globe::SpaceBox> boxes;
		visibility.appendSeenBoxes(geometry::globe::boxAt(planet, geometry::globe::directionOf(kLanding.place())).grown(kAllMm), boxes);
		const auto held = [&](const geometry::globe::Place& place) {
			const geometry::globe::SpaceBox at = geometry::globe::boxAt(planet, geometry::globe::directionOf(place));
			return std::ranges::any_of(boxes, [&at](const geometry::globe::SpaceBox& box) { return box.meets(at); });
		};
		std::vector<geometry::globe::FlatTriangle> triangles;
		geometry::globe::appendSeenTriangles(visibility.seenArea().record(), planet, ground, kAllMm, triangles);
		std::size_t outside = 0;
		for (const auto& [first, second, third] : triangles) {
			const auto	between = [](const Vec2i64& sum, std::int64_t count) { return Vec2i64{sum.x / count, sum.y / count}; };
			const std::array<Vec2i64, 7> points{
				first, second, third, between(first + second, 2), between(second + third, 2), between(third + first, 2), between(first + second + third, 3)
			};
			outside += static_cast<std::size_t>(std::ranges::count_if(points, [&](const Vec2i64& point) { return !held(ground.toPlace(point)); }));
		}
		const auto pending = visibility.seenArea().pendingInOrder();
		for (const geometry::globe::SeenShape* shape : pending) {
			outside += static_cast<std::size_t>(
				std::ranges::count_if(shape->outline, [&](const Vec2i64& point) { return !held(shape->frame.toPlace(point)); })
			);
		}
		EXPECT_EQ(outside, 0U) << "frame " << frame << ": " << triangles.size() << " triangles, " << pending.size() << " pending";
	}

} // namespace

// A straight walk of any length is one ring, pending while he walks and committed when the leg ends.
TEST(PlayerVisibilitySystem, StraightWalkIsOneRing) {
	Colony		   colony;
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	colony.tick();
	EXPECT_TRUE(colony.visibility.isVisible(kLanding + glm::vec2{kSight - 1.0F, 0.0F}));
	EXPECT_FALSE(colony.visibility.isVisible(kLanding + glm::vec2{kSight + 1.0F, 0.0F}));

	colony.walk(colonist, {200.0F, 0.0F}, 0.05F);
	EXPECT_EQ(colony.visibility.seenArea().ringsRegistered(), 0U);
	EXPECT_EQ(colony.visibility.seenArea().shapesPending(), 1U);
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + glm::vec2{100.0F, kSight - 1.0F})) << "the open leg is seen";
	EXPECT_FALSE(colony.visibility.isVisible(fromLanding(100.0F, 0.0F))) << "behind him, out of sight";

	colony.remove(colonist);
	EXPECT_EQ(colony.visibility.seenArea().ringsRegistered(), 1U);
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + glm::vec2{100.0F, kSight - 0.1F}));
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + glm::vec2{200.0F + kSight - 0.1F, 0.0F}));
	EXPECT_FALSE(colony.visibility.isSeen(kLanding + glm::vec2{200.0F + kSight + 0.1F, 0.0F}));
	EXPECT_FALSE(colony.visibility.isSeen(kLanding + glm::vec2{100.0F, kSight + 0.1F}));
}

// What a sleeper lies in stays seen, and isn't in the player's sight until he wakes.
TEST(PlayerVisibilitySystem, ASleeperHoldsNothingInSight) {
	Colony					colony;
	const EntityID			colonist = colony.addColonist({0.0F, 0.0F});
	const world::WorldPoint near = fromLanding(5.0F, 0.0F);
	colony.tick();
	ASSERT_TRUE(colony.visibility.isVisible(near));
	ASSERT_NE(colony.visibility.drawnVisible(colonist, kLanding), nullptr);

	const ActionValues sleep{.asleep = true};
	Action			   sleeping;
	sleeping.values = &sleep;
	colony.world.addComponent<Action>(colonist, sleeping);
	colony.tick();
	EXPECT_FALSE(colony.visibility.isVisible(near));
	EXPECT_TRUE(colony.visibility.isSeen(near));
	EXPECT_EQ(colony.visibility.drawnVisible(colonist, kLanding), nullptr);

	colony.world.getComponent<Action>(colonist)->clear();
	colony.tick();
	EXPECT_TRUE(colony.visibility.isVisible(near));
	EXPECT_NE(colony.visibility.drawnVisible(colonist, kLanding), nullptr);
}

// A human who left the colony is no colonist: what he sees is not in the player's sight, and his walk adds nothing to
// the seen record.
TEST(PlayerVisibilitySystem, ANonMembersSightRevealsNothing) {
	Colony		   colony;
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	leaveColony(colony.world, colonist);
	colony.tick();
	EXPECT_FALSE(colony.visibility.isVisible(kLanding + glm::vec2{kSight - 1.0F, 0.0F}));

	colony.walk(colonist, {40.0F, 0.0F}, 0.05F);
	EXPECT_EQ(colony.visibility.seenArea().shapesPending(), 0U);
	EXPECT_EQ(colony.visibility.seenArea().ringsRegistered(), 0U);
	EXPECT_FALSE(colony.visibility.isSeen(kLanding + glm::vec2{20.0F, kSight - 1.0F}));
}

// A wobble inside the slack keeps one leg; a turn ends it.
TEST(PlayerVisibilitySystem, TurnEndsTheLeg) {
	Colony		   colony;
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	for (int step = 1; step <= 1000; ++step) {
		const float x = 0.05F * static_cast<float>(step);
		colony.standAt(colonist, {x, 0.02F * std::sin(x)});
	}
	EXPECT_EQ(colony.visibility.seenArea().ringsRegistered(), 0U) << "20 mm either side of the line is inside the slack";
	colony.walk(colonist, {50.0F, 50.0F}, 0.05F);
	EXPECT_EQ(colony.visibility.seenArea().ringsRegistered(), 1U) << "the turn south ended the leg east";
	const std::size_t legs = colony.visibility.feedOf(colonist)->legsOpened();
	colony.remove(colonist);
	EXPECT_EQ(legs, 2U);
	EXPECT_TRUE(colony.visibility.seenArea().ringsRegistered() == 2U || northTurnsUnderHim()) << "what the second adds is one piece";
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + glm::vec2{50.0F + kSight - 0.1F, 50.0F}));
}

// A step longer than kSeenJumpMeters ends the leg, and nothing bridges the jump.
TEST(PlayerVisibilitySystem, JumpDoesNotBridge) {
	Colony		   colony;
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	colony.walk(colonist, {20.0F, 0.0F}, 0.05F);
	colony.standAt(colonist, {120.0F, 0.0F});
	colony.walk(colonist, {140.0F, 0.0F}, 0.05F);
	colony.remove(colonist);
	EXPECT_EQ(colony.visibility.seenArea().ringsRegistered(), 2U);
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(70.0F, 0.0F)));
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + glm::vec2{20.0F + kSight - 0.1F, 0.0F}));
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + glm::vec2{120.0F - kSight + 0.1F, 0.0F}));
}

// The landing is committed before anyone exists; a leg inside it registers nothing.
TEST(PlayerVisibilitySystem, LandingAndACoveredLeg) {
	Colony colony;
	colony.visibility.revealLanding(fromLanding(10.0F, 10.0F), 150.0F);
	EXPECT_EQ(colony.visibility.seenArea().ringsRegistered(), 1U);
	EXPECT_TRUE(colony.visibility.isSeen(fromLanding(110.0F, 10.0F)));
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(170.0F, 10.0F)));
	EXPECT_FALSE(colony.visibility.isVisible(fromLanding(10.0F, 10.0F))) << "seen is not visible";

	const std::uint64_t epoch	 = colony.visibility.epoch();
	const EntityID		colonist = colony.addColonist({0.0F, 0.0F});
	colony.walk(colonist, {50.0F, 30.0F}, 0.05F);
	colony.remove(colonist);
	EXPECT_EQ(colony.visibility.seenArea().ringsRegistered(), 1U);
	EXPECT_EQ(colony.visibility.seenArea().shapesDropped(), 1U);
	EXPECT_EQ(colony.visibility.epoch(), epoch);
}

// With a wall in sight his leg ends, and each polygon vision builds goes in cut to sight round its
// build, grown by the skirt: every point deep in a polygon within the leg radius of its build is
// seen, nothing past the skirt is, and the wall he saw is seen ground, its footprint in once.
// Walking the same way again registers nothing.
TEST(PlayerVisibilitySystem, IndoorPolygonsEnterSkirtedAndTheWallJoins) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {0, 0}, {0, 10000});

	Colony colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	const EntityID colonist = colony.addColonist({-60.0F, 5.0F});
	colony.walk(colonist, {-40.0F, 5.0F}, 0.05F);
	EXPECT_EQ(colony.visibility.seenArea().shapesPending(), 1U) << "outdoors: one open leg";

	const std::int64_t				  legMm = std::llround(kSight * 1000.0F) - vision::kSeenSlackMm;
	struct Look {
		world::Frame   eye;
		geometry::Ring polygon;
	};
	std::vector<Look>				  polygons;
	std::uint64_t					  revision = 0;
	for (int step = 1; step <= 400; ++step) {
		colony.standAt(colonist, {-40.0F + 0.05F * static_cast<float>(step), 5.0F});
		const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
		ASSERT_TRUE(shape.has_value());
		if (shape->polygon != nullptr && shape->polygonRevision != revision) {
			revision = shape->polygonRevision;
			polygons.push_back({*shape->eye, geometry::starClippedToConvex(*shape->polygon, {0, 0}, geometry::sightPolygon({0, 0}, legMm))});
		}
	}
	ASSERT_GT(polygons.size(), 10U) << "the wall came into sight";
	EXPECT_EQ(colony.visibility.footprintsEntered(), 1U) << "one wall, one band";
	EXPECT_TRUE(colony.visibility.isVisible(fromLanding(-0.11F, 5.0F))) << "short of the near face";
	EXPECT_FALSE(colony.visibility.isVisible(fromLanding(-0.05F, 5.0F))) << "sight ends at the near face, so the wall's top is out of it";
	colony.remove(colonist);
	const vision::globe::SeenArea& seen = colony.visibility.seenArea();
	ASSERT_GE(seen.ringsRegistered(), 3U) << "the leg, polygons, the wall";
	EXPECT_EQ(seen.shapesSkipped(), 0U);
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(2.0F, 5.0F))) << "behind the wall";
	EXPECT_TRUE(colony.visibility.isSeen(fromLanding(-1.0F, 5.0F)));
	EXPECT_TRUE(colony.visibility.isSeen(fromLanding(0.0F, 5.0F))) << "inside the wall's body: a seen wall is seen ground";
	EXPECT_TRUE(colony.visibility.isSeen(fromLanding(0.09F, 5.0F))) << "to the far face";
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(0.3F, 5.0F))) << "past the far face, never in sight";

	std::mt19937 random(23);
	for (const auto& [eye, polygon] : polygons) {
		for (int attempt = 0; attempt < 20; ++attempt) {
			const glm::vec2 point{-35.0F + 70.0F * static_cast<float>(random() % 1000) / 1000.0F, -25.0F + 60.0F * static_cast<float>(random() % 1000) / 1000.0F};
			const Vec2i64	millimetres = eye.millimeters(kLanding + point);
			if (geometry::pointInPolygon(millimetres, polygon) == geometry::PointInPolygon::Inside) {
				bool deep = true;
				for (std::size_t i = 0; i < polygon.size() && deep; ++i) {
					deep = !geometry::withinDistanceOfSegment(millimetres, polygon[i], polygon[(i + 1) % polygon.size()], 6);
				}
				EXPECT_TRUE(!deep || colony.visibility.isSeen(kLanding + point)) << "(" << point.x << ", " << point.y << ") lost";
			}
		}
	}

	const std::size_t ringsBefore = seen.ringsRegistered();
	const EntityID	  again		  = colony.addColonist({-40.0F, 5.0F});
	for (int step = 1; step <= 400; ++step) {
		colony.standAt(again, {-40.0F + 0.05F * static_cast<float>(step), 5.0F});
	}
	colony.remove(again);
	// By a pole a sweep's rim is less by the turn, and his second walk fills in what that left.
	EXPECT_LE(seen.ringsRegistered(), ringsBefore + (northTurnsUnderHim() ? 5U : 0U)) << "a re-walk registers nothing";
	EXPECT_EQ(colony.visibility.footprintsEntered(), 1U);
	assets::ConstructionRegistry::Get().clear();
}

// A corner's junction is tagged with its smaller wall's id, but joins the record when either wall is
// seen: here he stands by the larger-id wall with the corner out of his sight, so only that wall is
// seen, and the junction goes in with it.
TEST(PlayerVisibilitySystem, CornerJunctionJoinsWithEitherWall) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {0, 0}, {10000, 0});
	buildWall(walls, {10000, 0}, {10000, 60000});
	ASSERT_EQ(walls.segments().size(), 2U);
	construction::SegmentId hiddenWall = construction::kInvalidSegment;
	construction::SegmentId seenWall   = construction::kInvalidSegment;
	for (const construction::WallSegment& segment : walls.segments()) {
		const construction::Vertex* start = walls.getVertex(segment.v0);
		const construction::Vertex* end	  = walls.getVertex(segment.v1);
		if (std::abs(fromLandingMm(start->point).x - fromLandingMm(end->point).x) < 1000) {
			seenWall = segment.id;
		} else {
			hiddenWall = segment.id;
		}
	}
	ASSERT_GT(seenWall, hiddenWall) << "the wall he sees has the larger id";
	ASSERT_TRUE(walls.setOpeningState(walls.addOpening(seenWall, 0.5F, "Window", "Wood", "Regular"), construction::FoundationState::Built));

	Colony colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	const EntityID colonist = colony.addColonist({15.0F, 40.0F});
	colony.tick();
	const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
	ASSERT_TRUE(shape.has_value());
	ASSERT_NE(shape->segmentsSeen, nullptr);
	ASSERT_EQ(*shape->segmentsSeen, std::vector<construction::SegmentId>{seenWall}) << "only the larger-id wall is in sight";
	const PlayerVisibilitySystem::DrawnShape* drawn = drawnNow(colony, colonist);
	ASSERT_NE(drawn, nullptr);
	EXPECT_EQ(drawn->walls, std::vector<construction::SegmentId>{seenWall}) << "once, though he sees its window too";
	const std::uint64_t wallsRevision = drawn->wallsRevision;
	colony.standAt(colonist, {15.0F, 40.01F});
	EXPECT_EQ(drawnNow(colony, colonist)->wallsRevision, wallsRevision) << "a step short of a build changes no wall";

	buildWall(walls, {-90000, 0}, {-90000, 5000});
	colony.addColonist({-88.0F, 2.0F});
	colony.tick();
	const PlayerVisibilitySystem::DrawnShape* after = drawnNow(colony, colonist);
	ASSERT_NE(after, nullptr);
	EXPECT_EQ(after->walls, std::vector<construction::SegmentId>{seenWall}) << "and none of one built out of his sight";

	colony.remove(colonist);
	EXPECT_EQ(colony.visibility.footprintsEntered(), 3U) << "the seen wall's band and the junction, and the far wall";
	EXPECT_TRUE(colony.visibility.isSeen(fromLanding(9.95F, 0.05F))) << "the junction";
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(5.0F, 0.0F))) << "the hidden wall's body";
	assets::ConstructionRegistry::Get().clear();
}

// The containments of player-visibility.md 3.1 on a path that curves and wobbles: the disc drawn as
// visible round him lies in seen ground every frame, every seen point lies within sight of some
// position he held, and no point once seen stops being seen.
TEST(PlayerVisibilitySystem, DrawnVisibleInSeenInSweptOnAWobblingPath) {
	Colony					colony;
	glm::vec2				at{0.0F, 0.0F};
	const EntityID			colonist = colony.addColonist(at);
	std::vector<glm::vec2>	held{at};
	std::vector<glm::vec2>	seenPoints;
	std::mt19937			random(17);
	std::uniform_real_distribution<float> unit(-1.0F, 1.0F);
	const float drawnRadius = static_cast<float>(vision::drawnVisibleRadiusMm(std::llround(kSight * 1000.0F))) / 1000.0F;
	ASSERT_GT(drawnRadius, kSight - 0.2F);

	float heading = 0.0F;
	for (int frame = 1; frame <= 1500; ++frame) {
		heading += 0.004F * std::sin(static_cast<float>(frame) * 0.01F);
		const float stride = 0.1F + 0.1F * std::sin(static_cast<float>(frame) * 0.07F) * std::sin(static_cast<float>(frame) * 0.07F);
		const float wobble = 0.02F * std::sin(static_cast<float>(frame) * 0.9F);
		at += stride * glm::vec2{std::cos(heading), std::sin(heading)} + wobble * glm::vec2{-std::sin(heading), std::cos(heading)};
		colony.standAt(colonist, at);
		held.push_back(at);
		if (frame % 10 != 0) {
			continue;
		}
		for (int k = 0; k < 32; ++k) {
			const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(k) / 32.0F;
			const glm::vec2 drawn = at + drawnRadius * glm::vec2{std::cos(angle), std::sin(angle)};
			ASSERT_TRUE(colony.visibility.isSeen(kLanding + drawn)) << "frame " << frame << ": drawn visible but not seen, direction " << k;
		}
		for (int sample = 0; sample < 16; ++sample) {
			const float		offsetX = unit(random) * 35.0F;
			const float		offsetY = unit(random) * 35.0F;
			const glm::vec2 point	= at + glm::vec2{offsetX, offsetY};
			if (!colony.visibility.isSeen(kLanding + point)) {
				continue;
			}
			float nearest = std::numeric_limits<float>::max();
			for (const glm::vec2 position : held) {
				nearest = std::min(nearest, glm::distance(position, point));
			}
			ASSERT_LE(nearest, kSight + 0.01F) << "frame " << frame << ": seen but never in sight";
			seenPoints.push_back(point);
		}
		for (const glm::vec2 point : seenPoints) {
			ASSERT_TRUE(colony.visibility.isSeen(kLanding + point)) << "frame " << frame << ": (" << point.x << ", " << point.y << ") lost";
		}
	}
	colony.remove(colonist);
	EXPECT_GT(colony.visibility.seenArea().ringsRegistered(), 1U) << "the curve ended legs";
	for (const glm::vec2 point : seenPoints) {
		EXPECT_TRUE(colony.visibility.isSeen(kLanding + point)) << "(" << point.x << ", " << point.y << ") lost once committed";
	}
}

// A jump with walls in sight bridges nothing: the polygon built before it is not used after it, and
// no sweep crosses it.
TEST(PlayerVisibilitySystem, JumpWithWallsInSightDoesNotBridge) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {0, 0}, {0, 10000});

	Colony colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	const EntityID colonist = colony.addColonist({-20.0F, -5.0F});
	colony.walk(colonist, {-10.0F, -5.0F}, 0.05F);
	colony.standAt(colonist, {10.0F, -5.0F});
	colony.walk(colonist, {15.0F, -5.0F}, 0.05F);
	colony.remove(colonist);
	EXPECT_FALSE(colony.visibility.isSeen(kLanding + glm::vec2{0.0F, -5.0F - (kSight - 0.3F)})) << "within sight of the jump's line only";
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + glm::vec2{-10.0F, -5.0F - (kSight - 0.1F)}));
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + glm::vec2{10.0F, -5.0F - (kSight - 0.1F)}));
	assets::ConstructionRegistry::Get().clear();
}

// The containments of player-visibility.md 3.1 with walls in sight, walking past and through a
// doorway on a wobbling path: the bright shape the cover draws (vision's polygon cut to the disc of
// the drawn radius round where he stands) lies in seen ground every frame within sight of the
// polygon's build (beyond it, ahead of him, the cover's unseen fill hides it), every seen point lies
// within sight of some position he held (plus the skirt), and no point once seen stops being seen.
// Through the walk's sweeps and pieces, and once all is committed, the seen boxes hold the record.
TEST(PlayerVisibilitySystem, DrawnVisibleInSeenInSweptPastADoorway) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {-20000, 0}, {-500, 0});
	buildWall(walls, {500, 0}, {20000, 0});

	Colony				   colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	glm::vec2			   at{-12.0F, -3.0F};
	const EntityID		   colonist = colony.addColonist(at);
	std::vector<glm::vec2> held{at};
	std::vector<glm::vec2> seenPoints;
	std::mt19937		   random(29);
	std::uniform_real_distribution<float> unit(-1.0F, 1.0F);
	int					   drawnChecked = 0;

	for (int frame = 1; frame <= 900; ++frame) {
		const float stride = 0.03F + 0.03F * std::sin(static_cast<float>(frame) * 0.07F) * std::sin(static_cast<float>(frame) * 0.07F);
		const float wobble = 0.02F * std::sin(static_cast<float>(frame) * 0.9F);
		// East along the wall, then south through the door.
		at = frame <= 450 ? glm::vec2{at.x + stride, -3.0F + wobble} : glm::vec2{wobble, at.y + stride};
		if (frame == 451) {
			at = {0.0F, -3.0F};
		}
		colony.standAt(colonist, at);
		held.push_back(at);
		if (frame % 50 == 0) {
			expectSeenBoxesHoldWhatShows(colony.visibility, frame);
		}
		if (frame % 5 != 0) {
			continue;
		}
		const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
		ASSERT_TRUE(shape.has_value());
		const std::optional<std::vector<Vec2i64>> drawn = outlineOf(drawnNow(colony, colonist));
		ASSERT_TRUE(drawn.has_value()) << "frame " << frame;
		drawnChecked += shape->polygon != nullptr ? 1U : 0U;
		for (int sample = 0; sample < 24; ++sample) {
			const float	  alongX = unit(random);
			const float	  alongY = unit(random);
			const Vec2i64 point  = fromLandingMm(kLanding + (at + glm::vec2{alongX, alongY} * kSight));
			if (geometry::pointInPolygon(point, *drawn) != geometry::PointInPolygon::Inside || !withinSightOfBuild(*shape, point)) {
				continue;
			}
			bool deep = true;
			for (std::size_t i = 0; i < drawn->size() && deep; ++i) {
				deep = !geometry::withinDistanceOfSegment(point, (*drawn)[i], (*drawn)[(i + 1) % drawn->size()], geometry::nav::kSeenCoverToleranceMm + 1);
			}
			ASSERT_TRUE(!deep || colony.visibility.isSeen(construction::test::at(point))) << "frame " << frame << ": drawn visible but not seen at (" << point.x << ", " << point.y << ")";
		}
		for (int sample = 0; sample < 12; ++sample) {
			const float		offsetX = unit(random);
			const float		offsetY = unit(random);
			const glm::vec2 point	= at + glm::vec2{offsetX, offsetY} * 35.0F;
			if (!colony.visibility.isSeen(kLanding + point)) {
				continue;
			}
			float nearest = std::numeric_limits<float>::max();
			for (const glm::vec2 position : held) {
				nearest = std::min(nearest, glm::distance(position, point));
			}
			ASSERT_LE(nearest, kSight + 0.06F) << "frame " << frame << ": seen but never in sight";
			seenPoints.push_back(point);
		}
		for (const glm::vec2 point : seenPoints) {
			ASSERT_TRUE(colony.visibility.isSeen(kLanding + point)) << "frame " << frame << ": (" << point.x << ", " << point.y << ") lost";
		}
	}
	EXPECT_GT(drawnChecked, 100);
	colony.remove(colonist);
	for (const glm::vec2 point : seenPoints) {
		EXPECT_TRUE(colony.visibility.isSeen(kLanding + point)) << "(" << point.x << ", " << point.y << ") lost once committed";
	}
	EXPECT_GT(colony.visibility.seenArea().sweepsBuilt(), 0U);
	EXPECT_GT(colony.visibility.seenArea().ringsRegistered(), 10U);
	expectSeenBoxesHoldWhatShows(colony.visibility, 901);
	assets::ConstructionRegistry::Get().clear();
}

// On open ground, with nothing in sight, the bright shape is the sight polygon of the drawn radius less
// the rim ease's 400 mm inset round where he stands (sight-softening.md 6.3), to the forest shape's
// few millimetres; a sight too small to hold a leg draws none, since nothing records it.
TEST(PlayerVisibilitySystem, DrawnVisibleOutdoorsIsTheDiscRoundWhereHeStands) {
	Colony		   colony;
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	colony.walk(colonist, {4.0F, -2.0F}, 0.05F);
	const std::optional<std::vector<Vec2i64>> drawn = outlineOf(drawnNow(colony, colonist));
	ASSERT_TRUE(drawn.has_value());
	const Vec2i64	   standing = fromLandingMm(fromLanding(4.0F, -2.0F));
	const std::int64_t radiusMm = vision::drawnVisibleRadiusMm(std::llround(kSight * 1000.0F)) - 400;
	EXPECT_GE(drawn->size(), geometry::kSightSides - 1);
	for (const Vec2i64& vertex : *drawn) {
		EXPECT_TRUE(geometry::withinDistanceOfSegment(vertex, standing, standing, radiusMm + 2));
		EXPECT_FALSE(geometry::withinDistanceOfSegment(vertex, standing, standing, radiusMm - (northTurnsUnderHim() ? 8 + 36 : 8)));
	}

	const EntityID shortSighted = colony.addColonist({100.0F, 0.0F});
	colony.world.getComponent<Memory>(shortSighted)->sightRadius = 1.0F;
	colony.tick();
	EXPECT_FALSE(drawnNow(colony, shortSighted) != nullptr);
}

// With walls in sight the bright shape is vision's polygon cut to the disc round where he stands and
// the eased shape there, 400 mm inside it, so between vision's rebuilds its rim moves with him; the
// wall's face stays where it is.
TEST(PlayerVisibilitySystem, DrawnVisibleWithWallsInSightMovesWithHim) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {3000, -40000}, {3000, 40000});

	Colony		   colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	const EntityID	   colonist = colony.addColonist({0.0F, 0.0F});
	const std::int64_t drawnMm	= vision::drawnVisibleRadiusMm(std::llround(kSight * 1000.0F)) - 400;
	const auto		   byX		= [](const Vec2i64& first, const Vec2i64& second) { return first.x < second.x; };
	colony.tick();
	const std::uint64_t built = colony.vision.polygonBuildCount();
	for (int step = 0; step <= 4; ++step) {
		const float west = 0.1F * static_cast<float>(step);
		colony.standAt(colonist, {-west, 0.0F});
		const std::optional<std::vector<Vec2i64>> drawn = outlineOf(drawnNow(colony, colonist));
		ASSERT_TRUE(drawn.has_value());
		EXPECT_NEAR(static_cast<double>(std::min_element(drawn->begin(), drawn->end(), byX)->x), -1000.0 * west - static_cast<double>(drawnMm), 8.0)
			<< "the rim is the disc round where he stands, " << west << " m west";
		EXPECT_LE(std::max_element(drawn->begin(), drawn->end(), byX)->x, 3000) << "the wall bounds it";
		EXPECT_GT(std::max_element(drawn->begin(), drawn->end(), byX)->x, 2800);
	}
	EXPECT_EQ(colony.vision.polygonBuildCount(), built) << "all within one polygon";
	assets::ConstructionRegistry::Get().clear();
}

// Which sides of the bright shape are rim, the sides the feather is drawn on (sight-softening.md 7.2):
// in the open every side; beside a wall every side on the disc and none along the wall's face.
TEST(PlayerVisibilitySystem, DrawnRimSidesAreTheDiscsAndNotTheWallFace) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {3000, -40000}, {3000, 40000});

	Colony		   colony;
	const EntityID outdoors = colony.addColonist({-500.0F, 0.0F});
	colony.walk(outdoors, {-504.0F, 0.0F}, 0.05F);
	const std::optional<DrawnOnTheGround> open = onTheGround(drawnNow(colony, outdoors));
	ASSERT_TRUE(open.has_value());
	ASSERT_EQ(open->rim.size(), open->outline.size());
	EXPECT_TRUE(std::ranges::all_of(open->rim, [](bool rim) { return rim; }));

	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	colony.tick();
	const std::optional<DrawnOnTheGround> drawn = onTheGround(drawnNow(colony, colonist));
	ASSERT_TRUE(drawn.has_value());
	ASSERT_EQ(drawn->rim.size(), drawn->outline.size());
	const std::int64_t drawnMm = vision::drawnVisibleRadiusMm(std::llround(kSight * 1000.0F)) - 400;
	std::size_t		   faces   = 0;
	for (std::size_t side = 0; side < drawn->outline.size(); ++side) {
		const Vec2i64& from = drawn->outline[side];
		const Vec2i64& to	= drawn->outline[(side + 1) % drawn->outline.size()];
		const bool	   face = from.x > 2500 && to.x > 2500 && std::abs(from.x - to.x) < 50 &&
							(std::abs(from.y - to.y) > 1000 || std::abs(from.y) < 28000);
		faces += face ? 1 : 0;
		if (face) {
			EXPECT_FALSE(drawn->rim[side]) << "the wall's face, side " << side;
		} else {
			EXPECT_TRUE(geometry::withinDistanceOfSegment(from, {0, 0}, {0, 0}, drawnMm + 8)) << "side " << side;
			EXPECT_TRUE(drawn->rim[side]) << "on the disc, side " << side << " from " << from.x << "," << from.y << " to " << to.x << "," << to.y;
		}
	}
	EXPECT_GE(faces, 1U) << "the wall cuts the disc";
	assets::ConstructionRegistry::Get().clear();
}

// A closed room seen from outside: its outer face is several collinear outline edges (the corner
// junctions' short ends and the wall between), and the bright shape runs one side along them all. That
// side is a body face and draws no feather; tagged rim, it drew a 1.5 m fade on the lit ground in front
// of the wall, square-ended at the corners.
TEST(PlayerVisibilitySystem, DrawnRimSidesSkipARoomsOuterFace) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {21000, 5000}, {28000, 5000});
	buildWall(walls, {28000, 5000}, {28000, 10000});
	buildWall(walls, {28000, 10000}, {21000, 10000});
	buildWall(walls, {21000, 10000}, {21000, 5000});

	Colony colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	const EntityID colonist = colony.addColonist({10.5F, 8.4F});
	colony.tick();
	const std::optional<DrawnOnTheGround> drawn = onTheGround(drawnNow(colony, colonist));
	ASSERT_TRUE(drawn.has_value());
	ASSERT_EQ(drawn->rim.size(), drawn->outline.size());
	// A Standard wall is 0.2 m thick, so the west wall's outer face runs along x = 20.9 m, from the
	// north-west outer corner at y = 4.9 m to the south-west one at 10.1 m.
	constexpr std::int64_t kWestFaceMm	= 20900;
	std::int64_t		   faceLengthMm = 0;
	for (std::size_t side = 0; side < drawn->outline.size(); ++side) {
		const Vec2i64& from = drawn->outline[side];
		const Vec2i64& to	= drawn->outline[(side + 1) % drawn->outline.size()];
		if (std::abs(from.x - kWestFaceMm) <= 2 && std::abs(to.x - kWestFaceMm) <= 2) {
			faceLengthMm += std::abs(to.y - from.y);
			EXPECT_FALSE(drawn->rim[side]) << "the room's west face, side " << side << " from y " << from.y << " to " << to.y;
		}
	}
	EXPECT_NEAR(static_cast<double>(faceLengthMm), 5200.0, static_cast<double>(kRoundingMm)) << "he sees the whole west face, corner to corner";
	assets::ConstructionRegistry::Get().clear();
}

namespace {

	// The sides of `drawn` at least 0.3 m long with both ends within 60 mm of the line through `point`
	// along the unit `direction`, each checked not rim; their length, and the most an end lies off the
	// line. A stretch of rim crossing the line at the 18 degrees or more these tests make strays past
	// 60 mm within 0.3 m, so only the face's own sides are caught.
	struct FaceSides {
		double lengthMm	 = 0.0;
		double mostOffMm = 0.0;
	};
	FaceSides expectFaceNotRim(const DrawnOnTheGround& drawn, glm::dvec2 point, glm::dvec2 direction) {
		const auto offOf = [&](const Vec2i64& vertex) {
			return std::abs(direction.x * (static_cast<double>(vertex.y) - point.y) - direction.y * (static_cast<double>(vertex.x) - point.x));
		};
		constexpr double kCatchMm = 60.0;
		FaceSides		 sides;
		for (std::size_t side = 0; side < drawn.outline.size(); ++side) {
			const Vec2i64& from	  = drawn.outline[side];
			const Vec2i64& to	  = drawn.outline[(side + 1) % drawn.outline.size()];
			const double   length = std::hypot(static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y));
			if (length >= 300.0 && offOf(from) <= kCatchMm && offOf(to) <= kCatchMm) {
				sides.lengthMm += length;
				sides.mostOffMm = std::max({sides.mostOffMm, offOf(from), offOf(to)});
				EXPECT_FALSE(drawn.rim[side]) << "the wall's face, side " << side << " from " << from.x << "," << from.y << " to " << to.x << "," << to.y;
			}
		}
		return sides;
	}

} // namespace

// A long wall about 28 m off, which the drawn disc and the eased rim (29.44 m) cross at about 18
// degrees, turned to 12 headings and seen from 40 places: the face between the crossings is a body face
// though the clips step its ends off the face's line, here by up to 3 mm, past the 2 mm one edge allowed.
TEST(PlayerVisibilitySystem, AFaceCutShortByTheRimInTheOpenIsNotRim) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	double mostOffMm = 0.0;
	for (int heading = 0; heading < 12; ++heading) {
		const double	 angle = 0.13 * static_cast<double>(heading);
		const glm::dvec2 centre{27000.0, 3000.0};
		const glm::dvec2 along{std::sin(angle), std::cos(angle)};
		const glm::dvec2 normal{along.y, -along.x};
		construction::ConstructionWorld walls;
		buildWall(
			walls,
			{std::llround(centre.x - 40000.0 * along.x), std::llround(centre.y - 40000.0 * along.y)},
			{std::llround(centre.x + 40000.0 * along.x), std::llround(centre.y + 40000.0 * along.y)}
		);
		Colony colony;
		colony.vision.setConstructionWorld(&walls);
		colony.visibility.setConstructionWorld(&walls);
		const EntityID colonist = colony.addColonist({0.0F, 0.0F});
		for (int place = 0; place < 40; ++place) {
			const glm::dvec2 at{37.0 * static_cast<double>(place), 51.0 * static_cast<double>(place)};
			colony.standAt(colonist, {static_cast<float>(at.x / 1000.0), static_cast<float>(at.y / 1000.0)});
			const std::optional<DrawnOnTheGround> drawn = onTheGround(drawnNow(colony, colonist));
			ASSERT_TRUE(drawn.has_value());
			// A Standard wall is 0.2 m thick: its face toward him is 0.1 m off its line, on his side.
			const glm::dvec2 toward = glm::dot(at - centre, normal) > 0.0 ? normal : -normal;
			const FaceSides	 face	= expectFaceNotRim(*drawn, centre + 100.0 * toward, along);
			EXPECT_GT(face.lengthMm, 10000.0) << "heading " << heading << ", place " << place;
			mostOffMm = std::max(mostOffMm, face.mostOffMm);
		}
	}
	EXPECT_LT(mostOffMm, static_cast<double>(vision::kFaceDriftMm)) << "every face side's ends within the clips' drift";
	assets::ConstructionRegistry::Get().clear();
}

// Walking toward the end of a wall, the shadow behind it turns as he goes, so ground near the far
// rim past its edge is in sight from some positions only. The record holds every point that was in
// sight, with some margin, from every position over 0.12 m of his path: the sweep leaves no step
// deeper than kSeenSweepSpacingMm, where vision's 0.5 m rebuilds alone left half-metre teeth there.
TEST(PlayerVisibilitySystem, SeenEdgePastAShadowIsSweptNotStepped) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {0, 2000}, {0, 20000});

	Colony		   colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	const EntityID colonist = colony.addColonist({-40.0F, 0.0F});
	colony.walk(colonist, {-5.0F, 0.0F}, 0.05F);
	std::vector<geometry::OccluderSegment> occluders;
	const geometry::globe::Frame&		   ground = construction::test::landingFrame().globe();
	for (const std::int32_t body : colony.vision.walls().within(ground, 100000)) {
		const vision::SightBody wall = colony.vision.walls().sightBody(body, ground);
		occluders.insert(occluders.end(), wall.edges.begin(), wall.edges.end());
	}
	ASSERT_FALSE(occluders.empty());
	colony.remove(colonist);
	EXPECT_GT(colony.visibility.seenArea().sweepsBuilt(), 0U);

	static constexpr std::int64_t kPathStepMm = 20;
	static constexpr std::int64_t kWindowMm	  = 120;
	const std::int64_t			  reachMm	  = std::llround(kSight * 1000.0F) - vision::kSeenSlackMm - 150;
	const auto					  inSightFrom = [&](const Vec2i64& from, const Vec2i64& point) {
		 return geometry::hasLineOfSight(from, point, reachMm + kWindowMm, occluders);
	};
	std::mt19937 random(41);
	int			 sweptPoints = 0;
	int			 missing	 = 0;
	for (int sample = 0; sample < 600; ++sample) {
		const std::int64_t x = static_cast<std::int64_t>(random() % 25001);
		const std::int64_t y = static_cast<std::int64_t>(random() % 25001);
		const Vec2i64	   point{x, y};
		bool			   swept = false;
		for (std::int64_t along = -40000 + kWindowMm; along <= -5000 && !swept; along += kPathStepMm) {
			const Vec2i64 at{along, 0};
			if (!geometry::withinDistanceOfSegment(point, at, at, reachMm)) {
				continue;
			}
			swept = true;
			for (std::int64_t back = 0; back <= kWindowMm && swept; back += 10) {
				swept = inSightFrom({along - back, 0}, point);
			}
		}
		if (!swept) {
			continue;
		}
		++sweptPoints;
		if (!colony.visibility.isSeen(construction::test::at(point))) {
			++missing;
			ADD_FAILURE() << "(" << point.x << ", " << point.y << ") was in sight but is not seen";
		}
	}
	EXPECT_GT(sweptPoints, 50);
	EXPECT_EQ(missing, 0);
	assets::ConstructionRegistry::Get().clear();
}

// Seen never shrinks (rule 16): walking toward the end of a wall, the shadow behind it widens as he
// goes, so ground near the far rim past its edge leaves his sight. Every frame, every point sampled
// near that rim that the record or a pending shape held is still held, and when he stops and is
// removed everything pending is committed.
TEST(PlayerVisibilitySystem, SeenNeverShrinksTowardAWideningShadow) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	buildWall(walls, {0, 2000}, {0, 20000});

	Colony		   colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	const EntityID colonist = colony.addColonist({-16.0F, 0.0F});
	colony.tick();

	// Points 0.2 m apart behind the wall, in the band his sight's rim crosses over the walk.
	static constexpr float kStartX = -16.0F;
	static constexpr float kEndX   = -6.0F;
	std::vector<glm::vec2> samples;
	for (float x = 0.3F; x <= kSight; x += 0.2F) {
		for (float y = 2.0F; y <= kSight; y += 0.2F) {
			const float fromStart = glm::distance(glm::vec2{x, y}, glm::vec2{kStartX, 0.0F});
			const float fromEnd	  = glm::distance(glm::vec2{x, y}, glm::vec2{kEndX, 0.0F});
			if (fromEnd < kSight + 0.6F && fromStart > kSight - 0.6F) {
				samples.push_back({x, y});
			}
		}
	}
	ASSERT_GT(samples.size(), 1000U);
	std::vector<bool> held(samples.size(), false);
	int				  everHeld = 0;
	auto			  check	   = [&](const char* when) {
		 for (std::size_t i = 0; i < samples.size(); ++i) {
			 const bool now = colony.visibility.isSeen(kLanding + samples[i]);
			 if (held[i]) {
				 ASSERT_TRUE(now) << when << ": (" << samples[i].x << ", " << samples[i].y << ") was seen and is not";
			 }
			 everHeld += !held[i] && now ? 1 : 0;
			 held[i] = held[i] || now;
		 }
	};
	for (int step = 1; step <= 200; ++step) {
		colony.standAt(colonist, {kStartX + (kEndX - kStartX) * static_cast<float>(step) / 200.0F, 0.0F});
		check("walking");
	}
	for (int frame = 0; frame < 10; ++frame) {
		colony.tick();
		check("resting");
	}
	colony.remove(colonist);
	check("committed");
	EXPECT_GT(everHeld, 100);
	assets::ConstructionRegistry::Get().clear();
}

namespace {

	// A colony among placed rings, updated as the game runs it, and a colonist walking with an active MovementTarget.
	struct ForestColony {
		World					world;
		TimeSystem&				clock	   = world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem&			vision	   = world.registerSystem<VisionSystem>();
		NavigationSystem&		navigation = world.registerSystem<NavigationSystem>();
		PlayerVisibilitySystem& visibility = world.registerSystem<PlayerVisibilitySystem>();
		std::int64_t			nextKind   = 1;

		static constexpr const char* kTrunkDefName = "Test_Trunk";

		// Procedural, so tall (sight-softening.md 2.2).
		ForestColony() {
			assets::AssetDefinition trunk;
			trunk.defName = kTrunkDefName;
			assets::AssetRegistry::Get().registerTestDefinition(trunk);
		}
		~ForestColony() { assets::AssetRegistry::Get().clearDefinitions(); }

		// A square ring `sideMeters` wide round `centre`, arriving at `arrivedMs` on the clock, by default
		// long ago.
		void place(glm::vec2 centre, float sideMeters, std::int64_t arrivedMs = -1000000000) {
			const std::int64_t					half = std::llround(sideMeters * 500.0F);
			const NavigationSystem::SolidChange trunk{
				.key = {(kLanding + centre).place(), nextKind++},
				.isIn = true,
				.defName = kTrunkDefName,
				.outlines = {{{-half, -half}, {half, -half}, {half, half}, {-half, half}}}
			};
			vision.takeSolids({&trunk, 1}, arrivedMs);
		}

		// Trunks `sideMeters` wide at random, one to `spacingMeters` squared over the box, none within 1.5 m
		// of the line y = 0.
		void plant(glm::vec2 low, glm::vec2 high, float spacingMeters, float sideMeters, std::uint32_t seed) {
			std::mt19937						  random(seed);
			std::uniform_real_distribution<float> across(low.x, high.x);
			std::uniform_real_distribution<float> along(low.y, high.y);
			const int count = static_cast<int>((high.x - low.x) * (high.y - low.y) / (spacingMeters * spacingMeters));
			for (int planted = 0; planted < count;) {
				const glm::vec2 at{across(random), along(random)};
				if (std::abs(at.y) > 1.5F) {
					place(at, sideMeters);
					++planted;
				}
			}
		}

		EntityID addColonist(glm::vec2 at, float metersPerSecond = 2.0F) {
			const EntityID colonist = world.createEntity();
			ecs::setPosition(world, colonist, kLanding + at);
			world.addComponent<Colonist>(colonist, Colonist{"Test"});
			joinColony(world, colonist);
			world.addComponent<Memory>(colonist, Memory{});
			world.getComponent<Memory>(colonist)->owner = colonist;
			world.addComponent<MovementTarget>(
				colonist, MovementTarget{.target = kLanding + (at + glm::vec2{1000.0F, 0.0F}), .speed = metersPerSecond, .active = true}
			);
			return colonist;
		}

		// One update: he walks east its stride, `sideways` his offset from the line y = 0.
		void step(EntityID colonist, float sideways) {
			const glm::vec2 at = world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point);
			ecs::setPosition(world, colonist, kLanding + glm::vec2{at.x + world.getComponent<MovementTarget>(colonist)->speed * ticks::kSeconds, sideways});
			world.update(ticks::kSeconds);
		}

		void remove(EntityID colonist) {
			world.destroyEntity(colonist);
			world.update(ticks::kSeconds);
			for (int frame = 0; frame < 5000 && visibility.seenArea().shapesPending() > 0; ++frame) {
				world.update(ticks::kSeconds);
			}
			ASSERT_EQ(visibility.seenArea().shapesPending(), 0U);
		}
	};

	// A shape's support along each side's normal from `centre`, in millimetres.
	std::array<double, geometry::kSightSides> supportsOf(const std::vector<Vec2i64>& shape, const Vec2i64& centre) {
		std::array<double, geometry::kSightSides> supports{};
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			double most = -1e300;
			for (const Vec2i64& vertex : shape) {
				most = std::max(
					most,
					(static_cast<double>(geometry::kSightSideNormals[side][0]) * static_cast<double>(vertex.x - centre.x) +
					 static_cast<double>(geometry::kSightSideNormals[side][1]) * static_cast<double>(vertex.y - centre.y)) /
						static_cast<double>(geometry::kSightSideNormalScale)
				);
			}
			supports[side] = most;
		}
		return supports;
	}

	double distanceOutside(const Vec2i64& point, const std::vector<Vec2i64>& ring) {
		if (geometry::pointInPolygon(point, ring) != geometry::PointInPolygon::Outside) {
			return 0.0;
		}
		double nearest = 1e300;
		for (std::size_t i = 0; i < ring.size(); ++i) {
			nearest = std::min(nearest, geometry::distanceToSegment(point, ring[i], ring[(i + 1) % ring.size()]));
		}
		return nearest;
	}

	// How far past the convex `ring` round `centre` the point lies along the ray from the centre through
	// it: 0 inside.
	double radiallyOutside(const Vec2i64& point, const Vec2i64& centre, const std::vector<Vec2i64>& ring) {
		const double directionX = static_cast<double>(point.x - centre.x);
		const double directionY = static_cast<double>(point.y - centre.y);
		const double length		= std::hypot(directionX, directionY);
		double		 boundary	= 1e300;
		for (std::size_t i = 0; i < ring.size(); ++i) {
			const double fromX = static_cast<double>(ring[i].x - centre.x);
			const double fromY = static_cast<double>(ring[i].y - centre.y);
			const double edgeX = static_cast<double>(ring[(i + 1) % ring.size()].x - ring[i].x);
			const double edgeY = static_cast<double>(ring[(i + 1) % ring.size()].y - ring[i].y);
			const double turn  = directionX * edgeY - directionY * edgeX;
			if (turn == 0.0) {
				continue;
			}
			const double along = (fromX * edgeY - fromY * edgeX) / turn;
			const double onEdge = (fromX * directionY - fromY * directionX) / turn;
			if (along > 0.0 && onEdge >= 0.0 && onEdge <= 1.0) {
				boundary = std::min(boundary, along * length);
			}
		}
		return std::max(0.0, length - boundary);
	}

	// A ring round zero in his build's frame, by the ground's own axes.
	geometry::Ring turnedToTheGround(const VisionSystem::SightShape& shape, geometry::Ring ring) {
		const Vec2i64 eye = fromLandingMm(shape.eye->origin());
		for (Vec2i64& vertex : ring) {
			vertex = fromLandingMm(shape.eye->point(vertex)) - eye;
		}
		return ring;
	}

	// For each side, how many sides before and after it lies the nearest that touches the convex ring at another corner. The
	// sides between only touch the corner the two make, so it is those two that move it.
	struct Beside {
		std::size_t before = 1;
		std::size_t after = 1;
	};
	std::array<Beside, geometry::kSightSides> besideOf(const geometry::Ring& ring) {
		std::array<Vec2i64, geometry::kSightSides> touched{};
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			const auto& [normalX, normalY] = geometry::kSightSideNormals[side];
			touched[side] = *std::ranges::max_element(ring, {}, [&](const Vec2i64& corner) { return (normalX * corner.x) + (normalY * corner.y); });
		}
		const auto isOneCorner = [&](std::size_t one, std::size_t other) {
			const Vec2i64 apart = touched[one % geometry::kSightSides] - touched[other % geometry::kSightSides];
			return std::max(std::abs(apart.x), std::abs(apart.y)) <= 2 * kRoundingMm;
		};
		std::array<Beside, geometry::kSightSides> result;
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			Beside& beside = result[side];
			while (beside.before < geometry::kSightSides / 4 && isOneCorner(side, side + geometry::kSightSides - beside.before)) {
				++beside.before;
			}
			while (beside.after < geometry::kSightSides / 4 && isOneCorner(side, side + beside.after)) {
				++beside.after;
			}
		}
		return result;
	}

	// The eased rim from frame to frame (sight-softening.md 6.3): on the frame a build restarts the ease
	// no side moves, and between, no side moves more than his walk over rimEaseMm of the ease's span,
	// from the shape drawn at the restart to the newest build's at the drawn radius. `sides` limits it to
	// the sides the polygon path's cut leaves to the ease.
	struct EaseWatch {
		std::int64_t							  sightMm = std::llround(kSight * 1000.0F);
		std::int64_t							  drawnMm = vision::drawnVisibleRadiusMm(std::llround(kSight * 1000.0F)) - 400;
		std::uint64_t							  lastBuild = 0;
		bool									  before	= false;
		Vec2i64									  lastAt{0, 0};
		std::array<double, geometry::kSightSides> previous{};
		std::array<double, geometry::kSightSides> start{};
		std::array<double, geometry::kSightSides> newest{};
		std::array<Beside, geometry::kSightSides> previousBeside{};

		void frame(const VisionSystem::SightShape& shape, const PlayerVisibilitySystem::DrawnShape& drawn, const vision::globe::SightFeed& feed, const world::WorldPoint& standing, int frameIndex, const std::vector<std::size_t>& sides) {
			const Vec2i64 at = fromLandingMm(standing);
			const double walked = before ? std::ceil(std::sqrt(geometry::dot(at - lastAt, at - lastAt).toDouble())) : 0.0;
			lastAt				= at;
			// By the sides of the build's eye, which the ease goes by and which by a pole face other ways than the landing's.
			geometry::Ring fromEye;
			for (const Vec2i64& vertex : drawn.outline) {
				fromEye.push_back(shape.eye->millimeters(drawn.frame.point(vertex)));
			}
			const std::array<double, geometry::kSightSides> now = supportsOf(fromEye, shape.eye->millimeters(standing));
			// This frame's walk moves the old ease on before a restart takes it as its start, so a restart
			// moves nothing past what the old ease gives this frame. By a pole its sides are told anew by the new build's, each
			// the lesser of the two it falls between.
			const std::array<Beside, geometry::kSightSides> beside = besideOf(fromEye);
			for (const std::size_t side : sides) {
				double span = std::abs(newest[side] - start[side]);
				// There a side may only touch the shape, moved by those beside it.
				if (northTurnsUnderHim()) {
					const std::size_t before = std::max(beside[side].before, previousBeside[side].before);
					const std::size_t after = std::max(beside[side].after, previousBeside[side].after);
					for (std::size_t other = side + geometry::kSightSides - before; other <= side + geometry::kSightSides + after; ++other) {
						span = std::max(span, std::abs(newest[other % geometry::kSightSides] - start[other % geometry::kSightSides]));
					}
				}
				EXPECT_TRUE(!before || (northTurnsUnderHim() && shape.buildRevision != lastBuild) || std::abs(now[side] - previous[side]) <= walked / 400.0 * span + 4.0 + static_cast<double>(kRoundingMm))
					<< "frame " << frameIndex << ", side " << side << (shape.buildRevision != lastBuild ? ", a restart" : "") << " moved "
					<< std::abs(now[side] - previous[side]) << " mm, walked " << walked << ", from " << start[side] << " to " << newest[side];
			}
			if (shape.buildRevision != lastBuild) {
				vision::SightRanges drawnRanges{};
				for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
					drawnRanges[side] = (*shape.ranges)[side] - (sightMm - drawnMm);
				}
				newest	  = supportsOf(geometry::forestShape({0, 0}, drawnRanges), {0, 0});
				start	  = now;
				// A side that only touches the shape starts from farther out than the shape shows.
				if (const std::optional<vision::SideOffsets> offsets = feed.drawnOffsets(); northTurnsUnderHim() && offsets.has_value()) {
					std::ranges::transform(*offsets, start.begin(), [](std::int64_t offset) { return static_cast<double>(offset); });
				}
				lastBuild = shape.buildRevision;
			}
			previous = now;
			previousBeside = beside;
			before	 = true;
		}
	};

	std::vector<std::size_t> everySide() {
		std::vector<std::size_t> sides(geometry::kSightSides);
		std::iota(sides.begin(), sides.end(), std::size_t{0});
		return sides;
	}

	void expectDrawnSeen(const PlayerVisibilitySystem& visibility, const PlayerVisibilitySystem::DrawnShape& drawn, int frameIndex) {
		for (std::size_t k = 0; k < drawn.outline.size(); ++k) {
			const Vec2i64& vertex = drawn.outline[k];
			const Vec2i64& next	  = drawn.outline[(k + 1) % drawn.outline.size()];
			ASSERT_TRUE(visibility.isSeen(drawn.frame.point(nearerByRounding(vertex, {0, 0})))) << "frame " << frameIndex << ": a drawn vertex not seen";
			ASSERT_TRUE(visibility.isSeen(drawn.frame.point(nearerByRounding({(vertex.x + next.x) / 2, (vertex.y + next.y) / 2}, {0, 0})))) << "frame " << frameIndex;
		}
	}

	// In the polygon, or off it by no more than the rounding of a cut.
	bool insideOrBeside(const Vec2i64& point, const geometry::Ring& polygon) {
		if (geometry::pointInPolygon(point, polygon) != geometry::PointInPolygon::Outside) {
			return true;
		}
		for (std::size_t side = 0; side < polygon.size(); ++side) {
			if (geometry::withinDistanceOfSegment(point, polygon[side], polygon[(side + 1) % polygon.size()], 2)) {
				return true;
			}
		}
		return false;
	}

} // namespace

// Walking a stand with a sideways wobble (sight-softening.md 6.2, 6.3): legs end by the spread and by turns; every update
// the bright
// shape is in the record or a pending shape; the eased rim moves no side more in an update than his walk
// over rimEaseMm of the ease's span, and nothing at a restart; and once he is gone no seen point lies
// farther from a shape a leg held (its build's ranges at the slack radius, where he stood) than 6.2's
// bounds in the landing's forest, 1.16 m as a distance and 1.58 m radially from where he stood.
TEST(PlayerVisibilitySystem, BrightShapeSeenEaseBoundedAndRecordNearTheShapesHeld) {
	ForestColony colony;
	colony.plant({-40.0F, -40.0F}, {80.0F, 40.0F}, 4.0F, 0.65F, 5);
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});

	struct Held {
		Vec2i64				 at;
		std::vector<Vec2i64> shape;
	};
	std::vector<Held> held;
	std::uint64_t	  lastBuild = 0;
	Vec2i64			  lastHeld{-1000000, 0};
	EaseWatch		  ease;
	int				  frames = 0;
	// Where he was a frame ago, as a picture behind the simulation draws him.
	std::optional<world::WorldPoint> behind;
	while (world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point).x < 40.0F) {
		const float x = world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point).x;
		colony.step(colonist, 0.3F * std::sin(0.8F * x));
		++frames;
		const Vec2i64								  at	= fromLandingMm(kLanding + world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point));
		const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
		ASSERT_TRUE(shape.has_value());
		ASSERT_EQ(shape->polygon, nullptr) << "no opaque body: off the polygon path";
		if (shape->buildRevision != lastBuild || std::abs(at.x - lastHeld.x) >= 100) {
			vision::SightRanges legRanges{};
			for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
				legRanges[side] = (*shape->ranges)[side] - vision::kSeenSlackMm;
			}
			geometry::Ring round = turnedToTheGround(*shape, geometry::forestShape({0, 0}, legRanges));
			for (Vec2i64& vertex : round) {
				vertex = vertex + at;
			}
			held.push_back({at, std::move(round)});
			lastHeld  = at;
			lastBuild = shape->buildRevision;
		}
		const std::optional<std::vector<Vec2i64>> drawn = outlineOf(drawnNow(colony, colonist));
		ASSERT_TRUE(drawn.has_value());
		expectDrawnSeen(colony.visibility, *drawnNow(colony, colonist), frames);
		ease.frame(*shape, *drawnNow(colony, colonist), *colony.visibility.feedOf(colonist), ecs::placeOf(colony.world, colonist), frames, everySide());
		if (behind.has_value()) {
			const PlayerVisibilitySystem::DrawnShape* late = colony.visibility.drawnVisible(colonist, *behind);
			ASSERT_NE(late, nullptr);
			expectDrawnSeen(colony.visibility, *late, frames);
		}
		behind = ecs::placeOf(colony.world, colonist);
	}
	const vision::globe::SightFeed& feed = *colony.visibility.feedOf(colonist);
	EXPECT_GT(feed.legsOpened(), 2U) << "legs ended on the walk";
	EXPECT_TRUE(feed.legsEndedBy(vision::LegEnd::Turn) > 0U || northTurnsUnderHim()) << "by a pole they end sooner";
	const std::size_t legs = feed.legsOpened();
	colony.remove(colonist);

	// Seen points away from the walk, where the record's edge is, against every shape a leg held.
	constexpr double distanceBound = 1160.0;
	constexpr double radialBound = 1580.0;
	double		 farthest		= 0.0;
	double		 farthestRadial = 0.0;
	int			 tested			= 0;
	for (float x = -35.0F; x <= 75.0F; x += 1.0F) {
		for (float y = -35.0F; y <= 35.0F; y += 1.0F) {
			const float fromWalk = x < 0.0F ? std::hypot(x, y) : (x > 40.0F ? std::hypot(x - 40.0F, y) : std::abs(y));
			if (fromWalk < 18.0F || !colony.visibility.isSeen(kLanding + glm::vec2{x, y})) {
				continue;
			}
			++tested;
			const Vec2i64 point		 = fromLandingMm(kLanding + glm::vec2{x, y});
			double		  nearest	 = 1e300;
			double		  radial  = 1e300;
			for (const Held& shape : held) {
				nearest				= std::min(nearest, distanceOutside(point, shape.shape));
				radial	= std::min(radial, radiallyOutside(point, shape.at, shape.shape));
				if (radial == 0.0) {
					break;
				}
			}
			farthest	   = std::max(farthest, nearest);
			farthestRadial = std::max(farthestRadial, radial);
			EXPECT_LE(nearest, distanceBound) << "(" << x << ", " << y << ") seen " << nearest << " mm past every shape a leg held";
			EXPECT_LE(radial, radialBound) << "(" << x << ", " << y << ") seen " << radial << " mm radially past every shape a leg held";
		}
	}
	EXPECT_GT(tested, 1000);
	std::printf("[ ForestLegs ] %zu legs, the record at most %.0f mm past the shapes held, %.0f mm radially\n", legs, farthest, farthestRadial);
}

// The spread past softLegToleranceMm ends a leg, the tolerance scaled by the distance between builds
// at his pace : 500 mm at 2 m/s and 2,500 mm at ten times that (sight-softening.md 6.6).
// Walking straight past a clump, a leg whose ranges spread 600 to 1,600 mm ends by the spread at 2 m/s
// and not at 20; past a denser clump, spreading more than 2,500 mm, it ends by the spread at 20 too.
TEST(PlayerVisibilitySystem, TheSpreadEndsALegByHisPacesTolerance) {
	EXPECT_EQ(vision::legToleranceMm(500, 2.0), 500);
	EXPECT_EQ(vision::legToleranceMm(500, 20.0), 2500);
	EXPECT_EQ(vision::legToleranceMm(500, 23.0), 2875) << "on a floor of 1.15";
	EXPECT_EQ(vision::legToleranceMm(500, 0.0), 500) << "never walked";

	// The most any side's range spread over the walk, and the legs the spread ended.
	const auto walkPast = [](int trunks, float metersPerSecond) {
		ForestColony colony;
		for (int trunk = 0; trunk < trunks; ++trunk) {
			colony.place({9.0F + 0.9F * static_cast<float>(trunk % 4), 6.0F + 0.9F * static_cast<float>(trunk / 4)}, 0.6F);
		}
		const EntityID		colonist = colony.addColonist({0.0F, 0.0F}, metersPerSecond);
		vision::SightRanges least{};
		vision::SightRanges most{};
		least.fill(std::numeric_limits<std::int64_t>::max());
		most.fill(0);
		while (world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point).x < 8.0F) {
			colony.step(colonist, 0.0F);
			const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
			for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
				least[side] = std::min(least[side], (*shape->ranges)[side]);
				most[side]	= std::max(most[side], (*shape->ranges)[side]);
			}
		}
		std::int64_t spread = 0;
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			spread = std::max(spread, most[side] - least[side]);
		}
		const vision::globe::SightFeed& feed = *colony.visibility.feedOf(colonist);
		EXPECT_EQ(feed.legsEndedBy(vision::LegEnd::Turn) + feed.legsEndedBy(vision::LegEnd::Jump), 0U) << "a straight walk";
		return std::pair{spread, feed.legsEndedBy(vision::LegEnd::Spread)};
	};
	const auto [spreadAtAWalk, endedAtAWalk] = walkPast(2, 2.0F);
	ASSERT_GT(spreadAtAWalk, 600);
	EXPECT_GT(endedAtAWalk, 0U) << "a " << spreadAtAWalk << " mm spread ends the leg at 2 m/s";
	const auto [spreadQuick, endedQuick] = walkPast(2, 20.0F);
	ASSERT_GT(spreadQuick, 600);
	ASSERT_LT(spreadQuick, 1600);
	EXPECT_EQ(endedQuick, 0U) << "a " << spreadQuick << " mm spread does not at 20 m/s";
	const auto [spreadDense, endedDense] = walkPast(8, 20.0F);
	ASSERT_GT(spreadDense, 2500);
	EXPECT_GT(endedDense, 0U) << "a " << spreadDense << " mm spread ends it at 20 m/s";
}

// From open ground into a stand and up to a tall opaque body and past it (sight-softening.md 5.1, 6.1, 6.3): he
// takes the open path, a leg, the polygon path, and a leg again; off the polygon path the bright shape
// is in the record or a pending shape every frame; and the rim behind him, west, moves only as the ease
// puts it across every change of path, wherever the tall body's shadow does not fall there.
TEST(PlayerVisibilitySystem, OpenGroundIntoForestToATallBodyAndOn) {
	ForestColony colony;
	colony.plant({20.0F, -30.0F}, {110.0F, 30.0F}, 4.0F, 0.65F, 9);
	colony.place({45.0F, 4.0F}, 1.6F);
	const EntityID colonist = colony.addColonist({-40.0F, 0.0F});

	// The way he came from, as the landing has it.
	const auto sidesFacingWest = [](const world::Frame& eye) {
		std::vector<std::size_t> west;
		const double			 turn = eye.turnTo(world::Frame::at(kLanding));
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			const double x = static_cast<double>(geometry::kSightSideNormals[side][0]);
			const double y = static_cast<double>(geometry::kSightSideNormals[side][1]);
			if (x * std::cos(turn) - y * std::sin(turn) < -0.9 * static_cast<double>(geometry::kSightSideNormalScale)) {
				west.push_back(side);
			}
		}
		return west;
	};
	std::vector<VisionSystem::SightPath> paths;
	EaseWatch							 ease;
	int									 frames = 0;
	while (world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point).x < 150.0F) {
		colony.step(colonist, 0.0F);
		++frames;
		const Vec2i64								  at	= fromLandingMm(kLanding + world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point));
		const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
		ASSERT_TRUE(shape.has_value());
		if (paths.empty() || paths.back() != shape->path) {
			paths.push_back(shape->path);
		}
		const std::optional<std::vector<Vec2i64>> drawn = outlineOf(drawnNow(colony, colonist));
		if (!drawn.has_value()) {
			continue;
		}
		if (shape->polygon == nullptr) {
			expectDrawnSeen(colony.visibility, *drawnNow(colony, colonist), frames);
		}
		// Past the tall body its shadow falls behind him, west, so only the walk up to it is read there.
		const bool westClear = shape->polygon == nullptr || at.x < 43000;
		ease.frame(*shape, *drawnNow(colony, colonist), *colony.visibility.feedOf(colonist), ecs::placeOf(colony.world, colonist), frames, westClear ? sidesFacingWest(*shape->eye) : std::vector<std::size_t>{});
	}
	using Path = VisionSystem::SightPath;
	EXPECT_EQ(paths, (std::vector<Path>{Path::Open, Path::Leg, Path::Polygon, Path::Leg, Path::Open}));
}

// Standing still while a ring arriving in sight rebuilds his shape at each pass, the bright rim does
// not move: a restart with no walk to blend takes the drawn shape as it is.
TEST(PlayerVisibilitySystem, StandingStillTheRimHoldsWhileARingArrives) {
	ForestColony colony;
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	colony.world.getComponent<MovementTarget>(colonist)->active = false;
	for (std::uint32_t update = 0; update < 4 * vision::kSightPassUpdates; ++update) {
		colony.world.update(ticks::kSeconds);
	}
	// The next is a pass.
	colony.place({10.0F, 0.0F}, 0.8F, std::llround(colony.clock.simulationSeconds() * 1000.0));
	colony.world.update(ticks::kSeconds);
	const std::optional<std::vector<Vec2i64>> first = outlineOf(drawnNow(colony, colonist));
	ASSERT_TRUE(first.has_value());
	const std::uint64_t builds = colony.vision.buildCount();
	for (int frame = 0; frame < 120; ++frame) {
		colony.world.update(ticks::kSeconds);
		EXPECT_EQ(outlineOf(drawnNow(colony, colonist)), first) << "frame " << frame;
	}
	EXPECT_GT(colony.vision.buildCount(), builds + 10) << "the arriving ring rebuilt his shape";
}

// A tall opaque body's inside is never in sight, so once a build's polygon sees its outline its footprint
// joins the record whole, as a seen wall's does (sight-softening.md 6.4); a tall body past his sight does
// not.
TEST(PlayerVisibilitySystem, ASeenTallBodysFootprintIsSeenGround) {
	ForestColony colony;
	colony.place({10.0F, 4.0F}, 1.6F);
	colony.place({100.0F, 4.0F}, 1.6F);
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	while (world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point).x < 6.0F) {
		colony.step(colonist, 0.0F);
	}
	colony.remove(colonist);
	EXPECT_TRUE(colony.visibility.isSeen(fromLanding(10.0F, 4.0F))) << "the near tall body's inside";
	EXPECT_TRUE(colony.visibility.isSeen(fromLanding(10.7F, 4.7F))) << "its far corner";
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(100.0F, 4.0F))) << "a tall body never in sight";
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(12.0F, 5.0F))) << "the ground in its shadow";
}

// No sweep where every opaque body in reach is placed (sight-softening.md 6.6): walking past a tall body
// on the polygon path builds no sweep point; with an opaque wall in reach as well, the walk is swept.
TEST(PlayerVisibilitySystem, OnlyAnOpaqueWallInReachSweepsThePolygonPath) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	const auto sweptWalkingPast = [](bool wall) {
		construction::ConstructionWorld walls;
		if (wall) {
			buildWall(walls, {20000, 2000}, {20000, 12000});
		}
		ForestColony colony;
		colony.vision.setConstructionWorld(&walls);
		colony.visibility.setConstructionWorld(&walls);
		colony.place({10.0F, 4.0F}, 1.6F);
		const EntityID colonist		 = colony.addColonist({0.0F, 0.0F});
		std::uint32_t  polygonUpdates = 0;
		while (world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point).x < 8.0F) {
			colony.step(colonist, 0.0F);
			polygonUpdates += colony.vision.sightShape(colonist)->polygon != nullptr ? 1U : 0U;
		}
		EXPECT_GT(polygonUpdates, ticks::updatesFor(3.0)) << "the tall body puts him on the polygon path";
		colony.remove(colonist);
		return colony.visibility.seenArea().sweepsBuilt();
	};
	EXPECT_EQ(sweptWalkingPast(false), 0U) << "a placed tall body alone";
	EXPECT_GT(sweptWalkingPast(true), 0U) << "a wall in reach";
	assets::ConstructionRegistry::Get().clear();
}

// Twelve colonists walking beside a long wall (sight-softening.md 6.6). At 10x they queue sweep points
// faster than four a tick builds them: the points waiting never pass kSeenSweepPointsMost, the queue
// thinning run by run (SeenArea's test reads the gaps it leaves); at 1x the budget keeps up and
// nothing is thinned. Either way the sweep's pieces never hold the shapes back, no shape waiting more
// than a few ticks to be cut, and everything drains once they stop.
TEST(PlayerVisibilitySystem, SweepBesideAWallIsBoundedAndHoldsNothingBack) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	for (const float metersPerSecond : {2.0F, 20.0F}) {
		construction::ConstructionWorld walls;
		buildWall(walls, {-60000, 6000}, {220000, 6000});
		ForestColony colony;
		colony.vision.setConstructionWorld(&walls);
		colony.visibility.setConstructionWorld(&walls);
		std::vector<EntityID> colonists;
		for (int walker = 0; walker < 12; ++walker) {
			colonists.push_back(colony.addColonist({-4.0F * static_cast<float>(walker), -1.0F - 0.3F * static_cast<float>(walker % 5)}, metersPerSecond));
		}
		const vision::globe::SeenArea& seen		= colony.visibility.seenArea();
		std::size_t				mostSweeps	= 0;
		std::size_t				mostWaiting = 0;
		std::size_t				waitingRun	= 0;
		std::size_t				longestRun	= 0;
		for (int update = 0; update < 160; ++update) {
			for (const EntityID colonist : colonists) {
				const glm::vec2 at = world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point);
				ecs::setPosition(colony.world, colonist, kLanding + glm::vec2{at.x + metersPerSecond * ticks::kSeconds, at.y});
			}
			colony.world.update(ticks::kSeconds);
			mostSweeps				 = std::max(mostSweeps, seen.sweepsWaiting());
			const std::size_t queued = seen.pending().shapesWaiting + seen.pending().piecesWaiting;
			mostWaiting				 = std::max(mostWaiting, queued);
			waitingRun				 = queued > 0 ? waitingRun + 1 : 0;
			longestRun				 = std::max(longestRun, waitingRun);
		}
		for (const EntityID colonist : colonists) {
			colony.world.destroyEntity(colonist);
		}
		for (int frame = 0; frame < 4000 && (seen.shapesPending() > 0 || seen.sweepsWaiting() > 0); ++frame) {
			colony.world.update(ticks::kSeconds);
		}
		const bool isQuick = metersPerSecond > 2.0F;
		std::printf(
			"[ SweepBesideAWall ] %.0f m/s: sweep points waiting at most %zu, built %zu, dropped %zu (runs whole %zu); shapes and pieces waiting at most "
			"%zu, the longest run %zu ticks\n",
			static_cast<double>(metersPerSecond),
			mostSweeps,
			seen.sweepsBuilt(),
			seen.sweepPointsDropped(),
			seen.sweepRunsDroppedWhole(),
			mostWaiting,
			longestRun
		);
		EXPECT_LE(mostSweeps, vision::kSeenSweepPointsMost);
		EXPECT_LE(longestRun, 30U) << "the sweep holds no shape back";
		EXPECT_EQ(seen.shapesPending(), 0U);
		EXPECT_EQ(seen.sweepsWaiting(), 0U);
		if (isQuick) {
			EXPECT_GT(seen.sweepPointsDropped(), 0U) << "the walls queue more than the budget builds";
		} else {
			EXPECT_EQ(seen.sweepPointsDropped(), 0U) << "at a walk the budget keeps up";
		}
	}
	assets::ConstructionRegistry::Get().clear();
}

// A jump (a teleport, or a long frame at 10x) opens a leg with no inherited shape; on a frame vision
// also rebuilds, the ease starts again from the newest build's shape, which the new leg holds, so the
// bright shape stays in the record or a pending shape on that frame and after. On the polygon path a
// jump drops his polygon: nothing is drawn until vision's next polygon at the new eye registers. Each
// jump comes 71 frames after the last, so the five land on all five frames of vision's interval.
TEST(PlayerVisibilitySystem, AJumpOnABuildFrameKeepsTheBrightShapeSeen) {
	for (const bool polygonPath : {false, true}) {
		ForestColony colony;
		colony.plant({-40.0F, -40.0F}, {200.0F, 40.0F}, 4.0F, 0.65F, 13);
		if (polygonPath) {
			for (float x = -40.0F; x <= 200.0F; x += 20.0F) {
				colony.place({x, 9.0F}, 1.6F);
			}
		}
		const EntityID colonist = colony.addColonist({0.0F, 0.0F});
		int			   frames	= 0;
		for (int jump = 0; jump < 5; ++jump) {
			for (int frame = 0; frame < 40; ++frame) {
				colony.step(colonist, 0.0F);
				++frames;
			}
			const glm::vec2 before	  = world::offset(kLanding, colony.world.getComponent<ecs::Location>(colonist)->point);
			const float	  landedAt = before.x + 5.0F;
			world::WorldPoint behind = ecs::placeOf(colony.world, colonist);
			ecs::setPosition(colony.world, colonist, kLanding + glm::vec2{landedAt, before.y});
			colony.world.update(ticks::kSeconds);
			bool drawnSince = false;
			int	 drawnBehind = 0;
			for (int after = 0; after < 30; ++after) {
				++frames;
				const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
				const std::optional<std::vector<Vec2i64>>	  drawn = outlineOf(drawnNow(colony, colonist));
				if (!polygonPath) {
					ASSERT_TRUE(drawn.has_value());
					expectDrawnSeen(colony.visibility, *drawnNow(colony, colonist), frames);
				} else {
					ASSERT_TRUE(shape.has_value());
					ASSERT_NE(shape->polygon, nullptr);
					// Drawn only once a polygon built at or past where he landed has registered.
					EXPECT_TRUE(!drawn.has_value() || world::offset(kLanding, shape->center).x >= landedAt - 0.01F) << "frame " << frames << ": a polygon from before the jump";
					drawnSince = drawnSince || drawn.has_value();
					// Drawn where he was a frame ago, on the first of these from before the jump, he is lit nothing his polygon
					// doesn't hold.
					if (const PlayerVisibilitySystem::DrawnShape* late = colony.visibility.drawnVisible(colonist, behind)) {
						for (const Vec2i64& vertex : late->outline) {
							ASSERT_TRUE(insideOrBeside(vertex, *shape->polygon)) << "frame " << frames;
						}
						++drawnBehind;
					}
				}
				behind = ecs::placeOf(colony.world, colonist);
				colony.step(colonist, 0.0F);
			}
			EXPECT_TRUE(!polygonPath || drawnSince) << "the next polygon draws";
			EXPECT_TRUE(!polygonPath || drawnBehind > 0);
		}
		if (!polygonPath) {
			EXPECT_EQ(colony.visibility.feedOf(colonist)->legsEndedBy(vision::LegEnd::Jump), 5U);
		}
	}
}

// The record takes a polygon-path shape cut to its forest rim, so a tall body past the rim, where the
// trees pull his sight in, is not seen and its footprint does not join the record as an island in
// unseen ground, though it lies inside the sight disc (sight-softening.md 6.4).
// On the polygon path in forest, every side of the bright shape that lies on its rim is tagged rim, and
// the tall body's shadow sides and faces are not (sight-softening.md 7.2).
TEST(PlayerVisibilitySystem, OnThePolygonPathInForestTheRimSidesAreRim) {
	ForestColony colony;
	colony.plant({-40.0F, -40.0F}, {40.0F, 40.0F}, 4.0F, 0.65F, 21);
	colony.place({6.0F, 0.0F}, 1.6F);
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	colony.world.getComponent<MovementTarget>(colonist)->active = false;
	for (int frame = 0; frame < 10; ++frame) {
		colony.world.update(ticks::kSeconds);
	}
	const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
	ASSERT_TRUE(shape.has_value());
	ASSERT_NE(shape->polygon, nullptr);
	const std::optional<DrawnOnTheGround> drawn = onTheGround(drawnNow(colony, colonist));
	ASSERT_TRUE(drawn.has_value());
	const std::size_t count = drawn->outline.size();
	for (std::size_t side = 0; side < count; ++side) {
		const Vec2i64& from = drawn->outline[side];
		const Vec2i64& to	= drawn->outline[(side + 1) % count];
		// The tall body is a 1.6 m square 6 m east: its faces and shadow sides lie within its shadow's wedge.
		const bool byTheTallBody = from.x > 4500 && to.x > 4500 && std::abs(from.y) < 4000 && std::abs(to.y) < 4000;
		const bool farOut	 = geometry::withinDistanceOfSegment(from, {0, 0}, {0, 0}, 15000) == false &&
							geometry::withinDistanceOfSegment(to, {0, 0}, {0, 0}, 15000) == false;
		if (farOut && !byTheTallBody) {
			EXPECT_TRUE(drawn->rim[side]) << "side " << side << " from " << from.x << "," << from.y << " to " << to.x << "," << to.y;
		}
		if (byTheTallBody && !farOut) {
			EXPECT_FALSE(drawn->rim[side]) << "side " << side;
		}
	}
}

// A solid thing he sees is drawn lit whole, though his sight ends at its near side; one past his sight is not.
TEST(PlayerVisibilitySystem, ASeenTallBodyIsDrawnLitWhole) {
	ForestColony colony;
	colony.place({5.0F, 0.0F}, 1.6F);
	colony.place({9.0F, 0.0F}, 1.4F); // hidden by the first
	colony.place({60.0F, 0.0F}, 1.6F);
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	colony.world.getComponent<MovementTarget>(colonist)->active = false;
	for (int frame = 0; frame < 10; ++frame) {
		colony.world.update(ticks::kSeconds);
	}
	const PlayerVisibilitySystem::DrawnShape* drawn = drawnNow(colony, colonist);
	ASSERT_NE(drawn, nullptr);
	ASSERT_EQ(drawn->bodies.size(), 1U);
	const auto isIn = [&](const geometry::Ring& ring, float x, float y) {
		return geometry::pointInPolygon(drawn->frame.millimeters(fromLanding(x, y)), ring) != geometry::PointInPolygon::Outside;
	};
	EXPECT_FALSE(isIn(drawn->outline, 5.0F, 0.0F)) << "his sight ends at its face";
	EXPECT_TRUE(isIn(drawn->bodies.front(), 5.0F, 0.0F));
	EXPECT_TRUE(isIn(drawn->bodies.front(), 5.85F, 0.8F)) << "the little that is drawn past its far side";
	EXPECT_FALSE(isIn(drawn->bodies.front(), 6.0F, 0.0F)) << "the ground behind it";
}

TEST(PlayerVisibilitySystem, ATallBodyPastTheForestRimIsNotSeenGround) {
	ForestColony colony;
	colony.plant({4.0F, -12.0F}, {22.0F, 12.0F}, 1.2F, 0.65F, 17);
	colony.place({26.0F, 0.0F}, 1.6F);
	const EntityID colonist = colony.addColonist({0.0F, 0.0F});
	colony.world.getComponent<MovementTarget>(colonist)->active = false;
	for (int frame = 0; frame < 10; ++frame) {
		colony.world.update(ticks::kSeconds);
	}
	const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
	ASSERT_TRUE(shape.has_value());
	ASSERT_NE(shape->polygon, nullptr) << "the tall body puts him on the polygon path";
	ASSERT_LT((*shape->ranges)[0], 24000) << "the trees pull the rim in short of the tall body";
	colony.remove(colonist);
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(26.0F, 0.0F))) << "the tall body past the rim";
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(25.3F, 0.0F))) << "its near face";
}

// A face cut short by the forest rim, which crosses a long slanting wall 6 to 12 m east at a shallow
// angle, seen from 30 places along the clear line through the trees: the face between the crossings is
// a body face though the clips step its ends off the face's line.
TEST(PlayerVisibilitySystem, AFaceCutShortByTheForestRimIsNotRim) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	const glm::dvec2				start{6000.0, -40000.0};
	const glm::dvec2				end{12000.0, 40000.0};
	const glm::dvec2				along = glm::normalize(end - start);
	construction::ConstructionWorld walls;
	buildWall(walls, {6000, -40000}, {12000, 40000});
	ForestColony colony;
	colony.vision.setConstructionWorld(&walls);
	colony.visibility.setConstructionWorld(&walls);
	colony.plant({-40.0F, -40.0F}, {5.0F, 40.0F}, 1.6F, 0.65F, 29);
	const EntityID colonist = colony.addColonist({-2.0F, 0.0F});
	colony.world.getComponent<MovementTarget>(colonist)->active = false;
	double mostOffMm = 0.0;
	double seenMm	 = 0.0;
	for (int place = 0; place < 30; ++place) {
		ecs::setPosition(colony.world, colonist, kLanding + glm::vec2{-2.0F + 0.1F * static_cast<float>(place), 0.0F});
		for (int frame = 0; frame < 6; ++frame) {
			colony.world.update(ticks::kSeconds);
		}
		const std::optional<VisionSystem::SightShape> shape = colony.vision.sightShape(colonist);
		ASSERT_TRUE(shape.has_value());
		ASSERT_NE(shape->forest, nullptr) << "his sight is in forest";
		ASSERT_NE(shape->polygonRim, nullptr) << "the forest shape of his reach cut the polygon, and the drawn shape reads it as a cutting ring";
		// One side a forest shape side kept, at most 64 (an edge the others enclose is dropped).
		EXPECT_GE(shape->polygonRim->size(), 3U);
		EXPECT_LE(shape->polygonRim->size(), geometry::kSightSides);
		const std::optional<DrawnOnTheGround> drawn = onTheGround(drawnNow(colony, colonist));
		ASSERT_TRUE(drawn.has_value());
		// A Standard wall is 0.2 m thick: its west face is 0.1 m off its line.
		const FaceSides face = expectFaceNotRim(*drawn, start + 100.0 * glm::dvec2{-along.y, along.x}, along);
		mostOffMm			 = std::max(mostOffMm, face.mostOffMm);
		seenMm				 = std::max(seenMm, face.lengthMm);
	}
	EXPECT_GT(seenMm, 1000.0) << "he sees some of the face";
	EXPECT_LT(mostOffMm, static_cast<double>(vision::kFaceDriftMm)) << "every face side's ends within the clips' drift";
	assets::ConstructionRegistry::Get().clear();
}

namespace {

	// A wall 8 m long along y = 0 with a door in the middle of it, at x = 4, that stops sight while it is shut: a doorway 0.9 m
	// wide and 0.2 m deep.
	class LastSeenDoorTest : public ::testing::Test {
	  protected:
		static constexpr glm::vec2 kDoorway{4.0F, 0.0F};
		static constexpr glm::vec2 kNear{4.0F, -3.0F};
		static constexpr glm::vec2 kFar{4.0F, -200.0F};

		void SetUp() override {
			ASSERT_TRUE(construction::test::loadWithOpaqueOpenings());
			buildWall(walls, {0, 0}, {8000, 0});
			door = walls.addOpening(walls.segments().front().id, 0.5F, "SolidDoor", "Wood", "Regular");
			ASSERT_TRUE(walls.setOpeningState(door, construction::FoundationState::Built));
			doors.setConstructionWorld(&walls);
			colony.vision.setConstructionWorld(&walls);
			colony.visibility.setConstructionWorld(&walls);
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		// Opens or shuts the door on the next tick, whoever is about.
		void turn(bool open) {
			ASSERT_TRUE(walls.setDoorSetting(door, open ? construction::DoorSetting::AlwaysOpen : construction::DoorSetting::LockedClosed));
			colony.tick();
			ASSERT_EQ(isOpen(), open);
		}
		void waitUntilShut() {
			for (int tick = 0; tick < 200 && isOpen(); ++tick) {
				colony.tick();
			}
			ASSERT_FALSE(isOpen());
		}

		[[nodiscard]] bool			isOpen() const { return doors.stateOf(door).value().isOpen; }
		[[nodiscard]] bool			seenOpen() const { return colony.visibility.isDoorSeenOpen(door); }
		[[nodiscard]] std::uint64_t revision() const { return colony.visibility.doorsSeenRevision(); }

		construction::ConstructionWorld walls;
		Colony							colony;
		DoorSystem&						doors = colony.world.registerSystem<DoorSystem>();
		construction::OpeningId			door = construction::kInvalidOpening;
	};

} // namespace

TEST_F(LastSeenDoorTest, FollowsInSightKeepsTheLastOutOfItAndCatchesUp) {
	const EntityID colonist = colony.addColonist(kFar);
	turn(true);
	EXPECT_FALSE(seenOpen()) << "never seen";
	EXPECT_EQ(revision(), 0U);
	EXPECT_FALSE(PlayerVisibilitySystem::showsDoorOpen(colony.world, door));
	colony.visibility.setRevealed(true);
	EXPECT_TRUE(PlayerVisibilitySystem::showsDoorOpen(colony.world, door)) << "as it is, with nothing hidden";
	colony.visibility.setRevealed(false);

	colony.standAt(colonist, kNear);
	EXPECT_TRUE(seenOpen());
	turn(false);
	EXPECT_FALSE(seenOpen());
	turn(true);
	EXPECT_TRUE(seenOpen());
	EXPECT_EQ(revision(), 3U);

	colony.standAt(colonist, kFar);
	turn(false);
	EXPECT_TRUE(seenOpen()) << "as he left it";
	EXPECT_EQ(revision(), 3U);
	colony.standAt(colonist, kNear);
	EXPECT_FALSE(seenOpen()) << "seen again";

	colony.standAt(colonist, kFar);
	turn(true);
	EXPECT_FALSE(seenOpen()) << "as he left it";
	EXPECT_EQ(revision(), 4U);
}

// Whether the player knows that a door shut behind a colonist is whether he still had it in sight.
TEST_F(LastSeenDoorTest, ShutsBehindHimOnlyIfHeStillSeesIt) {
	const EntityID colonist = colony.addColonist(kDoorway);
	colony.world.addComponent<AgentRadius>(colonist, AgentRadius{0.3F});
	colony.tick();
	ASSERT_TRUE(isOpen());
	EXPECT_TRUE(seenOpen()) << "from in the doorway";
	colony.standAt(colonist, kNear);
	waitUntilShut();
	EXPECT_FALSE(seenOpen());

	colony.standAt(colonist, kDoorway);
	EXPECT_TRUE(seenOpen());
	colony.standAt(colonist, kFar);
	waitUntilShut();
	EXPECT_TRUE(seenOpen());
}

// The leaf lies a millimetre behind the wall's faces, so from some spots wall, door, and wall are one straight side of what he
// sees. Taken for the end of his sight, it would shade the ground before it.
TEST_F(LastSeenDoorTest, AWallWithAShutDoorIsNoEndOfHisSight) {
	const EntityID colonist = colony.addColonist(kNear);
	turn(false);
	for (const float side : {-1.0F, 1.0F}) {
		for (float along = 3.0F; along < 5.0F; along += 0.06F) {
			for (const float away : {1.5F, 3.568F, 4.0F}) {
				colony.standAt(colonist, {along, side * away});
				const std::optional<DrawnOnTheGround> drawn = onTheGround(drawnNow(colony, colonist));
				ASSERT_TRUE(drawn.has_value());
				const auto isOnTheWall = [](const Vec2i64& corner) {
					return std::abs(corner.y) < 110 && corner.x > -10 && corner.x < 8'010;
				};
				std::int64_t onTheWall = 0;
				for (std::size_t index = 0; index < drawn->outline.size(); ++index) {
					const Vec2i64& from = drawn->outline[index];
					const Vec2i64& to = drawn->outline[(index + 1) % drawn->outline.size()];
					if (!isOnTheWall(from) || !isOnTheWall(to)) {
						continue;
					}
					EXPECT_FALSE(drawn->rim[index]) << along << ", " << side * away << ": " << from.x << " to " << to.x;
					onTheWall += std::abs(to.x - from.x);
				}
				EXPECT_GT(onTheWall, 7'900) << along << ", " << side * away;
			}
		}
	}
}

// He goes in, and the door is shut behind him as soon as he is out of the doorway. What he saw from each spot on the way, and
// what is drawn round him now, is all seen ground.
TEST_F(LastSeenDoorTest, AWalkThroughLeavesNothingHeSawUnseen) {
	// A room behind it.
	buildWall(walls, {0, 0}, {0, 6000});
	buildWall(walls, {8000, 0}, {8000, 6000});
	buildWall(walls, {0, 6000}, {8000, 6000});
	const EntityID colonist = colony.addColonist({3.0F, -1.5F});
	colony.world.addComponent<AgentRadius>(colonist, AgentRadius{0.3F});
	colony.tick();
	EXPECT_FALSE(colony.visibility.isSeen(fromLanding(4.0F, 3.0F)));

	std::vector<world::WorldPoint> sawFromTheWay;
	std::mt19937				   random(31);
	std::uniform_real_distribution<float> unit(-1.0F, 1.0F);
	const auto stepTo = [&](glm::vec2 at) {
		colony.standAt(colonist, at);
		// What he sees from here itself, not from vision's last build.
		const world::Frame					 here = world::Frame::at(kLanding + at);
		std::vector<construction::OpeningId> open;
		if (isOpen()) {
			open.push_back(door);
		}
		const geometry::Ring sight = colony.vision.hardPolygon(here.globe(), 12'000, open);
		for (int sample = 0; sample < 40; ++sample) {
			const float	  alongX = unit(random);
			const float	  alongY = unit(random);
			const Vec2i64 point = here.millimeters(kLanding + (at + glm::vec2{alongX, alongY} * 12.0F));
			bool		  deep = geometry::pointInPolygon(point, sight) == geometry::PointInPolygon::Inside;
			for (std::size_t corner = 0; corner < sight.size() && deep; ++corner) {
				deep = !geometry::withinDistanceOfSegment(
					point, sight[corner], sight[(corner + 1) % sight.size()], 100
				);
			}
			if (deep) {
				sawFromTheWay.push_back(here.point(point));
			}
		}
	};
	bool wasOpen = false;
	for (int step = 0; step <= 20; ++step) {
		stepTo({3.0F + (0.05F * static_cast<float>(step)), -1.5F});
	}
	for (int step = 0; step <= 70; ++step) {
		stepTo({4.0F, -1.5F + (0.05F * static_cast<float>(step))});
		if (isOpen() && !wasOpen) {
			wasOpen = true;
			ASSERT_TRUE(walls.setDoorSetting(door, construction::DoorSetting::LockedClosed)); // held while he is in it
		}
	}
	ASSERT_TRUE(wasOpen);
	ASSERT_FALSE(isOpen());
	EXPECT_FALSE(colony.visibility.isVisible(kLanding + kNear)) << "behind him, shut out";
	EXPECT_TRUE(colony.visibility.isSeen(kLanding + kNear));
	EXPECT_TRUE(colony.visibility.isSeen(fromLanding(4.0F, 3.0F)));

	colony.remove(colonist);
	EXPECT_GT(colony.visibility.seenArea().sweepsBuilt(), 0U);
	EXPECT_GT(sawFromTheWay.size(), 500U);
	for (const world::WorldPoint& point : sawFromTheWay) {
		const Vec2i64 at = fromLandingMm(point);
		EXPECT_TRUE(colony.visibility.isSeen(point)) << at.x << ", " << at.y;
	}
}

// A wall across his view hides the middle of the doorway and leaves one side of it.
TEST_F(LastSeenDoorTest, FollowsADoorHeSeesOnlyPartOf) {
	buildWall(walls, {-6000, -3000}, {4100, -3000});
	colony.addColonist({4.0F, -6.0F});
	turn(true);
	ASSERT_FALSE(colony.visibility.isVisible(fromLanding(4.0F, -0.15F)));
	ASSERT_FALSE(colony.visibility.isVisible(fromLanding(4.0F, 0.15F)));
	EXPECT_TRUE(seenOpen());
	turn(false);
	EXPECT_FALSE(seenOpen());
}

// A door stands open where a wall hides it from him, and shuts; nothing tells him. He steps into line with it, too short a step
// for a new look, and stops: what is filled in from there is what lies this side of the leaf.
TEST_F(LastSeenDoorTest, ADoorThatShutUnseenHidesTheRoomFromHisNextStep) {
	buildWall(walls, {0, 0}, {0, 6000});
	buildWall(walls, {8000, 0}, {8000, 6000});
	buildWall(walls, {0, 6000}, {8000, 6000});
	buildWall(walls, {-6000, -5000}, {4150, -5000});
	const world::WorldPoint inTheRoom = fromLanding(4.0F, 3.0F);
	turn(true);
	const EntityID colonist = colony.addColonist({4.0F, -6.0F});
	colony.tick();
	colony.tick();
	const VisionSystem::SightShape look = colony.vision.sightShape(colonist).value();
	ASSERT_EQ(std::ranges::count(*look.openingsSeen, door), 0);
	turn(false);

	constexpr glm::vec2 kInLine{4.3F, -6.0F};
	colony.standAt(colonist, kInLine);
	colony.tick();
	ASSERT_EQ(colony.vision.sightShape(colonist)->buildRevision, look.buildRevision) << "neither the door nor the step asks for a look";
	const world::Frame	 here = world::Frame::at(kLanding + kInLine);
	const geometry::Ring past = colony.vision.hardPolygon(here.globe(), 12'000, std::array{door});
	ASSERT_EQ(geometry::pointInPolygon(here.millimeters(inTheRoom), past), geometry::PointInPolygon::Inside) << "but for the leaf";
	colony.remove(colonist);
	EXPECT_FALSE(colony.visibility.isSeen(inTheRoom));
}

// The door he saw another through shuts, and the other opens before he has looked again: nobody saw it open.
TEST_F(LastSeenDoorTest, ADoorBehindOneThatShutStaysAsItWasSeen) {
	buildWall(walls, {0, 4000}, {8000, 4000});
	const construction::OpeningId inner = walls.addOpening(walls.segments().back().id, 0.5F, "SolidDoor", "Wood", "Regular");
	ASSERT_TRUE(walls.setOpeningState(inner, construction::FoundationState::Built));
	const EntityID colonist = colony.addColonist(kNear);
	turn(true);
	ASSERT_EQ(std::ranges::count(*colony.vision.sightShape(colonist)->openingsSeen, inner), 1);
	ASSERT_FALSE(colony.visibility.isDoorSeenOpen(inner));

	constexpr std::uint32_t kInterval = 5;
	colony.vision.setUpdateInterval(kInterval);
	ASSERT_TRUE(walls.setDoorSetting(inner, construction::DoorSetting::AlwaysOpen));
	turn(false);
	ASSERT_TRUE(doors.stateOf(inner).value().isOpen);
	for (std::uint32_t frame = 0; frame <= kInterval; ++frame) {
		EXPECT_FALSE(colony.visibility.isDoorSeenOpen(inner)) << "frame " << frame;
		colony.tick();
	}
	EXPECT_EQ(std::ranges::count(*colony.vision.sightShape(colonist)->openingsSeen, inner), 0);
	EXPECT_FALSE(seenOpen()) << "the near one he saw shut";
}

TEST_F(LastSeenDoorTest, ForgetsADoorThatIsGone) {
	const EntityID colonist = colony.addColonist(kNear);
	turn(true);
	ASSERT_TRUE(seenOpen());
	colony.standAt(colonist, kFar);
	const std::uint64_t before = revision();
	walls.removeOpening(door);
	colony.tick();
	EXPECT_FALSE(seenOpen());
	EXPECT_EQ(revision(), before + 1);
}
