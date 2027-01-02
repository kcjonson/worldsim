// The player's marks, end to end (colony-orders.md): MarkRegistry keeps a mark and its Marked goal, the shipped marked
// work cuts the thing, the cut completes the mark, its yield goes where it is wanted or is set down, a removed thing
// drops it, a mark waits for what it lacks, and a mark taken off stops the work. A hunt mark is on a wild animal: the
// hunt kills it and leaves its carcass, the animal stands still while it is killed, and the mark goes with the animal.
// Movement is skipped: a creature arrives the moment it takes a task.

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "FootprintRectangle.test.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "OpenLand.test.h"
#include "PlacedNothing.test.h"
#include "ShippedPriorityConfig.test.h"
#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../MarkRegistry.h"
#include "../ShippedConfig.test.h"
#include "../StorageChanges.h"
#include "../UniqueItems.h"
#include "../WildAnimals.h"
#include "../WorkPriorities.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/PlayerControlled.h"
#include "../components/Skills.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"
#include "../components/WildAnimal.h"

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/PriorityConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <world/chunk/ChunkCoordinate.h>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>
#include <ticks/Tick.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr const char* kTree = "Flora_MarkTestTree";
		constexpr const char* kAxeTree = "Flora_MarkTestAxeTree";
		constexpr const char* kBush = "Flora_MarkTestBush";
		constexpr const char* kStone = "MarkTestStone";
		constexpr const char* kDeer = "RedDeer";

		class MarkedWorkTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				GoalTaskRegistry::Get().clear();
				ASSERT_TRUE(loadShippedPriorityConfig());
				auto& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();

				assets::AssetDefinition wood;
				wood.defName = "Wood";
				wood.label = "Wood";
				wood.handsRequired = 2;
				wood.category = assets::ItemCategory::RawMaterial;
				wood.itemProperties = assets::ItemProperties{};
				wood.itemProperties->stackSize = 40;
				wood.itemProperties->massKg = 2.5F;
				registry.registerTestDefinition(std::move(wood));

				assets::AssetDefinition tree;
				tree.defName = kTree;
				tree.label = "Mark Test Tree";
				assets::HarvestableCapability cap;
				cap.orderKind = "chop";
				cap.yieldDefName = "Wood";
				cap.amountMin = 6;
				cap.amountMax = 6;
				cap.durability = 10.0F;
				cap.destructive = true;
				tree.capabilities.harvestable = cap;
				registry.registerTestDefinition(std::move(tree));

				assets::AssetDefinition axeTree;
				axeTree.defName = kAxeTree;
				axeTree.label = "Mark Test Axe Tree";
				cap.requiredToolType = "Axe";
				axeTree.capabilities.harvestable = cap;
				registry.registerTestDefinition(std::move(axeTree));

				assets::AssetDefinition axe;
				axe.defName = "TestAxe";
				axe.label = "Test Axe";
				axe.category = assets::ItemCategory::Tool;
				axe.itemProperties = assets::ItemProperties{};
				axe.itemProperties->stackSize = 1;
				axe.itemProperties->massKg = 1.0F;
				axe.toolType = "Axe";
				axe.capabilities.carryable = assets::CarryableCapability{1};
				registry.registerTestDefinition(std::move(axe));

				assets::AssetDefinition bush;
				bush.defName = kBush;
				bush.label = "Mark Test Bush";
				assets::HarvestableCapability berries;
				berries.orderKind = "harvest";
				berries.yieldDefName = "Wood";
				berries.destructive = false;
				berries.regrowthTime = 600.0F;
				bush.capabilities.harvestable = berries;
				registry.registerTestDefinition(std::move(bush));

				assets::AssetDefinition carcass;
				carcass.defName = "Carcass";
				carcass.label = "Carcass";
				carcass.category = assets::ItemCategory::Food;
				carcass.itemProperties = assets::ItemProperties{};
				carcass.itemProperties->massKg = 30.0F;
				registry.registerTestDefinition(std::move(carcass));

				// A hunt of 100 work units: about 600 frames for an untrained hunter, past two of a wild animal's decisions.
				assets::AssetDefinition deer;
				deer.defName = kDeer;
				deer.label = "Red Deer";
				deer.capabilities.huntable = assets::HuntableCapability{.yieldDefName = "Carcass", .durability = 100.0F};
				registry.registerTestDefinition(std::move(deer));
				ASSERT_TRUE(animals.load(ecs::testing::shippedEntries()).empty());
				// A hunt is taken on a deer seen within the shipped recent-sighting window.
				ASSERT_TRUE(assets::MemoryConfig::Get().loadFromFile(ecs::testing::repoHuman(), "memory.xml"));

				world = std::make_unique<World>();
				world->registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get());
				world->registerSystem<TimeSystem>(testPlanetClock());
				marks = &world->registerSystem<MarkSystem>();
				marks->setPlacementData(&executor);
				marks->setEntries(&ecs::testing::shippedEntries());
				auto& action = world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
				action.setTakeSourceCallback(
					[this](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float seconds) {
						cuts.push_back(at);
						return takeWorldSource(executor, *world, pendingRemoval, defName, at, take, seconds);
					}
				);
				action.setDropResourceCallback([this](Goods goods, world::WorldPoint at, world::WorldPoint) {
					Drop drop{.defName = goods.defName(), .at = at, .askedFor = goods.askedFor};
					drop.quantity = unitsOf(std::move(goods));
					drops.push_back(std::move(drop));
				});
				world->getSystem<AIDecisionSystem>().setDropResourceCallback(countedDrops(
					[this](const std::string& defName, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
						if (defName == "Wood") {
							woodSetDown += quantity;
						}
					}
				));

				chains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(),
					ecs::testing::shippedActions(),
					&ecs::testing::shippedThoughtTypes(),
					ecs::testing::shippedVocabulary()
				);
				ASSERT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
				ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), chains);
			}

			/// A loose axe at `at`, which `knownTo` remembers.
			void looseAxe(glm::vec2 at, EntityID knownTo) {
				const uint32_t axe = assets::AssetRegistry::Get().getDefNameId("TestAxe");
				const EntityID pile = world->createEntity();
				ecs::setPosition(*world, pile, kLanding + at);
				makeLoosePile(*world, pile, axe, kLanding + at, 1);
				world->getComponent<Memory>(knownTo)->rememberWorldEntity(
					kLanding + at, axe, static_cast<uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Carryable))
				);
			}

			void TearDown() override {
				world.reset();
				GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
				assets::MemoryConfig::Get().clear();
			}

			/// Plant things of `def` in the placement index, as world generation would; every one in the chunk of the first.
			void plantTrees(const std::vector<glm::vec2>& at, const char* def = kTree) {
				std::vector<std::pair<glm::vec2, const char*>> things;
				for (const glm::vec2& position : at) {
					things.emplace_back(position, def);
				}
				plantThings(things);
			}

			/// A stone to carry off, `kStone`.
			static void defineStone() {
				assets::AssetDefinition stone;
				stone.defName = kStone;
				stone.label = "Mark Test Stone";
				stone.capabilities.carryable = assets::CarryableCapability{1};
				stone.itemProperties = assets::ItemProperties{};
				stone.itemProperties->stackSize = 40;
				stone.itemProperties->massKg = 0.5F;
				assets::AssetRegistry::Get().registerTestDefinition(std::move(stone));
			}

			/// The stone at `at` in a region `size` metres square from the landing, to be carried off past its nearest edge.
			static RegionThing stoneToCarryOff(glm::vec2 at, float size) {
				const std::array<glm::vec2, 4> past{
					glm::vec2(at.x, -0.5F), glm::vec2(at.x, size + 0.5F), glm::vec2(-0.5F, at.y), glm::vec2(size + 0.5F, at.y)
				};
				const glm::vec2 spot = *std::ranges::min_element(past, {}, [&at](const glm::vec2& each) { return glm::length(each - at); });
				return {
					.kind = ecs::testing::shippedEntries().findMark("carry_off"),
					.defNameId = assets::AssetRegistry::Get().getDefNameId(kStone),
					.position = kLanding + at,
					.setDownAt = kLanding + spot
				};
			}

			/// Plant each thing, of its def, as plantTrees does.
			void plantThings(const std::vector<std::pair<glm::vec2, const char*>>& things) {
				const world::ChunkCoordinate coord = (kLanding + things.front().first).chunk();
				assets::SpatialIndex		 index;
				for (const auto& [position, def] : things) {
					assets::PlacedEntity tree;
					tree.defName = def;
					tree.offset = assets::ChunkOffset::of(kLanding + position);
					index.insert(tree);
				}
				assets::AsyncChunkPlacementResult result{};
				result.coord = coord;
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
				processed.insert(coord);
			}

			EntityID createColonist(glm::vec2 position, const std::vector<glm::vec2>& knownTrees, const char* def = kTree) {
				const EntityID entity = world->createEntity();
				ecs::setPosition(*world, entity, kLanding + position);
				world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
				world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
				world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
				world->addComponent<Inventory>(entity, Inventory::createForColonist());
				world->addComponent<Task>(entity, Task{});
				world->addComponent<Action>(entity, Action{});
				world->addComponent<DecisionTrace>(entity, DecisionTrace{});
				world->addComponent<SourceReachMemo>(entity, SourceReachMemo{});
				joinColony(*world, entity);
				Memory		   memory;
				auto&		   registry = assets::AssetRegistry::Get();
				const uint32_t id = registry.getDefNameId(def);
				for (const glm::vec2& tree : knownTrees) {
					memory.rememberWorldEntity(kLanding + tree, id, registry.getCapabilityMask(id));
				}
				world->addComponent<Memory>(entity, std::move(memory));
				return entity;
			}

			// Until the marks have asked what tools there are.
			void untilToolsAreAsked() {
				for (std::uint32_t update = 0; update < MarkSystem::kToolUpdates; ++update) {
					marks->update(0.016F);
				}
			}

			const Mark& markTree(glm::vec2 at, const char* kind = "chop", const char* def = kTree) {
				const auto found = ecs::testing::shippedEntries().findMark(kind);
				return marks->registry().mark(found, assets::AssetRegistry::Get().getDefNameId(def), kLanding + at, 0.0);
			}

			[[nodiscard]] PlaceKey keyOf(glm::vec2 at, const char* def = kTree) const {
				return placeKey(kLanding + at, assets::AssetRegistry::Get().getDefNameId(def));
			}

			[[nodiscard]] const Mark& markOn(glm::vec2 at, const char* def = kTree) const {
				const Mark* found = marks->registry().find(keyOf(at, def));
				EXPECT_NE(found, nullptr);
				return *found;
			}

			[[nodiscard]] GoalStatus goalStatusOf(const Mark& mark) const { return GoalTaskRegistry::Get().getGoal(mark.goalId)->status; }

			[[nodiscard]] AnimalKey animalOf(EntityID deer) const { return world->getComponent<WildAnimal>(deer)->key; }

			/// The animal `key` put back at `at`, as another entity.
			EntityID putBack(const AnimalKey& key, glm::vec2 at) { return animals.spawn(*world, key, kDeer, kLanding + at); }

			/// A red deer standing at `at`, which `seenBy` (when given) has seen there.
			EntityID spawnDeer(glm::vec2 at, EntityID seenBy = kInvalidEntity) {
				const EntityID deer = putBack(world->liveAnimals().nextLooseKey((kLanding + at).chunk()), at);
				if (seenBy != kInvalidEntity) {
					sees(seenBy, deer);
				}
				return deer;
			}

			/// `colonist` sees `deer` where it stands now.
			void sees(EntityID colonist, EntityID deer) {
				world->getComponent<Memory>(colonist)->rememberDynamicEntity(
					animalOf(deer),
					assets::AssetRegistry::Get().getDefNameId(kDeer),
					world->getComponent<Location>(deer)->point,
					simulationSeconds(*world)
				);
			}

			const Mark& markDeer(EntityID deer) {
				return marks->registry().markCreature(
					ecs::testing::shippedEntries().findMark("hunt"),
					animalOf(deer),
					assets::AssetRegistry::Get().getDefNameId(kDeer),
					world->getComponent<Location>(deer)->point,
					0.0
				);
			}

			bool hunting(EntityID colonist) const {
				return ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "hunt_marked");
			}

			/// The hunter's kill is under way: what holds the animal still.
			bool killing(EntityID colonist) const {
				const Action* action = world->getComponent<Action>(colonist);
				return hunting(colonist) && action->isActive() && action->killedCreature() != nullptr;
			}

			[[nodiscard]] uint32_t carcassesDropped() const {
				uint32_t count = 0;
				for (const Drop& drop : drops) {
					count += drop.defName == "Carcass" ? drop.quantity : 0U;
				}
				return count;
			}

			/// A storage container at (-4, 0) asking for wood, with its stocking goals, as the storage goal system makes them.
			EntityID wantWood() {
				const uint32_t woodId = assets::AssetRegistry::Get().getDefNameId("Wood");
				const EntityID container = world->createEntity();
				ecs::setPosition(*world, container, fromLanding(-4.0F, 0.0F));
				world->addComponent<Inventory>(container, Inventory::createForStorage());
				StorageConfiguration config;
				config.setRule(
					StorageRule{
						.defName = "Wood",
						.category = assets::ItemCategory::RawMaterial,
						.priority = StoragePriority::Medium,
						.minAmount = 10
					}
				);
				world->addComponent<StorageConfiguration>(container, std::move(config));
				GoalTask haul;
				haul.type = GoalType::Haul;
				haul.owner = GoalOwner::StorageGoalSystem;
				haul.destinationEntity = container;
				haul.destinationPosition = fromLanding(-4.0F, 0.0F);
				haul.acceptedDefNameIds = {woodId};
				haul.status = GoalStatus::Available;
				const uint64_t umbrella = GoalTaskRegistry::Get().createGoal(std::move(haul));
				GoalTask	   harvest;
				harvest.type = GoalType::Harvest;
				harvest.owner = GoalOwner::StorageGoalSystem;
				harvest.destinationEntity = container;
				harvest.destinationPosition = fromLanding(-4.0F, 0.0F);
				harvest.acceptedDefNameIds = {woodId};
				harvest.yieldDefNameId = woodId;
				harvest.parentGoalId = umbrella;
				harvest.status = GoalStatus::Available;
				GoalTaskRegistry::Get().createGoal(std::move(harvest));
				return container;
			}

			[[nodiscard]] uint32_t woodHeld(EntityID entity) const { return world->getComponent<Inventory>(entity)->getQuantity("Wood"); }

			bool treeStands(glm::vec2 at) const {
				const auto* index = executor.getChunkIndex((kLanding + at).chunk());
				return index != nullptr && index->hasNearby((kLanding + at).metersFromMiddle(), 0.1F, kTree);
			}

			void setPriority(EntityID colonist, std::string_view row, WorkPrioritySetting setting) {
				const assets::EntryLibrary& library = ecs::testing::shippedEntries();
				setWorkPriority(*world, library.workRows, colonist, library.findWorkRow(row), setting);
			}

			/// A build site clearing the tree at `at`: its region marks it.
			void clearTreeForASite(glm::vec2 at, const char* def = kTree) {
				GoalTask site;
				site.type = GoalType::Build;
				site.owner = GoalOwner::ConstructionGoalSystem;
				site.destinationPosition = kLanding;
				const uint64_t	  root = GoalTaskRegistry::Get().createGoal(std::move(site));
				const RegionThing thing{
					.kind = ecs::testing::shippedEntries().findMark("chop"),
					.defNameId = assets::AssetRegistry::Get().getDefNameId(def),
					.position = kLanding + at
				};
				marks->registry().keepRegion(
					MarkRegion{.owner = world->createEntity(), .rootGoalId = root, .footprint = rectangleFootprint(at - 2.0F, at + 2.0F)},
					std::span(&thing, 1),
					0.0
				);
			}

			/// The goal of the option his last decision selected; 0 for none.
			[[nodiscard]] uint64_t selectedGoal(EntityID colonist) const {
				const EvaluatedOption* selected = world->getComponent<DecisionTrace>(colonist)->getSelected();
				return selected != nullptr ? selected->chainGoalId : 0U;
			}

			/// How many options of his last decision are for marks.
			[[nodiscard]] int markOptions(EntityID colonist) const {
				int count = 0;
				for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
					const GoalTask* goal = GoalTaskRegistry::Get().getGoal(option.chainGoalId);
					count += goal != nullptr && goal->type == GoalType::Marked;
				}
				return count;
			}

			/// Run frames, no one arriving, until `colonist` has selected something.
			bool decide(EntityID colonist, int maxFrames = 10) {
				for (int frame = 0; frame < maxFrames && selectedGoal(colonist) == 0; ++frame) {
					world->update(0.016F);
				}
				return selectedGoal(colonist) != 0;
			}

			bool chopping(EntityID colonist) const {
				return ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "cut_marked");
			}

			float playedAFrame = 0.016F; // longer to hurry a long run

			/// Run frames, arriving each colonist at its task target at once (unless `held`, who stays on the way), until
			/// `done` holds.
			template <typename Done>
			bool runUntil(Done done, int maxFrames = 3000, EntityID held = kInvalidEntity) {
				for (int frame = 0; frame < maxFrames; ++frame) {
					world->update(playedAFrame);
					for (const EntityID taken : pendingRemoval) {
						world->destroyEntity(taken);
					}
					pendingRemoval.clear();
					for (auto [entity, task] : world->view<Task>()) {
						if (task.state == TaskState::Moving && entity != held) {
							ecs::setPosition(*world, entity, task.targetPosition);
							task.state = TaskState::Arrived;
						}
					}
					if (done()) {
						return true;
					}
				}
				return false;
			}

			std::unique_ptr<World>					   world;
			MarkSystem*								   marks = nullptr;
			assets::PlacementExecutor				   executor{assets::AssetRegistry::Get()};
			std::unordered_set<world::ChunkCoordinate> processed;
			std::vector<EntityID>					   pendingRemoval;
			std::vector<world::WorldPoint>			   cuts;
			uint32_t								   woodSetDown = 0;
			struct Drop {
				std::string		  defName;
				world::WorldPoint at;
				uint32_t		  quantity = 0;
				bool			  askedFor = false;
			};
			std::vector<Drop>		  drops;
			WildAnimals				  animals;
			ecs::testing::WiredChains chains;
		};

	} // namespace

	// Every mark offered to a colonist as a decision offers one, beside what offerMarkedWork read for him.
	struct MarkPruning {
		struct Offered {
			std::size_t		workIndex = 0;
			EvaluatedOption option;
		};

		/// What his decision reads, as things stand now.
		static AIDecisionSystem::ChainDecision decisionOf(World& world, EntityID colonist, foundation::Pcg32& draws) {
			const auto* priorities = world.getComponent<WorkPriorities>(colonist);
			return {
				.entity = colonist,
				.position = world.getComponent<Location>(colonist)->point,
				.needs = *world.getComponent<NeedsComponent>(colonist),
				.memory = *world.getComponent<Memory>(colonist),
				.currentTask = *world.getComponent<Task>(colonist),
				.inventory = *world.getComponent<Inventory>(colonist),
				.sourceReach = *world.getComponent<SourceReachMemo>(colonist),
				.actions = &world.getSystem<ActionSystem>(),
				.now = world.getSystem<TimeSystem>().simulationSeconds(),
				.priorities = priorities != nullptr && !priorities->settings.empty() ? priorities : nullptr,
				.draws = draws,
			};
		}

		/// Each Marked goal offered to `colonist` by each marked work entry, in goal id order, ranked as his decision ranks
		/// them, as things stand now.
		static std::vector<Offered> everyMark(World& world, EntityID colonist) {
			AIDecisionSystem& system = world.getSystem<AIDecisionSystem>();
			system.ensureClaimIndex();
			foundation::Pcg32					  draws = world.drawsFor(colonist, DrawPurpose::Decision);
			const AIDecisionSystem::ChainDecision decision = decisionOf(world, colonist, draws);
			system.forgetLastDecision();
			std::vector<uint64_t> goalIds;
			for (const GoalTask* goal : GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked)) {
				goalIds.push_back(goal->id);
			}
			std::ranges::sort(goalIds);
			std::vector<Offered> offered;
			DecisionTrace		 scratch;
			for (std::size_t workIndex = 0; workIndex < system.library->work.size(); ++workIndex) {
				if (system.workChains[workIndex].goalType != GoalType::Marked) {
					continue;
				}
				for (const uint64_t goalId : goalIds) {
					scratch.options.clear();
					system.offerWorkFor(decision, workIndex, *GoalTaskRegistry::Get().getGoal(goalId), scratch);
					for (EvaluatedOption& option : scratch.options) {
						system.rankChainOption(option, decision.currentTask);
						offered.push_back({.workIndex = workIndex, .option = option});
					}
				}
			}
			return offered;
		}

		/// The ceiling of `goal`'s own score for `colonist` in the walk that takes it, its thing `meters` from him, his skill read
		/// as offerMarkedWork reads it.
		static float ceiling(World& world, EntityID colonist, std::size_t workIndex, float meters, const GoalTask& goal) {
			AIDecisionSystem&  system = world.getSystem<AIDecisionSystem>();
			const std::string* skill = system.workChains[workIndex].skill;
			const float bonus = skill != nullptr ? static_cast<float>(SkillBonus::of(world.getComponent<Skills>(colonist), *skill).bonus) : 0.0F;
			foundation::Pcg32  draws = world.drawsFor(colonist, DrawPurpose::Decision);
			system.readMarkGroups(decisionOf(world, colonist, draws), workIndex);
			const std::optional<MarkedPlaceGroup> its = MarkedPlaceGroup::of(goal);
			const auto found = std::ranges::find_if(system.markGroups, [&its](const auto& taken) { return taken.group == its; });
			EXPECT_NE(found, system.markGroups.end());
			const float metersOn = AIDecisionSystem::leastMetersOn(system.workChains[workIndex], goal);
			return found == system.markGroups.end() ? 0.0F : AIDecisionSystem::markScoreCeiling(bonus, meters + metersOn, found->markBonus, found->priority);
		}

