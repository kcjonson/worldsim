// The trace's text is composed from each option's fixed reason and ids when drawn; these pin how it reads.

#include "DecisionTrace.h"

#include "../GoalTaskRegistry.h"
#include "../ShippedConfig.test.h"
#include "../World.h"
#include "Appearance.h"
#include "Colonist.h"
#include "WorkQueue.h"
#include "assets/AssetRegistry.h"
#include "assets/RecipeDef.test.h"
#include "assets/RecipeRegistry.h"

#include <gtest/gtest.h>
#include <ecs/LandingPoints.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <format>
#include <utility>

using ecs::test::fromLanding;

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
			craft.destinationPosition = world::test::origin();
			craft.type = GoalType::Craft;
			craft.destinationEntity = station;
			craft.destinationPosition = kLanding;
			EvaluatedOption option;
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
		haul.status = OptionStatus::Available;
		haul.chainItem = woodId;
		haul.wholeReason = true;
		haul.reason = "Hauling {item} to storage";
		EXPECT_EQ(describeOption(world, haul), "Hauling Wood log to storage") << "the item by its label";
		haul.status = OptionStatus::NoRoom;
		haul.reason = "Fetching for crafting ({item}: no room to carry it)";
		EXPECT_EQ(describeOption(world, haul), "Fetching for crafting (Wood log: no room to carry it)");

		EvaluatedOption cut;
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
		placement.destinationPosition = world::test::origin();
		placement.type = GoalType::PlacePackaged;
		placement.destinationEntity = crate;
		placement.destinationPosition = kLanding;
		EvaluatedOption place;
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
		hunger.needsServed = 1;
		hunger.reason = "Hunger";
		hunger.needValue = 40.0F;
		hunger.threshold = 50.0F;
		hunger.status = OptionStatus::Reserved;
		hunger.reservedBy = alice;
		hunger.targetPosition = fromLanding(4.0F, 0.0F);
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

	// Eating that can be done reads as what he does, with no level; eating that can't reads as the need and why it waits.
	TEST_F(DecisionTraceTextTest, EatingReadsAsWhatHeDoes) {
		EvaluatedOption hunger;
		hunger.needsServed = 1;
		hunger.reason = "Hunger";
		hunger.needValue = 40.0F;
		hunger.threshold = 50.0F;
		hunger.status = OptionStatus::Available;
		hunger.targetPosition = fromLanding(12.0F, 0.0F);
		hunger.distanceToTarget = 12.4F;
		hunger.fromWhere = "harvest";
		EXPECT_EQ(describeOption(world, hunger), "Eating harvested food (12m away)");
		for (const auto& [fromWhere, text] :
			 {std::pair{"from storage", "Eating from storage (12m away)"},
			  std::pair{"from a pile", "Eating from a pile (12m away)"},
			  std::pair{"from the pack", "Eating from the pack (12m away)"}}) {
			hunger.fromWhere = fromWhere;
			EXPECT_EQ(describeOption(world, hunger), text);
		}
		hunger.status = OptionStatus::Regrowing;
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 40% (source regrowing)");
		hunger.status = OptionStatus::NoSource;
		hunger.targetPosition.reset();
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 40% (no known source)");
		hunger.needValue = 5.0F;
		hunger.critical = true;
		hunger.status = OptionStatus::Selected;
		hunger.fromWhere = "from storage";
		hunger.distanceToTarget = 0.0F;
		EXPECT_EQ(describeOption(world, hunger), "Eating from storage") << "beside it, and critical";
		hunger.fromWhere = "from inventory";
		hunger.targetPosition = fromLanding(0.0F, 0.0F);
		hunger.targetIsPlace = true;
		EXPECT_EQ(describeOption(world, hunger), "Eating carried food") << "where he stands";
		hunger.distanceToTarget = 6.0F;
		EXPECT_EQ(describeOption(world, hunger), "Eating carried food") << "at a table";
		hunger.status = OptionStatus::Satisfied;
		hunger.critical = false;
		hunger.needValue = 96.0F;
		EXPECT_EQ(describeOption(world, hunger), "Hunger at 96% (satisfied)");

		EvaluatedOption gather = hunger;
		gather.needsServed = 0;
		gather.status = OptionStatus::Selected;
		gather.reason = "Gathering food";
		gather.wholeReason = true;
		EXPECT_EQ(describeOption(world, gather), "Gathering food");
	}

	// A need met by a chain reads as its need's level and distance, naming no target; any other chain names its target only
	// by a definition's label, never its name.
	TEST_F(DecisionTraceTextTest, AChainOptionReadsAsTheNeedItServesAndNamesNoUnlabelledTarget) {
		EvaluatedOption wash;
		wash.reason = "Hygiene";
		wash.needValue = 19.0F;
		wash.threshold = 40.0F;
		wash.needsServed = 1;
		wash.status = OptionStatus::Available;
		wash.targetDefNameId = assets::AssetRegistry::Get().getDefNameId("Flora_Bare");
		wash.targetPosition = fromLanding(20.0F, 0.0F);
		wash.distanceToTarget = 20.3F;
		EXPECT_EQ(describeOption(world, wash), "Hygiene at 19% (20m away)");
		wash.status = OptionStatus::NoSource;
		wash.targetPosition.reset();
		EXPECT_EQ(describeOption(world, wash), "Hygiene at 19% (no known source)");
		wash.status = OptionStatus::Selected;
		wash.targetPosition = fromLanding(0.0F, 0.0F);
		wash.needValue = 10.0F;
		wash.critical = true;
		EXPECT_EQ(describeOption(world, wash), "Hygiene at 10% (critical)");
		wash.critical = false;
		wash.needValue = 98.0F;
		wash.needsServed = 0;
		wash.status = OptionStatus::Satisfied;
		EXPECT_EQ(describeOption(world, wash), "Hygiene at 98% (satisfied)");

		EvaluatedOption fetch;
		fetch.reason = "Hauling";
		fetch.status = OptionStatus::Available;
		fetch.targetDefNameId = assets::AssetRegistry::Get().getDefNameId("Flora_Bare");
		fetch.distanceToTarget = 8.2F;
		EXPECT_EQ(describeOption(world, fetch), "Hauling (8m away)") << "no label: no name";
		fetch.targetDefNameId = treeId;
		EXPECT_EQ(describeOption(world, fetch), "Hauling (Oak Tree, 8m away)");
	}

	// A hauler reads as fetching the one kind he goes for, and as bringing in two by name, or the first of more and a count.
	TEST_F(DecisionTraceTextTest, ALoadOfSeveralKindsIsNamedAsItIsBroughtIn) {
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		Task						task;
		task.reason = "Hauling Wood log to storage";
		task.chain.frames[0].chain = library.findChain("haul_from_pile");
		task.chain.depth = 1;
		task.chain.entryKind = ChainEntryKind::Work;
		task.chain.goal.item = woodId;
		task.chain.goal.stocks = true;
		task.load.push_back({.itemDefNameId = treeId});
		ASSERT_TRUE(task.chain.active());
		EXPECT_EQ(taskReason(library, task), "Hauling Wood log to storage") << "still fetching it";
		task.chain.goodsTaken = true;
		EXPECT_EQ(taskReason(library, task), "Stocking Wood log and Oak Tree into storage");
		task.load.push_back({.itemDefNameId = assets::AssetRegistry::Get().getDefNameId("Flora_Bare")});
		EXPECT_EQ(taskReason(library, task), "Stocking Wood log and 2 more into storage");
		task.load.clear();
		EXPECT_EQ(taskReason(library, task), "Hauling Wood log to storage");
	}

	// The distance reads to the nearest metre, not cut short: a hair under 5 m is 5 m, as a place rounded to the planet is.
	TEST_F(DecisionTraceTextTest, ADistanceReadsToTheNearestMetre) {
		EvaluatedOption option;
		option.status = OptionStatus::Available;
		for (const auto& [meters, text] : {std::pair{4.999F, "5m"}, std::pair{5.001F, "5m"}, std::pair{4.6F, "5m"}, std::pair{4.4F, "4m"}}) {
			option.distanceToTarget = meters;
			option.targetPosition = fromLanding(meters, 0.0F);
			option.reason = "Hauling";
			option.needsServed = 0;
			option.targetDefNameId.reset();
			EXPECT_EQ(describeOption(world, option), std::format("Hauling ({} away)", text)) << meters;
			option.targetDefNameId = treeId;
			EXPECT_EQ(describeOption(world, option), std::format("Hauling (Oak Tree, {} away)", text)) << meters;
			option.reason = "Hunger";
			option.needsServed = 1;
			option.needValue = 40.0F;
			option.threshold = 50.0F;
			EXPECT_EQ(describeOption(world, option), std::format("Hunger at 40% ({} away)", text)) << meters;
		}
	}

} // namespace ecs::test
