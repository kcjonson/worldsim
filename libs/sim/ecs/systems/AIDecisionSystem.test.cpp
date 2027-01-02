// Tests for AIDecisionSystem - Colonist autonomous decision making
// Tests tier-based priority, re-evaluation logic, wander behavior, memory dependency,
// and DecisionTrace generation for task queue display.

#include "AIDecisionSystem.h"
#include "ChainClaims.h"
#include "ColonyStock.h"
#include "CraftMaterials.h"
#include "../Ownership.h"
#include "../PlaceKeys.test.h"
#include "../UniqueItems.h"
#include <construction/BuildableGround.h>
#include <construction/ConstructionPoints.test.h>
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "../ColonyMembership.h"
#include "ConstructionSystem.h"
#include "CraftingGoalSystem.h"
#include "DoorSystem.h"
#include "MeshBand.test.h"
#include "MovementSystem.h"
#include "NavigationSystem.h"
#include "NeedsDecaySystem.h"
#include "OpenLand.test.h"
#include "PhysicsSystem.h"
#include "PlacedItemSystem.h"
#include "../NearPlaces.test.h"
#include "PlacedNothing.test.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "TimeSystem.h"
#include "UseRoom.h"
#include "VisionSystem.h"
#include "WallCollisionSystem.h"
#include "WallStandPoint.h"

#include "../ActionEntries.h"
#include "../ChainEntries.h"
#include "../FoodServices.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../ShippedConfig.test.h"
#include "../StorageChanges.h"
#include "../StoreOrDrop.h"
#include "../SyntheticEntries.test.h"
#include "../TakeApart.h"
#include "../WorkPriorities.h"
#include "../WorkRowStats.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/MemoryQueries.h"
#include "../components/Mood.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Packaged.h"
#include "../components/Needs.h"
#include "../components/PlayerControlled.h"
#include "../components/PlayerOrder.h"
#include "../components/Skills.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Location.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"

#include <ecs/EntityPosition.h>
#include <ecs/RouteMeters.test.h>
#include <queries/QueryEntries.test.h>
#include <queries/QueryEvaluator.h>

#include "assets/AssetRegistry.h"
#include "assets/PartsAsset.h"
#include "assets/ConstructionRegistry.h"
#include "assets/MoodConfig.h"
#include "assets/PriorityConfig.h"
#include "assets/RecipeDef.test.h"
#include "assets/RecipeRegistry.h"
#include "assets/placement/PlacementExecutor.h"

#include <construction/ConstructionWorld.h>
#include <construction/WallSides.h>

#include <world/Biome.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/GroundKeeper.h>
#include <world/globe/MadeUpGround.h>

#include <core/Vec2i64.h>

#include <cedar/utils/Log.h>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ticks/Tick.h>

#include "OpenLand.test.h"

using ecs::test::fromLanding;
using ecs::test::isNear;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr int kRouteAnswerTicks = 8;

		/// The next update's length in real seconds while `action` runs: up to 5 s for a fixed-duration action, so an 8-hour
		/// sleep is about a hundred updates instead of thousands of ticks; `tick` for any other. It lands on the action's end at
		/// 1x, the tests' normal speed; at another speed the last update overshoots, which completion clamps.
		[[nodiscard]] float stepThrough(const Action& action, float tick) {
			if (action.values == nullptr || action.values->bound != ActionBound::None) {
				return tick;
			}
			return std::clamp((action.duration - action.elapsed) / kClockRate, tick, 5.0F);
		}

		// Whether nav finds a route from `from` to `to`, ticking nav alone so nobody moves meanwhile.
		[[nodiscard]] bool routesTo(NavigationSystem& navSystem, glm::vec2 from, glm::vec2 to, const geometry::nav::BeliefFilter& belief = {}) {
			const ::nav::RouteTicket ticket = test::requestRouteMeters(navSystem, from, std::array{to}, 0.3F, belief);
			for (int i = 0; i < kRouteAnswerTicks; ++i) {
				if (const auto answer = navSystem.takeRouteAnswer(ticket)) {
					return answer->outcome == ::nav::RouteOutcome::Routed;
				}
				navSystem.update(1.0F / 60.0F);
				navSystem.endTick();
			}
			ADD_FAILURE() << "no answer in " << kRouteAnswerTicks << " ticks";
			navSystem.cancelRoute(ticket);
			return false;
		}

		// The Hunger option the eating chains are offered by, not the gather-food row.
		[[nodiscard]] bool isHungerNeedOption(const EvaluatedOption& option) {
			return option.needSlot == ecs::testing::shippedNeedSlot("hunger");
		}

		// The gather-food option: the eating behavior's idle row, by its chain.
		[[nodiscard]] bool isGatherFoodOption(const EvaluatedOption& option) {
			const assets::EntryLibrary& library = ecs::testing::shippedEntries();
			return option.chain.valid() && option.chain.index < library.chains.size() &&
				   library.chains[option.chain.index].id == "human/gather_food";
		}

		// The option is one of the shipped chain `chain`.
		[[nodiscard]] bool onChain(const EvaluatedOption& option, std::string_view chain) {
			return option.chain == ecs::testing::shippedEntries().findChain(std::string(chain));
		}

		// The trace's option on the shipped pull chain, or nullptr.
		[[nodiscard]] const EvaluatedOption* findPullOption(const DecisionTrace& trace) {
			const auto pull = std::ranges::find_if(trace.options, [](const EvaluatedOption& option) { return onChain(option, "haul_from_container"); });
			return pull != trace.options.end() ? &*pull : nullptr;
		}
	} // namespace

	// Test fixture for AIDecisionSystem tests
	class AIDecisionSystemTest : public ::testing::Test {
	  protected:
		[[nodiscard]] uint64_t storageRequestsRead() const { return world->getSystem<AIDecisionSystem>().storageRequestsRead; }

		void SetUp() override {
			// Create ECS world
			world = std::make_unique<World>();

			// Goals are global (singleton registry); clear so a Deconstruct goal from one test
			// can't leak into another.
			GoalTaskRegistry::Get().clear();

			// PriorityConfig is a singleton too: load the shipped tuning so the offers rank on the real
			// ladder regardless of what an earlier suite left in it.
			ASSERT_TRUE(loadShippedPriorityConfig());

			// Initialize AssetRegistry (singleton) - needed for capability lookups
			auto& registry = assets::AssetRegistry::Get();

			// Register Berry as edible entity for testing (unified entity/item model)
			assets::AssetDefinition berryDef;
			berryDef.defName = "Berry";
			berryDef.label = "Berry";
			berryDef.itemProperties = assets::ItemProperties{};
			berryDef.itemProperties->stackSize = 20;
			berryDef.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
			registry.registerTestDefinition(std::move(berryDef));

			auto& recipeRegistry = assets::RecipeRegistry::Get();
			world->registerSystem<TimeSystem>(testPlanetClock());
			world->registerSystem<AIDecisionSystem>(registry, recipeRegistry);
		}

		void TearDown() override {
			// Clean up test definitions
			assets::AssetRegistry::Get().clearDefinitions();
			assets::RecipeRegistry::Get().clear();
			GoalTaskRegistry::Get().clear();
			world.reset();
		}

		/// Create a colonist entity with all required components for AI decision making
		/// Note: Includes DecisionTrace which is required for the inventory-aware hunger path
		EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + position);
			world->addComponent<AgentRadius>(entity, AgentRadius{});
			world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
			world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
			world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
			world->addComponent<Memory>(entity, Memory{});
			world->addComponent<Inventory>(entity, Inventory::createForColonist());
			world->addComponent<Task>(entity, Task{});
			world->addComponent<DecisionTrace>(entity, DecisionTrace{});
			world->addComponent<SourceReachMemo>(entity, SourceReachMemo{});
			joinColony(*world, entity);
			return entity;
		}

		/// Get the decision trace for an entity
		DecisionTrace* getTrace(EntityID entity) { return world->getComponent<DecisionTrace>(entity); }

		/// Set a specific need value (0-100)
		void setNeedValue(EntityID entity, std::string_view need, float value) {
			auto* needs = world->getComponent<NeedsComponent>(entity);
			ASSERT_NE(needs, nullptr);
			needs->get(need).value = value;
		}

		/// Add a known entity to colonist's memory with specific capability
		/// Uses direct defNameId/capabilityMask to avoid AssetRegistry dependency
		void addKnownEntity(EntityID entity, glm::vec2 position, uint32_t defNameId, assets::CapabilityType capability) {
			auto* memory = world->getComponent<Memory>(entity);
			ASSERT_NE(memory, nullptr);
			// Create capability mask from single capability
			uint16_t capabilityMask = static_cast<uint16_t>(1U << static_cast<size_t>(capability));
			memory->rememberWorldEntity(kLanding + position, defNameId, capabilityMask);
		}

		/// Remember a shore point as VisionSystem does: water a colonist both drinks and washes at.
		void addKnownShore(EntityID entity, glm::vec2 position) {
			auto* memory = world->getComponent<Memory>(entity);
			ASSERT_NE(memory, nullptr);
			const auto shoreMask = static_cast<uint16_t>(
				(1U << static_cast<size_t>(assets::CapabilityType::Drinkable)) | (1U << static_cast<size_t>(assets::CapabilityType::Washable))
			);
			memory->rememberWorldEntity(kLanding + position, kWaterDefId, shoreMask);
		}

		/// Get the current task for an entity
		Task* getTask(EntityID entity) { return world->getComponent<Task>(entity); }

#ifdef DEVELOPMENT_BUILD
		/// Need-source candidates the need searches have asked to admit so far.
		uint64_t needSourceVisits() { return world->getSystem<AIDecisionSystem>().needSourceVisits; }

		uint64_t containerRoomsReadOut() { return world->getSystem<AIDecisionSystem>().m_storageContainerRooms.readOut; }
		uint64_t containerPrioritiesReadOut() { return world->getSystem<AIDecisionSystem>().m_storageContainerRooms.priorityReadOut; }

		/// Remaining needs the AI has worked out so far.
		uint64_t needsWorkedOut() { return world->getSystem<AIDecisionSystem>().m_needs.computed; }

		/// Times the storage container list has been built so far.
		uint64_t storageContainerListBuilds() { return world->getSystem<AIDecisionSystem>().storageContainerListBuilds; }
#endif

		/// An entity at `at` as a work chain's destination: a station a craft is switched to.
		ChainTarget stationAt(glm::vec2 at) {
			ChainTarget station;
			station.identity = EntityKey{world->createEntity()};
			ecs::setPosition(*world, station.entity(), kLanding + at);
			station.position = kLanding + at;
			station.goal = kLanding + at;
			return station;
		}

		/// The shipped chain `chain`, refused to `colonist` for `goalId` on builder spot `spot`, as a failed start of it
		/// there leaves it.
		void refuseSpot(EntityID colonist, std::string_view chain, uint64_t goalId, uint64_t spot) {
			auto& ai = world->getSystem<AIDecisionSystem>();
			ai.chainRefusals.push_back({
				.creature = colonist,
				.chain = ecs::testing::shippedEntries().findChain(std::string(chain)).index,
				.goalId = goalId,
				.kind = ChainTarget::Kind::Place,
				.target = {.identity = SpotIndex{static_cast<uint32_t>(spot)}},
				.until = ai.m_tick + AIDecisionSystem::kChainRefusalTicks,
			});
		}

		/// Drive the private chain-interruption handler directly for a switch to the shipped work entry `work` on
		/// `destination`, offered as the decision offers it. This fixture is a friend of AIDecisionSystem (derived fixtures
		/// are not), so the seam lives here.
		void callHandleChainInterruptionForWork(
			EntityID entity, Task& task, Inventory& inventory, const Location& location, std::string_view work, const ChainTarget& destination
		) {
			auto&							   ai = world->getSystem<AIDecisionSystem>();
			const assets::EntryLibrary&		   entries = ecs::testing::shippedEntries();
			const assets::EntryHandle<assets::WorkEntry> entry = entries.findWork(std::string(work));
			ai.chainOffers.clear();
			ai.chainOffers.push_back(
				{.chain = entries.work[entry.index].chain.handle, .kind = ChainEntryKind::Work, .work = entry, .destination = destination}
			);
			EvaluatedOption selected;
			selected.chainOffer = 0;
			ai.handleChainInterruption(entity, task, inventory, location.point, selected);
		}

		/// A region's mark of kind `kind` on the thing `defNameId` at `at`, shaped as MarkRegistry places one, its goal
		/// standing at `destination` under no root.
		uint64_t regionMark(uint32_t defNameId, glm::vec2 at, const char* kind, world::WorldPoint destination) {
			GoalTask mark;
			mark.type = GoalType::Marked;
			mark.owner = GoalOwner::MarkRegistry;
			mark.destinationPosition = destination;
			mark.marked = MarkedThing{
				.key = placeKey(kLanding + at, defNameId), .kind = ecs::testing::shippedEntries().findMark(kind), .region = EntityID{77}
			};
			mark.status = GoalStatus::Available;
			return GoalTaskRegistry::Get().createGoal(std::move(mark));
		}

		/// The memory keys, in rank order, of every candidate the shipped source query `query` keeps for `colonist` serving
		/// goal `goalId` with `item` (0 for a goal that names none), asked from where he stands.
		std::vector<PlaceKey> sourceKeys(EntityID colonist, uint64_t goalId, std::string_view query, uint32_t item) {
			const GoalTask*			 goal = GoalTaskRegistry::Get().getGoal(goalId);
			const queries::QueryGoal asked = queryGoalOf(*world, assets::AssetRegistry::Get(), nullptr, *goal, item, false);
			const queries::QueryResult result = shippedChains.evaluator->evaluate(
				{.query = ecs::testing::shippedEntries().findQuery(std::string(query)),
				 .creature = colonist,
				 .position = world->getComponent<Location>(colonist)->point,
				 .memory = world->getComponent<Memory>(colonist),
				 .alternates = 16,
				 .goal = &asked},
				{}
			);
			std::vector<PlaceKey> keys;
			for (const queries::QueryCandidate& candidate : result.ranked) {
				keys.push_back(std::get<PlaceKey>(candidate.identity));
			}
			return keys;
		}

		/// Nav's "no known way" answer to his task's route, as the decision takes it (failRoute).
		void failRouteOf(EntityID entity) {
			world->getSystem<AIDecisionSystem>().failRoute(
				entity, *getTask(entity), *world->getComponent<Memory>(entity), *getMovementTarget(entity),
				AIDecisionSystem::RouteFailure::NoKnownWay
			);
		}

		/// The AI update count verdicts age on, as failRoute stamps them.
		std::uint64_t aiTick() { return world->getSystem<AIDecisionSystem>().m_tick; }

		/// The AI's re-decide period, which a deferred route's re-ask also waits out.
		static constexpr float reEvalInterval() { return ticks::kSeconds * static_cast<float>(AIDecisionSystem::kReEvalInterval); }

		/// Get the movement target for an entity
		MovementTarget* getMovementTarget(EntityID entity) { return world->getComponent<MovementTarget>(entity); }

		/// Get the needs component for an entity
		NeedsComponent* getNeeds(EntityID entity) { return world->getComponent<NeedsComponent>(entity); }

		/// Build a storage container entity: StorageConfiguration (one rule for `item` at `priority` with the
		/// given min/max) + Inventory (createForStorage, pre-filled with `initialQty`) + Location +
		/// Appearance (defName `containerDef`, a registered Storage def so ColonyStorageKnowledge can key it).
		EntityID makeStorageContainer(
			glm::vec2 pos, const std::string& containerDef, const std::string& item, ecs::StoragePriority priority,
			uint32_t initialQty = 0, uint32_t minAmount = 0, uint32_t maxAmount = 0
		) {
			auto container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + pos);
			world->addComponent<Appearance>(container, Appearance{containerDef, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});

			auto inv = Inventory::createForStorage();
			if (initialQty > 0) {
				addItem(inv, item, initialQty);
			}
			world->addComponent<Inventory>(container, std::move(inv));

			ecs::StorageConfiguration config;
			config.setRule(ecs::StorageRule{
				.defName = item,
				.category = assets::ItemCategory::RawMaterial,
				.priority = priority,
				.minAmount = minAmount,
				.maxAmount = maxAmount,
			});
			world->addComponent<ecs::StorageConfiguration>(container, std::move(config));
			return container;
		}

		/// Create the ordinary umbrella Haul goal (StorageGoalSystem-owned) that a storage
		/// container raises when it wants items. This is the goal whose evaluation runs the pull scan.
		uint64_t makeUmbrellaGoal(EntityID destinationContainer, glm::vec2 destPos, uint32_t itemDefNameId) {
			GoalTask haul;
			haul.type = GoalType::Haul;
			haul.owner = GoalOwner::StorageGoalSystem;
			haul.destinationEntity = destinationContainer;
			haul.destinationPosition = kLanding + destPos;
			haul.acceptedDefNameIds = {itemDefNameId};
			haul.status = GoalStatus::Available;
			return GoalTaskRegistry::Get().createGoal(std::move(haul));
		}

		/// A storage container at `pos` stocking `item` toward `minAmount`, its umbrella, and the stocking
		/// Harvest child StorageGoalSystem raises for it. Returns the Harvest goal's id.
		uint64_t makeStockingHarvest(glm::vec2 pos, const std::string& item, uint32_t minAmount = 10) {
			const uint32_t itemId = assets::AssetRegistry::Get().getDefNameId(item);
			const EntityID container = makeStorageContainer(pos, "StorageContainer", item, ecs::StoragePriority::Medium, 0, minAmount);
			GoalTask	   harvest;
			harvest.type = GoalType::Harvest;
			harvest.owner = GoalOwner::StorageGoalSystem;
			harvest.destinationEntity = container;
			harvest.destinationPosition = kLanding + pos;
			harvest.acceptedDefNameIds = {itemId};
			harvest.yieldDefNameId = itemId;
			harvest.parentGoalId = makeUmbrellaGoal(container, pos, itemId);
			harvest.status = GoalStatus::Available;
			return GoalTaskRegistry::Get().createGoal(std::move(harvest));
		}

		/// Queue a job at `station` whose recipe needs `count` of `item`, with an empty store, so the
		/// station's Craft root needs them.
		void makeStationNeed(EntityID station, const std::string& item, uint32_t count) {
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_Need_" + item;
			recipe.label = recipe.defName;
			recipe.inputs.push_back({item, count});
			recipe.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			world->addComponent<WorkQueue>(station).addJob(recipe.defName, 1);
			world->addComponent<Inventory>(station, Inventory::createForStorage());
		}

		/// The station's craft goal, waiting on its materials, as the crafting goal system makes it for a station with a
		/// job.
		uint64_t craftGoalAt(EntityID station) {
			GoalTask craft;
			craft.type = GoalType::Craft;
			craft.owner = GoalOwner::CraftingGoalSystem;
			craft.destinationEntity = station;
			craft.destinationPosition = kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(station)->point));
			craft.status = GoalStatus::Blocked;
			return GoalTaskRegistry::Get().createGoal(std::move(craft));
		}

		/// The shipped behaviors' chains wired into the decision, and into the ActionSystem when one is registered, as
		/// GameScene wires them. A colonist is offered its creature's chains once it is a Human (Appearance).
		void wireShippedChains() {
			shippedChains = ecs::testing::WiredChains::of(
				ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
			);
			ASSERT_TRUE(shippedChains.errors.empty()) << ::testing::PrintToString(shippedChains.errors);
			ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), shippedChains);
		}

		/// A colonist made a Human (its Appearance, and an Action), offered the shipped chains, as a need a chain meets asks:
		/// the ActionSystem that starts them is registered and the chains wired once.
		void makeHuman(EntityID colonist) {
			if (world->tryGetSystem<ActionSystem>() == nullptr) {
				world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			}
			if (shippedChains.evaluator == nullptr) {
				wireShippedChains();
			}
			world->addComponent<Appearance>(colonist, Appearance{"Human"});
			if (world->getComponent<Action>(colonist) == nullptr) {
				world->addComponent<Action>(colonist, Action{});
			}
		}

		/// createColonist made a Human (makeHuman).
		EntityID createHuman(glm::vec2 position = {0.0F, 0.0F}) {
			const EntityID colonist = createColonist(position);
			makeHuman(colonist);
			return colonist;
		}

		/// A route answer picked his task's source choice `index`, as the answer's handling moves to it.
		bool moveToSourceChoice(EntityID colonist, std::uint8_t index) {
			return world->getSystem<AIDecisionSystem>().moveChainTarget(colonist, *getTask(colonist), index);
		}

		/// He runs the shipped chain `chain`.
		[[nodiscard]] bool running(EntityID colonist, std::string_view chain) {
			return ecs::testing::isRunning(ecs::testing::shippedEntries(), *getTask(colonist), chain);
		}

		/// He wanders: the shipped idling behavior's idle row runs.
		[[nodiscard]] bool wandering(EntityID colonist) { return running(colonist, "human/stroll"); }

		/// He decides on a stroll, by the idle chain `chain`, and is at its end at once; how far off that was.
		float strollAt(EntityID colonist, std::string_view chain = "human/stroll") {
			world->update(0.016F);
			EXPECT_TRUE(running(colonist, chain));
			Task&					task = *getTask(colonist);
			const world::WorldPoint from = world->getComponent<Location>(colonist)->point;
			const world::WorldPoint to = task.targetPosition;
			setPosition(*world, colonist, to);
			task.state = TaskState::Arrived;
			world->update(0.016F);
			return glm::length(world::offset(from, to));
		}

		/// The wander option of a trace, by its chain.
		[[nodiscard]] static bool isWanderOption(const EvaluatedOption& option) {
			const assets::EntryLibrary& library = ecs::testing::shippedEntries();
			return option.chain.valid() && option.chain.index < library.chains.size() &&
				   library.chains[option.chain.index].id == "human/stroll";
		}

		/// He performs the action entry `action`.
		[[nodiscard]] bool performing(EntityID colonist, std::string_view action) {
			return ecs::testing::isPerforming(*world->getComponent<Action>(colonist), action);
		}

		/// The shipped chain `chain` refused on the remembered thing `key` for `colonist`, as a failed start leaves it, for
		/// as long as the test runs.
		void refuseShippedChain(EntityID colonist, std::string_view chain, PlaceKey key) {
			world->getSystem<AIDecisionSystem>().chainRefusals.push_back({
				.creature = colonist,
				.chain = ecs::testing::shippedEntries().findChain(std::string(chain)).index,
				.kind = ChainTarget::Kind::Thing,
				.target = {.identity = key},
				.until = std::numeric_limits<uint64_t>::max(),
			});
		}

		// The decision holds the shipped chains, so they go after the world.
		ecs::testing::WiredChains shippedChains;

		std::unique_ptr<World> world;

		// Test defNameIds (arbitrary unique values for testing)
		static constexpr uint32_t kBerryBushDefId = 1001;
		static constexpr uint32_t kWaterDefId = 1002;
		static constexpr uint32_t kBedDefId = 1003;
		static constexpr uint32_t kToiletDefId = 1004;
	};

	// =============================================================================
	// Basic Behavior Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, WandersWhenAllNeedsSatisfied) {
		auto colonist = createHuman({0.0F, 0.0F});

		// All needs at 100% (fully satisfied)
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		// Run update
		world->update(0.016F);

		// Should assign wander task
		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(wandering(colonist));
		EXPECT_EQ(task->state, TaskState::Moving);
		EXPECT_FALSE(task->reason.empty());

		// Movement target should be active
		auto* movementTarget = getMovementTarget(colonist);
		ASSERT_NE(movementTarget, nullptr);
		EXPECT_TRUE(movementTarget->active);
	}

	TEST_F(AIDecisionSystemTest, NoTaskAssignedWithoutRequiredComponents) {
		// Create entity with only Location (missing other components)
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, fromLanding(0.0F, 0.0F));

		// Update should not crash and should not affect partial entity
		EXPECT_NO_THROW(world->update(0.016F));
	}

	namespace {
		struct MissingComponentWarnings {
			int count = 0;
			static void sink(void* context, const cedar::LogRecord& record) {
				if (record.level == cedar::LogLevel::Warning && std::strstr(record.message, "never decides anything") != nullptr) {
					++static_cast<MissingComponentWarnings*>(context)->count;
				}
			}
		};
		struct SinkGuard {
			explicit SinkGuard(MissingComponentWarnings& warnings) { cedar::Logger::setSink(&MissingComponentWarnings::sink, &warnings); }
			~SinkGuard() { cedar::Logger::setSink(nullptr, nullptr); }
		};
	} // namespace

	TEST_F(AIDecisionSystemTest, ColonistMissingDecisionComponentsWarnsOnceAndCompleteOneStillDecides) {
		auto noMemo = createColonist({0.0F, 0.0F});
		world->removeComponent<SourceReachMemo>(noMemo);
		auto noTrace = createColonist({1.0F, 0.0F});
		world->removeComponent<DecisionTrace>(noTrace);
		auto complete = createHuman({2.0F, 0.0F});

		MissingComponentWarnings warnings;
		{
			const SinkGuard guard(warnings);
			for (int i = 0; i < 3; ++i) {
				EXPECT_NO_THROW(world->update(0.016F));
			}
		}

		EXPECT_FALSE(getTask(noMemo)->isActive());
		EXPECT_FALSE(getTask(noTrace)->isActive());
		EXPECT_TRUE(getTask(complete)->isActive());
#ifdef DEVELOPMENT_BUILD
		// One per broken colonist, none repeated over the three ticks.
		EXPECT_EQ(warnings.count, 2);
#endif
	}

	// =============================================================================
	// Tier Priority Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, CriticalNeedTakesPriorityOverActionable) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Give colonist berries in inventory so hunger has a valid fulfillment path
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Berry", 3);

		// Add known water source (for thirst)
		addKnownEntity(colonist, {10.0F, 10.0F}, kWaterDefId, assets::CapabilityType::Drinkable);

		// Hunger at CRITICAL level (5%), Thirst at actionable level (40%)
		setNeedValue(colonist, "hunger", 5.0F);	 // Critical
		setNeedValue(colonist, "thirst", 40.0F); // Actionable
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(running(colonist, "human/eat_a_meal")); // Should prioritize critical hunger
		EXPECT_EQ(task->reason, "Eating carried food");
	}

	TEST_F(AIDecisionSystemTest, ActionableNeedTriggersMovement) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Add known water source - use Drinkable capability (simpler path without yield validation)
		glm::vec2 waterPosition = {8.0F, 3.0F};
		addKnownEntity(colonist, waterPosition, kWaterDefId, assets::CapabilityType::Drinkable);

		// Thirst at actionable level (40%)
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 40.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
		EXPECT_EQ(task->state, TaskState::Moving);

		// Target should be the water source position
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).x, waterPosition.x, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).y, waterPosition.y, ecs::test::kPlaceRoundingMeters);
	}

	TEST_F(AIDecisionSystemTest, MostUrgentNeedSelectedWhenMultipleActionable) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Add known entities for both needs - hunger uses Harvestable
		addKnownEntity(colonist, {5.0F, 0.0F}, kBerryBushDefId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, {0.0F, 5.0F}, kWaterDefId, assets::CapabilityType::Drinkable);

		// Thirst more urgent than hunger
		setNeedValue(colonist, "hunger", 45.0F);
		setNeedValue(colonist, "thirst", 30.0F); // Lower = more urgent
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(running(colonist, "common/drink_at_water")); // Should select most urgent
	}

	// =============================================================================
	// Ground Fallback Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, EnergyNeedUsesGroundFallback) {
		auto colonist = createHuman({5.0F, 5.0F});

		// No sleepable entities in memory - Energy should use ground fallback
		// Use a lower value to ensure it's actionable (different needs may have different thresholds)
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 20.0F); // Actionable (low enough to trigger)
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(running(colonist, "human/sleep"));

		// Target should be current position (ground fallback)
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).x, 5.0F, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).y, 5.0F, ecs::test::kPlaceRoundingMeters);

		// Should immediately be in Arrived state (no movement needed)
		EXPECT_EQ(task->state, TaskState::Arrived);
		EXPECT_EQ(task->reason, "Energy at 20% (using ground)");
	}

	// No latrine known: the relief query draws 16 spots within 20 m of him and takes the best, which with nothing else
	// known is the nearest drawn. With no mesh here every point drawn stands, so the fallback is never reached.
	TEST_F(AIDecisionSystemTest, BladderNeedWithNothingKnownTakesADrawnSpotNearby) {
		const glm::vec2 standing{-3.0F, 7.0F};
		auto			colonist = createHuman(standing);

		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 25.0F); // Actionable

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(running(colonist, "human/relieve_bladder"));
		EXPECT_LE(glm::distance(world::offset(kLanding, task->targetPosition), standing), 20.0F);
		EXPECT_NE(task->reason, "Bladder at 25% (using ground)") << "a drawn spot, not the fallback";
	}

	// A relief reads by the distance to its spot: a latrine 6.2 m off reads 6 m, and a spot drawn on the ground its own
	// distance. Only the fallback where he stands reads "(using ground)" (NoSpotFallsBackToWhereTheColonistStands).
	TEST_F(AIDecisionSystemTest, AReliefReadsTheDistanceToItsSpot) {
		const auto here = createHuman({-3.0F, 7.0F});
		setNeedValue(here, "bladder", 25.0F);
		const auto walker = createHuman({20.0F, 7.0F});
		setNeedValue(walker, "digestion", 25.0F);
		addKnownEntity(walker, {13.8F, 7.0F}, kToiletDefId, assets::CapabilityType::Toilet);

		world->update(0.016F);

		EXPECT_TRUE(running(here, "human/relieve_bladder"));
		const Task& onTheGround = *getTask(here);
		const long	metres = std::lround(glm::distance(world::offset(kLanding, onTheGround.targetPosition), glm::vec2{-3.0F, 7.0F}));
		EXPECT_EQ(onTheGround.reason, std::format("Bladder at 25% ({}m away)", metres));
		EXPECT_TRUE(running(walker, "human/relieve_bowels"));
		EXPECT_EQ(getTask(walker)->reason, "Digestion at 25% (6m away)");
	}

	// A latrine is worth a walk of up to 300 m. One farther off is passed over for the ground, pile and all.
	TEST_F(AIDecisionSystemTest, ALatrineIsUsedUpTo300MetersAwayAndTheGroundBeyond) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition latrineDefinition;
		latrineDefinition.defName = "Test_Latrine";
		latrineDefinition.capabilities.toilet = assets::ToiletCapability{};
		registry.registerTestDefinition(std::move(latrineDefinition));
		const uint32_t	latrine = registry.getDefNameId("Test_Latrine");
		const glm::vec2 withinAt{290.0F, 0.0F};
		const glm::vec2 beyondStart{0.0F, 100.0F};
		const auto		within = createHuman({0.0F, 0.0F});
		const auto		beyond = createHuman(beyondStart);
		addKnownEntity(within, withinAt, latrine, assets::CapabilityType::Toilet);
		addKnownEntity(beyond, beyondStart + glm::vec2{310.0F, 0.0F}, latrine, assets::CapabilityType::Toilet);
		setNeedValue(within, "digestion", 25.0F);
		setNeedValue(beyond, "digestion", 25.0F);

		world->update(0.016F);
		ASSERT_TRUE(running(within, "human/relieve_bowels"));
		ASSERT_TRUE(running(beyond, "human/relieve_bowels"));
		EXPECT_LT(glm::distance(world::offset(kLanding, getTask(within)->targetPosition), withinAt), 0.5F);
		const glm::vec2 groundSpot = world::offset(kLanding, getTask(beyond)->targetPosition);
		EXPECT_LE(glm::distance(groundSpot, beyondStart), 20.0F);

		for (const EntityID colonist : {within, beyond}) {
			setPosition(*world, colonist, getTask(colonist)->targetPosition);
			getTask(colonist)->state = TaskState::Arrived;
		}
		const auto met = [&](EntityID colonist) { return getNeeds(colonist)->get("digestion").value == 100.0F; };
		for (int tick = 0; tick < 200 && !(met(within) && met(beyond)); ++tick) {
			world->update(0.1F);
		}
		EXPECT_FLOAT_EQ(getNeeds(within)->get("digestion").value, 100.0F);
		EXPECT_FLOAT_EQ(getNeeds(beyond)->get("digestion").value, 100.0F);
		std::vector<glm::vec2> piles;
		for (auto [entity, position, appearance] : world->view<Location, Appearance>()) {
			if (appearance.defName == "Misc_BioPile") {
				piles.push_back(world::offset(kLanding, position.point));
			}
		}
		ASSERT_EQ(piles.size(), 1U) << "the one on the ground alone";
		EXPECT_LT(glm::distance(piles.front(), groundSpot), 0.5F);
	}

	// Bladder and Digestion both below seek with nothing known: the three relief chains ask one query, which draws its
	// points once in the decision, so they tie and the relief for both wins, for every colonist, each decision drawing its
	// own points.
	TEST_F(AIDecisionSystemTest, ColonistsNeedingBothRelieveOnceForBothWhateverTheirDraw) {
		std::vector<EntityID> colonists;
		for (int index = 0; index < 30; ++index) {
			const auto colonist = createHuman({static_cast<float>(index) * 50.0F, 0.0F});
			setNeedValue(colonist, "bladder", 25.0F);
			setNeedValue(colonist, "digestion", 25.0F);
			colonists.push_back(colonist);
		}
		world->update(0.016F);
		std::set<std::pair<float, float>> offsets;
		for (const EntityID colonist : colonists) {
			EXPECT_TRUE(running(colonist, "human/relieve_both")) << colonist;
			const glm::vec2 offset = world::offset(kLanding, getTask(colonist)->targetPosition) - world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			offsets.emplace(offset.x, offset.y);
		}
		EXPECT_GT(offsets.size(), 1U) << "each decision draws its own points";
	}

	TEST_F(AIDecisionSystemTest, CriticalEnergyUsesGroundFallback) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Critical energy with no bed available
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 5.0F); // Critical
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(running(colonist, "human/sleep"));
		EXPECT_TRUE(task->reason.find("critical") != std::string::npos);
	}

	// =============================================================================
	// Re-evaluation Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, ReEvaluatesWhenTaskArrived) {
		auto colonist = createHuman({0.0F, 0.0F});

		// First update - assigns wander
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(wandering(colonist));

		// Simulate arrival, which ends the wander's walk
		task->state = TaskState::Arrived;
		world->update(0.016F);

		// Next update - should re-evaluate and assign new wander
		world->update(0.016F);

		// Should have a new task (timer reset)
		EXPECT_TRUE(wandering(colonist));
		EXPECT_EQ(task->updatesSinceEvaluation, 0U);
	}

	// The session seed is the only source of the wander sequence: a replay with the same seed picks
	// the same targets, arrival after arrival.
	TEST_F(AIDecisionSystemTest, WanderSequenceFollowsSeed) {
		auto wanderTargets = [this](uint64_t seed) {
			world = std::make_unique<World>(seed);
			world->registerSystem<TimeSystem>(testPlanetClock());
			world->registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			// The new world is wired afresh (makeHuman).
			shippedChains = ecs::testing::WiredChains{};
			auto colonist = createHuman({0.0F, 0.0F});
			for (auto need : {"hunger", "thirst", "energy", "bladder"}) {
				setNeedValue(colonist, need, 100.0F);
			}
			std::vector<glm::vec2> targets;
			for (int i = 0; i < 8; ++i) {
				world->update(0.016F);
				auto* task = getTask(colonist);
				if (task == nullptr) {
					ADD_FAILURE() << "colonist has no Task";
					break;
				}
				EXPECT_TRUE(wandering(colonist));
				targets.push_back(world::offset(kLanding, task->targetPosition));
				// He arrives, which ends the wander's walk.
				task->state = TaskState::Arrived;
				world->update(0.016F);
			}
			return targets;
		};

		const auto first = wanderTargets(42);
		EXPECT_EQ(wanderTargets(42), first);
		EXPECT_NE(wanderTargets(43), first);
	}

	// Each colonist's draws are his own: one who decides at every update, before the other in the same update, moves none of
	// the other's targets.
	TEST_F(AIDecisionSystemTest, AnExtraDecisionByOneColonistChangesNoOtherColonistsDraws) {
		const auto secondsTargets = [this](bool firstDecidesAgain) {
			world = std::make_unique<World>(42);
			world->registerSystem<TimeSystem>(testPlanetClock());
			world->registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			shippedChains = ecs::testing::WiredChains{};
			const EntityID first = createHuman({0.0F, 0.0F});
			const EntityID second = createHuman({30.0F, 0.0F});
			for (auto need : {"hunger", "thirst", "energy", "bladder"}) {
				setNeedValue(first, need, 100.0F);
				setNeedValue(second, need, 100.0F);
			}
			std::vector<glm::vec2> firsts;
			std::vector<glm::vec2> seconds;
			for (int update = 0; update < 8; ++update) {
				world->update(0.016F);
				EXPECT_TRUE(wandering(second));
				firsts.push_back(world::offset(kLanding, getTask(first)->targetPosition));
				seconds.push_back(world::offset(kLanding, getTask(second)->targetPosition));
				getTask(second)->state = TaskState::Arrived;
				if (firstDecidesAgain) {
					getTask(first)->state = TaskState::Arrived;
				}
				world->update(0.016F);
			}
			return std::pair{firsts, seconds};
		};
		const auto [firstsOnce, once] = secondsTargets(false);
		const auto [firstsAgain, again] = secondsTargets(true);
		EXPECT_NE(firstsAgain, firstsOnce) << "test setup: the first one drew more";
		EXPECT_EQ(again, once);
	}

	TEST_F(AIDecisionSystemTest, ReEvaluatesWhenCriticalNeedEmerges) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Give colonist berries so hunger has a valid fulfillment path
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Berry", 3);

		// Start with all needs satisfied - will wander
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(wandering(colonist));

		// Suddenly, hunger becomes critical
		setNeedValue(colonist, "hunger", 5.0F);

		// Next update should interrupt wander for critical need
		world->update(0.016F);

		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_EQ(task->reason, "Eating carried food");
	}

	// A colonist on a task that only decides on the interval (walking to water) decides the frame a need
	// crosses into critical, not at the next interval.
	TEST_F(AIDecisionSystemTest, CrossingIntoCriticalDecidesAtOnce) {
		auto colonist = createHuman({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 3);
		addKnownEntity(colonist, {8.0F, 3.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 40.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);
		world->update(0.016F);
		auto* task = getTask(colonist);
		ASSERT_TRUE(running(colonist, "common/drink_at_water"));
		world->update(0.016F);
		ASSERT_GT(task->updatesSinceEvaluation, 0U) << "walking to water, he waits for the interval";

		setNeedValue(colonist, "hunger", 5.0F);
		world->update(0.016F);
		EXPECT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_EQ(task->priorityTier, rungNamed("critical_need"));
	}

	TEST_F(AIDecisionSystemTest, DoesNotReEvaluateWhileHandlingCriticalNeed) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Give colonist berries so hunger has a valid fulfillment path
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Berry", 3);

		// Critical hunger
		setNeedValue(colonist, "hunger", 5.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());

		// The need being fulfilled
		EXPECT_TRUE(running(colonist, "human/eat_a_meal"));

		// Make another need critical
		setNeedValue(colonist, "thirst", 5.0F);

		// Update again - should NOT switch tasks because already handling critical
		world->update(0.016F);

		// Should still be handling the same need
		EXPECT_TRUE(running(colonist, "human/eat_a_meal"));
	}

	TEST_F(AIDecisionSystemTest, TimerIncrementsWhenNotReEvaluating) {
		auto colonist = createHuman({0.0F, 0.0F});

		// A reachable water source + actionable thirst -> a need chain (Moving), whose
		// updatesSinceEvaluation accumulates between the periodic re-evals.
		addKnownEntity(colonist, {8.0F, 3.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 40.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		ASSERT_TRUE(task->chain.active()) << "a real need task, not wander";
		EXPECT_EQ(task->updatesSinceEvaluation, 0U); // Just evaluated

		// Multiple updates while moving (not arrived)
		world->update(0.1F);
		EXPECT_EQ(task->updatesSinceEvaluation, 2U);

		world->update(0.1F);
		EXPECT_EQ(task->updatesSinceEvaluation, 4U);
	}

	// Bug 89: an idle wander yields to a higher-tier task on the way, within a second of play.
	TEST_F(AIDecisionSystemTest, WanderYieldsToAnActionableNeedWithinASecondOfPlay) {
		auto colonist = createHuman({0.0F, 0.0F});

		// All needs satisfied -> the colonist wanders.
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);
		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		ASSERT_TRUE(wandering(colonist));
		ASSERT_EQ(task->state, TaskState::Moving) << "wandering toward its point";

		// Thirst crosses into actionable with a reachable water source known.
		addKnownEntity(colonist, {8.0F, 3.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		setNeedValue(colonist, "thirst", 40.0F);

		int updates = 0;
		for (; updates < 100 && !running(colonist, "common/drink_at_water"); ++updates) {
			world->update(ticks::kSeconds);
		}
		EXPECT_EQ(updates, 20) << "a second of play";
		EXPECT_EQ(task->state, TaskState::Moving);
	}

	TEST_F(AIDecisionSystemTest, AStrollerLooksForBetterOnceASecondOfPlay) {
		const EntityID colonist = createHuman({0.0F, 0.0F});
		for (Need& need : getNeeds(colonist)->all()) {
			need.value = 100.0F;
		}
		auto& decisions = world->getSystem<AIDecisionSystem>();
		requestDecision(*getTask(colonist));
		world->update(ticks::kSeconds);
		ASSERT_TRUE(wandering(colonist));
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving);
		decisions.resetDecisionCounts();
		for (int update = 0; update < 40; ++update) {
			world->update(ticks::kSeconds);
		}
		EXPECT_EQ(decisions.decisionCounts().of(MoverKind::Colonist, DecisionCause::Look).made, 2U);
		EXPECT_EQ(decisions.decisionCounts().total(MoverKind::Colonist).made, 2U);
	}

	// =============================================================================
	// Memory Dependency Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, CannotFindUnknownEntities) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Hunger at actionable level, but NO berry bushes in memory
		setNeedValue(colonist, "hunger", 40.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);

		// Without food in memory, should fall through to wander
		EXPECT_TRUE(wandering(colonist));
	}

	TEST_F(AIDecisionSystemTest, FindsNearestKnownEntity) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Add multiple water sources at different distances - use Drinkable for simpler path
		glm::vec2 farWater = {20.0F, 20.0F};
		glm::vec2 nearWater = {3.0F, 4.0F}; // Distance 5
		glm::vec2 midWater = {10.0F, 0.0F}; // Distance 10

		addKnownEntity(colonist, farWater, kWaterDefId, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, nearWater, kWaterDefId + 1, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, midWater, kWaterDefId + 2, assets::CapabilityType::Drinkable);

		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 40.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());

		// Should target the nearest water source
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).x, nearWater.x, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).y, nearWater.y, ecs::test::kPlaceRoundingMeters);
	}

	// =============================================================================
	// Wander Behavior Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, WanderTargetWithinRadius) {
		auto colonist = createHuman({0.0F, 0.0F});

		// All needs satisfied - will wander
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(wandering(colonist));

		// Wander target should be within radius (8 m, human/idling's stroll_point)
		float distance = std::sqrt(world::offset(kLanding, task->targetPosition).x * world::offset(kLanding, task->targetPosition).x + world::offset(kLanding, task->targetPosition).y * world::offset(kLanding, task->targetPosition).y);

		constexpr float kWanderRadius = 8.0F;
		EXPECT_LE(distance, kWanderRadius);
		EXPECT_GT(distance, 0.0F); // Should not be at exact same position
	}

	// However long he has nothing to do he stays about where he last slept: carried 60 m off, he comes back a stroll at a
	// time, and hundreds of strolls later he is still there.
	TEST_F(AIDecisionSystemTest, ALongIdleSpellStaysAboutWhereHeLastSlept) {
		const EntityID colonist = createHuman({60.0F, 0.0F});
		for (Need& need : getNeeds(colonist)->all()) {
			need.value = 100.0F;
		}
		world->getComponent<Memory>(colonist)->lastPlaces.note(assets::CandidateSource::PlaceSlept, kLanding);

		int back = 0;
		for (int stroll = 1; stroll <= 400; ++stroll) {
			const float left = strollAt(colonist);
			EXPECT_LE(left, 8.0F) << "one stroll, never a march";
			const float away = glm::length(world::offset(kLanding, world->getComponent<Location>(colonist)->point));
			if (back == 0 && away <= 10.0F) {
				back = stroll;
			}
			ASSERT_LT(away, back > 0 ? 25.0F : 70.0F) << "stroll " << stroll;
		}
		EXPECT_GT(back, 7);
		EXPECT_LT(back, 100);
	}

	// Just landed, with nowhere he has slept, eaten, or worked, he strolls about where he fell idle; something else taking
	// him ends that, and the next idle spell is about where it begins.
	TEST_F(AIDecisionSystemTest, WithNoLastPlaceHeIdlesAboutWhereHisIdlingBegan) {
		const EntityID colonist = createHuman({5.0F, 0.0F});
		for (Need& need : getNeeds(colonist)->all()) {
			need.value = 100.0F;
		}
		for (int stroll = 0; stroll < 400; ++stroll) {
			strollAt(colonist);
			ASSERT_LT(glm::length(world::offset(fromLanding(5.0F, 0.0F), world->getComponent<Location>(colonist)->point)), 25.0F) << stroll;
		}
		const auto& idle = world->getComponent<Memory>(colonist)->lastPlaces.idle;
		ASSERT_TRUE(idle.has_value());
		EXPECT_FALSE(idle->drawnFrom.has_value());
		EXPECT_EQ(idle->position, fromLanding(5.0F, 0.0F));

		addKnownShore(colonist, {60.0F, 0.0F});
		setNeedValue(colonist, "thirst", 5.0F);
		world->update(0.016F);
		ASSERT_FALSE(wandering(colonist));
		EXPECT_FALSE(idle.has_value());

		// So does the player taking him.
		setNeedValue(colonist, "thirst", 100.0F);
		getTask(colonist)->clear();
		strollAt(colonist);
		ASSERT_TRUE(idle.has_value());
		world->getSystem<AIDecisionSystem>().enterControl(colonist);
		EXPECT_FALSE(idle.has_value());
	}

	// The place drawn is kept while its hours last, whatever else he does, and goes where he goes when he does there what
	// named it; after that it is drawn afresh.
	TEST_F(AIDecisionSystemTest, TheIdlePlaceIsKeptForItsHoursAndFollowsWhatNamedIt) {
		const EntityID colonist = createHuman({0.0F, 0.0F});
		for (Need& need : getNeeds(colonist)->all()) {
			need.value = 100.0F;
		}
		LastPlaces& last = world->getComponent<Memory>(colonist)->lastPlaces;
		last.note(assets::CandidateSource::PlaceWorked, fromLanding(4.0F, 0.0F));
		strollAt(colonist);
		ASSERT_EQ(last.idle->drawnFrom, assets::CandidateSource::PlaceWorked);
		EXPECT_NEAR(last.idle->keptUntil, world->getSystem<TimeSystem>().simulationSeconds() + (4.0 * kSimulationSecondsPerGameHour), 1.0);

		last.note(assets::CandidateSource::PlaceSlept, fromLanding(-4.0F, 0.0F));
		strollAt(colonist);
		EXPECT_EQ(last.idle->position, fromLanding(4.0F, 0.0F)) << "still where he worked";
		last.note(assets::CandidateSource::PlaceWorked, fromLanding(8.0F, 3.0F));
		strollAt(colonist);
		EXPECT_EQ(last.idle->position, fromLanding(8.0F, 3.0F)) << "his work moved on, and he with it";

		last.worked.reset();
		last.idle->keptUntil = 0.0;
		strollAt(colonist);
		EXPECT_EQ(last.idle->drawnFrom, assets::CandidateSource::PlaceSlept);
		EXPECT_EQ(last.idle->position, fromLanding(-4.0F, 0.0F));
	}

	TEST_F(AIDecisionSystemTest, DeterministicWanderWithSeed) {
		// Create first colonist and get wander target
		auto colonist1 = createHuman({0.0F, 0.0F});
		setNeedValue(colonist1, "hunger", 100.0F);
		setNeedValue(colonist1, "thirst", 100.0F);
		setNeedValue(colonist1, "energy", 100.0F);
		setNeedValue(colonist1, "bladder", 100.0F);

		world->update(0.016F);

		auto* task1 = getTask(colonist1);
		ASSERT_NE(task1, nullptr);
		glm::vec2 target1 = world::offset(kLanding, task1->targetPosition);

		// Recreate world with same seed
		world.reset();
		world = std::make_unique<World>();
		auto& registry = assets::AssetRegistry::Get();
		auto& recipeRegistry = assets::RecipeRegistry::Get();
		world->registerSystem<TimeSystem>(testPlanetClock());
		world->registerSystem<AIDecisionSystem>(registry, recipeRegistry);
		// The new world is wired afresh (makeHuman).
		shippedChains = ecs::testing::WiredChains{};

		auto colonist2 = createHuman({0.0F, 0.0F});
		setNeedValue(colonist2, "hunger", 100.0F);
		setNeedValue(colonist2, "thirst", 100.0F);
		setNeedValue(colonist2, "energy", 100.0F);
		setNeedValue(colonist2, "bladder", 100.0F);

		world->update(0.016F);

		auto* task2 = getTask(colonist2);
		ASSERT_NE(task2, nullptr);

		// With same seed and same initial conditions, wander target should be identical
		EXPECT_NEAR(world::offset(kLanding, task2->targetPosition).x, target1.x, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, task2->targetPosition).y, target1.y, ecs::test::kPlaceRoundingMeters);
	}

	// =============================================================================
	// Task State Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, TaskClearedOnReEvaluation) {
		auto colonist = createHuman({0.0F, 0.0F});

		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);

		// Simulate arrival
		task->state = TaskState::Arrived;

		// Store old reason
		std::string oldReason = task->reason;

		// Force re-evaluation
		world->update(0.016F);

		// Task should have new reason (indicates it was cleared and reassigned)
		EXPECT_EQ(task->updatesSinceEvaluation, 0U);
	}

	TEST_F(AIDecisionSystemTest, MovementTargetActivatedForMovingTask) {
		auto colonist = createHuman({0.0F, 0.0F});

		addKnownEntity(colonist, {10.0F, 10.0F}, kBerryBushDefId, assets::CapabilityType::Edible);

		setNeedValue(colonist, "hunger", 40.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		auto* movementTarget = getMovementTarget(colonist);

		ASSERT_NE(task, nullptr);
		ASSERT_NE(movementTarget, nullptr);

		EXPECT_EQ(task->state, TaskState::Moving);
		EXPECT_TRUE(movementTarget->active);
		EXPECT_NEAR(world::offset(kLanding, movementTarget->target).x, world::offset(kLanding, task->targetPosition).x, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, movementTarget->target).y, world::offset(kLanding, task->targetPosition).y, ecs::test::kPlaceRoundingMeters);
	}

	TEST_F(AIDecisionSystemTest, MovementTargetDeactivatedForArrivedTask) {
		auto colonist = createHuman({5.0F, 5.0F});

		// Hunger with food in the pack - eats where he stands (already at position)
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "hunger", 20.0F); // Actionable, eats from the pack
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* task = getTask(colonist);
		auto* movementTarget = getMovementTarget(colonist);

		ASSERT_NE(task, nullptr);
		ASSERT_NE(movementTarget, nullptr);

		EXPECT_EQ(task->state, TaskState::Arrived);
		EXPECT_FALSE(movementTarget->active); // No movement needed
	}

	// =============================================================================
	// Scale Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, EveryColonistOfManyGetsATask) {
		constexpr int kNumColonists = 100;

		// A low storage container holding Wood and a high storage container wanting it, both known to every colonist, so each
		// colonist's evaluation asks whether the colony knows the source storage container. A second low storage container holds
		// Wood nobody has seen, and a third holds none, so it is never asked about.
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition wood;
		wood.defName = "Wood";
		wood.label = "Wood";
		wood.category = assets::ItemCategory::RawMaterial;
		wood.capabilities.carryable = assets::CarryableCapability{1};
		wood.itemProperties = assets::ItemProperties{};
		wood.itemProperties->stackSize = 100;
		wood.itemProperties->massKg = 0.1F;
		registry.registerTestDefinition(std::move(wood));
		assets::AssetDefinition containerDef;
		containerDef.defName = "StorageContainer";
		containerDef.label = "StorageContainer";
		containerDef.capabilities.storage = assets::StorageCapability{};
		registry.registerTestDefinition(std::move(containerDef));
		const uint32_t	woodId = registry.getDefNameId("Wood");
		const uint32_t	containerDefId = registry.getDefNameId("StorageContainer");
		const glm::vec2 lowPos{2.0F, -4.0F};
		const glm::vec2 highPos{6.0F, -4.0F};
		const EntityID	lowStorageContainer = makeStorageContainer(lowPos, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/10);
		const EntityID	highStorageContainer = makeStorageContainer(highPos, "StorageContainer", "Wood", ecs::StoragePriority::High);
		const EntityID	unseenStorageContainer = makeStorageContainer({-40.0F, -40.0F}, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/10);
		makeStorageContainer({-50.0F, -40.0F}, "StorageContainer", "Wood", ecs::StoragePriority::Low);
		makeUmbrellaGoal(highStorageContainer, highPos, woodId);

		// Create many colonists
		std::vector<EntityID> colonists;
		colonists.reserve(kNumColonists);

		for (int i = 0; i < kNumColonists; ++i) {
			auto colonist = createHuman({static_cast<float>(i), static_cast<float>(i)});
			colonists.push_back(colonist);

			// Vary needs so some wander, some seek food
			if (i % 3 == 0) {
				setNeedValue(colonist, "hunger", 40.0F);
			}
		}

		// Add some berry bushes for colonists to find - hunger uses Harvestable
		for (int i = 0; i < 10; ++i) {
			// Add to first colonist's memory (just for test setup)
			for (auto colonist : colonists) {
				addKnownEntity(
					colonist,
					{static_cast<float>(i * 10), 0.0F},
					kBerryBushDefId + static_cast<uint32_t>(i),
					assets::CapabilityType::Harvestable
				);
			}
		}
		for (auto colonist : colonists) {
			addKnownEntity(colonist, lowPos, containerDefId, assets::CapabilityType::Storage);
			addKnownEntity(colonist, highPos, containerDefId, assets::CapabilityType::Storage);
		}

#ifdef DEVELOPMENT_BUILD
		const uint64_t roomsBefore = containerRoomsReadOut();
		const uint64_t prioritiesBefore = containerPrioritiesReadOut();
#endif
		world->update(0.016F);

		// Verify all colonists have tasks
		const auto pullFrom = [](glm::vec2 source) {
			return [source](const EvaluatedOption& o) { return onChain(o, "haul_from_container") && o.targetPosition == kLanding + source; };
		};
		for (auto colonist : colonists) {
			auto* task = getTask(colonist);
			ASSERT_NE(task, nullptr);
			EXPECT_TRUE(task->isActive());
			const auto& options = getTrace(colonist)->options;
			// The first to decide takes the low storage container's ten; everyone after sees it held by him.
			const auto* pull = findPullOption(*getTrace(colonist));
			ASSERT_NE(pull, nullptr) << "every colonist is offered the pull from the known low storage container";
			if (colonist == colonists.front()) {
				ASSERT_TRUE(running(colonist, "haul_from_container"));
				EXPECT_EQ(task->chain.source.entity(), lowStorageContainer);
			} else {
				EXPECT_EQ(pull->status, OptionStatus::Reserved);
				EXPECT_EQ(pull->reservedBy, colonists.front());
			}
			EXPECT_FALSE(std::any_of(options.begin(), options.end(), pullFrom(world::offset(kLanding, world->getComponent<ecs::Location>(unseenStorageContainer)->point))))
				<< "nobody has seen the other storage container";
		}

#ifdef DEVELOPMENT_BUILD
		// The high storage container's room for Wood is read from the world once for the hundred colonists.
		EXPECT_EQ(containerRoomsReadOut() - roomsBefore, 1U);
		// Its priority for Wood, which orders every colonist's pull within the tier, is read once too.
		EXPECT_EQ(containerPrioritiesReadOut() - prioritiesBefore, 1U);
#endif
	}

#ifdef DEVELOPMENT_BUILD
	// Twenty colonists decide in one update against ten storage containers, each naming three items and
	// stocking one of them by cutting, while each colonist carries two of the items and knows a pile of
	// each and a bush. Every root's remaining need is asked by the loose haul, the pull, the carry-in,
	// and the cut, by every colonist, yet each (root, item) is worked out once for the update.
	TEST_F(AIDecisionSystemTest, EachRemainingNeedIsWorkedOutOncePerUpdate) {
		auto& registry = assets::AssetRegistry::Get();
		for (const char* name : {"Ore", "Clay", "Flint"}) {
			assets::AssetDefinition item;
			item.defName = name;
			item.label = name;
			item.category = assets::ItemCategory::RawMaterial;
			item.capabilities.carryable = assets::CarryableCapability{1};
			item.itemProperties = assets::ItemProperties{};
			item.itemProperties->stackSize = 40;
			item.itemProperties->massKg = 0.5F;
			registry.registerTestDefinition(std::move(item));
		}
		assets::AssetDefinition bush;
		bush.defName = "OreBush";
		bush.label = "OreBush";
		bush.capabilities.harvestable = assets::HarvestableCapability{};
		bush.capabilities.harvestable->yieldDefName = "Ore";
		registry.registerTestDefinition(std::move(bush));
		assets::AssetDefinition container;
		container.defName = "StorageContainer";
		container.label = "StorageContainer";
		container.capabilities.storage = assets::StorageCapability{};
		registry.registerTestDefinition(std::move(container));
		const uint32_t ore = registry.getDefNameId("Ore");
		const uint32_t clay = registry.getDefNameId("Clay");
		const uint32_t flint = registry.getDefNameId("Flint");

		constexpr int kRoots = 10;
		constexpr int kColonists = 20;
		for (int i = 0; i < kRoots; ++i) {
			const glm::vec2 at{static_cast<float>(i) * 4.0F, 20.0F};
			const EntityID	containerEntity = makeStorageContainer(at, "StorageContainer", "Ore", StoragePriority::Medium, 0, /*minAmount=*/30);
			auto&			config = *world->getComponent<StorageConfiguration>(containerEntity);
			config.setRule(StorageRule{.defName = "Clay", .category = assets::ItemCategory::RawMaterial});
			config.setRule(StorageRule{.defName = "Flint", .category = assets::ItemCategory::RawMaterial});
			GoalTask umbrella;
			umbrella.type = GoalType::Haul;
			umbrella.owner = GoalOwner::StorageGoalSystem;
			umbrella.destinationEntity = containerEntity;
			umbrella.destinationPosition = kLanding + at;
			umbrella.acceptedDefNameIds = {ore, clay, flint};
			const uint64_t umbrellaId = GoalTaskRegistry::Get().createGoal(std::move(umbrella));
			GoalTask harvest;
			harvest.type = GoalType::Harvest;
			harvest.owner = GoalOwner::StorageGoalSystem;
			harvest.destinationEntity = containerEntity;
			harvest.destinationPosition = kLanding + at;
			harvest.acceptedDefNameIds = {ore};
			harvest.yieldDefNameId = ore;
			harvest.parentGoalId = umbrellaId;
			GoalTaskRegistry::Get().createGoal(std::move(harvest));
		}
		for (int i = 0; i < kColonists; ++i) {
			const EntityID colonist = createHuman({static_cast<float>(i), 0.0F});
			auto&		   inventory = *world->getComponent<Inventory>(colonist);
			addItem(inventory, "Clay", 1);
			addItem(inventory, "Flint", 1);
			addKnownEntity(colonist, {-5.0F, 0.0F}, ore, assets::CapabilityType::Carryable);
			addKnownEntity(colonist, {-6.0F, 0.0F}, clay, assets::CapabilityType::Carryable);
			addKnownEntity(colonist, {-7.0F, 0.0F}, registry.getDefNameId("OreBush"), assets::CapabilityType::Harvestable);
		}

		const uint64_t before = needsWorkedOut();
		world->update(0.016F);
		int decided = 0;
		for (auto [entity, trace] : world->view<DecisionTrace>()) {
			(void)entity;
			decided += trace.options.empty() ? 0 : 1;
		}
		ASSERT_EQ(decided, kColonists);
		// Ore, Clay, and Flint of each storage container, its stock target and its cutting minimum together.
		EXPECT_EQ(needsWorkedOut() - before, static_cast<uint64_t>(kRoots * 3));

		// The next update works them out again: a deposit between updates shows at once.
		for (auto [entity, task] : world->view<Task>()) {
			(void)entity;
			requestDecision(task);
		}
		const uint64_t second = needsWorkedOut();
		world->update(0.016F);
		EXPECT_EQ(needsWorkedOut() - second, static_cast<uint64_t>(kRoots * 3));
	}
#endif

	// A memory near capacity, almost all of it water no work goal wants: the need is still found, and
	// the work options stand for only the remembered wood and trees a goal can use.
	TEST_F(AIDecisionSystemTest, FindsANeedSourceInALargeMemory) {
		auto& registry = assets::AssetRegistry::Get();
		assets::AssetDefinition wood;
		wood.defName = "Wood";
		wood.label = "Wood";
		wood.category = assets::ItemCategory::RawMaterial;
		wood.capabilities.carryable = assets::CarryableCapability{1};
		wood.itemProperties = assets::ItemProperties{};
		wood.itemProperties->stackSize = 40;
		wood.itemProperties->massKg = 0.1F;
		registry.registerTestDefinition(std::move(wood));
		assets::AssetDefinition tree;
		tree.defName = "Tree";
		tree.label = "Tree";
		tree.capabilities.harvestable = assets::HarvestableCapability{};
		tree.capabilities.harvestable->yieldDefName = "Wood";
		registry.registerTestDefinition(std::move(tree));
		const uint32_t woodId = registry.getDefNameId("Wood");
		const uint32_t treeId = registry.getDefNameId("Tree");

		const glm::vec2 containerPos{0.0F, 6.0F};
		makeStockingHarvest(containerPos, "Wood");

		// Two colonists remember the same 3 piles and 2 trees; one also remembers 9,990 waters.
		constexpr int kPiles = 3;
		constexpr int kTrees = 2;
		constexpr int kWaters = 9990;
		const EntityID lean = createHuman({0.0F, 0.0F});
		const EntityID full = createHuman({0.0F, 0.0F});
		for (EntityID colonist : {lean, full}) {
			for (int i = 0; i < kPiles; ++i) {
				addKnownEntity(colonist, {3.0F + static_cast<float>(i), 0.0F}, woodId, assets::CapabilityType::Carryable);
			}
			for (int i = 0; i < kTrees; ++i) {
				addKnownEntity(colonist, {-3.0F - static_cast<float>(i), 0.0F}, treeId, assets::CapabilityType::Harvestable);
			}
			setNeedValue(colonist, "hunger", 100.0F);
			setNeedValue(colonist, "thirst", 40.0F);
			setNeedValue(colonist, "energy", 100.0F);
			setNeedValue(colonist, "bladder", 100.0F);
		}
		for (int i = 0; i < kPiles; ++i) {
			makeLoosePile(*world, world->createEntity(), woodId, fromLanding(3.0F + static_cast<float>(i), 0.0F), 40);
		}
		for (int i = 0; i < kWaters; ++i) {
			addKnownEntity(
				full, {static_cast<float>(i), static_cast<float>(i)}, kWaterDefId + static_cast<uint32_t>(i), assets::CapabilityType::Drinkable
			);
		}
		ASSERT_EQ(world->getComponent<Memory>(full)->worldEntityCount(), static_cast<size_t>(kPiles + kTrees + kWaters));

#ifdef DEVELOPMENT_BUILD
		const uint64_t needVisitsBefore = needSourceVisits();
#endif
		world->update(0.016F);

		// Should have found an entity and created task
		auto* task = getTask(full);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());

		// The first to decide fetches a pile before it cuts; its fetch covers the storage container's minimum, so the
		// second is offered no cut. One haul option stands for the three piles and one cut option for both
		// trees; the second also shows the first's pile, nearest, as the haul's Reserved row.
		for (EntityID colonist : {lean, full}) {
			const auto& options = getTrace(colonist)->options;
			const auto	count = [&](std::string_view chain, std::optional<OptionStatus> status = std::nullopt) {
				 return std::count_if(options.begin(), options.end(), [&](const EvaluatedOption& o) {
					 return onChain(o, chain) && (!status.has_value() || o.status == *status);
				 });
			};
			EXPECT_EQ(count("haul_from_pile"), colonist == lean ? 1 : 2);
			EXPECT_EQ(count("haul_from_pile", OptionStatus::Reserved), colonist == lean ? 0 : 1);
			EXPECT_EQ(count("cut_and_carry_in"), colonist == lean ? 1 : 0);
		}
		EXPECT_TRUE(running(lean, "haul_from_pile"));

#ifdef DEVELOPMENT_BUILD
		// The thirsty colonist's search asks about the nearest 8 of the 9,990 waters (kNearestOfCount) and
		// stops; the lean one knows no water, and neither knows food. A literal, so a change to the constant
		// is caught too.
		EXPECT_EQ(needSourceVisits() - needVisitsBefore, 8U);
#endif
	}

	// =============================================================================
	// DecisionTrace Generation Tests
	// =============================================================================

	TEST_F(AIDecisionSystemTest, TraceContainsAllNeedsPlusWander) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		auto colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Appearance>(colonist, Appearance{"Human"});
		world->addComponent<Action>(colonist, Action{});

		// All needs satisfied
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);
		setNeedValue(colonist, "digestion", 100.0F);

		// Give colonist food in inventory to suppress Gather Food option
		// (otherwise we'd get 9 options: 7 needs + gather food + wander)
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);
		addItem(*inventory, "Berry", 1);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);

		// Should have 8 options: 6 needs + wander (no Gather Food since inventory has food), and the satisfied row of
		// Recreation, which the shipped chains wired here meet; without the chains wired Recreation has no row.
		EXPECT_EQ(trace->options.size(), 8u);

		// Verify all needs are present
		const auto has = [&](std::string_view need) {
			return std::ranges::any_of(trace->options, [&](const EvaluatedOption& option) {
				return !isWanderOption(option) && option.needSlot == ecs::testing::shippedNeedSlot(need);
			});
		};
		EXPECT_TRUE(has("hunger"));
		EXPECT_TRUE(has("thirst"));
		EXPECT_TRUE(has("energy"));
		EXPECT_TRUE(has("bladder"));
		EXPECT_TRUE(has("digestion"));
		EXPECT_TRUE(has("hygiene"));
		EXPECT_TRUE(std::ranges::any_of(trace->options, [&](const EvaluatedOption& option) { return isWanderOption(option); }));
	}

	// Washing looks for Washable water only, and a colonist that knows none goes on with its day.
	TEST_F(AIDecisionSystemTest, GrubbyColonistWithNoKnownWaterDoesNothingAboutIt) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		auto colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Appearance>(colonist, Appearance{"Human"});
		world->addComponent<Action>(colonist, Action{});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		addKnownEntity(colonist, {4.0F, 0.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		setNeedValue(colonist, "hygiene", 20.0F);

		world->update(0.016F);

		const Task* task = getTask(colonist);
		EXPECT_TRUE(wandering(colonist)) << "a colonist with nowhere to wash is not stuck";
		const auto& options = getTrace(colonist)->options;
		const auto	hygiene = std::ranges::find_if(options, [](const EvaluatedOption& option) {
			 return option.needSlot == ecs::testing::shippedNeedSlot("hygiene");
		 });
		ASSERT_NE(hygiene, options.end());
		EXPECT_EQ(hygiene->status, OptionStatus::NoSource) << "drinkable-only water is no place to wash";
	}

	// Thirst and Hygiene equally low at one shore point, with the washing chain first in its library, so its option's
	// tie-break id (0) is below the drinking chain's: the drink still ranks first, since tied need options rank in the
	// colonist's need list (the human's, thirst before hygiene) whatever their ids.
	TEST_F(AIDecisionSystemTest, ThirstWinsAShoreTieWithTheWashingChainFirstInTheLibrary) {
		const ecs::testing::SyntheticEntries entries(
			"wash-first",
			ecs::testing::SyntheticEntryOptions{
				.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped,
				.shippedFolders = {"behaviors", "actions"},
				.creatures = {"Washer"},
			}
		);
		entries.write("behaviors/a/washing.xml", R"(<behavior id="washing" label="Washing">
  <need id="hygiene" label="Hygiene" seek="40" urgent="25" critical="15"><drains perGameMinute="0.015"/><satisfiedBy chain="wash_at_water"/></need>
  <chain id="wash_at_water"><go query="water_to_wash_in"/><do action="human/wash"/></chain>
  <query id="water_to_wash_in"><from capability="washable"/><weigh fact="distance" by="-1"/></query>
</behavior>)");
		entries.write("creatures/Washer/Washer.xml", R"(<AssetDefinitions><AssetDef><defName>Washer</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="a/washing"/><behavior id="common/drinking_at_water"/></creature>
</AssetDef></AssetDefinitions>)");
		assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		ASSERT_EQ(loaded.library.chains.front().id, "a/wash_at_water") << "the washing chain is the library's first";
		ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		ASSERT_TRUE(actions.errors.empty()) << ::testing::PrintToString(actions.errors);
		world->registerSystem<ActionSystem>(actions.actions);
		ecs::testing::WiredChains wired =
			ecs::testing::WiredChains::of(loaded.library, actions.actions, &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary());
		ASSERT_TRUE(wired.errors.empty()) << ::testing::PrintToString(wired.errors);
		ecs::testing::wireChains(*world, loaded.library, wired);

		const EntityID colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Appearance>(colonist, Appearance{"Washer"});
		world->addComponent<Action>(colonist, Action{});
		addKnownShore(colonist, {6.0F, 0.0F});
		setNeedValue(colonist, "thirst", 30.0F);
		setNeedValue(colonist, "hygiene", 30.0F);
		world->update(0.016F);

		EXPECT_TRUE(ecs::testing::isRunning(loaded.library, *getTask(colonist), "common/drink_at_water")) << "the tied wash took the shore";
		const auto& options = getTrace(colonist)->options;
		const auto	wash = std::ranges::find_if(options, [](const EvaluatedOption& option) {
			 return option.needSlot == ecs::testing::shippedNeedSlot("hygiene");
		 });
		const auto drink = std::ranges::find_if(options, [](const EvaluatedOption& option) {
			return option.needSlot == ecs::testing::shippedNeedSlot("thirst");
		});
		ASSERT_NE(wash, options.end());
		ASSERT_NE(drink, options.end());
		EXPECT_EQ(drink->tier, wash->tier);
		EXPECT_EQ(drink->score, wash->score) << "the options no longer tie, so the tie-break is not what picks the drink";
		EXPECT_EQ(wash->tiebreakId, 0U) << "the washing chain's option has the lowest id a chain option can";
		// The world holds the actions and the chains, which go with this test.
		world.reset();
	}

	// A creature listing thirst before hunger, equally low at one shore point: the drink ranks first. Only the creature's
	// own list picks it; every other order picks the meal. Alphabetical ("hunger" < "thirst"), the human's list (hunger
	// first), the library's chain order (a/eat_at_water before common/drink_at_water), and so the tie-break id, all put
	// hunger first.
	TEST_F(AIDecisionSystemTest, TiedNeedsGoInTheCreaturesOwnNeedListOrder) {
		const ecs::testing::SyntheticEntries entries(
			"thirst-listed-first",
			ecs::testing::SyntheticEntryOptions{
				.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped,
				.shippedFolders = {"behaviors", "actions"},
				.creatures = {"Drinker"},
			}
		);
		entries.write("behaviors/a/eating_at_water.xml", R"(<behavior id="eating_at_water" label="Eating at water">
  <need id="hunger" label="Hunger" seek="50" urgent="25" critical="10"><drains perGameMinute="0.12"/><satisfiedBy chain="eat_at_water"/></need>
  <chain id="eat_at_water"><go query="water_to_eat_at"/><do action="eat_at_water"/></chain>
  <query id="water_to_eat_at"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>
  <action id="eat_at_water" label="Eat" seconds="90" hands="free" interruptable="false"><restore need="hunger" amount="100"/></action>
</behavior>)");
		entries.write("creatures/Drinker/Drinker.xml", R"(<AssetDefinitions><AssetDef><defName>Drinker</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="common/drinking_at_water"/><behavior id="a/eating_at_water"/></creature>
</AssetDef></AssetDefinitions>)");
		assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		ASSERT_LT(loaded.library.findChain("a/eat_at_water").index, loaded.library.findChain("common/drink_at_water").index)
			<< "the eating chain comes before the drinking chain in the library";
		NeedLevels drinkerLevels;
		const std::vector<std::string> levelErrors = drinkerLevels.load(loaded.library, "Drinker");
		ASSERT_TRUE(levelErrors.empty()) << ::testing::PrintToString(levelErrors);
		ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		ASSERT_TRUE(actions.errors.empty()) << ::testing::PrintToString(actions.errors);
		world->registerSystem<ActionSystem>(actions.actions);
		ecs::testing::WiredChains wired =
			ecs::testing::WiredChains::of(loaded.library, actions.actions, &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary());
		ASSERT_TRUE(wired.errors.empty()) << ::testing::PrintToString(wired.errors);
		ecs::testing::wireChains(*world, loaded.library, wired);

		const EntityID colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Appearance>(colonist, Appearance{"Drinker"});
		world->addComponent<Action>(colonist, Action{});
		NeedsComponent& needs = *world->getComponent<NeedsComponent>(colonist);
		needs = NeedsComponent(drinkerLevels);
		ASSERT_EQ(needs.slotOf("thirst"), std::optional<std::size_t>(0)) << "thirst is first in the Drinker's list";
		ASSERT_EQ(needs.slotOf("hunger"), std::optional<std::size_t>(1));
		addKnownShore(colonist, {6.0F, 0.0F});
		needs.get("thirst").value = 30.0F;
		needs.get("hunger").value = 30.0F;
		world->update(0.016F);

		EXPECT_TRUE(ecs::testing::isRunning(loaded.library, *getTask(colonist), "common/drink_at_water")) << "the tied meal took the shore";
		const auto& options = getTrace(colonist)->options;
		const auto	drink = std::ranges::find_if(options, [](const EvaluatedOption& option) { return option.needSlot == 0; });
		const auto	meal = std::ranges::find_if(options, [](const EvaluatedOption& option) { return option.needSlot == 1; });
		ASSERT_NE(drink, options.end());
		ASSERT_NE(meal, options.end());
		EXPECT_EQ(drink->tier, meal->tier);
		EXPECT_EQ(drink->score, meal->score) << "the options no longer tie, so the tie-break is not what picks the drink";
		EXPECT_LT(meal->tiebreakId, drink->tiebreakId) << "the meal's id alone would pick the meal";
		// The world holds the actions and the chains, which go with this test.
		world.reset();
	}

	// An order whose chain is refused as it starts (its second walk asks for water he knows none of) is dropped, reported,
	// and not offered again, so the refusal does not repeat at every decision.
	TEST_F(AIDecisionSystemTest, AnOrderWhoseChainIsRefusedIsDroppedAndNotOfferedAgain) {
		const ecs::testing::SyntheticEntries entries(
			"refused-order",
			ecs::testing::SyntheticEntryOptions{
				.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped,
				.shippedFolders = {"behaviors", "actions"},
			}
		);
		entries.write("orders/orders.xml", R"(<orders>
  <order id="drink_from_here" label="Drink" on="ground" chain="walk_then_drink"/>
  <chain id="walk_then_drink"><go to="target"/><go query="common/water_nearby"/><do action="common/drink"/></chain>
</orders>)");
		assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		ASSERT_TRUE(actions.errors.empty()) << ::testing::PrintToString(actions.errors);
		world->registerSystem<ActionSystem>(actions.actions);
		ecs::testing::WiredChains wired =
			ecs::testing::WiredChains::of(loaded.library, actions.actions, &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary());
		ASSERT_TRUE(wired.errors.empty()) << ::testing::PrintToString(wired.errors);
		ecs::testing::wireChains(*world, loaded.library, wired);

		const EntityID colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Action>(colonist, Action{});
		ChainTarget here;
		here.identity = PointPlace{};
		here.position = kLanding;
		here.goal = kLanding;
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.issueOrder(colonist, loaded.library.findOrder("drink_from_here"), here), AIDecisionSystem::OrderRefusal::None);
		world->update(0.016F);

		EXPECT_FALSE(ecs::testing::isRunning(loaded.library, *getTask(colonist), "walk_then_drink"));
		EXPECT_EQ(world->getComponent<PlayerOrder>(colonist), nullptr) << "a refused order is dropped";
		EXPECT_TRUE(getTask(colonist)->decideAtInterval) << "the decision after the refusal waits for the interval";
		const uint8_t playerOrder = assets::PriorityConfig::Get().decisionRungs().playerOrder;
		for (int tick = 0; tick < 100; ++tick) {
			world->update(0.016F);
		}
		EXPECT_EQ(std::ranges::count(getTrace(colonist)->options, playerOrder, &EvaluatedOption::tier), 0) << "offered again";
		// The world holds the actions and the chains, which go with this test.
		world.reset();
	}

	namespace {
		/// Orders of a test's own, with an interruptable action: `dawdle_here` on the ground, and `lie_down` on a sleepable
		/// thing, each walking to its target and dawdling there.
		constexpr const char* kSyntheticOrders = R"(<orders>
  <order id="dawdle_here" label="Dawdle" on="ground" chain="dawdle_at_target"/>
  <order id="lie_down" label="Lie down" on="sleepable" chain="dawdle_at_target"/>
  <chain id="dawdle_at_target"><go to="target"/><do action="dawdle"/></chain>
</orders>)";
		constexpr const char* kDawdleAction = R"(<actions>
  <action id="dawdle" label="Dawdle" seconds="1800" hands="any" interruptable="true"/>
</actions>)";

		/// A synthetic library, its actions, and its chains, wired into a test world; they outlive the world they are in.
		struct SyntheticOrders {
			assets::EntryLoad		   loaded;
			ActionEntriesLoad		   actions;
			ecs::testing::WiredChains wired;
		};
	} // namespace

	/// `entries` loaded with kSyntheticOrders and kDawdleAction beside the shipped behaviors and actions, and wired into
	/// the world with an ActionSystem of their actions.
	std::unique_ptr<SyntheticOrders> wireSyntheticOrders(World& world, const ecs::testing::SyntheticEntries& entries) {
		entries.write("orders/orders.xml", kSyntheticOrders);
		entries.write("actions/dawdle.xml", kDawdleAction);
		auto orders = std::make_unique<SyntheticOrders>();
		orders->loaded = entries.load();
		EXPECT_TRUE(orders->loaded.errors.empty()) << ::testing::PrintToString(orders->loaded.errors);
		orders->actions = resolveActionEntries(orders->loaded.library);
		EXPECT_TRUE(orders->actions.errors.empty()) << ::testing::PrintToString(orders->actions.errors);
		world.registerSystem<ActionSystem>(orders->actions.actions);
		orders->wired = ecs::testing::WiredChains::of(orders->loaded.library, orders->actions.actions, &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary());
		EXPECT_TRUE(orders->wired.errors.empty()) << ::testing::PrintToString(orders->wired.errors);
		ecs::testing::wireChains(world, orders->loaded.library, orders->wired);
		return orders;
	}

	// An order he no longer holds (he left the colony) is taken off at his next decision even mid an interruptable action,
	// which a lower rung could not otherwise interrupt.
	TEST_F(AIDecisionSystemTest, AnOrderNoLongerHeldIsTakenOffMidAnInterruptableAction) {
		const ecs::testing::SyntheticEntries entries(
			"dawdle-order",
			ecs::testing::SyntheticEntryOptions{.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped, .shippedFolders = {"behaviors", "actions"}}
		);
		const auto orders = wireSyntheticOrders(*world, entries);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Action>(colonist, Action{});
		ChainTarget here;
		here.identity = PointPlace{};
		here.position = kLanding;
		here.goal = kLanding;
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.issueOrder(colonist, orders->loaded.library.findOrder("dawdle_here"), here), AIDecisionSystem::OrderRefusal::None);
		world->update(0.016F);
		ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "dawdle"));
		ASSERT_TRUE(world->getComponent<Action>(colonist)->interruptable);

		leaveColony(*world, colonist);
		for (int tick = 0; tick < 60; ++tick) {
			world->update(0.016F);
		}
		EXPECT_EQ(world->getComponent<PlayerOrder>(colonist), nullptr);
		EXPECT_FALSE(ecs::testing::isRunning(orders->loaded.library, *getTask(colonist), "dawdle_at_target")) << "he carried on with the order";
		world.reset();
	}

	// An order takes the target its `on` names: a place for one on the ground; for one on a capability, a thing he
	// remembers, by its key, whose definition has the capability. A target that does not fit leaves his order as it was.
	TEST_F(AIDecisionSystemTest, AnOrderTakesTheKindOfTargetItIsGivenOn) {
		auto& registry = assets::AssetRegistry::Get();
		assets::AssetDefinition cot;
		cot.defName = "Order_Cot";
		cot.capabilities.sleepable = assets::SleepableCapability{};
		registry.registerTestDefinition(std::move(cot));
		assets::AssetDefinition rock;
		rock.defName = "Order_Rock";
		registry.registerTestDefinition(std::move(rock));
		const ecs::testing::SyntheticEntries entries(
			"order-targets",
			ecs::testing::SyntheticEntryOptions{.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped, .shippedFolders = {"behaviors", "actions"}}
		);
		const auto orders = wireSyntheticOrders(*world, entries);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		auto&		   memory = *world->getComponent<Memory>(colonist);
		const auto	   remembered = [&](glm::vec2 at, const char* definition) {
			  const uint32_t id = registry.getDefNameId(definition);
			  memory.rememberWorldEntity(kLanding + at, id, registry.getCapabilityMask(id));
			  ChainTarget thing;
			thing.identity = placeKey(kLanding + at, id);
			  thing.defNameId = id;
			  thing.position = kLanding + at;
			  thing.goal = kLanding + at;
			  return thing;
		};
		const ChainTarget cotTarget = remembered({3.0F, 0.0F}, "Order_Cot");
		const ChainTarget rockTarget = remembered({-3.0F, 0.0F}, "Order_Rock");
		ASSERT_NE(memory.getWorldEntity(*cotTarget.thing()), nullptr) << "a thing is keyed in memory as the test keys it";
		ChainTarget forgotten = cotTarget;
		forgotten.identity = placeKey(fromLanding(9.0F, 9.0F), cotTarget.defNameId);
		forgotten.position = fromLanding(9.0F, 9.0F);
		// A thing's kind is its key, so a thing with none is no thing: an unresolved target.
		ChainTarget keyless = cotTarget;
		keyless.identity = std::monostate{};
		ChainTarget place;
		place.identity = PointPlace{};
		place.position = fromLanding(2.0F, 2.0F);

		auto&		 decisions = world->getSystem<AIDecisionSystem>();
		const auto	 lieDown = orders->loaded.library.findOrder("lie_down");
		const auto	 dawdleHere = orders->loaded.library.findOrder("dawdle_here");
		using Refusal = AIDecisionSystem::OrderRefusal;
		ASSERT_EQ(decisions.issueOrder(colonist, lieDown, cotTarget), Refusal::None) << "a remembered thing with the capability";
		EXPECT_EQ(decisions.issueOrder(colonist, lieDown, rockTarget), Refusal::WrongTarget) << "a remembered thing without it";
		EXPECT_EQ(decisions.issueOrder(colonist, lieDown, forgotten), Refusal::WrongTarget) << "a key he does not remember";
		EXPECT_EQ(decisions.issueOrder(colonist, lieDown, keyless), Refusal::WrongTarget) << "a thing with no key";
		EXPECT_EQ(decisions.issueOrder(colonist, dawdleHere, keyless), Refusal::WrongTarget) << "a thing with no key, on the ground";
		EXPECT_EQ(decisions.issueOrder(colonist, lieDown, place), Refusal::WrongTarget) << "a place for an order on a capability";
		EXPECT_EQ(decisions.issueOrder(colonist, dawdleHere, cotTarget), Refusal::WrongTarget) << "a thing for an order on the ground";
		const auto* held = world->getComponent<PlayerOrder>(colonist);
		ASSERT_NE(held, nullptr);
		EXPECT_EQ(held->order, lieDown) << "the order he holds is unchanged";
		EXPECT_EQ(held->target.identity, cotTarget.identity);
		world.reset();
	}

	TEST_F(AIDecisionSystemTest, TraceOptionsSortedByPriority) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Give colonist food to suppress Gather Food option
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);
		addItem(*inventory, "Berry", 1);

		// Add berry bush for hunger - uses Harvestable
		addKnownEntity(colonist, {5.0F, 0.0F}, kBerryBushDefId, assets::CapabilityType::Harvestable);

		// Set up varying need levels
		setNeedValue(colonist, "hunger", 40.0F);   // Actionable
		setNeedValue(colonist, "thirst", 100.0F);  // Satisfied
		setNeedValue(colonist, "energy", 100.0F);  // Satisfied
		setNeedValue(colonist, "bladder", 100.0F); // Satisfied

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		ASSERT_GE(trace->options.size(), 2u);

		// Verify options are sorted by the (tier, score) key: each option is >= the next, i.e. the
		// next is never strictly higher priority than the previous.
		for (size_t i = 1; i < trace->options.size(); ++i) {
			const auto& prev = trace->options[i - 1];
			const auto& curr = trace->options[i];
			EXPECT_FALSE(EvaluatedOption::higherPriority(curr, prev)) << "Options not sorted at index " << i;
		}
	}

	TEST_F(AIDecisionSystemTest, TraceMarksFirstActionableAsSelected) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Give colonist berries so hunger has a valid fulfillment path
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Berry", 3);

		// Hunger needs attention
		setNeedValue(colonist, "hunger", 40.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);

		// Should have exactly one Selected option
		int					   selectedCount = 0;
		const EvaluatedOption* selected = nullptr;
		for (const auto& option : trace->options) {
			if (option.status == OptionStatus::Selected) {
				selectedCount++;
				selected = &option;
			}
		}

		EXPECT_EQ(selectedCount, 1);
		ASSERT_NE(selected, nullptr);

		// Selected option should be the first in sorted order (highest priority)
		EXPECT_EQ(selected, &trace->options[0]);
	}

	TEST_F(AIDecisionSystemTest, TraceShowsNoSourceWhenNotInMemory) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Hunger needs attention, but NO food in memory
		setNeedValue(colonist, "hunger", 40.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);

		// Find the hunger option
		const EvaluatedOption* hungerOption = nullptr;
		for (const auto& option : trace->options) {
			if (isHungerNeedOption(option)) {
				hungerOption = &option;
				break;
			}
		}

		ASSERT_NE(hungerOption, nullptr);
		EXPECT_EQ(hungerOption->status, OptionStatus::NoSource);
		EXPECT_TRUE(describeOption(*world, *hungerOption).find("no known source") != std::string::npos);
	}

	TEST_F(AIDecisionSystemTest, TraceShowsSatisfiedForHighNeeds) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Give colonist food to suppress Gather Food option
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);
		addItem(*inventory, "Berry", 1);

		// All needs fully satisfied
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);

		// All need options should be Satisfied
		for (const auto& option : trace->options) {
			if (option.needSlot != kNoNeedSlot) {
				EXPECT_EQ(option.status, OptionStatus::Satisfied)
					<< "Need slot " << static_cast<int>(option.needSlot) << " should be Satisfied";
			}
		}
	}

	TEST_F(AIDecisionSystemTest, TraceGroundFallbackForEnergyAndBladder) {
		auto colonist = createHuman({5.0F, 5.0F});

		// Energy and Bladder need attention, no entities in memory
		// Note: Energy/Bladder seek threshold is 30%, so values must be < 30% to be actionable
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 25.0F);  // Actionable (below 30% threshold)
		setNeedValue(colonist, "bladder", 20.0F); // Actionable (below 30% threshold)

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);

		// Find energy and bladder options
		const EvaluatedOption* energyOption = nullptr;
		const EvaluatedOption* bladderOption = nullptr;
		for (const auto& option : trace->options) {
			if (option.needSlot == ecs::testing::shippedNeedSlot("energy")) {
				energyOption = &option;
			} else if (option.needSlot == ecs::testing::shippedNeedSlot("bladder")) {
				bladderOption = &option;
			}
		}

		// Both should be Available (ground fallback), not NoSource
		ASSERT_NE(energyOption, nullptr);
		ASSERT_NE(bladderOption, nullptr);

		// One is Selected, other is Available (both are actionable with ground fallback)
		bool energyActionable = energyOption->status == OptionStatus::Selected || energyOption->status == OptionStatus::Available;
		bool bladderActionable = bladderOption->status == OptionStatus::Selected || bladderOption->status == OptionStatus::Available;
		EXPECT_TRUE(energyActionable) << "Energy should be actionable with ground fallback";
		EXPECT_TRUE(bladderActionable) << "Bladder should be actionable with ground fallback";

		// Energy sleeps where he stands; Bladder takes a spot drawn within 20 m of him.
		ASSERT_TRUE(energyOption->targetPosition.has_value());
		ASSERT_TRUE(bladderOption->targetPosition.has_value());
		EXPECT_NEAR(world::offset(kLanding, *energyOption->targetPosition).x, 5.0F, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, *energyOption->targetPosition).y, 5.0F, ecs::test::kPlaceRoundingMeters);
		EXPECT_LE(glm::distance(world::offset(kLanding, *bladderOption->targetPosition), glm::vec2(5.0F, 5.0F)), 20.0F);
		EXPECT_GT(bladderOption->distanceToTarget, 0.0F) << "a drawn spot, not the fallback where he stands";
	}

	TEST_F(AIDecisionSystemTest, TraceTaskMatchesSelectedOption) {
		auto& registry = assets::AssetRegistry::Get();
		assets::AssetDefinition berryBush;
		berryBush.defName = "Flora_BerryBush";
		berryBush.label = "Berry Bush";
		berryBush.capabilities.harvestable = assets::HarvestableCapability{};
		berryBush.capabilities.harvestable->yieldDefName = "Berry";
		berryBush.capabilities.harvestable->requiredToolType = "";
		registry.registerTestDefinition(std::move(berryBush));
		auto colonist = createHuman({0.0F, 0.0F});

		// A berry bush yielding edible Berry, the food the Hunger option walks to
		glm::vec2 berryPosition = {8.0F, 3.0F};
		addKnownEntity(colonist, berryPosition, registry.getDefNameId("Flora_BerryBush"), assets::CapabilityType::Harvestable);

		// Hunger needs attention
		setNeedValue(colonist, "hunger", 40.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		auto* task = getTask(colonist);
		ASSERT_NE(trace, nullptr);
		ASSERT_NE(task, nullptr);

		// Get selected option from trace
		const auto* selected = trace->getSelected();
		ASSERT_NE(selected, nullptr);

		// Task should match selected option
		ASSERT_TRUE(task->chain.active());
		EXPECT_EQ(task->chain.frames[0].chain, selected->chain) << "the task runs the selected option's chain";
		EXPECT_EQ(task->chain.entryKind, ChainEntryKind::Need) << "a need's chain, as the Hunger option is";
		EXPECT_EQ(task->reason, describeOption(*world, *selected));
		EXPECT_NE(task->chain.needs & getNeeds(colonist)->bitOf("hunger"), 0) << "the task serves Hunger";
		if (selected->targetPosition.has_value()) {
			EXPECT_NEAR(world::offset(kLanding, task->targetPosition).x, world::offset(kLanding, *selected->targetPosition).x, ecs::test::kPlaceRoundingMeters);
			EXPECT_NEAR(world::offset(kLanding, task->targetPosition).y, world::offset(kLanding, *selected->targetPosition).y, ecs::test::kPlaceRoundingMeters);
		}
	}

	TEST_F(AIDecisionSystemTest, TraceClearedOnReEvaluation) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		auto colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Appearance>(colonist, Appearance{"Human"});
		world->addComponent<Action>(colonist, Action{});

		// Give colonist food to suppress Gather Food option
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);
		addItem(*inventory, "Berry", 1);

		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);
		setNeedValue(colonist, "digestion", 100.0F);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);

		ASSERT_NE(trace->getSelected(), nullptr);
		EXPECT_FALSE(describeOption(*world, *trace->getSelected()).empty());

		// Trigger re-evaluation by simulating arrival
		task->state = TaskState::Arrived;
		world->update(0.016F);

		// Trace should be rebuilt (may have same or different summary)
		// The key is that it's still valid
		ASSERT_NE(trace->getSelected(), nullptr);
		EXPECT_FALSE(describeOption(*world, *trace->getSelected()).empty());
		// Still has all options (6 needs + wander, no Gather Food since has food), and the satisfied row of Recreation,
		// which the shipped chains wired here meet; without the chains wired Recreation has no row.
		EXPECT_EQ(trace->options.size(), 8u);
	}

	// =============================================================================
	// (tier, score) arbitration key tests
	//
	// These pin the KEY semantics on bare EvaluatedOptions: tier is set directly, as an offer sets
	// it. The rung each offer takes is exercised end-to-end by the
	// "...Classifies..." integration tests further down, which build a real DecisionTrace through
	// world->update() and assert the tier the system stamped on the resulting option.
	// Each tier is a rung of the shipped ladder, by name (rungNamed), and score is computeScore's sum.
	// =============================================================================

	namespace {
		[[nodiscard]] float distanceFactorAt(float meters) { return assets::PriorityConfig::Get().calculateDistanceFactor(meters); }
	} // namespace

	// Tier dominance: a committed_work option, even FAR away (low score), beats an ordinary_need
	// actionable-need option that is RIGHT HERE (max score). The guarantee is the key's tier,
	// compared first, with no floor constant.
	TEST_F(AIDecisionSystemTest, TierDominanceWorkOrderBeatsNearerNeed) {
		EvaluatedOption farWorkOrder;
		farWorkOrder.status = OptionStatus::Available;
		farWorkOrder.tier = rungNamed("committed_work");
		farWorkOrder.distanceFactor = distanceFactorAt(59.0F);
		farWorkOrder.skillBonus = 0;
		farWorkOrder.score = farWorkOrder.computeScore();

		EvaluatedOption nearNeed;
		nearNeed.needSlot = ecs::testing::shippedNeedSlot("hunger");
		nearNeed.needsServed = 1;
		nearNeed.status = OptionStatus::Available;
		nearNeed.tier = rungNamed("ordinary_need");
		nearNeed.distanceFactor = distanceFactorAt(0.0F); // right here
		nearNeed.skillBonus = 100;						  // pile on a within-tier term
		nearNeed.score = nearNeed.computeScore();

		EXPECT_LT(farWorkOrder.score, nearNeed.score) << "sanity: the work order has the LOWER score";
		EXPECT_TRUE(EvaluatedOption::higherPriority(farWorkOrder, nearNeed))
			<< "committed_work must beat ordinary_need regardless of score (no floor needed)";
		EXPECT_FALSE(EvaluatedOption::higherPriority(nearNeed, farWorkOrder));
	}

	// Opportunistic work can't preempt a work order: an opportunistic_work haul with a huge skill bonus
	// cannot outrank any committed_work option, even a far/zero-skill one.
	TEST_F(AIDecisionSystemTest, OpportunisticCannotPreemptWorkOrder) {
		EvaluatedOption opportunisticHaul;
		opportunisticHaul.status = OptionStatus::Available;
		opportunisticHaul.tier = rungNamed("opportunistic_work");
		opportunisticHaul.distanceFactor = distanceFactorAt(0.0F); // right here
		opportunisticHaul.skillBonus = 100;						  // max skill
		opportunisticHaul.waitingBonus = 200.0F;				  // longest wait
		opportunisticHaul.score = opportunisticHaul.computeScore();

		EvaluatedOption farWorkOrder;
		farWorkOrder.status = OptionStatus::Available;
		farWorkOrder.tier = rungNamed("committed_work");
		farWorkOrder.distanceFactor = distanceFactorAt(55.0F); // far
		farWorkOrder.score = farWorkOrder.computeScore();

		EXPECT_TRUE(EvaluatedOption::higherPriority(farWorkOrder, opportunisticHaul))
			<< "a committed_work order outranks an opportunistic_work haul regardless of score";
		EXPECT_FALSE(EvaluatedOption::higherPriority(opportunisticHaul, farWorkOrder));
	}

	// Within a tier, the nearest source wins even when a farther one has the max skill bonus. This
	// is the "chops the adjacent tree, not the one 70 m away" guarantee.
	TEST_F(AIDecisionSystemTest, WithinTierNearestDominatesSkill) {
		EvaluatedOption nearHarvest;
		nearHarvest.status = OptionStatus::Available;
		nearHarvest.tier = rungNamed("opportunistic_work");
		nearHarvest.distanceToTarget = 3.0F;
		nearHarvest.distanceFactor = distanceFactorAt(3.0F);
		nearHarvest.skillBonus = 0; // unskilled
		nearHarvest.score = nearHarvest.computeScore();

		EvaluatedOption farSkilledHarvest;
		farSkilledHarvest.status = OptionStatus::Available;
		farSkilledHarvest.tier = rungNamed("opportunistic_work");
		farSkilledHarvest.distanceToTarget = 70.0F;
		farSkilledHarvest.distanceFactor = distanceFactorAt(70.0F);
		farSkilledHarvest.skillBonus = 100; // max skill
		farSkilledHarvest.score = farSkilledHarvest.computeScore();

		EXPECT_TRUE(EvaluatedOption::higherPriority(nearHarvest, farSkilledHarvest))
			<< "nearest same-tier source wins even against max skill on a far one";
	}

	// Hysteresis: the in-progress option is NOT dropped for a same-tier challenger with a tiny score
	// advantage, but a clearly-closer same-tier target DOES overcome the hysteresis margin. The
	// in-progress option carries +hysteresisBonus (the InProgress bonus, 50).
	TEST_F(AIDecisionSystemTest, HysteresisResistsThrashButYieldsToClearlyCloser) {
		constexpr int16_t kHysteresis = 50; // = priority-tuning InProgress bonus

		// In-progress harvest at 30 m, with the stickiness margin applied, which is about 10 m of walk there.
		EvaluatedOption inProgress;
		inProgress.status = OptionStatus::Available;
		inProgress.tier = rungNamed("opportunistic_work");
		inProgress.distanceFactor = distanceFactorAt(30.0F);
		inProgress.hysteresisBonus = kHysteresis;
		inProgress.score = inProgress.computeScore();

		// A marginally closer challenger (29 m) with NO stickiness: the gain is far below the 50 margin,
		// so it must NOT win.
		EvaluatedOption tinyBetter;
		tinyBetter.status = OptionStatus::Available;
		tinyBetter.tier = rungNamed("opportunistic_work");
		tinyBetter.distanceFactor = distanceFactorAt(29.0F);
		tinyBetter.tiebreakId = 1;							  // distinct id; must still lose on score
		tinyBetter.score = tinyBetter.computeScore();

		EXPECT_TRUE(EvaluatedOption::higherPriority(inProgress, tinyBetter))
			<< "a tiny same-tier improvement must not overcome the hysteresis margin";

		// A clearly closer challenger (right here, 0 m): 30 m closer, a gain well past the 50 margin, so
		// the colonist DOES switch within a re-eval.
		EvaluatedOption clearlyCloser;
		clearlyCloser.status = OptionStatus::Available;
		clearlyCloser.tier = rungNamed("opportunistic_work");
		clearlyCloser.distanceFactor = distanceFactorAt(0.0F);
		clearlyCloser.tiebreakId = 2;
		clearlyCloser.score = clearlyCloser.computeScore();

		EXPECT_GT(clearlyCloser.score, inProgress.score)
			<< "sanity: the closer target's score beats the in-progress (hysteresis-boosted) score";
		EXPECT_TRUE(EvaluatedOption::higherPriority(clearlyCloser, inProgress))
			<< "a clearly-closer same-tier target overcomes hysteresis";
	}

	// Tiebreak determinism: equal (tier, score) resolves on tiebreakId ascending (the multiplayer
	// desync guard), never on container order.
	TEST_F(AIDecisionSystemTest, EqualKeyBreaksTiesOnTiebreakId) {
		EvaluatedOption a;
		a.tier = rungNamed("opportunistic_work");
		a.distanceFactor = distanceFactorAt(5.0F);
		a.score = a.computeScore();
		a.tiebreakId = 10;

		EvaluatedOption b = a; // identical tier+score
		b.tiebreakId = 20;

		EXPECT_TRUE(EvaluatedOption::higherPriority(a, b)) << "lower tiebreakId wins an exact tie";
		EXPECT_FALSE(EvaluatedOption::higherPriority(b, a));
	}

	TEST_F(AIDecisionSystemTest, TraceCriticalNeedHasHighestPriority) {
		auto colonist = createHuman({0.0F, 0.0F});

		// Give colonist berries so hunger has a valid fulfillment path
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Berry", 3);

		// Add water source for thirst
		addKnownEntity(colonist, {0.0F, 5.0F}, kWaterDefId, assets::CapabilityType::Drinkable);

		// Critical hunger, actionable thirst
		setNeedValue(colonist, "hunger", 5.0F);	 // Critical
		setNeedValue(colonist, "thirst", 40.0F); // Actionable
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		ASSERT_FALSE(trace->options.empty());

		// First option (highest priority) should be the critical hunger, classified on critical_need.
		const auto& first = trace->options[0];
		EXPECT_EQ(first.needSlot, ecs::testing::shippedNeedSlot("hunger"));
		EXPECT_EQ(first.status, OptionStatus::Selected);
		EXPECT_EQ(first.tier, rungNamed("critical_need")) << "a critical need is on critical_need";
	}

	// =============================================================================
	// Rung integration tests
	//
	// These build a REAL DecisionTrace through world->update() (the path that offers every
	// option on its rung) and assert the tier the system stamped onto the
	// resulting option. They cover each runtime classification rule from the spec Model table:
	// work-order Haul/Harvest -> committed_work, stocking Haul/Harvest -> opportunistic_work, gather
	// food -> idle (above wander), critical need -> critical_need, actionable need -> ordinary_need.
	// =============================================================================

	namespace {
		// Find the first option matching a predicate in a trace (nullptr if none).
		template <typename Pred>
		[[nodiscard]] const EvaluatedOption* findOption(const DecisionTrace& trace, Pred pred) {
			for (const auto& option : trace.options) {
				if (pred(option)) {
					return &option;
				}
			}
			return nullptr;
		}

		// Register a tool-less harvestable whose yield is a light, one-hand carryable RawMaterial, so
		// a non-overweight colonist that remembers it produces an Available Harvest option (both the
		// tool gate and the carry gate pass). Returns {harvestableId, yieldId}.
		struct HarvestableIds {
			uint32_t harvestableId;
			uint32_t yieldId;
		};
		[[nodiscard]] HarvestableIds registerHarvestableYielding(
			assets::AssetRegistry& registry, const std::string& harvestableDef, const std::string& yieldDef
		) {
			assets::AssetDefinition yield;
			yield.defName = yieldDef;
			yield.label = yieldDef;
			yield.handsRequired = 1;
			yield.category = assets::ItemCategory::RawMaterial;
			yield.capabilities.carryable = assets::CarryableCapability{1};
			yield.itemProperties = assets::ItemProperties{};
			yield.itemProperties->stackSize = 100;
			yield.itemProperties->massKg = 0.1F; // light: carry weight never binds the gate
			registry.registerTestDefinition(std::move(yield));

			assets::AssetDefinition harvestable;
			harvestable.defName = harvestableDef;
			harvestable.label = harvestableDef;
			harvestable.capabilities.harvestable = assets::HarvestableCapability{};
			harvestable.capabilities.harvestable->yieldDefName = yieldDef;
			harvestable.capabilities.harvestable->requiredToolType = ""; // tool-less: gate passes
			registry.registerTestDefinition(std::move(harvestable));

			return {registry.getDefNameId(harvestableDef), registry.getDefNameId(yieldDef)};
		}

		void satisfyAllNeeds(NeedsComponent& needs) {
			needs.get("hunger").value = 100.0F;
			needs.get("thirst").value = 100.0F;
			needs.get("energy").value = 100.0F;
			needs.get("bladder").value = 100.0F;
			needs.get("digestion").value = 100.0F;
		}
	} // namespace

	// A Harvest that provisions an active work order (its parent goal is a Craft) classifies on
	// committed_work: work toward a craft root is raised to committed_work, with no score bonus.
	TEST_F(AIDecisionSystemTest, WorkOrderHarvestClassifiesCommittedWork) {
		auto& registry = assets::AssetRegistry::Get();
		auto [bushId, stickId] = registerHarvestableYielding(registry, "Flora_WorkBush", "WorkStick");

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, {2.0F, 0.0F}, bushId, assets::CapabilityType::Harvestable);

		const auto station = world->createEntity();
		ecs::setPosition(*world, station, fromLanding(4.0F, 0.0F));
		makeStationNeed(station, "WorkStick", 2);

		// Parent Craft goal + its child Harvest goal (the provisioning step).
		GoalTask craft;
		craft.type = GoalType::Craft;
		craft.owner = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = station;
		craft.destinationPosition = fromLanding(4.0F, 0.0F);
		craft.status = GoalStatus::Blocked;
		const uint64_t craftId = GoalTaskRegistry::Get().createGoal(std::move(craft));

		GoalTask harvest;
		harvest.type = GoalType::Harvest;
		harvest.owner = GoalOwner::CraftingGoalSystem;
		harvest.destinationEntity = station;
		harvest.destinationPosition = fromLanding(4.0F, 0.0F);
		harvest.yieldDefNameId = stickId;
		harvest.parentGoalId = craftId;
		harvest.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(harvest));

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* harvestOption = findOption(*trace, [](const EvaluatedOption& o) { return onChain(o, "cut_and_carry_in"); });
		ASSERT_NE(harvestOption, nullptr) << "a work-order harvest option should be present";
		EXPECT_EQ(harvestOption->storagePriorityBias, 0) << "harvest feeding a Craft serves the work order, not stocking";
		EXPECT_EQ(harvestOption->tier, rungNamed("committed_work")) << "a work-order harvest classifies on committed_work";
	}

	// A stocking Harvest (owned by StorageGoalSystem, no Craft/Build parent) is opportunistic work:
	// it classifies on opportunistic_work, strictly below work orders.
	TEST_F(AIDecisionSystemTest, StockingHarvestClassifiesOpportunisticWork) {
		auto& registry = assets::AssetRegistry::Get();
		auto [bushId, stickId] = registerHarvestableYielding(registry, "Flora_StockBush", "StockStick");

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, {2.0F, 0.0F}, bushId, assets::CapabilityType::Harvestable);

		// A stocking harvest: StorageGoalSystem chops to fill a storage container toward its minimum. No Craft/Build
		// root, so it serves no work order and stays on opportunistic_work.
		(void)stickId;
		makeStockingHarvest({4.0F, 0.0F}, "StockStick");

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* harvestOption = findOption(*trace, [](const EvaluatedOption& o) { return onChain(o, "cut_and_carry_in"); });
		ASSERT_NE(harvestOption, nullptr) << "a stocking harvest option should be present";
		EXPECT_EQ(harvestOption->storagePriorityBias, assets::PriorityConfig::Get().getStoragePriorityWeight()) << "a Medium storage container";
		EXPECT_GT(harvestOption->belowMinimumBonus, 0.0F);
		EXPECT_EQ(harvestOption->tier, rungNamed("opportunistic_work")) << "a stocking harvest classifies on opportunistic_work";
	}

	// =============================================================================
	// Storage-to-storage pull (storage priority, Phase 2)
	// =============================================================================
	// A higher-priority destination storage container pulls items UP from strictly-lower-priority containers. The
	// helpers below register a one-hand carryable item and build storage containers (StorageConfiguration
	// + Inventory + Location + Appearance) whose Appearance defName resolves so ColonyStorageKnowledge
	// can key the storage container in memory.

	namespace {
		// Register a light one-hand carryable RawMaterial; returns its defNameId. Light so carry
		// weight never binds the pull's per-trip clamp.
		[[nodiscard]] uint32_t registerPullItem(assets::AssetRegistry& registry, const std::string& defName) {
			assets::AssetDefinition item;
			item.defName = defName;
			item.label = defName;
			item.handsRequired = 1;
			item.category = assets::ItemCategory::RawMaterial;
			item.capabilities.carryable = assets::CarryableCapability{1};
			item.itemProperties = assets::ItemProperties{};
			item.itemProperties->stackSize = 100;
			item.itemProperties->massKg = 0.1F;
			registry.registerTestDefinition(std::move(item));
			return registry.getDefNameId(defName);
		}

		// Register a storage container asset def (Storage capability). One def is shared by all storage containers
		// in a test; its defName is what ColonyStorageKnowledge resolves from a storage container's Appearance.
		void registerStorageDef(assets::AssetRegistry& registry, const std::string& defName) {
			assets::AssetDefinition container;
			container.defName = defName;
			container.label = defName;
			container.capabilities.storage = assets::StorageCapability{};
			registry.registerTestDefinition(std::move(container));
		}
	} // namespace

	// 1. Pull from lower: a Low storage container holds Wood, a High storage container wants Wood -> a pull sourced from the
	//    Low storage container, delivering to the High storage container, ranked as stocking work.
	TEST_F(AIDecisionSystemTest, PullFromLowerPriorityStorageContainer) {
		auto& registry = assets::AssetRegistry::Get();
		const uint32_t woodId = registerPullItem(registry, "Wood");
		registerStorageDef(registry, "StorageContainer");
		const uint32_t containerDefId = registry.getDefNameId("StorageContainer");

		const glm::vec2 lowPos{2.0F, 0.0F};
		const glm::vec2 highPos{4.0F, 0.0F};
		const EntityID lowStorageContainer = makeStorageContainer(lowPos, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/10);
		const EntityID highStorageContainer =
			makeStorageContainer(highPos, "StorageContainer", "Wood", ecs::StoragePriority::High, /*qty=*/0, /*minAmount=*/5);

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, lowPos, containerDefId, assets::CapabilityType::Storage);
		addKnownEntity(colonist, highPos, containerDefId, assets::CapabilityType::Storage);

		makeUmbrellaGoal(highStorageContainer, highPos, woodId);

		world->update(0.016F);

		const auto* pull = findPullOption(*getTrace(colonist));
		ASSERT_NE(pull, nullptr) << "a high storage container should pull Wood from a low storage container";
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		EXPECT_EQ(getTask(colonist)->chain.source.entity(), lowStorageContainer);
		EXPECT_EQ(getTask(colonist)->chain.destination.entity(), highStorageContainer);
		// Stocking work is ordered by its destination's priority within its rung.
		EXPECT_EQ(pull->storagePriorityBias, 2 * assets::PriorityConfig::Get().getStoragePriorityWeight()) << "a High storage container";
		EXPECT_FLOAT_EQ(pull->belowMinimumBonus, assets::PriorityConfig::Get().calculateBelowMinimumBonus(1.0F)) << "all of it missing";
	}

#ifdef DEVELOPMENT_BUILD
	// What storage asks for of a food, which sizes a refill of it, is asked of the storage containers alone, however many marks
	// stand about, and of each once a decision, however many are short of it.
	TEST_F(AIDecisionSystemTest, WhatStorageAsksForIsReadOnceADecision) {
		auto& registry = assets::AssetRegistry::Get();
		(void)registerPullItem(registry, "Wood");
		assets::AssetDefinition food = *registry.getDefinition("Wood");
		food.defName = "Nut";
		food.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
		registry.registerTestDefinition(std::move(food));
		const uint32_t nutId = registry.getDefNameId("Nut");
		registerStorageDef(registry, "StorageContainer");
		for (int index = 0; index < 5; ++index) {
			const glm::vec2 at{static_cast<float>(index) * 4.0F, 10.0F};
			makeUmbrellaGoal(makeStorageContainer(at, "StorageContainer", "Nut", ecs::StoragePriority::Medium, /*qty=*/0, /*minAmount=*/5), at, nutId);
		}
		const glm::vec2 tooFar{kWorkDistanceLimitMeters + 100.0F, 0.0F};
		makeUmbrellaGoal(makeStorageContainer(tooFar, "StorageContainer", "Nut", ecs::StoragePriority::Medium, 0, 5), tooFar, nutId);
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, {-5.0F, 0.0F}, nutId, assets::CapabilityType::Carryable);
		const auto readsInADecision = [&] {
			const uint64_t before = storageRequestsRead();
			getTask(colonist)->clear();
			requestDecision(*getTask(colonist));
			world->update(0.016F);
			return storageRequestsRead() - before;
		};
		EXPECT_EQ(readsInADecision(), 5U);
		for (int index = 0; index < 50; ++index) {
			const glm::vec2 at{static_cast<float>(index), 20.0F};
			regionMark(nutId, at, "chop", kLanding + at);
		}
		EXPECT_EQ(readsInADecision(), 5U);
	}
#endif

	// 2. Never from same: two Medium storage containers both holding Wood -> NO pull between them (strict-< gate).
	TEST_F(AIDecisionSystemTest, NoPullBetweenSamePriorityStorageContainers) {
		auto& registry = assets::AssetRegistry::Get();
		const uint32_t woodId = registerPullItem(registry, "Wood");
		registerStorageDef(registry, "StorageContainer");
		const uint32_t containerDefId = registry.getDefNameId("StorageContainer");

		const glm::vec2 aPos{2.0F, 0.0F};
		const glm::vec2 bPos{4.0F, 0.0F};
		makeStorageContainer(aPos, "StorageContainer", "Wood", ecs::StoragePriority::Medium, /*qty=*/10);
		const EntityID containerB = makeStorageContainer(bPos, "StorageContainer", "Wood", ecs::StoragePriority::Medium, /*qty=*/10);

		auto colonist = createColonist({0.0F, 0.0F});
		makeHuman(colonist);
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, aPos, containerDefId, assets::CapabilityType::Storage);
		addKnownEntity(colonist, bPos, containerDefId, assets::CapabilityType::Storage);

		makeUmbrellaGoal(containerB, bPos, woodId);

		world->update(0.016F);

		EXPECT_EQ(findPullOption(*getTrace(colonist)), nullptr)
			<< "equal priority must not pull (strict-< gate)";
	}

	// 3. Never from higher: a High storage container holds Wood, a Low storage container wants Wood -> no pull from High into Low.
	TEST_F(AIDecisionSystemTest, NoPullFromHigherPriorityStorageContainer) {
		auto& registry = assets::AssetRegistry::Get();
		const uint32_t woodId = registerPullItem(registry, "Wood");
		registerStorageDef(registry, "StorageContainer");
		const uint32_t containerDefId = registry.getDefNameId("StorageContainer");

		const glm::vec2 highPos{2.0F, 0.0F};
		const glm::vec2 lowPos{4.0F, 0.0F};
		makeStorageContainer(highPos, "StorageContainer", "Wood", ecs::StoragePriority::High, /*qty=*/10);
		const EntityID lowStorageContainer = makeStorageContainer(lowPos, "StorageContainer", "Wood", ecs::StoragePriority::Low);

		auto colonist = createColonist({0.0F, 0.0F});
		makeHuman(colonist);
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, highPos, containerDefId, assets::CapabilityType::Storage);
		addKnownEntity(colonist, lowPos, containerDefId, assets::CapabilityType::Storage);

		makeUmbrellaGoal(lowStorageContainer, lowPos, woodId);

		world->update(0.016F);

		EXPECT_EQ(findPullOption(*getTrace(colonist)), nullptr)
			<< "a low storage container must not pull from a higher storage container";
	}

	// 7. Within-tier ordering: a Critical-dest pull and a Medium-dest pull -> both on opportunistic_work, the
	//    Critical-dest pull has the higher score and is Selected.
	TEST_F(AIDecisionSystemTest, PullCriticalDestinationOutscoresLowWithinOpportunisticWork) {
		auto& registry = assets::AssetRegistry::Get();
		const uint32_t woodId = registerPullItem(registry, "Wood");
		registerStorageDef(registry, "StorageContainer");
		const uint32_t containerDefId = registry.getDefNameId("StorageContainer");

		// One shared Low source feeds BOTH a Medium dest and a Critical dest (Low < both, so each is a
		// legal pull). Both pulls are opportunistic_work; the Critical destination's bias gives it the higher score.
		const glm::vec2 lowSrcPos{2.0F, 0.0F};
		const glm::vec2 medDestPos{4.0F, 0.0F};
		const glm::vec2 critDestPos{6.0F, 0.0F};
		makeStorageContainer(lowSrcPos, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/10);
		const EntityID medStorageContainer = makeStorageContainer(medDestPos, "StorageContainer", "Wood", ecs::StoragePriority::Medium);
		const EntityID critStorageContainer = makeStorageContainer(critDestPos, "StorageContainer", "Wood", ecs::StoragePriority::Critical);

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, lowSrcPos, containerDefId, assets::CapabilityType::Storage);
		addKnownEntity(colonist, medDestPos, containerDefId, assets::CapabilityType::Storage);
		addKnownEntity(colonist, critDestPos, containerDefId, assets::CapabilityType::Storage);

		const uint64_t medGoal = makeUmbrellaGoal(medStorageContainer, medDestPos, woodId);
		const uint64_t critGoal = makeUmbrellaGoal(critStorageContainer, critDestPos, woodId);

		world->update(0.016F);

		const auto pullChain = ecs::testing::shippedEntries().findChain("haul_from_container");
		const auto pullTo = [&](uint64_t goal) {
			return findOption(*getTrace(colonist), [&](const EvaluatedOption& o) { return o.chain == pullChain && o.chainGoalId == goal; });
		};
		const auto* medPull = pullTo(medGoal);
		const auto* critPull = pullTo(critGoal);
		ASSERT_NE(medPull, nullptr);
		ASSERT_NE(critPull, nullptr);
		EXPECT_EQ(medPull->tier, rungNamed("opportunistic_work")) << "stocking pulls stay on opportunistic_work";
		EXPECT_EQ(critPull->tier, rungNamed("opportunistic_work")) << "stocking pulls stay on opportunistic_work";
		EXPECT_GT(critPull->score, medPull->score) << "Critical destination outscores Medium within the tier";
		ASSERT_NE(getTrace(colonist)->getSelected(), nullptr);
		EXPECT_EQ(getTrace(colonist)->getSelected()->chainGoalId, critGoal);
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		EXPECT_EQ(getTask(colonist)->chain.destination.entity(), critStorageContainer);
	}

	// 8. Discovery-gating: the source storage container is NOT in any colonist's memory -> no pull option (no god-view).
	TEST_F(AIDecisionSystemTest, PullRequiresColonyToKnowSourceStorageContainer) {
		auto& registry = assets::AssetRegistry::Get();
		const uint32_t woodId = registerPullItem(registry, "Wood");
		registerStorageDef(registry, "StorageContainer");
		const uint32_t containerDefId = registry.getDefNameId("StorageContainer");

		const glm::vec2 lowPos{2.0F, 0.0F};
		const glm::vec2 highPos{4.0F, 0.0F};
		makeStorageContainer(lowPos, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/10);
		const EntityID highStorageContainer = makeStorageContainer(highPos, "StorageContainer", "Wood", ecs::StoragePriority::High);

		auto colonist = createColonist({0.0F, 0.0F});
		makeHuman(colonist);
		satisfyAllNeeds(*getNeeds(colonist));
		// Knows the DESTINATION storage container only; the source Low storage container is deliberately unknown.
		addKnownEntity(colonist, highPos, containerDefId, assets::CapabilityType::Storage);

		makeUmbrellaGoal(highStorageContainer, highPos, woodId);

		world->update(0.016F);

		EXPECT_EQ(findPullOption(*getTrace(colonist)), nullptr)
			<< "an unknown source storage container must not be pulled from (no magic discovery)";
	}

	// 9b. A two-hand carry finishes its delivery when the source is drained mid-carry (the second-haul
	//     abandonment). The colonist withdraws a full armful, then the source sits at its OWN min so no pull is
	//     offered, and storage container B, stocked from elsewhere meanwhile, takes only part of the armful. An
	//     un-stowable armful walked off with strands the Wood in his hands. The delivery he is on is kept, nothing
	//     drops, and the deposit stops at B's configured max with the surplus still carried.
	TEST_F(AIDecisionSystemTest, TwoHandPullHoldsAgainstWanderWhenSourceDrainedMidCarry) {
		auto& registry = assets::AssetRegistry::Get();
		// REAL two-hand Wood (handsRequired==2): rides in both hands, can't stow -> a switch drops it.
		assets::AssetDefinition woodDef;
		woodDef.defName = "Wood";
		woodDef.label = "Wood";
		woodDef.handsRequired = 2;
		woodDef.category = assets::ItemCategory::RawMaterial;
		woodDef.capabilities.carryable = assets::CarryableCapability{1};
		woodDef.itemProperties = assets::ItemProperties{};
		woodDef.itemProperties->stackSize = 40;
		woodDef.itemProperties->massKg = 2.5F;
		registry.registerTestDefinition(std::move(woodDef));
		const uint32_t woodId = registry.getDefNameId("Wood");
		registerStorageDef(registry, "StorageContainer");
		const uint32_t containerDefId = registry.getDefNameId("StorageContainer");

		// Source A (Low) holds 14 above its OWN min of 8, the armful he can carry; dest B (High) holds none and takes
		// up to 20.
		const glm::vec2 srcPos{2.0F, 0.0F};
		const glm::vec2 destPos{4.0F, 0.0F};
		const EntityID	sourceContainer = makeStorageContainer(srcPos, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/22, /*min=*/8);
		const EntityID	destinationContainer =
			makeStorageContainer(destPos, "StorageContainer", "Wood", ecs::StoragePriority::High, /*qty=*/0, /*min=*/20, /*max=*/20);

		// Standing on A, so he withdraws at once; nothing moves him on to B until he is walked there.
		auto colonist = createHuman(srcPos);
		satisfyAllNeeds(*getNeeds(colonist)); // all needs met -> idle; the only floor option is Wander
		addKnownEntity(colonist, srcPos, containerDefId, assets::CapabilityType::Storage);
		addKnownEntity(colonist, destPos, containerDefId, assets::CapabilityType::Storage);
		const uint64_t haulId = makeUmbrellaGoal(destinationContainer, destPos, woodId);

		world->update(0.016F);
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		auto* task = getTask(colonist);
		for (int frame = 0; frame < 100 && !task->chain.goodsTaken; ++frame) {
			world->update(0.1F);
		}
		ASSERT_TRUE(task->chain.goodsTaken) << "the armful was never withdrawn";
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_EQ(ecs::handHeldQuantity(*inventory, "Wood"), 14U) << "seat the full armful into both hands";
		ASSERT_EQ(world->getComponent<Inventory>(sourceContainer)->getQuantity("Wood"), 8U) << "A sits at its own min";
		const uint64_t instance = task->instanceId;

		// B gets 13 from elsewhere: it still wants 7 of the 14 carried.
		addItem(*world->getComponent<Inventory>(destinationContainer), "Wood", 13);
		requestDecision(*task);
		world->update(0.016F);

		// The bug's trigger must be present: the source offers no pull.
		ASSERT_EQ(findPullOption(*getTrace(colonist)), nullptr)
			<< "source drained to its min -> no pull option offered (the trigger for the Wander abandonment)";
		const auto* selected = getTrace(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_EQ(selected->chain, ecs::testing::shippedEntries().findChain("carry_in")) << "the armful's carry-in to B outranks Wander";
		EXPECT_EQ(selected->chainGoalId, haulId);

		// It is the delivery the colonist is already on: kept as it is, not cleared and re-selected.
		EXPECT_TRUE(running(colonist, "haul_from_container")) << "the armful's delivery to B lost to Wander";
		EXPECT_EQ(task->instanceId, instance) << "the delivery was replaced, not kept";
		EXPECT_EQ(task->chain.destination.entity(), destinationContainer) << "still delivering to the dest storage container";
		EXPECT_TRUE(inventory->isHolding("Wood")) << "the two-hand armful stayed in hands (not stranded by a wander)";
		EXPECT_EQ(ecs::handHeldQuantity(*inventory, "Wood"), 14U) << "the full armful is intact -- nothing dropped";

		// Walked to B, the deposit stops at B's max and the rest stays in hand.
		world->registerSystem<MovementSystem>();
		world->registerSystem<PhysicsSystem>();
		for (int frame = 0; frame < 100 && world->getComponent<Inventory>(destinationContainer)->getQuantity("Wood") < 20U; ++frame) {
			world->update(0.1F);
		}
		EXPECT_FALSE(running(colonist, "haul_from_container")) << "the delivery did not end at B";
		EXPECT_EQ(world->getComponent<Inventory>(destinationContainer)->getQuantity("Wood"), 20U) << "never past the configured max";
		EXPECT_EQ(ecs::handHeldQuantity(*inventory, "Wood"), 7U) << "the surplus stays carried";
	}

	// Runtime hysteresis, driven through world->update() (the static comparator test above only pins
	// the KEY math on hand-built options). A colonist committed to harvesting bush A must NOT thrash
	// to an equidistant same-tier bush B on the next re-eval (the in-progress option carries the +50
	// margin), but DOES switch to a third bush C placed clearly closer (its distance factor beats the
	// in-progress score plus the margin). Only AIDecisionSystem runs in this fixture, so the colonist
	// never physically arrives; distances stay fixed and the committed Task target is the assertion.
	TEST_F(AIDecisionSystemTest, HysteresisHoldsThenYieldsThroughUpdate) {
		auto& registry = assets::AssetRegistry::Get();
		auto [bushId, stickId] = registerHarvestableYielding(registry, "Flora_HystBush", "HystStick");

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist)); // idle of needs: only the stocking harvest competes

		// Two equidistant harvestable sources (30 m each). The 50 margin is worth about 10 m of walk
		// here: B at the same distance can never overcome A's stickiness.
		addKnownEntity(colonist, {30.0F, 0.0F}, bushId, assets::CapabilityType::Harvestable);  // A
		addKnownEntity(colonist, {0.0F, 30.0F}, bushId, assets::CapabilityType::Harvestable);  // B

		// A stocking goal makes both bushes Available opportunistic_work harvest options.
		(void)stickId;
		makeStockingHarvest({2.0F, 2.0F}, "HystStick", /*minAmount=*/100);

		// First re-eval: the system commits to one of the two equidistant bushes (deterministic via
		// tiebreakId). Capture that target; it is now the in-progress option.
		world->update(0.5F);
		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		ASSERT_TRUE(running(colonist, "cut_and_carry_in")) << "colonist commits to the stocking harvest";
		ASSERT_NE(task->chain.source.thing(), nullptr) << "a concrete harvest target was selected";
		const PlaceKey committedTarget = *task->chain.source.thing();

		// Second re-eval with the equidistant sibling still present: the in-progress target holds.
		// Its +50 hysteresis margin is unbeatable by an equal-distance, equal-skill challenger.
		world->update(0.5F);
		EXPECT_EQ(std::get<PlaceKey>(task->chain.source.identity), committedTarget)
			<< "an equidistant same-tier sibling must not overcome the hysteresis margin (no thrash)";

		// Now introduce a clearly-closer source (5 m vs 30 m: 25 m closer, far beyond the ~10 m margin).
		// Its shorter walk outweighs the margin. The next re-eval switches.
		addKnownEntity(colonist, {5.0F, 0.0F}, bushId, assets::CapabilityType::Harvestable);  // C
		world->update(0.5F);
		EXPECT_TRUE(running(colonist, "cut_and_carry_in"));
		EXPECT_NE(std::get<PlaceKey>(task->chain.source.identity), committedTarget)
			<< "a clearly-closer same-tier target overcomes hysteresis and wins the switch";
	}

	// The margin holds against a source closer by less than it: a bush he learns of 2 m nearer than the one his cut walks
	// to (well inside the ~10 m the margin is worth) does not take the cut.
	TEST_F(AIDecisionSystemTest, HysteresisHoldsARunningCutAgainstASlightlyNearerSource) {
		auto& registry = assets::AssetRegistry::Get();
		auto [bushId, stickId] = registerHarvestableYielding(registry, "Flora_HystBush", "HystStick");
		(void)stickId;
		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, {30.0F, 0.0F}, bushId, assets::CapabilityType::Harvestable);
		makeStockingHarvest({2.0F, 2.0F}, "HystStick", /*minAmount=*/100);

		world->update(0.5F);
		auto* task = getTask(colonist);
		ASSERT_TRUE(running(colonist, "cut_and_carry_in"));
		const PlaceKey committedTarget = std::get<PlaceKey>(task->chain.source.identity);

		addKnownEntity(colonist, {0.0F, 28.0F}, bushId, assets::CapabilityType::Harvestable);
		const auto decidedAt = getTrace(colonist)->evaluatedAt;
		requestDecision(*task);
		world->update(0.016F);
		ASSERT_NE(getTrace(colonist)->evaluatedAt, decidedAt) << "he did not decide again";
		EXPECT_TRUE(running(colonist, "cut_and_carry_in"));
		EXPECT_EQ(std::get<PlaceKey>(task->chain.source.identity), committedTarget)
			<< "a source nearer by less than the margin took the running cut";
	}

	// With no room for what a cut gives, the cut is listed as having no room only for a colonist who could do it with his
	// hands free: he knows a thing to cut, may cut it, and has its tool or knows of one to get.
	TEST_F(AIDecisionSystemTest, AFullArmfulHidesOnlyACutHeCouldOtherwiseDo) {
		auto& registry = assets::AssetRegistry::Get();
		const uint32_t treeId = registerHarvestableYielding(registry, "Flora_ArmfulTree", "ArmfulWood").harvestableId;
		auto&		   tree = const_cast<assets::AssetDefinition&>(*registry.getDefinition("Flora_ArmfulTree"));
		tree.capabilities.harvestable->requiredToolType = "Axe";
		tree.capabilities.harvestable->orderKind = "chop";
		auto& wood = const_cast<assets::AssetDefinition&>(*registry.getDefinition("ArmfulWood"));
		wood.handsRequired = 2;
		wood.itemProperties->massKg = 2.5F;
		assets::AssetDefinition axe;
		axe.defName = "ArmfulAxe";
		axe.label = axe.defName;
		axe.handsRequired = 1;
		axe.category = assets::ItemCategory::Tool;
		axe.toolType = "Axe";
		axe.capabilities.carryable = assets::CarryableCapability{1};
		axe.itemProperties = assets::ItemProperties{};
		axe.itemProperties->stackSize = 1;
		axe.itemProperties->massKg = 1.0F;
		registry.registerTestDefinition(std::move(axe));
		makeStockingHarvest({2.0F, 2.0F}, "ArmfulWood", /*minAmount=*/200);

		enum class Axe : uint8_t { None, InThePack, Lying };
		const auto listed = [&](bool knowsTree, Axe axeIs, bool mayCut) {
			const EntityID colonist = createHuman({0.0F, 0.0F});
			satisfyAllNeeds(*getNeeds(colonist));
			auto&		   inventory = *world->getComponent<Inventory>(colonist);
			const uint32_t armful = ecs::cargoUnitsPerTrip(registry, "ArmfulWood", inventory.carryCapacityKg);
			inventory.leftHand = ItemStack{"ArmfulWood", armful};
			inventory.rightHand = ItemStack{"ArmfulWood", armful};
			if (knowsTree) {
				addKnownEntity(colonist, {10.0F, 0.0F}, treeId, assets::CapabilityType::Harvestable);
			}
			if (axeIs == Axe::InThePack) {
				spend(*world, inventory.addItem(makeGoods(*world, "ArmfulAxe", 1)));
			} else if (axeIs == Axe::Lying) {
				const EntityID pile = world->createEntity();
				ecs::setPosition(*world, pile, fromLanding(0.0F, 6.0F));
				makeLoosePile(*world, pile, fromLanding(0.0F, 6.0F), makeGoods(*world, "ArmfulAxe", 1));
				addKnownEntity(colonist, {0.0F, 6.0F}, registry.getDefNameId("ArmfulAxe"), assets::CapabilityType::Carryable);
			}
			if (!mayCut) {
				const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
				setWorkPriority(*world, entries.workRows, colonist, entries.findWorkRow("gathering"), kWorkForbidden);
			}
			world->update(0.016F);
			const EvaluatedOption* cut = findOption(*getTrace(colonist), [&](const EvaluatedOption& option) {
				return onChain(option, "cut_and_carry_in") && option.status == OptionStatus::NoRoom;
			});
			EXPECT_FALSE(running(colonist, "cut_and_carry_in"));
			world->destroyEntity(colonist);
			return cut != nullptr;
		};
		EXPECT_TRUE(listed(true, Axe::InThePack, true));
		EXPECT_FALSE(listed(true, Axe::None, true)) << "he has no axe and knows of none";
		EXPECT_FALSE(listed(true, Axe::InThePack, false)) << "the player forbids him the cut";
		EXPECT_FALSE(listed(false, Axe::InThePack, true)) << "he knows no tree";
		EXPECT_TRUE(listed(true, Axe::Lying, true)) << "he could get the axe";
	}

	// The gather-food option (emitted when the colonist has no food and knows an edible harvestable)
	// classifies on idle and outranks the same-tier wander option by its idle row, though a walk scores below the 0 a wander
	// is pinned to.
	TEST_F(AIDecisionSystemTest, GatherFoodClassifiesIdleAndBeatsWander) {
		auto& registry = assets::AssetRegistry::Get();
		// A harvestable yielding the already-registered edible Berry, so the gather-food path fires.
		assets::AssetDefinition berryBush;
		berryBush.defName = "Flora_BerryBush";
		berryBush.label = "Berry Bush";
		berryBush.capabilities.harvestable = assets::HarvestableCapability{};
		berryBush.capabilities.harvestable->yieldDefName = "Berry";
		berryBush.capabilities.harvestable->requiredToolType = "";
		registry.registerTestDefinition(std::move(berryBush));
		const uint32_t berryBushId = registry.getDefNameId("Flora_BerryBush");

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist)); // all needs met -> idle tier; no food in inventory
		// A nearby edible harvestable: drives the gather-food option (and a reachable food source).
		addKnownEntity(colonist, {3.0F, 0.0F}, berryBushId, assets::CapabilityType::Harvestable);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);

		const auto* gatherFood = findOption(*trace, isGatherFoodOption);
		const auto* wander = findOption(*trace, isWanderOption);
		ASSERT_NE(gatherFood, nullptr) << "an empty-inventory colonist with a known edible source gathers food";
		ASSERT_NE(wander, nullptr) << "wander is always offered as the idle floor";

		EXPECT_EQ(gatherFood->tier, rungNamed("idle")) << "gathering food is idle";
		EXPECT_EQ(wander->tier, rungNamed("idle")) << "wander is idle";
		EXPECT_FLOAT_EQ(wander->score, 0.0F) << "a wander has no walk to weigh";
		EXPECT_LT(gatherFood->score, wander->score) << "the bush is a walk off";
		EXPECT_TRUE(EvaluatedOption::higherPriority(*gatherFood, *wander))
			<< "gather-food's idle row comes before a wander's, whatever their scores";
	}

	// Within the idle rung, the gather-food row outranks wander by its place in the creature's idle rows, which ranks
	// ahead of the score: a wander scoring above it still comes after it.
	TEST_F(AIDecisionSystemTest, GatherFoodRanksAboveWanderInIdleTier) {
		auto& registry = assets::AssetRegistry::Get();
		assets::AssetDefinition berryBush;
		berryBush.defName = "Flora_BerryBush";
		berryBush.label = "Berry Bush";
		berryBush.capabilities.harvestable = assets::HarvestableCapability{};
		berryBush.capabilities.harvestable->yieldDefName = "Berry";
		berryBush.capabilities.harvestable->requiredToolType = "";
		registry.registerTestDefinition(std::move(berryBush));

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, {3.0F, 0.0F}, registry.getDefNameId("Flora_BerryBush"), assets::CapabilityType::Harvestable);
		world->update(0.016F);

		const auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* gatherFood = findOption(*trace, isGatherFoodOption);
		const auto* offeredWander = findOption(*trace, isWanderOption);
		ASSERT_NE(gatherFood, nullptr);
		ASSERT_NE(offeredWander, nullptr);
		ASSERT_EQ(gatherFood->tier, offeredWander->tier) << "both are idle";
		EXPECT_GT(gatherFood->orderRank, offeredWander->orderRank) << "an idle row ranks by its place in the creature's rows";

		EvaluatedOption wander = *offeredWander;
		wander.score = gatherFood->score + 1000.0F;
		EXPECT_TRUE(EvaluatedOption::higherPriority(*gatherFood, wander)) << "the row's place ranks ahead of the score";
		EXPECT_FALSE(EvaluatedOption::higherPriority(wander, *gatherFood));
	}

	// A need is critical below its own threshold from config, not a fixed line.
	TEST_F(AIDecisionSystemTest, NeedIsCriticalBelowItsOwnThreshold) {
		auto colonist = createHuman({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 3);

		setNeedValue(colonist, "hunger", 12.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		const auto hungerOption = [this, colonist] {
			world->update(0.016F);
			const auto* trace = getTrace(colonist);
			return trace == nullptr ? nullptr : findOption(*trace, isHungerNeedOption);
		};

		const auto* atShippedLevels = hungerOption();
		ASSERT_NE(atShippedLevels, nullptr);
		EXPECT_FALSE(atShippedLevels->critical);
		EXPECT_EQ(atShippedLevels->tier, rungNamed("urgent_need")) << "12% is above Hunger's shipped critical threshold of 10, below its urgent 25";

		world->getComponent<NeedsComponent>(colonist)->get("hunger").criticalThreshold = 15.0F;
		const auto* raised = hungerOption();
		ASSERT_NE(raised, nullptr);
		EXPECT_TRUE(raised->critical);
		EXPECT_EQ(raised->tier, rungNamed("critical_need")) << "12% is below a critical threshold of 15";
	}

	// A critical need (below its critical threshold) classifies on critical_need (above every rung the decision ranks on).
	TEST_F(AIDecisionSystemTest, CriticalNeedClassifiesCriticalNeed) {
		auto colonist = createHuman({0.0F, 0.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Berry", 3); // a valid hunger fulfillment path (eat from inventory)

		setNeedValue(colonist, "hunger", 5.0F); // critical
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* hunger = findOption(*trace, isHungerNeedOption);
		ASSERT_NE(hunger, nullptr);
		EXPECT_EQ(hunger->tier, rungNamed("critical_need")) << "a need below its critical threshold classifies on critical_need";
	}

	// An actionable need (below its seek threshold but not critical) classifies on ordinary_need.
	TEST_F(AIDecisionSystemTest, ActionableNeedClassifiesOrdinaryNeed) {
		auto colonist = createHuman({0.0F, 0.0F});
		// A known water source so thirst is actionable (Available), not NoSource.
		addKnownEntity(colonist, {3.0F, 4.0F}, kWaterDefId, assets::CapabilityType::Drinkable);

		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 40.0F); // actionable, above Thirst's critical threshold
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* thirst = findOption(*trace, [](const EvaluatedOption& o) {
			return o.needSlot == ecs::testing::shippedNeedSlot("thirst");
		});
		ASSERT_NE(thirst, nullptr);
		EXPECT_EQ(thirst->status, OptionStatus::Selected) << "the actionable thirst is the chosen task";
		EXPECT_EQ(thirst->tier, rungNamed("ordinary_need")) << "an actionable (non-critical) need classifies on ordinary_need";
	}

	// =============================================================================
	// Need source selection: the Hunger option targets known EDIBLE food (WOR-605)
	// =============================================================================

	namespace {
		// A tool-less harvestable yielding the fixture's edible Berry.
		[[nodiscard]] uint32_t registerBerryBush(assets::AssetRegistry& registry) {
			assets::AssetDefinition berryBush;
			berryBush.defName = "Flora_BerryBush";
			berryBush.label = "Berry Bush";
			berryBush.capabilities.harvestable = assets::HarvestableCapability{};
			berryBush.capabilities.harvestable->yieldDefName = "Berry";
			registry.registerTestDefinition(std::move(berryBush));
			return registry.getDefNameId("Flora_BerryBush");
		}

	} // namespace

	// Hungry with an empty pack and a work order on offer: the nearest known harvestable yields sticks,
	// a berry bush sits a little farther off. Hunger targets the berry bush, never reading the stick
	// bush as "no food source". Critical hunger (critical_need) preempts the work order (committed_work);
	// routine hunger (ordinary_need) is on offer below it.
	struct HungerLevelCase {
		float		hunger;
		const char* rung;
		bool		preemptsWork;
	};

	class HungerEdibleSourceTest : public AIDecisionSystemTest, public ::testing::WithParamInterface<HungerLevelCase> {};

	TEST_P(HungerEdibleSourceTest, TargetsEdibleSourceOverNearerNonEdibleHarvestable) {
		const HungerLevelCase level = GetParam();
		auto&				  registry = assets::AssetRegistry::Get();
		auto [stickBushId, stickId] = registerHarvestableYielding(registry, "Flora_WorkBush", "WorkStick");
		const uint32_t	berryBushId = registerBerryBush(registry);
		const glm::vec2 berryPos{4.0F, 0.0F};

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		setNeedValue(colonist, "hunger", level.hunger);
		addKnownEntity(colonist, {2.0F, 0.0F}, stickBushId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, berryPos, berryBushId, assets::CapabilityType::Harvestable);

		// A work order wanting sticks: a committed_work Harvest of the nearer bush.
		const auto station = world->createEntity();
		ecs::setPosition(*world, station, fromLanding(6.0F, 0.0F));
		makeStationNeed(station, "WorkStick", 2);
		GoalTask craft;
		craft.type = GoalType::Craft;
		craft.owner = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = station;
		craft.destinationPosition = fromLanding(6.0F, 0.0F);
		craft.status = GoalStatus::Blocked;
		const uint64_t craftId = GoalTaskRegistry::Get().createGoal(std::move(craft));
		GoalTask harvest;
		harvest.type = GoalType::Harvest;
		harvest.owner = GoalOwner::CraftingGoalSystem;
		harvest.destinationEntity = station;
		harvest.destinationPosition = fromLanding(6.0F, 0.0F);
		harvest.yieldDefNameId = stickId;
		harvest.parentGoalId = craftId;
		harvest.status = GoalStatus::Available;
		const uint64_t harvestId = GoalTaskRegistry::Get().createGoal(std::move(harvest));

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* work = findOption(*trace, [harvestId](const EvaluatedOption& o) { return o.chainGoalId == harvestId; });
		ASSERT_NE(work, nullptr) << "the work order offers a harvest";
		const auto* hunger = findOption(*trace, isHungerNeedOption);
		ASSERT_NE(hunger, nullptr);
		EXPECT_EQ(hunger->tier, rungNamed(level.rung));
		ASSERT_TRUE(hunger->targetPosition.has_value());
		EXPECT_TRUE(isNear(*hunger->targetPosition, berryPos)) << "hunger targets the edible source, not the nearer stick bush";
		if (level.preemptsWork) {
			EXPECT_EQ(hunger->status, OptionStatus::Selected) << "critical hunger preempts the work order";
			EXPECT_EQ(work->status, OptionStatus::Available);
		} else {
			EXPECT_EQ(hunger->status, OptionStatus::Available) << "routine hunger waits behind the work order";
			EXPECT_EQ(work->status, OptionStatus::Selected);
		}
	}

	INSTANTIATE_TEST_SUITE_P(
		HungerLevels,
		HungerEdibleSourceTest,
		::testing::Values(HungerLevelCase{5.0F, "critical_need", true}, HungerLevelCase{40.0F, "ordinary_need", false})
	);

	// Urgently hungry or thirsty with no food or water he knows, he wanders with no place to keep to, which is how he comes
	// on some, before any work. Not urgent yet, or only grubby, he keeps to his place, and so he does while the food he knows
	// of is unripe. Once he knows of water he goes to it, and having drunk he drifts back to where he slept. His trace says
	// which urgent needs he knows no source for, at every decision.
	TEST_F(AIDecisionSystemTest, UrgentHungerOrThirstWithNoSourceKnownTakesHimFarFromHisPlace) {
		const auto away = [this](EntityID colonist) {
			return glm::length(world::offset(kLanding, world->getComponent<Location>(colonist)->point));
		};
		struct Case {
			std::string_view need;
			float			 level;
			std::string_view chain;
		};
		const auto noSourceFor = [this](EntityID colonist) { return getTrace(colonist)->needsWithNoSource; };
		const uint32_t berryBush = registerBerryBush(assets::AssetRegistry::Get());
		EntityID   hungry = kInvalidEntity;
		EntityID   thirsty = kInvalidEntity;
		for (const Case& each : {
				 Case{"hygiene", 5.0F, "human/stroll"},
				 Case{"thirst", 25.0F, "human/stroll"},
				 Case{"hunger", 25.0F, "human/stroll"},
				 Case{"hunger", 24.0F, "common/wander"},
				 Case{"thirst", 24.0F, "common/wander"},
			 }) {
			SCOPED_TRACE(::testing::Message() << each.need << " at " << each.level);
			const EntityID colonist = createHuman({0.0F, 0.0F});
			satisfyAllNeeds(*getNeeds(colonist));
			setNeedValue(colonist, each.need, each.level);
			world->getComponent<Memory>(colonist)->lastPlaces.note(assets::CandidateSource::PlaceSlept, kLanding);
			float furthest = 0.0F;
			for (int stroll = 0; stroll < 400; ++stroll) {
				strollAt(colonist, each.chain);
				ASSERT_EQ(noSourceFor(colonist), each.chain == "common/wander" ? getNeeds(colonist)->bitOf(each.need) : NeedMask{0}) << stroll;
				furthest = std::max(furthest, away(colonist));
			}
			if (each.chain == "human/stroll") {
				EXPECT_LT(furthest, 25.0F);
			} else {
				EXPECT_GT(furthest, 40.0F);
				(each.need == "thirst" ? thirsty : hungry) = colonist;
			}
		}

		// Both at once, and then only the one still urgent.
		setNeedValue(hungry, "thirst", 24.0F);
		strollAt(hungry, "common/wander");
		EXPECT_EQ(noSourceFor(hungry), getNeeds(hungry)->bitOf("hunger") | getNeeds(hungry)->bitOf("thirst"));
		setNeedValue(hungry, "hunger", 40.0F);
		strollAt(hungry, "common/wander");
		EXPECT_EQ(noSourceFor(hungry), getNeeds(hungry)->bitOf("thirst"));
		world->getSystem<AIDecisionSystem>().enterControl(hungry);
		EXPECT_EQ(noSourceFor(hungry), 0U);

		// Work under way doesn't hold him to it.
		const EntityID held = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(held));
		setNeedValue(held, "thirst", 24.0F);
		Task& task = *getTask(held);
		ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "carry_in"));
		task.chain.entryKind = ChainEntryKind::Work;
		task.state = TaskState::Moving;
		task.priorityTier = rungNamed("committed_work");
		requestDecision(task);
		world->update(0.016F);
		EXPECT_TRUE(running(held, "common/wander"));
		EXPECT_EQ(noSourceFor(held), getNeeds(held)->bitOf("thirst"));

		addKnownShore(thirsty, {60.0F, 0.0F});
		requestDecision(*getTask(thirsty));
		world->update(0.016F);
		EXPECT_TRUE(running(thirsty, "common/drink_at_water"));
		EXPECT_EQ(noSourceFor(thirsty), 0U);
		setNeedValue(thirsty, "thirst", 100.0F);
		getTask(thirsty)->clear();
		setPosition(*world, thirsty, fromLanding(60.0F, 0.0F));
		int strolls = 0;
		for (; strolls < 100 && away(thirsty) > 10.0F; ++strolls) {
			strollAt(thirsty);
		}
		EXPECT_LT(strolls, 100) << "never back about where he slept";

		// Berries he knows of that aren't ripe are a source known: he keeps to his place till they are.
		addKnownEntity(thirsty, {0.0F, 3.0F}, berryBush, assets::CapabilityType::Harvestable);
		world->getSystem<AIDecisionSystem>().setSourceRegrowthCallback([](uint32_t, world::WorldPoint, double now) { return std::optional<double>{now + 1000.0}; });
		setNeedValue(thirsty, "hunger", 24.0F);
		getTask(thirsty)->clear();
		strollAt(thirsty);
		EXPECT_EQ(noSourceFor(thirsty), 0U);
	}

	// Knowing only harvestables that aren't food is the one case a hungry colonist has no source:
	// Hunger and gather-food both stay NoSource rather than targeting the stick bush.
	TEST_F(AIDecisionSystemTest, HungerHasNoSourceWhenNoKnownHarvestableIsEdible) {
		auto& registry = assets::AssetRegistry::Get();
		const uint32_t stickBushId = registerHarvestableYielding(registry, "Flora_StickBush", "Stick").harvestableId;

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		setNeedValue(colonist, "hunger", 5.0F);
		addKnownEntity(colonist, {2.0F, 0.0F}, stickBushId, assets::CapabilityType::Harvestable);

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* hunger = findOption(*trace, isHungerNeedOption);
		ASSERT_NE(hunger, nullptr);
		EXPECT_EQ(hunger->status, OptionStatus::NoSource);
		const auto* gather = findOption(*trace, isGatherFoodOption);
		ASSERT_NE(gather, nullptr);
		EXPECT_EQ(gather->status, OptionStatus::NoSource);
	}

	// A remembered bush on its regrowth cooldown has nothing to give. A hungry colonist passes it over
	// for a ready bush farther off, and a work order's Harvest does the same.
	TEST_F(AIDecisionSystemTest, RegrowingSourceIsPassedOverForAReadyOne) {
		auto&			registry = assets::AssetRegistry::Get();
		const uint32_t	berryBushId = registerBerryBush(registry);
		auto [stickBushId, stickId] = registerHarvestableYielding(registry, "Flora_WorkBush", "WorkStick");
		const glm::vec2 regrowingBerries{2.0F, 0.0F};
		const glm::vec2 readyBerries{5.0F, 0.0F};
		const glm::vec2 regrowingSticks{0.0F, 2.0F};
		const glm::vec2 readySticks{0.0F, 5.0F};
		int				readinessAsked = 0;
		world->getSystem<AIDecisionSystem>().setSourceRegrowthCallback([&](uint32_t /*defNameId*/, world::WorldPoint point, double /*now*/) {
			const glm::vec2 at = world::offset(kLanding, point);
			++readinessAsked;
			return isNear(at, regrowingBerries) || isNear(at, regrowingSticks) ? std::optional<double>{1000.0} : std::nullopt;
		});

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		setNeedValue(colonist, "hunger", 40.0F);
		addKnownEntity(colonist, regrowingBerries, berryBushId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, readyBerries, berryBushId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, regrowingSticks, stickBushId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, readySticks, stickBushId, assets::CapabilityType::Harvestable);

		// A work order wanting sticks, so a committed_work Harvest outranks the ordinary_need hunger.
		const auto station = world->createEntity();
		ecs::setPosition(*world, station, fromLanding(0.0F, 0.0F));
		makeStationNeed(station, "WorkStick", 2);
		GoalTask craft;
		craft.type = GoalType::Craft;
		craft.owner = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = station;
		craft.destinationPosition = kLanding;
		craft.status = GoalStatus::Blocked;
		const uint64_t craftId = GoalTaskRegistry::Get().createGoal(std::move(craft));
		GoalTask harvest;
		harvest.type = GoalType::Harvest;
		harvest.owner = GoalOwner::CraftingGoalSystem;
		harvest.destinationEntity = station;
		harvest.destinationPosition = kLanding;
		harvest.yieldDefNameId = stickId;
		harvest.parentGoalId = craftId;
		harvest.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(harvest));

		world->update(0.016F);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* hunger = findOption(*trace, isHungerNeedOption);
		ASSERT_NE(hunger, nullptr);
		ASSERT_TRUE(hunger->targetPosition.has_value());
		EXPECT_TRUE(isNear(*hunger->targetPosition, readyBerries)) << "hunger passes over the nearer, regrowing bush";
		EXPECT_EQ(hunger->status, OptionStatus::Available);

		const auto* selected = trace->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_TRUE(onChain(*selected, "cut_and_carry_in"));
		ASSERT_TRUE(running(colonist, "cut_and_carry_in"));
		EXPECT_EQ(std::get<PlaceKey>(getTask(colonist)->chain.source.identity), placeKey(kLanding + readySticks, stickBushId))
			<< "the work harvests the ready bush";
		EXPECT_LE(readinessAsked, 4) << "asked only of the candidates that would otherwise win";
	}

	// With every edible source it knows regrowing, an idle colonist doesn't ask after each of them every
	// decision: the search waits until the first is ready or its memory changes. Neither ever hides a
	// ready source: a newly seen ready bush is taken at once, and a regrowing one once its time comes.
	TEST_F(AIDecisionSystemTest, RegrowingFoodIsNotProbedAgainUntilSomethingChanges) {
		auto&			registry = assets::AssetRegistry::Get();
		const uint32_t	berryBushId = registerBerryBush(registry);
		auto&			time = world->getSystem<TimeSystem>();
		const glm::vec2 near{2.0F, 0.0F};
		const glm::vec2 far{6.0F, 0.0F};
		const glm::vec2 seenLater{9.0F, 0.0F};
		const std::vector<std::pair<glm::vec2, double>> readyAt{{near, 100.0}, {far, 40.0}};
		int												asked = 0;
		world->getSystem<AIDecisionSystem>().setSourceRegrowthCallback([&](uint32_t /*defNameId*/, world::WorldPoint point, double /*now*/) {
			const glm::vec2 at = world::offset(kLanding, point);
			++asked;
			for (const auto& [where, when] : readyAt) {
				if (isNear(at, where) && time.simulationSeconds() < when) {
					return std::optional<double>{when};
				}
			}
			return std::optional<double>{};
		});

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		setNeedValue(colonist, "hunger", 40.0F);
		addKnownEntity(colonist, near, berryBushId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, far, berryBushId, assets::CapabilityType::Harvestable);
		const auto hungerTarget = [&]() -> std::optional<glm::vec2> {
			const auto* hunger = findOption(*getTrace(colonist), isHungerNeedOption);
			return hunger != nullptr && (hunger->status == OptionStatus::Selected || hunger->status == OptionStatus::Available) && hunger->targetPosition.has_value() ? std::optional(world::offset(kLanding, *hunger->targetPosition)) : std::nullopt;
		};
		const auto decide = [&] {
			requestDecision(*getTask(colonist));
			world->update(0.016F);
		};

		decide();
		EXPECT_EQ(asked, 2) << "both bushes asked once";
		EXPECT_FALSE(hungerTarget().has_value());
		for (int i = 0; i < 5; ++i) {
			decide();
		}
		EXPECT_EQ(asked, 2) << "nothing changed, so nothing is asked again";
		const auto* hunger = findOption(*getTrace(colonist), isHungerNeedOption);
		ASSERT_NE(hunger, nullptr);
		EXPECT_EQ(hunger->status, OptionStatus::Regrowing) << "the trace still says what it waits on";

		time.skipTime(41.0F); // the far bush is ready at 40
		decide();
		EXPECT_TRUE(isNear(hungerTarget(), far)) << "taken as soon as its time comes";

		// Back to waiting on the near bush alone, then a ready bush comes into view.
		getNeeds(colonist)->get("hunger").value = 40.0F;
		world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding + far, berryBushId);
		decide();
		EXPECT_FALSE(hungerTarget().has_value());
		const int askedBefore = asked;
		decide();
		EXPECT_EQ(asked, askedBefore);
		addKnownEntity(colonist, seenLater, berryBushId, assets::CapabilityType::Harvestable);
		decide();
		EXPECT_TRUE(isNear(hungerTarget(), seenLater)) << "a newly remembered ready bush is taken at once";
	}

	// The wait holds with the real VisionSystem looking on: a storage container and a loose pile beside the
	// colonist live only in the ECS, and seeing them again each vision tick must not read as a change
	// to what it remembers, or the wait would drop and every regrowing bush be asked again each decision.
	TEST_F(AIDecisionSystemTest, RegrowingFoodWaitHoldsBesideAPileAndAStorageContainer) {
		auto&			registry = assets::AssetRegistry::Get();
		const uint32_t	berryBushId = registerBerryBush(registry);
		const uint32_t	containerId = registry.registerSyntheticDefinition(
			 "Test_WaitStorageContainer", static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Storage))
		 );
		const uint32_t pileId = registry.registerSyntheticDefinition(
			"Test_WaitPile", static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Carryable))
		);
		const glm::vec2 bushAt{4.0F, 0.0F};
		const glm::vec2 containerAt{1.0F, 0.0F};
		const glm::vec2 pileAt{0.0F, 1.0F};

		assets::PlacementExecutor		  executor(registry);
		assets::AsyncChunkPlacementResult chunk{};
		chunk.coord = (kLanding + glm::vec2(bushAt.x, bushAt.y)).chunk();
		chunk.spatialIndex.insert({.defName = "Flora_BerryBush", .offset = assets::ChunkOffset::of(kLanding + bushAt)});
		executor.storeChunkResult(std::move(chunk));
		auto& vision = world->registerSystem<VisionSystem>();
		vision.setGround(testing::openLand());
		vision.setPlacementData(&executor);
		vision.setUpdateInterval(1);

		int asked = 0;
		world->getSystem<AIDecisionSystem>().setSourceRegrowthCallback([&](uint32_t /*defNameId*/, world::WorldPoint /*at*/, double /*now*/) {
			++asked;
			return std::optional<double>{1000.0};
		});

		for (const auto& [defName, at] : {std::pair{"Test_WaitStorageContainer", containerAt}, std::pair{"Test_WaitPile", pileAt}}) {
			const auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + at);
			world->addComponent<Appearance>(entity, Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		}
		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		setNeedValue(colonist, "hunger", 40.0F);
		const auto decide = [&] {
			requestDecision(*getTask(colonist));
			world->update(0.016F);
		};

		decide();
		const Memory* memory = world->getComponent<Memory>(colonist);
		ASSERT_TRUE(memory->knowsWorldEntity(kLanding + bushAt, berryBushId));
		ASSERT_TRUE(memory->knowsWorldEntity(kLanding + containerAt, containerId));
		ASSERT_TRUE(memory->knowsWorldEntity(kLanding + pileAt, pileId));
		ASSERT_EQ(asked, 1) << "the regrowing bush is asked once";
		for (int i = 0; i < 5; ++i) {
			decide();
		}
		EXPECT_EQ(asked, 1) << "five vision ticks over an unchanged storage container and pile leave the wait standing";
		const auto* hunger = findOption(*getTrace(colonist), isHungerNeedOption);
		ASSERT_NE(hunger, nullptr);
		EXPECT_EQ(hunger->status, OptionStatus::Regrowing);
	}

	// =============================================================================
	// Integration Tests with ActionSystem - Bug Reproduction
	// =============================================================================

	// Test fixture that includes both AI and Action systems
	class AIActionIntegrationTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			world = std::make_unique<World>();

			// Task selection here depends on the ladder, so load the shipped tuning rather
			// than what an earlier suite left in the PriorityConfig singleton.
			ASSERT_TRUE(loadShippedPriorityConfig());

			auto& registry = assets::AssetRegistry::Get();

			// Register Berry as edible entity for testing (unified entity/item model)
			assets::AssetDefinition berryDef;
			berryDef.defName = "Berry";
			berryDef.label = "Berry";
			berryDef.itemProperties = assets::ItemProperties{};
			berryDef.itemProperties->stackSize = 20;
			berryDef.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
			registry.registerTestDefinition(std::move(berryDef));

			// Register BOTH systems to test their interaction
			// This is critical - the bug only manifests when both systems run
			auto& recipeRegistry = assets::RecipeRegistry::Get();
			world->registerSystem<TimeSystem>(testPlanetClock());
			world->registerSystem<AIDecisionSystem>(registry, recipeRegistry);
			world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			shippedChains = ecs::testing::WiredChains::of(
				ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
			);
			ASSERT_TRUE(shippedChains.errors.empty()) << ::testing::PrintToString(shippedChains.errors);
			ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), shippedChains);
		}

		void TearDown() override {
			// Clean up test definitions
			assets::AssetRegistry::Get().clearDefinitions();
			world.reset();
		}

		/// Create a colonist with all components needed for full task→action flow
		EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) {
			auto entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + position);
			world->addComponent<AgentRadius>(entity, AgentRadius{});
			world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
			world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
			world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
			world->addComponent<Memory>(entity, Memory{});
			world->addComponent<Inventory>(entity, Inventory::createForColonist());
			world->addComponent<Task>(entity, Task{});
			world->addComponent<Action>(entity, Action{});				 // Required for ActionSystem
			world->addComponent<DecisionTrace>(entity, DecisionTrace{}); // Required for priority-based switching
			world->addComponent<SourceReachMemo>(entity, SourceReachMemo{});
			world->addComponent<Appearance>(entity, Appearance{"Human"}); // Offered the shipped chains
			joinColony(*world, entity);
			return entity;
		}

		void setNeedValue(EntityID entity, std::string_view need, float value) {
			auto* needs = world->getComponent<NeedsComponent>(entity);
			ASSERT_NE(needs, nullptr);
			needs->get(need).value = value;
		}

		/// He runs the shipped chain `chain`.
		[[nodiscard]] bool running(EntityID colonist, std::string_view chain) {
			return ecs::testing::isRunning(ecs::testing::shippedEntries(), *getTask(colonist), chain);
		}

		/// The shipped chains wired again, so their queries read the definitions a test registered since SetUp (a query
		/// reads the registry's definitions when it is wired, as the game wires its queries after loading them).
		void rewireChains() {
			shippedChains = ecs::testing::WiredChains::of(
				ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
			);
			ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), shippedChains);
		}

		Task*			getTask(EntityID entity) { return world->getComponent<Task>(entity); }
		Action*			getAction(EntityID entity) { return world->getComponent<Action>(entity); }
		NeedsComponent* getNeeds(EntityID entity) { return world->getComponent<NeedsComponent>(entity); }

		// The decision and the actions hold the shipped chains, so they go after the world.
		ecs::testing::WiredChains shippedChains;
		std::unique_ptr<World>	  world;
	};

	/// This test demonstrates the bug: action should complete without being interrupted
	/// by AIDecisionSystem re-evaluation when task.state == Arrived.
	TEST_F(AIActionIntegrationTest, ActionCompletesWithoutReEvaluationInterrupt) {
		auto colonist = createColonist({0.0F, 0.0F});

		// Set up low hunger with food in the pack (eaten where he stands, so arrives immediately)
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "hunger", 20.0F); // Actionable - eats from the pack
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		// Frame 1: AI assigns task, state = Arrived (eating from the pack)
		// Action system starts the eat action, which is not interruptable
		world->update(0.016F);

		auto* task = getTask(colonist);
		auto* action = getAction(colonist);

		ASSERT_NE(task, nullptr);
		ASSERT_NE(action, nullptr);

		// Verify action started
		EXPECT_TRUE(action->isActive()) << "Action should have started";
		EXPECT_TRUE(ecs::testing::isPerforming(*action, "human/eat"));
		EXPECT_EQ(task->state, TaskState::Arrived);
		EXPECT_TRUE(running(colonist, "human/eat_a_meal"));

		// Frame 2-N: Continue processing
		// The eat is 25 game minutes, 25 real seconds at 1x
		// We'll update in small increments to observe behavior

		// Store initial state
		const ActionValues* initialEntry = action->values;

		// Run several frames to complete the action: 30 real seconds outlast the eat
		for (int i = 0; i < 150; ++i) {
			world->update(0.2F);

			// BUG CHECK: If the task was re-evaluated and cleared while action in progress,
			// the action would stop progressing or be replaced
			if (action->isActive()) {
				EXPECT_EQ(action->values, initialEntry) << "Action entry changed mid-execution at frame " << i;
			}
		}

		// After 30 real seconds (150 * 0.2), the action should be complete

		// The critical check: the action should have been able to complete
		// and the need should have been restored
		auto* needs = getNeeds(colonist);
		ASSERT_NE(needs, nullptr);

		// If the bug exists, hunger won't be restored because the action was interrupted
		EXPECT_GT(needs->get("hunger").value, 20.0F)
			<< "Hunger should have been restored by completed eat action, but action was interrupted";
	}

	/// Where he slept and where he ate are noted as each starts, on the ground or out of his pack as anywhere; a rest that
	/// serves a need is no work, though it has a row in the work table.
	TEST_F(AIActionIntegrationTest, AMealAndASleepNoteWhereTheyStart) {
		const auto needing = [&](glm::vec2 at, std::string_view need) {
			const EntityID colonist = createColonist(at);
			for (Need& each : getNeeds(colonist)->all()) {
				each.value = 100.0F;
			}
			setNeedValue(colonist, need, 5.0F);
			return colonist;
		};
		const EntityID eater = needing({0.0F, 0.0F}, "hunger");
		addItem(*world->getComponent<Inventory>(eater), "Berry", 1);
		const EntityID sleeper = needing({30.0F, 0.0F}, "energy");
		const EntityID rester = needing({60.0F, 0.0F}, "recreation");
		for (int i = 0; i < 600 && !ecs::testing::isPerforming(*getAction(rester), "human/enjoy_nature"); ++i) {
			world->update(0.016F);
			if (getTask(rester)->state == TaskState::Moving) {
				setPosition(*world, rester, getTask(rester)->targetPosition);
				getTask(rester)->state = TaskState::Arrived;
			}
		}
		ASSERT_TRUE(ecs::testing::isPerforming(*getAction(rester), "human/enjoy_nature"));
		ASSERT_TRUE(getTask(rester)->chain.row.valid());

		const auto placesOf = [&](EntityID colonist) { return world->getComponent<Memory>(colonist)->lastPlaces; };
		EXPECT_EQ(placesOf(eater).ate, fromLanding(0.0F, 0.0F));
		EXPECT_FALSE(placesOf(eater).slept.has_value());
		EXPECT_EQ(placesOf(sleeper).slept, fromLanding(30.0F, 0.0F));
		EXPECT_FALSE(placesOf(sleeper).ate.has_value());
		for (const EntityID colonist : {eater, sleeper, rester}) {
			EXPECT_FALSE(placesOf(colonist).worked.has_value());
		}
	}

	/// Test that eat action completes successfully and restores hunger
	TEST_F(AIActionIntegrationTest, EatActionCompletesAndRestoresHunger) {
		auto colonist = createColonist({0.0F, 0.0F});

		// Give colonist berries in inventory - the primary eating path now
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Berry", 5);

		// Set up low hunger
		setNeedValue(colonist, "hunger", 30.0F); // Actionable
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		float initialHunger = 30.0F;

		// Run updates to complete the eat action (25 game minutes, 25 real seconds at 1x)
		for (int i = 0; i < 30; ++i) {
			world->update(1.0F);
		}

		auto* needs = getNeeds(colonist);
		EXPECT_GT(needs->get("hunger").value, initialHunger) << "Hunger should have been restored by eat action";
	}

	/// A hungry colonist whose only known food is a bush it cut a moment ago neither starts a harvest that
	/// would pay nothing nor stalls: it takes its next option, and harvests the bush once its regrowth time
	/// has passed on the game clock. The bush, its regrowth, and the clock are the game's own pieces.
	TEST_F(AIActionIntegrationTest, RegrowingOnlyFoodIsHarvestedOnceReady) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition bush;
		bush.defName = "Flora_BerryBush";
		bush.label = "Berry Bush";
		bush.capabilities.harvestable = assets::HarvestableCapability{};
		bush.capabilities.harvestable->yieldDefName = "Berry";
		bush.capabilities.harvestable->amountMin = 3;
		bush.capabilities.harvestable->amountMax = 3;
		bush.capabilities.harvestable->durability = 50.0F; // 5 s, so the harvest spans frames at 10x
		bush.capabilities.harvestable->destructive = false;
		bush.capabilities.harvestable->regrowthTime = 60.0F;
		registry.registerTestDefinition(std::move(bush));
		const uint32_t bushId = registry.getDefNameId("Flora_BerryBush");
		rewireChains();

		const glm::vec2		  bushAt{0.0F, 0.0F};
		assets::PlacementExecutor executor(registry);
		assets::AsyncChunkPlacementResult chunk{};
		chunk.coord = (kLanding + glm::vec2(bushAt.x, bushAt.y)).chunk();
		chunk.spatialIndex.insert({.defName = "Flora_BerryBush", .offset = assets::ChunkOffset::of(kLanding + bushAt)});
		executor.storeChunkResult(std::move(chunk));

		auto& time = world->getSystem<TimeSystem>();
		std::vector<EntityID> pendingRemoval;
		world->getSystem<AIDecisionSystem>().setSourceRegrowthCallback([&](uint32_t defNameId, world::WorldPoint point, double now) {
			return worldSourceRegrowingUntil(executor, defNameId, point, now);
		});
		world->getSystem<ActionSystem>().setTakeSourceCallback(
			[&](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float seconds) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
				return takeWorldSource(executor, *world, pendingRemoval, defName, kLanding + glm::vec2{x, y}, take, seconds);
			}
		);
		const auto bushReady = [&] { return !worldSourceRegrowingUntil(executor, bushId, kLanding + bushAt, time.simulationSeconds()).has_value(); };

		// Someone just cut it.
		ASSERT_EQ(
			takeWorldSource(executor, *world, pendingRemoval, "Flora_BerryBush", kLanding + bushAt, ActionSystem::SourceTake::Regrow, 3600.0F),
			ActionSystem::SourceState::Ready
		);

		// Standing at the bush, so a hunger task arrives at once and its harvest starts.
		auto colonist = createColonist(bushAt);
		world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + bushAt, bushId, registry.getCapabilityMask(bushId));
		setNeedValue(colonist, "hunger", 40.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		constexpr float kGameMinute = 1.0F; // of play, against an hour of regrowth
		for (int frame = 0; frame < 55; ++frame) {
			world->update(kGameMinute);
			ASSERT_FALSE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "harvest")) << "no harvest of a regrowing bush, frame " << frame;
		}
		EXPECT_TRUE(getTask(colonist)->isActive()) << "it took another option rather than standing idle";
		const auto& options = world->getComponent<DecisionTrace>(colonist)->options;
		EXPECT_TRUE(std::ranges::any_of(options, [](const EvaluatedOption& o) {
			return isHungerNeedOption(o) && o.status == OptionStatus::Regrowing;
		})) << "the trace shows the food it is waiting on";

		bool harvested = false;
		for (int frame = 0; frame < 20 && !harvested; ++frame) {
			world->update(kGameMinute);
			harvested = ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "harvest");
		}
		ASSERT_TRUE(harvested) << "the bush is harvested once it is ready";
		EXPECT_GE(time.simulationSeconds(), 60.0) << "and not before its regrowth time";

		for (int frame = 0; frame < 20 && bushReady(); ++frame) {
			world->update(kGameMinute);
		}
		EXPECT_FALSE(bushReady()) << "the harvest took the bush, starting its next regrowth";
		EXPECT_TRUE(
			world->getComponent<Inventory>(colonist)->getQuantity("Berry") > 0 || getNeeds(colonist)->get("hunger").value > 40.0F
		) << "and paid its berries";
	}

	/// Picking berries because he is very hungry, he goes on picking when another need is as urgent, and when his hunger
	/// turns critical with food to hand: only a need that outranks the hunger puts the picking down.
	TEST_F(AIActionIntegrationTest, PickingToEatIsNotPutDownForTheSameHungerOrANeedOnItsRung) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition bush;
		bush.defName = "Flora_BerryBush";
		bush.label = "Berry Bush";
		bush.capabilities.harvestable = assets::HarvestableCapability{};
		bush.capabilities.harvestable->yieldDefName = "Berry";
		bush.capabilities.harvestable->durability = 600.0F;
		bush.capabilities.harvestable->destructive = false;
		bush.capabilities.harvestable->regrowthTime = 60.0F;
		registry.registerTestDefinition(std::move(bush));
		const uint32_t bushId = registry.getDefNameId("Flora_BerryBush");
		rewireChains();

		EntityID   colonist = kInvalidEntity;
		const auto picking = [&] { return ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "harvest"); };
		const auto step = [&](int frames) {
			for (int frame = 0; frame < frames; ++frame) {
				world->update(0.1F);
			}
		};
		const auto pickHungry = [&] {
			colonist = createColonist({0.0F, 0.0F});
			world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding, bushId, registry.getCapabilityMask(bushId));
			setNeedValue(colonist, "hunger", 20.0F);
			for (int frame = 0; frame < 20 && !picking(); ++frame) {
				step(1);
			}
			// With the bush forgotten the picking is no option of his decisions, so whatever else he could do is selected.
			world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding, bushId);
			return picking();
		};
		ASSERT_TRUE(pickHungry()) << "precondition: he picks to eat";

		setNeedValue(colonist, "bladder", 11.0F);
		step(10);
		EXPECT_TRUE(picking()) << "a need as urgent as his hunger took him off the bush";
		setNeedValue(colonist, "bladder", 5.0F);
		step(2);
		EXPECT_FALSE(picking()) << "a critical need waited for the picking";

		world->destroyEntity(colonist);
		ASSERT_TRUE(pickHungry()) << "precondition: another picks to eat";
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "hunger", 5.0F);
		step(10);
		EXPECT_TRUE(picking()) << "the hunger he was picking for took him off the bush";
	}

	/// Test that a colonist can complete a full need-fulfill cycle:
	/// task assigned → movement → arrival → action → completion → new task
	TEST_F(AIActionIntegrationTest, FullNeedFulfillmentCycle) {
		auto colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Appearance>(colonist, Appearance{"Human"});

		// Use ground fallback (Energy) to simplify - no movement needed
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 20.0F); // Low energy - will sleep on ground
		setNeedValue(colonist, "bladder", 100.0F);

		// Frame 1: Should assign sleep task with ground fallback (immediate arrival)
		world->update(0.016F);

		auto* task = getTask(colonist);
		auto* action = getAction(colonist);

		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(ecs::testing::isRunning(ecs::testing::shippedEntries(), *task, "human/sleep"));
		EXPECT_EQ(task->state, TaskState::Arrived);
		EXPECT_TRUE(action->isActive());
		EXPECT_TRUE(ecs::testing::isPerforming(*action, "human/sleep"));

		// The sleep takes 28800 game seconds (8 game hours); run it to its end and a little past.
		for (int i = 0; i < 200 && action->isActive(); ++i) {
			world->update(stepThrough(*action, 0.1F));
		}
		for (int i = 0; i < 20; ++i) {
			world->update(0.1F);
		}

		// After sleep completes, energy should be restored
		auto* needs = getNeeds(colonist);
		EXPECT_GT(needs->get("energy").value, 20.0F) << "Energy should have been restored by sleep action";

		// And a new task should be assigned (wander, since all needs satisfied)
		EXPECT_TRUE(task->isActive());
	}

	// ========================================================================
	// Task Chain Tests - Phase 5 Chain System
	// ========================================================================

	TEST_F(AIDecisionSystemTest, ChainHasNoScoreTermOnlyTierClassification) {
		// Provisioning a work order is a committed_work classification, with no score term of its own: the within-tier
		// score is composed ONLY of its named terms, with no hidden +2000 chain term, so a far provisioning haul cannot swamp
		// a near one inside committed_work.
		EvaluatedOption provisioningHaul;
		provisioningHaul.status = OptionStatus::Available;
		provisioningHaul.tier = rungNamed("committed_work");
		provisioningHaul.distanceFactor = distanceFactorAt(20.0F);
		provisioningHaul.skillBonus = 30;
		provisioningHaul.hysteresisBonus = 0;

		const float expected = provisioningHaul.distanceFactor + 30.0F;
		EXPECT_FLOAT_EQ(provisioningHaul.computeScore(), expected)
			<< "score is exactly its within-tier terms; no chain bonus is added";
		EXPECT_LT(provisioningHaul.computeScore(), 1000.0F)
			<< "the deleted +2000 chain inflation must not reappear in the score";
	}

	// Chain-interruption stowing drives the real AIDecisionSystem::handleChainInterruption,
	// not a stand-in. A freed one-hand tool goes belt -> backpack -> drop, in that order. The
	// handler only proceeds when the NEW task's first action needs hands, so each test drives an
	// interruption by a task whose first action's entry needs free hands, as the shipped harvest's does.
	class ChainInterruptionFixture : public AIDecisionSystemTest {
	  protected:
		// Register a 1-hand Axe tool and ensure the new task's first action (Harvest) needs hands.
		void SetUp() override {
			AIDecisionSystemTest::SetUp();

			auto& registry = assets::AssetRegistry::Get();
			assets::AssetDefinition axeDef;
			axeDef.defName = "Axe";
			axeDef.label = "Axe";
			axeDef.handsRequired = 1;
			axeDef.category = assets::ItemCategory::Tool;
			axeDef.itemProperties = assets::ItemProperties{};
			axeDef.itemProperties->stackSize = 1;
			axeDef.itemProperties->massKg = 1.0F;
			registry.registerTestDefinition(std::move(axeDef));

			assets::AssetDefinition stickDef;
			stickDef.defName = "Stick";
			stickDef.label = "Stick";
			stickDef.handsRequired = 1;
			stickDef.category = assets::ItemCategory::RawMaterial;
			stickDef.itemProperties = assets::ItemProperties{};
			stickDef.itemProperties->stackSize = 10;
			stickDef.itemProperties->massKg = 0.5F;
			registry.registerTestDefinition(std::move(stickDef));

			// Capture drops through the real callback the handler fires.
			world->getSystem<AIDecisionSystem>().setDropResourceCallback(countedDrops(
				[this](const std::string& defName, world::WorldPoint /*at*/, uint32_t quantity, world::WorldPoint) {
					++dropCalls;
					droppedDef = defName;
					droppedQty = quantity;
					droppedTotal += quantity;
				}
			));
		}

		std::string droppedDef;
		uint32_t	droppedQty = 0;
		uint32_t	droppedTotal = 0;
		int			dropCalls = 0;

		// Put the colonist on a work chain carrying the Axe in, holding it in one hand.
		Task* armMidHaulCarryingAxe(EntityID colonist) {
			auto* task = getTask(colonist);
			EXPECT_TRUE(ecs::testing::holdChain(*task, ecs::testing::shippedEntries(), "carry_in"));
			task->chain.entryKind = ChainEntryKind::Work;
			task->chain.goal.item = assets::AssetRegistry::Get().getDefNameId("Axe");
			task->state = TaskState::Moving;
			return task;
		}

		// Put the colonist mid-Haul with one Stick in each hand.
		Task* armMidHaulCarryingStickPair(EntityID colonist) {
			auto* inventory = world->getComponent<Inventory>(colonist);
			pickUp(*inventory, "Stick", 1);
			pickUp(*inventory, "Stick", 1);
			auto* task = armMidHaulCarryingAxe(colonist);
			task->chain.goal.item = assets::AssetRegistry::Get().getDefNameId("Stick");
			return task;
		}

		static uint32_t beltUnits(const Inventory& inventory, const std::string& defName) {
			uint32_t units = 0;
			for (const auto& slot : inventory.belt) {
				if (slot.has_value() && slot->defName == defName) {
					units += slot->quantity;
				}
			}
			return units;
		}

		// Units of `defName` held, belted, packed, or dropped: conserved across the interruption.
		uint32_t stickUnits(const Inventory& inventory) const {
			return handHeldQuantity(inventory, "Stick") + beltUnits(inventory, "Stick") + inventory.getQuantity("Stick") + droppedTotal;
		}

		// Drive the real handler for a switch to hands-needing work (the shipped craft, whose action needs free hands).
		void interruptForHarvest(EntityID colonist, Task& task) {
			auto* inventory = world->getComponent<Inventory>(colonist);
			makeHuman(colonist);
			// The station's Location may move every Location in the pool, so his is read after it is made.
			const ChainTarget station = stationAt({8.0F, 5.0F});
			callHandleChainInterruptionForWork(colonist, task, *inventory, *world->getComponent<Location>(colonist), "craft", station);
		}
	};

	// A switch to the build work reads the first action its chain performs, `build`, which needs the hands: the
	// carried item is stowed as for any other hands-on work, not kept in hand on an unknown action.
	TEST_F(ChainInterruptionFixture, ASwitchToBuildFreesTheHands) {
		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		pickUp(*world, *inventory, "Axe", 1);
		auto* task = armMidHaulCarryingAxe(colonist);
		makeHuman(colonist);
		const EntityID site = world->createEntity();
		ecs::setPosition(*world, site, fromLanding(8.0F, 5.0F));
		ChainTarget blueprint;
		blueprint.identity = EntityKey{site};
		blueprint.position = fromLanding(8.0F, 5.0F);
		blueprint.goal = blueprint.position;
		callHandleChainInterruptionForWork(colonist, *task, *inventory, *world->getComponent<Location>(colonist), "build", blueprint);
		EXPECT_FALSE(inventory->isHolding("Axe"));
		EXPECT_TRUE(inventory->belt[0].has_value());
	}

	TEST_F(ChainInterruptionFixture, FreedOneHandToolStowsToBeltFirst) {
		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);

		pickUp(*world, *inventory, "Axe", 1);
		ASSERT_TRUE(inventory->isHolding("Axe"));
		const EntityID held = (inventory->leftHand.has_value() ? inventory->leftHand : inventory->rightHand)->uniqueItem;

		auto* task = armMidHaulCarryingAxe(colonist);
		interruptForHarvest(colonist, *task);

		// Belt is the first stow target: the Axe lands in a belt slot, the hand is freed,
		// and nothing fell through to the backpack.
		EXPECT_TRUE(inventory->belt[0].has_value()) << "Axe stows to the first belt slot";
		EXPECT_EQ(inventory->belt[0]->defName, "Axe");
		EXPECT_EQ(inventory->belt[0]->uniqueItem, held) << "the same axe";
		EXPECT_FALSE(inventory->isHolding("Axe")) << "Hand freed for the new task";
		EXPECT_FALSE(inventory->hasItem("Axe")) << "Belt stow does not also hit the backpack";
	}

	TEST_F(ChainInterruptionFixture, FreedOneHandToolFallsBackToBackpackWhenBeltFull) {
		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);

		// Belt full: both quick-draw slots taken, so the Axe must fall back to the backpack.
		inventory->belt[0] = ItemStack{"Knife", 1};
		inventory->belt[1] = ItemStack{"Hammer", 1};
		pickUp(*world, *inventory, "Axe", 1);
		ASSERT_TRUE(inventory->isHolding("Axe"));

		auto* task = armMidHaulCarryingAxe(colonist);
		interruptForHarvest(colonist, *task);

		EXPECT_FALSE(inventory->isHolding("Axe")) << "Hand freed for the new task";
		EXPECT_TRUE(inventory->hasItem("Axe")) << "Belt full -> Axe goes to the backpack";
		EXPECT_EQ(inventory->getQuantity("Axe"), 1U);
	}

	TEST_F(ChainInterruptionFixture, FreedOneHandToolDroppedWhenBeltAndBackpackFull) {
		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);

		// Belt full and backpack saturated to its slot capacity: no stow target remains.
		inventory->belt[0] = ItemStack{"Knife", 1};
		inventory->belt[1] = ItemStack{"Hammer", 1};
		inventory->maxCapacity = 1;
		addItem(*inventory, "Berry", 1); // fills the only backpack slot with a different type
		ASSERT_FALSE(inventory->canAdd("Axe", 1));

		pickUp(*world, *inventory, "Axe", 1);
		ASSERT_TRUE(inventory->isHolding("Axe"));

		auto* task = armMidHaulCarryingAxe(colonist);
		interruptForHarvest(colonist, *task);

		EXPECT_FALSE(inventory->isHolding("Axe")) << "Hand freed even when nowhere to stow";
		EXPECT_FALSE(inventory->hasItem("Axe")) << "Backpack was full, Axe not stowed";
		EXPECT_EQ(dropCalls, 1) << "Axe dropped via the drop callback";
		EXPECT_EQ(droppedDef, "Axe");
		EXPECT_EQ(droppedQty, 1U);
	}

	// His own axe in one hand, the shared one he hauls in the other: his own is equipment and takes the belt, the other is
	// cargo and takes the pack, or the ground with no room there.
	TEST_F(ChainInterruptionFixture, HisOwnAxeGoesToTheBeltAndTheOneHeHaulsDoesNot) {
		for (const bool ownInRight : {true, false}) {
			for (const uint32_t slots : {1U, 0U}) {
				SCOPED_TRACE(std::string(ownInRight ? "right" : "left") + " hand, " + std::to_string(slots) + " slots");
				auto  colonist = createColonist({5.0F, 5.0F});
				auto* inventory = world->getComponent<Inventory>(colonist);
				inventory->maxCapacity = slots;
				pickUp(*world, *inventory, "Axe", 1);
				pickUp(*world, *inventory, "Axe", 1);
				const EntityID own = (ownInRight ? inventory->rightHand : inventory->leftHand)->uniqueItem;
				const EntityID hauled = (ownInRight ? inventory->leftHand : inventory->rightHand)->uniqueItem;
				setOwner(*world, own, colonist);
				auto*		   task = armMidHaulCarryingAxe(colonist);
				const uint32_t axe = task->chain.goal.item;
				ASSERT_TRUE(task->claims.push(Claim::inbound(900, axe, 1)));
				ASSERT_TRUE(task->claims.push(Claim::inFlight(5, axe, 1)));
				interruptForHarvest(colonist, *task);

				inventory = world->getComponent<Inventory>(colonist);
				EXPECT_FALSE(inventory->isHolding("Axe"));
				ASSERT_TRUE(inventory->belt[0].has_value());
				EXPECT_EQ(inventory->belt[0]->uniqueItem, own);
				EXPECT_FALSE(inventory->belt[1].has_value()) << "cargo on the belt would pass for his own";
				EXPECT_EQ(holdsItem(*inventory, hauled), slots > 0);
				EXPECT_EQ(cargoClaimed(*getTask(colonist), axe), slots) << "what went to the ground is on its way no longer";
			}
		}
	}

	// With his belt full he never loses his own axe to what he hauls: it takes the last pack slot, or the slot of a load set
	// down for it, and with neither it stays in his hand.
	TEST_F(ChainInterruptionFixture, WithBeltAndPackFullHisOwnAxeStaysWithHim) {
		struct Load {
			const char* name;
			const char* inPack;
			const char* inOtherHand;
			uint32_t	slots;
			const char* hauled;
			uint32_t	claimed;
			uint32_t	setDown;
			bool		keptInHand;
		};
		for (const Load& load :
			 {Load{"the last slot", nullptr, "Axe", 1, "Axe", 1, 1, false}, Load{"the axe he hauls in the pack", "Axe", nullptr, 1, "Axe", 1, 1, false},
			  Load{"sticks he hauls in the pack", "Stick", nullptr, 1, "Stick", 3, 3, false},
			  Load{"more sticks than are claimed", "Stick", nullptr, 1, "Stick", 2, 3, false},
			  Load{"other goods in the pack", "Berry", "Axe", 1, "Axe", 1, 1, true}}) {
			for (const bool ownInRight : {true, false}) {
				SCOPED_TRACE(std::string(load.name) + ", his own in the " + (ownInRight ? "right" : "left") + " hand");
				const EntityID colonist = createColonist({5.0F, 5.0F});
				auto*		   inventory = world->getComponent<Inventory>(colonist);
				inventory->belt[0] = ItemStack{"Knife", 1};
				inventory->belt[1] = ItemStack{"Hammer", 1};
				inventory->maxCapacity = load.slots;
				if (load.inPack != nullptr) {
					addItem(*world, *inventory, load.inPack, std::string(load.inPack) == "Stick" ? 3 : 1);
				}
				auto& ownHand = ownInRight ? inventory->rightHand : inventory->leftHand;
				ownHand = stackOf(*world, "Axe");
				const EntityID own = ownHand->uniqueItem;
				setOwner(*world, own, colonist);
				if (load.inOtherHand != nullptr) {
					(ownInRight ? inventory->leftHand : inventory->rightHand) = stackOf(*world, load.inOtherHand);
				}
				Task*		   task = armMidHaulCarryingAxe(colonist);
				const uint32_t item = assets::AssetRegistry::Get().getDefNameId(load.hauled);
				task->chain.goal.item = item;
				ASSERT_TRUE(task->claims.push(Claim::inbound(900, item, load.claimed)));
				ASSERT_TRUE(task->claims.push(Claim::inFlight(5, item, load.claimed)));
				droppedTotal = 0;
				interruptForHarvest(colonist, *task);

				inventory = world->getComponent<Inventory>(colonist);
				EXPECT_TRUE(holdsItem(*inventory, own));
				EXPECT_EQ(inventory->isHolding("Axe"), load.keptInHand);
				EXPECT_EQ(droppedTotal, load.setDown);
				EXPECT_EQ(droppedDef, load.hauled);
				EXPECT_EQ(cargoClaimed(*getTask(colonist), item), 0U);
			}
		}
	}

	// One Stick in each hand: both units leave the hands, by belt, then pack, then ground.
	TEST_F(ChainInterruptionFixture, StickPairBothStowToBeltWhenBeltFree) {
		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		auto* task = armMidHaulCarryingStickPair(colonist);
		ASSERT_EQ(stickUnits(*inventory), 2U);
		interruptForHarvest(colonist, *task);

		EXPECT_FALSE(inventory->isHolding("Stick")) << "Both hands freed";
		EXPECT_EQ(beltUnits(*inventory, "Stick"), 2U);
		EXPECT_EQ(dropCalls, 0);
		EXPECT_EQ(stickUnits(*inventory), 2U);
	}

	TEST_F(ChainInterruptionFixture, StickPairSplitsBeltThenBackpackWhenOneBeltSlotFree) {
		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		inventory->belt[0] = ItemStack{"Knife", 1};
		auto* task = armMidHaulCarryingStickPair(colonist);
		interruptForHarvest(colonist, *task);

		EXPECT_FALSE(inventory->isHolding("Stick"));
		EXPECT_EQ(beltUnits(*inventory, "Stick"), 1U);
		EXPECT_EQ(inventory->getQuantity("Stick"), 1U);
		EXPECT_EQ(stickUnits(*inventory), 2U);
	}

	TEST_F(ChainInterruptionFixture, StickPairBothStowToBackpackWhenBeltFull) {
		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		inventory->belt[0] = ItemStack{"Knife", 1};
		inventory->belt[1] = ItemStack{"Hammer", 1};
		auto* task = armMidHaulCarryingStickPair(colonist);
		interruptForHarvest(colonist, *task);

		EXPECT_FALSE(inventory->isHolding("Stick")) << "Both hands freed";
		EXPECT_EQ(inventory->getQuantity("Stick"), 2U);
		EXPECT_EQ(dropCalls, 0);
		EXPECT_EQ(stickUnits(*inventory), 2U);
	}

	TEST_F(ChainInterruptionFixture, StickPairBothDroppedWhenBeltAndBackpackFull) {
		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		inventory->belt[0] = ItemStack{"Knife", 1};
		inventory->belt[1] = ItemStack{"Hammer", 1};
		inventory->maxCapacity = 1;
		addItem(*inventory, "Berry", 1);
		auto* task = armMidHaulCarryingStickPair(colonist);
		interruptForHarvest(colonist, *task);

		EXPECT_FALSE(inventory->isHolding("Stick")) << "Both hands freed";
		EXPECT_FALSE(inventory->hasItem("Stick"));
		EXPECT_EQ(droppedTotal, 2U) << "Both units dropped, none lost";
		EXPECT_EQ(stickUnits(*inventory), 2U);
	}

	// A two-hand armful is one stack mirrored across both hands: an interrupted haul drops it once,
	// all 14 units, not once per hand.
	TEST_F(ChainInterruptionFixture, InterruptedTwoHandArmfulDropsOnceWithWholeQuantity) {
		assets::AssetDefinition woodDef;
		woodDef.defName = "Wood";
		woodDef.label = "Wood";
		woodDef.handsRequired = 2;
		woodDef.category = assets::ItemCategory::RawMaterial;
		woodDef.itemProperties = assets::ItemProperties{};
		woodDef.itemProperties->stackSize = 40;
		woodDef.itemProperties->massKg = 2.5F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(woodDef));

		auto  colonist = createColonist({5.0F, 5.0F});
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);
		inventory->leftHand = ItemStack{"Wood", 14};
		inventory->rightHand = ItemStack{"Wood", 14};

		auto* task = armMidHaulCarryingAxe(colonist);
		task->chain.goal.item = assets::AssetRegistry::Get().getDefNameId("Wood");
		interruptForHarvest(colonist, *task);

		EXPECT_FALSE(inventory->isHolding("Wood")) << "Both hands freed";
		EXPECT_EQ(dropCalls, 1) << "Armful dropped once, not once per hand";
		EXPECT_EQ(droppedDef, "Wood");
		EXPECT_EQ(droppedQty, 14U);
	}

	TEST_F(AIDecisionSystemTest, TheShippedActionEntriesSayWhichNeedFreeHands) {
		// The hands rule reads whether a task's first action needs free hands from that action's entry.
		const ActionEntries& actions = ecs::testing::shippedActions();
		EXPECT_TRUE(actions.of(ecs::testing::shippedEntries().findAction("pickup")).freeHands) << "Pickup action should need hands";
		EXPECT_TRUE(actions.of(ecs::testing::shippedEntries().findAction("craft")).freeHands) << "Craft action should need hands";
		EXPECT_TRUE(actions.of(ecs::testing::shippedEntries().findAction("harvest")).freeHands) << "Harvest action should need hands";
		EXPECT_FALSE(actions.of(ecs::testing::shippedEntries().findAction("human/sleep")).freeHands) << "Sleep action should NOT need hands";
		EXPECT_FALSE(actions.of(ecs::testing::shippedEntries().findAction("human/urinate")).freeHands) << "Relieving should NOT need hands";
		EXPECT_TRUE(actions.of(ecs::testing::shippedEntries().findAction("human/eat")).freeHands) << "Eat action should need hands";
	}

	// =============================================================================
	// Deconstruct work (work-driven demolish): an Available Deconstruct goal for a
	// demolishing structure with work to undo must yield a Deconstruct task for a
	// Construction-capable colonist whose needs are all satisfied.
	// =============================================================================

	TEST_F(AIDecisionSystemTest, AvailableDeconstructGoalYieldsDeconstructTask) {
		auto colonist = createHuman({0.0F, 0.0F});
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		// Construction skill makes the colonist a builder/deconstructor (feeds the work bonus).
		Skills skills;
		skills.setLevel("Construction", 5.0F);
		world->addComponent<Skills>(colonist, std::move(skills));

		// A BUILT structure marked for demolition (work invested, so it can be deconstructed).
		auto blueprint = world->createEntity();
		ecs::setPosition(*world, blueprint, fromLanding(3.0F, 0.0F));
		world->addComponent<Structure>(blueprint, Structure{StructureKind::Foundation, /*graphId=*/0});
		StructureBlueprint bp;
		bp.phase = StructureBlueprint::BuildPhase::Complete;
		bp.workTotal = 50.0F;
		bp.workDone = 50.0F;
		bp.demolishing = true;
		world->addComponent<StructureBlueprint>(blueprint, bp);

		// An Available Deconstruct goal targeting it (what ConstructionSystem would emit).
		GoalTask goal;
		goal.type = GoalType::Deconstruct;
		goal.owner = GoalOwner::ConstructionGoalSystem;
		goal.destinationEntity = blueprint;
		goal.destinationPosition = fromLanding(3.0F, 0.0F);
		goal.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(ecs::testing::isRunning(ecs::testing::shippedEntries(), *task, "deconstruct"));
		EXPECT_EQ(static_cast<uint64_t>(task->chain.destination.entity()), static_cast<uint64_t>(blueprint));
	}

	// Colony work is offered to colony members: beside a member offered a deconstruct, a storage haul, a craft, and a
	// build, a human who left the colony is offered none of them, nor anything on a work rung.
	TEST_F(AIDecisionSystemTest, AHumanWhoIsNotAMemberIsOfferedNoColonyWork) {
		auto& registry = assets::AssetRegistry::Get();
		assets::AssetDefinition pelletDef;
		pelletDef.defName = "Pellet";
		pelletDef.label = "Pellet";
		pelletDef.handsRequired = 1;
		pelletDef.category = assets::ItemCategory::RawMaterial;
		pelletDef.capabilities.carryable = assets::CarryableCapability{1};
		pelletDef.itemProperties = assets::ItemProperties{};
		pelletDef.itemProperties->stackSize = 40;
		pelletDef.itemProperties->massKg = 0.1F;
		registry.registerTestDefinition(std::move(pelletDef));
		const uint32_t pelletId = registry.getDefNameId("Pellet");

		const auto worker = [&] {
			const EntityID colonist = createHuman({0.0F, 0.0F});
			setNeedValue(colonist, "hunger", 100.0F);
			setNeedValue(colonist, "thirst", 100.0F);
			setNeedValue(colonist, "energy", 100.0F);
			setNeedValue(colonist, "bladder", 100.0F);
			Skills skills;
			skills.setLevel("Construction", 5.0F);
			world->addComponent<Skills>(colonist, std::move(skills));
			addKnownEntity(colonist, {2.0F, 0.0F}, pelletId, assets::CapabilityType::Carryable);
			return colonist;
		};
		const EntityID member = worker();
		const EntityID leaver = worker();
		leaveColony(*world, leaver);

		const auto blueprintAt = [&](glm::vec2 at, StructureBlueprint::BuildPhase phase, float workDone, bool demolishing, GoalType type) {
			const EntityID blueprint = world->createEntity();
			ecs::setPosition(*world, blueprint, kLanding + at);
			world->addComponent<Structure>(blueprint, Structure{StructureKind::Foundation, /*graphId=*/0});
			StructureBlueprint bp;
			bp.phase = phase;
			bp.workTotal = 50.0F;
			bp.workDone = workDone;
			bp.demolishing = demolishing;
			world->addComponent<StructureBlueprint>(blueprint, bp);
			GoalTask goal;
			goal.type = type;
			goal.owner = GoalOwner::ConstructionGoalSystem;
			goal.destinationEntity = blueprint;
			goal.destinationPosition = kLanding + at;
			goal.status = GoalStatus::Available;
			GoalTaskRegistry::Get().createGoal(std::move(goal));
		};
		blueprintAt({3.0F, 0.0F}, StructureBlueprint::BuildPhase::Complete, 50.0F, true, GoalType::Deconstruct);
		blueprintAt({-3.0F, 0.0F}, StructureBlueprint::BuildPhase::UnderConstruction, 0.0F, false, GoalType::Build);

		const EntityID storage = world->createEntity();
		ecs::setPosition(*world, storage, fromLanding(4.0F, 0.0F));
		Inventory storageInv;
		storageInv.maxCapacity = 5;
		world->addComponent<Inventory>(storage, storageInv);
		world->addComponent<StorageConfiguration>(storage, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));
		GoalTask haul;
		haul.type = GoalType::Haul;
		haul.owner = GoalOwner::StorageGoalSystem;
		haul.destinationEntity = storage;
		haul.destinationPosition = fromLanding(4.0F, 0.0F);
		haul.acceptedCategories = {assets::ItemCategory::RawMaterial};
		haul.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(haul));

		const EntityID station = world->createEntity();
		ecs::setPosition(*world, station, fromLanding(0.0F, 4.0F));
		makeStationNeed(station, "Pellet", 2);
		craftGoalAt(station);

		world->update(0.016F);

		// The teardown, the build, and the craft are the shipped deconstruct, build, and craft work entries' chains.
		const auto offersChain = [&](EntityID colonist, std::string_view id) {
			const auto chain = ecs::testing::shippedEntries().findChain(std::string(id));
			return std::ranges::any_of(getTrace(colonist)->options, [chain](const EvaluatedOption& option) {
				return option.chain == chain;
			});
		};
		EXPECT_TRUE(offersChain(member, "deconstruct")) << "the member is offered the teardown";
		EXPECT_FALSE(offersChain(leaver, "deconstruct")) << "the leaver is offered the teardown";
		EXPECT_TRUE(offersChain(member, "build")) << "the member is offered the build";
		EXPECT_FALSE(offersChain(leaver, "build")) << "the leaver is offered the build";
		// The pile haul is the shipped pile entry's chain.
		EXPECT_TRUE(offersChain(member, "haul_from_pile")) << "the member is offered the pile haul";
		EXPECT_FALSE(offersChain(leaver, "haul_from_pile")) << "the leaver is offered the pile haul";
		EXPECT_TRUE(offersChain(member, "craft_at_station")) << "the member is offered the craft";
		EXPECT_FALSE(offersChain(leaver, "craft_at_station")) << "the leaver is offered the craft";
		const assets::DecisionRungs& rungs = assets::PriorityConfig::Get().decisionRungs();
		for (const EvaluatedOption& option : getTrace(leaver)->options) {
			EXPECT_NE(option.tier, rungs.committedWork);
			EXPECT_NE(option.tier, rungs.opportunisticWork);
		}
	}

	// A builder refused on the nearest spot of a foundation takes the next free one: a refused spot is passed over alone.
	TEST_F(AIDecisionSystemTest, ABuilderRefusedOnASpotTakesTheNextFreeOne) {
		const EntityID colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		const EntityID blueprint = world->createEntity();
		ecs::setPosition(*world, blueprint, fromLanding(1.5F, 7.0F));
		StructureBlueprint site;
		site.phase = StructureBlueprint::BuildPhase::UnderConstruction;
		site.workTotal = 1000.0F;
		world->addComponent<StructureBlueprint>(blueprint, site);
		GoalTask goal;
		goal.type = GoalType::Build;
		goal.owner = GoalOwner::ConstructionGoalSystem;
		goal.destinationEntity = blueprint;
		goal.destinationPosition = fromLanding(1.5F, 7.0F);
		goal.status = GoalStatus::Available;
		goal.builderSpots = {fromLanding(0.0F, 6.0F), fromLanding(3.0F, 6.0F)};
		const uint64_t goalId = GoalTaskRegistry::Get().createGoal(std::move(goal));
		refuseSpot(colonist, "build", goalId, 0);

		world->update(0.016F);
		ASSERT_TRUE(running(colonist, "build"));
		EXPECT_EQ(getTask(colonist)->chain.source.identity, TargetIdentity{SpotIndex{1}})
			<< "the refused nearer spot is passed over for the free one";
	}

	// He keeps his needs and meets them: leaving the colony takes nothing from the person.
	TEST_F(AIDecisionSystemTest, AHumanWhoLeftTheColonyStillMeetsHisNeeds) {
		auto colonist = createHuman({0.0F, 0.0F});
		leaveColony(*world, colonist);
		addKnownEntity(colonist, {8.0F, 3.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 40.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->update(0.016F);

		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
	}

	// =============================================================================
	// Storage-haul sizing: a haul to a storage is sized by what the destination can ACCEPT
	// of the specific item (Inventory::addableCount = stack headroom + freeSlots * stackSize),
	// NOT the storage's free-slot count. A 5-slot storage accepting RawMaterial proposes a haul
	// of up to 5 * 40 = 200 of a 40-stack material, not 5. This is the headline bug the physical-
	// stack model exposed: storage badly under-filled because the goal's slot-count drove the size.
	// =============================================================================

	TEST_F(AIDecisionSystemTest, StorageHaulSizedByAddableCountNotSlotCount) {
		auto& registry = assets::AssetRegistry::Get();

		// A light, one-hand, carryable RawMaterial with a 40 stack. Light enough (0.1 kg) that
		// carry weight (350/trip at 35 kg) never binds, so the destination's addableCount is the
		// sole cap and the slot-vs-item distinction is unambiguous.
		assets::AssetDefinition pelletDef;
		pelletDef.defName = "Pellet";
		pelletDef.label = "Pellet";
		pelletDef.handsRequired = 1;
		pelletDef.category = assets::ItemCategory::RawMaterial;
		pelletDef.capabilities.carryable = assets::CarryableCapability{1};
		pelletDef.itemProperties = assets::ItemProperties{};
		pelletDef.itemProperties->stackSize = 40;
		pelletDef.itemProperties->massKg = 0.1F;
		registry.registerTestDefinition(std::move(pelletDef));
		const uint32_t pelletId = registry.getDefNameId("Pellet");

		auto colonist = createHuman({0.0F, 0.0F});
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		// A loose ground pile of Pellet the colonist knows about (the haul source), holding more than the storage has room for.
		makeLoosePile(*world, world->createEntity(), pelletId, fromLanding(2.0F, 0.0F), 300);
		addKnownEntity(colonist, {2.0F, 0.0F}, pelletId, assets::CapabilityType::Carryable);

		// A 5-slot storage with an empty Inventory, plus the StorageGoalSystem-style Haul goal
		// pointing at it. The value under test is that the PROPOSED haul is sized by the storage container's room
		// in items (200), not its 5 slots.
		auto	  storage = world->createEntity();
		ecs::setPosition(*world, storage, fromLanding(4.0F, 0.0F));
		Inventory storageInv;
		storageInv.maxCapacity = 5;
		world->addComponent<Inventory>(storage, storageInv);
		world->addComponent<StorageConfiguration>(storage, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));

		GoalTask goal;
		goal.type = GoalType::Haul;
		goal.owner = GoalOwner::StorageGoalSystem;
		goal.destinationEntity = storage;
		goal.destinationPosition = fromLanding(4.0F, 0.0F);
		goal.acceptedCategories = {assets::ItemCategory::RawMaterial};
		goal.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		ASSERT_TRUE(running(colonist, "haul_from_pile")) << "colonist takes the storage haul when all needs are met";
		EXPECT_EQ(assets::AssetRegistry::Get().getDefName(task->chain.goal.item), "Pellet");
		EXPECT_EQ(task->chain.destination.entity(), storage);
		EXPECT_EQ(task->chain.goal.quantity, 200U)
			<< "sized by the storage's addableCount (5 slots x 40 stack = 200), not the 5-slot count";
		EXPECT_GT(task->chain.goal.quantity, 5U) << "not capped at the free-slot count";
	}

	// A storage haul whose pickup would lift nothing is not on offer, or the colonist re-picks it from
	// point-blank range and repeats a pickup that collects nothing (the action ends a haul whose pickup
	// came up empty). Two ways to have no room: a pack at its weight cap, and hands busy with an armful
	// of another two-hand good. The trace says which haul is waiting and why.
	TEST_F(AIDecisionSystemTest, StorageHaulNeedsRoomToCarryNow) {
		auto& registry = assets::AssetRegistry::Get();
		const auto registerItem = [&](const char* name, uint32_t hands, float massKg) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.handsRequired = hands;
			def.category = assets::ItemCategory::RawMaterial;
			def.capabilities.carryable = assets::CarryableCapability{1};
			def.itemProperties = assets::ItemProperties{};
			def.itemProperties->stackSize = 40;
			def.itemProperties->massKg = massKg;
			registry.registerTestDefinition(std::move(def));
		};
		registerItem("Pellet", 1, 0.1F);
		registerItem("Ballast", 1, 1.5F);
		registerItem("Plank", 2, 1.0F);
		registerItem("Log", 2, 1.0F);
		const uint32_t pelletId = registry.getDefNameId("Pellet");
		const uint32_t plankId = registry.getDefNameId("Plank");

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, {2.0F, 0.0F}, pelletId, assets::CapabilityType::Carryable);
		addKnownEntity(colonist, {0.0F, 2.0F}, plankId, assets::CapabilityType::Carryable);

		auto storage = world->createEntity();
		ecs::setPosition(*world, storage, fromLanding(4.0F, 0.0F));
		Inventory storageInv;
		storageInv.maxCapacity = 5;
		world->addComponent<Inventory>(storage, storageInv);
		// It takes Pellet and Plank only, so the Ballast and Logs the colonist carries are not stocked into it.
		StorageConfiguration storageConfig;
		storageConfig.setRule(StorageRule{.defName = "Pellet", .category = assets::ItemCategory::RawMaterial});
		storageConfig.setRule(StorageRule{.defName = "Plank", .category = assets::ItemCategory::RawMaterial});
		world->addComponent<StorageConfiguration>(storage, std::move(storageConfig));
		GoalTask goal;
		goal.type = GoalType::Haul;
		goal.owner = GoalOwner::StorageGoalSystem;
		goal.destinationEntity = storage;
		goal.destinationPosition = fromLanding(4.0F, 0.0F);
		goal.acceptedCategories = {assets::ItemCategory::RawMaterial};
		goal.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		const auto statusOf = [&](const char* item) {
			const auto* option = findOption(*getTrace(colonist), [&](const EvaluatedOption& o) {
				return onChain(o, "haul_from_pile") && o.chainItem == assets::AssetRegistry::Get().getDefNameId(item);
			});
			return option != nullptr ? std::optional<OptionStatus>{option->status} : std::nullopt;
		};

		// Pack at its weight cap (30 x 1.5 kg > 35 kg), hands holding a Log armful.
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Ballast", 30);
		inventory->leftHand = ItemStack{"Log", 1};
		inventory->rightHand = ItemStack{"Log", 1};
		world->update(0.016F);
		EXPECT_EQ(statusOf("Pellet"), OptionStatus::NoRoom) << "a full pack takes no Pellet";
		EXPECT_EQ(statusOf("Plank"), OptionStatus::NoRoom) << "hands busy with Logs take no Plank";
		EXPECT_FALSE(running(colonist, "haul_from_pile"));

		// Room again: both hauls are offered.
		removeItem(*inventory, "Ballast", 30);
		inventory->leftHand.reset();
		inventory->rightHand.reset();
		requestDecision(*getTask(colonist));
		world->update(0.016F);
		EXPECT_TRUE(statusOf("Pellet") == OptionStatus::Available || statusOf("Pellet") == OptionStatus::Selected);
		EXPECT_TRUE(statusOf("Plank") == OptionStatus::Available || statusOf("Plank") == OptionStatus::Selected);
		EXPECT_TRUE(running(colonist, "haul_from_pile")) << "and the colonist takes one";
	}

	// Goods a colonist carries that a storage container wants are delivered to it: a pack full of Ballast goes into a
	// storage container that takes raw materials.
	TEST_F(AIDecisionSystemTest, CarriedGoodsAStorageContainerWantsAreDelivered) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition ballast;
		ballast.defName = "Ballast";
		ballast.label = "Ballast";
		ballast.handsRequired = 1;
		ballast.category = assets::ItemCategory::RawMaterial;
		ballast.capabilities.carryable = assets::CarryableCapability{1};
		ballast.itemProperties = assets::ItemProperties{};
		ballast.itemProperties->stackSize = 40;
		ballast.itemProperties->massKg = 1.5F;
		registry.registerTestDefinition(std::move(ballast));

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		auto* inventory = world->getComponent<Inventory>(colonist);
		addItem(*inventory, "Ballast", 20);

		const glm::vec2 containerAt{4.0F, 0.0F};
		auto			storage = world->createEntity();
		ecs::setPosition(*world, storage, kLanding + containerAt);
		Inventory storageInv;
		storageInv.maxCapacity = 5;
		world->addComponent<Inventory>(storage, storageInv);
		world->addComponent<StorageConfiguration>(storage, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));
		GoalTask goal;
		goal.type = GoalType::Haul;
		goal.owner = GoalOwner::StorageGoalSystem;
		goal.destinationEntity = storage;
		goal.destinationPosition = kLanding + containerAt;
		goal.acceptedCategories = {assets::ItemCategory::RawMaterial};
		goal.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		world->update(0.016F);
		auto* task = getTask(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_TRUE(task->chain.goal.carried);
		EXPECT_EQ(assets::AssetRegistry::Get().getDefName(task->chain.goal.item), "Ballast");
		EXPECT_EQ(task->chain.destination.entity(), storage);
		EXPECT_EQ(task->chain.goal.quantity, 20U);

		world->registerSystem<MovementSystem>();
		world->registerSystem<PhysicsSystem>();
		for (int frame = 0; frame < 100 && running(colonist, "carry_in"); ++frame) {
			world->update(0.1F);
		}
		EXPECT_EQ(world->getComponent<Inventory>(storage)->getQuantity("Ballast"), 20U);
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Ballast"), 0U);
	}

	// A storage that is genuinely full (no free slot AND every stack at its cap) offers no haul:
	// addableCount is 0, so no haul is offered for it and the colonist falls through to another task
	// (here, Wander).
	TEST_F(AIDecisionSystemTest, FullStorageOffersNoHaulOption) {
		auto& registry = assets::AssetRegistry::Get();

		assets::AssetDefinition pelletDef;
		pelletDef.defName = "Pellet";
		pelletDef.label = "Pellet";
		pelletDef.handsRequired = 1;
		pelletDef.category = assets::ItemCategory::RawMaterial;
		pelletDef.capabilities.carryable = assets::CarryableCapability{1};
		pelletDef.itemProperties = assets::ItemProperties{};
		pelletDef.itemProperties->stackSize = 40;
		pelletDef.itemProperties->massKg = 0.1F;
		registry.registerTestDefinition(std::move(pelletDef));
		const uint32_t pelletId = registry.getDefNameId("Pellet");

		auto colonist = createHuman({0.0F, 0.0F});
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		addKnownEntity(colonist, {2.0F, 0.0F}, pelletId, assets::CapabilityType::Carryable);

		// 2-slot storage filled to its 40 cap on both slots: no free slot, no stack headroom.
		auto	  storage = world->createEntity();
		ecs::setPosition(*world, storage, fromLanding(4.0F, 0.0F));
		Inventory storageInv;
		storageInv.maxCapacity = 2;
		addItem(storageInv, "Pellet", 80);
		ASSERT_EQ(storageInv.addableCount("Pellet"), 0U);
		world->addComponent<Inventory>(storage, storageInv);
		world->addComponent<StorageConfiguration>(storage, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));

		GoalTask goal;
		goal.type = GoalType::Haul;
		goal.owner = GoalOwner::StorageGoalSystem;
		goal.destinationEntity = storage;
		goal.destinationPosition = fromLanding(4.0F, 0.0F);
		goal.acceptedCategories = {assets::ItemCategory::RawMaterial};
		goal.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		world->update(0.016F);

		EXPECT_FALSE(running(colonist, "haul_from_pile")) << "a full storage offers no haul; addableCount is 0";
		EXPECT_TRUE(wandering(colonist));
	}

	// A build site takes only what its manifest still lacks. Material credited straight onto the
	// site (as /api/dev/give does) leaves construction's Haul goal counter open until its next
	// refresh; that stale goal must offer no delivery, or the deposit records 0 and repeats forever.
	TEST_F(AIDecisionSystemTest, NoBuildSiteDeliveryForSatisfiedItem) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition plank;
		plank.defName = "Plank";
		plank.label = "Plank";
		plank.handsRequired = 1;
		plank.capabilities.carryable = assets::CarryableCapability{1};
		plank.itemProperties = assets::ItemProperties{};
		plank.itemProperties->stackSize = 50;
		plank.itemProperties->massKg = 0.1F;
		registry.registerTestDefinition(std::move(plank));

		auto colonist = createHuman({0.0F, 0.0F});
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);
		addItem(*world->getComponent<Inventory>(colonist), "Plank", 3);

		auto site = world->createEntity();
		ecs::setPosition(*world, site, fromLanding(4.0F, 0.0F));
		StructureBlueprint blueprint;
		blueprint.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
		blueprint.required = {{"Plank", 4}};
		blueprint.delivered = {{"Plank", 4}};
		world->addComponent<StructureBlueprint>(site, std::move(blueprint));

		GoalTask haul;
		haul.type = GoalType::Haul;
		haul.owner = GoalOwner::ConstructionGoalSystem;
		haul.destinationEntity = site;
		haul.destinationPosition = fromLanding(4.0F, 0.0F);
		haul.acceptedDefNameIds = {registry.getDefNameId("Plank")};
		haul.parentGoalId = 999;
		haul.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(haul));

		world->update(0.016F);

		EXPECT_FALSE(running(colonist, "carry_in")) << "the site already has every Plank it needs";
		EXPECT_EQ(findOption(*getTrace(colonist), [](const EvaluatedOption& o) { return onChain(o, "carry_in"); }), nullptr);
	}

	// A region's mark removes its thing whatever it would give, so a bush regrowing from an earlier cut is cleared all the
	// same.
	TEST_F(AIDecisionSystemTest, ARegrowingThingARegionMarkedIsClearedAllTheSame) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition bushDef;
		bushDef.defName = "Flora_TestBush";
		bushDef.label = "Test Bush";
		bushDef.capabilities.harvestable = assets::HarvestableCapability{};
		bushDef.capabilities.harvestable->yieldDefName = "Berry";
		bushDef.capabilities.harvestable->destructive = false;
		bushDef.capabilities.harvestable->regrowthTime = 60.0F;
		bushDef.capabilities.harvestable->amountMin = 2;
		bushDef.capabilities.harvestable->amountMax = 2;
		bushDef.capabilities.harvestable->durability = 10.0F;
		registry.registerTestDefinition(std::move(bushDef));
		const uint32_t bushId = registry.getDefNameId("Flora_TestBush");
		world->getSystem<AIDecisionSystem>().setSourceRegrowthCallback([](uint32_t, world::WorldPoint, double) -> std::optional<double> { return 1.0e9; });

		// He stands at the bush, so the clear starts where he is.
		auto colonist = createHuman({20.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		const glm::vec2 inside{20.0F, 0.0F};
		addKnownEntity(colonist, inside, bushId, assets::CapabilityType::Harvestable);
		regionMark(bushId, inside, "harvest", kLanding + inside);

		world->update(0.016F);

		ASSERT_TRUE(running(colonist, "cut_marked")) << "a regrowing bush was passed over";
		EXPECT_EQ(std::get<PlaceKey>(getTask(colonist)->chain.source.identity), placeKey(kLanding + inside, bushId));
		for (int tick = 0; tick < 40 && running(colonist, "cut_marked"); ++tick) {
			world->update(0.1F);
		}
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 2U) << "the clear's cut landed";
		EXPECT_FALSE(world->getComponent<Memory>(colonist)->knowsWorldEntity(kLanding + inside, bushId)) << "the cleared bush is forgotten";
	}

	// Two defs that yield the same item both serve a harvest goal for it, and a third that yields
	// something else isn't among its sources.
	TEST_F(AIDecisionSystemTest, HarvestGoalSeesEveryDefThatYieldsItsItem) {
		auto&	   registry = assets::AssetRegistry::Get();
		const auto registerFlora = [&](const char* name, const char* yield) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.capabilities.harvestable = assets::HarvestableCapability{};
			def.capabilities.harvestable->yieldDefName = yield;
			registry.registerTestDefinition(std::move(def));
			return registry.getDefNameId(name);
		};
		assets::AssetDefinition wood;
		wood.defName = "Wood";
		wood.label = "Wood";
		wood.itemProperties = assets::ItemProperties{};
		wood.category = assets::ItemCategory::RawMaterial;
		wood.itemProperties->stackSize = 40;
		wood.itemProperties->massKg = 0.1F;
		registry.registerTestDefinition(std::move(wood));
		const uint32_t woodId = registry.getDefNameId("Wood");
		const uint32_t oakId = registerFlora("Flora_Oak", "Wood");
		const uint32_t pineId = registerFlora("Flora_Pine", "Wood");
		const uint32_t bushId = registerFlora("Flora_Bush", "Berry");

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, {3.0F, 0.0F}, oakId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, {0.0F, 3.0F}, pineId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, {0.0F, -3.0F}, pineId, assets::CapabilityType::Harvestable);
		for (int i = 0; i < 10; ++i) {
			addKnownEntity(colonist, {-3.0F - static_cast<float>(i), 0.0F}, bushId, assets::CapabilityType::Harvestable);
		}

		const uint64_t woodGoal = makeStockingHarvest({0.0F, 0.0F}, "Wood");

		world->update(0.016F);

		int cuts = 0;
		for (const auto& option : getTrace(colonist)->options) {
			if (onChain(option, "cut_and_carry_in")) {
				EXPECT_EQ(option.chainItem, woodId);
				++cuts;
			}
		}
		EXPECT_EQ(cuts, 1) << "one option stands for every source of the goal";
		std::vector<PlaceKey> cut = sourceKeys(colonist, woodGoal, "cut_for_goal", woodId);
		std::sort(cut.begin(), cut.end());
		std::vector<PlaceKey> expected{
			placeKey(fromLanding(3.0F, 0.0F), oakId), placeKey(fromLanding(0.0F, 3.0F), pineId), placeKey(fromLanding(0.0F, -3.0F), pineId)
		};
		std::sort(expected.begin(), expected.end());
		EXPECT_EQ(cut, expected) << "the oak and both pines, no bush";
	}

	// A category goal takes every carryable of its category plus the items it names, one option per item
	// standing for each pile of it once however the goal names it (in its category, named too, or named
	// twice), and walks no other item. A goal naming one item twice offers each pile of it once too.
	TEST_F(AIDecisionSystemTest, HaulGoalsOfferEachPileOnce) {
		auto&	   registry = assets::AssetRegistry::Get();
		const auto registerItem = [&](const char* name, assets::ItemCategory category) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.handsRequired = 1;
			def.category = category;
			def.capabilities.carryable = assets::CarryableCapability{1};
			def.itemProperties = assets::ItemProperties{};
			def.itemProperties->stackSize = 40;
			def.itemProperties->massKg = 0.1F;
			registry.registerTestDefinition(std::move(def));
			return registry.getDefNameId(name);
		};
		const uint32_t pelletId = registerItem("Pellet", assets::ItemCategory::RawMaterial);
		const uint32_t breadId = registerItem("Bread", assets::ItemCategory::Food);
		const uint32_t trinketId = registerItem("Trinket", assets::ItemCategory::Tool);

		auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, {2.0F, 0.0F}, pelletId, assets::CapabilityType::Carryable);
		addKnownEntity(colonist, {3.0F, 0.0F}, pelletId, assets::CapabilityType::Carryable);
		addKnownEntity(colonist, {0.0F, 2.0F}, breadId, assets::CapabilityType::Carryable);
		for (int i = 0; i < 10; ++i) {
			addKnownEntity(colonist, {-2.0F - static_cast<float>(i), 0.0F}, trinketId, assets::CapabilityType::Carryable);
		}

		const auto makeStorageContainerWithRules = [&](glm::vec2 at, std::vector<StorageRule> rules) {
			auto container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + at);
			world->addComponent<Inventory>(container, Inventory::createForStorage());
			world->addComponent<StorageConfiguration>(container, StorageConfiguration{.rules = std::move(rules)});
			return container;
		};
		const glm::vec2 categoryAt{4.0F, 4.0F};
		const glm::vec2 namedAt{-4.0F, 4.0F};
		GoalTask category;
		category.type = GoalType::Haul;
		category.owner = GoalOwner::StorageGoalSystem;
		category.destinationEntity = makeStorageContainerWithRules(categoryAt, {StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial},
														  StorageRule{.defName = "Bread", .category = assets::ItemCategory::Food}});
		category.destinationPosition = kLanding + categoryAt;
		category.acceptedCategories = {assets::ItemCategory::RawMaterial};
		category.acceptedDefNameIds = {breadId, pelletId, breadId};
		category.status = GoalStatus::Available;
		const uint64_t categoryGoal = GoalTaskRegistry::Get().createGoal(std::move(category));
		GoalTask named;
		named.type = GoalType::Haul;
		named.owner = GoalOwner::StorageGoalSystem;
		named.destinationEntity = makeStorageContainerWithRules(namedAt, {StorageRule{.defName = "Pellet", .category = assets::ItemCategory::RawMaterial}});
		named.destinationPosition = kLanding + namedAt;
		named.acceptedDefNameIds = {pelletId, pelletId};
		named.status = GoalStatus::Available;
		const uint64_t namedGoal = GoalTaskRegistry::Get().createGoal(std::move(named));

#ifdef DEVELOPMENT_BUILD
		const uint64_t walksBefore = shippedChains.evaluator->memoryWalks;
#endif
		world->update(0.016F);

		const auto& options = getTrace(colonist)->options;
		const auto	offered = [&](uint64_t goal, const char* item) {
			 return std::count_if(options.begin(), options.end(), [&](const EvaluatedOption& o) {
				 return onChain(o, "haul_from_pile") && o.chainGoalId == goal && o.chainItem == assets::AssetRegistry::Get().getDefNameId(item);
			 });
		};
		EXPECT_EQ(offered(categoryGoal, "Pellet"), 1) << "in the category and named: one option";
		EXPECT_EQ(offered(categoryGoal, "Bread"), 1) << "named twice: one option";
		EXPECT_EQ(offered(categoryGoal, "Trinket"), 0) << "another category";
		EXPECT_EQ(offered(namedGoal, "Pellet"), 1) << "named twice: one option";
		EXPECT_EQ(offered(namedGoal, "Bread"), 0);
#ifdef DEVELOPMENT_BUILD
		EXPECT_EQ(shippedChains.evaluator->memoryWalks - walksBefore, 2U) << "each item's piles once, however many goals ask; the trinkets never";
#endif
		const auto sorted = [](std::vector<PlaceKey> keys) {
			std::sort(keys.begin(), keys.end());
			return keys;
		};
		const PlaceKey pelletNear = placeKey(fromLanding(2.0F, 0.0F), pelletId);
		const PlaceKey pelletFar = placeKey(fromLanding(3.0F, 0.0F), pelletId);
		const PlaceKey bread = placeKey(fromLanding(0.0F, 2.0F), breadId);
		EXPECT_EQ(sorted(sourceKeys(colonist, categoryGoal, "pile_for_goal", pelletId)), sorted({pelletNear, pelletFar}))
			<< "each pile once among the options' sources";
		EXPECT_EQ(sourceKeys(colonist, categoryGoal, "pile_for_goal", breadId), (std::vector<PlaceKey>{bread}));
		EXPECT_EQ(sorted(sourceKeys(colonist, namedGoal, "pile_for_goal", pelletId)), sorted({pelletNear, pelletFar}));
	}

	// A craft fetch must not be offered when the colonist is at/over its carry-weight cap: the
	// Pickup clamps to cargoUnitsThatFit and adds 0, the staged count never rises, and the AI would
	// otherwise re-issue the identical fetch every tick -- an infinite "fetch -> collect 0 -> fetch"
	// loop that never completes the craft (observed in-game with an over-loaded colonist). The fetch
	// branch skips when no unit fits, so the colonist falls through to another task instead of spinning.
	TEST_F(AIDecisionSystemTest, OverweightColonistOffersNoCraftFetch) {
		auto& registry = assets::AssetRegistry::Get();

		// The recipe material to fetch: a one-hand carryable RawMaterial.
		assets::AssetDefinition stoneDef;
		stoneDef.defName = "SmallStone";
		stoneDef.label = "Small Stone";
		stoneDef.handsRequired = 1;
		stoneDef.category = assets::ItemCategory::RawMaterial;
		stoneDef.capabilities.carryable = assets::CarryableCapability{1};
		stoneDef.itemProperties = assets::ItemProperties{};
		stoneDef.itemProperties->stackSize = 100;
		stoneDef.itemProperties->massKg = 1.5F;
		registry.registerTestDefinition(std::move(stoneDef));

		// Heavy ballast UNRELATED to the recipe: the colonist is carrying a load of this (e.g. cargo
		// hauled earlier), so it's at the carry cap when the craft fetch comes up. It must NOT be the
		// fetched material, or the colonist would just deliver it from inventory.
		assets::AssetDefinition ballastDef;
		ballastDef.defName = "Ballast";
		ballastDef.label = "Ballast";
		ballastDef.handsRequired = 1;
		ballastDef.category = assets::ItemCategory::RawMaterial;
		ballastDef.capabilities.carryable = assets::CarryableCapability{1};
		ballastDef.itemProperties = assets::ItemProperties{};
		ballastDef.itemProperties->stackSize = 100;
		ballastDef.itemProperties->massKg = 1.5F;
		registry.registerTestDefinition(std::move(ballastDef));

		// Resolve the material id after both registrations are in. registerTestDefinition now appends
		// ids stably, but capturing once everything is registered keeps the test honest regardless of
		// interning internals. (The original CI-only failure was a stale id captured between
		// registrations that, after the map rehashed on libstdc++, aliased "Ballast" -- so the
		// inventory-source craft-haul delivered the colonist's 30-unit ballast load to the station,
		// the very Haul this test forbids.)
		const uint32_t stoneId = registry.getDefNameId("SmallStone");

		auto colonist = createHuman({0.0F, 0.0F});
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 100.0F);
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		// Load the pack past the carry-weight cap (30 x 1.5 kg = 45 kg > 35 kg) with ballast, so any
		// further pickup of SmallStone lifts 0.
		auto* inventory = world->getComponent<Inventory>(colonist);
		ASSERT_NE(inventory, nullptr);
		addItem(*inventory, "Ballast", 30);
		ASSERT_EQ(ecs::cargoUnitsThatFit(*inventory, registry, "SmallStone"), 0U)
			<< "precondition: the over-loaded colonist can lift no SmallStone";
		ASSERT_EQ(ecs::availableQuantity(*inventory, "SmallStone"), 0U)
			<< "precondition: the colonist holds none of the fetched material (no inventory-source delivery)";

		// A loose SmallStone the colonist remembers (the fetch source).
		addKnownEntity(colonist, {2.0F, 0.0F}, stoneId, assets::CapabilityType::Carryable);

		// Craft goal needs 2 SmallStone; its child craft-haul goal is Available to fetch.
		const auto station = world->createEntity();
		ecs::setPosition(*world, station, fromLanding(4.0F, 0.0F));
		makeStationNeed(station, "SmallStone", 2);

		GoalTask craft;
		craft.type = GoalType::Craft;
		craft.owner = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = station;
		craft.destinationPosition = fromLanding(4.0F, 0.0F);
		craft.status = GoalStatus::Blocked;
		const uint64_t craftId = GoalTaskRegistry::Get().createGoal(std::move(craft));

		GoalTask haul;
		haul.type = GoalType::Haul;
		haul.owner = GoalOwner::CraftingGoalSystem;
		haul.destinationEntity = station;
		haul.destinationPosition = fromLanding(4.0F, 0.0F);
		haul.acceptedDefNameIds = {stoneId};
		haul.parentGoalId = craftId;
		haul.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(haul));

		world->update(0.016F);

		EXPECT_FALSE(running(colonist, "haul_from_pile"))
			<< "an over-weight colonist offers no craft fetch; the pickup would lift 0 and loop forever";
		EXPECT_FALSE(running(colonist, "carry_in")) << "the ballast load went to the station";
	}

	// =============================================================================
	// Direct player control
	// =============================================================================

	// Under player control the AI must NOT pick a task even when a need is actionable and a
	// fulfilling source is known; releasing control resumes normal selection.
	TEST_F(AIDecisionSystemTest, PlayerControlSuppressesTaskSelection) {
		auto colonist = createHuman({0.0F, 0.0F});
		addKnownEntity(colonist, {8.0F, 3.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		setNeedValue(colonist, "hunger", 100.0F);
		setNeedValue(colonist, "thirst", 40.0F); // actionable: normally picks the drinking chain
		setNeedValue(colonist, "energy", 100.0F);
		setNeedValue(colonist, "bladder", 100.0F);

		world->getSystem<AIDecisionSystem>().enterControl(colonist);
		EXPECT_NE(world->getComponent<PlayerControlled>(colonist), nullptr);

		world->update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_FALSE(task->isActive()); // selection suppressed: colonist stands and waits

		// Release: the AI resumes and selects the thirst task on the next tick.
		world->getSystem<AIDecisionSystem>().releaseControl(colonist);
		EXPECT_EQ(world->getComponent<PlayerControlled>(colonist), nullptr);

		world->update(0.016F);
		task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_TRUE(task->chain.active());
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
	}

	// A player move order sets a Moving task pointed at the goal, and the control gate keeps it
	// (doesn't re-select) across a tick. No NavigationSystem is wired (headless), so the goal is
	// taken as-is rather than snapped.
	TEST_F(AIDecisionSystemTest, PlayerMoveOrderSetsMovingTaskToGoal) {
		auto colonist = createColonist({0.0F, 0.0F});
		auto& ai = world->getSystem<AIDecisionSystem>();
		ai.enterControl(colonist);

		const glm::vec2 goal{5.0F, 7.0F};
		const std::optional<glm::vec2> routed = test::metersFromLanding(ai.issuePlayerMoveOrder(colonist, kLanding + goal));
		ASSERT_TRUE(routed.has_value());
		EXPECT_NEAR(routed->x, goal.x, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(routed->y, goal.y, ecs::test::kPlaceRoundingMeters);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_EQ(task->state, TaskState::Moving);
		EXPECT_FALSE(task->isActive());
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).x, goal.x, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).y, goal.y, ecs::test::kPlaceRoundingMeters);

		auto* movementTarget = world->getComponent<MovementTarget>(colonist);
		ASSERT_NE(movementTarget, nullptr);
		EXPECT_TRUE(movementTarget->active);
		EXPECT_NEAR(world::offset(kLanding, movementTarget->target).x, goal.x, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, movementTarget->target).y, goal.y, ecs::test::kPlaceRoundingMeters);

		// The control gate preserves the player order: a tick doesn't re-select it away.
		world->update(0.016F);
		task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_EQ(task->state, TaskState::Moving);
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).x, goal.x, ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(world::offset(kLanding, task->targetPosition).y, goal.y, ecs::test::kPlaceRoundingMeters);
	}

	// Taking control mid-action abandons the in-progress Action too, not just the Task. Otherwise
	// ActionSystem (which starts a new action only when the current one is inactive) would later run
	// the stale action against whatever task the colonist picks up after release, applying a
	// mismatched effect. Uses a non-interruptable Eat -- the case the normal task-switch path is
	// structurally forbidden from abandoning, which taking control abandons unconditionally.
	TEST_F(AIDecisionSystemTest, EnterControlClearsInProgressAction) {
		auto colonist = createHuman({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "hunger", 20.0F);
		ChainTarget here;
		here.identity = PointPlace{};
		here.position = kLanding;
		here.goal = kLanding;
		ASSERT_EQ(
			ecs::testing::startChainAt(
				*world, ecs::testing::shippedEntries(), colonist, "human/eat_a_meal", 2,
				{.target = here, .entryKind = ChainEntryKind::Need, .needs = getNeeds(colonist)->bitOf("hunger")}
			),
			ChainRun::Running
		);
		world->getSystem<ActionSystem>().update(0.016F);

		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		ASSERT_TRUE(performing(colonist, "human/eat")) << "a non-interruptable eat is under way";

		world->getSystem<AIDecisionSystem>().enterControl(colonist);

		auto* action = world->getComponent<Action>(colonist);
		ASSERT_NE(action, nullptr);
		EXPECT_FALSE(action->isActive()); // stale action cleared: won't fire against a later task

		task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		EXPECT_FALSE(task->isActive());
	}

	// He sets off for a meal of one berry from the nearest of two piles and turns critical before the route answers. The
	// answer picks the other pile: its meal is sized for his hunger then, not the one the round was asked at.
	TEST_F(AIDecisionSystemTest, AnAlternateTheRouteAnswerPicksTakesTheMealOfHisNeedsThen) {
		const EntityID colonist = createHuman({0.0F, 0.0F});
		setNeedValue(colonist, "hunger", 40.0F);
		const uint32_t	berry = assets::AssetRegistry::Get().getDefNameId("Berry");
		const glm::vec2 nearPile{3.0F, 0.0F};
		const glm::vec2 farPile{6.0F, 0.0F};
		addKnownEntity(colonist, nearPile, berry, assets::CapabilityType::Carryable);
		addKnownEntity(colonist, farPile, berry, assets::CapabilityType::Carryable);
		const auto pileTarget = [berry](glm::vec2 at, uint32_t meal) {
			ChainTarget target;
			target.identity = placeKey(kLanding + at, berry);
			target.defNameId = berry;
			target.item = berry;
			target.position = kLanding + at;
			target.goal = kLanding + at;
			target.claimKind = assets::ClaimKind::SourceQuantity;
			target.claimTarget = ClaimTarget::worldKey(std::get<PlaceKey>(target.identity));
			target.claimQuantity = meal;
			return target;
		};
		const NeedMask hunger = getNeeds(colonist)->bitOf("hunger");
		ASSERT_EQ(
			ecs::testing::startChainAt(
				*world, ecs::testing::shippedEntries(), colonist, "human/eat_a_meal", 0,
				{.target = pileTarget(nearPile, 1), .entryKind = ChainEntryKind::Need, .needs = hunger}
			),
			ChainRun::Running
		);
		Task& task = *getTask(colonist);
		task.sourceChoices.clear();
		for (const glm::vec2 at : {nearPile, farPile}) {
			task.sourceChoices.push({.target = kLanding + at, .goal = kLanding + at, .sourceKey = placeKey(kLanding + at, berry), .itemDefNameId = berry, .quantity = 1, .left = 5});
		}

		setNeedValue(colonist, "hunger", 5.0F);
		const uint32_t meal = mealUnits(assets::AssetRegistry::Get(), berry, 95.0F - 5.0F);
		ASSERT_GT(meal, 1U) << "test setup: a critical meal is larger than the one the round sized";
		ASSERT_TRUE(moveToSourceChoice(colonist, 1));
		EXPECT_EQ(std::get<PlaceKey>(task.chain.stepTarget.identity), placeKey(kLanding + farPile, berry));
		EXPECT_EQ(task.chain.stepTarget.claimQuantity, meal);
		uint32_t claimed = 0;
		for (const Claim& claim : task.claims) {
			claimed += claim.kind() == ClaimKind::SourceQuantity ? claim.quantity() : 0U;
		}
		EXPECT_EQ(claimed, meal) << "the claim on the other pile follows the meal";

		// A choice that is one item by its id is walked to and claimed as that item, whole.
		const EntityID his = world->createEntity();
		task.sourceChoices.push({.target = kLanding + nearPile, .goal = kLanding + nearPile, .sourceKey = placeKey(kLanding + nearPile, berry), .itemDefNameId = berry, .quantity = 1, .uniqueItem = his});
		ASSERT_TRUE(moveToSourceChoice(colonist, 2));
		EXPECT_EQ(task.chain.stepTarget.uniqueItem, his);
		EXPECT_EQ(task.chain.stepTarget.claimQuantity, 1U);
		EXPECT_TRUE(std::ranges::any_of(task.claims, [his](const Claim& claim) {
			return claim.kind() == ClaimKind::Use && claim.target() == ClaimTarget::entity(his);
		}));
		EXPECT_TRUE(std::ranges::none_of(task.claims, [](const Claim& claim) { return claim.kind() == ClaimKind::SourceQuantity; }));
	}

	// =============================================================================
	// Nav holds that must end
	// =============================================================================

	// A Wander that nav stopped (no believed route to its point: CantFindWayTo, movement off) takes
	// the next re-eval's fresh point instead of staying pinned to the unreachable one.
	TEST_F(AIDecisionSystemTest, StoppedWanderRepicksFreshTarget) {
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));

		world->update(0.016F);
		auto* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		ASSERT_TRUE(wandering(colonist));
		const glm::vec2 unreachable = world::offset(kLanding, task->targetPosition);

		// What a "no known way" answer leaves on the task and its movement.
		task->navState = NavState::CantFindWayTo;
		getMovementTarget(colonist)->active = false;

		world->update(0.016F); // a stopped colonist re-decides at once, not on the periodic interval
		EXPECT_TRUE(wandering(colonist));
		EXPECT_NE(world::offset(kLanding, task->targetPosition), unreachable) << "re-picked a fresh wander point";
		EXPECT_TRUE(getMovementTarget(colonist)->active);
		EXPECT_EQ(task->navState, NavState::Traveling);
	}

	// A wander whose route waits on ground still to be meshed (movement off) is no walk worth keeping: at the next
	// interval decision he takes a fresh point, as a stopped wander does.
	TEST_F(AIDecisionSystemTest, AWanderWaitingOnGroundDrawsAFreshPointAtTheNextInterval) {
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));

		world->update(0.016F);
		Task* task = getTask(colonist);
		ASSERT_TRUE(wandering(colonist));
		const glm::vec2 waiting = world::offset(kLanding, task->targetPosition);

		// What an "awaiting mesh" answer leaves on the task and its movement.
		task->navState = NavState::AwaitingMesh;
		getMovementTarget(colonist)->active = false;

		world->update(0.016F);
		EXPECT_TRUE(isNear(task->targetPosition, waiting)) << "with movement off he decides on the interval, not at once";
		world->update(reEvalInterval());
		world->update(0.016F);
		EXPECT_TRUE(wandering(colonist));
		EXPECT_NE(world::offset(kLanding, task->targetPosition), waiting) << "a fresh wander point";
	}

	namespace {
		// Open grassland with one pond, 16 m on a side.
		constexpr glm::vec2 kPond{40.0F, 40.0F};
		constexpr float		kPondHalfSide = 8.0F;

		// Open land cut by two straight rivers, 6 m wide, along y = +20 and y = -20, running past both ends of all the
		// ground laid: three land components, the band between them (where the colonist stands), the south bank and the
		// north bank. Reach is unbounded, so banks joined round a river's end on meshed ground would be joined.
		constexpr float	 kRiverY = 20.0F;
		constexpr float	 kRiverHalfWidth = 3.0F;
		constexpr double kPastTheLand = 2600.0;

		// Ground laid for tests that stay beside their water, and past the end of a river they go round.
		constexpr double kBesideWaterMeters = 400.0;
		constexpr double kPastTheEndMeters = 100.0;

		struct StraightWater {
			double west;
			double east;
			double y;
			double halfWidth;
		};

		// Ground laid round the landing with these waters in it, east to west, all of it placed. The fixtures wire no
		// placement data into it, so each is made once per process and shared by every test that wires it.
		class WateredLand {
		  public:
			WateredLand(std::initializer_list<StraightWater> waters, double meters)
				: made(world::WorldGrid::active().planet()) {
				for (const StraightWater& water : waters) {
					// East as it is at the landing, which beside a pole is another way at the shore.
					const world::WorldPoint shore = fromLanding(0.5 * (water.west + water.east), water.y + water.halfWidth);
					const glm::vec2			along = world::offset(shore, fromLanding(water.east, water.y + water.halfWidth));
					made.addLake({
						.shore = shore.place(),
						.heading = std::atan2(along.y, along.x),
						.shoreMeters = water.east - water.west,
						.acrossMeters = 2.0 * water.halfWidth,
					});
				}
				made.stand(kLanding.place(), meters);
				placeEveryChunk(made.keeper());
			}

			world::globe::GroundKeeper* keeper() { return &made.keeper(); }

		  private:
			world::globe::test_support::MadeUpGround made;
		};

		world::globe::GroundKeeper* pondLand() {
			static WateredLand land({{.west = kPond.x - kPondHalfSide, .east = kPond.x + kPondHalfSide, .y = kPond.y, .halfWidth = kPondHalfSide}}, kBesideWaterMeters);
			return land.keeper();
		}

		world::globe::GroundKeeper* twoRiverLand() {
			static WateredLand land(
				{{.west = -kPastTheLand, .east = kPastTheLand, .y = kRiverY, .halfWidth = kRiverHalfWidth},
				 {.west = -kPastTheLand, .east = kPastTheLand, .y = -kRiverY, .halfWidth = kRiverHalfWidth}},
				kBesideWaterMeters
			);
			return land.keeper();
		}
	} // namespace

	// The running game's first decision can happen before its chunks are ready, so before any ground
	// is meshed. This wires a real NavigationSystem (open land unless a fixture picks other
	// ground, an empty construction world) plus MovementSystem and PhysicsSystem, so a test can
	// hold the chunks back (withholdChunks) to let the AI decide with no mesh, then hand them over and
	// settle the NavigationSystem alone (finishPendingBuilds: no sim time passes, and the AI sees the mesh
	// on the next tick), and then check the colonist walks a route. Only movers mesh, so a test creates
	// its colonists before it settles.
	class AIDecisionFirstMeshTest : public AIDecisionSystemTest {
	  protected:
		void SetUp() override {
			AIDecisionSystemTest::SetUp();

			// The nav mesh asks once, with its ground, how far an obstacle reaches from its place, so one as wide as any the
			// tests place later is known by then. It is never placed.
			assets::AssetDefinition widest;
			widest.defName = "Test_WidestObstacle";
			widest.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {6.0F, 6.0F}});
			assets::AssetRegistry::Get().registerTestDefinition(std::move(widest));

			nav = &world->registerSystem<NavigationSystem>();
			nav->setGround(land());
			placeNothingElsewhere(placement);
			nav->setPlacementData(&placement);
			nav->setConstructionWorld(&construction);
			world->getSystem<AIDecisionSystem>().setNavigationSystem(nav);
			world->registerSystem<MovementSystem>();
			world->registerSystem<PhysicsSystem>();
		}

		// The ground the fixture's NavigationSystem builds over.
		[[nodiscard]] virtual world::globe::GroundKeeper* land() const { return ecs::testing::openLand(); }

		// Built walls from corner to corner, open or closed into a loop; their segments.
		std::vector<construction::SegmentId> buildWalls(std::span<const geometry::Vec2i64> corners, bool closed) {
			std::vector<construction::SegmentId> walls;
			const std::size_t					 count = closed ? corners.size() : corners.size() - 1;
			for (std::size_t i = 0; i < count; ++i) {
				const auto commit = construction.commitSegment(
					construction::test::landingFrame(), corners[i], corners[(i + 1) % corners.size()], "Wood", "Standard", construction::kInvalidFoundation, construction.version()
				);
				EXPECT_TRUE(commit.ok());
				for (const auto id : commit.createdSegments) {
					construction.setSegmentState(id, construction::FoundationState::Built);
					walls.push_back(id);
				}
			}
			return walls;
		}

		// The chunks aren't ready yet: movers take their limits, which wait, and nothing is meshed until
		// settleWithChunks hands the ready chunks over.
		void withholdChunks() {
			unmade = std::make_unique<world::globe::test_support::MadeUpGround>(world::WorldGrid::active().planet());
			nav->setGround(&unmade->keeper());
		}

		// The chunks are ready: hand them to the NavigationSystem and settle it.
		void settleWithChunks() {
			nav->setGround(land());
			nav->finishPendingBuilds();
		}

		// A mover standing at `at` that is not a colonist: nothing but nav acts on it, and its disc meshes
		// the ground and placed obstacles there.
		EntityID addLookout(glm::vec2 at) {
			const EntityID e = world->createEntity();
			ecs::setPosition(*world, e, kLanding + at);
			world->addComponent<AgentRadius>(e, AgentRadius{});
			return e;
		}

		// A lookout that sees `sightMeters`, so the ground round `at` is meshed that far and
		// a margin beyond, as if walked: a colonist wandering inside it takes no new ground.
		EntityID addLookout(glm::vec2 at, float sightMeters) {
			const EntityID e = addLookout(at);
			Memory		   memory;
			memory.sightRadius = sightMeters;
			world->addComponent<Memory>(e, std::move(memory));
			return e;
		}

		// A route verdict on every point the next decision's wander will draw round `from`, where `colonist` stands.
		void passOverTheNextDraw(EntityID colonist, glm::vec2 from) {
			foundation::Pcg32 foreseen = entityDraws(world->sessionSeed(), colonist, world->updateNumber() + 1, DrawPurpose::Decision);
			auto&			  memo = *world->getComponent<SourceReachMemo>(colonist);
			const SourceReachMemo::Key now{
				.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = world->getComponent<Memory>(colonist)->beliefVersion
			};
			for (int draw = 0; draw < 6; ++draw) {
				const float angle = foreseen.nextFloat() * 2.0F * std::numbers::pi_v<float>;
				const float distance = 2.4F + foreseen.nextFloat() * (8.0F - 2.4F);
				memo.recordVerdict(placeKey(kLanding + from + glm::vec2{std::cos(angle) * distance, std::sin(angle) * distance}, 0), now, aiTick());
			}
		}

		[[nodiscard]] bool followingRoute(EntityID colonist) {
			const auto* navPath = world->getComponent<NavPath>(colonist);
			return getMovementTarget(colonist)->active && navPath != nullptr && navPath->valid;
		}

		// Lets an idle colonist pick a wander and walk it until it is actually moving.
		[[nodiscard]] bool walkUntilMoving(EntityID colonist) {
			for (int i = 0; i < 20; ++i) {
				world->update(kTick);
				if (glm::length(world->getComponent<Velocity>(colonist)->value) > 0.5F) {
					return true;
				}
			}
			return false;
		}

		static constexpr float kTick = 0.1F;
		static constexpr int   kTicksAfterMesh = 20; // 2 s, four kReEvalInterval (0.5 s) periods

		// The base TearDown resets the world, and its NavigationSystem waits out any patches in
		// flight, before this member goes away.
		construction::ConstructionWorld		 construction;
		// Every fixture chunk placed with nothing; a test may withhold a chunk's placement (`placed`).
		assets::PlacementExecutor				 placement{assets::AssetRegistry::Get()};
		NavigationSystem*							 nav = nullptr;
		// Never updated, so it has no ground: withholdChunks wires it.
		std::unique_ptr<world::globe::test_support::MadeUpGround> unmade;
	};

	// With no mesh (the chunks aren't ready yet) an idle colonist (needs met, no known sources) has
	// nothing it can navigate to, so the decision parks the no-option hold: no task, movement
	// off. Once the mesh lands the re-eval offers a real, reachable wander, and he takes it.
	TEST_F(AIDecisionFirstMeshTest, IdleHoldTakesLiveWanderOnceMeshLands) {
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		withholdChunks();

		world->update(kTick);
		ASSERT_FALSE(nav->hasMesh()) << "the first decision must run before any mesh exists";
		const Task* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		ASSERT_FALSE(task->isActive()) << "the hold is no task";
		EXPECT_EQ(task->reason, "Waiting for the area to settle") << "the hold says why he stands";
		ASSERT_FALSE(getMovementTarget(colonist)->active) << "nothing moves without a mesh";

		// The hold keeps the periodic throttle: a tick later the trace hasn't been rebuilt.
		const auto firstEvaluation = getTrace(colonist)->evaluatedAt;
		world->update(kTick);
		EXPECT_EQ(getTrace(colonist)->evaluatedAt, firstEvaluation)
			<< "a parked colonist must not re-decide every frame";

		settleWithChunks();
		ASSERT_TRUE(nav->hasMesh()) << "navmesh never built";

		bool walking = false;
		for (int i = 0; i < kTicksAfterMesh && !walking; ++i) {
			world->update(kTick);
			walking = wandering(colonist) && followingRoute(colonist);
		}
		EXPECT_TRUE(walking) << "still parked " << kTicksAfterMesh << " ticks after the mesh landed (\"" << task->reason
							 << "\")";
	}

	// Every point one decision's wander draws is passed over (each holds a route verdict here), so he holds; the batch
	// records no wait, so the next decision from the same spot draws a fresh batch and he wanders.
	TEST_F(AIDecisionFirstMeshTest, AWanderBatchPassedOverRecordsNoWait) {
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		setNeedValue(colonist, "thirst", 24.0F);
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		nav->finishPendingBuilds();

		passOverTheNextDraw(colonist, {0.0F, 0.0F});

		world->update(kTick);
		ASSERT_FALSE(getTask(colonist)->isActive()) << "every drawn point was passed over";
		EXPECT_EQ(getTrace(colonist)->needsWithNoSource, getNeeds(colonist)->bitOf("thirst")) << "still in want of water he knows none of";
#ifdef DEVELOPMENT_BUILD
		EXPECT_FALSE(shippedChains.evaluator->waits(colonist)) << "a drawn batch records no wait";
#endif
		for (int i = 0; i < kTicksAfterMesh && !running(colonist, "common/wander"); ++i) {
			world->update(kTick);
		}
		EXPECT_TRUE(running(colonist, "common/wander")) << "a fresh batch from the same spot";
	}

	// The hold decides on the interval, but a need turning critical wakes it at once: food in his pack is eaten the next
	// frame, not after the interval.
	TEST_F(AIDecisionFirstMeshTest, ANeedTurningCriticalWakesTheHoldAtOnce) {
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 2);
		withholdChunks();

		world->update(kTick);
		ASSERT_FALSE(nav->hasMesh());
		ASSERT_FALSE(getTask(colonist)->isActive()) << "he holds";
		world->update(kTick);
		ASSERT_FALSE(getTask(colonist)->isActive()) << "the hold waits for the interval";

		setNeedValue(colonist, "hunger", 5.0F);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "human/eat_a_meal")) << "the critical need decided at once";
	}

	// A wander's route that finds no known way leaves no verdict on its point, which is drawn afresh at every decision
	// and so is nothing to remember, and he takes a fresh point at once.
	TEST_F(AIDecisionFirstMeshTest, AFailedWanderRouteLeavesNoVerdictOnItsPoint) {
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		ASSERT_TRUE(walkUntilMoving(colonist));
		ASSERT_TRUE(wandering(colonist));
		const glm::vec2 point = world::offset(kLanding, getTask(colonist)->chain.stepTarget.position);

		failRouteOf(colonist);
		ASSERT_EQ(getTask(colonist)->navState, NavState::CantFindWayTo);
		EXPECT_FALSE(world->getComponent<SourceReachMemo>(colonist)->hasVerdict(placeKey(kLanding + point, 0))) << "no verdict on the point";

		world->update(kTick);
		EXPECT_TRUE(wandering(colonist));
		EXPECT_NE(world::offset(kLanding, getTask(colonist)->chain.stepTarget.position), point) << "a fresh point";
	}

	// A colonist standing in ground on its way in (his chunk's placement is late) while others' limits
	// land one a tick (lookouts whose sight grows, short of urgent): each landing may be news to him,
	// but he asks again no more than once every kReEvalInterval, and once ground is in under him he
	// routes.
	TEST_F(AIDecisionFirstMeshTest, AwaitingMeshAsksAtMostOnceAReEvalInterval) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition berryBush;
		berryBush.defName						= "Flora_BerryBush";
		berryBush.capabilities.harvestable		= assets::HarvestableCapability{};
		berryBush.capabilities.harvestable->yieldDefName = "Berry";
		registry.registerTestDefinition(std::move(berryBush));

		withholdChunks();
		const glm::vec2				 start{-100.0F, 20.0F};
		const world::ChunkCoordinate late = (kLanding + glm::vec2(start.x, start.y)).chunk();
		placement.unloadChunk(late);
		// Lookouts in a row whose limits' obstacle queries stay clear of his chunk.
		constexpr float		  kSpacing = 40.0F;
		constexpr int		  kLookouts = 12;
		std::vector<EntityID> lookouts;
		for (int k = 0; k < kLookouts; ++k) {
			lookouts.push_back(addLookout({100.0F + kSpacing * static_cast<float>(k), 20.0F}, kDefaultSightRadius));
		}
		const auto colonist = createHuman(start);
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, start + glm::vec2{6.0F, 2.0F}, registry.getDefNameId("Flora_BerryBush"), assets::CapabilityType::Harvestable);
		world->update(kTick);
		const Task& task = *getTask(colonist);
		ASSERT_EQ(task.navState, NavState::AwaitingMesh);

		const std::uint64_t asked	   = nav->routeStats().requests;
		const std::uint64_t generation = nav->generation();
		int					ticks	   = 1;
		nav->setGround(land());
		world->update(kTick);
		const float growth = 1.5F * static_cast<float>(nav::globe::NavFeed::kRetakeStepMeters);
		for (const EntityID lookout : lookouts) {
			world->getComponent<Memory>(lookout)->sightRadius += growth;
		}
		for (; ticks <= kLookouts; ++ticks) {
			world->update(kTick);
		}
		placeNothingElsewhere(placement);
		for (; ticks < 200 && task.navState != NavState::Traveling; ++ticks) {
			world->update(kTick);
		}
		ASSERT_EQ(task.navState, NavState::Traveling) << "never routed once his ground was in";
		const std::uint64_t landings = nav->generation() - generation;
		const std::uint64_t requests = nav->routeStats().requests - asked;
		const auto			bound	 = static_cast<std::uint64_t>(std::ceil(static_cast<float>(ticks) * kTick / reEvalInterval())) + 1;
		EXPECT_LE(requests, bound) << ticks << " ticks";
		EXPECT_LT(requests, landings) << "too few landings to tell a floor from asking on each";
	}

	// A colonist that knows an edible harvestable picks the gather-food option on its first decision,
	// before any mesh exists (the chunks aren't ready yet), and its route waits: he stands in his own
	// limit, queued until the chunks are ready.
	// When the mesh lands the re-eval
	// re-selects the same option and keeps the task as it is, so the held route has to be requested
	// again or the colonist never moves.
	TEST_F(AIDecisionFirstMeshTest, HeldGatherFoodRouteRequestedOnceMeshLands) {
		auto& registry = assets::AssetRegistry::Get();
		assets::AssetDefinition berryBush;
		berryBush.defName = "Flora_BerryBush";
		berryBush.label = "Berry Bush";
		berryBush.capabilities.harvestable = assets::HarvestableCapability{};
		berryBush.capabilities.harvestable->yieldDefName = "Berry";
		registry.registerTestDefinition(std::move(berryBush));

		const glm::vec2 start{0.0F, 0.0F};
		const glm::vec2 bush{6.0F, 2.0F};
		const auto colonist = createHuman(start);
		satisfyAllNeeds(*getNeeds(colonist)); // idle with an empty inventory: gathering food is the pick
		addKnownEntity(colonist, bush, registry.getDefNameId("Flora_BerryBush"), assets::CapabilityType::Harvestable);
		withholdChunks();

		world->update(kTick);
		ASSERT_FALSE(nav->hasMesh()) << "the first decision must run before any mesh exists";
		const Task* task = getTask(colonist);
		ASSERT_NE(task, nullptr);
		ASSERT_EQ(task->reason, "Gathering food");
		ASSERT_EQ(task->state, TaskState::Moving);
		ASSERT_FALSE(getMovementTarget(colonist)->active) << "the route is held until a mesh exists";
		EXPECT_EQ(task->navState, NavState::AwaitingMesh) << "the held route shows as waiting, not traveling";
		const std::uint64_t asked = nav->routeStats().requests;
		for (int i = 0; i < 10; ++i) {
			world->update(kTick);
			ASSERT_EQ(task->navState, NavState::AwaitingMesh) << "standing off the mesh is waited out, never a failure";
		}
		EXPECT_EQ(nav->routeStats().requests, asked) << "asked again with nothing landed";

		settleWithChunks();
		ASSERT_TRUE(nav->hasMesh()) << "navmesh never built";

		bool routed = false;
		for (int i = 0; i < kTicksAfterMesh && !routed; ++i) {
			world->update(kTick);
			routed = followingRoute(colonist);
		}
		EXPECT_TRUE(routed) << "no route " << kTicksAfterMesh << " ticks after the mesh landed";
		EXPECT_EQ(task->reason, "Gathering food") << "the same task, now routed";
		EXPECT_EQ(task->navState, NavState::Traveling);
		const auto* navPath = world->getComponent<NavPath>(colonist);
		ASSERT_NE(navPath, nullptr) << "no route was ever attached";
		ASSERT_FALSE(navPath->waypoints.empty());
		EXPECT_LT(glm::distance(world::offset(kLanding, navPath->waypoints.back()), bush), 0.5F) << "the route ends at the bush";

		for (int i = 0; i < 5; ++i) {
			world->update(kTick);
		}
		const glm::vec2 now = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		EXPECT_LT(glm::distance(now, bush), glm::distance(start, bush) - 0.5F) << "the colonist walks toward the bush";
	}

	// A thirsty colonist asks for his route and stands until it arrives, then walks it from where he
	// stood to the water.
	TEST_F(AIDecisionFirstMeshTest, ColonistStandsUntilHisRouteArrivesThenWalksIt) {
		constexpr glm::vec2 kStart{0.0F, 0.0F};
		constexpr glm::vec2 kWater{12.0F, 0.0F};
		const auto			colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, kWater, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();

		world->update(kTick);
		const Task* task = getTask(colonist);
		ASSERT_TRUE(task->chain.active());
		ASSERT_EQ(task->navState, NavState::AwaitingRoute);
		EXPECT_NE(task->routeTicket, 0U);
		EXPECT_FALSE(getMovementTarget(colonist)->active);
		const ecs::Location& atLocation = *world->getComponent<ecs::Location>(colonist);
		for (int i = 0; i < kRouteAnswerTicks && task->navState == NavState::AwaitingRoute; ++i) {
			EXPECT_LT(glm::distance(world::offset(kLanding, atLocation.point), kStart), 0.01F) << "he walked before his route came";
			world->update(kTick);
		}
		ASSERT_TRUE(followingRoute(colonist)) << "no route in " << kRouteAnswerTicks << " ticks";
		EXPECT_EQ(task->routeTicket, 0U);
		EXPECT_EQ(task->navState, NavState::Traveling);
		const NavPath* route = world->getComponent<NavPath>(colonist);
		EXPECT_LT(glm::distance(world::offset(kLanding, route->waypoints.front()), kStart), 0.01F) << "the route starts where he stood";

		for (int i = 0; i < 200 && glm::distance(world::offset(kLanding, atLocation.point), kWater) > 1.0F; ++i) {
			world->update(kTick);
		}
		EXPECT_LE(glm::distance(world::offset(kLanding, atLocation.point), kWater), 1.0F) << "never arrived";
	}

	// A need turning critical while he awaits a wander's route cancels that route and decides: he takes
	// the water, its route comes, and he arrives. The wander's ticket is never answered.
	TEST_F(AIDecisionFirstMeshTest, CriticalNeedWhileAwaitingARouteCancelsItAndIsServed) {
		constexpr glm::vec2 kWater{10.0F, 0.0F};
		const auto			colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		addKnownEntity(colonist, kWater, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();

		world->update(kTick);
		const Task* task = getTask(colonist);
		ASSERT_TRUE(wandering(colonist));
		ASSERT_EQ(task->navState, NavState::AwaitingRoute);
		const std::uint64_t wanderTicket = task->routeTicket;
		ASSERT_NE(wanderTicket, 0U);

		setNeedValue(colonist, "thirst", 5.0F);
		world->update(kTick);
		ASSERT_TRUE(task->chain.active()) << "the critical need wasn't decided";
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
		EXPECT_NE(task->routeTicket, wanderTicket);

		const ecs::Location& atLocation = *world->getComponent<ecs::Location>(colonist);
		for (int i = 0; i < 200 && glm::distance(world::offset(kLanding, atLocation.point), kWater) > 1.0F; ++i) {
			world->update(kTick);
		}
		EXPECT_LE(glm::distance(world::offset(kLanding, atLocation.point), kWater), 1.0F) << "never reached the water";
		EXPECT_FALSE(nav->takeRouteAnswer(wanderTicket).has_value()) << "the wander's ticket is still out";
	}

	// A move order replaced while its route is out cancels that route: of the two asked for, one is
	// answered, the first is gone, and he walks the second.
	TEST_F(AIDecisionFirstMeshTest, OrderReplacedWhileAwaitingLeavesNoTicketBehind) {
		constexpr glm::vec2 kFirst{10.0F, 0.0F};
		constexpr glm::vec2 kSecond{0.0F, 10.0F};
		const auto			colonist = createColonist({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		auto& ai = world->getSystem<AIDecisionSystem>();
		ai.enterControl(colonist);
		world->update(kTick);
		const NavigationSystem::RouteStats before = nav->routeStats();

		ASSERT_EQ(ai.issuePlayerMoveOrder(colonist, kLanding + kFirst), std::optional<world::WorldPoint>(kLanding + kFirst));
		const std::uint64_t first = getTask(colonist)->routeTicket;
		ASSERT_NE(first, 0U);
		ASSERT_EQ(ai.issuePlayerMoveOrder(colonist, kLanding + kSecond), std::optional<world::WorldPoint>(kLanding + kSecond));
		ASSERT_NE(getTask(colonist)->routeTicket, first);

		for (int i = 0; i < kRouteAnswerTicks && !followingRoute(colonist); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(followingRoute(colonist));
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<NavPath>(colonist)->waypoints.back()), kSecond), 0.01F);
		EXPECT_EQ(nav->routeStats().requests - before.requests, 2U);
		EXPECT_EQ(nav->routeStats().answered - before.answered, 1U) << "the replaced order was answered too";
		EXPECT_FALSE(nav->takeRouteAnswer(first).has_value()) << "the replaced order's ticket is still out";
	}

	// Awaiting a route is no reason to decide: a wander whose route never comes (each ticket cancelled
	// before nav answers it) is decided on the interval, not every frame, keeps its task, and stands.
	TEST_F(AIDecisionFirstMeshTest, AwaitingARouteDecidesOnTheIntervalNotEveryFrame) {
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		nav->finishPendingBuilds();

		world->update(kTick);
		const Task* task = getTask(colonist);
		ASSERT_TRUE(wandering(colonist));
		ASSERT_EQ(task->navState, NavState::AwaitingRoute);

		constexpr int kTicks = 50; // 5 s
		const glm::vec2 start = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		auto			lastDecision = getTrace(colonist)->evaluatedAt;
		int				decisions = 0;
		for (int i = 0; i < kTicks; ++i) {
			nav->cancelRoute(task->routeTicket);
			world->update(kTick);
			decisions += getTrace(colonist)->evaluatedAt != lastDecision ? 1 : 0;
			lastDecision = getTrace(colonist)->evaluatedAt;
		}
		constexpr float kReEvalSeconds = 0.5F; // the re-decide interval
		EXPECT_LE(decisions, static_cast<int>(kTicks * kTick / kReEvalSeconds) + 1) << "decided every frame";
		EXPECT_TRUE(wandering(colonist));
		EXPECT_EQ(task->navState, NavState::AwaitingRoute);
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), start), 0.01F) << "he walked with no route";
	}

	// A ticket nav no longer holds is never awaited: it is asked again, and he gets his route.
	TEST_F(AIDecisionFirstMeshTest, ADroppedTicketIsAskedAgainAndRouted) {
		constexpr glm::vec2 kGoal{12.0F, 0.0F};
		const auto			colonist = createColonist({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		auto& ai = world->getSystem<AIDecisionSystem>();
		ai.enterControl(colonist);
		ASSERT_TRUE(ai.issuePlayerMoveOrder(colonist, kLanding + kGoal).has_value());
		const std::uint64_t dropped = getTask(colonist)->routeTicket;
		ASSERT_NE(dropped, 0U);
		nav->cancelRoute(dropped);

		world->update(kTick);
		EXPECT_NE(getTask(colonist)->routeTicket, dropped) << "the dropped ticket is still awaited";
		for (int i = 0; i < kRouteAnswerTicks && !followingRoute(colonist); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(followingRoute(colonist)) << "no route after the ticket was dropped";
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<NavPath>(colonist)->waypoints.back()), kGoal), 0.01F);
	}

	// An answer is applied only to the target it was asked for: the target moved on while the ticket was
	// out (an action handing the task to its next leg), and the route he walks leads to the new target.
	TEST_F(AIDecisionFirstMeshTest, AnAnswerForATargetLeftBehindIsNotApplied) {
		constexpr glm::vec2 kOld{12.0F, 0.0F};
		constexpr glm::vec2 kNew{0.0F, 12.0F};
		const auto			colonist = createColonist({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		auto& ai = world->getSystem<AIDecisionSystem>();
		ai.enterControl(colonist);
		ASSERT_TRUE(ai.issuePlayerMoveOrder(colonist, kLanding + kOld).has_value());
		ASSERT_NE(getTask(colonist)->routeTicket, 0U);
		getTask(colonist)->targetPosition	 = kLanding + kNew;
		getMovementTarget(colonist)->target = kLanding + kNew;

		bool routed = false;
		for (int i = 0; i < 2 * kRouteAnswerTicks && !routed; ++i) {
			world->update(kTick);
			if (followingRoute(colonist)) {
				routed = true;
				EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<NavPath>(colonist)->waypoints.back()), kNew), 0.01F)
					<< "a route to the target left behind was applied";
			}
		}
		EXPECT_TRUE(routed) << "never routed to the new target";
	}

	TEST_F(AIDecisionFirstMeshTest, ControlledColonistWalksToMoveOrder) {
		const glm::vec2 start{0.0F, 0.0F};
		const glm::vec2 goal{8.0F, 3.0F};
		const auto		colonist = createColonist(start);
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh()) << "navmesh never built";

		auto& ai = world->getSystem<AIDecisionSystem>();
		ai.enterControl(colonist);
		ASSERT_TRUE(ai.issuePlayerMoveOrder(colonist, kLanding + goal).has_value());

		for (int i = 0; i < 20; ++i) { // 2 s at 2 m/s
			world->update(kTick);
		}
		const glm::vec2 now = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		EXPECT_LT(glm::distance(now, goal), glm::distance(start, goal) - 2.0F) << "the move order went nowhere";
	}

	TEST_F(AIDecisionFirstMeshTest, TakingControlOfWalkingColonistStopsIt) {
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh()) << "navmesh never built";
		ASSERT_TRUE(walkUntilMoving(colonist)) << "the colonist never set off on its wander";

		world->getSystem<AIDecisionSystem>().enterControl(colonist);
		const glm::vec2 heldAt = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		world->update(kTick);

		EXPECT_EQ(glm::length(world->getComponent<Velocity>(colonist)->value), 0.0F) << "still carrying a stride";
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), heldAt), 1e-4F)
			<< "the colonist coasted after the player took control";
	}

	// =============================================================================
	// Need actions started in place
	// =============================================================================

	// The whole frame pipeline a need action runs through: AI, nav, movement, physics, and actions,
	// over a built mesh with a pond. A ground-fallback need action (Sleep, Eat from inventory, a relief)
	// starts in place with the movement target switched off, so whatever velocity the colonist was
	// walking at when it decided must not carry it anywhere for the action's duration.
	class NeedActionInPlaceTest : public AIDecisionFirstMeshTest {
	  protected:
		void SetUp() override {
			AIDecisionFirstMeshTest::SetUp();
			world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			wireShippedChains();
		}

		[[nodiscard]] world::globe::GroundKeeper* land() const override { return pondLand(); }

		EntityID createActingColonist(glm::vec2 position) {
			const auto colonist = createColonist(position);
			world->addComponent<Action>(colonist, Action{});
			world->addComponent<Appearance>(colonist, Appearance{"Human"});
			satisfyAllNeeds(*getNeeds(colonist));
			nav->finishPendingBuilds();
			EXPECT_TRUE(nav->hasMesh()) << "navmesh never built";
			return colonist;
		}

		/// How far off the nearest spot is that the relief query would draw for `colonist` at the next update: 16 within 20 m.
		[[nodiscard]] float nearestReliefSpotNextUpdate(EntityID colonist) {
			foundation::Pcg32 foreseen = entityDraws(world->sessionSeed(), colonist, world->updateNumber() + 1, DrawPurpose::Decision);
			float			  nearest = 20.0F;
			for (int spot = 0; spot < 16; ++spot) {
				foreseen.nextFloat(); // its angle
				nearest = std::min(nearest, foreseen.nextFloat() * 20.0F);
			}
			return nearest;
		}

		struct Stillness {
			float maxDrift = 0.0F;
			float maxSpeed = 0.0F;
			int	  ticks = 0;
		};

		// Steps the world until the colonist's action ends, measuring how far it strays from `spot`.
		Stillness stepThroughAction(EntityID colonist, glm::vec2 spot) {
			const auto* action = world->getComponent<Action>(colonist);
			Stillness	result;
			while (action->isActive() && result.ticks < 5000) {
				world->update(stepThrough(*action, kTick));
				++result.ticks;
				result.maxDrift =
					std::max(result.maxDrift, glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), spot));
				result.maxSpeed = std::max(result.maxSpeed, glm::length(world->getComponent<Velocity>(colonist)->value));
			}
			return result;
		}
	};

	TEST_F(NeedActionInPlaceTest, SleepStartedMidStrideStaysPut) {
		const auto colonist = createActingColonist({0.0F, 0.0F});
		ASSERT_TRUE(walkUntilMoving(colonist)) << "the colonist never set off on its wander";

		getNeeds(colonist)->get("energy").value = 20.0F;
		requestDecision(*getTask(colonist));
		world->update(kTick);
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		ASSERT_TRUE(running(colonist, "human/sleep"));
		ASSERT_TRUE(action->isActive());
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		const glm::vec2 bedSpot = world::offset(kLanding, task->targetPosition);

		const Stillness still = stepThroughAction(colonist, bedSpot);
		EXPECT_FALSE(action->isActive()) << "the sleep never finished";
		EXPECT_EQ(still.maxSpeed, 0.0F) << "the sleeper kept a walking velocity";
		EXPECT_LT(still.maxDrift, 1e-4F) << "the sleeper slid away from where it lay down";
		EXPECT_NEAR(getNeeds(colonist)->get("energy").value, 70.0F, 0.01F) << "ground sleep restores 50, every time";
	}

	TEST_F(NeedActionInPlaceTest, ToiletStartedMidStrideLeavesBioPileUnderColonist) {
		const auto colonist = createActingColonist({0.0F, 0.0F});
		ASSERT_TRUE(walkUntilMoving(colonist)) << "the colonist never set off on its wander";

		getNeeds(colonist)->get("digestion").value = 20.0F;
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		// The spot he draws may be a few strides off.
		for (int i = 0; i < 300 && !action->isActive(); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(performing(colonist, "human/defecate"));
		const glm::vec2 squatSpot = world::offset(kLanding, task->targetPosition);

		const Stillness still = stepThroughAction(colonist, squatSpot);
		EXPECT_FALSE(action->isActive()) << "the toilet action never finished";
		EXPECT_EQ(still.maxSpeed, 0.0F) << "the colonist kept a walking velocity";
		EXPECT_LT(still.maxDrift, 1e-4F) << "the colonist slid away mid-action";

		std::optional<glm::vec2> bioPile;
		for (auto [entity, position, appearance] : world->view<Location, Appearance>()) {
			if (appearance.defName == "Misc_BioPile") {
				bioPile = world::offset(kLanding, position.point);
			}
		}
		ASSERT_TRUE(bioPile.has_value()) << "no BioPile spawned";
		EXPECT_LT(glm::distance(*bioPile, squatSpot), 1e-4F) << "the BioPile isn't where the colonist squatted";
		EXPECT_LT(glm::distance(*bioPile, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), 1e-4F)
			<< "the BioPile isn't under the colonist when it gets up";
	}

	// Sleep is interruptable: a critical need wakes a colonist sleeping off a non-critical one, and the
	// Sleep action goes with the task it served. The relief starts in place, so its action must
	// start on the switch's own tick and run, not wait out a stale Sleep whose completion would clear
	// the relief task undone (WOR-820).
	TEST_F(NeedActionInPlaceTest, WokenSleeperCarriesOutTheNewTask) {
		const auto colonist = createActingColonist({-8.0F, 6.0F});
		getNeeds(colonist)->get("energy").value = 20.0F;
		world->update(kTick);
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		ASSERT_TRUE(running(colonist, "human/sleep"));
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		world->update(kTick);
		// He sleeps on until the need would draw a spot he can reach from where he lies.
		for (int tick = 0; tick < 100 && nearestReliefSpotNextUpdate(colonist) > 0.35F; ++tick) {
			world->update(kTick);
		}
		ASSERT_TRUE(performing(colonist, "human/sleep"));

		getNeeds(colonist)->get("digestion").value = 5.0F;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "human/relieve_bowels")) << "the critical need did not wake the sleeper";
		EXPECT_TRUE(performing(colonist, "human/defecate")) << "the Sleep action outlived the task it served";

		const glm::vec2 squatSpot = world::offset(kLanding, task->targetPosition);
		stepThroughAction(colonist, squatSpot);
		EXPECT_FALSE(action->isActive()) << "the toilet action never finished";
		EXPECT_GT(getNeeds(colonist)->get("digestion").value, 5.0F) << "the toilet task ended undone";
		EXPECT_LT(getNeeds(colonist)->get("energy").value, 25.0F) << "the interrupted sleep paid out";
		bool bioPile = false;
		for (auto [entity, appearance] : world->view<Appearance>()) {
			bioPile = bioPile || appearance.defName == "Misc_BioPile";
		}
		EXPECT_TRUE(bioPile) << "no BioPile spawned";
	}

	// The case WOR-820 bit: the new task is away from the sleeper, so it walks there with the Sleep
	// cleared and the action that starts on arrival is the new task's own.
	TEST_F(NeedActionInPlaceTest, WokenSleeperWalksToDistantNeedAndDrinks) {
		const glm::vec2 water{2.0F, 6.0F};
		const auto		colonist = createActingColonist({-8.0F, 6.0F});
		getNeeds(colonist)->get("energy").value = 20.0F;
		addKnownEntity(colonist, water, kWaterDefId, assets::CapabilityType::Drinkable);
		world->update(kTick);
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		ASSERT_TRUE(running(colonist, "human/sleep"));
		ASSERT_TRUE(performing(colonist, "human/sleep"));

		getNeeds(colonist)->get("thirst").value = 5.0F;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "common/drink_at_water")) << "the critical need did not wake the sleeper";
		EXPECT_FALSE(action->isActive()) << "the Sleep action outlived the task it served";
		EXPECT_EQ(task->state, TaskState::Moving);

		for (int i = 0; i < 400 && !performing(colonist, "common/drink"); ++i) {
			world->update(kTick);
			EXPECT_FALSE(performing(colonist, "human/sleep")) << "the Sleep came back";
		}
		ASSERT_TRUE(performing(colonist, "common/drink")) << "never began drinking on arrival";
		for (int i = 0; i < 200 && action->isActive(); ++i) {
			world->update(kTick);
		}
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 5.0F) << "the drink task ended undone";
		EXPECT_LT(getNeeds(colonist)->get("energy").value, 25.0F) << "the interrupted sleep paid out";
	}

	// Thirsty, the water 20 m off, he gets tired enough to sleep on the way. The ground he could sleep on is always nearer,
	// so he would lie down, be up again as soon as he had slept past the level he lay down at, and turn to the water again,
	// every few steps. He goes on to the water, on either rung, unless he is about to drop or loses his way to it.
	TEST_F(NeedActionInPlaceTest, HeFinishesTheNeedHeSetOutForUnlessAnotherTurnsCritical) {
		const glm::vec2 start{-18.0F, 6.0F};
		const glm::vec2 water{2.0F, 6.0F};
		const auto		colonist = createActingColonist(start);
		const auto		metersToWater = [&] {
			 return world::distanceMeters(world->getComponent<Location>(colonist)->point, kLanding + water);
		};
		// Sets out thirsty, then a few steps on is tired.
		const auto tiredOnTheWay = [&](float thirst, float rested, float tired) {
			ecs::setPosition(*world, colonist, kLanding + start);
			getTask(colonist)->clear();
			world->getComponent<Action>(colonist)->clear();
			satisfyAllNeeds(*getNeeds(colonist));
			getNeeds(colonist)->get("hygiene").value = 100.0F;
			setNeedValue(colonist, "thirst", thirst);
			setNeedValue(colonist, "energy", rested);
			addKnownEntity(colonist, water, kWaterDefId, assets::CapabilityType::Drinkable);
			for (int tick = 0; tick < 5; ++tick) {
				world->update(kTick);
			}
			ASSERT_TRUE(running(colonist, "common/drink_at_water"));
			setNeedValue(colonist, "energy", tired);
		};
		struct Rung {
			float thirst;
			float rested;
			float tired;
		};
		for (const Rung& rung : {Rung{45.0F, 31.0F, 29.8F}, Rung{24.0F, 21.0F, 19.8F}}) {
			SCOPED_TRACE(rung.tired);
			ASSERT_NO_FATAL_FAILURE(tiredOnTheWay(rung.thirst, rung.rested, rung.tired));
			for (int tick = 0; tick < 15; ++tick) {
				world->update(kTick);
				ASSERT_TRUE(running(colonist, "common/drink_at_water")) << "tick " << tick;
			}
			// Nearer, the bonus for work under way would keep him on his way by itself.
			ASSERT_GT(metersToWater(), 10.0) << "test setup";
		}
		for (const bool wayLost : {false, true}) {
			SCOPED_TRACE(wayLost ? "way lost" : "about to drop");
			ASSERT_NO_FATAL_FAILURE(tiredOnTheWay(45.0F, 31.0F, wayLost ? 28.0F : 5.0F));
			if (wayLost) {
				getTask(colonist)->navState = NavState::CantFindWayTo;
			}
			for (int tick = 0; tick < 10 && !running(colonist, "human/sleep"); ++tick) {
				world->update(kTick);
			}
			EXPECT_TRUE(running(colonist, "human/sleep"));
		}
	}

	// A long craft at a station 2 m from him, its one Berry in the store and its craft goal open, as the crafting goal
	// system leaves a provisioned job. Its work amount is `gameHours` of crafting.
	class LongCraftTest : public NeedActionInPlaceTest {
	  protected:
		static constexpr glm::vec2 kCrafter{-8.0F, 6.0F};
		static constexpr glm::vec2 kWater{2.0F, 6.0F};

		EntityID station = kInvalidEntity;

		void queueLongCraft(float gameHours) {
			assets::RecipeDef recipe;
			recipe.defName	  = "Recipe_LongCraft";
			recipe.label	  = recipe.defName;
			recipe.inputs.push_back({"Berry", 1});
			recipe.workAmount = assets::kJobWorkTicksPerGameMinute * 60.0F * gameHours;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			GoalTaskRegistry::Get().clear();
			station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + (kCrafter + glm::vec2{2.0F, 0.0F}));
			world->addComponent<WorkQueue>(station).addJob(recipe.defName, 1);
			world->addComponent<Inventory>(station, Inventory::createForStorage());
			addItem(*world->getComponent<Inventory>(station), "Berry", 1);
			GoalTaskRegistry::Get().getGoalMutable(craftGoalAt(station))->status = GoalStatus::Available;
		}

		[[nodiscard]] const CraftingJob* job() const {
			const auto* queue = world->getComponent<WorkQueue>(station);
			return queue != nullptr ? queue->getNextJob() : nullptr;
		}
		[[nodiscard]] float workDone() const { return job() != nullptr ? job()->workDone : 0.0F; }
		[[nodiscard]] bool	crafting(EntityID colonist) { return performing(colonist, "craft"); }

		/// A crafter with water he knows of, and food in his pack, at work on the long craft.
		EntityID crafterAtWork() {
			const EntityID colonist = createActingColonist(kCrafter);
			addKnownShore(colonist, kWater);
			addItem(*world->getComponent<Inventory>(colonist), "Berry", 10);
			for (int i = 0; i < 200 && !crafting(colonist); ++i) {
				world->update(kTick);
			}
			EXPECT_TRUE(crafting(colonist)) << "he never took up the craft";
			return colonist;
		}
	};

	// Very thirsty, he puts the craft down for a drink; the job keeps the work he put in, and he comes back to it and
	// carries on from there.
	TEST_F(LongCraftTest, ACraftIsPutDownAtUrgentThirstAndResumedWithItsWork) {
		queueLongCraft(10.0F);
		const EntityID colonist = crafterAtWork();
		for (int i = 0; i < 20; ++i) {
			world->update(kTick);
		}
		const float before = workDone();
		ASSERT_GT(before, 0.0F) << "no work went onto the job";

		getNeeds(colonist)->get("thirst").value = 24.0F;
		world->update(kTick);
		EXPECT_FALSE(crafting(colonist)) << "the urgent thirst waited for the craft";
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
		EXPECT_FLOAT_EQ(workDone(), before) << "the job lost its work when he put it down";

		bool drank = false;
		for (int i = 0; i < 2000 && !(drank && crafting(colonist)); ++i) {
			world->update(kTick);
			drank = drank || performing(colonist, "common/drink");
			ASSERT_GE(workDone(), before) << "the saved work went backwards";
		}
		EXPECT_TRUE(drank) << "he never drank";
		ASSERT_TRUE(crafting(colonist)) << "he never came back to the craft";
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F);
		for (int i = 0; i < 20; ++i) {
			world->update(kTick);
		}
		EXPECT_GT(workDone(), before) << "the craft started over instead of carrying on";
	}

	// A craft of a day and a half outlasts his waking day: he sleeps a whole night through, the craft waiting, and
	// finishes it afterwards, the work kept across every meal, drink, and night.
	TEST_F(LongCraftTest, ACraftLongerThanADayIsSleptThroughAndFinished) {
		world->registerSystem<NeedsDecaySystem>().setRates(ecs::testing::shippedEntries(), ecs::testing::shippedRowConditions());
		queueLongCraft(36.0F);
		const EntityID colonist = crafterAtWork();
		getNeeds(colonist)->get("energy").value = 40.0F;

		const float total	   = assets::kJobWorkTicksPerGameMinute * 60.0F * 36.0F;
		float		lastWork   = workDone();
		bool		sleptMidJob = false;
		int			ticks	   = 0;
		for (; ticks < 20000 && world->getComponent<WorkQueue>(station)->hasPendingWork(); ++ticks) {
			world->update(10.0F * kTick); // a game minute
			if (!world->getComponent<WorkQueue>(station)->hasPendingWork()) {
				break;
			}
			ASSERT_GE(workDone(), lastWork) << "the saved work went backwards at tick " << ticks;
			lastWork	= workDone();
			sleptMidJob = sleptMidJob || (performing(colonist, "human/sleep") && lastWork > 0.0F);
		}
		EXPECT_FALSE(world->getComponent<WorkQueue>(station)->hasPendingWork()) << "the craft never finished (" << lastWork << " of " << total << ")";
		EXPECT_TRUE(sleptMidJob) << "he never slept with the craft part-done";
	}

	// Put down by a crafter who never comes back, the craft is taken up by another colonist, from the work already done:
	// his Craft action runs only the work left, and the unit is made when that work is done.
	TEST_F(LongCraftTest, AnotherColonistResumesAPutDownCraftForTheWorkLeft) {
		queueLongCraft(2.0F);
		const EntityID first = crafterAtWork();
		for (int i = 0; i < 30; ++i) {
			world->update(kTick);
		}
		getNeeds(first)->get("thirst").value = 24.0F;
		world->update(kTick);
		ASSERT_FALSE(crafting(first)) << "the urgent thirst waited for the craft";
		const float saved = workDone();
		ASSERT_GT(saved, 0.0F);
		world->destroyEntity(first);

		const EntityID second = createActingColonist(kCrafter + glm::vec2{0.0F, 1.0F});
		addItem(*world->getComponent<Inventory>(second), "Berry", 10);
		for (int i = 0; i < 200 && !crafting(second); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(crafting(second)) << "nobody took up the put-down craft";
		const float		  workAmount = assets::kJobWorkTicksPerGameMinute * 60.0F * 2.0F;
		const Action&	  action = *world->getComponent<Action>(second);
		EXPECT_NEAR(action.duration, assets::jobWorkSeconds(workAmount - saved), 1.0F) << "the resumed craft is not the work left";
		EXPECT_GE(workDone(), saved) << "the second crafter started over";

		const double startedAt = world->getSystem<TimeSystem>().simulationSeconds();
		for (int i = 0; i < 20000 && world->getComponent<WorkQueue>(station)->hasPendingWork(); ++i) {
			world->update(kTick);
		}
		ASSERT_FALSE(world->getComponent<WorkQueue>(station)->hasPendingWork()) << "the craft never finished";
		const double took = world->getSystem<TimeSystem>().simulationSeconds() - startedAt;
		EXPECT_NEAR(took, assets::jobWorkSeconds(workAmount - saved), 60.0) << "the resumed craft ran longer than the work left";
	}

	// Another work order never takes a crafter off his craft, however it scores: a skilled builder crafting beside a
	// blueprint his skill favours, which wins the decision, crafts on.
	TEST_F(LongCraftTest, ANearbyBuildDoesNotTakeACrafterOffHisCraft) {
		queueLongCraft(10.0F);
		const EntityID colonist = crafterAtWork();
		Skills		   skills;
		skills.setLevel("Construction", 20.0F);
		world->addComponent<Skills>(colonist, std::move(skills));

		const glm::vec2 siteAt = kCrafter + glm::vec2{0.0F, 2.0F};
		const EntityID	blueprint = world->createEntity();
		ecs::setPosition(*world, blueprint, kLanding + siteAt);
		world->addComponent<Structure>(blueprint, Structure{StructureKind::Foundation, /*graphId=*/0});
		StructureBlueprint site;
		site.phase = StructureBlueprint::BuildPhase::UnderConstruction;
		site.workTotal = 1000.0F;
		world->addComponent<StructureBlueprint>(blueprint, site);
		GoalTask goal;
		goal.type = GoalType::Build;
		goal.owner = GoalOwner::ConstructionGoalSystem;
		goal.destinationEntity = blueprint;
		goal.destinationPosition = kLanding + siteAt;
		goal.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		const auto buildChain = ecs::testing::shippedEntries().findChain("build");
		bool	   buildWon = false;
		for (int i = 0; i < 40; ++i) {
			world->update(kTick);
			const EvaluatedOption* selected = getTrace(colonist)->getSelected();
			buildWon = buildWon || (selected != nullptr && selected->chain == buildChain);
			ASSERT_TRUE(crafting(colonist)) << "the build took him off his craft at tick " << i;
		}
		EXPECT_TRUE(buildWon) << "the build never beat the craft, so nothing was held";
	}

	// Asleep beside a long queue, he sleeps the whole night through a need turning urgent: the urgent hunger waits for him
	// to wake (only a critical need wakes a sleeper), and the craft gets no work while he sleeps.
	TEST_F(LongCraftTest, AColonistOnALongQueueSleepsAWholeNight) {
		queueLongCraft(36.0F);
		const EntityID colonist = crafterAtWork();
		getNeeds(colonist)->get("energy").value = 19.0F;
		world->update(kTick);
		ASSERT_TRUE(performing(colonist, "human/sleep")) << "the urgent tiredness waited for the craft";
		const float slept = workDone();

		getNeeds(colonist)->get("hunger").value = 24.0F;
		const Action* action = world->getComponent<Action>(colonist);
		int			  ticks	 = 0;
		while (performing(colonist, "human/sleep") && ticks < 20000) {
			world->update(stepThrough(*action, kTick));
			++ticks;
		}
		EXPECT_NEAR(getNeeds(colonist)->get("energy").value, 19.0F + 50.0F, 0.5F) << "his night was cut short";
		EXPECT_FLOAT_EQ(workDone(), slept) << "the craft went on while he slept";
	}

	// An order of a long job, the test's own `dawdle_here`, its 30-minute interruptable Dawdle standing in for an ordered
	// craft or build, given to a Human by a pond he knows (interruptable-crafts.md, Ordered work; WOR-1407).
	class LongOrderTest : public AIDecisionFirstMeshTest {
	  protected:
		void SetUp() override {
			AIDecisionFirstMeshTest::SetUp();
			std::filesystem::create_directories(entries.root() / "creatures");
			std::filesystem::copy(ecs::testing::repoHuman(), entries.root() / "creatures" / "Human", std::filesystem::copy_options::recursive);
			orders = wireSyntheticOrders(*world, entries);
		}

		[[nodiscard]] world::globe::GroundKeeper* land() const override { return pondLand(); }

		[[nodiscard]] const assets::EntryLibrary& library() const { return orders->loaded.library; }
		[[nodiscard]] static const assets::DecisionRungs& rungs() { return assets::PriorityConfig::Get().decisionRungs(); }

		/// A Human at kStart, every need met, who knows the pond's shore at kWater.
		EntityID createHuman() {
			const EntityID colonist = createColonist(kStart);
			world->addComponent<Action>(colonist, Action{});
			world->addComponent<Appearance>(colonist, Appearance{"Human"});
			satisfyAllNeeds(*getNeeds(colonist));
			addKnownShore(colonist, kWater);
			nav->finishPendingBuilds();
			EXPECT_TRUE(nav->hasMesh()) << "navmesh never built";
			return colonist;
		}

		void orderToDawdle(EntityID colonist, glm::vec2 spot = kSpot) {
			ChainTarget target;
			target.identity = PointPlace{};
			target.position = kLanding + spot;
			target.goal = kLanding + spot;
			auto& decisions = world->getSystem<AIDecisionSystem>();
			ASSERT_EQ(decisions.issueOrder(colonist, library().findOrder("dawdle_here"), target), AIDecisionSystem::OrderRefusal::None);
		}

		/// A Human at work on the order: he has walked to its spot and dawdles there.
		EntityID humanAtHisOrder() {
			const EntityID colonist = createHuman();
			orderToDawdle(colonist);
			for (int tick = 0; tick < 400 && !dawdling(colonist); ++tick) {
				world->update(kTick);
			}
			EXPECT_TRUE(dawdling(colonist)) << "he never took up the order";
			return colonist;
		}

		[[nodiscard]] bool running(EntityID colonist, std::string_view chain) {
			return ecs::testing::isRunning(library(), *getTask(colonist), chain);
		}
		[[nodiscard]] bool performing(EntityID colonist, std::string_view action) {
			return ecs::testing::isPerforming(*world->getComponent<Action>(colonist), action);
		}
		[[nodiscard]] bool dawdling(EntityID colonist) { return performing(colonist, "dawdle"); }
		[[nodiscard]] const PlayerOrder* held(EntityID colonist) { return world->getComponent<PlayerOrder>(colonist); }

		/// The order's row of his last decision; none when he held no order then.
		[[nodiscard]] const EvaluatedOption* orderOption(EntityID colonist) {
			const auto& options = getTrace(colonist)->options;
			const auto	found = std::ranges::find_if(options, [](const EvaluatedOption& option) {
				 return std::string_view(option.reason) == "Dawdle";
			 });
			return found != options.end() ? &*found : nullptr;
		}

		static constexpr glm::vec2 kStart{-8.0F, 6.0F};
		static constexpr glm::vec2 kSpot{-11.0F, 6.0F};
		static constexpr glm::vec2 kWater{2.0F, 6.0F};

		const ecs::testing::SyntheticEntries entries{
			"long-order",
			ecs::testing::SyntheticEntryOptions{
				.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped, .shippedFolders = {"behaviors", "actions"}, .creatures = {"Human"}
			}
		};
		std::unique_ptr<SyntheticOrders> orders;
	};

	// Very thirsty at his order's work, he puts it down for a drink, as he would any long work, and goes back to it after:
	// the order is kept while he drinks, and ranks as his unfinished work once its work is under way.
	TEST_F(LongOrderTest, AnOrderedLongJobIsPutDownForAnUrgentNeedAndTakenUpAgain) {
		const EntityID colonist = humanAtHisOrder();
		world->update(kTick);
		ASSERT_NE(orderOption(colonist), nullptr);
		EXPECT_EQ(orderOption(colonist)->tier, rungs().ownUnfinishedWork) << "its work is under way";
		ASSERT_NE(held(colonist), nullptr);
		EXPECT_TRUE(held(colonist)->underWay);

		getNeeds(colonist)->get("thirst").value = 24.0F;
		world->update(kTick);
		EXPECT_FALSE(dawdling(colonist)) << "the urgent thirst waited for the ordered work";
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
		ASSERT_NE(held(colonist), nullptr) << "the order was lost when he put it down";
		EXPECT_EQ(held(colonist)->stage, OrderStage::PutDown) << "put down, the order waits to be taken up again";

		bool drank = false;
		for (int tick = 0; tick < 2000 && !(drank && dawdling(colonist)); ++tick) {
			world->update(kTick);
			drank = drank || performing(colonist, "common/drink");
			ASSERT_NE(held(colonist), nullptr) << "the order was dropped at tick " << tick;
		}
		EXPECT_TRUE(drank) << "he never drank";
		EXPECT_TRUE(dawdling(colonist)) << "he never went back to the order";
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F);
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), kSpot), 1.0F) << "back at the spot he was sent to";
	}

	// An order given while he acts is taken up in the next update, and one dropped mid-work stops him in the next.
	TEST_F(LongOrderTest, AnOrderGivenOrDroppedIsCaughtInTheNextUpdate) {
		const EntityID colonist = humanAtHisOrder();
		world->update(kTick);
		const uint64_t first = getTask(colonist)->instanceId;
		orderToDawdle(colonist, kStart);
		world->update(kTick);
		EXPECT_NE(getTask(colonist)->instanceId, first) << "he went on with the order it replaced";
		EXPECT_TRUE(running(colonist, "dawdle_at_target"));
		EXPECT_FALSE(dawdling(colonist));

		for (int tick = 0; tick < 400 && !dawdling(colonist); ++tick) {
			world->update(kTick);
		}
		ASSERT_TRUE(dawdling(colonist));
		world->update(kTick);
		world->removeComponent<PlayerOrder>(colonist);
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "dawdle_at_target")) << "he went on with an order he no longer has";
		world->destroyEntity(colonist);
	}

	// Already very thirsty when the order is given, he starts it at once, and stays at it: he took the job on very thirsty,
	// so that thirst waits for the work until it is critical.
	TEST_F(LongOrderTest, AnOrderStartsAtOnceThoughHeIsVeryThirsty) {
		const EntityID colonist = createHuman();
		getNeeds(colonist)->get("thirst").value = 24.0F;
		orderToDawdle(colonist);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "dawdle_at_target")) << "the urgent thirst went ahead of the order";
		ASSERT_NE(orderOption(colonist), nullptr);
		EXPECT_EQ(orderOption(colonist)->tier, rungs().playerOrder);
		for (int tick = 0; tick < 400 && !dawdling(colonist); ++tick) {
			world->update(kTick);
			ASSERT_TRUE(running(colonist, "dawdle_at_target")) << "he left the walk to his order at tick " << tick;
		}
		ASSERT_TRUE(dawdling(colonist)) << "he never started the ordered work";
		for (int tick = 0; tick < 200; ++tick) {
			world->update(kTick);
			ASSERT_TRUE(dawdling(colonist)) << "the thirst he started with took him off the work at tick " << tick;
		}
		EXPECT_EQ(held(colonist)->stage, OrderStage::Running);

		getNeeds(colonist)->get("thirst").value = 9.0F;
		world->update(kTick);
		EXPECT_FALSE(dawdling(colonist)) << "a critical thirst waited for the work";
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
		ASSERT_NE(held(colonist), nullptr);
		EXPECT_EQ(held(colonist)->stage, OrderStage::PutDown);
	}

	// A critical need takes him off his order on the way to it, and puts it down rather than ending it: he drinks, then
	// carries the order out.
	TEST_F(LongOrderTest, ACriticalNeedOnTheWayPutsTheOrderDownToo) {
		const EntityID colonist = createHuman();
		orderToDawdle(colonist);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "dawdle_at_target"));
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving) << "the spot is a walk away";

		getNeeds(colonist)->get("thirst").value = 9.0F;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "common/drink_at_water"));
		ASSERT_NE(held(colonist), nullptr) << "the order was lost";
		EXPECT_FALSE(held(colonist)->underWay);

		bool drank = false;
		for (int tick = 0; tick < 2000 && !(drank && dawdling(colonist)); ++tick) {
			world->update(kTick);
			drank = drank || performing(colonist, "common/drink");
		}
		EXPECT_TRUE(drank) << "he never drank";
		EXPECT_TRUE(dawdling(colonist)) << "he never carried the order out";
	}

	// Walking back to the work of his order when a hunger he knows no food for turns urgent, and no point he draws to look
	// from will do: he walks on, the order still his.
	TEST_F(LongOrderTest, AnOrderUnderWayOutlastsASearchThatDrawsNothing) {
		const EntityID colonist = humanAtHisOrder();
		world->update(kTick);
		getNeeds(colonist)->get("thirst").value = 15.0F;
		bool drank = false;
		for (int tick = 0; tick < 2000 && !(drank && running(colonist, "dawdle_at_target") && followingRoute(colonist)); ++tick) {
			world->update(kTick);
			drank = drank || performing(colonist, "common/drink");
		}
		ASSERT_TRUE(running(colonist, "dawdle_at_target"));
		ASSERT_TRUE(held(colonist)->underWay);
		const uint64_t walk = getTask(colonist)->instanceId;
		getNeeds(colonist)->get("hunger").value = 15.0F;
		passOverTheNextDraw(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point));
		world->update(kTick);
		ASSERT_EQ(getTask(colonist)->searchMisses, 1U) << "test setup: he drew, and nothing would do";
		EXPECT_TRUE(running(colonist, "dawdle_at_target")) << getTask(colonist)->reason;
		EXPECT_EQ(getTask(colonist)->instanceId, walk);
		for (int tick = 0; tick < 10; ++tick) {
			world->update(kTick);
			ASSERT_NE(held(colonist), nullptr) << "the order was dropped at update " << tick;
		}
		EXPECT_EQ(getTask(colonist)->chain.entryKind, ChainEntryKind::Need) << "and once a draw does, he goes to look";
	}

	// Where one draw in seven finds a point, he neither stands about nor swaps between his orders' work and the search at
	// each that does: he works on for a while before he tries again.
	TEST_F(LongOrderTest, HeDoesNotSwapBetweenWorkAndASearchThatSeldomFindsAPoint) {
		const EntityID colonist = humanAtHisOrder();
		getNeeds(colonist)->get("hunger").value = 0.5F;
		int	 changes = 0;
		int	 worked = 0;
		int	 searched = 0;
		bool works = true;
		for (int tick = 0; tick < 1200; ++tick) {
			getNeeds(colonist)->get("thirst").value = 90.0F;
			if (tick % 7 != 0) {
				passOverTheNextDraw(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point));
			}
			if (held(colonist) == nullptr) {
				ASSERT_NO_FATAL_FAILURE(orderToDawdle(colonist));
			}
			world->update(kTick);
			const bool dawdles = running(colonist, "dawdle_at_target");
			const bool looks = getTask(colonist)->chain.searches();
			worked += dawdles ? 1 : 0;
			searched += looks ? 1 : 0;
			if ((dawdles && !works) || (looks && works)) {
				works = dawdles;
				++changes;
			}
		}
		EXPECT_LE(changes, 2 * (1200 / 150) + 2) << "over two minutes, at most one search each 15 s";
		EXPECT_GT(worked, 600);
		EXPECT_GT(searched, 0);
	}

	// Put down for an urgent tiredness, the order waits while he sleeps: he sleeps until rested, his night not cut short
	// when his Energy passes its urgent level, and goes back to the order after.
	TEST_F(LongOrderTest, AnOrderPutDownForSleepWaitsUntilHeIsRested) {
		const EntityID colonist = humanAtHisOrder();
		world->update(kTick);
		getNeeds(colonist)->get("energy").value = 19.0F;
		world->update(kTick);
		ASSERT_TRUE(performing(colonist, "human/sleep")) << "the urgent tiredness waited for the ordered work";
		ASSERT_NE(held(colonist), nullptr);

		const Action& action = *world->getComponent<Action>(colonist);
		for (int tick = 0; tick < 20000 && performing(colonist, "human/sleep"); ++tick) {
			world->update(stepThrough(action, kTick));
		}
		EXPECT_NEAR(getNeeds(colonist)->get("energy").value, 19.0F + 50.0F, 0.5F) << "the order woke him before he was rested";
		for (int tick = 0; tick < 400 && !dawdling(colonist); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(dawdling(colonist)) << "he never went back to the order";
	}

	// Put down for a critical tiredness on the way to it, before its work began, the order waits while he sleeps: he
	// sleeps until rested, his night not cut short once his Energy is past its critical level.
	TEST_F(LongOrderTest, AnOrderPutDownForSleepOnTheWayWaitsUntilHeIsRested) {
		const EntityID colonist = createHuman();
		orderToDawdle(colonist);
		world->update(kTick);
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving) << "the spot is a walk away";
		getNeeds(colonist)->get("energy").value = 9.0F;
		world->update(kTick);
		ASSERT_TRUE(performing(colonist, "human/sleep")) << "the critical tiredness waited for the order";
		ASSERT_NE(held(colonist), nullptr);

		const Action& action = *world->getComponent<Action>(colonist);
		for (int tick = 0; tick < 20000 && performing(colonist, "human/sleep"); ++tick) {
			world->update(stepThrough(action, kTick));
		}
		EXPECT_NEAR(getNeeds(colonist)->get("energy").value, 9.0F + 50.0F, 0.5F) << "the order woke him before he was rested";
		for (int tick = 0; tick < 400 && !dawdling(colonist); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(dawdling(colonist)) << "he never carried the order out";
	}

	TEST_F(NeedActionInPlaceTest, GrubbyColonistWalksToKnownWaterAndWashes) {
		const glm::vec2 water{2.0F, 6.0F};
		const auto		colonist = createActingColonist({-8.0F, 6.0F});
		addKnownShore(colonist, water);
		getNeeds(colonist)->get("hygiene").value = 30.0F;
		world->update(kTick);
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		ASSERT_TRUE(running(colonist, "human/wash_at_water"));
		EXPECT_EQ(task->state, TaskState::Moving);

		for (int i = 0; i < 400 && !performing(colonist, "human/wash"); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(performing(colonist, "human/wash")) << "never began washing on arrival";
		for (int i = 0; i < 200 && action->isActive(); ++i) {
			world->update(kTick);
		}
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("hygiene").value, 100.0F);
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("thirst").value, 100.0F) << "washing is not drinking";
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("bladder").value, 100.0F) << "washing fills no bladder";
	}

	// Thirst and Hygiene low together at one shore point: two tasks, the drink first, then the wash.
	TEST_F(NeedActionInPlaceTest, ThirstyAndGrubbyColonistDrinksThenWashes) {
		const glm::vec2 water{2.0F, 6.0F};
		const auto		colonist = createActingColonist({-8.0F, 6.0F});
		addKnownShore(colonist, water);
		getNeeds(colonist)->get("thirst").value = 30.0F;
		getNeeds(colonist)->get("hygiene").value = 30.0F;
		world->update(kTick);
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		ASSERT_TRUE(running(colonist, "common/drink_at_water"));

		for (int i = 0; i < 400 && !performing(colonist, "common/drink"); ++i) {
			world->update(kTick);
			ASSERT_TRUE(running(colonist, "common/drink_at_water")) << "switched to washing on the way to drink";
		}
		ASSERT_TRUE(performing(colonist, "common/drink"));
		for (int i = 0; i < 400 && !performing(colonist, "human/wash"); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(performing(colonist, "human/wash")) << "never washed after drinking";
		EXPECT_TRUE(running(colonist, "human/wash_at_water"));
		for (int i = 0; i < 200 && action->isActive(); ++i) {
			world->update(kTick);
		}
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("thirst").value, 100.0F);
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("hygiene").value, 100.0F);
	}

	// Pins the need tie-break: Thirst and Hygiene equally below seek, one shore point known, decided once
	// from idle. Their options tie on tier and score, so the tie-break picks Drink: tied need options rank in the
	// order of the human's need list (ThirstWinsAShoreTieWithTheWashingChainFirstInTheLibrary holds it when the ids would
	// not, TiedNeedsGoInTheCreaturesOwnNeedListOrder for a creature listing thirst before hunger).
	TEST_F(NeedActionInPlaceTest, EquallyLowThirstAndHygieneAtOneShoreTieBreakToThirst) {
		const auto colonist = createActingColonist({-8.0F, 6.0F});
		addKnownShore(colonist, {2.0F, 6.0F});
		getNeeds(colonist)->get("thirst").value = 30.0F;
		getNeeds(colonist)->get("hygiene").value = 30.0F;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "common/drink_at_water"));

		const EvaluatedOption* thirst = nullptr;
		const EvaluatedOption* hygiene = nullptr;
		for (const EvaluatedOption& option : getTrace(colonist)->options) {
			if (option.needSlot == ecs::testing::shippedNeedSlot("thirst")) {
				thirst = &option;
			} else if (option.needSlot == ecs::testing::shippedNeedSlot("hygiene")) {
				hygiene = &option;
			}
		}
		ASSERT_NE(thirst, nullptr);
		ASSERT_NE(hygiene, nullptr);
		EXPECT_EQ(thirst->tier, hygiene->tier);
		EXPECT_EQ(thirst->score, hygiene->score) << "the options no longer tie, so the tie-break is not what picks the drink";
		EXPECT_LT(thirst->tiebreakId, hygiene->tiebreakId);
	}

	// A wash and a drink at one shore point are different tasks: Hygiene turning critical on the way to
	// drink switches the task, and the action that starts there is the wash, then the drink.
	TEST_F(NeedActionInPlaceTest, CriticalHygieneOnTheWayToDrinkWashesFirstAtTheSameShore) {
		const glm::vec2 water{2.0F, 6.0F};
		const auto		colonist = createActingColonist({-8.0F, 6.0F});
		addKnownShore(colonist, water);
		getNeeds(colonist)->get("thirst").value = 30.0F;
		world->update(kTick);
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		ASSERT_TRUE(running(colonist, "common/drink_at_water"));
		const glm::vec2 shore = world::offset(kLanding, task->targetPosition);
		world->update(kTick);
		ASSERT_EQ(task->state, TaskState::Moving);
		// Mid-walk he learns of a shore point just behind him, nearer than the one he walks to.
		for (int i = 0; i < 400 && glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), water) > 6.0F; ++i) {
			world->update(kTick);
		}
		addKnownShore(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point) - glm::vec2{1.5F, 0.0F});

		getNeeds(colonist)->get("hygiene").value = 10.0F;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "human/wash_at_water")) << "the critical wash was read as the drink already under way";
		EXPECT_LT(glm::distance(world::offset(kLanding, task->targetPosition), shore), 0.5F) << "the wash is at the same shore point";

		for (int i = 0; i < 400 && !action->isActive(); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(performing(colonist, "human/wash"));
		for (int i = 0; i < 400 && !performing(colonist, "common/drink"); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(performing(colonist, "common/drink")) << "never went back to drinking";
		for (int i = 0; i < 200 && action->isActive(); ++i) {
			world->update(kTick);
		}
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("hygiene").value, 100.0F);
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("thirst").value, 100.0F);
	}

	// The mirror case: on the way to wash, Thirst crosses seek and a shore point much nearer than the one he walks to is
	// learned. The drink's option is the shore he walks to, so it ties the wash and the wash's in-progress margin keeps
	// him on it: he washes there, then drinks there.
	TEST_F(NeedActionInPlaceTest, ThirstOnTheWayToWashDrinksAfterAtTheSameShore) {
		const glm::vec2 water{2.0F, 6.0F};
		const auto		colonist = createActingColonist({-20.0F, 6.0F});
		addKnownShore(colonist, water);
		getNeeds(colonist)->get("hygiene").value = 30.0F;
		world->update(kTick);
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		ASSERT_TRUE(running(colonist, "human/wash_at_water"));
		const glm::vec2 shore = world::offset(kLanding, task->targetPosition);
		world->update(kTick);
		ASSERT_EQ(task->state, TaskState::Moving);
		addKnownShore(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point) - glm::vec2{0.5F, 0.0F});
		getNeeds(colonist)->get("thirst").value = 40.0F;

		for (int i = 0; i < 400 && !action->isActive(); ++i) {
			world->update(kTick);
			ASSERT_TRUE(running(colonist, "human/wash_at_water")) << "left the walk to wash, tick " << i;
		}
		ASSERT_TRUE(performing(colonist, "human/wash"));
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), shore), 1.0F) << "washed away from the shore he set out for";
		for (int i = 0; i < 400 && !performing(colonist, "common/drink"); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(performing(colonist, "common/drink")) << "never drank after washing";
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), shore), 1.0F) << "drank away from the shore he washed at";
	}

	// The shore he walks to for a drink is one the washing chain refused (a start there failed): the wash's option is not
	// held to it, and finds the other shore he knows.
	TEST_F(NeedActionInPlaceTest, AWashRefusedAtTheShoreHeDrinksAtWashesAtAnother) {
		const glm::vec2 drinkShore{2.0F, 6.0F};
		const glm::vec2 otherShore{-20.0F, 6.0F};
		const auto		colonist = createActingColonist({-8.0F, 6.0F});
		addKnownShore(colonist, drinkShore);
		addKnownShore(colonist, otherShore);
		getNeeds(colonist)->get("thirst").value = 30.0F;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "common/drink_at_water"));
		ASSERT_NE(getTask(colonist)->needSourceHeadingFor(), nullptr);
		ASSERT_EQ(
			getTask(colonist)->needSourceHeadingFor()->identity, TargetIdentity{placeKey(kLanding + drinkShore, kWaterDefId)}
		) << "the nearer shore is the drink's";
		refuseShippedChain(colonist, "human/wash_at_water", placeKey(kLanding + drinkShore, kWaterDefId));

		getNeeds(colonist)->get("hygiene").value = 30.0F;
		const auto last = getTrace(colonist)->evaluatedAt;
		for (int i = 0; i < 40 && getTrace(colonist)->evaluatedAt == last; ++i) {
			world->update(kTick);
		}
		const auto& options = getTrace(colonist)->options;
		const auto	wash = std::ranges::find_if(options, [](const EvaluatedOption& option) {
			 return option.needSlot == ecs::testing::shippedNeedSlot("hygiene");
		 });
		ASSERT_NE(wash, options.end());
		EXPECT_NE(wash->status, OptionStatus::NoSource) << "the refused shore he heads to held the option to nothing";
		ASSERT_TRUE(wash->targetPosition.has_value());
		EXPECT_LT(glm::distance(world::offset(kLanding, *wash->targetPosition), otherShore), 1.0F) << "the wash goes to the other shore";
	}

	// The player's orders (queries-and-chains.md, Idle and player orders), on the shipped `relieve_here` order and its
	// chain, in a meshed world where the colonist walks: an order is held on him, offered on the player_order rung, run to
	// its end, and then dropped.
	class PlayerOrderTest : public NeedActionInPlaceTest {
	  protected:
		/// Give `colonist` the shipped `relieve_here` order on the ground at `at`.
		AIDecisionSystem::OrderRefusal relieveAt(EntityID colonist, glm::vec2 at) {
			ChainTarget target;
			target.identity = PointPlace{};
			target.position = kLanding + at;
			target.goal = kLanding + at;
			return world->getSystem<AIDecisionSystem>().issueOrder(colonist, ecs::testing::shippedEntries().findOrder("relieve_here"), target);
		}

		[[nodiscard]] const PlayerOrder* held(EntityID colonist) { return world->getComponent<PlayerOrder>(colonist); }

		/// The order's row of his last decision; none when he held no order then.
		[[nodiscard]] const EvaluatedOption* orderOption(EntityID colonist) {
			const auto& options = getTrace(colonist)->options;
			const auto	found = std::ranges::find(options, rungs().playerOrder, &EvaluatedOption::tier);
			return found != options.end() ? &*found : nullptr;
		}

		[[nodiscard]] static const assets::DecisionRungs& rungs() { return assets::PriorityConfig::Get().decisionRungs(); }

		void finishAction(EntityID colonist) {
			const Action& action = *world->getComponent<Action>(colonist);
			for (int tick = 0; tick < 5000 && action.isActive(); ++tick) {
				world->update(stepThrough(action, kTick));
			}
		}

		/// `colonist` carries two pebbles a craft station at kSpot needs for a queued job: committed work, its goal a haul
		/// whose root is the craft. Pebbles of two `hands` ride in both of his, never stowed.
		void carryForACraft(EntityID colonist, uint8_t hands = 1) {
			auto& registry = assets::AssetRegistry::Get();
			if (registry.getDefinition("Order_Pebble") == nullptr) {
				assets::AssetDefinition pebble;
				pebble.defName = "Order_Pebble";
				pebble.label = "Pebble";
				pebble.handsRequired = hands;
				pebble.category = assets::ItemCategory::RawMaterial;
				pebble.capabilities.carryable = assets::CarryableCapability{1};
				pebble.itemProperties = assets::ItemProperties{};
				pebble.itemProperties->stackSize = 50;
				pebble.itemProperties->massKg = 0.5F;
				registry.registerTestDefinition(std::move(pebble));
			}
			const uint32_t pebbleId = registry.getDefNameId("Order_Pebble");
			const auto	   station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + kSpot);
			makeStationNeed(station, "Order_Pebble", 2);

			GoalTask craft;
			craft.type = GoalType::Craft;
			craft.owner = GoalOwner::CraftingGoalSystem;
			craft.destinationEntity = station;
			craft.destinationPosition = kLanding + kSpot;
			craft.status = GoalStatus::Blocked;
			const uint64_t craftId = GoalTaskRegistry::Get().createGoal(std::move(craft));
			GoalTask haul;
			haul.type = GoalType::Haul;
			haul.owner = GoalOwner::CraftingGoalSystem;
			haul.destinationEntity = station;
			haul.destinationPosition = kLanding + kSpot;
			haul.acceptedDefNameIds = {pebbleId};
			haul.parentGoalId = craftId;
			haul.status = GoalStatus::Available;
			GoalTaskRegistry::Get().createGoal(std::move(haul));

			Inventory& inventory = *world->getComponent<Inventory>(colonist);
			ASSERT_EQ(hands == 2 ? liftArmful(inventory, registry, "Order_Pebble", 2) : addItem(inventory, "Order_Pebble", 2), 2U);
		}

		static constexpr glm::vec2 kStart{-8.0F, 6.0F};
		static constexpr glm::vec2 kSpot{-14.0F, 6.0F};
	};

	// Ordered while asleep on an ordinary need, he wakes and relieves himself where he was told: the order's rung is above
	// the ordinary need's, and every surface reads the order's label.
	TEST_F(PlayerOrderTest, AnOrderOutranksAnOrdinaryNeedAndWakesASleeper) {
		const auto colonist = createActingColonist(kStart);
		getNeeds(colonist)->get("energy").value = 20.0F;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "human/sleep"));
		ASSERT_TRUE(performing(colonist, "human/sleep"));

		const glm::vec2 here = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		ASSERT_EQ(relieveAt(colonist, here), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);

		EXPECT_TRUE(running(colonist, "relieve_at_target"));
		EXPECT_TRUE(performing(colonist, "human/urinate"));
		EXPECT_EQ(getTask(colonist)->priorityTier, rungs().playerOrder);
		const EvaluatedOption* order = orderOption(colonist);
		ASSERT_NE(order, nullptr);
		EXPECT_EQ(order->status, OptionStatus::Selected);
		const auto& options = getTrace(colonist)->options;
		const auto	sleep = std::ranges::find_if(options, [](const EvaluatedOption& option) {
			 return option.needSlot == ecs::testing::shippedNeedSlot("energy");
		 });
		ASSERT_NE(sleep, options.end());
		EXPECT_EQ(sleep->tier, rungs().ordinaryNeed);
		EXPECT_LT(order->tier, sleep->tier) << "the order's rung is above the ordinary need's";

		EXPECT_EQ(getTask(colonist)->reason, "Relieve self");
		EXPECT_EQ(describeOption(*world, *getTrace(colonist)->getSelected()), "Relieve self");
		const std::string* label = world->getSystem<AIDecisionSystem>().orderLabelOf(*getTask(colonist));
		ASSERT_NE(label, nullptr);
		EXPECT_EQ(*label, "Relieve self");
	}

	// The player's order is no row of the work table: he follows it with every row switched off, the craft he would have
	// supplied not offered to him. The decision says which rows were off.
	TEST_F(PlayerOrderTest, AnOrderRunsWithEveryRowOfTheWorkTableOff) {
		const auto colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist));
		joinColony(*world, colonist);
		const auto& rows = ecs::testing::shippedEntries().workRows;
		for (std::uint32_t row = 0; row < rows.size(); row = rows[row].branchEnd) {
			setWorkPriority(*world, rows, colonist, {row}, kWorkForbidden);
		}
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "carry_in"));
		ASSERT_TRUE(getTrace(colonist)->rowsOff.has_value());
		EXPECT_EQ(getTrace(colonist)->rowsOff->size(), rows.size());
		ASSERT_EQ(relieveAt(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "relieve_at_target"));
	}

	// Carrying pebbles a craft station's job needs, he hauls them on the committed_work rung; an order outranks the haul.
	TEST_F(PlayerOrderTest, AnOrderOutranksCommittedWork) {
		const auto colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist));
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "carry_in")) << "he carries the pebbles to the station";

		ASSERT_EQ(relieveAt(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);

		const auto& options = getTrace(colonist)->options;
		const auto	haul = std::ranges::find_if(options, [](const EvaluatedOption& option) { return onChain(option, "carry_in"); });
		ASSERT_NE(haul, options.end()) << "the haul is still on offer";
		EXPECT_EQ(haul->tier, rungs().committedWork);
		ASSERT_NE(orderOption(colonist), nullptr);
		EXPECT_EQ(orderOption(colonist)->status, OptionStatus::Selected);
		EXPECT_LT(orderOption(colonist)->tier, haul->tier);
		EXPECT_TRUE(running(colonist, "relieve_at_target"));
		EXPECT_TRUE(performing(colonist, "human/urinate"));
	}

	// An order keeps the work he set down for it, as a need does: his haul's goods stay committed, and once the order
	// ends he carries them on under the same instance.
	TEST_F(PlayerOrderTest, AnOrderKeepsTheHaulItInterruptsForAfter) {
		const auto colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist));
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "carry_in"));
		const uint64_t haulInstance = getTask(colonist)->instanceId;

		ASSERT_EQ(relieveAt(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "relieve_at_target"));
		ASSERT_EQ(getTask(colonist)->load.size(), 1U) << "the order keeps the haul as his suspended record";
		EXPECT_EQ(getTask(colonist)->load[0].instanceId, haulInstance);

		finishAction(colonist);
		for (int tick = 0; tick < 10 && !running(colonist, "carry_in"); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(running(colonist, "carry_in")) << "he goes back to his haul";
		EXPECT_EQ(getTask(colonist)->instanceId, haulInstance) << "under the same instance, adopted from the record";
	}

	// A critical need comes before a held order, as the ladder ranks critical_need (and low_mood) above player_order; the
	// order waits on him and runs once the need no longer outranks it.
	TEST_F(PlayerOrderTest, ACriticalNeedComesBeforeAHeldOrder) {
		const std::vector<std::string>& ladder = assets::PriorityConfig::Get().rungs();
		const auto						position = [&ladder](std::string_view rung) { return std::ranges::find(ladder, rung) - ladder.begin(); };
		EXPECT_LT(position("critical_need"), position("player_order"));
		EXPECT_LT(position("low_mood"), position("player_order"));

		const auto colonist = createActingColonist(kStart);
		getNeeds(colonist)->get("energy").value = 5.0F;
		ASSERT_EQ(relieveAt(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);

		EXPECT_TRUE(running(colonist, "human/sleep"));
		EXPECT_EQ(getTask(colonist)->priorityTier, rungs().criticalNeed);
		const EvaluatedOption* order = orderOption(colonist);
		ASSERT_NE(order, nullptr);
		EXPECT_EQ(order->status, OptionStatus::Available) << "offered, and passed over for the critical need";
		ASSERT_NE(held(colonist), nullptr) << "the order waits on him";
		EXPECT_EQ(held(colonist)->stage, OrderStage::Given);

		finishAction(colonist);
		for (int tick = 0; tick < 10 && !running(colonist, "relieve_at_target"); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(running(colonist, "relieve_at_target")) << "the order runs once the need is no longer critical";
	}

	// An order held behind a critical need survives a decision at which it cannot be done (a route verdict on its spot):
	// it could not have won there, and once his belief moves the verdict goes and the order runs after the need.
	TEST_F(PlayerOrderTest, AHeldOrderOutlivesAVerdictWhileAHigherRungRuns) {
		const auto colonist = createActingColonist(kStart);
		auto*	   memory = world->getComponent<Memory>(colonist);
		const SourceReachMemo::Key now{.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = memory->beliefVersion};
		// The key mirrors verdictKey(0, spot) in AIDecisionSystem.cpp.
		world->getComponent<SourceReachMemo>(colonist)->recordVerdict(placeKey(kLanding + kSpot, 0), now, aiTick());
		getNeeds(colonist)->get("energy").value = 5.0F;
		ASSERT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);

		ASSERT_TRUE(running(colonist, "human/sleep"));
		ASSERT_NE(orderOption(colonist), nullptr);
		EXPECT_EQ(orderOption(colonist)->status, OptionStatus::NoSource) << "no known way to the spot at this decision";
		ASSERT_NE(held(colonist), nullptr) << "behind the critical need the order waits";

		// He learns something while he sleeps: his belief moves, and the verdict made under the old one is forgotten.
		++memory->beliefVersion;
		finishAction(colonist);
		for (int tick = 0; tick < 10 && !running(colonist, "relieve_at_target"); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(running(colonist, "relieve_at_target")) << "the order runs once the need lets him go";
	}

	// A second order replaces the first even when it cannot be done: he stops the first, the second is dropped, and he
	// decides for himself.
	TEST_F(PlayerOrderTest, AnOrderThatCannotBeDoneStillReplacesTheRunningOne) {
		const auto colonist = createActingColonist(kStart);
		ASSERT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "relieve_at_target"));
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving);

		ASSERT_EQ(relieveAt(colonist, {5000.0F, 5000.0F}), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);

		EXPECT_EQ(held(colonist), nullptr) << "the second order is dropped";
		EXPECT_FALSE(running(colonist, "relieve_at_target")) << "the first order is not carried on";
		for (int tick = 0; tick < 20; ++tick) {
			world->update(kTick);
			ASSERT_FALSE(running(colonist, "relieve_at_target")) << "tick " << tick;
		}
	}

	// The order's chain runs to its end at the spot he was sent to, though no need of his seeks there (an order is no need
	// chain, so its walk is not re-checked on arrival); then the order is dropped and he decides for himself.
	TEST_F(PlayerOrderTest, AnOrderRunsToItsEndThenHeDecidesForHimself) {
		const auto colonist = createActingColonist(kStart);
		getNeeds(colonist)->get("bladder").value = 80.0F;
		ASSERT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "relieve_at_target"));
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving) << "the spot is a walk away";

		const Action& action = *world->getComponent<Action>(colonist);
		for (int tick = 0; tick < 400 && !action.isActive(); ++tick) {
			world->update(kTick);
			ASSERT_TRUE(running(colonist, "relieve_at_target")) << "the order was dropped on the way, tick " << tick;
		}
		EXPECT_TRUE(performing(colonist, "human/urinate"));
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), kSpot), 1.0F);
		finishAction(colonist);
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("bladder").value, 100.0F);

		for (int tick = 0; tick < 10 && held(colonist) != nullptr; ++tick) {
			world->update(kTick);
		}
		EXPECT_EQ(held(colonist), nullptr) << "the order ended with its chain";
		EXPECT_FALSE(running(colonist, "relieve_at_target"));
		EXPECT_EQ(orderOption(colonist), nullptr) << "his decision offers no order";
		EXPECT_TRUE(getTask(colonist)->isActive()) << "he decides for himself";
	}

	// A short order runs to its end though he is very thirsty: the order goes ahead of an urgent need, and its relief is no
	// work that can be put down, so he drinks after it.
	TEST_F(PlayerOrderTest, AShortOrderRunsToItsEndThroughAnUrgentNeed) {
		const auto colonist = createActingColonist(kStart);
		addKnownShore(colonist, {2.0F, 6.0F});
		getNeeds(colonist)->get("thirst").value = 24.0F;
		ASSERT_EQ(relieveAt(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		ASSERT_TRUE(performing(colonist, "human/urinate")) << "the urgent thirst went ahead of the order";

		const Action& action = *world->getComponent<Action>(colonist);
		while (action.isActive()) {
			world->update(stepThrough(action, kTick));
			if (action.isActive()) {
				ASSERT_TRUE(performing(colonist, "human/urinate")) << "the urgent thirst cut the relief short";
			}
		}
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("bladder").value, 100.0F);
		for (int tick = 0; tick < 10 && !running(colonist, "common/drink_at_water"); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(running(colonist, "common/drink_at_water")) << "he drinks after the order";
		EXPECT_EQ(held(colonist), nullptr) << "the order ended with its chain";
	}

	// The shipped relieve_here on the ground where he stands: no walk, and the relief starts in the update he decides.
	TEST_F(PlayerOrderTest, RelieveHereRelievesWhereHeStands) {
		const auto colonist = createActingColonist(kStart);
		getNeeds(colonist)->get("bladder").value = 60.0F;
		const glm::vec2 here = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		ASSERT_EQ(relieveAt(colonist, here), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);

		EXPECT_TRUE(running(colonist, "relieve_at_target"));
		EXPECT_EQ(getTask(colonist)->state, TaskState::Arrived);
		EXPECT_TRUE(performing(colonist, "human/urinate"));
		finishAction(colonist);
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), here), 0.1F);
		EXPECT_FLOAT_EQ(getNeeds(colonist)->get("bladder").value, 100.0F);
	}

	// The shipped relieve_here aimed at the spot where a latrine stands, with somebody using it: the order reads the spot as
	// ground, so he relieves himself there beside the one using it, who carries on. Neither leaves a pile.
	TEST_F(PlayerOrderTest, RelieveHereAtALatrineInUseLeavesItsUserAloneAndNoPile) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition latrineDefinition;
		latrineDefinition.defName = "Test_Latrine";
		latrineDefinition.capabilities.toilet = assets::ToiletCapability{};
		registry.registerTestDefinition(std::move(latrineDefinition));
		const uint32_t latrine = registry.getDefNameId("Test_Latrine");
		const auto	   user = createActingColonist(kSpot);
		const auto	   ordered = createActingColonist(kSpot + glm::vec2(0.0F, 1.5F));
		addKnownEntity(user, kSpot, latrine, assets::CapabilityType::Toilet);
		addKnownEntity(ordered, kSpot, latrine, assets::CapabilityType::Toilet);
		getNeeds(user)->get("digestion").value = 20.0F;
		getNeeds(ordered)->get("bladder").value = 60.0F;
		ASSERT_EQ(relieveAt(ordered, kSpot), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		ASSERT_TRUE(performing(user, "human/defecate"));
		ASSERT_EQ(getTask(user)->chain.stepTarget.defNameId, latrine);
		ASSERT_TRUE(running(ordered, "relieve_at_target"));
		const uint64_t		  use = getTask(user)->instanceId;
		const glm::vec2		  userAt = world::offset(kLanding, world->getComponent<ecs::Location>(user)->point);
		const NeedsComponent& userNeeds = *getNeeds(user);
		const NeedsComponent& orderedNeeds = *getNeeds(ordered);

		bool together = false;
		for (int tick = 0; tick < 400 && (userNeeds.get("digestion").value < 100.0F || orderedNeeds.get("bladder").value < 100.0F); ++tick) {
			if (userNeeds.get("digestion").value < 100.0F) {
				ASSERT_TRUE(performing(user, "human/defecate")) << "disturbed at tick " << tick;
				ASSERT_EQ(getTask(user)->instanceId, use);
				ASSERT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(user)->point), userAt), 1e-4F);
			}
			if (performing(ordered, "human/urinate")) {
				together = together || performing(user, "human/defecate");
				ASSERT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(ordered)->point), kSpot), 1.0F);
			}
			world->update(kTick);
		}
		EXPECT_TRUE(together) << "test setup: the latrine was no longer in use when he got there";
		EXPECT_FLOAT_EQ(userNeeds.get("digestion").value, 100.0F);
		EXPECT_FLOAT_EQ(orderedNeeds.get("bladder").value, 100.0F);
		for (auto [entity, appearance] : world->view<Appearance>()) {
			EXPECT_NE(appearance.defName, "Misc_BioPile");
		}
	}

	// No queue of player commands: a second order replaces the first, mid-walk.
	TEST_F(PlayerOrderTest, ASecondOrderReplacesTheFirst) {
		const auto colonist = createActingColonist(kStart);
		ASSERT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "relieve_at_target"));
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving);

		const glm::vec2 here = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		ASSERT_EQ(relieveAt(colonist, here), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);

		ASSERT_NE(held(colonist), nullptr);
		EXPECT_LT(glm::distance(world::offset(kLanding, held(colonist)->target.position), here), 0.01F) << "the second order is the one held";
		EXPECT_TRUE(running(colonist, "relieve_at_target"));
		EXPECT_LT(glm::distance(world::offset(kLanding, getTask(colonist)->chain.target.position), here), 0.01F) << "he runs the second order";
		EXPECT_TRUE(performing(colonist, "human/urinate"));
	}

	// An order on ground he has no way to is dropped at the decision that finds so, and not offered again.
	TEST_F(PlayerOrderTest, AnOrderThatCannotBeDoneIsDropped) {
		const auto colonist = createActingColonist(kStart);
		ASSERT_EQ(relieveAt(colonist, {5000.0F, 5000.0F}), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);

		EXPECT_FALSE(running(colonist, "relieve_at_target"));
		EXPECT_EQ(held(colonist), nullptr) << "dropped, not held to be offered again";
		const EvaluatedOption* order = orderOption(colonist);
		ASSERT_NE(order, nullptr) << "the decision that dropped it shows why";
		EXPECT_EQ(order->status, OptionStatus::NoSource);
		for (int tick = 0; tick < 10; ++tick) {
			world->update(kTick);
		}
		EXPECT_EQ(orderOption(colonist), nullptr);
	}

	// Direct control wins over an order: taking it drops the order he holds, and a colonist under it takes none.
	TEST_F(PlayerOrderTest, DirectControlWinsOverAnOrder) {
		const auto colonist = createActingColonist(kStart);
		ASSERT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "relieve_at_target"));

		auto& decisions = world->getSystem<AIDecisionSystem>();
		decisions.enterControl(colonist);
		EXPECT_EQ(held(colonist), nullptr);
		EXPECT_FALSE(running(colonist, "relieve_at_target"));
		EXPECT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::UnderDirectControl);
		EXPECT_EQ(held(colonist), nullptr);

		decisions.releaseControl(colonist);
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "relieve_at_target")) << "released, he decides afresh with no order";
	}

	// Only a colony member is the player's to order; one who leaves drops the order he holds.
	TEST_F(PlayerOrderTest, OnlyAColonyMemberIsOrdered) {
		const auto stranger = createActingColonist(kStart);
		leaveColony(*world, stranger);
		EXPECT_EQ(relieveAt(stranger, kStart), AIDecisionSystem::OrderRefusal::NotAMember);
		EXPECT_EQ(held(stranger), nullptr);

		const auto colonist = createActingColonist(kStart);
		getNeeds(colonist)->get("energy").value = 5.0F;
		ASSERT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::None);
		world->update(kTick);
		ASSERT_NE(held(colonist), nullptr) << "waiting behind the critical need";
		leaveColony(*world, colonist);
		requestDecision(*getTask(colonist));
		world->update(kTick);
		EXPECT_EQ(held(colonist), nullptr);
	}

	// Urgently short of food or water with none he knows, he goes out to look for some, on the need's own rung (human/idling).
	class SearchForASourceTest : public PlayerOrderTest {
	  protected:
		void TearDown() override {
			PlayerOrderTest::TearDown();
			assets::MoodConfig::Get().clear();
		}

		/// He walks the searching idle row, for the needs it was offered for.
		[[nodiscard]] bool searching(EntityID colonist) {
			const ChainProgress& chain = getTask(colonist)->chain;
			return running(colonist, "common/wander") && chain.entryKind == ChainEntryKind::Need && chain.idleRow != nullptr && chain.needs != 0;
		}

		void needAt(EntityID colonist, std::string_view need, float value) { getNeeds(colonist)->get(need).value = value; }

		[[nodiscard]] NeedMask bitOf(std::string_view need) { return ecs::testing::shippedNeeds().bitOf(need); }

		void ticks(int count) {
			for (int tick = 0; tick < count; ++tick) {
				world->update(kTick);
			}
		}

		/// The next update, any point a search of his draws in it one that will not do.
		void tickDrawingNothing(EntityID colonist) {
			passOverTheNextDraw(colonist, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point));
			world->update(kTick);
		}

		/// Until one walk of his search is over and the next not yet drawn.
		void toTheEndOfAWalk(EntityID colonist) {
			for (int tick = 0; tick < 600 && getTask(colonist)->isActive(); ++tick) {
				world->update(kTick);
				ASSERT_TRUE(searching(colonist) || !getTask(colonist)->isActive()) << getTask(colonist)->reason;
			}
			ASSERT_FALSE(getTask(colonist)->isActive());
		}
	};

	// A carry-in under way gives way to the search, which lets go of its hold on the goods for as long as it lasts, between
	// one walk and the next too. Water he comes to know of is drunk from, his record holding again, and then he takes the
	// same carry-in up.
	TEST_F(SearchForASourceTest, WorkGivesWayToTheSearchAndIsTakenUpAfterHeDrinks) {
		const EntityID colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist));
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "carry_in"));
		const uint64_t	  carryIn = getTask(colonist)->instanceId;
		const uint64_t	  craft = getTask(colonist)->chain.goal.rootGoalId;
		const uint32_t	  pebble = assets::AssetRegistry::Get().getDefNameId("Order_Pebble");
		const ClaimIndex& claims = world->getSystem<AIDecisionSystem>().claimIndex();
		ASSERT_EQ(claims.inFlight(craft, pebble, {}), 2U);

		needAt(colonist, "thirst", 20.0F);
		world->update(kTick);
		ASSERT_TRUE(searching(colonist));
		EXPECT_EQ(getTask(colonist)->priorityTier, rungs().urgentNeed);
		EXPECT_EQ(getTask(colonist)->chain.needs, bitOf("thirst"));
		const std::string* card = world->getSystem<AIDecisionSystem>().idleCardOf(*getTask(colonist));
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Seeking food/water");
		for (int tick = 0; tick < 300; ++tick) {
			world->update(kTick);
			ASSERT_TRUE(searching(colonist) || !getTask(colonist)->isActive()) << "at update " << tick << ": " << getTask(colonist)->reason;
			ASSERT_EQ(getTask(colonist)->load.size(), 1U);
			ASSERT_EQ(claims.inFlight(craft, pebble, {}), 0U) << "anyone else may bring them, at update " << tick;
		}
		EXPECT_EQ(ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Order_Pebble"), 2U) << "still on him";

		addKnownShore(colonist, {2.0F, 6.0F});
		for (int tick = 0; tick < 20 && !running(colonist, "common/drink_at_water"); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(running(colonist, "common/drink_at_water")) << "within a second, as he looks about on his search";
		EXPECT_EQ(getTrace(colonist)->needsWithNoSource, 0U);
		world->update(kTick);
		EXPECT_EQ(claims.inFlight(craft, pebble, {}), 2U);
		for (int tick = 0; tick < 2000 && !running(colonist, "carry_in"); ++tick) {
			world->update(kTick);
		}
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F) << "he drank first";
		EXPECT_EQ(getTask(colonist)->instanceId, carryIn);
	}

	// Water he knows and food he doesn't: at the same urgency he drinks, and only a hunger more pressing than the thirst
	// sends him off to look first.
	TEST_F(SearchForASourceTest, ASourceHeKnowsOfComesBeforeASearchOnTheSameRung) {
		const EntityID colonist = createActingColonist(kStart);
		addKnownShore(colonist, {2.0F, 6.0F});
		for (const float level : {20.0F, 0.5F}) {
			SCOPED_TRACE(level);
			needAt(colonist, "thirst", level);
			needAt(colonist, "hunger", level);
			getTask(colonist)->clear();
			world->update(kTick);
			EXPECT_TRUE(running(colonist, "common/drink_at_water"));
			EXPECT_EQ(getTrace(colonist)->needsWithNoSource, bitOf("hunger"));
		}
		needAt(colonist, "thirst", 20.0F);
		getTask(colonist)->clear();
		world->update(kTick);
		EXPECT_TRUE(searching(colonist));
		EXPECT_EQ(getTask(colonist)->priorityTier, rungs().criticalNeed);
		EXPECT_EQ(getTask(colonist)->chain.needs, bitOf("hunger"));
	}

	// The search keeps its need's place on the ladder against a player's order: an urgent one waits for the order, a
	// critical one goes first. With two needs to search for, the more pressing one gives the rung. The needs he knows no
	// source for are named while he is about something else too.
	TEST_F(SearchForASourceTest, AnOrderComesBeforeAnUrgentSearchAndAfterACriticalOne) {
		const EntityID colonist = createActingColonist(kStart);
		needAt(colonist, "hunger", 20.0F);
		needAt(colonist, "thirst", 20.0F);
		world->update(kTick);
		ASSERT_TRUE(searching(colonist));
		ASSERT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::None);
		ticks(5);
		ASSERT_TRUE(running(colonist, "relieve_at_target"));
		EXPECT_EQ(getTrace(colonist)->needsWithNoSource, bitOf("hunger") | bitOf("thirst"));

		needAt(colonist, "thirst", 0.5F);
		world->update(kTick);
		EXPECT_TRUE(searching(colonist));
		EXPECT_EQ(getTask(colonist)->priorityTier, rungs().criticalNeed);
		EXPECT_NE(held(colonist), nullptr) << "the order waits";
	}

	// So it is against a low mood.
	TEST_F(SearchForASourceTest, ALowMoodComesBeforeAnUrgentSearchAndAfterACriticalOne) {
		const EntityID colonist = createActingColonist(kStart);
		ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(ecs::testing::repoHuman(), "mood.xml"));
		world->addComponent<Mood>(colonist, Mood{.value = 20.0F, .band = 2});
		needAt(colonist, "thirst", 20.0F);
		world->update(kTick);
		ASSERT_TRUE(searching(colonist));
		ASSERT_EQ(
			world->getSystem<AIDecisionSystem>().startEpisode(colonist, "human/oversleep", std::nullopt), AIDecisionSystem::EpisodeRefusal::None
		);
		ticks(20);
		EXPECT_TRUE(running(colonist, "human/oversleep")) << getTask(colonist)->reason;
		EXPECT_EQ(getTask(colonist)->priorityTier, rungs().lowMood);

		needAt(colonist, "thirst", 0.5F);
		ticks(10);
		EXPECT_TRUE(searching(colonist)) << getTask(colonist)->reason;
	}

	// Asleep, he sleeps on through an urgent thirst with no water he knows, as through one with water, and a critical one
	// wakes him to look.
	TEST_F(SearchForASourceTest, OnlyACriticalSearchWakesASleeper) {
		const EntityID colonist = createActingColonist(kStart);
		needAt(colonist, "energy", 15.0F);
		ticks(5);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		needAt(colonist, "energy", 25.0F);
		needAt(colonist, "thirst", 20.0F);
		for (int tick = 0; tick < 60; ++tick) {
			world->update(kTick);
			ASSERT_TRUE(performing(colonist, "human/sleep")) << "at update " << tick;
		}
		needAt(colonist, "thirst", 0.5F);
		world->update(kTick);
		EXPECT_TRUE(searching(colonist));
	}

	// Dying of thirst with no water he knows, and worn out: he sleeps until he is no longer urgently tired, looks for water
	// until he is worn out again, and so on, each for hours at a stretch.
	TEST_F(SearchForASourceTest, WornOutAndDyingOfThirstHeSleepsAndSearchesByTurns) {
		world->registerSystem<NeedsDecaySystem>().setRates(ecs::testing::shippedEntries(), ecs::testing::shippedRowConditions());
		const EntityID colonist = createActingColonist(kStart);
		needAt(colonist, "thirst", 2.0F);
		needAt(colonist, "energy", 5.0F);
		std::vector<std::string> turns;
		int						 since = 0;
		for (int tick = 0; tick < 1600; ++tick) {
			for (const char* other : {"hunger", "bladder", "digestion", "hygiene"}) {
				needAt(colonist, other, 90.0F);
			}
			const float energy = getNeeds(colonist)->get("energy").value;
			world->update(10.0F * kTick); // a game minute
			const std::string turn = searching(colonist) ? "searches" : running(colonist, "human/sleep") ? "sleeps" : "";
			if (turn.empty() || (!turns.empty() && turns.back() == turn)) {
				continue;
			}
			EXPECT_TRUE(turns.empty() || tick - since >= 60) << "a turn of " << tick - since << " game minutes, to update " << tick;
			since = tick;
			if (turn == "searches") {
				EXPECT_GE(energy, 20.0F) << "he was up before he had slept enough, at update " << tick;
			} else {
				EXPECT_LT(energy, 10.1F) << "he lay down before he was worn out, at update " << tick;
			}
			turns.push_back(turn);
		}
		EXPECT_GE(turns.size(), 6U) << "the run is too short to see him take turns";
		EXPECT_LE(turns.size(), 16U) << "over 27 game hours";
	}

	// With work on offer all along, he starts looking once, as the thirst turns urgent, and keeps at it down to nothing.
	TEST_F(SearchForASourceTest, HeKeepsAtTheSearchAsTheNeedFalls) {
		world->registerSystem<NeedsDecaySystem>().setRates(ecs::testing::shippedEntries(), ecs::testing::shippedRowConditions());
		const EntityID colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist));
		needAt(colonist, "thirst", 24.9F);
		world->update(kTick);
		ASSERT_TRUE(searching(colonist));
		int idle = 0;
		for (int tick = 0; tick < 6000; ++tick) {
			for (const char* other : {"hunger", "energy", "bladder", "digestion"}) {
				needAt(colonist, other, 90.0F);
			}
			world->update(10.0F * kTick); // a game minute
			if (!getTask(colonist)->isActive()) {
				ASSERT_LT(++idle, 7) << "he stands about at update " << tick;
				continue;
			}
			idle = 0;
			ASSERT_TRUE(searching(colonist)) << "at update " << tick << ", thirst " << getNeeds(colonist)->get("thirst").value << ": "
											 << getTask(colonist)->reason;
		}
		EXPECT_LT(getNeeds(colonist)->get("thirst").value, 5.0F) << "the run never came to the critical rung";
	}

	// No point he draws will do, and he waits where he is to draw others, rather than take the work up until then.
	TEST_F(SearchForASourceTest, ASearchThatDrawsNothingLeavesHimWaitingNotWorking) {
		const EntityID colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist));
		needAt(colonist, "thirst", 20.0F);
		passOverTheNextDraw(colonist, kStart);
		world->update(kTick);
		ASSERT_FALSE(getTask(colonist)->isActive()) << getTask(colonist)->reason;
		EXPECT_EQ(getTask(colonist)->reason, "Looking for food or water");
		EXPECT_EQ(getTrace(colonist)->needsWithNoSource, bitOf("thirst"));
		for (int tick = 0; tick < 20 && !getTask(colonist)->isActive(); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(searching(colonist)) << getTask(colonist)->reason;
	}

	// Walking to his order's spot when the thirst turns critical, and no point he draws will do: he walks on until one does,
	// and then the order waits for him.
	TEST_F(SearchForASourceTest, AnOrderHeWalksOnOutlastsASearchThatDrawsNothing) {
		const EntityID colonist = createActingColonist(kStart);
		ASSERT_EQ(relieveAt(colonist, kSpot), AIDecisionSystem::OrderRefusal::None);
		ticks(2);
		ASSERT_TRUE(running(colonist, "relieve_at_target"));
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving);
		const uint64_t walk = getTask(colonist)->instanceId;
		needAt(colonist, "thirst", 0.5F);
		tickDrawingNothing(colonist);
		ASSERT_EQ(getTask(colonist)->searchMisses, 1U) << "test setup: he drew, and nothing would do";
		EXPECT_TRUE(running(colonist, "relieve_at_target")) << getTask(colonist)->reason;
		EXPECT_EQ(getTask(colonist)->instanceId, walk);
		EXPECT_TRUE(followingRoute(colonist));
		for (int tick = 0; tick < 10 && !searching(colonist); ++tick) {
			world->update(kTick);
			ASSERT_NE(held(colonist), nullptr) << "the order was dropped at update " << tick;
		}
		EXPECT_TRUE(searching(colonist));
		EXPECT_NE(held(colonist), nullptr);
		for (int tick = 0; tick < 5 && !followingRoute(colonist); ++tick) {
			world->update(kTick);
		}
		EXPECT_EQ(getTask(colonist)->searchMisses, 0U) << "a way found starts the count over";
	}

	// An order he could not carry out now waits behind his search, and still does when a draw of the search comes to nothing.
	TEST_F(SearchForASourceTest, AWaitingOrderOutlastsASearchThatDrawsNothing) {
		const EntityID colonist = createActingColonist(kStart);
		needAt(colonist, "thirst", 0.5F);
		world->update(kTick);
		ASSERT_TRUE(searching(colonist));
		ASSERT_EQ(relieveAt(colonist, {5000.0F, 5000.0F}), AIDecisionSystem::OrderRefusal::None);
		ASSERT_NO_FATAL_FAILURE(toTheEndOfAWalk(colonist));
		ASSERT_NE(held(colonist), nullptr);
		tickDrawingNothing(colonist);
		ASSERT_EQ(getTask(colonist)->searchMisses, 1U) << "test setup: he drew, and nothing would do";
		EXPECT_NE(held(colonist), nullptr);
	}

	// An armful only his two hands hold is not dropped for a search that has nowhere to go: he carries it on.
	TEST_F(SearchForASourceTest, ATwoHandLoadIsCarriedOnWhileTheSearchDrawsNothing) {
		const EntityID colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist, 2));
		ticks(2);
		ASSERT_TRUE(running(colonist, "carry_in"));
		const uint64_t delivery = getTask(colonist)->instanceId;
		needAt(colonist, "thirst", 0.5F);
		tickDrawingNothing(colonist);
		ASSERT_EQ(getTask(colonist)->searchMisses, 1U) << "test setup: he drew, and nothing would do";
		EXPECT_TRUE(running(colonist, "carry_in")) << getTask(colonist)->reason;
		EXPECT_EQ(getTask(colonist)->instanceId, delivery);
		EXPECT_TRUE(world->getComponent<Inventory>(colonist)->isHolding("Order_Pebble"));
	}

	// The work he put down for the search is still his when a draw between two of its walks comes to nothing.
	TEST_F(SearchForASourceTest, TheWorkPutDownForASearchOutlastsADrawOfNothingBetweenTwoWalks) {
		const EntityID colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist));
		world->update(kTick);
		const uint64_t delivery = getTask(colonist)->instanceId;
		needAt(colonist, "thirst", 20.0F);
		world->update(kTick);
		ASSERT_NO_FATAL_FAILURE(toTheEndOfAWalk(colonist));
		ASSERT_EQ(getTask(colonist)->load.size(), 1U);
		tickDrawingNothing(colonist);
		ASSERT_EQ(getTask(colonist)->searchMisses, 1U) << "test setup: he drew, and nothing would do";
		ASSERT_EQ(getTask(colonist)->load.size(), 1U);
		EXPECT_EQ(getTask(colonist)->load[0].instanceId, delivery);
	}

	// On ground where no point ever does, he turns to his work after a few draws, for as long as he is thirsty.
	TEST_F(SearchForASourceTest, HeWorksWhereThereIsNowhereToSearch) {
		const EntityID colonist = createActingColonist(kStart);
		ASSERT_NO_FATAL_FAILURE(carryForACraft(colonist));
		needAt(colonist, "thirst", 0.5F);
		for (int tick = 0; tick < 400 && ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Order_Pebble") != 0; ++tick) {
			tickDrawingNothing(colonist);
			ASSERT_FALSE(searching(colonist)) << "test setup: a draw did, at update " << tick;
		}
		EXPECT_EQ(ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Order_Pebble"), 0U) << getTask(colonist)->reason;
		EXPECT_EQ(getTrace(colonist)->needsWithNoSource, bitOf("thirst"));
	}

	// Water he knows and was refused a moment ago is not water to go looking for.
	TEST_F(SearchForASourceTest, ASourceThatRefusedHimIsStillOneHeKnows) {
		const EntityID	colonist = createActingColonist(kStart);
		const glm::vec2 shore{2.0F, 6.0F};
		addKnownShore(colonist, shore);
		refuseShippedChain(colonist, "common/drink_at_water", placeKey(kLanding + shore, kWaterDefId));
		needAt(colonist, "thirst", 0.5F);
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "common/drink_at_water"));
		EXPECT_FALSE(searching(colonist));
		EXPECT_EQ(getTrace(colonist)->needsWithNoSource, 0U);
	}

	// Hungry too on the way, he looks for both.
	TEST_F(SearchForASourceTest, ASearchTakesOnANeedThatTurnsUrgentOnTheWay) {
		const EntityID colonist = createActingColonist(kStart);
		needAt(colonist, "thirst", 20.0F);
		ticks(3);
		ASSERT_TRUE(searching(colonist));
		ASSERT_EQ(getTask(colonist)->chain.needs, bitOf("thirst"));
		const uint64_t walk = getTask(colonist)->instanceId;
		needAt(colonist, "hunger", 20.0F);
		requestDecision(*getTask(colonist));
		ticks(2);
		EXPECT_EQ(getTask(colonist)->instanceId, walk);
		EXPECT_EQ(getTask(colonist)->chain.needs, bitOf("thirst") | bitOf("hunger"));
	}

	// Relief settled where the walk ends (queries-and-chains.md, Relief decided on arrival), on the shipped chains. A
	// latrine he remembers 6 m west is taken before any spot on the ground, so each trip is the same walk, and no decision
	// of the interval falls on the way, so only the re-check where the walk ends sees what changed.
	class ReliefOnArrivalTest : public NeedActionInPlaceTest {
	  protected:
		void SetUp() override {
			NeedActionInPlaceTest::SetUp();
			world->getSystem<ActionSystem>().addActionObserver([this](const ActionEvent& event) {
				if (event.moment == ActionMoment::Started && event.action.valid()) {
					started.push_back(ecs::testing::shippedEntries().actions[event.action.index].id);
				}
			});
		}

		EntityID createRelieving() {
			const auto colonist = createActingColonist(kStart);
			rememberLatrine(colonist);
			return colonist;
		}

		/// A latrine he remembers at kLatrine, 6 m from where he stands.
		void rememberLatrine(EntityID colonist) {
			auto& registry = assets::AssetRegistry::Get();
			if (registry.getDefinition("Test_Latrine") == nullptr) {
				assets::AssetDefinition latrine;
				latrine.defName = "Test_Latrine";
				latrine.capabilities.toilet = assets::ToiletCapability{};
				registry.registerTestDefinition(std::move(latrine));
			}
			const uint32_t latrine = registry.getDefNameId("Test_Latrine");
			world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + kLatrine, latrine, registry.getCapabilityMask(latrine));
		}

		/// The latrine at kLatrine is gone, and he has seen that it is.
		void forgetLatrine(EntityID colonist) {
			world->getComponent<Memory>(colonist)->forgetWorldEntity(
				kLanding + kLatrine, assets::AssetRegistry::Get().getDefNameId("Test_Latrine")
			);
		}

		/// He sets out on `chain`, toward the latrine (or the bed put in its place) at kLatrine.
		void setsOut(EntityID colonist, std::string_view chain) {
			world->update(kTick);
			ASSERT_TRUE(running(colonist, chain));
			ASSERT_EQ(getTask(colonist)->state, TaskState::Moving) << "the latrine is a walk away";
			ASSERT_LT(glm::distance(world::offset(kLanding, getTask(colonist)->chain.stepTarget.position), kLatrine), 0.5F);
		}

		/// The trip walked to where it ends, with no decision of the interval on the way.
		void walkToTheEnd(EntityID colonist) {
			const Action& action = *world->getComponent<Action>(colonist);
			for (int tick = 0; tick < 400 && getTask(colonist)->state == TaskState::Moving && !action.isActive(); ++tick) {
				getTask(colonist)->restartDecisionTimer();
				world->update(kTick);
			}
		}

		void finishAction(EntityID colonist) {
			const Action& action = *world->getComponent<Action>(colonist);
			for (int tick = 0; tick < 5000 && action.isActive(); ++tick) {
				world->update(stepThrough(action, kTick));
			}
		}

		/// Steps his action until `gameSeconds` of it have run, short of its end.
		void sleepFor(EntityID colonist, float gameSeconds) {
			const Action& action = *world->getComponent<Action>(colonist);
			for (int step = 0; step < 200 && action.isActive() && action.elapsed < gameSeconds; ++step) {
				world->update(std::min(stepThrough(action, kTick), ((gameSeconds - action.elapsed) / kClockRate) + kTick));
			}
		}

		[[nodiscard]] float need(EntityID colonist, std::string_view type) { return getNeeds(colonist)->get(type).value; }

		/// A bed he remembers at `at` (kLatrine, 6 m from where he stands), of a sleepable definition at quality 70.
		void rememberBed(EntityID colonist, glm::vec2 at = kLatrine) {
			auto& registry = assets::AssetRegistry::Get();
			if (registry.getDefinition("Test_Bed") == nullptr) {
				assets::AssetDefinition bed;
				bed.defName = "Test_Bed";
				bed.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
				registry.registerTestDefinition(std::move(bed));
			}
			const uint32_t bed = registry.getDefNameId("Test_Bed");
			world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + at, bed, registry.getCapabilityMask(bed));
		}

		/// Whether his task holds a use claim on the bed at `at`.
		[[nodiscard]] bool holdsBed(EntityID colonist, glm::vec2 at = kLatrine) { return holds(colonist, "Test_Bed", at); }
		[[nodiscard]] bool holdsLatrine(EntityID colonist) { return holds(colonist, "Test_Latrine", kLatrine); }

		/// Whether his task holds a use claim on the `defName` at `at`.
		[[nodiscard]] bool holds(EntityID colonist, const std::string& defName, glm::vec2 at) {
			const PlaceKey key = placeKey(kLanding + at, assets::AssetRegistry::Get().getDefNameId(defName));
			return std::ranges::any_of(getTask(colonist)->claims, [key](const Claim& claim) {
				return claim.kind() == ClaimKind::Use && claim.target() == ClaimTarget::worldKey(key);
			});
		}

		[[nodiscard]] int piles() {
			int count = 0;
			for (auto [entity, appearance] : world->view<Appearance>()) {
				count += appearance.defName == "Misc_BioPile" ? 1 : 0;
			}
			return count;
		}

		std::vector<std::string> started;

		static constexpr glm::vec2 kStart{-8.0F, 6.0F};
		static constexpr glm::vec2 kLatrine{-14.0F, 6.0F};
		/// The shipped sleep, 8 game hours.
		static constexpr float kNight = 28800.0F;
	};

	// Set out for the bladder, the bowels cross seek on the way: both, in one stop where the walk ends, with no second walk.
	TEST_F(ReliefOnArrivalTest, SetOutForTheBladderWithTheBowelsCrossingSeekOnTheWayRelievesBothInOneStop) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("bladder").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_bladder"));
		const glm::vec2 walkedTo = world::offset(kLanding, getTask(colonist)->chain.stepTarget.position);
		getNeeds(colonist)->get("digestion").value = 25.0F;

		walkToTheEnd(colonist);
		EXPECT_TRUE(running(colonist, "human/relieve_both"));
		EXPECT_TRUE(performing(colonist, "human/relieve_both")) << "both, in the update the walk ended";
		EXPECT_LE(glm::distance(world::offset(kLanding, getTask(colonist)->chain.stepTarget.position), walkedTo), ActionSystem::kSameSpotMeters) << "no second walk";
		finishAction(colonist);
		EXPECT_FLOAT_EQ(need(colonist, "bladder"), 100.0F);
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 100.0F);
		EXPECT_EQ(started, std::vector<std::string>{"human/relieve_both"});
		EXPECT_EQ(piles(), 0) << "a latrine leaves no pile";
	}

	// Set out for both, both still below seek where the walk ends: both.
	TEST_F(ReliefOnArrivalTest, SetOutForBothWithBothStillSeekingRelievesBoth) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("bladder").value = 20.0F;
		getNeeds(colonist)->get("digestion").value = 25.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_both"));

		walkToTheEnd(colonist);
		EXPECT_TRUE(performing(colonist, "human/relieve_both"));
		finishAction(colonist);
		EXPECT_FLOAT_EQ(need(colonist, "bladder"), 100.0F);
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 100.0F);
		EXPECT_EQ(started, std::vector<std::string>{"human/relieve_both"});
		EXPECT_EQ(piles(), 0) << "a latrine leaves no pile";
	}

	// Set out for both, the bowels restored on the way: the bladder alone, where the walk ends, and no pile.
	TEST_F(ReliefOnArrivalTest, SetOutForBothWithOneRestoredOnTheWayRelievesOnlyTheOneStillNeeded) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("bladder").value = 20.0F;
		getNeeds(colonist)->get("digestion").value = 25.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_both"));
		const glm::vec2 walkedTo = world::offset(kLanding, getTask(colonist)->chain.stepTarget.position);
		getNeeds(colonist)->get("digestion").value = 90.0F;

		walkToTheEnd(colonist);
		EXPECT_TRUE(running(colonist, "human/relieve_bladder"));
		EXPECT_TRUE(performing(colonist, "human/urinate"));
		EXPECT_LE(glm::distance(world::offset(kLanding, getTask(colonist)->chain.stepTarget.position), walkedTo), ActionSystem::kSameSpotMeters) << "no second walk";
		finishAction(colonist);
		EXPECT_FLOAT_EQ(need(colonist, "bladder"), 100.0F);
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 90.0F) << "the need met on the way is not acted on";
		EXPECT_EQ(started, std::vector<std::string>{"human/urinate"});
		EXPECT_EQ(piles(), 0);
	}

	// Set out for the bladder, restored on the way: nothing where the walk ends, and he decides again at once. On main he
	// relieved the need he came for whatever its level; the one deliberate difference.
	TEST_F(ReliefOnArrivalTest, SetOutForTheBladderRestoredOnTheWayDoesNothingWhereTheWalkEnds) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("bladder").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_bladder"));
		getNeeds(colonist)->get("bladder").value = 90.0F;

		walkToTheEnd(colonist);
		EXPECT_FALSE(running(colonist, "human/relieve_bladder")) << "the trip ended where the walk did";
		EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
		EXPECT_FALSE(getTask(colonist)->decideAtInterval) << "he decides again at once";
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), kLatrine), 1.0F) << "it ended where the walk did";
		world->update(kTick);
		EXPECT_TRUE(started.empty());
		EXPECT_FLOAT_EQ(need(colonist, "bladder"), 90.0F);
		EXPECT_EQ(piles(), 0);
	}

	// A bed 6 m off is taken before the ground he stands on: he walks there holding it, his energy falling on the way, and
	// lies down asleep. His energy no longer drains, and the bed's quality, 70, pays 70 of the 100 evenly through the
	// night; the bed is his no longer once he wakes.
	TEST_F(ReliefOnArrivalTest, ATiredColonistWalksToHisBedAndSleepsThereAtItsQuality) {
		world->registerSystem<NeedsDecaySystem>().setRates(ecs::testing::shippedEntries(), ecs::testing::shippedRowConditions());
		const auto colonist = createActingColonist(kStart);
		rememberBed(colonist);
		getNeeds(colonist)->get("energy").value = 20.5F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/sleep"));
		EXPECT_EQ(getTask(colonist)->reason, "Energy at 20% (6m away)");
		EXPECT_TRUE(getTask(colonist)->boundForSleep) << "bound for sleep from the choice, the walk included";
		EXPECT_TRUE(holdsBed(colonist)) << "the bed is his from when he sets out";
		const float setOutAt = need(colonist, "energy");

		walkToTheEnd(colonist);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		EXPECT_TRUE(getTask(colonist)->boundForSleep);
		EXPECT_TRUE(holdsBed(colonist)) << "and while he sleeps";
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), kLatrine), 1.0F) << "asleep at the bed";
		const float atBedtime = need(colonist, "energy");
		EXPECT_LT(atBedtime, setOutAt - 0.1F) << "energy falls on the walk to bed";

		const Action& sleep = *world->getComponent<Action>(colonist);
		const float	  sleptAtBedtime = sleep.elapsed;
		float		  last = atBedtime;
		for (int step = 0; step < 200 && sleep.isActive(); ++step) {
			world->update(stepThrough(sleep, kTick));
			const float energy = need(colonist, "energy");
			EXPECT_GE(energy, last) << "energy never falls while he sleeps";
			last = energy;
			if (sleep.isActive()) {
				EXPECT_NEAR(energy, atBedtime + (70.0F * (sleep.elapsed - sleptAtBedtime) / kNight), 0.01F)
					<< "paid evenly, " << sleep.elapsed << " s into the night";
			}
		}
		EXPECT_FALSE(getTask(colonist)->boundForSleep) << "awake once the sleep ends";
		EXPECT_FALSE(holdsBed(colonist)) << "released when he wakes";
		EXPECT_NEAR(need(colonist, "energy"), atBedtime + (70.0F * (kNight - sleptAtBedtime) / kNight), 0.01F)
			<< "100 at the bed's 70 of 100, the share paid before bedtime aside";
		EXPECT_EQ(started, std::vector<std::string>{"human/sleep"});
	}

	// Two tired colonists and one bed: the first to choose holds it, and the second, passing it over, sleeps where he
	// stands.
	TEST_F(ReliefOnArrivalTest, TwoTiredColonistsAndOneBedOneTakesItTheOtherSleepsOnTheGround) {
		const glm::vec2 secondAt = kStart + glm::vec2(0.0F, 1.0F);
		const auto		first = createActingColonist(kStart);
		const auto		second = createActingColonist(secondAt);
		rememberBed(first);
		rememberBed(second);
		getNeeds(first)->get("energy").value = 20.0F;
		getNeeds(second)->get("energy").value = 20.0F;
		world->update(kTick);
		ASSERT_TRUE(running(first, "human/sleep"));
		ASSERT_TRUE(running(second, "human/sleep"));
		const bool firstHasIt = glm::distance(world::offset(kLanding, getTask(first)->chain.stepTarget.position), kLatrine) < 0.5F;
		const EntityID inBed = firstHasIt ? first : second;
		const EntityID onGround = firstHasIt ? second : first;
		EXPECT_LT(glm::distance(world::offset(kLanding, getTask(inBed)->chain.stepTarget.position), kLatrine), 0.5F) << "one has the bed";
		EXPECT_TRUE(holdsBed(inBed));
		EXPECT_LT(
			glm::distance(world::offset(kLanding, getTask(onGround)->chain.stepTarget.position), world::offset(kLanding, world->getComponent<ecs::Location>(onGround)->point)), 0.5F
		) << "the other the ground where he stands";
		EXPECT_FALSE(holdsBed(onGround));
	}

	// Two tired colonists and two beds: one each.
	TEST_F(ReliefOnArrivalTest, TwoTiredColonistsAndTwoBedsTakeOneEach) {
		const glm::vec2 otherBed = kLatrine + glm::vec2(0.0F, 3.0F);
		const auto		first = createActingColonist(kStart);
		const auto		second = createActingColonist(kStart + glm::vec2(0.0F, 1.0F));
		for (const EntityID colonist : {first, second}) {
			rememberBed(colonist);
			rememberBed(colonist, otherBed);
			getNeeds(colonist)->get("energy").value = 20.0F;
		}
		world->update(kTick);
		ASSERT_TRUE(running(first, "human/sleep"));
		ASSERT_TRUE(running(second, "human/sleep"));
		EXPECT_TRUE(holdsBed(first) != holdsBed(second)) << "the bed is one colonist's";
		EXPECT_TRUE(holdsBed(first, otherBed) != holdsBed(second, otherBed)) << "and the other bed the other's";
	}

	// Whose bed each colonist sleeps in, night after night, on the shipped sleep (ownership.md). The beds stand in the world
	// and are flat, as the Sleeping Spot is.
	class BedOwnerTest : public ReliefOnArrivalTest {
	  protected:
		void SetUp() override {
			ReliefOnArrivalTest::SetUp();
			world->registerSystem<PlacedItemSystem>();
			followDestroyedHoldersAndOwners(*world);
			assets::AssetDefinition bed;
			bed.defName = "Test_PlacedBed";
			bed.assetType = assets::AssetType::Parts;
			assets::PartsAsset parts;
			parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-1.0F, -0.5F}, {1.0F, -0.5F}, {1.0F, 0.5F}, {-1.0F, 0.5F}}}}});
			bed.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
			bed.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(bed));
		}

		EntityID placeBed(glm::vec2 at) {
			const EntityID bed = world->createEntity();
			ecs::setPosition(*world, bed, kLanding + at);
			world->addComponent<Rotation>(bed, Rotation{0.0F});
			world->addComponent<Appearance>(bed, Appearance{"Test_PlacedBed"});
			return bed;
		}

		/// A colonist at `at` who has seen every bed of `beds`.
		EntityID sleeper(const char* name, glm::vec2 at, std::initializer_list<EntityID> beds) {
			const EntityID colonist = createActingColonist(at);
			world->addComponent<Colonist>(colonist, Colonist{.name = name});
			auto&		   registry = assets::AssetRegistry::Get();
			const uint32_t bedId = registry.getDefNameId("Test_PlacedBed");
			for (const EntityID bed : beds) {
				world->getComponent<Memory>(colonist)->rememberWorldEntity(
					world->getComponent<Location>(bed)->point, bedId, registry.getCapabilityMask(bedId)
				);
			}
			return colonist;
		}

		void tire(EntityID colonist) { getNeeds(colonist)->get("energy").value = 20.0F; }

		/// What he is bound for or asleep on: a bed, or kInvalidEntity for the ground.
		[[nodiscard]] EntityID bedOf(EntityID colonist) {
			const auto* placed = world->getSystem<PlacedItemSystem>().items().installedAt(getTask(colonist)->chain.stepTarget.position);
			return placed != nullptr ? placed->entity : kInvalidEntity;
		}

		void untilAsleep(std::initializer_list<EntityID> colonists) {
			for (int tick = 0; tick < 1200; ++tick) {
				if (std::ranges::all_of(colonists, [&](EntityID colonist) { return performing(colonist, "human/sleep"); })) {
					return;
				}
				world->update(kTick);
			}
			ADD_FAILURE() << "somebody never lay down";
		}

		/// Everyone tired at once and asleep to the end of the night; where each of them slept.
		std::vector<EntityID> night(std::initializer_list<EntityID> colonists) {
			std::ranges::for_each(colonists, [this](EntityID colonist) { tire(colonist); });
			untilAsleep(colonists);
			std::vector<EntityID> slept;
			for (const EntityID colonist : colonists) {
				slept.push_back(bedOf(colonist));
			}
			for (const EntityID colonist : colonists) {
				finishAction(colonist);
				EXPECT_FALSE(performing(colonist, "human/sleep")) << "still asleep";
			}
			return slept;
		}

		/// How far from the bed he is; 0 on it.
		[[nodiscard]] float metersFrom(EntityID colonist, EntityID bed) {
			return metersFromItem(*world->getSystem<PlacedItemSystem>().items().find(bed), world->getComponent<Location>(colonist)->point);
		}

		static constexpr glm::vec2 kNear{-10.0F, 6.0F};
		static constexpr glm::vec2 kFar{-14.0F, -14.0F};
		/// A sleeper on the ground this far from a bed has no part of him on it.
		static constexpr float kBeside = 0.94F;
	};

	// He sees nothing in his sleep, so it is not his eyes that tell him.
	TEST_F(BedOwnerTest, ASleepEndsWhenTheBedGoesFromUnderHim) {
		const std::vector<std::function<void(EntityID)>> ways{
			[this](EntityID bed) { world->destroyEntity(bed); }, [this](EntityID bed) { package(*world, bed, Packaged{}); }
		};
		for (const auto& takeAway : ways) {
			const EntityID bed = placeBed(kFar);
			const EntityID bo = sleeper("Bo", kFar + glm::vec2{3.0F, 0.0F}, {bed});
			tire(bo);
			untilAsleep({bo});
			ASSERT_EQ(bedOf(bo), bed);
			getNeeds(bo)->get("energy").value = 55.0F;
			world->update(kTick);
			ASSERT_TRUE(performing(bo, "human/sleep")) << "while the bed stands";

			takeAway(bed);
			for (int tick = 0; tick < 5; ++tick) {
				world->update(kTick);
			}
			EXPECT_FALSE(running(bo, "human/sleep"));
			EXPECT_TRUE(getTask(bo)->claims.empty());
			EXPECT_GE(need(bo, "energy"), 54.9F) << "he keeps what the sleep paid";
			EXPECT_EQ(
				world->getComponent<Memory>(bo)->getWorldEntity(
					placeKey(kLanding + kFar, assets::AssetRegistry::Get().getDefNameId("Test_PlacedBed"))
				),
				nullptr
			);
			world->destroyEntity(bo);
			if (world->isAlive(bed)) {
				world->destroyEntity(bed);
			}
			world->update(kTick);
		}
	}

	TEST_F(BedOwnerTest, ASharedBedIsHisFromWhenHeFallsAsleepInIt) {
		const EntityID bed = placeBed(kFar);
		const EntityID bo = sleeper("Bo", kStart, {bed});
		tire(bo);
		world->update(kTick);
		ASSERT_TRUE(running(bo, "human/sleep"));
		ASSERT_EQ(bedOf(bo), bed);
		EXPECT_EQ(ownerOf(*world, bed), kInvalidEntity) << "not while he walks to it";
		untilAsleep({bo});
		EXPECT_EQ(ownerOf(*world, bed), bo);
		finishAction(bo);
		EXPECT_EQ(ownerOf(*world, bed), bo) << "and in the morning";
	}

	TEST_F(BedOwnerTest, OfTwoSleepersAndOneBedOneOwnsItAndTheOtherNeverUsesIt) {
		const EntityID			bed = placeBed(kNear);
		const EntityID			ana = sleeper("Ana", kStart, {bed});
		const EntityID			bo = sleeper("Bo", kStart + glm::vec2(0.0F, 1.0F), {bed});
		std::vector<EntityID>	slept = night({ana, bo});
		const EntityID			owner = ownerOf(*world, bed);
		ASSERT_TRUE(owner == ana || owner == bo);
		const EntityID other = owner == ana ? bo : ana;
		EXPECT_EQ(slept[owner == ana ? 0 : 1], bed);
		EXPECT_EQ(slept[owner == ana ? 1 : 0], kInvalidEntity);

		EXPECT_EQ(night({other}), std::vector<EntityID>{kInvalidEntity}) << "empty all night, and somebody else's";
		EXPECT_EQ(ownerOf(*world, bed), owner);
	}

	TEST_F(BedOwnerTest, AColonistGoesBackToHisOwnBedPastANearerSharedOne) {
		const EntityID nearBed = placeBed(kNear);
		const EntityID farBed = placeBed(kFar);
		const EntityID bo = sleeper("Bo", kStart, {nearBed});
		setOwner(*world, farBed, bo);
		for (int count = 0; count < 2; ++count) {
			ecs::setPosition(*world, bo, kLanding + kStart);
			EXPECT_EQ(night({bo}), std::vector<EntityID>{farBed}) << "night " << count << ", in a bed he was given and never saw";
			EXPECT_EQ(ownerOf(*world, nearBed), kInvalidEntity);
		}
	}

	TEST_F(BedOwnerTest, ACommunalBedIsNobodysAfterManyNights) {
		const EntityID bed = placeBed(kNear);
		setCommunal(*world, bed);
		const EntityID ana = sleeper("Ana", kStart, {bed});
		const EntityID bo = sleeper("Bo", kStart + glm::vec2(0.0F, 1.0F), {bed});
		for (int count = 0; count < 4; ++count) {
			EXPECT_EQ(night({count < 3 ? ana : bo}), std::vector<EntityID>{bed}) << "night " << count;
			EXPECT_EQ(ownerOf(*world, bed), kInvalidEntity);
			EXPECT_TRUE(isCommunal(*world, bed));
		}
	}

	// His bed stands in the middle of the pond: he sleeps in a shared one near him, which stays shared, and on the ground
	// when there is none, and the bed in the pond is his still.
	TEST_F(BedOwnerTest, WithHisBedOutOfReachHeSleepsInAnotherAndKeepsHisOwn) {
		const glm::vec2 pond = kPond;
		const EntityID	own = placeBed(pond);
		const EntityID	nearBed = placeBed(kNear);
		const EntityID	bo = sleeper("Bo", kStart, {nearBed});
		setOwner(*world, own, bo);
		EXPECT_EQ(night({bo}), std::vector<EntityID>{nearBed});
		EXPECT_EQ(ownerOf(*world, nearBed), kInvalidEntity);
		EXPECT_EQ(ownerOf(*world, own), bo);

		setOwner(*world, nearBed, sleeper("Ana", kStart + glm::vec2(0.0F, 1.0F), {nearBed}));
		EXPECT_EQ(night({bo}), std::vector<EntityID>{kInvalidEntity}) << "the ground, not Ana's";
		EXPECT_EQ(ownerOf(*world, own), bo);
	}

	// Given to Ana while Bo walks to it, he goes elsewhere; given to her while he sleeps in it, he sleeps out the night, and
	// she sleeps elsewhere until it is over.
	TEST_F(BedOwnerTest, ABedGivenAwayIsLeftToItsNewOwner) {
		const EntityID bed = placeBed(kFar);
		const EntityID ana = sleeper("Ana", kStart + glm::vec2(0.0F, 1.0F), {bed});
		const EntityID bo = sleeper("Bo", kStart, {bed});
		tire(bo);
		world->update(kTick);
		ASSERT_EQ(bedOf(bo), bed);
		setOwner(*world, bed, ana);
		untilAsleep({bo});
		EXPECT_EQ(bedOf(bo), kInvalidEntity);
		finishAction(bo);

		setOwner(*world, bed, bo);
		tire(bo);
		untilAsleep({bo});
		ASSERT_EQ(bedOf(bo), bed);
		setOwner(*world, bed, ana);
		tire(ana);
		untilAsleep({ana});
		EXPECT_EQ(bedOf(ana), kInvalidEntity) << "he is still in it";
		EXPECT_TRUE(performing(bo, "human/sleep"));
		finishAction(bo);
		finishAction(ana);
		EXPECT_EQ(night({ana, bo}), (std::vector<EntityID>{bed, kInvalidEntity}));
	}

	// Given another bed he doesn't get up for it, nor turn back and forth between the two on the way.
	TEST_F(BedOwnerTest, GivenABedOnTheWayToOneOrInItHeChangesAtMostOnce) {
		const EntityID nearBed = placeBed(kNear);
		const EntityID farBed = placeBed(kFar);
		const EntityID bo = sleeper("Bo", kStart, {nearBed});
		tire(bo);
		untilAsleep({bo});
		ASSERT_EQ(ownerOf(*world, nearBed), bo);
		setOwner(*world, farBed, bo);
		for (int tick = 0; tick < 100; ++tick) {
			world->update(kTick);
			ASSERT_TRUE(performing(bo, "human/sleep")) << "tick " << tick;
			ASSERT_EQ(bedOf(bo), nearBed) << "tick " << tick;
		}
		finishAction(bo);
		EXPECT_EQ(ownerOf(*world, nearBed), kInvalidEntity);
		EXPECT_EQ(night({bo}), std::vector<EntityID>{farBed});

		ecs::setPosition(*world, bo, kLanding + kStart);
		setOwner(*world, farBed, kInvalidEntity);
		setOwner(*world, nearBed, bo);
		tire(bo);
		world->update(kTick);
		ASSERT_EQ(bedOf(bo), nearBed);
		setOwner(*world, farBed, bo);
		int		 changes = 0;
		EntityID boundFor = nearBed;
		for (int tick = 0; tick < 1200 && !performing(bo, "human/sleep"); ++tick) {
			world->update(kTick);
			changes += bedOf(bo) != boundFor ? 1 : 0;
			boundFor = bedOf(bo);
		}
		EXPECT_TRUE(performing(bo, "human/sleep"));
		EXPECT_LE(changes, 1);
		EXPECT_EQ(ownerOf(*world, nearBed), kInvalidEntity);
		EXPECT_EQ(ownerOf(*world, farBed), bo);
	}

	// He wakes on the only bed there is, Ana's by now, and is tired again before he has moved: it isn't ground to lie on. He
	// lies down beside it and sleeps the night, and she has it to herself.
	TEST_F(BedOwnerTest, OnTheOnlyBedGivenAwayUnderHimHeNextSleepsBesideIt) {
		const EntityID bed = placeBed(kNear);
		const EntityID bo = sleeper("Bo", kStart, {bed});
		const EntityID ana = sleeper("Ana", kStart + glm::vec2(0.0F, 3.0F), {bed});
		tire(bo);
		untilAsleep({bo});
		ASSERT_EQ(bedOf(bo), bed);
		setOwner(*world, bed, ana);
		finishAction(bo);
		ASSERT_FLOAT_EQ(metersFrom(bo, bed), 0.0F);

		started.clear();
		tire(bo);
		tire(ana);
		untilAsleep({bo, ana});
		EXPECT_EQ(bedOf(bo), kInvalidEntity);
		EXPECT_GE(metersFrom(bo, bed), kBeside);
		EXPECT_LE(metersFrom(bo, bed), 2.0F) << "beside it, not off somewhere";
		EXPECT_EQ(bedOf(ana), bed);
		finishAction(bo);
		EXPECT_NEAR(need(bo, "energy"), 70.0F, 1.0F) << "a night on the ground";
		EXPECT_EQ(std::ranges::count(started, "human/sleep"), 2) << "each lay down once";
	}

	// A bed anybody may use is somebody's while they sleep in it: two more who stand on it lie beside it, and apart.
	TEST_F(BedOwnerTest, OnABedSomebodyIsAsleepInTheOthersLieBesideItAndApart) {
		const EntityID bed = placeBed(kNear);
		setCommunal(*world, bed);
		const EntityID ana = sleeper("Ana", kNear, {bed});
		const EntityID bo = sleeper("Bo", kStart, {bed});
		const EntityID cy = sleeper("Cy", kStart, {bed});
		tire(ana);
		untilAsleep({ana});
		ecs::setPosition(*world, bo, kLanding + kNear + glm::vec2(0.0F, 0.3F));
		ecs::setPosition(*world, cy, kLanding + kNear + glm::vec2(0.1F, 0.3F));
		tire(bo);
		tire(cy);
		requestDecision(*getTask(bo)); // before they stroll off it
		requestDecision(*getTask(cy));
		untilAsleep({bo, cy});
		EXPECT_TRUE(performing(ana, "human/sleep"));
		EXPECT_GE(metersFrom(bo, bed), kBeside);
		EXPECT_GE(metersFrom(cy, bed), kBeside);
		EXPECT_GE(
			world::distanceMeters(world->getComponent<Location>(bo)->point, world->getComponent<Location>(cy)->point), kBeside
		);
	}

	// The ground across the wall is nearer than the ground at the bed's end, and he stays in the room.
	TEST_F(BedOwnerTest, BesideABedInARoomIsInTheRoom) {
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		const std::array<geometry::Vec2i64, 4> corners{{{-13000, 4300}, {-7000, 4300}, {-7000, 7200}, {-13000, 7200}}};
		buildWalls(corners, true);
		const EntityID bed = placeBed(kNear);
		setOwner(*world, bed, sleeper("Ana", kFar, {bed}));
		const EntityID bo = sleeper("Bo", kNear + glm::vec2(0.0F, 0.2F), {bed});
		tire(bo);
		untilAsleep({bo});
		EXPECT_GE(metersFrom(bo, bed), kBeside);
		const glm::vec2 lies = world::offset(kLanding, world->getComponent<Location>(bo)->point);
		EXPECT_GT(lies.x, -13.0F);
		EXPECT_LT(lies.x, -7.0F);
		EXPECT_GT(lies.y, 4.3F);
		EXPECT_LT(lies.y, 7.2F);
	}

	// What is planned where he stands is the player's order: he lies down with no part of him on it, and not far off.
	TEST_F(BedOwnerTest, OnWhatIsPlannedHeSleepsBesideIt) {
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		world->getSystem<AIDecisionSystem>().setConstructionWorld(&construction);
		const glm::vec2 wallAt{-10.0F, 6.0F};
		const glm::vec2 floorAt{-10.0F, -6.0F};
		ASSERT_TRUE(construction
						.commitSegment(
							construction::test::landingFrame(), {-13000, 6000}, {-7000, 6000}, "Wood", "Standard", construction::kInvalidFoundation,
							construction.version()
						)
						.ok());
		ASSERT_TRUE(
			construction.commitFoundation(construction::test::landingFrame(), {{-12000, -7500}, {-8000, -7500}, {-8000, -4500}, {-12000, -4500}}, "Wood").ok()
		);
		// One stands beside the wall with only his head or his feet to lie on it.
		const EntityID onTheWall = sleeper("Ana", wallAt, {});
		const EntityID besideTheWall = sleeper("Bo", wallAt + glm::vec2{2.0F, 0.5F}, {});
		const EntityID onTheFloor = sleeper("Cy", floorAt, {});
		// A wall is to go up on a floor that is built.
		const construction::CommitResult built =
			construction.commitFoundation(construction::test::landingFrame(), {{6000, 4000}, {14000, 4000}, {14000, 12000}, {6000, 12000}}, "Wood");
		ASSERT_TRUE(built.ok());
		ASSERT_TRUE(construction.setState(built.id, construction::FoundationState::Built));
		ASSERT_TRUE(
			construction
				.commitSegment(construction::test::landingFrame(), {7000, 8000}, {13000, 8000}, "Wood", "Standard", built.id, construction.version())
				.ok()
		);
		const EntityID indoors = sleeper("Di", {10.0F, 8.0F}, {});
		for (const EntityID colonist : {onTheWall, besideTheWall, onTheFloor, indoors}) {
			tire(colonist);
		}
		untilAsleep({onTheWall, besideTheWall, onTheFloor, indoors});
		const auto lies = [&](EntityID colonist) { return world::offset(kLanding, world->getComponent<Location>(colonist)->point); };
		for (const EntityID colonist : {onTheWall, besideTheWall}) {
			EXPECT_GE(std::abs(lies(colonist).y - wallAt.y), kBeside);
			EXPECT_LE(std::abs(lies(colonist).y - wallAt.y), 2.5F);
		}
		EXPECT_GE(std::abs(lies(indoors).y - 8.0F), kBeside);
		EXPECT_LE(std::abs(lies(indoors).y - 8.0F), 2.5F);
		const glm::vec2 off = glm::max(glm::abs(lies(onTheFloor) - floorAt) - glm::vec2{2.0F, 1.5F}, glm::vec2{0.0F});
		EXPECT_GE(glm::length(off), kBeside);
		EXPECT_LE(glm::length(off), 2.5F);
	}

	// A bed the player has had carried there and nobody has set up yet.
	TEST_F(BedOwnerTest, OnAnItemWaitingToBeSetUpHeSleepsBesideIt) {
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, kLanding + kFar);
		world->addComponent<Rotation>(crate, Rotation{0.0F});
		world->addComponent<Appearance>(crate, Appearance{"Test_PlacedBed"});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + kNear});
		const EntityID bo = sleeper("Bo", kNear, {});
		tire(bo);
		untilAsleep({bo});
		EXPECT_GE(metersFrom(bo, crate), kBeside);
		EXPECT_LE(metersFrom(bo, crate), 2.5F);
	}

	// Furniture beside him he lies clear of, and not far off; in a room with no such ground he lies where he stands, and doesn't
	// go out by the door for it.
	TEST_F(BedOwnerTest, BesideFurnitureHeLiesClearOfIt) {
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		world->getSystem<AIDecisionSystem>().setConstructionWorld(&construction);
		assets::AssetDefinition bench = *assets::AssetRegistry::Get().getDefinition("Test_PlacedBed");
		bench.defName = "Test_Bench";
		bench.capabilities.sleepable.reset();
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bench));
		const EntityID item = placeBed(kNear);
		world->getComponent<Appearance>(item)->defName = "Test_Bench";
		world->update(kTick);
		const auto metersFromItsBody = [&](EntityID colonist) {
			return metersFromBody(
				*world->getSystem<PlacedItemSystem>().items().find(item), world->getComponent<Location>(colonist)->point
			);
		};
		const auto liesDownAt = [&](glm::vec2 at) {
			const EntityID bo = sleeper("Bo", at, {});
			nav->finishPendingBuilds();
			tire(bo);
			untilAsleep({bo});
			return bo;
		};
		glm::vec2 beside = kNear;
		const EntityID probe = sleeper("Cy", beside, {});
		while (metersFromItsBody(probe) < 0.5F) {
			beside.x += 0.1F;
			ecs::setPosition(*world, probe, kLanding + beside);
		}
		world->destroyEntity(probe);
		const EntityID inTheOpen = liesDownAt(beside);
		EXPECT_GE(metersFromItsBody(inTheOpen), 0.94F);
		EXPECT_LE(world::distanceMeters(world->getComponent<Location>(inTheOpen)->point, kLanding + beside), 2.0F);
		world->destroyEntity(inTheOpen);

		const geometry::Vec2i64 middle = geometry::quantize(beside);
		const std::array<geometry::Vec2i64, 4> corners{{{middle.x - 2500, middle.y - 800}, {middle.x + 800, middle.y - 800}, {middle.x + 800, middle.y + 800}, {middle.x - 2500, middle.y + 800}}};
		const std::vector<construction::SegmentId> walls = buildWalls(corners, true);
		const construction::OpeningId door = construction.addOpening(walls[1], 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
		const EntityID indoors = liesDownAt(beside);
		EXPECT_LT(world::distanceMeters(world->getComponent<Location>(indoors)->point, kLanding + beside), 0.01F);
	}

	// The whole floor of a room is planned. The ground outside is near, but he lies down there only when he can walk straight
	// out by a door he knows, and never in the doorway; else he sleeps where he is.
	TEST_F(BedOwnerTest, OnAPlannedFloorInARoomHeLeavesByTheDoorAlone) {
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		world->getSystem<AIDecisionSystem>().setConstructionWorld(&construction);
		const std::array<geometry::Vec2i64, 4>	   corners{{{-13000, 4300}, {-7000, 4300}, {-7000, 7200}, {-13000, 7200}}};
		const std::vector<construction::SegmentId> walls = buildWalls(corners, true);
		const construction::OpeningId			   door = construction.addOpening(walls[0], 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
		ASSERT_TRUE(
			construction.commitFoundation(construction::test::landingFrame(), {{-12800, 4500}, {-7200, 4500}, {-7200, 7000}, {-12800, 7000}}, "Wood").ok()
		);
		enum class Door : uint8_t { Unknown, Locked, Known };
		for (const Door his : {Door::Unknown, Door::Locked, Door::Known}) {
			SCOPED_TRACE(static_cast<int>(his));
			construction.setDoorSetting(door, his == Door::Locked ? construction::DoorSetting::LockedClosed : construction::DoorSetting::Ordinary);
			const glm::vec2 at{-10.0F, 5.0F};
			const EntityID	bo = sleeper("Bo", at, {});
			Memory&			memory = *world->getComponent<Memory>(bo);
			for (const construction::SegmentId wall : walls) {
				memory.rememberSegment(static_cast<std::uint64_t>(wall));
			}
			if (his != Door::Unknown) {
				memory.rememberOpening(static_cast<std::uint64_t>(door));
			}
			nav->finishPendingBuilds();
			tire(bo);
			untilAsleep({bo});
			const glm::vec2 lies = world::offset(kLanding, world->getComponent<Location>(bo)->point);
			if (his == Door::Known) {
				EXPECT_LE(lies.y, 4.3F - kBeside) << "outside, and out of the doorway";
				EXPECT_GE(lies.y, 1.0F);
			} else {
				EXPECT_LT(glm::distance(lies, at), 0.01F) << "where he stood";
			}
			world->destroyEntity(bo);
		}
	}

	// Nothing planned where he would lie: whatever is built there and planned farther off, and whosever bed he stands on, he
	// lies down exactly where he would with nothing drawn at all.
	TEST_F(BedOwnerTest, WithNothingPlannedNearWhereHeSleepsIsUnchanged) {
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		const std::array<geometry::Vec2i64, 4> corners{{{-13000, 4300}, {-7000, 4300}, {-7000, 7200}, {-13000, 7200}}};
		const construction::OpeningId		   door = construction.addOpening(buildWalls(corners, true)[0], 0.5F, "Door", "Wood", "Regular");
		ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
		ASSERT_TRUE(
			construction.commitFoundation(construction::test::landingFrame(), {{15000, 0}, {19000, 0}, {19000, 4000}, {15000, 4000}}, "Wood").ok()
		);
		const EntityID bo = sleeper("Bo", kStart, {});
		foundation::Pcg32 random(7);
		const auto spot = [&] { return glm::vec2{-16.0F + 24.0F * random.nextFloat(), -12.0F + 24.0F * random.nextFloat()}; };
		std::vector<glm::vec2> beds;
		for (int bed = 0; bed < 12; ++bed) {
			beds.push_back(spot());
			// A colonist owns one bed at most.
			setOwner(*world, placeBed(beds.back()), sleeper("Ana", kFar, {}));
		}
		world->update(kTick);
		nav->finishPendingBuilds();
		AIDecisionSystem& ai = world->getSystem<AIDecisionSystem>();
		int				  moved = 0;
		for (int ask = 0; ask < 400; ++ask) {
			const glm::vec2 at = ask % 2 == 0 ? spot() : beds[static_cast<std::size_t>(ask) % beds.size()] + 0.1F * spot() / 16.0F;
			std::array<std::optional<world::WorldPoint>, 2> lies;
			for (const bool drawn : {false, true}) {
				queries::QueryRequest request{
					.query = ecs::testing::shippedEntries().findQuery("human/place_to_sleep"),
					.creature = bo,
					.position = kLanding + at,
					.memory = world->getComponent<Memory>(bo)
				};
				request.claims.kinds = static_cast<uint8_t>(1U << static_cast<unsigned>(assets::ClaimKind::Use));
				shippedChains.evaluator->forget(bo);
				const queries::QueryResult result = shippedChains.evaluator->evaluate(
					request,
					{.navigation = nav,
					 .claims = &ai.claimIndex(),
					 .world = world.get(),
					 .placedItems = &world->getSystem<PlacedItemSystem>().items(),
					 .construction = drawn ? &construction : nullptr}
				);
				if (result.target() != nullptr) {
					lies[drawn ? 1 : 0] = result.target()->position;
				}
			}
			ASSERT_EQ(lies[0].has_value(), lies[1].has_value()) << ask;
			if (lies[0].has_value()) {
				EXPECT_EQ(world::offset(*lies[0], *lies[1]), glm::vec2(0.0F)) << ask;
				moved += world::distanceMeters(*lies[0], kLanding + at) > 0.1F ? 1 : 0;
			}
		}
		EXPECT_GT(moved, 150) << "some of them stood on a bed";
	}

	// A bad day takes him where he stands, on her bed: he sleeps in beside it.
	TEST_F(BedOwnerTest, SleepingInHeKeepsOffSomebodysBedToo) {
		ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(ecs::testing::repoHuman(), "mood.xml"));
		const EntityID bed = placeBed(kNear);
		setOwner(*world, bed, sleeper("Ana", kFar, {bed}));
		const EntityID bo = sleeper("Bo", kNear, {bed});
		world->update(kTick);
		world->addComponent<Mood>(bo, Mood{.value = 20.0F, .band = 2});
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(bo, "human/oversleep", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		for (int tick = 0; tick < 1200 && !performing(bo, "human/lie_in"); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(performing(bo, "human/lie_in"));
		EXPECT_GE(metersFrom(bo, bed), kBeside);
		assets::MoodConfig::Get().clear();
	}

	// Sleeping in on a bad day, he has the whole of it in the bed he lay down in, whoever's it has become, and coming to its
	// second part is not lying down in it again: shared since, it doesn't become his.
	TEST_F(BedOwnerTest, HeLiesInWhereHeSleptThoughTheBedIsGivenAwayMeanwhile) {
		ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(ecs::testing::repoHuman(), "mood.xml"));
		const EntityID bed = placeBed(kNear);
		const EntityID ana = sleeper("Ana", kFar, {bed});
		for (const EntityID newOwner : {ana, kInvalidEntity}) {
			SCOPED_TRACE(newOwner == ana ? "Ana's" : "shared");
			const EntityID bo = sleeper("Bo", kStart, {bed});
			setOwner(*world, bed, bo);
			world->addComponent<Mood>(bo, Mood{.value = 20.0F, .band = 2});
			getNeeds(bo)->get("energy").value = 90.0F;
			ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(bo, "human/oversleep", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
			for (int tick = 0; tick < 1200 && !performing(bo, "human/sleep_until_rested"); ++tick) {
				world->update(kTick);
			}
			ASSERT_TRUE(performing(bo, "human/sleep_until_rested"));
			ASSERT_EQ(bedOf(bo), bed);
			setOwner(*world, bed, newOwner);
			for (int tick = 0; tick < 20000 && performing(bo, "human/sleep_until_rested"); ++tick) {
				world->update(kTick);
			}
			world->update(kTick);
			EXPECT_TRUE(performing(bo, "human/lie_in"));
			EXPECT_EQ(bedOf(bo), bed);
			finishAction(bo);
			EXPECT_EQ(ownerOf(*world, bed), newOwner);
			world->destroyEntity(bo);
		}
		assets::MoodConfig::Get().clear();
	}

	// A bed crated under him is forgotten when he sees it (vision forgets a re-crated item, VisionSystemTest), and that
	// ends the sleep where it is: he keeps the energy it paid so far, there is no finished sleep for a thought to come of,
	// and the bed is no longer his.
	TEST_F(ReliefOnArrivalTest, ASleepCutShortWhenHisBedIsCratedUnderHimKeepsWhatItPaid) {
		std::vector<std::string> finished;
		world->getSystem<ActionSystem>().addActionObserver([&finished](const ActionEvent& event) {
			if (event.moment == ActionMoment::Finished && event.action.valid()) {
				finished.push_back(ecs::testing::shippedEntries().actions[event.action.index].id);
			}
		});
		const auto colonist = createActingColonist(kStart);
		rememberBed(colonist);
		getNeeds(colonist)->get("energy").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/sleep"));
		walkToTheEnd(colonist);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		sleepFor(colonist, kNight / 2.0F);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		const float rested = need(colonist, "energy");
		EXPECT_NEAR(rested, 20.0F + 35.0F, 0.1F) << "half a night on the bed pays half its 70";

		world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding + kLatrine, assets::AssetRegistry::Get().getDefNameId("Test_Bed"));
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "human/sleep")) << "the sleep ends, and at 55 he needs no other";
		EXPECT_FALSE(holdsBed(colonist));
		EXPECT_NEAR(need(colonist, "energy"), rested, 0.05F) << "he keeps what the sleep paid";
		EXPECT_TRUE(std::ranges::find(finished, "human/sleep") == finished.end()) << "no finished sleep";
	}

	// Woken by a critical need a quarter of the way through the night, he lets the bed go and keeps the quarter of its 70
	// he slept.
	TEST_F(ReliefOnArrivalTest, ASleeperWokenByACriticalNeedReleasesHisBedAndKeepsWhatHeSlept) {
		const auto colonist = createActingColonist(kStart);
		rememberBed(colonist);
		addKnownShore(colonist, {-14.0F, 0.0F});
		getNeeds(colonist)->get("energy").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/sleep"));
		walkToTheEnd(colonist);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		ASSERT_TRUE(holdsBed(colonist));
		sleepFor(colonist, kNight / 4.0F);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		const float rested = need(colonist, "energy");
		EXPECT_NEAR(rested, 20.0F + 17.5F, 0.1F);

		getNeeds(colonist)->get("thirst").value = 5.0F;
		for (int tick = 0; tick < 40 && running(colonist, "human/sleep"); ++tick) {
			world->update(kTick);
		}
		EXPECT_FALSE(running(colonist, "human/sleep")) << "woken";
		EXPECT_FALSE(holdsBed(colonist));
		EXPECT_NEAR(need(colonist, "energy"), rested, 0.05F) << "he keeps what he slept";
	}

	// Leaving the colony on his way to bed, he decides again, and the bed is not held past that decision unless he takes
	// it again for the sleep he still needs.
	TEST_F(ReliefOnArrivalTest, LeavingTheColonyOnTheWayToBedHoldsItOnlyForTheSleepHeStillTakes) {
		const auto colonist = createActingColonist(kStart);
		rememberBed(colonist);
		getNeeds(colonist)->get("energy").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/sleep"));
		ASSERT_TRUE(holdsBed(colonist));

		leaveColony(*world, colonist);
		world->update(kTick);
		EXPECT_EQ(holdsBed(colonist), running(colonist, "human/sleep")) << "the claim lives on his sleep and nowhere else";
	}

	// Set out for his bed, Energy restored on the way: he does not lie down where the walk ends. On main he slept whatever
	// its level; the arrival re-check's difference, as for relief.
	TEST_F(ReliefOnArrivalTest, SetOutForHisBedWithEnergyRestoredOnTheWayDoesNotLieDown) {
		const auto colonist = createActingColonist(kStart);
		rememberBed(colonist);
		getNeeds(colonist)->get("energy").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/sleep"));
		getNeeds(colonist)->get("energy").value = 90.0F;

		walkToTheEnd(colonist);
		EXPECT_FALSE(running(colonist, "human/sleep")) << "the trip ended where the walk did";
		EXPECT_FALSE(holdsBed(colonist)) << "and the bed with it";
		EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
		world->update(kTick);
		EXPECT_TRUE(started.empty());
		EXPECT_FLOAT_EQ(need(colonist, "energy"), 90.0F);
	}

	// Set out for the bladder, restored on the way while the bowels crossed seek: that trip ends where the walk does, and
	// the next decision sets out for the bowels.
	TEST_F(ReliefOnArrivalTest, SetOutForTheBladderRestoredWhileTheBowelsCrossedSeekEndsAndSetsOutForTheBowels) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("bladder").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_bladder"));
		getNeeds(colonist)->get("bladder").value = 90.0F;
		getNeeds(colonist)->get("digestion").value = 25.0F;

		walkToTheEnd(colonist);
		EXPECT_FALSE(running(colonist, "human/relieve_bladder"));
		EXPECT_FALSE(getTask(colonist)->decideAtInterval) << "he decides again at once";
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "human/relieve_bowels")) << "the next decision sets out for the bowels";
		finishAction(colonist);
		for (int tick = 0; tick < 400 && need(colonist, "digestion") < 100.0F; ++tick) {
			world->update(kTick);
		}
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 100.0F);
		EXPECT_FLOAT_EQ(need(colonist, "bladder"), 90.0F);
		EXPECT_EQ(started, std::vector<std::string>{"human/defecate"});
		EXPECT_EQ(piles(), 0) << "a latrine leaves no pile";
	}

	// Set out for the bladder, the bowels cross seek on the way, with the ordinary decisions falling on the walk: the
	// relief for both does not take over mid-walk (the running trip keeps its in-progress bonus), so the task and its
	// route are kept and he never stops, and where the walk ends both are met in one stop.
	TEST_F(ReliefOnArrivalTest, TheBowelsCrossingSeekMidWalkKeepTheTripAndItsRouteAndBothAreMetWhereItEnds) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("bladder").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_bladder"));
		const Action& action = *world->getComponent<Action>(colonist);
		const auto	  speed = [&] { return glm::length(world->getComponent<Velocity>(colonist)->value); };
		for (int tick = 0; tick < 100 && speed() == 0.0F; ++tick) {
			world->update(kTick);
		}
		ASSERT_GT(speed(), 0.0F) << "he never set off";
		const uint64_t trip = getTask(colonist)->instanceId;
		getNeeds(colonist)->get("digestion").value = 25.0F;

		int stops = 0;
		for (int tick = 0; tick < 400 && getTask(colonist)->state == TaskState::Moving && !action.isActive(); ++tick) {
			world->update(kTick);
			if (getTask(colonist)->state != TaskState::Moving || action.isActive()) {
				break;
			}
			ASSERT_TRUE(running(colonist, "human/relieve_bladder")) << "the trip was replaced mid-walk, tick " << tick;
			ASSERT_EQ(getTask(colonist)->instanceId, trip);
			stops += speed() == 0.0F ? 1 : 0;
		}
		EXPECT_EQ(stops, 0) << "his route was dropped mid-walk";
		EXPECT_TRUE(performing(colonist, "human/relieve_both")) << "both, where the walk ended";
		finishAction(colonist);
		EXPECT_FLOAT_EQ(need(colonist, "bladder"), 100.0F);
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 100.0F);
		EXPECT_EQ(started, std::vector<std::string>{"human/relieve_both"});
		EXPECT_EQ(piles(), 0) << "a latrine leaves no pile";
	}

	// No latrine: both relief needs below seek take one relief for both at a spot drawn on the ground, one pile and no
	// second trip.
	TEST_F(ReliefOnArrivalTest, BothNeedsWithNoLatrineAreMetInOneReliefOnTheGround) {
		const auto colonist = createActingColonist(kStart);
		getNeeds(colonist)->get("bladder").value = 20.0F;
		getNeeds(colonist)->get("digestion").value = 25.0F;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "human/relieve_both"));
		walkToTheEnd(colonist);
		ASSERT_TRUE(performing(colonist, "human/relieve_both"));
		finishAction(colonist);
		EXPECT_FLOAT_EQ(need(colonist, "bladder"), 100.0F);
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 100.0F);
		EXPECT_EQ(started, std::vector<std::string>{"human/relieve_both"});
		EXPECT_EQ(piles(), 1);
	}

	// Two who want the one latrine at once: the first to choose holds it, and the other relieves himself on the ground
	// meanwhile, waiting for nothing.
	TEST_F(ReliefOnArrivalTest, TwoWhoWantTheLatrineAtOnceOneUsesItTheOtherGoesOnTheGround) {
		const auto first = createActingColonist(kStart);
		const auto second = createActingColonist(kStart + glm::vec2(0.0F, 1.0F));
		for (const EntityID colonist : {first, second}) {
			rememberLatrine(colonist);
			getNeeds(colonist)->get("digestion").value = 20.0F;
		}
		world->update(kTick);
		ASSERT_TRUE(running(first, "human/relieve_bowels"));
		ASSERT_TRUE(running(second, "human/relieve_bowels"));
		ASSERT_TRUE(holdsLatrine(first) != holdsLatrine(second)) << "one colonist uses it at a time";
		const EntityID onGround = holdsLatrine(first) ? second : first;
		EXPECT_EQ(getTask(onGround)->chain.stepTarget.kind(), ChainTarget::Kind::Place);

		for (int tick = 0; tick < 600 && (need(first, "digestion") < 100.0F || need(second, "digestion") < 100.0F); ++tick) {
			for (const EntityID colonist : {first, second}) {
				ASSERT_TRUE(need(colonist, "digestion") == 100.0F || running(colonist, "human/relieve_bowels")) << "he waits, tick " << tick;
			}
			world->update(kTick);
		}
		EXPECT_FLOAT_EQ(need(first, "digestion"), 100.0F);
		EXPECT_FLOAT_EQ(need(second, "digestion"), 100.0F);
		EXPECT_EQ(started, (std::vector<std::string>{"human/defecate", "human/defecate"}));
		EXPECT_EQ(piles(), 1) << "the one on the ground alone";
		EXPECT_FALSE(holdsLatrine(first) || holdsLatrine(second)) << "released once used";
	}

	// The latrine is taken away while he walks to it: he picks a spot on the ground instead.
	TEST_F(ReliefOnArrivalTest, ALatrineRemovedWhileHeWalksToItSendsHimToTheGround) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("digestion").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_bowels"));
		ASSERT_TRUE(holdsLatrine(colonist));
		world->update(kTick);
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving);

		forgetLatrine(colonist);
		for (int tick = 0; tick < 600 && need(colonist, "digestion") < 100.0F; ++tick) {
			world->update(kTick);
			ASSERT_FALSE(holdsLatrine(colonist)) << "a claim on a latrine that is gone, tick " << tick;
		}
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 100.0F);
		EXPECT_EQ(started, std::vector<std::string>{"human/defecate"});
		EXPECT_EQ(piles(), 1);
	}

	// The latrine is taken away while he uses it: he finishes as he began, his need met and no pile left.
	TEST_F(ReliefOnArrivalTest, ALatrineRemovedWhileHeUsesItLetsHimFinishAndLeavesNoPile) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("digestion").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_bowels"));
		walkToTheEnd(colonist);
		ASSERT_TRUE(performing(colonist, "human/defecate"));
		ASSERT_TRUE(holdsLatrine(colonist));

		forgetLatrine(colonist);
		world->update(kTick);
		EXPECT_TRUE(performing(colonist, "human/defecate"));
		finishAction(colonist);
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 100.0F);
		EXPECT_EQ(started, std::vector<std::string>{"human/defecate"});
		EXPECT_EQ(piles(), 0);
		EXPECT_FALSE(holdsLatrine(colonist));
	}

	// Both relief needs seek on one rung, Digestion the lower: the relief for both reads by need order, Bladder, as main's
	// tied options did (Bladder before Digestion), not by the lower need.
	TEST_F(ReliefOnArrivalTest, TheReliefForBothReadsAsBladderWhicheverNeedIsLower) {
		const auto colonist = createRelieving();
		getNeeds(colonist)->get("bladder").value = 25.0F;
		getNeeds(colonist)->get("digestion").value = 20.0F;
		ASSERT_NO_FATAL_FAILURE(setsOut(colonist, "human/relieve_both"));
		EXPECT_EQ(getTask(colonist)->reason, "Bladder at 25% (6m away)");
	}

	// Hunger and both relief needs seek on one rung, the food in his pack (0 m) nearer than the relief spot (6 m): the
	// nearer meal ranks first, as on main, where the relief options competed on score like any need.
	TEST_F(ReliefOnArrivalTest, ANearerMealOnTheSameRungComesBeforeTheReliefForBoth) {
		const auto colonist = createRelieving();
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		getNeeds(colonist)->get("hunger").value = 40.0F;
		getNeeds(colonist)->get("bladder").value = 20.0F;
		getNeeds(colonist)->get("digestion").value = 25.0F;
		world->update(kTick);
		EXPECT_TRUE(getTask(colonist)->chain.active());
		EXPECT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_TRUE(performing(colonist, "human/eat"));
	}

	// Asleep on the ground (an interruptable sleep, ordinary), both relief needs cross ordinary seek: the sleep keeps its
	// in-progress bonus and he is not woken, as on main, where one relief option at a time competed on score.
	TEST_F(ReliefOnArrivalTest, BothReliefNeedsCrossingSeekOnTheSleepersRungDoNotWakeHim) {
		const auto colonist = createActingColonist(kStart);
		getNeeds(colonist)->get("energy").value = 20.0F;
		world->update(kTick);
		const Action& action = *world->getComponent<Action>(colonist);
		ASSERT_TRUE(ecs::testing::isPerforming(action, "human/sleep"));
		getNeeds(colonist)->get("bladder").value = 25.0F;
		getNeeds(colonist)->get("digestion").value = 25.0F;
		for (int tick = 0; tick < 40; ++tick) {
			world->update(kTick);
			ASSERT_TRUE(ecs::testing::isPerforming(action, "human/sleep")) << "woken at tick " << tick;
		}
		EXPECT_EQ(started, std::vector<std::string>{"human/sleep"}) << "no relief started while he slept";
	}

	// Rested past the level he lay down at, a sleeper is not woken for a Recreation he would see to only for its number in
	// the work table, and looks for no spot to go to.
	TEST_F(NeedActionInPlaceTest, RecreationWantedOnlyForItsNumberWaitsForASleeper) {
		const auto	colonist = createActingColonist({0.0F, 0.0F});
		const auto& rows = ecs::testing::shippedEntries();
		setWorkPriority(*world, rows.workRows, colonist, rows.findWorkRow("recreation"), workPriorityAt(1));
		getNeeds(colonist)->get("energy").value = 25.0F;
		getNeeds(colonist)->get("recreation").value = 50.0F;
		world->update(kTick);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		getNeeds(colonist)->get("energy").value = 35.0F;
		for (int tick = 0; tick < 40; ++tick) {
			world->update(kTick);
			ASSERT_TRUE(performing(colonist, "human/sleep")) << "woken at tick " << tick;
			const auto recreation = std::ranges::find(getTrace(colonist)->options, ecs::testing::shippedNeedSlot("recreation"), &EvaluatedOption::needSlot);
			ASSERT_NE(recreation, getTrace(colonist)->options.end());
			ASSERT_EQ(recreation->status, OptionStatus::Satisfied) << "a spot was asked for at tick " << tick;
		}
		world->getComponent<Action>(colonist)->clear();
		getTask(colonist)->clear();
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "human/enjoy_nature")) << "awake, he goes";
	}

	// Recreation at 1 keeps nobody asleep: an ordinary thirst wakes him as it would with nothing set, its water farther off
	// than any spot he could enjoy. Awake, Recreation is on offer and takes nothing off the thirst's score.
	TEST_F(NeedActionInPlaceTest, RecreationAtOneDoesNotKeepASleeperFromWakingToDrink) {
		const auto	colonist = createActingColonist({0.0F, 0.0F});
		const auto& rows = ecs::testing::shippedEntries();
		setWorkPriority(*world, rows.workRows, colonist, rows.findWorkRow("recreation"), workPriorityAt(1));
		getNeeds(colonist)->get("energy").value = 25.0F;
		getNeeds(colonist)->get("recreation").value = 50.0F;
		world->update(kTick);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		getNeeds(colonist)->get("energy").value = 35.0F;
		getNeeds(colonist)->get("thirst").value = 40.0F;
		addKnownEntity(colonist, {-31.0F, 0.0F}, 7777, assets::CapabilityType::Drinkable);
		world->update(kTick);
		EXPECT_FALSE(performing(colonist, "human/sleep"));
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));

		getTask(colonist)->clear();
		world->update(kTick);
		const auto optionFor = [&](std::string_view need) {
			return *std::ranges::find(getTrace(colonist)->options, ecs::testing::shippedNeedSlot(need), &EvaluatedOption::needSlot);
		};
		EXPECT_NE(optionFor("recreation").status, OptionStatus::Satisfied);
		EXPECT_EQ(optionFor("thirst").workPriorityBonus, 0.0F);
	}

	// A critical sleeper that slides into water is snapped back ashore, which clears its task, so it
	// re-decides; still sliding, it goes straight back in. The sleep must hold one decision throughout.
	TEST_F(NeedActionInPlaceTest, CriticalSleeperDoesNotReDecideEveryTick) {
		const glm::vec2 shore{28.0F, 40.0F}; // land, a couple of metres west of the pond
		const auto colonist = createActingColonist(shore);
		ASSERT_TRUE(nav->isOnMesh(kLanding + shore));
		world->getComponent<Velocity>(colonist)->value = {2.0F, 0.0F}; // mid-stride, heading for the water

		getNeeds(colonist)->get("energy").value = 5.0F;
		world->update(kTick);
		const Task*	  task = getTask(colonist);
		const Action* action = world->getComponent<Action>(colonist);
		ASSERT_TRUE(running(colonist, "human/sleep"));
		ASSERT_TRUE(action->isActive());
		ASSERT_TRUE(performing(colonist, "human/sleep"));

		auto& decisionSystem = world->getSystem<AIDecisionSystem>();
		decisionSystem.resetDecisionCounts();
		int		  decisions = 0;
		world::WorldPoint decidedSpot = task->targetPosition;
		// Every tick of the night, since a regression would re-decide on the tick's cadence.
		for (int i = 0; i < 5000 && action->isActive(); ++i) {
			world->update(kTick);
			if (task->targetPosition != decidedSpot) {
				++decisions;
				decidedSpot = task->targetPosition;
			}
		}
		EXPECT_FALSE(action->isActive()) << "the sleep never finished";
		EXPECT_LE(decisions, 1) << "the sleeper re-decided " << decisions << " times during one sleep";
		const DecisionCounts& counts = decisionSystem.decisionCounts();
		const uint64_t eased = counts.of(MoverKind::Colonist, DecisionCause::NeedChanged).made;
		EXPECT_LE(eased, 3U) << "once for each level his energy came up by, at most";
		EXPECT_LE(counts.total(MoverKind::Colonist).made - eased, 3U)
			<< "the first decision of the sleep, one snap ashore, and the sleep taken up again";
	}

	// A need that turned urgent, recovered, and turns urgent again asks each time, though he decided nothing between.
	TEST_F(NeedActionInPlaceTest, ANeedUrgentAgainAfterRecoveringAsksAgain) {
		const auto colonist = createActingColonist({0.0F, 0.0F});
		getNeeds(colonist)->get("energy").value = 25.0F;
		world->update(kTick);
		ASSERT_TRUE(performing(colonist, "human/sleep"));
		world->update(kTick);
		auto& decisions = world->getSystem<AIDecisionSystem>();
		decisions.resetDecisionCounts();
		for (const float hunger : {24.0F, 24.0F, 90.0F, 24.0F}) {
			getNeeds(colonist)->get("hunger").value = hunger;
			world->update(kTick);
			ASSERT_TRUE(performing(colonist, "human/sleep"));
		}
		EXPECT_EQ(decisions.decisionCounts().of(MoverKind::Colonist, DecisionCause::NeedUrgent).made, 2U);
	}

	// Known sources across a river are out of reach while a farther one on the colonist's side isn't.
	// A need takes the nearest REACHABLE source, however many unreachable ones are nearer (WOR-607).
	class AIDecisionRiverTest : public AIDecisionFirstMeshTest {
	  protected:
		[[nodiscard]] world::globe::GroundKeeper* land() const override { return twoRiverLand(); }

		// A colonist between the rivers with the mesh built, neither bank connected to him and kReachable
		// routed to, so a failure is the AI's choice and not the fixture.
		EntityID makeColonistBetweenRivers() {
			const auto colonist = createHuman(kStart);
			satisfyAllNeeds(*getNeeds(colonist));
			nav->finishPendingBuilds();
			EXPECT_TRUE(nav->hasMesh()) << "navmesh never built";
			EXPECT_FALSE(nav->connected(kLanding + kStart, kLanding + southBank(0.0F))) << "the south bank must be unreachable";
			EXPECT_FALSE(nav->connected(kLanding + kStart, kLanding + northBank(0.0F))) << "the north bank must be unreachable";
			EXPECT_TRUE(routesTo(*nav, kStart, kReachable));
			return colonist;
		}

		[[nodiscard]] static glm::vec2 southBank(float x) { return {x, kRiverY + 4.0F}; } // 24 m out
		[[nodiscard]] static glm::vec2 northBank(float x) { return {x, -kRiverY - 4.0F}; }

		[[nodiscard]] static const EvaluatedOption* gatherFoodOption(const DecisionTrace& trace) {
			return findOption(trace, isGatherFoodOption);
		}

		// Hunger and gather-food both target kReachable, Hunger being the chosen task.
		void expectFoodGoesToReachable(EntityID colonist) {
			const auto* trace = getTrace(colonist);
			ASSERT_NE(trace, nullptr);
			const auto* hunger = findOption(*trace, isHungerNeedOption);
			ASSERT_NE(hunger, nullptr);
			EXPECT_EQ(hunger->status, OptionStatus::Selected);
			ASSERT_TRUE(hunger->targetPosition.has_value());
			EXPECT_TRUE(isNear(*hunger->targetPosition, kReachable));
			const auto* gather = gatherFoodOption(*trace);
			ASSERT_NE(gather, nullptr);
			EXPECT_EQ(gather->status, OptionStatus::Available);
			ASSERT_TRUE(gather->targetPosition.has_value());
			EXPECT_TRUE(isNear(*gather->targetPosition, kReachable));
		}

		// With `need` at 20 (food in his pack keeps gather-food out of the way), the task he takes serves it at
		// `expected`: Energy the sleeping chain's, Bladder and Digestion the relief chains' (a Human's).
		void expectNeedTarget(EntityID colonist, std::string_view need, glm::vec2 expected) {
			addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
			setNeedValue(colonist, need, 20.0F);
			world->update(kTick);
			const Task* task = getTask(colonist);
			ASSERT_NE(task, nullptr);
			EXPECT_TRUE(task->chain.active()) << need;
			EXPECT_TRUE(running(
				colonist,
				need == "energy"	  ? "human/sleep"
				: need == "bladder" ? "human/relieve_bladder"
											: "human/relieve_bowels"
			));
			EXPECT_TRUE(isNear(task->chain.stepTarget.position, expected)) << need;
		}

		static constexpr glm::vec2 kStart{0.0F, 0.0F};
		static constexpr glm::vec2 kReachable{40.0F, 0.0F}; // between the rivers, farther than either bank
	};

	// Berry patches across both rivers: the six nearest known bushes are unreachable, four on the south
	// bank and two on the north, so the filter passes over several sources on each of two components.
	TEST_F(AIDecisionRiverTest, FoodSkipsEveryUnreachableNearerSource) {
		const uint32_t berryBushId = registerBerryBush(assets::AssetRegistry::Get());
		const auto	   colonist = makeColonistBetweenRivers();
		setNeedValue(colonist, "hunger", 40.0F);
		for (const float x : {0.0F, 2.0F, -2.0F, 4.0F}) {
			addKnownEntity(colonist, southBank(x), berryBushId, assets::CapabilityType::Harvestable);
		}
		for (const float x : {0.0F, 3.0F}) {
			addKnownEntity(colonist, northBank(x), berryBushId, assets::CapabilityType::Harvestable);
		}
		addKnownEntity(colonist, kReachable, berryBushId, assets::CapabilityType::Harvestable);

		world->update(kTick);
		expectFoodGoesToReachable(colonist);
	}

	TEST_F(AIDecisionRiverTest, ThirstSkipsUnreachableNearestWaterForReachableFartherOne) {
		const auto colonist = makeColonistBetweenRivers();
		makeHuman(colonist);
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1); // no gather-food option in the way
		setNeedValue(colonist, "thirst", 40.0F);
		addKnownEntity(colonist, southBank(0.0F), kWaterDefId, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, kReachable, kWaterDefId, assets::CapabilityType::Drinkable);

		world->update(kTick);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* thirst = findOption(*trace, [](const EvaluatedOption& o) {
			return o.needSlot == ecs::testing::shippedNeedSlot("thirst");
		});
		ASSERT_NE(thirst, nullptr);
		EXPECT_EQ(thirst->status, OptionStatus::Selected);
		ASSERT_TRUE(thirst->targetPosition.has_value());
		EXPECT_TRUE(isNear(*thirst->targetPosition, kReachable));
	}

	// Real terrain: the shore points vision records along the rivers' waterlines. A thirsty colonist
	// who has seen nothing yet sees the river, chooses a shore point, walks to the bank and drinks there.
	TEST_F(AIDecisionRiverTest, ThirstyColonistDrinksAtAShorePointVisionRecorded) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		auto& vision = world->registerSystem<VisionSystem>();
		vision.setGround(twoRiverLand());
		vision.setUpdateInterval(1);
		const glm::vec2 start{0.0F, 6.0F};
		const auto		colonist = createHuman(start);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 20.0F);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());

		std::optional<glm::vec2> chosen;
		bool					 drank = false;
		for (int i = 0; i < 600 && !drank; ++i) {
			world->update(kTick);
			const Task& task = *getTask(colonist);
			if (running(colonist, "common/drink_at_water")) {
				chosen = world::offset(kLanding, task.chain.stepTarget.position);
			}
			drank = getNeeds(colonist)->get("thirst").value > 50.0F;
		}
		const uint32_t shoreId = assets::AssetRegistry::Get().getDefNameId("Terrain_Shore");
		ASSERT_NE(shoreId, 0U);
		ASSERT_TRUE(chosen.has_value()) << "thirst never chose water: "
										<< static_cast<int>(findOption(*getTrace(colonist), [](const EvaluatedOption& o) {
											   return o.needSlot == ecs::testing::shippedNeedSlot("thirst");
										   })->status);
		EXPECT_TRUE(world->getComponent<Memory>(colonist)->knowsWorldEntity(kLanding + *chosen, shoreId)) << "the target is a shore point";
		EXPECT_NEAR(std::abs(chosen->y), kRiverY - kRiverHalfWidth, 1.0F) << "on the bank";
		EXPECT_TRUE(drank) << "never drank: navState " << static_cast<int>(getTask(colonist)->navState);
		const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		EXPECT_LT(std::abs(at.y), kRiverY - kRiverHalfWidth) << "he drank from the bank, not the water";
		EXPECT_LT(glm::distance(at, *chosen), 1.0F) << "he drank where he chose to";
	}

	// A bed and a toilet the colonist knows but can't reach don't strand Energy and Bladder: they
	// take the ground fallback, as when no source is known.
	TEST_F(AIDecisionRiverTest, UnreachableBedAndToiletFallBackToGround) {
		const auto colonist = makeColonistBetweenRivers();
		makeHuman(colonist);
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "energy", 20.0F);
		setNeedValue(colonist, "bladder", 20.0F);
		addKnownEntity(colonist, southBank(0.0F), kBedDefId, assets::CapabilityType::Sleepable);
		addKnownEntity(colonist, northBank(0.0F), kToiletDefId, assets::CapabilityType::Toilet);

		world->update(kTick);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		for (const std::string_view need : {"energy", "bladder"}) {
			// Energy is the sleeping chain's, Bladder the relief chains'.
			const auto* option =
				findOption(*trace, [need](const EvaluatedOption& o) { return o.needSlot == ecs::testing::shippedNeedSlot(need); });
			ASSERT_NE(option, nullptr);
			EXPECT_NE(option->status, OptionStatus::NoSource) << need;
			ASSERT_TRUE(option->targetPosition.has_value());
			// Wherever the ground fallback picks, it's on the colonist's side of both rivers.
			EXPECT_LT(std::abs(world::offset(kLanding, *option->targetPosition).y), kRiverY - kRiverHalfWidth)
				<< need << " targets ground the colonist can reach, not the source across the river";
		}
	}

	// The relief spot (the shipped `human/place_to_relieve` query): 16 points drawn within 20 m of the colonist, each
	// scored -1 a metre, plus 10 x (1 - d / 8) for the nearest known waste pile within 8 m, less 20 x (1 - d / 15) for the
	// nearest known food within 15 m. Spot-only tests mesh the band between the rivers with one colonist at kStart and ask
	// from the origin with a memory of their own, each ask drawing from a generator of its own seed, so one seed asked of
	// two memories draws the same points.
	class RelievingSpotTest : public AIDecisionRiverTest {
	  protected:
		void SetUp() override {
			AIDecisionRiverTest::SetUp();
			world->getSystem<AIDecisionSystem>().setGround(twoRiverLand());
			world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			wireShippedChains();
		}

		/// The shipped relief query asked by `knower` from `from`, over `ground`, its points drawn from `seed`.
		[[nodiscard]] queries::QueryResult reliefQuery(
			EntityID				   knower,
			glm::vec2				   from,
			const world::globe::GroundKeeper& ground,
			uint32_t				   seed,
			const SourceReachMemo*	   reach = nullptr,
			std::size_t				   alternates = 0
		) {
			const Memory& memory = *world->getComponent<Memory>(knower);
			foundation::Pcg32 generator(seed);
			return shippedChains.evaluator->evaluate(
				{.query = ecs::testing::shippedEntries().findQuery("human/place_to_relieve"),
				 .creature = knower,
				 .position = kLanding + from,
				 .memory = &memory,
				 .reach = reach,
				 .alternates = alternates},
				{.navigation = nav, .ground = &ground, .generator = &generator}
			);
		}

		/// Every spot the relief query keeps for `knower` from `from`, best first, the fallback left out.
		[[nodiscard]] std::vector<queries::QueryCandidate> spotsFromMemory(EntityID knower, glm::vec2 from, uint32_t seed) {
			const queries::QueryResult		   result = reliefQuery(knower, from, *twoRiverLand(), seed, nullptr, kDrawn - 1);
			std::vector<queries::QueryCandidate> spots;
			for (const queries::QueryCandidate& candidate : result.ranked) {
				if (!candidate.fallback) {
					spots.push_back(candidate);
				}
			}
			return spots;
		}

		/// The relief query's spot on the ground for `knower` from `from`; none when it falls back to where he stands.
		[[nodiscard]] std::optional<queries::QueryCandidate> spotFromMemory(EntityID knower, glm::vec2 from, uint32_t seed) {
			const queries::QueryResult result = reliefQuery(knower, from, *twoRiverLand(), seed);
			return result.target() == nullptr || result.target()->fallback ? std::nullopt : std::optional(*result.target());
		}

		// Asks from `from` with a memory holding only these piles and foods, kept on an entity of its own.
		[[nodiscard]] std::optional<queries::QueryCandidate>
		spotFrom(glm::vec2 from, uint32_t seed, const std::vector<glm::vec2>& wastes = {}, const std::vector<glm::vec2>& foods = {}) {
			return spotFromMemory(knowerOf(wastes, foods), from, seed);
		}

		/// An entity remembering only these piles and foods.
		[[nodiscard]] EntityID knowerOf(const std::vector<glm::vec2>& wastes, const std::vector<glm::vec2>& foods) {
			const EntityID knower = world->createEntity();
			world->addComponent<Memory>(knower, Memory{});
			for (const glm::vec2 waste : wastes) {
				addKnownWaste(knower, waste);
			}
			for (const glm::vec2 food : foods) {
				addKnownEntity(knower, food, kFoodDefId, assets::CapabilityType::Edible);
			}
			return knower;
		}

		void addKnownWaste(EntityID colonist, glm::vec2 at) { addKnownEntity(colonist, at, kBioPileDefId, assets::CapabilityType::Waste); }

		// Distance to water as the shore rule reads it.
		[[nodiscard]] static double waterDistanceMeters(glm::vec2 at) {
			return twoRiverLand()->metersToWater((kLanding + at).place(), 100.0, world::globe::GroundScope::Simulation);
		}

		// With `need` at 20 and no latrine known, the task he takes serves it at a spot drawn on the ground: within 20 m of
		// where he stands, off the shore, and not the fallback.
		void expectGroundSpot(EntityID colonist, std::string_view need) {
			addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
			setNeedValue(colonist, need, 20.0F);
			world->update(kTick);
			const Task* task = getTask(colonist);
			ASSERT_NE(task, nullptr);
			EXPECT_TRUE(running(colonist, need == "bladder" ? "human/relieve_bladder" : "human/relieve_bowels")) << need;
			const glm::vec2 spot = world::offset(kLanding, task->chain.stepTarget.position);
			EXPECT_LE(glm::distance(spot, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), 20.0F) << need;
			EXPECT_GT(waterDistanceMeters(spot), kSpotOffWaterMeters) << need;
			EXPECT_FALSE(task->reason.ends_with("(using ground)")) << need << ": " << task->reason;
		}

		/// He is to relieve himself more than 1.5 m off water, and may stop a reach short of the spot, on the water's side.
		static constexpr double kSpotOffWaterMeters = 1.5 + static_cast<double>(ActionSystem::kActionReachMeters);
		/// The seeds the spot tests ask over, and the points each draws.
		static constexpr uint32_t	 kSeeds = 32;
		static constexpr std::size_t kDrawn = 16;
		static constexpr uint32_t	 kBioPileDefId = 1005;
		static constexpr uint32_t	 kFoodDefId = 1006;
	};

	// Nothing known: a spot scores its distance alone, so the nearest point drawn is taken, and no point lies beyond 20 m.
	// Ready ground beyond every mover's mesh has no spot, though the band round the colonist is meshed.
	TEST_F(RelievingSpotTest, NothingKnownTakesTheNearestPointDrawnWithinTwentyMeters) {
		makeColonistBetweenRivers();
		for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
			const std::vector<queries::QueryCandidate> spots = spotsFromMemory(knowerOf({}, {}), kStart, seed);
			ASSERT_FALSE(spots.empty()) << seed;
			EXPECT_LE(spots.size(), kDrawn);
			for (const queries::QueryCandidate& spot : spots) {
				EXPECT_EQ(spot.kind(), queries::CandidateKind::Place);
				EXPECT_LE(spot.distance, 20.0F) << seed;
				EXPECT_LE(spots.front().distance, spot.distance) << seed;
				EXPECT_FLOAT_EQ(spot.score, -spot.distance) << seed;
			}
		}
		EXPECT_EQ(spotFrom({300.0F, 0.0F}, 1), std::nullopt);
	}

	// The north bank of the south river is noisy, so the probes are placed by the measured distance to water at x 0, 0.25 m
	// either side of the line, where many of the points drawn round him fall on the shore or in the river: wherever he
	// stops for a spot kept, within his reach of it, is more than 1.5 m from water.
	TEST_F(RelievingSpotTest, HeStopsMoreThanOneAndAHalfMetersOffWater) {
		makeColonistBetweenRivers();
		float shoreLine = 12.0F;
		while (shoreLine < kRiverY && waterDistanceMeters({0.0F, shoreLine}) >= kSpotOffWaterMeters) {
			shoreLine += 0.01F;
		}
		const glm::vec2 offShore{0.0F, shoreLine - 0.25F};
		const glm::vec2 onShore{0.0F, shoreLine + 0.25F};
		const double	offShoreMeters = waterDistanceMeters(offShore);
		const double	onShoreMeters = waterDistanceMeters(onShore);
		RecordProperty("offShoreWaterMm", static_cast<int>(offShoreMeters * 1000.0));
		RecordProperty("onShoreWaterMm", static_cast<int>(onShoreMeters * 1000.0));
		ASSERT_GT(offShoreMeters, kSpotOffWaterMeters + 0.1) << "the off-shore probe is too near the line";
		ASSERT_LT(onShoreMeters, kSpotOffWaterMeters - 0.1) << "the on-shore probe is too near the line";
		ASSERT_GT(onShoreMeters, 0.0) << "the on-shore probe is in the water";

		std::size_t kept = 0;
		for (const glm::vec2 probe : {offShore, onShore}) {
			for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
				for (const queries::QueryCandidate& spot : spotsFromMemory(knowerOf({}, {}), probe, seed)) {
					EXPECT_GT(waterDistanceMeters(world::offset(kLanding, spot.position)), kSpotOffWaterMeters) << seed << " at (" << world::offset(kLanding, spot.position).x << ", " << world::offset(kLanding, spot.position).y << ")";
					++kept;
				}
			}
		}
		EXPECT_GT(kept, 0U);
		EXPECT_LT(kept, 2 * kSeeds * kDrawn) << "some points fell by the water";
	}

	// A pile 6 m west: each seed's spot is no farther from the pile than the spot the same points give with no pile known,
	// and most are nearer. The pull is 10 on the pile, nothing from 8 m.
	TEST_F(RelievingSpotTest, AKnownPileDrawsTheSpotTowardIt) {
		makeColonistBetweenRivers();
		const glm::vec2 pile{-6.0F, 0.0F};
		uint32_t		nearer = 0;
		// Three in five are nearer over many draws, which few seeds would not show.
		constexpr uint32_t kManySeeds = 4 * kSeeds;
		for (uint32_t seed = 1; seed <= kManySeeds; ++seed) {
			const std::optional<queries::QueryCandidate> bare = spotFrom(kStart, seed);
			const std::optional<queries::QueryCandidate> drawn = spotFrom(kStart, seed, {pile});
			ASSERT_TRUE(bare.has_value() && drawn.has_value()) << seed;
			const float fromPile = glm::distance(world::offset(kLanding, drawn->position), pile);
			const float barefromPile = glm::distance(world::offset(kLanding, bare->position), pile);
			EXPECT_LE(fromPile, barefromPile + 1.0e-4F) << seed;
			EXPECT_NEAR(drawn->score, -drawn->distance + (10.0F * std::max(0.0F, 1.0F - (fromPile / 8.0F))), ecs::test::kPlaceRoundingMeters) << seed;
			nearer += fromPile < barefromPile ? 1U : 0U;
		}
		EXPECT_GT(nearer, kManySeeds / 2);
	}

	// The nearest pile is what counts, not how many: three piles on one point pull as one does, so every seed takes the
	// same spot.
	TEST_F(RelievingSpotTest, AHeapOfPilesPullsNoHarderThanOne) {
		makeColonistBetweenRivers();
		const glm::vec2 pile{-6.0F, 0.0F};
		const EntityID	heap = knowerOf({pile}, {});
		for (const uint32_t other : {kBioPileDefId + 10, kBioPileDefId + 11}) {
			addKnownEntity(heap, pile, other, assets::CapabilityType::Waste);
		}
		for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
			const std::optional<queries::QueryCandidate> one = spotFrom(kStart, seed, {pile});
			const std::optional<queries::QueryCandidate> three = spotFromMemory(heap, kStart, seed);
			ASSERT_TRUE(one.has_value() && three.has_value()) << seed;
			EXPECT_EQ(world::offset(kLanding, three->position), world::offset(kLanding, one->position)) << seed;
			EXPECT_EQ(three->score, one->score) << seed;
		}
	}

	// Food 5 m west pushes the spot away: each seed's spot is no nearer the food than the spot the same points give with no
	// food known. The push is a cost, not a ban: food where he stands removes none of the points drawn.
	TEST_F(RelievingSpotTest, KnownFoodPushesTheSpotAway) {
		makeColonistBetweenRivers();
		const glm::vec2 food{-5.0F, 0.0F};
		for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
			const std::optional<queries::QueryCandidate> bare = spotFrom(kStart, seed);
			const std::optional<queries::QueryCandidate> pushed = spotFrom(kStart, seed, {}, {food});
			ASSERT_TRUE(bare.has_value() && pushed.has_value()) << seed;
			const float fromFood = glm::distance(world::offset(kLanding, pushed->position), food);
			EXPECT_GE(fromFood + 1.0e-4F, glm::distance(world::offset(kLanding, bare->position), food)) << seed;
			EXPECT_NEAR(pushed->score, -pushed->distance - (20.0F * std::max(0.0F, 1.0F - (fromFood / 15.0F))), ecs::test::kPlaceRoundingMeters) << seed;
			EXPECT_EQ(spotsFromMemory(knowerOf({}, {kStart}), kStart, seed).size(), spotsFromMemory(knowerOf({}, {}), kStart, seed).size())
				<< seed;
		}
	}

	// A planned floor round him is the player's order: he goes off it.
	TEST_F(RelievingSpotTest, APlannedFloorIsPassedOver) {
		const auto colonist = makeColonistBetweenRivers();
		makeHuman(colonist);
		world->getSystem<AIDecisionSystem>().setConstructionWorld(&construction);
		const glm::ivec2 middle = glm::ivec2(kStart * 1000.0F);
		ASSERT_TRUE(construction
						.commitFoundation(
							construction::test::landingFrame(),
							{{middle.x - 8000, middle.y - 8000}, {middle.x + 8000, middle.y - 8000}, {middle.x + 8000, middle.y + 8000}, {middle.x - 8000, middle.y + 8000}},
							"Wood"
						)
						.ok());
		expectGroundSpot(colonist, "digestion");
		const glm::vec2 off = glm::abs(world::offset(kLanding, getTask(colonist)->chain.stepTarget.position) - kStart);
		EXPECT_GT(std::max(off.x, off.y), 8.0F);
	}

	// A known latrine 12 m east is taken over the ground by a pile 6 m west.
	TEST_F(RelievingSpotTest, KnownLatrineIsTakenBeforeTheGroundEvenFarther) {
		const auto colonist = makeColonistBetweenRivers();
		makeHuman(colonist);
		const glm::vec2 latrine = kStart + glm::vec2(12.0F, 0.0F);
		addKnownWaste(colonist, kStart + glm::vec2(-6.0F, 0.0F));
		addKnownEntity(colonist, latrine, kToiletDefId, assets::CapabilityType::Toilet);
		expectNeedTarget(colonist, "bladder", latrine);
	}

	// Latrines are taken nearest first, wherever the water and the piles are, the place facts reading 0 on a thing: a
	// latrine 0.25 m inside the shore line against one farther on dry ground, then a near latrine against a far one ringed
	// by bio piles.
	TEST_F(RelievingSpotTest, TheNearestLatrineIsTakenWhateverTheShoreAndThePiles) {
		makeColonistBetweenRivers();
		float shoreLine = 12.0F;
		while (shoreLine < kRiverY && waterDistanceMeters({0.0F, shoreLine}) >= 1.5) {
			shoreLine += 0.01F;
		}
		const glm::vec2 onShore{0.0F, shoreLine + 0.25F};
		const auto		latrineFrom = [&](const std::vector<glm::vec2>& latrines, const std::vector<glm::vec2>& wastes) {
			 const EntityID knower = knowerOf(wastes, {});
			 for (const glm::vec2 latrine : latrines) {
				 addKnownEntity(knower, latrine, kToiletDefId, assets::CapabilityType::Toilet);
			 }
			 const queries::QueryResult result = reliefQuery(knower, kStart, *twoRiverLand(), 1);
			 EXPECT_EQ(result.outcome, queries::QueryOutcome::Found);
			 EXPECT_NE(result.target(), nullptr);
			 if (result.target() == nullptr) {
				 return kStart;
			 }
			 EXPECT_EQ(result.target()->kind(), queries::CandidateKind::Thing);
			 return world::offset(kLanding, result.target()->position);
		};
		ASSERT_LT(glm::length(onShore - kStart), 18.0F);
		EXPECT_TRUE(isNear(latrineFrom({onShore, {18.0F, 0.0F}}, {}), onShore));
		const std::vector<glm::vec2> ring = {{-10.0F, 1.0F}, {-10.0F, 1.5F}, {-10.0F, 0.5F}, {-10.5F, 1.0F}, {-9.5F, 1.0F}, {-10.0F, 2.0F}};
		EXPECT_TRUE(isNear(latrineFrom({{6.0F, 0.0F}, {-10.0F, 0.0F}}, ring), glm::vec2(6.0F, 0.0F)));
	}

	// With no latrine known, Bladder and Digestion each go to a spot drawn on the ground.
	TEST_F(RelievingSpotTest, NoLatrineGoesToASpotDrawnOnTheGround) {
		const auto colonist = makeColonistBetweenRivers();
		makeHuman(colonist);
		addKnownWaste(colonist, kStart + glm::vec2(-6.0F, 0.0F));
		for (const std::string_view need : {"bladder", "digestion"}) {
			getTask(colonist)->clear();
			satisfyAllNeeds(*getNeeds(colonist));
			ecs::setPosition(*world, colonist, kLanding + kStart);
			expectGroundSpot(colonist, need);
		}
	}

	// The best spot had a route that failed (a verdict on it): the query passes it over, as it passes over every target
	// with a verdict, and takes the next best of the same points. A real failed route can't be staged on open land, so the
	// verdict is written by hand; its key mirrors verdictKey(0, spot) in AIDecisionSystem.cpp.
	TEST_F(RelievingSpotTest, SpotWhoseRouteFailedIsPassedOverForTheNextSpot) {
		makeColonistBetweenRivers();
		const EntityID knower = knowerOf({kStart + glm::vec2(-6.0F, 0.0F)}, {});
		const std::vector<queries::QueryCandidate> spots = spotsFromMemory(knower, kStart, 7);
		ASSERT_GE(spots.size(), 2U);
		SourceReachMemo reach;
		reach.recordVerdict(
			ecs::placeKey(spots[0].position, 0),
			{.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = world->getComponent<Memory>(knower)->beliefVersion},
			0
		);
		const queries::QueryResult passedOver = reliefQuery(knower, kStart, *twoRiverLand(), 7, &reach);
		ASSERT_EQ(passedOver.outcome, queries::QueryOutcome::Found);
		ASSERT_NE(passedOver.target(), nullptr);
		EXPECT_FALSE(passedOver.target()->fallback);
		EXPECT_EQ(world::offset(kLanding, passedOver.target()->position), world::offset(kLanding, spots[1].position));
	}

	// No latrine and no spot (no chunk is ready, so nothing is meshed): relieve where he stands, which reads "(using ground)".
	TEST_F(RelievingSpotTest, NoSpotFallsBackToWhereTheColonistStands) {
		withholdChunks();
		world->getSystem<AIDecisionSystem>().setGround(&unmade->keeper());
		const glm::vec2 standing{4.0F, -2.0F};
		const auto		colonist = createHuman(standing);
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownWaste(colonist, standing + glm::vec2(-6.0F, 0.0F));
		const queries::QueryResult noSpot = reliefQuery(colonist, standing, unmade->keeper(), 1);
		ASSERT_NE(noSpot.target(), nullptr);
		ASSERT_TRUE(noSpot.target()->fallback) << "no spot on the ground";
		expectNeedTarget(colonist, "bladder", standing);
		EXPECT_EQ(getTask(colonist)->reason, "Bladder at 20% (using ground)");
	}

	// A query's wait reads where the creature stands as the component it stands on (no place rows, no distance
	// bound), and the mesh's connectivity only when a candidate was passed over as not joined: water taken by an
	// eater waits across a connectivity change, water across the river does not, and stepping onto that bank ends
	// the wait.
	TEST_F(AIDecisionRiverTest, AQueryWaitReadsTheComponentAndTheEpochOnlyWhenReachMattered) {
		const assets::EntryLibrary library = queries::test_entries::loadQueryEntries(
			R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)"
		);
		const conditions::RowConditions rowConditions = ecs::testing::rowConditionsOf(library);
		queries::QueryEvaluator			evaluator(library, assets::AssetRegistry::Get(), {}, rowConditions);
		makeColonistBetweenRivers();
		const auto drinkable = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Drinkable));

		World	   claimWorld;
		ClaimIndex claims;
		const EntityID eaterEntity = claimWorld.createEntity();
		Task& eater = claimWorld.addComponent<Task>(eaterEntity);
		eater.chain.depth = 1;
		eater.chain.needs = testing::shippedNeeds().bitOf("thirst");
		eater.instanceId = 1;
		eater.priorityTier = rungNamed("critical_need");
		ASSERT_TRUE(eater.claims.push(Claim::use(placeKey(kLanding + kReachable, kWaterDefId))));
		claims.rebuild(claimWorld);

		Memory taken;
		taken.rememberWorldEntity(kLanding + kReachable, kWaterDefId, drinkable);
		Memory across;
		across.rememberWorldEntity(kLanding + southBank(0.0F), kWaterDefId, drinkable);
		const queries::QueryWorld on{.navigation = nav, .ground = twoRiverLand(), .claims = &claims};
		queries::QueryRequest	  forTaken{
				.query = library.findQuery("test/water"),
				.creature = 70,
				.position = kLanding + kStart,
				.memory = &taken,
				.claims = {
					.kinds = static_cast<uint8_t>(1U << static_cast<unsigned>(assets::ClaimKind::Use)),
					.needs = testing::shippedNeeds().bitOf("thirst"),
					.tier = rungNamed("ordinary_need")
			}
		};
		queries::QueryRequest forAcross{.query = library.findQuery("test/water"), .creature = 71, .position = kLanding + kStart, .memory = &across};

		const queries::QueryResult claimed = evaluator.evaluate(forTaken, on);
		EXPECT_EQ(claimed.outcome, queries::QueryOutcome::AllPassedOver);
		EXPECT_EQ(claimed.waitingOnReason, queries::PassOverReason::Claimed);
		const queries::QueryResult unreachable = evaluator.evaluate(forAcross, on);
		EXPECT_EQ(unreachable.outcome, queries::QueryOutcome::AllPassedOver);
		EXPECT_EQ(unreachable.waitingOnReason, queries::PassOverReason::Unreachable);
		forTaken.position = kLanding + (kStart + glm::vec2(5.0F, 3.0F));
		forAcross.position = kLanding + (kStart + glm::vec2(5.0F, 3.0F));
		EXPECT_TRUE(evaluator.evaluate(forTaken, on).fromWait) << "the same component";
		EXPECT_TRUE(evaluator.evaluate(forAcross, on).fromWait) << "the same component";

		// Another mover's ground lands, which moves the mesh's connectivity epoch.
		const std::uint64_t epoch = nav->connectivityEpoch();
		createColonist({300.0F, 0.0F});
		nav->finishPendingBuilds();
		ASSERT_NE(nav->connectivityEpoch(), epoch);
		EXPECT_TRUE(evaluator.evaluate(forTaken, on).fromWait) << "nothing it passed over was for reach";
		EXPECT_FALSE(evaluator.evaluate(forAcross, on).fromWait) << "it passed over water it could not reach";

		ASSERT_TRUE(evaluator.evaluate(forAcross, on).fromWait);
		forAcross.position = kLanding + southBank(2.0F);
		const queries::QueryResult onTheBank = evaluator.evaluate(forAcross, on);
		EXPECT_FALSE(onTheBank.fromWait);
		EXPECT_EQ(onTheBank.outcome, queries::QueryOutcome::Found);
	}

	// A reachable bed is taken before the ground he stands on, though it is 12 m off and the ground 0.
	TEST_F(AIDecisionRiverTest, ReachableBedIsTakenBeforeTheGround) {
		const auto colonist = makeColonistBetweenRivers();
		makeHuman(colonist);
		const glm::vec2 bed = kStart + glm::vec2(12.0F, 0.0F);
		addKnownEntity(colonist, bed, kBedDefId, assets::CapabilityType::Sleepable);
		expectNeedTarget(colonist, "energy", bed);
	}

	// Every known food source out of reach: the colonist has nothing it can eat, so Hunger is NoSource.
	TEST_F(AIDecisionRiverTest, HungerHasNoSourceWhenEveryKnownFoodIsUnreachable) {
		const uint32_t berryBushId = registerBerryBush(assets::AssetRegistry::Get());
		const auto	   colonist = makeColonistBetweenRivers();
		setNeedValue(colonist, "hunger", 40.0F);
		addKnownEntity(colonist, southBank(0.0F), berryBushId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, northBank(0.0F), berryBushId, assets::CapabilityType::Harvestable);

		world->update(kTick);

		auto* trace = getTrace(colonist);
		ASSERT_NE(trace, nullptr);
		const auto* hunger = findOption(*trace, isHungerNeedOption);
		ASSERT_NE(hunger, nullptr);
		EXPECT_EQ(hunger->status, OptionStatus::NoSource);
		const auto* gather = gatherFoodOption(*trace);
		ASSERT_NE(gather, nullptr);
		EXPECT_EQ(gather->status, OptionStatus::NoSource);
	}

	// One cut's nearest tree is across the river and its next is on his side, farther than the one tree of
	// another cut in the same tier. One decision passes the first cut over the far bank to its near tree,
	// which now ranks below the other cut's tree: that tree is chosen, and the first cut shows its near
	// tree, not NoSource. Without the other cut's tree the same decision takes the near tree.
	TEST_F(AIDecisionRiverTest, CutFallsBackPastAnUnreachableTreeInOneDecision) {
		auto&		   registry = assets::AssetRegistry::Get();
		const auto [oakId, woodId] = registerHarvestableYielding(registry, "Flora_RiverOak", "RiverWood");
		const uint32_t bushId = registerHarvestableYielding(registry, "Flora_RiverBush", "RiverStick").harvestableId;
		// Both storage containers where he stands, so each trip is twice the tree's distance: 48, 50, and 56 m.
		const uint64_t	woodGoal = makeStockingHarvest(kStart, "RiverWood");
		const uint64_t	stickGoal = makeStockingHarvest(kStart, "RiverStick");
		const glm::vec2 across = southBank(0.0F);
		const glm::vec2 stickBush{25.0F, 0.0F};
		const glm::vec2 nearOak{-28.0F, 0.0F};
		const auto		colonist = makeColonistBetweenRivers();
		addKnownEntity(colonist, across, oakId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, nearOak, oakId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, stickBush, bushId, assets::CapabilityType::Harvestable);

		world->update(kTick);

		EXPECT_EQ(
			sourceKeys(colonist, woodGoal, "cut_for_goal", woodId),
			(std::vector<PlaceKey>{placeKey(kLanding + across, oakId), placeKey(kLanding + nearOak, oakId)})
		) << "the far bank ranks first";
		const auto* selected = getTrace(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_EQ(selected->chainGoalId, stickGoal);
		ASSERT_TRUE(running(colonist, "cut_and_carry_in"));
		EXPECT_EQ(std::get<PlaceKey>(getTask(colonist)->chain.source.identity), placeKey(kLanding + stickBush, bushId))
			<< "the other cut's tree outranks the near oak";
		const auto* wood = findOption(*getTrace(colonist), [&](const EvaluatedOption& o) {
			return onChain(o, "cut_and_carry_in") && o.chainGoalId == woodGoal;
		});
		ASSERT_NE(wood, nullptr);
		EXPECT_EQ(wood->status, OptionStatus::Available);
		ASSERT_TRUE(wood->targetPosition.has_value());
		EXPECT_TRUE(isNear(*wood->targetPosition, nearOak)) << "the cut fell back past the far bank";

		world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding + stickBush, bushId);
		getTask(colonist)->clear();
		ecs::setPosition(*world, colonist, kLanding + kStart);
		world->update(kTick);

		selected = getTrace(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_EQ(selected->chainGoalId, woodGoal);
		ASSERT_TRUE(running(colonist, "cut_and_carry_in"));
		EXPECT_EQ(std::get<PlaceKey>(getTask(colonist)->chain.source.identity), placeKey(kLanding + nearOak, oakId))
			<< "the near oak, in the same decision as the far bank failed";
	}

	// A cut's best-ranked tree is across the river and its only other tree is regrowing. The option runs
	// out of trees and reads Regrowing, naming the regrowing tree, not the one across.
	TEST_F(AIDecisionRiverTest, ExhaustedCutNamesItsRegrowingTree) {
		const auto [oakId, woodId] = registerHarvestableYielding(assets::AssetRegistry::Get(), "Flora_RegrowOak", "RegrowWood");
		const uint64_t woodGoal = makeStockingHarvest(kStart, "RegrowWood");
		const glm::vec2 across = southBank(0.0F);
		const glm::vec2 regrowingOak{-28.0F, 0.0F};
		world->getSystem<AIDecisionSystem>().setSourceRegrowthCallback([&](uint32_t /*defNameId*/, world::WorldPoint point, double /*now*/) {
			const glm::vec2 at = world::offset(kLanding, point);
			return isNear(at, regrowingOak) ? std::optional<double>{1000.0} : std::nullopt;
		});
		const auto colonist = makeColonistBetweenRivers();
		addKnownEntity(colonist, across, oakId, assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, regrowingOak, oakId, assets::CapabilityType::Harvestable);

		world->update(kTick);

		EXPECT_EQ(
			sourceKeys(colonist, woodGoal, "cut_for_goal", woodId),
			(std::vector<PlaceKey>{placeKey(kLanding + across, oakId), placeKey(kLanding + regrowingOak, oakId)})
		) << "the far bank ranks first";
		const auto* wood = findOption(*getTrace(colonist), [&](const EvaluatedOption& o) {
			return onChain(o, "cut_and_carry_in") && o.chainGoalId == woodGoal;
		});
		ASSERT_NE(wood, nullptr);
		EXPECT_EQ(wood->status, OptionStatus::Regrowing);
		// The row names the tree it waits on by its definition, as the player reads it.
		EXPECT_EQ(wood->targetDefNameId, std::optional<uint32_t>{oakId}) << "the row names the tree it waits on";
		EXPECT_EQ(describeOption(*world, *wood), "Cutting Flora_RegrowOak for RegrowWood (regrowing)");
	}

	// What a craft could be made of leaves out goods across the river, though nobody has yet looked for a way to them, and
	// though somebody over there could pick them up or has them in their pack. What a bench over there waits for comes out
	// of those and holds nothing back here.
	TEST_F(AIDecisionRiverTest, ACraftCountsNoGoodsAcrossTheRiver) {
		auto& registry = assets::AssetRegistry::Get();
		registerStorageDef(registry, "StorageContainer");
		const uint32_t	wood = registerPullItem(registry, "Wood");
		const uint32_t	containerDefId = registry.getDefNameId("StorageContainer");
		const glm::vec2 across = northBank(0.0F);
		makeStorageContainer(across, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/4);
		const auto colonist = makeColonistBetweenRivers();
		addKnownEntity(colonist, across, containerDefId, assets::CapabilityType::Storage);
		const EntityID station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + kStart);
		world->addComponent<WorkQueue>(station);
		world->addComponent<Inventory>(station, Inventory::createForStorage());
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_Shelf";
		recipe.inputs = {{"Wood", 4}};
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const auto& shelf = *assets::RecipeRegistry::Get().getRecipe("Recipe_Shelf");

		EXPECT_FALSE(CraftMaterials(*world).enough(station, shelf, wood));
		EXPECT_TRUE(CraftMaterials(*world).enoughOnceReached(station, shelf, wood));

		const auto neighbour = makeColonistBetweenRivers();
		ecs::setPosition(*world, neighbour, kLanding + northBank(2.0F));
		EXPECT_FALSE(CraftMaterials(*world).enough(station, shelf, wood)) << "in reach of somebody who can't get to the bench";
		addItem(*world->getComponent<Inventory>(neighbour), "Wood", 4);
		EXPECT_FALSE(CraftMaterials(*world).enough(station, shelf, wood)) << "in the pack of somebody who can't";

		makeStorageContainer(kReachable, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/4);
		addKnownEntity(colonist, kReachable, containerDefId, assets::CapabilityType::Storage);
		EXPECT_TRUE(CraftMaterials(*world).enough(station, shelf, wood));

		const EntityID theirs = world->createEntity();
		ecs::setPosition(*world, theirs, kLanding + northBank(-3.0F));
		world->addComponent<WorkQueue>(theirs).addJob("Recipe_Shelf", 1);
		world->addComponent<Inventory>(theirs, Inventory::createForStorage());
		CraftMaterials materials(*world);
		EXPECT_TRUE(materials.enough(station, shelf, wood)) << "their bench has goods of its own";
		EXPECT_TRUE(materials.enough(theirs, shelf, wood));
	}

	// A high storage container pulls from two low storage containers, the better-ranked one across the river. The one pull option
	// falls back to the storage container on his side, which is chosen in the same decision.
	TEST_F(AIDecisionRiverTest, PullFallsBackPastAnUnreachableStorageContainerInOneDecision) {
		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t woodId = registerPullItem(registry, "Wood");
		registerStorageDef(registry, "StorageContainer");
		const uint32_t	containerDefId = registry.getDefNameId("StorageContainer");
		const glm::vec2 across = southBank(0.0F);
		makeStorageContainer(across, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/10);
		const EntityID	nearStorageContainer = makeStorageContainer(kReachable, "StorageContainer", "Wood", ecs::StoragePriority::Low, /*qty=*/10);
		const EntityID	highStorageContainer = makeStorageContainer(kStart, "StorageContainer", "Wood", ecs::StoragePriority::High);
		const uint64_t	goalId = makeUmbrellaGoal(highStorageContainer, kStart, woodId);
		const auto		colonist = makeColonistBetweenRivers();
		addKnownEntity(colonist, across, containerDefId, assets::CapabilityType::Storage);
		addKnownEntity(colonist, kReachable, containerDefId, assets::CapabilityType::Storage);
		addKnownEntity(colonist, kStart, containerDefId, assets::CapabilityType::Storage);

		world->update(kTick);

		// The pull's query weighs the whole trip, there and back to the destination where he stands.
		ASSERT_LT(glm::distance(kStart, across), glm::distance(kStart, kReachable)) << "the storage container across ranks first";
		const auto& options = getTrace(colonist)->options;
		EXPECT_EQ(std::count_if(options.begin(), options.end(), [](const EvaluatedOption& o) { return onChain(o, "haul_from_container"); }), 1);
		const auto* selected = getTrace(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_EQ(selected->chainGoalId, goalId);
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		EXPECT_EQ(getTask(colonist)->chain.source.entity(), nearStorageContainer)
			<< "the storage container on his side, in the decision the far one failed";
	}

	// A berry bush in a room whose walls the colonist knows is out of reach (a known wall blocks unless the
	// colonist also knows a door through it), so the memo holds "unreachable" for it. These pin the two
	// ways that verdict has to be dropped, or the colonist goes without food it could now reach: its
	// region's mesh swapping in without the room's near wall, and the colonist learning of a door in it.
	class AIDecisionWallTest : public AIDecisionFirstMeshTest {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			const std::filesystem::path root = test_support::repoRoot();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((root / "assets" / "config" / "construction").string()));
			AIDecisionFirstMeshTest::SetUp();
		}

		void TearDown() override {
			AIDecisionFirstMeshTest::TearDown();
			assets::ConstructionRegistry::Get().clear();
		}

		// A room of built walls round the bush, x 6 to 10 m and y -2 to 2 m, its west wall (wallSegment)
		// facing the colonist, who knows every segment of it and the bush, hungry with an empty pack, and
		// the mesh built with the room in it.
		EntityID makeHungryColonistOutsideRoom(bool withDoor) {
			const std::array<geometry::Vec2i64, 4>	   corners{{{6000, -2000}, {10000, -2000}, {10000, 2000}, {6000, 2000}}};
			const std::vector<construction::SegmentId> walls = buildWalls(corners, true);
			wallSegment										 = walls.back();
			farWall											 = walls[1];
			if (withDoor) {
				door = construction.addOpening(wallSegment, 0.5F, "Door", "Wood", "Regular");
				EXPECT_NE(door, construction::kInvalidOpening);
				EXPECT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
			}

			// The bush's definition is registered before the Human wires the chains, whose queries read it then.
			const uint32_t bush		= registerBerryBush(assets::AssetRegistry::Get());
			const auto	   colonist = createHuman(kStart);
			satisfyAllNeeds(*getNeeds(colonist));
			setNeedValue(colonist, "hunger", 40.0F);
			auto* memory = world->getComponent<Memory>(colonist);
			for (const auto id : walls) {
				memory->rememberSegment(static_cast<std::uint64_t>(id));
			}
			addKnownEntity(colonist, kBush, bush, assets::CapabilityType::Harvestable);

			nav->finishPendingBuilds();
			EXPECT_TRUE(nav->hasMesh()) << "navmesh never built";
			EXPECT_FALSE(canReachBush(colonist)) << "the bush in the known room must start out unreachable";
			return colonist;
		}

		[[nodiscard]] bool canReachBush(EntityID colonist) {
			const auto*						  memory = world->getComponent<Memory>(colonist);
			const geometry::nav::BeliefFilter belief{&memory->knownSegments, &memory->knownOpenings};
			return routesTo(*nav, world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), kBush, belief);
		}

		[[nodiscard]] OptionStatus hungerStatus(EntityID colonist) {
			const auto* hunger = findOption(*getTrace(colonist), isHungerNeedOption);
			return hunger != nullptr ? hunger->status : OptionStatus::Satisfied;
		}

		// Runs updates until the walled-in bush has no source for Hunger: its route found no known way and
		// the verdict holds. True within kTicksAfterMesh ticks.
		[[nodiscard]] bool bushHeldSealedWithin(EntityID colonist) {
			for (int i = 0; i < kTicksAfterMesh; ++i) {
				world->update(kTick);
				if (hungerStatus(colonist) == OptionStatus::NoSource) {
					return true;
				}
			}
			return false;
		}

		// Runs decisions until Hunger is the chosen task, for at most `ticks` ticks.
		[[nodiscard]] bool hungerSelectedWithin(EntityID colonist, int ticks = kTicksAfterMesh) {
			for (int i = 0; i < ticks; ++i) {
				world->update(kTick);
				if (hungerStatus(colonist) == OptionStatus::Selected) {
					return true;
				}
			}
			return false;
		}

		// An opening of `type` not yet built at the middle of `segment`, with its site entity where the drawing
		// tool puts it, the opening's centre on the wall's centreline, waiting on 3 Wood; the construction pass
		// and actions running, and the shipped work entries offered. The site.
		EntityID addOpeningSite(construction::SegmentId segment, glm::vec2 at, const char* type = "Door") {
			world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			wireShippedChains();
			world->registerSystem<ConstructionSystem>().setConstructionWorld(&construction);
			assets::AssetDefinition wood;
			wood.defName				   = "Wood";
			wood.label					   = "Wood";
			wood.handsRequired			   = 1;
			wood.category				   = assets::ItemCategory::RawMaterial;
			wood.capabilities.carryable	   = assets::CarryableCapability{1};
			wood.itemProperties			   = assets::ItemProperties{};
			wood.itemProperties->stackSize = 40;
			wood.itemProperties->massKg	   = 1.0F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(wood));
			const construction::OpeningId opening = construction.addOpening(segment, 0.5F, type, "Wood", "Regular");
			EXPECT_NE(opening, construction::kInvalidOpening);
			const EntityID site = world->createEntity();
			ecs::setPosition(*world, site, kLanding + at);
			world->addComponent<Structure>(site, Structure{StructureKind::Opening, static_cast<uint64_t>(opening)});
			StructureBlueprint blueprint;
			blueprint.phase		= StructureBlueprint::BuildPhase::AwaitingMaterials;
			blueprint.required	= {{"Wood", 3}};
			blueprint.workTotal = 20.0F;
			world->addComponent<StructureBlueprint>(site, std::move(blueprint));
			return site;
		}

		// A builder at `at` with the opening's Wood in his pack, his needs met.
		EntityID addBuilderWithWood(glm::vec2 at) {
			const auto colonist = addBuilder(at);
			addItem(*world->getComponent<Inventory>(colonist), "Wood", 3);
			return colonist;
		}

		// A colonist at `at` who builds, his needs met.
		EntityID addBuilder(glm::vec2 at) {
			const auto colonist = createColonist(at);
			world->addComponent<Action>(colonist, Action{});
			satisfyAllNeeds(*getNeeds(colonist));
			Skills skills;
			skills.setLevel("Construction", 5.0F);
			world->addComponent<Skills>(colonist, std::move(skills));
			return colonist;
		}

		/// The points he set off for, the routes that found no known way (each noted by recordShutIn), and the times he held,
		/// as he idles for `ticks` or until `until`. A hold is kHoldUpdates updates in a row without a task, at 60 a second: a
		/// decision with no option holds for 30, and between two strolls he has none for one.
		static constexpr int kHoldUpdates = 10;
		struct Strolls {
			std::vector<glm::vec2> walked;
			int					   failed = 0;
			int					   holds = 0;
			int					   refused = 0;	 ///< routes of any kind that found no known way
			int					   standing = 0; ///< updates he did not move in, with a task or without
		};
		[[nodiscard]] Strolls strollsOver(EntityID colonist, int ticks, float tick = kTick, const std::function<bool()>& until = [] { return false; }) {
			Strolls	   strolls;
			const auto lastFailedAt = [&] {
				const auto& shutIn = world->getComponent<SourceReachMemo>(colonist)->lastShutIn();
				return shutIn.has_value() ? std::optional(shutIn->tick) : std::nullopt;
			};
			const auto refusedTask = [&] {
				const Task& task = *getTask(colonist);
				return task.navState == NavState::CantFindWayTo ? std::optional(task.instanceId) : std::nullopt;
			};
			int withoutTask = 0;
			for (int i = 0; i < ticks && !until(); ++i) {
				const std::optional<std::uint64_t> before = lastFailedAt();
				const auto						   refusedBefore = refusedTask();
				const world::WorldPoint			   stoodAt = world->getComponent<ecs::Location>(colonist)->point;
				world->update(tick);
				const Task& task = *getTask(colonist);
				strolls.refused += refusedTask().has_value() && refusedTask() != refusedBefore ? 1 : 0;
				strolls.standing += world->getComponent<ecs::Location>(colonist)->point == stoodAt ? 1 : 0;
				withoutTask = task.isActive() ? 0 : withoutTask + 1;
				strolls.holds += withoutTask == kHoldUpdates ? 1 : 0;
				strolls.failed += lastFailedAt() != before ? 1 : 0;
				if (wandering(colonist) && followingRoute(colonist)) {
					const glm::vec2 to = world::offset(kLanding, task.chain.stepTarget.position);
					if (strolls.walked.empty() || strolls.walked.back() != to) {
						strolls.walked.push_back(to);
					}
				}
			}
			return strolls;
		}

		/// The walls of a 5 m room round the landing.
		std::vector<construction::SegmentId> buildRoom() {
			return buildWalls(std::array<geometry::Vec2i64, 4>{{{-2500, -2500}, {2500, -2500}, {2500, 2500}, {-2500, 2500}}}, true);
		}

		/// He knows the `count` ripe bushes of `bush` nearest the room of buildRoom, 1.5 m apart on the ground outside it, or
		/// with none given, as many shores.
		void knowSourcesOutside(EntityID colonist, std::optional<uint32_t> bush, std::size_t count) {
			constexpr int		   kAcross = 10;
			constexpr float		   kApart = 1.5F;
			std::vector<glm::vec2> places;
			for (int x = -kAcross; x <= kAcross; ++x) {
				for (int y = -kAcross; y <= kAcross; ++y) {
					if (std::max(std::abs(x), std::abs(y)) > 2) {
						places.push_back(kApart * glm::vec2{static_cast<float>(x), static_cast<float>(y)});
					}
				}
			}
			ASSERT_GE(places.size(), count);
			std::ranges::stable_sort(places, {}, [](glm::vec2 place) { return glm::length(place); });
			places.resize(count);
			for (const glm::vec2 place : places) {
				ASSERT_TRUE(nav->connected(kLanding, kLanding + place)) << "test setup: walls read open to the ground's labels";
				if (bush.has_value()) {
					addKnownEntity(colonist, place, *bush, assets::CapabilityType::Harvestable);
				} else {
					addKnownShore(colonist, place);
				}
			}
		}

		/// Four built walls in a square, `half` metres to each side of `middle`.
		std::vector<construction::SegmentId> buildSquare(glm::vec2 middle, float half) {
			const auto toMm = [](float meters) { return static_cast<std::int64_t>(std::lround(meters * 1000.0F)); };
			const geometry::Vec2i64 low{toMm(middle.x - half), toMm(middle.y - half)};
			const geometry::Vec2i64 high{toMm(middle.x + half), toMm(middle.y + half)};
			return buildWalls(std::array<geometry::Vec2i64, 4>{{low, {high.x, low.y}, high, {low.x, high.y}}}, true);
		}

		/// A human at `at` with every need met and an empty pack, who knows `walls`: to gather food is what he does first.
		EntityID addIdleHuman(glm::vec2 at, const std::vector<construction::SegmentId>& walls) {
			const EntityID colonist = createHuman(at);
			satisfyAllNeeds(*getNeeds(colonist));
			rememberWalls(colonist, walls);
			nav->finishPendingBuilds();
			return colonist;
		}

		[[nodiscard]] bool walksToTheBushAt(EntityID colonist, glm::vec2 at) {
			return followingRoute(colonist) &&
				   world::distanceMeters(getTask(colonist)->chain.stepTarget.position, kLanding + at) < 0.01;
		}

		/// Whether he is known to be shut in, which only a walk over his own ground tells.
		[[nodiscard]] bool knownShutIn(EntityID colonist) {
			const auto& ground = world->getComponent<SourceReachMemo>(colonist)->hisGround();
			return ground.has_value() && ground->extent.has_value();
		}

		/// The built wall `wall`, its middle at `at`, ordered down; it leaves the construction world once it is.
		EntityID orderWallDown(construction::SegmentId wall, glm::vec2 at) {
			const EntityID site = world->createEntity();
			ecs::setPosition(*world, site, kLanding + at);
			world->addComponent<Structure>(site, Structure{StructureKind::Wall, static_cast<uint64_t>(wall)});
			StructureBlueprint blueprint;
			blueprint.phase		  = StructureBlueprint::BuildPhase::Complete;
			blueprint.workTotal	  = 20.0F;
			blueprint.workDone	  = 20.0F;
			blueprint.demolishing = true;
			world->addComponent<StructureBlueprint>(site, std::move(blueprint));
			world->getSystem<ActionSystem>().setStructureDeconstructedCallback([this, wall](EntityID entity) {
				EXPECT_TRUE(construction.removeSegment(wall));
				world->destroyEntity(entity);
			});
			return site;
		}

		void rememberWalls(EntityID colonist, const std::vector<construction::SegmentId>& walls) {
			for (const auto id : walls) {
				world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(id));
			}
		}

		// Runs updates until `site` has work on it, at most 3000; whether any route of his failed meanwhile.
		// `onTick` runs after each update.
		[[nodiscard]] bool routeFailedBeforeWorked(EntityID colonist, EntityID site, const std::function<void()>& onTick = {}) {
			bool failed = false;
			for (int i = 0; i < 3000 && world->getComponent<StructureBlueprint>(site)->workDone <= 0.0F; ++i) {
				world->update(kTick);
				failed = failed || getTask(colonist)->navState == NavState::CantFindWayTo;
				if (onTick) {
					onTick();
				}
			}
			return failed;
		}

		// An opening of `type` not yet built in a wall across x = 8 m he knows, supplied from his pack and
		// built from his side of the wall, with no route failing. It catches a target on a wall face taken
		// for clear ground and routed to as it is: no route ends inside the wall.
		void expectSuppliedAndBuiltFromBeside(const char* type) {
			const std::array<geometry::Vec2i64, 2>	   ends{{{8000, -4000}, {8000, 4000}}};
			const std::vector<construction::SegmentId> walls = buildWalls(ends, false);
			const glm::vec2							   openingAt{8.0F, 0.0F};
			const EntityID							   site		= addOpeningSite(walls.front(), openingAt, type);
			const EntityID							   colonist = addBuilderWithWood(kStart);
			rememberWalls(colonist, walls);
			nav->finishPendingBuilds();
			ASSERT_FALSE(routesTo(*nav, kStart, openingAt)) << "no route ends inside the wall";

			EXPECT_FALSE(routeFailedBeforeWorked(colonist, site)) << type << ": a route to it failed";
			const StructureBlueprint& built = *world->getComponent<StructureBlueprint>(site);
			EXPECT_TRUE(built.materialsComplete()) << type << ": the Wood never reached it";
			EXPECT_GT(built.workDone, 0.0F) << type << ": never worked";
			const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			EXPECT_LT(at.x, openingAt.x) << type << ": worked from his side of the wall";
			EXPECT_LT(glm::distance(at, openingAt), 1.0F) << type << ": worked from beside it";
		}

		/// He walks goods he carries in: a work chain's carry-in.
		bool carryingIn(EntityID colonist) {
			const Task& task = *getTask(colonist);
			return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.goal.carried;
		}

		// A door not yet built across x = 8 m, a colonist west of it carrying its Wood and heading for the
		// stand point west of it; then a wall is built so close beside that point that he cannot stand there.
		// The site and the colonist.
		std::pair<EntityID, EntityID> headForTheWestOfADoor() {
			const std::array<geometry::Vec2i64, 2>	   ends{{{8000, -4000}, {8000, 4000}}};
			const std::vector<construction::SegmentId> walls = buildWalls(ends, false);
			const EntityID							   site		= addOpeningSite(walls.front(), kDoorAt);
			const EntityID							   colonist = addBuilderWithWood(kStart);
			rememberWalls(colonist, walls);
			nav->finishPendingBuilds();
			for (int i = 0; i < 10 * kTicksAfterMesh; ++i) {
				world->update(kTick);
				if (carryingIn(colonist) && followingRoute(colonist)) {
					break;
				}
			}
			EXPECT_TRUE(carryingIn(colonist) && followingRoute(colonist)) << "test setup: he sets off with the Wood";
			EXPECT_LT(world::offset(kLanding, getTask(colonist)->targetPosition).x, kDoorAt.x) << "test setup: to the west of the door";
			return {site, colonist};
		}

		// A built door across x = 8 m ordered demolished, and a builder at `builderAt` who knows it and its wall.
		struct OrderedDoor {
			construction::OpeningId opening = construction::kInvalidOpening;
			EntityID				site = kInvalidEntity;
			EntityID				colonist = kInvalidEntity;
		};
		OrderedDoor orderDoorDemolished(glm::vec2 builderAt = kStart) {
			const std::array<geometry::Vec2i64, 2>	   ends{{{8000, -4000}, {8000, 4000}}};
			const std::vector<construction::SegmentId> walls = buildWalls(ends, false);
			OrderedDoor								   order;
			order.opening = construction.addOpening(walls.front(), 0.5F, "Door", "Wood", "Regular");
			EXPECT_NE(order.opening, construction::kInvalidOpening);
			EXPECT_TRUE(construction.setOpeningState(order.opening, construction::FoundationState::Built));
			order.site = world->createEntity();
			ecs::setPosition(*world, order.site, kLanding + kDoorAt);
			world->addComponent<Structure>(order.site, Structure{StructureKind::Opening, static_cast<uint64_t>(order.opening)});
			StructureBlueprint blueprint;
			blueprint.phase		  = StructureBlueprint::BuildPhase::Complete;
			blueprint.workTotal	  = 20.0F;
			blueprint.workDone	  = 20.0F;
			blueprint.demolishing = true;
			world->addComponent<StructureBlueprint>(order.site, std::move(blueprint));
			GoalTask goal;
			goal.type				 = GoalType::Deconstruct;
			goal.owner				 = GoalOwner::ConstructionGoalSystem;
			goal.destinationEntity	 = order.site;
			goal.destinationPosition = kLanding + kDoorAt;
			goal.status				 = GoalStatus::Available;
			GoalTaskRegistry::Get().createGoal(std::move(goal));
			order.colonist = addBuilder(builderAt);
			rememberWalls(order.colonist, walls);
			world->getComponent<Memory>(order.colonist)->rememberOpening(static_cast<std::uint64_t>(order.opening));
			return order;
		}

		// A built wall, nearly parallel to the one across x = 8 m and close enough beside it at the door that
		// no colonist stands between them; `side` -1 west, 1 east. He knows it.
		void wallOffSideOfTheDoor(EntityID colonist, float side) {
			const auto toMm = [](float meters) { return static_cast<std::int64_t>(std::lround(meters * 1000.0F)); };
			const std::array<geometry::Vec2i64, 2> ends{{{toMm(8.0F + side * 0.6F), -2000}, {toMm(8.0F + side * 0.8F), 2000}}};
			rememberWalls(colonist, buildWalls(ends, false));
		}

		static constexpr glm::vec2 kStart{0.0F, 0.0F};
		static constexpr glm::vec2 kBush{8.0F, 0.0F};
		static constexpr glm::vec2 kDoorAt{8.0F, 0.0F};
		construction::SegmentId	   wallSegment = construction::kInvalidSegment;
		construction::SegmentId	   farWall = construction::kInvalidSegment; // the room's east one
		construction::OpeningId	   door = construction::kInvalidOpening;
	};

	TEST_F(AIDecisionWallTest, MeshSwapWithoutTheWallMakesTheBushReachableAgain) {
		const auto colonist = makeHungryColonistOutsideRoom(false);
		ASSERT_TRUE(bushHeldSealedWithin(colonist)) << "the walled-in bush stays a target";

		ASSERT_TRUE(construction.removeSegment(wallSegment));
		nav->finishPendingBuilds();
		ASSERT_TRUE(canReachBush(colonist)) << "the rebuilt mesh never opened the bush up";
		// The epoch moving forgets a verdict once it is kVerdictMinTicks old.
		EXPECT_TRUE(hungerSelectedWithin(colonist, static_cast<int>(SourceReachMemo::kVerdictMinTicks) + kTicksAfterMesh))
			<< "the colonist kept the stale verdict and left the bush alone";
	}

	TEST_F(AIDecisionWallTest, LearningOfADoorMakesTheBushReachable) {
		const auto colonist = makeHungryColonistOutsideRoom(true);
		ASSERT_TRUE(bushHeldSealedWithin(colonist)) << "an unknown door doesn't open a known wall";

		world->getComponent<Memory>(colonist)->rememberOpening(static_cast<std::uint64_t>(door));
		ASSERT_TRUE(canReachBush(colonist)) << "knowing the door opens the bush up";
		EXPECT_TRUE(hungerSelectedWithin(colonist)) << "the colonist kept the stale verdict and left the bush alone";
	}

	// The door he is walking to locked, he goes round by the room's other one. That locked too, his errand fails as any with no
	// way does, and he takes it up again once a door is unlocked.
	TEST_F(AIDecisionWallTest, ADoorLockedAheadOfHimSendsHimByAnotherAndTheLastEndsHisErrand) {
		world->registerSystem<DoorSystem>().setConstructionWorld(&construction);
		const auto					  colonist = makeHungryColonistOutsideRoom(true);
		const construction::OpeningId farDoor = construction.addOpening(farWall, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(farDoor, construction::kInvalidOpening);
		ASSERT_TRUE(construction.setOpeningState(farDoor, construction::FoundationState::Built));
		for (const construction::OpeningId known : {door, farDoor}) {
			world->getComponent<Memory>(colonist)->rememberOpening(static_cast<std::uint64_t>(known));
		}
		nav->finishPendingBuilds();
		const auto isBoundForBush = [&] { return getTask(colonist)->isActive() && isNear(getTask(colonist)->targetPosition, kBush); };
		// He walks to the bush on a route that goes past the room's far wall, or on one that doesn't.
		const auto walksThere = [&](bool isByFarDoor) {
			for (int i = 0; i < 3 * kTicksAfterMesh; ++i) {
				world->update(kTick);
				if (!isBoundForBush() || !followingRoute(colonist)) {
					continue;
				}
				const std::vector<world::WorldPoint>& waypoints = world->getComponent<NavPath>(colonist)->waypoints;
				if (std::ranges::any_of(waypoints, [](const world::WorldPoint& at) { return world::offset(kLanding, at).x > 10.0F; }) == isByFarDoor) {
					return true;
				}
			}
			return false;
		};
		ASSERT_TRUE(walksThere(false));

		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::LockedClosed));
		EXPECT_TRUE(walksThere(true)) << getTask(colonist)->reason;

		ASSERT_TRUE(construction.setDoorSetting(farDoor, construction::DoorSetting::LockedClosed));
		EXPECT_TRUE(bushHeldSealedWithin(colonist)) << "with no way in, the bush stays a target";
		EXPECT_FALSE(isBoundForBush());

		ASSERT_TRUE(construction.setDoorSetting(farDoor, construction::DoorSetting::Ordinary));
		EXPECT_TRUE(hungerSelectedWithin(colonist, static_cast<int>(SourceReachMemo::kVerdictMinTicks) + kTicksAfterMesh))
			<< "the verdict outlived the lock";
	}

	// A door not yet built in a wall he knows, and the Wood for it in his pack. The door's place is inside
	// the wall, where no route ends: he is routed to beside the wall, delivers the Wood there, and builds
	// the door, with no route failing on the way.
	TEST_F(AIDecisionWallTest, ADoorInAKnownWallIsSuppliedAndBuilt) {
		expectSuppliedAndBuiltFromBeside("Door");
	}

	TEST_F(AIDecisionWallTest, AWindowInAKnownWallIsSuppliedAndBuilt) {
		expectSuppliedAndBuiltFromBeside("Window");
	}

	// A door not yet built in the far wall of a sealed room whose walls he does not know. Through walls he
	// does not believe in, the room's side of the door is nearer, and he sets off for it; learning the walls
	// on the way, he asks again and is sent to the outside, the side he can get to, and supplies and builds
	// the door from there.
	TEST_F(AIDecisionWallTest, ADoorInASealedRoomIsBuiltFromOutsideOnceHeLearnsTheWalls) {
		const std::array<geometry::Vec2i64, 4>	   corners{{{6000, -2000}, {10000, -2000}, {10000, 2000}, {6000, 2000}}};
		const std::vector<construction::SegmentId> walls = buildWalls(corners, true);
		const glm::vec2							   doorAt{8.0F, 2.0F};
		const EntityID							   site		= addOpeningSite(walls[2], doorAt);
		const EntityID							   colonist = addBuilderWithWood({8.0F, -5.0F});
		nav->finishPendingBuilds();

		bool	   headedInside	 = false;
		bool	   headedOutside = false;
		bool	   learned		 = false;
		const bool failed		 = routeFailedBeforeWorked(colonist, site, [&] {
			   if (!carryingIn(colonist) || !followingRoute(colonist)) {
				   return;
			   }
			   if (learned) {
				   headedOutside = headedOutside || world::offset(kLanding, getTask(colonist)->targetPosition).y > doorAt.y;
				   return;
			   }
			   headedInside = world::offset(kLanding, getTask(colonist)->targetPosition).y < doorAt.y;
			   rememberWalls(colonist, walls);
			   learned = true;
		   });
		ASSERT_TRUE(headedInside) << "test setup: the room's side reads nearer through walls he does not know";
		EXPECT_FALSE(failed) << "a route to the door failed";
		EXPECT_TRUE(headedOutside) << "his task's target is the outside, the side his route reached";
		EXPECT_GT(world->getComponent<StructureBlueprint>(site)->workDone, 0.0F) << "the door was never worked";
		EXPECT_GT(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point).y, doorAt.y) << "he works it from outside";
	}

	// He is heading for the west of a door when a wall built close beside it leaves nowhere to stand there:
	// asked again, the door has the east side alone, and the same delivery takes him there, where he
	// supplies and builds it.
	TEST_F(AIDecisionWallTest, ASideLostOnTheWaySendsHimToTheOtherSide) {
		const auto [site, colonist] = headForTheWestOfADoor();
		const std::uint64_t delivery = getTask(colonist)->instanceId;
		wallOffSideOfTheDoor(colonist, -1.0F);

		bool					 sameDelivery = true;
		std::optional<glm::vec2> deliveredFrom;
		EXPECT_FALSE(routeFailedBeforeWorked(colonist, site, [&] {
			if (carryingIn(colonist)) {
				sameDelivery = sameDelivery && getTask(colonist)->instanceId == delivery;
			}
			if (!deliveredFrom.has_value() && world->getComponent<StructureBlueprint>(site)->materialsComplete()) {
				deliveredFrom = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			}
		})) << "a route to the door failed";
		EXPECT_TRUE(sameDelivery) << "the delivery he set off on ended before the Wood was in";
		ASSERT_TRUE(deliveredFrom.has_value()) << "the Wood never reached the door";
		EXPECT_GT(deliveredFrom->x, kDoorAt.x) << "he delivers from the east, the side still clear";
		EXPECT_GT(world->getComponent<StructureBlueprint>(site)->workDone, 0.0F) << "the door was never worked";
		EXPECT_GT(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point).x, kDoorAt.x) << "he works it from the east";
	}

	// Both sides of the door walled off while he heads for it: asked again, it has no stand point, and his
	// route fails there, a verdict on the door; he is never routed to the spot he was heading for.
	TEST_F(AIDecisionWallTest, BothSidesLostOnTheWayIsNoStandPoint) {
		const auto [site, colonist] = headForTheWestOfADoor();
		const glm::vec2 wasHeadingFor = world::offset(kLanding, getTask(colonist)->targetPosition);
		wallOffSideOfTheDoor(colonist, -1.0F);
		wallOffSideOfTheDoor(colonist, 1.0F);
		// The walls land in the mesh now, so the first update replans on them.
		nav->finishPendingBuilds();
		// The old spot is on his ground, so a route asked to it is searched and answered on a later update,
		// never at once: a verdict on the first update can only be the failure for want of a stand point.
		ASSERT_TRUE(nav->connected(kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), kLanding + wasHeadingFor));

		world->update(kTick);
		EXPECT_TRUE(world->getComponent<SourceReachMemo>(colonist)->hasVerdict(placeKey(kLanding + kDoorAt, 0)))
			<< "no verdict on the door on the first update after both sides were lost";
		const NavPath* route = world->getComponent<NavPath>(colonist);
		const bool toTheOldSpot =
			route != nullptr && route->valid && !route->waypoints.empty() && glm::distance(world::offset(kLanding, route->waypoints.back()), wasHeadingFor) < 0.1F;
		EXPECT_FALSE(toTheOldSpot) << "he was routed to the spot he can no longer stand on";
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(site)->workDone, 0.0F);
	}

	// A built wall he knows, ordered demolished: its place is its own centreline, inside it. He works it
	// from beside it, and it is taken down, with no route failing on the way. He starts on the side that is
	// nearest anyway; it catches the wall's centre taken for clear ground and routed to as it is.
	TEST_F(AIDecisionWallTest, AKnownBuiltWallIsDemolishedFromBesideIt) {
		auto& actions = world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		world->registerSystem<ConstructionSystem>().setConstructionWorld(&construction);
		const std::array<geometry::Vec2i64, 2>	   ends{{{8000, -4000}, {8000, 4000}}};
		const std::vector<construction::SegmentId> walls = buildWalls(ends, false);
		const glm::vec2							   wallAt{8.0F, 0.0F};
		const EntityID							   wall = world->createEntity();
		ecs::setPosition(*world, wall, kLanding + wallAt);
		world->addComponent<Structure>(wall, Structure{StructureKind::Wall, static_cast<uint64_t>(walls.front())});
		StructureBlueprint blueprint;
		blueprint.phase		  = StructureBlueprint::BuildPhase::Complete;
		blueprint.workTotal	  = 20.0F;
		blueprint.workDone	  = 20.0F;
		blueprint.demolishing = true;
		world->addComponent<StructureBlueprint>(wall, std::move(blueprint));
		bool removed = false;
		actions.setStructureDeconstructedCallback([&](EntityID entity) {
			removed = construction.removeSegment(walls.front());
			world->destroyEntity(entity);
		});

		const auto colonist = addBuilder(kStart);
		rememberWalls(colonist, walls);
		nav->finishPendingBuilds();

		bool	  failed = false;
		glm::vec2 workedFrom{0.0F, 0.0F};
		for (int i = 0; i < 3000 && !removed; ++i) {
			world->update(kTick);
			failed = failed || getTask(colonist)->navState == NavState::CantFindWayTo;
			if (ecs::testing::isRunning(ecs::testing::shippedEntries(), *getTask(colonist), "deconstruct") &&
				getTask(colonist)->state == TaskState::Arrived) {
				workedFrom = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			}
		}
		for (int i = 0; i < 3 * kTicksAfterMesh && GoalTaskRegistry::Get().getGoalByDestination(wall) != nullptr; ++i) {
			world->update(kTick);
		}
		EXPECT_FALSE(failed) << "a route to the wall failed";
		EXPECT_TRUE(removed) << "the wall was never taken down";
		EXPECT_EQ(construction.getSegment(walls.front()), nullptr);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(wall), nullptr) << "its Deconstruct goal outlived it";
		EXPECT_LT(workedFrom.x, wallAt.x) << "he works it from his side";
		EXPECT_LT(glm::distance(workedFrom, wallAt), 1.0F) << "beside the wall";
	}

	// Shut in by walls he knows, dying of thirst with no water he knows: a drawn point lies beyond them, no way leads to it,
	// and after a few he takes down the wall he was told to, then goes to look.
	TEST_F(AIDecisionWallTest, WalledInAndDyingOfThirstHeTakesTheWallDownThenSearches) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		world->registerSystem<ConstructionSystem>().setConstructionWorld(&construction);
		constexpr std::int64_t					   kHalf = 1500;
		const geometry::Vec2i64					   centre{static_cast<std::int64_t>(kStart.x * 1000.0F), static_cast<std::int64_t>(kStart.y * 1000.0F)};
		const std::array<geometry::Vec2i64, 4>	   corners{
			{{centre.x - kHalf, centre.y - kHalf}, {centre.x + kHalf, centre.y - kHalf}, {centre.x + kHalf, centre.y + kHalf}, {centre.x - kHalf, centre.y + kHalf}}
		};
		const std::vector<construction::SegmentId> walls = buildWalls(corners, true);
		orderWallDown(walls.front(), kStart + glm::vec2{0.0F, -1.5F});
		const auto removed = [&] { return construction.getSegment(walls.front()) == nullptr; };

		const auto colonist = addBuilder(kStart);
		makeHuman(colonist);
		rememberWalls(colonist, walls);
		setNeedValue(colonist, "thirst", 0.5F);
		nav->finishPendingBuilds();

		int failedRoutes = 0;
		for (int tick = 0; tick < 1200 && !removed(); ++tick) {
			const NavState before = getTask(colonist)->navState;
			world->update(kTick);
			failedRoutes += getTask(colonist)->navState == NavState::CantFindWayTo && before != NavState::CantFindWayTo ? 1 : 0;
		}
		EXPECT_GT(failedRoutes, 0) << "test setup: the walls are to stop him";
		ASSERT_TRUE(removed()) << "he never took the wall down: " << getTask(colonist)->reason;
		const auto fromStart = [&] { return glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), kStart); };
		const auto searchesOutside = [&] { return fromStart() > 3.0F && getTask(colonist)->chain.searches(); };
		for (int tick = 0; tick < 600 && !searchesOutside(); ++tick) {
			world->update(kTick);
		}
		EXPECT_TRUE(searchesOutside()) << fromStart() << " m from his pen's middle: " << getTask(colonist)->reason;
	}

	// Urgently hungry or thirsty in a room by walls he knows, every ripe bush or shore he knows of outside it: after a few tries
	// he gives them up.
	struct HungryShutInCase {
		const char* name;
		std::size_t sources;
		bool		wallOrderedDown;
		bool		thirsty = false;
	};
	class HungryShutInTest : public AIDecisionWallTest, public ::testing::WithParamInterface<HungryShutInCase> {};

	// He starts on the wall he was told to take down, or with no such order leaves every wall alone and strolls about inside,
	// trying again only now and then, however many of them he knows (WOR-1942).
	TEST_P(HungryShutInTest, GivesUpOnWhatIsOutside) {
		const HungryShutInCase& given = GetParam();
		if (given.wallOrderedDown && construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		constexpr float	 kFrame = 1.0F / 60.0F;
		constexpr int	 kFrames = 60 * 60;
		// Three rounds over a few bushes, four tries at a search, and one more each 15 s are about ten.
		constexpr int	 kMostRefused = 30;
		const uint32_t bush = registerBerryBush(assets::AssetRegistry::Get());
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		world->registerSystem<ConstructionSystem>().setConstructionWorld(&construction);
		const std::vector<construction::SegmentId> walls = buildRoom();
		const EntityID wall = given.wallOrderedDown ? orderWallDown(walls.front(), {0.0F, -2.5F}) : kInvalidEntity;
		const EntityID colonist = addBuilder({0.0F, 0.0F});
		makeHuman(colonist);
		rememberWalls(colonist, walls);
		setNeedValue(colonist, given.thirsty ? "thirst" : "hunger", 20.0F);
		nav->finishPendingBuilds();
		ASSERT_NO_FATAL_FAILURE(knowSourcesOutside(colonist, given.thirsty ? std::nullopt : std::optional(bush), given.sources));

		const auto startedOnTheWall = [&] {
			return wall != kInvalidEntity && (!world->isAlive(wall) || world->getComponent<StructureBlueprint>(wall)->workDone < 20.0F);
		};
		const Strolls shut = strollsOver(colonist, kFrames, kFrame, startedOnTheWall);
		SCOPED_TRACE(::testing::Message() << shut.refused << " routes refused, stood " << static_cast<float>(shut.standing) * kFrame << " s, "
										  << shut.walked.size() << " strolls, now: " << getTask(colonist)->reason);
		EXPECT_GT(shut.refused, 0) << "test setup: the walls are to stop him";
		EXPECT_LT(shut.refused, kMostRefused) << "he asks without end";
		if (given.wallOrderedDown) {
			EXPECT_TRUE(startedOnTheWall()) << "he never started on the wall";
			return;
		}
		EXPECT_GE(shut.walked.size(), 5U) << "he stands instead of strolling";
		for (const construction::SegmentId known : walls) {
			ASSERT_NE(construction.getSegment(known), nullptr) << "he took down a wall nobody told him to";
			EXPECT_EQ(construction.getSegment(known)->state, construction::FoundationState::Built);
		}
	}

	INSTANTIATE_TEST_SUITE_P(
		Bushes,
		HungryShutInTest,
		::testing::Values(
			HungryShutInCase{"MoreThanTheMemoKeeps_WallOrderedDown", 300, true},
			HungryShutInCase{"MoreThanTheMemoKeeps_NoOrder", 300, false},
			HungryShutInCase{"AFew_WallOrderedDown", 30, true},
			HungryShutInCase{"AFew_NoOrder", 30, false},
			HungryShutInCase{"MoreShoresThanTheMemoKeeps_NoOrder", 300, false, true}
		),
		[](const auto& run) { return std::string(run.param.name); }
	);

	// A built door's centre is in its doorway, ground he walks: ordered demolished, he is routed there, its
	// own stand point, with no stand point beside the wall.
	TEST_F(AIDecisionWallTest, ABuiltDoorOrderedDemolishedIsRoutedToItsDoorway) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		const auto [opening, site, colonist] = orderDoorDemolished();
		nav->finishPendingBuilds();

		bool routed = false;
		for (int i = 0; i < kTicksAfterMesh && !routed; ++i) {
			world->update(kTick);
			routed = ecs::testing::isRunning(ecs::testing::shippedEntries(), *getTask(colonist), "deconstruct") && followingRoute(colonist);
		}
		ASSERT_TRUE(routed) << "he never set off to demolish the door";
		EXPECT_TRUE(isNear(getTask(colonist)->targetPosition, kDoorAt)) << "the doorway is its own stand point";
		EXPECT_FALSE(getTask(colonist)->obstructedTarget.has_value());

		// Locked while he walks to it, it is wall: he works it from beside it, on his own side.
		ASSERT_TRUE(construction.setDoorSetting(opening, construction::DoorSetting::LockedClosed));
		for (int i = 0; i < kTicksAfterMesh && !getTask(colonist)->obstructedTarget.has_value(); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(getTask(colonist)->obstructedTarget.has_value());
		EXPECT_TRUE(isNear(*getTask(colonist)->obstructedTarget, kDoorAt));
		EXPECT_LT(world::offset(kLanding, getTask(colonist)->targetPosition).x, kDoorAt.x - 0.3F);
		EXPECT_TRUE(ecs::testing::isRunning(ecs::testing::shippedEntries(), *getTask(colonist), "deconstruct"));
		EXPECT_NE(getTask(colonist)->navState, NavState::CantFindWayTo);
	}

	// Locked while he takes it down from its doorway, he steps out of it at once and takes it down from beside it.
	TEST_F(AIDecisionWallTest, ADoorLockedWhileItIsTakenDownIsFinishedFromBesideIt) {
		auto& actions = world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		world->registerSystem<DoorSystem>().setConstructionWorld(&construction);
		world->registerSystem<WallCollisionSystem>().setConstructionWorld(&construction);
		const OrderedDoor order = orderDoorDemolished(kDoorAt - glm::vec2{0.2F, 0.0F});
		bool			  removed = false;
		actions.setStructureDeconstructedCallback([&](EntityID entity) {
			removed = construction.removeOpening(order.opening);
			world->destroyEntity(entity);
		});
		nav->finishPendingBuilds();

		const auto workLeft = [&] { return world->getComponent<StructureBlueprint>(order.site)->workDone; };
		for (int i = 0; i < 3000 && !removed && workLeft() >= 20.0F; ++i) {
			world->update(kTick);
		}
		ASSERT_FALSE(removed);
		ASSERT_LT(workLeft(), 20.0F) << "he never set to work: " << getTask(order.colonist)->reason;
		const auto		at = [&] { return world::offset(kLanding, world->getComponent<ecs::Location>(order.colonist)->point); };
		const glm::vec2 worksAt = at();
		constexpr float kClearOfTheDoor = 0.1F + 0.3F - 0.01F; // half the wall and his radius
		ASSERT_LT(std::abs(worksAt.x - kDoorAt.x), 0.35F) << "some part of him is to be in the doorway";

		ASSERT_TRUE(construction.setDoorSetting(order.opening, construction::DoorSetting::LockedClosed));
		int ticksLocked = 0;
		for (; ticksLocked < 300 && !removed; ++ticksLocked) {
			const float off = std::abs(at().x - kDoorAt.x);
			world->update(kTick);
			ASSERT_TRUE(off >= kClearOfTheDoor || std::abs(at().x - kDoorAt.x) > off) << "he stays in the doorway at " << off;
		}
		EXPECT_TRUE(removed) << "he stopped: " << getTask(order.colonist)->reason;
		EXPECT_GT(ticksLocked, 3) << "test setup: too little was left to do under the lock";
		EXPECT_GE(std::abs(at().x - kDoorAt.x), kClearOfTheDoor);
		EXPECT_LT(std::abs(at().x - kDoorAt.x), kClearOfTheDoor + 0.2F) << "beside the door";
	}

	// Two known waters, one near another colonist 21 m away, one 30 m away the other way. All loaded
	// ground is one mesh, so both are routable and the nearer one wins. (While each colonist and the
	// view had a region of its own, water in another region read unreachable and was skipped.)
	TEST_F(AIDecisionFirstMeshTest, NeedTakesNearerSourceNearAnotherColonist) {
		const glm::vec2 start{50.0F, 0.0F};
		const glm::vec2 nearOther{71.0F, 0.0F}; // by the other colonist, 21 m away
		const glm::vec2 farther{20.0F, 0.0F};	// 30 m away
		const auto		farColonist = world->createEntity();
		ecs::setPosition(*world, farColonist, fromLanding(100.0F, 0.0F));
		world->addComponent<Colonist>(farColonist, Colonist{"B"});
		world->addComponent<AgentRadius>(farColonist, AgentRadius{});

		const auto colonist = createHuman(start);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 40.0F);
		addKnownEntity(colonist, nearOther, kWaterDefId, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, farther, kWaterDefId, assets::CapabilityType::Drinkable);

		nav->finishPendingBuilds();
		ASSERT_TRUE(routesTo(*nav, start, nearOther)) << "one mesh: a route to the other colonist's side";
		ASSERT_TRUE(routesTo(*nav, start, farther));

		world->update(kTick);

		const auto* thirst = findOption(*getTrace(colonist), [](const EvaluatedOption& o) {
			return o.needSlot == ecs::testing::shippedNeedSlot("thirst");
		});
		ASSERT_NE(thirst, nullptr);
		EXPECT_EQ(thirst->status, OptionStatus::Selected);
		ASSERT_TRUE(thirst->targetPosition.has_value());
		EXPECT_TRUE(isNear(*thirst->targetPosition, nearOther)) << "the nearer water wins";
	}

	// Wood and sticks, lying about or cut, for blueprints that want them.
	class CutOrFetchTest : public AIDecisionWallTest {
	  protected:
		void SetUp() override {
			AIDecisionWallTest::SetUp();
			registerItem("Wood", 2);
			registerItem("Stick", 1);
			registerPlant("Oak", "Wood");
			registerPlant("StickBush", "Stick");
		}

		static void registerItem(const char* name, uint8_t hands) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.handsRequired = hands;
			def.category = assets::ItemCategory::RawMaterial;
			def.capabilities.carryable = assets::CarryableCapability{1};
			def.itemProperties = assets::ItemProperties{};
			def.itemProperties->stackSize = 40;
			def.itemProperties->massKg = 1.0F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
		}

		static void registerPlant(const char* name, const char* yield) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.capabilities.harvestable = assets::HarvestableCapability{};
			def.capabilities.harvestable->yieldDefName = yield;
			def.capabilities.harvestable->amountMin = 2;
			def.capabilities.harvestable->amountMax = 2;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
		}

		/// A blueprint at `at` that wants ten of `item`, with the cut for it on offer.
		void site(glm::vec2 at, const char* item) {
			const auto&	   registry = assets::AssetRegistry::Get();
			const EntityID blueprint = world->createEntity();
			ecs::setPosition(*world, blueprint, kLanding + at);
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
			bp.required = {{item, 10}};
			world->addComponent<StructureBlueprint>(blueprint, std::move(bp));
			GoalTask umbrella;
			umbrella.type = GoalType::Build;
			umbrella.owner = GoalOwner::ConstructionGoalSystem;
			umbrella.destinationEntity = blueprint;
			umbrella.destinationPosition = kLanding + at;
			umbrella.acceptedDefNameIds = {registry.getDefNameId(item)};
			umbrella.status = GoalStatus::Blocked;
			const uint64_t umbrellaId = GoalTaskRegistry::Get().createGoal(std::move(umbrella));
			GoalTask cut;
			cut.type = GoalType::Harvest;
			cut.owner = GoalOwner::ConstructionGoalSystem;
			cut.destinationEntity = blueprint;
			cut.destinationPosition = kLanding + at;
			cut.yieldDefNameId = registry.getDefNameId(item);
			cut.parentGoalId = umbrellaId;
			GoalTaskRegistry::Get().createGoal(std::move(cut));
		}
	};

	// Two shut in with a tree and a storage container short of wood, four piles of it outside: one only carries, the other only
	// fells. Once the first is refused at enough piles to be found shut in, those nobody asked about are no reason to leave
	// the tree standing.
	TEST_F(CutOrFetchTest, ShutInTheyCutTheTreeInsideForAllTheWoodOutside) {
		const auto& registry = assets::AssetRegistry::Get();
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		wireShippedChains();
		makeStockingHarvest({0.0F, 2.0F}, "Wood");
		const std::vector<construction::SegmentId> walls = buildSquare(kStart, 4.0F);
		const EntityID							   carrier = addIdleHuman(kStart, walls);
		const EntityID							   feller = addIdleHuman({-2.0F, -1.0F}, walls);
		const assets::EntryLibrary&				   entries = ecs::testing::shippedEntries();
		setWorkPriority(*world, entries.workRows, carrier, entries.findWorkRow("gathering"), kWorkForbidden);
		setWorkPriority(*world, entries.workRows, feller, entries.findWorkRow("hauling"), kWorkForbidden);
		addKnownEntity(feller, {2.0F, 1.0F}, registry.getDefNameId("Oak"), assets::CapabilityType::Harvestable);
		for (const glm::vec2 pile : {glm::vec2{7.0F, 0.0F}, glm::vec2{-7.0F, 0.0F}, glm::vec2{0.0F, 7.0F}, glm::vec2{0.0F, -7.0F}}) {
			for (const EntityID each : {carrier, feller}) {
				addKnownEntity(each, pile, registry.getDefNameId("Wood"), assets::CapabilityType::Carryable);
			}
			makeLoosePile(*world, world->createEntity(), registry.getDefNameId("Wood"), kLanding + pile, 40);
		}

		const auto	  cuts = [&] { return running(feller, "cut_and_leave"); };
		const Strolls asked = strollsOver(carrier, 300, kTick, cuts);
		EXPECT_TRUE(knownShutIn(carrier)) << "test setup: he is found shut in first";
		EXPECT_LT(world->getComponent<SourceReachMemo>(carrier)->verdictCount(), 4U) << "test setup: a pile nobody asked about";
		EXPECT_TRUE(cuts()) << asked.refused << " refused, now: " << getTask(feller)->reason;
	}

	// An L-shaped room with one who carries shut in it, a pile of wood outside, and one who may not carry with a tree: free in the
	// corner outside the L, he leaves it standing for the wood he can get to; in the room too, he is found shut in and cuts it.
	TEST_F(CutOrFetchTest, OnlyWhoIsInTheRoomHimselfIsShutInWithAnother) {
		constexpr std::array<geometry::Vec2i64, 6> kRoom{{{-5000, -5000}, {5000, -5000}, {5000, -1000}, {-1000, -1000}, {-1000, 5000}, {-5000, 5000}}};
		for (const bool inside : {false, true}) {
			SCOPED_TRACE(inside ? "in the room" : "in the corner outside it");
			if (inside) {
				TearDown();
				construction = construction::ConstructionWorld{};
				shippedChains = ecs::testing::WiredChains{};
				SetUp();
			}
			const auto& registry = assets::AssetRegistry::Get();
			const uint32_t wood = registry.getDefNameId("Wood");
			world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			wireShippedChains();
			const glm::vec2 his = inside ? glm::vec2{-3.0F, 2.0F} : glm::vec2{1.0F, 1.0F};
			makeStockingHarvest(his, "Wood");
			const std::vector<construction::SegmentId> walls = buildWalls(kRoom, true);
			const EntityID							   carrier = addIdleHuman({-3.0F, -3.0F}, walls);
			const EntityID							   feller = addIdleHuman(his, walls);
			const assets::EntryLibrary&				   entries = ecs::testing::shippedEntries();
			setWorkPriority(*world, entries.workRows, carrier, entries.findWorkRow("gathering"), kWorkForbidden);
			setWorkPriority(*world, entries.workRows, feller, entries.findWorkRow("hauling"), kWorkForbidden);
			for (const glm::vec2 pile : {glm::vec2{0.0F, -9.0F}, glm::vec2{-9.0F, 0.0F}, glm::vec2{4.0F, -9.0F}, glm::vec2{9.0F, 9.0F}}) {
				addKnownEntity(carrier, pile, wood, assets::CapabilityType::Carryable);
				makeLoosePile(*world, world->createEntity(), wood, kLanding + pile, 40);
			}
			addKnownEntity(feller, {9.0F, 9.0F}, wood, assets::CapabilityType::Carryable);
			static_cast<void>(strollsOver(carrier, 300, kTick, [&] { return knownShutIn(carrier); }));
			ASSERT_TRUE(knownShutIn(carrier));
			ASSERT_FALSE(world->getComponent<SourceReachMemo>(carrier)->isOffHisGround(kLanding + his)) << "test setup: within its bounds";
			ASSERT_FALSE(world->getComponent<SourceReachMemo>(carrier)->hasVerdict(placeKey(kLanding + glm::vec2{9.0F, 9.0F}, wood)))
				<< "test setup: nobody asked about the far pile";

			ecs::setPosition(*world, feller, kLanding + his);
			addKnownEntity(feller, his + glm::vec2{0.5F, 0.8F}, registry.getDefNameId("Oak"), assets::CapabilityType::Harvestable);
			bool cut = false;
			static_cast<void>(strollsOver(feller, 100, kTick, [&] { return cut = cut || running(feller, "cut_and_leave"); }));
			EXPECT_EQ(knownShutIn(feller), inside);
			EXPECT_EQ(cut, inside) << "now: " << getTask(feller)->reason;
		}
	}

	// A loose pile of wood remembered inside a known wall can't be reached. Once a route has found no known
	// way to it, it is not weighed against a cut for the site that wants the wood: the tree beside the colonist is cut
	// ahead of a farther site's work in the same tier, as distance puts it.
	TEST_F(CutOrFetchTest, AnUnreachablePileIsNotWeighedAgainstACut) {
		const auto& registry = assets::AssetRegistry::Get();
		site({0.0F, 4.0F}, "Wood");
		site({0.0F, -4.0F}, "Stick");

		const auto commit = construction.commitSegment(
			construction::test::landingFrame(), {8000, -2000}, {8000, 2000}, "Wood", "Standard", construction::kInvalidFoundation, construction.version()
		);
		ASSERT_TRUE(commit.ok());
		for (const auto id : commit.createdSegments) {
			construction.setSegmentState(id, construction::FoundationState::Built);
		}
		const auto colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		auto* memory = world->getComponent<Memory>(colonist);
		for (const auto id : commit.createdSegments) {
			memory->rememberSegment(static_cast<std::uint64_t>(id));
		}
		addKnownEntity(colonist, {2.0F, 1.0F}, registry.getDefNameId("Oak"), assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, {-6.0F, 0.0F}, registry.getDefNameId("StickBush"), assets::CapabilityType::Harvestable);
		addKnownEntity(colonist, kBush, registry.getDefNameId("Wood"), assets::CapabilityType::Carryable);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		ASSERT_FALSE(canReachBush(colonist)) << "the pile in the wall must be unreachable";
		// Its route found no known way, as failRoute leaves it for a chain heading for the pile: a verdict under the
		// pile's memory key.
		const SourceReachMemo::Key now{.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = memory->beliefVersion};
		world->getComponent<SourceReachMemo>(colonist)->recordVerdict(placeKey(kLanding + kBush, registry.getDefNameId("Wood")), now, 0);

		for (int decision = 0; decision < 3; ++decision) {
			getTask(colonist)->clear();
			world->update(kTick);
			const auto* chosen = getTrace(colonist)->getSelected();
			ASSERT_NE(chosen, nullptr);
			EXPECT_TRUE(onChain(*chosen, "cut_and_carry_in")) << "decision " << decision;
			EXPECT_EQ(chosen->chainItem, registry.getDefNameId("Wood")) << "decision " << decision;
		}
	}

	// Two piles for one storage container, the nearer with a verdict from a route that found no known way to it. The one
	// haul option ranks the nearer first and, in one decision, falls back to the farther, which is chosen.
	TEST_F(AIDecisionWallTest, HaulFallsBackPastAPileWithAVerdict) {
		const uint32_t	stickId = registerHarvestableYielding(assets::AssetRegistry::Get(), "Flora_WallBush", "WallStick").yieldId;
		const glm::vec2 containerAt{0.0F, -3.0F};
		const glm::vec2 nearPile{2.0F, 0.0F};
		const glm::vec2 farPile{-5.0F, 0.0F};
		makeStockingHarvest(containerAt, "WallStick");
		const auto colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, nearPile, stickId, assets::CapabilityType::Carryable);
		addKnownEntity(colonist, farPile, stickId, assets::CapabilityType::Carryable);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		auto* memory = world->getComponent<Memory>(colonist);
		const SourceReachMemo::Key now{.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = memory->beliefVersion};
		// As failRoute leaves it for a chain heading for the pile: a verdict under the pile's memory key.
		world->getComponent<SourceReachMemo>(colonist)->recordVerdict(placeKey(kLanding + nearPile, stickId), now, aiTick());

		getTask(colonist)->clear();
		world->update(kTick);

		const auto& options = getTrace(colonist)->options;
		EXPECT_EQ(std::count_if(options.begin(), options.end(), [](const EvaluatedOption& o) { return onChain(o, "haul_from_pile"); }), 1);
		const auto* selected = getTrace(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		ASSERT_TRUE(onChain(*selected, "haul_from_pile"));
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(std::get<PlaceKey>(getTask(colonist)->chain.source.identity), placeKey(kLanding + farPile, stickId))
			<< "the farther pile, in the decision the nearer failed";
		EXPECT_EQ(sourceKeys(colonist, selected->chainGoalId, "pile_for_goal", stickId),
			(std::vector<PlaceKey>{placeKey(kLanding + nearPile, stickId), placeKey(kLanding + farPile, stickId)})
		) << "the nearer pile ranks first";
	}

	namespace {
		// One river south of the origin, running in from far west and ending kFordX metres east: the
		// ford. Its far bank is kAcross, 10 m off; kBehind is 40 m off on the colonist's side.
		constexpr float kFordRiverY = 6.0F;

		template <int kFordX> world::globe::GroundKeeper* fordLand() {
			static WateredLand land({{.west = -kPastTheLand, .east = kFordX, .y = kFordRiverY, .halfWidth = kRiverHalfWidth}}, kFordX + kPastTheEndMeters);
			return land.keeper();
		}
	} // namespace

	// A hungry colonist picks its bush by the walk: a bush across a river is as near as the way round its
	// end, over ground a mover has meshed.
	template <int kFordX> class AIDecisionFordTest : public AIDecisionFirstMeshTest {
	  protected:
		[[nodiscard]] world::globe::GroundKeeper* land() const override { return fordLand<kFordX>(); }

		EntityID hungryColonistKnowing(std::initializer_list<glm::vec2> bushes) {
			const uint32_t berryBushId = registerBerryBush(assets::AssetRegistry::Get());
			const auto	   colonist	   = createHuman(kStart);
			satisfyAllNeeds(*getNeeds(colonist));
			setNeedValue(colonist, "hunger", 40.0F);
			for (const glm::vec2 bush : bushes) {
				addKnownEntity(colonist, bush, berryBushId, assets::CapabilityType::Harvestable);
			}
			nav->finishPendingBuilds();
			EXPECT_TRUE(nav->hasMesh());
			return colonist;
		}

		// Where the Hunger option sends the colonist at its next decision, if anywhere: the source its route
		// request's answer picks.
		std::optional<glm::vec2> hungerTarget(EntityID colonist) {
			getTask(colonist)->clear();
			world->update(kTick);
			const auto* hunger = findOption(*getTrace(colonist), isHungerNeedOption);
			if (hunger == nullptr || hunger->status != OptionStatus::Selected) {
				return std::nullopt;
			}
			for (int i = 0; i < kRouteAnswerTicks && getTask(colonist)->navState == NavState::AwaitingRoute; ++i) {
				world->update(kTick);
			}
			const Task& task = *getTask(colonist);
			if (!running(colonist, "human/fetch_food") || !followingRoute(colonist)) {
				return std::nullopt;
			}
			return world::offset(kLanding, task.workTarget());
		}

		// The near bank walked from the start to the river's end, which sees the far bank and the
		// way round.
		void walkTheWayRound() { meshBand(*world, {kStart, {static_cast<float>(kFordX), kStart.y}}); }

		// With the way round never walked, the only food across has no known way: over several decisions
		// the hunger option is never Selected, he never sets off for it, and he never waits for ground
		// (none is coming).
		void expectFoodAcrossUnreached(EntityID colonist) {
			ASSERT_TRUE(nav->inSimArea(kLanding + kAcross)) << "the far bank is ground meshed for him";
			ASSERT_FALSE(nav->connected(kLanding + kStart, kLanding + kAcross));
			for (int i = 0; i < kTicksAfterMesh; ++i) {
				world->update(kTick);
				const Task& task = *getTask(colonist);
				ASSERT_NE(task.navState, NavState::AwaitingMesh) << "tick " << i;
				ASSERT_FALSE(running(colonist, "human/fetch_food")) << "tick " << i << ": set off for the food";
				const auto* hunger = findOption(*getTrace(colonist), isHungerNeedOption);
				ASSERT_NE(hunger, nullptr);
				ASSERT_NE(hunger->status, OptionStatus::Selected) << "tick " << i;
			}
		}

		static constexpr glm::vec2 kStart{0.0F, 0.0F};
		static constexpr glm::vec2 kAcross{0.0F, 10.0F};
		static constexpr glm::vec2 kBehind{0.0F, -40.0F};
	};
	using AIDecisionFarFordTest	  = AIDecisionFordTest<600>; // about 1.2 km round
	using AIDecisionNearFordTest  = AIDecisionFordTest<30>;	 // about 70 m round
	using AIDecisionCloseFordTest = AIDecisionFordTest<8>;	 // about 30 m round

	// The ford is 600 m off, past the ground meshed round the colonist: the bush across has no known way and
	// the bush behind is taken. A lookout at the ford meshes his own limit only, which joins nothing to
	// the colonist's ground, and the bush behind is still taken. Once the near bank to the ford is walked
	// the way round (1.2 km) routes, and the bush behind is still taken.
	TEST_F(AIDecisionFarFordTest, BushBehindWinsBeforeAndAfterTheWayRoundIsMeshed) {
		const auto colonist = hungryColonistKnowing({kAcross, kBehind});
		ASSERT_FALSE(nav->inSimArea(fromLanding(600.0F, kFordRiverY))) << "no mover has been near the ford";
		EXPECT_TRUE(isNear(hungerTarget(colonist), kBehind));

		addLookout({600.0F, kFordRiverY});
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->inSimArea(fromLanding(600.0F, kFordRiverY)));
		ASSERT_TRUE(nav->inSimArea(fromLanding(620.0F, 20.0F)));
		EXPECT_FALSE(nav->connected(kLanding + kStart, fromLanding(620.0F, 20.0F))) << "the ground between was never walked";
		EXPECT_TRUE(isNear(hungerTarget(colonist), kBehind));

		walkTheWayRound();
		nav->finishPendingBuilds();
		ASSERT_TRUE(routesTo(*nav, kStart, {620.0F, 20.0F})) << "a player's route round the ford";
		EXPECT_TRUE(isNear(hungerTarget(colonist), kBehind));
	}

	// The way round is longer than the 40 m walk back: the bush behind is taken.
	TEST_F(AIDecisionNearFordTest, BushBehindWinsOverALongerWayRound) {
		const auto colonist = hungryColonistKnowing({kAcross, kBehind});
		EXPECT_TRUE(isNear(hungerTarget(colonist), kBehind));
	}

	// A wall's builder stands beside it, never on its line, and outside the room it would close. The wall's
	// Build goal carries the sides as ConstructionSystem sets them: by hand here, or ConstructionSystem itself
	// where the tests run walls to completion with ActionSystem.
	class AIDecisionWallBuildTest : public AIDecisionWallTest {
	  protected:
		construction::SegmentId wall(glm::vec2 from, glm::vec2 to, bool built) {
			const auto commit = construction.commitSegment(
				construction::test::landingFrame(), {static_cast<std::int64_t>(from.x * 1000.0F), static_cast<std::int64_t>(from.y * 1000.0F)},
				{static_cast<std::int64_t>(to.x * 1000.0F), static_cast<std::int64_t>(to.y * 1000.0F)}, "Wood", "Standard",
				construction::kInvalidFoundation, construction.version()
			);
			EXPECT_TRUE(commit.ok());
			if (built) {
				construction.setSegmentState(commit.id, construction::FoundationState::Built);
			}
			return commit.id;
		}

		// The wall blueprint of `segment` at `midpoint`, its materials in, needing `workTotal` of work.
		EntityID wallBlueprint(construction::SegmentId segment, glm::vec2 midpoint, StructureBlueprint::BuildPhase phase, float workTotal) {
			const EntityID blueprint = world->createEntity();
			ecs::setPosition(*world, blueprint, kLanding + midpoint);
			world->addComponent<Structure>(blueprint, Structure{.kind = StructureKind::Wall, .graphId = segment});
			StructureBlueprint site;
			site.phase = phase;
			site.workTotal = workTotal;
			world->addComponent<StructureBlueprint>(blueprint, std::move(site));
			return blueprint;
		}

		// The wall blueprint of `segment` under construction, and its Available Build goal with its sides.
		EntityID wallSite(construction::SegmentId segment, glm::vec2 midpoint, float workTotal = 1000.0F) {
			const EntityID blueprint = wallBlueprint(segment, midpoint, StructureBlueprint::BuildPhase::UnderConstruction, workTotal);
			GoalTask umbrella;
			umbrella.type = GoalType::Build;
			umbrella.owner = GoalOwner::ConstructionGoalSystem;
			umbrella.destinationEntity = blueprint;
			umbrella.destinationPosition = kLanding + midpoint;
			umbrella.status = GoalStatus::Available;
			umbrella.wallStands = construction::wallStands(construction, segment);
			GoalTaskRegistry::Get().createGoal(std::move(umbrella));
			return blueprint;
		}

		// ConstructionSystem keeps the walls' goals and their sides current.
		void runConstructionSystem() { world->registerSystem<ConstructionSystem>().setConstructionWorld(&construction); }

		// And ActionSystem works them; a completed wall is built in the topology, as GameScene's callback does.
		void runConstruction() {
			runConstructionSystem();
			auto& actions = world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			actions.setConstructionWorld(&construction);
			actions.setStructureCompletedCallback([this](EntityID blueprint) {
				construction.setSegmentState(world->getComponent<Structure>(blueprint)->graphId, construction::FoundationState::Built);
			});
		}

		// A colony member with every need met, offered the shipped work entries, whose chains the ActionSystem runs.
		EntityID idleColonist(glm::vec2 at) {
			if (world->tryGetSystem<ActionSystem>() == nullptr) {
				world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			}
			if (shippedChains.evaluator == nullptr) {
				wireShippedChains();
			}
			const EntityID colonist = createColonist(at);
			satisfyAllNeeds(*getNeeds(colonist));
			world->addComponent<Action>(colonist, Action{});
			return colonist;
		}

		// He runs the shipped build work.
		[[nodiscard]] bool building(EntityID colonist) { return running(colonist, "build"); }

		// Where each colonist's first decision sends him, with the mesh built round them.
		std::vector<glm::vec2> buildTargets(std::initializer_list<EntityID> colonists) {
			nav->finishPendingBuilds();
			EXPECT_TRUE(nav->hasMesh());
			world->update(kTick);
			std::vector<glm::vec2> targets;
			for (const EntityID colonist : colonists) {
				EXPECT_TRUE(building(colonist));
				targets.push_back(world::offset(kLanding, getTask(colonist)->targetPosition));
			}
			return targets;
		}

		[[nodiscard]] const EvaluatedOption* buildOption(EntityID colonist) {
			const auto build = ecs::testing::shippedEntries().findChain("build");
			return findOption(*getTrace(colonist), [build](const EvaluatedOption& option) {
				return option.chain == build;
			});
		}

		// Whether the wall's panel says it has no ground to build from (ecs::noGroundToBuildFrom).
		[[nodiscard]] bool noGround(EntityID blueprint) {
			return noGroundToBuildFrom(GoalTaskRegistry::Get().getGoalByDestination(blueprint)->wallStands, AgentRadius{}.radiusMeters, *nav);
		}

		[[nodiscard]] bool built(EntityID blueprint) {
			return world->getComponent<StructureBlueprint>(blueprint)->phase == StructureBlueprint::BuildPhase::Complete;
		}

		[[nodiscard]] static bool insideSquare(glm::vec2 at) { return at.x > 2.0F && at.x < 6.0F && at.y > 2.0F && at.y < 6.0F; }

		// The last two walls of a doorless square (2, 2) to (6, 6), each worked by its own builder, the west one's
		// inside (alone, neither closes anything), two seconds of an untrained builder's work each. The first to
		// complete makes the other the closing wall; both builders end outside. With `sameTick`, both walls
		// finish in one ActionSystem pass once both builders are at work.
		void bothBuildersEndOutside(bool sameTick, glm::vec2 northBuilderFrom = {4.0F, 2.8F}) {
			runConstruction();
			wall({2.0F, 6.0F}, {6.0F, 6.0F}, true);
			wall({6.0F, 6.0F}, {6.0F, 2.0F}, true);
			const EntityID west = wallSite(wall({2.0F, 6.0F}, {2.0F, 2.0F}, false), {2.0F, 4.0F}, 20.0F);
			const EntityID north = wallSite(wall({6.0F, 2.0F}, {2.0F, 2.0F}, false), {4.0F, 2.0F}, 20.0F);
			const EntityID westBuilder = idleColonist({2.8F, 4.0F});
			const EntityID northBuilder = idleColonist(northBuilderFrom);
			nav->finishPendingBuilds();

			bool bothWorking = false;
			for (int tick = 0; tick < 600 && !(built(west) && built(north)); ++tick) {
				world->update(kTick);
				if (sameTick && !bothWorking) {
					bothWorking = ecs::testing::isPerforming(*world->getComponent<Action>(westBuilder), "build") &&
								  ecs::testing::isPerforming(*world->getComponent<Action>(northBuilder), "build");
					if (bothWorking) {
						for (const EntityID blueprint : {west, north}) {
							ASSERT_FALSE(built(blueprint)) << "a wall finished before both builders were at work";
							auto* site = world->getComponent<StructureBlueprint>(blueprint);
							site->workDone = site->workTotal - 0.001F;
						}
					}
				}
			}
			ASSERT_TRUE(built(west) && built(north)) << "the walls never both completed";
			EXPECT_TRUE(!sameTick || bothWorking);
			for (const EntityID builder : {westBuilder, northBuilder}) {
				const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(builder)->point);
				EXPECT_FALSE(insideSquare(at)) << "a builder shut in at (" << at.x << ", " << at.y << ")";
			}
		}

		// The wall from (2, 2) to (6, 2): half its 0.2 m and a colonist's 0.3 m off its line, and more.
		static constexpr float kWallY = 2.0F;
		static constexpr float kClear = 0.1F + 0.3F;

		// Placed obstacles a test stands on the ground, in place of the fixture's empty placement. The base
		// TearDown resets the world, and with it the NavigationSystem reading these, before they go.
		assets::PlacementExecutor				   obstacles{assets::AssetRegistry::Get()};
	};

	// The last wall of a doorless square: one builder starting inside it and one outside both work it from
	// outside.
	TEST_F(AIDecisionWallBuildTest, TheLastWallOfADoorlessRoomIsBuiltFromOutside) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		wall({6.0F, kWallY}, {6.0F, 6.0F}, true);
		wall({6.0F, 6.0F}, {2.0F, 6.0F}, true);
		wall({2.0F, 6.0F}, {2.0F, kWallY}, true);
		wallSite(wall({2.0F, kWallY}, {6.0F, kWallY}, false), {4.0F, kWallY});
		const EntityID inside = idleColonist({4.0F, 4.0F});
		const EntityID outside = idleColonist({4.5F, -1.0F});

		for (const glm::vec2 target : buildTargets({inside, outside})) {
			EXPECT_LT(target.y, kWallY - kClear) << "(" << target.x << ", " << target.y << ") is not outside the room, beside the wall";
			EXPECT_GT(target.x, 2.0F + kClear);
			EXPECT_LT(target.x, 6.0F - kClear);
		}
	}

	// A wall that closes nothing is built from the side the builder is on.
	TEST_F(AIDecisionWallBuildTest, AWallThatClosesNothingIsBuiltFromTheBuildersSide) {
		wallSite(wall({2.0F, kWallY}, {6.0F, kWallY}, false), {4.0F, kWallY});
		const EntityID above = idleColonist({4.0F, 4.0F});
		const EntityID below = idleColonist({4.5F, -1.0F});

		const std::vector<glm::vec2> targets = buildTargets({above, below});
		EXPECT_GT(targets[0].y, kWallY + kClear) << "beside the wall on his side, off its line";
		EXPECT_LT(targets[1].y, kWallY - kClear) << "beside the wall on his side, off its line";
	}

	// The last two walls of a doorless square, each worked from inside by its own builder (alone, neither
	// closes anything): the first to complete makes the other the closing wall, and both builders end
	// outside, the two walls finishing one after the other.
	TEST_F(AIDecisionWallBuildTest, BothBuildersOfTheLastTwoWallsOfADoorlessRoomEndOutside) {
		bothBuildersEndOutside(false);
	}

	// The same, with both walls finishing in one ActionSystem pass: the first flips built inside it, and
	// the second then waits for its builder.
	TEST_F(AIDecisionWallBuildTest, BothBuildersEndOutsideWhenTheLastTwoWallsFinishInOnePass) {
		bothBuildersEndOutside(true);
	}

	// The builder inside is done with his wall, and has yet to pick what he does next, as the other wall, built from
	// outside, would shut him in.
	TEST_F(AIDecisionWallBuildTest, ABuilderDoneInsideIsNotShutInByTheWallFinishedInTheSamePass) {
		bothBuildersEndOutside(true, {4.0F, 1.2F});
	}

	// A builder on his way to the inside of a wall that closes nothing turns to its outside once a wall
	// completing beside it makes it the closing wall.
	TEST_F(AIDecisionWallBuildTest, ABuilderWalkingToTheInsideTurnsOutsideWhenTheLoopCloses) {
		runConstructionSystem();
		wall({2.0F, 6.0F}, {6.0F, 6.0F}, true);
		wall({6.0F, 6.0F}, {6.0F, 2.0F}, true);
		const construction::SegmentId westWall = wall({2.0F, 6.0F}, {2.0F, 2.0F}, false);
		wallSite(wall({6.0F, 2.0F}, {2.0F, 2.0F}, false), {4.0F, 2.0F});
		const EntityID builder = idleColonist({4.0F, 5.5F});
		nav->finishPendingBuilds();

		world->update(kTick);
		ASSERT_TRUE(building(builder));
		ASSERT_GT(world::offset(kLanding, getTask(builder)->targetPosition).y, kWallY) << "the wall closes nothing yet: he takes the inside, his side";
		ASSERT_EQ(getTask(builder)->state, TaskState::Moving);

		construction.setSegmentState(westWall, construction::FoundationState::Built);
		bool turned = false;
		for (int tick = 0; tick < 20 && !turned; ++tick) {
			world->update(kTick);
			turned = building(builder) && world::offset(kLanding, getTask(builder)->targetPosition).y < kWallY - kClear;
		}
		EXPECT_TRUE(turned) << "still bound for (" << world::offset(kLanding, getTask(builder)->targetPosition).x << ", " << world::offset(kLanding, getTask(builder)->targetPosition).y << ")";
	}

	// A builder at a wall held by a colonist the player controls is free to leave it: a critical need takes
	// him away.
	TEST_F(AIDecisionWallBuildTest, ABuilderAtAHeldWallLeavesForACriticalNeed) {
		runConstruction();
		const EntityID wallEntity = wallSite(wall({2.0F, kWallY}, {6.0F, kWallY}, false), {4.0F, kWallY}, 2.0F);
		const EntityID holding = addLookout({4.0F, kWallY});
		world->addComponent<PlayerControlled>(holding, PlayerControlled{});
		// The bush's definition is registered before the chains are wired, whose queries read it then.
		const uint32_t berryBush = registerBerryBush(assets::AssetRegistry::Get());
		const EntityID builder = idleColonist({4.0F, -1.0F});
		makeHuman(builder);
		nav->finishPendingBuilds();

		const auto* site = world->getComponent<StructureBlueprint>(wallEntity);
		for (int tick = 0; tick < 120 && !(site->workDone >= site->workTotal && site->workTotal > 0.0F); ++tick) {
			world->update(kTick);
		}
		ASSERT_GE(site->workDone, site->workTotal) << "the work never finished";
		ASSERT_FALSE(built(wallEntity)) << "the wall must be held";
		ASSERT_TRUE(building(builder));

		addKnownEntity(builder, {0.0F, -3.0F}, berryBush, assets::CapabilityType::Harvestable);
		setNeedValue(builder, "hunger", 5.0F);
		bool left = false;
		for (int tick = 0; tick < 20 && !left; ++tick) {
			world->update(kTick);
			left = running(builder, "human/fetch_food");
		}
		EXPECT_TRUE(left) << "still on " << getTask(builder)->reason;
		EXPECT_FALSE(built(wallEntity));
	}

	// Others crowding in can push a builder off his spot and over the line of the wall, which doesn't block while it is a
	// plan. At the last wall of a doorless room he is then the one it would shut in, and he goes back out.
	class ClosingWallTest : public AIDecisionWallBuildTest {
	  protected:
		void SetUp() override {
			AIDecisionWallBuildTest::SetUp();
			if (construction::tooCloseToPole(kLanding)) {
				GTEST_SKIP() << "nobody builds this near a pole";
			}
			runConstruction();
			wall({6.0F, kWallY}, {6.0F, 6.0F}, true);
			wall({6.0F, 6.0F}, {2.0F, 6.0F}, true);
			wall({2.0F, 6.0F}, {2.0F, kWallY}, true);
			closing = wallSite(wall({2.0F, kWallY}, {6.0F, kWallY}, false), {4.0F, kWallY}, 20.0F);
		}

		// A rock 0.55 m outside its line, `halfLength` either way from its middle.
		void rockOutside(float halfLength) {
			assets::AssetDefinition rock;
			rock.defName = "Test_RockByTheWall";
			rock.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {halfLength, 0.4F}});
			assets::AssetRegistry::Get().registerTestDefinition(std::move(rock));
			const world::WorldPoint			  rockAt = kLanding + glm::vec2{4.0F, kWallY - 0.55F - 0.4F};
			assets::AsyncChunkPlacementResult placed;
			placed.coord = rockAt.chunk();
			placed.spatialIndex.insert({.defName = "Test_RockByTheWall", .offset = assets::ChunkOffset::of(rockAt)});
			obstacles.storeChunkResult(std::move(placed));
			placeNothingElsewhere(obstacles);
			nav->setPlacementData(&obstacles);
		}

		[[nodiscard]] bool isWorking(EntityID builder) { return ecs::testing::isPerforming(*world->getComponent<Action>(builder), "build"); }
		[[nodiscard]] glm::vec2 at(EntityID who) { return world::offset(kLanding, world->getComponent<ecs::Location>(who)->point); }
		void					put(EntityID who, glm::vec2 where) { ecs::setPosition(*world, who, kLanding + where); }

		void startWork(const std::vector<EntityID>& builders) {
			nav->finishPendingBuilds();
			const auto allWork = [&] { return std::ranges::all_of(builders, [this](EntityID each) { return isWorking(each); }); };
			for (int tick = 0; tick < 100 && !allWork(); ++tick) {
				world->update(kTick);
			}
			ASSERT_TRUE(allWork());
			ASSERT_FALSE(built(closing));
			for (const EntityID builder : builders) {
				ASSERT_LT(at(builder).y, kWallY);
			}
		}

		// A minute at the most; `each` after every update.
		void untilBuilt(const std::function<void()>& each = [] {}) {
			for (int tick = 0; tick < 600 && !built(closing); ++tick) {
				world->update(kTick);
				for (auto [colonist, task] : world->view<Task>()) {
					if (task.instanceId != 0 && task.instanceId != std::exchange(taskOf[colonist], task.instanceId)) {
						++begun[colonist];
					}
				}
				each();
			}
			const auto* site = world->getComponent<StructureBlueprint>(closing);
			EXPECT_TRUE(built(closing)) << site->workDone << " of " << site->workTotal << " work";
		}

		EntityID closing = kInvalidEntity;
		/// The tasks begun while the wall waited, with the ones they were on as it began to.
		std::map<EntityID, int>			  begun;
		std::map<EntityID, std::uint64_t> taskOf;
	};

	// The work is done by the time he is out again, and what he has in his pack stays there.
	TEST_F(ClosingWallTest, ABuilderPushedOverItsLineGoesBackOutAndFinishesIt) {
		const EntityID builder = idleColonist({4.0F, 0.5F});
		auto*		   pack = world->getComponent<Inventory>(builder);
		addItem(*pack, "Berry", 3);
		const std::uint32_t held = pack->getQuantity("Berry");
		ASSERT_GT(held, 0U);
		ASSERT_NO_FATAL_FAILURE(startWork({builder}));
		auto* site = world->getComponent<StructureBlueprint>(closing);
		site->workDone = site->workTotal;

		put(builder, {4.0F, kWallY + 0.12F});
		untilBuilt();
		EXPECT_FALSE(insideSquare(at(builder))) << "(" << at(builder).x << ", " << at(builder).y << ")";
		EXPECT_EQ(world->getComponent<Inventory>(builder)->getQuantity("Berry"), held);
		EXPECT_LE(begun[builder], 2) << "the one he was on, and the one he went out and finished it by";
	}

	// Three over the line at once, one of them pushed in again as he gets out, and one who stays outside all along: he works on
	// undisturbed.
	TEST_F(ClosingWallTest, SeveralPushedOverItsLineAllGoBackOut) {
		const std::vector<EntityID> pushed{idleColonist({3.2F, 0.5F}), idleColonist({4.0F, 0.5F}), idleColonist({4.8F, 0.5F})};
		const EntityID				outside = idleColonist({4.4F, 0.0F});
		ASSERT_NO_FATAL_FAILURE(startWork({pushed[0], pushed[1], pushed[2], outside}));
		const auto his = getTask(outside)->instanceId;

		put(pushed[0], {3.2F, kWallY + 0.01F});
		put(pushed[1], {4.0F, kWallY + 0.12F});
		put(pushed[2], {4.8F, kWallY + 2.5F});
		bool again = false;
		untilBuilt([&] {
			if (!again && at(pushed[0]).y < kWallY && !built(closing)) {
				put(pushed[0], {3.2F, kWallY + 0.12F});
				again = true;
			}
			EXPECT_TRUE(built(closing) || (isWorking(outside) && getTask(outside)->instanceId == his)) << "the one outside was interrupted";
		});
		EXPECT_TRUE(again) << "test setup: one pushed in twice";
		for (const EntityID builder : pushed) {
			EXPECT_FALSE(insideSquare(at(builder))) << "(" << at(builder).x << ", " << at(builder).y << ")";
		}
		for (const auto& [colonist, tasks] : begun) {
			EXPECT_LE(tasks, 3) << "the one he was on, and one each time he is pushed in";
		}
	}

	// A rock just outside its middle leaves only ground close to its line there, within reach of somebody just inside.
	TEST_F(ClosingWallTest, WithARockOutsideABuilderPushedOverItsLineGoesBackOut) {
		ASSERT_NO_FATAL_FAILURE(rockOutside(0.4F));
		const EntityID builder = idleColonist({4.0F, 0.2F});
		ASSERT_NO_FATAL_FAILURE(startWork({builder}));

		put(builder, {4.0F, kWallY + 0.05F});
		untilBuilt();
		EXPECT_FALSE(insideSquare(at(builder))) << "(" << at(builder).x << ", " << at(builder).y << ")";
		EXPECT_LE(begun[builder], 2);
	}

	// The same rock all along it leaves no place but the close ones: it is built from there.
	TEST_F(ClosingWallTest, WithARockAllAlongItIsStillBuilt) {
		ASSERT_NO_FATAL_FAILURE(rockOutside(2.5F));
		const EntityID builder = idleColonist({4.0F, 0.2F});
		ASSERT_NO_FATAL_FAILURE(startWork({builder}));
		untilBuilt();
	}

	// Somebody inside who doesn't build it, asleep or with nothing to do, makes its builder start no more often.
	TEST_F(ClosingWallTest, SomebodyElseInsideDoesNotMakeItsBuilderStartOver) {
		const EntityID sleeper = idleColonist({4.0F, 4.0F});
		makeHuman(sleeper);
		setNeedValue(sleeper, "energy", 1.0F);
		const EntityID idler = idleColonist({5.0F, 5.0F});
		setWorkPriority(*world, ecs::testing::shippedEntries().workRows, idler, ecs::testing::shippedEntries().findWorkRow("construction"), kWorkForbidden);
		const EntityID builder = idleColonist({4.0F, 0.5F});
		ASSERT_NO_FATAL_FAILURE(startWork({builder}));
		ASSERT_TRUE(running(sleeper, "human/sleep"));
		ASSERT_TRUE(insideSquare(at(idler)) && !building(idler));
		const auto his = getTask(builder)->instanceId;
		untilBuilt([&] { EXPECT_TRUE(built(closing) || getTask(builder)->instanceId == his); });
		EXPECT_TRUE(running(sleeper, "human/sleep"));
	}

	// The last two walls of a doorless square, each worked from inside by its own builder. The first done
	// frees its builder inside, and he goes out to eat while the other is sent round: the closing wall waits
	// for him too, as he is on his way out, and both end outside.
	TEST_F(AIDecisionWallBuildTest, AColonistOnHisWayOutIsWaitedForWhenTheLastWallCloses) {
		runConstruction();
		wall({2.0F, 6.0F}, {6.0F, 6.0F}, true);
		wall({6.0F, 6.0F}, {6.0F, 2.0F}, true);
		const EntityID west = wallSite(wall({2.0F, 6.0F}, {2.0F, 2.0F}, false), {2.0F, 4.0F}, 10.0F);
		const EntityID north = wallSite(wall({6.0F, 2.0F}, {2.0F, 2.0F}, false), {4.0F, 2.0F}, 12.0F);
		const EntityID eater = idleColonist({2.8F, 4.0F});
		const EntityID northBuilder = idleColonist({4.0F, 2.8F});
		nav->finishPendingBuilds();

		int tick = 0;
		for (; tick < 300 && !built(west); ++tick) {
			world->update(kTick);
		}
		ASSERT_TRUE(built(west));
		ASSERT_FALSE(built(north)) << "the north wall must still be open when the west one completes";
		ASSERT_TRUE(insideSquare(world::offset(kLanding, world->getComponent<ecs::Location>(eater)->point))) << "he finished the west wall from inside";
		addKnownEntity(eater, {4.0F, -3.0F}, registerBerryBush(assets::AssetRegistry::Get()), assets::CapabilityType::Harvestable);
		setNeedValue(eater, "hunger", 5.0F);
		bool heldForHim = false;
		for (; tick < 600 && !built(north); ++tick) {
			world->update(kTick);
			const auto* northSite = world->getComponent<StructureBlueprint>(north);
			heldForHim = heldForHim || (northSite->workDone >= northSite->workTotal && !built(north) &&
										insideSquare(world::offset(kLanding, world->getComponent<ecs::Location>(eater)->point)) &&
										!insideSquare(world::offset(kLanding, world->getComponent<ecs::Location>(northBuilder)->point)));
		}
		ASSERT_TRUE(built(north)) << "the north wall never completed";
		EXPECT_TRUE(heldForHim) << "the north wall never sat at full work with only him inside";
		for (const EntityID colonist : {eater, northBuilder}) {
			const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			EXPECT_FALSE(insideSquare(at)) << "shut in at (" << at.x << ", " << at.y << ")";
		}
	}

	// A doorless building of two rooms, (2, 2) to (6, 6) and (6, 2) to (10, 6), whose last gaps are its west
	// wall and the partition between them, a builder on each, both starting in the west room. The partition's
	// builder works it from the west room, which is open while the west wall is; the west wall, which would
	// shut in both rooms, waits at full work for him until the partition is done, and both end outside.
	TEST_F(AIDecisionWallBuildTest, TheOuterWallWaitsForTheBuilderOfAPartitionInside) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		runConstruction();
		wall({2.0F, 2.0F}, {6.0F, 2.0F}, true);
		wall({6.0F, 2.0F}, {10.0F, 2.0F}, true);
		wall({10.0F, 2.0F}, {10.0F, 6.0F}, true);
		wall({10.0F, 6.0F}, {6.0F, 6.0F}, true);
		wall({6.0F, 6.0F}, {2.0F, 6.0F}, true);
		const EntityID partition = wallSite(wall({6.0F, 2.0F}, {6.0F, 6.0F}, false), {6.0F, 4.0F}, 40.0F);
		const EntityID west = wallSite(wall({2.0F, 6.0F}, {2.0F, 2.0F}, false), {2.0F, 4.0F}, 10.0F);
		const EntityID westBuilder = idleColonist({2.8F, 4.0F});
		const EntityID partitionBuilder = idleColonist({5.2F, 4.0F});
		nav->finishPendingBuilds();

		bool westHeldForThePartition = false;
		for (int tick = 0; tick < 600 && !(built(west) && built(partition)); ++tick) {
			world->update(kTick);
			const auto* westSite = world->getComponent<StructureBlueprint>(west);
			westHeldForThePartition = westHeldForThePartition || (westSite->workDone >= westSite->workTotal && !built(west) && !built(partition));
		}
		ASSERT_TRUE(built(west) && built(partition)) << "the walls never both completed";
		EXPECT_TRUE(westHeldForThePartition) << "the west wall never sat at full work while the partition was unfinished";
		for (const EntityID builder : {westBuilder, partitionBuilder}) {
			const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(builder)->point);
			EXPECT_FALSE(at.x > 2.0F && at.x < 10.0F && at.y > 2.0F && at.y < 6.0F) << "shut in at (" << at.x << ", " << at.y << ")";
		}
	}

	// Two doorless 4 m squares on foundations that meet, A (2, 2) to (6, 6) and B (6, 2) to (10, 6), each walled
	// flush on its four sides, so the two seam walls stand back to back. A crew raises the walls left as
	// blueprints, each builder by his own decisions, which the work totals and where they start steer; when every
	// wall is built, nobody is inside either room. `lone` lays A alone, with no foundation beside it.
	struct SeamCrewRun {
		const char*			   name; // the test's name
		const char*			   what;
		std::vector<int>	   blueprints;		// A's walls 0 to 3, then B's 4 to 7: north, east, south, west each
		std::vector<float>	   workTotals;		// per blueprint
		std::vector<glm::vec2> crew;			// where each builder starts
		int					   firstBuilt = -1; // the wall that completes first, when the run is about that order
		bool				   lone = false;
	};

	class AIDecisionSeamCrewTest : public AIDecisionWallBuildTest, public ::testing::WithParamInterface<SeamCrewRun> {
	  protected:
		void runCrew(const SeamCrewRun& run) {
			runConstruction();
			const auto square = [this](std::int64_t left) {
				const geometry::Ring ring{{left, 2000}, {left + 4000, 2000}, {left + 4000, 6000}, {left, 6000}};
				const auto			 commit = construction::test::commitFoundation(construction, construction::test::points(ring), "Wood");
				EXPECT_TRUE(commit.ok());
				construction.setState(commit.id, construction::FoundationState::Built);
				return commit.id;
			};
			std::vector<construction::FoundationId> hosts{square(2000)};
			if (!run.lone) {
				hosts.push_back(square(6000));
			}
			const std::int64_t inset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm + 2;
			struct Planned {
				int						index;
				construction::SegmentId segment;
				glm::vec2				middle;
			};
			std::vector<Planned> planned;
			for (std::size_t host = 0; host < hosts.size(); ++host) {
				const std::int64_t					   left = 2000 + 4000 * static_cast<std::int64_t>(host) + inset;
				const std::int64_t					   right = left + 4000 - 2 * inset;
				const std::int64_t					   bottom = 2000 + inset;
				const std::int64_t					   top = 6000 - inset;
				const std::array<geometry::Vec2i64, 4> corners{{{left, bottom}, {right, bottom}, {right, top}, {left, top}}};
				for (std::size_t edge = 0; edge < 4; ++edge) {
					const int	index = static_cast<int>(host * 4 + edge);
					const auto& from = corners[edge];
					const auto& to = corners[(edge + 1) % 4];
					const auto	commit = construction.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", hosts[host], construction.version());
					ASSERT_TRUE(commit.ok()) << run.what << ": wall " << index;
					if (std::ranges::find(run.blueprints, index) == run.blueprints.end()) {
						construction.setSegmentState(commit.id, construction::FoundationState::Built);
					} else {
						planned.push_back(
							{index, commit.id, {static_cast<float>(from.x + to.x) / 2000.0F, static_cast<float>(from.y + to.y) / 2000.0F}}
						);
					}
				}
			}
			std::vector<std::pair<int, EntityID>> sites;
			for (const Planned& wall : planned) {
				const auto work =
					run.workTotals[static_cast<std::size_t>(std::ranges::find(run.blueprints, wall.index) - run.blueprints.begin())];
				sites.emplace_back(wall.index, wallSite(wall.segment, wall.middle, work));
			}
			// Each builder has seen every wall, built or planned, so he walks round the built ones.
			std::vector<EntityID> builders;
			for (const glm::vec2 start : run.crew) {
				const EntityID builder = idleColonist(start);
				for (const construction::WallSegment& segment : construction.segments()) {
					world->getComponent<Memory>(builder)->rememberSegment(static_cast<std::uint64_t>(segment.id));
				}
				builders.push_back(builder);
			}
			nav->finishPendingBuilds();

			int		   first = -1;
			const auto allBuilt = [&] {
				return std::ranges::all_of(sites, [this](const auto& site) { return built(site.second); });
			};
			for (int tick = 0; tick < 6000 && !allBuilt(); ++tick) {
				world->update(kTick);
				for (const auto& [index, site] : sites) {
					if (first < 0 && built(site)) {
						first = index;
					}
				}
			}
			ASSERT_TRUE(allBuilt()) << run.what << ": the walls never all completed";
			if (run.firstBuilt >= 0) {
				EXPECT_EQ(first, run.firstBuilt) << run.what;
			}
			const std::vector<construction::RoomFace> rooms = construction::detectRooms(construction);
			ASSERT_EQ(rooms.size(), hosts.size()) << run.what;
			for (const EntityID builder : builders) {
				const glm::vec2			standing = world::offset(kLanding, world->getComponent<ecs::Location>(builder)->point);
				for (const construction::RoomFace& room : rooms) {
					const geometry::Vec2i64 point = room.frame.millimeters(world->getComponent<ecs::Location>(builder)->point);
					EXPECT_NE(construction::pointInRoom(point, room.ring, room.holes), geometry::PointInPolygon::Inside)
						<< run.what << ": a builder shut in at (" << standing.x << ", " << standing.y << ")";
				}
			}
		}
	};

	TEST_P(AIDecisionSeamCrewTest, NoBuilderEndsInsideASealedRoom) {
		runCrew(GetParam());
	}

	constexpr glm::vec2		 kInsideA{4.0F, 4.0F};
	constexpr glm::vec2		 kInsideAByTheSeam{4.5F, 4.0F}; // nearer the seam wall than the south one
	constexpr glm::vec2		 kInsideB{8.0F, 4.0F};
	constexpr glm::vec2		 kBelowTheSeam{6.0F, 0.5F};
	constexpr glm::vec2		 kAboveTheSeam{6.0F, 7.5F};
	constexpr glm::vec2		 kStep{0.5F, 0.5F};
	const std::vector<int>	 kEveryWall{0, 1, 2, 3, 4, 5, 6, 7};
	const std::vector<float> kEvenWork(8, 20.0F);

	// Every wall a blueprint, in a spread of crews and work; then A's seam wall built from B's ground while B is
	// open along its south, and B's from A's, the open side closed after it by another builder; then A alone,
	// the same guard with no seam. Both seam walls left after every outer wall is no order here: then the walls'
	// ends meet across the seam and close both squares into one room, so a seam wall left then is inside a
	// closed room from the start, and a builder there was shut in before it.
	INSTANTIATE_TEST_SUITE_P(
		Orders,
		AIDecisionSeamCrewTest,
		::testing::Values(
			SeamCrewRun{"TwoBuilders", "even work, a builder in A and one outside", kEveryWall, kEvenWork, {kInsideA, kBelowTheSeam}},
			SeamCrewRun{
				"ThreeBuilders",
				"even work, a builder in each room and one outside",
				kEveryWall,
				kEvenWork,
				{kInsideA, kInsideB, kBelowTheSeam}
			},
			SeamCrewRun{
				"SeamWallsSlowestAsMost",
				"the seam walls the most work, A's more",
				kEveryWall,
				{20, 80, 20, 20, 20, 20, 20, 60},
				{kInsideA, kInsideB, kBelowTheSeam}
			},
			SeamCrewRun{
				"SeamWallsSlowestBsMost",
				"the seam walls the most work, B's more",
				kEveryWall,
				{20, 60, 20, 20, 20, 20, 20, 80},
				{kInsideA, kInsideB, kBelowTheSeam}
			},
			SeamCrewRun{
				"SeamWallsSlowestFourBuilders",
				"the seam walls the most work, four builders",
				kEveryWall,
				{20, 60, 20, 20, 20, 20, 20, 60},
				{kInsideA, kInsideB, kBelowTheSeam, kAboveTheSeam}
			},
			SeamCrewRun{
				"SeamWallsQuickest",
				"the seam walls the least work",
				kEveryWall,
				{60, 10, 60, 60, 60, 60, 60, 10},
				{kInsideA, kInsideB, kBelowTheSeam}
			},
			SeamCrewRun{
				"BOuterWallsSlowest",
				"B's outer walls the most work",
				kEveryWall,
				{20, 20, 20, 20, 60, 80, 60, 20},
				{kInsideA, kInsideB, kAboveTheSeam}
			},
			SeamCrewRun{
				"AOuterWallsSlowest",
				"A's outer walls the most work",
				kEveryWall,
				{60, 20, 60, 80, 20, 20, 20, 20},
				{kInsideA, kInsideB, kAboveTheSeam}
			},
			SeamCrewRun{
				"FiveBuildersInside",
				"five builders starting inside",
				kEveryWall,
				{30, 20, 30, 30, 30, 30, 30, 20},
				{kInsideA, kInsideB, kInsideA + kStep, kInsideB + kStep, kInsideB - kStep}
			},
			SeamCrewRun{
				"SeamWallsThenASouthAsFirst",
				"A's south and both seam walls left, A's seam wall first",
				{1, 2, 7},
				{10, 40, 20},
				{kAboveTheSeam, kBelowTheSeam, kInsideAByTheSeam}
			},
			SeamCrewRun{
				"SeamWallsThenASouthBsFirst",
				"A's south and both seam walls left, B's seam wall first",
				{1, 2, 7},
				{20, 40, 10},
				{kAboveTheSeam, kBelowTheSeam, kInsideAByTheSeam}
			},
			SeamCrewRun{
				"AsSeamWallFromBThenBSouth",
				"A's seam wall from B's ground, then B's south",
				{1, 6},
				{20, 200},
				{{6.7F, 4.0F}, kAboveTheSeam},
				1
			},
			SeamCrewRun{
				"AsSeamWallFromBThenBSouthThreeBuilders",
				"A's seam wall from B's ground, then B's south, three builders",
				{1, 6},
				{20, 200},
				{{6.7F, 4.0F}, {6.7F, 3.0F}, kAboveTheSeam},
				1
			},
			SeamCrewRun{
				"BsSeamWallFromAThenASouth",
				"B's seam wall from A's ground, then A's south",
				{2, 7},
				{200, 20},
				{{5.3F, 4.0F}, kAboveTheSeam},
				7
			},
			SeamCrewRun{
				"BsSeamWallFromAThenASouthThreeBuilders",
				"B's seam wall from A's ground, then A's south, three builders",
				{2, 7},
				{200, 20},
				{{5.3F, 4.0F}, {5.3F, 3.0F}, kAboveTheSeam},
				7
			},
			SeamCrewRun{
				"LoneRoomThreeBuilders",
				"A alone, three builders inside",
				{0, 1, 2, 3},
				{20, 20, 20, 20},
				{kInsideA, kInsideA + kStep, kInsideA - kStep},
				-1,
				true
			},
			SeamCrewRun{
				"LoneRoomFourBuilders",
				"A alone, four builders, its east wall the most work",
				{0, 1, 2, 3},
				{20, 60, 20, 20},
				{kInsideA, kInsideA + kStep, kBelowTheSeam, kAboveTheSeam},
				-1,
				true
			}
		),
		[](const ::testing::TestParamInfo<SeamCrewRun>& info) { return std::string(info.param.name); }
	);

	// A boulder outside the middle of a wall: the ground at its middle stand point is taken, so the
	// builder stands farther along the same side, and the wall can be built.
	TEST_F(AIDecisionWallBuildTest, ABoulderOutsideTheMiddleOfAWallLeavesItBuildableFartherAlong) {
		assets::AssetDefinition boulder;
		boulder.defName = "Test_WallBoulder";
		boulder.label = boulder.defName;
		boulder.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.5F, 0.5F}});
		assets::AssetRegistry::Get().registerTestDefinition(std::move(boulder));
		assets::AsyncChunkPlacementResult placedBoulder{};
		placedBoulder.coord = fromLanding(4.0F, 1.3F).chunk();
		placedBoulder.spatialIndex.insert({.defName = "Test_WallBoulder", .offset = assets::ChunkOffset::of(fromLanding(4.0F, 1.3F))});
		obstacles.storeChunkResult(std::move(placedBoulder));
		placeNothingElsewhere(obstacles);
		nav->setPlacementData(&obstacles);

		const EntityID blueprint = wallSite(wall({2.0F, kWallY}, {6.0F, kWallY}, false), {4.0F, kWallY});
		const EntityID builder = idleColonist({4.0F, -1.0F});
		const glm::vec2 target = buildTargets({builder}).front();
		EXPECT_LT(target.y, kWallY - kClear) << "on his side, below the wall";
		EXPECT_GT(std::abs(target.x - 4.0F), 0.5F) << "clear of the boulder, farther along";
		EXPECT_FALSE(noGround(blueprint));
	}

	// Walls on the rivers fixture's ground: one whose only allowed side is in the water, and one across a
	// river from the colonist.
	class AIDecisionWallBuildRiverTest : public AIDecisionWallBuildTest {
	  protected:
		[[nodiscard]] world::globe::GroundKeeper* land() const override { return twoRiverLand(); }
	};

	// A doorless room whose closing wall stands well into the river: its outside is water, the
	// mesh's nearest ground for it is back across its line or on the far bank, and neither serves. The
	// builder inside is given nothing to build, and the wall says why.
	TEST_F(AIDecisionWallBuildRiverTest, AWallWithNoGroundOnItsAllowedSideIsNoSourceAndSaysWhy) {
		const float wallY = kRiverY - 0.5F;
		wall({6.0F, 14.0F}, {6.0F, wallY}, true);
		wall({2.0F, wallY}, {2.0F, 14.0F}, true);
		wall({2.0F, 14.0F}, {6.0F, 14.0F}, true);
		const EntityID blueprint = wallSite(wall({6.0F, wallY}, {2.0F, wallY}, false), {4.0F, wallY});
		const EntityID builder = idleColonist({4.0F, 15.0F});
		nav->finishPendingBuilds();
		world->update(kTick);

		const EvaluatedOption* option = buildOption(builder);
		ASSERT_NE(option, nullptr);
		EXPECT_EQ(option->status, OptionStatus::NoSource);
		EXPECT_FALSE(building(builder));
		EXPECT_TRUE(noGround(blueprint)) << "what the wall's panel shows";
	}

	// A wall on the far bank: both its sides can be stood on but he cannot get to either, so it is no
	// source for him, and the wall does not say it has no ground.
	TEST_F(AIDecisionWallBuildRiverTest, AWallWhoseSidesHeCannotReachIsNoSource) {
		const EntityID blueprint = wallSite(wall({2.0F, 27.0F}, {6.0F, 27.0F}, false), {4.0F, 27.0F});
		addLookout({4.0F, 29.0F}, kDefaultSightRadius);
		const EntityID builder = idleColonist(kStart);
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->connected(kLanding + kStart, fromLanding(4.0F, 27.5F)));
		world->update(kTick);

		const EvaluatedOption* option = buildOption(builder);
		ASSERT_NE(option, nullptr);
		EXPECT_EQ(option->status, OptionStatus::NoSource);
		EXPECT_FALSE(noGround(blueprint));
	}

	// A river 2 m wide along y = 4 m, ending 600 m east: a point on its far bank is a few metres off in a straight line and
	// 1.2 km round.
	class AIDecisionNarrowRiverTest : public AIDecisionFirstMeshTest {
	  protected:
		[[nodiscard]] world::globe::GroundKeeper* land() const override {
			static WateredLand narrow({{.west = -kPastTheLand, .east = 600.0, .y = 4.0, .halfWidth = 1.0}}, 600.0 + kPastTheEndMeters);
			return narrow.keeper();
		}
	};

	// A colonist wandering on the bank of a long narrow river, whose bank has been walked to the river's
	// end so the far bank is joined to his by meshed ground 1.2 km round, does not cross in 30 s. A wander
	// point across is connected and within the wander radius, so it may be picked; its route is the
	// 1.2 km way round.
	TEST_F(AIDecisionNarrowRiverTest, WanderBesideARiverNeverAsksAcrossIt) {
		constexpr glm::vec2 kStart{0.0F, 1.5F};
		const auto			colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		meshBand(*world, {kStart, {600.0F, kStart.y}});
		nav->finishPendingBuilds();
		ASSERT_TRUE(routesTo(*nav, kStart, {0.0F, 7.0F})) << "the far bank is joined round the river's end";

		float farthest = 0.0F;
		for (int i = 0; i < 300; ++i) {
			world->update(kTick);
			const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			ASSERT_LT(at.y, 4.0F) << "crossed the river at update " << i;
			farthest = std::max(farthest, glm::distance(at, kStart));
		}
		EXPECT_GT(farthest, 2.0F) << "he never wandered";
	}

	// With nothing joining the far bank to his, a wander point across the river is not connected to him:
	// none is ever asked for (nav would refuse it at once), and his wanders all stay on his bank.
	TEST_F(AIDecisionNarrowRiverTest, WanderNeverAsksForAPointHeIsNotConnectedTo) {
		constexpr glm::vec2 kStart{0.0F, 1.5F};
		const auto			colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->connected(kLanding + kStart, fromLanding(0.0F, 7.0F))) << "the far bank is joined";

		const std::uint64_t refused	 = nav->routeStats().answeredAtOnce;
		const std::uint64_t asked	 = nav->routeStats().requests;
		int					wanders	 = 0;
		for (int i = 0; i < 300; ++i) {
			world->update(kTick);
			const Task& task = *getTask(colonist);
			if (wandering(colonist) && world::offset(kLanding, task.targetPosition) != world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)) {
				EXPECT_TRUE(nav->connected(kLanding + kStart, kLanding + (world::offset(kLanding, task.targetPosition)))) << "wandering to a point across, update " << i;
				++wanders;
			}
		}
		EXPECT_GT(nav->routeStats().requests, asked) << "he never wandered";
		EXPECT_GT(wanders, 0);

		// Nor is a place he slept at over there one to idle about: he can't get to it.
		LastPlaces& last = world->getComponent<Memory>(colonist)->lastPlaces;
		last.note(assets::CandidateSource::PlaceSlept, fromLanding(0.0F, 7.0F));
		last.note(assets::CandidateSource::PlaceWorked, fromLanding(3.0F, 1.5F));
		last.idle.reset();
		for (int i = 0; i < 300 && !last.idle.has_value(); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(last.idle.has_value());
		EXPECT_EQ(last.idle->drawnFrom, assets::CandidateSource::PlaceWorked);
		EXPECT_EQ(nav->routeStats().answeredAtOnce, refused) << "a wander point was refused at once";
	}

	// The only food is across, about 70 m round: it is taken.
	TEST_F(AIDecisionNearFordTest, OnlyFoodAcrossIsTakenTheWayRound) {
		const auto colonist = hungryColonistKnowing({kAcross});
		EXPECT_TRUE(isNear(hungerTarget(colonist), kAcross));
	}

	// The way round is shorter than the 40 m walk back: the bush across is taken.
	TEST_F(AIDecisionCloseFordTest, BushAcrossWinsOverALongerWalkBack) {
		const auto colonist = hungryColonistKnowing({kAcross, kBehind});
		EXPECT_TRUE(isNear(hungerTarget(colonist), kAcross));
	}

	// The ford is 300 m off and the way round has been walked. The only food is across: the colonist
	// takes it by the way round, however far. A player's order across routes round the ford the same
	// way, and the colonist arrives.
	using AIDecisionMidFordTest = AIDecisionFordTest<300>;
	TEST_F(AIDecisionMidFordTest, OnlyFoodAcrossIsTakenRoundAFarFord) {
		walkTheWayRound();
		const auto colonist = hungryColonistKnowing({kAcross});
		EXPECT_TRUE(isNear(hungerTarget(colonist), kAcross));
	}

	TEST_F(AIDecisionMidFordTest, PlayerOrderAcrossTheRiverWalksRoundTheFord) {
		walkTheWayRound();
		const auto colonist = hungryColonistKnowing({kAcross});
		auto& ai = world->getSystem<AIDecisionSystem>();
		ai.enterControl(colonist);
		ASSERT_EQ(ai.issuePlayerMoveOrder(colonist, kLanding + kAcross), std::optional<world::WorldPoint>(kLanding + kAcross));
		for (int i = 0; i < kRouteAnswerTicks && getTask(colonist)->navState == NavState::AwaitingRoute; ++i) {
			world->update(kTick);
		}
		const NavPath* route = world->getComponent<NavPath>(colonist);
		ASSERT_TRUE(route != nullptr && route->valid) << "no route round the ford";
		const ecs::Location& atLocation = *world->getComponent<ecs::Location>(colonist);
		float			 east = 0.0F;
		for (int i = 0; i < 4000 && glm::distance(world::offset(kLanding, atLocation.point), kAcross) > 0.3F; ++i) {
			world->update(kTick);
			east = std::max(east, world::offset(kLanding, atLocation.point).x);
		}
		EXPECT_LT(glm::distance(world::offset(kLanding, atLocation.point), kAcross), 0.3F) << "never arrived";
		EXPECT_GT(east, 300.0F) << "it went round the ford";
	}

	// The twins with the way round never walked: the food across is not taken, and a player's order
	// across reads no known way, never a wait for ground.
	TEST_F(AIDecisionMidFordTest, OnlyFoodAcrossIsNotTakenWithTheWayRoundUnwalked) {
		expectFoodAcrossUnreached(hungryColonistKnowing({kAcross}));
	}

	TEST_F(AIDecisionMidFordTest, PlayerOrderAcrossTheUnwalkedRiverIsNoKnownWay) {
		const auto colonist = hungryColonistKnowing({kAcross});
		auto&	   ai		= world->getSystem<AIDecisionSystem>();
		ai.enterControl(colonist);
		ASSERT_EQ(ai.issuePlayerMoveOrder(colonist, kLanding + kAcross), std::optional<world::WorldPoint>(kLanding + kAcross));
		for (int i = 0; i < kRouteAnswerTicks && getTask(colonist)->navState == NavState::AwaitingRoute; ++i) {
			world->update(kTick);
		}
		EXPECT_EQ(getTask(colonist)->navState, NavState::CantFindWayTo);
	}

	// The only food is 10 m across the river and 1.5 km round its end, over a bank walked to the end: the
	// colonist sets off, goes round the river's end and arrives, and the trace never says "no source".
	using AIDecisionLongFordTest = AIDecisionFordTest<750>;
	TEST_F(AIDecisionLongFordTest, OnlyFoodRoundALongRiverIsReached) {
		walkTheWayRound();
		const auto		 colonist = hungryColonistKnowing({kAcross});
		const ecs::Location& atLocation		  = *world->getComponent<ecs::Location>(colonist);
		bool			 noRoute  = false;
		float			 east	  = 0.0F;
		float			 lastDecision = -1.0F;
		for (int i = 0; i < 20000 && glm::distance(world::offset(kLanding, atLocation.point), kAcross) > 1.5F; ++i) {
			world->update(kTick);
			east = std::max(east, world::offset(kLanding, atLocation.point).x);
			const auto* trace = getTrace(colonist);
			if (trace->evaluatedAt == lastDecision) {
				continue;
			}
			lastDecision		= trace->evaluatedAt;
			const auto* hunger = findOption(*trace, isHungerNeedOption);
			ASSERT_NE(hunger, nullptr);
			noRoute = noRoute || hunger->status == OptionStatus::NoSource;
		}
		EXPECT_FALSE(noRoute) << "the trace said no source";
		EXPECT_LE(glm::distance(world::offset(kLanding, atLocation.point), kAcross), 1.5F) << "never arrived; reached x " << east;
		EXPECT_GT(east, 750.0F) << "it went round the river's end";
	}

	// The twin with the bank never walked: the only food is not taken.
	TEST_F(AIDecisionLongFordTest, OnlyFoodRoundAnUnwalkedLongRiverIsNotTaken) {
		expectFoodAcrossUnreached(hungryColonistKnowing({kAcross}));
	}

	// A goal-driven harvest, end to end with the real AI, MovementSystem and ActionSystem: the colonist
	// walks to the stand point beside the tree's collider (read from the placement data), the harvest
	// starts there and completes. A wide tree and a narrow one, from the west and from the south.
	class AIDecisionHarvestStandTest : public AIDecisionFirstMeshTest {
	  protected:
		void SetUp() override {
			AIDecisionFirstMeshTest::SetUp();
			world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			world->getSystem<ActionSystem>().setTakeSourceCallback(
				[this](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float seconds) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
					return takeWorldSource(trees, *world, pendingRemoval, defName, kLanding + glm::vec2{x, y}, take, seconds);
				}
			);
			world->getSystem<AIDecisionSystem>().setSourceRegrowthCallback([this](uint32_t defNameId, world::WorldPoint point, double now) {
				return worldSourceRegrowingUntil(trees, defNameId, point, now);
			});
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_BerryNeed";
			recipe.label   = recipe.defName;
			recipe.inputs.push_back({"Berry", 3});
			recipe.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		}

		// A berry tree whose collider is a square of this half-extent.
		static std::string registerTree(float halfExtent) {
			assets::AssetDefinition tree;
			tree.defName					 = halfExtent > 0.5F ? "Test_WideBerryTree" : "Test_NarrowBerryTree";
			tree.label						 = tree.defName;
			tree.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {halfExtent, halfExtent}});
			tree.capabilities.harvestable	 = assets::HarvestableCapability{};
			tree.capabilities.harvestable->yieldDefName = "Berry";
			tree.capabilities.harvestable->amountMin	= 2;
			tree.capabilities.harvestable->amountMax	= 2;
			tree.capabilities.harvestable->durability	= 10.0F;
			tree.capabilities.harvestable->destructive	= false;
			tree.capabilities.harvestable->regrowthTime = 600.0F;
			std::string name = tree.defName;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(tree));
			return name;
		}

		// A placed obstacle that yields nothing, a square of this half-extent.
		static std::string registerBoulder(float halfExtent) {
			assets::AssetDefinition boulder;
			boulder.defName = "Test_Boulder" + std::to_string(static_cast<int>(halfExtent * 10.0F));
			boulder.label	= boulder.defName;
			boulder.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {halfExtent, halfExtent}});
			std::string name = boulder.defName;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(boulder));
			return name;
		}

		void placeTrees(const std::vector<std::pair<std::string, glm::vec2>>& at) {
			std::map<world::ChunkCoordinate, assets::AsyncChunkPlacementResult> placed;
			for (const auto& [defName, position] : at) {
				const world::WorldPoint tree = kLanding + position;
				placed[tree.chunk()].spatialIndex.insert({.defName = defName, .offset = assets::ChunkOffset::of(tree)});
			}
			for (auto& [chunk, inIt] : placed) {
				inIt.coord = chunk;
				trees.storeChunkResult(std::move(inIt));
			}
			placeNothingElsewhere(trees);
			nav->setPlacementData(&trees);
		}

		// Twelve trunks 0.7 m round `centre`, touching: nothing a mover's disc fits through.
		static void appendTrunkRing(std::vector<std::pair<std::string, glm::vec2>>& placed, glm::vec2 centre) {
			assets::AssetDefinition trunk;
			trunk.defName = "Test_ThicketTrunk";
			trunk.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
			assets::AssetRegistry::Get().registerTestDefinition(std::move(trunk));
			for (int k = 0; k < 12; ++k) {
				const float angle = 6.2831853F * static_cast<float>(k) / 12.0F;
				placed.emplace_back("Test_ThicketTrunk", centre + 0.7F * glm::vec2{std::cos(angle), std::sin(angle)});
			}
		}

		// The ring less its trunk on the +x side: a gap of about 0.33 m, which joins its inside to the outside
		// for connected (zero width) and lets no mover's disc (0.6 m) through.
		static void appendTrunkRingWithGap(std::vector<std::pair<std::string, glm::vec2>>& placed, glm::vec2 centre) {
			appendTrunkRing(placed, centre);
			placed.erase(placed.end() - 12);
		}

		// Twenty-six trunks 1.6 m round `centre`, overlapping, less the one on the +x side: a gap of about
		// 0.37 m, which joins the inside to the outside for connected and lets no mover's disc through. The
		// inside holds a mover, or a tree and a stand point beside it.
		static void appendWideTrunkRingWithGap(std::vector<std::pair<std::string, glm::vec2>>& placed, glm::vec2 centre) {
			assets::AssetDefinition trunk;
			trunk.defName = "Test_ThicketTrunk";
			trunk.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
			assets::AssetRegistry::Get().registerTestDefinition(std::move(trunk));
			for (int k = 1; k < 26; ++k) {
				const float angle = 6.2831853F * static_cast<float>(k) / 26.0F;
				placed.emplace_back("Test_ThicketTrunk", centre + 1.6F * glm::vec2{std::cos(angle), std::sin(angle)});
			}
		}

		// Placed obstacles far off in chunk (1, 0), meshed by a mover standing among them; churn() fells
		// one every kChurnTicks ticks. Each felling moves the connectivity epoch, as obstacles felled
		// anywhere in a busy colony do.
		void startChurn() {
			const std::string boulder = registerBoulder(0.3F);
			for (int k = 0; k < 160; ++k) {
				churnLeft.push_back({boulder, glm::vec2{700.0F + 2.0F * static_cast<float>(k % 20), 100.0F + 2.0F * static_cast<float>(k / 20)}});
			}
			placeTrees(churnLeft);
			addLookout({720.0F, 108.0F});
		}
		void churn(int tick) {
			if (tick % kChurnTicks != 0 || churnLeft.empty()) {
				return;
			}
			const auto& [defName, at] = churnLeft.back();
			EXPECT_TRUE(trees.removeEntity((kLanding + glm::vec2(at.x, at.y)).chunk(), kLanding + at, defName));
			churnLeft.pop_back();
		}
		static constexpr int							 kChurnTicks = 4;
		std::vector<std::pair<std::string, glm::vec2>> churnLeft;

		// A thirsty colonist walking to water at `water` from beside a placed obstacle at `rock` with nothing
		// clear near its middle, over ground walked, put down in its middle mid-walk: the snap holds him,
		// and his replan from there is no known way.
		EntityID thirstyColonistHeldBySnap(const std::string& boulder, glm::vec2 rock, glm::vec2 water) {
			placeTrees({{boulder, rock}});
			// Ground he has walked round about, so being put down or let go nearby brings no new ground.
			addLookout(rock, 3.0F * kDefaultSightRadius);
			const auto colonist = createHuman(rock + glm::vec2{0.0F, -10.0F});
			satisfyAllNeeds(*getNeeds(colonist));
			addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
			setNeedValue(colonist, "thirst", 30.0F);
			addKnownEntity(colonist, water, kWaterDefId, assets::CapabilityType::Drinkable);
			nav->finishPendingBuilds();
			for (int i = 0; i < 2 * kRouteAnswerTicks && !followingRoute(colonist); ++i) {
				world->update(kTick);
			}
			EXPECT_TRUE(followingRoute(colonist)) << "never set off for the water";
			// In its middle with his route gone (as when the snap has held him past a stale route), nothing
			// clear lies within the snap's reach.
			ecs::setPosition(*world, colonist, kLanding + rock);
			world->getComponent<NavPath>(colonist)->valid  = false;
			for (int i = 0; i < kRouteAnswerTicks && !getTask(colonist)->awaitingSnap; ++i) {
				world->update(kTick);
			}
			return colonist;
		}

		// A station at `at` whose job needs berries, so a cut of a berry tree is wanted (committed_work).
		EntityID addCutFor(glm::vec2 at) {
			GoalTaskRegistry::Get().clear();
			const EntityID station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + at);
			world->addComponent<WorkQueue>(station).addJob("Recipe_BerryNeed", 1);
			world->addComponent<Inventory>(station, Inventory::createForStorage());
			GoalTask craft;
			craft.type				  = GoalType::Craft;
			craft.owner				  = GoalOwner::CraftingGoalSystem;
			craft.destinationEntity	  = station;
			craft.destinationPosition = kLanding + at;
			craft.status			  = GoalStatus::Blocked;
			GoalTask cut;
			cut.type				= GoalType::Harvest;
			cut.destinationEntity	= station;
			cut.destinationPosition = kLanding + at;
			cut.yieldDefNameId		= assets::AssetRegistry::Get().getDefNameId("Berry");
			cut.status				= GoalStatus::Available;
			cut.owner				= GoalOwner::CraftingGoalSystem;
			cut.parentGoalId		= GoalTaskRegistry::Get().createGoal(std::move(craft));
			GoalTaskRegistry::Get().createGoal(std::move(cut));
			return station;
		}

		// One harvest of the tree at `tree` by a colonist starting at `from`, whose disc meshes the tree.
		// Checks where it stood when the harvest started, clear of every collider, and that it completed.
		void harvestFrom(const std::string& defName, float halfExtent, glm::vec2 tree, glm::vec2 from) {
			SCOPED_TRACE(defName + " from (" + std::to_string(from.x) + ", " + std::to_string(from.y) + ")");
			const EntityID station = addCutFor(from);

			const EntityID colonist = createHuman(from);
			satisfyAllNeeds(*getNeeds(colonist));
			addKnownEntity(colonist, tree, assets::AssetRegistry::Get().getDefNameId(defName), assets::CapabilityType::Harvestable);
			nav->finishPendingBuilds();
			ASSERT_FALSE(nav->isValidPosition(kLanding + tree)) << "the tree's collider is placed";

			std::optional<glm::vec2> startedAt;
			bool					 harvested = false;
			const uint32_t			 treeId	   = assets::AssetRegistry::Get().getDefNameId(defName);
			const auto&				 time	   = world->getSystem<TimeSystem>();
			for (int i = 0; i < 600 && !harvested; ++i) {
				world->update(kTick);
				const Action& action = *world->getComponent<Action>(colonist);
				if (!startedAt.has_value() && action.isActive() && action.values != nullptr && action.values->id == "harvest") {
					startedAt = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
				}
				harvested = worldSourceRegrowingUntil(trees, treeId, kLanding + tree, time.simulationSeconds()).has_value();
			}
			ASSERT_TRUE(startedAt.has_value()) << "the harvest never started";
			EXPECT_TRUE(harvested) << "the harvest never completed";
			EXPECT_TRUE(nav->isValidPosition(kLanding + *startedAt)) << "it stood inside a collider";
			const glm::vec2 off = glm::abs(*startedAt - tree);
			EXPECT_GT(std::max(off.x, off.y), halfExtent) << "it stood inside the collider";
			EXPECT_LT(glm::distance(*startedAt, tree), halfExtent * 1.5F + 1.0F) << "it stood away from the tree";
			EXPECT_GT(glm::dot(*startedAt - tree, from - tree), 0.0F) << "it went round to the far side";
			world->destroyEntity(colonist);
			world->destroyEntity(station);
		}

		assets::PlacementExecutor				   trees{assets::AssetRegistry::Get()};
		std::vector<EntityID>					   pendingRemoval;
	};

	TEST_F(AIDecisionHarvestStandTest, WideTreeIsHarvestedFromItsStandPoint) {
		const std::string tree = registerTree(1.0F);
		const glm::vec2	  a{20.0F, 20.0F};
		const glm::vec2	  b{60.0F, 20.0F};
		const glm::vec2	  c{20.0F, 60.0F};
		const glm::vec2	  d{60.0F, 60.0F};
		placeTrees({{tree, a}, {tree, b}, {tree, c}, {tree, d}});
		harvestFrom(tree, 1.0F, a, a + glm::vec2{-12.0F, 0.0F});
		harvestFrom(tree, 1.0F, b, b + glm::vec2{0.0F, 12.0F});
		harvestFrom(tree, 1.0F, c, c + glm::vec2{-12.0F, 0.0F});
		harvestFrom(tree, 1.0F, d, d + glm::vec2{0.0F, 12.0F});
	}

	TEST_F(AIDecisionHarvestStandTest, NarrowTreeIsHarvestedFromItsStandPoint) {
		const std::string tree = registerTree(0.2F);
		const glm::vec2	  a{20.0F, 20.0F};
		const glm::vec2	  b{60.0F, 20.0F};
		const glm::vec2	  c{20.0F, 60.0F};
		const glm::vec2	  d{60.0F, 60.0F};
		placeTrees({{tree, a}, {tree, b}, {tree, c}, {tree, d}});
		harvestFrom(tree, 0.2F, a, a + glm::vec2{-12.0F, 0.0F});
		harvestFrom(tree, 0.2F, b, b + glm::vec2{0.0F, 12.0F});
		harvestFrom(tree, 0.2F, c, c + glm::vec2{-12.0F, 0.0F});
		harvestFrom(tree, 0.2F, d, d + glm::vec2{0.0F, 12.0F});
	}

	// A tree ringed by other trunks, so every spot just outside its collider is inside a neighbour's: there
	// is nowhere to stand to work it, so neither the cut nor gathering food from it is offered, and no
	// route to it is asked. He goes on to something else and never stands on a failure.
	TEST_F(AIDecisionHarvestStandTest, TreeInAThicketHasNoKnownWay) {
		const std::string tree = registerTree(0.2F);
		const glm::vec2	  a{20.0F, 20.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed{{tree, a}};
		appendTrunkRing(placed, a);
		placeTrees(placed);
		addCutFor(a + glm::vec2{-12.0F, 0.0F});

		const EntityID colonist = createHuman(a + glm::vec2{-12.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, a, assets::AssetRegistry::Get().getDefNameId(tree), assets::CapabilityType::Harvestable);
		nav->finishPendingBuilds();

		int	 failures = 0;
		bool harvestStarted = false;
		for (int i = 0; i < 300; ++i) {
			const bool wasFailed = getTask(colonist)->navState == NavState::CantFindWayTo;
			world->update(kTick);
			const Task* task = getTask(colonist);
			failures += !wasFailed && task->navState == NavState::CantFindWayTo && glm::distance(world::offset(kLanding, task->targetPosition), a) < 2.0F ? 1 : 0;
			harvestStarted = harvestStarted || performing(colonist, "harvest");
		}
		EXPECT_FALSE(harvestStarted);
		EXPECT_EQ(failures, 0) << "a route to a tree with nowhere to stand was asked";
		EXPECT_NE(getTask(colonist)->navState, NavState::CantFindWayTo) << "he stands on the failure";
	}

	// Two water points: the nearer is ringed by trunks with a gap too narrow for him, so connected (zero
	// width) joins it to him and only a route says no; the farther is open. The one request names both, its
	// answer picks the open one, and he drinks there. He never asks for the ringed one alone, never stands
	// on a failure, and never waits on a route for long.
	TEST_F(AIDecisionHarvestStandTest, SealedNearerWaterLosesToTheOpenOneInOneRequest) {
		constexpr glm::vec2							 kRinged{20.0F, 20.0F};
		constexpr glm::vec2							 kOpen{8.0F, 40.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		appendTrunkRingWithGap(placed, kRinged);
		placeTrees(placed);
		const auto colonist = createHuman({8.0F, 20.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, kRinged, kWaterDefId, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, kOpen, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->connected(fromLanding(8.0F, 20.0F), kLanding + kRinged)) << "the gap joins the ring's inside for connected";
		ASSERT_FALSE(routesTo(*nav, {8.0F, 20.0F}, kRinged)) << "and lets no mover through";

		int awaiting	 = 0;
		int longestAwait = 0;
		for (int i = 0; i < 600 && getNeeds(colonist)->get("thirst").value < 50.0F; ++i) {
			world->update(kTick);
			const Task* task = getTask(colonist);
			awaiting	 = task->navState == NavState::AwaitingRoute ? awaiting + 1 : 0;
			longestAwait = std::max(longestAwait, awaiting);
			EXPECT_FALSE(followingRoute(colonist) && task->workTarget() == kLanding + kRinged) << "walking for the ringed water, tick " << i;
		}
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F) << "never drank";
		EXPECT_FALSE(world->getComponent<SourceReachMemo>(colonist)->hasVerdict(placeKey(kLanding + kRinged, kWaterDefId)))
			<< "a route found no way to the ringed water: it was asked for alone";
		EXPECT_LE(longestAwait, kRouteAnswerTicks) << "he stood waiting on a route";
	}

	// Every water he knows is ringed with a gap too narrow for him. The one request naming both finds no
	// known way: a verdict on both, and no further request for either while nothing changes, though he
	// goes on deciding on the interval. A trunk by one gap felled moves the connectivity epoch: he asks
	// again, goes through, and drinks.
	TEST_F(AIDecisionHarvestStandTest, EverySourceSealedIsAskedOnceUntilAnObstacleGoes) {
		constexpr glm::vec2							 kRingedA{20.0F, 20.0F};
		constexpr glm::vec2							 kRingedB{20.0F, 40.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		appendTrunkRingWithGap(placed, kRingedA);
		appendTrunkRingWithGap(placed, kRingedB);
		placeTrees(placed);
		const auto colonist = createHuman({8.0F, 30.0F});
		// Ground he has walked round about, so his wandering while sealed in brings no new ground.
		addLookout({8.0F, 30.0F}, 3.0F * kDefaultSightRadius);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, kRingedA, kWaterDefId, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, kRingedB, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		const auto* memo = world->getComponent<SourceReachMemo>(colonist);
		const auto	sealed = [&] {
			 return memo->hasVerdict(placeKey(kLanding + kRingedA, kWaterDefId)) && memo->hasVerdict(placeKey(kLanding + kRingedB, kWaterDefId));
		};
		// Requests made in ticks that end with him on the thirst task (a wander asks for its own).
		const auto thirstRequests = [&](int ticks, int& decisions) {
			std::uint64_t asked		   = 0;
			auto		  lastDecision = getTrace(colonist)->evaluatedAt;
			for (int i = 0; i < ticks; ++i) {
				const std::uint64_t before = nav->routeStats().requests;
				world->update(kTick);
				const Task& task = *getTask(colonist);
				asked += running(colonist, "common/drink_at_water") ? nav->routeStats().requests - before : 0;
				decisions += getTrace(colonist)->evaluatedAt != lastDecision ? 1 : 0;
				lastDecision = getTrace(colonist)->evaluatedAt;
			}
			return asked;
		};

		int decisions = 0;
		EXPECT_EQ(thirstRequests(kRouteAnswerTicks, decisions), 1U) << "one request names both";
		ASSERT_TRUE(sealed()) << "no verdict on both";
		decisions					  = 0;
		constexpr int kTicksSealed	  = 50; // 5 s
		const std::uint64_t epoch	  = nav->connectivityEpoch();
		EXPECT_EQ(thirstRequests(kTicksSealed, decisions), 0U) << "asked again with nothing changed";
		ASSERT_EQ(nav->connectivityEpoch(), epoch);
		EXPECT_TRUE(sealed());
		EXPECT_GE(decisions, static_cast<int>(kTicksSealed * kTick) - 1) << "he stopped deciding";

		// The two trunks either side of ring A's gap (as appendTrunkRing places them): it opens to about 0.8 m.
		for (const int k : {1, 11}) {
			const float		angle  = 6.2831853F * static_cast<float>(k) / 12.0F;
			const glm::vec2 felled = kRingedA + 0.7F * glm::vec2{std::cos(angle), std::sin(angle)};
			ASSERT_TRUE(trees.removeEntity((kLanding + glm::vec2(felled.x, felled.y)).chunk(), kLanding + felled, "Test_ThicketTrunk"));
		}
		bool drank = false;
		for (int i = 0; i < 600 && !drank; ++i) {
			world->update(kTick);
			drank = getNeeds(colonist)->get("thirst").value > 50.0F;
		}
		EXPECT_NE(nav->connectivityEpoch(), epoch) << "felling a trunk left the epoch";
		EXPECT_TRUE(drank) << "never asked again once a way opened, or never got through";
	}

	// More known waters than one request names: the nearest kNearestOfCount are ringed with gaps too narrow
	// for him, the open one is farther than all of them. The first request names only the ringed ones and
	// finds no known way; the next decision names the next, the open one, and he drinks there.
	TEST_F(AIDecisionHarvestStandTest, WhenTheNearestFewAreSealedTheNextDecisionAsksTheNext) {
		constexpr glm::vec2							 kStart{8.0F, 20.0F};
		constexpr glm::vec2							 kOpen{8.0F, 64.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		std::vector<glm::vec2>						 ringed;
		for (size_t i = 0; i < kNearestOfCount; ++i) {
			ringed.push_back({14.0F + 4.0F * static_cast<float>(i), 20.0F});
			appendTrunkRingWithGap(placed, ringed.back());
		}
		placeTrees(placed);
		const auto colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		for (const glm::vec2 at : ringed) {
			ASSERT_LT(glm::distance(kStart, at), glm::distance(kStart, kOpen));
			addKnownEntity(colonist, at, kWaterDefId, assets::CapabilityType::Drinkable);
		}
		addKnownEntity(colonist, kOpen, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();

		// The sources each request named, as the task held them while it was out.
		std::vector<size_t> named;
		std::uint64_t		ticket = 0;
		for (int i = 0; i < 600 && getNeeds(colonist)->get("thirst").value < 50.0F; ++i) {
			world->update(kTick);
			const Task& task = *getTask(colonist);
			if (task.routeTicket != 0 && task.routeTicket != ticket && running(colonist, "common/drink_at_water")) {
				named.push_back(task.sourceChoices.empty() ? 1U : task.sourceChoices.size());
				if (named.size() == 2) {
					const auto& memo = *world->getComponent<SourceReachMemo>(colonist);
					EXPECT_TRUE(std::ranges::all_of(ringed, [&](glm::vec2 at) { return memo.hasVerdict(placeKey(kLanding + at, kWaterDefId)); }));
				}
			}
			ticket = task.routeTicket;
		}
		ASSERT_EQ(named.size(), 2U) << "the waters took other than two requests";
		EXPECT_EQ(named[0], kNearestOfCount) << "the first request names the nearest few";
		EXPECT_EQ(named[1], 1U) << "the next names the one left";
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F) << "never drank at the next one";
	}

	// A critical need whose only known fix has no known way is never left standing: he asks for it once,
	// then goes on deciding (once a second at least, which is how often a stroller looks).
	TEST_F(AIDecisionHarvestStandTest, CriticalNeedWithNoKnownWayIsAskedOnceAndHeKeepsDeciding) {
		constexpr glm::vec2							 kRinged{20.0F, 20.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		appendTrunkRingWithGap(placed, kRinged);
		placeTrees(placed);
		const auto colonist = createHuman({8.0F, 20.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 5.0F);
		addKnownEntity(colonist, kRinged, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();

		constexpr int kTicks	   = 50; // 5 s
		int			  asked		   = 0;
		int			  decisions	   = 0;
		std::uint64_t lastDecision = 0;
		std::uint64_t ticket	   = 0;
		for (int i = 0; i < kTicks; ++i) {
			world->update(kTick);
			const Task* task = getTask(colonist);
			asked += task->routeTicket != 0 && task->routeTicket != ticket && task->workTarget() == kLanding + kRinged ? 1 : 0;
			ticket = task->routeTicket;
			decisions += getTrace(colonist)->evaluatedAt != lastDecision ? 1 : 0;
			lastDecision = getTrace(colonist)->evaluatedAt;
		}
		EXPECT_EQ(asked, 1);
		EXPECT_TRUE(world->getComponent<SourceReachMemo>(colonist)->hasVerdict(placeKey(kLanding + kRinged, kWaterDefId)));
		EXPECT_GE(decisions, static_cast<int>(kTicks * kTick) - 1) << "he stopped deciding";
		EXPECT_NE(getTask(colonist)->navState, NavState::CantFindWayTo) << "he stands on the failure";
	}

	// A cut of a tree inside a ring sealed for his width, while obstacles are felled far off every few ticks
	// (the connectivity epoch keeps moving, during the search and after it). The search finds no known way
	// once, the verdict sticks, and the cut is not asked about again until the verdict is kVerdictMinTicks
	// old.
	TEST_F(AIDecisionHarvestStandTest, SealedHarvestIsAskedOnceWhileTheEpochKeepsMoving) {
		const std::string tree = registerTree(0.2F);
		constexpr glm::vec2 kTree{20.0F, 20.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed{{tree, kTree}};
		appendWideTrunkRingWithGap(placed, kTree);
		placeTrees(placed);
		startChurn();
		const glm::vec2 start = kTree + glm::vec2{-12.0F, 0.0F};
		addCutFor(start);
		const EntityID colonist = createHuman(start);
		satisfyAllNeeds(*getNeeds(colonist));
		const PlaceKey treeKey = placeKey(kLanding + kTree, assets::AssetRegistry::Get().getDefNameId(tree));
		addKnownEntity(colonist, kTree, assets::AssetRegistry::Get().getDefNameId(tree), assets::CapabilityType::Harvestable);
		nav->finishPendingBuilds();

		std::vector<std::uint64_t> askedAt;
		std::uint64_t			   ticket	  = 0;
		int						   epochMoves = 0;
		std::uint64_t			   epoch	  = nav->connectivityEpoch();
		for (int i = 0; i < static_cast<int>(SourceReachMemo::kVerdictMinTicks) + 60; ++i) {
			churn(i);
			world->update(kTick);
			const Task& task = *getTask(colonist);
			const bool	cutting = running(colonist, "cut_and_carry_in");
			if (task.routeTicket != 0 && task.routeTicket != ticket && cutting && task.chain.source.identity == TargetIdentity{treeKey}) {
				askedAt.push_back(aiTick());
			}
			ticket = task.routeTicket;
			epochMoves += nav->connectivityEpoch() != epoch ? 1 : 0;
			epoch = nav->connectivityEpoch();
			EXPECT_FALSE(cutting && followingRoute(colonist)) << "walking for the sealed cut, tick " << i;
		}
		EXPECT_GE(epochMoves, 30) << "the epoch did not keep moving";
		ASSERT_GE(askedAt.size(), 1U) << "the cut was never asked for";
		if (askedAt.size() > 1) {
			EXPECT_GE(askedAt[1] - askedAt[0], SourceReachMemo::kVerdictMinTicks) << "asked again before the verdict was old enough";
		}
		EXPECT_LE(askedAt.size(), 2U);
	}

	// Nine waters, the nearest eight ringed with gaps too narrow for him, while obstacles are felled far off
	// every few ticks. He reaches the ninth and drinks, in few requests.
	TEST_F(AIDecisionHarvestStandTest, NinthWaterIsReachedWhileTheEpochKeepsMoving) {
		constexpr glm::vec2							 kStart{8.0F, 20.0F};
		constexpr glm::vec2							 kOpen{8.0F, 64.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		std::vector<glm::vec2>						 ringed;
		for (size_t i = 0; i < kNearestOfCount; ++i) {
			ringed.push_back({14.0F + 4.0F * static_cast<float>(i), 20.0F});
			appendTrunkRingWithGap(placed, ringed.back());
		}
		placeTrees(placed);
		startChurn();
		const auto colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		for (const glm::vec2 at : ringed) {
			addKnownEntity(colonist, at, kWaterDefId, assets::CapabilityType::Drinkable);
		}
		addKnownEntity(colonist, kOpen, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();

		int			  thirstRequests = 0;
		std::uint64_t ticket		 = 0;
		for (int i = 0; i < 600 && getNeeds(colonist)->get("thirst").value < 50.0F; ++i) {
			churn(i);
			world->update(kTick);
			const Task& task = *getTask(colonist);
			thirstRequests += task.routeTicket != 0 && task.routeTicket != ticket && running(colonist, "common/drink_at_water") ? 1 : 0;
			ticket = task.routeTicket;
		}
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F) << "never drank at the ninth";
		EXPECT_LE(thirstRequests, 2) << "the nearest eight were asked about again";
	}

	// The harvest-stand world (trunk rings sealed for a mover's width) with a creature whose recreation a chain meets:
	// the chain runner and the decision wired to a synthetic library, so a chain need option routes on a mesh.
	class ChainMeshTest : public AIDecisionHarvestStandTest {
	  protected:
		static constexpr const char* kUnwinding = R"(<behavior id="unwinding" label="Unwinding">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="unwind"/></need>
  <query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>
  <action id="relax" label="Relax" seconds="60" interruptable="false"><restore need="recreation" amount="60"/></action>
  <chain id="unwind"><go query="water"/><do action="relax"/></chain>
</behavior>)";
		static constexpr const char* kTester = R"(<AssetDefinitions><AssetDef><defName>Tester</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/unwinding"/></creature>
</AssetDef></AssetDefinitions>)";

		void SetUp() override {
			AIDecisionFirstMeshTest::SetUp();
			entries.emplace(
				"chain-mesh",
				ecs::testing::SyntheticEntryOptions{
					.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped,
					.shippedFolders = {"behaviors", "actions"},
					.creatures = {"Tester"},
				}
			);
			writeEntries(*entries);
			assets::EntryLoad loaded = entries->load();
			ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
			library = std::move(loaded.library);
			ActionEntriesLoad actions = resolveActionEntries(library);
			ASSERT_TRUE(actions.errors.empty()) << ::testing::PrintToString(actions.errors);
			actionEntries = std::move(actions.actions);
			chains = ecs::testing::WiredChains::of(library, actionEntries, &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary());
			ASSERT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
			world->registerSystem<ActionSystem>(actionEntries);
			ecs::testing::wireChains(*world, library, chains);
		}

		void TearDown() override {
			world.reset();
			chains.evaluator.reset();
			AIDecisionHarvestStandTest::TearDown();
		}

		/// The Tester creature and the behaviors it includes, beside the shipped behaviors and actions.
		virtual void writeEntries(const ecs::testing::SyntheticEntries& written) {
			written.write("behaviors/test/unwinding.xml", kUnwinding);
			written.write("creatures/Tester/Tester.xml", kTester);
		}

		/// A Tester colonist, every need met but recreation.
		EntityID createTester(glm::vec2 at) {
			const EntityID colonist = createColonist(at);
			world->addComponent<Action>(colonist, Action{});
			world->addComponent<Appearance>(colonist, Appearance{"Tester"});
			satisfyAllNeeds(*getNeeds(colonist));
			setNeedValue(colonist, "recreation", 25.0F);
			return colonist;
		}

		[[nodiscard]] bool unwinding(EntityID colonist) { return ecs::testing::isRunning(library, *getTask(colonist), "test/unwind"); }

		/// More known waters than two widened rounds name (kNearestOfCount, then twice that, then one), each ringed with a gap
		/// too narrow for him: each round fails, and the next route request names twice as many, by the query of the `go`
		/// the chain reaches; open water learned then is routed, and a routed round starts it over.
		void expectTheRoundWidensByItsGosQuery() {
			constexpr glm::vec2							 kStart{8.0F, 20.0F};
			constexpr glm::vec2							 kOpen{8.0F, 64.0F};
			constexpr size_t							 kRinged = (3 * kNearestOfCount) + 1;
			std::vector<std::pair<std::string, glm::vec2>> placed;
			std::vector<glm::vec2>						 ringed;
			for (size_t i = 0; i < kRinged; ++i) {
				ringed.push_back({14.0F + 4.0F * static_cast<float>(i % 5), 12.0F + 4.0F * static_cast<float>(i / 5)});
				appendTrunkRingWithGap(placed, ringed.back());
			}
			placeTrees(placed);
			const EntityID colonist = createTester(kStart);
			for (const glm::vec2 at : ringed) {
				addKnownEntity(colonist, at, kWaterDefId, assets::CapabilityType::Drinkable);
			}
			nav->finishPendingBuilds();
			const auto*			 memo = world->getComponent<SourceReachMemo>(colonist);
			const std::uint32_t water = library.findQuery("test/water").index;
			std::vector<uint8_t> widened{0};
			std::vector<size_t>	 named;
			std::uint64_t		 ticket = 0;
			const auto			 note = [&] {
				 if (memo->queryWidening(water) != widened.back()) {
					 widened.push_back(memo->queryWidening(water));
				 }
				 const Task& task = *getTask(colonist);
				 if (task.routeTicket != 0 && task.routeTicket != ticket && task.chain.active()) {
					 named.push_back(task.sourceChoices.empty() ? 1U : task.sourceChoices.size());
				 }
				 ticket = task.routeTicket;
			};
			for (int i = 0; i < 600 && named.size() < 3; ++i) {
				world->update(kTick);
				note();
			}
			ASSERT_GE(named.size(), 2U) << "the waters took fewer than two requests";
			EXPECT_EQ(named[0], kNearestOfCount) << "the first round names the nearest few";
			EXPECT_EQ(named[1], 2 * kNearestOfCount) << "the round after one that found no known way names twice as many";
			for (int i = 0; i < 300 && widened.back() < 2; ++i) {
				world->update(kTick);
				note();
			}
			ASSERT_EQ(widened, (std::vector<uint8_t>{0, 1, 2})) << "each round that found no known way doubled the next";
			addKnownEntity(colonist, kOpen, kWaterDefId, assets::CapabilityType::Drinkable);
			for (int i = 0; i < 600 && getNeeds(colonist)->get("recreation").value < 50.0F; ++i) {
				world->update(kTick);
				note();
			}
			EXPECT_GT(getNeeds(colonist)->get("recreation").value, 50.0F) << "never relaxed at the open water";
			EXPECT_EQ(widened, (std::vector<uint8_t>{0, 1, 2, 0})) << "the routed round started it over";
		}

		std::optional<ecs::testing::SyntheticEntries> entries;
		assets::EntryLibrary						  library;
		ActionEntries								  actionEntries;
		ecs::testing::WiredChains					  chains;
	};

	// One water he knows, ringed with a gap too narrow for him: the chain's route finds no known way, and the verdict is
	// held under the water's memory key, so its query passes it over and he is not sent there again; water he can
	// reach, learned later, is where he goes.
	TEST_F(ChainMeshTest, R08_AChainWhoseRouteFailsLeavesAVerdictUnderItsTargetsKeyAndIsNotPickedAgain) {
		constexpr glm::vec2							 kRinged{20.0F, 20.0F};
		constexpr glm::vec2							 kOpen{8.0F, 40.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		appendTrunkRingWithGap(placed, kRinged);
		placeTrees(placed);
		const EntityID colonist = createTester({8.0F, 20.0F});
		addKnownEntity(colonist, kRinged, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		const auto* memo = world->getComponent<SourceReachMemo>(colonist);
		for (int i = 0; i < 60 && !memo->hasVerdict(placeKey(kLanding + kRinged, kWaterDefId)); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(memo->hasVerdict(placeKey(kLanding + kRinged, kWaterDefId))) << "the verdict is held under the water's memory key";
		for (int i = 0; i < 20; ++i) {
			world->update(kTick);
			EXPECT_FALSE(unwinding(colonist) && getTask(colonist)->workTarget() == kLanding + kRinged) << "sent to the sealed water again, tick " << i;
		}
		addKnownEntity(colonist, kOpen, kWaterDefId, assets::CapabilityType::Drinkable);
		bool relaxed = false;
		for (int i = 0; i < 600 && !relaxed; ++i) {
			world->update(kTick);
			relaxed = getNeeds(colonist)->get("recreation").value > 50.0F;
		}
		EXPECT_TRUE(relaxed) << "never went to the water he can reach";
	}

	// Two waters, the nearer ringed with a gap too narrow for him: the chain's one request names both, its answer reaches
	// the open one, and the step's target and its claims move there; he relaxes at it.
	TEST_F(ChainMeshTest, AChainsRouteAnswerMovesItsStepTargetToTheSourceItReached) {
		constexpr glm::vec2							 kRinged{20.0F, 20.0F};
		constexpr glm::vec2							 kOpen{8.0F, 40.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		appendTrunkRingWithGap(placed, kRinged);
		placeTrees(placed);
		const EntityID colonist = createTester({8.0F, 20.0F});
		addKnownEntity(colonist, kRinged, kWaterDefId, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, kOpen, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		bool moved = false;
		for (int i = 0; i < 600 && getNeeds(colonist)->get("recreation").value < 50.0F; ++i) {
			world->update(kTick);
			moved = moved ||
					(unwinding(colonist) &&
					 getTask(colonist)->chain.stepTarget.identity == TargetIdentity{placeKey(kLanding + kOpen, kWaterDefId)} &&
					 getTask(colonist)->sourceChoices.empty());
		}
		EXPECT_TRUE(moved) << "the step's target moved to the water the route reached";
		EXPECT_GT(getNeeds(colonist)->get("recreation").value, 50.0F) << "never relaxed at the open water";
	}

	// More known waters than one request names, the nearest kNearestOfCount ringed: the chain's first request names
	// them all, finds no known way, and the next decision's request names the one left, where he relaxes.
	TEST_F(ChainMeshTest, R18_AChainNeedsNearestOfRequestWidensRoundByRoundToTheNextSource) {
		constexpr glm::vec2							 kStart{8.0F, 20.0F};
		constexpr glm::vec2							 kOpen{8.0F, 64.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		std::vector<glm::vec2>						 ringed;
		for (size_t i = 0; i < kNearestOfCount; ++i) {
			ringed.push_back({14.0F + 4.0F * static_cast<float>(i), 20.0F});
			appendTrunkRingWithGap(placed, ringed.back());
		}
		placeTrees(placed);
		startChurn();
		const EntityID colonist = createTester(kStart);
		for (const glm::vec2 at : ringed) {
			addKnownEntity(colonist, at, kWaterDefId, assets::CapabilityType::Drinkable);
		}
		addKnownEntity(colonist, kOpen, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();

		std::vector<size_t> named;
		std::uint64_t		ticket = 0;
		for (int i = 0; i < 600 && getNeeds(colonist)->get("recreation").value < 50.0F; ++i) {
			churn(i);
			world->update(kTick);
			const Task& task = *getTask(colonist);
			if (task.routeTicket != 0 && task.routeTicket != ticket && unwinding(colonist)) {
				named.push_back(task.sourceChoices.empty() ? 1U : task.sourceChoices.size());
				if (named.size() == 2) {
					const auto& memo = *world->getComponent<SourceReachMemo>(colonist);
					EXPECT_TRUE(std::ranges::all_of(ringed, [&](glm::vec2 at) { return memo.hasVerdict(placeKey(kLanding + at, kWaterDefId)); }));
				}
			}
			ticket = task.routeTicket;
		}
		ASSERT_EQ(named.size(), 2U) << "the waters took other than two requests";
		EXPECT_EQ(named[0], kNearestOfCount) << "the first request names the nearest few";
		EXPECT_EQ(named[1], 1U) << "the next names the one left";
		EXPECT_GT(getNeeds(colonist)->get("recreation").value, 50.0F) << "never relaxed at the next one";
	}

	/// Recreation met at a sleepable thing, weighed by how good it is as well as how near.
	class ChainMeshPreferenceTest : public ChainMeshTest {
	  protected:
		void writeEntries(const ecs::testing::SyntheticEntries& written) override {
			std::string unwinding(kUnwinding);
			const std::string water = R"(<query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)";
			unwinding.replace(
				unwinding.find(water), water.size(),
				R"(<query id="water"><from capability="sleepable"/><weigh fact="distance" by="-1"/><weigh fact="sleep_quality" by="100"/></query>)"
			);
			written.write("behaviors/test/unwinding.xml", unwinding);
			written.write("creatures/Tester/Tester.xml", kTester);
		}

		static uint32_t registerSleepable(const char* name, float quality) {
			assets::AssetDefinition def;
			def.defName = name;
			def.capabilities.sleepable = assets::SleepableCapability{.quality = quality};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
			return assets::AssetRegistry::Get().getDefNameId(name);
		}
	};

	// A nearer, worse source never races a better one: the route is asked for the good bed alone (70 - 10 against 30 - 3), not
	// for both, whose race the poor bed's shorter walk would win, and he relaxes there.
	TEST_F(ChainMeshPreferenceTest, TheRouteRacesOnlySourcesAsGoodAsThePick) {
		const uint32_t	poorBed = registerSleepable("PoorBed", 30.0F);
		const uint32_t	goodBed = registerSleepable("GoodBed", 70.0F);
		constexpr glm::vec2 kStart{8.0F, 20.0F};
		constexpr glm::vec2 kPoor{11.0F, 20.0F};
		constexpr glm::vec2 kGood{18.0F, 20.0F};
		const EntityID		colonist = createTester(kStart);
		addKnownEntity(colonist, kPoor, poorBed, assets::CapabilityType::Sleepable);
		addKnownEntity(colonist, kGood, goodBed, assets::CapabilityType::Sleepable);
		addKnownEntity(colonist, {18.0F, 24.0F}, goodBed, assets::CapabilityType::Sleepable);
		nav->finishPendingBuilds();

		std::vector<size_t> named;
		std::uint64_t		ticket = 0;
		for (int i = 0; i < 600 && getNeeds(colonist)->get("recreation").value < 50.0F; ++i) {
			world->update(kTick);
			const Task& task = *getTask(colonist);
			if (task.routeTicket != 0 && task.routeTicket != ticket && unwinding(colonist)) {
				named.push_back(task.sourceChoices.size());
			}
			ticket = task.routeTicket;
		}
		ASSERT_FALSE(named.empty()) << "no route was asked for";
		EXPECT_EQ(named.front(), 2U) << "the two good beds race; the poor one does not";
		EXPECT_GT(getNeeds(colonist)->get("recreation").value, 50.0F) << "never relaxed";
		const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		EXPECT_LT(glm::distance(at, kGood), glm::distance(at, kPoor)) << "relaxed at the poor bed";
	}

	TEST_F(ChainMeshTest, ANeedChainsRoundWidensByItsFirstGosQueryAndARoutedRoundStartsItOver) {
		expectTheRoundWidensByItsGosQuery();
	}

	/// Recreation met by a chain that opens with `<run>`: the `go` its round is asked for is the run chain's.
	class ChainMeshRunTest : public ChainMeshTest {
	  protected:
		void writeEntries(const ecs::testing::SyntheticEntries& written) override {
			std::string unwinding(kUnwinding);
			unwinding.replace(unwinding.find("<satisfiedBy chain=\"unwind\"/>"), 29, "<satisfiedBy chain=\"start_unwind\"/>");
			unwinding.insert(unwinding.find("</behavior>"), "  <chain id=\"start_unwind\"><run chain=\"unwind\"/></chain>\n");
			written.write("behaviors/test/unwinding.xml", unwinding);
			written.write("creatures/Tester/Tester.xml", kTester);
		}
	};

	TEST_F(ChainMeshRunTest, ANeedChainOpeningWithRunWidensByTheRunChainsGoQuery) {
		expectTheRoundWidensByItsGosQuery();
	}

	// A chain's query target that is a parts item used from a use area (rotatable-placed-items 12): the query's route end
	// is the stand point in the area (QueryWorld::placedItems), and he acts standing in it, never behind the item, where he
	// starts.
	TEST_F(ChainMeshTest, AChainsQueryTargetInAPartsItemEndsOnItsStandPointInTheUseArea) {
		world->registerSystem<PlacedItemSystem>();
		assets::AssetDefinition well;
		well.defName = "Test_UseAreaWell";
		well.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts{.bodyTopMeters = 0.9F};
		parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.6F, 0.3F}, {0.6F, 0.3F}, {0.6F, 1.1F}, {-0.6F, 1.1F}}}}});
		well.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		well.partsColliders.push_back(
			{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.6F, -0.3F}, {0.6F, -0.3F}, {0.6F, 0.3F}, {-0.6F, 0.3F}}}
		);
		assets::AssetRegistry::Get().registerTestDefinition(std::move(well));
		constexpr glm::vec2 kWellAt{20.0F, 20.0F};
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		const EntityID item = world->createEntity();
		ecs::setPosition(*world, item, kLanding + kWellAt);
		world->addComponent<Rotation>(item, Rotation{0.0F});
		world->addComponent<Appearance>(item, Appearance{"Test_UseAreaWell"});
		const EntityID colonist = createTester(kWellAt + glm::vec2{0.0F, -3.0F});
		addKnownEntity(colonist, kWellAt, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		std::optional<glm::vec2> routeEnd;
		std::optional<glm::vec2> actedFrom;
		for (int i = 0; i < 1500 && !actedFrom.has_value(); ++i) {
			world->update(kTick);
			if (!routeEnd.has_value() && unwinding(colonist)) {
				routeEnd = world::offset(kLanding, getTask(colonist)->chain.stepTarget.goal);
			}
			if (unwinding(colonist) && world->getComponent<Action>(colonist)->isActive()) {
				actedFrom = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			}
		}
		ASSERT_TRUE(routeEnd.has_value()) << "the chain never started";
		const glm::vec2 end = *routeEnd - kWellAt;
		EXPECT_TRUE(end.y >= 0.3F && end.y <= 1.1F && std::abs(end.x) <= 0.6F)
			<< "the query's route end is not in the use area: (" << end.x << ", " << end.y << ")";
		ASSERT_TRUE(actedFrom.has_value()) << "never relaxed at the item";
		const glm::vec2 local = *actedFrom - kWellAt;
		EXPECT_GE(local.y, 0.3F + 0.25F) << "not standing in the use area: (" << local.x << ", " << local.y << ")";
		EXPECT_LE(local.y, 1.1F);
		EXPECT_LE(std::abs(local.x), 0.6F);
	}

	// The shipped human/enjoying_nature on the chain mesh world, included by the Tester creature with the human's eating,
	// which pulls him away: the first need a shipped behavior meets end to end by data.
	class EnjoyNatureTest : public ChainMeshTest {
	  protected:
		static constexpr const char* kNatureLover = R"(<AssetDefinitions><AssetDef><defName>Tester</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="human/enjoying_nature"/><behavior id="human/eating"/></creature>
</AssetDef></AssetDefinitions>)";
		static constexpr glm::vec2	 kStart{8.0F, 20.0F};
		static constexpr int		 kHalfGameHourTicks = 300;

		void SetUp() override {
			ChainMeshTest::SetUp();
			// Recreation drains as he enjoys nature, as in the game, at the rates of the shipped human his needs are.
			world->registerSystem<NeedsDecaySystem>().setRates(ecs::testing::shippedEntries(), ecs::testing::shippedRowConditions());
		}

		void writeEntries(const ecs::testing::SyntheticEntries& written) override {
			written.write("creatures/Tester/Tester.xml", kNatureLover);
			written.write(
				"work/rows.xml",
				R"(<colonyWork><row id="recreation" label="Recreation"><match need="recreation"/>)"
				R"(<row id="enjoy_nature" label="Enjoy nature"><match chain="human/enjoy_nature"/></row></row></colonyWork>)"
			);
		}

		/// The decision's option for his Recreation, from the last decision's trace.
		[[nodiscard]] const EvaluatedOption* recreationOption(EntityID colonist) {
			for (const EvaluatedOption& option : getTrace(colonist)->options) {
				if (option.needSlot == ecs::testing::shippedNeedSlot("recreation")) {
					return &option;
				}
			}
			return nullptr;
		}

		[[nodiscard]] bool goingOutForNature(EntityID colonist) {
			return ecs::testing::isRunning(library, *getTask(colonist), "human/enjoy_nature");
		}

		[[nodiscard]] bool enjoyingNature(EntityID colonist) {
			return goingOutForNature(colonist) && ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "human/enjoy_nature");
		}

		[[nodiscard]] float recreation(EntityID colonist) { return getNeeds(colonist)->get("recreation").value; }

		void setRecreationRow(EntityID colonist, WorkPrioritySetting setting) {
			setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("recreation"), setting);
		}

		/// Runs until his next decision, so the one after it is an interval off.
		void letHimDecide(EntityID colonist) {
			const auto before = getTrace(colonist)->evaluatedAt;
			for (int i = 0; i < 20 && getTrace(colonist)->evaluatedAt == before; ++i) {
				world->update(kTick);
			}
			EXPECT_NE(getTrace(colonist)->evaluatedAt, before) << "he never decided";
		}

		/// Runs until the colonist enjoys nature, and answers where he went.
		std::optional<glm::vec2> walkOutToEnjoyNature(EntityID colonist) {
			std::optional<glm::vec2> spot;
			for (int i = 0; i < 600 && !enjoyingNature(colonist); ++i) {
				world->update(kTick);
				if (goingOutForNature(colonist)) {
					spot = world::offset(kLanding, getTask(colonist)->chain.stepTarget.position);
				}
			}
			return enjoyingNature(colonist) ? spot : std::nullopt;
		}
	};

	// Below its seek level he walks to a spot within 30 m and enjoys nature there for two game hours, Recreation rising
	// as he goes, 5 a game hour; passing the seek level on the way does not end it.
	TEST_F(EnjoyNatureTest, ABoredColonistWalksOutAndGainsRecreationAsHeGoes) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		const std::optional<glm::vec2> spot = walkOutToEnjoyNature(colonist);
		ASSERT_TRUE(spot.has_value()) << "never went out to enjoy nature";
		EXPECT_LE(glm::distance(*spot, kStart), 30.0F) << "went further than the query's 30 m";
		EXPECT_EQ(getTask(colonist)->chain.row, library.findWorkRow("enjoy_nature")) << "a need the work table lists falls under its row";
		const float atStart = recreation(colonist);

		for (int i = 0; i < kHalfGameHourTicks; ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(enjoyingNature(colonist)) << "stopped within half a game hour";
		EXPECT_GT(recreation(colonist), atStart + 2.0F) << "half a game hour paid less than 5 a game hour";
		EXPECT_LT(recreation(colonist), atStart + 2.6F) << "half a game hour paid more than 5 a game hour";

		int ticks = kHalfGameHourTicks;
		for (; ticks < 1400 && enjoyingNature(colonist); ++ticks) {
			world->update(kTick);
		}
		EXPECT_FALSE(enjoyingNature(colonist)) << "still at it past two game hours";
		EXPECT_GE(ticks, 1190) << "stopped before two game hours";
		EXPECT_NEAR(recreation(colonist) - atStart, 8.8F, 0.15F) << "two game hours paid other than 10 less the drain";
	}

	// His number for Recreation moves the level he goes at, 8 points a step from 30: below 62 at 1, and at 9 not before it
	// is urgent, at 20. Out at 1, he is not turned back where his walk ends for a need that is over 30.
	TEST_F(EnjoyNatureTest, HisNumberForRecreationMovesTheLevelHeGoesAt) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		setRecreationRow(colonist, workPriorityAt(9));
		letHimDecide(colonist);
		EXPECT_FALSE(goingOutForNature(colonist)) << "at 9 he went at 25";
		EXPECT_EQ(recreationOption(colonist)->threshold, 20.0F) << "his trace shows the level he goes at";
		setNeedValue(colonist, "recreation", 19.0F);
		letHimDecide(colonist);
		EXPECT_TRUE(goingOutForNature(colonist)) << "at 9 he stayed away from an urgent need";

		const EntityID other = createTester(kStart + glm::vec2{6.0F, 0.0F});
		setNeedValue(other, "recreation", 60.0F);
		setRecreationRow(other, workPriorityOn());
		letHimDecide(other);
		EXPECT_FALSE(goingOutForNature(other)) << "on, he went at 60";
		setRecreationRow(other, workPriorityAt(1));
		EXPECT_TRUE(walkOutToEnjoyNature(other).has_value()) << "at 1 he never enjoyed nature at 60";
		EXPECT_EQ(recreationOption(other)->threshold, 62.0F);
	}

	// Recreation forbidden is not offered however low it falls, and falling does not send him to decide; he counts as out
	// of work, since it is no need he looks to meet. Allowed again he goes at once; forbidden again on the way, he doesn't start.
	TEST_F(EnjoyNatureTest, ForbiddenRecreationIsNeverOffered) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		setNeedValue(colonist, "recreation", 60.0F);
		setRecreationRow(colonist, kWorkForbidden);
		letHimDecide(colonist);
		const auto decidedAt = getTrace(colonist)->evaluatedAt;
		setNeedValue(colonist, "recreation", 0.0F);
		world->update(kTick);
		EXPECT_EQ(getTrace(colonist)->evaluatedAt, decidedAt) << "a need he may not see to had him decide";
		letHimDecide(colonist);
		EXPECT_FALSE(goingOutForNature(colonist));
		ASSERT_NE(recreationOption(colonist), nullptr);
		EXPECT_EQ(recreationOption(colonist)->status, OptionStatus::Satisfied);

		setRecreationRow(colonist, workPriorityOn());
		world->update(kTick);
		EXPECT_TRUE(goingOutForNature(colonist));
		setRecreationRow(colonist, kWorkForbidden);
		EXPECT_FALSE(walkOutToEnjoyNature(colonist).has_value()) << "he began it with it forbidden";
		EXPECT_FALSE(goingOutForNature(colonist));
		getTask(colonist)->clear();
		EXPECT_TRUE(isIdle(*world, library, colonist)) << "a need he may not see to counted as one he can't meet";
		leaveColony(*world, colonist);
		world->update(kTick);
		EXPECT_TRUE(goingOutForNature(colonist)) << "the table still held one who left the colony";
	}

	// While he acts, the decision's option for his Recreation is the spot he stands on, at every decision: the place
	// query is not asked again, so no fresh draw moves the option or how far it is.
	TEST_F(EnjoyNatureTest, TheRunningOptionKeepsTheSpotHeIsOn) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		const std::optional<glm::vec2> spot = walkOutToEnjoyNature(colonist);
		ASSERT_TRUE(spot.has_value()) << "never went out to enjoy nature";
		int	  decisions = 0;
		auto lastEvaluation = getTrace(colonist)->evaluatedAt;
		for (int i = 0; i < kHalfGameHourTicks && enjoyingNature(colonist); ++i) {
			if (i % 5 == 0) {
				requestDecision(*getTask(colonist));
			}
			world->update(kTick);
			if (getTrace(colonist)->evaluatedAt == lastEvaluation) {
				continue;
			}
			lastEvaluation = getTrace(colonist)->evaluatedAt;
			++decisions;
			const EvaluatedOption* option = recreationOption(colonist);
			ASSERT_NE(option, nullptr) << "no option for Recreation at decision " << decisions;
			EXPECT_EQ(option->status, OptionStatus::Selected) << "the running option is not the one he runs at decision " << decisions;
			ASSERT_TRUE(option->targetPosition.has_value());
			EXPECT_LT(glm::distance(world::offset(kLanding, *option->targetPosition), *spot), 0.5F) << "the option moved off his spot at decision " << decisions;
			EXPECT_LT(option->distanceToTarget, 1.0F) << "the option is scored as somewhere else at decision " << decisions;
		}
		EXPECT_TRUE(enjoyingNature(colonist));
		EXPECT_GT(decisions, 10) << "too few decisions to tell";
	}

	// Ordinary hunger with a pile of berries 4 m off does not pull him off his spot while Recreation is below its seek
	// level, since the spot he is on is nearer; once Recreation is above seek his chain is one no option names, and the
	// hunger, on the same rung, takes him.
	TEST_F(EnjoyNatureTest, OrdinaryHungerTakesHimOnlyOnceRecreationIsAboveSeek) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		const std::optional<glm::vec2> spot = walkOutToEnjoyNature(colonist);
		ASSERT_TRUE(spot.has_value()) << "never went out to enjoy nature";
		const glm::vec2 food = *spot + glm::vec2{4.0F, 0.0F};
		const uint32_t	berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		const EntityID	pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + food);
		makeLoosePile(*world, pile, berryId, kLanding + food, 5);
		addKnownEntity(colonist, food, berryId, assets::CapabilityType::Carryable);
		setNeedValue(colonist, "hunger", 40.0F);

		for (int i = 0; i < 100; ++i) {
			world->update(kTick);
			ASSERT_TRUE(enjoyingNature(colonist)) << "ordinary hunger pulled him off below seek, tick " << i;
		}

		setNeedValue(colonist, "recreation", 35.0F);
		for (int i = 0; i < 20 && enjoyingNature(colonist); ++i) {
			world->update(kTick);
		}
		EXPECT_FALSE(enjoyingNature(colonist)) << "above seek, hunger never took him";
		EXPECT_TRUE(getTask(colonist)->chain.active());
		EXPECT_TRUE(ecs::testing::isRunning(library, *getTask(colonist), "human/fetch_food"));
	}

	// Critical hunger with a berry in his pack pulls him away mid-way; the Recreation he gained stays, and he eats.
	TEST_F(EnjoyNatureTest, HungerPullsHimAwayAndHeKeepsWhatHeGained) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		ASSERT_TRUE(walkOutToEnjoyNature(colonist).has_value()) << "never went out to enjoy nature";
		const float atStart = recreation(colonist);
		for (int i = 0; i < kHalfGameHourTicks; ++i) {
			world->update(kTick);
		}
		const float gained = recreation(colonist);
		ASSERT_GT(gained, atStart + 2.0F) << "gained nothing to keep";

		addItem(*world->getComponent<Inventory>(colonist), "Berry", 3);
		setNeedValue(colonist, "hunger", 5.0F);
		for (int i = 0; i < 20 && enjoyingNature(colonist); ++i) {
			world->update(kTick);
		}
		ASSERT_FALSE(enjoyingNature(colonist)) << "hunger never pulled him away";
		EXPECT_TRUE(getTask(colonist)->chain.active());
		EXPECT_TRUE(ecs::testing::isRunning(library, *getTask(colonist), "human/eat_a_meal"));
		EXPECT_GE(recreation(colonist), gained - 0.05F) << "lost the Recreation he gained";
		EXPECT_LE(recreation(colonist), gained + 0.01F) << "went on gaining once pulled away";

		for (int i = 0; i < 400 && getNeeds(colonist)->get("hunger").value <= 5.0F; ++i) {
			world->update(kTick);
		}
		EXPECT_GT(getNeeds(colonist)->get("hunger").value, 5.0F) << "never ate";
		EXPECT_GE(recreation(colonist), gained - 0.4F) << "lost the Recreation he gained, less what drains over the 25-minute meal";
	}

	// Two kinds of recreation, one right by him and one a walk away.
	class KindsOfRecreationTest : public EnjoyNatureTest {
	  protected:
		static constexpr const char* kKinds = R"(<behavior id="playing" label="Playing">
  <need id="recreation" label="Recreation" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/>
    <satisfiedBy chain="juggle"/><satisfiedBy chain="stroll"/></need>
  <query id="far_spot" pick="weighted">
    <from place="around" minRadius="20" radius="30" count="8"/>
    <exclude fact="distance" above="30"/>
  </query>
  <chain id="juggle"><do action="human/enjoy_nature"/></chain>
  <chain id="stroll"><go query="far_spot"/><do action="human/enjoy_nature"/></chain>
</behavior>)";
		static constexpr const char* kPlayer = R"(<AssetDefinitions><AssetDef><defName>Tester</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/playing"/></creature>
</AssetDef></AssetDefinitions>)";

		void writeEntries(const ecs::testing::SyntheticEntries& written) override {
			written.write("behaviors/test/playing.xml", kKinds);
			written.write("creatures/Tester/Tester.xml", kPlayer);
			written.write(
				"work/rows.xml",
				R"(<colonyWork><row id="recreation" label="Recreation"><match need="recreation"/>)"
				R"(<row id="juggle" label="Juggle"><match chain="test/juggle"/></row>)"
				R"(<row id="stroll" label="Stroll"><match chain="test/stroll"/></row></row></colonyWork>)"
			);
		}
	};

	// He takes the kind right by him, and the one a walk away once the player favors it. The favorite scores what it would
	// with nothing set, so Recreation ranks no higher against a need that isn't in the table.
	TEST_F(KindsOfRecreationTest, TheNumbersPickTheKindOfRecreation) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		world->update(kTick);
		EXPECT_TRUE(ecs::testing::isRunning(library, *getTask(colonist), "test/juggle"));

		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("stroll"), workPriorityAt(1));
		letHimDecide(colonist);
		EXPECT_TRUE(ecs::testing::isRunning(library, *getTask(colonist), "test/stroll"));
		for (const EvaluatedOption& option : getTrace(colonist)->options) {
			const bool favorite = option.row == library.findWorkRow("stroll");
			EXPECT_EQ(option.workPriorityBonus, favorite ? 0.0F : -workPriorityPoints(workPriorityAt(1)));
		}
	}

	// One kind of recreation forbidden and another allowed, the need is still his to meet: turning critical, it has him
	// decide at once, and he goes for the kind he may.
	TEST_F(KindsOfRecreationTest, OneKindForbiddenLeavesTheNeedToTheOther) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		setNeedValue(colonist, "recreation", 60.0F);
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("juggle"), kWorkForbidden);
		letHimDecide(colonist);
		const auto decidedAt = getTrace(colonist)->evaluatedAt;
		setNeedValue(colonist, "recreation", 5.0F);
		world->update(kTick);
		EXPECT_NE(getTrace(colonist)->evaluatedAt, decidedAt) << "not sent to decide at once";
		EXPECT_TRUE(ecs::testing::isRunning(library, *getTask(colonist), "test/stroll"));
		EXPECT_EQ(needsForbiddenTo(*world, colonist), 0);
	}

	// Two kinds of recreation, the work table listing only the one a walk away.
	class UnlistedKindOfRecreationTest : public KindsOfRecreationTest {
	  protected:
		void writeEntries(const ecs::testing::SyntheticEntries& written) override {
			KindsOfRecreationTest::writeEntries(written);
			written.write("work/rows.xml", R"(<colonyWork><row id="stroll" label="Stroll"><match chain="test/stroll"/></row></colonyWork>)");
		}
	};

	// A kind the table doesn't list counts as on, so the number of the one it does list picks between them.
	TEST_F(UnlistedKindOfRecreationTest, TheNumberOfTheListedKindWeighsAgainstTheUnlistedOne) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		world->update(kTick);
		EXPECT_TRUE(ecs::testing::isRunning(library, *getTask(colonist), "test/juggle")) << "the one right by him";
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("stroll"), workPriorityAt(1));
		letHimDecide(colonist);
		EXPECT_TRUE(ecs::testing::isRunning(library, *getTask(colonist), "test/stroll")) << "the one the player favors";
	}

	// A need whose place query turns to answering nothing while he walks (every place excluded once he is cold): the
	// walk keeps the place it set out for, and he enjoys nature there.
	class FickleNatureTest : public EnjoyNatureTest {
	  protected:
		static constexpr const char* kFickle = R"(<behavior id="fickle_nature" label="Fickle nature">
  <need id="recreation" label="Recreation" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="go_out"/></need>
  <query id="far_spot" pick="weighted">
    <from place="around" minRadius="20" radius="30" count="8"/>
    <exclude fact="distance" above="30"/>
    <exclude fact="is_place" when="need(temperature) &lt; 50"/>
  </query>
  <chain id="go_out"><go query="far_spot"/><do action="human/enjoy_nature"/></chain>
</behavior>)";
		static constexpr const char* kFickleTester = R"(<AssetDefinitions><AssetDef><defName>Tester</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/fickle_nature"/></creature>
</AssetDef></AssetDefinitions>)";

		void writeEntries(const ecs::testing::SyntheticEntries& written) override {
			written.write("behaviors/test/fickle_nature.xml", kFickle);
			written.write("creatures/Tester/Tester.xml", kFickleTester);
		}

		[[nodiscard]] bool goingOut(EntityID colonist) { return ecs::testing::isRunning(library, *getTask(colonist), "test/go_out"); }
	};

	// The shipped human acts on Hunger through eating and on Recreation through enjoying nature, each a `<satisfiedBy>` row,
	// and only tracks Temperature; a creature whose definition no library creature names acts on Recreation not at all.
	TEST_F(AIDecisionSystemTest, ActsOnTheNeedsItsCreaturesSatisfiedByRowsMeet) {
		wireShippedChains();
		auto&		   ai = world->getSystem<AIDecisionSystem>();
		const EntityID human = createColonist({0.0F, 0.0F});
		world->addComponent<Appearance>(human, Appearance{"Human"});
		const EntityID stranger = createColonist({5.0F, 0.0F});
		world->addComponent<Appearance>(stranger, Appearance{"Stranger"});

		const NeedsComponent& needs = *getNeeds(human);
		EXPECT_TRUE(ai.actsOn(human, *needs.slotOf("recreation")));
		EXPECT_TRUE(ai.actsOn(human, *needs.slotOf("hygiene")));
		EXPECT_TRUE(ai.actsOn(human, *needs.slotOf("hunger")));
		EXPECT_FALSE(ai.actsOn(human, *needs.slotOf("temperature")));
		EXPECT_FALSE(ai.actsOn(stranger, *needs.slotOf("recreation")));
	}

	TEST_F(FickleNatureTest, AQueryThatWouldAnswerNothingMidWalkDoesNotDropTheWalk) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		for (int i = 0; i < 100 && !(goingOut(colonist) && getTask(colonist)->state == TaskState::Moving); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(goingOut(colonist) && getTask(colonist)->state == TaskState::Moving) << "never set out";
		const glm::vec2 spot = world::offset(kLanding, getTask(colonist)->chain.stepTarget.position);
		setNeedValue(colonist, "temperature", 40.0F);

		bool acting = false;
		for (int i = 0; i < 600 && !acting; ++i) {
			world->update(kTick);
			ASSERT_TRUE(goingOut(colonist)) << "the walk was dropped, tick " << i;
			acting = world->getComponent<Action>(colonist)->isActive();
		}
		EXPECT_TRUE(acting) << "never arrived";
		EXPECT_LT(glm::distance(world::offset(kLanding, getTask(colonist)->chain.stepTarget.position), spot), 0.5F) << "walked somewhere else";
	}

	// A kept spot whose route finds no known way mid-walk: the query is asked again and he walks to the new spot, in the
	// same chain. A real failed route can't be staged on open land, so the verdict is written by hand.
	TEST_F(EnjoyNatureTest, AKeptSpotWithNoKnownWayLeadsToANewSpot) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		for (int i = 0; i < 100 && !(goingOutForNature(colonist) && getTask(colonist)->state == TaskState::Moving); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(goingOutForNature(colonist) && getTask(colonist)->state == TaskState::Moving) << "never set out";
		const uint64_t			   instance = getTask(colonist)->instanceId;
		const glm::vec2			   spot = world::offset(kLanding, getTask(colonist)->chain.stepTarget.position);
		const SourceReachMemo::Key now{
			.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = world->getComponent<Memory>(colonist)->beliefVersion
		};
		world->getComponent<SourceReachMemo>(colonist)->recordVerdict(placeKey(kLanding + spot, 0), now, 0);

		bool moved = false;
		for (int i = 0; i < 20 && !moved; ++i) {
			world->update(kTick);
			ASSERT_TRUE(goingOutForNature(colonist)) << "the chain ended, tick " << i;
			ASSERT_EQ(getTask(colonist)->instanceId, instance) << "a new chain started in its place, tick " << i;
			moved = glm::distance(world::offset(kLanding, getTask(colonist)->chain.stepTarget.position), spot) > 0.5F;
		}
		EXPECT_TRUE(moved) << "still walking to the spot with no known way";
		for (int i = 0; i < 600 && !enjoyingNature(colonist); ++i) {
			world->update(kTick);
		}
		EXPECT_TRUE(enjoyingNature(colonist)) << "never enjoyed nature at the new spot";
	}

	// A need's chain with two legs, each to a place: on the second leg the option's first target is drawn for the first
	// `go` again, not kept from the place the second leg walks to.
	class TwoLegNatureTest : public EnjoyNatureTest {
	  protected:
		static constexpr const char* kTwoLegs = R"(<behavior id="two_legs" label="Two legs">
  <need id="recreation" label="Recreation" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="out_and_on"/></need>
  <query id="far_spot" pick="weighted">
    <from place="around" minRadius="20" radius="30" count="8"/>
    <exclude fact="distance" above="30"/>
  </query>
  <query id="near_spot" pick="weighted">
    <from place="around" radius="4" count="8"/>
    <exclude fact="distance" above="4"/>
  </query>
  <action id="pause" label="Pause" seconds="60" interruptable="true"><restore need="recreation" amount="1"/></action>
  <chain id="out_and_on"><go query="far_spot"/><do action="pause"/><go query="near_spot"/><do action="pause"/></chain>
</behavior>)";
		static constexpr const char* kTwoLegTester = R"(<AssetDefinitions><AssetDef><defName>Tester</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/two_legs"/></creature>
</AssetDef></AssetDefinitions>)";

		void writeEntries(const ecs::testing::SyntheticEntries& written) override {
			written.write("behaviors/test/two_legs.xml", kTwoLegs);
			written.write("creatures/Tester/Tester.xml", kTwoLegTester);
		}
	};

	TEST_F(TwoLegNatureTest, OnTheSecondLegTheOptionsFirstTargetIsNotTheSecondLegsPlace) {
		const EntityID colonist = createTester(kStart);
		nav->finishPendingBuilds();
		const auto onSecondLeg = [&] {
			const Task& task = *getTask(colonist);
			return task.chain.depth == 1 && task.chain.frames[0].step >= 2;
		};
		for (int i = 0; i < 600 && !onSecondLeg(); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(onSecondLeg()) << "never reached the second leg";
		int	  decisions = 0;
		auto lastEvaluation = getTrace(colonist)->evaluatedAt;
		for (int i = 0; i < 100 && onSecondLeg(); ++i) {
			world->update(kTick);
			if (!onSecondLeg() || getTrace(colonist)->evaluatedAt == lastEvaluation) {
				continue;
			}
			lastEvaluation = getTrace(colonist)->evaluatedAt;
			const EvaluatedOption* option = recreationOption(colonist);
			if (option == nullptr || !option->targetPosition.has_value()) {
				continue;
			}
			++decisions;
			EXPECT_GT(glm::distance(world::offset(kLanding, *option->targetPosition), world::offset(kLanding, getTask(colonist)->chain.stepTarget.position)), 0.5F)
				<< "the option's first target is the second leg's place";
		}
		EXPECT_GT(decisions, 0) << "no decision on the second leg offered the option";
	}

	// Every water he knows sealed for his width, obstacles felled far off every few ticks: over 10 s at 60
	// ticks a second, the route requests he makes (his needs' and his wanders') stay few. Rounds of a
	// sealed need are asked again only as verdicts reach kVerdictMinTicks.
	TEST_F(AIDecisionHarvestStandTest, RouteRequestsStayFewOverTenSecondsOfChurn) {
		constexpr glm::vec2							 kStart{8.0F, 20.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		for (size_t i = 0; i < kNearestOfCount + 1; ++i) {
			appendTrunkRingWithGap(placed, {14.0F + 4.0F * static_cast<float>(i), 20.0F});
		}
		placeTrees(placed);
		startChurn();
		const auto colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		for (size_t i = 0; i < kNearestOfCount + 1; ++i) {
			addKnownEntity(colonist, {14.0F + 4.0F * static_cast<float>(i), 20.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		}
		nav->finishPendingBuilds();

		constexpr float		kFrame = 1.0F / 60.0F;
		const std::uint64_t before = nav->routeStats().requests;
		for (int i = 0; i < 600; ++i) {
			churn(i);
			world->update(kFrame);
		}
		const std::uint64_t requests = nav->routeStats().requests - before;
		EXPECT_GE(requests, 2U) << "the waters were never asked for";
		EXPECT_LE(requests, 12U) << "requests over 10 s of churn";
	}

	// Inside a ring sealed for his width, thirsty, with water outside: every route he asks (the water, each
	// wander point) finds no known way. He decides once at the first failure, then on the 0.5 s interval:
	// never once per failure, never per frame, and he never freezes.
	TEST_F(AIDecisionHarvestStandTest, AColonistWhoseEveryRouteFailsDecidesOnTheInterval) {
		constexpr glm::vec2							 kInside{40.0F, 40.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		appendWideTrunkRingWithGap(placed, kInside);
		placeTrees(placed);
		const auto colonist = createHuman(kInside);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, kInside + glm::vec2{-15.0F, 0.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		ASSERT_FALSE(routesTo(*nav, kInside, kInside + glm::vec2{-15.0F, 0.0F}));

		constexpr float kFrame = 1.0F / 60.0F;
		// Settle past the first request and its failure.
		for (int i = 0; i < 60; ++i) {
			world->update(kFrame);
		}
		const std::uint64_t asked		 = nav->routeStats().requests;
		int					decisions	 = 0;
		auto				lastDecision = getTrace(colonist)->evaluatedAt;
		for (int frame = 0; frame < 180; ++frame) { // 3 s
			world->update(kFrame);
			decisions += getTrace(colonist)->evaluatedAt != lastDecision ? 1 : 0;
			lastDecision = getTrace(colonist)->evaluatedAt;
			ASSERT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), kInside), 1.4F) << "he got out";
		}
		EXPECT_GE(decisions, 5) << "he froze";
		EXPECT_LE(decisions, 8) << "about one decision per 0.5 s interval over 3 s, not one per failure or frame";
		EXPECT_LE(nav->routeStats().requests - asked, static_cast<std::uint64_t>(decisions)) << "more requests than decisions";
	}

	// In a clearing amid a picket of obstacles whose gaps (0.4 m) join the ground for connected and fit no
	// mover's disc, no wander point is offered (none fits him), so no wander route is asked and fails.
	TEST_F(AIDecisionHarvestStandTest, WanderPointsFitHisDisc) {
		const std::string	boulder = registerBoulder(0.25F);
		constexpr glm::vec2 kClearing{60.0F, 60.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		for (int y = -12; y <= 12; ++y) {
			for (int x = -12; x <= 12; ++x) {
				const glm::vec2 at = kClearing + 0.9F * glm::vec2{static_cast<float>(x), static_cast<float>(y)};
				const float		d  = glm::distance(at, kClearing);
				if (d > 1.8F && d < 11.0F) {
					placed.emplace_back(boulder, at);
				}
			}
		}
		placeTrees(placed);
		const auto colonist = createHuman(kClearing);
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->connected(kLanding + kClearing, kLanding + (kClearing + glm::vec2{4.05F, 4.05F}))) << "the gaps join the ground";

		int wanderFailures = 0;
		for (int i = 0; i < 100; ++i) {
			const bool wasFailed = getTask(colonist)->navState == NavState::CantFindWayTo;
			world->update(kTick);
			const Task& task = *getTask(colonist);
			wanderFailures += !wasFailed && wandering(colonist) && task.navState == NavState::CantFindWayTo ? 1 : 0;
		}
		EXPECT_EQ(wanderFailures, 0) << "a wander point his disc does not fit was offered";
	}

	// A colonist walking to water whom the snap holds inside a placed obstacle while a route he asked from
	// just outside it is still out (so he is not awaiting the snap): a decision then would find him
	// connected to nothing and drop his task. The decision waits on the snap instead, and his task stands.
	TEST_F(AIDecisionHarvestStandTest, ADecisionWhileTheSnapHoldsHimKeepsHisTask) {
		const std::string	boulder = registerBoulder(6.0F);
		constexpr glm::vec2 kRock{100.0F, 100.0F};
		constexpr glm::vec2 kWater{130.0F, 100.0F};
		placeTrees({{boulder, kRock}});
		const auto colonist = createHuman(kRock + glm::vec2{0.0F, -10.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, kWater, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		for (int i = 0; i < 2 * kRouteAnswerTicks && !followingRoute(colonist); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(followingRoute(colonist)) << "never set off for the water";
		const std::uint64_t instance = getTask(colonist)->instanceId;

		Task& task = *getTask(colonist);
		ecs::setPosition(*world, colonist, kLanding + kRock);
		world->getComponent<NavPath>(colonist)->valid  = false;
		task.routeTicket = nav->requestRoute(kLanding + (kRock + glm::vec2{0.0F, -7.0F}), std::array{task.targetPosition}, 0.3F, {});
		task.routeGoal	 = task.targetPosition;
		requestDecision(task);
		world->update(kTick);
		ASSERT_TRUE(nav->snapHolds(colonist)) << "the snap freed him";
		ASSERT_FALSE(task.awaitingSnap);
		EXPECT_EQ(task.instanceId, instance) << "a decision while the snap held him dropped his task";
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
	}

	// Two hungry colonists side by side whose nearest bush is ringed with a gap too narrow for them. The
	// first's request names the ringed bush and the next; the second, seeing the ringed one taken, names
	// the next and claims it; the first's answer then reaches it too, and he does not take it from the
	// second: he decides again and goes to the one after. They never both walk to one bush.
	TEST_F(AIDecisionHarvestStandTest, TwoHungryColonistsDoNotBothTakeTheNextSource) {
		const uint32_t	bush = registerBerryBush(assets::AssetRegistry::Get());
		constexpr glm::vec2 kRinged{12.0F, 20.0F};
		constexpr glm::vec2 kNext{8.0F, 30.0F};
		constexpr glm::vec2 kAfter{8.0F, 40.0F};
		std::vector<std::pair<std::string, glm::vec2>> placed;
		appendTrunkRingWithGap(placed, kRinged);
		placeTrees(placed);
		std::array<EntityID, 2> colonists{createHuman({8.0F, 20.0F}), createHuman({8.0F, 21.0F})};
		for (const EntityID colonist : colonists) {
			satisfyAllNeeds(*getNeeds(colonist));
			setNeedValue(colonist, "hunger", 30.0F);
			for (const glm::vec2 at : {kRinged, kNext, kAfter}) {
				addKnownEntity(colonist, at, bush, assets::CapabilityType::Harvestable);
			}
		}
		nav->finishPendingBuilds();

		bool bothWalking = false;
		for (int i = 0; i < 40 && !bothWalking; ++i) {
			world->update(kTick);
			bothWalking = followingRoute(colonists[0]) && followingRoute(colonists[1]);
			if (followingRoute(colonists[0]) && followingRoute(colonists[1])) {
				EXPECT_NE(world::offset(kLanding, getTask(colonists[0])->workTarget()), world::offset(kLanding, getTask(colonists[1])->workTarget())) << "both walk to one bush, tick " << i;
			}
		}
		ASSERT_TRUE(bothWalking) << "they never both set off";
		std::array<glm::vec2, 2> targets{world::offset(kLanding, getTask(colonists[0])->workTarget()), world::offset(kLanding, getTask(colonists[1])->workTarget())};
		std::sort(targets.begin(), targets.end(), [](glm::vec2 a, glm::vec2 b) { return a.y < b.y; });
		EXPECT_TRUE(isNear(targets[0], kNext));
		EXPECT_TRUE(isNear(targets[1], kAfter));
	}

	// The harvest it is on keeps its stand point: carried round to the far side of the tree mid-walk, the
	// colonist would work the stand point out again on that side, which would read as another task. It
	// keeps the task (same instance) and the target, and the harvest completes.
	TEST_F(AIDecisionHarvestStandTest, HarvestInProgressKeepsItsStandPoint) {
		const std::string tree = registerTree(1.0F);
		const glm::vec2	  at{20.0F, 20.0F};
		placeTrees({{tree, at}});

		GoalTaskRegistry::Get().clear();
		const EntityID station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + (at + glm::vec2{-12.0F, 0.0F}));
		world->addComponent<WorkQueue>(station).addJob("Recipe_BerryNeed", 1);
		world->addComponent<Inventory>(station, Inventory::createForStorage());
		GoalTask craft;
		craft.type				  = GoalType::Craft;
		craft.owner				  = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity	  = station;
		craft.destinationPosition = kLanding + at;
		craft.status			  = GoalStatus::Blocked;
		GoalTask cut;
		cut.type				= GoalType::Harvest;
		cut.destinationEntity	= station;
		cut.destinationPosition = kLanding + at;
		cut.yieldDefNameId		= assets::AssetRegistry::Get().getDefNameId("Berry");
		cut.status				= GoalStatus::Available;
		cut.owner				= GoalOwner::CraftingGoalSystem;
		cut.parentGoalId		= GoalTaskRegistry::Get().createGoal(std::move(craft));
		GoalTaskRegistry::Get().createGoal(std::move(cut));

		const EntityID colonist = createHuman(at + glm::vec2{-12.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, at, assets::AssetRegistry::Get().getDefNameId(tree), assets::CapabilityType::Harvestable);
		nav->finishPendingBuilds();
		for (int i = 0; i < 20 && !running(colonist, "cut_and_carry_in"); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(running(colonist, "cut_and_carry_in"));
		const uint64_t	instance = getTask(colonist)->instanceId;
		const glm::vec2 standAt	 = world::offset(kLanding, getTask(colonist)->targetPosition);
		ASSERT_LT(standAt.x, at.x) << "the stand point is on the west side";

		ecs::setPosition(*world, colonist, kLanding + (at + glm::vec2{3.0F, 1.5F})); // round the far side
		for (int i = 0; i < 10; ++i) {
			requestDecision(*getTask(colonist));
			world->update(kTick);
			ASSERT_EQ(getTask(colonist)->instanceId, instance) << "re-selected as a new task at tick " << i;
			ASSERT_TRUE(isNear(getTask(colonist)->targetPosition, standAt)) << "the stand point moved at tick " << i;
		}
		const auto& time = world->getSystem<TimeSystem>();
		bool		harvested = false;
		for (int i = 0; i < 600 && !harvested; ++i) {
			world->update(kTick);
			harvested = worldSourceRegrowingUntil(trees, assets::AssetRegistry::Get().getDefNameId(tree), kLanding + at, time.simulationSeconds()).has_value();
		}
		EXPECT_TRUE(harvested);
	}

	// A pile lying at the centre of a placed obstacle that stays in the world (what a harvest dropped before
	// drops went beside the source) is reached from a stand point beside the obstacle and hauled.
	TEST_F(AIDecisionHarvestStandTest, PileInsideAPlacedObstacleIsHauled) {
		assets::AssetDefinition stone;
		stone.defName					= "Stone";
		stone.label						= "Stone";
		stone.handsRequired				= 1;
		stone.category					= assets::ItemCategory::RawMaterial;
		stone.capabilities.carryable	= assets::CarryableCapability{5};
		stone.itemProperties			= assets::ItemProperties{};
		stone.itemProperties->stackSize = 40;
		stone.itemProperties->massKg	= 0.5F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(stone));
		const uint32_t stoneId = assets::AssetRegistry::Get().getDefNameId("Stone");

		constexpr glm::vec2 kRock{100.0F, 100.0F};
		constexpr glm::vec2 kStation{115.0F, 100.0F};
		placeTrees({{registerBoulder(1.0F), kRock}});
		const EntityID colonist = createHuman({85.0F, 100.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + kRock);
		makeLoosePile(*world, pile, stoneId, kLanding + kRock, 3);
		addKnownEntity(colonist, kRock, stoneId, assets::CapabilityType::Carryable);

		GoalTaskRegistry::Get().clear();
		const EntityID station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + kStation);
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_StoneThree";
		recipe.label   = recipe.defName;
		recipe.inputs.push_back({"Stone", 3});
		recipe.workAmount = assets::kTestRecipeWorkAmount;
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		world->addComponent<WorkQueue>(station).addJob(recipe.defName, 1);
		world->addComponent<Inventory>(station, Inventory::createForStorage());
		GoalTask craft;
		craft.type				  = GoalType::Craft;
		craft.owner				  = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity	  = station;
		craft.destinationPosition = kLanding + kStation;
		craft.status			  = GoalStatus::Blocked;
		GoalTask haul;
		haul.type				 = GoalType::Haul;
		haul.owner				 = GoalOwner::CraftingGoalSystem;
		haul.destinationEntity	 = station;
		haul.destinationPosition = kLanding + kStation;
		haul.acceptedDefNameIds	 = {stoneId};
		haul.parentGoalId		 = GoalTaskRegistry::Get().createGoal(std::move(craft));
		GoalTaskRegistry::Get().createGoal(std::move(haul));
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->isValidPosition(kLanding + kRock)) << "the boulder's collider is placed";

		const auto delivered = [&] { return world->getComponent<Inventory>(station)->getQuantity("Stone"); };
		for (int i = 0; i < 600 && delivered() < 3; ++i) {
			world->update(kTick);
		}
		EXPECT_EQ(delivered(), 3U) << "the pile inside the boulder was never hauled";
	}

	// A cut that yields more than he can carry leaves the rest beside the source, outside its collider, on
	// ground he can stand on: never at its centre, which no route reaches while the source stands.
	TEST_F(AIDecisionHarvestStandTest, UncarriedYieldLandsBesideTheSource) {
		assets::AssetDefinition tree;
		tree.defName = "Test_LadenBerryTree";
		tree.label	 = tree.defName;
		tree.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {1.0F, 1.0F}});
		tree.capabilities.harvestable				= assets::HarvestableCapability{};
		tree.capabilities.harvestable->yieldDefName = "Berry";
		tree.capabilities.harvestable->amountMin	= 2000;
		tree.capabilities.harvestable->amountMax	= 2000;
		tree.capabilities.harvestable->durability	= 10.0F;
		tree.capabilities.harvestable->destructive	= false;
		tree.capabilities.harvestable->regrowthTime = 600.0F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(tree));
		std::vector<glm::vec2> drops;
		world->getSystem<ActionSystem>().setDropResourceCallback(countedDrops(
			[&](const std::string&, world::WorldPoint at, uint32_t, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y; drops.emplace_back(x, y); }));

		constexpr glm::vec2 kTree{20.0F, 20.0F};
		placeTrees({{"Test_LadenBerryTree", kTree}});
		harvestFrom("Test_LadenBerryTree", 1.0F, kTree, kTree + glm::vec2{-12.0F, 0.0F});
		ASSERT_FALSE(drops.empty()) << "everything was carried: nothing was left to drop";
		for (const glm::vec2 drop : drops) {
			const glm::vec2 off = glm::abs(drop - kTree);
			EXPECT_GT(std::max(off.x, off.y), 1.0F) << "dropped inside the source's collider";
			EXPECT_TRUE(nav->isValidPosition(kLanding + drop)) << "dropped where nobody can stand";
			EXPECT_LT(glm::distance(drop, kTree), 3.0F) << "dropped away from the source";
		}
	}

	// A hungry colonist whose only food is a pile lying at the centre of a placed obstacle eats it.
	TEST_F(AIDecisionHarvestStandTest, FoodOnlyInsideAPlacedObstacleIsEaten) {
		constexpr glm::vec2 kRock{100.0F, 100.0F};
		placeTrees({{registerBoulder(1.0F), kRock}});
		// Berries a pile is picked up from are carryable, as every shipped item is; the eat's take picks up a pile by it.
		assets::AssetDefinition berry = *assets::AssetRegistry::Get().getDefinition("Berry");
		berry.capabilities.carryable = assets::CarryableCapability{1};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(berry));
		const EntityID colonist = createHuman({88.0F, 100.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		setNeedValue(colonist, "hunger", 5.0F);
		const uint32_t berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		const EntityID pile	   = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + kRock);
		makeLoosePile(*world, pile, berryId, kLanding + kRock, 5);
		addKnownEntity(colonist, kRock, berryId, assets::CapabilityType::Carryable);
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->isValidPosition(kLanding + kRock)) << "the boulder's collider is placed";

		for (int i = 0; i < 600 && getNeeds(colonist)->get("hunger").value < 50.0F; ++i) {
			world->update(kTick);
		}
		EXPECT_GE(getNeeds(colonist)->get("hunger").value, 50.0F) << "the food inside the boulder was never eaten";
	}

	// A structure whose own place is inside a placed obstacle is torn down from the walkable point nearest that place,
	// which is the target his route and its reach are asked for; one with no walkable point near it is no source.
	TEST_F(AIDecisionHarvestStandTest, ATeardownWhosePlaceIsInsideAnObstacleIsWorkedFromTheNearestWalkablePoint) {
		constexpr glm::vec2 kPlace{100.0F, 100.0F};
		constexpr glm::vec2 kOffTheMesh{1300.0F, 1300.0F}; // within his work-distance limit
		placeTrees({{registerBoulder(1.0F), kPlace}});
		const auto teardownAt = [&](glm::vec2 at) {
			const EntityID structure = world->createEntity();
			ecs::setPosition(*world, structure, kLanding + at);
			world->addComponent<Structure>(structure, Structure{StructureKind::Foundation, /*graphId=*/0});
			StructureBlueprint blueprint;
			blueprint.phase		  = StructureBlueprint::BuildPhase::Complete;
			blueprint.workTotal	  = 20.0F;
			blueprint.workDone	  = 20.0F;
			blueprint.demolishing = true;
			world->addComponent<StructureBlueprint>(structure, std::move(blueprint));
			GoalTask goal;
			goal.type				 = GoalType::Deconstruct;
			goal.owner				 = GoalOwner::ConstructionGoalSystem;
			goal.destinationEntity	 = structure;
			goal.destinationPosition = kLanding + at;
			goal.status				 = GoalStatus::Available;
			return std::pair{structure, GoalTaskRegistry::Get().createGoal(std::move(goal))};
		};
		const EntityID structure = teardownAt(kPlace).first;
		const uint64_t farGoal	 = teardownAt(kOffTheMesh).second;
		int			   tornDown	 = 0;
		world->getSystem<ActionSystem>().setStructureDeconstructedCallback([&](EntityID entity) { tornDown += entity == structure ? 1 : 0; });
		const EntityID colonist = createHuman({92.0F, 100.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1); // no gather-food option in the way
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->isValidPosition(kLanding + kPlace)) << "test setup: the structure's place is inside the boulder";
		const std::optional<glm::vec2> stand = test::metersFromLanding(nav->nearestPathablePoint(kLanding + kPlace));
		ASSERT_TRUE(stand.has_value());

		for (int i = 0; i < 60 && !running(colonist, "deconstruct"); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(running(colonist, "deconstruct"));
		const ChainTarget& destination = getTask(colonist)->chain.destination;
		EXPECT_EQ(destination.entity(), structure);
		EXPECT_TRUE(isNear(destination.position, *stand)) << "the stand point is the target";
		EXPECT_TRUE(isNear(destination.goal, *stand));
		EXPECT_TRUE(isNear(getTask(colonist)->workTarget(), *stand)) << "the route is asked for the stand point, not the structure's place";
		const auto& options = getTrace(colonist)->options;
		const auto	unreachable = std::ranges::find(options, farGoal, &EvaluatedOption::chainGoalId);
		ASSERT_NE(unreachable, options.end());
		EXPECT_EQ(unreachable->status, OptionStatus::NoSource) << "no walkable point near it";

		std::optional<glm::vec2> workedFrom;
		for (int i = 0; i < 1200 && tornDown == 0; ++i) {
			world->update(kTick);
			if (ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "deconstruct")) {
				workedFrom = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			}
		}
		EXPECT_EQ(tornDown, 1);
		ASSERT_TRUE(workedFrom.has_value());
		EXPECT_LT(glm::distance(*workedFrom, *stand), 1.0F) << "worked from beside the stand point";
		EXPECT_TRUE(nav->isValidPosition(kLanding + *workedFrom));
	}

	// Walking east over ground walked before, walls go up across his route ahead of him, each seen as it
	// goes up, and each makes it stale. He walks on while every replacement is out: no tick finds him
	// standing with a route out, each replacement takes him on from where he stands (never back west),
	// and he arrives.
	TEST_F(AIDecisionHarvestStandTest, ReplanningWalksOnWhileTheNewRouteIsOut) {
		constexpr glm::vec2 kStart{10.0F, 100.0F};
		constexpr glm::vec2 kGoal{250.0F, 100.0F};
		meshBand(*world, {kStart, kGoal});
		const auto colonist = createColonist(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		auto& ai = world->getSystem<AIDecisionSystem>();
		ai.enterControl(colonist);
		ASSERT_TRUE(ai.issuePlayerMoveOrder(colonist, kLanding + kGoal).has_value());

		// Each goes up once he is this close to it, short across his way.
		constexpr float		 kAhead = 15.0F;
		std::vector<float>	 wallsAt{60.0F, 100.0F, 140.0F, 180.0F, 220.0F};
		const auto			 wallUp = [&](float x) {
			const auto xMm	  = static_cast<std::int64_t>(x * 1000.0F);
			const auto yMm	  = static_cast<std::int64_t>(kStart.y * 1000.0F);
			const auto commit = construction.commitSegment(
				construction::test::landingFrame(), {xMm, yMm - 3000}, {xMm, yMm + 3000}, "Wood", "Standard", construction::kInvalidFoundation, construction.version()
			);
			ASSERT_TRUE(commit.ok());
			for (const auto id : commit.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
				world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(id));
			}
		};

		const Task&		 task	  = *getTask(colonist);
		const ecs::Location& atLocation		  = *world->getComponent<ecs::Location>(colonist);
		const glm::vec2& velocity = world->getComponent<Velocity>(colonist)->value;
		const std::uint64_t asked = nav->routeStats().requests;
		bool				set	  = false;
		int					stoodWithRouteOut = 0;
		int					backward		  = 0;
		std::uint64_t		routeNumber		  = 0;
		for (int i = 0; i < 2000 && glm::distance(world::offset(kLanding, atLocation.point), kGoal) > 1.0F; ++i) {
			if (!wallsAt.empty() && world::offset(kLanding, atLocation.point).x >= wallsAt.front() - kAhead) {
				wallUp(wallsAt.front());
				wallsAt.erase(wallsAt.begin());
			}
			const std::uint64_t answeredBefore = nav->routeStats().answered;
			world->update(kTick);
			set = set || glm::length(velocity) > 0.0F;
			if (set && task.routeTicket != 0 && glm::length(velocity) == 0.0F) {
				++stoodWithRouteOut;
			}
			const NavPath* route = world->getComponent<NavPath>(colonist);
			if (nav->routeStats().answered != answeredBefore && route != nullptr && route->valid && route->waypoints.size() >= 2) {
				backward += world::offset(kLanding, route->waypoints[1]).x < world::offset(kLanding, atLocation.point).x - 0.1F ? 1 : 0;
				// It starts where he stood when it landed, a tick's stride behind him now (2 m/s).
				EXPECT_LE(glm::distance(world::offset(kLanding, route->waypoints.front()), world::offset(kLanding, atLocation.point)), 2.0F * kTick + 0.01F) << "the new route doesn't start where he stands";
				EXPECT_NE(route->routeNumber, routeNumber) << "the new route passes for the one before";
				routeNumber = route->routeNumber;
			}
		}
		EXPECT_TRUE(wallsAt.empty());
		EXPECT_LE(glm::distance(world::offset(kLanding, atLocation.point), kGoal), 1.0F) << "never arrived";
		EXPECT_GT(nav->routeStats().requests - asked, 2U) << "no wall went up across his route: nothing was replanned";
		EXPECT_EQ(stoodWithRouteOut, 0) << "a replan stopped him";
		EXPECT_EQ(backward, 0) << "a new route sent him back";
	}

	// A colonist walking to water when a placed obstacle with nothing clear near lands on him: the replan
	// from inside it is "no known way", which the snap makes "not now", and he asks nothing while he is
	// held. Released, he asks once and goes.
	TEST_F(AIDecisionHarvestStandTest, AColonistTheSnapHoldsAsksAgainOnlyOnceReleased) {
		const std::string	boulder = registerBoulder(6.0F);
		constexpr glm::vec2 kRock{100.0F, 100.0F};
		constexpr glm::vec2 kWater{130.0F, 100.0F};
		const auto			colonist = thirstyColonistHeldBySnap(boulder, kRock, kWater);
		const Task&			task	 = *getTask(colonist);
		ASSERT_TRUE(task.chain.active());
		ASSERT_TRUE(nav->snapHolds(colonist)) << "the snap freed him";
		ASSERT_TRUE(task.awaitingSnap);
		const std::uint64_t asked = nav->routeStats().requests;
		for (int i = 0; i < 10; ++i) { // 1 s: two interval decisions
			world->update(kTick);
			ASSERT_TRUE(nav->snapHolds(colonist));
		}
		EXPECT_EQ(nav->routeStats().requests, asked) << "he asked while held";
		EXPECT_TRUE(task.chain.active());

		ecs::setPosition(*world, colonist, kLanding + (kRock + glm::vec2{10.0F, 0.0F}));
		world->update(kTick);
		EXPECT_EQ(nav->routeStats().requests, asked + 1) << "released, he asked other than once";
		for (int i = 0; i < kRouteAnswerTicks && !followingRoute(colonist); ++i) {
			world->update(kTick);
		}
		EXPECT_TRUE(followingRoute(colonist)) << "released, he never set off";
	}

	// A rock comes to stand where he asked from, just after he asked, as furniture does that he sets up over his own feet. The
	// snap moves him out, or he was off that spot already: he asks once more from where he is and goes, with nothing held
	// against the water.
	TEST_F(AIDecisionHarvestStandTest, AnObstacleWhereHeAskedFromIsNoVerdictOnHisTarget) {
		const std::string boulder = registerBoulder(0.5F);
		for (const bool isOffItAlready : {false, true}) {
			SCOPED_TRACE(isOffItAlready);
			const glm::vec2 from{20.0F, isOffItAlready ? 60.0F : 20.0F};
			const glm::vec2 water = from + glm::vec2{15.0F, 0.0F};
			const EntityID	colonist = createHuman(from);
			satisfyAllNeeds(*getNeeds(colonist));
			addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
			setNeedValue(colonist, "thirst", 30.0F);
			addKnownEntity(colonist, water, kWaterDefId, assets::CapabilityType::Drinkable);
			nav->finishPendingBuilds();
			for (int i = 0; i < kRouteAnswerTicks && getTask(colonist)->routeTicket == 0; ++i) {
				world->update(kTick);
			}
			ASSERT_NE(getTask(colonist)->routeTicket, 0U);
			ASSERT_TRUE(running(colonist, "common/drink_at_water"));
			const std::uint64_t	  asked = nav->routeStats().requests;
			const world::WorldPoint askedFrom = getTask(colonist)->routeAskedFrom;
			ASSERT_TRUE(askedFrom == world->getComponent<Location>(colonist)->point);

			const EntityID rock = world->createEntity();
			ecs::setPosition(*world, rock, askedFrom + glm::vec2{0.2F, 0.0F});
			world->addComponent<Appearance>(rock, Appearance{boulder});
			if (isOffItAlready) {
				ecs::setPosition(*world, colonist, askedFrom + glm::vec2{0.0F, 2.0F});
			}
			for (int i = 0; i < 2 * kRouteAnswerTicks && !followingRoute(colonist); ++i) {
				world->update(kTick);
				const SourceReachMemo& memo = *world->getComponent<SourceReachMemo>(colonist);
				ASSERT_EQ(memo.verdictCount(), 0U) << "update " << i;
				ASSERT_EQ(memo.refusalsInARow(), 0U) << "update " << i;
				ASSERT_NE(getTask(colonist)->navState, NavState::CantFindWayTo) << "update " << i;
			}
			EXPECT_TRUE(followingRoute(colonist)) << "he never set off";
			EXPECT_FALSE(nav->isValidPosition(askedFrom)) << "test setup: the rock isn't where he asked from";
			EXPECT_TRUE(running(colonist, "common/drink_at_water"));
			EXPECT_EQ(nav->routeStats().requests, asked + 1);
			world->destroyEntity(colonist);
		}
	}

	// Held by a snap that never frees him, he is not left awaiting for good: after a few decisions his
	// route fails, with no verdict on the water (his start was the problem, not the water), and the
	// decision that takes the failure picks afresh. Standing inside the obstacle he is connected to
	// nothing, so he asks nothing more, and he keeps deciding on the interval.
	TEST_F(AIDecisionHarvestStandTest, AColonistTheSnapNeverFreesLeavesTheWaitAfterAFewDecisions) {
		const std::string	boulder = registerBoulder(6.0F);
		constexpr glm::vec2 kRock{100.0F, 100.0F};
		constexpr glm::vec2 kWater{130.0F, 100.0F};
		const auto			colonist = thirstyColonistHeldBySnap(boulder, kRock, kWater);
		ASSERT_TRUE(getTask(colonist)->awaitingSnap);
		const std::uint64_t firstTask	 = getTask(colonist)->instanceId;
		const std::uint64_t asked		 = nav->routeStats().requests;
		constexpr int		kTicks		 = 50; // 5 s
		int					leftAt		 = -1;
		int					decisions	 = 0;
		auto				lastDecision = getTrace(colonist)->evaluatedAt;
		for (int i = 0; i < kTicks; ++i) {
			world->update(kTick);
			ASSERT_TRUE(nav->snapHolds(colonist));
			ASSERT_LE(getTask(colonist)->snapWaitDecisions, Task::kSnapWaitDecisions);
			leftAt = leftAt < 0 && getTask(colonist)->instanceId != firstTask ? i : leftAt;
			decisions += leftAt >= 0 && getTrace(colonist)->evaluatedAt != lastDecision ? 1 : 0;
			lastDecision = getTrace(colonist)->evaluatedAt;
		}
		ASSERT_GE(leftAt, 0) << "he awaited the snap for good";
		EXPECT_NE(getTask(colonist)->navState, NavState::AwaitingRoute);
		EXPECT_FALSE(world->getComponent<SourceReachMemo>(colonist)->hasVerdict(placeKey(kLanding + kWater, kWaterDefId)))
			<< "a verdict on the water for a failure that was his start's";
		EXPECT_EQ(nav->routeStats().requests, asked) << "he asked from inside the obstacle";
		EXPECT_GE(decisions, static_cast<int>((kTicks - leftAt) * kTick / 0.5F) - 1) << "he stopped deciding";
	}

	// A footprint cleared in forest at the game's density (a tree every ~3.5 m, colliders by age class):
	// each tree in it is harvested by one decision, and the stranded-colonist recovery never fires (a
	// colonist standing at a stand point, or in a neighbour's collider, is on ground a mover may stand
	// on).
	TEST_F(AIDecisionHarvestStandTest, FootprintClearInDenseForestTakesOneDecisionPerTree) {
		assets::AssetDefinition def;
		def.defName														= "Test_DenseOak";
		def.label														= def.defName;
		def.ageClasses													= {{.name = "sapling", .weight = 0.15F}, {.name = "mature", .weight = 0.6F}, {.name = "veteran", .weight = 0.25F}};
		const float halfExtents[]										= {0.125F, 0.225F, 0.36F};
		for (std::uint8_t a = 0; a < 3; ++a) {
			def.setCollision(a, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {halfExtents[a], halfExtents[a]}});
		}
		def.capabilities.harvestable							   = assets::HarvestableCapability{};
		def.capabilities.harvestable->yieldDefName				   = "Berry";
		def.capabilities.harvestable->amountMin					   = 1;
		def.capabilities.harvestable->amountMax					   = 1;
		def.capabilities.harvestable->durability				   = 5.0F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
		const uint32_t oakId = assets::AssetRegistry::Get().getDefNameId("Test_DenseOak");

		std::vector<std::pair<std::string, glm::vec2>> placed;
		std::vector<glm::vec2>						   inFootprint;
		const glm::vec2								   centre{40.0F, 40.0F};
		for (float x = centre.x - 14.0F; x <= centre.x + 14.0F; x += 3.54F) {
			for (float y = centre.y - 14.0F; y <= centre.y + 14.0F; y += 3.54F) {
				const glm::vec2 p{x, y};
				placed.emplace_back("Test_DenseOak", p);
				if (std::abs(p.x - centre.x) < 4.5F && std::abs(p.y - centre.y) < 4.5F) {
					inFootprint.push_back(p);
				}
			}
		}
		{
			assets::AsyncChunkPlacementResult result{};
			result.coord = (kLanding + glm::vec2(centre.x, centre.y)).chunk();
			for (std::size_t k = 0; k < placed.size(); ++k) {
				assets::PlacedEntity e;
				e.defName		  = placed[k].first;
				e.offset		  = assets::ChunkOffset::of(kLanding + placed[k].second);
				e.traits.ageClass = static_cast<std::uint8_t>(k % 7 == 0 ? 0 : k % 4 == 0 ? 2 : 1);
				result.spatialIndex.insert(e);
			}
			trees.storeChunkResult(std::move(result));
			placeNothingElsewhere(trees);
			nav->setPlacementData(&trees);
		}
		ASSERT_GE(inFootprint.size(), 4U);

		GoalTaskRegistry::Get().clear();
		for (const glm::vec2 p : inFootprint) {
			regionMark(oakId, p, "chop", kLanding + centre);
		}

		const EntityID colonist = createColonist(centre + glm::vec2{-16.5F, 0.0F});
		world->addComponent<Action>(colonist, Action{});
		wireShippedChains();
		satisfyAllNeeds(*getNeeds(colonist));
		for (const glm::vec2 p : inFootprint) {
			addKnownEntity(colonist, p, oakId, assets::CapabilityType::Harvestable);
		}
		nav->finishPendingBuilds();

		std::set<uint64_t> harvestTasks;
		int				   harvestsStarted = 0;
		bool			   wasHarvesting   = false;
		const auto		   left			   = [&] {
			  int standing = 0;
			  for (const glm::vec2 p : inFootprint) {
				  const world::ChunkCoordinate chunk = (kLanding + glm::vec2(p.x, p.y)).chunk();
				  standing += trees.getChunkIndex(chunk)->queryBox(world::WorldGrid::active().metersFromMiddle(chunk, kLanding + p) - 0.01, glm::vec2{0.02F}).empty() ? 0 : 1;
			  }
			  return standing;
		};
		for (int i = 0; i < 6000 && left() > 0; ++i) {
			world->update(kTick);
			for (const EntityID dead : pendingRemoval) {
				world->destroyEntity(dead);
			}
			pendingRemoval.clear();
			const glm::vec2 here = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			ASSERT_FALSE(nav->inSimArea(kLanding + here) && !nav->isOnMesh(kLanding + here)) << "the stranded recovery would fire at (" << here.x << ", " << here.y
																	   << "), tick " << i;
			const Task& task = *getTask(colonist);
			if (running(colonist, "cut_marked") && task.instanceId != 0) {
				harvestTasks.insert(task.instanceId);
			}
			const bool harvesting = performing(colonist, "harvest");
			harvestsStarted += harvesting && !wasHarvesting ? 1 : 0;
			wasHarvesting = harvesting;
		}
		EXPECT_EQ(left(), 0) << "the footprint was never cleared";
		EXPECT_EQ(harvestsStarted, static_cast<int>(inFootprint.size()));
		EXPECT_EQ(harvestTasks.size(), inFootprint.size()) << "a harvest was decided more than once";
	}

	// A cut carried to its station 200 m away over ground walked: the berry tree 100 m west, the station
	// whose job needs its yield 100 m east. The harvest's deposit leg routes and the berries arrive.
	TEST_F(AIDecisionHarvestStandTest, CutCarriedToAStationTwoHundredMetresAwayIsDelivered) {
		const std::string tree = registerTree(0.2F);
		const glm::vec2	  treeAt{-100.0F, 20.0F};
		placeTrees({{tree, treeAt}});
		meshBand(*world, {treeAt, {100.0F, 20.0F}});
		nav->finishPendingBuilds();

		const EntityID station = addCutFor({100.0F, 20.0F});

		const EntityID colonist = createHuman({0.0F, 20.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addKnownEntity(colonist, treeAt, assets::AssetRegistry::Get().getDefNameId(tree), assets::CapabilityType::Harvestable);
		const auto& store = *world->getComponent<Inventory>(station);
		for (int i = 0; i < 4000 && store.getQuantity("Berry") == 0; ++i) {
			world->update(kTick);
		}
		EXPECT_GT(store.getQuantity("Berry"), 0U) << "the cut never reached the station";
	}

	// Use areas and blocked items (rotatable-placed-items 12): a parts station worked only from a strip in front of it,
	// with its real goal systems and the placed item system that judges its room.
	class AIDecisionUseAreaTest : public AIDecisionHarvestStandTest {
	  protected:
		static constexpr const char* kStation = "Test_UseAreaStation";
		static constexpr const char* kBlocker = "Test_UseAreaBlocker";
		static constexpr const char* kTable = "Test_UseAreaTable";
		static constexpr glm::vec2	 kStationAt{20.0F, 20.0F};

		void SetUp() override {
			AIDecisionHarvestStandTest::SetUp();
			world->registerSystem<PlacedItemSystem>().setBlockedCallback([this](EntityID, const std::string&) { ++blockedToasts; });
			world->registerSystem<CraftingGoalSystem>();
			// The craft is the shipped work entry's chain, offered to colony members.
			if (shippedChains.evaluator == nullptr) {
				wireShippedChains();
			}
			registerUseAreaDefs();
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_Nothing";
			recipe.label = recipe.defName;
			recipe.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		}

		static void registerUseAreaDefs() {
			// A table 3 m square whose install target can stand over a whole use area.
			assets::AssetDefinition table;
			table.defName = kTable;
			table.assetType = assets::AssetType::Parts;
			table.parts = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
			table.partsColliders.push_back(
				{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-1.5F, -1.5F}, {1.5F, -1.5F}, {1.5F, 1.5F}, {-1.5F, 1.5F}}}
			);
			assets::AssetRegistry::Get().registerTestDefinition(std::move(table));
			// A bench 1.2 m by 0.6 m used from 0.3 m to 1.1 m in front of it (+y at turn 0).
			assets::AssetDefinition station;
			station.defName = kStation;
			station.assetType = assets::AssetType::Parts;
			assets::PartsAsset parts{.bodyTopMeters = 0.9F};
			parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.6F, 0.3F}, {0.6F, 0.3F}, {0.6F, 1.1F}, {-0.6F, 1.1F}}}}});
			station.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
			station.partsColliders.push_back(
				{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.6F, -0.3F}, {0.6F, -0.3F}, {0.6F, 0.3F}, {-0.6F, 0.3F}}}
			);
			station.capabilities.craftable = assets::CraftableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(station));
			// A storage container filling the strip but for 2 cm along the bench, where no colonist fits.
			assets::AssetDefinition blocker;
			blocker.defName = kBlocker;
			blocker.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.75F, 0.44F}});
			assets::AssetRegistry::Get().registerTestDefinition(std::move(blocker));
		}

		// A crate of `defName` waiting to be installed at `target`, its install target in the index and in no mesh.
		EntityID addPending(const char* defName, glm::vec2 target) {
			const EntityID crate = world->createEntity();
			ecs::setPosition(*world, crate, kLanding + (kStationAt + glm::vec2{-8.0F, -6.0F}));
			world->addComponent<Appearance>(crate, Appearance{defName});
			world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + target});
			return crate;
		}

		void run(int ticks) {
			for (int i = 0; i < ticks; ++i) {
				world->update(kTick);
			}
		}

		EntityID addStation() {
			GoalTaskRegistry::Get().clear();
			const EntityID station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + kStationAt);
			world->addComponent<Rotation>(station, Rotation{0.0F});
			world->addComponent<Appearance>(station, Appearance{kStation});
			world->addComponent<WorkQueue>(station).addJob("Recipe_Nothing", 3);
			world->addComponent<Inventory>(station, Inventory::createForStorage());
			return station;
		}

		EntityID addBlocker() {
			const EntityID container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + (kStationAt + glm::vec2{0.0F, 0.76F}));
			world->addComponent<Appearance>(container, Appearance{kBlocker});
			return container;
		}

		[[nodiscard]] UseState useOf(EntityID entity) const {
			const PlacedItemIndex::Entry* entry = world->getSystem<PlacedItemSystem>().items().find(entity);
			return entry != nullptr ? entry->use : UseState::Usable;
		}

		[[nodiscard]] GoalStatus craftStatus(EntityID station) const {
			const GoalTask* craft = GoalTaskRegistry::Get().getGoalByDestination(station);
			return craft != nullptr ? craft->status : GoalStatus::Available;
		}

		int blockedToasts = 0;
	};

	// The colonist walks round from behind the bench and crafts standing in its use area, never behind it or at its
	// ends, where a stand-off round the collider would have put him.
	TEST_F(AIDecisionUseAreaTest, AColonistCraftsStandingInTheUseArea) {
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();
		const EntityID station = addStation();
		const EntityID colonist = createColonist(kStationAt + glm::vec2{0.0F, -3.0F});
		world->addComponent<Action>(colonist, Action{});
		satisfyAllNeeds(*getNeeds(colonist));
		std::optional<glm::vec2> craftedFrom;
		for (int i = 0; i < 1500 && !craftedFrom.has_value(); ++i) {
			world->update(kTick);
			const Action* action = world->getComponent<Action>(colonist);
			if (running(colonist, "craft_at_station") && action->isActive()) {
				craftedFrom = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			}
		}
		ASSERT_TRUE(craftedFrom.has_value()) << "never crafted";
		EXPECT_EQ(useOf(station), UseState::Usable);
		const glm::vec2 local = *craftedFrom - kStationAt;
		EXPECT_GE(local.y, 0.3F + 0.25F) << "not standing in the strip in front: (" << local.x << ", " << local.y << ")";
		EXPECT_LE(local.y, 1.1F);
		EXPECT_LE(std::abs(local.x), 0.6F);
	}

	// An item flush against a wall, its back nearer its place than its front, is taken apart from its use area: the walkable
	// point nearest its place is in the wall, which would have him work from the wall's far side.
	TEST_F(AIDecisionUseAreaTest, AnItemAgainstAWallIsTakenApartFromItsUseArea) {
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		world->registerSystem<ConstructionSystem>();
		assets::AssetDefinition cabinet;
		cabinet.defName = "Test_WallCabinet";
		cabinet.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts{.bodyTopMeters = 0.9F};
		parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.6F, 0.4F}, {0.6F, 0.4F}, {0.6F, 1.2F}, {-0.6F, 1.2F}}}}});
		cabinet.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		cabinet.partsColliders.push_back(
			{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.6F, -0.2F}, {0.6F, -0.2F}, {0.6F, 0.4F}, {-0.6F, 0.4F}}}
		);
		assets::AssetRegistry::Get().registerTestDefinition(std::move(cabinet));
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_WallCabinet";
		recipe.workAmount = assets::kTestRecipeWorkAmount;
		recipe.inputs.push_back({.defName = "Berry", .count = 2});
		recipe.outputs.push_back({.defName = "Test_WallCabinet"});
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);

		const std::int64_t wallY = 19800 - assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm - 2;
		const std::vector<construction::SegmentId> walls =
			buildWalls(std::array<geometry::Vec2i64, 2>{{{16000, wallY}, {24000, wallY}}}, false);
		const EntityID item = world->createEntity();
		ecs::setPosition(*world, item, kLanding + kStationAt);
		world->addComponent<Rotation>(item, Rotation{0.0F});
		world->addComponent<Appearance>(item, Appearance{"Test_WallCabinet"});
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();
		ASSERT_TRUE(orderApart(*world, item));
		const EntityID colonist = createColonist(kStationAt + glm::vec2{0.0F, 3.0F});
		world->addComponent<Action>(colonist, Action{});
		satisfyAllNeeds(*getNeeds(colonist));
		for (const construction::SegmentId wall : walls) {
			world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(wall));
		}

		std::optional<glm::vec2> workedFrom;
		for (int i = 0; i < 1500 && !workedFrom.has_value(); ++i) {
			world->update(kTick);
			if (ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "deconstruct")) {
				workedFrom = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
			}
		}
		ASSERT_TRUE(workedFrom.has_value()) << "never taken apart";
		EXPECT_EQ(getTask(colonist)->chain.destination.position, kLanding + kStationAt) << "the item's own place is the target";
		const glm::vec2 local = *workedFrom - kStationAt;
		EXPECT_GE(local.y, 0.4F + 0.25F) << "not standing in the use area: (" << local.x << ", " << local.y << ")";
		EXPECT_LE(local.y, 1.2F);
		EXPECT_LE(std::abs(local.x), 0.6F);
	}

	// A bio pile left in the strip (Relieve self on a station leaves one at its foot) has no body, so the bench stays
	// usable and its bills are worked from the strip around it.
	TEST_F(AIDecisionUseAreaTest, ABioPileInTheStripLeavesTheBenchUsable) {
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();
		// As shipped: waste that can be carried, and no collision.
		assets::AssetDefinition bioPile;
		bioPile.defName = "Misc_BioPile";
		bioPile.category = assets::ItemCategory::Waste;
		bioPile.capabilities.waste = assets::WasteCapability{};
		bioPile.capabilities.carryable = assets::CarryableCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bioPile));
		const EntityID station = addStation();
		makeLoosePile(
			*world, world->createEntity(), kLanding + (kStationAt + glm::vec2{0.0F, 0.7F}), makeGoods(*world, "Misc_BioPile", 1)
		);
		const EntityID colonist = createColonist(kStationAt + glm::vec2{0.0F, 3.0F});
		world->addComponent<Action>(colonist, Action{});
		satisfyAllNeeds(*getNeeds(colonist));
		const auto completed = [&] {
			const WorkQueue* queue = world->getComponent<WorkQueue>(station);
			return queue->jobs.empty() ? 3U : queue->jobs.front().completed;
		};
		for (int i = 0; i < 2000 && completed() == 0U; ++i) {
			world->update(kTick);
			ASSERT_EQ(useOf(station), UseState::Usable) << "tick " << i;
		}
		EXPECT_GT(completed(), 0U) << "never crafted beside the pile";
	}

	// A station in its crate, its store holding every input (the recipe has none), is offered to no one: nothing is
	// crafted at it, and its bill and its store wait in the crate.
	TEST_F(AIDecisionUseAreaTest, AStationInItsCrateIsNeverCraftedAt) {
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();
		const EntityID station = addStation();
		addItem(*world->getComponent<Inventory>(station), "Berry", 2);
		world->addComponent<Packaged>(station, Packaged{});
		const EntityID colonist = createColonist(kStationAt + glm::vec2{0.0F, 2.0F});
		world->addComponent<Action>(colonist, Action{});
		satisfyAllNeeds(*getNeeds(colonist));
		for (int i = 0; i < 600; ++i) {
			world->update(kTick);
			ASSERT_FALSE(running(colonist, "craft_at_station")) << "tick " << i;
		}
		const WorkQueue* queue = world->getComponent<WorkQueue>(station);
		ASSERT_EQ(queue->jobs.size(), 1U);
		EXPECT_EQ(queue->jobs.front().completed, 0U);
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Berry"), 2U) << "the store went";
	}

	// A storage container set down in the strip leaves the bench with nowhere to stand: one toast, its craft NowhereToStand across
	// later polls (never Blocked or Available), its bills kept, and a colonist on his way there drops the task. The storage container
	// taken away, the craft comes back of itself and the bills are worked; set down again, a second toast.
	TEST_F(AIDecisionUseAreaTest, ABlockedStationPausesItsBillsAndAColonistDropsItsCraft) {
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();
		const EntityID station = addStation();
		const EntityID colonist = createColonist(kStationAt + glm::vec2{-8.0F, 3.0F});
		world->addComponent<Action>(colonist, Action{});
		satisfyAllNeeds(*getNeeds(colonist));
		for (int i = 0; i < 200 && !running(colonist, "craft_at_station"); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(running(colonist, "craft_at_station")) << "never set off to craft";
		const uint64_t craftInstance = getTask(colonist)->instanceId;
		const auto	   claimsOfCraft = [&] {
			std::size_t count = 0;
			world->getSystem<AIDecisionSystem>().claimIndex().forEachClaim([&](const Claim&, const ClaimHolder& holder) {
				count += holder.instanceId == craftInstance ? 1U : 0U;
			});
			return count;
		};
		ASSERT_GT(claimsOfCraft(), 0U) << "the craft claims its station";

		const EntityID container = addBlocker();
		bool		   dropped = false;
		for (int i = 0; i < 200; ++i) {
			world->update(kTick);
			EXPECT_NE(craftStatus(station), GoalStatus::Blocked);
			dropped = dropped || !running(colonist, "craft_at_station");
		}
		// Only lower rungs are left to him (idle), and his claims still go.
		EXPECT_EQ(claimsOfCraft(), 0U) << "the dropped craft's claims stayed";
		EXPECT_EQ(useOf(station), UseState::Blocked);
		EXPECT_EQ(blockedToasts, 1) << "told once, not every tick";
		EXPECT_EQ(craftStatus(station), GoalStatus::NowhereToStand);
		EXPECT_TRUE(dropped) << "kept walking to a station with nowhere to stand";
		EXPECT_FALSE(running(colonist, "craft_at_station"));
		ASSERT_FALSE(world->getComponent<WorkQueue>(station)->jobs.empty()) << "the bills went";
		EXPECT_EQ(world->getComponent<WorkQueue>(station)->jobs.front().completed, 0U);

		world->destroyEntity(container);
		const auto completed = [&] { return world->getComponent<WorkQueue>(station)->jobs.empty() ? 3U : world->getComponent<WorkQueue>(station)->jobs.front().completed; };
		for (int i = 0; i < 2000 && completed() == 0U; ++i) {
			world->update(kTick);
		}
		EXPECT_EQ(useOf(station), UseState::Usable);
		EXPECT_GT(completed(), 0U) << "the bills never went on";
		EXPECT_EQ(blockedToasts, 1);

		addBlocker();
		for (int i = 0; i < 100; ++i) {
			world->update(kTick);
		}
		EXPECT_EQ(blockedToasts, 2) << "blocked anew after it cleared";
	}

	// A crate's install target in the strip is an obstacle to the room test though it is in no mesh, and a storage container
	// with nowhere to stand has its umbrella NowhereToStand.
	TEST_F(AIDecisionUseAreaTest, APendingTargetBlocksAndAStorageContainerTakesNowhereToStand) {
		world->registerSystem<StorageGoalSystem>();
		assets::AssetDefinition container;
		container.defName = "Test_UseAreaStorageContainer";
		container.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts{.bodyTopMeters = 0.6F};
		parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.6F, 0.3F}, {0.6F, 0.3F}, {0.6F, 1.1F}, {-0.6F, 1.1F}}}}});
		container.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		container.partsColliders.push_back(
			{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.6F, -0.3F}, {0.6F, -0.3F}, {0.6F, 0.3F}, {-0.6F, 0.3F}}}
		);
		assets::AssetRegistry::Get().registerTestDefinition(std::move(container));
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();

		const EntityID storage = world->createEntity();
		ecs::setPosition(*world, storage, kLanding + kStationAt);
		world->addComponent<Rotation>(storage, Rotation{0.0F});
		world->addComponent<Appearance>(storage, Appearance{"Test_UseAreaStorageContainer"});
		world->addComponent<Inventory>(storage, Inventory::createForStorage());
		StorageConfiguration config;
		config.rules.push_back({.defName = "Berry", .minAmount = 0, .maxAmount = 10});
		world->addComponent<StorageConfiguration>(storage, std::move(config));
		for (int i = 0; i < 70; ++i) {
			world->update(kTick);
		}
		ASSERT_EQ(useOf(storage), UseState::Usable);

		// A packaged blocker waiting to be installed across the strip.
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(12.0F, 22.0F));
		world->addComponent<Appearance>(crate, Appearance{"Test_UseAreaStorageContainer"});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + (kStationAt + glm::vec2{0.0F, 0.92F})});
		for (int i = 0; i < 70; ++i) {
			world->update(kTick);
		}
		EXPECT_EQ(useOf(storage), UseState::Blocked) << "the pending target is in the way";
		const GoalTask* umbrella = GoalTaskRegistry::Get().getGoalByDestination(storage);
		ASSERT_NE(umbrella, nullptr);
		EXPECT_EQ(umbrella->status, GoalStatus::NowhereToStand);

		// No source while blocked, but its berries are still the colony's stock: the storage container list chain queries read keeps it.
		addItem(*world->getComponent<Inventory>(storage), "Berry", 3);
		const EntityID knower = createColonist({12.0F, 18.0F});
		addKnownEntity(knower, kStationAt, assets::AssetRegistry::Get().getDefNameId("Test_UseAreaStorageContainer"), assets::CapabilityType::Storage);
		ColonyStorageKnowledge knowledge;
		std::vector<queries::KnownStorageContainer> listed;
		listStorageContainers(*world, assets::AssetRegistry::Get(), knowledge, listed);
		ASSERT_EQ(listed.size(), 1U) << "a blocked storage container's stock is left out of colony_stock";
		EXPECT_EQ(listed[0].quantity, 3U);
		EXPECT_TRUE(listed[0].nowhereToStand);

		world->destroyEntity(crate);
		for (int i = 0; i < 70; ++i) {
			world->update(kTick);
		}
		EXPECT_EQ(useOf(storage), UseState::Usable);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(storage)->status, GoalStatus::Available);
	}

	// The storage container list chain queries read (storageContainers) is built again only when something it lists has
	// changed, and every kind of change is seen by the next read.
	class StorageContainerListTest : public AIDecisionSystemTest {
	  protected:
		void SetUp() override {
			AIDecisionSystemTest::SetUp();
			auto& registry = assets::AssetRegistry::Get();
			ASSERT_NE(registerPullItem(registry, kStone), 0U);
			assets::AssetDefinition log;
			log.defName = kLog;
			log.label = kLog;
			log.handsRequired = 2;
			log.category = assets::ItemCategory::RawMaterial;
			log.capabilities.carryable = assets::CarryableCapability{1};
			log.itemProperties = assets::ItemProperties{};
			log.itemProperties->stackSize = 40;
			log.itemProperties->massKg = 2.5F;
			registry.registerTestDefinition(std::move(log));
			registerStorageDef(registry, kStorageContainer);
			storageContainerDefId = registry.getDefNameId(kStorageContainer);
			knower = createColonist({0.0F, 0.0F});
		}

		/// A storage container holding `quantity` of `item` at `at`, which the colony knows.
		EntityID knownStorageContainer(glm::vec2 at, uint32_t quantity, const std::string& item = kStone) {
			const EntityID container = makeStorageContainer(at, kStorageContainer, item, StoragePriority::Medium, quantity);
			addKnownEntity(knower, at, storageContainerDefId, assets::CapabilityType::Storage);
			return container;
		}

		/// The list's entry for `container`, read as a chain query reads it; nullopt when it lists none.
		std::optional<queries::KnownStorageContainer> listed(EntityID container) {
			uint64_t stamp = 0;
			for (const queries::KnownStorageContainer& known : world->getSystem<AIDecisionSystem>().storageContainers(stamp)) {
				if (known.storageContainer == container) {
					return known;
				}
			}
			return std::nullopt;
		}

		static constexpr const char* kStone = "Test_ListStone";
		static constexpr const char* kLog = "Test_ListLog";
		static constexpr const char* kStorageContainer = "Test_ListStorageContainer";
		uint32_t					 storageContainerDefId = 0;
		EntityID					 knower = kInvalidEntity;
	};

	// Colonists walking and deciding, remembering things that are not storage containers, and piles lifted and dropped
	// away from any storage container change nothing the list reads.
	TEST_F(StorageContainerListTest, IsNotBuiltAgainWhileColonistsGoAboutThingsThatAreNotStorageContainers) {
		world->registerSystem<MovementSystem>();
		world->registerSystem<PhysicsSystem>();
		const EntityID container = knownStorageContainer({4.0F, 0.0F}, 5);
		const EntityID walker = createHuman({-6.0F, 0.0F});
		ASSERT_EQ(listed(container)->quantity, 5U);
		const glm::vec2 walkerStart = world::offset(kLanding, world->getComponent<ecs::Location>(walker)->point);
#ifdef DEVELOPMENT_BUILD
		const uint64_t built = storageContainerListBuilds();
#endif
		auto&			   registry = assets::AssetRegistry::Get();
		const uint32_t	   stoneId = registry.getDefNameId(kStone);
		const glm::vec2	   pileAt{-30.0F, 0.0F};
		uint32_t		   dropped = 0;
		const DropResourceCallback drop = [&dropped](Goods goods, world::WorldPoint, world::WorldPoint) { dropped += unitsOf(std::move(goods)); };
		for (int update = 0; update < 120; ++update) {
			world->update(0.05F);
			if (update == 10) {
				addKnownEntity(walker, {20.0F, 0.0F}, kBerryBushDefId, assets::CapabilityType::Harvestable);
				addKnownEntity(knower, {22.0F, 3.0F}, kBerryBushDefId + 1, assets::CapabilityType::Harvestable);
			}
			if (update == 20) {
				const EntityID pile = world->createEntity();
				ecs::setPosition(*world, pile, kLanding + pileAt);
				world->addComponent<Appearance>(pile, Appearance{kStone});
				makeLoosePile(*world, pile, stoneId, kLanding + pileAt, 4);
				addItem(*world->getComponent<Inventory>(walker), kStone, 4);
				destroyWorldEntity(*world, pile);
			}
			if (update == 30) {
				Goods stones = world->getComponent<Inventory>(walker)->removeItem(kStone, 4);
				EXPECT_EQ(stones.quantity(), 4U);
				EXPECT_EQ(storeOrDrop(*world, std::move(stones), kLanding + pileAt, drop), 0U) << "no storage container within reach";
			}
			EXPECT_EQ(listed(container)->quantity, 5U);
		}
		EXPECT_EQ(dropped, 4U);
		EXPECT_GT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(walker)->point), walkerStart), 0.5F) << "he walked";
#ifdef DEVELOPMENT_BUILD
		EXPECT_EQ(storageContainerListBuilds(), built) << "120 updates and reads with no storage container changed build it no more";
#endif
	}

	TEST_F(StorageContainerListTest, SeesAStorageContainersRulesChange) {
		const EntityID container = knownStorageContainer({4.0F, 0.0F}, 5);
		ASSERT_EQ(listed(container)->priority, static_cast<uint8_t>(StoragePriority::Medium));

		world->getComponent<StorageConfiguration>(container)->rules[0].priority = StoragePriority::High;
		storageChanged(*world);
		EXPECT_EQ(listed(container)->priority, static_cast<uint8_t>(StoragePriority::High));
	}

	// The list holds the storage containers some colony member remembers: it follows what they see, forget, and who they
	// are.
	TEST_F(StorageContainerListTest, FollowsWhichStorageContainersTheColonyMembersRemember) {
		const glm::vec2 at{-4.0F, 0.0F};
		const EntityID	container = makeStorageContainer(at, kStorageContainer, kStone, StoragePriority::Medium, 3);
		const EntityID	other = createColonist({8.0F, 0.0F});
		EXPECT_FALSE(listed(container).has_value()) << "no member has seen it";
#ifdef DEVELOPMENT_BUILD
		const uint64_t built = storageContainerListBuilds();
#endif
		addKnownEntity(other, {20.0F, 0.0F}, kBerryBushDefId, assets::CapabilityType::Harvestable);
		EXPECT_FALSE(listed(container).has_value());
#ifdef DEVELOPMENT_BUILD
		EXPECT_EQ(storageContainerListBuilds(), built) << "remembering a bush is no reason to list the storage containers again";
#endif

		addKnownEntity(other, at, storageContainerDefId, assets::CapabilityType::Storage);
		ASSERT_TRUE(listed(container).has_value()) << "the first member to see it makes it the colony's";
		EXPECT_EQ(listed(container)->quantity, 3U);

		world->getComponent<Memory>(other)->forgetWorldEntity(kLanding + at, storageContainerDefId);
		EXPECT_FALSE(listed(container).has_value()) << "forgotten by the only member who knew it";

		addKnownEntity(other, at, storageContainerDefId, assets::CapabilityType::Storage);
		ASSERT_TRUE(listed(container).has_value());
		leaveColony(*world, other);
		EXPECT_FALSE(listed(container).has_value()) << "the only member who remembers it left the colony";

		joinColony(*world, other);
		EXPECT_TRUE(listed(container).has_value()) << "and is back";
	}

	// Each item somebody owns is a row of its own, so the shared ones are counted without it, and a thing given or taken
	// back is seen by the next read.
	TEST_F(StorageContainerListTest, ListsAnOwnedItemApartFromTheSharedOnes) {
		assets::AssetDefinition coat;
		coat.defName = "Test_ListCoat";
		coat.category = assets::ItemCategory::RawMaterial;
		coat.capabilities.carryable = assets::CarryableCapability{1};
		coat.itemProperties = assets::ItemProperties{};
		coat.itemProperties->stackSize = 1;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));
		const EntityID container = knownStorageContainer({4.0F, 0.0F}, 0, "Test_ListCoat");
		ASSERT_EQ(addItem(*world, *world->getComponent<Inventory>(container), "Test_ListCoat", 3), 3U);
		storageChanged(*world);
		const auto rows = [&] {
			uint64_t stamp = 0;
			const auto known = world->getSystem<AIDecisionSystem>().storageContainers(stamp);
			return std::vector<queries::KnownStorageContainer>(known.begin(), known.end());
		};
		ASSERT_EQ(rows().size(), 1U);
		EXPECT_EQ(rows()[0].quantity, 3U);

		const EntityID hers = world->getComponent<Inventory>(container)->items[1].uniqueItem;
		setOwner(*world, hers, knower);
		ASSERT_EQ(rows().size(), 2U);
		for (const queries::KnownStorageContainer& row : rows()) {
			EXPECT_EQ(row.quantity, row.owner == knower ? 1U : 2U);
			EXPECT_EQ(row.uniqueItem, row.owner == knower ? hers : kInvalidEntity);
		}
		const auto fetchable = collectReachableStores(*world, assets::AssetRegistry::Get());
		ASSERT_EQ(fetchable.size(), 1U) << "hers is no source for work";
		EXPECT_EQ(fetchable[0].quantity, 2U);

		setOwner(*world, hers, kInvalidEntity);
		ASSERT_EQ(rows().size(), 1U);
		EXPECT_EQ(rows()[0].quantity, 3U);
	}

	TEST_F(StorageContainerListTest, SeesADepositAndAWithdrawal) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		auto&		   actions = world->getSystem<ActionSystem>();
		const glm::vec2 at{0.0F, 0.0F};
		const EntityID container = knownStorageContainer(at, 5);
		ASSERT_EQ(listed(container)->quantity, 5U);

		world->addComponent<Action>(knower, Action{});
		addItem(*world->getComponent<Inventory>(knower), kStone, 3);
		if (shippedChains.evaluator == nullptr) {
			wireShippedChains();
		}
		// The shipped deposit and withdraw, each run as its chain's `do` runs it.
		const auto shippedAction = [](const char* id) {
			return Action::fromEntry(ecs::testing::shippedActions().of(ecs::testing::shippedEntries().findAction(id)));
		};
		const auto atItsDo = [&](std::string_view chain) {
			ASSERT_EQ(ecs::testing::startChainAt(*world, ecs::testing::shippedEntries(), knower, chain, 1), ChainRun::Running);
		};
		atItsDo("carry_in");
		Action		deposit = shippedAction("deposit");
		PutReceiver put;
		put.itemDefName = kStone;
		put.quantity = 3;
		put.receiverEntityId = static_cast<uint64_t>(container);
		deposit.targetPosition = kLanding + at;
		deposit.rowTarget = put;
		*world->getComponent<Action>(knower) = deposit;
		actions.update(0.1F);
		actions.update(2.0F);
		ASSERT_EQ(world->getComponent<Inventory>(container)->getQuantity(kStone), 8U);
		EXPECT_EQ(listed(container)->quantity, 8U) << "the deposit";

		atItsDo("withdraw_for_goal");
		Action	   withdraw = shippedAction("withdraw");
		TakeSource take;
		take.itemDefName = kStone;
		take.quantity = 2;
		take.sourcePosition = kLanding + at;
		take.sourceDefName = kStone;
		take.destroySource = false;
		take.sourceStorageId = static_cast<uint64_t>(container);
		withdraw.targetPosition = kLanding + at;
		withdraw.rowTarget = take;
		*world->getComponent<Action>(knower) = withdraw;
		actions.update(0.1F);
		actions.update(2.0F);
		ASSERT_EQ(world->getComponent<Inventory>(container)->getQuantity(kStone), 6U);
		EXPECT_EQ(listed(container)->quantity, 6U) << "the withdrawal";
	}

	TEST_F(StorageContainerListTest, SeesAStorageContainerPackagedPlacedElsewhereAndDestroyed) {
		const glm::vec2 from{4.0F, 0.0F};
		const glm::vec2 to{-4.0F, 0.0F};
		const EntityID container = knownStorageContainer(from, 5);
		addKnownEntity(knower, to, storageContainerDefId, assets::CapabilityType::Storage);
		ASSERT_FALSE(listed(container)->packaged);

		world->addComponent<Packaged>(container, Packaged{});
		EXPECT_TRUE(listed(container)->packaged);

		// As an install does: moved to its target, then no longer packaged.
		ecs::setPosition(*world, container, kLanding + to);
		world->removeComponent<Packaged>(container);
		const auto placed = listed(container);
		ASSERT_TRUE(placed.has_value());
		EXPECT_FALSE(placed->packaged);
		EXPECT_TRUE(isNear(placed->position, to));

		world->destroyEntity(container);
		EXPECT_FALSE(listed(container).has_value());
	}

	// One colonist puts goods away in a storage container partway through an update; a colonist deciding after him in it
	// reads them.
	TEST_F(StorageContainerListTest, AColonistLaterInTheUpdateSeesGoodsAnotherPutAway) {
		const EntityID container = knownStorageContainer({0.5F, 0.0F}, 5, kLog);
		ASSERT_EQ(listed(container)->quantity, 5U);

		Inventory& inventory = *world->getComponent<Inventory>(knower);
		ASSERT_EQ(liftArmful(inventory, assets::AssetRegistry::Get(), kLog, 4), 4U);
		Task& task = *getTask(knower);
		ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "carry_in"));
		task.chain.entryKind = ChainEntryKind::Work;
		task.chain.goal.item = assets::AssetRegistry::Get().getDefNameId(kLog);
		task.state = TaskState::Moving;
		makeHuman(knower);
		// The station's Location may move every Location in the pool, so his is read after it is made: as one argument
		// beside the other, which C++ evaluates in no set order, it could be read first and left dangling.
		const ChainTarget station = stationAt({8.0F, 0.0F});
		callHandleChainInterruptionForWork(knower, task, inventory, *world->getComponent<Location>(knower), "craft", station);
		ASSERT_EQ(world->getComponent<Inventory>(container)->getQuantity(kLog), 9U) << "the armful went into the storage container within reach";

		EXPECT_EQ(listed(container)->quantity, 9U);
	}

	// A running chain whose goal's root becomes NowhereToStand is dropped, though it holds against every lower option while
	// its goal is workable (rotatable-placed-items 12): the status survives the port of work to chains.
	TEST_F(AIDecisionSystemTest, ARunningChainForANowhereToStandGoalIsDropped) {
		GoalTask craft;
		craft.destinationPosition = world::test::origin();
		craft.type = GoalType::Craft;
		craft.owner = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = world->createEntity();
		craft.destinationPosition = kLanding;
		craft.status = GoalStatus::Available;
		const uint64_t craftId = GoalTaskRegistry::Get().createGoal(std::move(craft));
		const auto chainingColonist = [&] {
			const EntityID colonist = createColonist({0.0F, 0.0F});
			satisfyAllNeeds(*getNeeds(colonist));
			Task& task = *getTask(colonist);
			EXPECT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "craft_at_station"));
			task.chain.entryKind = ChainEntryKind::Work;
			task.state = TaskState::Moving;
			task.priorityTier = rungNamed("committed_work");
			task.chain.goal.goalId = craftId;
			task.chain.goal.rootGoalId = craftId;
			requestDecision(task);
			return colonist;
		};

		const EntityID working = chainingColonist();
		world->update(0.016F);
		EXPECT_TRUE(getTask(working)->chain.active()) << "a workable chain holds";

		GoalTaskRegistry::Get().updateGoal(craftId, [](GoalTask& goal) { goal.status = GoalStatus::NowhereToStand; });
		const EntityID blocked = chainingColonist();
		world->update(0.016F);
		EXPECT_FALSE(getTask(blocked)->chain.active()) << "its item has nowhere to stand";
	}

	// A table's install target holding the whole strip, no edge of it near, blocks the bench; installed, its body reaches
	// the mesh a tick or more later, and the bench stays blocked through it with no second toast.
	TEST_F(AIDecisionUseAreaTest, AWholeStripUnderATableTargetStaysBlockedThroughItsInstall) {
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();
		const EntityID station = addStation();
		run(5);
		ASSERT_EQ(useOf(station), UseState::Usable);

		const glm::vec2 target = kStationAt + glm::vec2{0.0F, 0.7F};
		const EntityID	table = addPending(kTable, target);
		run(5);
		EXPECT_EQ(useOf(station), UseState::Blocked);
		EXPECT_EQ(blockedToasts, 1);

		world->removeComponent<Packaged>(table);
		ecs::setPosition(*world, table, kLanding + target);
		world->addComponent<Rotation>(table, Rotation{0.0F});
		for (int i = 0; i < 60; ++i) {
			world->update(kTick);
			ASSERT_EQ(useOf(station), UseState::Blocked) << "usable for a moment at tick " << i << " as the table went in";
		}
		EXPECT_EQ(blockedToasts, 1);
	}

	// Blocked while he crafts: the craft under way (its action running) is put down, its work kept on the job, and no
	// further one starts; his claims on the station go with the task.
	TEST_F(AIDecisionUseAreaTest, ACraftUnderWayIsPutDownWithItsWorkAndNoOtherStarts) {
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();
		const EntityID station = addStation();
		const EntityID colonist = createColonist(kStationAt + glm::vec2{-4.0F, 3.0F});
		world->addComponent<Action>(colonist, Action{});
		satisfyAllNeeds(*getNeeds(colonist));
		const auto crafting = [&] { return running(colonist, "craft_at_station") && world->getComponent<Action>(colonist)->isActive(); };
		for (int i = 0; i < 1500 && !crafting(); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(crafting()) << "never crafted";
		const auto completed = [&] { return world->getComponent<WorkQueue>(station)->jobs.front().completed; };
		const uint32_t before = completed();

		addPending(kTable, kStationAt + glm::vec2{0.0F, 0.7F});
		run(400);
		EXPECT_EQ(useOf(station), UseState::Blocked);
		EXPECT_EQ(completed(), before) << "a craft finished at a blocked station";
		EXPECT_GT(world->getComponent<WorkQueue>(station)->jobs.front().workDone, 0.0F) << "the work put in was lost";
		EXPECT_FALSE(running(colonist, "craft_at_station"));
		for (const Claim& claim : getTask(colonist)->claims) {
			EXPECT_NE(claim.target(), ClaimTarget::entity(station)) << "a claim on the station outlived the task";
		}
	}

	// The first judgement after a reload knows nothing it could have changed from, so a station still blocked is not told
	// again.
	TEST_F(AIDecisionUseAreaTest, AReloadDoesNotToastWhatWasAlreadyBlocked) {
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();
		const EntityID station = addStation();
		addBlocker();
		run(60);
		ASSERT_EQ(useOf(station), UseState::Blocked);
		ASSERT_EQ(blockedToasts, 1);

		assets::AssetRegistry::Get().clearDefinitions();
		registerUseAreaDefs();
		run(10);
		EXPECT_EQ(useOf(station), UseState::Blocked);
		EXPECT_EQ(blockedToasts, 1);
	}

	// Use areas on both sides of a river: a colonist on the north bank is sent to the area on his side, though the one
	// across the water is nearer in a straight line (rotatable-placed-items 12).
	TEST_F(AIDecisionRiverTest, TheStandPointIsOnHisSideOfTheWater) {
		world->registerSystem<PlacedItemSystem>();
		assets::AssetDefinition mat;
		mat.defName = "Test_UseAreaMat";
		mat.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts;
		parts.useAreas.push_back({.name = "south", .polygons = {{.outer = {{-0.5F, 3.2F}, {0.5F, 3.2F}, {0.5F, 4.2F}, {-0.5F, 4.2F}}}}});
		parts.useAreas.push_back({.name = "north", .polygons = {{.outer = {{7.5F, -4.5F}, {8.5F, -4.5F}, {8.5F, -3.5F}, {7.5F, -3.5F}}}}});
		mat.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		assets::AssetRegistry::Get().registerTestDefinition(std::move(mat));
		const glm::vec2 itemAt{0.0F, kRiverY};
		const glm::vec2 from{0.0F, kRiverY - 4.0F};
		meshBand(*world, {from, itemAt + glm::vec2{0.0F, 4.0F}, itemAt + glm::vec2{8.0F, -4.0F}});
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->connected(kLanding + from, kLanding + (itemAt + glm::vec2{0.0F, 3.7F}))) << "the south area must be across the water";
		const EntityID item = world->createEntity();
		ecs::setPosition(*world, item, kLanding + itemAt);
		world->addComponent<Rotation>(item, Rotation{0.0F});
		world->addComponent<Appearance>(item, Appearance{"Test_UseAreaMat"});
		for (int i = 0; i < 5; ++i) {
			world->update(kTick);
		}
		const PlacedItemIndex::Entry* entry = world->getSystem<PlacedItemSystem>().items().find(item);
		ASSERT_NE(entry, nullptr);
		ASSERT_EQ(entry->standing.pieces.size(), 2U) << "room in both areas";
		const std::optional<glm::vec2> stand = test::metersFromLanding(standPointIn(*nav, entry->frame, entry->standing, kLanding + from, nav->componentAt(kLanding + from)));
		ASSERT_TRUE(stand.has_value());
		EXPECT_GT(stand->x, 7.0F) << "sent across the water to the nearer area";
	}

	// A storage container with nowhere to stand is no source for a pull into a storage container that ranks above it.
	TEST_F(AIDecisionUseAreaTest, ABlockedStorageContainerIsNoPullSource) {
		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t woodId = registerPullItem(registry, "Wood");
		registerStorageDef(registry, "StorageContainer");
		assets::AssetDefinition crate;
		crate.defName = "Test_UseAreaCrate";
		crate.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts{.bodyTopMeters = 0.6F};
		parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.6F, 0.3F}, {0.6F, 0.3F}, {0.6F, 1.1F}, {-0.6F, 1.1F}}}}});
		crate.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		crate.partsColliders.push_back(
			{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.6F, -0.3F}, {0.6F, -0.3F}, {0.6F, 0.3F}, {-0.6F, 0.3F}}}
		);
		crate.capabilities.storage = assets::StorageCapability{};
		registry.registerTestDefinition(std::move(crate));
		meshBand(*world, {{10.0F, 20.0F}, {30.0F, 20.0F}});
		nav->finishPendingBuilds();

		const glm::vec2 lowAt = kStationAt;
		const glm::vec2 highAt = kStationAt + glm::vec2{4.0F, 0.0F};
		const EntityID	lowStorageContainer = makeStorageContainer(lowAt, "Test_UseAreaCrate", "Wood", ecs::StoragePriority::Low, 10);
		world->addComponent<Rotation>(lowStorageContainer, Rotation{0.0F});
		const EntityID highStorageContainer = makeStorageContainer(highAt, "StorageContainer", "Wood", ecs::StoragePriority::High);
		makeUmbrellaGoal(highStorageContainer, highAt, woodId);
		const auto pullerAt = [&](glm::vec2 at) {
			const EntityID colonist = createHuman(at);
			satisfyAllNeeds(*getNeeds(colonist));
			addKnownEntity(colonist, lowAt, registry.getDefNameId("Test_UseAreaCrate"), assets::CapabilityType::Storage);
			addKnownEntity(colonist, highAt, registry.getDefNameId("StorageContainer"), assets::CapabilityType::Storage);
			world->update(kTick);
			return colonist;
		};
		const auto pullsFromLow = [&](EntityID colonist) {
			return running(colonist, "haul_from_container") && getTask(colonist)->chain.source.entity() == lowStorageContainer;
		};
		const EntityID first = pullerAt(kStationAt + glm::vec2{2.0F, 3.0F});
		ASSERT_TRUE(pullsFromLow(first)) << "sanity: pulled from while it has room";
		// He goes, and his claim with him, so only the storage container's own state can keep the next from it.
		world->destroyEntity(first);

		addPending(kTable, lowAt + glm::vec2{0.0F, 0.7F});
		run(5);
		ASSERT_EQ(useOf(lowStorageContainer), UseState::Blocked);
		EXPECT_FALSE(pullsFromLow(pullerAt(kStationAt + glm::vec2{2.0F, 4.0F})));
	}

	// A need whose way there detours 60 m from it: water 20 m south behind a long wall the colonist
	// knows, its only end 60 m east. The task survives the detour (one decision) and he drinks.
	TEST_F(AIDecisionWallTest, NeedSurvivesADetourFarFromItsTarget) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		assets::AssetDefinition water;
		water.defName = "Water";
		water.label	  = "Water";
		assets::AssetRegistry::Get().registerTestDefinition(water);
		const auto commit = construction.commitSegment(
			construction::test::landingFrame(), {-200000, 10000}, {60000, 10000}, "Wood", "Standard", construction::kInvalidFoundation, construction.version()
		);
		ASSERT_TRUE(commit.ok());
		const glm::vec2 waterAt{0.0F, 20.0F};
		const auto		colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 20.0F);
		for (const auto id : commit.createdSegments) {
			construction.setSegmentState(id, construction::FoundationState::Built);
			world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(id));
		}
		addKnownEntity(colonist, waterAt, assets::AssetRegistry::Get().getDefNameId("Water"), assets::CapabilityType::Drinkable);
		meshBand(*world, {{0.0F, 0.0F}, {66.0F, 0.0F}, {66.0F, 20.0F}, waterAt}); // the way round, walked before
		nav->finishPendingBuilds();

		std::set<uint64_t> drinkTasks;
		float			   farthest = 0.0F;
		for (int i = 0; i < 3000 && getNeeds(colonist)->get("thirst").value < 50.0F; ++i) {
			world->update(kTick);
			const Task& task = *getTask(colonist);
			if (running(colonist, "common/drink_at_water")) {
				drinkTasks.insert(task.instanceId);
			}
			farthest = std::max(farthest, glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), waterAt));
		}
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F) << "never drank";
		EXPECT_EQ(drinkTasks.size(), 1U) << "the need was decided again on the detour";
		EXPECT_GT(farthest, 50.0F) << "it never went round";
	}

	// A river ends 600 m east at y = 262, and the only food is a bush across it, whose way round goes round its end. While the way round is not meshed the bush is not connected to him: it is passed over
	// with no route asked and nothing remembered, and it's taken as soon as the ground lands.
	class AIDecisionArrivingGroundTest : public AIDecisionFirstMeshTest {
	  protected:
		[[nodiscard]] world::globe::GroundKeeper* land() const override { return watered->keeper(); }

		// The ground the movers hold, made and placed. Nav's tick registers the movers' holds first, as GameScene's tick does
		// before the keeper's next update.
		void stream() {
			nav->finishPendingBuilds();
			land()->finish();
			placeEveryChunk(*land());
		}

		// Movers walking from him round the river's end to the bush, as another colonist might: the ground
		// of the way round arrives.
		void walkTheWayRound() { meshBand(*world, {kAt, {kRiverEndX + 20.0F, kAt.y}, {kRiverEndX + 20.0F, kBush.y}, kBush}); }

		EntityID hungryColonistAcrossFromTheBush() {
			const uint32_t bush		= registerBerryBush(assets::AssetRegistry::Get());
			const auto	   colonist = createHuman(kAt);
			satisfyAllNeeds(*getNeeds(colonist));
			setNeedValue(colonist, "hunger", 40.0F);
			addKnownEntity(colonist, kBush, bush, assets::CapabilityType::Harvestable);
			return colonist;
		}

		std::optional<glm::vec2> hungerTarget(EntityID colonist) {
			getTask(colonist)->clear();
			world->update(kTick);
			const auto* hunger = findOption(*getTrace(colonist), isHungerNeedOption);
			return hunger != nullptr && hunger->status == OptionStatus::Selected && hunger->targetPosition.has_value() ? std::optional(world::offset(kLanding, *hunger->targetPosition)) : std::nullopt;
		}

		// Little of it made to begin with, and none where he stands.
		std::unique_ptr<WateredLand> watered = std::make_unique<WateredLand>(
			std::initializer_list<StraightWater>{{.west = -kPastTheLand, .east = kRiverEndX, .y = 262.0, .halfWidth = kRiverHalfWidth}}, 1.0
		);
		static constexpr glm::vec2 kAt{500.0F, 250.0F};
		static constexpr glm::vec2 kBush{500.0F, 272.0F};
		static constexpr float	   kRiverEndX = 600.0F;
	};

	TEST_F(AIDecisionArrivingGroundTest, BushBehindArrivingGroundIsTakenOnceItLands) {
		const auto colonist = hungryColonistAcrossFromTheBush();
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->hasMesh()) << "his limit waits on ground not made yet";
		stream(); // his hold makes the rest
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->inSimArea(kLanding + kBush)) << "he sees the bush across";
		ASSERT_FALSE(nav->connected(kLanding + kAt, kLanding + kBush));

		const std::uint64_t refused = nav->routeStats().answeredAtOnce;
		EXPECT_EQ(hungerTarget(colonist), std::nullopt) << "the way round is not meshed";
		walkTheWayRound();
		stream();
		std::optional<glm::vec2> target;
		for (int i = 0; i < 2 * kTicksAfterMesh && !target.has_value(); ++i) {
			target = hungerTarget(colonist);
			if (!nav->connected(kLanding + kAt, kLanding + kBush)) {
				EXPECT_EQ(target, std::nullopt) << "chosen while not connected";
			}
		}
		EXPECT_TRUE(isNear(target, kBush)) << "not taken once the ground landed";
		EXPECT_EQ(nav->routeStats().answeredAtOnce, refused) << "a route was asked across unmeshed ground";
	}

	// A route that fails while the way round is still arriving is a verdict; the ground landing moves the
	// connectivity epoch, so once the verdict is kVerdictMinTicks old it is forgotten and the bush is taken.
	TEST_F(AIDecisionArrivingGroundTest, RouteThatFailedWhileGroundArrivedIsNotHeld) {
		const auto colonist = hungryColonistAcrossFromTheBush();
		nav->finishPendingBuilds();
		stream();
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->connected(kLanding + kAt, kLanding + kBush));
		ASSERT_TRUE(world->getSystem<AIDecisionSystem>().issuePlayerMoveOrder(colonist, kLanding + kBush).has_value());
		ASSERT_EQ(getTask(colonist)->navState, NavState::CantFindWayTo) << "the way round is not meshed";

		walkTheWayRound();
		stream();
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->connected(kLanding + kAt, kLanding + kBush));
		std::optional<glm::vec2> target;
		for (int i = 0; i < static_cast<int>(SourceReachMemo::kVerdictMinTicks) + kTicksAfterMesh; ++i) {
			world->update(kTick);
			const auto* hunger = findOption(*getTrace(colonist), isHungerNeedOption);
			if (!target.has_value() && hunger != nullptr && hunger->status == OptionStatus::Selected) {
				target = world::offset(kLanding, *hunger->targetPosition);
			}
		}
		EXPECT_FALSE(world->getComponent<SourceReachMemo>(colonist)->hasVerdict(placeKey(kLanding + kBush, 0)))
			<< "the verdict outlived the ground landing";
		EXPECT_TRUE(isNear(target, kBush));
	}

	TEST_F(AIDecisionArrivingGroundTest, BushBehindGroundAlreadyMeshedIsTakenAtOnce) {
		const auto colonist = hungryColonistAcrossFromTheBush();
		walkTheWayRound();
		stream();
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->connected(kLanding + kAt, kLanding + kBush));
		EXPECT_TRUE(isNear(hungerTarget(colonist), kBush));
	}

	// One water the colonist knows is in a chunk nothing loads (3 km off), the other on meshed ground 35 m
	// off. Ground nobody has meshed connects nothing, so the far water is never chosen; he goes to the near
	// water and drinks.
	TEST_F(AIDecisionFirstMeshTest, WaterInGroundNothingLoadsIsNeverChosen) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		assets::AssetDefinition water;
		water.defName = "Water";
		water.label	  = "Water";
		assets::AssetRegistry::Get().registerTestDefinition(water);
		const uint32_t	waterId = assets::AssetRegistry::Get().getDefNameId("Water");
		const glm::vec2 start{40.0F, 0.0F};
		const glm::vec2 far{3000.0F, 0.0F};
		const glm::vec2 near{5.0F, 0.0F};
		const auto		colonist = createHuman(start);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 20.0F);
		addKnownEntity(colonist, far, waterId, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, near, waterId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->inSimArea(kLanding + far));
		EXPECT_FALSE(nav->connected(kLanding + start, kLanding + far));

		bool tookFar = false;
		for (int i = 0; i < 600 && getNeeds(colonist)->get("thirst").value < 50.0F; ++i) {
			world->update(kTick);
			tookFar = tookFar || getTask(colonist)->targetPosition == kLanding + far;
			EXPECT_NE(getTask(colonist)->navState, NavState::AwaitingMesh) << "held for ground at tick " << i;
		}
		EXPECT_FALSE(tookFar);
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F) << "never drank";
	}

	// Water across ground no mover has meshed yet is not connected to him: no route is asked for it and
	// he never stands waiting on it. His own disc meshes its ground as he goes about, and then he routes,
	// walks and drinks.
	TEST_F(AIDecisionArrivingGroundTest, WaterBeyondMeshedGroundIsNotAskedForUntilItsGroundLands) {
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		assets::AssetDefinition water;
		water.defName = "Water";
		water.label	  = "Water";
		assets::AssetRegistry::Get().registerTestDefinition(water);
		const glm::vec2 waterAt{560.0F, 250.0F};
		const auto		colonist = createHuman(kAt);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 20.0F);
		addKnownEntity(colonist, waterAt, assets::AssetRegistry::Get().getDefNameId("Water"), assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		stream();
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh()) << "his own ground is in";
		ASSERT_FALSE(nav->inSimArea(kLanding + waterAt)) << "its ground is still to come";

		const std::uint64_t refused = nav->routeStats().answeredAtOnce;
		for (int i = 0; i < 6000 && getNeeds(colonist)->get("thirst").value < 50.0F; ++i) {
			stream();
			world->update(kTick);
			if (!nav->connected(kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point)), kLanding + waterAt)) {
				EXPECT_NE(getTask(colonist)->workTarget(), kLanding + waterAt) << "chosen while not connected, tick " << i;
			}
		}
		EXPECT_EQ(nav->routeStats().answeredAtOnce, refused) << "a route was asked across unmeshed ground";
		EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F) << "never drank: navState "
																		   << static_cast<int>(getTask(colonist)->navState);
	}

	// Two water points a metre apart: one route request names both, its answer picks one, and he keeps it
	// while he walks there and drinks, whether or not ground lands elsewhere every few ticks (another mover
	// travelling far off, moving the connectivity epoch). Returns the times his thirst target changed.
	class AIDecisionTwoWatersTest : public AIDecisionArrivingGroundTest {
	  protected:
		int targetChangesWalkingToWater(bool groundLandsElsewhere) {
			world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			assets::AssetDefinition water;
			water.defName = "Water";
			water.label	  = "Water";
			assets::AssetRegistry::Get().registerTestDefinition(water);
			const uint32_t waterId	= assets::AssetRegistry::Get().getDefNameId("Water");
			const auto	   colonist = createHuman(kAt);
			satisfyAllNeeds(*getNeeds(colonist));
			addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
			setNeedValue(colonist, "thirst", 20.0F);
			addKnownEntity(colonist, kAt + glm::vec2{-30.0F, 0.0F}, waterId, assets::CapabilityType::Drinkable);
			addKnownEntity(colonist, kAt + glm::vec2{-30.0F, 1.0F}, waterId, assets::CapabilityType::Drinkable);
			// Ground he has walked round about, so his own walk to the water brings no new ground: any that
			// lands is elsewhere.
			addLookout(kAt, 3.0F * kDefaultSightRadius);
			stream();
			nav->finishPendingBuilds();
			const EntityID traveller = groundLandsElsewhere ? addLookout({256.0F + 512.0F * 3.0F, 256.0F}) : kInvalidEntity;

			int						 changes  = 0;
			std::uint64_t			 landings = 0;
			std::optional<glm::vec2> last;
			for (int i = 0; i < 600 && getNeeds(colonist)->get("thirst").value < 50.0F; ++i) {
				if (groundLandsElsewhere && i % 5 == 0) {
					// He moves on to a far chunk no mover has been in, and its ground lands.
					ecs::setPosition(*world, traveller, kLanding + glm::vec2{256.0F + 512.0F * static_cast<float>(3 + i / 5), 256.0F});
					stream();
				}
				const std::uint64_t before = nav->generation();
				world->update(kTick);
				landings += nav->generation() > before ? 1 : 0;
				const Task& task = *getTask(colonist);
				// The water the drink heads for: its step's target, which a `do` leaves in place where he stands.
				if (running(colonist, "common/drink_at_water") &&
					(!last.has_value() || glm::distance(*last, world::offset(kLanding, task.chain.stepTarget.position)) > 0.01F)) {
					++changes;
					last = world::offset(kLanding, task.chain.stepTarget.position);
				}
			}
			EXPECT_EQ(landings > 1, groundLandsElsewhere) << "ground landed elsewhere, or did not";
			EXPECT_GT(getNeeds(colonist)->get("thirst").value, 50.0F) << "never drank";
			return changes;
		}
	};

	TEST_F(AIDecisionTwoWatersTest, TargetHoldsWhileGroundLandsElsewhere) {
		EXPECT_EQ(targetChangesWalkingToWater(true), 1) << "it flipped between the two water points";
	}

	TEST_F(AIDecisionTwoWatersTest, TargetHoldsWithNothingLandingElsewhere) {
		EXPECT_EQ(targetChangesWalkingToWater(false), 1) << "it flipped between the two water points";
	}

	// Hauls with the real AI, MovementSystem and ActionSystem: stone from piles to stations. A haul is
	// chosen only when its deposit leg can route, so a deposit 200 m from the pickup is delivered.
	class AIDecisionHaulLegTest : public AIDecisionFirstMeshTest {
	  protected:
		void SetUp() override {
			AIDecisionFirstMeshTest::SetUp();
			world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			assets::AssetDefinition stone;
			stone.defName					= "Stone";
			stone.label						= "Stone";
			stone.handsRequired				= 1;
			stone.category					= assets::ItemCategory::RawMaterial;
			stone.capabilities.carryable	= assets::CarryableCapability{5};
			stone.itemProperties			= assets::ItemProperties{};
			stone.itemProperties->stackSize = 40;
			stone.itemProperties->massKg	= 0.5F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(stone));
			stoneId = assets::AssetRegistry::Get().getDefNameId("Stone");

			colonist = createHuman({0.0F, 0.0F});
			satisfyAllNeeds(*getNeeds(colonist));
		}

		// A pile of `count` stone the colonist knows.
		void pile(glm::vec2 at, uint32_t count) {
			const EntityID e = world->createEntity();
			ecs::setPosition(*world, e, kLanding + at);
			makeLoosePile(*world, e, stoneId, kLanding + at, count);
			addKnownEntity(colonist, at, stoneId, assets::CapabilityType::Carryable);
		}

		// A station whose job needs `count` stone, with its craft root and haul child.
		EntityID station(glm::vec2 at, uint32_t count) {
			const EntityID	  e = world->createEntity();
			const std::string recipeName = "Recipe_Stone" + std::to_string(++stations);
			ecs::setPosition(*world, e, kLanding + at);
			assets::RecipeDef recipe;
			recipe.defName = recipeName;
			recipe.label   = recipeName;
			recipe.inputs.push_back({"Stone", count});
			recipe.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			world->addComponent<WorkQueue>(e).addJob(recipeName, 1);
			world->addComponent<Inventory>(e, Inventory::createForStorage());
			GoalTask craft;
			craft.type				  = GoalType::Craft;
			craft.owner				  = GoalOwner::CraftingGoalSystem;
			craft.destinationEntity	  = e;
			craft.destinationPosition = kLanding + at;
			craft.status			  = GoalStatus::Blocked;
			GoalTask haul;
			haul.type				 = GoalType::Haul;
			haul.owner				 = GoalOwner::CraftingGoalSystem;
			haul.destinationEntity	 = e;
			haul.destinationPosition = kLanding + at;
			haul.acceptedDefNameIds	 = {stoneId};
			haul.parentGoalId		 = GoalTaskRegistry::Get().createGoal(std::move(craft));
			GoalTaskRegistry::Get().createGoal(std::move(haul));
			return e;
		}

		[[nodiscard]] uint32_t at(EntityID e) { return world->getComponent<Inventory>(e)->getQuantity("Stone"); }
		/// He runs work bringing goods to `to`: a work chain toward it that is not the craft made there.
		[[nodiscard]] bool delivering(EntityID to) {
			const Task& task = *getTask(colonist);
			return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.destination.entity() == to &&
				   !running(colonist, "craft_at_station");
		}

		// Runs until `done`, for at most `ticks` updates.
		template <typename Done> void runUntil(Done&& done, int ticks = 4000) {
			nav->finishPendingBuilds();
			for (int i = 0; i < ticks && !done(); ++i) {
				world->update(kTick);
			}
		}

		uint32_t stoneId  = 0;
		int		 stations = 0;
		EntityID colonist = kInvalidEntity;
	};

	// Pile 100 m west, station 100 m east, the deposit 200 m from the pickup, over ground walked. The
	// stone arrives and the delivery is done.
	TEST_F(AIDecisionHaulLegTest, DepositTwoHundredMetresFromThePickupIsDelivered) {
		pile({-100.0F, 0.0F}, 3);
		const EntityID to = station({100.0F, 0.0F}, 3);
		meshBand(*world, {{-100.0F, 0.0F}, {100.0F, 0.0F}});
		runUntil([&] { return at(to) == 3; });
		EXPECT_EQ(at(to), 3U) << "the delivery was let go";
		world->update(kTick);
		EXPECT_FALSE(delivering(to));
	}

	// Stone from two piles to one station, over ground walked: it all arrives.
	TEST_F(AIDecisionHaulLegTest, HaulFromTwoPilesIsDelivered) {
		pile({-60.0F, 0.0F}, 2);
		pile({-80.0F, 10.0F}, 1);
		const EntityID to = station({60.0F, 0.0F}, 3);
		meshBand(*world, {{-80.0F, 10.0F}, {-60.0F, 0.0F}, {60.0F, 0.0F}});
		runUntil([&] { return at(to) == 3; });
		EXPECT_EQ(at(to), 3U);
	}

	// requestDecision has a colonist mid-interval, walking to water, decide at the AI's next update; without
	// it the next update decides nothing.
	TEST_F(AIDecisionFirstMeshTest, RequestDecisionDecidesAtTheNextUpdate) {
		constexpr float kShortTick = 0.01F;
		const auto		colonist   = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, {40.0F, 0.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		world->update(kShortTick);
		ASSERT_TRUE(getTask(colonist)->chain.active());
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving);

		const auto decided = getTrace(colonist)->evaluatedAt;
		world->update(kShortTick);
		ASSERT_EQ(getTrace(colonist)->evaluatedAt, decided) << "decided mid-interval unasked";
		requestDecision(*getTask(colonist));
		world->update(kShortTick);
		EXPECT_NE(getTrace(colonist)->evaluatedAt, decided) << "no decision at the next update";
	}

	// The same walk to water, counted: the decision that set him off changed what he does, the bump's kept him walking.
	TEST_F(AIDecisionFirstMeshTest, DecisionsAreCountedByCauseAndByWhetherTheyChangedAnything) {
		constexpr float kShortTick = 0.01F;
		const auto		colonist   = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, {40.0F, 0.0F}, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		auto& decisions = world->getSystem<AIDecisionSystem>();
		world->update(kShortTick);
		EXPECT_EQ(decisions.decisionCounts().total(MoverKind::Colonist).made, 1U);
		EXPECT_EQ(decisions.decisionCounts().total(MoverKind::Colonist).changed, 1U);
		for (int tick = 0; tick < 2 * kRouteAnswerTicks && !followingRoute(colonist); ++tick) {
			world->update(kShortTick);
		}
		ASSERT_TRUE(followingRoute(colonist));

		decisions.resetDecisionCounts();
		requestDecision(*getTask(colonist), DecisionCause::Bump);
		world->update(kShortTick);
		EXPECT_EQ(decisions.decisionCounts().total(MoverKind::Colonist).made, 1U);
		EXPECT_EQ(decisions.decisionCounts().of(MoverKind::Colonist, DecisionCause::Bump).made, 1U);
		EXPECT_EQ(decisions.decisionCounts().of(MoverKind::Colonist, DecisionCause::Bump).changed, 0U);
	}

	// A replacement route that bends round an obstacle (east along y = 0, then south past its corner) lands
	// late, with him off its first leg where an older route took him. He joins it at his projection onto
	// its nearest leg and walks along that leg: straight for the end of the leg would cut through the
	// obstacle.
	TEST(AIDecisionJoinRouteTest, ALateRouteRoundACornerIsJoinedOnItsNearestLeg) {
		constexpr glm::vec2 kLo{4.0F, 0.5F};
		constexpr glm::vec2 kHi{9.5F, 9.0F};
		constexpr glm::vec2 kAt{2.0F, 5.0F};
		const auto			points = [](std::initializer_list<glm::vec2> route) {
			  std::vector<world::WorldPoint> out;
			  for (const glm::vec2 waypoint : route) {
				  out.push_back(kLanding + waypoint);
			  }
			  return out;
		};
		const auto meters = [](const std::vector<world::WorldPoint>& route) {
			std::vector<glm::vec2> out;
			for (const world::WorldPoint waypoint : route) {
				out.push_back(world::offset(kLanding, waypoint));
			}
			return out;
		};
		const std::vector<glm::vec2> joined = meters(joinRoute(points({{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}}), kLanding + kAt));
		ASSERT_GE(joined.size(), 2U);
		EXPECT_TRUE(isNear(joined.front(), kAt));
		EXPECT_TRUE(isNear(joined[1], glm::vec2(2.0F, 0.0F))) << "he steps onto the leg where he stands beside it";
		EXPECT_TRUE(isNear(joined.back(), glm::vec2(10.0F, 10.0F)));
		for (std::size_t i = 0; i + 1 < joined.size(); ++i) {
			for (int s = 0; s <= 100; ++s) {
				const glm::vec2 p = glm::mix(joined[i], joined[i + 1], static_cast<float>(s) / 100.0F);
				ASSERT_FALSE(p.x > kLo.x && p.x < kHi.x && p.y > kLo.y && p.y < kHi.y) << "through the obstacle at " << p.x << ", " << p.y;
			}
		}

		// On the leg already, he walks on along it.
		const std::vector<glm::vec2> onLeg =
			meters(joinRoute(points({{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}}), fromLanding(3.0F, 0.0F)));
		EXPECT_TRUE(isNear(onLeg, {{3.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}}));
	}

	// Clearing a task forgets its route failure and the sources it was choosing among.
	TEST(TaskClear, ForgetsTheFailedRoute) {
		Task task;
		task.navState = NavState::CantFindWayTo;
		task.sourceChoices.push({.sourceKey = numberedKey(42)});
		task.sourceChoices.push({.sourceKey = numberedKey(43)});
		task.clear();
		EXPECT_EQ(task.navState, NavState::Traveling);
		EXPECT_TRUE(task.sourceChoices.empty());
	}

	// A route that found no known way is a verdict on its target wherever the colonist goes, so one
	// wandering about never picks the failed target again: here, 40 decisions from points up to 50 m round
	// the spot. His belief moving drops the verdict, so he may pick it once more (after the next failure
	// the verdict holds again).
	TEST_F(AIDecisionFirstMeshTest, WanderingColonistDoesNotRepickAFailedRoute) {
		constexpr glm::vec2 kSpot{0.0F, 0.0F};
		constexpr glm::vec2 kNear{5.0F, 0.0F};
		constexpr glm::vec2 kFar{-20.0F, 0.0F};
		const auto			colonist = createHuman(kSpot);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, kNear, kWaterDefId, assets::CapabilityType::Drinkable);
		addKnownEntity(colonist, kFar, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();

		const auto thirstTarget = [&]() -> std::optional<glm::vec2> {
			const auto* thirst = findOption(*getTrace(colonist), [](const EvaluatedOption& o) {
				return o.needSlot == ecs::testing::shippedNeedSlot("thirst");
			});
			return thirst != nullptr && thirst->status == OptionStatus::Selected && thirst->targetPosition.has_value() ? std::optional(world::offset(kLanding, *thirst->targetPosition)) : std::nullopt;
		};
		const auto decideAt = [&](glm::vec2 at) {
			ecs::setPosition(*world, colonist, kLanding + at);
			const auto last = getTrace(colonist)->evaluatedAt;
			for (int i = 0; i < kTicksAfterMesh && getTrace(colonist)->evaluatedAt == last; ++i) {
				ecs::setPosition(*world, colonist, kLanding + at);
				world->update(kTick);
			}
			return thirstTarget();
		};
		// The route to the near water finds no known way, as failRoute leaves it: stopped, a verdict held.
		const auto failRoute = [&] {
			Task* task = getTask(colonist);
			ASSERT_TRUE(isNear(task->workTarget(), kNear));
			nav->cancelRoute(task->routeTicket);
			task->routeTicket = 0;
			task->navState	  = NavState::CantFindWayTo;
			task->sourceChoices.clear();
			const SourceReachMemo::Key now{.connectivityEpoch = nav->connectivityEpoch(),
										   .beliefVersion	  = world->getComponent<Memory>(colonist)->beliefVersion};
			world->getComponent<SourceReachMemo>(colonist)->recordVerdict(placeKey(kLanding + kNear, kWaterDefId), now, aiTick());
			getMovementTarget(colonist)->active = false;
		};

		getTask(colonist)->clear();
		ASSERT_TRUE(isNear(decideAt(kSpot), kNear));
		failRoute();
		EXPECT_TRUE(isNear(decideAt(kSpot), kFar)) << "the failure is recorded";

		int repicks = 0;
		for (int k = 0; k < 40; ++k) {
			const float		angle = 2.399963F * static_cast<float>(k); // golden angle, spread round the spot
			const float		r	  = 50.0F * std::sqrt(static_cast<float>(k + 1) / 40.0F);
			const glm::vec2 at	  = kSpot + r * glm::vec2{std::cos(angle), std::sin(angle)};
			getTask(colonist)->clear();
			repicks += decideAt(at) == std::optional<glm::vec2>(kNear) ? 1 : 0;
		}
		EXPECT_EQ(repicks, 0) << "wandering round the spot picked the failed route again";

		++world->getComponent<Memory>(colonist)->beliefVersion; // he learns something: the verdict was his belief's
		getTask(colonist)->clear();
		EXPECT_TRUE(isNear(decideAt(kSpot), kNear)) << "under a new belief, it may try once more";
		failRoute();
		EXPECT_TRUE(isNear(decideAt(kSpot), kFar));
	}

	// Water 60 m off, past a wall the colonist doesn't know (walls read open to connected, and his belief
	// has none there), is chosen, routed, and reached: he meets the wall on the way and goes round it.
	TEST_F(AIDecisionWallTest, WaterPastAWallHeDoesNotKnowIsChosenRoutedAndReached) {
		constexpr glm::vec2 kWater{60.0F, 0.0F};
		const auto			commit = construction.commitSegment(
			 construction::test::landingFrame(), {30000, -10000}, {30000, 10000}, "Wood", "Standard", construction::kInvalidFoundation, construction.version()
		 );
		ASSERT_TRUE(commit.ok());
		for (const auto id : commit.createdSegments) {
			construction.setSegmentState(id, construction::FoundationState::Built);
		}
		const auto colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, kWater, kWaterDefId, assets::CapabilityType::Drinkable);
		addLookout(kWater);
		nav->finishPendingBuilds();

		world->update(kTick);
		const auto* thirst = findOption(*getTrace(colonist), [](const EvaluatedOption& o) {
			return o.needSlot == ecs::testing::shippedNeedSlot("thirst");
		});
		ASSERT_NE(thirst, nullptr);
		EXPECT_EQ(thirst->status, OptionStatus::Selected);
		for (int i = 0; i < kRouteAnswerTicks && getTask(colonist)->navState == NavState::AwaitingRoute; ++i) {
			world->update(kTick);
		}
		const NavPath* route = world->getComponent<NavPath>(colonist);
		ASSERT_TRUE(route != nullptr && route->valid) << "no route came";

		const ecs::Location& atLocation = *world->getComponent<ecs::Location>(colonist);
		for (int i = 0; i < 1000 && glm::distance(world::offset(kLanding, atLocation.point), kWater) > 1.0F; ++i) {
			world->update(kTick);
		}
		EXPECT_LE(glm::distance(world::offset(kLanding, atLocation.point), kWater), 1.0F) << "never arrived";
	}

	// Shut in a room by walls he knows, he strolls about inside it: the first point drawn past a wall fails its route, and
	// none is drawn there again until he learns of a way out (WOR-1261). At any speed he is seldom without one to walk to
	// (WOR-1929).
	TEST_F(AIDecisionWallTest, AColonistShutInARoomWandersInsideIt) {
		constexpr float		   kHalf = 2.5F;
		constexpr float		   kDiscInside = kHalf - 0.1F - 0.3F; // half the wall and his radius
		constexpr std::int64_t kCorner = 2500;
		constexpr float		   kFrame = 1.0F / 60.0F;
		constexpr int		   kFirstRouteFrames = 120;
		constexpr int		   kFrames = 3600;
		const std::vector<construction::SegmentId> walls =
			buildWalls(std::array<geometry::Vec2i64, 4>{{{-kCorner, -kCorner}, {kCorner, -kCorner}, {kCorner, kCorner}, {-kCorner, kCorner}}}, true);
		const EntityID colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		rememberWalls(colonist, walls);
		nav->finishPendingBuilds();

		const auto expectShutIn = [&] {
			const int	  failedFirst = strollsOver(colonist, kFirstRouteFrames, kFrame).failed;
			const Strolls shut = strollsOver(colonist, kFrames, kFrame);
			EXPECT_LE(failedFirst + shut.failed, 1) << "a point past the walls was drawn again";
			EXPECT_GE(shut.walked.size(), 5U);
			EXPECT_LT(shut.holds * 10, static_cast<int>(shut.walked.size())) << "he stands about";
			for (const glm::vec2 to : shut.walked) {
				EXPECT_LE(std::max(std::abs(to.x), std::abs(to.y)), kDiscInside);
			}
		};
		expectShutIn();

		const construction::OpeningId door = construction.addOpening(walls[0], 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
		world->getComponent<Memory>(colonist)->rememberOpening(static_cast<std::uint64_t>(door));
		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::LockedClosed));
		nav->finishPendingBuilds();
		{
			SCOPED_TRACE("behind a locked door");
			expectShutIn();
		}
		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::Ordinary));
		EXPECT_TRUE(std::ranges::any_of(strollsOver(colonist, 600).walked, [&](glm::vec2 to) {
			return std::max(std::abs(to.x), std::abs(to.y)) > kHalf;
		})) << "with a door he wanders out";
	}

	// The same with an empty pack and ripe bushes he knows of outside: to gather food comes before a stroll, and he does not
	// stand trying one bush after another, whether he knows more of them than the memo keeps verdicts on, or the ground's
	// connectivity keeps moving and lapses the verdicts on a few (WOR-1940).
	struct IdleShutInCase {
		const char* name;
		std::size_t bushes;
		bool		epochMoves;
	};
	class IdleShutInTest : public AIDecisionWallTest, public ::testing::WithParamInterface<IdleShutInCase> {};

	TEST_P(IdleShutInTest, StrollsInsideWithRipeBushesOutside) {
		constexpr float	 kDiscInside = 2.5F - 0.1F - 0.3F; // half the wall and his radius
		constexpr float	 kFrame = 1.0F / 60.0F;
		constexpr int	 kFrames = 3600;
		constexpr int	 kStandingAStroll = 6; // updates; about 3 with no bushes known
		const uint32_t	 bush = registerBerryBush(assets::AssetRegistry::Get());
		const std::vector<construction::SegmentId> walls = buildRoom();
		const EntityID colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		rememberWalls(colonist, walls);
		nav->finishPendingBuilds();
		ASSERT_NO_FATAL_FAILURE(knowSourcesOutside(colonist, bush, GetParam().bushes));

		// A wall he does not know, far from the room, goes up and comes down by turns, one or the other each second.
		std::vector<construction::SegmentId> farOff;
		int									 frame = 0;
		int									 epochMoves = 0;
		const auto							 moveTheEpoch = [&] {
			if (GetParam().epochMoves && ++frame % 60 == 0) {
				const std::uint64_t before = nav->connectivityEpoch();
				if (farOff.empty()) {
					farOff = buildWalls(std::array<geometry::Vec2i64, 2>{{{22000, 0}, {24000, 0}}}, false);
				} else {
					EXPECT_TRUE(construction.removeSegment(farOff.front()));
					farOff.clear();
				}
				nav->finishPendingBuilds();
				epochMoves += nav->connectivityEpoch() != before ? 1 : 0;
			}
			return false;
		};
		const Strolls shut = strollsOver(colonist, kFrames, kFrame, moveTheEpoch);
		SCOPED_TRACE(::testing::Message() << shut.refused
										  << " routes refused, stood " << static_cast<float>(shut.standing) * kFrame << " s of "
										  << static_cast<float>(kFrames) * kFrame << ", " << shut.walked.size() << " strolls");
		EXPECT_GE(shut.walked.size(), 5U);
		EXPECT_LE(shut.standing, kStandingAStroll * static_cast<int>(shut.walked.size())) << "he stands about";
		for (const glm::vec2 to : shut.walked) {
			EXPECT_LE(std::max(std::abs(to.x), std::abs(to.y)), kDiscInside);
		}
		EXPECT_TRUE(!GetParam().epochMoves || epochMoves >= 50) << "test setup: the epoch moved " << epochMoves << " times";
	}

	INSTANTIATE_TEST_SUITE_P(
		Bushes,
		IdleShutInTest,
		::testing::Values(IdleShutInCase{"MoreThanTheMemoKeeps", 300, false}, IdleShutInCase{"AFewAsTheEpochMoves", 30, true}),
		[](const auto& run) { return std::string(run.param.name); }
	);

	// What the record of his ground lets the queries pass over, asked of the evaluator with a real walk over the ground, against
	// what routes find.
	class HisGroundTest : public AIDecisionWallTest {
	  protected:
		static constexpr float kRadius = 0.3F;

		void SetUp() override {
			AIDecisionWallTest::SetUp();
			static_cast<void>(registerBerryBush(assets::AssetRegistry::Get()));
			library = queries::test_entries::loadQueryEntries(
				R"(<query id="bush"><from capability="harvestable"/><weigh fact="distance" by="-1"/></query>)"
			);
			rowConditions = ecs::testing::rowConditionsOf(library);
			evaluator.emplace(library, assets::AssetRegistry::Get(), std::vector<assets::ConditionKindDef>{}, rowConditions);
		}

		[[nodiscard]] std::optional<geometry::globe::GroundExtent> extentFrom(glm::vec2 from, const Memory& walls) const {
			return nav->extentWalkedFrom(kLanding + from, kRadius, {&walls.knownSegments, &walls.knownOpenings}, kInvalidEntity);
		}

		/// Why a bush at `at` is passed over for one at `from` with the ground `found`; None when it is picked.
		[[nodiscard]] queries::PassOverReason
		passedOver(const SourceReachMemo::Ground& found, glm::vec2 from, glm::vec2 at) {
			Memory memory;
			memory.rememberWorldEntity(
				kLanding + at, assets::AssetRegistry::Get().getDefNameId("Flora_BerryBush"),
				static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Harvestable))
			);
			SourceReachMemo reach;
			reach.recordGround(found);
			const queries::QueryRequest asked{
				.query = library.findQuery("test/bush"), .creature = ++asker, .position = kLanding + from, .agentRadius = kRadius, .memory = &memory, .reach = &reach
			};
			const queries::QueryResult result = evaluator->evaluate(asked, {.navigation = nav});
			return result.outcome == queries::QueryOutcome::Found ? queries::PassOverReason::None : result.waitingOnReason;
		}

		struct Ask {
			glm::vec2					   from;
			std::vector<world::WorldPoint> goals;
		};
		/// Whether each has a route to any of its goals.
		[[nodiscard]] std::vector<bool> routed(const std::vector<Ask>& asks, const Memory& walls) {
			const geometry::nav::BeliefFilter belief{&walls.knownSegments, &walls.knownOpenings};
			std::vector<::nav::RouteTicket>	  tickets;
			for (const Ask& ask : asks) {
				tickets.push_back(nav->requestRoute(kLanding + ask.from, ask.goals, kRadius, belief));
			}
			std::vector<bool> found(asks.size());
			std::size_t		  waiting = asks.size();
			const auto		  giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(5);
			while (waiting > 0) {
				if (std::chrono::steady_clock::now() > giveUp) {
					ADD_FAILURE() << waiting << " of " << asks.size() << " routes never answered";
					return found;
				}
				for (std::size_t index = 0; index < asks.size(); ++index) {
					if (const auto answer = tickets[index] != 0 ? nav->takeRouteAnswer(tickets[index]) : std::nullopt) {
						found[index] = answer->outcome == ::nav::RouteOutcome::Routed;
						tickets[index] = 0;
						--waiting;
					}
				}
				nav->update(1.0F / 60.0F);
				nav->endTick();
			}
			return found;
		}

		/// Everywhere he could work a thing at `at` from: each stand point beside it, whichever side he comes from, and all
		/// round it at arm's length.
		[[nodiscard]] std::vector<world::WorldPoint> workedFrom(glm::vec2 at) const {
			std::vector<world::WorldPoint> places{kLanding + at};
			for (int side = 0; side < 16; ++side) {
				const float		angle = 6.2831853F * static_cast<float>(side) / 16.0F;
				const glm::vec2 way{std::cos(angle), std::sin(angle)};
				places.push_back(kLanding + (at + ActionSystem::kActionReachMeters * way));
				const WorldStandPoints stands = nav->standPointsBeside(kLanding + at, kLanding + (at + 3.0F * way), kRadius);
				for (std::size_t index = 0; index < stands.size(); ++index) {
					if (std::ranges::find(places, stands[index]) == places.end()) {
						places.push_back(stands[index]);
					}
				}
			}
			return places;
		}

		/// In a room `half` metres to each side of `middle` he is found shut in from `from`: what lies past its walls is passed
		/// over, and what lies in it is not.
		void expectShutIn(glm::vec2 from, glm::vec2 middle, float half) {
			const std::vector<construction::SegmentId> walls = buildSquare(middle, half);
			addLookout(from, 40.0F);
			nav->finishPendingBuilds();
			Memory known;
			for (const construction::SegmentId wall : walls) {
				known.rememberSegment(static_cast<std::uint64_t>(wall));
			}
			const SourceReachMemo::Ground ground{.at = kLanding + from, .tick = 0, .radius = kRadius, .extent = extentFrom(from, known)};
			ASSERT_TRUE(ground.extent.has_value());
			for (const glm::vec2 way : {glm::vec2{1.0F, 0.0F}, glm::vec2{-1.0F, 0.0F}, glm::vec2{0.0F, 1.0F}, glm::vec2{0.0F, -1.0F}}) {
				EXPECT_EQ(passedOver(ground, from, middle + (half - 0.8F) * way), queries::PassOverReason::None);
				EXPECT_EQ(passedOver(ground, from, middle + (half + 2.5F) * way), queries::PassOverReason::Verdict);
			}
		}

		struct Tally {
			int starts = 0;
			int shutIn = 0; ///< of the starts
			int targets = 0;
			int reachable = 0;
			int misses = 0;		///< reachable, and passed over as past his ground
			int ruledOut = 0;	///< passed over as past his ground
			int leftToAsk = 0;	///< on offer though no route gets there, for one found shut in
			int notJoined = 0;	///< passed over before his ground is read
		};

		/// Walls drawn from `seed` and turned by it: a room, a long hall, an L, a room with inner walls, or one with a gap in its
		/// outer wall. From `starts` places in or about them, `targets` places each, most of them near a wall, on both sides.
		void tryLayout(std::uint32_t seed, int starts, int targets, Tally& tally) {
			SCOPED_TRACE(::testing::Message() << "seed " << seed);
			std::mt19937 random(seed);
			const auto	 between = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() % 10001U) / 10000.0F; };
			const float	 turn = between(0.0F, 6.2831853F);
			const auto	 turned = [&](glm::vec2 at) {
				return glm::vec2{at.x * std::cos(turn) - at.y * std::sin(turn), at.x * std::sin(turn) + at.y * std::cos(turn)};
			};
			const std::uint32_t kind = seed % 5;
			const glm::vec2		half = kind == 1 ? glm::vec2{between(6.0F, 9.0F), between(0.5F, 1.0F)} : glm::vec2{between(1.5F, 6.0F), between(1.5F, 5.0F)};
			std::vector<std::vector<glm::vec2>> lines;
			if (kind == 2) {
				const glm::vec2 notch = half - glm::vec2{between(1.0F, half.x), between(1.0F, half.y)};
				lines.push_back({{-half.x, -half.y}, {half.x, -half.y}, {half.x, notch.y}, {notch.x, notch.y}, {notch.x, half.y}, {-half.x, half.y}, {-half.x, -half.y}});
			} else if (kind == 4) {
				const float gapFrom = between(-half.x + 0.3F, half.x - 1.4F);
				const float gapTo = gapFrom + between(0.4F, 1.1F);
				lines.push_back({{gapTo, -half.y}, {half.x, -half.y}, {half.x, half.y}, {-half.x, half.y}, {-half.x, -half.y}, {gapFrom, -half.y}});
			} else {
				lines.push_back({{-half.x, -half.y}, {half.x, -half.y}, {half.x, half.y}, {-half.x, half.y}, {-half.x, -half.y}});
			}
			for (int inner = 0; kind == 3 && inner < 2; ++inner) {
				const float x = (inner == 0 ? -0.35F : 0.35F) * half.x;
				lines.push_back({{x, -half.y + between(0.3F, 1.2F)}, {x, half.y - between(0.3F, 1.2F)}});
			}
			std::vector<construction::SegmentId> walls;
			Memory								 known;
			for (const std::vector<glm::vec2>& line : lines) {
				std::vector<geometry::Vec2i64> corners;
				for (const glm::vec2 corner : line) {
					const glm::vec2 at = turned(corner) * 1000.0F;
					corners.push_back({std::llround(at.x), std::llround(at.y)});
				}
				std::ranges::copy(buildWalls(corners, false), std::back_inserter(walls));
			}
			for (const construction::SegmentId wall : walls) {
				known.rememberSegment(static_cast<std::uint64_t>(wall));
			}
			nav->finishPendingBuilds();

			const auto somewhere = [&](float past) { return turned({between(-half.x - past, half.x + past), between(-half.y - past, half.y + past)}); };
			for (int start = 0; start < starts; ++start) {
				const float		past = start % 4 == 3 ? 3.0F : 0.0F;
				const glm::vec2 stoodAt = somewhere(past);
				glm::vec2		asksFrom = somewhere(past);
				if (!nav->discFitsAt(kLanding + stoodAt, kRadius)) {
					continue;
				}
				// He may have walked on since.
				if (!nav->discFitsAt(kLanding + asksFrom, kRadius) || !routed({{stoodAt, {kLanding + asksFrom}}}, known).front()) {
					asksFrom = stoodAt;
				}
				const SourceReachMemo::Ground ground{.at = kLanding + stoodAt, .tick = 0, .radius = kRadius, .extent = extentFrom(stoodAt, known)};
				++tally.starts;
				tally.shutIn += ground.extent.has_value() ? 1 : 0;
				std::vector<glm::vec2> places;
				std::vector<Ask>	   asks;
				for (int target = 0; target < targets; ++target) {
					glm::vec2 at = somewhere(6.0F);
					if (target % 4 != 0) {
						const std::vector<glm::vec2>& line = lines[random() % lines.size()];
						const std::size_t			  leg = random() % (line.size() - 1);
						const glm::vec2				  along = line[leg + 1] - line[leg];
						const glm::vec2				  across = glm::normalize(glm::vec2{-along.y, along.x});
						at = turned(line[leg] + between(0.0F, 1.0F) * along + between(-2.0F, 2.0F) * across);
					}
					places.push_back(at);
					asks.push_back({asksFrom, workedFrom(at)});
				}
				const std::vector<bool> reached = routed(asks, known);
				for (std::size_t index = 0; index < places.size(); ++index) {
					const queries::PassOverReason why = passedOver(ground, asksFrom, places[index]);
					const bool					  isRuledOut = why == queries::PassOverReason::Verdict;
					++tally.targets;
					tally.reachable += reached[index] ? 1 : 0;
					// Nor is he ever off his ground where he can walk to and stand.
					SourceReachMemo memo;
					memo.recordGround(ground);
					tally.misses += reached[index] && nav->discFitsAt(kLanding + places[index], kRadius) && memo.isOffHisGround(kLanding + places[index]) ? 1 : 0;
					tally.ruledOut += isRuledOut ? 1 : 0;
					tally.notJoined += why == queries::PassOverReason::Unreachable ? 1 : 0;
					tally.leftToAsk += ground.extent.has_value() && !reached[index] && why == queries::PassOverReason::None ? 1 : 0;
					if (isRuledOut && reached[index]) {
						++tally.misses;
						ADD_FAILURE() << "start " << start << ": he gets to (" << places[index].x << ", " << places[index].y << ") from (" << asksFrom.x
									  << ", " << asksFrom.y << "), passed over by his ground from (" << stoodAt.x << ", " << stoodAt.y << ")";
					}
				}
			}
			for (const construction::SegmentId wall : walls) {
				EXPECT_TRUE(construction.removeSegment(wall));
			}
			nav->finishPendingBuilds();
		}

		assets::EntryLibrary				   library;
		conditions::RowConditions			   rowConditions;
		std::optional<queries::QueryEvaluator> evaluator;
		EntityID							   asker = 1000;
	};

	// Whatever a route gets him to is never past his ground.
	TEST_F(HisGroundTest, NothingHeCanGetToIsPassedOver) {
		createColonist(kStart);
		nav->finishPendingBuilds();
		Tally tally;
		for (std::uint32_t seed = 1; seed <= 10; ++seed) {
			tryLayout(seed, 2, 12, tally);
		}
		EXPECT_EQ(tally.misses, 0);
		EXPECT_GT(tally.shutIn, 0);
		EXPECT_GT(tally.reachable, 0);
		EXPECT_GT(tally.ruledOut, 0);
	}

	// A hall of few triangles, so with no corner of its ground in most of the directions from his end: what lies in it is on
	// offer however far along, and what lies past its side is not, close beside him or far off.
	TEST_F(HisGroundTest, ALongHallIsToldFromWhatLiesBesideIt) {
		const std::vector<construction::SegmentId> walls =
			buildWalls(std::array<geometry::Vec2i64, 4>{{{-1000, -700}, {17000, -700}, {17000, 700}, {-1000, 700}}}, true);
		createColonist(kStart);
		nav->finishPendingBuilds();
		Memory known;
		for (const construction::SegmentId wall : walls) {
			known.rememberSegment(static_cast<std::uint64_t>(wall));
		}
		const SourceReachMemo::Ground ground{.at = kLanding + kStart, .tick = 0, .radius = kRadius, .extent = extentFrom(kStart, known)};
		ASSERT_TRUE(ground.extent.has_value());
		for (const float x : {0.0F, 4.0F, 9.0F, 16.0F}) {
			for (const float side : {-1.0F, 1.0F}) {
				EXPECT_EQ(passedOver(ground, kStart, {x, side * 0.25F}), queries::PassOverReason::None) << x << " along, inside";
				EXPECT_EQ(passedOver(ground, kStart, {x, side * 1.9F}), queries::PassOverReason::Verdict) << x << " along, outside";
			}
		}
	}

	// A placed thing in the room has him no less shut in.
	TEST_F(HisGroundTest, ARoomWithAnObstacleInItComesToAnEnd) {
		assets::AssetDefinition boulder;
		boulder.defName = "Test_RoomBoulder";
		boulder.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.5F, 0.5F}});
		assets::AssetRegistry::Get().registerTestDefinition(std::move(boulder));
		assets::PlacementExecutor		  obstacles(assets::AssetRegistry::Get());
		assets::AsyncChunkPlacementResult placed{};
		placed.coord = fromLanding(2.0F, 0.0F).chunk();
		placed.spatialIndex.insert({.defName = "Test_RoomBoulder", .offset = assets::ChunkOffset::of(fromLanding(2.0F, 0.0F))});
		obstacles.storeChunkResult(std::move(placed));
		placeNothingElsewhere(obstacles);
		nav->setPlacementData(&obstacles);
		expectShutIn(kStart, kStart, 4.0F);
		ASSERT_FALSE(nav->discFitsAt(fromLanding(2.0F, 0.0F), kRadius)) << "test setup: the boulder stands in the room";
		nav->setPlacementData(&placement);
	}

	// Nor does water in it, and the ground outside is still past his.
	class HisGroundByWaterTest : public HisGroundTest {
	  protected:
		[[nodiscard]] world::globe::GroundKeeper* land() const override { return pondLand(); }
	};
	TEST_F(HisGroundByWaterTest, ARoomWithAPondInItComesToAnEnd) {
		const glm::vec2 beside = kPond - glm::vec2{0.0F, kPondHalfSide + 1.5F};
		expectShutIn(beside, kPond, kPondHalfSide + 3.0F);
		ASSERT_FALSE(nav->discFitsAt(kLanding + kPond, kRadius)) << "test setup: the pond is in the room";
	}

	// Free, but where the ground known so far comes to an end, he is not found shut in: what lies past there may be come to
	// once more is known, and is asked about then.
	TEST_F(HisGroundTest, TheEdgeOfTheGroundIsNoWall) {
		constexpr glm::vec2 kFarOff{60.0F, 0.0F};
		const EntityID		colonist = createColonist(kStart);
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->connected(kLanding + kStart, kLanding + kFarOff)) << "test setup: no ground there yet";
		const SourceReachMemo::Ground ground{
			.at = kLanding + kStart, .tick = 0, .radius = kRadius, .extent = extentFrom(kStart, *world->getComponent<Memory>(colonist))
		};
		EXPECT_FALSE(ground.extent.has_value());
		addLookout(kFarOff, 40.0F);
		nav->finishPendingBuilds();
		EXPECT_EQ(passedOver(ground, kStart, kFarOff), queries::PassOverReason::None);
	}

	// Refused at one walled-off bush after another, he is still free, and gets to the open one behind them all.
	TEST_F(AIDecisionWallTest, WalledOffBushesNeverMakeAFreeColonistShutIn) {
		constexpr glm::vec2						   kOpen{11.0F, 11.0F};
		constexpr std::array<glm::vec2, 5>		   kWalledOff{{{6.0F, 0.0F}, {-6.0F, 0.0F}, {0.0F, 6.0F}, {0.0F, -6.0F}, {-6.0F, -6.0F}}};
		const uint32_t							   bush = registerBerryBush(assets::AssetRegistry::Get());
		std::vector<construction::SegmentId>	   walls;
		for (const glm::vec2 at : kWalledOff) {
			std::ranges::copy(buildSquare(at, 1.5F), std::back_inserter(walls));
		}
		const EntityID colonist = addIdleHuman(kStart, walls);
		for (const glm::vec2 at : kWalledOff) {
			addKnownEntity(colonist, at, bush, assets::CapabilityType::Harvestable);
		}
		addKnownEntity(colonist, kOpen, bush, assets::CapabilityType::Harvestable);

		const Strolls asked = strollsOver(colonist, 300, kTick, [&] {
			EXPECT_FALSE(knownShutIn(colonist));
			return walksToTheBushAt(colonist, kOpen);
		});
		EXPECT_TRUE(world->getComponent<SourceReachMemo>(colonist)->hisGround().has_value()) << "test setup: his ground was looked at";
		EXPECT_GE(asked.refused, SourceReachMemo::kRefusalsToMeasure) << "test setup: enough refusals to look at his ground";
		EXPECT_TRUE(walksToTheBushAt(colonist, kOpen)) << asked.refused << " refused, now: " << getTask(colonist)->reason;
	}

	// Shut in with a bush behind an inner wall that he can walk round: found shut in, he still goes to that one.
	TEST_F(AIDecisionWallTest, ShutInHeGoesRoundAnInnerWallToTheFoodInside) {
		constexpr glm::vec2					 kInside{3.0F, -3.0F};
		const uint32_t						 bush = registerBerryBush(assets::AssetRegistry::Get());
		std::vector<construction::SegmentId> walls = buildSquare(kStart, 4.0F);
		std::ranges::copy(buildWalls(std::array<geometry::Vec2i64, 2>{{{0, -3700}, {0, 1500}}}, false), std::back_inserter(walls));
		const EntityID colonist = addIdleHuman({-3.0F, -3.0F}, walls);
		for (const glm::vec2 outside : {glm::vec2{-6.0F, -3.0F}, glm::vec2{-3.0F, -6.0F}, glm::vec2{-6.0F, -1.5F}, glm::vec2{-6.0F, -4.5F}}) {
			addKnownEntity(colonist, outside, bush, assets::CapabilityType::Harvestable);
		}
		addKnownEntity(colonist, kInside, bush, assets::CapabilityType::Harvestable);

		const Strolls asked = strollsOver(colonist, 300, kTick, [&] { return walksToTheBushAt(colonist, kInside); });
		EXPECT_TRUE(knownShutIn(colonist)) << "test setup: he is found shut in first";
		EXPECT_TRUE(walksToTheBushAt(colonist, kInside)) << asked.refused << " refused, now: " << getTask(colonist)->reason;
	}

	// How far his ground reaches is told from where he stood when it was walked over, and holds wherever in the room he goes.
	TEST_F(AIDecisionWallTest, ShutInHisGroundReachesAsFarFromTheOtherEndOfTheRoom) {
		constexpr glm::vec2 kInside{6.5F, 1.5F};
		const uint32_t		bush = registerBerryBush(assets::AssetRegistry::Get());
		const std::vector<construction::SegmentId> walls =
			buildWalls(std::array<geometry::Vec2i64, 4>{{{-7500, -2500}, {7500, -2500}, {7500, 2500}, {-7500, 2500}}}, true);
		const EntityID colonist = addIdleHuman({-6.5F, 0.0F}, walls);
		for (float x = -9.0F; x <= 9.0F; x += 3.0F) {
			addKnownEntity(colonist, {x, 5.0F}, bush, assets::CapabilityType::Harvestable);
			addKnownEntity(colonist, {x, -5.0F}, bush, assets::CapabilityType::Harvestable);
		}
		const int refusedHere = strollsOver(colonist, 300).refused;
		ASSERT_TRUE(knownShutIn(colonist));

		ecs::setPosition(*world, colonist, kLanding + glm::vec2{6.5F, -1.0F});
		const int refusedThere = strollsOver(colonist, 300).refused;
		// The three that found it out, and a stroll or two.
		EXPECT_LE(refusedHere + refusedThere, 6) << refusedHere << " here, " << refusedThere << " there, of 14 bushes";

		addKnownEntity(colonist, kInside, bush, assets::CapabilityType::Harvestable);
		static_cast<void>(strollsOver(colonist, 100, kTick, [&] { return walksToTheBushAt(colonist, kInside); }));
		EXPECT_TRUE(walksToTheBushAt(colonist, kInside)) << "now: " << getTask(colonist)->reason;
	}

	// Found shut in, then set outside by no route of his own (pushed through a door held open, or moved by the player), he goes
	// for the food there he has never tried.
	TEST_F(AIDecisionWallTest, ShutInThenSetOutsideHeGoesForTheFoodThere) {
		constexpr glm::vec2						   kNeverTried{0.0F, -30.0F};
		const uint32_t							   bush = registerBerryBush(assets::AssetRegistry::Get());
		const std::vector<construction::SegmentId> walls = buildRoom();
		const EntityID							   colonist = addIdleHuman(kStart, walls);
		for (const float x : {-6.0F, 0.0F, 6.0F}) {
			addKnownEntity(colonist, {x, 12.0F}, bush, assets::CapabilityType::Harvestable);
		}
		static_cast<void>(strollsOver(colonist, 300, kTick, [&] { return knownShutIn(colonist); }));
		ASSERT_TRUE(knownShutIn(colonist));
		addKnownEntity(colonist, kNeverTried, bush, assets::CapabilityType::Harvestable);

		ecs::setPosition(*world, colonist, kLanding + glm::vec2{0.0F, -12.0F});
		static_cast<void>(strollsOver(colonist, 100, kTick, [&] { return walksToTheBushAt(colonist, kNeverTried); }));
		EXPECT_FALSE(knownShutIn(colonist));
		EXPECT_TRUE(walksToTheBushAt(colonist, kNeverTried)) << "now: " << getTask(colonist)->reason;
	}

	// In the doorway of the locked door, inside, in the middle, and outside, as when another holds it open: he neither asks
	// again and again for what he was refused nor walks over his ground again and again.
	TEST_F(AIDecisionWallTest, StandingInALockedDoorwayHeAsksNoMoreThanElsewhere) {
		const uint32_t							   bush = registerBerryBush(assets::AssetRegistry::Get());
		const std::vector<construction::SegmentId> walls = buildRoom();
		const construction::OpeningId			   door = construction.addOpening(walls[0], 0.5F, "Door", "Wood", "Regular");
		ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::LockedClosed));
		const EntityID colonist = addIdleHuman(kStart, walls);
		world->getComponent<Memory>(colonist)->rememberOpening(static_cast<std::uint64_t>(door));
		ASSERT_NO_FATAL_FAILURE(knowSourcesOutside(colonist, bush, 300));
		static_cast<void>(strollsOver(colonist, 300, kTick, [&] { return knownShutIn(colonist); }));
		ASSERT_TRUE(knownShutIn(colonist));

		for (const float y : {-2.3F, -2.5F, -2.7F, -2.95F}) {
			int							 walkedOver = 0;
			std::optional<std::uint64_t> was;
			const Strolls				 asked = strollsOver(colonist, 300, kTick, [&] {
				   ecs::setPosition(*world, colonist, kLanding + glm::vec2{0.0F, y});
				   const auto& ground = world->getComponent<SourceReachMemo>(colonist)->hisGround();
				   walkedOver += ground.has_value() && was != ground->tick ? 1 : 0;
				   was = ground.has_value() ? std::optional(ground->tick) : was;
				   return false;
			   });
			EXPECT_LE(asked.refused, 6) << "at " << y << " in 30 s";
			EXPECT_LE(walkedOver, 2) << "at " << y << " in 30 s";
		}
	}

	// Found shut in behind a locked door, he is off to the food outside within a verdict's life of its unlocking.
	TEST_F(AIDecisionWallTest, OnceTheDoorIsUnlockedHeGoesForTheFoodOutside) {
		constexpr float							   kFrame = 1.0F / 60.0F;
		constexpr int							   kADecision = 60;
		const uint32_t							   bush = registerBerryBush(assets::AssetRegistry::Get());
		const std::vector<construction::SegmentId> walls = buildRoom();
		const construction::OpeningId			   door = construction.addOpening(walls[0], 0.5F, "Door", "Wood", "Regular");
		ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::LockedClosed));
		const EntityID colonist = addIdleHuman(kStart, walls);
		world->getComponent<Memory>(colonist)->rememberOpening(static_cast<std::uint64_t>(door));
		ASSERT_NO_FATAL_FAILURE(knowSourcesOutside(colonist, bush, 300));
		static_cast<void>(strollsOver(colonist, 600, kFrame, [&] { return knownShutIn(colonist); }));
		ASSERT_TRUE(knownShutIn(colonist));

		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::Ordinary));
		const auto offToABush = [&] { return followingRoute(colonist) && !wandering(colonist); };
		static_cast<void>(strollsOver(colonist, static_cast<int>(SourceReachMemo::kVerdictMinTicks) + kADecision, kFrame, offToABush));
		EXPECT_TRUE(offToABush()) << "now: " << getTask(colonist)->reason;
	}

	// Shut in a room with a wall in the middle he has not seen, across the line back to where he was found shut in: his first
	// stroll is the one he would take without it. Once he has met it he goes round it, and neither stands about nor asks again
	// and again for routes he is refused.
	TEST_F(AIDecisionWallTest, AColonistShutInStrollsRoundAWallHeDoesNotKnow) {
		constexpr glm::vec2 kFoundAt{-2.0F, 0.0F};
		// Within a stroll's least distance of all of the wall, so his first draw has no point his disc would touch it at.
		constexpr glm::vec2 kPastIt{1.2F, 0.0F};
		constexpr float		kFrame = 1.0F / 60.0F;
		constexpr int		kFrames = 3600;
		const auto			shutIn = [&](bool withMiddle) {
			 TearDown();
			 construction = construction::ConstructionWorld{};
			 shippedChains = ecs::testing::WiredChains{};
			 SetUp();
			 world->getSystem<MovementSystem>().setConstructionWorld(&construction);
			 world->registerSystem<WallCollisionSystem>().setConstructionWorld(&construction);
			 const std::vector<construction::SegmentId> walls =
				 buildWalls(std::array<geometry::Vec2i64, 4>{{{-4000, -4000}, {4000, -4000}, {4000, 4000}, {-4000, 4000}}}, true);
			 if (withMiddle) {
				 buildWalls(std::array<geometry::Vec2i64, 2>{{{0, -1000}, {0, 1000}}}, false);
			 }
			 const EntityID colonist = createHuman(kPastIt);
			 satisfyAllNeeds(*getNeeds(colonist));
			 rememberWalls(colonist, walls);
			 nav->finishPendingBuilds();
			 world->getComponent<SourceReachMemo>(colonist)->recordShutIn(
				 kLanding + kFoundAt,
				 {.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = world->getComponent<Memory>(colonist)->beliefVersion},
				 aiTick()
			 );
			 return colonist;
		};
		const auto firstStroll = [&](EntityID colonist) {
			return strollsOver(colonist, kFrames, kFrame, [&] { return wandering(colonist) && followingRoute(colonist); });
		};
		const Strolls without = firstStroll(shutIn(false));
		ASSERT_FALSE(without.walked.empty());

		const EntityID		colonist = shutIn(true);
		const Memory&		memory = *world->getComponent<Memory>(colonist);
		const std::uint64_t belief = memory.beliefVersion;
		const auto			hasLearntIt = [&] { return memory.beliefVersion != belief; };
		const Strolls		first = firstStroll(colonist);
		EXPECT_EQ(first.failed, 0) << "a wall he does not know let him out of the room";
		EXPECT_EQ(first.walked, without.walked);

		// Where his strolls go is drawn, so how many he takes before one goes past it is chance.
		(void)strollsOver(colonist, 5 * kFrames, kFrame, hasLearntIt);
		ASSERT_TRUE(hasLearntIt()) << "no stroll was drawn past the wall he does not know";
		const Strolls after = strollsOver(colonist, kFrames, kFrame);
		const int	  strolls = static_cast<int>(after.walked.size());
		EXPECT_GE(strolls, 5);
		// Once each time he has gone behind the middle wall, he is refused a point past the room's.
		EXPECT_LT(after.failed * 2, strolls) << "refused again and again";
		EXPECT_LT(after.holds * 10, strolls) << "he stands about";
		EXPECT_TRUE(std::ranges::any_of(after.walked, [](glm::vec2 to) { return to.x > 0.0F; }));
		EXPECT_TRUE(std::ranges::any_of(after.walked, [](glm::vec2 to) { return to.x < 0.0F; }));
	}

	// Shut in, the points of one decision's ask are kept with the tries that came to none: asked again it gives the same and
	// draws none, only what every ask draws for its pick, and one seed gives the same points each time, each with room for him
	// inside the walls, whose doors, none of them locked, he has never seen.
	TEST_F(AIDecisionWallTest, PointsDrawnInsideWallsAreDrawnOnceADecisionAndFollowTheSeed) {
		const std::vector<construction::SegmentId> walls =
			buildWalls(std::array<geometry::Vec2i64, 4>{{{-2500, -2500}, {2500, -2500}, {2500, 2500}, {-2500, 2500}}}, true);
		for (const construction::SegmentId wall : walls) {
			ASSERT_TRUE(construction.setOpeningState(construction.addOpening(wall, 0.5F, "Door", "Wood", "Regular"), construction::FoundationState::Built));
		}
		const EntityID colonist = createHuman({0.0F, 0.0F});
		rememberWalls(colonist, walls);
		nav->finishPendingBuilds();

		queries::QueryEvaluator&	evaluator = *shippedChains.evaluator;
		const queries::QueryRequest asked{
			.query = ecs::testing::shippedEntries().findQuery("human/stroll_point"),
			.creature = colonist,
			.position = kLanding,
			.memory = world->getComponent<Memory>(colonist),
			.alternates = 15,
			.decisionDraws = true,
			.drawsInsideWalls = true,
		};
		foundation::Pcg32 generator(0);
		const auto		  pointsOf = [&] {
			   std::vector<glm::vec2> points;
			   for (const queries::QueryCandidate& candidate : evaluator.evaluate(asked, {.navigation = nav, .generator = &generator}).ranked) {
				   points.push_back(world::offset(kLanding, candidate.position));
			   }
			   std::ranges::sort(points, {}, [](glm::vec2 point) { return std::pair(point.x, point.y); });
			   return points;
		};
		// How many numbers an ask takes from the generator, whose place shows only in the numbers that follow.
		const auto numbersTakenBy = [&](const auto& ask) {
			const auto following = [](foundation::Pcg32 at) { return std::array{at.nextUInt32(), at.nextUInt32(), at.nextUInt32()}; };
			foundation::Pcg32 at = generator;
			ask();
			int taken = 0;
			for (; taken < 1000 && following(at) != following(generator); ++taken) {
				at.nextUInt32();
			}
			return taken;
		};
		std::size_t drawn = 0;
		for (std::uint32_t seed = 1; seed <= 32; ++seed) {
			generator = foundation::Pcg32(seed);
			evaluator.beginDecision();
			std::vector<glm::vec2> first;
			const int			   takenByFirst = numbersTakenBy([&] { first = pointsOf(); });
			drawn += first.size();
			EXPECT_LE(first.size(), 6U);
			for (const glm::vec2 point : first) {
				EXPECT_LE(std::max(std::abs(point.x), std::abs(point.y)), 2.5F - 0.1F - 0.3F);
				EXPECT_GE(glm::length(point), 2.4F - 1e-3F);
			}
			const auto askAgain = [&] { EXPECT_EQ(pointsOf(), first) << "asked again in the decision"; };
			const int  takenBySecond = numbersTakenBy(askAgain);
			EXPECT_LT(takenBySecond, takenByFirst) << "the second ask drew points";
			EXPECT_EQ(numbersTakenBy(askAgain), takenBySecond) << "the third ask drew otherwise than the second";
			generator = foundation::Pcg32(seed);
			evaluator.beginDecision();
			EXPECT_EQ(pointsOf(), first) << "the same seed";
		}
		EXPECT_GE(drawn, 32U) << "too few points to judge by";
	}

	// A room too small for any point a stroll's distance off: he stands in it, and asks for no route past its walls, nor
	// through a window in one.
	TEST_F(AIDecisionWallTest, AColonistShutInARoomTooSmallToStrollInStands) {
		const std::vector<construction::SegmentId> walls =
			buildWalls(std::array<geometry::Vec2i64, 4>{{{-1000, -1000}, {1000, -1000}, {1000, 1000}, {-1000, 1000}}}, true);
		const EntityID colonist = createHuman({0.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		rememberWalls(colonist, walls);
		nav->finishPendingBuilds();

		const Strolls shut = strollsOver(colonist, 600);
		EXPECT_LE(shut.failed, 1);
		EXPECT_TRUE(shut.walked.empty());

		const construction::OpeningId window = construction.addOpening(walls[0], 0.5F, "Window", "Wood", "Regular");
		ASSERT_NE(window, construction::kInvalidOpening);
		ASSERT_TRUE(construction.setOpeningState(window, construction::FoundationState::Built));
		world->getComponent<Memory>(colonist)->rememberOpening(static_cast<std::uint64_t>(window));
		const Strolls windowed = strollsOver(colonist, 600);
		EXPECT_LE(windowed.failed, 1) << "a point through the window was drawn again";
		EXPECT_TRUE(windowed.walked.empty());
	}

	// A wander point 6 cm from a built wall's face, closer than the wall lets his disc stand: he walks to
	// where it does stand, beside the point, and arrives there instead of being held short of it (WOR-1244).
	TEST_F(AIDecisionWallTest, AWanderPointAgainstAWallFaceIsReachedFromWhereHisDiscFits) {
		const auto commit =
			construction.commitSegment(construction::test::landingFrame(), {0, 2000}, {6000, 2000}, "Wood", "Standard", construction::kInvalidFoundation, construction.version());
		ASSERT_TRUE(commit.ok());
		for (const auto id : commit.createdSegments) {
			construction.setSegmentState(id, construction::FoundationState::Built);
		}
		world->registerSystem<WallCollisionSystem>().setConstructionWorld(&construction);
		const auto colonist = createHuman({3.0F, 0.0F});
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();
		ASSERT_TRUE(walkUntilMoving(colonist));

		constexpr float		kWallFace = 2.0F - 0.10F;
		constexpr glm::vec2 kAgainstFace{3.0F, kWallFace - 0.06F};
		Task&				task = *getTask(colonist);
		ASSERT_TRUE(wandering(colonist));
		task.targetPosition = kLanding + kAgainstFace;
		task.obstructedTarget.reset();
		getMovementTarget(colonist)->target = kLanding + kAgainstFace;
		world->getComponent<NavPath>(colonist)->valid = false;

		// Arriving ends the wander's walk in the same update; a failed route would end it with no known way first.
		bool arrived = false;
		bool failed = false;
		for (int i = 0; i < 100 && !arrived && !failed; ++i) {
			world->update(kTick);
			failed = getTask(colonist)->navState == NavState::CantFindWayTo;
			arrived = !wandering(colonist);
		}
		ASSERT_FALSE(failed) << "no known way to where his disc fits beside the point";
		ASSERT_TRUE(arrived) << "held short of the point, the wander never ended";
		const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
		EXPECT_LT(glm::distance(at, world::offset(kLanding, getMovementTarget(colonist)->target)), 0.1F) << "the movement arrived at its stand point";
		EXPECT_LT(glm::distance(at, kAgainstFace), 2.0F * 0.3F) << "beside the point";
		EXPECT_GE(kWallFace - at.y, 0.3F - 0.01F) << "his disc clear of the wall";
	}

	// Built walls a metre apart across the whole wander area leave only a 0.2 m strip between each pair where his
	// disc fits. Every wander point offered over many decisions is in such a strip (or past the walls' ends), never
	// inside a wall's clearance, though most points the wander rolls are (WOR-1244).
	TEST_F(AIDecisionWallTest, WanderPointsAreNeverInsideAWallsClearance) {
		constexpr int kHalfSpan = 10;
		for (int y = -kHalfSpan; y <= kHalfSpan; ++y) {
			const auto commit = construction.commitSegment(construction::test::landingFrame(), {-kHalfSpan * 1000, y * 1000}, {kHalfSpan * 1000, y * 1000}, "Wood", "Standard",
														   construction::kInvalidFoundation, construction.version());
			ASSERT_TRUE(commit.ok());
			for (const auto id : commit.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
		}
		constexpr glm::vec2 kStart{0.0F, 0.5F};
		const auto			colonist = createHuman(kStart);
		satisfyAllNeeds(*getNeeds(colonist));
		nav->finishPendingBuilds();

		int offered = 0;
		for (int decision = 0; decision < 120; ++decision) {
			getTask(colonist)->clear();
			ecs::setPosition(*world, colonist, kLanding + kStart);
			world->update(kTick);
			const auto* wander = findOption(*getTrace(colonist), isWanderOption);
			if (wander == nullptr || !wander->targetPosition.has_value()) {
				continue;
			}
			++offered;
			const glm::vec2 point = world::offset(kLanding, *wander->targetPosition);
			if (std::abs(point.x) < static_cast<float>(kHalfSpan)) {
				const float toNearestWall = std::abs(point.y - std::round(point.y));
				EXPECT_GE(toNearestWall, 0.10F + 0.3F - 1e-4F) << "a wander point inside a wall's clearance at (" << point.x << ", " << point.y << ")";
			}
		}
		EXPECT_GE(offered, 10) << "test setup: too few wander points were offered to judge";
	}

	// A route to water that found no known way is a verdict, held while nothing changes, and forgotten
	// once a wall beside the water goes: removing a wall moves the connectivity epoch.
	TEST_F(AIDecisionWallTest, FailedRouteToAFarTargetClearsWhenAWallBesideItGoes) {
		constexpr glm::vec2 kSpot{0.0F, 0.0F};
		constexpr glm::vec2 kWater{60.0F, 0.0F};
		const auto			buildWallAt = [&](geometry::Vec2i64 a, geometry::Vec2i64 b) {
			 const auto commit =
				 construction.commitSegment(construction::test::landingFrame(), a, b, "Wood", "Standard", construction::kInvalidFoundation, construction.version());
			 EXPECT_TRUE(commit.ok());
			 for (const auto id : commit.createdSegments) {
				 construction.setSegmentState(id, construction::FoundationState::Built);
			 }
			 return commit.createdSegments;
		};
		const auto besideWater = buildWallAt({64000, -3000}, {64000, 3000});
		addLookout(kWater + glm::vec2{-4.0F, 0.0F});

		const auto colonist = createHuman(kSpot);
		satisfyAllNeeds(*getNeeds(colonist));
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		setNeedValue(colonist, "thirst", 30.0F);
		addKnownEntity(colonist, kWater, kWaterDefId, assets::CapabilityType::Drinkable);
		nav->finishPendingBuilds();
		// A wall edit is gathered by the system's update and lands at the join.
		const auto landWallEdits = [&] {
			ecs::setPosition(*world, colonist, kLanding + kSpot);
			world->update(kTick);
			nav->finishPendingBuilds();
		};

		const auto thirstTarget = [&]() -> std::optional<glm::vec2> {
			const auto* thirst = findOption(*getTrace(colonist), [](const EvaluatedOption& o) {
				return o.needSlot == ecs::testing::shippedNeedSlot("thirst");
			});
			return thirst != nullptr && thirst->status == OptionStatus::Selected && thirst->targetPosition.has_value() ? std::optional(world::offset(kLanding, *thirst->targetPosition)) : std::nullopt;
		};
		const auto decide = [&] {
			const auto last = getTrace(colonist)->evaluatedAt;
			for (int i = 0; i < kTicksAfterMesh && getTrace(colonist)->evaluatedAt == last; ++i) {
				ecs::setPosition(*world, colonist, kLanding + kSpot);
				world->update(kTick);
			}
			return thirstTarget();
		};

		getTask(colonist)->clear();
		ASSERT_TRUE(isNear(decide(), kWater));
		// The route found no known way, as failRoute leaves it: stopped, a verdict held.
		Task* task = getTask(colonist);
		nav->cancelRoute(task->routeTicket);
		task->routeTicket = 0;
		task->navState	  = NavState::CantFindWayTo;
		const SourceReachMemo::Key now{.connectivityEpoch = nav->connectivityEpoch(),
									   .beliefVersion	  = world->getComponent<Memory>(colonist)->beliefVersion};
		world->getComponent<SourceReachMemo>(colonist)->recordVerdict(placeKey(kLanding + kWater, kWaterDefId), now, aiTick());
		const std::uint64_t recordedAt		= aiTick();
		getMovementTarget(colonist)->active = false;
		EXPECT_EQ(decide(), std::nullopt) << "the failure is recorded";
		getTask(colonist)->clear();
		EXPECT_EQ(decide(), std::nullopt) << "the verdict holds while nothing moves";

		const std::uint64_t epochBefore = nav->connectivityEpoch();
		for (const auto id : besideWater) {
			ASSERT_TRUE(construction.removeSegment(id));
		}
		landWallEdits();
		ASSERT_NE(nav->connectivityEpoch(), epochBefore);
		getTask(colonist)->clear();
		std::optional<glm::vec2> target = decide();
		while (aiTick() - recordedAt < SourceReachMemo::kVerdictMinTicks) {
			EXPECT_EQ(target, std::nullopt) << "forgotten younger than the minimum age, at " << aiTick() - recordedAt;
			getTask(colonist)->clear();
			target = decide();
		}
		EXPECT_TRUE(isNear(target, kWater)) << "the failure outlived the wall beside the water";
	}

	// Water in a room whose walls the colonist knows, with no door it knows. Walls read open to connected,
	// so the room is a candidate; the one route request names it with the water outside, and the search,
	// under his belief, reaches only the water outside. He never walks to the room.
	class AIDecisionWalledWaterTest : public AIDecisionWallTest {
	  protected:
		EntityID makeThirstyColonistWithWalledWater() {
			const std::array<geometry::Vec2i64, 4> corners{{{6000, -2000}, {10000, -2000}, {10000, 2000}, {6000, 2000}}};
			std::vector<construction::SegmentId>	 walls;
			for (size_t i = 0; i < corners.size(); ++i) {
				const auto commit = construction.commitSegment(
					construction::test::landingFrame(), corners[i],
					corners[(i + 1) % corners.size()],
					"Wood",
					"Standard",
					construction::kInvalidFoundation,
					construction.version()
				);
				EXPECT_TRUE(commit.ok());
				for (const auto id : commit.createdSegments) {
					construction.setSegmentState(id, construction::FoundationState::Built);
					walls.push_back(id);
				}
				if (i == 1) {
					eastWall = commit.createdSegments;
				}
			}

			const auto colonist = createHuman(kStart);
			satisfyAllNeeds(*getNeeds(colonist));
			addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
			setNeedValue(colonist, "thirst", 40.0F);
			auto* memory = world->getComponent<Memory>(colonist);
			for (const auto id : walls) {
				memory->rememberSegment(static_cast<std::uint64_t>(id));
			}
			addKnownEntity(colonist, kInRoom, kWaterDefId, assets::CapabilityType::Drinkable);
			addKnownEntity(colonist, kOutside, kWaterDefId, assets::CapabilityType::Drinkable);

			nav->finishPendingBuilds();
			EXPECT_TRUE(nav->hasMesh()) << "navmesh never built";
			const geometry::nav::BeliefFilter belief{&memory->knownSegments, &memory->knownOpenings};
			EXPECT_TRUE(nav->connected(kLanding + kStart, kLanding + kInRoom)) << "walls read open to connected";
			EXPECT_FALSE(routesTo(*nav, kStart, kInRoom, belief)) << "the known walls close the room to a route";
			return colonist;
		}

		// A wall far from everything, so the region's mesh rebuilds without anything else changing.
		void rebuildRegionMesh() {
			const std::uint64_t before = nav->generation();
			const auto			commit = construction.commitSegment(
				 construction::test::landingFrame(), {30000, 30000}, {32000, 30000}, "Wood", "Standard", construction::kInvalidFoundation, construction.version()
			 );
			ASSERT_TRUE(commit.ok());
			for (const auto id : commit.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
			// Until the rebuilds settle: the commit and the state change can each launch one.
			nav->finishPendingBuilds();
			ASSERT_NE(nav->generation(), before);
		}

		// Runs `ticks` updates and counts the ticks he walks a route to each water.
		void decide(EntityID colonist, int ticks, int& choseRoom, int& choseOutside) {
			for (int i = 0; i < ticks; ++i) {
				world->update(kTick);
				const Task& task = *getTask(colonist);
				if (running(colonist, "common/drink_at_water") && followingRoute(colonist)) {
					choseRoom += task.workTarget() == kLanding + kInRoom ? 1 : 0;
					choseOutside += task.workTarget() == kLanding + kOutside ? 1 : 0;
				}
			}
		}

		// A tree placed far from the colonist with a mover beside it, so it enters the nav mesh: a nav-mesh
		// patch that leaves the structural mesh alone.
		void patchFloraFarAway() {
			assets::AssetDefinition tree;
			tree.defName					 = "Test_FarTree";
			tree.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.4F, 0.4F}});
			assets::AssetRegistry::Get().registerTestDefinition(tree);
			assets::AsyncChunkPlacementResult placed{};
			placed.coord = (kLanding + glm::vec2(kFarTree.x, kFarTree.y)).chunk();
			assets::PlacedEntity entity;
			entity.defName	= "Test_FarTree";
			entity.offset	= assets::ChunkOffset::of(kLanding + kFarTree);
			placed.spatialIndex.insert(entity);
			farFlora.storeChunkResult(std::move(placed));
			placeNothingElsewhere(farFlora);
			nav->setPlacementData(&farFlora);
			addLookout(kFarTree + glm::vec2{3.0F, 0.0F});
		}

		// Ground that only the camera holds, far from the colonist, for as long as this lasts.
		class ScopedCameraGround {
		  public:
			ScopedCameraGround(world::globe::GroundKeeper& keeper, const world::WorldPoint& at)
				: keeper(keeper),
				  hold(keeper.hold({.kind = world::HoldKind::View, .outline = {at.place()}, .takeMeters = 50.0, .keepMeters = 50.0})) {
				keeper.finish();
			}
			~ScopedCameraGround() {
				keeper.release(hold);
				keeper.finish();
			}
			ScopedCameraGround(const ScopedCameraGround&) = delete;
			ScopedCameraGround& operator=(const ScopedCameraGround&) = delete;

		  private:
			world::globe::GroundKeeper&		   keeper;
			world::globe::GroundKeeper::HoldId hold;
		};

		static constexpr glm::vec2 kInRoom{8.0F, 0.0F};
		static constexpr glm::vec2 kOutside{-30.0F, 0.0F};
		static constexpr glm::vec2 kFarTree{305.0F, 0.0F};

		// The NavigationSystem reads these until the base TearDown resets the world.
		assets::PlacementExecutor							farFlora{assets::AssetRegistry::Get()};
		std::vector<construction::SegmentId>				eastWall;
	};

	// The walled-in water is nearer, but the one request naming both reaches only the water outside, so the
	// colonist goes for that one and never for the room; a structural change elsewhere changes nothing.
	TEST_F(AIDecisionWalledWaterTest, WalledWaterSendsTheNeedToTheNextSource) {
		const auto colonist = makeThirstyColonistWithWalledWater();

		int choseRoom = 0;
		int choseOutside = 0;
		decide(colonist, 20, choseRoom, choseOutside);
		EXPECT_EQ(choseRoom, 0) << "the walled-in water is never walked to";
		EXPECT_GE(choseOutside, 1) << "the colonist goes for the water it can reach";
		EXPECT_TRUE(isNear(getTask(colonist)->targetPosition, kOutside));

		const std::uint64_t epochBefore = nav->connectivityEpoch();
		rebuildRegionMesh();
		EXPECT_NE(nav->connectivityEpoch(), epochBefore) << "a wall built moves the epoch";

		choseRoom	 = 0;
		choseOutside = 0;
		decide(colonist, 20, choseRoom, choseOutside);
		EXPECT_EQ(choseRoom, 0) << "asked again, the room is still closed";
		EXPECT_TRUE(isNear(getTask(colonist)->targetPosition, kOutside));
	}

	// The room opens when a wall goes: the colonist found the room closed at the start, walked 92 m east
	// (the water outside is 130 m off from there, the room 92 m) and the room's east wall, the far side from
	// where it was found, is pulled down. The colonist still lists the wall, so no belief moved; at his next
	// fresh choice the request naming both reaches the room, and he goes in.
	TEST_F(AIDecisionWalledWaterTest, WallRemovedAfterWalkingOnOpensTheRoom) {
		const auto colonist = makeThirstyColonistWithWalledWater();
		addLookout({50.0F, 0.0F}); // ground between the room and where he walks to
		int		   choseRoom	= 0;
		int		   choseOutside = 0;
		decide(colonist, 10, choseRoom, choseOutside);
		ASSERT_EQ(choseRoom, 0);
		ASSERT_GE(choseOutside, 1);

		ecs::setPosition(*world, colonist, fromLanding(100.0F, 0.0F));
		getTask(colonist)->clear();
		choseRoom = 0;
		choseOutside = 0;
		decide(colonist, 10, choseRoom, choseOutside);
		EXPECT_EQ(choseRoom, 0) << "the room is closed";
		EXPECT_GE(choseOutside, 1);
		choseRoom = 0;

		const std::uint64_t beliefBefore = world->getComponent<Memory>(colonist)->beliefVersion;
		for (const auto id : eastWall) {
			ASSERT_TRUE(construction.removeSegment(id));
		}
		nav->finishPendingBuilds();
		ASSERT_EQ(world->getComponent<Memory>(colonist)->beliefVersion, beliefBefore) << "the colonist still lists the wall";
		getTask(colonist)->clear();
		decide(colonist, 20, choseRoom, choseOutside);
		EXPECT_GE(choseRoom, 1) << "the room stayed closed to him";
	}

	// A work target behind the known walls: its route finds no known way once, the verdict holds, and the
	// colonist never walks to the cut; with a wall down (the epoch moves) it takes it once the verdict is
	// kVerdictMinTicks old.
	TEST_F(AIDecisionWalledWaterTest, WalledWorkTargetIsTakenOnlyOnceTheRoomOpens) {
		const auto colonist = makeThirstyColonistWithWalledWater();
		satisfyAllNeeds(*getNeeds(colonist));
		auto& registry = assets::AssetRegistry::Get();
		addKnownEntity(colonist, kInRoom, registerBerryBush(registry), assets::CapabilityType::Harvestable);
		// A station whose job needs berries, and the Harvest child that cuts for it. The colonist's own
		// berry is its provisions, never the station's.
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_BerryNeed";
		recipe.label = recipe.defName;
		recipe.inputs.push_back({"Berry", 3});
		recipe.workAmount = assets::kTestRecipeWorkAmount;
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const EntityID station = world->createEntity();
		world->addComponent<WorkQueue>(station).addJob(recipe.defName, 1);
		world->addComponent<Inventory>(station, Inventory::createForStorage());
		GoalTask craft;
		craft.type = GoalType::Craft;
		craft.owner = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = station;
		craft.destinationPosition = kLanding + kStart;
		craft.status = GoalStatus::Blocked;
		GoalTask cut;
		cut.type = GoalType::Harvest;
		cut.destinationEntity = station;
		cut.destinationPosition = kLanding + kStart;
		cut.yieldDefNameId = registry.getDefNameId("Berry");
		cut.status = GoalStatus::Available;
		cut.owner = GoalOwner::CraftingGoalSystem;
		cut.parentGoalId = GoalTaskRegistry::Get().createGoal(std::move(craft));
		GoalTaskRegistry::Get().createGoal(std::move(cut));

		// Ticks he walks a route to the cut, and the times its route found no known way.
		int		   failures	  = 0;
		const auto cutsWalked = [&](int ticks) {
			int walked = 0;
			for (int i = 0; i < ticks; ++i) {
				const bool wasFailed = getTask(colonist)->navState == NavState::CantFindWayTo;
				world->update(kTick);
				const Task& task = *getTask(colonist);
				const bool	cutting = running(colonist, "cut_and_carry_in");
				walked += cutting && followingRoute(colonist) ? 1 : 0;
				failures += !wasFailed && cutting && task.navState == NavState::CantFindWayTo ? 1 : 0;
			}
			return walked;
		};
		EXPECT_EQ(cutsWalked(20), 0) << "the walled-in cut is never walked to";
		EXPECT_LE(failures, 1) << "the walled-in cut was asked for again";
		EXPECT_FALSE(running(colonist, "cut_and_carry_in"));

		for (const auto id : eastWall) {
			ASSERT_TRUE(construction.removeSegment(id));
		}
		nav->finishPendingBuilds();
		// The epoch moving forgets the verdict once it is kVerdictMinTicks old.
		EXPECT_GE(cutsWalked(static_cast<int>(SourceReachMemo::kVerdictMinTicks) + 20), 1) << "the same cut, the room open, is never taken";
		EXPECT_TRUE(running(colonist, "cut_and_carry_in"));
	}

	// Chunks only the camera loads, far from the colonist, mesh nothing: the route generation stays and
	// the colonist decides as before, the room closed, the water outside.
	TEST_F(AIDecisionWalledWaterTest, CameraLoadedGroundChangesNoChoice) {
		const auto colonist = makeThirstyColonistWithWalledWater();
		for (int i = 0; i < kRouteAnswerTicks && !followingRoute(colonist); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(isNear(getTask(colonist)->targetPosition, kOutside));
		const std::uint64_t generation = nav->generation();

		const world::WorldPoint kSeen = fromLanding(2600.0F, 0.0F);
		const ScopedCameraGround camera(*land(), kSeen);
		ASSERT_NE(land()->groundAt(kSeen.place(), world::globe::GroundScope::View), nullptr);
		ASSERT_EQ(land()->groundAt(kSeen.place(), world::globe::GroundScope::Simulation), nullptr) << "the camera's alone";
		nav->finishPendingBuilds();
		EXPECT_FALSE(nav->inSimArea(kSeen)) << "no mover has been where the camera looks";
		EXPECT_EQ(nav->generation(), generation) << "the route generation moved";

		int choseRoom = 0;
		int choseOutside = 0;
		decide(colonist, 10, choseRoom, choseOutside);
		EXPECT_EQ(choseRoom, 0);
		EXPECT_TRUE(isNear(getTask(colonist)->targetPosition, kOutside));
	}

	// Ground and a placed obstacle entering the nav mesh far away (round another mover) close nothing on
	// his route: it stays current through the generation they move, and he keeps to the water outside.
	TEST_F(AIDecisionWalledWaterTest, FloraPatchFarAwayKeepsTheVerdicts) {
		const auto colonist = makeThirstyColonistWithWalledWater();
		// Ground he has walked round about, so his walk to the water brings no new ground.
		addLookout(kStart, 3.0F * kDefaultSightRadius);
		nav->finishPendingBuilds();
		for (int i = 0; i < kRouteAnswerTicks && !followingRoute(colonist); ++i) {
			world->update(kTick);
		}
		ASSERT_TRUE(isNear(getTask(colonist)->targetPosition, kOutside));

		const std::uint64_t before = nav->generation();
		patchFloraFarAway();
		world->update(kTick);
		nav->finishPendingBuilds();
		ASSERT_FALSE(nav->isValidPosition(kLanding + kFarTree)) << "the far tree is placed";
		// One job: the lookout's limit, its ground with the obstacle in it.
		ASSERT_EQ(nav->generation(), before + 1);
		EXPECT_EQ(world->getComponent<NavPath>(colonist)->builtNavVersion, nav->generation()) << "the far patch made his route stale";

		world->update(kTick);
		EXPECT_TRUE(isNear(getTask(colonist)->targetPosition, kOutside));
	}

#ifdef DEVELOPMENT_BUILD
	// Each update reads more storage containers than the table starts with; over many updates the table stays the size
	// one update's reads need instead of growing with every read since the session began.
	TEST_F(AIDecisionSystemTest, StorageContainerRoomCacheStaysSizedToOneUpdate) {
		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t berry = registry.getDefNameId("Berry");
		std::vector<EntityID> containers;
		for (int i = 0; i < 200; ++i) {
			const EntityID container = world->createEntity();
			world->addComponent<Inventory>(container, Inventory::createForStorage());
			containers.push_back(container);
		}
		StorageContainerRoomCache cache;
		size_t		 afterFirst = 0;
		for (int update = 0; update < 100; ++update) {
			cache.invalidate();
			for (EntityID container : containers) {
				ASSERT_TRUE(cache.get(*world, registry, container, berry).has_value());
			}
			afterFirst = update == 0 ? cache.capacity() : afterFirst;
		}
		EXPECT_EQ(cache.capacity(), afterFirst);
		EXPECT_LE(cache.capacity(), 4 * containers.size());
		EXPECT_EQ(cache.readOut, 100U * containers.size());
	}

	// A hungry, thirsty colonist with work on offer for a stocking storage container, a storage container pulling from a lower one, and
	// a station: the decision asks the registry by name a fixed number of times, however many trees,
	// bushes, piles, and waters it remembers.
	TEST_F(AIDecisionSystemTest, NameLookupsPerDecisionDoNotGrowWithMemory) {
		auto&					registry = assets::AssetRegistry::Get();
		const auto				carryable = [&](const char* name, uint32_t stack) {
			 assets::AssetDefinition def;
			 def.defName = name;
			 def.label = name;
			 def.category = assets::ItemCategory::RawMaterial;
			 def.capabilities.carryable = assets::CarryableCapability{1};
			 def.itemProperties = assets::ItemProperties{};
			 def.itemProperties->stackSize = stack;
			 def.itemProperties->massKg = 0.1F;
			 registry.registerTestDefinition(std::move(def));
		};
		carryable("Wood", 40);
		carryable("Stone", 40);
		const auto harvestable = [&](const char* name, const char* yield) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.capabilities.harvestable = assets::HarvestableCapability{};
			def.capabilities.harvestable->yieldDefName = yield;
			registry.registerTestDefinition(std::move(def));
		};
		harvestable("Tree", "Wood");
		harvestable("Flora_BerryBush", "Berry");
		assets::AssetDefinition containerDef;
		containerDef.defName = "StorageContainer";
		containerDef.label = "StorageContainer";
		containerDef.capabilities.storage = assets::StorageCapability{};
		registry.registerTestDefinition(std::move(containerDef));
		const uint32_t woodId = registry.getDefNameId("Wood");
		const uint32_t stoneId = registry.getDefNameId("Stone");
		const uint32_t treeId = registry.getDefNameId("Tree");
		const uint32_t bushId = registry.getDefNameId("Flora_BerryBush");
		const uint32_t berryId = registry.getDefNameId("Berry");
		const uint32_t containerId = registry.getDefNameId("StorageContainer");

		// One decision in a fresh world whose colonist remembers `perKind` of each kind of source.
		const auto lookupsForOneDecision = [&](int perKind) {
			GoalTaskRegistry::Get().clear();
			world = std::make_unique<World>();
			world->registerSystem<TimeSystem>(testPlanetClock());
			world->registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get());
			// The fresh world's systems are wired with the chains afresh, as the first Human made in it asks.
			shippedChains = ecs::testing::WiredChains{};

			makeStockingHarvest({0.0F, 8.0F}, "Wood");
			const glm::vec2 highPos{8.0F, 0.0F};
			const glm::vec2 lowPos{-8.0F, 0.0F};
			const EntityID	high = makeStorageContainer(highPos, "StorageContainer", "Stone", ecs::StoragePriority::High);
			makeStorageContainer(lowPos, "StorageContainer", "Stone", ecs::StoragePriority::Low, 30);
			makeUmbrellaGoal(high, highPos, stoneId);
			const EntityID station = world->createEntity();
			ecs::setPosition(*world, station, fromLanding(0.0F, -8.0F));
			makeStationNeed(station, "Wood", 5);

			const EntityID colonist = createHuman({0.0F, 0.0F});
			setNeedValue(colonist, "hunger", 40.0F);
			setNeedValue(colonist, "thirst", 40.0F);
			setNeedValue(colonist, "energy", 100.0F);
			setNeedValue(colonist, "bladder", 100.0F);
			addKnownEntity(colonist, highPos, containerId, assets::CapabilityType::Storage);
			addKnownEntity(colonist, lowPos, containerId, assets::CapabilityType::Storage);
			for (int i = 0; i < perKind; ++i) {
				const float		angle = static_cast<float>(i) * 0.37F;
				const float		radius = 12.0F + static_cast<float>(i) * 0.25F;
				const glm::vec2 at{std::cos(angle) * radius, std::sin(angle) * radius};
				addKnownEntity(colonist, at, treeId, assets::CapabilityType::Harvestable);
				addKnownEntity(colonist, at, bushId, assets::CapabilityType::Harvestable);
				addKnownEntity(colonist, at, woodId, assets::CapabilityType::Carryable);
				addKnownEntity(colonist, at, stoneId, assets::CapabilityType::Carryable);
				addKnownEntity(colonist, at, berryId, assets::CapabilityType::Carryable);
				addKnownEntity(colonist, at, kWaterDefId, assets::CapabilityType::Drinkable);
			}

			const uint64_t before = registry.nameLookups();
			world->update(0.016F);
			EXPECT_TRUE(getTask(colonist)->isActive());
			return registry.nameLookups() - before;
		};

		struct Counting {
			assets::AssetRegistry& registry;
			explicit Counting(assets::AssetRegistry& r) : registry(r) { registry.countNameLookups(true); }
			~Counting() { registry.countNameLookups(false); }
			Counting(const Counting&) = delete;
			Counting& operator=(const Counting&) = delete;
		} counting{registry};
		const uint64_t single = lookupsForOneDecision(50);
		const uint64_t doubled = lookupsForOneDecision(100);
		EXPECT_GT(single, 0U) << "counting is on";
		EXPECT_EQ(doubled, single);
		EXPECT_LE(single, 8U);
	}
#endif

} // namespace ecs::test
