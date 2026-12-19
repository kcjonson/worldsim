#include "ThoughtSourceSystem.h"

#include "../ShippedConfig.test.h"
#include "../ThoughtTesting.test.h"
#include "../World.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/Inventory.h"
#include "../components/Knowledge.h"
#include "../components/Memory.h"
#include "../components/Needs.h"
#include "../components/Task.h"
#include "../components/Location.h"
#include "../components/Transform.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.test.h>
#include <assets/RecipeRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>

namespace ecs::test {

	namespace {
		constexpr uint32_t kSeed = 20261117;

		constexpr std::string_view kNeedThoughts = R"(
  <thought id="peckish" label="Peckish" importance="trivial">
    <source trigger="needFalls" need="hunger" threshold="seek"/>
    <feeling is="annoyed"/>
  </thought>
  <thought id="starving" label="Starving" importance="normal">
    <source trigger="needFalls" need="hunger" threshold="critical"/>
    <feeling is="miserable"/>
  </thought>
  <thought id="fed" label="Fed" importance="trivial">
    <source trigger="needRises" need="hunger" threshold="seek"/>
    <feeling is="relieved"/>
  </thought>
)";

		constexpr std::string_view kSleepThoughts = R"(
  <thought id="dozing_off" label="Dozing off" importance="trivial">
    <source trigger="actionStarts" action="human/sleep"/>
    <feeling is="content"/>
  </thought>
  <!-- 24 hours, as the shipped slept_on_ground: one no longer than a sleep lapses during the next, which then has nothing to refresh. -->
  <thought id="slept_rough" label="Slept rough" importance="normal">
    <source trigger="actionFinishes" action="human/sleep" on="ground"/>
    <feeling is="annoyed" mood="-5" hours="24"/>
  </thought>
  <thought id="slept_well" label="Slept well" importance="normal">
    <source trigger="actionFinishes" action="human/sleep" on="sleepable"/>
    <feeling is="content"/>
  </thought>
  <thought id="first_night_there" label="First night there" importance="normal">
    <source trigger="actionFinishes" action="human/sleep" first="true"/>
    <feeling is="delighted"/>
  </thought>
)";

		constexpr std::string_view kIdleTypes = R"(
  <thought id="musing" label="Musing" importance="trivial">
    <source trigger="idle" everyMinutes="60" chance="1"/>
    <feeling is="content"/>
  </thought>
  <thought id="coin_toss" label="Coin toss" importance="trivial">
    <source trigger="idle" everyMinutes="10" chance="0.5"/>
    <feeling is="delighted"/>
  </thought>
)";

		/// A world with the thought systems and the systems they hear, and one colonist.
		class Harness {
		  public:
			explicit Harness(std::string_view types, uint32_t seed = kSeed)
				: rules(types) {
				for (const std::string& error : rules.errors) {
					ADD_FAILURE() << error;
				}
				time = &world.registerSystem<TimeSystem>(testPlanetClock());
				thoughts = &world.registerSystem<ThoughtSystem>(rules.types, seed);
				vision = &world.registerSystem<VisionSystem>();
				vision->setUpdateInterval(1);
				ActionSystem& actions = world.registerSystem<ActionSystem>(ecs::testing::shippedActions(), seed);
				world.registerSystem<ThoughtSourceSystem>(rules.types, seed).listenTo(actions, *vision);
				shippedChains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
				);
				for (const std::string& error : shippedChains.errors) {
					ADD_FAILURE() << error;
				}
				ecs::testing::wireChains(world, ecs::testing::shippedEntries(), shippedChains);
				thoughts->addArrivedObserver([this](EntityID who, const Thought& thought, ThoughtArrival arrival) {
					if (who != colonist) {
						return;
					}
					arrivals.emplace_back(rules.types.type(thought.eventType).name, arrival);
				});

				colonist = addColonist("Ada");
			}

			/// A colonist at the origin with what the thought sources and the systems they hear read.
			EntityID addColonist(const std::string& name) {
				const EntityID added = world.createEntity();
				world.addComponent<Colonist>(added, Colonist{.name = name});
				ecs::setPosition(world, added, ecs::playFramePoint(glm::vec2{0.0F, 0.0F}));
				world.addComponent<NeedsComponent>(added, ecs::testing::shippedNeeds());
				world.addComponent<Memory>(added, Memory{});
				world.addComponent<Knowledge>(added, Knowledge{});
				world.addComponent<Inventory>(added, Inventory::createForColonist());
				world.addComponent<Task>(added, Task{});
				world.addComponent<Action>(added, Action{});
				return added;
			}

			void setHunger(float value) { world.getComponent<NeedsComponent>(colonist)->get("hunger").value = value; }

			void advanceGameMinutes(float minutes) {
				time->skipTime(minutes * 60.0);
				world.update(0.0F);
			}

			/// Sleeps where he stands on the shipped sleeping chain, in the bed of definition `bed` he remembers there (0
			/// for the bare ground).
			void sleep(uint32_t bed) {
				const glm::vec2 at = ecs::playFrameMeters(world.getComponent<ecs::Location>(colonist)->point);
				ChainTarget		target;
				target.kind = bed == 0 ? ChainTarget::Kind::Place : ChainTarget::Kind::Thing;
				target.identity = bed == 0 ? TargetIdentity{} : TargetIdentity{placeKey(playFramePoint(at), bed)};
				target.defNameId = bed;
				target.position = ecs::playFramePoint(at);
				target.goal = ecs::playFramePoint(at);
				const NeedMask energy = world.getComponent<NeedsComponent>(colonist)->bitOf("energy");
				ASSERT_EQ(
					ecs::testing::startChainAt(
						world, ecs::testing::shippedEntries(), colonist, "human/sleep", 0,
						{.target = target, .entryKind = ChainEntryKind::Need, .needs = energy}
					),
					ChainRun::Running
				);
				world.update(481.0F);
			}

			/// Eats a meal of the food he holds where he stands, from hunger 20, start to finish.
			void eat() {
				setHunger(20.0F);
				ChainTarget here;
				here.kind = ChainTarget::Kind::Place;
				here.position = world.getComponent<Location>(colonist)->point;
				here.goal = here.position;
				const NeedMask hunger = world.getComponent<NeedsComponent>(colonist)->bitOf("hunger");
				ASSERT_EQ(
					ecs::testing::startChainAt(
						world, ecs::testing::shippedEntries(), colonist, "human/eat_a_meal", 2,
						{.target = here, .entryKind = ChainEntryKind::Need, .needs = hunger}
					),
					ChainRun::Running
				);
				world.update(0.1F);
				world.update(25.0F); // 25 game minutes: twelve of the eat's 2-minute rounds, more than any meal here takes
				world.update(0.0F);
			}

			[[nodiscard]] long count(std::string_view type, ThoughtArrival arrival = ThoughtArrival::New) const {
				return std::ranges::count(arrivals, std::pair<std::string, ThoughtArrival>(type, arrival));
			}

			testing::TestThoughtTypes							rules;
			// The actions hold the shipped chains, so they go after the world.
			ecs::testing::WiredChains							shippedChains;
			World												world;
			TimeSystem*											time = nullptr;
			ThoughtSystem*										thoughts = nullptr;
			VisionSystem*										vision = nullptr;
			EntityID											colonist = kInvalidEntity;
			std::vector<std::pair<std::string, ThoughtArrival>> arrivals;
		};
	} // namespace

	TEST(ThoughtSources, ANeedThoughtArrivesOncePerChangeAndNeverWhileTheNeedStaysWhereItIs) {
		Harness harness(kNeedThoughts);
		harness.world.update(0.0F);
		EXPECT_TRUE(harness.arrivals.empty()) << "the first look is a starting point, not a change";

		harness.setHunger(45.0F);
		harness.world.update(0.0F);
		harness.world.update(0.0F);
		harness.world.update(0.0F);
		EXPECT_EQ(harness.count("peckish"), 1);

		// Below urgent and critical in one step: told once, by the level it lands in.
		harness.setHunger(5.0F);
		harness.world.update(0.0F);
		harness.world.update(0.0F);
		EXPECT_EQ(harness.count("starving"), 1);
		EXPECT_EQ(harness.count("peckish"), 1);

		harness.setHunger(80.0F);
		harness.world.update(0.0F);
		EXPECT_EQ(harness.count("fed"), 1);

		harness.setHunger(30.0F);
		harness.world.update(0.0F);
		EXPECT_EQ(harness.count("peckish"), 2);
		EXPECT_EQ(harness.arrivals.size(), 4U);

		// The levels are the colonist's own thresholds, the ones the AI seeks by: a seek of 60 moves the thought too.
		harness.setHunger(80.0F);
		harness.world.update(0.0F);
		harness.world.getComponent<NeedsComponent>(harness.colonist)->get("hunger").seekThreshold = 60.0F;
		harness.setHunger(55.0F);
		harness.world.update(0.0F);
		EXPECT_EQ(harness.count("peckish"), 3);
	}

	TEST(ThoughtSources, AnActionThoughtFollowsWhereItHappenedAndAFirstIsOncePerKind) {
		auto& registry = assets::AssetRegistry::Get();
		registry.clearDefinitions();
		// Id 0 is the registry's "no definition", which an action about no thing reports.
		registry.registerSyntheticDefinition("Test_Thought_IdZeroReservation", 0);
		const uint32_t bed = registry.registerSyntheticDefinition(
			"Test_Thought_Bed", static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Sleepable))
		);
		Harness		   harness(kSleepThoughts);
		Memory&		   memory = *harness.world.getComponent<Memory>(harness.colonist);
		memory.rememberWorldEntity(playFramePoint(glm::vec2{0.0F, 0.0F}), bed, registry.getCapabilityMask(bed));

		harness.sleep(0);
		EXPECT_EQ(harness.count("dozing_off"), 1);
		EXPECT_EQ(harness.count("slept_rough"), 1);
		EXPECT_EQ(harness.count("first_night_there"), 1);
		EXPECT_EQ(harness.count("slept_well"), 0);

		harness.sleep(0);
		EXPECT_EQ(harness.count("slept_rough", ThoughtArrival::Repeat), 1) << "a second night on the ground refreshes the first";
		EXPECT_EQ(harness.count("first_night_there"), 1);

		harness.sleep(bed);
		EXPECT_EQ(harness.count("slept_well"), 1);
		EXPECT_EQ(harness.count("first_night_there"), 2) << "the first night in a bed is a first of its own";
		EXPECT_EQ(harness.count("slept_rough"), 1);

		registry.clearDefinitions();
	}

	// The shipped "ate a good meal" source: a meal of several units is one finished eat, so one thought, and it is a good
	// meal when any unit of it was Good or better.
	TEST(ThoughtSources, AGoodMealNeedsGoodFoodAndCountsOncePerMeal) {
		auto& registry = assets::AssetRegistry::Get();
		registry.clearDefinitions();
		const auto registerFood = [&registry](const char* name, float quality) {
			assets::AssetDefinition food;
			food.defName = name;
			food.label = name;
			food.itemProperties = assets::ItemProperties{};
			food.itemProperties->stackSize = 20;
			food.itemProperties->edible = assets::EdibleCapability{.nutrition = 0.1F, .quality = quality};
			food.capabilities.edible = food.itemProperties->edible;
			registry.registerTestDefinition(std::move(food));
		};
		registerFood("Berry", 50.0F);
		registerFood("Stew", 75.0F);

		Harness	   harness(R"(
  <thought id="ate_good_meal" label="Ate a good meal" importance="normal">
    <source trigger="actionFinishes" action="human/eat" on="edible" qualityAtLeast="good"/>
    <feeling is="content" mood="+5" hours="6"/>
  </thought>
)");
		Inventory& inventory = *harness.world.getComponent<Inventory>(harness.colonist);

		inventory.addItem("Berry", 2);
		harness.eat();
		ASSERT_EQ(inventory.getQuantity("Berry"), 0U) << "both berries were eaten, his food running out short of 95";
		EXPECT_EQ(harness.count("ate_good_meal"), 0) << "a Normal meal is no good meal";

		// Stew in among berries makes the meal good, whichever unit he ate last.
		inventory.addItem("Berry", 2);
		inventory.addItem("Stew", 1);
		harness.eat();
		ASSERT_EQ(inventory.getQuantity("Berry") + inventory.getQuantity("Stew"), 0U) << "one meal of three units";
		EXPECT_EQ(harness.count("ate_good_meal"), 1);
		EXPECT_EQ(harness.count("ate_good_meal", ThoughtArrival::Repeat), 0);

		// Eight stews at 10 points each take hunger from 20 to 100, past 95; the meal is one finish.
		inventory.addItem("Stew", 10);
		harness.eat();
		EXPECT_EQ(inventory.getQuantity("Stew"), 2U) << "he stops once hunger reaches 95";
		EXPECT_EQ(harness.count("ate_good_meal"), 1);
		EXPECT_EQ(harness.count("ate_good_meal", ThoughtArrival::Repeat), 1) << "eight units, one finished meal";

		registry.clearDefinitions();
	}

	TEST(ThoughtSources, AnIdleRollWaitsForQuietAndFollowsTheSeed) {
		Harness harness(R"(
  <thought id="musing" label="Musing" importance="trivial">
    <source trigger="idle" everyMinutes="60" chance="1"/>
    <feeling is="content"/>
  </thought>
  <thought id="nudge" label="Nudge" importance="trivial">
    <feeling is="annoyed"/>
  </thought>
)");
		harness.world.update(0.0F);
		harness.advanceGameMinutes(30.0F);
		EXPECT_EQ(harness.count("musing"), 0) << "no roll before its first interval";
		harness.advanceGameMinutes(31.0F);
		EXPECT_EQ(harness.count("musing"), 1);

		harness.advanceGameMinutes(39.0F);
		harness.thoughts->create({.colonist = harness.colonist, .eventType = harness.rules.type("nudge")});
		harness.advanceGameMinutes(22.0F);
		EXPECT_EQ(harness.count("musing"), 1) << "a thought arrived within the interval: nothing else on his mind is false";
		harness.advanceGameMinutes(61.0F);
		EXPECT_EQ(harness.count("musing"), 2);

		const auto rollsUnder = [](uint32_t seed, bool withCompany) {
			Harness seeded(kIdleTypes, seed);
			if (withCompany) {
				seeded.addColonist("Grace");
			}
			seeded.world.update(0.0F);
			for (int roll = 0; roll < 40; ++roll) {
				seeded.advanceGameMinutes(11.0F);
			}
			return seeded.arrivals;
		};
		const auto first = rollsUnder(7, false);
		EXPECT_EQ(first, rollsUnder(7, false));
		EXPECT_EQ(first, rollsUnder(7, true)) << "another colonist rolls on a stream of his own";
		EXPECT_GT(std::ranges::count(first, std::pair<std::string, ThoughtArrival>("coin_toss", ThoughtArrival::New)), 0);
	}

	TEST(ThoughtSources, AFirstSightIsAboutANamedKindAndTheLandingLookIsSilent) {
		auto& registry = assets::AssetRegistry::Get();
		registry.clearDefinitions();
		assets::AssetDefinition berry;
		berry.defName = "Berry";
		berry.label = "Berry";
		berry.capabilities.edible = assets::EdibleCapability{};
		registry.registerTestDefinition(std::move(berry));
		assets::AssetDefinition stick;
		stick.defName = "Stick";
		stick.label = "Stick";
		registry.registerTestDefinition(std::move(stick));
		assets::AssetDefinition unnamed;
		unnamed.defName = "Test_Thought_Unnamed";
		registry.registerTestDefinition(std::move(unnamed));
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_Test_BerryStick";
		recipe.label = "Berry on a stick";
		recipe.inputs.push_back({"Berry", 0, 1});
		recipe.outputs.push_back({"Stick", 0, 1});
		recipe.workAmount = assets::kTestRecipeWorkAmount;
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);

		Harness	   harness(R"(
  <thought id="noticed" label="Noticed" importance="trivial">
    <source trigger="firstSight"/>
    <feeling is="content"/>
    <line>Look, a {subject}.</line>
  </thought>
  <thought id="noticed_food" label="Noticed food" importance="trivial">
    <source trigger="firstSight" of="edible"/>
    <feeling is="delighted"/>
  </thought>
  <thought id="aha" label="Aha" importance="normal">
    <source trigger="recipeLearned"/>
    <feeling is="delighted"/>
  </thought>
)");
		const auto place = [&harness](const char* defName, glm::vec2 where) {
			const EntityID thing = harness.world.createEntity();
			ecs::setPosition(harness.world, thing, ecs::playFramePoint(where));
			harness.world.addComponent<Appearance>(thing, Appearance{.defName = defName});
		};

		// The landing look learns the stick by the landing site, and creates nothing.
		place("Stick", {1.0F, 0.0F});
		harness.vision->rememberArea(harness.colonist, ecs::playFramePoint(glm::vec2{0.0F, 0.0F}), 2.0F);
		harness.world.update(0.0F);
		EXPECT_TRUE(harness.arrivals.empty());

		// Later sights: a named kind is a first sight about the kind, an unnamed one is none.
		place("Berry", {5.0F, 0.0F});
		place("Test_Thought_Unnamed", {6.0F, 0.0F});
		harness.world.update(0.0F);
		harness.world.update(0.0F);
		EXPECT_EQ(harness.count("noticed"), 1);
		EXPECT_EQ(harness.count("noticed_food"), 1);
		EXPECT_EQ(harness.count("aha"), 1) << "the berry was the recipe's last unknown input";
		EXPECT_EQ(harness.arrivals.size(), 3U);

		const Thoughts* held = harness.world.getComponent<Thoughts>(harness.colonist);
		ASSERT_NE(held, nullptr);
		const Thoughts& thoughts = *held;
		const auto		noticed = std::ranges::find(thoughts.record, harness.rules.type("noticed"), &Thought::eventType);
		ASSERT_NE(noticed, thoughts.record.end());
		EXPECT_EQ(noticed->subject.kind, ThoughtSubjectKind::Kind);
		ASSERT_TRUE(noticed->subjectName.has_value());
		EXPECT_EQ(thoughts.subjectNames[*noticed->subjectName], "Berry");
		const auto aha = std::ranges::find(thoughts.record, harness.rules.type("aha"), &Thought::eventType);
		ASSERT_NE(aha, thoughts.record.end());
		EXPECT_EQ(aha->subject.definition, registry.getDefNameId("Stick")) << "a recipe learned is about what it makes";

		assets::RecipeRegistry::Get().clear();
		registry.clearDefinitions();
	}

} // namespace ecs::test
