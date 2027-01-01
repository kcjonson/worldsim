// The shared drawing gestures over a target that is nothing like a foundation.

#include "scenes/game/world/construction/AreaTarget.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/DrawingSystemFixture.test.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionValidator.h>
#include <construction/RectangleSnap.h>
#include <construction/SnapEngine.h>
#include <construction/SnapShapes.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using world_sim::testing::kViewportHeight;
using world_sim::testing::kViewportWidth;

namespace {

	using Toast = std::pair<std::string, std::string>;

	// Where the target's fits put a shape: a metre along x for a ring, a metre along y for a rectangle.
	constexpr std::int64_t kFitMillimeters = 1000;

	// Takes any shape it isn't told to refuse, and keeps the rings it is handed.
	class PlainTarget final : public world_sim::AreaTarget {
	  public:
		std::vector<construction::SnapShape> neighbours;
		std::uint64_t						 changes = 1;
		construction::ValidationCode		 pointCode = construction::ValidationCode::Ok;
		std::string							 choiceReason;
		std::string							 shapeReason;
		std::string							 groundReason;
		std::vector<geometry::Ring>			 committed;
		float								 clearanceMeters = 0.0F;
		mutable std::optional<bool>			 rectangleTurns; // what the last rectangle fit was asked
		mutable int							 shapesJudged = 0;
		mutable int							 snapShapesRead = 0;
		mutable double						 reachAskedMeters = 0.0;
		bool								 frameGoesWithPointer = false;

		[[nodiscard]] world_sim::AreaUse use() const override { return world_sim::AreaUse::Foundation; }
		[[nodiscard]] world::Frame frameAt(const world::WorldPoint& first) const override {
			return frameGoesWithPointer ? world::Frame::at(first) : world_sim::testing::landingFrame();
		}
		[[nodiscard]] construction::SnapShapes snapShapes(const world::Frame& frame, double reachMeters) const override {
			++snapShapesRead;
			reachAskedMeters = reachMeters;
			return {.frame = frame, .shapes = neighbours};
		}
		[[nodiscard]] std::uint64_t	 version() const override { return changes; }
		[[nodiscard]] geometry::Ring fitted(const world::Frame& /*frame*/, geometry::Ring ring) const override {
			for (geometry::Vec2i64& point : ring) {
				point.x += kFitMillimeters;
			}
			return ring;
		}
		[[nodiscard]] construction::RectangleShape
		fittedRectangle(const world::Frame& /*frame*/, const construction::RectangleShape& drawn, bool turns) const override {
			rectangleTurns = turns;
			construction::RectangleShape beside = drawn;
			for (geometry::Vec2i64& point : beside.ring) {
				point.y += kFitMillimeters;
			}
			return beside;
		}
		[[nodiscard]] std::int64_t leastPointDistanceMm() const override { return 0; }
		[[nodiscard]] float		   sideClearanceMeters() const override { return clearanceMeters; }
		[[nodiscard]] construction::ValidationResult
		judgePoint(const world::Frame& /*frame*/, const geometry::Ring& /*placed*/, geometry::Vec2i64 /*candidate*/) const override {
			return {.code = pointCode};
		}
		[[nodiscard]] std::string choiceRefusal() const override { return choiceReason; }
		[[nodiscard]] std::string shapeRefusal(const world::Frame& /*frame*/, const geometry::Ring& /*ring*/) const override {
			++shapesJudged;
			return shapeReason;
		}
		[[nodiscard]] std::string			groundRefusal(const world::PointRing& /*outline*/) const override { return groundReason; }
		[[nodiscard]] world_sim::AreaNotice refusedNotice(const std::string& reason) const override {
			return {.title = "Not here", .message = reason};
		}
		world_sim::AreaCommit commit(const world::Frame& /*frame*/, const geometry::Ring& ring) override {
			committed.push_back(ring);
			return {.ok = true, .notice = {.title = "Shape placed", .message = "as drawn"}};
		}
		[[nodiscard]] world_sim::AreaModify* modify() override { return nullptr; }
		[[nodiscard]] world_sim::AreaRows*	 rows() override { return nullptr; }
		void describe(const world::Frame& /*frame*/, const world_sim::DrawnShape& /*shape*/, world_sim::DrawingStatus& /*status*/)
			const override {}
	};

