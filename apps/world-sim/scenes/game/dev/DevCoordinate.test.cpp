#include "scenes/game/dev/DevCoordinate.h"

#include <ecs/LandingPoints.test.h>
#include <ecs/PlaceRounding.test.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <array>
#include <cmath>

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

// Offsets are doubles; a place is on the planet's lattice, under a millimetre from the spot asked for.
TEST_F(DevCoordinateTest, OffsetsParseAsDoubles) {
	EXPECT_EQ(parsed("1000.0001,-0.0000005").offsetMeters, glm::dvec2(1000.0001, -0.0000005));
	const glm::dvec2 offset = world::offsetExact(ecs::test::fromLanding(0.0, 0.0), resolved("100000.25,0"));
	EXPECT_NEAR(offset.x, 100000.25, 0.001);
	EXPECT_NEAR(offset.y, 0.0, 0.001);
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

TEST_F(DevCoordinateTest, AChunkAnchorIsItsMiddle) {
	for (const world::test::TestPlace& place : world::test::kTestPlaces) {
		SCOPED_TRACE(place);
		const world::ChunkCoordinate chunk = world::test::pointAt(place).chunk();
		const world::WorldPoint		 point = resolved("1.5,2@" + world_sim::devChunkText(chunk));
		EXPECT_EQ(point.chunk(), chunk);
		EXPECT_NEAR(point.metersFromMiddle().x, 1.5, 0.001);
		EXPECT_NEAR(point.metersFromMiddle().y, 2.0, 0.001);
	}
	EXPECT_NE(refusal("chunk:0,-1").find("not a chunk of the world's grid"), std::string::npos);
	EXPECT_NE(refusal("chunk:1000000,0").find("not a chunk of the world's grid"), std::string::npos);
}

TEST_F(DevCoordinateTest, AnEntityAnchorIsWhereTheEntityIs) {
	const world::WorldPoint					colonist = ecs::test::fromLanding(40.0, -7.0);
	const world_sim::EntityPlace entityPlace = [&](ecs::EntityID entity) -> std::optional<world::WorldPoint> {
		return entity == 7 ? std::optional(colonist) : std::nullopt;
	};
	EXPECT_EQ(resolved("entity:7", entityPlace), colonist);
	EXPECT_EQ(resolved("0,5@entity:7", entityPlace), colonist + glm::dvec2(0.0, 5.0)) << "by its own north, not the landing's";
	EXPECT_NE(refusal("entity:8", entityPlace).find("entity #8"), std::string::npos);
	EXPECT_FALSE(refusal("entity:7").empty()) << "no entities to anchor to";
}

TEST_F(DevCoordinateTest, LatitudeAndLongitudeAreAPlace) {
	EXPECT_EQ(resolved("latlon:-60,170"), world::test::pointAt({"", -60.0, 170.0}));
	EXPECT_EQ(resolved("0,5@latlon:90,0"), world::test::pointAt({"", 90.0, 0.0}) + glm::dvec2(0.0, 5.0));
}

TEST_F(DevCoordinateTest, AnOffsetGoesOnAcrossLongitude180AndOverAPole) {
	const world::WorldPoint across = resolved("600,0@latlon:0,179.999");
	EXPECT_LT(world::distanceMeters(across, resolved("latlon:0,-179.995604")), 0.1F);
	EXPECT_NEAR(world::distanceMeters(across, resolved("latlon:0,179.999")), 600.0F, 0.001F);
	EXPECT_NEAR(world::distanceMeters(resolved("0,-600@latlon:89.999,0"), resolved("0,-600@latlon:89.999,180")), 978.0F, 1.0F)
		<< "each is 489 m past the pole on the other's side";
	EXPECT_NE(refusal("0,1000000@latlon:0,0").find("too far"), std::string::npos);
}

TEST_F(DevCoordinateTest, AListResolvesInOrderAndOneBadItemRefusesIt) {
	const world_sim::DevPoints points = world_sim::parseDevPoints("1,2;3,4@latlon:-60,170;;5,6;", {});
	ASSERT_TRUE(points.error.empty()) << points.error;
	ASSERT_EQ(points.points.size(), 3U);
	EXPECT_EQ(points.points[0], ecs::test::fromLanding(1.0, 2.0));
	EXPECT_EQ(points.points[1], world::test::pointAt({"", -60.0, 170.0}) + glm::dvec2(3.0, 4.0));
	EXPECT_EQ(points.points[2], ecs::test::fromLanding(5.0, 6.0));
	EXPECT_TRUE(world_sim::parseDevPoints("", {}).points.empty());

	const world_sim::DevPoints broken = world_sim::parseDevPoints("1,2;oops;3,4", {});
	EXPECT_TRUE(broken.points.empty());
	EXPECT_NE(broken.error.find("'oops'"), std::string::npos);
}

TEST_F(DevCoordinateTest, ARectanglesCornersAreMeasuredFromItsAnchor) {
	const char* const		 far = world::test::testPlace().latitude < 0.0 ? "latlon:45,-150" : "latlon:-60,-150";
	const world::WorldPoint	 anchor = resolved(far);
	const world_sim::DevRect rect = world_sim::parseDevRect(std::string("20,16,-12,8@") + far, {});
	ASSERT_EQ(rect.corners.size(), 4U) << rect.error;
	EXPECT_EQ(rect.low, glm::dvec2(-12.0, 8.0));
	EXPECT_EQ(rect.high, glm::dvec2(20.0, 16.0));
	EXPECT_EQ(rect.corners[0], anchor + glm::dvec2(-12.0, 8.0));
	EXPECT_EQ(rect.corners[1], anchor + glm::dvec2(20.0, 8.0));
	EXPECT_EQ(rect.corners[2], anchor + glm::dvec2(20.0, 16.0));
	EXPECT_EQ(rect.corners[3], anchor + glm::dvec2(-12.0, 16.0));
	EXPECT_EQ(world_sim::parseDevRect("1,2,3,4", {}).corners.at(0), ecs::test::fromLanding(1.0, 2.0));

	for (const char* const broken : {"", "1,2,3", "1,2,3,4,5", "1,2,x,4", "1,2,inf,4", "1,2,3,4@", "1,2,3,4@nowhere", "1,2,3,4@entity:5", "0,0,1e30,1"}) {
		const world_sim::DevRect refused = world_sim::parseDevRect(broken, {});
		EXPECT_TRUE(refused.corners.empty()) << broken;
		EXPECT_FALSE(refused.error.empty()) << broken;
	}
}

TEST_F(DevCoordinateTest, AViewPrintsTheChunkTheMetresFromItsMiddleAndFromTheLanding) {
	for (const world::WorldPoint point : {ecs::test::fromLanding(1036.5, -3.25), resolved("latlon:-60,170")}) {
		const auto					 json = nlohmann::json::parse(world_sim::devPointJson(point));
		const world::ChunkCoordinate chunk = point.chunk();
		EXPECT_EQ(json.at("chunk"), nlohmann::json({chunk.band, chunk.number}));
		const auto		 meters = json.at("fromChunkMiddle").get<std::array<double, 2>>();
		const glm::dvec2 exact = point.metersFromMiddle();
		EXPECT_NEAR(meters[0], exact.x, 0.0006);
		EXPECT_NEAR(meters[1], exact.y, 0.0006);
	}
	const auto near = nlohmann::json::parse(world_sim::devPointJson(ecs::test::fromLanding(1036.5, -3.25)));
	const auto offset = near.at("fromLanding").get<std::array<double, 2>>();
	EXPECT_NEAR(offset[0], 1036.5, 0.001);
	EXPECT_NEAR(offset[1], -3.25, 0.001);
	// A place well over on the other side of the equator.
	const char* const across = world::test::testPlace().latitude < 0.0 ? "latlon:45,-150" : "latlon:-60,-150";
	const auto		  far = nlohmann::json::parse(world_sim::devPointJson(resolved(across)));
	EXPECT_GT(std::hypot(far.at("fromLanding")[0].get<double>(), far.at("fromLanding")[1].get<double>()), 8.0e6);
}

TEST_F(DevCoordinateTest, TooFewPointsAreRefusedWithTheCountTheVerbNeeds) {
	EXPECT_EQ(world_sim::pointCountRefusal("foundation", 3, 2), "foundation: pts needs at least 3 'x,y' pairs (got 2)");
	EXPECT_TRUE(world_sim::pointCountRefusal("walls", 2, 5).empty());
}