#ifdef DEVELOPMENT_BUILD
		static uint64_t marksRead(World& world) { return world.getSystem<AIDecisionSystem>().marksRead; }
#endif
	};

	// A mark is its Marked goal: placing one makes the goal, marking the thing again with its kind changes nothing, with
	// another kind replaces both, and taking the mark off, or clearing every mark, removes the goal with it.
	TEST_F(MarkedWorkTest, AMarkIsItsGoalFromPlacedToTakenOff) {
		const glm::vec2 tree{4.0F, 0.0F};
		const Mark&		placed = markTree(tree);
		const uint64_t	firstGoal = placed.goalId;
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(firstGoal);
		ASSERT_NE(goal, nullptr);
		EXPECT_EQ(goal->type, GoalType::Marked);
		EXPECT_EQ(goal->owner, GoalOwner::MarkRegistry);
		ASSERT_TRUE(goal->marked.has_value());
		EXPECT_EQ(goal->marked->key, MarkTarget{keyOf(tree)});
		EXPECT_EQ(placed.owner(), MarkOwner::Player);
		EXPECT_TRUE(marks->registry().marked(keyOf(tree)));

		const uint64_t version = marks->registry().version();
		EXPECT_EQ(markTree(tree).goalId, firstGoal) << "the same kind again";
		EXPECT_EQ(marks->registry().version(), version);

		const uint64_t againGoal = markTree(tree, "mine").goalId;
		EXPECT_NE(againGoal, firstGoal);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(firstGoal), nullptr);
		EXPECT_EQ(marks->registry().size(), 1U);
		EXPECT_EQ(marks->registry().markedOf(assets::AssetRegistry::Get().getDefNameId(kTree)), 1U);

		EXPECT_TRUE(marks->registry().unmark(keyOf(tree)));
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(againGoal), nullptr);
		EXPECT_FALSE(marks->registry().unmark(keyOf(tree)));

		// Each mark has its own goal, and keeps it through the mark system's update.
		const uint64_t oneGoal = markTree(tree).goalId;
		const uint64_t otherGoal = markTree({8.0F, 0.0F}).goalId;
		EXPECT_NE(oneGoal, otherGoal);
		world->update(0.016F);
		EXPECT_EQ(marks->registry().size(), 2U);
		EXPECT_EQ(marks->registry().markedOf(assets::AssetRegistry::Get().getDefNameId(kTree)), 2U);
		marks->registry().clear();
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked).empty());
		EXPECT_TRUE(marks->registry().empty());
		EXPECT_EQ(marks->registry().markedOf(assets::AssetRegistry::Get().getDefNameId(kTree)), 0U);
	}

	// A marked tree a colonist knows is chopped, and the cut completes its mark; one no colonist knows waits unseen.
	TEST_F(MarkedWorkTest, AMarkedTreeIsChoppedAndTheCutCompletesItsMark) {
		const glm::vec2 known{6.0F, 0.0F};
		const glm::vec2 unknown{12.0F, 0.0F};
		plantTrees({known, unknown});
		createColonist({0.0F, 0.0F}, {known});
		markTree(known);
		markTree(unknown);

		ASSERT_TRUE(runUntil([&] { return !treeStands(known); }));
		EXPECT_TRUE(runUntil([&] { return !marks->registry().marked(keyOf(known)); }, 10));
		EXPECT_TRUE(treeStands(unknown));
		ASSERT_TRUE(marks->registry().marked(keyOf(unknown)));
		EXPECT_EQ(marks->registry().find(keyOf(unknown))->wait, MarkWait::Unseen);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(marks->registry().find(keyOf(unknown))->goalId)->status, GoalStatus::NoSource);
	}

	// A marked thing removed from the world by anything else takes its mark with it.
	TEST_F(MarkedWorkTest, AMarkGoesWithItsThing) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		markTree(tree);
		world->update(0.016F);
		ASSERT_TRUE(marks->registry().marked(keyOf(tree)));

		executor.removeEntity((kLanding + tree).chunk(), kLanding + tree, kTree);
		world->update(0.016F);
		EXPECT_FALSE(marks->registry().marked(keyOf(tree)));
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked).empty());
	}

	// A rock spawned at runtime (a dev spawn, a future sapling) is an ECS entity, not in its chunk's placement index. Its
	// mark stays while it stands in a placed chunk, it is mined, the cut completes the mark, and the stone is carried in;
	// another spawned rock taken away some other way takes its mark with it.
	TEST_F(MarkedWorkTest, ASpawnedRockIsMinedThroughItsMarkWhichGoesWithIt) {
		constexpr const char* kRock = "Misc_MarkTestRock";
		assets::AssetDefinition rock;
		rock.defName = kRock;
		rock.label = "Mark Test Rock";
		assets::HarvestableCapability stone;
		stone.orderKind = "mine";
		stone.yieldDefName = "Wood";
		stone.amountMin = 2;
		stone.amountMax = 2;
		stone.durability = 10.0F;
		stone.destructive = true;
		rock.capabilities.harvestable = stone;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(rock));

		const glm::vec2 mined{6.0F, 0.0F};
		const glm::vec2 removed{8.0F, 0.0F};
		plantTrees({{12.0F, 0.0F}});
		ASSERT_EQ((kLanding + mined).chunk(), (kLanding + glm::vec2(12.0F, 0.0F)).chunk());
		const auto spawnRock = [&](glm::vec2 at) {
			const EntityID entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + at);
			world->addComponent<Appearance>(entity, Appearance{.defName = kRock});
			return entity;
		};
		const EntityID minedRock = spawnRock(mined);
		const EntityID removedRock = spawnRock(removed);
		const EntityID colonist = createColonist({0.0F, 0.0F}, {mined, removed}, kRock);
		const EntityID container = wantWood();

		markTree(removed, "mine", kRock);
		world->update(0.016F);
		ASSERT_TRUE(marks->registry().marked(keyOf(removed, kRock))) << "a spawned rock's mark was dropped as gone";
		world->destroyEntity(removedRock);
		world->update(0.016F);
		EXPECT_FALSE(marks->registry().marked(keyOf(removed, kRock)));

		markTree(mined, "mine", kRock);
		ASSERT_TRUE(runUntil([&] { return !world->isAlive(minedRock); })) << "the marked rock was never mined";
		EXPECT_TRUE(runUntil([&] { return !marks->registry().marked(keyOf(mined, kRock)); }, 10));
		EXPECT_TRUE(runUntil([&] { return world->getComponent<Inventory>(container)->getQuantity("Wood") > 0; }, 600))
			<< "the mined stone was not carried in";
		EXPECT_EQ(woodHeld(colonist), 0U);
	}

	// A site gives nothing: the work waits for a shovel, and once dug the site is gone with nothing set down.
	TEST_F(MarkedWorkTest, ASiteThatGivesNothingWaitsForAShovelAndIsDug) {
		constexpr const char* kSite = "MarkTestSite";
		auto&				  registry = assets::AssetRegistry::Get();
		assets::AssetDefinition site;
		site.defName = kSite;
		site.label = "Mark Test Site";
		site.capabilities.harvestable = assets::HarvestableCapability{
			.amountMin = 0, .amountMax = 0, .durability = 10.0F, .destructive = true, .requiredToolType = "Shovel", .orderKind = "dig", .becomes = "MarkTestHole"
		};
		registry.registerTestDefinition(std::move(site));
		assets::AssetDefinition shovel = *registry.getDefinition("TestAxe");
		shovel.defName = "TestShovel";
		shovel.toolType = "Shovel";
		registry.registerTestDefinition(std::move(shovel));

		const glm::vec2 dug{6.0F, 0.0F};
		plantTrees({{12.0F, 0.0F}});
		const EntityID entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + dug);
		world->addComponent<Appearance>(entity, Appearance{.defName = kSite});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {dug}, kSite);
		markTree(dug, "dig", kSite);
		EXPECT_FALSE(runUntil([&] { return !world->isAlive(entity); }, 300)) << "dug with no shovel";
		EXPECT_EQ(markOn(dug, kSite).wait, MarkWait::NeedsTool);

		auto& inventory = *world->getComponent<Inventory>(colonist);
		addItem(*world, inventory, "TestShovel", 1);
		ASSERT_TRUE(runUntil([&] { return !world->isAlive(entity); })) << "never dug";
		runUntil([] { return false; }, 10);
		EXPECT_FALSE(marks->registry().marked(keyOf(dug, kSite)));
		EXPECT_EQ(cuts.size(), 1U);
		EXPECT_TRUE(drops.empty());
		EXPECT_EQ(inventory.getQuantity("TestShovel"), 1U);
	}

	// A cut for a goal that wants wood takes the marked tree over a nearer unmarked one: no option of his decision is
	// on the near tree, the cut for the stocking goal included.
	TEST_F(MarkedWorkTest, AMarkedTreeBeatsANearerUnmarkedOneForACutThatWantsItsYield) {
		const glm::vec2 nearTree{3.0F, 0.0F};
		const glm::vec2 farTree{100.0F, 0.0F};
		plantTrees({nearTree, farTree});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {nearTree, farTree});
		wantWood();

		// Unmarked, the stocking cut takes the near tree.
		// How many options of his last decision that he could take are on the tree at `at`.
		const auto onTree = [&](glm::vec2 at) {
			int count = 0;
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				count += (option.status == OptionStatus::Available || option.status == OptionStatus::Selected) &&
						 option.targetPosition.has_value() && glm::length(world::offset(*option.targetPosition, kLanding + at)) < 0.5F;
			}
			return count;
		};
		ASSERT_TRUE(runUntil([&] { return onTree(nearTree) > 0; }, 60, colonist)) << "precondition: the stocking cut offers the near tree";

		*world->getComponent<Task>(colonist) = Task{};
		world->getComponent<DecisionTrace>(colonist)->options.clear();
		const uint64_t markGoal = markTree(farTree).goalId;
		ASSERT_TRUE(runUntil([&] { return onTree(farTree) > 0; }, 10, colonist));
		EXPECT_EQ(onTree(farTree), 2) << "the marked work and the stocking cut";
		EXPECT_EQ(onTree(nearTree), 0) << "a cut wanting wood took the near unmarked tree over the marked one";

		// The mark bonus reaches the marked work's option through the decision, and no other option.
		int markedOptions = 0;
		for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
			if (option.chainGoalId == markGoal) {
				++markedOptions;
				EXPECT_EQ(option.markBonus, assets::PriorityConfig::Get().getMarkBonus());
				EXPECT_FLOAT_EQ(option.score, option.computeScore());
			} else {
				EXPECT_EQ(option.markBonus, 0);
			}
		}
		EXPECT_EQ(markedOptions, 1);
		EXPECT_EQ(assets::PriorityConfig::Get().getMarkBonus(), 60);
	}

	// A decision reads the marks nearest him first and stops once none farther could outrank the best it has, so a forest
	// of marks costs it what a few do; the pick is the one offering every mark would make, however far off it is.
	TEST_F(MarkedWorkTest, ADecisionOffersOnlyTheMarksThatCouldBeItsPick) {
		std::vector<glm::vec2> forest;
		for (int column = 0; column < 20; ++column) {
			for (int row = 0; row < 20; ++row) {
				forest.push_back({10.0F + 4.0F * static_cast<float>(column), 10.0F + 4.0F * static_cast<float>(row)});
			}
		}
		// The farthest from a colonist at (5, 300) marked first.
		const std::vector<glm::vec2> far{{95.0F, 300.0F}, {85.0F, 300.0F}, {75.0F, 300.0F}};
		std::vector<glm::vec2> planted = forest;
		planted.insert(planted.end(), far.begin(), far.end());
		plantTrees(planted);
		const EntityID inForest = createColonist({47.0F, 47.5F}, forest);
		const EntityID farOff = createColonist({5.0F, 300.0F}, far);
		for (const glm::vec2& tree : planted) {
			markTree(tree);
		}
		ASSERT_TRUE(decide(inForest));
		EXPECT_EQ(selectedGoal(inForest), markOn({46.0F, 46.0F}).goalId) << "the nearest of 400";
		EXPECT_LE(markOptions(inForest), 4) << "his first decision offered the forest's marks beyond his pick";

		ASSERT_TRUE(runUntil([&] { return chopping(inForest) && chopping(farOff); }, 10, inForest));
		EXPECT_EQ(selectedGoal(inForest), markOn({46.0F, 46.0F}).goalId);
		EXPECT_LE(markOptions(inForest), 4) << "the forest's marks beyond his pick were offered";
		EXPECT_EQ(selectedGoal(farOff), markOn(far.back()).goalId) << "the nearest, though 70 m off and marked last";
		EXPECT_EQ(markOptions(farOff), 1) << "a mark 10 m farther than his pick was offered";
	}

	// No mark another decision offering every mark would offer outranks the one his decision picked, and his pick is ranked
	// as that decision ranks it, over forests drawn at random: trees needing an axe and not, a colonist knowing some of
	// them, with an axe, with one lying somewhere, or with none. A colonist who decides nothing knows every tree and holds
	// an axe, so no mark waits.
	TEST_F(MarkedWorkTest, NoMarkOfferingEveryMarkWouldOfferOutranksThePick) {
		int compared = 0;
		int marksPicked = 0;
		int fetches = 0;
		for (const uint32_t seed : {1U, 2U, 3U}) {
			for (int decider = 0; decider < 8; ++decider) {
				const bool mostNeedAnAxe = decider >= 4;
				SCOPED_TRACE(::testing::Message() << "seed " << seed << ", colonist " << decider);
				TearDown();
				SetUp();
				std::mt19937 draws(seed);
				const auto	 coordinate = [&] { return 5.0F + static_cast<float>(draws() % 1600U) / 10.0F; };
				std::vector<std::pair<glm::vec2, const char*>> things;
				for (int tree = 0; tree < 150; ++tree) {
					const glm::vec2 at{coordinate(), coordinate()};
					things.emplace_back(at, (mostNeedAnAxe ? draws() % 8U != 0 : draws() % 3U == 0) ? kAxeTree : kTree);
				}
				plantThings(things);
				auto&	   registry = assets::AssetRegistry::Get();
				const auto remember = [&](EntityID colonist, glm::vec2 at, const char* def) {
					const uint32_t id = registry.getDefNameId(def);
					world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + at, id, registry.getCapabilityMask(id));
				};
				const EntityID witness = createColonist({5.0F, 400.0F}, {});
				world->addComponent<PlayerControlled>(witness, PlayerControlled{});
				addItem(*world, *world->getComponent<Inventory>(witness), "TestAxe", 1);
				for (const auto& [at, def] : things) {
					remember(witness, at, def);
				}
				std::mt19937 own(seed * 100U + static_cast<uint32_t>(decider));
				const EntityID colonist = createColonist({5.0F + static_cast<float>(own() % 1600U) / 10.0F, 5.0F + static_cast<float>(own() % 1600U) / 10.0F}, {});
				for (const auto& [at, def] : things) {
					if (own() % 3U != 0) {
						remember(colonist, at, def);
					}
				}
				if (own() % 2U == 0) {
					addItem(*world, *world->getComponent<Inventory>(colonist), "TestAxe", 1);
				} else if (mostNeedAnAxe && own() % 4U != 0) {
					const float east = static_cast<float>(own() % 400U) / 10.0F - 20.0F;
					const float south = static_cast<float>(own() % 400U) / 10.0F - 20.0F;
					looseAxe(world::offset(kLanding, world->getComponent<Location>(colonist)->point) + glm::vec2{east, south}, colonist);
				}
				for (const auto& [at, def] : things) {
					markTree(at, "chop", def);
				}
				// A re-decision that kept his task is compared: one that started another saw the task before it, and its
				// claims are not his now.
				auto lastDecision = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
				for (int frame = 0; frame < 60; ++frame) {
					const uint64_t before = world->getComponent<Task>(colonist)->instanceId;
					world->update(0.1F);
					const DecisionTrace& trace = *world->getComponent<DecisionTrace>(colonist);
					const bool			 decided = trace.evaluatedAt != lastDecision;
					lastDecision = trace.evaluatedAt;
					const EvaluatedOption* selected = trace.getSelected();
					if (!decided || selected == nullptr || before == 0 || world->getComponent<Task>(colonist)->instanceId != before) {
						continue;
					}
					++compared;
					fetches += ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "get_tool");
					bool offeredPick = false;
					for (const auto& [workIndex, option] : MarkPruning::everyMark(*world, colonist)) {
						if (option.status != OptionStatus::Available || !option.targetReachable) {
							continue;
						}
						if (option.chainGoalId == selected->chainGoalId) {
							offeredPick = true;
							EXPECT_EQ(option.tier, selected->tier) << "frame " << frame;
							EXPECT_EQ(option.score, selected->score) << "frame " << frame;
						} else {
							EXPECT_FALSE(EvaluatedOption::higherPriority(option, *selected))
								<< "frame " << frame << ": mark goal " << option.chainGoalId << " outranks the pick " << selected->chainGoalId;
						}
					}
					const GoalTask* picked = GoalTaskRegistry::Get().getGoal(selected->chainGoalId);
					if (picked != nullptr && picked->type == GoalType::Marked) {
						++marksPicked;
						EXPECT_TRUE(offeredPick) << "frame " << frame << ": offering every mark leaves out his pick";
					}
				}
			}
		}
		EXPECT_GT(compared, 0) << "no re-decision kept its task, so nothing was compared";
		EXPECT_GT(marksPicked, 0) << "no one picked a mark";
		EXPECT_GT(fetches, 0) << "no one went for an axe";
	}

	// Of many stones to carry off, ranked by the way to each and on to where it goes, he is offered the few that could be his
	// pick, and it is the one that offering every stone would make: a stone farther off but by the edge is found. Each
	// decision compared is a colonist's first, as the in-progress bonus of a later one would hide a better stone passed over.
	TEST_F(MarkedWorkTest, OfManyStonesToCarryOffHeIsOfferedAFewAndPicksAsFromAll) {
		int walkedPast = 0;
		int mostOffered = 0;
		for (const GoalType rootType : {GoalType::Field, GoalType::Build}) {
			for (const uint32_t seed : {1U, 2U, 3U}) {
				TearDown();
				SetUp();
				defineStone();
				constexpr float			 kSize = 60.0F;
				std::mt19937			 draws(seed);
				const auto				 coordinate = [&] { return 0.5F + static_cast<float>(draws() % 590U) / 10.0F; };
				std::vector<glm::vec2>	 stones;
				std::vector<RegionThing> things;
				for (int index = 0; index < 300; ++index) {
					const float east = coordinate();
					stones.push_back({east, coordinate()});
					things.push_back(stoneToCarryOff(stones.back(), kSize));
				}
				plantTrees(stones, kStone);
				GoalTask root;
				root.type = rootType;
				root.owner = GoalOwner::ConstructionGoalSystem;
				root.destinationPosition = kLanding;
				const uint64_t rootId = GoalTaskRegistry::Get().createGoal(std::move(root));
				marks->registry().keepRegion(
					MarkRegion{.owner = world->createEntity(), .rootGoalId = rootId, .footprint = rectangleFootprint({0.0F, 0.0F}, {kSize, kSize})},
					things,
					0.0
				);
				for (int place = 0; place < 25; ++place) {
					const float		east = coordinate();
					const glm::vec2 standing{east, coordinate()};
					SCOPED_TRACE(
						::testing::Message() << (rootType == GoalType::Field ? "field" : "site") << ", seed " << seed << ", from (" << standing.x << ", "
											 << standing.y << ")"
					);
					const EntityID colonist = createColonist(standing, stones, kStone);
					ASSERT_TRUE(decide(colonist));
					mostOffered = std::max(mostOffered, markOptions(colonist));
					const EvaluatedOption& selected = *world->getComponent<DecisionTrace>(colonist)->getSelected();
					ASSERT_EQ(selected.hysteresisBonus, 0);

					// He has not moved, so without the bonus of the task he now has this ranks every stone as that decision did.
					auto all = MarkPruning::everyMark(*world, colonist);
					for (auto& [workIndex, option] : all) {
						option.hysteresisBonus = 0;
						option.score = option.computeScore();
					}
					const EvaluatedOption* nearest = nullptr;
					bool				   offeredPick = false;
					const auto			   metersTo = [&](const EvaluatedOption& each) {
						return metersApart(world->getComponent<Location>(colonist)->point, *each.targetPosition);
					};
					for (const auto& [workIndex, option] : all) {
						if (option.status != OptionStatus::Available || !option.targetReachable) {
							continue;
						}
						if (option.chainGoalId == selected.chainGoalId) {
							offeredPick = true;
							EXPECT_EQ(option.score, selected.score);
						} else {
							EXPECT_FALSE(EvaluatedOption::higherPriority(option, selected))
								<< "mark goal " << option.chainGoalId << " (" << option.score << ") outranks the pick " << selected.chainGoalId << " ("
								<< selected.score << ")";
						}
						nearest = nearest == nullptr || metersTo(option) < metersTo(*nearest) ? &option : nearest;
					}
					EXPECT_TRUE(offeredPick);
					ASSERT_NE(nearest, nullptr);
					walkedPast += nearest->chainGoalId != selected.chainGoalId;
					world->destroyEntity(colonist);
				}
			}
		}
		EXPECT_GT(walkedPast, 0) << "every pick was the nearest stone, so the way on was never put to the test";
		EXPECT_LE(mostOffered, 12);
	}

	// A mark's ceiling is never below the score its option is ranked at, and the ceiling for any mark of the kind is never
	// below a mark's own, over skill, a region's mark or a player's, the player's priorities, distance, and the way on of what is
	// carried off.
	TEST_F(MarkedWorkTest, AMarksScoreCeilingIsNeverBelowItsScore) {
		std::mt19937						   draws(1492);
		std::vector<std::pair<glm::vec2, const char*>> things;
		std::vector<glm::vec2>				   trees;
		for (int tree = 0; tree < 120; ++tree) {
			trees.push_back({5.0F + static_cast<float>(draws() % 1800U) / 10.0F, 5.0F + static_cast<float>(draws() % 1800U) / 10.0F});
			things.emplace_back(trees.back(), kTree);
		}
		// A region over a corner of the forest marks what stands and lies there; the player marks the rest.
		constexpr float			 kSize = 60.0F;
		std::vector<RegionThing> regionThings;
		std::vector<glm::vec2>	 stones;
		defineStone();
		for (int stone = 0; stone < 60; ++stone) {
			const float east = 0.5F + static_cast<float>(draws() % 590U) / 10.0F;
			stones.push_back({east, 0.5F + static_cast<float>(draws() % 590U) / 10.0F});
			things.emplace_back(stones.back(), kStone);
			regionThings.push_back(stoneToCarryOff(stones.back(), kSize));
		}
		plantThings(things);
		const EntityID colonist = createColonist({90.0F, 90.0F}, trees);
		world->addComponent<Skills>(colonist, Skills{});
		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t stoneId = registry.getDefNameId(kStone);
		for (const glm::vec2& stone : stones) {
			world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + stone, stoneId, registry.getCapabilityMask(stoneId));
		}
		for (const glm::vec2& tree : trees) {
			if (tree.x < kSize && tree.y < kSize) {
				regionThings.push_back(
					{.kind = ecs::testing::shippedEntries().findMark("chop"),
					 .defNameId = assets::AssetRegistry::Get().getDefNameId(kTree),
					 .position = kLanding + tree}
				);
			} else {
				markTree(tree);
			}
		}
		GoalTask site;
		site.type = GoalType::Build;
		site.owner = GoalOwner::ConstructionGoalSystem;
		site.destinationPosition = kLanding;
		const uint64_t root = GoalTaskRegistry::Get().createGoal(std::move(site));
		marks->registry().keepRegion(
			MarkRegion{.owner = world->createEntity(), .rootGoalId = root, .footprint = rectangleFootprint({0.0F, 0.0F}, {kSize, kSize})},
			regionThings,
			0.0
		);
		ASSERT_GT(regionThings.size(), stones.size());
		ASSERT_TRUE(decide(colonist));

		int checked = 0;
		bool regionChecked = false;
		bool playerChecked = false;
		int	 carriedChecked = 0;
		for (int round = 0; round < 8; ++round) {
			world->getComponent<Skills>(colonist)->setLevel("Harvesting", static_cast<float>(draws() % 21U));
			for (const char* row : {"fell_trees", "clear_site"}) {
				setPriority(colonist, row, workPriorityAt(1 + static_cast<int>(draws() % 9U)));
			}
			const world::WorldPoint from = world->getComponent<Location>(colonist)->point;
			for (const auto& [workIndex, option] : MarkPruning::everyMark(*world, colonist)) {
				// His running mark is offered before any is read, so its in-progress margin is no ceiling's.
				if (option.status != OptionStatus::Available || option.chainGoalId == world->getComponent<Task>(colonist)->chain.goal.goalId) {
					continue;
				}
				const GoalTask& goal = *GoalTaskRegistry::Get().getGoal(option.chainGoalId);
				const float		meters = metersApart(from, placeKeyCentre(std::get<PlaceKey>(goal.marked->key)));
				EXPECT_GE(MarkPruning::ceiling(*world, colonist, workIndex, meters, goal), option.score) << "goal " << goal.id << " at " << meters << " m";
				++checked;
				(markedFor(goal) == MarkedFor::Player ? playerChecked : regionChecked) = true;
				carriedChecked += goal.marked->kind == ecs::testing::shippedEntries().findMark("carry_off");
			}
		}
		EXPECT_GT(checked, 0);
		EXPECT_TRUE(regionChecked && playerChecked);
		EXPECT_GT(carriedChecked, 0);
	}

	// A player's mark outranks a region's by the mark bonus, so his decision takes one a few metres farther off over the
	// region's (up to 9 m or so close by).
	TEST_F(MarkedWorkTest, APlayersMarkFartherOffBeatsARegionsMarkNearer) {
		const glm::vec2 regionTree{14.0F, 10.0F};
		const glm::vec2 playerTree{20.0F, 10.0F};
		plantTrees({regionTree, playerTree});
		const EntityID colonist = createColonist({10.0F, 10.0F}, {regionTree, playerTree});
		clearTreeForASite(regionTree);
		markTree(playerTree);
		ASSERT_EQ(markOn(regionTree).owner(), MarkOwner::Region);

		ASSERT_TRUE(decide(colonist));
		EXPECT_EQ(selectedGoal(colonist), markOn(playerTree).goalId);
		EXPECT_EQ(markOptions(colonist), 1) << "the player's, read first, and the region's could not beat it";
	}

	// The walk over the marks goes on while one farther off could still win by the player's priority for its row: clearing a
	// site at 1 beats the felling 22 m nearer that he is on his way to. Switched off, a mark is never offered, and one
	// tree's row is by what its mark is for: with Clear site off the same kind of tree is still felled.
	TEST_F(MarkedWorkTest, AMarksRowDecidesWhetherItIsOfferedAndHowFarItIsWorthWalking) {
		const glm::vec2 playerTree{14.0F, 10.0F};
		const glm::vec2 siteTree{36.0F, 10.0F};
		plantTrees({playerTree, siteTree});
		const EntityID colonist = createColonist({10.0F, 10.0F}, {playerTree, siteTree});
		clearTreeForASite(siteTree);
		markTree(playerTree);
		const auto picks = [&](glm::vec2 tree) {
			return runUntil([&] { return selectedGoal(colonist) == markOn(tree).goalId; }, 60, colonist);
		};
		ASSERT_TRUE(picks(playerTree));
		setPriority(colonist, "clear_site", workPriorityAt(1));
		EXPECT_TRUE(picks(siteTree)) << "read past the nearer tree";

		setPriority(colonist, "clear_site", kWorkForbidden);
		EXPECT_TRUE(picks(playerTree));
		EXPECT_EQ(markOptions(colonist), 1);
		setPriority(colonist, "fell_trees", kWorkForbidden);
		setPriority(colonist, "clear_site", workPriorityOn());
		EXPECT_TRUE(picks(siteTree));
		EXPECT_EQ(markOptions(colonist), 1);
	}

	// Two things marked alike fall under rows of their own: Foraging off leaves the reeds, Gather plants off the berries.
	TEST_F(MarkedWorkTest, TwoThingsMarkedAlikeAreEachUnderTheirOwnRow) {
		auto& registry = assets::AssetRegistry::Get();
		for (const auto& [plant, yield] : {std::pair{"MarkTestBerries", "Carcass"}, std::pair{"MarkTestReed", "Wood"}}) {
			assets::AssetDefinition definition;
			definition.defName = plant;
			definition.label = plant;
			definition.capabilities.harvestable = assets::HarvestableCapability{};
			definition.capabilities.harvestable->orderKind = "harvest";
			definition.capabilities.harvestable->yieldDefName = yield; // the carcass is the food here
			registry.registerTestDefinition(std::move(definition));
		}
		const glm::vec2 berries{14.0F, 10.0F};
		const glm::vec2 reed{10.0F, 14.0F};
		plantThings({{berries, "MarkTestBerries"}, {reed, "MarkTestReed"}});
		const EntityID colonist = createColonist({10.0F, 10.0F}, {berries}, "MarkTestBerries");
		const uint32_t reedId = registry.getDefNameId("MarkTestReed");
		world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + reed, reedId, registry.getCapabilityMask(reedId));
		const uint64_t berriesGoal = markTree(berries, "harvest", "MarkTestBerries").goalId;
		const uint64_t reedGoal = markTree(reed, "harvest", "MarkTestReed").goalId;
		const auto	   picks = [&](uint64_t goal) { return runUntil([&] { return selectedGoal(colonist) == goal; }, 60, colonist); };

		setPriority(colonist, "foraging", kWorkForbidden);
		EXPECT_TRUE(picks(reedGoal));
		EXPECT_EQ(markOptions(colonist), 1);
		setPriority(colonist, "foraging", workPriorityOn());
		setPriority(colonist, "gather_plants", kWorkForbidden);
		EXPECT_TRUE(picks(berriesGoal));
		EXPECT_EQ(markOptions(colonist), 1);
	}

