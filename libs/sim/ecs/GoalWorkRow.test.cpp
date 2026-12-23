// goalWorkRow: what a goal's work is read as, from its station, its job, and its item.

#include "GoalWorkRow.h"

#include "ShippedConfig.test.h"
#include "SyntheticEntries.test.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>

#include <gtest/gtest.h>

#include <string>
#include <utility>

namespace ecs {

	class GoalWorkRowTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetRegistry::Get().clearDefinitions();
			assets::RecipeRegistry::Get().clear();
			for (const char* name : {"Bench", "Forge", "Stick"}) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.label = name;
				definition.category = std::string(name) == "Stick" ? assets::ItemCategory::RawMaterial : assets::ItemCategory::Furniture;
				assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
			}
			for (const auto& [name, skill] : {std::pair{"Stool", "Woodworking"}, std::pair{"Nail", ""}}) {
				assets::RecipeDef recipe;
				recipe.defName = name;
				recipe.skillDefName = skill;
				assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			}
			ASSERT_TRUE(assets::PriorityConfig::Get().loadFromFile(testing::repoConfig() / "arbitration", "priority-tuning.xml"));
			entries.write("work/work.xml", R"(<colonyWork>
  <row id="hauling" label="Hauling"/>
  <row id="crafting" label="Crafting"><row id="woodworking" label="Woodworking"><match work="craft" skill="Woodworking"/></row></row>
  <row id="materials" label="Materials"><match work="haul" root="storage" itemCategory="RawMaterial"/></row>
  <row id="bench" label="Bench"><match work="haul" root="craft" station="Bench"/></row>
  <row id="build_sites" label="Build sites"><match work="haul" root="build"/></row>
  <work id="haul" goal="haul" category="hauling" rung="opportunistic_work"><chain id="walk"/></work>
  <work id="craft" goal="craft" category="crafting" rung="committed_work"><chain id="walk"/></work>
  <chain id="walk"><go to="destination"/></chain>
</colonyWork>)");
			loaded = entries.load();
			ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		}

		void TearDown() override {
			assets::RecipeRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		GoalTask craftAt(const char* station, const char* recipe) {
			const EntityID entity = world.createEntity();
			world.addComponent<Appearance>(entity, Appearance{station});
			world.addComponent<WorkQueue>(entity).addJob(recipe);
			GoalTask goal;
			goal.type = GoalType::Craft;
			goal.destinationEntity = entity;
			return goal;
		}

		std::string rowOf(const char* work, const GoalTask& root) {
			const auto& definitions = assets::AssetRegistry::Get();
			const auto	row = goalWorkRow(
				 {.world = world, .library = loaded.library, .definitions = definitions, .recipes = assets::RecipeRegistry::Get()},
				 {.work = loaded.library.findWork(work), .goal = root, .root = root, .item = definitions.getDefNameId("Stick")}
			 );
			return loaded.library.workRows[row.index].id;
		}

		testing::SyntheticEntries entries{"goal-work-row", {.definitions = testing::SyntheticDefinitions::Registry}};
		assets::EntryLoad		  loaded;
		World					  world;
	};

	TEST_F(GoalWorkRowTest, WorkForACraftIsReadFromItsStationAndTheStationsCurrentJob) {
		EXPECT_EQ(rowOf("haul", craftAt("Bench", "Stool")), "bench");
		EXPECT_EQ(rowOf("haul", craftAt("Forge", "Stool")), "hauling") << "a station no row names";
		EXPECT_EQ(rowOf("craft", craftAt("Bench", "Stool")), "woodworking");
		EXPECT_EQ(rowOf("craft", craftAt("Bench", "Nail")), "crafting") << "a recipe with no skill";
	}

	TEST_F(GoalWorkRowTest, AHaulIsReadFromWhatItIsForAndWhatIsCarried) {
		GoalTask storage;
		storage.type = GoalType::Haul;
		storage.owner = GoalOwner::StorageGoalSystem;
		EXPECT_EQ(rowOf("haul", storage), "materials");
		GoalTask site;
		site.type = GoalType::Build;
		site.owner = GoalOwner::ConstructionGoalSystem;
		EXPECT_EQ(rowOf("haul", site), "build_sites");
	}

} // namespace ecs
