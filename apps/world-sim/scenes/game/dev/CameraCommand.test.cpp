#include "scenes/game/dev/CameraCommand.h"
#include "scenes/game/dev/DevCoordinate.h"

#include <ecs/LandingPoints.test.h>

#include <gtest/gtest.h>

#include <map>
#include <string>

namespace {

	class CameraCommandTest : public ::testing::Test {
	  protected:
		const world_sim::DevLanding landing{ecs::test::kLanding};
	};

	using Params = std::map<std::string, std::string>;

	constexpr const char* kMalformed = "Camera parameters must be finite numbers (x+y together, zoom, turn, redrawturn, chunkturn, latitude, panx, pany)";
	constexpr const char* kNothing = "Camera action requires x+y, anchor, zoom, turn, redrawturn, chunkturn, latitude, panx, or pany parameters";

	std::optional<world_sim::CameraCommand> parse(const Params& params, std::string& error) {
		error.clear();
		const world_sim::EntityPlace entityPlace = [](ecs::EntityID entity) -> std::optional<world::WorldPoint> {
			return entity == 9 ? std::optional(ecs::test::pointFromLanding(glm::vec2(100.0F, 50.0F))) : std::nullopt;
		};
		return world_sim::parseCameraCommand(params, entityPlace, error);
	}

} // namespace

TEST_F(CameraCommandTest, PositionAndZoom) {
	std::string error;
	const auto	command = parse({{"x", "256"}, {"y", "-12.5"}, {"zoom", "3"}}, error);
	ASSERT_TRUE(command.has_value());
	EXPECT_EQ(command->center, ecs::test::pointFromLanding(glm::vec2(256.0F, -12.5F))) << "x and y are from the landing";
	EXPECT_TRUE(command->hasZoom);
	EXPECT_FLOAT_EQ(command->zoom, 3.0F);
	EXPECT_FALSE(command->hasPan);
}

TEST_F(CameraCommandTest, TheTurnAndTheRedrawTurnComeAloneOrTogether) {
	std::string error;
	const auto	turned = parse({{"turn", "-17.5"}}, error);
	ASSERT_TRUE(turned.has_value()) << error;
	EXPECT_EQ(turned->turnDegrees, -17.5);
	EXPECT_FALSE(turned->redrawTurnDegrees.has_value());
	const auto both = parse({{"turn", "5"}, {"redrawturn", "0.25"}, {"chunkturn", "3"}, {"latitude", "89.5"}}, error);
	ASSERT_TRUE(both.has_value()) << error;
	EXPECT_EQ(both->turnDegrees, 5.0);
	EXPECT_EQ(both->redrawTurnDegrees, 0.25);
	EXPECT_EQ(both->latitudeDegrees, 89.5);
}

TEST_F(CameraCommandTest, PanIsClampedAndTheMissingAxisIsZero) {
	std::string error;
	const auto	command = parse({{"panx", "4"}}, error);
	ASSERT_TRUE(command.has_value());
	EXPECT_TRUE(command->hasPan);
	EXPECT_FLOAT_EQ(command->panX, 1.0F);
	EXPECT_FLOAT_EQ(command->panY, 0.0F);
	EXPECT_FALSE(command->center.has_value());
	EXPECT_FALSE(command->hasZoom);

	const auto stop = parse({{"panx", "0"}, {"pany", "-0.5"}}, error);
	ASSERT_TRUE(stop.has_value());
	EXPECT_FLOAT_EQ(stop->panX, 0.0F);
	EXPECT_FLOAT_EQ(stop->panY, -0.5F);
}

TEST_F(CameraCommandTest, MalformedValuesAreRefused) {
	for (const Params& params : {
			 Params{{"x", "1"}},
			 Params{{"y", "1"}},
			 Params{{"x", "abc"}, {"y", "1"}},
			 Params{{"x", "1.5x"}, {"y", "1"}},
			 Params{{"zoom", "inf"}},
			 Params{{"zoom", "nan"}},
			 Params{{"zoom", ""}},
			 Params{{"turn", "north"}},
			 Params{{"redrawturn", ""}},
			 Params{{"panx", "left"}},
		 }) {
		std::string error;
		EXPECT_FALSE(parse(params, error).has_value()) << params.begin()->first << "=" << params.begin()->second;
		EXPECT_EQ(error, kMalformed);
	}
}

TEST_F(CameraCommandTest, NothingToDoIsRefused) {
	std::string error;
	EXPECT_FALSE(parse({}, error).has_value());
	EXPECT_EQ(error, kNothing);
	EXPECT_FALSE(parse({{"speed", "2"}}, error).has_value());
	EXPECT_EQ(error, kNothing);
}

TEST_F(CameraCommandTest, AnAnchorIsWhatXAndYAreMeasuredFrom) {
	std::string error;
	const auto	onEntity = parse({{"anchor", "entity:9"}}, error);
	ASSERT_TRUE(onEntity.has_value()) << error;
	EXPECT_EQ(onEntity->center, ecs::test::pointFromLanding(glm::vec2(100.0F, 50.0F)));

	const auto offChunk = parse({{"anchor", "chunk:-1,1"}, {"x", "2"}, {"y", "3"}}, error);
	ASSERT_TRUE(offChunk.has_value()) << error;
	EXPECT_EQ(offChunk->center, ecs::test::pointFromLanding(glm::vec2(514.0F, 3.0F)));

	EXPECT_FALSE(parse({{"anchor", "entity:4"}}, error).has_value());
	EXPECT_NE(error.find("entity #4"), std::string::npos) << error;
	EXPECT_FALSE(parse({{"anchor", "2,3"}}, error).has_value()) << "the offset goes in x and y";
	EXPECT_FALSE(parse({{"anchor", "latlon:1,2"}}, error).has_value());
}