	class AreaTargetTest : public world_sim::testing::DrawingVisibilityTest {
	  protected:
		void TearDown() override {
			drawing.reset();
			DrawingVisibilityTest::TearDown();
		}
		// With Alt held, so no snap moves a point.
		void place(std::initializer_list<glm::vec2> corners) {
			for (const glm::vec2 corner : corners) {
				const glm::vec2 screen = seen.screenOf(corner);
				drawing->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight, true);
			}
		}
		void pressAndRelease(glm::vec2 pressed, glm::vec2 released, bool alt) {
			const glm::vec2 from = seen.screenOf(pressed);
			const glm::vec2 to = seen.screenOf(released);
			drawing->handlePress(from.x, from.y, kViewportWidth, kViewportHeight, alt);
			drawing->handleClick(to.x, to.y, kViewportWidth, kViewportHeight, alt);
		}
		// One ring of four corners was handed over, the least x and y of them at `least`.
		static void expectOneShape(const PlainTarget& target, double squareMeters, geometry::Vec2i64 least) {
			ASSERT_EQ(target.committed.size(), 1U);
			const geometry::Ring& ring = target.committed.front();
			ASSERT_EQ(ring.size(), 4U);
			EXPECT_NEAR(std::abs(geometry::signedAreaSquareMeters(ring)), squareMeters, 0.1);
			geometry::Vec2i64 found = ring.front();
			for (const geometry::Vec2i64& point : ring) {
				found.x = std::min(found.x, point.x);
				found.y = std::min(found.y, point.y);
			}
			EXPECT_NEAR(static_cast<double>(found.x), static_cast<double>(least.x), 2.0);
			EXPECT_NEAR(static_cast<double>(found.y), static_cast<double>(least.y), 2.0);
		}
		static construction::SnapShape squareWithCornerAt(std::uint64_t id, float x, float y) {
			const std::vector<glm::vec2> corners{{x, y}, {x + 4.0F, y}, {x + 4.0F, y + 4.0F}, {x, y + 4.0F}};
			return {
				.key = {.kind = construction::ShapeKind::Foundation, .id = id},
				.frame = world_sim::testing::landingFrame(),
				.own = {.outer = construction::test::millimetersAt(corners), .holes = {}},
				.moved = std::nullopt,
				.placementOrder = id,
			};
		}

		PlainTarget target;
	};

} // namespace

TEST_F(AreaTargetTest, AFreeformShapeClosedOnItsFirstPointGoesToTheTarget) {
	drawing->pickAreaTool(target, assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 6.0F}, {0.0F, 6.0F}});
	ASSERT_EQ(drawing->status().pointCount, 4);
	EXPECT_TRUE(target.committed.empty());
	click({0.0F, 0.0F});
	expectOneShape(target, 48.0, {kFitMillimeters, 0});
	EXPECT_EQ(toasts, (std::vector<Toast>{{"Shape placed", "as drawn"}}));
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_EQ(drawing->status().mode, assets::DrawingMode::Freeform) << "ready for the next shape";
	EXPECT_TRUE(drawing->world().foundations().empty());
}

TEST_F(AreaTargetTest, ARectangleDraggedOutGoesToTheTarget) {
	drawing->activateAreaTool(target, assets::DrawingMode::Rectangle);
	pressAndRelease({0.0F, 0.0F}, {8.0F, 6.0F}, true);
	expectOneShape(target, 48.0, {0, kFitMillimeters});
	EXPECT_EQ(target.rectangleTurns, false) << "Alt keeps it as drawn";
	EXPECT_EQ(toasts, (std::vector<Toast>{{"Shape placed", "as drawn"}}));
	EXPECT_TRUE(drawing->isRectangleTool());
	EXPECT_TRUE(drawing->world().foundations().empty());
}

TEST_F(AreaTargetTest, ARectangleOfTwoClicksGoesToTheTarget) {
	drawing->activateAreaTool(target, assets::DrawingMode::Rectangle);
	pressAndRelease({0.0F, 0.0F}, {0.0F, 0.0F}, false);
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_TRUE(target.committed.empty());
	pressAndRelease({8.0F, 6.0F}, {8.0F, 6.0F}, false);
	expectOneShape(target, 48.0, {0, kFitMillimeters});
	EXPECT_EQ(target.rectangleTurns, true);
}

// From one side of a neighbour, round, and back to it: the neighbour's edge closes the shape.
TEST_F(AreaTargetTest, AShapeBackOnTheEdgeItStartedOnGoesToTheTarget) {
	target.neighbours = {squareWithCornerAt(1, 0.0F, 0.0F)};
	drawing->activateAreaTool(target, assets::DrawingMode::Freeform);
	click({1.0F, 0.0F});
	place({{1.0F, -3.0F}, {3.0F, -3.0F}});
	ASSERT_EQ(drawing->status().pointCount, 3);
	hover({3.0F, 0.0F});
	EXPECT_TRUE(drawing->status().finishesOnEdge);
	click({3.0F, 0.0F});
	expectOneShape(target, 6.0, {1000 + kFitMillimeters, -3000});
}

// Past the close radius of the first point (20 px, 0.42 m here), within the target's side clearance.
TEST_F(AreaTargetTest, ARefusedPointWithinTheSideClearanceOfTheFirstClosesTheShape) {
	drawing->activateAreaTool(target, assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 6.0F}, {0.0F, 6.0F}});
	target.pointCode = construction::ValidationCode::EdgeClearanceTooSmall;
	++target.changes;
	place({{0.5F, 0.5F}});
	EXPECT_TRUE(target.committed.empty()) << "no clearance, so only a refused point";
	EXPECT_EQ(drawing->status().pointCount, 4);
	target.clearanceMeters = 1.0F;
	place({{0.5F, 0.5F}});
	expectOneShape(target, 48.0, {kFitMillimeters, 0});
}

