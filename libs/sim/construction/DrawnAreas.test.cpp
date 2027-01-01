#include "DrawnAreas.h"

#include "ConstructionPoints.test.h"
#include "ConstructionWorld.h"

#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>

namespace construction {
	namespace {

		using geometry::Ring;

		Ring square(std::int64_t west, std::int64_t north, std::int64_t side) {
			return {{west, north}, {west + side, north}, {west + side, north + side}, {west, north + side}};
		}

		struct DrawnAreasTest : ::testing::TestWithParam<world::test::TestPlace> {
			const world::Frame frame = world::Frame::at(world::test::pointAt(GetParam()));
			ConstructionWorld  floors;
			fields::FieldStore store{fields::test::kRules};
			DrawnAreas		   areas{floors, store};
		};

		TEST_P(DrawnAreasTest, AFieldAndAFoundationShareNoGroundWhicheverIsFirst) {
			ASSERT_TRUE(floors.commitFoundation(frame, square(0, 0, 10'000), "Wood").ok());
			ASSERT_EQ(store.add(frame, square(100'000, 0, 10'000), 0).refusal, "");

			for (const auto& [west, name] : {std::pair<std::int64_t, std::string>{0, "a foundation"}, {100'000, "Field 1"}}) {
				SCOPED_TRACE(name);
				EXPECT_EQ(areas.overlapRefusal(frame, square(west + 9000, 2000, 5000)), "overlaps " + name) << "over its edge";
				EXPECT_EQ(areas.overlapRefusal(frame, square(west + 9000, 9000, 5000)), "overlaps " + name) << "over its corner";
				EXPECT_EQ(areas.overlapRefusal(frame, square(west + 3000, 3000, 3000)), "overlaps " + name) << "inside it";
				EXPECT_EQ(areas.overlapRefusal(frame, square(west - 5000, -5000, 20'000)), "overlaps " + name) << "all round it";
				EXPECT_EQ(areas.overlapRefusal(frame, square(west + 10'000, 0, 10'000)), "") << "along its edge";
				EXPECT_EQ(areas.overlapRefusal(frame, square(west + 10'000, 10'000, 10'000)), "") << "at its corner";
			}
			EXPECT_EQ(areas.overlapRefusal(frame, square(2000, 2000, 5000), AreaKind::Foundation), "") << "the validator judges floors";
			EXPECT_EQ(areas.overlapRefusal(frame, square(102'000, 2000, 5000), AreaKind::Foundation), "overlaps Field 1");
		}

		TEST_P(DrawnAreasTest, WhatOnlyTouchesIsFoundByEdgeAndByCorner) {
			ASSERT_TRUE(floors.commitFoundation(frame, square(0, 0, 10'000), "Wood").ok());
			ASSERT_EQ(store.add(frame, square(100'000, 0, 10'000), 0).refusal, "");
			EXPECT_EQ(areas.touchRefusal(frame, square(10'000, 2000, 5000)), "overlaps a foundation") << "along its edge";
			EXPECT_EQ(areas.touchRefusal(frame, square(110'000, 2000, 5000)), "overlaps Field 1") << "along its edge";
			EXPECT_EQ(areas.touchRefusal(frame, square(110'000, -5000, 20'000)), "overlaps Field 1") << "with its corners on ours";
			EXPECT_EQ(areas.touchRefusal(frame, square(110'000, 10'000, 5000)), "overlaps Field 1") << "at its corner";
			EXPECT_EQ(areas.touchRefusal(frame, square(110'010, 2000, 5000)), "") << "a centimetre off";
		}

		TEST_P(DrawnAreasTest, AnAreaDrawnInAnotherFrameIsJudgedWhereItLies) {
			ASSERT_EQ(store.add(frame, square(0, 0, 10'000), 0).refusal, "");
			const world::Frame other = world::Frame::at(frame.point(geometry::Vec2i64{400'000, -300'000}));
			const Ring		   beside = other.millimeters(frame.ring(square(10'010, 0, 5000)));
			const Ring		   over = other.millimeters(frame.ring(square(9900, 0, 5000)));
			EXPECT_EQ(areas.conflictWith(other, beside), nullptr);
			ASSERT_NE(areas.conflictWith(other, over), nullptr);
			EXPECT_EQ(areas.conflictWith(other, over)->kind, AreaKind::Field);
		}

		// A notch that comes as near the far side as a field's may: rounded again in each frame it still touches nothing.
		TEST_P(DrawnAreasTest, AFieldAllButTouchingItselfIsOverlappedInEveryFrame) {
			ASSERT_EQ(store.add(frame, {{0, 0}, {10'000, 0}, {10'000, 8000}, {5000, 5}, {0, 8000}}, 0).refusal, "");
			for (std::int64_t step = 0; step < 40; ++step) {
				const world::Frame other = world::Frame::at(frame.point(geometry::Vec2i64{400'000 + 7137 * step, -300'000 + 9211 * step}));
				EXPECT_NE(areas.conflictWith(other, other.millimeters(frame.ring(square(500, 500, 1000)))), nullptr) << step;
			}
		}

		TEST_P(DrawnAreasTest, AFieldFitsInACourtyard) {
			const geometry::RegionPolygon round{
				square(0, 0, 30'000), {{{10'000, 10'000}, {10'000, 20'000}, {20'000, 20'000}, {20'000, 10'000}}}
			};
			ASSERT_EQ(store.add(frame, square(12'000, 12'000, 5000), 0).refusal, "");
			EXPECT_EQ(areas.conflictWith(frame, round), nullptr);
			EXPECT_NE(areas.conflictWith(frame, round.outer), nullptr);
		}

		TEST_P(DrawnAreasTest, TheListFollowsBothStores) {
			const std::uint64_t empty = areas.version();
			EXPECT_TRUE(areas.areasNear(frame.origin(), 50.0).empty());
			const fields::FieldId field = store.add(frame, square(0, 0, 10'000), 0).id;
			EXPECT_EQ(areas.areasNear(frame.origin(), 50.0).size(), 1U);
			const std::uint64_t one = areas.version();
			EXPECT_NE(one, empty);
			ASSERT_TRUE(floors.commitFoundation(frame, square(20'000, 0, 5000), "Wood").ok());
			EXPECT_NE(areas.version(), one);
			EXPECT_EQ(areas.areasNear(frame.origin(), 50.0).size(), 2U);
			EXPECT_EQ(areas.areasNear(frame.point(geometry::Vec2i64{900'000, 0}), 50.0).size(), 0U);
			ASSERT_EQ(store.rename(field, "By the creek"), "");
			EXPECT_EQ(areas.overlapRefusal(frame, square(0, 0, 5000)), "overlaps By the creek");
			ASSERT_EQ(store.remove(field), "");
			EXPECT_EQ(areas.overlapRefusal(frame, square(0, 0, 5000)), "");
		}

		INSTANTIATE_TEST_SUITE_P(
			OnTheGlobe,
			DrawnAreasTest,
			::testing::ValuesIn(world::test::kTestPlaces),
			[](const ::testing::TestParamInfo<world::test::TestPlace>& place) { return std::string(place.param.name); }
		);

	} // namespace
} // namespace construction
