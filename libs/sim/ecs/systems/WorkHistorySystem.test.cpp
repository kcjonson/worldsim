// The colony's side of the work table (WorkRowStats.h, WorkHistorySystem.h), over the shipped rows and goals raised by the
// goal systems themselves: what is open however the cells are set, who is idle, the hours put in, and why a row isn't
// moving. No decision runs: what a colonist is on, and what his last decision found, are written on him.

#include "WorkHistorySystem.h"

#include "ActionSystem.h"
#include "BuildGoalSystem.h"
#include "ChainWiring.test.h"
#include "CraftingGoalSystem.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../MarkRegistry.h"
#include "../ShippedConfig.test.h"
#include "../WorkPriorities.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Appearance.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/Packaged.h"
#include "../components/PlayerControlled.h"
#include "../components/ResourceStack.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"
#include "../components/WorkQueue.h"

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ecs::test {

	namespace {

		const assets::EntryLibrary& library() {
			return testing::shippedEntries();
		}

		assets::EntryHandle<assets::WorkRow> row(const char* id) {
			const auto found = library().findWorkRow(id);
			EXPECT_TRUE(found.valid()) << id;
			return found;
		}

		class WorkHistoryTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				GoalTaskRegistry::Get().clear();
				ASSERT_TRUE(loadShippedPriorityConfig());
				definitions.clearDefinitions();
				assets::RecipeRegistry::Get().clear();
				item("Wood", assets::ItemCategory::RawMaterial);
				item("Berry", assets::ItemCategory::Food);
				harvestable("Tree", "chop", "Wood", "Axe");
				harvestable("Rock", "mine", "Stone", "");
				harvestable("Bush", "harvest", "Berry", "");
				assets::RecipeDef stool;
				stool.defName = "Stool";
				stool.skillDefName = "Woodworking";
				stool.inputs = {{.defName = "Wood", .defNameId = definitions.getDefNameId("Wood"), .count = 4}};
				assets::RecipeRegistry::Get().registerTestRecipe(stool);

				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<StorageGoalSystem>();
				world.registerSystem<CraftingGoalSystem>();
				world.registerSystem<BuildGoalSystem>();
				world.registerSystem<ActionSystem>(testing::shippedActions(), 42);
				history = &world.registerSystem<WorkHistorySystem>();
				history->setEntries(&library());
			}

			void TearDown() override {
				marks.clear();
				GoalTaskRegistry::Get().clear();
				assets::RecipeRegistry::Get().clear();
				definitions.clearDefinitions();
			}

			void item(const char* name, assets::ItemCategory category) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.label = name;
				definition.category = category;
				definition.itemProperties = assets::ItemProperties{};
				definition.itemProperties->stackSize = 100;
				definition.capabilities.carryable = assets::CarryableCapability{};
				definitions.registerTestDefinition(std::move(definition));
			}

			void harvestable(const char* name, const char* kind, const char* yield, const char* tool) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.label = name;
				assets::HarvestableCapability cut;
				cut.orderKind = kind;
				cut.yieldDefName = yield;
				cut.requiredToolType = tool;
				definition.capabilities.harvestable = cut;
				definitions.registerTestDefinition(std::move(definition));
			}

			EntityID colonist() {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, fromLanding(0.0F, 0.0F));
				world.addComponent<Memory>(entity, Memory{});
				world.addComponent<Inventory>(entity, Inventory::createForColonist());
				world.addComponent<Task>(entity, Task{});
				world.addComponent<DecisionTrace>(entity, DecisionTrace{});
				world.addComponent<SourceReachMemo>(entity, SourceReachMemo{});
				joinColony(world, entity);
				return entity;
			}

			PlaceKey knows(EntityID who, const char* thing, glm::vec2 at) {
				const uint32_t id = definitions.getDefNameId(thing);
				world.getComponent<Memory>(who)->rememberWorldEntity(kLanding + at, id, definitions.getCapabilityMask(id));
				return placeKey(kLanding + at, id);
			}

			EntityID pile(const char* thing, glm::vec2 at, uint32_t quantity) {
				const EntityID entity = world.createEntity();
				world.addComponent<Appearance>(entity, Appearance{thing});
				setPosition(world, entity, kLanding + at);
				makeLoosePile(world, entity, definitions.getDefNameId(thing), kLanding + at, quantity);
				return entity;
			}

			/// Which station it is can't be told by row: the shipped rows name stations by the shipped definitions' ids.
			EntityID station() {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, fromLanding(10.0F, 0.0F));
				world.addComponent<Appearance>(entity, Appearance{"Bench"});
				world.addComponent<Inventory>(entity, Inventory::createForStorage());
				world.addComponent<WorkQueue>(entity).addJob("Stool");
				return entity;
			}

			EntityID container(std::vector<StorageRule> rules) {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, fromLanding(0.0F, 10.0F));
				world.addComponent<Inventory>(entity, Inventory::createForStorage());
				world.addComponent<StorageConfiguration>(entity, StorageConfiguration{.rules = std::move(rules)});
				return entity;
			}

			/// Order a crate set up; its goal is raised by the goal system.
			EntityID crate() {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, fromLanding(5.0F, 5.0F));
				world.addComponent<Packaged>(entity, Packaged{.targetPosition = fromLanding(8.0F, 8.0F)});
				return entity;
			}

			const Mark& mark(const char* kind, const char* thing, glm::vec2 at) {
				return marks.mark(library().findMark(kind), definitions.getDefNameId(thing), kLanding + at, 0.0);
			}

			/// Put `who` on a chain of `kind` whose option fell under `rowId` (none for null).
			void puts(EntityID who, ChainEntryKind kind, const char* chain, const char* rowId = nullptr) {
				Task task;
				ASSERT_TRUE(testing::holdChain(task, library(), chain)) << chain;
				task.chain.entryKind = kind;
				task.chain.row = rowId != nullptr ? row(rowId) : assets::EntryHandle<assets::WorkRow>{};
				task.instanceId = GoalTaskRegistry::Get().allocateClaimSeq();
				*world.getComponent<Task>(who) = std::move(task);
			}

			void forbid(EntityID column, const char* rowId) { setWorkPriority(world, library().workRows, column, row(rowId), kWorkForbidden); }

			/// Run the goal systems, which look every sixtieth frame, over one game minute.
			void raiseGoals() {
				for (int frame = 0; frame < 60; ++frame) {
					world.update(1.0F / 60.0F);
				}
			}

			void passMinutes(int minutes) {
				for (int minute = 0; minute < minutes; ++minute) {
					world.update(kSimulationSecondsPerGameMinute / kClockRate);
				}
			}

			static const WorkTable::Row& at(const WorkTable& table, const char* rowId) { return table.rows[row(rowId).index]; }

			/// What is open in each row that has any.
			static std::map<std::string, uint32_t> openIn(const WorkTable& table) {
				std::map<std::string, uint32_t> open;
				for (std::size_t index = 0; index < table.rows.size(); ++index) {
					if (table.rows[index].open > 0) {
						open[library().workRows[index].id] = table.rows[index].open;
					}
				}
				return open;
			}

			assets::AssetRegistry& definitions = assets::AssetRegistry::Get();
			World				   world;
			MarkRegistry		   marks;
			WorkHistorySystem*	   history = nullptr;
		};

		TEST_F(WorkHistoryTest, OpenWorkIsCountedFromTheGoalsWithEverythingForbidden) {
			const EntityID ann = colonist();
			for (const float x : {20.0F, 24.0F, 28.0F}) {
				knows(ann, "Tree", {x, 0.0F});
				mark("chop", "Tree", {x, 0.0F});
			}
			// One nobody has seen: MarkSystem's reading of it, written here.
			marks.setWait(mark("chop", "Tree", {60.0F, 0.0F}).target, MarkWait::Unseen);
			knows(ann, "Bush", {0.0F, 20.0F});
			knows(ann, "Wood", {4.0F, 0.0F});
			const EntityID wood = pile("Wood", {4.0F, 0.0F}, 5);
			station();
			const StorageRule materials{.defName = "*", .category = assets::ItemCategory::RawMaterial};
			container({materials, {.defName = "Berry", .category = assets::ItemCategory::Food, .minAmount = 5}});
			container({materials});
			for (const char* top : {"food", "crafting", "construction", "gathering", "hauling", "recreation"}) {
				forbid(kEveryone, top);
			}
			raiseGoals();

			// The bench takes four of the five Wood, and the last goes to one container, not to each that would have it.
			WorkTable table = history->table();
			EXPECT_EQ(
				openIn(table),
				(std::map<std::string, uint32_t>{
					{"food", 1}, {"foraging", 1}, {"crafting", 1}, {"woodworking", 1}, {"gathering", 3}, {"fell_trees", 3}, {"hauling", 2},
					{"stock", 1}, {"stock_materials", 1}, {"supply", 1}, {"supply_workbenches", 1}
				})
			);
			EXPECT_EQ(table.open, 7U);
			for (const WorkTable::Row& each : table.rows) {
				EXPECT_EQ(each.allowed, 0U);
			}

			// Two Wood are half of what the bench wants: the rest is a tree to cut, and nothing is left for a container.
			world.getComponent<ResourceStack>(wood)->quantity = 2;
			table = history->table();
			EXPECT_EQ(at(table, "supply_workbenches").open, 1U);
			EXPECT_EQ(at(table, "fell_trees").open, 4U);
			EXPECT_EQ(at(table, "stock").open, 0U);

			// Allowed one row of a group, she is allowed the group.
			setWorkPriority(world, library().workRows, ann, row("mine"), workPriorityOn());
			table = history->table();
			EXPECT_EQ(at(table, "gathering").allowed, 1U);
			EXPECT_EQ(at(table, "gathering").idle, 1U);
			EXPECT_EQ(at(table, "fell_trees").allowed, 0U);
			EXPECT_EQ(at(table, "fell_trees").idle, 0U);
		}

		// Of six, the first has found nothing to do and the last stands drafted with no order.
		TEST_F(WorkHistoryTest, OnlyAColonistWithNothingInHandIsIdle) {
			const EntityID idle = colonist();
			const EntityID walking = colonist();
			puts(walking, ChainEntryKind::Work, "cut_marked", "fell_trees");
			world.getComponent<Task>(walking)->state = TaskState::Moving;
			const EntityID sleeping = colonist();
			puts(sleeping, ChainEntryKind::Need, "human/sleep");
			world.getComponent<Task>(sleeping)->state = TaskState::Arrived;
			const EntityID waiting = colonist();
			world.getComponent<Task>(waiting)->reason = "Waiting for ground";
			const EntityID wandering = colonist();
			puts(wandering, ChainEntryKind::Idle, "common/wander");
			const EntityID drafted = colonist();
			world.addComponent<PlayerControlled>(drafted, PlayerControlled{});

			const WorkTable		  table = history->table();
			std::vector<EntityID> idlers;
			std::vector<EntityID> withoutWork;
			for (const WorkTable::Colonist& each : table.colonists) {
				if (each.idle) {
					idlers.push_back(each.entity);
				}
				if (each.noWork.has_value()) {
					EXPECT_EQ(*each.noWork, each.entity == drafted ? NoWorkReason::UnderControl : NoWorkReason::NothingOpen);
					withoutWork.push_back(each.entity);
				}
			}
			EXPECT_EQ(idlers, (std::vector{idle, drafted}));
			EXPECT_EQ(withoutWork, (std::vector{idle, wandering, drafted})) << "a wanderer's card says what he does, but he has no work";
			EXPECT_EQ(table.idle, 2U);
			EXPECT_EQ(at(table, "mine").allowed, 6U);
			EXPECT_EQ(at(table, "mine").idle, 2U);
		}

		TEST_F(WorkHistoryTest, ARowNobodyHasTouchedForTwoHoursSaysWhy) {
			const EntityID ann = colonist();
			puts(ann, ChainEntryKind::Need, "human/sleep");
			// Nobody allowed.
			knows(ann, "Rock", {20.0F, 0.0F});
			mark("mine", "Rock", {20.0F, 0.0F});
			forbid(kEveryone, "mine");
			// No axe, and no Wood for the bench.
			knows(ann, "Tree", {24.0F, 0.0F});
			mark("chop", "Tree", {24.0F, 0.0F});
			station();
			// No way to the bush.
			const PlaceKey bush = knows(ann, "Bush", {28.0F, 0.0F});
			mark("harvest", "Bush", {28.0F, 0.0F});
			world.getComponent<SourceReachMemo>(ann)->recordVerdict(bush, {}, 0);
			// A wall to come down once its door has.
			GoalTask wall;
			wall.type = GoalType::Deconstruct;
			wall.owner = GoalOwner::ConstructionGoalSystem;
			wall.destinationEntity = world.createEntity();
			wall.status = GoalStatus::Blocked;
			GoalTaskRegistry::Get().createGoal(std::move(wall));
			// A crate she could set up, were she not asleep.
			const EntityID crated = crate();
			raiseGoals();

			passMinutes(100);
			for (const WorkTable::Row& each : history->table().rows) {
				EXPECT_EQ(each.stalled.stall, WorkStall::None);
			}

			passMinutes(60);
			WorkTable table = history->table();
			EXPECT_EQ(at(table, "mine").stalled.stall, WorkStall::NobodyAllowed);
			EXPECT_EQ(at(table, "fell_trees").stalled.stall, WorkStall::Missing);
			EXPECT_EQ(at(table, "fell_trees").stalled.missing, (std::vector<MissingForWork>{{.tool = "Axe"}}));
			EXPECT_EQ(at(table, "woodworking").stalled.stall, WorkStall::Missing);
			EXPECT_EQ(at(table, "woodworking").stalled.missing, (std::vector<MissingForWork>{{.item = definitions.getDefNameId("Wood")}}));
			EXPECT_EQ(at(table, "foraging").stalled.stall, WorkStall::Unreachable);
			EXPECT_EQ(at(table, "deconstruct").stalled.stall, WorkStall::NotReady);
			EXPECT_EQ(at(table, "furniture_install").stalled.stall, WorkStall::EveryoneBusy);
			EXPECT_EQ(at(table, "construction").stalled.stall, WorkStall::EveryoneBusy) << "one of its two could be done";
			EXPECT_EQ(at(table, "gathering").stalled.stall, WorkStall::NobodyAllowed) << "the first of its two reasons";
			EXPECT_EQ(at(table, "hauling").stalled.stall, WorkStall::None) << "nothing open";

			// Awake with nothing to do, she was offered the crate or she can't get to it.
			puts(ann, ChainEntryKind::Idle, "common/wander");
			table = history->table();
			EXPECT_EQ(at(table, "furniture_install").stalled.stall, WorkStall::Unreachable);
			EXPECT_EQ(table.colonists.front().noWork, NoWorkReason::NothingAllowedWithinReach);
			EvaluatedOption offered;
			offered.chainGoalId = GoalTaskRegistry::Get().getGoalByDestination(crated)->id;
			offered.status = OptionStatus::NoSource;
			world.getComponent<DecisionTrace>(ann)->options = {offered};
			EXPECT_EQ(at(history->table(), "furniture_install").stalled.stall, WorkStall::Unreachable);
			world.getComponent<DecisionTrace>(ann)->options.front().status = OptionStatus::Available;
			EXPECT_EQ(at(history->table(), "furniture_install").stalled.stall, WorkStall::EveryoneBusy);

			// Drafted she decides nothing, so what she was not offered says nothing of her reach.
			world.getComponent<DecisionTrace>(ann)->options.clear();
			*world.getComponent<Task>(ann) = Task{};
			world.addComponent<PlayerControlled>(ann, PlayerControlled{});
			EXPECT_EQ(at(history->table(), "furniture_install").stalled.stall, WorkStall::EveryoneBusy);
			world.removeComponent<PlayerControlled>(ann);

			// Somebody takes it up: it moves, and the wait starts over when he leaves it.
			puts(ann, ChainEntryKind::Work, "place_packaged", "furniture_install");
			EXPECT_EQ(at(history->table(), "furniture_install").stalled.stall, WorkStall::None);
			passMinutes(1);
			puts(ann, ChainEntryKind::Need, "human/sleep");
			passMinutes(100);
			EXPECT_EQ(at(history->table(), "furniture_install").stalled.stall, WorkStall::None);
		}

		TEST_F(WorkHistoryTest, HoursAreSampledFromTheRowEachColonistIsOnAndForgottenWithTheConfig) {
			const EntityID ann = colonist();
			const EntityID bob = colonist();
			knows(ann, "Rock", {20.0F, 0.0F});
			mark("mine", "Rock", {20.0F, 0.0F});
			passMinutes(1);
			puts(ann, ChainEntryKind::Work, "cut_marked", "fell_trees");
			passMinutes(90);
			puts(bob, ChainEntryKind::Need, "human/enjoy_nature", "enjoy_nature");
			passMinutes(30);
			puts(ann, ChainEntryKind::Need, "human/sleep");
			passMinutes(60);

			const auto lastDone = [&](const WorkTable& table, std::size_t who, const char* rowId) {
				return table.colonists[who].lastDoneAt[row(rowId).index];
			};
			WorkTable	 table = history->table();
			const double now = simulationSeconds(world);
			EXPECT_NEAR(at(table, "fell_trees").hoursDone, 2.0F, 0.01F);
			EXPECT_NEAR(at(table, "gathering").hoursDone, 2.0F, 0.01F);
			EXPECT_NEAR(at(table, "recreation").hoursDone, 1.5F, 0.01F);
			EXPECT_EQ(at(table, "hauling").hoursDone, 0.0F);
			ASSERT_TRUE(lastDone(table, 0, "gathering").has_value());
			EXPECT_NEAR(now - *lastDone(table, 0, "gathering"), kSimulationSecondsPerGameHour, 1.0);
			EXPECT_FALSE(lastDone(table, 1, "fell_trees").has_value());
			EXPECT_EQ(at(table, "mine").openByHour, (std::vector<uint32_t>{1, 1, 1, 1})) << "at the landing and at each hour since";

			// A day on, none of hers was in the last one, and she still did it when she did.
			passMinutes(24 * 60);
			table = history->table();
			EXPECT_EQ(at(table, "fell_trees").hoursDone, 0.0F);
			EXPECT_NEAR(at(table, "enjoy_nature").hoursDone, 24.0F, 1.0F);
			EXPECT_TRUE(lastDone(table, 0, "fell_trees").has_value());
			world.getSystem<TimeSystem>().skipTime(10.0 * kSimulationSecondsPerGameDay);
			passMinutes(1);
			EXPECT_EQ(at(history->table(), "mine").openByHour.size(), WorkHistorySystem::kOpenHistoryHours);
			EXPECT_LT(at(history->table(), "enjoy_nature").hoursDone, 1.0F) << "nobody worked through a skipped clock";

			// The rows are those of the config replaced: all of it goes, and the task still under way was picked under it too.
			history->setEntries(&library());
			passMinutes(1);
			table = history->table();
			EXPECT_EQ(at(table, "enjoy_nature").hoursDone, 0.0F);
			EXPECT_EQ(at(table, "mine").openByHour, std::vector<uint32_t>{1});
			EXPECT_EQ(at(table, "mine").stalled.stall, WorkStall::None);
			EXPECT_FALSE(lastDone(table, 1, "enjoy_nature").has_value());
			EXPECT_FALSE(table.colonists[1].row.valid());
		}

		// What a count costs, in what it reads rather than in time: every goal once, and of the containers only those with
		// room to ask about for an item somebody could bring.
		TEST_F(WorkHistoryTest, ACountReadsEachGoalOnce) {
			const EntityID ann = colonist();
			for (int index = 0; index < 3000; ++index) {
				const glm::vec2 at(static_cast<float>(index % 60) * 2.0F, static_cast<float>(index / 60) * 2.0F);
				knows(ann, "Tree", at);
				mark("chop", "Tree", at);
			}
			for (const float x : {4.0F, 8.0F, 12.0F}) {
				knows(ann, "Wood", {x, -4.0F});
				pile("Wood", {x, -4.0F}, 10);
			}
			for (int index = 0; index < 40; ++index) {
				container({{.defName = "*", .category = assets::ItemCategory::RawMaterial, .maxAmount = 1}});
			}
			raiseGoals();

			const WorkTable table = history->table();
			EXPECT_EQ(table.reads.goals, 3040U);
			EXPECT_EQ(table.reads.storageContainers, 40U);
			EXPECT_EQ(table.reads.roomChecks, 30U) << "none once the thirty lying about are spoken for";
			EXPECT_EQ(table.reads.piles, 3U);
			EXPECT_EQ(at(table, "fell_trees").open, 3000U);
			EXPECT_EQ(at(table, "stock_materials").open, 30U);
		}

	} // namespace

} // namespace ecs::test
