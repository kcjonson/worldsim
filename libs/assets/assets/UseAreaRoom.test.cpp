#include "assets/UseAreaRoom.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

using namespace assets;

namespace {

	std::vector<glm::vec2> rect(float minX, float minY, float maxX, float maxY) {
		return {{minX, minY}, {maxX, minY}, {maxX, maxY}, {minX, maxY}};
	}

	std::vector<AreaPolygon> area(float minX, float minY, float maxX, float maxY) {
		return {{.outer = rect(minX, minY, maxX, maxY)}};
	}

	geometry::Ring millimetres(const std::vector<glm::vec2>& ring) {
		geometry::Ring out;
		for (const glm::vec2 point : ring) {
			out.push_back({std::llround(point.x * 1000.0F), std::llround(point.y * 1000.0F)});
		}
		return out;
	}

	// Open ground over a rectangle, as two triangles, ending all round it.
	OpenGround groundOver(float minX, float minY, float maxX, float maxY) {
		const geometry::Ring corners = millimetres(rect(minX, minY, maxX, maxY));
		OpenGround			 ground;
		ground.faces.push_back({corners[0], corners[1], corners[2]});
		ground.faces.push_back({corners[0], corners[2], corners[3]});
		for (size_t i = 0; i < 4; ++i) {
			ground.meshEdges.emplace_back(corners[i], corners[(i + 1) % 4]);
		}
		return ground;
	}

	constexpr float kRadius = kLargestColonistRadiusMeters;

	StandingRegion room(const std::vector<AreaPolygon>& area, const std::vector<std::vector<glm::vec2>>& obstacles, const OpenGround* ground, float turn = 0.0F) {
		return standingRegion(area, obstacles, ground, GroundReading::Explored, kRadius, turn);
	}

	// `polygons` turned by `radians` about the origin, as an item's areas turn with it.
	std::vector<AreaPolygon> turned(std::vector<AreaPolygon> polygons, float radians) {
		for (AreaPolygon& polygon : polygons) {
			for (glm::vec2& point : polygon.outer) {
				point = {point.x * std::cos(radians) - point.y * std::sin(radians), point.x * std::sin(radians) + point.y * std::cos(radians)};
			}
		}
		return polygons;
	}

} // namespace

// An obstacle holding the whole area has no edge near it and still takes all of it: a table's pending target over a
// station's small front area, or a use area wholly inside the item's own body (rotatable-placed-items 4.2, rule 11).
TEST(UseAreaRoomTest, AnObstacleHoldingTheWholeAreaTakesIt) {
	const std::vector<AreaPolygon> front = area(-0.4F, 0.3F, 0.4F, 1.1F);
	EXPECT_FALSE(room(front, {}, nullptr).empty());
	EXPECT_TRUE(room(front, {rect(-1.5F, -0.8F, 1.5F, 2.2F)}, nullptr).empty()) << "a 3 m table over it";
	EXPECT_TRUE(room(area(-0.4F, -0.4F, 0.4F, 0.4F), {rect(-1.5F, -1.5F, 1.5F, 1.5F)}, nullptr).empty()) << "inside its own body";
}

// Room is the same at every turn: the disc turns with the item, so a strip along the item a millimetre wider than the disc
// fits and one a millimetre narrower doesn't, at any turn, for validation and for the path the ghost and the installed
// item take (the area eroded once, placed, then judged). The erosion is conservative, not exact: elsewhere it can leave up
// to 6 mm less room than a true disc, or 11 mm on chorded runs, never more.
TEST(UseAreaRoomTest, RoomIsTheSameAtEveryTurn) {
	for (const float degrees : {0.0F, 5.625F, 17.0F, 45.0F, 90.0F, 211.3F}) {
		const float radians = degrees * std::numbers::pi_v<float> / 180.0F;
		EXPECT_FALSE(room(turned(area(-1.5F, 0.0F, 1.5F, 0.601F), radians), {}, nullptr, radians).empty()) << degrees;
		EXPECT_TRUE(room(turned(area(-1.5F, 0.0F, 1.5F, 0.599F), radians), {}, nullptr, radians).empty()) << degrees;
		const auto placed = [&](float depth) {
			const StandingRegion eroded = placedRegion(erodedArea(area(-1.5F, 0.0F, 1.5F, depth), kRadius), {12.0F, -7.0F}, radians);
			return standingRegion(eroded, {}, nullptr, GroundReading::Explored, kRadius, radians);
		};
		EXPECT_FALSE(placed(0.601F).empty()) << "eroded once and placed, " << degrees;
		EXPECT_TRUE(placed(0.599F).empty()) << "eroded once and placed, " << degrees;
	}
}

