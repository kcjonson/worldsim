#include "scenes/game/dev/MovementJson.h"

#include "scenes/game/dev/DevCoordinate.h"

#include <ecs/LandingPoints.test.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/World.h>
#include <ecs/components/Movement.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>

// One who has never been sent anywhere has a movement target with no place, which reads null, not as metres from the landing.
TEST(MovementJson, ATargetWithNoPlaceReadsNull) {
	const world_sim::DevLanding landing{ecs::test::kLanding};
	ecs::World					world;
	const ecs::EntityID			colonist = world.createEntity();
	EXPECT_EQ(world_sim::movementField(world, colonist), "") << "no movement target";

	const auto movement = [&] {
		const std::string json = "{\"id\":1" + world_sim::movementField(world, colonist) + "}";
		const auto		  read = nlohmann::json::parse(json, nullptr, false);
		EXPECT_TRUE(read.is_object() && read.contains("movement")) << json;
		return read.is_object() ? read.value("movement", nlohmann::json::object()) : nlohmann::json::object();
	};
	world.addComponent<ecs::MovementTarget>(colonist, ecs::MovementTarget{.active = false});
	world.addComponent<ecs::Velocity>(colonist, ecs::Velocity{{0.5F, -1.25F}});
	const nlohmann::json nowhere = movement();
	ASSERT_TRUE(nowhere.contains("target"));
	EXPECT_TRUE(nowhere["target"].is_null()) << nowhere;
	EXPECT_EQ(nowhere["active"], false);
	EXPECT_EQ(nowhere["velocity"], nlohmann::json({0.5, -1.25}));

	world.addComponent<ecs::MovementTarget>(colonist, ecs::MovementTarget{.target = ecs::test::fromLanding(12.0F, -8.5F), .active = true});
	const nlohmann::json sent = movement();
	ASSERT_TRUE(sent.contains("target") && sent["target"].is_array()) << sent;
	EXPECT_NEAR(sent["target"][0].get<double>(), 12.0, ecs::test::kPlaceRoundingMeters);
	EXPECT_NEAR(sent["target"][1].get<double>(), -8.5, ecs::test::kPlaceRoundingMeters);
	EXPECT_EQ(sent["active"], true);
}
