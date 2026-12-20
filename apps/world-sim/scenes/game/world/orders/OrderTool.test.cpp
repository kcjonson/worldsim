// The order tools (colony-orders.md, Bulk order: the order tools): a drag marks what its kind takes, Ctrl unmarks,
// Cancel takes the player's marks of any kind off, no tool touches a region's mark, the count reads the plan, and Esc or
// a right-click leaves the tool.

#include "OrderTool.h"

#include "scenes/game/world/WorldPointer.h"

#include <ecs/GoalTaskRegistry.h>
#include <ecs/LandingPoints.test.h>

#include <gtest/gtest.h>

namespace world_sim {

	namespace {
		constexpr assets::EntryHandle<assets::MarkEntry> kChop{.index = 0};
		constexpr assets::EntryHandle<assets::MarkEntry> kHarvest{.index = 1};
		constexpr assets::EntryHandle<assets::MarkEntry> kMine{.index = 2};
		constexpr OrderToolPick							 kChopTool{.kind = kChop};
		constexpr OrderToolPick							 kCancelTool{};
		constexpr uint32_t								 kOakDef = 7;
		constexpr uint32_t								 kPineDef = 8;
		constexpr uint32_t								 kBushDef = 9;
		constexpr uint32_t								 kRockDef = 10;
		const assets::Noun								 kTrees{.one = "tree", .other = "trees"};
		const assets::Noun								 kBushes{.one = "bush", .other = "bushes"};
		const assets::Noun								 kRocks{.one = "rock", .other = "rocks"};

		[[nodiscard]] assets::EntryLibrary orderKinds() {
			assets::EntryLibrary entries;
			entries.marks = {
				{.id = "chop", .label = "Chop", .icon = "axe", .colour = "mark-chop"},
				{.id = "harvest", .label = "Harvest", .icon = "hand", .colour = "mark-harvest"},
				{.id = "mine", .label = "Mine", .icon = "pick", .colour = "mark-mine"},
			};
			return entries;
		}

		[[nodiscard]] OrderThing thing(
			uint32_t defNameId, float east, assets::EntryHandle<assets::MarkEntry> kind, const assets::Noun& noun, const ecs::Mark* mark = nullptr
		) {
			return {.defNameId = defNameId, .point = ecs::test::pointFromLanding({east, 0.0F}), .kind = kind, .noun = &noun, .mark = mark};
		}

		[[nodiscard]] std::vector<uint32_t> defsOf(const OrderPlan& plan) {
			std::vector<uint32_t> defs;
			for (const OrderThing& each : plan.things) {
				defs.push_back(each.defNameId);
			}
			return defs;
		}

		class OrderToolTest : public ::testing::Test {
		  protected:
			void TearDown() override { ecs::GoalTaskRegistry::Get().clear(); }

			const ecs::Mark playerChop{.kind = kChop, .owner = ecs::MarkOwner::Player};
			const ecs::Mark playerMine{.kind = kMine, .owner = ecs::MarkOwner::Player};
			const ecs::Mark regionChop{.kind = kChop, .owner = ecs::MarkOwner::Region};
		};
	} // namespace

	TEST_F(OrderToolTest, ADragMarksWhatItsKindTakesAndNothingElse) {
		const std::vector<OrderThing> inside{
			thing(kOakDef, 1.0F, kChop, kTrees),
			thing(kBushDef, 2.0F, kHarvest, kBushes),
			thing(kRockDef, 3.0F, kMine, kRocks),
			thing(kPineDef, 4.0F, kChop, kTrees),
			thing(kOakDef, 5.0F, kChop, kTrees, &playerChop),
		};
		const OrderPlan plan = planDrag(kChopTool, false, inside);
		EXPECT_EQ(plan.change, OrderChange::Mark);
		EXPECT_EQ(defsOf(plan), (std::vector<uint32_t>{kOakDef, kPineDef})) << "the bush and the rock take no chop; the marked oak stays as it is";

		ecs::MarkRegistry marks;
		applyOrder(marks, plan, 3.0);
		ASSERT_EQ(marks.size(), 2U);
		const ecs::Mark* oak = marks.find(ecs::placeKey(inside[0].point, kOakDef));
		ASSERT_NE(oak, nullptr);
		EXPECT_EQ(oak->kind, kChop);
		EXPECT_EQ(oak->owner, ecs::MarkOwner::Player);
		EXPECT_DOUBLE_EQ(oak->placedAt, 3.0);
	}

