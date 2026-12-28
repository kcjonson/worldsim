// Where a mover is drawn between two updates of the simulation, and where it must not be: on the way of a jump.

#include "DrawnFrame.test.h"
#include "DrawnMovers.h"

#include <assets/AssetRegistry.h>
#include <ecs/EntityPosition.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/SetDown.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/FacingDirection.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/Transform.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace {

	using ecs::test::kPlaceRoundingMeters;

	const world::WorldPoint kLanding = world::test::origin();
	constexpr float			kDegree = std::numbers::pi_v<float> / 180.0F;
	constexpr double		kTickSeconds = 0.05;

	class DrawnMoversTest : public ::testing::Test {
	  protected:
		ecs::EntityID add(world::WorldPoint at) {
			const ecs::EntityID mover = world.createEntity();
			ecs::setPosition(world, mover, at);
			world.addComponent<ecs::Rotation>(mover, ecs::Rotation{});
			world.addComponent<ecs::Velocity>(mover, ecs::Velocity{});
			world.addComponent<ecs::AgentRadius>(mover, ecs::AgentRadius{});
			return mover;
		}

		/// An update of a second in which `mover` walks to `to`.
		void walk(ecs::EntityID mover, world::WorldPoint to) {
			world.getComponent<ecs::Velocity>(mover)->value = world::offset(world.getComponent<ecs::Location>(mover)->point, to);
			ecs::setPosition(world, mover, to);
			movers.record(world, 1.0);
		}

		/// Where `mover` is drawn so many seconds of play before the last update.
		[[nodiscard]] world::WorldPoint drawnBefore(ecs::EntityID mover, double seconds) const {
			return movers.at(mover, movers.latest() - seconds)->drawnAt();
		}

		ecs::World			   world;
		worldview::DrawnMovers movers;
	};

} // namespace

// The same on ordinary ground, over a chunk's edge, and over an edge of the cube places are kept on.
TEST_F(DrawnMoversTest, AWalkerIsDrawnBetweenTwoUpdates) {
	world::WorldPoint chunkEdge = kLanding;
	while (chunkEdge.chunk() == kLanding.chunk()) {
		chunkEdge = chunkEdge + glm::dvec2(1.0, 0.0);
	}
	const world::WorldPoint cubeEdge = world::test::pointAt({"OnACubeEdge", 0.0, 45.0});
	const auto				westOf = [](const world::WorldPoint& point) { return point + glm::dvec2(-0.5, 0.0); };
	const auto				eastOf = [](const world::WorldPoint& point) { return point + glm::dvec2(0.5, 0.0); };
	const auto				pastEdge = [](const world::WorldPoint& point) { return std::abs(point.place().y) > std::abs(point.place().x); };
	const world::WorldPoint beforeEdge = chunkEdge + glm::dvec2(-1.0, 0.0);
	ASSERT_NE(beforeEdge.chunk(), chunkEdge.chunk());
	ASSERT_NE(pastEdge(westOf(cubeEdge)), pastEdge(eastOf(cubeEdge)));

	for (const auto& [from, to] : {std::pair{kLanding, kLanding + glm::vec2{0.6F, 0.8F}},
								   std::pair{beforeEdge, chunkEdge},
								   std::pair{westOf(cubeEdge), eastOf(cubeEdge)}}) {
		const ecs::EntityID walker = add(from);
		movers.record(world, 1.0);
		walk(walker, to);
		const double apart = world::distanceMeters(from, to);
		for (const double share : {0.25, 0.5, 0.9}) {
			const world::WorldPoint drawn = drawnBefore(walker, 1.0 - share);
			EXPECT_NEAR(world::distanceMeters(from, drawn), share * apart, kPlaceRoundingMeters);
			EXPECT_NEAR(world::distanceMeters(drawn, to), (1.0 - share) * apart, kPlaceRoundingMeters);
		}
		EXPECT_EQ(drawnBefore(walker, 0.0), to) << "the last update as it is, to the millimetre";
		EXPECT_EQ(drawnBefore(walker, -1.0), to) << "and never past it";
		EXPECT_EQ(drawnBefore(walker, 5.0), from) << "nor before the first it has";
	}
}

