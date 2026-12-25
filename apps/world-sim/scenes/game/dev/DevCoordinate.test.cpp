#include "scenes/game/dev/DevCoordinate.h"

#include <ecs/LandingPoints.test.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

namespace {

	using world_sim::DevAnchor;
	using world_sim::DevCoordinate;

	DevCoordinate parsed(std::string_view text) {
		const world_sim::DevCoordinateParse parse = world_sim::parseDevCoordinate(text);
		EXPECT_TRUE(parse.coordinate.has_value()) << text << ": " << parse.error;
		return parse.coordinate.value_or(DevCoordinate{});
	}

	world::WorldPoint resolved(std::string_view text, const world_sim::EntityPlace& entityPlace = {}) {
		const world_sim::DevPoint point = world_sim::parseDevPoint(text, entityPlace);
		EXPECT_TRUE(point.point.has_value()) << text << ": " << point.error;
		return point.point.value_or(world::WorldPoint{});
	}

	class DevCoordinateTest : public ::testing::Test {
	  protected:
		const world_sim::DevLanding landing{ecs::test::kLanding};
	};

	std::string refusal(std::string_view text, const world_sim::EntityPlace& entityPlace = {}) {
		const world_sim::DevPoint point = world_sim::parseDevPoint(text, entityPlace);
		EXPECT_FALSE(point.point.has_value()) << text;
		return point.error;
	}

} // namespace

// With no anchor named the offset is from the landing, so scripts written before anchors read as they did.
TEST_F(DevCoordinateTest, AnOffsetAloneIsFromTheLanding) {
	const DevCoordinate coordinate = parsed("12,8");
	EXPECT_EQ(coordinate.anchor.kind, DevAnchor::Kind::Landing);
	EXPECT_EQ(coordinate.offsetMeters, glm::dvec2(12.0, 8.0));
	EXPECT_EQ(resolved("12,8"), ecs::test::fromLanding(12.0, 8.0));
	EXPECT_EQ(resolved("-3.25,0.5"), ecs::test::fromLanding(-3.25, 0.5));
	EXPECT_EQ(resolved("landing"), ecs::test::fromLanding(0.0, 0.0));
	EXPECT_EQ(resolved("12,8@landing"), resolved("12,8"));
}

// Offsets are doubles: a tenth of a millimetre past what a float holds at a kilometre survives.
TEST_F(DevCoordinateTest, OffsetsParseAsDoubles) {
	EXPECT_EQ(parsed("1000.0001,-0.0000005").offsetMeters, glm::dvec2(1000.0001, -0.0000005));
	const glm::dvec2 offset = world::offsetExact(ecs::test::fromLanding(0.0, 0.0), resolved("1000.0001,0"));
	EXPECT_NEAR(offset.x, 1000.0001, 1e-9);
}

TEST_F(DevCoordinateTest, NamedAnchorsParse) {
	const DevCoordinate chunk = parsed("1.5,2@chunk:1,3");
	EXPECT_EQ(chunk.anchor.kind, DevAnchor::Kind::Chunk);
	EXPECT_EQ(chunk.anchor.band, 1);
	EXPECT_EQ(chunk.anchor.number, 3);
	EXPECT_EQ(chunk.offsetMeters, glm::dvec2(1.5, 2.0));

	const DevCoordinate entity = parsed("entity:42");
	EXPECT_EQ(entity.anchor.kind, DevAnchor::Kind::Entity);
	EXPECT_EQ(entity.anchor.entity, 42U);
	EXPECT_EQ(entity.offsetMeters, glm::dvec2(0.0));

	const DevCoordinate latlon = parsed("latlon:-41.5,174.75");
	EXPECT_EQ(latlon.anchor.kind, DevAnchor::Kind::LatLon);
	EXPECT_EQ(latlon.anchor.latitude, -41.5);
	EXPECT_EQ(latlon.anchor.longitude, 174.75);
}

TEST_F(DevCoordinateTest, TextThatIsNoCoordinateIsRefused) {
	for (const char* text :
		 {"", "12", "12,8,1", "12,y", "12 ,8", "12,8abc", "12,8@", "@landing", "12,8@nowhere", "chunk:1", "chunk:1,2,3",
		  "chunk:main,1", "chunk:1.5,2", "chunk:0,9999999999", "entity:abc", "entity:0", "latlon:91,0", "latlon:0,181", "inf,0", "nan,0"}) {
		const world_sim::DevCoordinateParse parse = world_sim::parseDevCoordinate(text);
		EXPECT_FALSE(parse.coordinate.has_value()) << text;
		EXPECT_FALSE(parse.error.empty()) << text;
	}
}