	TEST_F(OrderToolTest, ACtrlDragUnmarksItsOwnKindOnly) {
		ecs::MarkRegistry		 marks;
		std::vector<OrderThing> inside{thing(kOakDef, 1.0F, kChop, kTrees), thing(kPineDef, 2.0F, kChop, kTrees), thing(kRockDef, 3.0F, kMine, kRocks)};
		for (const OrderThing& each : inside) {
			marks.mark(each.kind, each.defNameId, each.point, 0.0);
		}
		inside[0].mark = &playerChop;
		inside[1].mark = &playerChop;
		inside[2].mark = &playerMine;

		const OrderPlan plan = planDrag(kChopTool, true, inside);
		EXPECT_EQ(plan.change, OrderChange::Unmark);
		EXPECT_EQ(defsOf(plan), (std::vector<uint32_t>{kOakDef, kPineDef}));

		applyOrder(marks, plan, 1.0);
		EXPECT_EQ(marks.size(), 1U);
		EXPECT_TRUE(marks.marked(ecs::placeKey(inside[2].point, kRockDef))) << "the rock's mine mark is not the chop tool's";
	}

	TEST_F(OrderToolTest, CancelTakesThePlayersMarksOfEveryKindAndNoToolTouchesARegions) {
		const std::vector<OrderThing> inside{
			thing(kOakDef, 1.0F, kChop, kTrees, &playerChop),
			thing(kRockDef, 2.0F, kMine, kRocks, &playerMine),
			thing(kPineDef, 3.0F, kChop, kTrees, &regionChop),
			thing(kBushDef, 4.0F, kHarvest, kBushes),
		};
		const OrderPlan cancel = planDrag(kCancelTool, false, inside);
		EXPECT_EQ(cancel.change, OrderChange::Unmark);
		EXPECT_EQ(defsOf(cancel), (std::vector<uint32_t>{kOakDef, kRockDef})) << "the region's chop and the unmarked bush stay";

		EXPECT_EQ(defsOf(planDrag(kChopTool, true, inside)), (std::vector<uint32_t>{kOakDef})) << "Ctrl leaves the region's chop";
		EXPECT_TRUE(planDrag(kChopTool, false, std::span(inside).subspan(2, 1)).things.empty()) << "a region's mark is not marked over";
		EXPECT_TRUE(planClick(kChopTool, false, std::span(inside).subspan(2, 1)).things.empty()) << "nor clicked off";
		EXPECT_TRUE(planClick(kCancelTool, false, std::span(inside).subspan(2, 1)).things.empty());
	}

	TEST_F(OrderToolTest, AClickTogglesTheFrontmostItsKindTakesAndCtrlOnlyUnmarks) {
		const std::vector<OrderThing> under{thing(kBushDef, 1.0F, kHarvest, kBushes), thing(kOakDef, 1.0F, kChop, kTrees)};
		const OrderPlan				  click = planClick(kChopTool, false, under);
		EXPECT_EQ(click.change, OrderChange::Mark);
		EXPECT_EQ(defsOf(click), (std::vector<uint32_t>{kOakDef})) << "the bush in front takes no chop";
		EXPECT_TRUE(planClick(kChopTool, true, under).things.empty()) << "Ctrl never marks";

		const std::vector<OrderThing> marked{thing(kOakDef, 1.0F, kChop, kTrees, &playerChop)};
		for (const bool ctrl : {false, true}) {
			const OrderPlan again = planClick(kChopTool, ctrl, marked);
			EXPECT_EQ(again.change, OrderChange::Unmark);
			EXPECT_EQ(defsOf(again), (std::vector<uint32_t>{kOakDef}));
		}
		EXPECT_EQ(defsOf(planClick(kCancelTool, false, marked)), (std::vector<uint32_t>{kOakDef}));
		EXPECT_TRUE(planClick(kCancelTool, false, under).things.empty()) << "Cancel on nothing marked";
	}