// One colonist fits in a strip a millimetre wider than his disc, and none in one a millimetre narrower; a square smaller
// than the disc erodes to nothing (rotatable-placed-items 4.2).
TEST(UseAreaRoomTest, ADiscFitsByAMillimetreOrNotAtAll) {
	EXPECT_FALSE(room(area(0.0F, 0.0F, 3.0F, 0.601F), {}, nullptr).empty());
	EXPECT_TRUE(room(area(0.0F, 0.0F, 3.0F, 0.599F), {}, nullptr).empty());
	EXPECT_TRUE(room(area(0.0F, 0.0F, 0.5F, 0.5F), {}, nullptr).empty()) << "eroded to nothing";
	// Far from the origin, where the world's float positions stand.
	EXPECT_FALSE(room(area(4000.0F, -2500.0F, 4003.0F, -2499.399F), {}, nullptr).empty());
}

// A body in the area takes its ground and a disc's width round it; the room left beside it decides.
TEST(UseAreaRoomTest, ABodyInTheAreaTakesItsRoom) {
	const std::vector<AreaPolygon> strip = area(0.0F, 0.0F, 2.0F, 1.0F);
	EXPECT_TRUE(room(strip, {rect(0.5F, -0.5F, 1.5F, 1.5F)}, nullptr).empty()) << "0.5 m left either side";
	EXPECT_FALSE(room(strip, {rect(0.7F, -0.5F, 1.3F, 1.5F)}, nullptr).empty()) << "0.7 m left either side";
	EXPECT_TRUE(room(strip, {rect(-1.0F, 0.32F, 3.0F, 2.0F)}, nullptr).empty()) << "2 cm left along the edge";
}

// With open ground, what is off it (water, a wall, a placed obstacle, ground not meshed) is no place to stand: ground
// ending 0.5 m into a 1 m area leaves no room, ground over the whole of it does.
TEST(UseAreaRoomTest, GroundEndingInTheAreaTakesItsRoom) {
	const std::vector<AreaPolygon> square = area(0.0F, 0.0F, 1.0F, 1.0F);
	const OpenGround			   half = groundOver(-1.0F, -1.0F, 0.5F, 2.0F);
	const OpenGround			   whole = groundOver(-1.0F, -1.0F, 2.0F, 2.0F);
	EXPECT_TRUE(room(square, {}, &half).empty());
	EXPECT_FALSE(room(square, {}, &whole).empty());
}

// Two areas each have their own room: one taken by a body, the other still fits a colonist.
TEST(UseAreaRoomTest, EachAreaHasItsOwnRoom) {
	const std::vector<std::vector<glm::vec2>> body{rect(-1.5F, -0.4F, -0.5F, 0.4F)};
	EXPECT_TRUE(room(area(-1.4F, -0.3F, -0.6F, 0.3F), body, nullptr).empty());
	EXPECT_FALSE(room(area(0.6F, -0.4F, 1.4F, 0.4F), body, nullptr).empty());
}

// A stand point is the colonist himself when he stands in the region, else the region's nearest point, a little in
// from its edge.
TEST(UseAreaRoomTest, TheStandPointIsTheNearestPointOfTheRegion) {
	const StandingRegion region = room(area(0.0F, 0.0F, 2.0F, 2.0F), {}, nullptr);
	ASSERT_EQ(region.pieces.size(), 1U);
	const geometry::RegionPolygon& piece = region.pieces.front();
	EXPECT_EQ(nearestPointIn(piece, {1.0F, 1.2F}, 0.02F), glm::vec2(1.0F, 1.2F));
	const glm::vec2 fromLeft = nearestPointIn(piece, {-5.0F, 1.0F}, 0.02F);
	EXPECT_NEAR(fromLeft.x, 0.32F, 0.002F);
	EXPECT_NEAR(fromLeft.y, 1.0F, 0.002F);
	EXPECT_TRUE(pieceHolds(piece, fromLeft));
	EXPECT_TRUE(pieceHolds(piece, pointInside(piece)));
}
