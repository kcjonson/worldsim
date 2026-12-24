// The player's work table: what a cell comes to, and what each write does to the columns.

#include "WorkPriorities.h"

#include "ColonyMembership.h"
#include "World.h"
#include "components/Needs.h"
#include "systems/ShippedPriorityConfig.test.h"

#include <gtest/gtest.h>

#include <optional>
#include <vector>

namespace ecs {

	class WorkPrioritiesTest : public ::testing::Test {
	  protected:
		using Row = assets::EntryHandle<assets::WorkRow>;

		static constexpr Row kGathering{0};
		static constexpr Row kFellTrees{1};
		static constexpr Row kHauling{2};
		static constexpr Row kSupply{3};
		static constexpr Row kWorkbenches{4};
		static constexpr Row kStock{5};

		void SetUp() override {
			ASSERT_TRUE(loadShippedPriorityConfig());
			ann = colonist();
			bob = colonist();
		}

		EntityID colonist() {
			const EntityID entity = world.createEntity();
			joinColony(world, entity);
			return entity;
		}

		void set(EntityID column, Row row, WorkPrioritySetting setting) { setWorkPriority(world, rows, column, row, setting); }

		[[nodiscard]] WorkPrioritySetting read(EntityID column, Row row) const { return workPriorityOf(world, column, row).setting; }

		// The game's own shape: a group, what is in it, and what is in that.
		std::vector<assets::WorkRow> rows{
			{.id = "gathering", .branchEnd = 2},
			{.id = "fell_trees", .parent = kGathering, .depth = 1, .branchEnd = 2},
			{.id = "hauling", .branchEnd = 6},
			{.id = "supply", .parent = kHauling, .depth = 1, .branchEnd = 5},
			{.id = "supply_workbenches", .parent = kSupply, .depth = 2, .branchEnd = 5},
			{.id = "stock", .parent = kHauling, .depth = 1, .branchEnd = 6},
		};
		World	 world;
		EntityID ann = kInvalidEntity;
		EntityID bob = kInvalidEntity;
	};

	TEST_F(WorkPrioritiesTest, ARowReadsTheNearestRowAboveItThatIsSet) {
		EXPECT_EQ(read(ann, kWorkbenches), workPriorityOn()) << "nothing set: on, at the middle value";

		set(ann, kHauling, kWorkForbidden);
		set(ann, kSupply, workPriorityAt(2));
		EXPECT_EQ(read(ann, kWorkbenches), workPriorityAt(2));
		EXPECT_FALSE(workPriorityOf(world, ann, kWorkbenches).setHere);
		EXPECT_TRUE(workPriorityOf(world, ann, kSupply).setHere);
		EXPECT_EQ(read(ann, kStock), kWorkForbidden);
		EXPECT_EQ(read(ann, kFellTrees), workPriorityOn()) << "another branch";
		EXPECT_EQ(read(bob, kStock), workPriorityOn()) << "another colonist";
		EXPECT_TRUE(branchIsMixed(world, rows, ann, kHauling));
		EXPECT_FALSE(branchIsMixed(world, rows, ann, kSupply));

		clearWorkPriority(world, rows, ann, kSupply);
		EXPECT_EQ(read(ann, kWorkbenches), kWorkForbidden) << "Supply cleared reads Hauling, not the middle value";
		clearWorkPriority(world, rows, ann, kHauling);
		EXPECT_EQ(read(ann, kWorkbenches), workPriorityOn());
	}

	TEST_F(WorkPrioritiesTest, SettingARowForgetsWhatWasSetUnderIt) {
		set(ann, kWorkbenches, workPriorityAt(1));
		set(ann, kStock, workPriorityAt(9));
		set(ann, kFellTrees, workPriorityAt(8));
		set(ann, kHauling, workPriorityAt(4));

		EXPECT_EQ(read(ann, kWorkbenches), workPriorityAt(4));
		EXPECT_EQ(read(ann, kStock), workPriorityAt(4));
		EXPECT_FALSE(branchIsMixed(world, rows, ann, kHauling));
		EXPECT_EQ(read(ann, kFellTrees), workPriorityAt(8));
	}

	TEST_F(WorkPrioritiesTest, EveryonesColumnWritesEachColonistsAndANewcomerStartsFromIt) {
		set(ann, kSupply, workPriorityAt(1));
		EXPECT_EQ(sharedWorkPriority(world, rows, kHauling), std::nullopt) << "Ann and Bob differ under it";
		EXPECT_EQ(sharedWorkPriority(world, rows, kStock), workPriorityOn());

		set(kEveryone, kHauling, kWorkForbidden);
		EXPECT_EQ(read(ann, kWorkbenches), kWorkForbidden) << "over what she had";
		EXPECT_EQ(read(bob, kWorkbenches), kWorkForbidden);
		EXPECT_EQ(sharedWorkPriority(world, rows, kHauling), kWorkForbidden);

		set(ann, kFellTrees, workPriorityAt(1));
		set(bob, kFellTrees, workPriorityAt(1));
		EXPECT_EQ(sharedWorkPriority(world, rows, kFellTrees), workPriorityAt(1)) << "what the colonists have";
		const EntityID newcomer = colonist();
		EXPECT_EQ(read(newcomer, kStock), kWorkForbidden);
		EXPECT_EQ(read(newcomer, kFellTrees), workPriorityOn()) << "only theirs were set there";
	}