// The choice, then the shape, then the ground, each in the target's words. The shape's answer is kept until the target
// changes; the other two are asked again each time.
TEST_F(AreaTargetTest, ACloseIsRefusedByTheFirstReasonTheTargetHas) {
	target.choiceReason = "nothing is chosen";
	target.shapeReason = "the shape is wrong";
	target.groundReason = "the ground is wrong";
	drawing->activateAreaTool(target, assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 6.0F}, {0.0F, 6.0F}});
	const auto refusalOnClosing = [&] {
		toasts.clear();
		click({0.0F, 0.0F});
		return toasts;
	};
	EXPECT_EQ(refusalOnClosing(), (std::vector<Toast>{{"Not here", "nothing is chosen"}}));
	target.choiceReason.clear();
	EXPECT_EQ(refusalOnClosing(), (std::vector<Toast>{{"Cannot close", "the shape is wrong"}}));
	const int judged = target.shapesJudged;
	target.shapeReason.clear();
	EXPECT_EQ(refusalOnClosing(), (std::vector<Toast>{{"Cannot close", "the shape is wrong"}}));
	EXPECT_EQ(target.shapesJudged, judged);
	++target.changes;
	EXPECT_EQ(refusalOnClosing(), (std::vector<Toast>{{"Not here", "the ground is wrong"}}));
	EXPECT_EQ(drawing->status().pointCount, 4) << "a refusal keeps the shape";
	EXPECT_TRUE(target.committed.empty());
	target.groundReason.clear();
	EXPECT_EQ(refusalOnClosing(), (std::vector<Toast>{{"Shape placed", "as drawn"}}));
}

TEST_F(AreaTargetTest, APointTheTargetRefusesIsNotPlaced) {
	drawing->activateAreaTool(target, assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}});
	target.pointCode = construction::ValidationCode::AngleTooSharp;
	++target.changes;
	place({{8.0F, 0.0F}});
	EXPECT_EQ(drawing->status().pointCount, 1);
	EXPECT_EQ(toasts, (std::vector<Toast>{{"Invalid point", construction::validationReason(construction::ValidationCode::AngleTooSharp)}}));
}

TEST_F(AreaTargetTest, BackspaceTakesAPointAndEscapeTheShapeThenTheTool) {
	drawing->activateAreaTool(target, assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 6.0F}});
	EXPECT_TRUE(drawing->removeLastPoint());
	EXPECT_EQ(drawing->status().pointCount, 2);
	EXPECT_TRUE(drawing->cancel());
	EXPECT_EQ(drawing->status().pointCount, 0);
	EXPECT_TRUE(drawing->isActive());
	EXPECT_TRUE(drawing->cancel());
	EXPECT_FALSE(drawing->isActive());
	EXPECT_TRUE(target.committed.empty());
}

// The shapes are read once, however far the pointer moves, until the target's version does.
TEST_F(AreaTargetTest, APointSnapsToTheTargetsShapesAsTheyAreNow) {
	const auto kindAt = [&](glm::vec2 meters) {
		hover(meters);
		const world_sim::DrawingSnapshot shot = drawing->snapshot();
		return shot.snap ? shot.snap->kind : construction::SnapKind::None;
	};
	target.neighbours = {squareWithCornerAt(1, 10.0F, 5.0F)};
	drawing->activateAreaTool(target, assets::DrawingMode::Freeform);
	EXPECT_EQ(kindAt({9.95F, 5.0F}), construction::SnapKind::Vertex);
	EXPECT_NE(kindAt({-9.95F, 5.0F}), construction::SnapKind::Vertex);
	EXPECT_EQ(target.snapShapesRead, 1);

	target.neighbours.push_back(squareWithCornerAt(2, -10.0F, 5.0F));
	++target.changes;
	EXPECT_EQ(kindAt({-9.95F, 5.0F}), construction::SnapKind::Vertex);
	EXPECT_EQ(target.snapShapesRead, 2);
}

TEST_F(AreaTargetTest, OnlyTheFirstPointReadsJustTheShapesInReach) {
	target.frameGoesWithPointer = true;
	drawing->activateAreaTool(target, assets::DrawingMode::Freeform);
	hover({3.0F, 2.0F});
	EXPECT_LT(target.reachAskedMeters, 100.0);
	place({{3.0F, 2.0F}});
	hover({9.0F, 2.0F});
	EXPECT_TRUE(std::isinf(target.reachAskedMeters)) << "the frame stays, and the pointer leaves its origin";
	const int read = target.snapShapesRead;
	hover({12.0F, 4.0F});
	EXPECT_EQ(target.snapShapesRead, read);
}

TEST_F(AreaTargetTest, PickingAnotherAreaInTheSameModeDropsTheShapeInProgress) {
	drawing->pickAreaTool(drawing->foundations(), assets::DrawingMode::Freeform);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}});
	ASSERT_EQ(drawing->status().pointCount, 2);
	drawing->pickAreaTool(target, assets::DrawingMode::Freeform);
	EXPECT_EQ(drawing->status().pointCount, 0);
	place({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 6.0F}, {0.0F, 6.0F}});
	click({0.0F, 0.0F});
	expectOneShape(target, 48.0, {kFitMillimeters, 0});
	EXPECT_TRUE(drawing->world().foundations().empty());
}