#ifdef DEVELOPMENT_BUILD
	// Of a forest of marks he reads the few nearest him whatever his priorities, and none whose row is off, a site to clear
	// among them or not: a priority for work nobody has marked is no reason to read on.
	TEST_F(MarkedWorkTest, PrioritiesDoNotMakeADecisionReadTheWholeForest) {
		std::vector<glm::vec2> forest;
		for (int column = 0; column < 40; ++column) {
			for (int row = 0; row < 50; ++row) {
				forest.push_back({10.0F + 4.0F * static_cast<float>(column), 10.0F + 4.0F * static_cast<float>(row)});
			}
		}
		std::vector<glm::vec2> trees = forest;
		const glm::vec2		   siteTree{88.0F, 48.0F};
		trees.push_back(siteTree);
		plantTrees(trees);
		const EntityID colonist = createColonist({47.0F, 47.5F}, trees);
		for (const glm::vec2& tree : forest) {
			markTree(tree);
		}
		// The most marks one decision reads, of those made in a while with `row` set and then put back.
		const auto mostRead = [&](const char* row, WorkPrioritySetting setting) {
			setPriority(colonist, row, setting);
			uint64_t most = 0;
			int		 decisions = 0;
			for (int frame = 0; frame < 30; ++frame) {
				const uint64_t before = MarkPruning::marksRead(*world);
				const auto	   decided = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
				world->update(0.1F);
				decisions += world->getComponent<DecisionTrace>(colonist)->evaluatedAt != decided;
				most = std::max(most, MarkPruning::marksRead(*world) - before);
			}
			EXPECT_GT(decisions, 2) << row;
			setPriority(colonist, row, workPriorityOn());
			return most;
		};
		EXPECT_LE(mostRead("gathering", workPriorityOn()), 4U);
		EXPECT_EQ(mostRead("gathering", kWorkForbidden), 0U);
		EXPECT_EQ(mostRead("fell_trees", kWorkForbidden), 0U);
		EXPECT_LE(mostRead("clear_site", workPriorityAt(1)), 4U);
		EXPECT_LE(mostRead("fell_trees", workPriorityAt(9)), 4U);

		clearTreeForASite(siteTree);
		EXPECT_EQ(mostRead("gathering", kWorkForbidden), 1U) << "the site's tree alone";
		EXPECT_LE(mostRead("clear_site", workPriorityAt(1)), 4U) << "the site's tree, 41 m off, before those by him";
	}

	// Two thousand marks round him cost a choice no more goal look-ups than twenty do, with a storage container to stock too.
	TEST_F(MarkedWorkTest, ADecisionLooksUpNoMoreGoalsForMoreMarks) {
		std::vector<glm::vec2> forest;
		for (int column = 0; column < 40; ++column) {
			for (int row = 0; row < 50; ++row) {
				forest.push_back({10.0F + 4.0F * static_cast<float>(column), 10.0F + 4.0F * static_cast<float>(row)});
			}
		}
		const glm::vec2 standing{47.0F, 47.5F};
		std::ranges::sort(forest, {}, [&](const glm::vec2& tree) { return glm::length(tree - standing); });
		// The most look-ups of one of his decisions, with the nearest `marked` trees marked.
		const auto mostLookUps = [&](std::size_t marked) {
			TearDown();
			SetUp();
			plantTrees(forest);
			const EntityID colonist = createColonist(standing, forest);
			wantWood();
			for (const glm::vec2& tree : std::span(forest).first(marked)) {
				markTree(tree);
			}
			auto&	 system = world->getSystem<AIDecisionSystem>();
			uint64_t most = 0;
			int		 decisions = 0;
			for (int frame = 0; frame < 30; ++frame) {
				world->update(0.1F);
				requestDecision(*world->getComponent<Task>(colonist));
				const auto	   decided = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
				const uint64_t before = GoalTaskRegistry::Get().goalLookUps;
				world->updateOnly(system, 0.016F);
				decisions += world->getComponent<DecisionTrace>(colonist)->evaluatedAt != decided;
				most = std::max(most, GoalTaskRegistry::Get().goalLookUps - before);
			}
			EXPECT_GT(decisions, 2);
			EXPECT_GT(markOptions(colonist), 0);
			return most;
		};
		const uint64_t few = mostLookUps(20);
		const uint64_t many = mostLookUps(forest.size());
		EXPECT_GT(few, 0U);
		EXPECT_LE(many, few + 20) << "for " << forest.size() << " marks";
	}

	// With his axe 50 m off, every tree between is nearer him than the one he will fell. He reads the few nearest the axe.
	TEST_F(MarkedWorkTest, ADecisionByWayOfAToolReadsOnlyTheMarksByTheTool) {
		std::vector<glm::vec2> forest;
		for (int column = 0; column < 40; ++column) {
			for (int row = 0; row < 50; ++row) {
				forest.push_back({10.0F + 4.0F * static_cast<float>(column), 10.0F + 4.0F * static_cast<float>(row)});
			}
		}
		plantTrees(forest, kAxeTree);
		const EntityID colonist = createColonist({47.0F, 47.5F}, forest, kAxeTree);
		looseAxe({97.0F, 47.5F}, colonist);
		for (const glm::vec2& tree : forest) {
			markTree(tree, "chop", kAxeTree);
		}
		uint64_t most = 0;
		for (int frame = 0; frame < 30; ++frame) {
			const uint64_t before = MarkPruning::marksRead(*world);
			world->update(0.1F);
			most = std::max(most, MarkPruning::marksRead(*world) - before);
		}
		EXPECT_EQ(selectedGoal(colonist), markOn({98.0F, 46.0F}, kAxeTree).goalId);
		EXPECT_GT(most, 0U);
		EXPECT_LE(most, 4U);
	}
