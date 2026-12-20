// The single order from the selection panel (colony-orders.md, Single order: the selection panel): one button, Chop on an
// unmarked tree and Cancel chop on one the player marked, never both, and none on a thing a region marked.

#include "MarkOrder.h"

#include <ecs/GoalTaskRegistry.h>
#include <ecs/LandingPoints.test.h>

#include <gtest/gtest.h>

namespace world_sim {

	namespace {
		const assets::MarkEntry kChop{.id = "chop", .label = "Chop", .icon = "axe", .colour = "mark-chop"};
		constexpr assets::EntryHandle<assets::MarkEntry> kChopHandle{.index = 0};
		constexpr uint32_t								 kTreeDef = 7;

		class MarkOrderTest : public ::testing::Test {
		  protected:
			void TearDown() override { ecs::GoalTaskRegistry::Get().clear(); }
		};
	} // namespace

	TEST_F(MarkOrderTest, TheButtonReadsTheKindThenCancelsItAndARegionsMarkHasNone) {
		EXPECT_FALSE(markButton(nullptr, nullptr).has_value()) << "a thing no mark takes";

		const std::optional<MarkButton> unmarked = markButton(&kChop, nullptr);
		ASSERT_TRUE(unmarked.has_value());
		EXPECT_EQ(unmarked->label, "Chop");
		EXPECT_FALSE(unmarked->cancels);

		ecs::Mark mark{.kind = kChopHandle};
		const std::optional<MarkButton> marked = markButton(&kChop, &mark);
		ASSERT_TRUE(marked.has_value());
		EXPECT_EQ(marked->label, "Cancel chop");
		EXPECT_TRUE(marked->cancels);
	}

	TEST_F(MarkOrderTest, PressingMarksThenTakesThePlayersMarkOff) {
		ecs::MarkRegistry		marks;
		const world::WorldPoint tree = ecs::test::pointFromLanding({3.0F, 4.0F});
		const ToggleMarkArgs	press{.kind = kChopHandle, .defNameId = kTreeDef, .point = tree, .now = 12.0};

		EXPECT_TRUE(toggleMark(marks, press));
		const ecs::Mark* placed = marks.find(ecs::placeKey(tree, kTreeDef));
		ASSERT_NE(placed, nullptr);
		EXPECT_EQ(placed->owner, ecs::MarkOwner::Player);
		EXPECT_DOUBLE_EQ(placed->placedAt, 12.0);
		EXPECT_EQ(markButton(&kChop, placed)->label, "Cancel chop");

		EXPECT_FALSE(toggleMark(marks, press));
		EXPECT_TRUE(marks.empty());
		EXPECT_EQ(markButton(&kChop, marks.find(ecs::placeKey(tree, kTreeDef)))->label, "Chop");
	}

} // namespace world_sim
