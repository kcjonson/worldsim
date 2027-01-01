// Tests for Build and Deconstruct construction actions in ActionSystem.
// Covers the pure work-rate helper, skill-scaled workDone advancement, clamping at the work
// bound, phase transition to Complete, progress() reflection, and the completion callbacks.

#include "ActionSystem.h"
#include <construction/ConstructionPoints.test.h>
#include "ChainWiring.test.h"
#include "ConstructionSystem.h"
#include "MarkSystem.h"
#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../ItemCounts.test.h"
#include "../ShippedConfig.test.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/PlayerControlled.h"
#include "../components/Skills.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Location.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallSides.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <filesystem>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/NearPlaces.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs::test {

	// =============================================================================
	// constructionWorkRate (pure helper)
	// =============================================================================

	TEST(ConstructionWorkRateTest, UntrainedBuilderStillWorks) {
		// A level-0 colonist makes progress at the base rate (not zero), 10 work units a game minute.
		EXPECT_FLOAT_EQ(constructionWorkRate(0.0F), 10.0F / 60.0F);
	}

	TEST(ConstructionWorkRateTest, RateScalesWithSkill) {
		// Higher skill builds faster: base * (1 + 0.08 * level).
		EXPECT_FLOAT_EQ(constructionWorkRate(10.0F), constructionWorkRate(0.0F) * 1.8F);
		EXPECT_FLOAT_EQ(constructionWorkRate(20.0F), constructionWorkRate(0.0F) * 2.6F);
	}

	TEST(ConstructionWorkRateTest, MidSkillFasterThanUntrained) {
		EXPECT_GT(constructionWorkRate(10.0F), constructionWorkRate(0.0F));
		EXPECT_GT(constructionWorkRate(20.0F), constructionWorkRate(10.0F));
	}

	TEST(ConstructionWorkRateTest, SkillClampedToValidRange) {
		// Out-of-range skill is clamped, never producing a negative or runaway rate.
		EXPECT_FLOAT_EQ(constructionWorkRate(-5.0F), constructionWorkRate(0.0F));
		EXPECT_FLOAT_EQ(constructionWorkRate(99.0F), constructionWorkRate(20.0F));
	}

	// =============================================================================
	// Integration: Build/Deconstruct through ActionSystem
	// =============================================================================

	class BuildActionSystemTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			world = std::make_unique<World>();
			world->registerSystem<TimeSystem>(testPlanetClock());
			actionSystem = &world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		}

		void TearDown() override { world.reset(); }

		/// Create a builder colonist with the components ActionSystem's view requires, plus a
		/// Construction skill at the given level.
		EntityID createBuilder(float constructionSkill, glm::vec2 position = {0.0F, 0.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + position);
			world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
			world->addComponent<Memory>(entity, Memory{});
			world->addComponent<Inventory>(entity, Inventory::createForColonist());
			world->addComponent<Task>(entity, Task{});
			world->addComponent<Action>(entity, Action{});
			Skills skills;
			skills.setLevel("Construction", constructionSkill);
			world->addComponent<Skills>(entity, skills);
			joinColony(*world, entity);
			return entity;
		}

		/// Create a blueprint entity ready to build (UnderConstruction) with the given workTotal.
		EntityID createBlueprint(float workTotal, glm::vec2 position = {0.0F, 0.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + position);
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::UnderConstruction;
			bp.workTotal = workTotal;
			bp.workDone = 0.0F;
			world->addComponent<StructureBlueprint>(entity, bp);
			return entity;
		}

		/// The shipped chains wired into the world's ActionSystem, once.
		void wireShippedChains() {
			if (chains.evaluator == nullptr) {
				chains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
				);
				ASSERT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
				ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), chains);
			}
		}

		/// The blueprint as a chain's option target, where it stands.
		ChainTarget structureTarget(EntityID blueprint) {
			ChainTarget structure;
			structure.identity = EntityKey{blueprint};
			structure.position = world->getComponent<Location>(blueprint)->point;
			structure.goal = structure.position;
			return structure;
		}

		/// Start the shipped build chain on a builder, as the decision's build option starts it with a place to work the
		/// blueprint from (a spot of no foundation, so no claim): at work where he stands, or, `walking`, on his way to
		/// the blueprint's own place.
		void startBuild(EntityID builder, EntityID blueprint, bool walking = false) {
			wireShippedChains();
			ChainTarget place;
			place.identity = PointPlace{};
			place.position = walking ? world->getComponent<Location>(blueprint)->point : world->getComponent<Location>(builder)->point;
			place.goal = place.position;
			ASSERT_EQ(
				ecs::testing::startChainAt(
					*world, ecs::testing::shippedEntries(), builder, "build", walking ? 0 : 1,
					{.source = place,
					 .destination = structureTarget(blueprint),
					 .entryKind = ChainEntryKind::Work,
					 .work = ecs::testing::shippedEntries().findWork("build")}
				),
				ChainRun::Running
			);
		}

		/// Start the shipped deconstruct chain on a builder standing at the blueprint, as the decision's teardown
		/// option starts it: the structure, ordered down, is the option's destination.
		void startDeconstruct(EntityID builder, EntityID blueprint) {
			wireShippedChains();
			world->getComponent<StructureBlueprint>(blueprint)->demolishing = true;
			ASSERT_EQ(
				ecs::testing::startChainAt(
					*world, ecs::testing::shippedEntries(), builder, "deconstruct", 0,
					{.destination = structureTarget(blueprint),
					 .entryKind = ChainEntryKind::Work,
					 .work = ecs::testing::shippedEntries().findWork("deconstruct")}
				),
				ChainRun::Running
			);
		}

		ecs::testing::WiredChains chains;
		std::unique_ptr<World>	  world;
		ActionSystem*			  actionSystem = nullptr;
	};

	// The build action a chain starts is the shipped entry's, non-interruptable, at its blueprint, counting its work up
	// at the builder's skill.
	TEST_F(BuildActionSystemTest, BuildActionCreation) {
		auto builder = createBuilder(5.0F, {3.0F, 4.0F});
		auto blueprint = createBlueprint(100.0F, {3.0F, 4.0F});
		startBuild(builder, blueprint);
		world->update(0.0F);

		const auto& action = *world->getComponent<Action>(builder);
		EXPECT_TRUE(ecs::testing::isPerforming(action, "build"));
		EXPECT_TRUE(action.interruptable);
		EXPECT_TRUE(isNear(action.targetPosition, glm::vec2(3.0F, 4.0F)));

		ASSERT_TRUE(action.hasWorkedBlueprint());
		const auto& worked = action.workedBlueprint();
		EXPECT_EQ(worked.targetEntityId, blueprint);
		EXPECT_FLOAT_EQ(worked.skillLevel, 5.0F);
		EXPECT_FALSE(std::get<WorkRow>(action.values->effects[action.values->boundRow]).down);
	}

	// The deconstruct action a chain starts is the shipped entry's, counting the work of its structure down at the
	// builder's skill.
	TEST_F(BuildActionSystemTest, DeconstructActionCreation) {
		auto builder = createBuilder(12.0F);
		auto blueprint = createBlueprint(100.0F);
		world->getComponent<StructureBlueprint>(blueprint)->workDone = 50.0F;
		startDeconstruct(builder, blueprint);
		world->update(0.0F);

		const auto& action = *world->getComponent<Action>(builder);
		EXPECT_TRUE(ecs::testing::isPerforming(action, "deconstruct"));
		ASSERT_TRUE(action.hasWorkedBlueprint());
		const auto& worked = action.workedBlueprint();
		EXPECT_EQ(worked.targetEntityId, blueprint);
		EXPECT_FLOAT_EQ(worked.skillLevel, 12.0F);
		EXPECT_TRUE(std::get<WorkRow>(action.values->effects[action.values->boundRow]).down);
	}

	// A teardown started in a paused game has taken nothing off: it has not begun, its order can still be withdrawn, and
	// the next tick clears the action with the structure keeping every bit of its work.
	TEST_F(BuildActionSystemTest, ATeardownStartedWhilePausedCanBeWithdrawnAndTakesNothingDown) {
		auto& construction = world->registerSystem<ConstructionSystem>();
		auto  builder = createBuilder(5.0F);
		auto  blueprint = createBlueprint(100.0F);
		world->getComponent<StructureBlueprint>(blueprint)->phase = StructureBlueprint::BuildPhase::Complete;
		world->getComponent<StructureBlueprint>(blueprint)->workDone = 100.0F;
		startDeconstruct(builder, blueprint);
		world->update(0.0F);
		ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(builder), "deconstruct"));
		EXPECT_FALSE(world->getComponent<StructureBlueprint>(blueprint)->teardownBegun);

		ASSERT_TRUE(construction.withdrawDemolition(blueprint));
		world->update(1.0F);
		EXPECT_FALSE(ecs::testing::isPerforming(*world->getComponent<Action>(builder), "deconstruct"));
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(blueprint)->workDone, 100.0F);
		EXPECT_FALSE(world->getComponent<StructureBlueprint>(blueprint)->teardownBegun);
	}

	// Begun means work came off: the first tick with time in it.
	TEST_F(BuildActionSystemTest, ATeardownBeginsAtItsFirstWork) {
		auto builder = createBuilder(5.0F);
		auto blueprint = createBlueprint(100.0F);
		world->getComponent<StructureBlueprint>(blueprint)->workDone = 100.0F;
		startDeconstruct(builder, blueprint);
		world->update(0.0F);
		EXPECT_FALSE(world->getComponent<StructureBlueprint>(blueprint)->teardownBegun);
		world->update(0.1F);
		EXPECT_LT(world->getComponent<StructureBlueprint>(blueprint)->workDone, 100.0F);
		EXPECT_TRUE(world->getComponent<StructureBlueprint>(blueprint)->teardownBegun);
	}

	TEST_F(BuildActionSystemTest, StartsBuildActionOnArrival) {
		auto builder = createBuilder(0.0F);
		auto blueprint = createBlueprint(100.0F);
		startBuild(builder, blueprint);

		world->update(0.1F);

		auto* action = world->getComponent<Action>(builder);
		EXPECT_TRUE(ecs::testing::isPerforming(*action, "build"));
		EXPECT_TRUE(action->hasWorkedBlueprint());
	}

	TEST_F(BuildActionSystemTest, WorkAdvancesAtBaseRateForUntrained) {
		auto builder = createBuilder(0.0F);
		auto blueprint = createBlueprint(1000.0F);
		startBuild(builder, blueprint);

		// One real second at 1x is a game minute, which at the base rate of 10 a game minute advances workDone by 10.
		world->update(1.0F);

		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		EXPECT_FLOAT_EQ(bp->workDone, constructionWorkRate(0.0F) * kClockRate);
		EXPECT_FLOAT_EQ(bp->progress(), bp->workDone / 1000.0F);
	}

	TEST_F(BuildActionSystemTest, HigherSkillAdvancesFaster) {
		auto blueprintLow = createBlueprint(10000.0F);
		auto blueprintHigh = createBlueprint(10000.0F);
		auto novice = createBuilder(0.0F);
		auto master = createBuilder(20.0F);
		startBuild(novice, blueprintLow);
		startBuild(master, blueprintHigh);

		world->update(1.0F);

		auto* low = world->getComponent<StructureBlueprint>(blueprintLow);
		auto* high = world->getComponent<StructureBlueprint>(blueprintHigh);
		EXPECT_GT(high->workDone, low->workDone);
		EXPECT_FLOAT_EQ(low->workDone, constructionWorkRate(0.0F) * kClockRate);
		EXPECT_FLOAT_EQ(high->workDone, constructionWorkRate(20.0F) * kClockRate);
	}

	TEST_F(BuildActionSystemTest, WorkClampsAtWorkTotalAndCompletes) {
		auto builder = createBuilder(0.0F);
		auto blueprint = createBlueprint(15.0F); // base rate 10 a game minute -> done after 1.5 real seconds at 1x
		startBuild(builder, blueprint);

		world->update(0.1F); // start + first tick
		world->update(5.0F); // overshoot the work bound

		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		EXPECT_FLOAT_EQ(bp->workDone, 15.0F); // clamped, not overshot
		EXPECT_FLOAT_EQ(bp->progress(), 1.0F);
		EXPECT_EQ(bp->phase, StructureBlueprint::BuildPhase::Complete);
	}

	TEST_F(BuildActionSystemTest, MultipleSessionsAccumulate) {
		std::vector<ActionEvent> heard;
		actionSystem->addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });
		auto builder = createBuilder(0.0F);
		auto blueprint = createBlueprint(1000.0F);
		startBuild(builder, blueprint);
		world->update(1.0F);
		ASSERT_EQ(heard.size(), 1U);
		EXPECT_EQ(heard[0].moment, ActionMoment::Started);
		EXPECT_EQ(heard[0].action, ecs::testing::shippedEntries().findAction("build"));
		EXPECT_EQ(heard[0].aboutDefinition, 0U) << "a build is about no kind of thing";

		float afterFirst = world->getComponent<StructureBlueprint>(blueprint)->workDone;

		// Simulate the colonist leaving and a fresh build session later: clear action/task,
		// re-assign, and tick again. workDone must accumulate, not reset.
		world->getComponent<Action>(builder)->clear();
		startBuild(builder, blueprint);
		world->update(1.0F);

		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		EXPECT_GT(bp->workDone, afterFirst);
		EXPECT_FLOAT_EQ(bp->workDone, afterFirst * 2.0F);
		EXPECT_EQ(heard.size(), 1U) << "taking up a blueprint with work on it is no new start";
	}

	TEST_F(BuildActionSystemTest, FiresStructureCompletedCallbackOnce) {
		int		 callbackCount = 0;
		EntityID notified = 0;
		actionSystem->setStructureCompletedCallback([&](EntityID e) {
			++callbackCount;
			notified = e;
		});

		auto builder = createBuilder(0.0F);
		auto blueprint = createBlueprint(10.0F);
		startBuild(builder, blueprint);

		world->update(0.1F);
		world->update(2.0F); // complete

		EXPECT_EQ(callbackCount, 1);
		EXPECT_EQ(notified, blueprint);
	}

	TEST_F(BuildActionSystemTest, CompletionCallbackFiresOnceWithTwoConcurrentBuilders) {
		// Two builders working the same blueprint. When the structure flips Complete, exactly ONE
		// completion callback must fire: the redundant builder that arrives after the phase already
		// flipped Complete is treated as a no-op, not a second completion (no duplicate toast / world
		// version bump).
		int		 callbackCount = 0;
		EntityID notified = 0;
		actionSystem->setStructureCompletedCallback([&](EntityID e) {
			++callbackCount;
			notified = e;
		});

		auto blueprint = createBlueprint(10.0F); // base rate 10/s
		auto builderA = createBuilder(0.0F);
		auto builderB = createBuilder(0.0F);
		startBuild(builderA, blueprint);
		startBuild(builderB, blueprint);

		world->update(0.1F); // both start + first tick
		world->update(2.0F); // both overshoot the bound on the same update

		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		EXPECT_EQ(bp->phase, StructureBlueprint::BuildPhase::Complete);
		EXPECT_FLOAT_EQ(bp->workDone, 10.0F); // clamped, not double-overshot
		EXPECT_EQ(callbackCount, 1) << "redundant second builder must not re-fire completion";
		EXPECT_EQ(notified, blueprint);

		// A further tick with both still assigned (the redundant-builder path) must not fire again.
		startBuild(builderA, blueprint);
		startBuild(builderB, blueprint);
		world->update(1.0F);
		EXPECT_EQ(callbackCount, 1) << "no completion callback once already Complete";
	}

	TEST_F(BuildActionSystemTest, DoesNotStartBuildWhenNotUnderConstruction) {
		auto builder = createBuilder(0.0F);
		auto blueprint = createBlueprint(100.0F);
		world->getComponent<StructureBlueprint>(blueprint)->phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
		startBuild(builder, blueprint);

		world->update(0.5F);

		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		EXPECT_FLOAT_EQ(bp->workDone, 0.0F); // no progress on a not-ready blueprint
	}

	TEST_F(BuildActionSystemTest, BuilderMidActionStopsWhenSiteOrderedDemolished) {
		auto builder = createBuilder(0.0F);
		auto blueprint = createBlueprint(1000.0F);
		startBuild(builder, blueprint);
		const Inventory inventoryBefore = *world->getComponent<Inventory>(builder);

		world->update(1.0F);
		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		const float workAtOrder = bp->workDone;
		ASSERT_GT(workAtOrder, 0.0F);
		ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(builder), "build"));

		bp->demolishing = true;
		world->update(1.0F);

		EXPECT_FLOAT_EQ(bp->workDone, workAtOrder) << "no build work once the site is ordered demolished";
		EXPECT_FALSE(world->getComponent<Action>(builder)->isActive());

		world->update(1.0F);
		EXPECT_FLOAT_EQ(bp->workDone, workAtOrder);
		EXPECT_FALSE(world->getComponent<Task>(builder)->isActive()) << "the build task ends so the colonist decides again";
		EXPECT_EQ(world->getComponent<Inventory>(builder)->items.size(), inventoryBefore.items.size());
	}

	TEST_F(BuildActionSystemTest, DemolishOrderInCompletingTickPreventsCompletion) {
		int callbackCount = 0;
		actionSystem->setStructureCompletedCallback([&](EntityID) { ++callbackCount; });

		auto builder = createBuilder(0.0F);
		auto blueprint = createBlueprint(15.0F);
		startBuild(builder, blueprint);
		world->update(1.0F); // 10 of 15

		// The order lands before the tick whose work would reach the bound.
		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		bp->demolishing = true;
		world->update(1.0F);

		EXPECT_FLOAT_EQ(bp->workDone, 10.0F);
		EXPECT_EQ(bp->phase, StructureBlueprint::BuildPhase::UnderConstruction);
		EXPECT_EQ(callbackCount, 0) << "a site ordered demolished never completes";
	}

	TEST_F(BuildActionSystemTest, WalkingBuilderDoesNotStartOnDemolishedSite) {
		auto builder = createBuilder(0.0F, {5.0F, 0.0F});
		auto blueprint = createBlueprint(1000.0F);
		startBuild(builder, blueprint, true);
		ASSERT_EQ(world->getComponent<Task>(builder)->state, TaskState::Moving);
		world->update(0.1F);
		ASSERT_FALSE(world->getComponent<Action>(builder)->isActive()) << "still walking";

		world->getComponent<StructureBlueprint>(blueprint)->demolishing = true;
		ecs::setPosition(*world, builder, fromLanding(0.0F, 0.0F));
		world->update(1.0F);

		EXPECT_FALSE(world->getComponent<Action>(builder)->isActive());
		EXPECT_FALSE(world->getComponent<Task>(builder)->isActive()) << "arriving ends the build task";
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(blueprint)->workDone, 0.0F);
	}

	TEST_F(BuildActionSystemTest, DeconstructCountsWorkDownAndCompletes) {
		int		 callbackCount = 0;
		EntityID notified = 0;
		actionSystem->setStructureDeconstructedCallback([&](EntityID e) {
			++callbackCount;
			notified = e;
		});

		auto  builder = createBuilder(0.0F);
		auto  blueprint = createBlueprint(20.0F);
		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		bp->phase = StructureBlueprint::BuildPhase::Complete;
		bp->workDone = 20.0F; // a fully built structure being torn down
		startDeconstruct(builder, blueprint);

		world->update(1.0F); // 10 units removed
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(blueprint)->workDone, 10.0F);

		world->update(5.0F); // finish teardown
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(blueprint)->workDone, 0.0F);
		EXPECT_EQ(callbackCount, 1);
		EXPECT_EQ(notified, blueprint);
	}

	// The first colonist to tear down a half-built site starts the teardown, though the build was never
	// finished; one taking the teardown up again does not, and the last of it finishes once.
	TEST_F(BuildActionSystemTest, FreshDeconstructOfHalfBuiltSiteStartsOnce) {
		std::vector<ActionEvent> heard;
		actionSystem->addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });
		auto  builder = createBuilder(0.0F);
		auto  blueprint = createBlueprint(100.0F);
		auto* halfBuilt = world->getComponent<StructureBlueprint>(blueprint);
		halfBuilt->workDone = 50.0F;
		halfBuilt->demolishing = true;
		startDeconstruct(builder, blueprint);

		world->update(1.0F);
		ASSERT_EQ(heard.size(), 1U);
		EXPECT_EQ(heard[0].action, ecs::testing::shippedEntries().findAction("deconstruct"));
		EXPECT_EQ(heard[0].moment, ActionMoment::Started);

		world->getComponent<Action>(builder)->clear();
		startDeconstruct(builder, blueprint);
		world->update(1.0F);
		EXPECT_EQ(heard.size(), 1U) << "resuming the teardown is no new start";

		world->update(10.0F);
		ASSERT_EQ(heard.size(), 2U);
		EXPECT_EQ(heard[1].moment, ActionMoment::Finished);
	}

	// A BUILT structure's salvage is dropped at tear-down COMPLETION, not at the demolish-order
	// tick. The drop itself is PlacementSystem's job (dropPiles), but it reads the
	// blueprint's delivered[] inside the structure-deconstructed callback. This test pins the
	// engine-side contract that makes that possible: when the Deconstruct WORK completes, the
	// callback fires exactly once and delivered[] is still intact at that moment, so refundPercent%
	// of the manifest is computable THEN (the salvage timing the GameScene hook depends on). No
	// salvage is computed mid-teardown -- only once, at completion.
	TEST_F(BuildActionSystemTest, DeconstructSalvagesRefundPercentAtCompletion) {
		constexpr float kRefundPercent = 50.0F;

		// Model the GameScene salvage: read delivered[] in the callback and compute refundPercent%.
		std::vector<std::pair<std::string, uint32_t>> salvaged;
		int											callbackCount = 0;
		actionSystem->setStructureDeconstructedCallback([&](EntityID e) {
			++callbackCount;
			const auto* bp = world->getComponent<StructureBlueprint>(e);
			ASSERT_NE(bp, nullptr) << "the entity is still alive when the callback fires";
			for (const auto& [defName, qty] : bp->delivered) {
				const auto salvageQty =
					static_cast<uint32_t>(static_cast<float>(qty) * kRefundPercent / 100.0F);
				if (salvageQty > 0) {
					salvaged.emplace_back(defName, salvageQty);
				}
			}
		});

		auto  builder = createBuilder(0.0F);
		auto  blueprint = createBlueprint(20.0F);
		auto* bp = world->getComponent<StructureBlueprint>(blueprint);
		bp->phase = StructureBlueprint::BuildPhase::Complete;
		bp->workDone = 20.0F;				// a fully built structure being torn down
		bp->delivered = {{"Wood", 30}};		// built: delivered == required, the salvage source
		startDeconstruct(builder, blueprint);

		world->update(1.0F); // 10 of 20 removed: mid-teardown, NOT complete
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(blueprint)->workDone, 10.0F);
		EXPECT_EQ(callbackCount, 0) << "no salvage until the tear-down work completes";
		EXPECT_TRUE(salvaged.empty());

		world->update(5.0F); // finish teardown
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(blueprint)->workDone, 0.0F);

		// Completion fired the callback once; delivered[] was intact, so refundPercent 50 of 30
		// Wood = 15 salvaged THEN.
		EXPECT_EQ(callbackCount, 1) << "the salvage fires once, at tear-down completion";
		ASSERT_EQ(salvaged.size(), 1U) << "one salvaged material";
		EXPECT_EQ(salvaged.front().first, "Wood");
		EXPECT_EQ(salvaged.front().second, 15U) << "refundPercent 50 of 30 Wood = 15";
	}

	// A wall does not complete while a colonist the player controls stands in its band, nor while it would
	// shut in one of its builders or someone on the way out (building-construction: Walls / Lifecycle).
	class WallBandHoldTest : public BuildActionSystemTest {
	  protected:
		void SetUp() override {
			BuildActionSystemTest::SetUp();
			assets::ConstructionRegistry::Get().clear();
			const std::filesystem::path folder = test_support::repoRoot() / "assets" / "config" / "construction";
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load(folder.string()));
			actionSystem->setConstructionWorld(&construction);
		}
		void TearDown() override {
			BuildActionSystemTest::TearDown();
			assets::ConstructionRegistry::Get().clear();
		}

		// A Standard Wood wall (0.2 m) from `from` to `to` in meters, built or a blueprint.
		construction::SegmentId wall(glm::vec2 from, glm::vec2 to, bool built) {
			const auto result = construction.commitSegment(
				construction::test::landingFrame(), {static_cast<int64_t>(from.x * 1000.0F), static_cast<int64_t>(from.y * 1000.0F)},
				{static_cast<int64_t>(to.x * 1000.0F), static_cast<int64_t>(to.y * 1000.0F)}, "Wood", "Standard",
				construction::kInvalidFoundation, construction.version()
			);
			EXPECT_TRUE(result.ok());
			if (built) {
				construction.setSegmentState(result.id, construction::FoundationState::Built);
			}
			return result.id;
		}

		// The wall blueprint entity of `segment`, its work almost done, worked by a builder at `builderAt`.
		EntityID wallSite(construction::SegmentId segment, glm::vec2 builderAt = {2.0F, -0.6F}) {
			const EntityID blueprint = createBlueprint(10.0F);
			world->getComponent<StructureBlueprint>(blueprint)->workDone = 9.0F;
			world->addComponent<Structure>(blueprint, Structure{.kind = StructureKind::Wall, .graphId = segment});
			builder = createBuilder(0.0F, builderAt);
			startBuild(builder, blueprint);
			world->getComponent<Task>(builder)->targetPosition = kLanding + builderAt;
			return blueprint;
		}

		// The three built walls of the square (0, 0) to (4, 4) other than its north side, the wall from
		// (0, 0) to (4, 0) that closes it.
		construction::SegmentId closingWallOfASquare() {
			wall({4.0F, 0.0F}, {4.0F, 4.0F}, true);
			wall({4.0F, 4.0F}, {0.0F, 4.0F}, true);
			wall({0.0F, 4.0F}, {0.0F, 0.0F}, true);
			return wall({0.0F, 0.0F}, {4.0F, 0.0F}, false);
		}

		EntityID colonistAt(glm::vec2 position, bool playerControlled) {
			const EntityID colonist = world->createEntity();
			ecs::setPosition(*world, colonist, kLanding + position);
			world->addComponent<AgentRadius>(colonist, AgentRadius{});
			if (playerControlled) {
				world->addComponent<PlayerControlled>(colonist, PlayerControlled{});
			}
			return colonist;
		}

		// A 4 m square foundation, its west side at `west` mm, on clear ground with three planks still to come.
		EntityID waitingFoundation(int64_t west) {
			const auto placed = construction.commitFoundation(
				construction::test::landingFrame(), {{west, 0}, {west + 4000, 0}, {west + 4000, 4000}, {west, 4000}}, "Wood"
			);
			EXPECT_TRUE(placed.ok());
			const EntityID site = createBlueprint(10.0F, {static_cast<float>(west) / 1000.0F + 2.0F, 2.0F});
			world->addComponent<Structure>(site, Structure{.kind = StructureKind::Foundation, .graphId = placed.id});
			world->getComponent<StructureBlueprint>(site)->phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
			world->getComponent<StructureBlueprint>(site)->required = {{"Test_Plank", 3}};
			return site;
		}

		[[nodiscard]] StructureBlueprint::BuildPhase phaseOf(EntityID blueprint) {
			return world->getComponent<StructureBlueprint>(blueprint)->phase;
		}

		construction::ConstructionWorld construction;
		EntityID						builder = kInvalidEntity;
	};

	// A player-controlled colonist on the wall's line: the work reaches its end and the wall waits for as
	// long as he stands there, saying so once, moving nobody, and leaving its builder free to go; it
	// completes once he steps off.
	TEST_F(WallBandHoldTest, AWallWaitsForAPlayerControlledColonistInItsBandAndCompletesWhenHeLeaves) {
		int					  completions = 0;
		std::vector<EntityID> heldBy;
		actionSystem->setStructureCompletedCallback([&](EntityID) { ++completions; });
		actionSystem->setWallHeldCallback([&](EntityID, EntityID colonist) { heldBy.push_back(colonist); });
		const EntityID blueprint = wallSite(wall({0.0F, 0.0F}, {4.0F, 0.0F}, false));
		const EntityID standing = colonistAt({2.0F, 0.35F}, true); // 0.35 m off: his disc reaches the 0.1 m half-thickness
		const EntityID crossing = colonistAt({1.0F, 0.1F}, false);

		for (int tick = 0; tick < 20; ++tick) {
			world->update(0.5F);
		}
		const auto* site = world->getComponent<StructureBlueprint>(blueprint);
		EXPECT_FLOAT_EQ(site->workDone, site->workTotal) << "the work is done";
		EXPECT_EQ(site->phase, StructureBlueprint::BuildPhase::UnderConstruction) << "the wall is not";
		EXPECT_EQ(completions, 0);
		EXPECT_EQ(heldBy, std::vector<EntityID>{standing}) << "the hold is told once, naming who holds it";
		EXPECT_EQ(world->getComponent<ecs::Location>(standing)->point, kLanding + glm::vec2(2.0F, 0.35F)) << "a controlled colonist is the player's to move";
		EXPECT_EQ(world->getComponent<ecs::Location>(crossing)->point, kLanding + glm::vec2(1.0F, 0.1F)) << "nobody is moved while the wall waits";
		EXPECT_TRUE(world->getComponent<Action>(builder)->interruptable) << "waiting is no work to commit to";

		ecs::setPosition(*world, standing, fromLanding(2.0F, 0.45F));
		world->update(0.5F);
		EXPECT_EQ(site->phase, StructureBlueprint::BuildPhase::Complete);
		EXPECT_EQ(completions, 1);
		EXPECT_GT(world::offset(kLanding, world->getComponent<ecs::Location>(crossing)->point).y, 0.1F + 0.3F) << "the other colonist steps out, on his side, as it completes";
	}

	// Anyone else in the band steps out as the wall completes, to the outside of the room it closes.
	TEST_F(WallBandHoldTest, AColonistInTheBandOfAClosingWallStepsOutOfTheRoom) {
		const EntityID blueprint = wallSite(closingWallOfASquare());
		const EntityID inside = colonistAt({1.0F, 0.05F}, false); // on the room's side of the line
		const EntityID onLine = colonistAt({3.0F, 0.0F}, false);

		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete);
		const auto band = construction::wallBand(construction, world::Frame::at(kLanding), *construction.getSegment(world->getComponent<Structure>(blueprint)->graphId));
		for (const EntityID colonist : {inside, onLine}) {
			const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			EXPECT_LT(at.y, 0.0F) << "outside the room, which lies at y > 0";
			EXPECT_FALSE(band->overlaps(at, AgentRadius{}.radiusMeters));
		}
		EXPECT_NEAR(world::offset(kLanding, world->getComponent<ecs::Location>(inside)->point).x, 1.0F, kPlaceRoundingMeters) << "level with where he stood";
	}

	// A wall that closes nothing: a colonist in its band keeps the side he is on, and one exactly on its
	// line steps out to one side, either way clear of the band.
	TEST_F(WallBandHoldTest, AColonistInTheBandOfAWallThatClosesNothingKeepsHisSide) {
		const EntityID blueprint = wallSite(wall({0.0F, 0.0F}, {4.0F, 0.0F}, false));
		const EntityID above = colonistAt({1.0F, 0.2F}, false);
		const EntityID below = colonistAt({2.0F, -0.1F}, false);
		const EntityID onLine = colonistAt({3.0F, 0.0F}, false);

		world->update(0.5F);
		ASSERT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete);
		const auto band = construction::wallBand(construction, world::Frame::at(kLanding), *construction.getSegment(world->getComponent<Structure>(blueprint)->graphId));
		EXPECT_GT(world::offset(kLanding, world->getComponent<ecs::Location>(above)->point).y, 0.0F);
		EXPECT_LT(world::offset(kLanding, world->getComponent<ecs::Location>(below)->point).y, 0.0F);
		for (const EntityID colonist : {above, below, onLine}) {
			EXPECT_FALSE(band->overlaps(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), AgentRadius{}.radiusMeters));
		}
	}

	// In a paused game no time passes: a wall whose hold has just ended does not complete, and nobody is
	// moved, until time runs again.
	TEST_F(WallBandHoldTest, NothingCompletesOrMovesOnATickInWhichNoTimePasses) {
		const EntityID blueprint = wallSite(wall({0.0F, 0.0F}, {4.0F, 0.0F}, false));
		const EntityID standing = colonistAt({2.0F, 0.35F}, true);
		const EntityID crossing = colonistAt({1.0F, 0.1F}, false);
		world->update(0.5F);
		world->update(0.5F);
		ASSERT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::UnderConstruction);

		ecs::setPosition(*world, standing, fromLanding(2.0F, 2.0F));
		world->update(0.0F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::UnderConstruction);
		EXPECT_EQ(world->getComponent<ecs::Location>(crossing)->point, kLanding + glm::vec2(1.0F, 0.1F));

		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete);
	}

	// As a wall completes, the door waiting on it is on offer at the next update, not at ConstructionSystem's next poll;
	// a site the wall has nothing to do with waits for the poll.
	TEST_F(WallBandHoldTest, ADoorIsOnOfferTheUpdateAfterItsWallCompletes) {
		world->registerSystem<ConstructionSystem>().setConstructionWorld(&construction);
		actionSystem->setStructureCompletedCallback([&](EntityID site) {
			construction.setSegmentState(world->getComponent<Structure>(site)->graphId, construction::FoundationState::Built);
		});
		const auto doorOn = [&](construction::SegmentId segment) {
			const EntityID door = createBlueprint(10.0F);
			world->addComponent<Structure>(
				door, Structure{.kind = StructureKind::Opening, .graphId = construction.addOpening(segment, 0.5F, "Door", "Wood", "Regular")}
			);
			return door;
		};
		const construction::SegmentId segment = wall({0.0F, 0.0F}, {4.0F, 0.0F}, false);
		const EntityID				  door = doorOn(segment);
		const EntityID				  supplied = doorOn(wall({0.0F, 8.0F}, {4.0F, 8.0F}, true));
		world->getComponent<StructureBlueprint>(supplied)->required = {{"Wood", 3}};
		const auto statusOf = [](EntityID site) { return GoalTaskRegistry::Get().getGoalByDestination(site)->status; };
		for (int poll = 0; poll < 30; ++poll) {
			world->update(0.0F);
		}
		ASSERT_EQ(statusOf(door), GoalStatus::Blocked) << "its wall is not built";
		ASSERT_EQ(statusOf(supplied), GoalStatus::Blocked) << "its Wood is not in";

		const EntityID blueprint = wallSite(segment);
		world->getComponent<StructureBlueprint>(supplied)->recordDelivery("Wood", 3);
		world->update(0.5F);
		ASSERT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete);
		ASSERT_EQ(statusOf(door), GoalStatus::Blocked);
		world->update(0.0F);
		EXPECT_EQ(statusOf(door), GoalStatus::Available);
		EXPECT_EQ(statusOf(supplied), GoalStatus::Blocked) << "every site was gone over";
	}

	// So is a foundation as the last of its materials is put down on it.
	TEST_F(WallBandHoldTest, AFoundationIsOnOfferTheUpdateAfterItsLastMaterialIsDelivered) {
		assets::AssetDefinition plank;
		plank.defName = "Test_Plank";
		plank.capabilities.carryable = assets::CarryableCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(plank));
		auto& sites = world->registerSystem<ConstructionSystem>();
		sites.setConstructionWorld(&construction);
		const EntityID site = waitingFoundation(0);
		const EntityID other = waitingFoundation(20000);
		const auto statusOf = [](EntityID each) { return GoalTaskRegistry::Get().getGoalByDestination(each)->status; };
		for (int poll = 0; poll < 30; ++poll) {
			world->update(0.0F);
		}
		ASSERT_EQ(statusOf(site), GoalStatus::Blocked);

		const EntityID hauler = createBuilder(0.0F, {2.0F, 2.0F});
		addItem(*world->getComponent<Inventory>(hauler), "Test_Plank", 3);
		Action		put = Action::fromEntry(ecs::testing::shippedActions().of(ecs::testing::shippedEntries().findAction("deposit")));
		PutReceiver receiver;
		receiver.itemDefName = "Test_Plank";
		receiver.quantity = 3;
		receiver.receiverEntityId = static_cast<uint64_t>(site);
		put.targetPosition = fromLanding(2.0F, 2.0F);
		put.rowTarget = receiver;
		wireShippedChains();
		ASSERT_EQ(ecs::testing::startChainAt(*world, ecs::testing::shippedEntries(), hauler, "carry_in", 1), ChainRun::Running);
		*world->getComponent<Action>(hauler) = put;
		world->getComponent<StructureBlueprint>(other)->recordDelivery("Test_Plank", 3);
		for (int tick = 0; tick < 20 && !world->getComponent<StructureBlueprint>(site)->materialsComplete(); ++tick) {
			ASSERT_EQ(statusOf(site), GoalStatus::Blocked);
			world->update(0.5F);
		}
		ASSERT_TRUE(world->getComponent<StructureBlueprint>(site)->materialsComplete());
		ASSERT_EQ(statusOf(site), GoalStatus::Blocked) << "a poll came first";
		world->update(0.0F);
		EXPECT_EQ(statusOf(site), GoalStatus::Available);
		EXPECT_EQ(phaseOf(site), StructureBlueprint::BuildPhase::UnderConstruction);
		EXPECT_EQ(statusOf(other), GoalStatus::Blocked) << "every site was gone over";
		assets::AssetRegistry::Get().clearDefinitions();
	}

	// A site looked at between two polls is judged by what lies on it then, not by what the last poll saw.
	TEST_F(WallBandHoldTest, ALookBetweenPollsSeesWhatCameAndWentSinceThePoll) {
		for (const char* defName : {"Test_Plank", "Test_Stone", "Test_Shelf"}) {
			assets::AssetDefinition thing;
			thing.defName = defName;
			thing.capabilities.carryable = assets::CarryableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(thing));
		}
		auto& marks = world->registerSystem<MarkSystem>();
		marks.setEntries(&ecs::testing::shippedEntries());
		auto& sites = world->registerSystem<ConstructionSystem>();
		sites.setConstructionWorld(&construction);
		const EntityID pileLands = waitingFoundation(0);
		const EntityID crateLeaves = waitingFoundation(20000);
		const EntityID growsOntoAPile = waitingFoundation(40000);
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(22.0F, 2.0F));
		world->addComponent<Appearance>(crate, Appearance{"Test_Shelf"});
		world->addComponent<Packaged>(crate, Packaged{});
		for (int poll = 0; poll < 30; ++poll) {
			world->update(0.0F);
		}
		const auto marksOf = [&](EntityID site) { return marks.registry().regionMarkCount(site); };
		ASSERT_EQ(marksOf(pileLands), 0U);
		ASSERT_EQ(marksOf(crateLeaves), 1U);

		for (const glm::vec2 at : {glm::vec2{2.0F, 2.0F}, glm::vec2{46.0F, 2.0F}}) {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + at);
			world->addComponent<Appearance>(pile, Appearance{"Test_Stone"});
			makeLoosePile(*world, pile, assets::AssetRegistry::Get().getDefNameId("Test_Stone"), kLanding + at, 2);
		}
		ecs::setPosition(*world, crate, fromLanding(30.0F, 2.0F));
		for (const EntityID site : {pileLands, crateLeaves}) {
			world->getComponent<StructureBlueprint>(site)->recordDelivery("Test_Plank", 3);
			sites.materialsDelivered(site);
		}
		const geometry::Ring larger{{40000, 0}, {48000, 0}, {48000, 4000}, {40000, 4000}};
		ASSERT_EQ(
			construction.reshapeFoundation(world->getComponent<Structure>(growsOntoAPile)->graphId, construction::test::landingFrame(), larger),
			construction::CommitStatus::Ok
		);
		sites.followReshapedFoundation(growsOntoAPile);
		world->update(0.0F);
		EXPECT_EQ(phaseOf(pileLands), StructureBlueprint::BuildPhase::AwaitingMaterials) << "begun over a pile";
		EXPECT_EQ(marksOf(pileLands), 1U);
		EXPECT_EQ(phaseOf(crateLeaves), StructureBlueprint::BuildPhase::UnderConstruction) << "held by a crate that is gone";
		EXPECT_EQ(marksOf(growsOntoAPile), 1U);
		assets::AssetRegistry::Get().clearDefinitions();
	}

	// A builder the closing wall would shut in holds it: his whole job ends, so he decides again and goes to the
	// side it allows, and it completes once he works it from outside.
	TEST_F(WallBandHoldTest, AClosingWallWaitsForItsBuilderInsideTheRoom) {
		const EntityID blueprint = wallSite(closingWallOfASquare(), {2.0F, 0.6F});

		world->update(0.5F);
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::UnderConstruction);
		EXPECT_FALSE(world->getComponent<Action>(builder)->isActive());
		EXPECT_FALSE(world->getComponent<Task>(builder)->isActive()) << "his job ends so he decides again";

		ecs::setPosition(*world, builder, fromLanding(2.0F, -0.6F));
		startBuild(builder, blueprint);
		world->getComponent<Task>(builder)->targetPosition = fromLanding(2.0F, -0.6F);
		world->update(0.5F);
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete);
	}

	// Someone the closing wall would shut in who is on the way out (a task walking him outside) holds it
	// until he is out; someone staying inside (no task, or one whose point is inside) does not.
	TEST_F(WallBandHoldTest, AClosingWallWaitsForSomeoneOnTheWayOutButNotForSomeoneStaying) {
		const EntityID blueprint = wallSite(closingWallOfASquare());
		const EntityID idle = colonistAt({1.0F, 3.0F}, false);
		world->addComponent<Task>(idle, Task{.decideAtInterval = true});
		const EntityID eatingInside = colonistAt({3.0F, 3.0F}, false);
		Task eat;
		ASSERT_TRUE(ecs::testing::holdChain(eat, ecs::testing::shippedEntries(), "human/eat_a_meal"));
		eat.chain.frames[0].step = 2;
		eat.chain.entryKind = ChainEntryKind::Need;
		eat.chain.needs = ecs::testing::shippedNeeds().bitOf("hunger");
		eat.state = TaskState::Arrived;
		eat.targetPosition = fromLanding(3.0F, 3.0F);
		world->addComponent<Task>(eatingInside, eat);
		const EntityID leaving = colonistAt({2.0F, 1.0F}, false);
		Task walkOut;
		ASSERT_TRUE(ecs::testing::holdChain(walkOut, ecs::testing::shippedEntries(), "human/stroll"));
		walkOut.chain.entryKind = ChainEntryKind::Idle;
		walkOut.state = TaskState::Moving;
		walkOut.targetPosition = fromLanding(2.0F, -3.0F);
		world->addComponent<Task>(leaving, walkOut);

		world->update(0.5F);
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::UnderConstruction) << "it waits for the one leaving";
		EXPECT_EQ(world->getComponent<ecs::Location>(leaving)->point, kLanding + glm::vec2(2.0F, 1.0F)) << "nobody is moved while it waits";

		ecs::setPosition(*world, leaving, fromLanding(2.0F, -1.0F));
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete) << "those staying inside are not waited for";
	}

	// A wall already waiting, on a controlled colonist in its band, goes by the room's door as it is set now: locked, it is no
	// way out for the one leaving, and unlocked it is one again.
	TEST_F(WallBandHoldTest, AWaitingWallTakesUpItsRoomsDoorBeingLockedAndUnlocked) {
		const construction::SegmentId closing = closingWallOfASquare();
		const construction::OpeningId door = construction.addOpening(construction.segments().front().id, 0.5F, "Door", "Wood", "Regular");
		ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
		const EntityID blueprint = wallSite(closing);
		const EntityID standing = colonistAt({1.0F, 0.35F}, true);
		const EntityID leaving = colonistAt({2.0F, 1.0F}, false);
		Task		   walkOut;
		ASSERT_TRUE(ecs::testing::holdChain(walkOut, ecs::testing::shippedEntries(), "human/stroll"));
		walkOut.chain.entryKind = ChainEntryKind::Idle;
		walkOut.state = TaskState::Moving;
		walkOut.targetPosition = fromLanding(2.0F, -3.0F);
		world->addComponent<Task>(leaving, walkOut);
		for (int tick = 0; tick < 4; ++tick) {
			world->update(0.5F);
		}
		const auto* site = world->getComponent<StructureBlueprint>(blueprint);
		ASSERT_FLOAT_EQ(site->workDone, site->workTotal);
		ASSERT_EQ(site->phase, StructureBlueprint::BuildPhase::UnderConstruction) << "held by the one in its band";

		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::LockedClosed));
		ecs::setPosition(*world, standing, fromLanding(1.0F, 0.6F));
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::UnderConstruction) << "it would shut in the one leaving";

		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::Ordinary));
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete) << "he can leave by the door";
	}

	// Neither someone inside whose route out was found wanting, nor a builder of another wall whose route
	// there was, nor a colonist the player controls inside (out of the band), is waited for.
	TEST_F(WallBandHoldTest, AClosingWallDoesNotWaitForAFailedRouteOrAControlledColonistInside) {
		const EntityID blueprint = wallSite(closingWallOfASquare());
		const EntityID stuck = colonistAt({1.0F, 2.0F}, false);
		Task walkOut;
		ASSERT_TRUE(ecs::testing::holdChain(walkOut, ecs::testing::shippedEntries(), "human/stroll"));
		walkOut.chain.entryKind = ChainEntryKind::Idle;
		walkOut.state = TaskState::Moving;
		walkOut.navState = NavState::CantFindWayTo;
		walkOut.targetPosition = fromLanding(2.0F, -3.0F);
		world->addComponent<Task>(stuck, walkOut);
		const EntityID controlled = colonistAt({3.0F, 2.0F}, true);
		walkOut.navState = NavState::Traveling;
		world->addComponent<Task>(controlled, walkOut);
		const EntityID otherWall = createBlueprint(1000.0F);
		world->addComponent<Structure>(otherWall, Structure{.kind = StructureKind::Wall, .graphId = wall({1.0F, 1.0F}, {1.0F, 3.0F}, false)});
		const EntityID strandedBuilder = createBuilder(0.0F, {2.0F, 3.0F});
		startBuild(strandedBuilder, otherWall, true);
		world->getComponent<Task>(strandedBuilder)->navState = NavState::CantFindWayTo;

		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete);
	}

	// A builder of another wall, inside the room this one would close, holds it with his work left going:
	// that wall completes first and frees him.
	TEST_F(WallBandHoldTest, AClosingWallWaitsForABuilderOfAnotherWallInsideTheRoom) {
		const EntityID blueprint = wallSite(closingWallOfASquare());
		const EntityID otherWall = createBlueprint(1000.0F);
		world->addComponent<Structure>(otherWall, Structure{.kind = StructureKind::Wall, .graphId = wall({1.0F, 1.0F}, {1.0F, 3.0F}, false)});
		const EntityID otherBuilder = createBuilder(0.0F, {1.6F, 2.0F});
		startBuild(otherBuilder, otherWall);
		world->getComponent<Task>(otherBuilder)->targetPosition = fromLanding(1.6F, 2.0F);

		world->update(0.5F);
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::UnderConstruction);
		EXPECT_TRUE(world->getComponent<Action>(otherBuilder)->isActive()) << "his own work goes on";

		world->getComponent<StructureBlueprint>(otherWall)->phase = StructureBlueprint::BuildPhase::Complete;
		world->getComponent<Task>(otherBuilder)->clear();
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::UnderConstruction) << "he has yet to pick what he does next";
		world->getComponent<Task>(otherBuilder)->decideAtInterval = true;
		world->update(0.5F);
		EXPECT_EQ(phaseOf(blueprint), StructureBlueprint::BuildPhase::Complete) << "he found nothing to do, and stays";
	}

} // namespace ecs::test