TEST_F(DevCoordinateTest, TheTextReadsBackAsTheSameCoordinate) {
	for (const char* text : {"12,8", "-0.125,0.0000001", "entity:42", "3,4@entity:42", "chunk:1,3", "0.5,0@chunk:-2,0", "latlon:-41.5,174.75"}) {
		const DevCoordinate coordinate = parsed(text);
		EXPECT_EQ(world_sim::devCoordinateText(coordinate), text);
		EXPECT_EQ(parsed(world_sim::devCoordinateText(coordinate)), coordinate) << text;
	}
	EXPECT_EQ(world_sim::devCoordinateText(parsed("landing")), "0,0");
	EXPECT_EQ(world_sim::devCoordinateText(parsed("0,0@chunk:1,1")), "chunk:1,1");
}

TEST_F(DevCoordinateTest, AChunkAnchorIsItsCorner) {
	const world::WorldPoint point = resolved("1.5,2@chunk:1,3");
	EXPECT_EQ(point.chunk(), world::test::chunkAt(3, -2));
	EXPECT_EQ(point.metersFromCorner(), glm::dvec2(1.5, 2.0));
	EXPECT_NE(refusal("chunk:0,-1").find("not a chunk of the world's grid"), std::string::npos);
}

TEST_F(DevCoordinateTest, AnEntityAnchorIsWhereTheEntityIs) {
	const world::WorldPoint					colonist = ecs::test::fromLanding(40.0, -7.0);
	const world_sim::EntityPlace entityPlace = [&](ecs::EntityID entity) -> std::optional<world::WorldPoint> {
		return entity == 7 ? std::optional(colonist) : std::nullopt;
	};
	EXPECT_EQ(resolved("entity:7", entityPlace), colonist);
	EXPECT_EQ(resolved("0,5@entity:7", entityPlace), ecs::test::fromLanding(40.0, -2.0));
	EXPECT_NE(refusal("entity:8", entityPlace).find("entity #8"), std::string::npos);
	EXPECT_FALSE(refusal("entity:7").empty()) << "no entities to anchor to";
}

// The grid cannot map latitude and longitude to a place until the planet's sheet (world-coordinates.md step 17).
TEST_F(DevCoordinateTest, LatitudeAndLongitudeAreRefusedUntilTheGridMapsThem) {
	EXPECT_NE(refusal("latlon:10,20").find("latitude and longitude"), std::string::npos);
}

TEST_F(DevCoordinateTest, AnOffsetWrapsAroundASheetAndStopsAtItsEdge) {
	const world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
	const world::WorldPoint		  pastSeam = resolved("600,0@chunk:-1,255");
	EXPECT_EQ(pastSeam.chunk(), world::test::chunkAt(0, 0));
	EXPECT_NEAR(pastSeam.metersFromCorner().x, 88.0, 1e-9);
	EXPECT_NE(refusal("0,600@chunk:-53,0").find("past the edge"), std::string::npos);
}

TEST_F(DevCoordinateTest, AListResolvesInOrderAndOneBadItemRefusesIt) {
	const world_sim::DevPoints points = world_sim::parseDevPoints("1,2;3,4@chunk:-1,1;;5,6;", {});
	ASSERT_TRUE(points.error.empty()) << points.error;
	ASSERT_EQ(points.points.size(), 3U);
	EXPECT_EQ(points.points[0], ecs::test::fromLanding(1.0, 2.0));
	EXPECT_EQ(points.points[1], ecs::test::fromLanding(515.0, 4.0));
	EXPECT_EQ(points.points[2], ecs::test::fromLanding(5.0, 6.0));
	EXPECT_TRUE(world_sim::parseDevPoints("", {}).points.empty());

	const world_sim::DevPoints broken = world_sim::parseDevPoints("1,2;oops;3,4", {});
	EXPECT_TRUE(broken.points.empty());
	EXPECT_NE(broken.error.find("'oops'"), std::string::npos);
}

TEST_F(DevCoordinateTest, AViewPrintsChunkMetresInChunkAndOffsetFromLanding) {
	EXPECT_EQ(
		world_sim::devPointJson(ecs::test::fromLanding(1036.5, -3.25)),
		R"({"chunk":[0,2],"inChunk":[12.500,508.750],"fromLanding":[1036.5,-3.25]})"
	);
	EXPECT_EQ(
		world_sim::devPointJson(resolved("0.0004,0@chunk:-1,0")),
		R"({"chunk":[-1,0],"inChunk":[0.000,0.000],"fromLanding":[0.0004,0]})"
	);
}

TEST_F(DevCoordinateTest, TooFewPointsAreRefusedWithTheCountTheVerbNeeds) {
	EXPECT_EQ(world_sim::pointCountRefusal("foundation", 3, 2), "foundation: pts needs at least 3 'x,y' pairs (got 2)");
	EXPECT_TRUE(world_sim::pointCountRefusal("walls", 2, 5).empty());
}
