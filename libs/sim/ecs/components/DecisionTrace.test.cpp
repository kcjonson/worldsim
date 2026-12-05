// The trace's text is composed from each option's fixed reason and ids when drawn; these pin how it reads.

#include "DecisionTrace.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "Appearance.h"
#include "Colonist.h"
#include "WorkQueue.h"
#include "assets/AssetRegistry.h"
#include "assets/RecipeDef.test.h"
#include "assets/RecipeRegistry.h"

#include <gtest/gtest.h>

namespace ecs::test {

	class DecisionTraceTextTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition wood;
			wood.defName = "Wood";
			wood.label = "Wood log";
			registry.registerTestDefinition(std::move(wood));
			assets::AssetDefinition tree;
			tree.defName = "Flora_TreeOak";
			tree.label = "Oak Tree";
			registry.registerTestDefinition(std::move(tree));
			assets::AssetDefinition unlabelled;
			unlabelled.defName = "Flora_Bare";
			registry.registerTestDefinition(std::move(unlabelled));
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_Axe";
			recipe.label = "Stone Axe";
			recipe.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			woodId = registry.getDefNameId("Wood");
			treeId = registry.getDefNameId("Flora_TreeOak");
		}

		void TearDown() override {
			GoalTaskRegistry::Get().clear();
			assets::RecipeRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		/// The shipped craft's option, `reason` its text, for the craft goal of a station whose current job is the Stone Axe.
		EvaluatedOption craftOption(const char* reason) {
			const EntityID station = world.createEntity();
			world.addComponent<WorkQueue>(station).addJob("Recipe_Axe", 1);
			GoalTask craft;
			craft.type = GoalType::Craft;
			craft.destinationEntity = station;
			EvaluatedOption option;
			option.taskType = TaskType::Chain;
			option.chainGoalId = GoalTaskRegistry::Get().createGoal(std::move(craft));
			option.wholeReason = true;
			option.reason = reason;
			return option;
		}

		World	 world;
		uint32_t woodId = 0;
		uint32_t treeId = 0;
	};

	TEST_F(DecisionTraceTextTest, WorkOptionsNameTheirItemsSourcesAndRecipes) {
		// A work entry's texts, as the gathering's entries give them.
		EvaluatedOption haul;
		haul.taskType = TaskType::Chain;
		haul.status = OptionStatus::Available;
		haul.chainItem = woodId;
		haul.wholeReason = true;
		haul.reason = "Hauling {item} to storage";
		EXPECT_EQ(describeOption(world, haul), "Hauling Wood log to storage") << "the item by its label";
		haul.status = OptionStatus::NoRoom;
		haul.reason = "Fetching for crafting ({item}: no room to carry it)";
		EXPECT_EQ(describeOption(world, haul), "Fetching for crafting (Wood log: no room to carry it)");

		EvaluatedOption cut;
		cut.taskType = TaskType::Chain;
		cut.status = OptionStatus::Available;
		cut.targetDefNameId = treeId;
		cut.chainItem = woodId;
		cut.namesSource = true;
		cut.wholeReason = true;
		cut.reason = "Cutting {source} for {item}";
		EXPECT_EQ(describeOption(world, cut), "Cutting Oak Tree for Wood log");
		cut.status = OptionStatus::Regrowing;
		cut.reason = "Cutting {source} for {item} (regrowing)";
		EXPECT_EQ(describeOption(world, cut), "Cutting Oak Tree for Wood log (regrowing)");
		cut.status = OptionStatus::Available;
		cut.reason = "Clearing {} from build site";
		cut.targetDefNameId = assets::AssetRegistry::Get().getDefNameId("Flora_Bare");
		EXPECT_EQ(describeOption(world, cut), "Clearing Flora_Bare from build site") << "no label: the name";
		EvaluatedOption cutNoRoom;
		cutNoRoom.taskType = TaskType::Chain;
		cutNoRoom.chainItem = woodId;
		cutNoRoom.wholeReason = true;
		cutNoRoom.status = OptionStatus::NoRoom;
		cutNoRoom.reason = "Cutting for {item} (no room to carry it)";
		EXPECT_EQ(describeOption(world, cutNoRoom), "Cutting for Wood log (no room to carry it)");

		EvaluatedOption craft = craftOption("Crafting {} (awaiting materials)");
		craft.status = OptionStatus::NoSource;
		EXPECT_EQ(describeOption(world, craft), "Crafting Stone Axe (awaiting materials)");

		const EntityID crate = world.createEntity();
		world.addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		GoalTask placement;
		placement.type = GoalType::PlacePackaged;
		placement.destinationEntity = crate;
		EvaluatedOption place;
		place.taskType = TaskType::Chain;
		place.chainGoalId = GoalTaskRegistry::Get().createGoal(std::move(placement));
		place.status = OptionStatus::Available;
		place.reason = "Placing {}";
		place.wholeReason = true;
		EXPECT_EQ(describeOption(world, place), "Placing Crate");
	}

	TEST_F(DecisionTraceTextTest, AReservedOptionNamesItsHolder) {
		const EntityID alice = world.createEntity();
		world.addComponent<Colonist>(alice, Colonist{"Alice"});

		EvaluatedOption cut;
		cut.taskType = TaskType::Chain;
		cut.targetDefNameId = treeId;
		cut.chainItem = woodId;
		cut.namesSource = true;
		cut.wholeReason = true;
		cut.reason = "Cutting {source} for {item}";
		cut.status = OptionStatus::Reserved;
		cut.reservedBy = alice;
		EXPECT_EQ(describeOption(world, cut), "Cutting Oak Tree for Wood log (reserved by Alice)");

		EvaluatedOption craft = craftOption("Crafting {}");
		craft.status = OptionStatus::Reserved;
		craft.reservedBy = alice;
		craft.stationInUse = true;
		EXPECT_EQ(describeOption(world, craft), "Crafting Stone Axe (station in use by Alice)");

		EvaluatedOption hunger;
		hunger.taskType = TaskType::Chain;
		hunger.needType = NeedType::Hunger;
		hunger.needsServed = 1;
		hunger.reason = "Hunger";
		hunger.needValue = 40.0F;
		hunger.threshold = 50.0F;
		hunger.status = OptionStatus::Reserved;
		hunger.reservedBy = alice;
		hunger.targetPosition = glm::vec2{4.0F, 0.0F};
		hunger.distanceToTarget = 4.0F;
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 40% (reserved by Alice)");
		hunger.needValue = 5.0F;
		hunger.critical = true;
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 5% (critical) (reserved by Alice)") << "how urgent, and who holds it";

		EvaluatedOption gather = hunger;
		gather.needsServed = 0;
		gather.reason = "Food source";
		gather.wholeReason = true;
		gather.reservedBy = world.createEntity();
		EXPECT_EQ(describeOption(world, gather), "Food source (reserved by another colonist)") << "a holder with no name";
	}

	TEST_F(DecisionTraceTextTest, NeedOptionsReadTheirLevelAndWhere) {
		EvaluatedOption hunger;
		hunger.taskType = TaskType::Chain;
		hunger.needType = NeedType::Hunger;
		hunger.needsServed = 1;
		hunger.reason = "Hunger";
		hunger.needValue = 40.0F;
		hunger.threshold = 50.0F;
		hunger.status = OptionStatus::Available;
		hunger.targetPosition = glm::vec2{12.0F, 0.0F};
		hunger.distanceToTarget = 12.4F;
		hunger.fromWhere = "harvest";
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 40% (12m away) (harvest)");
		hunger.status = OptionStatus::Regrowing;
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 40% (source regrowing)");
		hunger.status = OptionStatus::NoSource;
		hunger.targetPosition.reset();
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 40% (no known source)");
		hunger.needValue = 5.0F;
		hunger.critical = true;
		hunger.status = OptionStatus::Selected;
		hunger.fromWhere = "from inventory";
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 5% (critical) (from inventory)");

		EvaluatedOption gather = hunger;
		gather.needsServed = 0;
		gather.reason = "Gathering food (inventory empty)";
		gather.wholeReason = true;
		EXPECT_EQ(describeOption(world, gather), "Gathering food (inventory empty)");
	}

	// A need met by a chain reads as its need's level and distance, naming no target; any other chain names its target only
	// by a definition's label, never its name.
	TEST_F(DecisionTraceTextTest, AChainOptionReadsAsTheNeedItServesAndNamesNoUnlabelledTarget) {
		EvaluatedOption wash;
		wash.taskType = TaskType::Chain;
		wash.needType = NeedType::Hygiene;
		wash.reason = "Hygiene";
		wash.needValue = 19.0F;
		wash.threshold = 40.0F;
		wash.needsServed = 1;
		wash.status = OptionStatus::Available;
		wash.targetDefNameId = assets::AssetRegistry::Get().getDefNameId("Flora_Bare");
		wash.targetPosition = glm::vec2{20.0F, 0.0F};
		wash.distanceToTarget = 20.3F;
		EXPECT_EQ(describeOption(world, wash), "Hygiene at 19% (20m away)");
		wash.status = OptionStatus::NoSource;
		wash.targetPosition.reset();
		EXPECT_EQ(describeOption(world, wash), "Hygiene at 19% (no known source)");
		wash.status = OptionStatus::Selected;
		wash.targetPosition = glm::vec2{0.0F, 0.0F};
		wash.needValue = 10.0F;
		wash.critical = true;
		EXPECT_EQ(describeOption(world, wash), "Hygiene at 10% (critical)");
		wash.critical = false;
		wash.needValue = 98.0F;
		wash.needsServed = 0;
		wash.status = OptionStatus::Satisfied;
		EXPECT_EQ(describeOption(world, wash), "Hygiene at 98% (satisfied)");

		EvaluatedOption fetch;
		fetch.taskType = TaskType::Chain;
		fetch.reason = "Hauling";
		fetch.status = OptionStatus::Available;
		fetch.targetDefNameId = assets::AssetRegistry::Get().getDefNameId("Flora_Bare");
		fetch.distanceToTarget = 8.2F;
		EXPECT_EQ(describeOption(world, fetch), "Hauling (8m away)") << "no label: no name";
		fetch.targetDefNameId = treeId;
		EXPECT_EQ(describeOption(world, fetch), "Hauling (Oak Tree, 8m away)");
	}

} // namespace ecs::test
