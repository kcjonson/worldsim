// The dossier's Bio tendency rows: which readings are named, their order, and how each says how often he picked it lately.
// And who the Gear tab's figure is, and when a change in him refreshes it.

#include "ColonistDetailsModel.h"

#include <assets/AssetRegistry.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/TraitRegistry.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/ThoughtTesting.test.h>
#include <ecs/systems/ChainWiring.test.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Body.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/components/Worn.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <optional>
#include <string>
#include <vector>

namespace world_sim::test {

	namespace {
		using Reading = ecs::AIDecisionSystem::AffinityReading;

		const std::string kBehavior = "human/test";
		const std::string kHoards = "Hoards";
		const std::string kMopes = "Mopes";
		const std::string kVents = "Vents";
		const std::string kSnipes = "Snipes";

		Reading named(const std::string& tendency, float affinity, uint32_t picks) {
			return {.behavior = &kBehavior, .affinity = affinity, .baseline = 1.0F, .tendency = &tendency, .recentPicks = picks};
		}
	} // namespace

	// No picks in the last 15 days says nothing, one says "once", more say how many.
	TEST(ColonistDetailsModelTest, ATendencySaysHowOftenHePickedItInTheLastFifteenDays) {
		const std::vector<TendencyLine> lines =
			ColonistDetailsModel::tendencyLinesOf({named(kHoards, 2.4F, 0), named(kMopes, 2.3F, 1), named(kVents, 2.2F, 2)});
		EXPECT_EQ(
			lines,
			(std::vector<TendencyLine>{
				{.name = "Hoards", .earned = ""},
				{.name = "Mopes", .earned = "once in the last 15 days"},
				{.name = "Vents", .earned = "2 times in the last 15 days"},
			})
		);
	}

	// A reading with no tendency name is no row; the rest go higher affinity first, equal ones in the readings' order.
	TEST(ColonistDetailsModelTest, OnlyNamedReadingsAreRowsStrongestFirstAndEqualOnesInOrder) {
		Reading unnamed = named(kHoards, 2.9F, 3);
		unnamed.tendency = nullptr;
		const std::vector<TendencyLine> lines =
			ColonistDetailsModel::tendencyLinesOf({named(kMopes, 2.05F, 7), unnamed, named(kVents, 2.6F, 4), named(kSnipes, 2.05F, 7)});
		ASSERT_EQ(lines.size(), 3U) << "the unnamed reading is dropped";
		EXPECT_EQ(lines[0].name, "Vents");
		EXPECT_EQ(lines[1].name, "Mopes") << "equal to Snipes, and before it in the readings";
		EXPECT_EQ(lines[2].name, "Snipes");
	}

	class ColonistDetailsGearTest : public ::testing::Test {
	  protected:
		using UpdateType = ColonistDetailsModel::UpdateType;