	TEST_F(WorkPrioritiesTest, ANewcomerStartsFromWhatEveryoneWasSetToWhoeverIsLeft) {
		set(kEveryone, kStock, workPriorityAt(3));
		set(ann, kSupply, kWorkForbidden);
		set(ann, kStock, workPriorityAt(8));
		world.destroyEntity(bob);
		EXPECT_EQ(sharedWorkPriority(world, rows, kSupply), kWorkForbidden) << "hers is all there is";
		const auto startsAsSet = [&] {
			const EntityID newcomer = colonist();
			EXPECT_EQ(read(newcomer, kWorkbenches), workPriorityOn());
			EXPECT_EQ(read(newcomer, kStock), workPriorityAt(3));
			world.destroyEntity(newcomer);
		};
		startsAsSet();
		world.destroyEntity(ann);
		EXPECT_EQ(sharedWorkPriority(world, rows, kSupply), workPriorityOn()) << "with nobody left, Everyone's own";
		startsAsSet();
	}

	TEST_F(WorkPrioritiesTest, ACopyReplacesTheWholeColumn) {
		set(ann, kFellTrees, workPriorityAt(1));
		set(bob, kStock, kWorkForbidden);

		copyWorkPriorities(world, ann, bob);
		EXPECT_EQ(read(bob, kFellTrees), workPriorityAt(1));
		EXPECT_EQ(read(bob, kStock), workPriorityOn());

		set(bob, kHauling, kWorkForbidden);
		copyWorkPriorities(world, bob, kEveryone);
		EXPECT_EQ(read(ann, kStock), kWorkForbidden);
		EXPECT_EQ(read(kEveryone, kFellTrees), workPriorityAt(1));
	}

	TEST_F(WorkPrioritiesTest, ForgettingTheTableLeavesNoColumn) {
		set(kEveryone, kStock, kWorkForbidden);
		set(ann, kFellTrees, workPriorityAt(1));
		const uint64_t before = workPrioritiesRevision(world);
		forgetWorkPriorities(world);
		EXPECT_GT(workPrioritiesRevision(world), before);
		EXPECT_FALSE(world.hasComponent<WorkPriorities>(ann));
		EXPECT_FALSE(world.hasComponent<WorkPriorities>(bob));
		EXPECT_EQ(read(colonist(), kStock), workPriorityOn()) << "Everyone's too";
	}

	TEST_F(WorkPrioritiesTest, TheRevisionMovesOnEveryWriteAndWithTheColonists) {
		uint64_t   last = workPrioritiesRevision(world);
		const auto moved = [&] {
			const uint64_t before = last;
			last = workPrioritiesRevision(world);
			return last > before;
		};
		EXPECT_FALSE(moved());
		set(ann, kHauling, workPriorityAt(3));
		EXPECT_TRUE(moved());
		clearWorkPriority(world, rows, ann, kHauling);
		EXPECT_TRUE(moved());
		copyWorkPriorities(world, ann, bob);
		EXPECT_TRUE(moved());
		const EntityID newcomer = colonist();
		EXPECT_TRUE(moved());
		world.destroyEntity(newcomer);
		EXPECT_TRUE(moved());
	}

	TEST_F(WorkPrioritiesTest, TheNumbersShownAreACoarseViewOfTheValue) {
		for (int level = 1; level <= assets::kLowestWorkLevel; ++level) {
			EXPECT_EQ(workLevelOf(workPriorityAt(level)), level);
		}
		EXPECT_EQ(workLevelOf(workPriorityOn()), 5);
		EXPECT_EQ(workLevelOf(kWorkForbidden), std::nullopt);
		EXPECT_EQ(workLevelOf({.value = 730}), 3);
		set(ann, kStock, {.value = 5000});
		EXPECT_EQ(read(ann, kStock), WorkPrioritySetting{.value = assets::kTopWorkValue});
		EXPECT_EQ(workLevelOf(read(ann, kStock)), 1);
		set(ann, kStock, {.value = -200});
		EXPECT_EQ(read(ann, kStock), WorkPrioritySetting{});
		set(ann, kStock, {.value = 700, .forbidden = true});
		EXPECT_EQ(read(ann, kStock), kWorkForbidden);
	}

	// A need's level moves 8 points a step, never under its urgent one, and stays short of full for a need sought nearly
	// full already, which would otherwise be gone for again as soon as it drains at all.
	TEST_F(WorkPrioritiesTest, ANumberMovesTheLevelANeedIsSoughtAtBetweenUrgentAndShortOfFull) {
		const auto levelAt = [](float seek, float urgent, WorkPrioritySetting setting) {
			return seekLevelOf(Need{.value = 0.0F, .decayRate = 0.0F, .seekThreshold = seek, .urgentThreshold = urgent, .criticalThreshold = 10.0F, .moodCost = 0.0F}, setting);
		};
		EXPECT_EQ(levelAt(30.0F, 20.0F, workPriorityAt(1)), 62.0F);
		EXPECT_EQ(levelAt(30.0F, 20.0F, workPriorityOn()), 30.0F);
		EXPECT_EQ(levelAt(30.0F, 20.0F, workPriorityAt(9)), 20.0F);
		EXPECT_EQ(levelAt(30.0F, 20.0F, kWorkForbidden), 0.0F);
		EXPECT_EQ(levelAt(70.0F, 20.0F, workPriorityAt(1)), 85.0F);
		EXPECT_EQ(levelAt(70.0F, 20.0F, workPriorityAt(4)), 78.0F);
		EXPECT_EQ(levelAt(90.0F, 20.0F, workPriorityOn()), 90.0F);
	}

} // namespace ecs
