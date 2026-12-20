// The order tools (colony-orders.md, Bulk order: the order tools): a drag marks what its kind takes, Ctrl unmarks,
// Cancel takes the player's marks of any kind off, no tool touches a region's mark, the count reads the plan, Hunt finds
// the wild animals in sight, and Esc or a right-click leaves the tool.

#include "OrderTool.h"

#include "MarkOrder.h"

#include "scenes/game/world/WorldPointer.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <ecs/EntityPosition.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/SpawnedThings.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <world/coordinates/WorldGrid.h>

#include <gtest/gtest.h>

#include <unordered_map>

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
		constexpr ecs::EntityID							 kSite = 5;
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
			const world::WorldPoint point = ecs::test::pointFromLanding({east, 0.0F});
			return {.target = ecs::placeKey(point, defNameId), .defNameId = defNameId, .point = point, .kind = kind, .noun = &noun, .mark = mark};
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

			const ecs::Mark playerChop{.kind = kChop, .byPlayer = true};
			const ecs::Mark playerMine{.kind = kMine, .byPlayer = true};
			// A region holds it, and the player marked it too: still the region's, which no tool touches.
			const ecs::Mark regionChop{.kind = kChop, .byPlayer = true, .regions = {kSite}};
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
		EXPECT_EQ(oak->owner(), ecs::MarkOwner::Player);
		EXPECT_TRUE(oak->byPlayer);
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

		const OrderPlan tied{.change = OrderChange::Unmark, .things = {thing(kRockDef, 1.0F, kMine, kRocks), thing(kBushDef, 2.0F, kHarvest, kBushes)}};
		EXPECT_EQ(orderCountLabel(kCancelTool, tied, entries), "Cancel 1 rock, 1 bush") << "a tie keeps the order the nouns were met";

		const assets::Noun none;
		const OrderPlan	   unnamed{
			   .change = OrderChange::Mark, .things = {thing(kOakDef, 1.0F, kChop, none), thing(kPineDef, 2.0F, kChop, none), trees[0]}
		   };
		EXPECT_EQ(orderCountLabel(kChopTool, unnamed, entries), "Chop 2 things, 1 tree") << "a thing with no noun counts as a thing";
	}

	TEST_F(OrderToolTest, TheToolTakesTheGestureOnTheWorldAndEscOrARightClickLeavesIt) {
		const float				clickDistance = 4.0F;
		const world::WorldPoint pressedAt = ecs::test::pointFromLanding({10.0F, 20.0F});
		OrderTool				tool;
		EXPECT_FALSE(tool.active());
		tool.pick(kChopTool);
		ASSERT_TRUE(tool.active());
		EXPECT_EQ(tool.current(), kChopTool);

		tool.press({100.0F, 100.0F}, pressedAt);
		EXPECT_FALSE(tool.dragAnchor({103.0F, 100.0F}, clickDistance).has_value()) << "within the click distance";
		EXPECT_EQ(tool.dragAnchor({140.0F, 160.0F}, clickDistance), pressedAt) << "the drag holds where on the world it was pressed";
		const std::optional<OrderRelease> drag = tool.release({140.0F, 160.0F}, clickDistance);
		ASSERT_TRUE(drag.has_value());
		EXPECT_EQ(drag->end, GestureEnd::Drag);
		EXPECT_EQ(drag->press, pressedAt);
		EXPECT_TRUE(tool.active()) << "the tool stays on after a drag";
		EXPECT_FALSE(tool.takeReleaseOfCancelledPress());

		tool.press({100.0F, 100.0F}, pressedAt);
		EXPECT_EQ(tool.release({102.0F, 101.0F}, clickDistance)->end, GestureEnd::Click);

		// Esc mid-drag drops the drag alone, and its release selects nothing; the next Esc leaves the tool.
		tool.press({100.0F, 100.0F}, pressedAt);
		tool.escape();
		EXPECT_TRUE(tool.active());
		EXPECT_FALSE(tool.pressPending());
		EXPECT_FALSE(tool.dragAnchor({140.0F, 160.0F}, clickDistance).has_value());
		EXPECT_TRUE(tool.takeReleaseOfCancelledPress());
		EXPECT_FALSE(tool.takeReleaseOfCancelledPress()) << "once";
		tool.escape();
		EXPECT_FALSE(tool.active());
		EXPECT_FALSE(tool.takeReleaseOfCancelledPress()) << "no press was held";

		// A right release is a right-click while the tool is on, which leaves it, and the left press held then
		// selects nothing on its release.
		EXPECT_EQ(
			toolPointerAction(PointerInput::Release, sitka::MouseButton::Right, PointerTarget::World, true, ToolPointer::Gesture, true),
			PointerAction::RightClick
		);
		EXPECT_EQ(
			toolPointerAction(PointerInput::Press, sitka::MouseButton::Left, PointerTarget::World, true, ToolPointer::Gesture, false),
			PointerAction::DeliverPress
		);
		tool.pick(kChopTool);
		tool.press({100.0F, 100.0F}, pressedAt);
		tool.leave();
		EXPECT_FALSE(tool.active());
		EXPECT_FALSE(tool.pressPending());
		EXPECT_TRUE(tool.takeReleaseOfCancelledPress());

		// A cancelled press whose release lands elsewhere (on the interface) is forgotten once the button is up.
		tool.pick(kChopTool);
		tool.press({100.0F, 100.0F}, pressedAt);
		tool.escape();
		tool.leftButtonUp();
		EXPECT_FALSE(tool.takeReleaseOfCancelledPress());
	}

	namespace {
		constexpr const char* kOak = "Order_Tool_Test_Oak";
		constexpr const char* kBerry = "Order_Tool_Test_Berry";
		constexpr const char* kStone = "Order_Tool_Test_Stone";

		// Registered defs and a real placement index: a tree a chop takes, a bush a harvest takes, and a stone that
		// is no harvestable at all.
		class OrderToolWorldTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				define(kOak, "chop", {.one = "tree", .other = "trees"});
				define(kBerry, "harvest", {.one = "bush", .other = "bushes"});
				assets::AssetDefinition stone;
				stone.defName = kStone;
				stone.label = "Order Tool Test Stone";
				assets::AssetRegistry::Get().registerTestDefinition(std::move(stone));

				place(kOak, oakAt);
				place(kOak, edgeOakAt);
				place(kOak, outsideOakAt);
				place(kBerry, berryAt);
				place(kStone, stoneAt);
				for (auto& [coord, index] : indexes) {
					assets::AsyncChunkPlacementResult result{.grid = world::WorldGrid::active()};
					result.coord = coord;
					result.spatialIndex = std::move(index);
					executor.storeChunkResult(std::move(result));
				}
			}

			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			static void define(const char* defName, const char* orderKind, assets::Noun noun) {
				assets::AssetDefinition def;
				def.defName = defName;
				def.label = defName;
				def.noun = std::move(noun);
				def.capabilities.harvestable = assets::HarvestableCapability{.orderKind = orderKind};
				assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
			}

			void place(const char* defName, world::WorldPoint point) {
				assets::PlacedEntity placed;
				placed.defName = defName;
				placed.offset = assets::ChunkOffset::of(point);
				indexes[point.chunk()].insert(placed);
			}

			[[nodiscard]] OrderWorld from(
				std::function<bool(world::WorldPoint point)> seen = {}, std::function<bool(world::WorldPoint point)> inSight = {}
			) {
				return {
					.placement = executor,
					.spawned = spawned(),
					.world = world,
					.entries = entries(),
					.registry = assets::AssetRegistry::Get(),
					.marks = marks,
					.seen = std::move(seen),
					.inSight = std::move(inSight),
				};
			}

			[[nodiscard]] std::vector<OrderThing> inBox(std::function<bool(world::WorldPoint point)> seen = {}) {
				return orderThingsIn(from(std::move(seen)), {.low = low, .size = glm::dvec2(4.0, 4.0)});
			}

			[[nodiscard]] static const assets::EntryLibrary& entries() { return ecs::testing::shippedEntries(); }

			[[nodiscard]] const ecs::SpawnedHarvestables& spawned() const {
				spawnedHarvestables.refresh(world, assets::AssetRegistry::Get());
				return spawnedHarvestables;
			}

			const world::WorldPoint low = ecs::test::pointFromLanding({0.0F, 0.0F});
			const world::WorldPoint oakAt = ecs::test::pointFromLanding({1.0F, 1.0F});
			const world::WorldPoint edgeOakAt = ecs::test::pointFromLanding({4.0F, 4.0F});
			const world::WorldPoint outsideOakAt = ecs::test::pointFromLanding({4.5F, 1.0F});
			const world::WorldPoint berryAt = ecs::test::pointFromLanding({2.0F, 3.0F});
			const world::WorldPoint stoneAt = ecs::test::pointFromLanding({3.0F, 2.0F});
			std::unordered_map<world::ChunkCoordinate, assets::SpatialIndex> indexes;
			assets::PlacementExecutor							   executor{assets::AssetRegistry::Get()};
			ecs::World											   world;
			mutable ecs::SpawnedHarvestables					   spawnedHarvestables;
			ecs::MarkRegistry									   marks;
		};
	} // namespace

	TEST_F(OrderToolWorldTest, TheBoxTakesWhatAKindTakesEdgesIncludedWhereThePlayerHasSeen) {
		const std::vector<OrderThing> things = inBox();
		std::vector<world::WorldPoint> points;
		for (const OrderThing& each : things) {
			points.push_back(each.point);
		}
		EXPECT_EQ(things.size(), 3U) << "the two oaks and the bush; the stone takes no mark and the far oak is outside";
		EXPECT_NE(std::ranges::find(points, edgeOakAt), points.end()) << "an anchor on the box's edge is in it";
		EXPECT_EQ(std::ranges::find(points, stoneAt), points.end());
		EXPECT_EQ(std::ranges::find(points, outsideOakAt), points.end());

		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		for (const OrderThing& each : things) {
			const std::string& defName = registry.getDefName(each.defNameId);
			EXPECT_EQ(each.kind, markKindOf(entries(), registry, defName)) << defName;
			ASSERT_NE(each.noun, nullptr);
			EXPECT_EQ(each.noun->one, defName == kOak ? "tree" : "bush");
			EXPECT_EQ(each.mark, nullptr);
		}

		const std::vector<OrderThing> seen = inBox([this](world::WorldPoint point) { return point != berryAt; });
		EXPECT_EQ(seen.size(), 2U) << "the bush the player has not seen is left out";

		marks.mark(entries().findMark("chop"), registry.getDefNameId(kOak), oakAt, 0.0);
		const std::vector<OrderThing> again = inBox();
		const auto					  oak = std::ranges::find_if(again, [&](const OrderThing& each) { return each.point == oakAt; });
		ASSERT_NE(oak, again.end());
		ASSERT_NE(oak->mark, nullptr) << "the mark on a thing comes with it";
		EXPECT_EQ(oak->mark->kind, entries().findMark("chop"));
		EXPECT_EQ(planDrag({.kind = entries().findMark("chop")}, false, again).things.size(), 1U) << "the edge oak alone is left to mark";
	}

	TEST_F(OrderToolWorldTest, TheBoxBetweenTwoCornersIsTheSameWhicheverCornerComesFirst) {
		const world::WorldPoint high = ecs::test::pointFromLanding({4.0F, 4.0F});
		const auto				count = [&](world::WorldPoint corner, world::WorldPoint opposite) {
			 return orderThingsIn(from(), OrderBox::between(corner, opposite)).size();
		};
		const world::WorldPoint northWest = ecs::test::pointFromLanding({0.0F, 4.0F});
		const world::WorldPoint southEast = ecs::test::pointFromLanding({4.0F, 0.0F});
		EXPECT_EQ(count(low, high), 3U);
		EXPECT_EQ(count(high, low), 3U) << "dragged from the north-east corner back to the south-west";
		EXPECT_EQ(count(northWest, southEast), 3U);
		EXPECT_EQ(count(southEast, northWest), 3U);
	}

	// A harvestable spawned at runtime is in the box as a placed one is; a loose pile of the same def and a spawned thing
	// no kind takes are not.
	TEST_F(OrderToolWorldTest, TheBoxTakesASpawnedHarvestableAndNoPile) {
		const auto spawn = [&](const char* defName, world::WorldPoint point) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, point);
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{.defName = defName});
			return entity;
		};
		const world::WorldPoint spawnedAt = ecs::test::pointFromLanding({2.0F, 1.0F});
		spawn(kOak, spawnedAt);
		spawn(kStone, ecs::test::pointFromLanding({2.5F, 1.0F}));
		world.addComponent<ecs::ResourceStack>(spawn(kOak, ecs::test::pointFromLanding({3.0F, 3.0F})), ecs::ResourceStack{1});
		spawn(kOak, ecs::test::pointFromLanding({4.5F, 2.0F}));

		const std::vector<OrderThing> things = inBox();
		EXPECT_EQ(things.size(), 4U) << "the three placed things a kind takes and the spawned oak inside the box";
		const auto spawned = std::ranges::find_if(things, [&](const OrderThing& each) { return each.point == spawnedAt; });
		ASSERT_NE(spawned, things.end());
		EXPECT_EQ(spawned->kind, entries().findMark("chop"));
		EXPECT_EQ(inBox([&](world::WorldPoint point) { return point != spawnedAt; }).size(), 3U) << "unseen, it is left out";
	}

	TEST_F(OrderToolWorldTest, AThingNoKindTakesIsNoOrderThing) {
		assets::PlacedEntity stone;
		stone.defName = kStone;
		stone.offset = assets::ChunkOffset::of(stoneAt);
		EXPECT_FALSE(orderThing(from(), stoneAt, stone).has_value());
		assets::PlacedEntity unknown;
		unknown.defName = "No_Such_Thing";
		EXPECT_FALSE(orderThing(from(), stoneAt, unknown).has_value());
	}

	// Hunt takes a wild animal of a huntable kind standing in the box while a colonist sees it, counted by its noun, and
	// marks it by its entity; one out of sight, one outside the box, and a huntable mover that is no wild animal are not
	// found. A click finds it as a drag does.
	TEST_F(OrderToolWorldTest, TheBoxTakesAWildAnimalInSightAndHuntMarksItByItsEntity) {
		constexpr const char* kDeer = "Order_Tool_Test_Deer";
		assets::AssetDefinition deerDef;
		deerDef.defName = kDeer;
		deerDef.label = kDeer;
		deerDef.noun = {.one = "deer", .other = "deer"};
		deerDef.capabilities.huntable = assets::HuntableCapability{.yieldDefName = "Carcass"};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(deerDef));
		const auto creature = [&](world::WorldPoint point, bool wild) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, point);
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{.defName = kDeer});
			if (wild) {
				world.addComponent<ecs::WildAnimal>(entity, ecs::WildAnimal{});
			}
			return entity;
		};
		const world::WorldPoint deerAt = ecs::test::pointFromLanding({2.0F, 2.0F});
		const world::WorldPoint hiddenAt = ecs::test::pointFromLanding({3.0F, 1.0F});
		const ecs::EntityID		deer = creature(deerAt, true);
		creature(hiddenAt, true);
		creature(ecs::test::pointFromLanding({5.0F, 5.0F}), true);
		creature(ecs::test::pointFromLanding({1.0F, 3.0F}), false);

		const auto	   sees = [&](world::WorldPoint point) { return point != hiddenAt; };
		const OrderBox box{.low = low, .size = glm::dvec2(4.0, 4.0)};
		const std::vector<OrderThing> creatures = creatureOrderThings(from({}, sees), box);
		ASSERT_EQ(creatures.size(), 1U);
		EXPECT_EQ(creatures[0].target, ecs::MarkTarget(ecs::MoverKey{deer}));
		EXPECT_EQ(creatures[0].kind, entries().findMark("hunt"));
		EXPECT_EQ(creatures[0].point, deerAt);
		EXPECT_EQ(creatureOrderThings(from(), box).size(), 2U) << "with player visibility off, the hidden deer is found too";
		EXPECT_EQ(placedOrderThings(from({}, sees), box).size(), 3U) << "the placed things alone";

		const OrderToolPick hunt{.kind = entries().findMark("hunt")};
		const OrderPlan		marking = planDrag(hunt, false, orderThingsIn(from({}, sees), box));
		ASSERT_EQ(marking.things.size(), 1U) << "the oaks and the bush take no hunt";
		EXPECT_EQ(orderCountLabel(hunt, marking, entries()), "Hunt 1 deer");
		applyOrder(marks, marking, 4.0);
		const ecs::Mark* mark = marks.find(ecs::MoverKey{deer});
		ASSERT_NE(mark, nullptr);
		EXPECT_EQ(mark->kind, hunt.kind);
		EXPECT_EQ(mark->position, deerAt);

		const std::optional<OrderThing> clicked = orderCreature(from({}, sees), deer);
		ASSERT_TRUE(clicked.has_value());
		EXPECT_EQ(clicked->mark, mark) << "the mark on it comes with it";
		const OrderPlan unmarking = planClick(hunt, false, std::span(&*clicked, 1));
		EXPECT_EQ(unmarking.change, OrderChange::Unmark);
		EXPECT_EQ(orderCountLabel(hunt, unmarking, entries()), "Unmark 1 deer");
		EXPECT_EQ(applyOrder(marks, unmarking, 5.0), 1U);
		EXPECT_TRUE(marks.empty());
	}

} // namespace world_sim