	TEST_F(OrderToolTest, TheCountReadsTheChangeAndEachNoun) {
		const assets::EntryLibrary entries = orderKinds();
		std::vector<OrderThing>	   trees;
		for (int index = 0; index < 5; ++index) {
			trees.push_back(thing(kOakDef + static_cast<uint32_t>(index % 2), static_cast<float>(index), kChop, kTrees));
		}
		EXPECT_EQ(orderCountLabel(kChopTool, {.change = OrderChange::Mark, .things = trees}, entries), "Chop 5 trees");
		EXPECT_EQ(orderCountLabel(kChopTool, {.change = OrderChange::Unmark, .things = {trees[0]}}, entries), "Unmark 1 tree");
		EXPECT_EQ(orderCountLabel(kChopTool, {.change = OrderChange::Mark}, entries), "") << "nothing to change reads nothing";

		const OrderPlan mixed{
			.change = OrderChange::Unmark,
			.things = {thing(kRockDef, 1.0F, kMine, kRocks), trees[0], thing(kRockDef, 2.0F, kMine, kRocks), trees[1], trees[2]},
		};
		EXPECT_EQ(orderCountLabel(kCancelTool, mixed, entries), "Cancel 3 trees, 2 rocks");
	}

	TEST_F(OrderToolTest, TheToolTakesTheGestureAndEscOrARightClickLeavesIt) {
		const float clickDistance = 4.0F;
		OrderTool	tool;
		EXPECT_FALSE(tool.active());
		tool.pick(kChopTool);
		ASSERT_TRUE(tool.active());
		EXPECT_EQ(tool.current(), kChopTool);

		tool.press({100.0F, 100.0F});
		EXPECT_FALSE(tool.dragRectangle({103.0F, 100.0F}, clickDistance).has_value()) << "within the click distance";
		const auto rectangle = tool.dragRectangle({140.0F, 160.0F}, clickDistance);
		ASSERT_TRUE(rectangle.has_value());
		EXPECT_EQ(rectangle->first, glm::vec2(100.0F, 100.0F));
		const std::optional<GestureRelease> drag = tool.release({140.0F, 160.0F}, clickDistance);
		ASSERT_TRUE(drag.has_value());
		EXPECT_EQ(drag->end, GestureEnd::Drag);
		EXPECT_TRUE(tool.active()) << "the tool stays on after a drag";

		tool.press({100.0F, 100.0F});
		EXPECT_EQ(tool.release({102.0F, 101.0F}, clickDistance)->end, GestureEnd::Click);

		// A right release is a right-click while the tool is on, which leaves it; so does Esc. Either drops the press.
		EXPECT_EQ(
			toolPointerAction(PointerInput::Release, sitka::MouseButton::Right, PointerTarget::World, true, ToolPointer::Gesture, true),
			PointerAction::RightClick
		);
		EXPECT_EQ(
			toolPointerAction(PointerInput::Press, sitka::MouseButton::Left, PointerTarget::World, true, ToolPointer::Gesture, false),
			PointerAction::DeliverPress
		);
		tool.press({100.0F, 100.0F});
		tool.leave();
		EXPECT_FALSE(tool.active());
		EXPECT_FALSE(tool.pressPending());
		EXPECT_FALSE(tool.dragRectangle({140.0F, 160.0F}, clickDistance).has_value());
	}

} // namespace world_sim