// He turns the short way round, on the legs and side of the update that walks him; what he takes up shows once it is up.
TEST_F(DrawnMoversTest, ATurnBlendsTheShortWayRound) {
	const ecs::EntityID walker = add(kLanding);
	world.addComponent<ecs::FacingDirection>(walker, ecs::FacingDirection{ecs::CardinalDirection::Down});
	world.addComponent<ecs::Inventory>(walker, ecs::Inventory{});
	world.getComponent<ecs::Rotation>(walker)->radians = 170.0F * kDegree;
	movers.record(world, 1.0);
	world.getComponent<ecs::Rotation>(walker)->radians = -150.0F * kDegree;
	world.getComponent<ecs::FacingDirection>(walker)->direction = ecs::CardinalDirection::Left;
	world.getComponent<ecs::Inventory>(walker)->leftHand = ecs::ItemStack{"Test_Log", 1};
	world.getComponent<ecs::Inventory>(walker)->rightHand = ecs::ItemStack{"Test_Log", 1};
	walk(walker, kLanding + glm::vec2{-1.0F, 0.0F});

	const std::optional<worldview::DrawnMover> early = movers.at(walker, movers.latest() - 0.8);
	const std::optional<worldview::DrawnMover> late = movers.at(walker, movers.latest() - 0.25);
	ASSERT_TRUE(early.has_value() && late.has_value());
	EXPECT_NEAR(early->headingRadians, 178.0F * kDegree, 1e-4F);
	EXPECT_NEAR(late->headingRadians, -160.0F * kDegree, 1e-4F) << "over the half turn and not back round";
	EXPECT_EQ(late->facing, ecs::CardinalDirection::Left);
	EXPECT_NEAR(late->speed, 1.0F, kPlaceRoundingMeters);
	EXPECT_FALSE(late->load.has_value());
	EXPECT_TRUE(movers.at(walker, movers.latest())->load.has_value());
}

// Further than his legs took him, he was put there: he is drawn where he was until he is there. A mover that appears has
// nowhere to come from, and one that dies is gone, whatever takes its place in the world.
TEST_F(DrawnMoversTest, AJumpIsNotBlended) {
	const ecs::EntityID jumper = add(kLanding);
	movers.record(world, 1.0);
	const world::WorldPoint away = kLanding + glm::vec2{3.0F, 0.0F};
	ecs::setPosition(world, jumper, away);
	const ecs::EntityID newcomer = add(kLanding + glm::vec2{0.0F, 2.0F});
	movers.record(world, 1.0);
	EXPECT_EQ(drawnBefore(jumper, 0.01), kLanding);
	EXPECT_EQ(drawnBefore(jumper, 0.0), away);
	EXPECT_EQ(drawnBefore(newcomer, 0.5), kLanding + glm::vec2(0.0F, 2.0F));

	world.destroyEntity(jumper);
	const ecs::EntityID successor = add(kLanding + glm::vec2{1.0F, 0.0F});
	movers.record(world, 1.0);
	EXPECT_FALSE(movers.at(jumper, movers.latest() - 0.5).has_value());
	EXPECT_EQ(drawnBefore(successor, 0.5), kLanding + glm::vec2(1.0F, 0.0F));
	EXPECT_FALSE(movers.at(world.createEntity(), movers.latest()).has_value()) << "no mover";
}

// The picture runs 50 ms of real time behind, which at 10x is ten ticks. A pause adds no time and changes nothing for
// one who stands still in it, and one moved by hand in it is at his new place at every time shown.
TEST_F(DrawnMoversTest, KeepsTenTicksAndHoldsStillInAPause) {
	const ecs::EntityID walker = add(kLanding);
	world.getComponent<ecs::Velocity>(walker)->value = {2.0F, 0.0F};
	const auto placeAt = [](int tick) { return kLanding + glm::vec2{0.1F * static_cast<float>(tick), 0.0F}; };
	for (int tick = 0; tick < 40; ++tick) {
		ecs::setPosition(world, walker, placeAt(tick));
		movers.record(world, kTickSeconds);
	}
	for (int ticksBack = 0; ticksBack <= 10; ++ticksBack) {
		EXPECT_LT(world::distanceMeters(drawnBefore(walker, kTickSeconds * ticksBack), placeAt(39 - ticksBack)), kPlaceRoundingMeters) << ticksBack;
	}

	const double paused = movers.latest();
	movers.record(world, 0.0);
	EXPECT_LT(world::distanceMeters(drawnBefore(walker, kTickSeconds * 10), placeAt(29)), kPlaceRoundingMeters) << "his records are kept";
	const world::WorldPoint moved = kLanding + glm::vec2{20.0F, 0.0F};
	ecs::setPosition(world, walker, moved);
	movers.record(world, 0.0);
	movers.record(world, 0.0);
	EXPECT_EQ(movers.latest(), paused);
	movers.showAt(movers.latest());
	EXPECT_EQ(movers.shown(walker)->drawnAt(), moved);
	EXPECT_EQ(drawnBefore(walker, 0.01), moved);
	EXPECT_EQ(drawnBefore(walker, kTickSeconds * 10), moved);
}

