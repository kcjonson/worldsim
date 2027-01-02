// The colony's side of the work table (WorkRowStats.h, WorkHistorySystem.h), over the shipped rows and goals raised by the
// goal systems themselves: what is open however the cells are set, who is idle, the hours put in, and why a row isn't
// moving. No decision runs: what a colonist is on, and what his last decision found, are written on him.

#include "WorkHistorySystem.h"

#include "ActionSystem.h"
#include "BuildGoalSystem.h"
#include "ChainClaims.h"
#include "ChainWiring.test.h"
#include "ColonyStock.h"
#include "CraftingGoalSystem.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "StripSystem.h"
#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../FieldSeed.test.h"
#include "../GoalTaskRegistry.h"
#include "../ItemCounts.test.h"
#include "../MarkRegistry.h"
#include "../ShippedConfig.test.h"
#include "../StorageChanges.h"
#include "../UniqueItems.h"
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
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/WorkQueue.h"

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <utility>
#include <vector>
#include <world/coordinates/WorldPointTestSupport.h>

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
				item("Axe", assets::ItemCategory::Tool, "Axe");
				harvestable("Tree", "chop", "Wood", "Axe");
				harvestable("Rock", "mine", "Stone", "");
				harvestable("Bush", "harvest", "Berry", "");
				assets::AssetDefinition box;
				box.defName = "Box";
				box.capabilities.storage = assets::StorageCapability{};
				definitions.registerTestDefinition(std::move(box));
				assets::RecipeDef stool;
				stool.defName = "Stool";
				stool.skillDefName = "Woodworking";
				stool.inputs = {{.defName = "Wood", .count = 4}};
				assets::RecipeRegistry::Get().registerTestRecipe(stool);

				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<StorageGoalSystem>();
				world.registerSystem<CraftingGoalSystem>();
				world.registerSystem<BuildGoalSystem>();
				world.registerSystem<ActionSystem>(testing::shippedActions());
				history = &world.registerSystem<WorkHistorySystem>();
				history->setEntries(&library());
			}

			void TearDown() override {
				marks.clear();
				GoalTaskRegistry::Get().clear();
				assets::RecipeRegistry::Get().clear();
				definitions.clearDefinitions();
			}

			void item(const char* name, assets::ItemCategory category, const char* tool = "") {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.label = name;
				definition.category = category;
				definition.itemProperties = assets::ItemProperties{};
				definition.itemProperties->stackSize = category == assets::ItemCategory::Tool ? 1 : 100;
				definition.toolType = tool;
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
				findsNothing(entity);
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

			/// One for Wood that `who` has seen, which is what makes its stock the colony's.
			EntityID containerOfWood(EntityID who, uint32_t quantity, StorageRule rule) {
				const EntityID entity = container({std::move(rule)});
				setPosition(world, entity, fromLanding(0.0F, 14.0F));
				world.addComponent<Appearance>(entity, Appearance{"Box"});
				addItem(*world.getComponent<Inventory>(entity), "Wood", quantity);
				knows(who, "Box", {0.0F, 14.0F});
				return entity;
			}

			/// A blueprint waiting on four Wood, with its goals as ConstructionSystem raises them, its supply held as it holds it
			/// while the ground is cleared. The supply goal's id.
			uint64_t heldSite() {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, fromLanding(30.0F, 30.0F));
				world.addComponent<StructureBlueprint>(entity, StructureBlueprint{.required = {{"Wood", 4U}}});
				GoalTask build;
				build.type = GoalType::Build;
				build.owner = GoalOwner::ConstructionGoalSystem;
				build.destinationEntity = entity;
				build.destinationPosition = fromLanding(30.0F, 30.0F);
				build.acceptedDefNameIds = {wood()};
				build.status = GoalStatus::Blocked;
				GoalTask haul = build;
				haul.type = GoalType::Haul;
				haul.parentGoalId = GoalTaskRegistry::Get().createGoal(std::move(build));
				return GoalTaskRegistry::Get().createGoal(std::move(haul));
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

			/// Put `who` on `chain` under `rowId`, holding `units` of `thing` for `destination`.
			void carries(EntityID who, const char* chain, const char* rowId, const char* thing, uint32_t units, EntityID destination) {
				puts(who, ChainEntryKind::Work, chain, rowId);
				Task&		   task = *world.getComponent<Task>(who);
				const uint32_t held = definitions.getDefNameId(thing);
				task.chain.goal.item = held;
				ASSERT_TRUE(task.claims.push(Claim::inbound(destination, held, units)));
				ASSERT_TRUE(task.claims.push(Claim::inFlight(goalOf(destination), held, units)));
			}

			/// `who` decides, with the rows he has forbidden now, and is offered nothing.
			void findsNothing(EntityID who) {
				DecisionTrace& trace = *world.getComponent<DecisionTrace>(who);
				trace.clear();
				trace.rowsOff = forbiddenWorkRows(world, who);
			}

			/// What `who` made of `goalId`, as the only option of his last decision.
			void lastFound(EntityID who, uint64_t goalId, OptionStatus status, uint32_t brings = 0, std::optional<world::WorldPoint> at = {}) {
				EvaluatedOption option;
				option.chainGoalId = goalId;
				option.chainItem = brings;
				option.status = status;
				option.targetPosition = at;
				findsNothing(who);
				world.getComponent<DecisionTrace>(who)->options = {option};
			}

			[[nodiscard]] static uint64_t goalOf(EntityID destination) { return GoalTaskRegistry::Get().getGoalByDestination(destination)->id; }
			static void					  setStatus(uint64_t goalId, GoalStatus status) {
				  GoalTaskRegistry::Get().updateGoal(goalId, [status](GoalTask& goal) { goal.status = status; });
			}
			[[nodiscard]] uint32_t wood() const { return definitions.getDefNameId("Wood"); }

			/// Why a row isn't moving, asked now, without the two hours' wait.
			WorkStallReason why(const char* rowId) {
				const OpenWorkCount count = countOpenWork(world, library());
				return WorkStalls(world, library(), count).of(row(rowId));
			}

			void forbid(EntityID column, const char* rowId) { setWorkPriority(world, library().workRows, column, row(rowId), kWorkForbidden); }

			/// The storage containers there is Wood to bring to, in the order counted, which is the order they were made in.
			std::vector<EntityID> stockedWithWood() {
				std::vector<EntityID> containers;
				for (const OpenWork& work : countOpenWork(world, library()).work) {
					if (work.row == row("stock_materials")) {
						containers.push_back(GoalTaskRegistry::Get().getGoal(work.rootGoalId)->destinationEntity);
					}
				}
				return containers;
			}

			/// Runs the goal systems over one pass of theirs, a game minute.
			void raiseGoals() {
				for (std::uint32_t update = 0; update < StorageGoalSystem::kPassUpdates; ++update) {
					world.update(ticks::kSeconds);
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

		/// A goal's waits, each as "8 Wood, Unseen".
		std::vector<std::string> said(const RefillWaits& waits, uint64_t goal) {
			std::vector<std::string> lines;
			if (const auto found = waits.find(goal); found != waits.end()) {
				for (const RefillWait& wait : found->second) {
					std::string reason = "no known source";
					if (wait.reason.has_value()) {
						switch (wait.reason->stall) {
							case WorkStall::NobodyAllowed: reason = "nobody allowed"; break;
							case WorkStall::Unseen: reason = "unseen"; break;
							case WorkStall::NoRoom: reason = "no room"; break;
							case WorkStall::Unreachable: reason = "unreachable"; break;
							case WorkStall::Missing: reason = "no " + wait.reason->missing.front().tool; break;
							case WorkStall::EveryoneBusy: reason = "everyone busy"; break;
							default: reason = "another"; break;
						}
					}
					const std::string of = wait.category != assets::ItemCategory::None ? assets::itemCategoryLabel(wait.category)
																					   : assets::AssetRegistry::Get().getDefName(wait.item);
					lines.push_back(std::to_string(wait.units) + " " + of + ", " + reason);
				}
			}
			return lines;
		}
		using Said = std::vector<std::string>;

		// What a short container waits on is told by the goal that would bring it, for each container as if it were the only one.
		TEST_F(WorkHistoryTest, AShortContainersWaitsAreThoseOfWhatWouldBringItsGoods) {
			const EntityID	  feller = colonist();
			const EntityID	  hauler = colonist();
			const StorageRule eight{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 8};
			const EntityID	  first = container({eight});
			const EntityID	  second = container({eight});
			container({{.defName = "Wood", .category = assets::ItemCategory::RawMaterial}, {.defName = "*", .category = assets::ItemCategory::Food}});
			forbid(feller, "hauling");
			forbid(hauler, "gathering");
			findsNothing(feller);
			findsNothing(hauler);
			ClaimIndex claims;
			const auto waits = [&] {
				claims.rebuild(world);
				return history->refillWaits(claims);
			};
			raiseGoals();

			auto now = waits();
			ASSERT_EQ(now.size(), 2U) << "none for the one with no minimum";
			for (const EntityID each : {first, second}) {
				EXPECT_EQ(said(now, goalOf(each)), Said{"8 Wood, no known source"});
			}

			knows(feller, "Wood", {4.0F, 0.0F});
			const EntityID lying = pile("Wood", {4.0F, 0.0F}, 8);
			knows(feller, "Tree", {20.0F, 0.0F});
			raiseGoals();
			now = waits();
			ASSERT_EQ(now.size(), 2U) << "what lies there is all either lacks, so nothing is to be cut";
			EXPECT_EQ(said(now, goalOf(first)), Said{"8 Wood, unseen"});
			EXPECT_EQ(said(now, goalOf(second)), Said{"8 Wood, unseen"});

			world.getComponent<ResourceStack>(lying)->quantity = 5;
			now = waits();
			ASSERT_EQ(now.size(), 4U) << "three more are to be cut for each";
			const uint64_t cut = GoalTaskRegistry::Get().getChildGoals(goalOf(first)).front()->id;
			EXPECT_EQ(said(now, cut), Said{"3 Wood, no Axe"});
			EXPECT_EQ(said(now, goalOf(first)), Said{"8 Wood, unseen"});

			forbid(hauler, "hauling");
			EXPECT_EQ(said(waits(), goalOf(first)), Said{"8 Wood, nobody allowed"});
			setStatus(goalOf(second), GoalStatus::NowhereToStand);
			now = waits();
			EXPECT_EQ(now.size(), 3U) << "its cut has none";
			EXPECT_EQ(said(now, goalOf(second)), Said{"8 Wood, unreachable"});
		}

		// A short container is filled from any other, whatever their levels, and what one is told of the stock leaves it whole for
		// the next.
		TEST_F(WorkHistoryTest, ShortContainersEachWaitOnTheSameStoredGoods) {
			const EntityID ann = colonist();
			containerOfWood(ann, 8, {.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High});
			const StorageRule eight{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 8};
			const EntityID	  first = container({eight});
			const EntityID	  second = container({eight});
			raiseGoals();
			forbid(ann, "hauling");
			ClaimIndex claims;
			claims.rebuild(world);
			const auto waits = history->refillWaits(claims);
			EXPECT_EQ(said(waits, goalOf(first)), Said{"8 Wood, nobody allowed"});
			EXPECT_EQ(said(waits, goalOf(second)), Said{"8 Wood, nobody allowed"});
		}

		// Goods held through a break are on their way: out of the shortage, and no reason for what is left of it.
		TEST_F(WorkHistoryTest, GoodsInHandAreNoPartOfWhatAShortContainerWaitsOn) {
			const EntityID holder = colonist();
			const EntityID ann = colonist();
			const EntityID box = container({{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 8}});
			raiseGoals();
			SuspendedWork kept;
			kept.instanceId = GoalTaskRegistry::Get().allocateClaimSeq();
			kept.claimSeq = kept.instanceId;
			kept.rootGoalId = goalOf(box);
			kept.goalId = goalOf(box);
			kept.itemDefNameId = wood();
			kept.row = row("fell_trees");
			ASSERT_TRUE(kept.claims.push(Claim::inbound(box, wood(), 5)));
			ASSERT_TRUE(kept.claims.push(Claim::inFlight(goalOf(box), wood(), 5)));
			world.getComponent<Task>(holder)->load = {kept};
			addItem(*world.getComponent<Inventory>(holder), "Wood", 5);
			ClaimIndex claims;
			const auto waits = [&] {
				claims.rebuild(world);
				return said(history->refillWaits(claims), goalOf(box));
			};
			EXPECT_EQ(waits(), Said{"3 Wood, no known source"});

			knows(ann, "Wood", {4.0F, 0.0F});
			pile("Wood", {4.0F, 0.0F}, 8);
			forbid(ann, "hauling");
			EXPECT_EQ(waits(), Said{"3 Wood, unseen"});
		}

		// What a colonist has set out for is on its way before he lifts it: no part of the shortage, of the stock that would make
		// it up, or of the room there is.
		TEST_F(WorkHistoryTest, GoodsAColonistHasSetOutForAreNotThereToBeBroughtAgain) {
			const EntityID ann = colonist();
			knows(ann, "Tree", {20.0F, 0.0F});
			const PlaceKey lying = knows(ann, "Wood", {4.0F, 0.0F});
			const EntityID logs = pile("Wood", {4.0F, 0.0F}, 30);
			const EntityID store = containerOfWood(ann, 0, {.defName = "Wood", .category = assets::ItemCategory::RawMaterial});
			const EntityID box = container({{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 60}});
			raiseGoals();
			const uint64_t cut = GoalTaskRegistry::Get().getChildGoals(goalOf(box)).front()->id;
			const auto	   setsOutFor = [&](const Claim& share) {
				carries(ann, "haul_from_pile", "stock_materials", "Wood", share.quantity(), box);
				ASSERT_TRUE(world.getComponent<Task>(ann)->claims.push(share));
			};
			const auto keeps = [&](uint32_t minimum) { world.getComponent<StorageConfiguration>(box)->rules.front().minAmount = minimum; };
			ClaimIndex claims;
			const auto expectWaits = [&](const Said& hauled, const Said& toCut, const char* when) {
				claims.rebuild(world);
				const auto waits = history->refillWaits(claims);
				EXPECT_EQ(said(waits, goalOf(box)), hauled) << when;
				EXPECT_EQ(said(waits, cut), toCut) << when;
			};

			setsOutFor(Claim::sourceQuantity(lying, wood(), 30));
			expectWaits({}, {"30 Wood, no Axe"}, "all of the pile");
			world.getComponent<Task>(ann)->navState = NavState::CantFindWayTo;
			expectWaits({"60 Wood, everyone busy"}, {"30 Wood, no Axe"}, "no way to it, so it is left to the others");

			keeps(100);
			world.getComponent<ResourceStack>(logs)->quantity = 64;
			setsOutFor(Claim::sourceQuantity(lying, wood(), 30));
			expectWaits({"70 Wood, everyone busy"}, {"36 Wood, no Axe"}, "some of the pile");

			// One slot, a stack of a hundred.
			keeps(150);
			Inventory&	   inside = *world.getComponent<Inventory>(box);
			const uint32_t slots = std::exchange(inside.maxCapacity, 1U);
			world.getComponent<ResourceStack>(logs)->quantity = 200;
			setsOutFor(Claim::sourceQuantity(lying, wood(), 100));
			expectWaits({"50 Wood, no room"}, {}, "all it has room for");
			ClaimList& felling = world.getComponent<Task>(ann)->claims;
			felling.clear();
			ASSERT_TRUE(felling.push(Claim::inFlight(goalOf(box), wood(), 100)));
			expectWaits({"50 Wood, no room"}, {}, "a cut's yield fills it too");
			inside.maxCapacity = slots;

			keeps(100);
			world.destroyEntity(logs);
			world.getComponent<Memory>(ann)->forgetWorldEntity(kLanding + glm::vec2{4.0F, 0.0F}, wood());
			addItem(*world.getComponent<Inventory>(store), "Wood", 64);
			setsOutFor(Claim::sourceQuantity(store, wood(), 30));
			expectWaits({"70 Wood, everyone busy"}, {"36 Wood, no Axe"}, "some of what another container holds");
		}

		// Each item has its own reason, those there are first.
		TEST_F(WorkHistoryTest, AContainerShortOfSeveralItemsWaitsOnEachForItsOwnReason) {
			item("Stone", assets::ItemCategory::RawMaterial);
			const EntityID ann = colonist();
			const EntityID box = container(
				{{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 3},
				 {.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 8}}
			);
			raiseGoals();
			ClaimIndex claims;
			const auto wait = [&] {
				claims.rebuild(world);
				return said(history->refillWaits(claims), goalOf(box));
			};
			EXPECT_EQ(wait(), (Said{"3 Stone, no known source", "8 Wood, no known source"}));

			// Its one slot is part of a stack of Wood: none for Stone, and room yet for Wood.
			Inventory&	   inside = *world.getComponent<Inventory>(box);
			const uint32_t slots = std::exchange(inside.maxCapacity, 1U);
			addItem(inside, "Wood", 2);
			EXPECT_EQ(wait(), (Said{"3 Stone, no room", "6 Wood, no known source"}));
			knows(ann, "Stone", {6.0F, 0.0F});
			EXPECT_EQ(wait(), (Said{"3 Stone, no room", "6 Wood, no known source"})) << "whatever there is of it";
			knows(ann, "Wood", {4.0F, 0.0F});
			pile("Wood", {4.0F, 0.0F}, 8);
			forbid(ann, "hauling");
			EXPECT_EQ(wait(), (Said{"6 Wood, nobody allowed", "3 Stone, no room"}));
			inside.maxCapacity = slots;
			EXPECT_EQ(wait(), (Said{"3 Stone, nobody allowed", "6 Wood, nobody allowed"}));
		}

		// A pile gone from where somebody remembers it is one piece of work until a colonist has emptied it or seen it gone, and
		// none from then on, though whoever remembers it still believes in it (WOR-1674).
		TEST_F(WorkHistoryTest, APileAColonistKnowsIsGoneIsNoWork) {
			const EntityID ann = colonist();
			const EntityID bob = colonist();
			const EntityID box = container({{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 8}});
			forbid(ann, "hauling");
			knows(ann, "Wood", {4.0F, 0.0F});
			const EntityID lying = pile("Wood", {4.0F, 0.0F}, 8);
			raiseGoals();
			const auto open = [&] { return at(history->table(), "stock_materials").open; };
			const auto waits = [&] {
				ClaimIndex claims;
				claims.rebuild(world);
				return said(history->refillWaits(claims), goalOf(box));
			};
			EXPECT_EQ(open(), 1U);
			EXPECT_EQ(waits(), Said{"8 Wood, unseen"});

			world.destroyEntity(lying);
			EXPECT_EQ(open(), 1U) << "gone, and the colony hasn't seen that yet";
			forgetGone(world, *world.getComponent<Memory>(bob), fromLanding(4.0F, 0.0F), wood());
			EXPECT_EQ(open(), 0U);
			EXPECT_EQ(waits(), Said{"8 Wood, no known source"});
			raiseGoals();
			EXPECT_EQ(GoalTaskRegistry::Get().getGoal(goalOf(box))->status, GoalStatus::Available) << "whoever believes in it goes to look";

			pile("Wood", {4.0F, 0.0F}, 8);
			EXPECT_EQ(open(), 1U) << "a new pile there is work";
		}

		// A category's minimum is one wait for all of it, known or not, whichever of its items would do.
		TEST_F(WorkHistoryTest, AContainerWithACategorysMinimumWaitsOnWhatThereIsOfIt) {
			const EntityID ann = colonist();
			const EntityID box = container({{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 8}});
			raiseGoals();
			forbid(ann, "hauling");
			ClaimIndex claims;
			claims.rebuild(world);
			EXPECT_EQ(said(history->refillWaits(claims), goalOf(box)), Said{"8 Raw Materials, no known source"});
			knows(ann, "Wood", {4.0F, 0.0F});
			EXPECT_EQ(said(history->refillWaits(claims), goalOf(box)), Said{"8 Raw Materials, nobody allowed"});
			item("Stone", assets::ItemCategory::RawMaterial);
			knows(ann, "Stone", {6.0F, 0.0F});
			EXPECT_EQ(said(history->refillWaits(claims), goalOf(box)), Said{"8 Raw Materials, nobody allowed"});

			// Beside the category's own, an item's.
			world.getComponent<StorageConfiguration>(box)->setRule(
				{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 5}
			);
			raiseGoals();
			EXPECT_EQ(said(history->refillWaits(claims), goalOf(box)), (Said{"5 Stone, nobody allowed", "8 Raw Materials, nobody allowed"}));
		}

		// Goods of one item leave less of the category's total for the rest, and one cut stands for all that would fill it.
		TEST_F(WorkHistoryTest, ACategorysTotalIsOneTallyAcrossItsItems) {
			const EntityID ann = colonist();
			item("Stone", assets::ItemCategory::RawMaterial);
			knows(ann, "Wood", {4.0F, 0.0F});
			pile("Wood", {4.0F, 0.0F}, 8);
			knows(ann, "Stone", {6.0F, 0.0F});
			const EntityID stones = pile("Stone", {6.0F, 0.0F}, 8);
			const EntityID box = container({{.defName = "*", .category = assets::ItemCategory::RawMaterial, .maxAmount = 8}});
			raiseGoals();
			EXPECT_EQ(at(history->table(), "stock_materials").open, 1U) << "eight of either is all it takes";

			world.getComponent<StorageConfiguration>(box)->setRule(
				{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 12, .maxAmount = 12}
			);
			raiseGoals();
			EXPECT_EQ(at(history->table(), "stock_materials").open, 2U) << "it takes both to make twelve";

			world.getComponent<ResourceStack>(stones)->quantity = 1;
			knows(ann, "Tree", {20.0F, 0.0F});
			knows(ann, "Rock", {24.0F, 0.0F});
			addItem(world, *world.getComponent<Inventory>(ann), "Axe", 1);
			raiseGoals();
			using Open = std::pair<uint32_t, uint32_t>;
			const auto minedAndFelled = [&] {
				const WorkTable table = history->table();
				return Open{at(table, "mine").open, at(table, "fell_trees").open};
			};
			EXPECT_EQ(minedAndFelled(), Open(1U, 0U)) << "three short, and one cut open for them, the first by name";
			forbid(ann, "mine");
			EXPECT_EQ(minedAndFelled(), Open(0U, 1U)) << "nobody may mine, and she may fell";
			forbid(ann, "fell_trees");
			EXPECT_EQ(minedAndFelled(), Open(1U, 0U)) << "she may do neither";
		}

		// A cut for what an item is short of stands for the rest of its category only where somebody could do it, or it is all
		// the category is short of.
		TEST_F(WorkHistoryTest, AnItemsOwnCutLeavesTheRestOfItsCategoryToAnother) {
			const EntityID ann = colonist();
			item("Stone", assets::ItemCategory::RawMaterial);
			knows(ann, "Tree", {20.0F, 0.0F});
			knows(ann, "Rock", {24.0F, 0.0F});
			const StorageRule category{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10};
			const EntityID	  box = container({{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 2}, category});
			forbid(ann, "mine");
			raiseGoals();
			using Open = std::pair<uint32_t, uint32_t>;
			const auto minedAndFelled = [&] {
				const WorkTable table = history->table();
				return Open{at(table, "mine").open, at(table, "fell_trees").open};
			};
			EXPECT_EQ(minedAndFelled(), Open(1U, 1U)) << "no axe for the two Wood, and mining would bring the other eight";

			world.getComponent<StorageConfiguration>(box)->setRule(
				{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
			);
			raiseGoals();
			EXPECT_EQ(minedAndFelled(), Open(0U, 1U)) << "the Wood is all it is short of";

			world.getComponent<StorageConfiguration>(box)->setRule(
				{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 2}
			);
			addItem(world, *world.getComponent<Inventory>(ann), "Axe", 1);
			raiseGoals();
			EXPECT_EQ(minedAndFelled(), Open(0U, 1U)) << "with an axe she can fell for all ten";

			world.getComponent<StorageConfiguration>(box)->setRule(
				{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 2, .maxAmount = 2}
			);
			raiseGoals();
			EXPECT_EQ(minedAndFelled(), Open(1U, 1U)) << "it takes no more than two Wood";
		}

		// What only a category is short of goes to the row of somebody allowed it who could do it: not to one that he who has
		// the tool is forbidden, and he who is allowed it has no tool for.
		TEST_F(WorkHistoryTest, ACategorysCutIsOneSomebodyAllowedCouldDo) {
			const EntityID ann = colonist();
			const EntityID bob = colonist();
			item("Stone", assets::ItemCategory::RawMaterial);
			item("Pick", assets::ItemCategory::Tool, "Pick");
			harvestable("Boulder", "mine", "Stone", "Pick");
			for (const EntityID who : {ann, bob}) {
				knows(who, "Tree", {20.0F, 0.0F});
				knows(who, "Boulder", {24.0F, 0.0F});
			}
			addItem(world, *world.getComponent<Inventory>(ann), "Axe", 1);
			addItem(world, *world.getComponent<Inventory>(bob), "Pick", 1);
			forbid(bob, "mine");
			container({{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}});
			raiseGoals();
			const WorkTable table = history->table();
			EXPECT_EQ(at(table, "fell_trees").open, 1U);
			EXPECT_EQ(at(table, "mine").open, 0U) << "the first by name";
		}

		// Nor to one whose only colonist with the tool, or needing none, has seen nothing to cut.
		TEST_F(WorkHistoryTest, ACategorysCutIsOfSomethingItsCutterHasSeen) {
			const EntityID ann = colonist();
			const EntityID bob = colonist();
			item("Stone", assets::ItemCategory::RawMaterial);
			knows(bob, "Rock", {24.0F, 0.0F});
			knows(bob, "Tree", {20.0F, 0.0F});
			addItem(world, *world.getComponent<Inventory>(bob), "Axe", 1);
			forbid(bob, "mine");
			container({{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}});
			raiseGoals();
			EXPECT_EQ(at(history->table(), "fell_trees").open, 1U);
			EXPECT_EQ(at(history->table(), "mine").open, 0U) << "she may mine, and knows no rock";
			knows(ann, "Rock", {24.0F, 0.0F});
			EXPECT_EQ(at(history->table(), "mine").open, 1U) << "now she does, and it is the first by name";
		}

		// What the items' own minimums take of a category leaves less for one of their cuts to bring.
		TEST_F(WorkHistoryTest, AnItemUnderItsMaximumMayBringTheRestOfItsCategory) {
			const EntityID ann = colonist();
			item("Stone", assets::ItemCategory::RawMaterial);
			item("Clay", assets::ItemCategory::RawMaterial);
			harvestable("ClayBank", "dig", "Clay", "");
			knows(ann, "Tree", {20.0F, 0.0F});
			knows(ann, "Rock", {24.0F, 0.0F});
			knows(ann, "ClayBank", {28.0F, 0.0F});
			addItem(world, *world.getComponent<Inventory>(ann), "Axe", 1);
			const auto kept = [](const char* name, uint32_t most) {
				return StorageRule{.defName = name, .category = assets::ItemCategory::RawMaterial, .minAmount = 2, .maxAmount = most};
			};
			const EntityID box =
				container({kept("Wood", 8), kept("Stone", 8), {.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}});
			const auto cuts = [&] {
				return std::ranges::count_if(countOpenWork(world, library()).work, [](const OpenWork& work) { return work.source != 0; });
			};
			raiseGoals();
			EXPECT_EQ(cuts(), 2) << "two of each, and six more of either";
			for (const char* name : {"Wood", "Stone"}) {
				world.getComponent<StorageConfiguration>(box)->setRule(kept(name, 7));
			}
			raiseGoals();
			EXPECT_EQ(cuts(), 3) << "neither may bring six more";
		}

		// The goods a goal lists for a category come in the order their ids do, which isn't the same on every machine. Which of
		// them is the work goes by name.
		TEST_F(WorkHistoryTest, GoodsPulledForACategoryAreCountedByName) {
			const EntityID ann = colonist();
			item("Stone", assets::ItemCategory::RawMaterial);
			const uint32_t stone = definitions.getDefNameId("Stone");
			ASSERT_LT(wood(), stone);
			const EntityID giver = containerOfWood(
				ann, 5, {.defName = "*", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Low}
			);
			addItem(*world.getComponent<Inventory>(giver), "Stone", 5);
			const EntityID taker = container({{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 3, .maxAmount = 3}});
			raiseGoals();
			ASSERT_EQ(GoalTaskRegistry::Get().getGoal(goalOf(taker))->acceptedDefNameIds, (std::vector{wood(), stone}));
			std::vector<uint32_t> brought;
			for (const OpenWork& work : countOpenWork(world, library()).work) {
				if (work.rootGoalId == goalOf(taker)) {
					brought.push_back(work.item);
				}
			}
			EXPECT_EQ(brought, std::vector{stone});
		}

		// Any of a category's goods would do, so what it waits on is the one nearest to being brought, whichever comes first.
		TEST_F(WorkHistoryTest, ACategoryWaitsForTheReasonOfItsNearestGoods) {
			const EntityID ann = colonist();
			item("Stone", assets::ItemCategory::RawMaterial);
			const PlaceKey stones = knows(ann, "Stone", {6.0F, 0.0F});
			const PlaceKey logs = knows(ann, "Wood", {4.0F, 0.0F});
			pile("Stone", {6.0F, 0.0F}, 8);
			pile("Wood", {4.0F, 0.0F}, 8);
			const EntityID taker = container({{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 8}});
			raiseGoals();
			puts(ann, ChainEntryKind::Need, "human/sleep");
			const auto waits = [&] {
				ClaimIndex claims;
				claims.rebuild(world);
				return said(history->refillWaits(claims), goalOf(taker));
			};
			SourceReachMemo& reach = *world.getComponent<SourceReachMemo>(ann);
			reach.recordVerdict(stones, {}, 0);
			EXPECT_EQ(waits(), Said{"8 Raw Materials, everyone busy"}) << "the Wood she can get to";
			reach = SourceReachMemo{};
			reach.recordVerdict(logs, {}, 0);
			EXPECT_EQ(waits(), Said{"8 Raw Materials, everyone busy"}) << "the Stone";
			reach.recordVerdict(stones, {}, 0);
			EXPECT_EQ(waits(), Said{"8 Raw Materials, unreachable"});
			world.getComponent<Memory>(ann)->forgetWorldEntity(kLanding + glm::vec2{6.0F, 0.0F}, definitions.getDefNameId("Stone"));
			const EntityID bob = colonist();
			knows(bob, "Stone", {6.0F, 0.0F});
			forbid(bob, "hauling");
			EXPECT_EQ(waits(), Said{"8 Raw Materials, unreachable"}) << "nearer than Stone she has never seen";
		}

		// Twelve things over a minimum of ten are two to take, whichever item they are of.
		TEST_F(WorkHistoryTest, AStorageContainerGivesNoMoreThanStandsAboveItsCategorysMinimum) {
			const EntityID ann = colonist();
			item("Stone", assets::ItemCategory::RawMaterial);
			const EntityID giver = containerOfWood(
				ann, 6, {.defName = "*", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Low, .minAmount = 10}
			);
			addItem(*world.getComponent<Inventory>(giver), "Stone", 6);
			const EntityID taker = container({
				{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High},
				{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High},
			});
			raiseGoals();
			EXPECT_EQ(stockedWithWood(), std::vector{taker}) << "two of the one, and none are left to take of the other";
		}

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

			// Two of six in a box do instead of the tree. The rest stay there: a rule for the whole category pulls nothing.
			containerOfWood(ann, 6, {.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Low});
			table = history->table();
			EXPECT_EQ(at(table, "supply_workbenches").open, 1U);
			EXPECT_EQ(at(table, "fell_trees").open, 3U);
			EXPECT_EQ(at(table, "stock").open, 0U);

			// Allowed one row of a group, she is allowed the group.
			setWorkPriority(world, library().workRows, ann, row("mine"), workPriorityOn());
			table = history->table();
			EXPECT_EQ(at(table, "gathering").allowed, 1U);
			EXPECT_EQ(at(table, "gathering").idle, 1U);
			EXPECT_EQ(at(table, "fell_trees").allowed, 0U);
			EXPECT_EQ(at(table, "fell_trees").idle, 0U);
		}

		// Without it the table says there is no work on a field that colonists are needed for.
		TEST_F(WorkHistoryTest, AFieldToTillIsOnePieceOfWorkUnderPlant) {
			auto&	 goals = GoalTaskRegistry::Get();
			GoalTask field;
			field.type = GoalType::Field;
			field.owner = GoalOwner::ConstructionGoalSystem;
			field.destinationEntity = world.createEntity();
			field.destinationPosition = kLanding;
			field.status = GoalStatus::Blocked;
			GoalTask till;
			till.type = GoalType::Till;
			till.owner = GoalOwner::StripSystem;
			till.destinationEntity = field.destinationEntity;
			till.destinationPosition = kLanding;
			till.status = GoalStatus::Available;
			till.parentGoalId = goals.createGoal(std::move(field));
			goals.createGoal(std::move(till));
			EXPECT_EQ(openIn(history->table()), (std::map<std::string, uint32_t>{{"food", 1}, {"farming", 1}, {"plant", 1}}));
		}

		// Without it the table says there is no work while a field waits for its first seed.
		TEST_F(WorkHistoryTest, AFieldShortOfSeedIsOnePieceOfWorkUnderForaging) {
			fields::FieldStore				store{fields::test::kRules};
			fields::WorkedGround			worked;
			const fields::FieldStore::Added added =
				store.add(construction::test::landingFrame(), {{0, 0}, {10'000, 0}, {10'000, 8000}, {0, 8000}}, 0); // wants 40
			ASSERT_EQ(added.refusal, "");
			ASSERT_EQ(store.setCrop(added.id, defineCrop()), "");
			store.setEntity(added.id, world.createEntity());
			world.registerSystem<StripSystem>().setFields(&store, &worked);
			auto&	 goals = GoalTaskRegistry::Get();
			GoalTask field;
			field.type = GoalType::Field;
			field.owner = GoalOwner::ConstructionGoalSystem;
			field.destinationEntity = store.get(added.id)->entity;
			field.destinationPosition = kLanding;
			field.status = GoalStatus::Blocked;
			GoalTask seed;
			seed.type = GoalType::Seed;
			seed.owner = GoalOwner::ConstructionGoalSystem;
			seed.destinationEntity = field.destinationEntity;
			seed.destinationPosition = kLanding;
			seed.acceptedDefNameIds = {definitions.getDefNameId(kSeed)};
			seed.yieldDefNameId = definitions.getDefNameId(kSeed);
			seed.status = GoalStatus::Available;
			seed.parentGoalId = goals.createGoal(std::move(field));
			goals.createGoal(std::move(seed));

			const EntityID ann = colonist();
			EXPECT_TRUE(openIn(history->table()).empty()) << "nobody knows a plant that gives it";
			knows(ann, kCrop, {20.0F, 0.0F});
			EXPECT_EQ(openIn(history->table()), (std::map<std::string, uint32_t>{{"food", 1}, {"foraging", 1}}));
			const EntityID lying = pile(kSeed, {5.0F, -5.0F}, 39);
			knows(ann, kSeed, {5.0F, -5.0F});
			EXPECT_TRUE(openIn(history->table()).contains("foraging")) << "one short";
			world.getComponent<ResourceStack>(lying)->quantity = 40;
			EXPECT_FALSE(openIn(history->table()).contains("foraging")) << "enough lies about";

			world.getComponent<ResourceStack>(lying)->quantity = 35;
			EXPECT_TRUE(openIn(history->table()).contains("foraging"));
			GoalTask haul;
			haul.type = GoalType::Haul;
			haul.owner = GoalOwner::StorageGoalSystem;
			haul.destinationEntity = container({});
			const EntityID box = haul.destinationEntity;
			haul.destinationPosition = kLanding;
			const uint64_t toStorage = goals.createGoal(std::move(haul));
			Task&		   task = *world.getComponent<Task>(ann);
			ASSERT_TRUE(task.claims.push(Claim::inbound(box, definitions.getDefNameId(kSeed), 5)));
			ASSERT_TRUE(task.claims.push(Claim::inFlight(toStorage, definitions.getDefNameId(kSeed), 5)));
			EXPECT_FALSE(openIn(history->table()).contains("foraging")) << "five more on their way to storage";
			task.claims.clear();
			EXPECT_TRUE(openIn(history->table()).contains("foraging"));
			const uint64_t fieldGoal = goals.getGoalsOfType(GoalType::Field).front()->id;
			ASSERT_TRUE(task.claims.push(Claim::inbound(store.get(added.id)->entity, definitions.getDefNameId(kSeed), 5)));
			ASSERT_TRUE(task.claims.push(Claim::inFlight(fieldGoal, definitions.getDefNameId(kSeed), 5)));
			EXPECT_FALSE(openIn(history->table()).contains("foraging")) << "the other five in a sower's hands";
		}

		// A feller carrying in what he cut is still on the one cut, whether it is for a bench or a container's minimum; what a
		// hauler holds is the haul's. Either way it comes off what is wanted.
		TEST_F(WorkHistoryTest, GoodsInHandAreTheWorkOfWhoeverHoldsThem) {
			using Open = std::map<std::string, uint32_t>;
			const EntityID ann = colonist();
			knows(ann, "Tree", {20.0F, 0.0F});
			const EntityID bench = station();
			raiseGoals();
			const auto felling = [](uint32_t trees) { return Open{{"crafting", 1}, {"woodworking", 1}, {"gathering", trees}, {"fell_trees", trees}}; };
			const auto withHaul = [](Open open) {
				open.insert({{"hauling", 1}, {"supply", 1}, {"supply_workbenches", 1}});
				return open;
			};
			for (const uint32_t units : {3U, 4U}) {
				carries(ann, "cut_and_carry_in", "fell_trees", "Wood", units, bench);
				EXPECT_EQ(openIn(history->table()), felling(1)) << units;
			}
			carries(ann, "carry_in", "supply_workbenches", "Wood", 3, bench);
			EXPECT_EQ(openIn(history->table()), withHaul(felling(1)));
			carries(ann, "carry_in", "supply_workbenches", "Wood", 4, bench);
			EXPECT_EQ(openIn(history->table()), withHaul({{"crafting", 1}, {"woodworking", 1}}));

			// Set down for a need, the goods stay under the row they were cut under, and wait only on her.
			carries(ann, "cut_and_carry_in", "fell_trees", "Wood", 4, bench);
			const std::optional<SuspendedWork> cut = suspendableWork(*world.getComponent<Task>(ann), 4);
			ASSERT_TRUE(cut.has_value());
			puts(ann, ChainEntryKind::Need, "human/sleep");
			world.getComponent<Task>(ann)->load = {*cut};
			EXPECT_EQ(openIn(history->table()), felling(1));
			EXPECT_EQ(why("fell_trees").stall, WorkStall::EveryoneBusy) << "no axe is missing for a cut that is done";
			EXPECT_EQ(why("woodworking").stall, WorkStall::NotReady) << "what it wants is on its way";

			world.getComponent<WorkQueue>(bench)->jobs.clear();
			const EntityID store = container({{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 3}});
			raiseGoals();
			carries(ann, "cut_and_carry_in", "fell_trees", "Wood", 3, store);
			EXPECT_EQ(openIn(history->table()), (Open{{"gathering", 1}, {"fell_trees", 1}}));
			const Open hauled{{"hauling", 1}, {"stock", 1}, {"stock_materials", 1}};
			carries(ann, "carry_in", "stock_materials", "Wood", 3, store);
			EXPECT_EQ(openIn(history->table()), hauled) << "the minimum is on its way";
			carries(ann, "carry_in", "stock_materials", "Wood", 2, store);
			EXPECT_EQ(at(history->table(), "fell_trees").open, 1U);
			// The last of a kind taken up for a rule that takes the whole category.
			world.getComponent<StorageConfiguration>(store)->rules = {{.defName = "*", .category = assets::ItemCategory::RawMaterial}};
			raiseGoals();
			EXPECT_EQ(openIn(history->table()), hauled);
		}

		// Stock goes only where a colonist would take it: to a container whose rule names the item, from one of lower
		// priority, and never to where nobody can stand, or to ground still being cleared.
		TEST_F(WorkHistoryTest, StockIsDealtOnlyWhereItWouldBeBrought) {
			using enum assets::ItemCategory;
			using enum StoragePriority;
			const EntityID ann = colonist();
			puts(ann, ChainEntryKind::Need, "human/sleep");
			containerOfWood(ann, 6, {.defName = "Wood", .category = RawMaterial, .priority = Low});
			container({{.defName = "Wood", .category = RawMaterial, .priority = Low}});
			container({{.defName = "*", .category = RawMaterial, .priority = High}});
			raiseGoals();
			EXPECT_EQ(at(history->table(), "stock").open, 0U);

			const EntityID blocked = container({{.defName = "Wood", .category = RawMaterial, .priority = High}});
			const EntityID usable = container({{.defName = "Wood", .category = RawMaterial, .priority = Medium}});
			const uint64_t supply = heldSite();
			raiseGoals();
			setStatus(goalOf(blocked), GoalStatus::NowhereToStand);
			EXPECT_EQ(stockedWithWood(), std::vector{usable});
			EXPECT_EQ(at(history->table(), "supply_build_sites").open, 0U);
			EXPECT_EQ(why("raise_structures").stall, WorkStall::NotReady);
			world.getComponent<StorageConfiguration>(usable)->rules.front().maxAmount = 2;
			setStatus(supply, GoalStatus::Available);
			EXPECT_EQ(at(history->table(), "supply_build_sites").open, 1U);
			EXPECT_EQ(stockedWithWood(), std::vector{usable}) << "the two the site leaves";

			// The four go to the bench somebody can work at, so it waits on nothing the colony hasn't got.
			const EntityID shut = station();
			const EntityID bench = station();
			raiseGoals();
			setStatus(supply, GoalStatus::Blocked);
			setStatus(goalOf(shut), GoalStatus::NowhereToStand);
			EXPECT_EQ(at(history->table(), "supply_workbenches").open, 1U);
			EXPECT_EQ(why("woodworking").stall, WorkStall::NotReady);
			setStatus(goalOf(bench), GoalStatus::NowhereToStand);
			EXPECT_EQ(at(history->table(), "supply_workbenches").open, 0U);
			EXPECT_EQ(why("woodworking").stall, WorkStall::Unreachable);
		}

		// One short of its minimum comes before every other, and takes from one of any level what it is short of; one that has its
		// minimum takes from lower levels alone. Neither takes the minimum of another.
		TEST_F(WorkHistoryTest, AContainerShortOfItsMinimumIsDealtToFirst) {
			using enum assets::ItemCategory;
			using enum StoragePriority;
			using Containers = std::vector<EntityID>;
			const EntityID ann = colonist();
			knows(ann, "Tree", {20.0F, 0.0F});
			const EntityID critical = container({{.defName = "Wood", .category = RawMaterial, .priority = Critical}});
			const EntityID high = containerOfWood(ann, 3, {.defName = "Wood", .category = RawMaterial, .priority = High});
			const EntityID low = containerOfWood(ann, 0, {.defName = "Wood", .category = RawMaterial, .priority = Low, .minAmount = 3});
			raiseGoals();
			EXPECT_EQ(stockedWithWood(), Containers{low});
			EXPECT_EQ(at(history->table(), "fell_trees").open, 0U) << "the shortage is in the higher one";
			addItem(*world.getComponent<Inventory>(high), "Wood", 2);
			EXPECT_EQ(stockedWithWood(), (Containers{critical, low})) << "it is short of three, and two are left";

			auto& highRule = world.getComponent<StorageConfiguration>(high)->rules.front();
			highRule.minAmount = 5;
			EXPECT_EQ(stockedWithWood(), Containers{});
			EXPECT_EQ(at(history->table(), "fell_trees").open, 1U);

			// Loose Wood too: what is short takes it, and nobody need fell a tree.
			knows(ann, "Wood", {4.0F, 0.0F});
			pile("Wood", {4.0F, 0.0F}, 3);
			EXPECT_EQ(stockedWithWood(), Containers{low});
			EXPECT_EQ(at(history->table(), "fell_trees").open, 0U);
			carries(ann, "carry_in", "stock_materials", "Wood", 2, low);
			EXPECT_EQ(stockedWithWood(), (Containers{critical, low})) << "with two in hand it wants one of the three";
			*world.getComponent<Task>(ann) = Task{};

			addItem(*world.getComponent<Inventory>(low), "Wood", 5);
			highRule.minAmount = 0;
			world.getComponent<StorageConfiguration>(critical)->rules.front().maxAmount = 3;
			EXPECT_EQ(stockedWithWood(), (Containers{critical, high})) << "the pile, and the two the low one can spare";
			removeItem(*world.getComponent<Inventory>(low), "Wood", 2);
			EXPECT_EQ(stockedWithWood(), Containers{critical}) << "the low one has its minimum, so it neither gives nor takes";
		}

		// Somebody's own axe is no stock: none is open for it lying loose, and a colonist who has seen only
		// hers has not seen the shared one there is to haul.
		// Hers is hauled by its id, and never counted among what the colony has to give out.
		TEST_F(WorkHistoryTest, SomebodysOwnThingIsNoStock) {
			using enum assets::ItemCategory;
			const EntityID ann = colonist();
			knows(ann, "Axe", {4.0F, 0.0F});
			const EntityID hers = world.getComponent<ResourceStack>(pile("Axe", {4.0F, 0.0F}, 1))->uniqueItem;
			setOwner(world, hers, ann);
			const EntityID shed = container({{.defName = "Axe", .category = Tool, .priority = StoragePriority::High}});
			raiseGoals();
			EXPECT_EQ(at(history->table(), "stock_tools").open, 1U) << "to be put away for her";
			setOwner(world, hers, kInvalidEntity);
			EXPECT_EQ(at(history->table(), "stock_tools").open, 1U);
			setOwner(world, hers, ann);

			knows(ann, "Axe", {12.0F, 0.0F});
			const EntityID colonys = world.getComponent<ResourceStack>(pile("Axe", {12.0F, 0.0F}, 1))->uniqueItem;
			EXPECT_EQ(at(history->table(), "stock_tools").open, 1U);
			const EntityID bob = colonist();
			forbid(ann, "hauling");
			puts(bob, ChainEntryKind::Need, "human/sleep");
			EXPECT_EQ(why("stock_tools").stall, WorkStall::Unseen);
			const PlaceKey owned = knows(bob, "Axe", {4.0F, 0.0F});
			EXPECT_EQ(why("stock_tools").stall, WorkStall::EveryoneBusy) << "hers is there to put away";
			world.getComponent<SourceReachMemo>(bob)->recordVerdict(owned, {}, 0);
			EXPECT_EQ(why("stock_tools").stall, WorkStall::Unreachable);
			const PlaceKey shared = knows(bob, "Axe", {12.0F, 0.0F});
			EXPECT_EQ(why("stock_tools").stall, WorkStall::EveryoneBusy) << "the shared one he can get to";
			world.getComponent<SourceReachMemo>(bob)->recordVerdict(shared, {}, 0);

			const EntityID low = container({{.defName = "Axe", .category = Tool, .priority = StoragePriority::Low, .minAmount = 1}});
			raiseGoals();
			const auto stocked = [&] {
				std::vector<EntityID> containers;
				for (const OpenWork& work : countOpenWork(world, library()).work) {
					containers.push_back(GoalTaskRegistry::Get().getGoal(work.rootGoalId)->destinationEntity);
				}
				return containers;
			};
			EXPECT_EQ(stocked(), std::vector{low}) << "short of its minimum";
			Goods		   axe = makeGoods(world, "Axe", 1);
			const EntityID stored = axe.uniqueItems().front();
			ASSERT_TRUE(world.getComponent<Inventory>(low)->addItem(std::move(axe)).empty());
			raiseGoals();
			EXPECT_EQ(stocked(), std::vector{shed});
			setOwner(world, stored, ann);
			EXPECT_EQ(stocked(), std::vector{shed}) << "hers in it counts toward the minimum";
			world.getComponent<StorageConfiguration>(low)->rules.front().minAmount = 2;
			ecs::storageChanged(world);
			raiseGoals();
			EXPECT_EQ(stocked(), std::vector{low});
			ClaimIndex claims;
			claims.rebuild(world);
			EXPECT_EQ(said(history->refillWaits(claims), goalOf(low)), Said{"1 Axe, unreachable"});
			setOwner(world, colonys, ann);
			EXPECT_EQ(said(history->refillWaits(claims), goalOf(low)), Said{"1 Axe, no known source"}) << "every one there is is hers";
		}

		// A thing somebody is on their way for by its id is theirs, though it is nobody's: none is open for it lying loose or in
		// a storage container, and the others there are left.
		TEST_F(WorkHistoryTest, AThingClaimedByItsIdIsNoStock) {
			using enum assets::ItemCategory;
			const EntityID ann = colonist();
			const EntityID bob = colonist();
			const auto	   goesFor = [&](EntityID who, EntityID item) {
				puts(who, ChainEntryKind::Need, "human/sleep");
				ASSERT_TRUE(world.getComponent<Task>(who)->claims.push(Claim::use(item)));
			};
			container({{.defName = "Axe", .category = Tool, .priority = StoragePriority::High}});
			knows(ann, "Axe", {4.0F, 0.0F});
			const EntityID lying = pile("Axe", {4.0F, 0.0F}, 1);
			const EntityID loose = world.getComponent<ResourceStack>(lying)->uniqueItem;
			raiseGoals();
			EXPECT_EQ(at(history->table(), "stock_tools").open, 1U);
			goesFor(ann, loose);
			EXPECT_EQ(at(history->table(), "stock_tools").open, 0U);
			world.destroyEntity(lying);
			EXPECT_EQ(at(history->table(), "stock_tools").open, 1U) << "gone, and the colony hasn't seen that yet";
			world.getComponent<Memory>(ann)->forgetWorldEntity(kLanding + glm::vec2{4.0F, 0.0F}, definitions.getDefNameId("Axe"));

			const EntityID low = container({{.defName = "Axe", .category = Tool, .priority = StoragePriority::Low}});
			setPosition(world, low, fromLanding(0.0F, 14.0F));
			world.addComponent<Appearance>(low, Appearance{"Box"});
			knows(ann, "Box", {0.0F, 14.0F});
			Goods					axes = makeGoods(world, "Axe", 2);
			const std::vector<EntityID> stored(axes.uniqueItems().begin(), axes.uniqueItems().end());
			ASSERT_TRUE(world.getComponent<Inventory>(low)->addItem(std::move(axes)).empty());
			goesFor(ann, stored[0]);
			EXPECT_EQ(at(history->table(), "stock_tools").open, 1U) << "the other one";
			goesFor(bob, stored[1]);
			EXPECT_EQ(at(history->table(), "stock_tools").open, 0U);
		}

		// Out of work is standing or wandering for want of it: not drafted, not doing anything for a need, not with a need he
		// can't meet, and not held up.
		TEST_F(WorkHistoryTest, OnlyAColonistOutOfWorkIsIdle) {
			const EntityID standing = colonist();
			const EntityID walking = colonist();
			puts(walking, ChainEntryKind::Work, "cut_marked", "fell_trees");
			world.getComponent<Task>(walking)->state = TaskState::Moving;
			const EntityID sleeping = colonist();
			puts(sleeping, ChainEntryKind::Need, "human/sleep");
			world.getComponent<Task>(sleeping)->state = TaskState::Arrived;
			const EntityID waiting = colonist();
			world.getComponent<Task>(waiting)->reason = "Waiting for ground";
			const EntityID wandering = colonist();
			puts(wandering, ChainEntryKind::Idle, "human/stroll");
			lastFound(wandering, 0, OptionStatus::Selected);
			const EntityID gathering = colonist();
			puts(gathering, ChainEntryKind::Idle, "human/gather_food");
			const EntityID thirsty = colonist();
			puts(thirsty, ChainEntryKind::Idle, "human/stroll");
			lastFound(thirsty, 0, OptionStatus::NoSource);
			world.getComponent<DecisionTrace>(thirsty)->options.front().needSlot = 0;
			const EntityID drafted = colonist();
			world.addComponent<PlayerControlled>(drafted, PlayerControlled{});

			const WorkTable		  table = history->table();
			std::vector<EntityID> idlers;
			for (const WorkTable::Colonist& each : table.colonists) {
				if (each.idle) {
					idlers.push_back(each.entity);
					EXPECT_EQ(each.noWork, NoWorkReason::NothingOpen);
				} else {
					EXPECT_EQ(each.noWork, each.entity == drafted ? std::optional(NoWorkReason::UnderControl) : std::nullopt);
				}
			}
			EXPECT_EQ(idlers, (std::vector{standing, wandering}));
			EXPECT_EQ(table.idle, 2U);
			EXPECT_EQ(at(table, "mine").allowed, 8U);
			EXPECT_EQ(at(table, "mine").idle, 2U);
			EXPECT_TRUE(standsIdle(world, drafted)) << "his card still reads Idle";

			// Every kind of cut has its row, so Gathering's own cell allows nothing; Crafting takes what has no row.
			for (const char* leaf : {"fell_trees", "mine", "gather_plants", "woodworking"}) {
				forbid(standing, leaf);
			}
			EXPECT_EQ(at(history->table(), "gathering").allowed, 7U);
			EXPECT_EQ(at(history->table(), "crafting").allowed, 8U);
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
			wall.destinationPosition = world::test::origin();
			wall.type = GoalType::Deconstruct;
			wall.owner = GoalOwner::ConstructionGoalSystem;
			wall.destinationEntity = world.createEntity();
			wall.destinationPosition = kLanding;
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
			EXPECT_EQ(at(table, "gathering").stalled.stall, WorkStall::Missing) << "the player let somebody do some of it";
			EXPECT_EQ(at(table, "hauling").stalled.stall, WorkStall::None) << "nothing open";
			// Awake with nothing to do, she was offered the crate or she can't get to it.
			puts(ann, ChainEntryKind::Idle, "human/stroll");
			findsNothing(ann);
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

		// Out of work, she was offered no felling though there is an axe she could get: she has no way to it, or nowhere to put
		// it, once she has decided with the row on. One out of her knowledge or in somebody's hands is missing.
		TEST_F(WorkHistoryTest, ACutWhoseToolSheCouldGetHasNoWayToItOrNoRoomForIt) {
			const EntityID ann = colonist();
			knows(ann, "Tree", {24.0F, 0.0F});
			mark("chop", "Tree", {24.0F, 0.0F});
			puts(ann, ChainEntryKind::Idle, "human/stroll");
			raiseGoals();
			addItem(world, *world.getComponent<Inventory>(colonist()), "Axe", 1);
			ASSERT_EQ(why("fell_trees").stall, WorkStall::Missing);

			const auto expectNoWayOnceSheHasLooked = [&](const char* where) {
				SCOPED_TRACE(where);
				forbid(ann, "fell_trees");
				findsNothing(ann);
				setWorkPriority(world, library().workRows, ann, row("fell_trees"), workPriorityOn());
				EXPECT_EQ(why("fell_trees").stall, WorkStall::YetToLook);
				findsNothing(ann);
				EXPECT_EQ(why("fell_trees").stall, WorkStall::Unreachable);
			};
			const PlaceKey loose = knows(ann, "Axe", {4.0F, 0.0F});
			expectNoWayOnceSheHasLooked("lying loose");
			const auto fillUp = [&] {
				auto& hers = *world.getComponent<Inventory>(ann);
				hers.leftHand = hers.rightHand = hers.belt[0] = hers.belt[1] = ItemStack{"Berry", 1};
				hers.maxCapacity = 0;
			};
			fillUp();
			EXPECT_EQ(why("fell_trees").stall, WorkStall::NoRoom);
			*world.getComponent<Inventory>(ann) = Inventory::createForColonist();
			world.getComponent<Memory>(ann)->forgetWorldEntity(kLanding + glm::vec2{4.0F, 0.0F}, loose.defNameId);

			const EntityID shelf = containerOfWood(ann, 0, {.defName = "Axe", .category = assets::ItemCategory::Tool});
			addItem(world, *world.getComponent<Inventory>(shelf), "Axe", 1);
			expectNoWayOnceSheHasLooked("in a storage container");
			fillUp();
			EXPECT_EQ(why("fell_trees").stall, WorkStall::NoRoom);
		}

		// Bob may do everything and has seen nothing; Ann has seen it all and may do none of it.
		TEST_F(WorkHistoryTest, AReasonIsWhatHoldsUpThoseWhoMayDoIt) {
			using enum assets::ItemCategory;
			const EntityID ann = colonist();
			const EntityID bob = colonist();
			for (const char* top : {"food", "crafting", "construction", "gathering", "hauling"}) {
				forbid(ann, top);
			}
			puts(bob, ChainEntryKind::Idle, "human/stroll");
			knows(ann, "Rock", {20.0F, 0.0F});
			mark("mine", "Rock", {20.0F, 0.0F});
			const glm::vec2 bushSpot{28.0F, 0.0F};
			const glm::vec2 pileSpot{4.0F, 0.0F};
			knows(ann, "Bush", bushSpot);
			knows(ann, "Wood", pileSpot);
			pile("Wood", pileSpot, 2);
			const EntityID larder = container({{.defName = "Berry", .category = Food, .minAmount = 5}});
			const EntityID shed = container({{.defName = "*", .category = RawMaterial}});
			raiseGoals();
			for (const char* unseen : {"mine", "foraging", "stock_materials"}) {
				EXPECT_EQ(why(unseen).stall, WorkStall::Unseen) << unseen;
			}

			// Seen, and then no way there, or none to where it goes.
			const PlaceKey bush = knows(bob, "Bush", bushSpot);
			knows(bob, "Wood", pileSpot);
			puts(bob, ChainEntryKind::Need, "human/sleep");
			EXPECT_EQ(why("foraging").stall, WorkStall::EveryoneBusy);
			EXPECT_EQ(why("stock_materials").stall, WorkStall::EveryoneBusy);
			auto& verdicts = *world.getComponent<SourceReachMemo>(bob);
			verdicts.recordVerdict(bush, {}, 0);
			EXPECT_EQ(why("foraging").stall, WorkStall::Unreachable);
			EXPECT_EQ(why("stock_materials").stall, WorkStall::EveryoneBusy);
			verdicts = SourceReachMemo{};
			verdicts.recordVerdict(verdictKeyOf(EntityKey{shed}, GoalTaskRegistry::Get().getGoalByDestination(shed)->destinationPosition), {}, 0);
			EXPECT_EQ(why("stock_materials").stall, WorkStall::Unreachable);
			verdicts = SourceReachMemo{};
			verdicts.recordVerdict(placeKey(kLanding + pileSpot, wood()), {}, 0);
			EXPECT_EQ(why("stock_materials").stall, WorkStall::Unreachable);
			verdicts = SourceReachMemo{};

			// What his last decision made of the cut. A source not found names no place, and says nothing of the way.
			const uint64_t cut = GoalTaskRegistry::Get().getChildGoals(goalOf(larder)).front()->id;
			const uint32_t berry = definitions.getDefNameId("Berry");
			struct Case {
				OptionStatus status;
				bool		 placed;
				WorkStall	 busy;
				WorkStall	 outOfWork;
			};
			for (const Case& each : {
					 Case{OptionStatus::Regrowing, true, WorkStall::NotReady, WorkStall::NotReady},
					 Case{OptionStatus::NoRoom, true, WorkStall::EveryoneBusy, WorkStall::NoRoom},
					 Case{OptionStatus::NoSource, true, WorkStall::Unreachable, WorkStall::Unreachable},
					 Case{OptionStatus::NoSource, false, WorkStall::EveryoneBusy, WorkStall::Unreachable},
					 Case{OptionStatus::Reserved, true, WorkStall::EveryoneBusy, WorkStall::EveryoneBusy},
				 }) {
				lastFound(bob, cut, each.status, berry, each.placed ? std::optional(kLanding + bushSpot) : std::nullopt);
				puts(bob, ChainEntryKind::Need, "human/sleep");
				EXPECT_EQ(why("foraging").stall, each.busy) << static_cast<int>(each.status) << each.placed;
				puts(bob, ChainEntryKind::Idle, "human/stroll");
				EXPECT_EQ(why("foraging").stall, each.outOfWork) << static_cast<int>(each.status) << each.placed;
			}

			// The bench wants four Wood: two lie about, and two more are in a container only she may haul from.
			station();
			raiseGoals();
			EXPECT_EQ(why("woodworking").missing, (std::vector<MissingForWork>{{.item = wood()}}));
			containerOfWood(ann, 2, {.defName = "Wood", .category = RawMaterial, .minAmount = 2});
			forbid(bob, "hauling");
			EXPECT_EQ(why("woodworking").stall, WorkStall::NotReady) << "the colony has it, a container's whole minimum, and nobody may bring it";
			EXPECT_EQ(why("supply").stall, WorkStall::NobodyAllowed);
			// Nobody need see the container himself.
			*world.getComponent<Memory>(bob) = Memory{};
			setWorkPriority(world, library().workRows, bob, row("hauling"), workPriorityOn());
			puts(bob, ChainEntryKind::Need, "human/sleep");
			EXPECT_EQ(why("supply").stall, WorkStall::EveryoneBusy);
		}

		// Each judged alone, whatever holds the row up for the colony.
		TEST_F(WorkHistoryTest, EachColonistHasHisOwnReason) {
			const EntityID forbidden = colonist();
			const EntityID empty = colonist();
			const EntityID blind = colonist();
			const EntityID asleep = colonist();
			for (const EntityID who : {forbidden, empty, asleep}) {
				knows(who, "Tree", {20.0F, 0.0F});
			}
			for (const EntityID who : {forbidden, blind, asleep}) {
				addItem(world, *world.getComponent<Inventory>(who), "Axe", 1);
			}
			puts(asleep, ChainEntryKind::Need, "human/sleep");
			mark("chop", "Tree", {20.0F, 0.0F});
			forbid(forbidden, "fell_trees");

			for (const char* rowId : {"fell_trees", "gathering"}) {
				SCOPED_TRACE(rowId);
				const std::vector<ColonistStall> each = history->stallsByColonist(row(rowId));
				ASSERT_EQ(each.size(), 4U);
				EXPECT_EQ(each[0].colonist, forbidden);
				EXPECT_EQ(each[0].reason.stall, WorkStall::NobodyAllowed) << "though he may do other work of the group";
				EXPECT_EQ(each[1].reason.stall, WorkStall::Missing);
				EXPECT_EQ(each[1].reason.missing, (std::vector<MissingForWork>{{.tool = "Axe"}}));
				EXPECT_EQ(each[2].reason.stall, WorkStall::Unseen);
				EXPECT_EQ(each[3].reason.stall, WorkStall::EveryoneBusy);
				for (const ColonistStall& his : each) {
					const WorkStallReason ofRow = history->stallsOf(his.colonist)[row(rowId).index];
					EXPECT_EQ(ofRow.stall, his.reason.stall);
					EXPECT_EQ(ofRow.missing, his.reason.missing);
				}
			}
			EXPECT_EQ(history->stallsOf(empty)[row("mine").index].stall, WorkStall::None) << "nothing open";
			for (const EntityID who : {forbidden, blind, asleep}) {
				EXPECT_EQ(history->onlyToolsMissingFor(who), std::vector<std::string>{});
			}
			EXPECT_EQ(history->onlyToolsMissingFor(empty), std::vector<std::string>{"Axe"});
			const WorkTable table = history->table();
			EXPECT_FALSE(table.colonists[0].allowed[row("fell_trees").index]);
			EXPECT_TRUE(table.colonists[0].allowed[row("gathering").index]);
			EXPECT_TRUE(table.colonists[1].allowed[row("fell_trees").index]);
		}

		// What he wasn't offered counts only from a decision made with the rows he is forbidden now: until he makes one
		// nobody knows whether he could.
		TEST_F(WorkHistoryTest, WhatAColonistWasNotOfferedSaysNothingOnceTheRowsHeMayDoChange) {
			const EntityID ann = colonist();
			knows(ann, "Rock", {20.0F, 0.0F});
			const uint64_t rock = mark("mine", "Rock", {20.0F, 0.0F}).goalId;
			puts(ann, ChainEntryKind::Idle, "human/stroll");
			const auto hers = [&] { return history->stallsByColonist(row("mine")).front().reason.stall; };
			forbid(ann, "mine");
			findsNothing(ann);
			setWorkPriority(world, library().workRows, ann, row("mine"), workPriorityOn());
			EXPECT_EQ(why("mine").stall, WorkStall::YetToLook);
			EXPECT_EQ(why("gathering").stall, WorkStall::YetToLook);
			EXPECT_EQ(hers(), WorkStall::YetToLook);
			findsNothing(ann);
			EXPECT_EQ(why("mine").stall, WorkStall::Unreachable);
			EXPECT_EQ(hers(), WorkStall::Unreachable);
			setWorkPriority(world, library().workRows, ann, row("mine"), workPriorityAt(2));
			EXPECT_EQ(why("mine").stall, WorkStall::Unreachable) << "a number offers him no more than he was";

			// What he may carry in decides what room he needs.
			lastFound(ann, rock, OptionStatus::NoRoom);
			EXPECT_EQ(why("mine").stall, WorkStall::NoRoom);
			forbid(ann, "hauling");
			EXPECT_EQ(why("mine").stall, WorkStall::YetToLook);
			findsNothing(ann);

			// A newcomer who hasn't decided could take it up at once, whatever holds up another, or if another is only busy.
			const EntityID bob = colonist();
			knows(bob, "Rock", {20.0F, 0.0F});
			world.getComponent<DecisionTrace>(bob)->clear();
			EXPECT_EQ(why("mine").stall, WorkStall::YetToLook);
			puts(ann, ChainEntryKind::Need, "human/sleep");
			EXPECT_EQ(why("mine").stall, WorkStall::YetToLook);
			*world.getComponent<Memory>(bob) = Memory{};
			EXPECT_EQ(why("mine").stall, WorkStall::EveryoneBusy) << "he hasn't seen it, which takes no decision to know";
		}

		// A stool of any one plank wants a group, not two items, and once there is enough of either it is one stool to supply.
		TEST_F(WorkHistoryTest, AJobThatTakesAnyOneOfAGroupIsMissingTheGroup) {
			for (const char* name : {"Oak", "Pine"}) {
				assets::AssetDefinition plank;
				plank.defName = name;
				plank.category = assets::ItemCategory::RawMaterial;
				plank.placement.groups = {"planks"};
				plank.capabilities.carryable = assets::CarryableCapability{};
				plank.itemProperties = assets::ItemProperties{};
				plank.itemProperties->stackSize = 100;
				plank.itemProperties->color.emplace();
				definitions.registerTestDefinition(std::move(plank));
			}
			assets::RecipeDef recipe;
			recipe.defName = "PlankStool";
			recipe.skillDefName = "Woodworking";
			recipe.inputs = {{.count = 4, .group = "planks"}};
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			const EntityID ann = colonist();
			const EntityID bench = station();
			*world.getComponent<WorkQueue>(bench) = WorkQueue{};
			world.getComponent<WorkQueue>(bench)->addJob("PlankStool");
			const auto lies = [&](const char* plank, glm::vec2 at) {
				pile(plank, at, 3);
				knows(ann, plank, at);
			};
			lies("Oak", {3.0F, 0.0F});
			lies("Pine", {0.0F, 3.0F});
			raiseGoals();
			puts(ann, ChainEntryKind::Need, "human/sleep");
			EXPECT_EQ(why("woodworking").missing, (std::vector<MissingForWork>{{.group = "planks"}}));

			lies("Oak", {6.0F, 0.0F});
			lies("Pine", {0.0F, 6.0F});
			raiseGoals();
			EXPECT_NE(why("woodworking").stall, WorkStall::Missing);
			const OpenWorkCount count = countOpenWork(world, library());
			EXPECT_TRUE(count.missingGroup.empty());
			EXPECT_EQ(
				std::ranges::count_if(count.work, [&](const OpenWork& work) { return work.item == definitions.getDefNameId("Oak") || work.item == definitions.getDefNameId("Pine"); }),
				1
			);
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
			const EntityID bob = colonist();
			for (int index = 0; index < 3000; ++index) {
				const glm::vec2 at(static_cast<float>(index % 60) * 2.0F, static_cast<float>(index / 60) * 2.0F);
				knows(ann, "Tree", at);
				knows(bob, "Tree", at);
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

			// Neither was offered any, so each mark is asked about once for each of them, the axe once each, and their last
			// decisions are read once.
			addItem(world, *world.getComponent<Inventory>(ann), "Axe", 1);
			addItem(world, *world.getComponent<Inventory>(bob), "Axe", 1);
			lastFound(ann, 0, OptionStatus::Selected);
			lastFound(bob, 0, OptionStatus::Selected);
			const OpenWorkCount count = countOpenWork(world, library());
			WorkStalls			stalls(world, library(), count);
			EXPECT_EQ(stalls.of(row("fell_trees")).stall, WorkStall::Unreachable);
			EXPECT_EQ(stalls.of(row("gathering")).stall, WorkStall::Unreachable);
			EXPECT_EQ(stalls.reads().sightings, 6000U);
			EXPECT_EQ(stalls.reads().tools, 2U);
			EXPECT_EQ(stalls.reads().options, 2U);
		}

	} // namespace

} // namespace ecs::test