#endif

	// A creature's marks are offered whatever their distance, the hunt's alone, and only to its own work; a mark on a thing
	// he has never seen is offered to no one's decision.
	TEST_F(MarkedWorkTest, AHuntIsOfferedEveryMarkedDeerAndNoTreeHeHasNotSeen) {
		std::vector<glm::vec2> forest;
		for (int tree = 0; tree < 50; ++tree) {
			forest.push_back({10.0F + static_cast<float>(tree), 30.0F});
		}
		plantTrees(forest);
		const EntityID colonist = createColonist({10.0F, 10.0F}, {});
		const EntityID nearDeer = spawnDeer({16.0F, 10.0F}, colonist);
		const EntityID farDeer = spawnDeer({90.0F, 10.0F}, colonist);
		markDeer(farDeer);
		const uint64_t nearGoal = markDeer(nearDeer).goalId;
		for (const glm::vec2& tree : forest) {
			markTree(tree);
		}
		// Someone else knows the forest, so its marks are open.
		createColonist({300.0F, 300.0F}, forest);

		ASSERT_TRUE(decide(colonist));
		EXPECT_EQ(selectedGoal(colonist), nearGoal);
		EXPECT_EQ(markOptions(colonist), 2) << "both deer, and none of the trees he has not seen";
	}

	// A marked cut's yield goes on as any carried goods do: with nothing wanting it, the armful is set down where he
	// stands as he idles; with a storage container asking for it, he carries it in.
	TEST_F(MarkedWorkTest, AMarkedCutsYieldIsSetDownUnwantedAndCarriedInWanted) {
		const glm::vec2 tree{6.0F, 0.0F};
		const glm::vec2 wanted{10.0F, 0.0F};
		plantTrees({tree, wanted});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree, wanted});
		markTree(tree);
		ASSERT_TRUE(runUntil([&] { return !treeStands(tree); }));
		EXPECT_TRUE(runUntil([&] { return woodHeld(colonist) == 0; }, 120)) << "kept an armful nothing wants";
		EXPECT_EQ(woodSetDown, 6U);
		EXPECT_FALSE(chopping(colonist));
		EXPECT_FALSE(world->getComponent<Inventory>(colonist)->leftHand.has_value()) << "his hands are free for what comes next";

		const EntityID container = wantWood();
		markTree(wanted);
		ASSERT_TRUE(runUntil([&] { return !treeStands(wanted); }));
		EXPECT_TRUE(runUntil([&] { return world->getComponent<Inventory>(container)->getQuantity("Wood") > 0; }, 600))
			<< "the cut wood was not carried in";
		EXPECT_EQ(woodSetDown, 6U) << "the wanted armful was set down";
	}

	// An armful is never held through the next marked cut: he sets it down at the stump before he starts, a pile anybody can
	// haul, and does so with a storage container wanting it too, which he carries to once no mark is left.
	TEST_F(MarkedWorkTest, AnArmfulIsSetDownBeforeTheNextMarkedCut) {
		const std::vector<glm::vec2> trees{{6.0F, 0.0F}, {9.0F, 0.0F}, {12.0F, 0.0F}};
		plantTrees(trees);
		const EntityID colonist = createColonist({0.0F, 0.0F}, trees);
		const EntityID container = wantWood();
		world->getComponent<StorageConfiguration>(container)->rules[0].minAmount = 0; // short of one, it would get the wood first
		for (const glm::vec2& tree : trees) {
			markTree(tree);
		}
		bool choppedLoaded = false;
		ASSERT_TRUE(runUntil([&] {
			const Action& action = *world->getComponent<Action>(colonist);
			choppedLoaded = choppedLoaded || (chopping(colonist) && action.isActive() && action.hasTakeSource() && woodHeld(colonist) > 0);
			return std::ranges::none_of(trees, [&](const glm::vec2& tree) { return treeStands(tree); });
		}));
		EXPECT_FALSE(choppedLoaded);
		EXPECT_EQ(woodSetDown, 12U);
		EXPECT_TRUE(runUntil([&] { return world->getComponent<Inventory>(container)->getQuantity("Wood") == 6; }, 600));
	}

	// Without it all but the last armful of a marked wood far from storage lies where it was cut.
	TEST_F(MarkedWorkTest, WhatComesOfAMarkIsHauledInFromAfarAndWhatJustLiesThereIsNot) {
		playedAFrame = ticks::kSeconds;
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition carryable = *registry.getDefinition("Wood");
		carryable.capabilities.carryable = assets::CarryableCapability{1};
		registry.registerTestDefinition(std::move(carryable));
		const std::vector<glm::vec2> trees{{96.0F, 0.0F}, {99.0F, 0.0F}};
		plantTrees(trees);
		const EntityID colonist = createColonist({90.0F, 0.0F}, trees);
		const EntityID container = wantWood();
		world->getComponent<StorageConfiguration>(container)->rules[0].minAmount = 0;
		const uint32_t wood = registry.getDefNameId("Wood");
		int setDown = 0;
		std::vector<std::pair<world::WorldPoint, Goods>> landing;
		world->getSystem<AIDecisionSystem>().setDropResourceCallback([&](Goods goods, world::WorldPoint at, world::WorldPoint) {
			landing.emplace_back(at, std::move(goods));
		});
		const auto landAll = [&] {
			for (auto& [at, goods] : landing) {
				makeLoosePile(*world, world->createEntity(), at, std::move(goods));
				world->getComponent<Memory>(colonist)->rememberWorldEntity(at, wood, registry.getCapabilityMask(wood));
				++setDown;
			}
			landing.clear();
		};
		const auto stored = [&] { return world->getComponent<Inventory>(container)->getQuantity("Wood"); };
		for (const glm::vec2& tree : trees) {
			markTree(tree);
		}
		EXPECT_TRUE(runUntil([&] {
			landAll();
			return stored() == 12;
		}, ticks::updatesFor(300.0))) << "both armfuls";
		EXPECT_EQ(setDown, 1) << "the first tree's, before the second";

		const EntityID unasked = world->createEntity();
		const world::WorldPoint at = fromLanding(96.0F, 3.0F);
		ecs::setPosition(*world, unasked, at);
		makeLoosePile(*world, unasked, wood, at, 6);
		world->getComponent<Memory>(colonist)->rememberWorldEntity(at, wood, registry.getCapabilityMask(wood));
		EXPECT_FALSE(runUntil([&] { return stored() > 12; }, ticks::updatesFor(100.0))) << "nobody asked for it";
		world->getComponent<ResourceStack>(unasked)->askedFor = true;
		ecs::storageChanged(*world);
		EXPECT_TRUE(runUntil([&] { return stored() == 18; }, ticks::updatesFor(200.0)));
		EXPECT_FALSE(std::ranges::any_of(world->getComponent<Inventory>(container)->items, &ItemStack::askedFor)) << "stored, it is like any other";
	}

	// A chopper who may haul nothing leaves each marked tree's wood where it fell, and each cut completes its mark.
	TEST_F(MarkedWorkTest, AMarkedCutWhoseGoodsAreLeftCompletesItsMark) {
		const std::vector<glm::vec2> trees{{6.0F, 0.0F}, {9.0F, 0.0F}};
		plantTrees(trees);
		const EntityID colonist = createColonist({0.0F, 0.0F}, trees);
		setPriority(colonist, "hauling", kWorkForbidden);
		wantWood();
		for (const glm::vec2& tree : trees) {
			markTree(tree);
		}
		uint32_t held = 0;
		ASSERT_TRUE(runUntil([&] {
			held = std::max(held, woodHeld(colonist));
			return marks->registry().empty();
		}));
		EXPECT_EQ(held, 0U);
		ASSERT_EQ(drops.size(), 2U);
		for (const glm::vec2& tree : trees) {
			EXPECT_FALSE(treeStands(tree));
			EXPECT_TRUE(std::ranges::any_of(drops, [&](const Drop& drop) {
				return drop.quantity == 6 && world::distanceMeters(drop.at, kLanding + tree) < 2.0;
			}));
		}
	}

	// Without it what is cut to clear a site is hauled in from as far as what the player marked.
	TEST_F(MarkedWorkTest, WhatIsCutToClearASiteIsNotAskedFor) {
		const glm::vec2 siteTree{14.0F, 10.0F};
		const glm::vec2 playerTree{20.0F, 10.0F};
		plantTrees({siteTree, playerTree});
		const EntityID colonist = createColonist({10.0F, 10.0F}, {siteTree, playerTree});
		setPriority(colonist, "hauling", kWorkForbidden);
		clearTreeForASite(siteTree);
		markTree(playerTree);
		ASSERT_TRUE(runUntil([&] { return !treeStands(siteTree) && !treeStands(playerTree) && drops.size() == 2; }));
		for (const Drop& drop : drops) {
			const bool isPlayers = world::distanceMeters(drop.at, kLanding + playerTree) < world::distanceMeters(drop.at, kLanding + siteTree);
			EXPECT_EQ(drop.askedFor, isPlayers);
		}
	}

	// A cut for another goal that lands on a marked tree completes its mark: the work the mark asked for is done.
	TEST_F(MarkedWorkTest, AStockingCutOnAMarkedTreeCompletesItsMark) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree});
		wantWood();
		const Mark& mark = markTree(tree);
		// The test sets the marked goal Blocked to hold the marked job back (its wait reads ready, so the mark system leaves
		// the status alone): only the stocking cut is offered on the tree.
		GoalTaskRegistry::Get().updateGoal(mark.goalId, [](GoalTask& goal) { goal.status = GoalStatus::Blocked; });
		bool stockingCut = false;
		ASSERT_TRUE(runUntil([&] {
			stockingCut = stockingCut ||
						  ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "cut_and_carry_in");
			return !treeStands(tree);
		}));
		EXPECT_TRUE(stockingCut);
		EXPECT_FALSE(marks->registry().marked(keyOf(tree)));
	}

	// A mark waits for the tool its cut names while no colonist who knows the tree holds one or could get one: an axe in his
	// pack ends the wait the next time tools are asked for, and one taken out starts it again, as do a colonist joining with one
	// and leaving, one he sees lying about, and one put in a storage container the colony knows.
	TEST_F(MarkedWorkTest, AMarkWaitsForTheToolItsCutNames) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree}, kAxeTree);
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree}, kAxeTree);
		markTree(tree, "chop", kAxeTree);
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool);
		EXPECT_EQ(goalStatusOf(markOn(tree, kAxeTree)), GoalStatus::Blocked);

		addItem(*world, *world->getComponent<Inventory>(colonist), "TestAxe", 1);
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None);
		EXPECT_EQ(goalStatusOf(markOn(tree, kAxeTree)), GoalStatus::Available);

		spend(*world, world->getComponent<Inventory>(colonist)->removeItem("TestAxe", 1));
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool);

		const EntityID second = createColonist({0.0F, 2.0F}, {tree}, kAxeTree);
		addItem(*world, *world->getComponent<Inventory>(second), "TestAxe", 1);
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None) << "a colonist joined with an axe";
		world->destroyEntity(second);
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool) << "he left with it";

		looseAxe({60.0F, 0.0F}, colonist);
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None) << "he has seen one lying";
		world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding + glm::vec2{60.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("TestAxe"));
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool) << "it was not there";

		assets::AssetDefinition shelf;
		shelf.defName = "TestShelf";
		shelf.capabilities.storage = assets::StorageCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(shelf));
		const EntityID container = wantWood();
		world->addComponent<Appearance>(container, Appearance{"TestShelf"});
		world->getComponent<Memory>(colonist)->rememberWorldEntity(
			world->getComponent<Location>(container)->point,
			assets::AssetRegistry::Get().getDefNameId("TestShelf"),
			static_cast<uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Storage))
		);
		addItem(*world, *world->getComponent<Inventory>(container), "TestAxe", 1);
		ecs::storageChanged(*world);
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None) << "one is in storage";
		const uint64_t waitsRead = marks->reads().waits;
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(marks->reads().waits, waitsRead) << "nothing changed";
		spend(*world, world->getComponent<Inventory>(container)->removeItem("TestAxe", 1));
		ecs::storageChanged(*world);
		world->update(0.016F);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool) << "it was taken out";
	}

	// His own axe is farther off than anyone works at, and the only other is hers: the mark says it waits for a tool, until he
	// is near enough to his own and, by way of it, to the tree, or knows of a shared one.
	TEST_F(MarkedWorkTest, AMarkSaysItWaitsForAToolWithHisOwnTooFarOff) {
		const glm::vec2 tree{kWorkDistanceLimitMeters + 14.0F, 0.0F};
		plantTrees({tree}, kAxeTree);
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree}, kAxeTree);
		const EntityID ann = createColonist({0.0F, 2.0F}, {}, kAxeTree);
		const auto	   ownLying = [&](glm::vec2 at, EntityID owner) {
			looseAxe(at, colonist);
			const EntityID pile =
				world->getSystem<ActionSystem>().loosePiles().any(*world, assets::AssetRegistry::Get().getDefNameId("TestAxe"), kLanding + at);
			setOwner(*world, pile, owner);
		};
		ownLying({kWorkDistanceLimitMeters + 20.0F, 0.0F}, colonist);
		ownLying({3.0F, 0.0F}, ann);
		markTree(tree, "chop", kAxeTree);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool);
		ecs::setPosition(*world, colonist, kLanding + glm::vec2{30.0F, 0.0F});
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None);
		ecs::setPosition(*world, colonist, kLanding);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool);
		looseAxe({40.0F, 0.0F}, colonist);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None);
	}

	// His own axe is near enough, but by way of it the one marked tree isn't: that mark waits for a tool and the one near the
	// axe doesn't, until he has walked far enough toward it, or knows of a shared one.
	TEST_F(MarkedWorkTest, AMarkTooFarByWayOfHisAxeSaysItWaitsForATool) {
		const glm::vec2 tree{600.0F, 0.0F};
		const glm::vec2 byIt{-1490.0F, 0.0F};
		plantTrees({tree, byIt}, kAxeTree);
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree, byIt}, kAxeTree);
		const glm::vec2 axeAt{-1300.0F, 0.0F};
		looseAxe(axeAt, colonist);
		const EntityID pile =
			world->getSystem<ActionSystem>().loosePiles().any(*world, assets::AssetRegistry::Get().getDefNameId("TestAxe"), kLanding + axeAt);
		setOwner(*world, pile, colonist);
		markTree(tree, "chop", kAxeTree);
		markTree(byIt, "chop", kAxeTree);
		const auto waitsAt = [&](glm::vec2 stands) {
			ecs::setPosition(*world, colonist, kLanding + stands);
			untilToolsAreAsked();
			return std::pair{markOn(tree, kAxeTree).wait, markOn(byIt, kAxeTree).wait};
		};
		EXPECT_EQ(waitsAt({0.0F, 0.0F}), std::pair(MarkWait::NeedsTool, MarkWait::None));
		EXPECT_EQ(waitsAt({-1100.0F, 0.0F}), std::pair(MarkWait::NeedsTool, MarkWait::None));
		EXPECT_EQ(waitsAt({-1250.0F, 0.0F}), std::pair(MarkWait::None, MarkWait::None));
		EXPECT_EQ(waitsAt({0.0F, 0.0F}), std::pair(MarkWait::NeedsTool, MarkWait::None));
		const uint64_t waitsRead = marks->reads().waits;
		EXPECT_EQ(waitsAt({1.0F, 0.0F}), std::pair(MarkWait::NeedsTool, MarkWait::None));
		EXPECT_EQ(marks->reads().waits, waitsRead) << "a step changes neither";
		looseAxe({4.0F, 0.0F}, colonist);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None);
	}

	// The one axe is on somebody who may not fell: the mark waits for a tool, as the work table says, until he may again. It
	// reads by the row the mark falls under, and only the marks the change reaches are read. With everybody who knows the tree
	// forbidden the tool isn't what is wrong, and it doesn't say so.
	TEST_F(MarkedWorkTest, AnAxeOnSomebodyWhoMayNotFellIsNoAxeForTheMark) {
		const glm::vec2 tree{6.0F, 0.0F};
		const glm::vec2 siteTree{12.0F, 0.0F};
		const glm::vec2 plain{9.0F, 0.0F};
		plantThings({{tree, kAxeTree}, {siteTree, kAxeTree}, {plain, kTree}});
		const EntityID holder = createColonist({0.0F, 0.0F}, {tree, siteTree}, kAxeTree);
		const EntityID other = createColonist({0.0F, 2.0F}, {tree, siteTree}, kAxeTree);
		world->getComponent<Memory>(other)->rememberWorldEntity(
			kLanding + plain, assets::AssetRegistry::Get().getDefNameId(kTree), static_cast<uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Harvestable))
		);
		addItem(*world, *world->getComponent<Inventory>(holder), "TestAxe", 1);
		clearTreeForASite(siteTree, kAxeTree);
		markTree(tree, "chop", kAxeTree);
		markTree(plain, "chop", kTree);
		const auto readsIn = [&] {
			const uint64_t before = marks->reads().waits;
			untilToolsAreAsked();
			return marks->reads().waits - before;
		};
		untilToolsAreAsked();
		ASSERT_EQ(markOn(siteTree, kAxeTree).owner(), MarkOwner::Region);
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None);

		setPriority(holder, "fell_trees", kWorkForbidden);
		EXPECT_EQ(readsIn(), 1U);
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool);
		EXPECT_EQ(markOn(siteTree, kAxeTree).wait, MarkWait::None) << "clearing a site is another row";
		EXPECT_EQ(markOn(plain, kTree).wait, MarkWait::None) << "it takes no tool";
		setPriority(other, "stock_tools", kWorkForbidden);
		setPriority(other, "fell_trees", workPriorityAt(1));
		EXPECT_EQ(readsIn(), 0U) << "nobody may do more or less";
		setPriority(other, "fell_trees", kWorkForbidden);
		EXPECT_EQ(readsIn(), 1U);
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None) << "nobody who knows it may fell";
		setPriority(holder, "fell_trees", workPriorityOn());
		EXPECT_EQ(readsIn(), 1U);
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::None);
		spend(*world, world->getComponent<Inventory>(holder)->removeItem("TestAxe", 1));
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool);
		setPriority(holder, "fell_trees", kWorkForbidden);
		untilToolsAreAsked();
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool) << "forbidden or not, there is none";
	}

	// A tool somebody could have now, or could have no longer, reads only the marks that can change: a second colonist seeing
	// the axe reads none of those the first could already cut, but the one only he has a way to.
	TEST_F(MarkedWorkTest, AToolGainedOrLostReadsOnlyTheMarksItCanChange) {
		std::vector<glm::vec2> trees;
		for (int tree = 0; tree < 10; ++tree) {
			trees.push_back({5.0F + (3.0F * static_cast<float>(tree)), 0.0F});
		}
		plantTrees(trees, kAxeTree);
		const EntityID first = createColonist({0.0F, 0.0F}, trees, kAxeTree);
		const EntityID second = createColonist({0.0F, 2.0F}, trees, kAxeTree);
		for (const glm::vec2 tree : trees) {
			markTree(tree, "chop", kAxeTree);
		}
		untilToolsAreAsked();
		ASSERT_EQ(markOn(trees.front(), kAxeTree).wait, MarkWait::NeedsTool);
		const auto readsIn = [&] {
			const uint64_t before = marks->reads().waits;
			untilToolsAreAsked();
			return marks->reads().waits - before;
		};
		const glm::vec2 axe{60.0F, 0.0F};
		const auto		forget = [&](EntityID who) {
			 world->getComponent<Memory>(who)->forgetWorldEntity(kLanding + axe, assets::AssetRegistry::Get().getDefNameId("TestAxe"));
		};
		looseAxe(axe, first);
		EXPECT_EQ(readsIn(), 10U);
		EXPECT_EQ(markOn(trees.front(), kAxeTree).wait, MarkWait::None);
		looseAxe(axe, second);
		EXPECT_EQ(readsIn(), 0U);
		forget(second);
		EXPECT_EQ(readsIn(), 10U);

		world->getComponent<SourceReachMemo>(first)->recordVerdict(placeKey(kLanding + trees.front(), assets::AssetRegistry::Get().getDefNameId(kAxeTree)), {}, 0);
		EXPECT_EQ(readsIn(), 1U);
		ASSERT_EQ(markOn(trees.front(), kAxeTree).wait, MarkWait::Unreachable);
		looseAxe(axe, second);
		EXPECT_EQ(readsIn(), 1U);
		EXPECT_EQ(markOn(trees.front(), kAxeTree).wait, MarkWait::None);

		forget(first);
		forget(second);
		EXPECT_EQ(readsIn(), 10U);
		EXPECT_EQ(markOn(trees.front(), kAxeTree).wait, MarkWait::NeedsTool);
		EXPECT_EQ(readsIn(), 0U);
	}

	// A mark on a regrowing plant waits to ripen, and reads ripe the update its regrowth runs out, read nowhere between.
	TEST_F(MarkedWorkTest, AMarkOnARegrowingPlantWaitsToRipen) {
		const glm::vec2 bush{6.0F, 0.0F};
		plantTrees({bush}, kBush);
		createColonist({0.0F, 0.0F}, {bush}, kBush);
		const uint32_t bushId = assets::AssetRegistry::Get().getDefNameId(kBush);
		const double   ripe = simulationSeconds(*world) + 2.0;
		executor.startRegrowth(kLanding + bush, bushId, simulationSeconds(*world), 2.0);
		markTree(bush, "harvest", kBush);
		world->update(0.016F);
		EXPECT_EQ(markOn(bush, kBush).wait, MarkWait::NotRipe);
		EXPECT_EQ(goalStatusOf(markOn(bush, kBush)), GoalStatus::Blocked);

		const uint64_t waitsRead = marks->reads().waits;
		int			   frames = 0;
		while (simulationSeconds(*world) < ripe && frames < 100000) {
			world->update(0.016F);
			++frames;
			ASSERT_EQ(markOn(bush, kBush).wait, simulationSeconds(*world) < ripe ? MarkWait::NotRipe : MarkWait::None);
		}
		ASSERT_GE(simulationSeconds(*world), ripe);
		EXPECT_EQ(marks->reads().waits, waitsRead + 1) << "read once, when it ripened";
	}

	// The mark system reads no mark while nothing changes, however many there are: neither its wait nor its thing.
	TEST_F(MarkedWorkTest, MarksAreNotReadWhileNothingChanges) {
		std::vector<glm::vec2> trees;
		for (int index = 0; index < 200; ++index) {
			trees.emplace_back(4.0F + static_cast<float>(index % 20), 4.0F + static_cast<float>(index / 20));
		}
		plantTrees(trees, kAxeTree);
		createColonist({0.0F, 0.0F}, trees, kAxeTree);
		for (const glm::vec2& tree : trees) {
			markTree(tree, "chop", kAxeTree);
		}
		world->update(0.016F);
		ASSERT_EQ(markOn(trees.front(), kAxeTree).wait, MarkWait::NeedsTool);
		world->update(0.016F);
		const MarkSystem::Reads before = marks->reads();
		for (int frame = 0; frame < 60; ++frame) {
			world->update(0.016F);
		}
		EXPECT_EQ(marks->reads().waits, before.waits);
		EXPECT_EQ(marks->reads().goneChecks, before.goneChecks);
	}

	// A colonist learning a marked thing, or forgetting it, reads that mark's wait the same update and no other; his
	// memory cleared reads every one.
	TEST_F(MarkedWorkTest, AColonistLearningOrForgettingAThingReadsItsMark) {
		const glm::vec2 tree{6.0F, 0.0F};
		const glm::vec2 other{8.0F, 0.0F};
		plantTrees({tree, other});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		markTree(tree);
		markTree(other);
		world->update(0.016F);
		ASSERT_EQ(markOn(tree).wait, MarkWait::Unseen);

		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t id = registry.getDefNameId(kTree);
		Memory&		   memory = *world->getComponent<Memory>(colonist);
		uint64_t	   waitsRead = marks->reads().waits;
		memory.rememberWorldEntity(kLanding + tree, id, registry.getCapabilityMask(id));
		world->update(0.016F);
		EXPECT_EQ(markOn(tree).wait, MarkWait::None);
		EXPECT_EQ(markOn(other).wait, MarkWait::Unseen);
		EXPECT_EQ(marks->reads().waits, waitsRead + 1) << "only the mark on what he learned";

		waitsRead = marks->reads().waits;
		memory.forgetWorldEntity(kLanding + tree, id);
		world->update(0.016F);
		EXPECT_EQ(markOn(tree).wait, MarkWait::Unseen);
		EXPECT_EQ(marks->reads().waits, waitsRead + 1) << "only the mark on what he forgot";

		memory.rememberWorldEntity(kLanding + other, id, registry.getCapabilityMask(id));
		world->update(0.016F);
		ASSERT_EQ(markOn(other).wait, MarkWait::None);
		waitsRead = marks->reads().waits;
		memory.clear();
		world->update(0.016F);
		EXPECT_EQ(markOn(other).wait, MarkWait::Unseen);
		EXPECT_EQ(marks->reads().waits, waitsRead + 2) << "a cleared memory reads every mark";
	}

	// More changes to a colonist's memory in one update than its change log holds read every mark.
	TEST_F(MarkedWorkTest, MoreMemoryChangesThanTheLogHoldsReadEveryMark) {
		const std::vector<glm::vec2> trees{{6.0F, 0.0F}, {8.0F, 0.0F}, {10.0F, 0.0F}};
		plantTrees(trees);
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		for (const glm::vec2& tree : trees) {
			markTree(tree);
		}
		world->update(0.016F);
		const uint64_t waitsRead = marks->reads().waits;

		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t id = registry.getDefNameId(kTree);
		Memory&		   memory = *world->getComponent<Memory>(colonist);
		for (std::size_t index = 0; index <= PlaceKeyChangeLog::kCapacity; ++index) {
			const glm::vec2 at{20.0F + static_cast<float>(index % 40) * 0.5F, 20.0F + static_cast<float>(index / 40) * 0.5F};
			memory.rememberWorldEntity(kLanding + at, id, registry.getCapabilityMask(id));
		}
		memory.rememberWorldEntity(kLanding + trees.front(), id, registry.getCapabilityMask(id));
		world->update(0.016F);
		EXPECT_EQ(markOn(trees.front()).wait, MarkWait::None);
		EXPECT_EQ(marks->reads().waits, waitsRead + trees.size());
	}

	// A colonist first seeing a marked creature reads its mark the update he sees it.
	TEST_F(MarkedWorkTest, AColonistSeeingAMarkedDeerReadsItsMark) {
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID deer = spawnDeer({6.0F, 0.0F});
		markDeer(deer);
		world->update(0.016F);
		ASSERT_EQ(marks->registry().find(animalOf(deer))->wait, MarkWait::Unseen);
		world->getComponent<Memory>(colonist)->rememberDynamicEntity(
			animalOf(deer), assets::AssetRegistry::Get().getDefNameId(kDeer), kLanding + glm::vec2(6.0F, 0.0F), simulationSeconds(*world)
		);
		world->update(0.016F);
		EXPECT_EQ(marks->registry().find(animalOf(deer))->wait, MarkWait::None);
	}

	// A route verdict found on a marked thing reads it unreachable the update it is recorded, and forgotten, ready again.
	TEST_F(MarkedWorkTest, ARouteVerdictOnAMarkedThingReadsItsMark) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree});
		markTree(tree);
		world->update(0.016F);
		ASSERT_EQ(markOn(tree).wait, MarkWait::None);

		SourceReachMemo& reach = *world->getComponent<SourceReachMemo>(colonist);
		Memory&			 memory = *world->getComponent<Memory>(colonist);
		reach.recordVerdict(keyOf(tree), {.beliefVersion = memory.beliefVersion}, 0);
		world->update(0.016F);
		EXPECT_EQ(markOn(tree).wait, MarkWait::Unreachable);

		reach.keep({.beliefVersion = memory.beliefVersion + 1}, 0);
		world->update(0.016F);
		EXPECT_EQ(markOn(tree).wait, MarkWait::None);
	}

	// A chunk placed again without the marked thing drops its mark; one placed again with it keeps the mark.
	TEST_F(MarkedWorkTest, AChunkPlacedAgainWithoutItsThingDropsItsMark) {
		const glm::vec2 felled{6.0F, 0.0F};
		const glm::vec2 standing{8.0F, 0.0F};
		plantTrees({felled, standing});
		markTree(felled);
		markTree(standing);
		world->update(0.016F);
		executor.unloadChunk((kLanding + felled).chunk());
		world->update(0.016F);
		ASSERT_TRUE(marks->registry().marked(keyOf(felled))) << "an unplaced chunk says nothing";

		plantTrees({standing});
		world->update(0.016F);
		EXPECT_FALSE(marks->registry().marked(keyOf(felled)));
		EXPECT_TRUE(marks->registry().marked(keyOf(standing)));
	}

	// A creature's mark stays, its wait unread, while entities with a Location come and go around it, and whether it is there
	// is never looked at: only its death ends its mark.
	TEST_F(MarkedWorkTest, ACreatureMarkStaysQuietWhileOtherThingsComeAndGo) {
		createColonist({0.0F, 0.0F}, {});
		const EntityID deer = spawnDeer({6.0F, 0.0F});
		markDeer(deer);
		world->update(0.016F);
		const MarkSystem::Reads before = marks->reads();
		for (int round = 0; round < 5; ++round) {
			const EntityID passing = world->createEntity();
			ecs::setPosition(*world, passing, kLanding + glm::vec2(12.0F, 0.0F));
			world->update(0.016F);
			world->destroyEntity(passing);
			world->update(0.016F);
		}
		EXPECT_TRUE(marks->registry().marked(animalOf(deer)));
		EXPECT_EQ(marks->registry().find(animalOf(deer))->wait, MarkWait::Unseen);
		EXPECT_EQ(marks->reads().waits, before.waits);
		EXPECT_EQ(marks->reads().goneChecks, before.goneChecks);
	}

	// A chunk that unloads says nothing of what stands in it: the mark on a thing there stays, its goal with it, and is
	// still there once the chunk is placed again.
	TEST_F(MarkedWorkTest, AMarkSurvivesItsChunkUnloading) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		const uint64_t goal = markTree(tree).goalId;
		world->update(0.016F);
		executor.unloadChunk((kLanding + tree).chunk());
		for (int frame = 0; frame < 40; ++frame) {
			world->update(0.016F);
		}
		ASSERT_TRUE(marks->registry().marked(keyOf(tree)));
		EXPECT_NE(GoalTaskRegistry::Get().getGoal(goal), nullptr);
		plantTrees({tree});
		world->update(0.016F);
		EXPECT_TRUE(marks->registry().marked(keyOf(tree)));
	}

	// Taking a mark off stops its work at once, a cut under way included, and the tree stands.
	TEST_F(MarkedWorkTest, TakingAMarkOffStopsItsWork) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({20.0F, 0.0F}, {tree});
		markTree(tree);
		ASSERT_TRUE(runUntil([&] { return chopping(colonist); }, 60, colonist));
		marks->registry().unmark(keyOf(tree));
		EXPECT_TRUE(runUntil([&] { return !chopping(colonist); }, 60, colonist)) << "kept walking to a tree no longer marked";
		EXPECT_TRUE(treeStands(tree));

		const uint64_t goal = markTree(tree).goalId;
		ASSERT_TRUE(runUntil([&] { return chopping(colonist) && world->getComponent<Action>(colonist)->isActive(); }))
			<< "precondition: he starts the cut";
		EXPECT_EQ(markTree(tree).goalId, goal);
		for (int frame = 0; frame < 5; ++frame) {
			world->update(0.016F);
		}
		EXPECT_TRUE(chopping(colonist) && world->getComponent<Action>(colonist)->isActive()) << "marking it again stopped the cut";
		marks->registry().unmark(keyOf(tree));
		EXPECT_TRUE(runUntil([&] { return !chopping(colonist); }, 10)) << "kept cutting a tree no longer marked";
		EXPECT_TRUE(treeStands(tree));
	}

	// A marked tree that is an hour's felling and more, cut part-way at 10x.
	class PutDownCutTest : public MarkedWorkTest {
	  protected:
		static constexpr const char* kOak = "Flora_MarkTestOak";
		static constexpr float		 kDurability = 600.0F;
		static constexpr glm::vec2	 kBegun{6.0F, 0.0F};
		static constexpr glm::vec2	 kFresh{38.0F, 0.0F};

		void SetUp() override {
			MarkedWorkTest::SetUp();
			assets::AssetDefinition oak;
			oak.defName = kOak;
			oak.label = "Mark Test Oak";
			assets::HarvestableCapability cap;
			cap.orderKind = "chop";
			cap.yieldDefName = "Wood";
			cap.amountMin = 6;
			cap.amountMax = 6;
			cap.durability = kDurability;
			cap.destructive = true;
			oak.capabilities.harvestable = cap;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(oak));
			plantTrees({kBegun, kFresh}, kOak);
			playedAFrame = 0.16F;
		}

		/// A colonist with needs to meet, who knows both oaks.
		EntityID createChopper(glm::vec2 position) {
			const EntityID colonist = createColonist(position, {kBegun, kFresh}, kOak);
			world->addComponent<Appearance>(colonist, Appearance{.defName = "Human"});
			return colonist;
		}

		[[nodiscard]] CutWork& cutWork() { return world->getSystem<ActionSystem>().cutWork(); }
		[[nodiscard]] float	   workDone() { return cutWork().doneOn(keyOf(kBegun, kOak)); }

		[[nodiscard]] bool cuttingBegun(EntityID colonist) const {
			return chopping(colonist) && world->getComponent<Action>(colonist)->isActive() &&
				   world->getComponent<Task>(colonist)->chain.goal.goalId == markOn(kBegun, kOak).goalId;
		}

		/// `colonist` fells kBegun, marked, until a little over half of it is done.
		void fellHalf(EntityID colonist) {
			markTree(kBegun, "chop", kOak);
			ASSERT_TRUE(runUntil([&] { return workDone() > 0.5F * kDurability; })) << "precondition: the felling gets half-way";
			ASSERT_TRUE(cuttingBegun(colonist));
		}

		void setBladder(EntityID colonist, float value) { world->getComponent<NeedsComponent>(colonist)->get("bladder").value = value; }
	};

	// A need he would only seek to waits for the tree; an urgent one puts it down, with nothing given for the half that is
	// cut. Relieved right beside a tree nobody has touched, he goes back to the one with less left, does only that, and it
	// gives its wood once.
	TEST_F(PutDownCutTest, AnUrgentNeedPutsAFellingDownAndHeComesBackForTheWorkLeft) {
		const EntityID colonist = createChopper({0.0F, 0.0F});
		ASSERT_NO_FATAL_FAILURE(fellHalf(colonist));
		setBladder(colonist, 28.0F);
		runUntil([] { return false; }, 10);
		ASSERT_TRUE(cuttingBegun(colonist)) << "an ordinary need put the felling down";

		setBladder(colonist, 19.0F);
		ASSERT_TRUE(runUntil([&] { return !cuttingBegun(colonist); }, 2)) << "the urgent need waited for the felling";
		const float done = workDone();
		EXPECT_GT(done, 0.5F * kDurability) << "the tree lost its work when he put it down";
		EXPECT_TRUE(cuts.empty());
		EXPECT_EQ(woodHeld(colonist), 0U) << "a part-felled tree gave wood";

		ASSERT_TRUE(runUntil([&] { return ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "human/urinate"); }, 60));
		ecs::setPosition(*world, colonist, kLanding + (kFresh - glm::vec2{1.0F, 0.0F}));
		markTree(kFresh, "chop", kOak);
		ASSERT_TRUE(runUntil([&] { return chopping(colonist) && world->getComponent<Action>(colonist)->isActive(); }, 60));
		ASSERT_TRUE(cuttingBegun(colonist)) << "he began another tree beside him with this one half felled";
		EXPECT_NEAR(world->getComponent<Action>(colonist)->duration, (kDurability - done) / harvestWorkRate(0.0F), 0.1F);

		marks->registry().unmark(keyOf(kFresh, kOak));
		ASSERT_TRUE(runUntil([&] { return !cuts.empty(); })) << "the tree never fell";
		runUntil([] { return false; }, 5);
		EXPECT_EQ(cuts.size(), 1U);
		EXPECT_EQ(workDone(), 0.0F);
		uint32_t wood = woodHeld(colonist) + woodSetDown;
		for (const Drop& drop : drops) {
			wood += drop.defName == "Wood" ? drop.quantity : 0U;
		}
		EXPECT_EQ(wood, 6U) << "a tree felled in two goes gives what one felled at once does";
	}

	// A mark taken off stops the felling in the next update.
	TEST_F(PutDownCutTest, AMarkTakenOffStopsTheFellingInTheNextUpdate) {
		const EntityID colonist = createChopper({0.0F, 0.0F});
		markTree(kBegun, "chop", kOak);
		ASSERT_TRUE(runUntil([&] { return cuttingBegun(colonist); }));
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_TRUE(chopping(colonist));
		marks->registry().unmark(keyOf(kBegun, kOak));
		world->update(0.016F);
		EXPECT_FALSE(chopping(colonist));
		EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
	}

	// The work is the tree's: it outlives the colonist who did it and its chunk unloading, whoever cuts next does only what
	// is left, at his own rate, and it goes with the tree.
	TEST_F(PutDownCutTest, TheWorkOnATreeIsLeftForWhoeverCutsNext) {
		const EntityID first = createChopper({0.0F, 0.0F});
		ASSERT_NO_FATAL_FAILURE(fellHalf(first));
		setBladder(first, 5.0F);
		ASSERT_TRUE(runUntil([&] { return !cuttingBegun(first); }, 2)) << "the critical need waited for the felling";
		const float done = workDone();
		world->destroyEntity(first);
		executor.unloadChunk((kLanding + kBegun).chunk());
		runUntil([] { return false; }, 5);
		plantTrees({kBegun, kFresh}, kOak);
		EXPECT_FLOAT_EQ(workDone(), done);

		const EntityID second = createChopper({0.0F, 0.0F});
		Skills		   skills;
		skills.setLevel("Harvesting", 10.0F);
		world->addComponent<Skills>(second, skills);
		ASSERT_TRUE(runUntil([&] { return cuttingBegun(second); }, 60));
		EXPECT_NEAR(world->getComponent<Action>(second)->duration, (kDurability - done) / harvestWorkRate(10.0F), 0.1F);

		marks->registry().unmark(keyOf(kBegun, kOak));
		ASSERT_TRUE(runUntil([&] { return !chopping(second); }, 10));
		EXPECT_GT(workDone(), done) << "a mark taken off took the work with it";
		// Removed while its mark stands, then with no mark left, and nothing is added to one that is gone.
		markTree(kFresh, "chop", kOak);
		const PlaceKey fresh = keyOf(kFresh, kOak);
		cutWork().start(fresh);
		cutWork().add(fresh, 100.0F);
		world->destroyEntity(second);
		for (const glm::vec2 tree : {kFresh, kBegun}) {
			executor.removeEntity((kLanding + tree).chunk(), kLanding + tree, kOak);
			world->update(0.016F);
			cutWork().add(keyOf(tree, kOak), 1.0F);
			EXPECT_FALSE(cutWork().all().contains(keyOf(tree, kOak)));
		}
	}

	// Two trees both begun, each with more work saved than the walk to it: the walk and the work left still decide.
	TEST_F(PutDownCutTest, OfTwoBegunTreesTheWalkAndTheWorkLeftDecide) {
		markTree(kFresh, "chop", kOak); // the lower goal id, which wins a tie
		markTree(kBegun, "chop", kOak);
		for (const glm::vec2 tree : {kFresh, kBegun}) {
			cutWork().start(keyOf(tree, kOak));
			cutWork().add(keyOf(tree, kOak), 400.0F);
		}
		const EntityID first = createChopper({0.0F, 0.0F});
		ASSERT_TRUE(decide(first));
		EXPECT_EQ(selectedGoal(first), markOn(kBegun, kOak).goalId) << "as much left on both, and he went to the farther";
		world->destroyEntity(first);

		cutWork().add(keyOf(kFresh, kOak), 190.0F);
		const EntityID second = createChopper({0.0F, 0.0F});
		ASSERT_TRUE(decide(second));
		EXPECT_EQ(selectedGoal(second), markOn(kFresh, kOak).goalId) << "the nearer has far more left";
	}

	// Other work never leaves a tree half felled, however much better it scores: a site's clearing, which his next decision
	// would take first, waits for it.
	TEST_F(PutDownCutTest, OtherWorkWaitsForAFelling) {
		const EntityID colonist = createChopper({0.0F, 0.0F});
		ASSERT_NO_FATAL_FAILURE(fellHalf(colonist));
		clearTreeForASite(kFresh, kOak);
		setPriority(colonist, "clear_site", workPriorityAt(1));
		setPriority(colonist, "fell_trees", workPriorityAt(9));
		requestDecision(*world->getComponent<Task>(colonist));
		runUntil([] { return false; }, 1);
		EXPECT_EQ(selectedGoal(colonist), markOn(kFresh, kOak).goalId) << "precondition: the site's clearing outranks it";
		EXPECT_TRUE(cuttingBegun(colonist)) << "other work took him off a tree half felled";
	}

	// A marked deer a colonist has seen is hunted: the kill takes the deer out of the world and leaves one carcass where it
	// fell, and completes the mark.
	TEST_F(MarkedWorkTest, AMarkedDeerIsHuntedAndLeavesACarcass) {
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID deer = spawnDeer({6.0F, 0.0F}, colonist);
		const Mark&	   mark = markDeer(deer);
		ASSERT_NE(mark.creature(), nullptr);
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(mark.goalId);
		ASSERT_NE(goal, nullptr);
		const AnimalKey animal = animalOf(deer);
		EXPECT_EQ(goal->marked->key, MarkTarget{animal});

		world::WorldPoint fell;
		ASSERT_TRUE(runUntil([&] {
			if (const auto* standing = world->isAlive(deer) ? world->getComponent<Location>(deer) : nullptr) {
				fell = standing->point;
			}
			return !world->isAlive(deer);
		})) << "the deer was never killed";
		EXPECT_EQ(carcassesDropped(), 1U);
		ASSERT_FALSE(drops.empty());
		EXPECT_LT(glm::length(world::offset(drops.back().at, fell)), 0.01F) << "the carcass is left where the deer fell";
		EXPECT_TRUE(drops.back().askedFor);
		EXPECT_FALSE(marks->registry().marked(animal));
		EXPECT_FALSE(world->getComponent<Memory>(colonist)->knowsDynamicEntity(animal)) << "a dead deer is still remembered";
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked).empty());
		EXPECT_TRUE(runUntil([&] { return !hunting(colonist); }, 10));
	}

	// A deer decides as a graze starts and as it ends, and not between.
	TEST_F(MarkedWorkTest, ADeerDecidesAsItsActionStartsAndEndsAndNotBetween) {
		const EntityID deer = spawnDeer({6.0F, 0.0F});
		const Action&  action = *world->getComponent<Action>(deer);
		auto&		   decisions = world->getSystem<AIDecisionSystem>();
		decisions.resetDecisionCounts();
		uint64_t acts = 0;
		bool	 acting = action.isActive();
		ASSERT_TRUE(runUntil([&] {
			acts += action.isActive() && !acting ? 1U : 0U;
			acting = action.isActive();
			return acts >= 5;
		}));
		world->update(0.001F);
		const DecisionCounts& counts = decisions.decisionCounts();
		EXPECT_LE(counts.of(MoverKind::Animal, DecisionCause::ActionStarted).made, acts + 1U);
		EXPECT_GE(counts.of(MoverKind::Animal, DecisionCause::ActionStarted).made, acts - 1U);
		EXPECT_EQ(counts.of(MoverKind::Animal, DecisionCause::Look).made, 0U);
		EXPECT_EQ(counts.of(MoverKind::Animal, DecisionCause::WorkLost).made, 0U);
	}

	// While the hunter's kill runs the deer stands still: it drops what it was doing and takes up nothing new, across
	// more than one of its decisions.
	TEST_F(MarkedWorkTest, AHuntedDeerHoldsStillWhileItIsKilled) {
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID deer = spawnDeer({6.0F, 0.0F}, colonist);
		markDeer(deer);
		ASSERT_TRUE(runUntil([&] { return killing(colonist); })) << "precondition: the kill starts";
		world->update(0.016F);
		const world::WorldPoint standing = world->getComponent<Location>(deer)->point;
		int						heldFrames = 0;
		for (; heldFrames < 3000 && killing(colonist); ++heldFrames) {
			world->update(0.016F);
			if (!world->isAlive(deer)) {
				break;
			}
			ASSERT_FALSE(world->getComponent<Task>(deer)->isActive()) << "the deer took up a task while it was killed";
			ASSERT_FALSE(world->getComponent<MovementTarget>(deer)->active);
			ASSERT_EQ(world->getComponent<Location>(deer)->point, standing);
		}
		EXPECT_GT(heldFrames, 300) << "the kill was over before the deer decided again";
		EXPECT_FALSE(world->isAlive(deer));
	}

	// Taking a hunt mark off stops the hunt under way, the deer lives, and once the kill is off it goes on grazing.
	TEST_F(MarkedWorkTest, TakingAHuntMarkOffStopsTheHuntAndTheDeerGoesOn) {
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID deer = spawnDeer({6.0F, 0.0F}, colonist);
		markDeer(deer);
		ASSERT_TRUE(runUntil([&] { return killing(colonist); })) << "precondition: the kill starts";
		marks->registry().unmark(animalOf(deer));
		EXPECT_TRUE(runUntil([&] { return !hunting(colonist); }, 10)) << "kept hunting a deer no longer marked";
		EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
		EXPECT_TRUE(runUntil([&] { return world->getComponent<Task>(deer)->isActive(); }, 600))
			<< "the deer stood held after the hunt stopped";
		EXPECT_TRUE(world->isAlive(deer));
		EXPECT_EQ(carcassesDropped(), 0U);
	}

	// A hunt mark waits unseen until a colonist has seen the deer. It stays when the deer is taken out of the simulation, as it
	// was, and goes with its death.
	TEST_F(MarkedWorkTest, AHuntMarkWaitsUnseenAndGoesOnlyWithItsDeersDeath) {
		createColonist({0.0F, 0.0F}, {});
		const EntityID	deer = spawnDeer({6.0F, 0.0F});
		const AnimalKey animal = animalOf(deer);
		const uint64_t	goal = markDeer(deer).goalId;
		markTree({20.0F, 0.0F});
		world->update(0.016F);
		ASSERT_TRUE(marks->registry().marked(animal));
		EXPECT_EQ(marks->registry().find(animal)->wait, MarkWait::Unseen);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(goal)->status, GoalStatus::NoSource);
		// One store, places first, then creatures (MarkTarget's order).
		ASSERT_EQ(marks->registry().all().size(), 2U);
		EXPECT_TRUE(std::holds_alternative<PlaceKey>(marks->registry().all().begin()->first));
		EXPECT_TRUE(std::holds_alternative<AnimalKey>(std::prev(marks->registry().all().end())->first));

		world->destroyEntity(deer);
		world->update(0.016F);
		ASSERT_TRUE(marks->registry().marked(animal));
		EXPECT_EQ(marks->registry().find(animal)->goalId, goal);
		EXPECT_EQ(marks->registry().find(animal)->wait, MarkWait::Unseen);

		// Gone before the first look at its new mark, too.
		const EntityID	brief = spawnDeer({-6.0F, 0.0F});
		const AnimalKey briefKey = animalOf(brief);
		markDeer(brief);
		world->destroyEntity(brief);
		world->update(0.016F);
		EXPECT_TRUE(marks->registry().marked(briefKey));

		marks->killed(animal);
		EXPECT_FALSE(marks->registry().marked(animal));
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(goal), nullptr);
	}

	// A deer taken out of the simulation and put back under another entity is the same deer: it still has its mark and the
	// colonist's sighting of it, and he claims it anew by the same key. The deer in its old index has none of them. While it is
	// away nobody is offered the hunt. Its death ends all three.
	TEST_F(MarkedWorkTest, ADeerPutBackHasItsMarkItsSightingAndItsClaim) {
		const EntityID	colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID	deer = spawnDeer({6.0F, 0.0F}, colonist);
		const AnimalKey animal = animalOf(deer);
		const uint64_t	goal = markDeer(deer).goalId;
		const auto		memory = [&]() -> const Memory& { return *world->getComponent<Memory>(colonist); };
		const auto		claimsIt = [&](const AnimalKey& key) {
			 return std::ranges::any_of(world->getComponent<Task>(colonist)->claims, [&](const Claim& claim) {
				 return claim.kind() == ClaimKind::Use && claim.target() == ClaimTarget(key);
			 });
		};
		ASSERT_TRUE(runUntil([&] { return hunting(colonist) && claimsIt(animal); }, 60, colonist)) << "precondition: he sets out";

		world->destroyEntity(deer);
		const EntityID other = spawnDeer({6.0F, 0.0F});
		ASSERT_EQ(getIndex(other), getIndex(deer)) << "precondition: the index is used again";
		ASSERT_TRUE(runUntil([&] { return !hunting(colonist); }, 10)) << "he hunts a deer that isn't there";
		bool offered = false;
		runUntil([&] {
			offered = offered || markOptions(colonist) != 0 || hunting(colonist);
			return offered;
		}, 300);
		EXPECT_FALSE(offered) << "a deer that isn't there is offered";
		ASSERT_NE(marks->registry().find(animal), nullptr);
		EXPECT_EQ(marks->registry().find(animal)->goalId, goal);
		EXPECT_EQ(marks->registry().find(animal)->wait, MarkWait::None) << "the mark tells the player it is gone";
		EXPECT_TRUE(memory().knowsDynamicEntity(animal));
		EXPECT_FALSE(marks->registry().marked(animalOf(other)));
		EXPECT_FALSE(memory().knowsDynamicEntity(animalOf(other)));

		const EntityID back = putBack(animal, {6.0F, 0.0F});
		ASSERT_TRUE(runUntil([&] { return hunting(colonist); }, 600)) << "back again, its hunt is not taken up";
		EXPECT_EQ(marks->registry().find(animal)->goalId, goal);
		EXPECT_TRUE(claimsIt(animal));
		sees(colonist, back); // where it has wandered since
		EXPECT_EQ(memory().knownDynamicEntities.size(), 1U) << "seen again, it is another deer to him";
		ASSERT_TRUE(runUntil([&] { return !world->isAlive(back); })) << "the deer was never killed";
		EXPECT_FALSE(marks->registry().marked(animal));
		EXPECT_FALSE(memory().knowsDynamicEntity(animal));
		EXPECT_TRUE(runUntil([&] { return !claimsIt(animal); }, 10));
		EXPECT_TRUE(world->isAlive(other));
	}

	// A deer taken out and put back between two updates, while its hunter walks to it: he goes after the entity it has now, and
	// the mark is the same.
	TEST_F(MarkedWorkTest, ADeerPutBackAtOnceMidWalkIsHuntedAsItIsNow) {
		const EntityID	colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID	deer = spawnDeer({6.0F, 0.0F}, colonist);
		const AnimalKey animal = animalOf(deer);
		const uint64_t	goal = markDeer(deer).goalId;
		const auto		isAfter = [&](EntityID hunted) {
			 return hunting(colonist) && world->getComponent<Task>(colonist)->chain.source.identity == TargetIdentity{MoverKey{hunted}};
		};
		ASSERT_TRUE(runUntil([&] { return isAfter(deer); }, 60, colonist)) << "precondition: he sets out";
		ASSERT_FALSE(killing(colonist)) << "precondition: he is still walking";

		world->destroyEntity(deer);
		const EntityID back = putBack(animal, {6.0F, 0.0F});
		sees(colonist, back);
		ASSERT_TRUE(runUntil([&] { return !isAfter(deer); }, 10, colonist)) << "he walks after an entity that is gone";
		ASSERT_NE(marks->registry().find(animal), nullptr);
		EXPECT_EQ(marks->registry().find(animal)->goalId, goal);

		ASSERT_TRUE(runUntil([&] { return isAfter(back); }, 600, colonist));
		ASSERT_TRUE(runUntil([&] { return !world->isAlive(back); })) << "the deer was never killed";
		EXPECT_EQ(carcassesDropped(), 1U);
		EXPECT_FALSE(marks->registry().marked(animal));
	}

	// A route verdict is on the deer's entity: it goes with it, and the mark is read again as the deer goes.
	TEST_F(MarkedWorkTest, ADeerTakenAwayTakesItsRouteVerdictWithIt) {
		const EntityID	colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID	deer = spawnDeer({6.0F, 0.0F}, colonist);
		const AnimalKey animal = animalOf(deer);
		world->getComponent<SourceReachMemo>(colonist)->recordCreatureVerdict(
			deer, kLanding + glm::vec2(6.0F, 0.0F), {.beliefVersion = world->getComponent<Memory>(colonist)->beliefVersion}, 0
		);
		markDeer(deer);
		world->update(0.016F);
		ASSERT_EQ(marks->registry().find(animal)->wait, MarkWait::Unreachable);
		world->destroyEntity(deer);
		world->update(0.016F);
		EXPECT_EQ(marks->registry().find(animal)->wait, MarkWait::None);
		putBack(animal, {6.0F, 0.0F});
		world->update(0.016F);
		EXPECT_EQ(marks->registry().find(animal)->wait, MarkWait::None);
	}

	// A deer that walks off from where its verdict was found may be reached again, though the one it was found for decides
	// nothing.
	TEST_F(MarkedWorkTest, ADeerThatWalksOffLosesItsVerdictWhoeverDecides) {
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		world->addComponent<PlayerControlled>(colonist, PlayerControlled{});
		const EntityID	deer = spawnDeer({6.0F, 0.0F}, colonist);
		const AnimalKey animal = animalOf(deer);
		world->getComponent<SourceReachMemo>(colonist)->recordCreatureVerdict(
			deer, kLanding + glm::vec2(6.0F, 0.0F), {.beliefVersion = world->getComponent<Memory>(colonist)->beliefVersion}, 0
		);
		markDeer(deer);
		world->update(0.016F);
		ASSERT_EQ(marks->registry().find(animal)->wait, MarkWait::Unreachable);
		ecs::setPosition(*world, deer, kLanding + glm::vec2(12.0F, 0.0F));
		sees(colonist, deer);
		world->update(0.016F);
		world->update(0.016F);
		EXPECT_EQ(marks->registry().find(animal)->wait, MarkWait::None);
	}

	// On real ground, where a walk asks a route.
	class HuntOnRealGroundTest : public MarkedWorkTest {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			MarkedWorkTest::SetUp();
			nav = &world->registerSystem<NavigationSystem>();
			nav->setGround(ecs::testing::openLand());
			nav->setPlacementData(&nothingPlaced.executor);
			nav->setConstructionWorld(&walls);
			world->getSystem<AIDecisionSystem>().setNavigationSystem(nav);
			world->getSystem<AIDecisionSystem>().setConstructionWorld(&walls);
			world->getSystem<ActionSystem>().setConstructionWorld(&walls);
		}

		void TearDown() override {
			MarkedWorkTest::TearDown();
			assets::ConstructionRegistry::Get().clear();
		}

		/// Built walls, which `colonist` knows, 1.5 m each side of (6, 0).
		void wallInTheSighting(EntityID colonist) {
			const std::array<geometry::Vec2i64, 4> corners{{{7500, -1500}, {7500, 1500}, {4500, 1500}, {4500, -1500}}};
			geometry::Vec2i64					   from = corners.back();
			for (const geometry::Vec2i64 to : corners) {
				const auto commit =
					walls.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, walls.version());
				ASSERT_TRUE(commit.ok());
				for (const auto segment : commit.createdSegments) {
					walls.setSegmentState(segment, construction::FoundationState::Built);
					world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(segment));
				}
				from = to;
			}
		}

		construction::ConstructionWorld walls;
		EmptyPlacement					nothingPlaced;
		NavigationSystem*				nav = nullptr;
	};

	// He learns on the way that walls stand round where he last saw the deer, but it has gone from there: the update that finds
	// no way there leaves the hunt on offer, and he keeps at it.
	TEST_F(HuntOnRealGroundTest, NoWayToWhereADeerWasLeavesItsHuntOnOfferOnceItHasGone) {
		const EntityID hunter = createColonist({0.0F, 0.0F}, {});
		world->addComponent<AgentRadius>(hunter, AgentRadius{}); // the ground round him is meshed
		const EntityID deer = spawnDeer({6.0F, 0.0F}, hunter);
		markDeer(deer);
		nav->finishPendingBuilds();
		const auto walks = [&] { return hunting(hunter) && world->getComponent<Task>(hunter)->navState == NavState::Traveling; };
		for (int update = 0; update < 1000 && !walks(); ++update) {
			world->update(0.016F);
		}
		ASSERT_TRUE(walks()) << "precondition: he sets out";

		ecs::setPosition(*world, deer, kLanding + glm::vec2(6.0F, 14.0F));
		wallInTheSighting(hunter);
		const auto& failed = world->getSystem<AIDecisionSystem>().decisionCounts().of(MoverKind::Colonist, DecisionCause::RouteFailed).made;
		for (int update = 0; update < 1000 && failed == 0; ++update) {
			world->update(0.016F);
		}
		ASSERT_EQ(failed, 1U) << "precondition: his route to the walled-in sighting failed";
		EXPECT_TRUE(hunting(hunter));
	}

	// A mark past all the ground of the one colonist who knows it, no route ever asked to it, waits for a way; one that somebody
	// free knows of does not.
	TEST_F(HuntOnRealGroundTest, AMarkPastTheGroundOfAllWhoKnowItIsUnreachable) {
		const glm::vec2 tree{6.0F, 6.0F};
		plantTrees({tree});
		const EntityID shutIn = createColonist({6.0F, 0.0F}, {tree});
		world->addComponent<AgentRadius>(shutIn, AgentRadius{}); // the ground round him is meshed
		world->addComponent<PlayerControlled>(shutIn, PlayerControlled{});
		wallInTheSighting(shutIn);
		nav->finishPendingBuilds();
		markTree(tree);
		world->update(0.016F);
		ASSERT_EQ(markOn(tree).wait, MarkWait::None);

		Memory&				   memory = *world->getComponent<Memory>(shutIn);
		SourceReachMemo&	   reach = *world->getComponent<SourceReachMemo>(shutIn);
		const world::WorldPoint at = world->getComponent<Location>(shutIn)->point;
		const float				radius = AgentRadius{}.radiusMeters;
		reach.keep({.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = memory.beliefVersion}, 0);
		reach.recordGround(
			{.at = at, .radius = radius, .extent = nav->extentWalkedFrom(at, radius, {&memory.knownSegments, &memory.knownOpenings}, shutIn)}
		);
		ASSERT_TRUE(reach.isShutIn());
		world->update(0.016F);
		EXPECT_EQ(markOn(tree).wait, MarkWait::Unreachable);
		EXPECT_FALSE(reach.hasVerdict(keyOf(tree)));

		const EntityID free = createColonist({0.0F, 0.0F}, {tree});
		world->addComponent<AgentRadius>(free, AgentRadius{});
		world->addComponent<PlayerControlled>(free, PlayerControlled{});
		world->update(0.016F);
		EXPECT_EQ(markOn(tree).wait, MarkWait::None);
	}

	// Only a placed thing draws its mark: marking a creature and taking the mark off queue no draw change.
	TEST_F(MarkedWorkTest, ACreatureMarkQueuesNoDrawChange) {
		createColonist({0.0F, 0.0F}, {});
		const EntityID deer = spawnDeer({6.0F, 0.0F});
		std::ignore = marks->registry().takeChanges();
		markDeer(deer);
		EXPECT_TRUE(marks->registry().takeChanges().empty());
		ASSERT_TRUE(marks->registry().unmark(animalOf(deer)));
		EXPECT_TRUE(marks->registry().takeChanges().empty());
	}

	// A deer taken out of the simulation while the hunter kills it ends the kill: he stops, nothing is left, and its mark
	// stays, since it did not die.
	TEST_F(MarkedWorkTest, ADeerGoneMidKillEndsItWithNothingLeft) {
		const EntityID	colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID	deer = spawnDeer({6.0F, 0.0F}, colonist);
		const AnimalKey animal = animalOf(deer);
		markDeer(deer);
		ASSERT_TRUE(runUntil([&] { return killing(colonist); })) << "precondition: the kill starts";
		world->destroyEntity(deer);
		EXPECT_TRUE(runUntil([&] { return !hunting(colonist); }, 10)) << "kept killing a deer that is gone";
		EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
		EXPECT_EQ(carcassesDropped(), 0U);
		EXPECT_TRUE(marks->registry().marked(animal));
	}

	// Two colonists who both see a marked deer: one hunts it (the kill holds its use), and it leaves one carcass.
	TEST_F(MarkedWorkTest, TwoHuntersKillOneDeerOnce) {
		const EntityID first = createColonist({0.0F, 0.0F}, {});
		const EntityID second = createColonist({0.0F, 2.0F}, {});
		const EntityID deer = spawnDeer({6.0F, 0.0F}, first);
		world->getComponent<Memory>(second)->rememberDynamicEntity(
			animalOf(deer), assets::AssetRegistry::Get().getDefNameId(kDeer), world->getComponent<Location>(deer)->point, simulationSeconds(*world)
		);
		markDeer(deer);
		ASSERT_TRUE(runUntil([&] { return !world->isAlive(deer); })) << "the deer was never killed";
		EXPECT_FALSE(killing(first) && killing(second));
		runUntil([] { return false; }, 120);
		EXPECT_EQ(carcassesDropped(), 1U);
	}

	// The hunt's length is the deer's durability at the hunter's Hunting rate, as a cut's is at Harvesting.
	TEST_F(MarkedWorkTest, AHuntIsShorterForASkilledHunter) {
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		Skills		   skills;
		skills.setLevel("Hunting", 10.0F);
		world->addComponent<Skills>(colonist, skills);
		const EntityID deer = spawnDeer({6.0F, 0.0F}, colonist);
		markDeer(deer);
		ASSERT_TRUE(runUntil([&] { return killing(colonist); })) << "precondition: the kill starts";
		const float duration = world->getComponent<Action>(colonist)->duration;
		EXPECT_FLOAT_EQ(duration, 100.0F / harvestWorkRate(10.0F));
		EXPECT_LT(duration, 100.0F / harvestWorkRate(0.0F));
	}

	// The hunter goes to where he last saw the deer, not where it is now: with it gone from there and out of his sight he
	// finds nothing, kills nothing, and never walks to where it went.
	TEST_F(MarkedWorkTest, AHunterGoesWhereHeLastSawTheDeerAndGivesUpWhenItIsGone) {
		const EntityID			colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID			deer = spawnDeer({6.0F, 0.0F}, colonist);
		const world::WorldPoint wentTo = kLanding + glm::vec2(40.0F, 0.0F);
		ecs::setPosition(*world, deer, wentTo);
		// Past the in-sight window (assets::MemoryConfig::inSightGameMinutes) with no sighting since.
		runUntil([] { return false; }, 90, deer);
		markDeer(deer);
		bool  tookTheHunt = false;
		float nearest = 1.0e9F;
		runUntil(
			[&] {
				tookTheHunt = tookTheHunt || hunting(colonist);
				nearest = std::min(nearest, glm::length(world::offset(world->getComponent<Location>(colonist)->point, wentTo)));
				return false;
			},
			600,
			deer
		);
		EXPECT_TRUE(tookTheHunt) << "he never set out for where he saw it";
		EXPECT_GT(nearest, 20.0F) << "he walked to where the deer went, which he never saw";
		EXPECT_TRUE(world->isAlive(deer));
		EXPECT_EQ(carcassesDropped(), 0U);
	}

	// No known way to a deer is a verdict under the deer's own key, so it holds as the deer shifts about, and the mark
	// reads unreachable as a place's does; once the deer walks out of the place there was no way to, it is forgotten.
	TEST_F(MarkedWorkTest, AHuntMarkWithNoKnownWayReadsUnreachableUntilTheDeerWalksAway) {
		const EntityID colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID deer = spawnDeer({6.0F, 0.0F}, colonist);
		EXPECT_EQ(
			verdictKeyOf(MoverKey{deer}, kLanding + glm::vec2(6.0F, 0.0F)), verdictKeyOf(MoverKey{deer}, kLanding + glm::vec2(30.0F, 9.0F))
		);
		world->getComponent<SourceReachMemo>(colonist)->recordCreatureVerdict(
			deer, kLanding + glm::vec2(6.0F, 0.0F), {.beliefVersion = world->getComponent<Memory>(colonist)->beliefVersion}, 0
		);
		markDeer(deer);
		ASSERT_TRUE(runUntil([&] { return marks->registry().find(animalOf(deer))->wait == MarkWait::Unreachable; }, 40, colonist));
		ecs::setPosition(*world, deer, kLanding + glm::vec2(8.0F, 1.0F));
		runUntil([] { return false; }, 40, colonist);
		EXPECT_EQ(marks->registry().find(animalOf(deer))->wait, MarkWait::Unreachable) << "a step or two keeps the verdict";
		ecs::setPosition(*world, deer, kLanding + glm::vec2(30.0F, 9.0F));
		EXPECT_TRUE(runUntil([&] { return marks->registry().find(animalOf(deer))->wait == MarkWait::None; }, 120, colonist))
			<< "the deer walked out of the place there was no way to, and its verdict stayed";
	}

	// Having walked to where he last saw the deer and found it gone, he forgets that sighting: he doesn't take the hunt up
	// again at the same stale spot, and takes it up once he sees the deer again.
	TEST_F(MarkedWorkTest, AHunterWhoFindsTheDeerGoneTakesItUpAgainOnlyOnceHeSeesIt) {
		const EntityID			colonist = createColonist({0.0F, 0.0F}, {});
		const EntityID			deer = spawnDeer({6.0F, 0.0F}, colonist);
		const world::WorldPoint wentTo = kLanding + glm::vec2(40.0F, 0.0F);
		ecs::setPosition(*world, deer, wentTo);
		runUntil([] { return false; }, 90, deer);
		markDeer(deer);
		ASSERT_TRUE(runUntil([&] { return hunting(colonist); }, 600, deer)) << "precondition: he sets out for where he saw it";
		ASSERT_TRUE(runUntil([&] { return !world->getComponent<Memory>(colonist)->knowsDynamicEntity(animalOf(deer)); }, 600, deer))
			<< "he found it gone and kept the sighting";
		int takenAgain = 0;
		runUntil(
			[&] {
				takenAgain += hunting(colonist) ? 1 : 0;
				return false;
			},
			300,
			deer
		);
		EXPECT_EQ(takenAgain, 0) << "he took the hunt up again with nothing new seen";

		world->getComponent<Memory>(colonist)->rememberDynamicEntity(
			animalOf(deer), assets::AssetRegistry::Get().getDefNameId(kDeer), wentTo, simulationSeconds(*world)
		);
		EXPECT_TRUE(runUntil([&] { return hunting(colonist); }, 600, deer)) << "seen again, the hunt was not taken up";
	}

	// A tree drawing its own chop mark (an SVG mark-chop group), planted at (4, 0).
	constexpr const char* kSignTree = "Flora_MarkTestSignTree";

	void registerSignTree(const std::filesystem::path& folder) {
		std::ofstream(folder / "sign.svg") << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
											  "<rect width=\"10\" height=\"10\" fill=\"#3a6b2a\"/>"
											  "<g id=\"mark-chop\"><rect x=\"3\" y=\"3\" width=\"4\" height=\"2\"/></g></svg>";
		assets::AssetDefinition signTree;
		signTree.defName = kSignTree;
		signTree.label = "Mark Test Sign Tree";
		signTree.assetType = assets::AssetType::Simple;
		signTree.svgPaths = {(folder / "sign.svg").string()};
		signTree.worldHeight = 1.0F;
		signTree.marks = {"chop"};
		assets::HarvestableCapability cap;
		cap.orderKind = "chop";
		cap.yieldDefName = "Wood";
		signTree.capabilities.harvestable = cap;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(signTree));
	}

	// A mark on a thing whose art draws it: MarkSystem::drawMarks takes the registry's change to the placement index, which
	// draws the thing with its marked template, and taking the mark off draws it unmarked again.
	TEST_F(MarkedWorkTest, AMarkIsDrawnWithTheThingsOwnArt) {
		const auto signInChunk = [&] { return (kLanding + glm::vec2{4.0F, 0.0F}).metersFromMiddle(); };
		const test_support::TempFolder temporary("marked-work-sign");
		registerSignTree(temporary.path());
		plantTrees({{4.0F, 0.0F}}, kSignTree);
		const assets::SpatialIndex* index = executor.getChunkIndex((kLanding + glm::vec2{4.0F, 0.0F}).chunk());
		ASSERT_NE(index, nullptr);
		const auto	   drawn = [&] { return index->find(signInChunk(), kSignTree)->templateId; };
		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t unmarked = registry.templateId(kSignTree, {});
		const uint32_t marked = registry.templateId(kSignTree, {}, "chop");
		ASSERT_NE(unmarked, marked);

		markTree({4.0F, 0.0F}, "chop", kSignTree);
		EXPECT_NE(drawn(), marked) << "drawn when the system takes the change, not when the registry makes it";
		marks->drawMarks();
		EXPECT_EQ(drawn(), marked);

		ASSERT_TRUE(marks->registry().unmark(keyOf({4.0F, 0.0F}, kSignTree)));
		marks->drawMarks();
		EXPECT_EQ(drawn(), unmarked);
	}

	// Unwired (no placement index yet), drawMarks leaves the changes queued, and draws them once it is wired.
	TEST_F(MarkedWorkTest, AMarkMadeBeforeThePlacementIsWiredIsDrawnOnceItIs) {
		const auto signInChunk = [&] { return (kLanding + glm::vec2{4.0F, 0.0F}).metersFromMiddle(); };
		const test_support::TempFolder temporary("marked-work-unwired");
		registerSignTree(temporary.path());
		plantTrees({{4.0F, 0.0F}}, kSignTree);
		const assets::SpatialIndex* index = executor.getChunkIndex((kLanding + glm::vec2{4.0F, 0.0F}).chunk());
		ASSERT_NE(index, nullptr);
		const uint32_t marked = assets::AssetRegistry::Get().templateId(kSignTree, {}, "chop");

		marks->setPlacementData(nullptr);
		markTree({4.0F, 0.0F}, "chop", kSignTree);
		marks->drawMarks();
		EXPECT_NE(index->find(signInChunk(), kSignTree)->templateId, marked);

		marks->setPlacementData(&executor);
		marks->drawMarks();
		EXPECT_EQ(index->find(signInChunk(), kSignTree)->templateId, marked) << "the change waited";
	}

	// Marking a thing, taking its mark off, drawing either, or felling a thing looks at that thing's mark alone, however
	// many marks share its chunk: a drawn mark changes no index's set of things, and a removal names the thing it took.
	TEST_F(MarkedWorkTest, AMarkOrAFellLooksOnlyAtItsOwnMark) {
		const test_support::TempFolder temporary("marked-work-one-look");
		registerSignTree(temporary.path());
		std::vector<glm::vec2> trees;
		for (int index = 0; index < 50; ++index) {
			trees.emplace_back(4.0437F + static_cast<float>(index), 0.0371F);
		}
		ASSERT_EQ((kLanding + trees.front()).chunk(), (kLanding + trees.back()).chunk()) << "the marks share one chunk";
		plantTrees(trees, kSignTree);
		for (std::size_t index = 1; index < trees.size(); ++index) {
			markTree(trees[index], "chop", kSignTree);
		}
		world->update(0.016F);
		world->update(0.016F);
		const auto goneChecksSince = [&](uint64_t before) {
			return marks->reads().goneChecks - before;
		};

		uint64_t checked = marks->reads().goneChecks;
		markTree(trees.front(), "chop", kSignTree);
		world->update(0.016F);
		world->update(0.016F);
		EXPECT_EQ(goneChecksSince(checked), 1U) << "its own look when placed; drawing it marked looks at no other";

		checked = marks->reads().goneChecks;
		ASSERT_TRUE(marks->registry().unmark(keyOf(trees.front(), kSignTree)));
		world->update(0.016F);
		world->update(0.016F);
		EXPECT_EQ(goneChecksSince(checked), 0U) << "drawing it unmarked looks at none";

		checked = marks->reads().goneChecks;
		executor.removeEntity((kLanding + trees[1]).chunk(), kLanding + trees[1], kSignTree);
		world->update(0.016F);
		EXPECT_FALSE(marks->registry().marked(keyOf(trees[1], kSignTree))) << "its mark goes the update it is felled";
		world->update(0.016F);
		EXPECT_EQ(goneChecksSince(checked), 1U) << "the felled thing's own mark alone";
		EXPECT_EQ(marks->registry().size(), trees.size() - 2);
	}

} // namespace ecs::test