		void SetUp() override {
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(ecs::testing::repoHuman(), "mood.xml"));
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			world.registerSystem<ecs::ThoughtSystem>(rules.types, 7U);
			world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), 7U);
			colonist = world.createEntity();
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
			world.addComponent<ecs::Mood>(colonist);
			world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
			world.addComponent<ecs::Appearance>(colonist, ecs::Appearance{"Human"});
		}

		void TearDown() override {
			assets::MoodConfig::Get().clear();
			assets::AssetRegistry::Get().clear();
		}

		UpdateType refresh() { return model.refresh(world, colonist, 0.0F); }

		ecs::testing::TestThoughtTypes rules{""};
		assets::TraitRegistry	   traits;
		ColonistDetailsModel	   model{traits};
		ecs::World				   world;
		ecs::EntityID			   colonist{};
	};

	// The task line of a colonist on a need's chain names the need; one searching for its source reads the search's own text.
	TEST_F(ColonistDetailsGearTest, ASearchForANeedsSourceIsNotATripToTheNeed) {
		ecs::Task task;
		ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "common/wander"));
		task.chain.entryKind = ecs::ChainEntryKind::Need;
		task.chain.needs = ecs::testing::shippedNeeds().bitOf("thirst");
		task.state = ecs::TaskState::Moving;
		task.reason = "Looking for food or water";
		world.addComponent<ecs::Task>(colonist, std::move(task));
		refresh();
		EXPECT_EQ(model.bio().currentTask, "Going to Thirst");
		const assets::IdleRow row;
		world.getComponent<ecs::Task>(colonist)->chain.idleRow = &row;
		refresh();
		EXPECT_EQ(model.bio().currentTask, "Looking for food or water");
	}

	TEST_F(ColonistDetailsGearTest, ThePersonIsHisOwnBodyAndClothesAndTheDefsWithNone) {
		EXPECT_EQ(refresh(), UpdateType::Structure);
		EXPECT_EQ(model.gear().person, (GearPerson{.defName = "Human", .body = std::nullopt, .worn = std::nullopt}));

		const ecs::Body body{.height = 1.6F, .girth = 0.8F, .skin = 2, .hairColor = 1, .hairStyle = "Bob"};
		const ecs::Worn worn{{{.defName = "Shirt", .colors = {{0.2F, 0.4F, 0.6F, 1.0F}}}, {.defName = "LongCoat", .colors = {}}}};
		world.addComponent<ecs::Body>(colonist, body);
		world.addComponent<ecs::Worn>(colonist, worn);
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.gear().person, (GearPerson{.defName = "Human", .body = body, .worn = worn}));
		EXPECT_EQ(model.gear().worn, (std::vector<std::string>{"LongCoat", "Shirt"})) << "outermost first";
	}

	// A worn pack is on his back and nowhere else, and goes when his clothes do.
	TEST_F(ColonistDetailsGearTest, AWornPackIsInTheBackSlotAndNotInTheList) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		registry.clear();
		registry.loadDefinitionsFromFolder(
			(test_support::repoRoot() / "assets" / "world" / "garments").string(), assets::AssetChecks::Authoring
		);
		ASSERT_NE(registry.getDefinition("Backpack"), nullptr);
		world.addComponent<ecs::Worn>(colonist, ecs::Worn{{{.defName = "Shirt", .colors = {}}}});
		refresh();
		EXPECT_FALSE(model.gear().back.has_value());

		world.getComponent<ecs::Worn>(colonist)->garments = {
			{.defName = "Backpack", .colors = {}}, {.defName = "Shirt", .colors = {}}, {.defName = "Boots", .colors = {}}
		};
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.gear().back, registry.labelOf("Backpack"));
		EXPECT_EQ(model.gear().worn, (std::vector<std::string>{registry.labelOf("Boots"), registry.labelOf("Shirt")}));
		EXPECT_EQ(refresh(), UpdateType::None);
		EXPECT_EQ(model.gear().back, registry.labelOf("Backpack")) << "kept while his clothes are the same";

		world.getComponent<ecs::Worn>(colonist)->garments.erase(world.getComponent<ecs::Worn>(colonist)->garments.begin());
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_FALSE(model.gear().back.has_value());
	}

	// The same garments in another colour read the same in the list, so only the person tells the figure to be drawn again.
	TEST_F(ColonistDetailsGearTest, AChangeOfColourAloneRefreshesTheFigure) {
		world.addComponent<ecs::Worn>(colonist, ecs::Worn{{{.defName = "Shirt", .colors = {{0.2F, 0.4F, 0.6F, 1.0F}}}}});
		EXPECT_EQ(refresh(), UpdateType::Structure);
		EXPECT_EQ(refresh(), UpdateType::None);

		const cedar::Color red{0.8F, 0.1F, 0.1F, 1.0F};
		world.getComponent<ecs::Worn>(colonist)->garments[0].colors[0] = red;
		EXPECT_EQ(refresh(), UpdateType::Values);
		ASSERT_TRUE(model.gear().person.worn.has_value());
		EXPECT_FLOAT_EQ(model.gear().person.worn->garments[0].colors[0].r, red.r);
		EXPECT_EQ(refresh(), UpdateType::None);
	}

} // namespace world_sim::test
