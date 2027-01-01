#include "SnapShapes.h"

#include "ConstructionWorld.h"
#include "DrawnAreas.h"
#include "SnapEngine.h"
#include "SnapTestFixtures.h"

#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <limits>

using namespace construction;
using namespace construction::snap_test;

// Two foundations side by side share a corner and an edge, so the pointer is as far from the one as from the other. The
// list keeps the order of foundations(), and the later one is the one caught.
TEST(SnapShapes, ATieGoesToTheLaterFoundation) {
	const geometry::Ring west{{0, 0}, {5000, 0}, {5000, 5000}, {0, 5000}};
	const geometry::Ring east{{5000, 0}, {10000, 0}, {10000, 5000}, {5000, 5000}};
	const world::Frame	 elsewhere = world::Frame::at(landingFrame().point(geometry::Vec2i64{20000, 20000}));
	for (const bool westFirst : {true, false}) {
		ConstructionWorld world;
		ASSERT_TRUE(world.commitFoundation(landingFrame(), westFirst ? west : east, westFirst ? "Wood" : "Stone").ok());
		const CommitResult later = world.commitFoundation(landingFrame(), westFirst ? east : west, westFirst ? "Stone" : "Wood");
		ASSERT_TRUE(later.ok());

		for (const world::Frame& frame : {landingFrame(), elsewhere}) {
			SCOPED_TRACE(testing::Message() << "west first " << westFirst << ", own frame " << (frame == landingFrame()));
			const SnapShapes shapes = foundationSnapShapes(world, frame);
			ASSERT_EQ(shapes.shapes.size(), world.foundations().size());
			for (std::size_t index = 0; index < shapes.shapes.size(); ++index) {
				EXPECT_EQ(shapes.shapes[index].key, (ShapeKey{ShapeKind::Foundation, world.foundations()[index].id}));
				EXPECT_EQ(shapes.shapes[index].placementOrder, world.foundations()[index].placementOrder);
			}

			const auto corner = nearestShapeCorner(shapes, frame.meters(landingFrame().point(geometry::Vec2i64{5000, -100})), 0.4F);
			ASSERT_TRUE(corner.has_value());
			EXPECT_EQ(corner->shape.id, later.id);
			const auto edge = nearestShapeEdge(shapes, frame.meters(landingFrame().point(geometry::Vec2i64{5000, 2500})), 0.3F);
			ASSERT_TRUE(edge.has_value());
			// Measured from its two ends, a slanted edge can be a hair off a tie.
			const auto offEdgeOf = [&](const ShapeKey& key) {
				return nearestShapeEdge(shapes, frame.meters(landingFrame().point(geometry::Vec2i64{5000, 2500})), 0.3F, key).value().distanceMeters;
			};
			const float offEarlier = offEdgeOf(shapes.shapes.front().key);
			const float offLater = offEdgeOf(shapes.shapes.back().key);
			EXPECT_EQ(edge->shape.id == later.id, offLater <= offEarlier);
			EXPECT_NEAR(offLater, offEarlier, 0.002F);
		}
	}
}

// Whatever is drawn catches a field's edge as it does a foundation's, in the field's own frame and out of it.
TEST(SnapShapes, FieldsComeAfterFoundations) {
	ConstructionWorld		  world;
	fields::FieldStore		  store(fields::test::kRules);
	const DrawnAreas		  areas(world, store);
	const geometry::Ring	  drawn{{0, 0}, {5000, 0}, {5000, 5000}, {0, 5000}};
	ASSERT_TRUE(world.commitFoundation(landingFrame(), drawn, "Wood").ok());
	const world::Frame	  fieldFrame = world::Frame::at(landingFrame().point(geometry::Vec2i64{20000, 0}));
	const fields::FieldId field = store.add(fieldFrame, drawn, 0).id;
	ASSERT_NE(field, fields::kInvalidField);

	for (const world::Frame& frame : {landingFrame(), fieldFrame}) {
		const SnapShapes shapes = areaSnapShapes(world, areas, frame, std::numeric_limits<double>::infinity());
		ASSERT_EQ(shapes.shapes.size(), 2U);
		EXPECT_EQ(shapes.shapes[0].key.kind, ShapeKind::Foundation);
		EXPECT_EQ(shapes.shapes[1].key, (ShapeKey{ShapeKind::Field, field}));
		EXPECT_EQ(shapes.shapes[1].own.outer, drawn);
		const auto edge = nearestShapeEdge(shapes, frame.meters(fieldFrame.point(geometry::Vec2i64{2500, -100})), 0.3F);
		ASSERT_TRUE(edge.has_value());
		EXPECT_EQ(edge->shape, (ShapeKey{ShapeKind::Field, field}));
	}
	EXPECT_EQ(foundationSnapShapes(world, landingFrame()).shapes.size(), 1U);
}

// The shapes in reach of the pointer snap a first point as every shape does, guides and common lengths included.
TEST(SnapShapes, AFirstPointSnapsTheSameToTheShapesInReach) {
	ConstructionWorld		  world;
	fields::FieldStore		  store(fields::test::kRules);
	const DrawnAreas		  areas(world, store);
	ASSERT_TRUE(world.commitFoundation(landingFrame(), rectangle(0.0, 0.0, 0.0, 5.0, 5.0), "Wood").ok());
	ASSERT_TRUE(world.commitFoundation(landingFrame(), rectangle(150.0, 0.0, 0.0, 5.0, 5.0), "Wood").ok());
	ASSERT_EQ(store.add(landingFrame(), rectangle(12.0, 2.0, 30.0, 10.0, 6.0), 0).refusal, "");
	ASSERT_EQ(store.add(landingFrame(), rectangle(-300.0, 0.0, 0.0, 10.0, 6.0), 0).refusal, "");

	const assets::SnappingConfig snapping;
	const Vec2					 atItsOrigin{0.0F, 0.0F};
	for (int east = -20; east <= 40; ++east) {
		for (int south = -20; south <= 20; ++south) {
			const geometry::Vec2i64 pointer{east * 730 + 40, south * 610 - 30};
			SCOPED_TRACE(testing::Message() << pointer.x << ", " << pointer.y);
			const world::Frame frame = world::Frame::at(landingFrame().point(pointer));
			const SnapShapes   inReach = areaSnapShapes(world, areas, frame, firstPointSnapReachMeters(snapping));
			const SnapShapes   all = areaSnapShapes(world, areas, frame, std::numeric_limits<double>::infinity());
			ASSERT_EQ(all.shapes.size(), 4U);
			ASSERT_LE(inReach.shapes.size(), 2U);
			const SnapResult part = SnapEngine(snapping, inReach).snap({}, atItsOrigin, foundationInput(everyAidOn()));
			const SnapResult whole = SnapEngine(snapping, all).snap({}, atItsOrigin, foundationInput(everyAidOn()));
			ASSERT_EQ(part.kind, whole.kind);
			ASSERT_EQ(part.point, whole.point);
			ASSERT_EQ(part.guideCount, whole.guideCount);
		}
	}
}