// Put elsewhere by an update of play, he is still not drawn on the way there once a pause has looked again.
TEST_F(DrawnMoversTest, AJumpBeforeAPauseIsStillAJumpInIt) {
	const ecs::EntityID jumper = add(kLanding);
	movers.record(world, 1.0);
	const world::WorldPoint away = kLanding + glm::vec2{3.0F, 0.0F};
	ecs::setPosition(world, jumper, away);
	movers.record(world, 1.0);
	movers.record(world, 0.0);
	EXPECT_EQ(drawnBefore(jumper, 0.01), kLanding);
	EXPECT_EQ(drawnBefore(jumper, 0.0), away);
}

// Carried is what the picture shows in somebody's arms, at whatever time it shows: through a lift, a crate set down as
// another takes it, and long after.
TEST_F(DrawnMoversTest, AThingIsCarriedWhileAMoverIsShownWithIt) {
	const ecs::EntityID crate = world.createEntity();
	ecs::setPosition(world, crate, kLanding);
	world.addComponent<ecs::Appearance>(crate, ecs::Appearance{"Test_Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	const ecs::EntityID first = worldview::test::addCarrier(world, kLanding);
	const ecs::EntityID second = worldview::test::addCarrier(world, kLanding);
	const auto			setDown = [&](ecs::EntityID carrier) {
		ecs::setDownPackage(world, *world.getComponent<ecs::Inventory>(carrier), kLanding, {});
	};
	const auto carriedAt = [&](double seconds) {
		movers.showAt(seconds);
		return movers.carries(crate);
	};

	movers.record(world, 1.0); // 1
	worldview::test::lift(world, first, crate);
	movers.record(world, 1.0); // 2
	setDown(first);
	worldview::test::lift(world, second, crate);
	movers.record(world, 1.0); // 3
	setDown(second);
	movers.record(world, 1.0); // 4
	EXPECT_FALSE(carriedAt(1.0));
	EXPECT_FALSE(carriedAt(1.9)) << "lifted in the simulation, not yet in the picture";
	EXPECT_TRUE(carriedAt(2.0));
	EXPECT_TRUE(carriedAt(2.9)) << "changing hands";
	EXPECT_TRUE(carriedAt(3.0));
	EXPECT_TRUE(carriedAt(3.9)) << "set down in the simulation, not yet in the picture";
	EXPECT_FALSE(carriedAt(4.0));
	EXPECT_FALSE(movers.carries(first)) << "nobody carries him";

	EXPECT_TRUE(carriedAt(3.5));
	for (int update = 0; update < 20; ++update) {
		movers.record(world, 1.0);
	}
	EXPECT_FALSE(movers.carries(crate)) << "the records that had it are gone";
	worldview::test::lift(world, first, crate);
	movers.record(world, 1.0);
	EXPECT_TRUE(carriedAt(movers.latest()));
	world.destroyEntity(first);
	movers.record(world, 1.0);
	EXPECT_FALSE(movers.carries(crate)) << "its carrier is gone";
}

// The records' poses view the registry's definitions, so none from before a clear is answered with after the next record.
TEST_F(DrawnMoversTest, AClearedRegistryDropsTheOlderRecords) {
	const ecs::EntityID walker = add(kLanding);
	movers.record(world, 1.0);
	const world::WorldPoint to = kLanding + glm::vec2{1.0F, 0.0F};
	walk(walker, to);
	ASSERT_EQ(drawnBefore(walker, 1.0), kLanding);
	assets::AssetRegistry::Get().clear();
	movers.record(world, 1.0);
	EXPECT_EQ(drawnBefore(walker, 1.0), to);
	EXPECT_EQ(drawnBefore(walker, 5.0), to) << "nothing older is left";
}
