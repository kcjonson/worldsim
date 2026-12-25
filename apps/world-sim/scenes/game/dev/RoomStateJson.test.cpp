#include "scenes/game/dev/RoomStateJson.h"

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

// A room the shade drew reads its alpha; one off the screen reads null and is still listed with its fill.
TEST(RoomStateJson, ListsEveryRoomWithWhatTheShadeDrew) {
	using RoomRecord = ecs::RoomDetectionSystem::RoomRecord;
	RoomRecord inView;
	inView.roomId = 3;
	inView.name = "Room 1";
	inView.frame = world::Frame::at(world::test::origin());
	inView.area = 24.0F;
	inView.ring = {{0, 0}, {5000, 0}, {5000, 5000}, {0, 5000}};
	inView.holes = {{{1000, 1000}, {1000, 2000}, {2000, 2000}, {2000, 1000}}};
	RoomRecord outOfView;
	outOfView.roomId = 4;
	outOfView.name = "Room 2";
	outOfView.frame = inView.frame;
	outOfView.area = 1.0F;
	outOfView.ring = {{300000, 0}, {301000, 0}, {301000, 1000}, {300000, 1000}};
	const std::vector<RoomRecord> rooms{inView, outOfView};

	worldview::RoomFillCache fills;
	fills.sync(rooms);
	world::WorldCamera camera;
	camera.setCenter(world::test::origin());
	worldview::RoomShadeRenderer shade;
	shade.render({.rooms = rooms, .fills = fills, .camera = camera, .viewportWidth = 800, .viewportHeight = 600, .pixelsPerMeter = 8.0F});

	const std::string json = world_sim::roomStateJson(rooms, fills, shade);
	ASSERT_TRUE(nlohmann::json::accept(json)) << json;
	const auto read = nlohmann::json::parse(json);
	EXPECT_EQ(read.at("drawnCount"), 1);
	const auto& drawn = read.at("rooms").at(0);
	EXPECT_EQ(drawn.at("id"), 3);
	EXPECT_EQ(drawn.at("name"), "Room 1");
	EXPECT_EQ(drawn.at("holeCount"), 1);
	EXPECT_EQ(drawn.at("tessellated"), true);
	EXPECT_NEAR(drawn.at("fillArea").get<double>(), 24.0, 1e-3);
	EXPECT_NEAR(drawn.at("shadeAlpha").get<double>(), 0.05, 1e-3);
	EXPECT_EQ(drawn.at("drawn"), true);
	const auto& offScreen = read.at("rooms").at(1);
	EXPECT_NEAR(offScreen.at("fillArea").get<double>(), 1.0, 1e-3);
	EXPECT_TRUE(offScreen.at("shadeAlpha").is_null());
	EXPECT_EQ(offScreen.at("drawn"), false);
}
