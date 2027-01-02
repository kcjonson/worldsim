// The claims each task chain holds at each stage, recorded by AIDecisionSystem at acceptance and
// rewritten by ActionSystem as the chain advances (docs/technical/task-claims.md, Chain claims). Each
// test drives the two systems one at a time, so it can read the claims between stages; every AI
// update here also runs the development-build validator, which aborts on a violation.

#include "ChainClaims.h"
#include "../ChunkHolding.h"
#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../FieldSeed.test.h"
#include "../FoodServices.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../MarkRegistry.h"
#include "../NearPlaces.test.h"
#include "../Ownership.h"
#include "../PlaceKeys.test.h"
#include "../SimulationChecksum.h"
#include "../ShippedConfig.test.h"
#include "../StorageChanges.h"
#include "../TakeApart.h"
#include "../TestClimate.test.h"
#include "../UniqueItems.h"
#include "../Wearing.h"
#include "../WorkPriorities.h"
#include "../WorkRowStats.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/ClothesChange.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/MinimumsBeingMet.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/PlayerControlled.h"
#include "../components/ResourceStack.h"
#include "../components/Skills.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Traits.h"
#include "../components/Transform.h"
#include "../components/UniqueItem.h"
#include "../components/WorkQueue.h"
#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "BuildGoalSystem.h"
#include "ChainWiring.test.h"
#include "CollisionSystem.h"
#include "ColonyGoalWork.h"
#include "ColonyHarvest.h"
#include "ColonyStock.h"
#include "ConstructionSystem.h"
#include "CraftMaterials.h"
#include "CraftingGoalSystem.h"
#include "CropSystem.h"
#include "FootprintRectangle.test.h"
#include "MovementSystem.h"
#include "NavigationSystem.h"
#include "ObtainableTools.h"
#include "OpenLand.test.h"
#include "PhysicsSystem.h"
#include "PlacedItemSystem.h"
#include "PlacedNothing.test.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "StripSystem.h"
#include "TimeSystem.h"
#include "UseRoom.h"
#include "WallCollisionSystem.h"
#include "WeatherSystem.h"
#include "assets/AssetRegistry.h"
#include "assets/ConstructionRegistry.h"
#include "assets/PartsAsset.h"
#include "assets/PriorityConfig.h"
#include "assets/RecipeDef.test.h"
#include "assets/RecipeRegistry.h"
#include "assets/figure/FigureDef.h"
#include <construction/ConstructionPoints.test.h>

#include <ecs/EntityPosition.h>
#include <ecs/RouteMeters.test.h>
#include <construction/ConstructionWorld.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ticks/Tick.h>
#include <world/coordinates/WorldPointTestSupport.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		std::optional<Claim> claimOf(const Task& task, ClaimKind kind) {
			for (const Claim& claim : task.claims) {
				if (claim.kind() == kind) {
					return claim;
				}
			}
			return std::nullopt;
		}
	} // namespace

	class ChainClaimsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			world = std::make_unique<World>();
			GoalTaskRegistry::Get().clear();
			ASSERT_TRUE(loadShippedPriorityConfig());

			auto& registry = assets::AssetRegistry::Get();
			registerItem("Berry", 1, 0.1F, 1, /*edible=*/true);
			registerItem("Stone", 1, 0.5F, /*carryQuantity=*/5);
			registerItem("Wood", 2, 2.5F);
			registerItem("Stick", 1, 0.2F);
			registerHarvestable("BerryBush", "Berry", 2, 3);
			registerHarvestable("StickBush", "Stick", 2, 3);
			assets::AssetDefinition container;
			container.defName = "StorageContainer";
			container.label = "StorageContainer";
			container.capabilities.storage = assets::StorageCapability{};
			registry.registerTestDefinition(std::move(container));
			assets::AssetDefinition crate;
			crate.defName = "Crate";
			crate.label = "Crate";
			registry.registerTestDefinition(std::move(crate));

			stoneId = registry.getDefNameId("Stone");
			woodId = registry.getDefNameId("Wood");
			stickId = registry.getDefNameId("Stick");

			ai = &world->registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get());
			world->registerSystem<TimeSystem>(testPlanetClock());
			actions = &world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
			placements = &world->registerSystem<BuildGoalSystem>();
		}

		void TearDown() override {
			assets::RecipeRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
			GoalTaskRegistry::Get().clear();
			world.reset();
		}

		void registerItem(
			const std::string& name, uint8_t hands, float massKg, uint32_t carryQuantity = 1, bool edible = false,
			assets::ItemCategory category = assets::ItemCategory::RawMaterial
		) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.handsRequired = hands;
			def.category = category;
			def.capabilities.carryable = assets::CarryableCapability{carryQuantity};
			def.itemProperties = assets::ItemProperties{};
			def.itemProperties->stackSize = 40;
			def.itemProperties->massKg = massKg;
			if (edible) {
				def.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
			}
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
		}

		void registerHarvestable(
			const std::string& name, const std::string& yield, uint32_t amountMin, uint32_t amountMax, float durability = 1.0F
		) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.capabilities.harvestable = assets::HarvestableCapability{};
			def.capabilities.harvestable->yieldDefName = yield;
			def.capabilities.harvestable->amountMin = amountMin;
			def.capabilities.harvestable->amountMax = amountMax;
			def.capabilities.harvestable->durability = durability;
			def.capabilities.harvestable->destructive = false;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
		}

		EntityID createColonist(glm::vec2 position) {
			const EntityID entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + position);
			world->addComponent<AgentRadius>(entity, AgentRadius{});
			world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
			world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
			world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
			world->addComponent<Memory>(entity, Memory{});
			world->addComponent<Inventory>(entity, Inventory::createForColonist());
			world->addComponent<Task>(entity, Task{});
			world->addComponent<Action>(entity, Action{});
			world->addComponent<DecisionTrace>(entity, DecisionTrace{});
			world->addComponent<SourceReachMemo>(entity, SourceReachMemo{});
			joinColony(*world, entity);
			world->removeComponent<WorkPriorities>(entity); // each starts allowed everything, whatever those before him are set to
			// Every colonist eats and gathers food through the shipped chains.
			makeHuman(entity);
			return entity;
		}

		void remember(EntityID colonist, glm::vec2 position, const std::string& defName, assets::CapabilityType capability) {
			const auto mask = static_cast<uint16_t>(1U << static_cast<size_t>(capability));
			world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + position, assets::AssetRegistry::Get().getDefNameId(defName), mask);
		}

		EntityID makeStorageContainer(glm::vec2 position, StoragePriority priority, uint32_t stone = 0) {
			const EntityID container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + position);
			world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			auto inventory = Inventory::createForStorage();
			if (stone > 0) {
				addItem(inventory, "Stone", stone);
			}
			world->addComponent<Inventory>(container, std::move(inventory));
			StorageConfiguration config;
			config.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .priority = priority});
			world->addComponent<StorageConfiguration>(container, std::move(config));
			return container;
		}

		uint64_t storageGoal(EntityID container, glm::vec2 position) {
			GoalTask goal;
			goal.type = GoalType::Haul;
			goal.owner = GoalOwner::StorageGoalSystem;
			goal.destinationEntity = container;
			goal.destinationPosition = kLanding + position;
			goal.acceptedDefNameIds = {stoneId};
			return GoalTaskRegistry::Get().createGoal(std::move(goal));
		}

		/// A blueprint wanting `needed` of `item`, and its construction umbrella with the material due and its Haul open.
		struct Site {
			EntityID blueprint;
			uint64_t umbrella;
		};
		Site constructionSite(glm::vec2 position, const std::string& item, uint32_t needed) {
			const EntityID blueprint = world->createEntity();
			ecs::setPosition(*world, blueprint, kLanding + position);
			StructureBlueprint bp;
			bp.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
			bp.required = {{item, needed}};
			world->addComponent<StructureBlueprint>(blueprint, std::move(bp));

			auto&	 goals = GoalTaskRegistry::Get();
			GoalTask umbrella;
			umbrella.type = GoalType::Build;
			umbrella.owner = GoalOwner::ConstructionGoalSystem;
			umbrella.destinationEntity = blueprint;
			umbrella.destinationPosition = kLanding + position;
			umbrella.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId(item)};
			umbrella.status = GoalStatus::Blocked;
			const uint64_t root = goals.createGoal(std::move(umbrella));
			GoalTask	   haul;
			haul.type = GoalType::Haul;
			haul.owner = GoalOwner::ConstructionGoalSystem;
			haul.destinationEntity = blueprint;
			haul.destinationPosition = kLanding + position;
			haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId(item)};
			haul.parentGoalId = root;
			goals.createGoal(std::move(haul));
			return {blueprint, root};
		}

		/// A blueprint UnderConstruction at `centre` and its Available Build umbrella with `spots`: a
		/// foundation's builder spots, or none for a wall or an opening.
		Site buildSite(glm::vec2 centre, std::vector<glm::vec2> spots) {
			const EntityID blueprint = world->createEntity();
			ecs::setPosition(*world, blueprint, kLanding + centre);
			StructureBlueprint structure;
			structure.phase = StructureBlueprint::BuildPhase::UnderConstruction;
			structure.workTotal = 1000.0F;
			world->addComponent<StructureBlueprint>(blueprint, std::move(structure));

			GoalTask umbrella;
			umbrella.type = GoalType::Build;
			umbrella.owner = GoalOwner::ConstructionGoalSystem;
			umbrella.destinationEntity = blueprint;
			umbrella.destinationPosition = kLanding + centre;
			umbrella.status = GoalStatus::Available;
			umbrella.builderSpots = test::pointsFromLanding(spots);
			return {blueprint, GoalTaskRegistry::Get().createGoal(std::move(umbrella))};
		}

		/// Who holds builder spot `slot` on `blueprint` in the claim index, or kInvalidEntity.
		EntityID spotHolder(EntityID blueprint, uint16_t slot) const {
			const auto holder = ai->claimIndex().slotHolder(ClaimTarget::entity(static_cast<uint64_t>(blueprint)), slot, {});
			return holder.has_value() ? holder->colonist : kInvalidEntity;
		}

		/// A crafting station's Craft root, its next job needing `count` of `item`.
		uint64_t craftRoot(EntityID station, glm::vec2 position, const std::string& item, uint32_t count) {
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_" + item;
			recipe.label = recipe.defName;
			recipe.inputs.push_back({item, count});
			recipe.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			world->addComponent<WorkQueue>(station).addJob(recipe.defName, 1);
			world->addComponent<Inventory>(station, Inventory::createForStorage());

			GoalTask craft;
			craft.type = GoalType::Craft;
			craft.owner = GoalOwner::CraftingGoalSystem;
			craft.destinationEntity = station;
			craft.destinationPosition = kLanding + position;
			craft.status = GoalStatus::Blocked;
			return GoalTaskRegistry::Get().createGoal(std::move(craft));
		}

		uint64_t childGoal(GoalType type, uint64_t root, EntityID destination, glm::vec2 position, uint32_t item) {
			GoalTask child;
			child.type = type;
			child.owner = GoalOwner::CraftingGoalSystem;
			child.destinationEntity = destination;
			child.destinationPosition = kLanding + position;
			child.acceptedDefNameIds = {item};
			child.yieldDefNameId = type == GoalType::Harvest ? item : 0;
			child.parentGoalId = root;
			return GoalTaskRegistry::Get().createGoal(std::move(child));
		}

		// Built walls around [min, max] (millimetres) that `colonist` knows. Returns the west side's segments.
		std::vector<construction::SegmentId> wallIn(construction::ConstructionWorld& walls, geometry::Vec2i64 min, geometry::Vec2i64 max, EntityID colonist) {
			const std::array<geometry::Vec2i64, 4> corners{{{max.x, min.y}, max, {min.x, max.y}, min}};
			std::vector<construction::SegmentId>	 west;
			geometry::Vec2i64						 from = min;
			for (const geometry::Vec2i64 to : corners) {
				const auto commit =
					walls.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, walls.version());
				EXPECT_TRUE(commit.ok());
				for (const auto id : commit.createdSegments) {
					walls.setSegmentState(id, construction::FoundationState::Built);
					world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(id));
					if (to == min) {
						west.push_back(id);
					}
				}
				from = to;
			}
			return west;
		}

		/// One AI update, forcing `colonist` to decide now, after the placement goals are kept up as each frame keeps them.
		void decide(EntityID colonist) {
			requestDecision(*getTask(colonist));
			placements->update(0.016F);
			ai->update(0.016F);
		}

		/// Stand the colonist at `where`, arrived, and run actions until its task leaves the Arrived
		/// state or clears.
		void act(EntityID colonist, glm::vec2 where) {
			ecs::setPosition(*world, colonist, kLanding + where);
			getTask(colonist)->state = TaskState::Arrived;
			for (int step = 0; step < 50 && getTask(colonist)->state == TaskState::Arrived && getTask(colonist)->isActive(); ++step) {
				actions->update(0.25F);
			}
		}

		/// One AI update in which every colonist named decides, in view order.
		void decideAll(std::initializer_list<EntityID> colonists) {
			for (EntityID colonist : colonists) {
				requestDecision(*getTask(colonist));
			}
			placements->update(0.016F);
			ai->update(0.016F);
		}

		/// The first option in the colonist's trace of this status, or nullptr.
		const EvaluatedOption* optionOf(EntityID colonist, OptionStatus status) const {
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				if (option.status == status) {
					return &option;
				}
			}
			return nullptr;
		}

		/// The first option on the shipped chain `chain` in the colonist's trace of this status, or nullptr.
		const EvaluatedOption* chainOptionOf(EntityID colonist, std::string_view chain, OptionStatus status) const {
			const auto handle = ecs::testing::shippedEntries().findChain(chain);
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				if (option.chain == handle && option.status == status) {
					return &option;
				}
			}
			return nullptr;
		}

		/// The first build option (the shipped `build` work entry's) in the colonist's trace of this status, or nullptr.
		const EvaluatedOption* buildOptionOf(EntityID colonist, OptionStatus status) const {
			const auto build = ecs::testing::shippedEntries().findChain("build");
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				if (option.chain == build && option.status == status) {
					return &option;
				}
			}
			return nullptr;
		}

		/// Whether the colonist's trace holds a build option of any status on `blueprint`.
		bool offersBuildOf(EntityID colonist, EntityID blueprint) const {
			const auto	build = ecs::testing::shippedEntries().findChain("build");
			const auto& options = world->getComponent<DecisionTrace>(colonist)->options;
			return std::any_of(options.begin(), options.end(), [&](const EvaluatedOption& option) {
				const GoalTask* goal = option.chainGoalId != 0 ? GoalTaskRegistry::Get().getGoal(option.chainGoalId) : nullptr;
				return option.chain == build && goal != nullptr && goal->destinationEntity == blueprint;
			});
		}

		/// The builder spot the colonist's build holds, by its index; kAnySlot for a build that holds none, or no build.
		uint16_t spotOf(EntityID colonist) {
			const ChainTarget& source = getTask(colonist)->chain.source;
			return running(colonist, "build") && source.claimKind == assets::ClaimKind::Slot ? static_cast<uint16_t>(std::get<SpotIndex>(source.identity).value) : kAnySlot;
		}

		/// The blueprint the colonist's build works on; kInvalidEntity for no build.
		EntityID buildingOf(EntityID colonist) {
			return running(colonist, "build") ? getTask(colonist)->chain.destination.entity() : kInvalidEntity;
		}

		size_t indexedClaimsOf(EntityID colonist) const {
			size_t count = 0;
			ai->claimIndex().forEachClaim([&](const Claim&, const ClaimHolder& holder) { count += holder.colonist == colonist ? 1 : 0; });
			return count;
		}

		Task* getTask(EntityID entity) { return world->getComponent<Task>(entity); }

		/// The colonist made a Human, offered the shipped chains, which are wired into the decision and the actions once.
		void makeHuman(EntityID colonist) {
			if (shippedChains.evaluator == nullptr) {
				shippedChains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
				);
				ASSERT_TRUE(shippedChains.errors.empty()) << ::testing::PrintToString(shippedChains.errors);
				ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), shippedChains);
			}
			world->addComponent<Appearance>(colonist, Appearance{"Human"});
		}

		/// He runs the shipped chain `chain`.
		[[nodiscard]] bool running(EntityID colonist, std::string_view chain) {
			return ecs::testing::isRunning(ecs::testing::shippedEntries(), *getTask(colonist), chain);
		}

		/// He runs a haul: a fetch from a pile or a storage container, or a carry-in of what he holds.
		[[nodiscard]] bool hauling(EntityID colonist) {
			return running(colonist, "haul_from_pile") || running(colonist, "haul_from_container") || running(colonist, "carry_in");
		}

		/// A leg of a gathering for `root`, as the decision starts one handed an earlier leg's cargo: the shipped work entry
		/// `work`, taking from `source` (`planned` of it) and delivering to `destination`, with `cargo` of `item` already
		/// carried inbound to it under the earlier leg's instance.
		struct HandedLeg {
			std::string_view work;
			ChainTarget		 source;
			EntityID		 destination = kInvalidEntity;
			glm::vec2		 destinationAt{0.0F, 0.0F};
			uint64_t		 root = 0;
			uint32_t		 item = 0;
			uint32_t		 cargo = 0;
			uint32_t		 planned = 0;
			std::string_view rung;
		};

		/// The leg started on the colonist at its chain's first step.
		ChainRun startHandedLeg(EntityID colonist, const HandedLeg& leg) {
			const assets::EntryLibrary& library = ecs::testing::shippedEntries();
			const auto					work = library.findWork(leg.work);
			const uint64_t				instance = GoalTaskRegistry::Get().allocateClaimSeq();
			SuspendedWork				handed{.instanceId = instance, .claimSeq = instance, .rootGoalId = leg.root, .itemDefNameId = leg.item};
			EXPECT_TRUE(handed.claims.push(Claim::inbound(static_cast<uint64_t>(leg.destination), leg.item, leg.cargo)));
			EXPECT_TRUE(handed.claims.push(Claim::inFlight(leg.root, leg.item, leg.cargo)));
			const ChainTarget destination{
				.identity = EntityKey{leg.destination},
				.position = kLanding + leg.destinationAt,
				.goal = kLanding + leg.destinationAt
			};
			// What he holds of the item as the leg starts, as the decision's offer records it.
			const uint32_t held = ecs::availableQuantity(*world->getComponent<Inventory>(colonist), assets::AssetRegistry::Get().getDefName(leg.item));
			return ecs::testing::startChainAt(
				*world, library, colonist, library.work[work.index].chain.written, 0,
				{.target = leg.source,
				 .source = leg.source,
				 .destination = destination,
				 .goal = {.goalId = leg.root, .rootGoalId = leg.root, .item = leg.item, .quantity = leg.planned, .cargo = leg.cargo, .heldAtOffer = held},
				 .tier = rungNamed(leg.rung),
				 .entryKind = ChainEntryKind::Work,
				 .work = work,
				 .handed = &handed}
			);
		}

		/// A remembered thing as a chain's source: a harvestable at `position` under memory key `key`, cut for `yield`.
		static ChainTarget plantSource(glm::vec2 position, PlaceKey key, uint32_t yield) {
			return {
				.identity = key,
				.item = yield,
				.position = kLanding + position,
				.goal = kLanding + position,
				.claimKind = assets::ClaimKind::Use,
				.claimTarget = ClaimTarget::worldKey(key),
				.claimQuantity = 1
			};
		}

		/// A loose pile of `item` at `position` as a chain's source, `quantity` of it to take.
		static ChainTarget pileSource(glm::vec2 position, uint32_t item, uint32_t quantity) {
			const PlaceKey key = placeKey(kLanding + position, item);
			return {
				.identity = key,
				.defNameId = item,
				.item = item,
				.position = kLanding + position,
				.goal = kLanding + position,
				.claimKind = assets::ClaimKind::SourceQuantity,
				.claimTarget = ClaimTarget::worldKey(key),
				.claimQuantity = quantity
			};
		}

		/// The leg of his cut for a goal he is on: 0 while he walks to its source or cuts it, 1 once the cut has landed and
		/// he carries it in.
		[[nodiscard]] uint32_t cutLeg(EntityID colonist) {
			const ChainProgress& chain = getTask(colonist)->chain;
			return running(colonist, "cut_and_carry_in") && chain.frames[0].step >= 3 ? 1U : 0U;
		}

		/// He runs a cut for a goal and has not landed it yet.
		[[nodiscard]] bool cutting(EntityID colonist) { return running(colonist, "cut_and_carry_in") && cutLeg(colonist) == 0; }

		/// He carries in what he holds for a goal: the carry-in, or a cut for it that has landed.
		[[nodiscard]] bool carryingIn(EntityID colonist) {
			return running(colonist, "carry_in") || (running(colonist, "cut_and_carry_in") && cutLeg(colonist) == 1);
		}

		/// The leg of the placing chain he is on: 0 while he fetches the packaged thing, 1 once he has it (walking to its
		/// spot, or installing it there).
		[[nodiscard]] uint32_t placingLeg(EntityID colonist) {
			const ChainProgress& chain = getTask(colonist)->chain;
			return running(colonist, "place_packaged") && chain.depth == 1 && chain.frames[0].step > 0 ? 1U : 0U;
		}

		/// The placement goal of the packaged `thing`; 0 while it has none.
		[[nodiscard]] static uint64_t placementOf(EntityID thing) {
			const GoalTask* goal = GoalTaskRegistry::Get().getGoalByDestination(thing);
			return goal != nullptr && goal->type == GoalType::PlacePackaged ? goal->id : 0U;
		}

		/// The remembered thing or storage container his food chain walks to, by its key; empty for none.
		[[nodiscard]] PlaceKey foodSourceOf(EntityID colonist) {
			const Task&		task = *getTask(colonist);
			const bool		food = running(colonist, "human/fetch_food") || running(colonist, "human/gather_food");
			const PlaceKey* key = placeKeyOf(task.chain.stepTarget.identity);
			return food && key != nullptr ? *key : PlaceKey{};
		}

		/// The meal his food chain takes: units of a pile or storage container, or the units a cut makes room for; 0 while
		/// he only gathers.
		[[nodiscard]] uint32_t mealOf(EntityID colonist) {
			return running(colonist, "human/fetch_food") ? getTask(colonist)->chain.stepTarget.claimQuantity : 0U;
		}

		/// The item his meal takes from a pile or storage container; 0 for a cut and for anything else.
		[[nodiscard]] uint32_t mealItemOf(EntityID colonist) {
			const ChainTarget& target = getTask(colonist)->chain.stepTarget;
			return running(colonist, "human/fetch_food") && target.claimKind == assets::ClaimKind::SourceQuantity ? target.item : 0U;
		}

		/// The storage container his meal comes from; 0 for any other source.
		[[nodiscard]] uint64_t mealStorageOf(EntityID colonist) {
			const ChainTarget& target = getTask(colonist)->chain.stepTarget;
			return running(colonist, "human/fetch_food") && target.kind() == ChainTarget::Kind::StorageContainer
					   ? static_cast<uint64_t>(target.entity())
																										 : 0U;
		}

		/// The gather-food option in his trace: the eating behavior's idle row, by its chain.
		[[nodiscard]] const EvaluatedOption* gatherOptionOf(EntityID colonist) {
			const assets::EntryLibrary& library = ecs::testing::shippedEntries();
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				if (option.chain.valid() && library.chains[option.chain.index].id == "human/gather_food") {
					return &option;
				}
			}
			return nullptr;
		}

		/// His Hunger option with `status`, the eating chains' need option.
		[[nodiscard]] const EvaluatedOption* hungerOptionOf(EntityID colonist, OptionStatus status) {
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				if (option.needSlot == ecs::testing::shippedNeedSlot("hunger") && option.status == status) {
					return &option;
				}
			}
			return nullptr;
		}

		// The decision and the actions hold the shipped chains, so they go after the world.
		ecs::testing::WiredChains shippedChains;

		std::unique_ptr<World> world;
		AIDecisionSystem*	   ai = nullptr;
		ActionSystem*		   actions = nullptr;
		BuildGoalSystem*	   placements = nullptr;
		uint32_t			   stoneId = 0;
		uint32_t			   woodId = 0;
		uint32_t			   stickId = 0;
	};

	TEST_F(ChainClaimsTest, PileHaulClaimsTheSourceThenCarriesWhatItLifted) {
		const glm::vec2 containerPos{0.0F, 10.0F};
		const glm::vec2 pilePos{5.0F, 0.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		const uint64_t	goal = storageGoal(container, containerPos);
		const EntityID	pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, stoneId, kLanding + pilePos, 8);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, pilePos, "Stone", assets::CapabilityType::Carryable);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_NE(task.instanceId, 0U);
		ASSERT_EQ(task.claims.size(), 3);
		const uint32_t planned = task.chain.goal.quantity;
		const auto	   source = claimOf(task, ClaimKind::SourceQuantity);
		ASSERT_TRUE(source.has_value());
		EXPECT_TRUE(std::holds_alternative<PlaceKey>(source->target()));
		EXPECT_EQ(source->target(), ClaimTarget::worldKey(placeKey(kLanding + pilePos, stoneId)));
		EXPECT_EQ(source->quantity(), planned);
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->target(), ClaimTarget::entity(container));
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->target(), ClaimTarget::goal(goal));
		EXPECT_EQ(
			ai->claimIndex().sourceClaimed(ClaimTarget::worldKey(placeKey(kLanding + pilePos, stoneId)), stoneId, {}), planned
		);

		// The pickup lifts what was claimed, here the whole pile: the source claim is spent and the rest
		// follows the goods.
		ASSERT_EQ(planned, 8U) << "the live pile caps the fetch, under the storage container's room and one trip";
		act(colonist, pilePos);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_EQ(ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Stone"), 8U);
		EXPECT_FALSE(claimOf(task, ClaimKind::SourceQuantity).has_value());
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 8U);
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 8U);

		act(colonist, containerPos);
		EXPECT_FALSE(task.isActive());
		EXPECT_TRUE(task.claims.empty()) << "the deposit ends the task and its claims";
		// The next haul from what is left of the pile is a new instance with claims of its own.
		const uint64_t depositedInstance = task.instanceId;
		decide(colonist);
		EXPECT_NE(task.instanceId, depositedInstance);
		const auto next = claimOf(task, ClaimKind::InFlight);
		EXPECT_EQ(ai->claimIndex().inFlight(goal, stoneId, {}), next ? next->quantity() : 0U);
	}

	TEST_F(ChainClaimsTest, StorageContainerToStorageContainerPullClaimsTheSourceStorageContainer) {
		const glm::vec2 lowPos{4.0F, 0.0F};
		const glm::vec2 highPos{0.0F, 8.0F};
		const EntityID	low = makeStorageContainer(lowPos, StoragePriority::Low, 6);
		const EntityID	high = makeStorageContainer(highPos, StoragePriority::High);
		const uint64_t	goal = storageGoal(high, highPos);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		remember(colonist, lowPos, "StorageContainer", assets::CapabilityType::Storage);
		remember(colonist, highPos, "StorageContainer", assets::CapabilityType::Storage);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		ASSERT_EQ(task.chain.source.entity(), low);
		const auto source = claimOf(task, ClaimKind::SourceQuantity);
		ASSERT_TRUE(source.has_value());
		EXPECT_TRUE(std::holds_alternative<EntityID>(source->target()));
		EXPECT_EQ(source->target(), ClaimTarget::entity(low));
		EXPECT_EQ(source->quantity(), 6U);
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->target(), ClaimTarget::goal(goal));

		act(colonist, lowPos);
		EXPECT_FALSE(claimOf(task, ClaimKind::SourceQuantity).has_value());
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 6U);
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->target(), ClaimTarget::entity(high));
	}

	// A craft fetch's in-flight names the Craft root, not the Haul child it was picked through.
	TEST_F(ChainClaimsTest, CraftFetchCountsTowardTheCraftRoot) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stone", 2);
		childGoal(GoalType::Haul, root, station, stationPos, stoneId);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, stoneId, kLanding + pilePos, 8);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, pilePos, "Stone", assets::CapabilityType::Carryable);

		decide(colonist);
		const Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(claimOf(task, ClaimKind::SourceQuantity)->quantity(), 2U);
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->target(), ClaimTarget::entity(station));
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->target(), ClaimTarget::goal(root));
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 2U);
	}

	// A cut claims its source and expects its largest yield toward the root. When it lands the task
	// becomes its own deposit leg: the Use drops, In-flight and Inbound follow what was cut, and the
	// deposit ends them with the task.
	TEST_F(ChainClaimsTest, HarvestForAGoalClaimsTheSourceAndItsExpectedYield) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stick", 5);
		childGoal(GoalType::Harvest, root, station, stationPos, stickId);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, bushPos, "StickBush", assets::CapabilityType::Harvestable);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(cutting(colonist));
		const PlaceKey bushKey = placeKey(kLanding + bushPos, assets::AssetRegistry::Get().getDefNameId("StickBush"));
		const auto	   use = claimOf(task, ClaimKind::Use);
		ASSERT_TRUE(use.has_value());
		EXPECT_TRUE(std::holds_alternative<PlaceKey>(use->target()));
		EXPECT_EQ(use->target(), ClaimTarget::worldKey(bushKey));
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->target(), ClaimTarget::goal(root));
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 3U) << "amountMax, under the need and the carry";
		EXPECT_EQ(ai->claimIndex().useHolder(ClaimTarget::worldKey(bushKey), {})->colonist, colonist);

		act(colonist, bushPos);
		const uint32_t cut = ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Stick");
		ASSERT_GT(cut, 0U);
		ASSERT_EQ(cutLeg(colonist), 1U) << "the cut carries itself in";
		EXPECT_FALSE(claimOf(task, ClaimKind::Use).has_value());
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->target(), ClaimTarget::goal(root));
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), cut);
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->target(), ClaimTarget::entity(station));
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), cut);

		act(colonist, stationPos);
		EXPECT_FALSE(task.isActive());
		EXPECT_TRUE(task.claims.empty());
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Stick"), cut);
	}

	TEST_F(ChainClaimsTest, BuildSiteClearClaimsOnlyItsSource) {
		const glm::vec2 sitePos{4.0F, 4.0F};
		const glm::vec2 bushPos{4.5F, 4.5F};
		const Site		site = constructionSite(sitePos, "Wood", 4);
		GoalTask		mark;
		mark.type = GoalType::Marked;
		mark.owner = GoalOwner::MarkRegistry;
		mark.destinationPosition = kLanding + sitePos;
		mark.marked = MarkedThing{
			.key = placeKey(kLanding + bushPos, assets::AssetRegistry::Get().getDefNameId("StickBush")),
			.kind = ecs::testing::shippedEntries().findMark("harvest"),
			.region = site.blueprint,
		};
		mark.parentGoalId = site.umbrella;
		GoalTaskRegistry::Get().createGoal(std::move(mark));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, bushPos, "StickBush", assets::CapabilityType::Harvestable);

		decide(colonist);
		const Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "cut_marked"));
		ASSERT_EQ(task.claims.size(), 1);
		EXPECT_EQ(task.claims[0].kind(), ClaimKind::Use);
	}

	// Construction delivery carries in goods already held: inbound at the blueprint and in-flight
	// toward the umbrella, with no source.
	TEST_F(ChainClaimsTest, ConstructionDeliveryClaimsTheSiteAndTheUmbrella) {
		const glm::vec2 sitePos{0.0F, 6.0F};
		const Site		site = constructionSite(sitePos, "Stone", 10);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Stone", 4);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		ASSERT_TRUE(task.chain.goal.carried);
		ASSERT_EQ(task.claims.size(), 2);
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->target(), ClaimTarget::entity(site.blueprint));
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 4U);
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->target(), ClaimTarget::goal(site.umbrella));

		act(colonist, sitePos);
		EXPECT_FALSE(task.isActive());
		EXPECT_TRUE(task.claims.empty());
		EXPECT_EQ(world->getComponent<StructureBlueprint>(site.blueprint)->remaining("Stone"), 6U);
	}

	TEST_F(ChainClaimsTest, HungerClaimsTheBushItWalksToAndThirstClaimsNothing) {
		const glm::vec2 bushPos{6.0F, 0.0F};
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		remember(colonist, bushPos, "BerryBush", assets::CapabilityType::Harvestable);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 30.0F;

		decide(colonist);
		const Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "human/fetch_food"));
		ASSERT_EQ(task.claims.size(), 1);
		EXPECT_EQ(task.claims[0].kind(), ClaimKind::Use);
		EXPECT_EQ(
			task.claims[0].target(),
			ClaimTarget::worldKey(placeKey(kLanding + bushPos, assets::AssetRegistry::Get().getDefNameId("BerryBush")))
		);

		const EntityID thirsty = createColonist({0.0F, 20.0F});
		makeHuman(thirsty);
		remember(thirsty, {0.0F, 25.0F}, "Crate", assets::CapabilityType::Drinkable);
		world->getComponent<NeedsComponent>(thirsty)->get("thirst").value = 30.0F;
		decide(thirsty);
		ASSERT_TRUE(running(thirsty, "common/drink_at_water"));
		EXPECT_TRUE(getTask(thirsty)->claims.empty()) << "water is unbounded";
	}

	TEST_F(ChainClaimsTest, PlacingAPackagedItemUsesItUntilPickedUp) {
		const glm::vec2 itemPos{3.0F, 0.0F};
		const EntityID	packaged = world->createEntity();
		ecs::setPosition(*world, packaged, kLanding + itemPos);
		world->addComponent<Appearance>(packaged, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(packaged, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		ASSERT_EQ(task.claims.size(), 1);
		EXPECT_TRUE(std::holds_alternative<EntityID>(task.claims[0].target()));
		EXPECT_EQ(task.claims[0].target(), ClaimTarget::entity(packaged));

		act(colonist, itemPos);
		ASSERT_EQ(placingLeg(colonist), 1);
		EXPECT_TRUE(task.claims.empty()) << "a carried item is possessed";
	}

	// Idling by gathering food (ranked above a wander) lets go of an armful nobody wants just as a wander
	// does: he does not pick berries with his arms full of wood.
	TEST_F(ChainClaimsTest, AnArmfulNobodyWantsIsPutDownToGatherFood) {
		uint32_t dropped = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { dropped += quantity; }));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {4.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		auto& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 4), 4U);

		decide(colonist);
		const EvaluatedOption* chosen = world->getComponent<DecisionTrace>(colonist)->getSelected();
		ASSERT_NE(chosen, nullptr);
		ASSERT_EQ(chosen, gatherOptionOf(colonist));
		EXPECT_EQ(dropped, 4U);
		EXPECT_EQ(ecs::availableQuantity(inventory, "Wood"), 0U);
	}

	// Furniture whose placement is cancelled while it is carried is set down where the colonist stands, as
	// the packaged item it is: never dropped as a loose pile of its name, never left marked carried with
	// empty hands. Placed again, it is picked up from there.
	TEST_F(ChainClaimsTest, FurnitureWhosePlacementIsCancelledIsSetDownPackaged) {
		registerItem("Shelf", 2, 12.0F);
		uint32_t loosePiles = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { loosePiles += quantity; }));
		const glm::vec2 itemPos{3.0F, 0.0F};
		const EntityID	shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + itemPos);
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		act(colonist, itemPos);
		auto& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(inventory.carryingPackagedEntity, static_cast<uint64_t>(shelf));
		ASSERT_TRUE(world->getComponent<Packaged>(shelf)->beingCarried);

		const glm::vec2 stoodAt{5.0F, 1.0F};
		ecs::setPosition(*world, colonist, kLanding + stoodAt);
		world->getComponent<Packaged>(shelf)->targetPosition.reset();
		decide(colonist);
		EXPECT_TRUE(running(colonist, "human/stroll"));
		EXPECT_FALSE(inventory.carryingPackagedEntity.has_value());
		EXPECT_FALSE(inventory.leftHand.has_value());
		EXPECT_FALSE(inventory.rightHand.has_value());
		EXPECT_EQ(loosePiles, 0U) << "no loose pile of a shelf";
		EXPECT_FALSE(world->getComponent<Packaged>(shelf)->beingCarried);
		EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(shelf)->point, stoodAt));

		world->getComponent<Packaged>(shelf)->targetPosition = fromLanding(8.0F, 0.0F);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		EXPECT_TRUE(isNear(getTask(colonist)->chain.target.position, stoodAt)) << "picked up where it was set down";
	}

	// A crate ordered taken apart while it is being lifted stays where it lies, in nobody's hands, for the work of taking it
	// apart.
	TEST_F(ChainClaimsTest, ACrateOrderedApartWhileItIsLiftedStaysWhereItLies) {
		auto&					sites = world->registerSystem<ConstructionSystem>();
		assets::AssetDefinition cabinet;
		cabinet.defName = "Test_Cabinet";
		cabinet.label = "Cabinet";
		cabinet.parts = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
		assets::AssetRegistry::Get().registerTestDefinition(std::move(cabinet));
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_Cabinet";
		recipe.workAmount = assets::kTestRecipeWorkAmount;
		recipe.inputs.push_back({.defName = "Stick", .count = 5});
		recipe.outputs.push_back({.defName = "Test_Cabinet"});
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const glm::vec2 itemPos{3.0F, 0.0F};
		const EntityID	crate = world->createEntity();
		ecs::setPosition(*world, crate, kLanding + itemPos);
		world->addComponent<Appearance>(crate, Appearance{"Test_Cabinet"});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		ecs::setPosition(*world, colonist, kLanding + itemPos);
		getTask(colonist)->state = TaskState::Arrived;
		actions->update(0.25F);
		ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "pickup_packaged"));

		ASSERT_TRUE(orderApart(*world, crate));
		act(colonist, itemPos);
		const auto& inventory = *world->getComponent<Inventory>(colonist);
		EXPECT_FALSE(inventory.carryingPackagedEntity.has_value());
		EXPECT_FALSE(inventory.leftHand.has_value());
		EXPECT_FALSE(inventory.rightHand.has_value());
		ASSERT_TRUE(world->hasComponent<Packaged>(crate));
		EXPECT_FALSE(world->getComponent<Packaged>(crate)->beingCarried);
		EXPECT_EQ(world->getComponent<ecs::Location>(crate)->point, kLanding + itemPos);
		EXPECT_FALSE(getTask(colonist)->isActive());
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);

		for (std::uint32_t update = 0; update < ConstructionSystem::kPassUpdates; ++update) {
			sites.update(0.016F);
		}
		const GoalTask* goal = GoalTaskRegistry::Get().getGoalByDestination(crate);
		ASSERT_NE(goal, nullptr);
		EXPECT_EQ(goal->type, GoalType::Deconstruct);
		EXPECT_EQ(goal->status, GoalStatus::Available);
		decide(colonist);
		EXPECT_TRUE(running(colonist, "deconstruct"));
	}

	// A colonist killed with furniture in his arms leaves it on the ground by him, where the set-down rule says, with its
	// placement still to do: another lifts it from there.
	TEST_F(ChainClaimsTest, FurnitureIsSetDownWhenItsCarrierIsKilled) {
		const glm::vec2 stoodAt{5.0F, 1.0F};
		const glm::vec2 besideHim{5.0F, 2.0F};
		glm::vec2		askedAt{0.0F, 0.0F};
		ecs::followDestroyedHoldersAndOwners(*world, [&](world::WorldPoint at) {
			askedAt = world::offset(kLanding, at);
			return kLanding + besideHim;
		});
		registerItem("Shelf", 2, 12.0F);
		const glm::vec2 itemPos{3.0F, 0.0F};
		const EntityID	shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + itemPos);
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		const EntityID carrier = createColonist({0.0F, 0.0F});
		decide(carrier);
		ASSERT_TRUE(running(carrier, "place_packaged"));
		act(carrier, itemPos);
		ASSERT_EQ(world->getComponent<Inventory>(carrier)->carryingPackagedEntity, static_cast<uint64_t>(shelf));

		ecs::setPosition(*world, carrier, kLanding + stoodAt);
		world->destroyEntity(carrier);
		ASSERT_TRUE(world->isAlive(shelf));
		EXPECT_FALSE(world->getComponent<Packaged>(shelf)->beingCarried);
		EXPECT_TRUE(world->getComponent<Packaged>(shelf)->targetPosition.has_value()) << "still to be placed";
		EXPECT_NEAR(askedAt.x, stoodAt.x, 0.01F);
		EXPECT_NEAR(askedAt.y, stoodAt.y, 0.01F);
		EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(shelf)->point, besideHim));

		const EntityID other = createColonist({0.0F, 0.0F});
		decide(other);
		ASSERT_TRUE(running(other, "place_packaged"));
		EXPECT_TRUE(isNear(getTask(other)->chain.target.position, besideHim)) << "lifted from where it was set down";
		act(other, besideHim);
		EXPECT_EQ(world->getComponent<Inventory>(other)->carryingPackagedEntity, static_cast<uint64_t>(shelf));
	}

	// A packaged storage container with goods in it, set down where its carrier stands, is listed there in the storage
	// container list.
	TEST_F(ChainClaimsTest, AStorageContainerSetDownIsListedWhereItWasSetDown) {
		registerItem("Shelf", 2, 12.0F);
		registerItem("Test_SetDownStone", 1, 0.5F);
		const glm::vec2 itemPos{3.0F, 0.0F};
		const glm::vec2 stoodAt{5.0F, 1.0F};
		const EntityID	shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + itemPos);
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		Inventory goods = Inventory::createForStorage();
		addItem(goods, "Test_SetDownStone", 3);
		world->addComponent<Inventory>(shelf, std::move(goods));
		world->addComponent<StorageConfiguration>(shelf, StorageConfiguration{});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const uint32_t shelfId = assets::AssetRegistry::Get().getDefNameId("Shelf");
		const auto	   storageMask = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Storage));
		world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + itemPos, shelfId, storageMask);
		world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + stoodAt, shelfId, storageMask);
		const auto listedAt = [&]() -> std::optional<world::WorldPoint> {
			uint64_t stamp = 0;
			for (const queries::KnownStorageContainer& known : ai->storageContainers(stamp)) {
				if (known.storageContainer == shelf) {
					return known.position;
				}
			}
			return std::nullopt;
		};
		ASSERT_EQ(listedAt(), kLanding + itemPos);

		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		act(colonist, itemPos);
		ASSERT_EQ(world->getComponent<Inventory>(colonist)->carryingPackagedEntity, static_cast<uint64_t>(shelf));
		ecs::setPosition(*world, colonist, kLanding + stoodAt);
		world->getComponent<Packaged>(shelf)->targetPosition.reset();
		ASSERT_EQ(listedAt(), kLanding + itemPos) << "carried, it is listed where it was picked up";
		decide(colonist);
		ASSERT_EQ(world->getComponent<ecs::Location>(shelf)->point, kLanding + stoodAt);
		EXPECT_EQ(listedAt(), kLanding + stoodAt);
	}

	// Furniture set down where a site will be built goes to the nearest valid ground off every site
	// instead, by the loose-drop rule the world answers with.
	TEST_F(ChainClaimsTest, FurnitureSetDownOnASiteGoesToGroundOffIt) {
		registerItem("Shelf", 2, 12.0F);
		const FootprintBounds site = rectangleFootprint({4.0F, 0.0F}, {7.0F, 3.0F});
		const auto			  onSite = [site](glm::vec2 p) { return site.contains(kLanding + p); };
		const auto			  isGround = [](glm::vec2 p) { return p.x < 9.0F; };
		ai->setSetDownSpotCallback([&](world::WorldPoint at) {
			const auto inMeters = [](const auto& test) { return [test](world::WorldPoint point) { return test(world::offset(kLanding, point)); }; };
			const GroundBox crate{.half = {0.5F, 0.375F}};
			return resourcePileDrops(
					   1, 1, at, {.drawn = [crate](uint32_t) { return crate; }, .fullest = crate}, {},
					   {.isGround = inMeters(isGround), .kept = inMeters(onSite), .offWalls = {}, .offThings = {}}
			)
				.spawns.front()
				.first;
		});
		const glm::vec2 itemPos{3.0F, 0.0F};
		const EntityID	shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + itemPos);
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		act(colonist, itemPos);
		ASSERT_EQ(world->getComponent<Inventory>(colonist)->carryingPackagedEntity, static_cast<uint64_t>(shelf));

		const glm::vec2 stoodAt{5.0F, 1.0F};
		ASSERT_TRUE(onSite(stoodAt));
		ecs::setPosition(*world, colonist, kLanding + stoodAt);
		world->getComponent<Packaged>(shelf)->targetPosition.reset();
		decide(colonist);
		ASSERT_FALSE(world->getComponent<Packaged>(shelf)->beingCarried);
		const glm::vec2 setDown = world::offset(kLanding, world->getComponent<ecs::Location>(shelf)->point);
		EXPECT_FALSE(onSite(setDown)) << "set down at (" << setDown.x << ", " << setDown.y << ")";
		EXPECT_TRUE(isGround(setDown));
	}

	// A colonist who picks the placement again while still holding the furniture (after a need kept it
	// in hand, a release from control) heads straight for the spot, not back to where he picked it up.
	TEST_F(ChainClaimsTest, ReselectingAPlacementWhileCarryingGoesStraightToTheSpot) {
		registerItem("Shelf", 2, 12.0F);
		const glm::vec2 itemPos{3.0F, 0.0F};
		const glm::vec2 spot{8.0F, 0.0F};
		const EntityID	shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + itemPos);
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = kLanding + spot});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		act(colonist, itemPos);
		ASSERT_EQ(world->getComponent<Inventory>(colonist)->carryingPackagedEntity, static_cast<uint64_t>(shelf));

		getTask(colonist)->clear();
		ecs::setPosition(*world, colonist, fromLanding(5.0F, 4.0F));
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		EXPECT_TRUE(isNear(getTask(colonist)->targetPosition, spot));
		EXPECT_EQ(placingLeg(colonist), 1U);
		EXPECT_EQ(world->getComponent<MovementTarget>(colonist)->target, kLanding + spot);

		act(colonist, spot);
		EXPECT_FALSE(world->hasComponent<Packaged>(shelf)) << "installed at the spot";
		EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(shelf)->point, spot));
	}

	// A colonist carrying one packaged item sees another only as an item to go and pick up: held by
	// whoever is on its way to it, never as one it is already delivering.
	TEST_F(ChainClaimsTest, CarryingOnePackagedItemDoesNotMakeAnotherOneDelivering) {
		const auto makePackaged = [&](glm::vec2 at, glm::vec2 target) {
			const EntityID item = world->createEntity();
			ecs::setPosition(*world, item, kLanding + at);
			world->addComponent<Appearance>(item, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world->addComponent<Packaged>(item, Packaged{.targetPosition = kLanding + target});
			return item;
		};
		const EntityID carried = makePackaged({0.0F, 0.0F}, {20.0F, 0.0F});
		const EntityID other = makePackaged({3.0F, 0.0F}, {8.0F, 0.0F});
		const EntityID holder = createColonist({4.0F, 0.0F});
		decide(holder);
		ASSERT_EQ(getTask(holder)->chain.target.entity(), other);

		const EntityID carrier = createColonist({0.0F, 0.0F});
		world->getComponent<Packaged>(carried)->beingCarried = true;
		world->getComponent<Inventory>(carrier)->carryingPackagedEntity = static_cast<uint64_t>(carried);
		decide(carrier);
		bool sawOther = false;
		for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(carrier)->options) {
			if (option.chainGoalId == placementOf(other)) {
				sawOther = true;
				EXPECT_EQ(option.status, OptionStatus::Reserved);
				EXPECT_EQ(option.reservedBy, holder);
				EXPECT_TRUE(isNear(*option.targetPosition, glm::vec2(3.0F, 0.0F))) << "it would go to pick it up, not deliver it";
			}
		}
		EXPECT_TRUE(sawOther);
	}

	// A crate already standing at its spot is installed where it stands, with no lift: the install holds its use, so a
	// second colonist reads it Reserved and does not walk over too.
	TEST_F(ChainClaimsTest, ACrateAtItsSpotIsInstalledByOneColonist) {
		const glm::vec2 spot{3.0F, 0.0F};
		const EntityID	crate = world->createEntity();
		ecs::setPosition(*world, crate, kLanding + spot);
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + spot});
		const EntityID installer = createColonist({0.0F, 0.0F});
		decide(installer);
		ASSERT_TRUE(running(installer, "place_packaged"));
		ASSERT_EQ(placingLeg(installer), 1U) << "nothing to fetch";
		ASSERT_EQ(getTask(installer)->claims.size(), 1U);
		EXPECT_EQ(getTask(installer)->claims[0].target(), ClaimTarget::entity(crate));

		const EntityID other = createColonist({6.0F, 0.0F});
		decide(other);
		EXPECT_FALSE(running(other, "place_packaged"));
		const auto& options = world->getComponent<DecisionTrace>(other)->options;
		const auto	placement = std::ranges::find(options, placementOf(crate), &EvaluatedOption::chainGoalId);
		ASSERT_NE(placement, options.end());
		EXPECT_EQ(placement->status, OptionStatus::Reserved);
		EXPECT_EQ(placement->reservedBy, installer);
	}

	// Any way off its spot, however short, it is picked up first.
	TEST_F(ChainClaimsTest, ACrateCloseToItsSpotIsLiftedBeforeItIsInstalled) {
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(3.0F, 0.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(3.5F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		EXPECT_EQ(placingLeg(colonist), 0U);
		act(colonist, {3.0F, 0.0F});
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->carryingPackagedEntity, static_cast<uint64_t>(crate));
	}

	// A station ordered moved before the next poll still has its old job's goals. Nothing is fetched to where it is going, which
	// would end as it started, and the work he can do is taken up at once.
	TEST_F(ChainClaimsTest, AStationBeingMovedKeepsNobodyFromOtherWork) {
		std::vector<EntityID> stations;
		for (const glm::vec2 at : {glm::vec2{6.0F, 0.0F}, glm::vec2{30.0F, 0.0F}}) {
			const EntityID station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + at);
			world->addComponent<Appearance>(station, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			childGoal(GoalType::Haul, craftRoot(station, at, "Stone", 2), station, at, stoneId);
			stations.push_back(station);
		}
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, fromLanding(2.0F, 0.0F));
		makeLoosePile(*world, pile, stoneId, fromLanding(2.0F, 0.0F), 2);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		// Kept from placing it, or he would do that.
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		world->addComponent<Packaged>(stations[0], Packaged{.targetPosition = fromLanding(7.0F, 0.0F)});
		setWorkPriority(*world, entries.workRows, colonist, entries.findWorkRow("furniture_install"), kWorkForbidden);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(getTask(colonist)->chain.destination.entity(), stations[1]);
	}

	// Carrying the thing, the option reads "Delivering", and the card reads the entry's "Placing" throughout.
	TEST_F(ChainClaimsTest, AColonistCarryingAPlacementReadsDeliveringAndHisCardPlacing) {
		const glm::vec2 itemPos{3.0F, 0.0F};
		const EntityID	crate = world->createEntity();
		ecs::setPosition(*world, crate, kLanding + itemPos);
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		EXPECT_EQ(describeOption(*world, *world->getComponent<DecisionTrace>(colonist)->getSelected()), "Placing Crate");
		const std::string* card = ai->workCardOf(*getTask(colonist));
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Placing");
		act(colonist, itemPos);
		decide(colonist);
		EXPECT_EQ(describeOption(*world, *world->getComponent<DecisionTrace>(colonist)->getSelected()), "Delivering Crate");
	}

	// A placement cancelled before the lift is let go of at the next decision, its claim with it.
	TEST_F(ChainClaimsTest, APlacementCancelledBeforeTheLiftIsLetGo) {
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(3.0F, 0.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		world->getComponent<Packaged>(crate)->targetPosition.reset();
		decide(colonist);
		EXPECT_FALSE(running(colonist, "place_packaged"));
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);
	}

	// A placement cancelled while he sets the crate up is looked at once, and what he is at runs on.
	TEST_F(ChainClaimsTest, APlacementCancelledDuringTheInstallIsLookedAtOnce) {
		const glm::vec2 spot{8.0F, 0.0F};
		const EntityID	crate = world->createEntity();
		ecs::setPosition(*world, crate, kLanding + spot);
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + spot});
		const EntityID colonist = createColonist(spot);
		decide(colonist);
		getTask(colonist)->state = TaskState::Arrived;
		actions->update(0.25F);
		ASSERT_TRUE(world->getComponent<Action>(colonist)->isActive());
		ai->update(0.016F);

		world->getComponent<Packaged>(crate)->targetPosition.reset();
		ai->resetDecisionCounts();
		for (int update = 0; update < 10; ++update) {
			placements->update(0.016F);
			ai->update(0.016F);
		}
		EXPECT_TRUE(world->getComponent<Action>(colonist)->isActive());
		EXPECT_EQ(ai->decisionCounts().of(MoverKind::Colonist, DecisionCause::WorkLost).made, 1U);
		EXPECT_EQ(ai->decisionCounts().total(MoverKind::Colonist).made, 1U);
	}

	// A placement cancelled while he is setting the crate up installs nothing: one he carried is set down beside him, one
	// already at its spot stays with his hands as they were, and he does not take it up again until it is given a spot. One
	// given another spot or turn meanwhile is not installed at the old one either, and he goes on to install it at the new.
	TEST_F(ChainClaimsTest, APlacementCancelledOrMovedDuringTheInstallLeavesTheCrate) {
		const glm::vec2 itemPos{3.0F, 0.0F};
		const glm::vec2 spot{8.0F, 0.0F};
		const auto		crateAt = [&](glm::vec2 at) {
			 const EntityID crate = world->createEntity();
			 ecs::setPosition(*world, crate, kLanding + at);
			 world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			 world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + spot});
			 return crate;
		};
		const auto beginInstall = [&](EntityID colonist) {
			ecs::setPosition(*world, colonist, kLanding + spot);
			getTask(colonist)->state = TaskState::Arrived;
			actions->update(0.25F);
			return world->getComponent<Action>(colonist)->isActive();
		};
		const EntityID carried = crateAt(itemPos);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		act(colonist, itemPos);
		ASSERT_EQ(placingLeg(colonist), 1U);
		ASSERT_TRUE(beginInstall(colonist));
		world->getComponent<Packaged>(carried)->targetPosition.reset();
		decide(colonist);
		act(colonist, spot);
		const auto& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_TRUE(world->hasComponent<Packaged>(carried));
		EXPECT_FALSE(world->getComponent<Packaged>(carried)->beingCarried);
		EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(carried)->point, spot)) << "set down where he stands";
		EXPECT_FALSE(inventory.carryingPackagedEntity.has_value());
		EXPECT_FALSE(inventory.leftHand.has_value());
		EXPECT_FALSE(inventory.rightHand.has_value());
		EXPECT_FALSE(getTask(colonist)->isActive());
		EXPECT_FALSE(getTask(colonist)->decideAtInterval) << "over, not refused";
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);
		decide(colonist);
		EXPECT_FALSE(running(colonist, "place_packaged"));

		world->getComponent<Packaged>(carried)->targetPosition = kLanding + itemPos;
		decide(colonist);
		EXPECT_TRUE(running(colonist, "place_packaged")) << "given a spot again";
		world->destroyEntity(carried);
		world->destroyEntity(colonist); // or he would take the next one first

		const EntityID standing = crateAt(spot);
		const EntityID installer = createColonist(spot);
		decide(installer);
		ASSERT_TRUE(running(installer, "place_packaged"));
		ASSERT_TRUE(beginInstall(installer));
		world->getComponent<Inventory>(installer)->rightHand = ItemStack{"AxePrimitive", 1};
		world->getComponent<Packaged>(standing)->targetPosition.reset();
		act(installer, spot);
		EXPECT_TRUE(world->hasComponent<Packaged>(standing));
		ASSERT_TRUE(world->getComponent<Inventory>(installer)->rightHand.has_value()) << "he never carried the crate";
		EXPECT_EQ(world->getComponent<Inventory>(installer)->rightHand->defName, "AxePrimitive");
		world->destroyEntity(standing);
		world->destroyEntity(installer);

		const std::pair<glm::vec2, float> newPlacements[] = {{{8.0F, 5.0F}, 0.5F}, {spot, 1.25F}};
		for (const auto& [newSpot, newTurn] : newPlacements) {
			const EntityID moved = crateAt(itemPos);
			world->addComponent<Rotation>(moved, Rotation{0.0F});
			world->getComponent<Packaged>(moved)->targetRotation = 0.5F;
			const EntityID mover = createColonist({0.0F, 0.0F});
			decide(mover);
			act(mover, itemPos);
			ASSERT_EQ(placingLeg(mover), 1U);
			ASSERT_TRUE(beginInstall(mover));
			world->getComponent<Packaged>(moved)->targetPosition = kLanding + newSpot;
			world->getComponent<Packaged>(moved)->targetRotation = newTurn;
			act(mover, spot);
			ASSERT_TRUE(world->hasComponent<Packaged>(moved)) << "not at the spot and turn he began with";
			EXPECT_FALSE(world->getComponent<Packaged>(moved)->beingCarried);
			EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(moved)->point, spot)) << "set down where he stands";
			EXPECT_FALSE(world->getComponent<Inventory>(mover)->carryingPackagedEntity.has_value());

			decide(mover);
			ASSERT_TRUE(running(mover, "place_packaged"));
			if (placingLeg(mover) == 0U) {
				act(mover, spot);
			}
			ASSERT_EQ(placingLeg(mover), 1U);
			act(mover, newSpot);
			EXPECT_FALSE(world->hasComponent<Packaged>(moved));
			EXPECT_EQ(world->getComponent<ecs::Location>(moved)->point, kLanding + newSpot);
			EXPECT_EQ(world->getComponent<Rotation>(moved)->radians, newTurn);
			world->destroyEntity(moved);
			world->destroyEntity(mover);
		}
	}

	// A placement whose crate is destroyed, or installed by another, before he lifts it is let go at the next decision: he
	// does not walk on to it or to its spot.
	TEST_F(ChainClaimsTest, APlacementWhoseCrateIsGoneOrInstalledBeforeTheLiftIsLetGo) {
		const auto crateAt = [&](glm::vec2 at) {
			const EntityID crate = world->createEntity();
			ecs::setPosition(*world, crate, kLanding + at);
			world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
			return crate;
		};
		const EntityID destroyed = crateAt({3.0F, 0.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		world->destroyEntity(destroyed);
		decide(colonist);
		EXPECT_FALSE(running(colonist, "place_packaged")) << "its crate destroyed";

		const EntityID installed = crateAt({3.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		world->removeComponent<Packaged>(installed);
		decide(colonist);
		EXPECT_FALSE(running(colonist, "place_packaged")) << "its crate installed by another";
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);
	}

	// A crate given another spot while he carries it is installed at the new spot, a move of a quarter metre included; a
	// move of several metres sends him there too, never to the spot he set out for.
	TEST_F(ChainClaimsTest, ACrateGivenAnotherSpotWhileCarriedIsInstalledAtTheNewSpot) {
		const glm::vec2 itemPos{3.0F, 0.0F};
		const auto		carried = [&](glm::vec2 spot) {
			 const EntityID crate = world->createEntity();
			 ecs::setPosition(*world, crate, kLanding + itemPos);
			 world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			 world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + spot});
			 return crate;
		};
		const EntityID nudged = carried({8.0F, 0.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		act(colonist, itemPos);
		ASSERT_EQ(placingLeg(colonist), 1U);
		const glm::vec2 nudgedSpot{8.25F, 0.0F};
		world->getComponent<Packaged>(nudged)->targetPosition = kLanding + nudgedSpot;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		EXPECT_TRUE(isNear(getTask(colonist)->chain.destination.position, nudgedSpot));
		act(colonist, nudgedSpot);
		EXPECT_FALSE(world->hasComponent<Packaged>(nudged));
		EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(nudged)->point, nudgedSpot)) << "installed at the new spot, not a quarter metre off";

		ecs::setPosition(*world, colonist, fromLanding(0.0F, 0.0F));
		const EntityID moved = carried({8.0F, 0.0F});
		decide(colonist);
		act(colonist, itemPos);
		ASSERT_EQ(placingLeg(colonist), 1U);
		world->getComponent<Packaged>(moved)->targetPosition = fromLanding(8.0F, 5.0F);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		EXPECT_TRUE(isNear(getTask(colonist)->chain.destination.position, glm::vec2(8.0F, 5.0F)));
		EXPECT_EQ(world->getComponent<MovementTarget>(colonist)->target, fromLanding(8.0F, 5.0F));
	}

	// A placement's goal follows the spot the player gives its thing.
	TEST_F(ChainClaimsTest, APlacementFollowsItsThingsSpot) {
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(3.0F, 0.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		placements->update(0.016F);
		ASSERT_NE(placementOf(crate), 0U);
		world->getComponent<Packaged>(crate)->targetPosition = fromLanding(5.0F, 6.0F);
		placements->update(0.016F);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(placementOf(crate))->destinationPosition, fromLanding(5.0F, 6.0F));

		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		const EvaluatedOption* selected = world->getComponent<DecisionTrace>(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_EQ(selected->chainGoalId, placementOf(crate));
	}

	// The switch path rewrites a live instance into a smaller record and accepts the need in one
	// update; the record survives task.clear() and the validator holds through it.
	TEST_F(ChainClaimsTest, NeedKeepsAStowedHaulAsItsSuspendedRecordAndCarryInAdoptsIt) {
		const glm::vec2 sitePos{0.0F, 6.0F};
		const Site		site = constructionSite(sitePos, "Stone", 10);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		auto&			inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Stone", 4);
		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		const uint64_t haulInstance = task.instanceId;

		// Two of the four are gone (used elsewhere); the record keeps only what is still held.
		removeItem(inventory, "Stone", 2);
		addItem(inventory, "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		ASSERT_EQ(task.load.size(), 1U) << "the record survives the switch's task.clear()";
		EXPECT_EQ(task.load[0].instanceId, haulInstance);
		EXPECT_EQ(task.load[0].rootGoalId, site.umbrella);
		EXPECT_EQ(task.load[0].claims.size(), 2);
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, stoneId, {}), 2U);
		EXPECT_EQ(ai->claimIndex().inboundItems(site.blueprint, stoneId, {}), 2U);
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, stoneId, {.colonist = colonist}), 0U);

		// Another need keeps it.
		task.clear();
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		ASSERT_EQ(task.load.size(), 1U);

		// Fed, the colonist carries the goods in again under the same instance, counted once.
		removeItem(inventory, "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 100.0F;
		task.clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_TRUE(task.load.empty());
		EXPECT_EQ(task.instanceId, haulInstance);
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 2U);
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, stoneId, {}), 2U) << "adopted, not appended twice";
		EXPECT_EQ(ai->claimIndex().inboundItems(site.blueprint, stoneId, {}), 2U);
	}

	// A record claims only what the colonist still holds, and goes when its root goal does. Another beside it is untouched, and
	// is carried in after the need.
	TEST_F(ChainClaimsTest, ASuspendedRecordFollowsTheGoodsAndItsRoot) {
		const glm::vec2 sitePos{0.0F, 6.0F};
		const Site		site = constructionSite(sitePos, "Stone", 10);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		auto&			inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Stone", 4);
		addItem(inventory, "Berry", 1);
		decide(colonist);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_EQ(task.load.size(), 1U);
		ASSERT_EQ(ai->claimIndex().inFlight(site.umbrella, stoneId, {}), 4U);

		const Site	   other = constructionSite({0.0F, -6.0F}, "Stick", 10);
		const uint64_t sticks = GoalTaskRegistry::Get().allocateClaimSeq();
		addItem(inventory, "Stick", 2);
		task.load.push_back({.instanceId = sticks, .claimSeq = sticks, .rootGoalId = other.umbrella, .itemDefNameId = stickId});
		ASSERT_TRUE(task.load[1].claims.push(Claim::inbound(static_cast<uint64_t>(other.blueprint), stickId, 2)));
		ASSERT_TRUE(task.load[1].claims.push(Claim::inFlight(other.umbrella, stickId, 2)));

		// Three of the stones are used while the colonist sees to its need.
		removeItem(inventory, "Stone", 3);
		decide(colonist);
		ASSERT_EQ(task.load.size(), 2U);
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, stoneId, {}), 1U) << "others see only the stone still held";
		EXPECT_EQ(ai->claimIndex().inboundItems(site.blueprint, stoneId, {}), 1U);
		EXPECT_EQ(ai->claimIndex().inFlight(other.umbrella, stickId, {}), 2U);

		GoalTaskRegistry::Get().removeGoal(site.umbrella);
		decide(colonist);
		ASSERT_EQ(task.load.size(), 1U) << "a record toward a goal that is gone is dropped";
		EXPECT_EQ(task.load[0].itemDefNameId, stickId);
		EXPECT_EQ(indexedClaimsOf(colonist), task.claims.size() + task.load[0].claims.size());

		removeItem(inventory, "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 100.0F;
		task.clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_EQ(task.instanceId, sticks);
		EXPECT_TRUE(task.load.empty());
	}

	// A carry-in adopts a record only when it delivers where the record was delivering.
	TEST_F(ChainClaimsTest, AdoptionMatchesTheRecordsDestination) {
		const Site	  site = constructionSite({0.0F, 6.0F}, "Stone", 10);
		const ChainGoal carryIn{.goalId = site.umbrella, .rootGoalId = site.umbrella, .item = stoneId, .quantity = 2, .carried = true};
		SuspendedWork record{.instanceId = 3, .claimSeq = 3, .rootGoalId = site.umbrella, .itemDefNameId = stoneId};
		ASSERT_TRUE(record.claims.push(Claim::inbound(static_cast<uint64_t>(site.blueprint), stoneId, 2)));
		ASSERT_TRUE(record.claims.push(Claim::inFlight(site.umbrella, stoneId, 2)));

		Task task;
		task.load = {record};
		EXPECT_EQ(recordToAdopt(task, carryIn, site.blueprint + 1), nullptr);
		EXPECT_EQ(recordToAdopt(task, carryIn, site.blueprint), &task.load[0]);
	}

	TEST_F(ChainClaimsTest, AnySelectionButANeedOrTheCarryInDiscardsTheRecord) {
		const glm::vec2 sitePos{0.0F, 6.0F};
		const Site		site = constructionSite(sitePos, "Stone", 10);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		auto&			inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Stone", 4);
		addItem(inventory, "Berry", 1);
		decide(colonist);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_EQ(task.load.size(), 1U);

		// The site no longer wants the goods: the next pick is Wander, and the record goes.
		GoalTaskRegistry::Get().updateGoal(site.umbrella, [](GoalTask& goal) { goal.acceptedDefNameIds.clear(); });
		removeItem(inventory, "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 100.0F;
		task.clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/stroll"));
		EXPECT_TRUE(task.load.empty());
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, stoneId, {}), 0U) << "gone from the index in the same update";
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);
	}

	TEST_F(ChainClaimsTest, ADroppedArmfulLeavesNoRecordAndNoClaims) {
		int drops = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) { ++drops; }));

		const glm::vec2 sitePos{0.0F, 6.0F};
		const Site		site = constructionSite(sitePos, "Wood", 10);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		auto&			inventory = *world->getComponent<Inventory>(colonist);
		inventory.leftHand = ItemStack{"Wood", 4};
		inventory.rightHand = ItemStack{"Wood", 4};
		addItem(inventory, "Berry", 1);
		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));

		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_EQ(drops, 1);
		EXPECT_TRUE(task.load.empty());
		EXPECT_TRUE(task.claims.empty());
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, woodId, {}), 0U);
	}

	// An armful no chain of his is carrying goes down too before a critical need's chain that wants free hands, and stays for
	// one that does not.
	TEST_F(ChainClaimsTest, AnArmfulOfNoTaskIsPutDownToEatWhenHungerIsCritical) {
		uint32_t dropped = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { dropped += quantity; }));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		auto&		   inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Berry", 1);
		ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 4), 4U);
		auto& needs = *world->getComponent<NeedsComponent>(colonist);

		needs.get("energy").value = 5.0F;
		decide(colonist);
		ASSERT_EQ(getTask(colonist)->chain.entryKind, ChainEntryKind::Need);
		EXPECT_EQ(dropped, 0U) << "sleep takes no free hands to set out for";

		needs.get("energy").value = 100.0F;
		needs.get("hunger").value = 5.0F;
		getTask(colonist)->clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_EQ(dropped, 4U);
		EXPECT_EQ(ecs::availableQuantity(inventory, "Wood"), 0U);
	}

	// A colonist interrupted beside a wood storage container puts its armful away there inside an AI update; a second
	// colonist deciding later in that update sizes its haul to the room the storage container has left, not what it had
	// when the first colonist decided.
	TEST_F(ChainClaimsTest, GoodsPutAwayInsideAnUpdateShowInLaterDecisions) {
		const glm::vec2 containerPos{1.0F, 0.0F};
		const EntityID	container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerPos);
		world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium, .maxAmount = 10});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		GoalTask umbrella;
		umbrella.type = GoalType::Haul;
		umbrella.owner = GoalOwner::StorageGoalSystem;
		umbrella.destinationEntity = container;
		umbrella.destinationPosition = kLanding + containerPos;
		umbrella.acceptedDefNameIds = {woodId};
		GoalTaskRegistry::Get().createGoal(std::move(umbrella));

		const Site	   site = constructionSite({0.0F, 6.0F}, "Wood", 10);
		const EntityID carrier = createColonist({0.0F, 0.0F});
		auto&		   inventory = *world->getComponent<Inventory>(carrier);
		inventory.leftHand = ItemStack{"Wood", 8};
		inventory.rightHand = ItemStack{"Wood", 8};
		addItem(inventory, "Berry", 1);
		decide(carrier);
		ASSERT_TRUE(running(carrier, "carry_in"));
		// The site is called off, so the storage container is what wants wood when the hauler decides.
		GoalTaskRegistry::Get().removeGoal(site.umbrella);

		const glm::vec2 pilePos{0.0F, -5.0F};
		const EntityID	pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, woodId, kLanding + pilePos, 10);
		const EntityID hauler = createColonist({0.0F, -3.0F});
		remember(hauler, pilePos, "Wood", assets::CapabilityType::Carryable);

		world->getComponent<NeedsComponent>(carrier)->get("hunger").value = 5.0F;
		decideAll({carrier, hauler});
		ASSERT_TRUE(running(carrier, "human/eat_a_meal"));
		ASSERT_EQ(world->getComponent<Inventory>(container)->getQuantity("Wood"), 8U) << "put away in the storage container within reach";
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		ASSERT_EQ(getTask(hauler)->chain.destination.entity(), container);
		EXPECT_EQ(getTask(hauler)->chain.goal.quantity, 2U) << "the storage container takes ten, and holds eight now";
	}

	// A full armful of wood nobody wants fills the colonist's carry, so every haul reads no room. It puts
	// the armful down before it wanders, takes the stone haul at its next decision, and the wood pile is
	// hauled once a storage container wants wood.
	TEST_F(ChainClaimsTest, AnArmfulNobodyWantsIsPutDown) {
		struct Drop {
			glm::vec2 at;
			uint32_t  quantity;
		};
		std::vector<Drop> drops;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y; drops.push_back({{x, y}, quantity}); }));
		const glm::vec2 containerPos{0.0F, 10.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		storageGoal(container, containerPos);
		const glm::vec2 stonePos{5.0F, 0.0F};
		const EntityID	stone = world->createEntity();
		ecs::setPosition(*world, stone, kLanding + stonePos);
		makeLoosePile(*world, stone, stoneId, kLanding + stonePos, 4);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, stonePos, "Stone", assets::CapabilityType::Carryable);
		auto& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 14), 14U);

		decide(colonist);
		EXPECT_TRUE(running(colonist, "human/stroll"));
		ASSERT_EQ(drops.size(), 1U);
		EXPECT_EQ(drops.front().quantity, 14U);
		EXPECT_EQ(ecs::availableQuantity(inventory, "Wood"), 0U);

		getTask(colonist)->clear();
		decide(colonist);
		EXPECT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(assets::AssetRegistry::Get().getDefName(getTask(colonist)->chain.goal.item), "Stone") << "free hands take other work";

		const EntityID wood = world->createEntity();
		ecs::setPosition(*world, wood, kLanding + drops.front().at);
		makeLoosePile(*world, wood, woodId, kLanding + drops.front().at, drops.front().quantity);
		const EntityID other = createColonist({0.0F, 1.0F});
		remember(other, drops.front().at, "Wood", assets::CapabilityType::Carryable);
		world->getComponent<StorageConfiguration>(container)->setRule(
			StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium}
		);
		GoalTaskRegistry::Get().updateGoal(GoalTaskRegistry::Get().getGoalByDestination(container)->id, [&](GoalTask& goal) {
			goal.acceptedDefNameIds.push_back(woodId);
		});
		decide(other);
		EXPECT_TRUE(running(other, "haul_from_pile"));
		EXPECT_EQ(assets::AssetRegistry::Get().getDefName(getTask(other)->chain.goal.item), "Wood") << "the pile is hauled once a root wants it";
	}

	// Walking an armful of wood to a storage container, he is offered a site that wants it (a higher tier). The carry-in
	// to the site delivers what he holds, so it needs no free hands: the wood goes with him, not onto the
	// ground to be fetched again.
	TEST_F(ChainClaimsTest, AnArmfulBoundForAStorageContainerGoesToASiteWithoutBeingDropped) {
		uint32_t dropped = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { dropped += quantity; }));
		const glm::vec2 containerPos{0.0F, 10.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		world->getComponent<StorageConfiguration>(container)->setRule(
			StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium}
		);
		const uint64_t umbrella = storageGoal(container, containerPos);
		GoalTaskRegistry::Get().updateGoal(umbrella, [&](GoalTask& goal) { goal.acceptedDefNameIds.push_back(woodId); });
		const EntityID colonist = createColonist({0.0F, 0.0F});
		auto&		   inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 14), 14U);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		ASSERT_EQ(getTask(colonist)->chain.goal.rootGoalId, umbrella);

		const glm::vec2 sitePos{10.0F, 0.0F};
		const Site		site = constructionSite(sitePos, "Wood", 14);
		decide(colonist);
		const Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_EQ(task.chain.goal.rootGoalId, site.umbrella);
		EXPECT_TRUE(task.chain.goal.carried);
		EXPECT_EQ(ecs::availableQuantity(inventory, "Wood"), 14U);
		EXPECT_EQ(dropped, 0U);

		act(colonist, sitePos);
		EXPECT_EQ(world->getComponent<StructureBlueprint>(site.blueprint)->remaining("Wood"), 0U);
	}

	// A haul claims of a pile what he can lift now, not what an empty-handed colonist could: the rest stays
	// free for others from the moment he accepts.
	TEST_F(ChainClaimsTest, AHaulClaimsWhatHeCanLiftNow) {
		registerItem("Rock", 1, 30.0F);
		const glm::vec2 containerPos{0.0F, 10.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		storageGoal(container, containerPos);
		const glm::vec2 stonePos{5.0F, 0.0F};
		const EntityID	stone = world->createEntity();
		ecs::setPosition(*world, stone, kLanding + stonePos);
		makeLoosePile(*world, stone, stoneId, kLanding + stonePos, 40);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, stonePos, "Stone", assets::CapabilityType::Carryable);
		auto& inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Rock", 1);
		const auto&	   registry = assets::AssetRegistry::Get();
		const uint32_t liftNow = ecs::pickupUnitsThatFit(inventory, registry, "Stone", ecs::carriedCargoMassKg(inventory, registry));
		ASSERT_GT(liftNow, 0U);
		ASSERT_LT(liftNow, ecs::cargoUnitsPerTrip(registry, "Stone", inventory.carryCapacityKg));

		decide(colonist);
		const Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(task.chain.goal.quantity, liftNow);
		const auto source = claimOf(task, ClaimKind::SourceQuantity);
		ASSERT_TRUE(source.has_value());
		EXPECT_EQ(source->quantity(), liftNow);
	}

	// Loose stone lies beside a Low storage container and far from a High one that also wants it: he carries it to the
	// High storage container, so it is never stocked into the Low storage container only to be pulled out again.
	TEST_F(ChainClaimsTest, LooseStockGoesToTheHigherPriorityStorageContainerFirst) {
		const glm::vec2 lowPos{4.0F, 0.0F};
		const glm::vec2 highPos{-40.0F, 0.0F};
		const EntityID	low = makeStorageContainer(lowPos, StoragePriority::Low);
		const EntityID	high = makeStorageContainer(highPos, StoragePriority::High);
		storageGoal(low, lowPos);
		storageGoal(high, highPos);
		const glm::vec2 stonePos{5.0F, 0.0F};
		const EntityID	stone = world->createEntity();
		ecs::setPosition(*world, stone, kLanding + stonePos);
		makeLoosePile(*world, stone, stoneId, kLanding + stonePos, 4);
		const EntityID colonist = createColonist({6.0F, 0.0F});
		remember(colonist, stonePos, "Stone", assets::CapabilityType::Carryable);

		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(getTask(colonist)->chain.destination.entity(), high);
	}

	// The task panel lists a storage goal only while a colonist is offered work toward it: a storage container that
	// wants stone when no loose stone is known, or one with room for a category nobody has any of, has
	// nothing to do.
	TEST_F(ChainClaimsTest, AStorageGoalHasWorkOnlyWhileAColonistIsOfferedSome) {
		const glm::vec2 containerPos{0.0F, 10.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		const uint64_t	umbrella = storageGoal(container, containerPos);
		const EntityID	furnitureStorageContainer = makeStorageContainer({10.0F, 10.0F}, StoragePriority::Medium);
		world->getComponent<StorageConfiguration>(furnitureStorageContainer)->rules =
			StorageConfiguration::createDefault(assets::StorageCapability{}).rules;
		GoalTask anyFurniture;
		anyFurniture.type = GoalType::Haul;
		anyFurniture.owner = GoalOwner::StorageGoalSystem;
		anyFurniture.destinationEntity = furnitureStorageContainer;
		anyFurniture.destinationPosition = fromLanding(10.0F, 10.0F);
		anyFurniture.acceptedCategories = {assets::ItemCategory::Furniture};
		const uint64_t furnitureUmbrella = GoalTaskRegistry::Get().createGoal(std::move(anyFurniture));
		ClaimIndex	   claims;
		const auto	   hasWork = [&](uint64_t goal) {
			return ColonyGoalWork(*world, claims).hasWork(*GoalTaskRegistry::Get().getGoal(goal));
		};
		const EntityID colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Colonist>(colonist, Colonist{.name = "Ann"}); // the panel reads colonists only

		decide(colonist);
		EXPECT_FALSE(hasWork(umbrella)) << "no stone is known";
		EXPECT_FALSE(hasWork(furnitureUmbrella));

		const glm::vec2 stonePos{5.0F, 0.0F};
		const EntityID	stone = world->createEntity();
		ecs::setPosition(*world, stone, kLanding + stonePos);
		makeLoosePile(*world, stone, stoneId, kLanding + stonePos, 4);
		remember(colonist, stonePos, "Stone", assets::CapabilityType::Carryable);
		decide(colonist);
		EXPECT_TRUE(hasWork(umbrella));
		EXPECT_FALSE(hasWork(furnitureUmbrella)) << "nobody knows any furniture";

		ai->enterControl(colonist);
		decide(colonist);
		EXPECT_FALSE(hasWork(umbrella)) << "a controlled colonist is offered nothing";
		ai->releaseControl(colonist);
		decide(colonist);
		EXPECT_TRUE(hasWork(umbrella)) << "offered again once released";

		getTask(colonist)->clear();
		world->getComponent<StorageConfiguration>(container)->rules.front().maxAmount = 3;
		addItem(*world->getComponent<Inventory>(container), "Stone", 3);
		decide(colonist);
		EXPECT_FALSE(hasWork(umbrella)) << "the storage container is at its max";
	}

	TEST_F(ChainClaimsTest, PlayerControlAndDestructionLeaveNoClaims) {
		const glm::vec2 sitePos{0.0F, 6.0F};
		const Site		site = constructionSite(sitePos, "Stone", 20);
		const EntityID	controlled = createColonist({0.0F, 0.0F});
		const EntityID	destroyed = createColonist({1.0F, 0.0F});
		const EntityID	bystander = createColonist({2.0F, 0.0F});
		for (EntityID colonist : {controlled, destroyed}) {
			addItem(*world->getComponent<Inventory>(colonist), "Stone", 3);
		}
		decide(controlled);
		ASSERT_EQ(ai->claimIndex().inFlight(site.umbrella, stoneId, {}), 6U);

		// A stowed haul held as a record goes too.
		addItem(*world->getComponent<Inventory>(controlled), "Berry", 1);
		world->getComponent<NeedsComponent>(controlled)->get("hunger").value = 5.0F;
		decide(controlled);
		ASSERT_EQ(getTask(controlled)->load.size(), 1U);

		ai->enterControl(controlled);
		EXPECT_FALSE(getTask(controlled)->isActive());
		EXPECT_TRUE(getTask(controlled)->load.empty());
		EXPECT_EQ(indexedClaimsOf(controlled), 0U);

		world->destroyEntity(destroyed);
		decide(bystander);
		EXPECT_EQ(indexedClaimsOf(controlled), 0U);
		EXPECT_EQ(indexedClaimsOf(destroyed), 0U);
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, stoneId, {}), 0U);
	}

	// =============================================================================
	// Provisions: a colonist's own food is never delivered to a root, by a carry-in or along with a
	// cut. Food it was sent to fetch or cut for a root is that root's cargo, an interruption included.
	// =============================================================================

	// A hungry colonist's only meal is wanted by a craft and by a storage container: neither is offered it.
	TEST_F(ChainClaimsTest, AColonistsOwnFoodIsNeverDelivered) {
		const uint32_t	berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		const glm::vec2 stationPos{0.0F, 6.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		craftRoot(station, stationPos, "Berry", 3);
		const glm::vec2 containerPos{0.0F, -6.0F};
		const EntityID	container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerPos);
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		GoalTask umbrella;
		umbrella.type = GoalType::Haul;
		umbrella.owner = GoalOwner::StorageGoalSystem;
		umbrella.destinationEntity = container;
		umbrella.destinationPosition = kLanding + containerPos;
		umbrella.acceptedDefNameIds = {berryId};
		GoalTaskRegistry::Get().createGoal(std::move(umbrella));

		const EntityID colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 60.0F;
		decide(colonist);
		const auto carryIn = ecs::testing::shippedEntries().findChain("carry_in");
		for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
			EXPECT_FALSE(option.chain == carryIn) << "its berry was offered to " << option.chainGoalId;
		}
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 1U);
	}

	TEST_F(ChainClaimsTest, TheIndexIsBuiltOnceAnUpdateAndOnlyWhenRead) {
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({2.0F, 0.0F});
		const auto	   builds = [&] { return ai->decisionCounts().claimIndexBuilds(); };
		decideAll({first, second});
		(void)ai->claimIndex();
		EXPECT_EQ(builds(), 1U) << "two deciders and a reader after them";

		getTask(first)->restartDecisionTimer();
		getTask(second)->restartDecisionTimer();
		for (const EntityID colonist : {first, second}) {
			ai->enterControl(colonist);
		}
		ai->update(0.016F);
		EXPECT_EQ(builds(), 1U) << "nobody decided and nobody read it";
		Task& task = *getTask(first);
		task.instanceId = task.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
		ASSERT_TRUE(task.claims.push(Claim::use(second)));
		ai->appendClaims(first, task);
		EXPECT_EQ(builds(), 1U) << "filing reads nothing";
		EXPECT_TRUE(ai->claimIndex().useHolder(ClaimTarget::entity(second), {}).has_value());
		EXPECT_EQ(builds(), 2U);
	}

	class ProvisionsTest : public ChainClaimsTest {
	  protected:
		/// A storage container stocking berries toward `minimum` by cutting: its umbrella and the stocking Harvest child.
		struct BerryStorageContainer {
			EntityID container;
			uint64_t umbrella;
		};

		void SetUp() override {
			ChainClaimsTest::SetUp();
			registerHarvestable("FullBerryBush", "Berry", 3, 3);
			berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		}

		BerryStorageContainer berryStorageContainer(glm::vec2 position, uint32_t minimum) {
			const EntityID container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + position);
			world->addComponent<Inventory>(container, Inventory::createForStorage());
			StorageConfiguration config;
			config.setRule(StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .minAmount = minimum});
			world->addComponent<StorageConfiguration>(container, std::move(config));
			auto&	 goals = GoalTaskRegistry::Get();
			GoalTask umbrella;
			umbrella.type = GoalType::Haul;
			umbrella.owner = GoalOwner::StorageGoalSystem;
			umbrella.destinationEntity = container;
			umbrella.destinationPosition = kLanding + position;
			umbrella.acceptedDefNameIds = {berryId};
			const uint64_t umbrellaId = goals.createGoal(std::move(umbrella));
			GoalTask harvest;
			harvest.type = GoalType::Harvest;
			harvest.owner = GoalOwner::StorageGoalSystem;
			harvest.destinationEntity = container;
			harvest.destinationPosition = kLanding + position;
			harvest.acceptedDefNameIds = {berryId};
			harvest.yieldDefNameId = berryId;
			harvest.parentGoalId = umbrellaId;
			goals.createGoal(std::move(harvest));
			return {container, umbrellaId};
		}

		uint32_t berryId = 0;
	};

	// A colonist with two berries of its own cuts three for a storage container: the three go in, its two stay.
	TEST_F(ProvisionsTest, ACutCarriesInOnlyWhatItLanded) {
		const glm::vec2				containerPos{0.0F, 6.0F};
		const BerryStorageContainer stock = berryStorageContainer(containerPos, 10);
		const EntityID				colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 2);
		remember(colonist, {3.0F, 0.0F}, "FullBerryBush", assets::CapabilityType::Harvestable);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(cutting(colonist));
		EXPECT_FALSE(claimOf(task, ClaimKind::Inbound).has_value()) << "its own berries are no cut's cargo";
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 3U);
		act(colonist, world::offset(kLanding, task.targetPosition));
		ASSERT_EQ(cutLeg(colonist), 1U);
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 3U) << "the delivery carries what the cut landed";
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 3U);

		act(colonist, containerPos);
		EXPECT_EQ(world->getComponent<Inventory>(stock.container)->getQuantity("Berry"), 3U);
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 2U) << "its own two stay with it";
	}

	// Berries cut for a storage container are that storage container's cargo: a need that interrupts their delivery keeps them as
	// the suspended record, and the carry-in that follows takes the same instance and delivers them.
	TEST_F(ProvisionsTest, FoodCutForAStorageContainerIsResumedAfterANeed) {
		const glm::vec2				containerPos{0.0F, 6.0F};
		const BerryStorageContainer stock = berryStorageContainer(containerPos, 3);
		const EntityID				colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {3.0F, 0.0F}, "FullBerryBush", assets::CapabilityType::Harvestable);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(cutting(colonist));
		act(colonist, world::offset(kLanding, task.targetPosition));
		ASSERT_EQ(cutLeg(colonist), 1U);
		const uint64_t delivery = task.instanceId;

		makeHuman(colonist);
		world->getComponent<NeedsComponent>(colonist)->get("bladder").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/relieve_bladder"));
		ASSERT_EQ(task.load.size(), 1U);
		EXPECT_EQ(ai->claimIndex().inFlight(stock.umbrella, berryId, {}), 3U) << "the berries stay the storage container's while it sees to the need (sleep would release them)";

		world->getComponent<NeedsComponent>(colonist)->get("bladder").value = 100.0F;
		task.clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_TRUE(task.chain.goal.carried);
		EXPECT_EQ(task.instanceId, delivery) << "the carry-in adopted the interrupted delivery";
		EXPECT_EQ(task.chain.goal.quantity, 3U);
		act(colonist, containerPos);
		EXPECT_EQ(world->getComponent<Inventory>(stock.container)->getQuantity("Berry"), 3U);
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 0U);
	}

	// Berries fetched from a pile for a craft are its cargo; the colonist's own meal is not lifted with them.
	TEST_F(ProvisionsTest, FoodFetchedForACraftIsDeliveredAndTheMealKept) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Berry", 3);
		childGoal(GoalType::Haul, root, station, stationPos, berryId);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, berryId, kLanding + pilePos, 5);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		remember(colonist, pilePos, "Berry", assets::CapabilityType::Carryable);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_FALSE(task.chain.goal.carried) << "its own berry is not the craft's";
		EXPECT_EQ(task.chain.goal.quantity, 3U);
		act(colonist, pilePos);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 3U);
		act(colonist, stationPos);
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Berry"), 3U);
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 1U) << "its meal stays with it";
	}

	// Berries lifted for a storage container whose delivery is cancelled stay in his pack, his provisions: only a
	// tool is set down when its delivery ends.
	TEST_F(ProvisionsTest, FoodWhoseDeliveryEndsIsKeptAsProvisions) {
		int drops = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) { ++drops; }));
		const glm::vec2				containerPos{0.0F, 6.0F};
		const glm::vec2				pilePos{3.0F, 0.0F};
		const BerryStorageContainer stock = berryStorageContainer(containerPos, 3);
		const EntityID				pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, berryId, kLanding + pilePos, 3);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, pilePos, "Berry", assets::CapabilityType::Carryable);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_FALSE(task.chain.goal.carried);
		act(colonist, pilePos);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_TRUE(claimOf(task, ClaimKind::Inbound).has_value());
		ASSERT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 3U);

		task.clear();
		decide(colonist);
		EXPECT_EQ(drops, 0) << "nothing goes to the ground";
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 3U);
		EXPECT_EQ(world->getComponent<Inventory>(stock.container)->getQuantity("Berry"), 0U);
		EXPECT_TRUE(task.abandoned.empty());
	}

	/// Where a hauler carries an axe of his own, if he has one.
	enum class OwnTool : uint8_t { None, Belt, Hand, Pack };

	class EquipmentTest : public ChainClaimsTest {
	  protected:
		struct Drop {
			std::string item;
			uint32_t	quantity = 0;
			glm::vec2	position{0.0F, 0.0F};
			EntityID	uniqueItem = kInvalidEntity;
		};

		void SetUp() override {
			ChainClaimsTest::SetUp();
			assets::AssetDefinition axe;
			axe.defName = "Axe";
			axe.label = "Axe";
			axe.handsRequired = 1;
			axe.category = assets::ItemCategory::Tool;
			axe.capabilities.carryable = assets::CarryableCapability{1};
			axe.itemProperties = assets::ItemProperties{};
			axe.itemProperties->stackSize = 1;
			axe.itemProperties->massKg = 1.5F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
			axeId = assets::AssetRegistry::Get().getDefNameId("Axe");
			ai->setDropResourceCallback([this](Goods goods, world::WorldPoint at, world::WorldPoint) {
				Drop drop{.item = goods.defName(), .position = world::offset(kLanding, at)};
				if (!goods.uniqueItems().empty()) {
					drop.uniqueItem = goods.uniqueItems().front();
				}
				drop.quantity = unitsOf(std::move(goods));
				drops.push_back(std::move(drop));
			});
		}

		uint32_t axesToKeep = 1; // the storage container's minimum of them

		/// A storage container at `kContainerPos` that asks for axes, and its umbrella.
		void makeAxeStorageContainer() {
			container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + kContainerPos);
			world->addComponent<Inventory>(container, Inventory::createForStorage());
			StorageConfiguration config;
			config.setRule(StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .minAmount = axesToKeep});
			world->addComponent<StorageConfiguration>(container, std::move(config));
			GoalTask umbrella;
			umbrella.type = GoalType::Haul;
			umbrella.owner = GoalOwner::StorageGoalSystem;
			umbrella.destinationEntity = container;
			umbrella.destinationPosition = kLanding + kContainerPos;
			umbrella.acceptedDefNameIds = {axeId};
			axeGoal = GoalTaskRegistry::Get().createGoal(std::move(umbrella));
		}

		/// A loose axe at `position`, which the colonist remembers: the axe.
		EntityID looseAxe(glm::vec2 position) {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + position);
			makeLoosePile(*world, pile, axeId, kLanding + position, 1);
			remember(colonist, position, "Axe", assets::CapabilityType::Carryable);
			return world->getComponent<ResourceStack>(pile)->uniqueItem;
		}

		/// Another tool, `name`, that stacks to `stackSize` in a pack slot.
		static uint32_t registerTool(const std::string& name, uint32_t stackSize) {
			assets::AssetDefinition tool;
			tool.defName = name;
			tool.label = name;
			tool.handsRequired = 1;
			tool.category = assets::ItemCategory::Tool;
			tool.capabilities.carryable = assets::CarryableCapability{1};
			tool.itemProperties = assets::ItemProperties{};
			tool.itemProperties->stackSize = stackSize;
			tool.itemProperties->massKg = 0.5F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(tool));
			return assets::AssetRegistry::Get().getDefNameId(name);
		}

		/// The colonist's task made a work chain that carries `quantity` of `item` toward the storage container, as its
		/// delivery leg would hold them.
		void carriesForTheContainer(uint32_t item, uint32_t quantity) {
			Task& task = *getTask(colonist);
			ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "carry_in"));
			task.chain.entryKind = ChainEntryKind::Work;
			task.chain.goal.item = item;
			task.chain.goal.cargo = quantity;
			task.claims.clear();
			ASSERT_TRUE(task.claims.push(Claim::inbound(static_cast<uint64_t>(container), item, quantity)));
			ASSERT_TRUE(task.claims.push(Claim::inFlight(axeGoal, item, quantity)));
		}

		/// His haul on its way to lift one more loose axe for the storage container, handed one a gathering carried.
		void startHaulHandedAnAxe(glm::vec2 pileAt = kPilePos) {
			ASSERT_EQ(
				startHandedLeg(
					colonist,
					{.work = "haul_pile",
					 .source = pileSource(pileAt, axeId, 1),
					 .destination = container,
					 .destinationAt = kContainerPos,
					 .root = axeGoal,
					 .item = axeId,
					 .cargo = 1,
					 .planned = 1,
					 .rung = "opportunistic_work"}
				),
				ChainRun::Running
			);
		}

		/// What the drops so far put on the ground of `item`.
		[[nodiscard]] uint32_t dropped(const std::string& item) const {
			uint32_t quantity = 0;
			for (const Drop& drop : drops) {
				quantity += drop.item == item ? drop.quantity : 0U;
			}
			return quantity;
		}

		/// The piles the drops so far would leave, remembered by the colonist.
		void landDrops() {
			for (const Drop& drop : drops) {
				ASSERT_EQ(drop.item, "Axe");
				looseAxe(drop.position);
			}
			drops.clear();
		}

		void giveOwnAxe(Inventory& inventory, OwnTool where) {
			switch (where) {
				case OwnTool::None:
					break;
				case OwnTool::Belt:
					ASSERT_TRUE(stowToBelt(*world, inventory, "Axe"));
					break;
				case OwnTool::Hand:
					ASSERT_TRUE(pickUp(*world, inventory, "Axe"));
					break;
				case OwnTool::Pack:
					ASSERT_EQ(addItem(*world, inventory, "Axe", 1), 1U);
					break;
			}
		}

		/// The colonist, carrying his own axe at `where`, is sent for a loose axe the storage container asks for: the axe.
		void sendForALooseAxe(OwnTool where) {
			makeAxeStorageContainer();
			colonist = createColonist({0.0F, 0.0F});
			giveOwnAxe(*world->getComponent<Inventory>(colonist), where);
			lifted = {looseAxe(kPilePos)};
			decide(colonist);
			ASSERT_TRUE(running(colonist, "haul_from_pile")) << "his own axe is not the storage container's";
			ASSERT_EQ(getTask(colonist)->chain.goal.quantity, 1U);
		}

		/// He has picked the loose axe up and carries it toward the storage container.
		void beginDelivery(OwnTool where) {
			ASSERT_NO_FATAL_FAILURE(sendForALooseAxe(where));
			ASSERT_NO_FATAL_FAILURE(liftOnTheWay(kPilePos, 1));
		}

		/// beginDelivery with his own axe in a hand, and then a second pile on the way: he carries both axes.
		void beginDeliveryOfTwo() {
			ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
			lifted.push_back(looseAxe(kSecondPilePos));
			ASSERT_NO_FATAL_FAILURE(startHaulHandedAnAxe(kSecondPilePos));
			carryAbandonedOn(*getTask(colonist));
			ASSERT_NO_FATAL_FAILURE(liftOnTheWay(kSecondPilePos, 2));
		}

		/// The pickup at `pileAt` done, he carries `count` axes toward the storage container.
		void liftOnTheWay(glm::vec2 pileAt, uint32_t count) {
			act(colonist, pileAt);
			const Task& task = *getTask(colonist);
			ASSERT_TRUE(running(colonist, "haul_from_pile")) << "the pickup becomes the delivery";
			ASSERT_TRUE(claimOf(task, ClaimKind::Inbound).has_value());
			ASSERT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), count);
		}

		/// A bladder need interrupts the delivery, which he keeps as his suspended record.
		void interruptWithANeed(uint32_t carried = 1) {
			makeHuman(colonist);
			world->getComponent<NeedsComponent>(colonist)->get("bladder").value = 5.0F;
			decide(colonist);
			ASSERT_TRUE(running(colonist, "human/relieve_bladder"));
			const Task& task = *getTask(colonist);
			ASSERT_EQ(task.load.size(), 1U);
			ASSERT_EQ(cargoOnClaims(task.load[0].claims, axeGoal, axeId), carried);
		}

		/// The axes he carries anywhere: belt, hands, and pack.
		[[nodiscard]] uint32_t axesCarried() const {
			const Inventory& inventory = *world->getComponent<Inventory>(colonist);
			const auto		 onBelt = std::count_if(inventory.belt.begin(), inventory.belt.end(), [](const std::optional<ItemStack>& slot) {
				  return slot.has_value() && slot->defName == "Axe";
			  });
			return static_cast<uint32_t>(onBelt) + ecs::availableQuantity(inventory, "Axe");
		}

		[[nodiscard]] uint32_t axesStored() const { return world->getComponent<Inventory>(container)->getQuantity("Axe"); }

		static constexpr glm::vec2 kContainerPos{0.0F, 10.0F};
		static constexpr glm::vec2 kPilePos{5.0F, 0.0F};
		static constexpr glm::vec2 kSecondPilePos{5.0F, 4.0F};

		/// Of the axes he lifts for the storage container, the one stored is the last lifted and the one set down the first.
		void theLastLiftedIsStoredAndTheFirstSetDown() {
			ASSERT_EQ(lifted.size(), 2U);
			const std::vector<ItemStack>& stored = world->getComponent<Inventory>(container)->items;
			ASSERT_EQ(stored.size(), 1U);
			EXPECT_EQ(stored[0].uniqueItem, lifted[1]);
			ASSERT_EQ(drops.size(), 1U);
			EXPECT_EQ(drops[0].uniqueItem, lifted[0]);
		}

		std::vector<Drop> drops;
		std::vector<EntityID> lifted; ///< the axes he is sent for, in order
		EntityID		  container = kInvalidEntity;
		EntityID		  colonist = kInvalidEntity;
		uint64_t		  axeGoal = 0;
		uint32_t		  axeId = 0;
	};

	class OwnToolTest : public EquipmentTest, public ::testing::WithParamInterface<OwnTool> {};

	// A colonist's own axe is his equipment wherever he carries it: sent for a loose axe a storage container asks
	// for, he picks that one up, keeps the delivery through a decision on the way, puts it in, and keeps his own.
	TEST_P(OwnToolTest, ALooseToolIsHauledInAndTheHaulersOwnKept) {
		const uint32_t own = GetParam() == OwnTool::None ? 0U : 1U;
		ASSERT_NO_FATAL_FAILURE(beginDelivery(GetParam()));
		Task&		   task = *getTask(colonist);
		const uint64_t haul = task.instanceId;
		EXPECT_EQ(axesCarried(), own + 1U) << "he lifted the loose axe beside his own";

		task.state = TaskState::Moving;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile")) << "a decision on the way keeps the delivery";
		EXPECT_EQ(task.instanceId, haul);

		act(colonist, kContainerPos);
		EXPECT_FALSE(task.isActive());
		EXPECT_EQ(axesStored(), 1U);
		EXPECT_EQ(axesCarried(), own) << "his own axe stays with him";

		decide(colonist);
		EXPECT_FALSE(running(colonist, "carry_in")) << "his own axe is offered to no storage container";
		EXPECT_EQ(axesStored(), 1U);
		EXPECT_EQ(axesCarried(), own);
		EXPECT_TRUE(drops.empty());
	}

	INSTANTIATE_TEST_SUITE_P(
		OwnToolCarried,
		OwnToolTest,
		::testing::Values(OwnTool::None, OwnTool::Belt, OwnTool::Hand, OwnTool::Pack),
		[](const ::testing::TestParamInfo<OwnTool>& info) {
			switch (info.param) {
				case OwnTool::None:
					return "Nowhere";
				case OwnTool::Belt:
					return "OnHisBelt";
				case OwnTool::Hand:
					return "InAHand";
				case OwnTool::Pack:
					return "InHisPack";
			}
			return "Unknown";
		}
	);

	// A need keeps the axe he lifted as the storage container's, beside his own, and the carry-in after it delivers it.
	TEST_F(EquipmentTest, AToolDeliveryANeedInterruptsIsResumed) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
		Task&		   task = *getTask(colonist);
		const uint64_t delivery = task.instanceId;
		ASSERT_NO_FATAL_FAILURE(interruptWithANeed());

		world->getComponent<NeedsComponent>(colonist)->get("bladder").value = 100.0F;
		task.clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_EQ(task.instanceId, delivery) << "the carry-in adopted the interrupted delivery";
		act(colonist, kContainerPos);
		EXPECT_EQ(axesStored(), 1U);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
		EXPECT_TRUE(drops.empty());
	}

	// An axe noted as let go while a delivery of his still claims it stays with him for that delivery, and the note goes.
	TEST_F(EquipmentTest, AToolHisDeliveryClaimsIsNotSetDownForANoteOfIt) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::None));
		Task& task = *getTask(colonist);
		task.abandon(axeId, 1);
		task.state = TaskState::Moving;
		decide(colonist);
		EXPECT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_TRUE(drops.empty());
		EXPECT_EQ(axesCarried(), 1U);
		EXPECT_TRUE(task.abandoned.empty());
		act(colonist, kContainerPos);
		EXPECT_EQ(axesStored(), 1U);
	}

	// The storage container stops asking for axes while a need holds him: the record ends, the axe he lifted is set
	// down, and his own stays.
	TEST_F(EquipmentTest, AToolDeliveryItsContainerNoLongerWantsIsSetDown) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
		ASSERT_NO_FATAL_FAILURE(interruptWithANeed());
		ASSERT_EQ(ai->claimIndex().inFlight(axeGoal, axeId, {}), 1U);

		world->getComponent<StorageConfiguration>(container)->clear();
		decide(colonist);
		EXPECT_TRUE(getTask(colonist)->load.empty());
		EXPECT_EQ(ai->claimIndex().inFlight(axeGoal, axeId, {}), 0U);
		ASSERT_EQ(drops.size(), 1U);
		EXPECT_EQ(drops[0].item, "Axe");
		EXPECT_EQ(drops[0].quantity, 1U);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
		EXPECT_EQ(axesStored(), 0U);
	}

	// The storage container reaches its limit of axes while he carries one to it. With no other work he walks on and sets it
	// down there; other work of the same rung takes him off the delivery, and he sets it down where he stands.
	TEST_F(EquipmentTest, AToolCarriedToAContainerAtItsLimitIsSetDownThereOrWhereOtherWorkTakesHimOffIt) {
		for (const bool otherWork : {false, true}) {
			for (const bool categoryToo : {false, true}) {
				SCOPED_TRACE(::testing::Message() << "other work " << otherWork << ", its category taken too " << categoryToo);
				drops.clear();
				lifted.clear();
				ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
				if (categoryToo) {
					world->getComponent<StorageConfiguration>(container)->rules.push_back(StorageRule{.defName = "*", .category = assets::ItemCategory::Tool});
				}
				EntityID box = kInvalidEntity;
				if (otherWork) {
					const glm::vec2 boxPos{0.0F, -10.0F};
					box = world->createEntity();
					ecs::setPosition(*world, box, kLanding + boxPos);
					world->addComponent<Inventory>(box, Inventory::createForStorage());
					StorageConfiguration stones;
					stones.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial});
					world->addComponent<StorageConfiguration>(box, std::move(stones));
					GoalTask umbrella;
					umbrella.type = GoalType::Haul;
					umbrella.owner = GoalOwner::StorageGoalSystem;
					umbrella.destinationEntity = box;
					umbrella.destinationPosition = kLanding + boxPos;
					umbrella.acceptedDefNameIds = {stoneId};
					GoalTaskRegistry::Get().createGoal(std::move(umbrella));
					const EntityID pile = world->createEntity();
					ecs::setPosition(*world, pile, kLanding + glm::vec2{-5.0F, 0.0F});
					makeLoosePile(*world, pile, stoneId, kLanding + glm::vec2{-5.0F, 0.0F}, 3);
					remember(colonist, {-5.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
				}
				const glm::vec2 onTheWay{2.0F, 5.0F};
				ecs::setPosition(*world, colonist, kLanding + onTheWay);
				getTask(colonist)->state = TaskState::Moving;
				decide(colonist);
				ASSERT_TRUE(running(colonist, "haul_from_pile"));
				ASSERT_EQ(taskCargo(*getTask(colonist)), 1U) << "the stones took him off a delivery that is still wanted";

				addItem(*world, *world->getComponent<Inventory>(container), "Axe", 1);
				world->getComponent<StorageConfiguration>(container)->rules[0].maxAmount = 1;
				storageChanged(*world);
				decide(colonist);
				glm::vec2 setDownAt = onTheWay;
				if (!otherWork) {
					EXPECT_EQ(taskCargo(*getTask(colonist)), 1U) << "he did not walk on with it";
					EXPECT_TRUE(drops.empty());
					act(colonist, kContainerPos);
					setDownAt = kContainerPos;
				}
				decide(colonist);
				ASSERT_EQ(drops.size(), 1U);
				EXPECT_EQ(drops[0].uniqueItem, lifted[0]);
				EXPECT_NEAR(glm::distance(drops[0].position, setDownAt), 0.0F, 0.1F);
				EXPECT_EQ(axesStored(), 1U);
				EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
				for (const EntityID gone : {container, box}) {
					if (gone != kInvalidEntity) {
						GoalTaskRegistry::Get().removeGoalByDestination(gone);
						world->destroyEntity(gone);
					}
				}
				world->destroyEntity(colonist);
			}
		}
	}

	// A delivery that ends with its axe still on him leaves the axe on the ground, a pile the storage container
	// can ask for again, and never among his own.
	TEST_F(EquipmentTest, ACancelledToolDeliveryIsSetDownAndHauledAgain) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
		Task& task = *getTask(colonist);
		task.clear();
		decide(colonist);
		ASSERT_EQ(drops.size(), 1U);
		EXPECT_EQ(drops[0].item, "Axe");
		EXPECT_EQ(drops[0].quantity, 1U);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
		EXPECT_FALSE(running(colonist, "carry_in")) << "his own axe is offered to no storage container";

		ASSERT_NO_FATAL_FAILURE(landDrops());
		task.clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		act(colonist, kPilePos);
		act(colonist, kContainerPos);
		EXPECT_EQ(axesStored(), 1U);
		EXPECT_EQ(axesCarried(), 1U);
		EXPECT_TRUE(drops.empty());
	}

	// Work that needs his hands takes him off the delivery: his own axe goes to his belt, the one he lifted to the
	// ground, and once the work is gone it is hauled in.
	TEST_F(EquipmentTest, WorkThatNeedsFreeHandsDoesNotLoseAToolDelivery) {
		axesToKeep = 0;
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
		Task&	   task = *getTask(colonist);
		Inventory& inventory = *world->getComponent<Inventory>(colonist);

		registerHarvestable("WoodTree", "Wood", 2, 3);
		const glm::vec2 sitePos{-6.0F, 0.0F};
		const Site		site = constructionSite(sitePos, "Wood", 60);
		GoalTask		cut;
		cut.type = GoalType::Harvest;
		cut.owner = GoalOwner::ConstructionGoalSystem;
		cut.destinationEntity = site.blueprint;
		cut.destinationPosition = kLanding + sitePos;
		cut.yieldDefNameId = woodId;
		cut.parentGoalId = site.umbrella;
		const uint64_t cutGoal = GoalTaskRegistry::Get().createGoal(std::move(cut));
		remember(colonist, {5.0F, 1.0F}, "WoodTree", assets::CapabilityType::Harvestable);

		decide(colonist);
		ASSERT_TRUE(running(colonist, "cut_and_carry_in")) << "a cut for a build site outranks stocking";
		EXPECT_FALSE(inventory.isHolding("Axe")) << "his hands are free to cut";
		decide(colonist);
		ASSERT_EQ(drops.size(), 1U);
		EXPECT_EQ(drops[0].item, "Axe");
		EXPECT_EQ(drops[0].quantity, 1U);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
		EXPECT_EQ(inventory.getQuantity("Axe"), 0U) << "and it is the one on his belt";

		GoalTaskRegistry::Get().removeGoal(cutGoal);
		GoalTaskRegistry::Get().removeGoal(site.umbrella);
		ASSERT_NO_FATAL_FAILURE(landDrops());
		task.clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		act(colonist, kPilePos);
		act(colonist, kContainerPos);
		EXPECT_EQ(axesStored(), 1U);
		EXPECT_EQ(axesCarried(), 1U);
	}

	// The axe he carries for the storage container, held in a hand when a meal needs his hands, goes to the pack and
	// not the belt: what he carries for a root is counted in the hands and the pack, so its record still holds it.
	TEST_F(EquipmentTest, AToolCarriedForAContainerIsNotStowedOnTheBelt) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::None));
		Task&	   task = *getTask(colonist);
		Inventory& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(removeItem(inventory, "Axe", 1), 1U);
		ASSERT_TRUE(pickUp(*world, inventory, "Axe"));
		addItem(inventory, "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_FALSE(inventory.isHolding("Axe"));
		EXPECT_EQ(inventory.getQuantity("Axe"), 1U);
		ASSERT_EQ(task.load.size(), 1U);
		EXPECT_EQ(cargoOnClaims(task.load[0].claims, axeGoal, axeId), 1U);
		EXPECT_TRUE(drops.empty());
	}

	// Cargo that is no tool, held in a hand when a meal needs his hands, takes a free belt slot before the pack.
	TEST_F(EquipmentTest, CargoThatIsNoToolTakesTheBeltSlot) {
		constructionSite({0.0F, 6.0F}, "Stick", 5);
		colonist = createColonist({0.0F, 0.0F});
		Task&	   task = *getTask(colonist);
		Inventory& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_TRUE(pickUp(inventory, "Stick"));
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		addItem(inventory, "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_FALSE(inventory.isHolding("Stick"));
		ASSERT_TRUE(inventory.belt[0].has_value());
		EXPECT_EQ(inventory.belt[0]->defName, "Stick");
		EXPECT_EQ(inventory.getQuantity("Stick"), 0U);
	}

	// The storage container takes one of the two axes he brings: the other is set down beside it, and his own stays.
	TEST_F(EquipmentTest, AToolTheContainerDoesNotTakeIsSetDown) {
		ASSERT_NO_FATAL_FAILURE(beginDeliveryOfTwo());
		world->getComponent<StorageConfiguration>(container)->rules[0].maxAmount = 1;
		act(colonist, kContainerPos);
		EXPECT_EQ(axesStored(), 1U);
		EXPECT_FALSE(getTask(colonist)->isActive());

		decide(colonist);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
		theLastLiftedIsStoredAndTheFirstSetDown();
	}

	// Direct control ends the record of the axe a need kept and the task's own cargo of another tool in one update:
	// each is set down, and his own axe stays.
	TEST_F(EquipmentTest, DirectControlSetsDownEveryToolHeCarriedForARoot) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
		ASSERT_NO_FATAL_FAILURE(interruptWithANeed());
		const uint32_t hammerId = registerTool("Hammer", 1);
		ASSERT_EQ(addItem(*world, *world->getComponent<Inventory>(colonist), "Hammer", 1), 1U);
		ASSERT_NO_FATAL_FAILURE(carriesForTheContainer(hammerId, 1));

		ai->enterControl(colonist);
		EXPECT_TRUE(getTask(colonist)->load.empty());
		ASSERT_EQ(getTask(colonist)->abandoned.size(), 2U);
		ai->update(0.016F);
		EXPECT_EQ(dropped("Axe"), 1U);
		EXPECT_EQ(dropped("Hammer"), 1U);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
		EXPECT_TRUE(getTask(colonist)->abandoned.empty());
	}

	// His own nail and the one he carries for the storage container share a pack stack: one leaves it.
	TEST_F(EquipmentTest, OneOfAStackOfHisOwnAndCarriedToolsIsSetDown) {
		makeAxeStorageContainer();
		colonist = createColonist({0.0F, 0.0F});
		const uint32_t nailId = registerTool("Nail", 10);
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(addItem(inventory, "Nail", 2), 2U);
		ASSERT_EQ(inventory.items.size(), 1U);
		ASSERT_NO_FATAL_FAILURE(carriesForTheContainer(nailId, 1));

		getTask(colonist)->clear();
		decide(colonist);
		EXPECT_EQ(dropped("Nail"), 1U);
		EXPECT_EQ(inventory.getQuantity("Nail"), 1U);
	}

	// A record of goods that are no tool ends the same way when its root wants no more of them, and with no other taker
	// the goods are set down.
	TEST_F(EquipmentTest, AnArmfulWhoseRecordEndsIsSetDown) {
		const Site site = constructionSite({0.0F, 6.0F}, "Wood", 10);
		colonist = createColonist({0.0F, 0.0F});
		Task&	   task = *getTask(colonist);
		Inventory& inventory = *world->getComponent<Inventory>(colonist);
		inventory.leftHand = ItemStack{"Wood", 4};
		inventory.rightHand = ItemStack{"Wood", 4};
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		makeHuman(colonist);
		world->getComponent<NeedsComponent>(colonist)->get("bladder").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/relieve_bladder"));
		ASSERT_EQ(task.load.size(), 1U);

		GoalTaskRegistry::Get().updateGoal(site.umbrella, [](GoalTask& goal) { goal.acceptedDefNameIds.clear(); });
		decide(colonist);
		EXPECT_TRUE(task.load.empty());
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, woodId, {}), 0U);
		EXPECT_EQ(ecs::handHeldQuantity(inventory, "Wood"), 0U);
		EXPECT_EQ(dropped("Wood"), 4U);
		decide(colonist);
		EXPECT_TRUE(running(colonist, "human/relieve_bladder")) << "and he goes on to what he was doing";
	}

	// By the time his need is over the storage container wants one of the two axes his record carries: the carry-in
	// that takes the record on brings one in, and the other is set down, not left among his own.
	TEST_F(EquipmentTest, AResumedToolDeliveryTheContainerWantsLessOfSetsTheRestDown) {
		ASSERT_NO_FATAL_FAILURE(beginDeliveryOfTwo());
		ASSERT_NO_FATAL_FAILURE(interruptWithANeed(2));
		world->getComponent<StorageConfiguration>(container)->rules[0].maxAmount = 1;
		Task& task = *getTask(colonist);
		world->getComponent<NeedsComponent>(colonist)->get("bladder").value = 100.0F;
		task.clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		ASSERT_EQ(task.chain.goal.quantity, 1U);

		act(colonist, kContainerPos);
		EXPECT_EQ(axesStored(), 1U);
		decide(colonist);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
		theLastLiftedIsStoredAndTheFirstSetDown();
	}

	// Hands, belt, and pack are all full when a meal needs his hands: the axe in his hand goes to the ground, as the
	// one he carried for the storage container, and the one in his pack stays his.
	TEST_F(EquipmentTest, AnAxeAnInterruptionDropsIsTheOneHeCarriedAndHisOwnStays) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Pack));
		Task&	   task = *getTask(colonist);
		Inventory& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(removeItem(inventory, "Axe", 1), 1U);
		ASSERT_TRUE(pickUp(*world, inventory, "Axe"));
		registerTool("Hammer", 1);
		ASSERT_TRUE(stowToBelt(*world, inventory, "Hammer"));
		ASSERT_TRUE(stowToBelt(*world, inventory, "Hammer"));
		addItem(inventory, "Berry", 1);
		inventory.maxCapacity = inventory.usedSlots();
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_EQ(dropped("Axe"), 1U);
		EXPECT_TRUE(task.load.empty()) << "a drop keeps no record";
		decide(colonist);
		EXPECT_EQ(dropped("Axe"), 1U) << "his own axe does not follow it";
		EXPECT_EQ(inventory.getQuantity("Axe"), 1U);
	}

	// A haul on its way to lift one more axe carries one a gathering handed it, in his pack, and his own axe is in his
	// hand, with belt and pack full when a meal needs his hands. One axe goes to the ground and one stays on him:
	// units of an item are alike, so he has the one he had, and the one lifted for the storage container is a pile it
	// can ask for.
	TEST_F(EquipmentTest, AnInterruptionDropsOneOfHisOwnAxeAndAHandedOverOne) {
		makeAxeStorageContainer();
		colonist = createColonist({0.0F, 0.0F});
		Task&	   task = *getTask(colonist);
		Inventory& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(addItem(*world, inventory, "Axe", 1), 1U);
		ASSERT_TRUE(pickUp(*world, inventory, "Axe"));
		registerTool("Hammer", 1);
		ASSERT_TRUE(stowToBelt(*world, inventory, "Hammer"));
		ASSERT_TRUE(stowToBelt(*world, inventory, "Hammer"));
		addItem(inventory, "Berry", 1);
		inventory.maxCapacity = inventory.usedSlots();

		ASSERT_NO_FATAL_FAILURE(startHaulHandedAnAxe());
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		const auto claimed = [&task](ClaimKind kind) {
			const std::optional<Claim> claim = claimOf(task, kind);
			return claim.has_value() ? claim->quantity() : 0U;
		};
		ASSERT_EQ(claimed(ClaimKind::SourceQuantity), 1U);
		ASSERT_EQ(claimed(ClaimKind::Inbound), 2U);
		ASSERT_EQ(claimed(ClaimKind::InFlight), 2U);
		ASSERT_EQ(taskCargo(task), 1U);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_EQ(dropped("Axe"), 1U);
		decide(colonist);
		EXPECT_EQ(dropped("Axe"), 1U) << "no second axe follows it";
		EXPECT_EQ(inventory.getQuantity("Axe"), 1U);
	}

	// Two shared axes are on him, one to work with and one lifted for the storage container, wherever each is. The lifted one given
	// to somebody else, his haul is over and the other stays with him; the other given, the haul goes on.
	TEST_F(EquipmentTest, OfTwoSharedAxesOnlyTheLiftedOneEndsTheHaul) {
		for (const OwnTool where : {OwnTool::Pack, OwnTool::Hand}) {
			for (const bool liftedFirst : {true, false}) {
				SCOPED_TRACE(std::string(where == OwnTool::Pack ? "pack" : "hand") + (liftedFirst ? ", the lifted one first" : ", the other first"));
				lifted.clear();
				drops.clear();
				ASSERT_NO_FATAL_FAILURE(beginDelivery(where));
				std::vector<EntityID> axes;
				forEachHeldStack(*world->getComponent<Inventory>(colonist), [&](const ItemStack& stack) {
					axes.push_back(stack.uniqueItem);
					return true;
				});
				ASSERT_EQ(axes.size(), 2U);
				if ((axes[0] == lifted[0]) != liftedFirst) {
					std::swap(axes[0], axes[1]);
				}
				const EntityID other = world->createEntity();
				setOwner(*world, axes[0], other);
				decide(colonist);
				EXPECT_EQ(axesCarried(), 1U);
				EXPECT_TRUE(holdsItem(*world->getComponent<Inventory>(colonist), axes[1]));
				EXPECT_EQ(cargoClaimed(*getTask(colonist), axeId), liftedFirst ? 0U : 1U);
				EXPECT_EQ(running(colonist, "haul_from_pile"), !liftedFirst);
				world->destroyEntity(colonist);
				destroyWorldEntity(*world, container);
			}
		}
	}

	// An axe he once lifted for the storage container and kept for his own is no part of the haul he is on when it is given away.
	TEST_F(EquipmentTest, AnAxeKeptFromAnEarlierHaulIsNoneOfTheNextOnes) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::None));
		Task& task = *getTask(colonist);
		setOwner(*world, lifted[0], colonist);
		task.clear();
		task.abandoned.clear();
		looseAxe(kSecondPilePos);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_NO_FATAL_FAILURE(liftOnTheWay(kSecondPilePos, 1));
		setOwner(*world, lifted[0], world->createEntity());
		decide(colonist);
		EXPECT_EQ(axesCarried(), 1U);
		EXPECT_EQ(cargoClaimed(*getTask(colonist), axeId), 1U);
		EXPECT_TRUE(running(colonist, "haul_from_pile"));
	}

	// A meal he has to fetch takes him off a tool delivery, and the take needs his hands: his own axe goes to his
	// belt and the one he lifted to his pack, under its record. Fed, he carries it in.
	TEST_F(EquipmentTest, AToolDeliveryAFetchedMealInterruptsIsResumed) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
		Task&			task = *getTask(colonist);
		Inventory&		inventory = *world->getComponent<Inventory>(colonist);
		const uint64_t	delivery = task.instanceId;
		const glm::vec2 berryPos{3.0F, 0.0F};
		const EntityID	berries = world->createEntity();
		ecs::setPosition(*world, berries, kLanding + berryPos);
		makeLoosePile(*world, berries, assets::AssetRegistry::Get().getDefNameId("Berry"), kLanding + berryPos, 3);
		remember(colonist, berryPos, "Berry", assets::CapabilityType::Carryable);
		Need& hunger = world->getComponent<NeedsComponent>(colonist)->get("hunger");
		hunger.value = 5.0F;

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/fetch_food"));
		EXPECT_FALSE(inventory.isHolding("Axe")) << "his hands are free to take the meal";
		EXPECT_EQ(inventory.getQuantity("Axe"), 1U) << "the axe he lifted is in his pack";
		ASSERT_EQ(task.load.size(), 1U);
		EXPECT_EQ(cargoOnClaims(task.load[0].claims, axeGoal, axeId), 1U);
		act(colonist, berryPos);
		for (int unit = 0; unit < 4 && hunger.value < hunger.seekThreshold; ++unit) {
			decide(colonist);
			ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
			act(colonist, berryPos);
		}
		ASSERT_GE(hunger.value, hunger.seekThreshold);
		// A meal to full fills his gut as much; relief is not this test's.
		world->getComponent<NeedsComponent>(colonist)->get("digestion").value = 100.0F;

		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_EQ(task.instanceId, delivery) << "the carry-in adopted the interrupted delivery";
		act(colonist, kContainerPos);
		EXPECT_EQ(axesStored(), 1U);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
		EXPECT_TRUE(drops.empty());
	}

	// Interrupted by a need while it keeps a record of an axe and its own task carries a hammer for the storage
	// container, he keeps one record, the hammer's. The axe's is abandoned and the axe set down, not overwritten and
	// left among his own.
	TEST_F(EquipmentTest, ARecordReplacedByAnotherIsAbandonedNotOverwritten) {
		ASSERT_NO_FATAL_FAILURE(beginDelivery(OwnTool::Hand));
		ASSERT_NO_FATAL_FAILURE(interruptWithANeed());
		Task&		   task = *getTask(colonist);
		const uint32_t hammerId = registerTool("Hammer", 1);
		world->getComponent<StorageConfiguration>(container)->setRule(StorageRule{.defName = "Hammer", .category = assets::ItemCategory::Tool});
		ASSERT_EQ(addItem(*world, *world->getComponent<Inventory>(colonist), "Hammer", 1), 1U);
		ASSERT_NO_FATAL_FAILURE(carriesForTheContainer(hammerId, 1));
		task.state = TaskState::Moving;
		task.instanceId = GoalTaskRegistry::Get().allocateClaimSeq();
		task.claimSeq = task.instanceId;
		world->getComponent<Action>(colonist)->clear();
		const uint64_t axeRecord = task.load[0].instanceId;

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/relieve_bladder"));
		ASSERT_EQ(task.load.size(), 1U);
		EXPECT_EQ(task.load[0].itemDefNameId, hammerId);
		EXPECT_NE(task.load[0].instanceId, axeRecord);
		decide(colonist);
		EXPECT_EQ(dropped("Axe"), 1U) << "the axe the replaced record carried";
		EXPECT_EQ(dropped("Hammer"), 0U);
		EXPECT_EQ(axesCarried(), 1U) << "his own axe stays with him";
	}

	// Cargo of two items whose claims end before the AI settles them is all noted, and a task that carries some of it
	// on nets out only that.
	TEST_F(ChainClaimsTest, AbandonedCargoOfTwoItemsIsAllNoted) {
		Task task;
		task.chain.depth = 1;
		task.chain.goal.item = stoneId;
		task.chain.goal.cargo = 2;
		task.instanceId = 5;
		ASSERT_TRUE(task.claims.push(Claim::inbound(9, stoneId, 2)));
		ASSERT_TRUE(task.claims.push(Claim::inFlight(7, stoneId, 2)));
		task.load = {SuspendedWork{.instanceId = 3, .claimSeq = 3, .rootGoalId = 8, .itemDefNameId = stickId}};
		ASSERT_TRUE(task.load[0].claims.push(Claim::inbound(9, stickId, 4)));
		ASSERT_TRUE(task.load[0].claims.push(Claim::inFlight(8, stickId, 4)));

		task.abandonRecord(stickId);
		task.clear();
		ASSERT_EQ(task.abandoned.size(), 2U);
		EXPECT_EQ(task.abandoned[0].itemDefNameId, stickId);
		EXPECT_EQ(task.abandoned[0].quantity, 4U);
		EXPECT_EQ(task.abandoned[1].itemDefNameId, stoneId);
		EXPECT_EQ(task.abandoned[1].quantity, 2U);

		carryAbandonedOn(task, stoneId, 1);
		ASSERT_EQ(task.abandoned.size(), 2U);
		EXPECT_EQ(task.abandoned[1].quantity, 1U);
		carryAbandonedOn(task, stoneId, 5);
		ASSERT_EQ(task.abandoned.size(), 1U);
		EXPECT_EQ(task.abandoned[0].itemDefNameId, stickId);
		EXPECT_EQ(task.abandoned[0].quantity, 4U);
	}

	// A deposit never destroys goods. Sticks carried in both hands with the pack full, a storage container that takes
	// one of the two: the other never leaves its hand.
	TEST_F(ChainClaimsTest, WhatAStorageContainerDoesNotTakeStaysInTheHand) {
		uint32_t   dropped = 0;
		const auto countDrops = [&](const std::string& item, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			dropped += item == "Stick" ? quantity : 0U;
		};
		ai->setDropResourceCallback(countedDrops(countDrops));
		actions->setDropResourceCallback(countedDrops(countDrops));
		const glm::vec2 containerPos{0.0F, 6.0F};
		const EntityID	container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerPos);
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		GoalTask umbrella;
		umbrella.type = GoalType::Haul;
		umbrella.owner = GoalOwner::StorageGoalSystem;
		umbrella.destinationEntity = container;
		umbrella.destinationPosition = kLanding + containerPos;
		umbrella.acceptedDefNameIds = {stickId};
		GoalTaskRegistry::Get().createGoal(std::move(umbrella));

		const EntityID colonist = createColonist({0.0F, 0.0F});
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Stone", 1);
		inventory.maxCapacity = inventory.usedSlots();
		ASSERT_TRUE(pickUp(inventory, "Stick"));
		ASSERT_TRUE(pickUp(inventory, "Stick"));
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		ASSERT_EQ(getTask(colonist)->chain.goal.quantity, 2U);

		world->getComponent<StorageConfiguration>(container)->rules[0].maxAmount = 1;
		act(colonist, containerPos);
		const uint32_t stored = world->getComponent<Inventory>(container)->getQuantity("Stick");
		EXPECT_EQ(stored, 1U);
		EXPECT_EQ(stored + ecs::availableQuantity(inventory, "Stick") + dropped, 2U) << "no stick is lost";
		EXPECT_EQ(ecs::handHeldQuantity(inventory, "Stick"), 1U) << "the one it did not take is still in its hand";
	}

	// The same at a crafting station whose store takes none of the two sticks he brings.
	TEST_F(ChainClaimsTest, WhatACraftingStationDoesNotTakeStaysInTheHands) {
		uint32_t   dropped = 0;
		const auto countDrops = [&](const std::string& item, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			dropped += item == "Stick" ? quantity : 0U;
		};
		ai->setDropResourceCallback(countedDrops(countDrops));
		actions->setDropResourceCallback(countedDrops(countDrops));
		const glm::vec2 stationPos{0.0F, 6.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		craftRoot(station, stationPos, "Stick", 2);

		const EntityID colonist = createColonist({0.0F, 0.0F});
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Stone", 1);
		inventory.maxCapacity = inventory.usedSlots();
		ASSERT_TRUE(pickUp(inventory, "Stick"));
		ASSERT_TRUE(pickUp(inventory, "Stick"));
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		ASSERT_EQ(getTask(colonist)->chain.goal.quantity, 2U);

		world->getComponent<Inventory>(station)->maxCapacity = 0;
		act(colonist, stationPos);
		const uint32_t stored = world->getComponent<Inventory>(station)->getQuantity("Stick");
		EXPECT_EQ(stored, 0U);
		EXPECT_EQ(stored + ecs::availableQuantity(inventory, "Stick") + dropped, 2U) << "no stick is lost";
		EXPECT_EQ(ecs::handHeldQuantity(inventory, "Stick"), 2U) << "both are still in the hands";
	}

	// Goods a colonist holds in a hand are counted as carried, so a deposit takes them from there.
	TEST_F(ChainClaimsTest, AOneHandGoodHeldInAHandIsDeposited) {
		const glm::vec2 containerPos{0.0F, 6.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		storageGoal(container, containerPos);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_TRUE(pickUp(inventory, "Stone"));

		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_FALSE(world->getComponent<Memory>(colonist)->lastPlaces.worked.has_value()) << "the walk is not the work";
		act(colonist, containerPos);
		EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Stone"), 1U);
		EXPECT_FALSE(inventory.isHolding("Stone"));
		EXPECT_EQ(world->getComponent<Memory>(colonist)->lastPlaces.worked, world->getComponent<Location>(colonist)->point);
	}

	// The storage container he carries stone to is full when he gets there. The stone goes on to another that takes it, and
	// what that one has no room for is set down beside it; the food and the knife that are his stay with him.
	TEST_F(ChainClaimsTest, GoodsItsContainerNoLongerTakesGoToAnotherOrAreSetDown) {
		uint32_t setDown = 0;
		world::WorldPoint setDownAt = kLanding;
		ai->setDropResourceCallback(countedDrops([&](const std::string& item, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
			EXPECT_EQ(item, "Stone");
			setDown += quantity;
			setDownAt = at;
		}));
		const auto takesUpTo = [&](EntityID container, uint32_t most) {
			world->getComponent<StorageConfiguration>(container)->setRule(StorageRule{
				.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium, .maxAmount = most
			});
		};
		const glm::vec2 nearPos{0.0F, 6.0F};
		const glm::vec2 farPos{0.0F, -20.0F};
		const EntityID	nearer = makeStorageContainer(nearPos, StoragePriority::Medium);
		const EntityID	farther = makeStorageContainer(farPos, StoragePriority::Medium);
		storageGoal(nearer, nearPos);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		registerItem("Knife", 1, 0.2F, 1, false, assets::ItemCategory::Tool);
		ASSERT_EQ(addItem(inventory, "Stone", 3), 3U);
		ASSERT_EQ(addItem(inventory, "Berry", 2), 2U);
		ASSERT_EQ(addItem(inventory, "Knife", 1), 1U);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));

		addItem(*world->getComponent<Inventory>(nearer), "Stone", 1);
		takesUpTo(nearer, 1);
		storageGoal(farther, farPos);
		act(colonist, nearPos);
		ASSERT_FALSE(getTask(colonist)->isActive());
		// Thirst sends him elsewhere first, and the stone the other container would take goes with him.
		remember(colonist, {30.0F, 0.0F}, "Crate", assets::CapabilityType::Drinkable);
		world->getComponent<NeedsComponent>(colonist)->get("thirst").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "common/drink_at_water"));
		EXPECT_EQ(setDown, 0U) << "another container takes it";
		EXPECT_EQ(ecs::availableQuantity(inventory, "Stone"), 3U);
		world->getComponent<NeedsComponent>(colonist)->get("thirst").value = 100.0F;
		getTask(colonist)->clear();
		decide(colonist);
		EXPECT_EQ(setDown, 0U);
		ASSERT_TRUE(running(colonist, "carry_in"));
		EXPECT_EQ(getTask(colonist)->chain.destination.entity(), farther);

		takesUpTo(farther, 1);
		act(colonist, farPos);
		EXPECT_EQ(world->getComponent<Inventory>(farther)->getQuantity("Stone"), 1U);
		decide(colonist);
		EXPECT_EQ(setDown, 2U);
		EXPECT_LT(glm::length(world::offset(kLanding + farPos, setDownAt)), 0.1F);
		EXPECT_EQ(ecs::availableQuantity(inventory, "Stone"), 0U);
		EXPECT_EQ(inventory.getQuantity("Berry"), 2U);
		EXPECT_EQ(inventory.getQuantity("Knife"), 1U);
		decide(colonist);
		EXPECT_TRUE(running(colonist, "human/stroll")) << "with nothing in hand he goes on";
	}

	// Smocks are each their own thing. The container has room for one of the two shared ones he brings: he sets the other
	// down, the very same smock, and keeps his own in his pack and the one he wears.
	TEST_F(ChainClaimsTest, WhatIsHisIsNeverSetDownAsUnwantedAndWhatIsSetDownIsStillItself) {
		assets::AssetDefinition definition;
		definition.defName = definition.label = "Smock";
		definition.category = assets::ItemCategory::RawMaterial;
		definition.capabilities.carryable = assets::CarryableCapability{1};
		definition.itemProperties = assets::ItemProperties{.stackSize = 1};
		definition.garment = std::make_shared<assets::GarmentDef>();
		assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
		std::vector<EntityID> setDown;
		ai->setDropResourceCallback([&](Goods goods, world::WorldPoint, world::WorldPoint) {
			setDown.insert(setDown.end(), goods.uniqueItems().begin(), goods.uniqueItems().end());
			EXPECT_TRUE(uniqueItemFaults(*world, goods.uniqueItems()).empty());
			spend(*world, std::move(goods));
		});
		const glm::vec2 containerPos{0.0F, 6.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		world->getComponent<StorageConfiguration>(container)->setRule(StorageRule{
			.defName = "Smock", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium, .maxAmount = 2
		});
		GoalTaskRegistry::Get().updateGoal(storageGoal(container, containerPos), [](GoalTask& goal) {
			goal.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId("Smock")};
		});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(addItem(*world, inventory, "Smock", 3), 3U);
		const EntityID own = inventory.items[1].uniqueItem;
		const std::set<EntityID> shared{inventory.items[0].uniqueItem, inventory.items[2].uniqueItem};
		setOwner(*world, own, colonist);
		inventory.worn.push_back(stackOf(*world, "Smock"));
		const EntityID worn = inventory.worn.front().uniqueItem;
		setOwner(*world, worn, colonist);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));

		Inventory& stored = *world->getComponent<Inventory>(container);
		ASSERT_EQ(addItem(*world, stored, "Smock", 1), 1U);
		const EntityID storedBefore = stored.items.front().uniqueItem;
		act(colonist, containerPos);
		ASSERT_EQ(stored.getQuantity("Smock"), 2U);
		decide(colonist);
		ASSERT_EQ(setDown.size(), 1U);
		EXPECT_TRUE(shared.contains(setDown.front()));
		EXPECT_FALSE(holdsItem(stored, setDown.front()));
		EXPECT_TRUE(holdsItem(stored, storedBefore));
		EXPECT_TRUE(holdsItem(inventory, own));
		EXPECT_EQ(inventory.getQuantity("Smock"), 1U);
		ASSERT_EQ(inventory.worn.size(), 1U);
		EXPECT_EQ(inventory.worn.front().uniqueItem, worn);
		decide(colonist);
		EXPECT_TRUE(running(colonist, "human/stroll"));
		EXPECT_EQ(setDown.size(), 1U);
	}

	// Given to him while he carries it for a container, a smock is his: when the delivery ends it stays with him.
	TEST_F(ChainClaimsTest, AThingGivenToHimOnTheWayIsNotSetDownWhenItsDeliveryEnds) {
		assets::AssetDefinition definition;
		definition.defName = definition.label = "Smock";
		definition.category = assets::ItemCategory::RawMaterial;
		definition.capabilities.carryable = assets::CarryableCapability{1};
		definition.itemProperties = assets::ItemProperties{.stackSize = 1};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
		uint32_t setDown = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { setDown += quantity; }));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(addItem(*world, inventory, "Smock", 1), 1U);
		const EntityID smock = inventory.items.front().uniqueItem;
		getTask(colonist)->abandon(assets::AssetRegistry::Get().getDefNameId("Smock"), 1);
		setOwner(*world, smock, colonist);
		decide(colonist);
		EXPECT_EQ(setDown, 0U);
		EXPECT_TRUE(holdsItem(inventory, smock));
		EXPECT_TRUE(getTask(colonist)->abandoned.empty());
	}

	// Goods nothing takes any more are set down round what a need's chain has taken of the same item, which is not cargo.
	TEST_F(ChainClaimsTest, WhatANeedsChainTookIsNotSetDownWithUnwantedGoods) {
		uint32_t setDown = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { setDown += quantity; }));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(addItem(inventory, "Stone", 5), 5U);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "human/eat_a_meal"));
		task.chain.entryKind = ChainEntryKind::Need;
		task.chain.takenItem = stoneId;
		task.chain.takenQuantity = 3;
		task.abandon(stoneId, 2);
		decide(colonist);
		EXPECT_EQ(setDown, 2U);
		EXPECT_EQ(ecs::availableQuantity(inventory, "Stone"), 3U);
	}

	// A take is noted as goods to set down only on a work chain: one for a need or a low mood takes what that chain is about.
	TEST_F(ChainClaimsTest, OnlyAWorkChainsTakeIsNotedAsGoodsToSetDown) {
		const glm::vec2 containerPos{0.0F, 10.0F};
		const glm::vec2 pilePos{5.0F, 0.0F};
		storageGoal(makeStorageContainer(containerPos, StoragePriority::Medium), containerPos);
		for (const ChainEntryKind kind : {ChainEntryKind::Work, ChainEntryKind::Need, ChainEntryKind::LowMood}) {
			SCOPED_TRACE(static_cast<int>(kind));
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + pilePos);
			makeLoosePile(*world, pile, stoneId, kLanding + pilePos, 2);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			remember(colonist, pilePos, "Stone", assets::CapabilityType::Carryable);
			decide(colonist);
			ASSERT_TRUE(running(colonist, "haul_from_pile"));
			Task& task = *getTask(colonist);
			ecs::setPosition(*world, colonist, kLanding + pilePos);
			task.state = TaskState::Arrived;
			actions->update(0.25F);
			ASSERT_TRUE(world->getComponent<Action>(colonist)->isActive()) << "he bends to pick them up";
			task.chain.entryKind = kind;
			act(colonist, pilePos);
			ASSERT_EQ(ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Stone"), 2U);
			EXPECT_EQ(task.abandoned.empty(), kind != ChainEntryKind::Work);
			world->destroyEntity(colonist);
		}
	}

	/// Two bushes marked for harvest. Goods let go of are counted, with where the last of them fell.
	class MarkedBushesTest : public ChainClaimsTest {
	  protected:
		static constexpr glm::vec2 kFirst{4.0F, 4.0F};
		static constexpr glm::vec2 kSecond{12.0F, 4.0F};

		void SetUp() override {
			ChainClaimsTest::SetUp();
			ai->setDropResourceCallback(countedDrops([this](const std::string& item, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
				letGo[item] += quantity;
				letGoAt = at;
			}));
			colonist = createColonist({0.0F, 0.0F});
		}

		void mark(const std::string& bush, glm::vec2 at) {
			GoalTask goal;
			goal.type = GoalType::Marked;
			goal.owner = GoalOwner::MarkRegistry;
			goal.destinationPosition = kLanding + at;
			goal.destinationDefNameId = assets::AssetRegistry::Get().getDefNameId(bush);
			goal.marked = MarkedThing{.key = placeKey(kLanding + at, goal.destinationDefNameId), .kind = ecs::testing::shippedEntries().findMark("harvest")};
			marks.push_back(GoalTaskRegistry::Get().createGoal(std::move(goal)));
			remember(colonist, at, bush, assets::CapabilityType::Harvestable);
		}

		/// He decides on the first mark left and cuts it, and its mark comes off.
		void cut(glm::vec2 at) {
			decide(colonist);
			ASSERT_TRUE(running(colonist, "cut_marked"));
			ASSERT_EQ(getTask(colonist)->chain.goal.goalId, marks.front());
			act(colonist, at);
			GoalTaskRegistry::Get().removeMarkGoal(marks.front());
			marks.erase(marks.begin());
		}

		uint32_t holds(const std::string& item) { return ecs::availableQuantity(*world->getComponent<Inventory>(colonist), item); }

		EntityID						colonist = kInvalidEntity;
		std::vector<uint64_t>			marks;
		std::map<std::string, uint32_t> letGo;
		world::WorldPoint				letGoAt = kLanding;
	};

	// Nothing takes the sticks of the marked bushes: he sets each bush's down beside it and goes on to the next, and ends
	// with none on him. The berries of a marked bush are his.
	TEST_F(MarkedBushesTest, WhatAMarkedCutGivesWithNoTakerIsSetDownWhereItWasCut) {
		mark("StickBush", kFirst);
		mark("StickBush", kSecond);
		cut(kFirst);
		const uint32_t first = holds("Stick");
		ASSERT_GT(first, 0U);
		decide(colonist);
		EXPECT_EQ(letGo["Stick"], first);
		EXPECT_EQ(letGoAt, kLanding + kFirst);
		EXPECT_EQ(holds("Stick"), 0U);

		cut(kSecond);
		const uint32_t second = holds("Stick");
		decide(colonist);
		EXPECT_EQ(letGo["Stick"], first + second);
		EXPECT_EQ(letGoAt, kLanding + kSecond);

		mark("BerryBush", kFirst);
		cut(kFirst);
		const uint32_t berries = holds("Berry");
		ASSERT_GT(berries, 0U);
		decide(colonist);
		decide(colonist);
		EXPECT_TRUE(running(colonist, "human/stroll"));
		EXPECT_EQ(holds("Berry"), berries);
		EXPECT_EQ(letGo["Berry"], 0U);
	}

	// A container takes the sticks: he keeps them from bush to bush, walking none of them off while a mark is left, and
	// carries the lot in after the last.
	TEST_F(MarkedBushesTest, WhatAMarkedCutGivesGoesInAfterTheLastMark) {
		const glm::vec2 boxPos{0.0F, 6.0F};
		const EntityID	box = makeStorageContainer(boxPos, StoragePriority::Medium);
		world->getComponent<StorageConfiguration>(box)->setRule(
			StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium}
		);
		GoalTaskRegistry::Get().updateGoal(storageGoal(box, boxPos), [&](GoalTask& goal) { goal.acceptedDefNameIds = {stickId}; });
		mark("StickBush", kFirst);
		mark("StickBush", kSecond);
		cut(kFirst);
		cut(kSecond);
		const uint32_t sticks = holds("Stick");
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		act(colonist, boxPos);
		EXPECT_EQ(world->getComponent<Inventory>(box)->getQuantity("Stick"), sticks);
		EXPECT_EQ(letGo["Stick"], 0U);
	}

	// A bench wants one stick and he has three, as one cut gives: what the bench had no use for does not stay on him.
	TEST_F(ChainClaimsTest, WhatABenchHasNoUseForIsSetDown) {
		uint32_t setDown = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { setDown += quantity; }));
		const glm::vec2 benchPos{0.0F, 6.0F};
		const EntityID	bench = world->createEntity();
		ecs::setPosition(*world, bench, kLanding + benchPos);
		const uint64_t root = craftRoot(bench, benchPos, "Stick", 1);
		childGoal(GoalType::Haul, root, bench, benchPos, stickId);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Inventory&	   inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(addItem(inventory, "Stick", 3), 3U);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		act(colonist, benchPos);
		ASSERT_EQ(world->getComponent<Inventory>(bench)->getQuantity("Stick"), 1U);

		decide(colonist);
		EXPECT_EQ(setDown, 2U);
		EXPECT_EQ(ecs::availableQuantity(inventory, "Stick"), 0U);
	}

	// The bench asks for one stick of a cut that gives three: he walks all three to it, and what it has no use for is set
	// down there rather than under the bush.
	TEST_F(ChainClaimsTest, WhatACutGivesBeyondItsBenchIsSetDownAtTheBench) {
		std::vector<std::pair<world::WorldPoint, uint32_t>> setDown;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
			setDown.emplace_back(at, quantity);
		}));
		registerHarvestable("ThreeStickBush", "Stick", 3, 3);
		const glm::vec2 benchPos{0.0F, 6.0F};
		const glm::vec2 bushPos{8.0F, 0.0F};
		const EntityID	bench = world->createEntity();
		ecs::setPosition(*world, bench, kLanding + benchPos);
		const uint64_t root = craftRoot(bench, benchPos, "Stick", 1);
		childGoal(GoalType::Haul, root, bench, benchPos, stickId);
		GoalTask cut;
		cut.type = GoalType::Harvest;
		cut.owner = GoalOwner::CraftingGoalSystem;
		cut.destinationEntity = bench;
		cut.destinationPosition = kLanding + benchPos;
		cut.yieldDefNameId = stickId;
		cut.parentGoalId = root;
		GoalTaskRegistry::Get().createGoal(std::move(cut));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, bushPos, "ThreeStickBush", assets::CapabilityType::Harvestable);
		const Inventory& inventory = *world->getComponent<Inventory>(colonist);

		decide(colonist);
		ASSERT_TRUE(running(colonist, "cut_and_carry_in"));
		act(colonist, bushPos);
		ASSERT_EQ(ecs::availableQuantity(inventory, "Stick"), 3U);
		decide(colonist);
		EXPECT_TRUE(setDown.empty());
		EXPECT_EQ(ecs::availableQuantity(inventory, "Stick"), 3U);

		act(colonist, benchPos);
		ASSERT_EQ(world->getComponent<Inventory>(bench)->getQuantity("Stick"), 1U);
		decide(colonist);
		ASSERT_EQ(setDown.size(), 1U);
		EXPECT_EQ(setDown.front(), std::make_pair(kLanding + benchPos, 2U));
	}

	// A colonist holding a full armful of wood, standing at a ready tree, skilled at cutting, with a
	// site that wants far more: the cut would land nothing, so it carries in what it holds instead of
	// cutting in place forever. Real positions and skill scoring, no arrival shortcut.
	TEST_F(ChainClaimsTest, AColonistWithNoRoomDeliversInsteadOfCutting) {
		registerHarvestable("WoodTree", "Wood", 2, 3);
		const glm::vec2 sitePos{0.0F, 10.0F};
		const glm::vec2 treePos{0.5F, 0.0F};
		const Site		site = constructionSite(sitePos, "Wood", 60);
		GoalTask		cut;
		cut.type = GoalType::Harvest;
		cut.owner = GoalOwner::ConstructionGoalSystem;
		cut.destinationEntity = site.blueprint;
		cut.destinationPosition = kLanding + sitePos;
		cut.yieldDefNameId = woodId;
		cut.parentGoalId = site.umbrella;
		GoalTaskRegistry::Get().createGoal(std::move(cut));

		const EntityID colonist = createColonist({0.0F, 0.0F});
		world->addComponent<Skills>(colonist, Skills{}).setLevel("Farming", 10.0F);
		remember(colonist, treePos, "WoodTree", assets::CapabilityType::Harvestable);
		auto&		   inventory = *world->getComponent<Inventory>(colonist);
		const uint32_t armful = ecs::cargoUnitsPerTrip(assets::AssetRegistry::Get(), "Wood", inventory.carryCapacityKg);
		inventory.leftHand = ItemStack{"Wood", armful};
		inventory.rightHand = ItemStack{"Wood", armful};
		ASSERT_EQ(ecs::pickupUnitsThatFit(inventory, assets::AssetRegistry::Get(), "Wood", ecs::carriedCargoMassKg(inventory, assets::AssetRegistry::Get())), 0U);

		for (int decision = 0; decision < 3; ++decision) {
			decide(colonist);
			ASSERT_TRUE(running(colonist, "carry_in")) << "decision " << decision;
			EXPECT_EQ(getTask(colonist)->chain.destination.entity(), site.blueprint);
		}
		EXPECT_NE(chainOptionOf(colonist, "cut_and_carry_in", OptionStatus::NoRoom), nullptr) << "the cut shows why it is not taken";
	}

	// A full pack and free hands: wood rides in the hands, so the cut is offered. Its sources are listed by
	// the same room rule the pickup and the evaluator use, not by the pack's free slots.
	TEST_F(ChainClaimsTest, AFullPackStillCutsWoodIntoFreeHands) {
		registerHarvestable("WoodTree", "Wood", 2, 3);
		const glm::vec2 sitePos{0.0F, 10.0F};
		const Site		site = constructionSite(sitePos, "Wood", 10);
		GoalTask		cut;
		cut.type = GoalType::Harvest;
		cut.owner = GoalOwner::ConstructionGoalSystem;
		cut.destinationEntity = site.blueprint;
		cut.destinationPosition = kLanding + sitePos;
		cut.yieldDefNameId = woodId;
		cut.parentGoalId = site.umbrella;
		GoalTaskRegistry::Get().createGoal(std::move(cut));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "WoodTree", assets::CapabilityType::Harvestable);
		auto& inventory = *world->getComponent<Inventory>(colonist);
		inventory.maxCapacity = 1;
		addItem(inventory, "Stick", 1);
		ASSERT_EQ(inventory.addableCount("Wood"), 0U) << "no pack slot";

		decide(colonist);
		EXPECT_TRUE(running(colonist, "cut_and_carry_in"));
	}

	// =============================================================================
	// Whole flows: the goal systems, the AI, and the actions run together. Movement is skipped: a
	// colonist arrives the moment it heads somewhere. Each asserts outcomes, never which colonist won.
	// =============================================================================

	class ChainFlowTest : public ChainClaimsTest {
	  protected:
		void SetUp() override {
			ChainClaimsTest::SetUp();
			world->registerSystem<StorageGoalSystem>();
			world->registerSystem<CraftingGoalSystem>();
		}

		/// Run frames, arriving each colonist at its task target at once, until `done` holds.
		template <typename Done> bool runUntil(Done done, int maxFrames = 6000) {
			for (int frame = 0; frame < maxFrames; ++frame) {
				world->update(0.016F);
				arriveEveryone();
				if (done()) {
					return true;
				}
			}
			return false;
		}

		void arriveEveryone() {
			for (auto [entity, task, position] : world->view<Task, Location>()) {
				if (task.state == TaskState::Moving) {
					ecs::setPosition(*world, entity, task.targetPosition);
					task.state = TaskState::Arrived;
				}
			}
		}

		EntityID makeStation(
			glm::vec2 position, const std::vector<assets::RecipeInput>& inputs, uint32_t units, const char* output = "Berry", float workAmount = 10.0F
		) {
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_Flow";
			recipe.label = recipe.defName;
			recipe.workAmount = workAmount;
			recipe.inputs = inputs;
			recipe.outputs.push_back({output, 0, 1});
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			const EntityID station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + position);
			world->addComponent<WorkQueue>(station).addJob(recipe.defName, units);
			world->addComponent<Inventory>(station, Inventory::createForStorage());
			return station;
		}

		EntityID makePile(glm::vec2 position, uint32_t item, uint32_t quantity) {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + position);
			makeLoosePile(*world, pile, item, kLanding + position, quantity);
			return pile;
		}

		uint32_t carried(EntityID colonist, const char* item) {
			return ecs::availableQuantity(*world->getComponent<Inventory>(colonist), item);
		}

		/// A storage container with `rules` and `slots` stack slots.
		EntityID ruledStorageContainer(glm::vec2 position, std::vector<StorageRule> rules, uint32_t slots = 50) {
			const EntityID container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + position);
			world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			Inventory store = Inventory::createForStorage();
			store.maxCapacity = slots;
			world->addComponent<Inventory>(container, std::move(store));
			StorageConfiguration config;
			config.rules = std::move(rules);
			world->addComponent<StorageConfiguration>(container, std::move(config));
			return container;
		}

		/// The rules a Storage Box starts with: a category rule for raw materials and one for food.
		static std::vector<StorageRule> storageBoxRules(StoragePriority priority = StoragePriority::Medium) {
			std::vector<StorageRule> rules =
				StorageConfiguration::createDefault(
					assets::StorageCapability{.acceptedCategories = {assets::ItemCategory::RawMaterial, assets::ItemCategory::Food}}
				).rules;
			for (StorageRule& rule : rules) {
				rule.priority = priority;
			}
			return rules;
		}

		uint32_t stored(EntityID container, const char* item) { return world->getComponent<Inventory>(container)->getQuantity(item); }
	};

	// A two-unit craft provisioned from a fetched input (stone from a pile) and a harvested one (sticks
	// cut from a bush) runs to 2/2: each unit's need returns when the previous one consumes the store
	// (the multi-unit stall), and the fetches never take more stone than the units need (over-fetching).
	TEST_F(ChainFlowTest, MultiUnitCraftWithFetchedAndHarvestedInputsCompletes) {
		// Longer than the goal systems' poll, which finds the first unit under way with nothing left to bring.
		constexpr float kCraftWork = 200.0F;
		const EntityID	station = makeStation({0.0F, 6.0F}, {{"Stone", 2}, {"Stick", 2}}, 2, "Berry", kCraftWork);
		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	pile = makePile(pilePos, stoneId, 10);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		remember(colonist, pilePos, "Stone", assets::CapabilityType::Carryable);
		remember(colonist, {-3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);

		// Off work for no more than the frame between one chain and the next: what the second unit wants is on offer as the
		// first ends.
		auto& queue = *world->getComponent<WorkQueue>(station);
		ASSERT_TRUE(runUntil([&] { return queue.getNextJob()->completed == 1; }));
		int offWork = 0;
		int longestOffWork = 0;
		ASSERT_TRUE(runUntil([&] {
			offWork = getTask(colonist)->chain.entryKind == ChainEntryKind::Work ? 0 : offWork + 1;
			longestOffWork = std::max(longestOffWork, offWork);
			return queue.getNextJob() == nullptr;
		})) << "both units crafted, no stall";
		EXPECT_LE(longestOffWork, 1);
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 6U) << "exactly the four stones the two units used";
		EXPECT_EQ(carried(colonist, "Stone"), 0U);
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Stone"), 0U);
	}

	// A station packed up under its crafter lets him go at once, keeping what was brought for the unit and the work done
	// on it. Carried to its new spot, it goes on from there and uses those materials once.
	TEST_F(ChainFlowTest, AStationMovedWithACraftUnderWayLosesNothing) {
		constexpr float kCraftWork = 1000.0F;
		const EntityID	station = makeStation({0.0F, 6.0F}, {{"Stone", 2}, {"Stick", 1}}, 1, "Berry", kCraftWork);
		world->addComponent<Appearance>(station, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Rotation>(station, Rotation{0.0F});
		addItem(*world->getComponent<Inventory>(station), "Stone", 2);
		addItem(*world->getComponent<Inventory>(station), "Stick", 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const auto	   job = [&]() -> const CraftingJob& { return world->getComponent<WorkQueue>(station)->jobs.front(); };
		const auto	   crafting = [&] {
			const auto& action = *world->getComponent<Action>(colonist);
			return action.isActive() && action.hasCraftAtStation();
		};
		ASSERT_TRUE(runUntil([&] { return job().workDone > kCraftWork / 4.0F; }));
		ASSERT_TRUE(crafting());
		const float saved = job().workDone;
		const auto	keepsEverything = [&] {
			return job().workDone == saved && job().completed == 0 && stored(station, "Stone") == 2 && stored(station, "Stick") == 1;
		};

		ecs::package(*world, station, Packaged{});
		world->update(0.016F);
		EXPECT_FALSE(crafting()) << "he is let go at once";
		EXPECT_FALSE(runUntil([&] { return crafting() || !keepsEverything(); }, 200)) << "the crate keeps it all while it waits for a spot";

		const world::WorldPoint spot = fromLanding(8.0F, 0.0F);
		constexpr float			kTurn = 1.5F;
		ecs::package(*world, station, Packaged{.targetPosition = spot, .targetRotation = kTurn});
		ASSERT_TRUE(runUntil([&] { return !world->hasComponent<Packaged>(station); }));
		EXPECT_TRUE(keepsEverything());
		EXPECT_EQ(world->getComponent<Location>(station)->point, spot);
		EXPECT_FLOAT_EQ(world->getComponent<Rotation>(station)->radians, kTurn);

		bool startedOver = false;
		ASSERT_TRUE(runUntil([&] {
			const CraftingJob* next = world->getComponent<WorkQueue>(station)->getNextJob();
			startedOver = startedOver || (next != nullptr && next->workDone < saved);
			return next == nullptr;
		})) << "the unit is finished at the new spot";
		EXPECT_FALSE(startedOver);
		EXPECT_EQ(stored(station, "Stone"), 0U);
		EXPECT_EQ(stored(station, "Stick"), 0U);
	}

	// A craft input with a known bush gets a Harvest child; when the bush is regrowing and a pile of the
	// input becomes known (fell overflow, a dropped load), the input offers the fetch as well, and the
	// colonist fetches instead of idling with a need and a known source.
	TEST_F(ChainFlowTest, AnInputOffersBothItsBushAndAKnownPile) {
		ai->setSourceRegrowthCallback([](uint32_t, world::WorldPoint, double) { return std::optional<double>{1.0e9}; });
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stick", 2}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {-3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);

		auto& goals = GoalTaskRegistry::Get();
		ASSERT_TRUE(runUntil([&] { return goals.goalCount(GoalType::Harvest) == 1; }, 200)) << "the bush opens a Harvest";
		runUntil([] { return false; }, 60);
		EXPECT_FALSE(running(colonist, "cut_and_carry_in")) << "the bush is regrowing";
		EXPECT_EQ(goals.goalCount(GoalType::Haul), 0U);

		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	pile = makePile(pilePos, stickId, 5);
		remember(colonist, pilePos, "Stick", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runUntil([&] { return goals.goalCount(GoalType::Haul) == 1; }, 200)) << "the pile opens a fetch beside the Harvest";
		EXPECT_EQ(goals.goalCount(GoalType::Harvest), 1U) << "both ways stay open";

		ASSERT_TRUE(runUntil([&] { return world->getComponent<WorkQueue>(station)->getNextJob() == nullptr; })) << "the craft is provisioned from the pile";
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 3U);
	}

	// Stocking cuts toward the storage container's minimum; known loose stock then fills it to its maximum and never past.
	TEST_F(ChainFlowTest, StockingFillsToTheMinimumAndHaulingNeverPassesTheMaximum) {
		const glm::vec2 containerPos{0.0F, 8.0F};
		const EntityID	container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerPos);
		world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 4, .maxAmount = 7});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {-3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		const auto stored = [&] { return world->getComponent<Inventory>(container)->getQuantity("Stick"); };

		uint32_t most = 0;
		ASSERT_TRUE(runUntil([&] {
			most = std::max(most, stored());
			return stored() >= 4;
		})) << "cutting stocks the storage container to its minimum";
		ASSERT_TRUE(runUntil([&] {
			most = std::max(most, stored());
			return GoalTaskRegistry::Get().goalCount(GoalType::Harvest) == 0 && !getTask(colonist)->isActive();
		})) << "the stocking harvest retires once the minimum is met";

		const glm::vec2 pilePos{3.0F, 0.0F};
		makePile(pilePos, stickId, 20);
		remember(colonist, pilePos, "Stick", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runUntil([&] {
			most = std::max(most, stored());
			return stored() == 7;
		})) << "known stock fills the storage container to its maximum";
		runUntil([&] {
			most = std::max(most, stored());
			return false;
		}, 600);
		EXPECT_EQ(stored(), 7U);
		EXPECT_EQ(most, 7U) << "never past the maximum";
	}

	// A minimum is a level to refill at. Food he cut for a storage container all goes in, past its minimum and up to its
	// maximum, and none of it is his own; the berries he had before are. Other goods he cut past the minimum go to a higher
	// storage container that takes them.
	TEST_F(ChainFlowTest, AllTheFoodCutForAStorageContainerGoesIn) {
		registerHarvestable("FullBerryBush", "Berry", 5, 5);
		for (const auto& [maximum, expected] : {std::pair{0U, 10U}, std::pair{80U, 10U}, std::pair{8U, 8U}}) {
			SCOPED_TRACE(maximum);
			const EntityID container = ruledStorageContainer(
				{0.0F, 8.0F}, {StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .minAmount = 6, .maxAmount = maximum}}
			);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			addItem(*world->getComponent<Inventory>(colonist), "Berry", 2);
			remember(colonist, {-3.0F, 0.0F}, "FullBerryBush", assets::CapabilityType::Harvestable);
			ASSERT_TRUE(runUntil([&] { return stored(container, "Berry") >= 6; }));
			runUntil([] { return false; }, 300);
			EXPECT_EQ(stored(container, "Berry"), expected);
			EXPECT_EQ(carried(colonist, "Berry"), 12U - expected);
			world->destroyEntity(colonist);
			world->destroyEntity(container);
		}
		registerHarvestable("FullStickBush", "Stick", 5, 5);
		const EntityID low = ruledStorageContainer(
			{0.0F, 8.0F}, {StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 6}}
		);
		const EntityID high = ruledStorageContainer({0.0F, 12.0F}, storageBoxRules(StoragePriority::High));
		remember(createColonist({0.0F, 0.0F}), {-3.0F, 0.0F}, "FullStickBush", assets::CapabilityType::Harvestable);
		EXPECT_TRUE(runUntil([&] { return stored(low, "Stick") + stored(high, "Stick") == 10; }));
		EXPECT_EQ(stored(low, "Stick"), 6U);
	}

	// A drink on the way in changes none of that, though a higher storage container would take what is past the minimum.
	TEST_F(ChainFlowTest, AllTheFoodCutForAStorageContainerGoesInAfterADrink) {
		registerHarvestable("FullBerryBush", "Berry", 5, 5);
		const EntityID low = ruledStorageContainer(
			{0.0F, 8.0F},
			{StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Low, .minAmount = 6}}
		);
		const EntityID high = ruledStorageContainer({0.0F, 12.0F}, storageBoxRules(StoragePriority::High));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 2);
		remember(colonist, {-3.0F, 0.0F}, "FullBerryBush", assets::CapabilityType::Harvestable);
		remember(colonist, {-6.0F, 0.0F}, "Crate", assets::CapabilityType::Drinkable);
		ASSERT_TRUE(runUntil([&] { return carried(colonist, "Berry") == 12; }));
		ASSERT_EQ(taskCargo(*getTask(colonist)), 10U);
		world->getComponent<NeedsComponent>(colonist)->get("thirst").value = 5.0F;
		ASSERT_TRUE(runUntil([&] { return running(colonist, "common/drink_at_water"); }));
		ASSERT_EQ(stored(low, "Berry"), 0U);
		ASSERT_TRUE(runUntil([&] { return stored(low, "Berry") > 0; }));
		EXPECT_EQ(stored(low, "Berry"), 10U);
		EXPECT_EQ(stored(high, "Berry"), 0U);
		EXPECT_EQ(carried(colonist, "Berry"), 2U);
	}

	// Nor does what he cuts claim the slot others' goods are on their way to: what is past his room there is his own.
	TEST_F(ChainFlowTest, FoodCutForAStorageContainerLeavesOthersTheRoomTheyWerePromised) {
		registerHarvestable("FullBerryBush", "Berry", 5, 5);
		const EntityID container = ruledStorageContainer(
			{0.0F, 8.0F},
			{StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .minAmount = 40},
			 StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial}},
			/*slots=*/2
		);
		addItem(*world->getComponent<Inventory>(container), "Berry", 38);
		makePile({3.0F, 0.0F}, stickId, 2);
		const EntityID hauler = createColonist({0.0F, 0.0F});
		remember(hauler, {3.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runUntil([&] { return running(hauler, "haul_from_pile") && carried(hauler, "Stick") == 2; }));
		ecs::setPosition(*world, hauler, fromLanding(3.0F, 0.0F));
		getTask(hauler)->state = TaskState::Moving;
		const EntityID cutter = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(cutter), "Berry", 2);
		remember(cutter, {-3.0F, 0.0F}, "FullBerryBush", assets::CapabilityType::Harvestable);
		// The hauler is still on his way while the other cuts and brings his in, and decides on every frame, the one the cut lands
		// before included.
		bool keptHisHaul = true;
		for (int frame = 0; frame < 6000 && stored(container, "Berry") == 38; ++frame) {
			requestDecision(*getTask(hauler));
			world->update(0.016F);
			keptHisHaul = keptHisHaul && taskCargo(*getTask(hauler)) == 2;
			Task& task = *getTask(cutter);
			if (task.state == TaskState::Moving) {
				ecs::setPosition(*world, cutter, task.targetPosition);
				task.state = TaskState::Arrived;
			}
		}
		EXPECT_EQ(stored(container, "Berry"), 40U);
		EXPECT_EQ(carried(cutter, "Berry"), 5U);
		EXPECT_TRUE(keptHisHaul);
		EXPECT_TRUE(runUntil([&] { return stored(container, "Stick") == 2; }, 600));
	}

	// A Storage Box with the rules it starts with, one category rule for raw materials and one for food, has loose goods of
	// both categories hauled to it, with no rule naming them.
	TEST_F(ChainFlowTest, AStorageBoxStocksLooseGoodsOfEveryCategoryItsRulesTake) {
		registerItem("Flour", 1, 0.2F, 1, false, assets::ItemCategory::Food);
		const EntityID	container = ruledStorageContainer({0.0F, 8.0F}, storageBoxRules());
		const glm::vec2 woodPos{3.0F, 0.0F};
		const glm::vec2 flourPos{-3.0F, 0.0F};
		makePile(woodPos, woodId, 3);
		makePile(flourPos, assets::AssetRegistry::Get().getDefNameId("Flour"), 3);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, woodPos, "Wood", assets::CapabilityType::Carryable);
		remember(colonist, flourPos, "Flour", assets::CapabilityType::Carryable);

		EXPECT_TRUE(runUntil([&] { return stored(container, "Wood") == 3 && stored(container, "Flour") == 3; }))
			<< "wood " << stored(container, "Wood") << ", flour " << stored(container, "Flour");
	}

	// A Bio Pile is hauled as anything else is, but a storage container starts without its category: it lies there until the
	// player ticks Waste, and then goes in.
	TEST_F(ChainFlowTest, WasteGoesIntoStorageOnlyWhereThePlayerTakesIt) {
		registerItem("BioPile", 1, 0.5F, 1, false, assets::ItemCategory::Waste);
		const StorageConfiguration starting = StorageConfiguration::createDefault(assets::StorageCapability{});
		const EntityID			   container = ruledStorageContainer({0.0F, 8.0F}, starting.rules);
		makePile({3.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("BioPile"), 1);
		makePile({-3.0F, 0.0F}, woodId, 3);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {3.0F, 0.0F}, "BioPile", assets::CapabilityType::Carryable);
		remember(colonist, {-3.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);

		ASSERT_TRUE(runUntil([&] { return stored(container, "Wood") == 3; }));
		EXPECT_FALSE(runUntil([&] { return stored(container, "BioPile") > 0; }));

		world->getComponent<StorageConfiguration>(container)->takeCategory(assets::ItemCategory::Waste);
		storageChanged(*world);
		EXPECT_TRUE(runUntil([&] { return stored(container, "BioPile") == 1; }));
	}

	// Ruled out by name, Wood goes in neither from the ground nor from his hands, though its category is taken and short of a
	// minimum, and nothing waits on it. The rest of the category is stocked as before.
	TEST_F(ChainFlowTest, AnItemRuledOutByNameIsLeftOutOfItsCategorysStocking) {
		const EntityID container = ruledStorageContainer({0.0F, 8.0F}, {StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}});
		world->getComponent<StorageConfiguration>(container)->refuseItem("Wood", assets::ItemCategory::RawMaterial);
		makePile({3.0F, 0.0F}, woodId, 3);
		makePile({-3.0F, 0.0F}, stoneId, 3);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Wood", 2);
		remember(colonist, {3.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);
		remember(colonist, {-3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runUntil([&] { return GoalTaskRegistry::Get().getGoalByDestination(container) != nullptr; }));
		std::vector<uint32_t> opened;
		for (const OpenWork& work : countOpenWork(*world, ecs::testing::shippedEntries()).work) {
			opened.push_back(work.item);
		}
		EXPECT_EQ(opened, std::vector{stoneId});
		// The three Stone he has set out for leave seven to find, and more Stone is all that would do: not the Wood there is.
		const uint64_t	  root = GoalTaskRegistry::Get().getGoalByDestination(container)->id;
		const RefillWaits waits = refillWaits(*world, ecs::testing::shippedEntries(), ai->claimIndex());
		ASSERT_EQ(waits.size(), 1U);
		ASSERT_TRUE(waits.contains(root));
		ASSERT_EQ(waits.at(root).size(), 1U);
		const RefillWait& wait = waits.at(root).front();
		EXPECT_EQ(wait.category, assets::ItemCategory::RawMaterial);
		EXPECT_EQ(wait.item, 0U);
		EXPECT_EQ(wait.units, 7U);
		EXPECT_EQ(wait.ways, (std::vector{std::pair{root, stoneId}}));
		EXPECT_FALSE(runUntil([&] { return stored(container, "Wood") > 0; }, 1500));
		EXPECT_EQ(stored(container, "Stone"), 3U);

		world->getComponent<StorageConfiguration>(container)->takeItem("Wood", assets::ItemCategory::RawMaterial);
		storageChanged(*world);
		EXPECT_TRUE(runUntil([&] { return stored(container, "Wood") >= 3; }));
	}

	// A category's maximum is a total over everything under it, an item with a maximum of its own included, which holds beside
	// it, while a second category takes its own goods.
	TEST_F(ChainFlowTest, AnItemsMaximumAndItsCategorysTotalHoldTogether) {
		registerItem("Flour", 1, 0.2F, 1, false, assets::ItemCategory::Food);
		const EntityID container = ruledStorageContainer(
			{0.0F, 8.0F},
			{StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .maxAmount = 2},
			 StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .maxAmount = 3},
			 StorageRule{.defName = "*", .category = assets::ItemCategory::Food}}
		);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const auto	   lay = [&](const char* item, uint32_t quantity, float x) {
			makePile({x, 0.0F}, assets::AssetRegistry::Get().getDefNameId(item), quantity);
			remember(colonist, {x, 0.0F}, item, assets::CapabilityType::Carryable);
		};
		uint32_t   mostSticks = 0;
		uint32_t   mostRaw = 0;
		const auto raw = [&] { return stored(container, "Stick") + stored(container, "Wood") + stored(container, "Stone"); };
		const auto watch = [&] {
			mostSticks = std::max(mostSticks, stored(container, "Stick"));
			mostRaw = std::max(mostRaw, raw());
		};
		const auto settle = [&] {
			runUntil([&] {
				watch();
				return false;
			}, 600);
		};

		lay("Stick", 10, -6.0F);
		ASSERT_TRUE(runUntil([&] {
			watch();
			return stored(container, "Stick") == 2;
		}));
		settle();
		EXPECT_EQ(mostSticks, 2U) << "its own maximum, though the category has room";

		lay("Wood", 5, -2.0F);
		lay("Stone", 10, 2.0F);
		lay("Flour", 4, 6.0F);
		ASSERT_TRUE(runUntil([&] {
			watch();
			return raw() == 3 && stored(container, "Flour") == 4;
		})) << "stick " << stored(container, "Stick") << ", wood " << stored(container, "Wood") << ", stone " << stored(container, "Stone")
			<< ", flour " << stored(container, "Flour");
		settle();
		EXPECT_EQ(mostSticks, 2U);
		EXPECT_EQ(mostRaw, 3U) << "never past the total";
	}

	// Loose wood both Storage Boxes take goes to the one of higher priority, far as it is.
	TEST_F(ChainFlowTest, LooseGoodsACategoryRuleTakesGoToTheHigherPriorityStorageContainerFirst) {
		const EntityID	low = ruledStorageContainer({4.0F, 0.0F}, storageBoxRules(StoragePriority::Low));
		const EntityID	high = ruledStorageContainer({-40.0F, 0.0F}, storageBoxRules(StoragePriority::High));
		const glm::vec2 woodPos{5.0F, 0.0F};
		makePile(woodPos, woodId, 1);
		const EntityID colonist = createColonist({6.0F, 0.0F});
		remember(colonist, woodPos, "Wood", assets::CapabilityType::Carryable);

		ASSERT_TRUE(runUntil([&] { return stored(low, "Wood") + stored(high, "Wood") == 1; }));
		EXPECT_EQ(stored(high, "Wood"), 1U);
	}

	class LastRoomTest : public ChainFlowTest, public ::testing::WithParamInterface<bool> {};
	INSTANTIATE_TEST_SUITE_P(OneSlotOrOneUnitOfItsCategorysTotal, LastRoomTest, ::testing::Bool());

	// Two colonists, each knowing loose goods of a different item a Storage Box takes, and room in it for one unit, by its
	// slots or by the category's maximum: one hauls, and the other sees the room promised and hauls nothing.
	TEST_P(LastRoomTest, TwoColonistsDoNotBothHaulTheLastRoomOfAStorageContainer) {
		const bool		ofCategory = GetParam();
		const EntityID	container = ruledStorageContainer({0.0F, 8.0F}, storageBoxRules(), ofCategory ? 50 : 1);
		if (ofCategory) {
			world->getComponent<StorageConfiguration>(container)->setRule(
				StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .maxAmount = 1}
			);
		}
		const glm::vec2 woodPos{3.0F, 0.0F};
		const glm::vec2 stonePos{-3.0F, 0.0F};
		makePile(woodPos, woodId, 1);
		makePile(stonePos, stoneId, 1);
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		remember(first, woodPos, "Wood", assets::CapabilityType::Carryable);
		remember(second, stonePos, "Stone", assets::CapabilityType::Carryable);

		// Checked at every update, the hauls' whole run and after.
		int bothHauling = 0;
		const auto watch = [&] {
			bothHauling += hauling(first) && hauling(second) ? 1 : 0;
		};
		ASSERT_TRUE(runUntil([&] {
			watch();
			return hauling(first) || hauling(second);
		}, 200));
		ASSERT_TRUE(runUntil([&] {
			watch();
			return stored(container, "Wood") + stored(container, "Stone") > 0 && !hauling(first) && !hauling(second);
		}));
		runUntil([&] {
			watch();
			return false;
		}, 300);
		EXPECT_EQ(bothHauling, 0) << "the second sees the room promised to the first";
		EXPECT_EQ(world->getComponent<Inventory>(container)->usedSlots(), 1U);
		EXPECT_EQ(carried(first, "Wood") + carried(second, "Stone"), 0U) << "nobody is left holding goods with no room for them";
	}

	// A colonist carrying goods to a site is interrupted by hunger, eats, and then carries the same goods in.
	TEST_F(ChainFlowTest, ColonistInterruptedByANeedMidHaulResumesWithTheGoods) {
		const glm::vec2 sitePos{0.0F, 6.0F};
		const Site		site = constructionSite(sitePos, "Stone", 4);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		auto&			inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Stone", 4);
		addItem(inventory, "Berry", 1);

		decide(colonist);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		const uint64_t haul = task.instanceId;
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		ASSERT_EQ(task.load.size(), 1U);

		uint64_t deliveredBy = 0;
		ASSERT_TRUE(runUntil([&] {
			if (running(colonist, "carry_in")) {
				deliveredBy = task.instanceId;
			}
			return world->getComponent<StructureBlueprint>(site.blueprint)->remaining("Stone") == 0;
		})) << "the goods reach the site";
		EXPECT_EQ(deliveredBy, haul) << "the carry-in adopted the interrupted haul";
		EXPECT_EQ(carried(colonist, "Stone"), 0U);
		EXPECT_GT(world->getComponent<NeedsComponent>(colonist)->get("hunger").value, 5.0F) << "and it ate";
	}

	// Two colonists serve one craft that needs three stones from a pile both know. In-flight keeps the
	// second from fetching what the first is bringing: the station gets exactly three, the pile loses
	// exactly three, and nobody is left holding a fourth.
	TEST_F(ChainFlowTest, TwoColonistsServingOneGoalNeverOverDeliver) {
		const EntityID	station = makeStation({0.0F, 6.0F}, {{"Stone", 3}}, 1);
		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	pile = makePile(pilePos, stoneId, 10);
		const EntityID	first = createColonist({0.0F, 0.0F});
		const EntityID	second = createColonist({0.5F, 0.0F});
		for (EntityID colonist : {first, second}) {
			remember(colonist, pilePos, "Stone", assets::CapabilityType::Carryable);
		}
		const auto* store = world->getComponent<Inventory>(station);

		// The goal systems poll on a throttle; run until someone takes the fetch.
		ASSERT_TRUE(runUntil([&] { return hauling(first) || hauling(second); }, 200));
		const auto fetching = [&](EntityID colonist) { return hauling(colonist) ? 1 : 0; };
		EXPECT_EQ(fetching(first) + fetching(second), 1) << "the second sees the first's in-flight and fetches nothing";

		ASSERT_TRUE(runUntil([&] { return store->getQuantity("Stone") >= 3 || world->getComponent<WorkQueue>(station)->getNextJob() == nullptr; }));
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 7U) << "exactly three left the pile";
		EXPECT_EQ(carried(first, "Stone") + carried(second, "Stone"), 0U) << "nobody holds a fourth";
	}

	// Two colonists, one bush, a craft short two sticks: the first cut's expected yield covers the need,
	// so the second does not cut too.
	TEST_F(ChainFlowTest, TwoColonistsDoNotBothCutWhatOneCutCovers) {
		makeStation({0.0F, 6.0F}, {{"Stick", 2}}, 1);
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		for (EntityID colonist : {first, second}) {
			remember(colonist, {-3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
			remember(colonist, {3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		}
		const auto cutting = [&](EntityID colonist) { return running(colonist, "cut_and_carry_in") ? 1 : 0; };
		ASSERT_TRUE(runUntil([&] { return cutting(first) + cutting(second) > 0; }, 200));
		EXPECT_EQ(cutting(first) + cutting(second), 1);
	}

	/// Shipped text and what stands in its place.
	using Replacement = std::pair<std::string, std::string>;

	/// The shipped priority tuning with each of `replacements` made.
	static bool loadTuningWith(const std::vector<Replacement>& replacements) {
		const test_support::TempFolder folder{"priority-tuning"};
		std::ifstream				   file(test_support::repoRoot() / "assets" / "config" / "arbitration" / "priority-tuning.xml");
		std::string					   tuning{std::istreambuf_iterator<char>(file), {}};
		for (const auto& [shipped, replacement] : replacements) {
			const std::size_t at = tuning.find(shipped);
			if (at == std::string::npos) {
				return false;
			}
			tuning.replace(at, shipped.size(), replacement);
		}
		std::ofstream(folder.path() / "priority-tuning.xml") << tuning;
		return assets::PriorityConfig::Get().loadFromFile(folder.path(), "priority-tuning.xml");
	}

	/// Stocking fetches from as far as any work, for what hauling prefers among goods past its own limit.
	static const Replacement kStockFromAnywhere{"<withinMeters>50</withinMeters>", "<withinMeters>2000</withinMeters>"};
	static bool stockFromAnywhere() {
		return loadTuningWith({kStockFromAnywhere});
	}

	/// Crafts whose materials are in storage. Everything a storage container takes in is put back by its own hauling, so a
	/// craft's fetch from it that came undone would show as its stock rising again.
	class CraftFromStorageTest : public ChainFlowTest {
	  protected:
		/// A storage container that takes every raw material, holding `quantity` of `item`, each of `known` having seen it.
		EntityID storageHolding(
			glm::vec2 position, const char* item, uint32_t quantity, std::initializer_list<EntityID> known,
			StoragePriority priority = StoragePriority::Medium
		) {
			const EntityID container = ruledStorageContainer(position, storageBoxRules(priority));
			addItem(*world->getComponent<Inventory>(container), item, quantity);
			for (const EntityID colonist : known) {
				remember(colonist, position, "StorageContainer", assets::CapabilityType::Storage);
			}
			return container;
		}

		void setMinimum(EntityID container, const char* item, uint32_t minimum) {
			world->getComponent<StorageConfiguration>(container)->setRule(
				StorageRule{.defName = item, .category = assets::ItemCategory::RawMaterial, .minAmount = minimum}
			);
			ecs::storageChanged(*world);
		}

		/// Someone else takes `quantity` of `item` out of `container`.
		void takeOut(EntityID container, const char* item, uint32_t quantity) {
			removeItem(*world->getComponent<Inventory>(container), item, quantity);
			ecs::storageChanged(*world);
		}

		[[nodiscard]] bool withdrawing(EntityID colonist, EntityID container) {
			const auto& action = *world->getComponent<Action>(colonist);
			return action.isActive() && action.hasTakeSource() && action.takeSource().sourceStorageId == static_cast<uint64_t>(container);
		}

		/// The units `colonist`'s claim of `kind` names; 0 with none.
		[[nodiscard]] uint32_t claimedUnits(EntityID colonist, ClaimKind kind) {
			const auto claim = claimOf(*getTask(colonist), kind);
			return claim.has_value() ? claim->quantity() : 0U;
		}

		[[nodiscard]] bool crafted(EntityID station) { return world->getComponent<WorkQueue>(station)->getNextJob() == nullptr; }

		/// Update, nobody arriving anywhere, until `colonist` has set out to a storage container for a craft.
		[[nodiscard]] bool setsOutToStorage(EntityID colonist) {
			for (int frame = 0; frame < 200 && !running(colonist, "haul_from_container"); ++frame) {
				world->update(0.016F);
			}
			return running(colonist, "haul_from_container") && getTask(colonist)->state == TaskState::Moving;
		}

		/// The chain `colonist` first sets out on for goods, everybody standing still until then so that his walks are the
		/// ones the test laid out; empty when he sets out on none.
		[[nodiscard]] std::string setsOutOn(EntityID colonist) {
			for (int frame = 0; frame < 200; ++frame) {
				world->update(0.016F);
				for (const char* chain : {"cut_and_carry_in", "haul_from_pile", "haul_from_container"}) {
					if (running(colonist, chain)) {
						return chain;
					}
				}
			}
			return {};
		}

		/// Runs until `colonist` has lifted `units` of `item` and the goal systems have polled since, he still on his way.
		/// Then `destination`'s root has `ways` supply goals, the Haul he was offered among them with `status`, and both
		/// that Haul and the root have him working.
		void expectHaulServedBy(EntityID colonist, const char* item, uint32_t units, EntityID destination, GoalStatus status, std::size_t ways) {
			for (int frame = 0; frame < 6000 && carried(colonist, item) < units; ++frame) {
				arriveEveryone();
				world->update(0.016F);
			}
			const uint64_t offered = getTask(colonist)->chain.goal.goalId;
			for (int frame = 0; frame < 90; ++frame) {
				world->update(0.016F);
			}
			ASSERT_EQ(carried(colonist, item), units);
			const auto&		goals = GoalTaskRegistry::Get();
			const GoalTask* root = goals.getGoalByDestination(destination);
			const GoalTask* haul = goals.getGoal(offered);
			ASSERT_NE(haul, nullptr) << "the goal he serves is still there";
			EXPECT_EQ(haul->type, GoalType::Haul);
			EXPECT_EQ(haul->status, status);
			EXPECT_EQ(goals.getChildGoals(root->id).size(), ways);
			world->addComponent<Colonist>(colonist, Colonist{.name = "Ann"}); // the panel reads colonists only
			ClaimIndex			 claims;
			const ColonyGoalWork work(*world, claims);
			EXPECT_EQ(std::ranges::count(work.workersOf(*haul), colonist), 1);
			EXPECT_EQ(std::ranges::count(work.workersOf(*root), colonist), 1);
		}

		/// The units of `container` every colonist's claims take, all together.
		[[nodiscard]] uint32_t claimedOf(EntityID container) {
			uint32_t claimed = 0;
			for (auto [entity, task] : world->view<Task>()) {
				const auto source = claimOf(task, ClaimKind::SourceQuantity);
				claimed += source.has_value() && task.chain.source.entity() == container ? source->quantity() : 0U;
			}
			return claimed;
		}
	};

	// The storage container's priority keeps its goods from no craft, and nothing hauls back what the craft took.
	TEST_F(CraftFromStorageTest, MaterialOnlyInStorageIsFetchedAndTheCraftFinishes) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 3}, {"Stick", 1}}, 2);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID stones = storageHolding({3.0F, 0.0F}, "Stone", 8, {colonist}, StoragePriority::Critical);
		const EntityID sticks = storageHolding({-3.0F, 0.0F}, "Stick", 2, {colonist}, StoragePriority::Low);
		uint32_t	   last = 8;
		bool		   rose = false;
		ASSERT_TRUE(runUntil([&] {
			rose = rose || stored(stones, "Stone") > last;
			last = stored(stones, "Stone");
			return crafted(station);
		}));
		EXPECT_FALSE(rose);
		EXPECT_EQ(stored(stones, "Stone"), 2U) << "exactly the six the two units used";
		EXPECT_EQ(stored(sticks, "Stick"), 0U);
		EXPECT_EQ(carried(colonist, "Stone") + carried(colonist, "Stick"), 0U);
	}

	// Loose or stored, the nearer goes first, and either is taken before a slow cut nearer than both.
	TEST_F(CraftFromStorageTest, LooseAndStoredMaterialBothServeNearestFirst) {
		registerHarvestable("SlowStickBush", "Stick", 2, 3, /*durability=*/200.0F);
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stick", 4}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({4.0F, 0.0F}, "Stick", 2, {colonist});
		const EntityID pile = makePile({-20.0F, 0.0F}, stickId, 5);
		remember(colonist, {-20.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		remember(colonist, {0.0F, 1.0F}, "SlowStickBush", assets::CapabilityType::Harvestable);
		bool pileFirst = false;
		bool cut = false;
		ASSERT_TRUE(runUntil([&] {
			pileFirst = pileFirst || (stored(container, "Stick") == 2 && running(colonist, "haul_from_pile"));
			cut = cut || running(colonist, "cut_and_carry_in");
			return crafted(station);
		}));
		EXPECT_FALSE(pileFirst);
		EXPECT_FALSE(cut);
		EXPECT_EQ(stored(container, "Stick"), 0U);
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 3U) << "two sticks of it made up the four";
	}

	TEST_F(CraftFromStorageTest, ANearerPileGoesBeforeStorage) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stick", 2}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({20.0F, 0.0F}, "Stick", 2, {colonist});
		makePile({4.0F, 0.0F}, stickId, 2);
		remember(colonist, {4.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runUntil([&] { return crafted(station); }));
		EXPECT_EQ(stored(container, "Stick"), 2U);
	}

	// Three stones for two stations that want two each: no unit is promised twice, and none is lost.
	TEST_F(CraftFromStorageTest, TwoColonistsAndTwoStationsNeverClaimTheSameStoredUnits) {
		const EntityID west = makeStation({-5.0F, 6.0F}, {{"Stone", 2}}, 1);
		const EntityID east = makeStation({5.0F, 6.0F}, {{"Stone", 2}}, 1);
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		const EntityID container = storageHolding({0.0F, -4.0F}, "Stone", 3, {first, second});
		bool		   overClaimed = false;
		const auto	   watch = [&] {
			overClaimed = overClaimed || claimedOf(container) > stored(container, "Stone");
		};
		ASSERT_TRUE(runUntil([&] {
			watch();
			return crafted(west) || crafted(east);
		}));
		runUntil([&] {
			watch();
			return false;
		}, 400);
		EXPECT_FALSE(overClaimed);
		EXPECT_NE(crafted(west), crafted(east)) << "one stone short for the other";
		EXPECT_EQ(stored(west, "Stone") + stored(east, "Stone") + stored(container, "Stone") + carried(first, "Stone") + carried(second, "Stone"), 1U);
	}

	// What nobody has seen is nobody's to fetch.
	TEST_F(CraftFromStorageTest, AnUnknownStorageContainerServesNothing) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 2}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID unseen = storageHolding({3.0F, 0.0F}, "Stone", 5, {});
		EXPECT_FALSE(runUntil([&] { return hauling(colonist); }, 300));
		EXPECT_EQ(stored(unseen, "Stone"), 5U);
		const auto fetches = GoalTaskRegistry::Get().getGoalsOfType(GoalType::Haul);
		EXPECT_TRUE(std::ranges::any_of(fetches, [&](const GoalTask* goal) {
			return goal->destinationEntity == station && goal->status == GoalStatus::NoSource;
		})) << "the station waits on a source";

		remember(colonist, {3.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		ASSERT_TRUE(runUntil([&] { return crafted(station); }));
		EXPECT_EQ(stored(unseen, "Stone"), 3U);
	}

	// A minimum is what the colony refills to, not what it keeps: the craft empties a storage container standing at its
	// minimum, and that alone opens the cuts that bring it back up.
	TEST_F(CraftFromStorageTest, AStorageContainerAtItsMinimumFeedsTheCraftAndIsFilledAgain) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stick", 4}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stick", 4, {colonist});
		setMinimum(container, "Stick", 4);
		remember(colonist, {40.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		const uint64_t root = [&] {
			EXPECT_TRUE(setsOutToStorage(colonist));
			return GoalTaskRegistry::Get().getGoalByDestination(container)->id;
		}();
		EXPECT_TRUE(GoalTaskRegistry::Get().getChildGoals(root).empty()) << "cuts opened for a storage container at its minimum";
		ASSERT_TRUE(runUntil([&] { return crafted(station); }));
		EXPECT_EQ(stored(container, "Stick"), 0U) << "taken down to nothing";
		ASSERT_TRUE(runUntil([&] { return stored(container, "Stick") >= 4; })) << "never filled up again";
		runUntil([] { return false; }, 60);
		EXPECT_TRUE(GoalTaskRegistry::Get().getChildGoals(root).empty()) << "cuts still open at the minimum";
	}

	// A category's minimum is a total: 5 Stone meet a minimum of 5, and short of it any item the container takes fills it.
	TEST_F(CraftFromStorageTest, ACategorysMinimumIsATotalOverItsItems) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID near = storageHolding({4.0F, 0.0F}, "Stone", 5, {colonist});
		const EntityID far = storageHolding({20.0F, 0.0F}, "Stone", 5, {colonist});
		for (StorageRule& rule : world->getComponent<StorageConfiguration>(far)->rules) {
			rule.minAmount = 5;
		}
		const auto pileOfSticks = [&] {
			makePile({2.0F, 0.0F}, stickId, 5);
			remember(colonist, {2.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		};
		pileOfSticks();
		ASSERT_TRUE(runUntil([&] { return stored(near, "Stick") + stored(far, "Stick") == 5; }));
		EXPECT_EQ(stored(near, "Stick"), 5U) << "the farther one is short of nothing";

		// At its own minimum the nearer one has nothing to spare for the farther.
		world->getComponent<StorageConfiguration>(near)->setRule(
			StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
		);
		takeOut(far, "Stone", 2);
		pileOfSticks();
		ASSERT_TRUE(runUntil([&] { return stored(near, "Stick") + stored(far, "Stick") == 10; }));
		EXPECT_EQ(stored(far, "Stick"), 5U) << "short by two, it is filled first, and by a full load";
	}

	/// Storage containers whose raw materials have a minimum, filled from other storage and from what grows about.
	class CategoryRefillTest : public CraftFromStorageTest {
	  protected:
		static StorageRule rawMaterials(uint32_t minimum, StoragePriority priority = StoragePriority::Medium) {
			return {.defName = "*", .category = assets::ItemCategory::RawMaterial, .priority = priority, .minAmount = minimum};
		}

		void SetUp() override {
			CraftFromStorageTest::SetUp();
			registerItem("Reed", 1, 0.2F);
			registerHarvestable("ReedBed", "Reed", 2, 3);
		}

		/// Update, nobody arriving anywhere.
		void standStill(int frames = 200) {
			for (int frame = 0; frame < frames; ++frame) {
				world->update(0.016F);
			}
		}

		void knowsPlant(EntityID colonist, glm::vec2 at, const char* plant) {
			remember(colonist, at, plant, assets::CapabilityType::Harvestable);
		}

		[[nodiscard]] world::WorldPoint goesTo(EntityID colonist) { return getTask(colonist)->chain.source.position; }
	};

	// Short of its category's minimum, it draws on another of any level by its category's rule alone, down to that one's own
	// minimum and no further. What a higher one gives is no more than it lacks, or that one would have it back.
	TEST_F(CategoryRefillTest, ACategoryShortOfItsMinimumPullsFromAnyLevel) {
		for (const StoragePriority level : {StoragePriority::Low, StoragePriority::Medium, StoragePriority::Critical}) {
			SCOPED_TRACE(storagePriorityToString(level));
			const EntityID colonist = createColonist({0.0F, 0.0F});
			const EntityID giver = storageHolding({0.0F, 10.0F}, "Stone", 5, {colonist}, level);
			addItem(*world->getComponent<Inventory>(giver), "Stick", 3);
			world->getComponent<StorageConfiguration>(giver)->setRule(rawMaterials(6, level));
			const EntityID taker = ruledStorageContainer({12.0F, 10.0F}, {rawMaterials(5)});
			ecs::storageChanged(*world);
			const auto in = [&](EntityID container) { return stored(container, "Stone") + stored(container, "Stick"); };
			uint32_t   fewest = in(giver);
			const auto watch = [&] { fewest = std::min(fewest, in(giver)); };
			EXPECT_TRUE(runUntil([&] {
				watch();
				return in(taker) == 2;
			}));
			runUntil([&] {
				watch();
				return false;
			}, 400);
			EXPECT_EQ(fewest, 6U);
			EXPECT_EQ(in(taker), 2U);
			world->destroyEntity(colonist);
			destroyWorldEntity(*world, giver);
			destroyWorldEntity(*world, taker);
		}
	}

	TEST_F(CategoryRefillTest, ACategoryWithNoMinimumOrAtItPullsNothingWhateverItsLevel) {
		for (const uint32_t minimum : {0U, 5U}) {
			SCOPED_TRACE(minimum);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			const EntityID giver = storageHolding({0.0F, 10.0F}, "Stone", 8, {colonist}, StoragePriority::Low);
			const EntityID taker = ruledStorageContainer({12.0F, 10.0F}, {rawMaterials(minimum, StoragePriority::Critical)});
			addItem(*world->getComponent<Inventory>(taker), "Stick", minimum);
			ecs::storageChanged(*world);
			EXPECT_FALSE(setsOutToStorage(colonist));
			world->destroyEntity(colonist);
			destroyWorldEntity(*world, giver);
			destroyWorldEntity(*world, taker);
		}
	}

	// Sticks and Reeds both fill it, and once it holds its minimum of the two together nothing more is cut.
	TEST_F(CategoryRefillTest, ACategoryIsCutForUpToItsMinimum) {
		const EntityID container = ruledStorageContainer({0.0F, 6.0F}, {rawMaterials(5)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		knowsPlant(colonist, {-3.0F, 0.0F}, "StickBush");
		knowsPlant(colonist, {3.0F, 0.0F}, "ReedBed");
		const auto total = [&] { return stored(container, "Stick") + stored(container, "Reed"); };
		ASSERT_TRUE(runUntil([&] { return total() >= 5; }));
		int cuts = 0;
		runUntil([&] {
			cuts += running(colonist, "cut_and_carry_in") ? 1 : 0;
			return false;
		}, 600);
		EXPECT_EQ(cuts, 0);
		EXPECT_LE(total(), 7U) << "no more than one cut's three when one was short";
	}

	// What a cut costs is the walk and the work together, across the items: a slow bush beside him goes after a quick bed far
	// off. On his way he keeps to it for a bush of another item a little nearer, and turns for one much nearer.
	TEST_F(CategoryRefillTest, TheCheapestCutOfTheCategoryIsChosenAndKeptTo) {
		registerHarvestable("SlowStickBush", "Stick", 2, 3, /*durability=*/2000.0F);
		ruledStorageContainer({0.0F, 6.0F}, {rawMaterials(3)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		knowsPlant(colonist, {-2.0F, 0.0F}, "SlowStickBush");
		knowsPlant(colonist, {30.0F, 0.0F}, "ReedBed");
		ASSERT_EQ(setsOutOn(colonist), "cut_and_carry_in");
		EXPECT_EQ(goesTo(colonist), fromLanding(30.0F, 0.0F));

		knowsPlant(colonist, {-29.0F, 0.0F}, "StickBush");
		decide(colonist);
		ASSERT_TRUE(running(colonist, "cut_and_carry_in"));
		EXPECT_EQ(goesTo(colonist), fromLanding(30.0F, 0.0F)) << "turned for a metre";
		knowsPlant(colonist, {2.0F, 0.0F}, "StickBush");
		decide(colonist);
		ASSERT_TRUE(running(colonist, "cut_and_carry_in"));
		EXPECT_EQ(goesTo(colonist), fromLanding(2.0F, 0.0F));
	}

	// Sticks short of their own six come before the Reeds beside him, and meet the category's six by themselves. Somebody who
	// knows only Reeds leaves room for the Sticks that are on their way and no more: he who brings them may never get there.
	TEST_F(CategoryRefillTest, AnItemShortOfItsOwnMinimumComesFirstInItsCategory) {
		const EntityID container = ruledStorageContainer(
			{0.0F, 6.0F},
			{rawMaterials(6), StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 6}}
		);
		const EntityID first = createColonist({0.0F, 0.0F});
		knowsPlant(first, {-30.0F, 0.0F}, "StickBush");
		knowsPlant(first, {2.0F, 0.0F}, "ReedBed");
		ASSERT_EQ(setsOutOn(first), "cut_and_carry_in");
		EXPECT_EQ(goesTo(first), fromLanding(-30.0F, 0.0F));

		const uint32_t coming = claimedUnits(first, ClaimKind::InFlight);
		ASSERT_GT(coming, 0U);
		ASSERT_LT(coming, 6U);

		const EntityID second = createColonist({0.5F, 0.0F});
		knowsPlant(second, {4.0F, 0.0F}, "ReedBed");
		standStill();
		ASSERT_TRUE(running(first, "cut_and_carry_in"));
		ASSERT_TRUE(running(second, "cut_and_carry_in")) << "kept from it by a claim on some of the Sticks";
		EXPECT_LE(coming + claimedUnits(second, ClaimKind::InFlight), 6U);
		world->destroyEntity(second);

		ASSERT_TRUE(runUntil([&] { return stored(container, "Stick") >= 6; }));
		runUntil([] { return false; }, 400);
		EXPECT_EQ(stored(container, "Reed"), 0U);
		EXPECT_LE(stored(container, "Stick"), 8U);

		takeOut(container, "Stick", stored(container, "Stick"));
		world->destroyEntity(first);
		const EntityID third = createColonist({0.5F, 0.0F});
		knowsPlant(third, {4.0F, 0.0F}, "ReedBed");
		EXPECT_EQ(setsOutOn(third), "cut_and_carry_in") << "nobody is bringing Sticks";
	}

	// With Sticks for the category in hand he adds its cheapest other goods, walk and work together, not the nearest.
	TEST_F(CategoryRefillTest, TheCheapestOtherGoodsOfTheCategoryJoinHisLoad) {
		const EntityID container = ruledStorageContainer({0.0F, 0.0F}, {rawMaterials(6)});
		const EntityID colonist = createColonist({20.0F, 0.0F});
		registerItem("Clay", 1, 0.2F);
		registerHarvestable("ClayPit", "Clay", 2, 3, /*durability=*/2000.0F);
		makePile({20.0F, 0.0F}, stickId, 2);
		remember(colonist, {20.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		knowsPlant(colonist, {23.0F, 0.0F}, "ClayPit");
		knowsPlant(colonist, {30.0F, 0.0F}, "ReedBed");
		ASSERT_TRUE(runUntil([&] { return carried(colonist, "Stick") > 0; }));
		ASSERT_TRUE(runUntil([&] { return stored(container, "Stick") + stored(container, "Reed") + stored(container, "Clay") > 0U; }));
		EXPECT_GT(stored(container, "Reed") + carried(colonist, "Reed"), 0U) << "he went in without them";
		EXPECT_EQ(stored(container, "Clay") + carried(colonist, "Clay"), 0U);
	}

	// Pulled for the category, the Reeds at hand wait too while Sticks short of their own minimum can be had.
	TEST_F(CategoryRefillTest, AnItemShortOfItsOwnMinimumIsPulledFirst) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({2.0F, 0.0F}, "Reed", 5, {colonist});
		const EntityID far = storageHolding({30.0F, 0.0F}, "Stick", 5, {colonist});
		ruledStorageContainer(
			{0.0F, 6.0F},
			{rawMaterials(5), StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 5}}
		);
		ecs::storageChanged(*world);
		ASSERT_TRUE(setsOutToStorage(colonist));
		EXPECT_EQ(getTask(colonist)->chain.source.entity(), far);
	}

	// Two units short, one knows Sticks and the other Reeds: whoever sets out first has both.
	TEST_F(CategoryRefillTest, TwoColonistsDoNotCutDifferentItemsForTheLastUnits) {
		const EntityID container = ruledStorageContainer({0.0F, 6.0F}, {rawMaterials(2)});
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		knowsPlant(first, {-3.0F, 0.0F}, "StickBush");
		knowsPlant(second, {3.0F, 0.0F}, "ReedBed");
		int		   atOnce = 0;
		const auto watch = [&] {
			atOnce = std::max(atOnce, (running(first, "cut_and_carry_in") ? 1 : 0) + (running(second, "cut_and_carry_in") ? 1 : 0));
		};
		for (int frame = 0; frame < 200; ++frame) {
			world->update(0.016F);
			watch();
		}
		ASSERT_EQ(atOnce, 1);
		ASSERT_TRUE(runUntil([&] {
			watch();
			return stored(container, "Stick") + stored(container, "Reed") >= 2;
		}));
		runUntil([&] {
			watch();
			return false;
		}, 400);
		EXPECT_EQ(atOnce, 1);
		EXPECT_TRUE(stored(container, "Stick") == 0 || stored(container, "Reed") == 0);
	}

	// He has the Stones in hand when Sticks from elsewhere meet the total: they go in all the same. While he was on his way
	// nobody else set out for the same shortage.
	TEST_F(CategoryRefillTest, ALoadOnItsWayIsFinishedThoughAnotherItemFillsTheTotal) {
		const EntityID container = ruledStorageContainer({0.0F, 6.0F}, {rawMaterials(5)});
		const EntityID puller = createColonist({0.0F, 0.0F});
		storageHolding({10.0F, 0.0F}, "Stone", 5, {puller});
		ecs::storageChanged(*world);
		ASSERT_TRUE(setsOutToStorage(puller));
		ASSERT_EQ(claimedUnits(puller, ClaimKind::SourceQuantity), 5U);
		const EntityID other = createColonist({0.5F, 0.0F});
		storageHolding({-10.0F, 0.0F}, "Reed", 5, {other});
		knowsPlant(other, {-3.0F, 0.0F}, "StickBush");
		ecs::storageChanged(*world);
		standStill();
		EXPECT_FALSE(running(other, "haul_from_container"));
		EXPECT_FALSE(running(other, "cut_and_carry_in"));
		world->destroyEntity(other);

		ASSERT_TRUE(runUntil([&] { return carried(puller, "Stone") == 5; }));
		addItem(*world->getComponent<Inventory>(container), "Stick", 5);
		ecs::storageChanged(*world);
		ASSERT_TRUE(runUntil([&] { return stored(container, "Stone") == 5; }));
		EXPECT_EQ(carried(puller, "Stone"), 0U);
	}

	TEST_F(CategoryRefillTest, WhatHeHasCutGoesInThoughAnotherItemFillsTheTotal) {
		const EntityID container = ruledStorageContainer({0.0F, 6.0F}, {rawMaterials(5)});
		const EntityID cutter = createColonist({0.0F, 0.0F});
		knowsPlant(cutter, {-3.0F, 0.0F}, "StickBush");
		ASSERT_TRUE(runUntil([&] { return carried(cutter, "Stick") > 0; }));
		addItem(*world->getComponent<Inventory>(container), "Stone", 5);
		ecs::storageChanged(*world);
		ASSERT_TRUE(runUntil([&] { return stored(container, "Stick") > 0; }));
		EXPECT_EQ(carried(cutter, "Stick"), 0U);
	}

	// Eleven of the category with a minimum of ten: two colonists pulling different items for a higher container have one unit
	// to share, and once the one who took it lets go the other gets it.
	TEST_F(CraftFromStorageTest, TwoPullsOfDifferentItemsStopAtTheGiversTotal) {
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		const EntityID giver = storageHolding({0.0F, 10.0F}, "Stone", 6, {first, second});
		addItem(*world->getComponent<Inventory>(giver), "Stick", 5);
		world->getComponent<StorageConfiguration>(giver)->setRule(
			StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
		);
		const EntityID taker = ruledStorageContainer(
			{12.0F, 10.0F},
			{StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High},
			 StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High}}
		);
		for (int frame = 0; frame < 200 && !running(first, "haul_from_container") && !running(second, "haul_from_container"); ++frame) {
			world->update(0.016F);
		}
		decideAll({first, second});
		const auto pulling = [&](EntityID colonist) { return running(colonist, "haul_from_container"); };
		ASSERT_EQ(pulling(first) + pulling(second), 1) << "one unit is spare, of whichever item";
		const EntityID puller = pulling(first) ? first : second;
		const EntityID other = puller == first ? second : first;
		EXPECT_EQ(claimedUnits(puller, ClaimKind::SourceQuantity), 1U);
		const EvaluatedOption* reserved = chainOptionOf(other, "haul_from_container", OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_EQ(reserved->reservedBy, puller);

		// He is gone, and with him his claim: the other, who has been waiting on it, goes at once.
		world->destroyEntity(puller);
		for (int frame = 0; frame < 200 && !pulling(other); ++frame) {
			world->update(0.016F);
		}
		ASSERT_TRUE(pulling(other));
		const auto left = [&] { return stored(giver, "Stone") + stored(giver, "Stick"); };
		uint32_t   fewest = left();
		ASSERT_TRUE(runUntil([&] { return stored(taker, "Stone") + stored(taker, "Stick") > 0; }));
		runUntil([&] {
			fewest = std::min(fewest, left());
			return false;
		}, 300);
		EXPECT_EQ(fewest, 10U);
	}

	// Its Stone and its Stick each stand one above a minimum of their own, and a total of ten lets only one of the two go. He
	// who waits on the other's sets out as soon as the player lifts the total, though neither has any more to spare by itself.
	TEST_F(CraftFromStorageTest, AChangedTotalIsSeenThoughNoItemHasMoreToSpare) {
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		const EntityID giver = storageHolding({0.0F, 10.0F}, "Stone", 6, {first, second});
		addItem(*world->getComponent<Inventory>(giver), "Stick", 5);
		setMinimum(giver, "Stone", 5);
		setMinimum(giver, "Stick", 4);
		const auto keepInAll = [&](uint32_t minimum) {
			world->getComponent<StorageConfiguration>(giver)->setRule(
				StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = minimum}
			);
			ecs::storageChanged(*world);
		};
		keepInAll(10);
		ruledStorageContainer(
			{12.0F, 10.0F},
			{StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High},
			 StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High}}
		);
		const auto pulling = [&] { return running(first, "haul_from_container") + running(second, "haul_from_container"); };
		for (int frame = 0; frame < 200 && pulling() == 0; ++frame) {
			world->update(0.016F);
		}
		decideAll({first, second});
		ASSERT_EQ(pulling(), 1);
		const EntityID other = running(first, "haul_from_container") ? second : first;
		ASSERT_NE(chainOptionOf(other, "haul_from_container", OptionStatus::Reserved), nullptr);

		keepInAll(0);
		EXPECT_TRUE(setsOutToStorage(other));
		EXPECT_EQ(pulling(), 2);
	}

	// A shelf keeps one Axe, of its own rule or its category's, and holds Ana's and a shared one. While somebody is on the way
	// to hers by its id the shared one is all that would be left, so nobody sets out for it. She stays home after all, and it may go.
	TEST_F(CraftFromStorageTest, ASharedAxeStaysWhileSomebodysOwnIsOnItsWayOut) {
		registerItem("Axe", 1, 1.0F, 1, false, assets::ItemCategory::Tool);
		const_cast<assets::AssetDefinition&>(*assets::AssetRegistry::Get().getDefinition("Axe")).itemProperties->stackSize = 1;
		const auto axeRule = [](const char* named, StoragePriority priority, uint32_t minimum) {
			return StorageRule{.defName = named, .category = assets::ItemCategory::Tool, .priority = priority, .minAmount = minimum};
		};
		for (const char* named : {"Axe", "*"}) {
			SCOPED_TRACE(named);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			const EntityID giver = ruledStorageContainer({0.0F, 10.0F}, {axeRule(named, StoragePriority::Medium, 1)});
			remember(colonist, {0.0F, 10.0F}, "StorageContainer", assets::CapabilityType::Storage);
			Inventory& store = *world->getComponent<Inventory>(giver);
			store.items.push_back(stackOf(*world, "Axe"));
			store.items.push_back(stackOf(*world, "Axe"));
			const EntityID ana = world->createEntity();
			const EntityID hers = store.items.front().uniqueItem;
			setOwner(*world, hers, ana);
			Task onTheWay;
			onTheWay.chain.depth = 1;
			onTheWay.instanceId = onTheWay.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
			ASSERT_TRUE(onTheWay.claims.push(Claim::use(hers)));
			const EntityID taker = ruledStorageContainer({12.0F, 10.0F}, {axeRule("Axe", StoragePriority::High, 0)});
			world->addComponent<Task>(ana, onTheWay);
			ecs::storageChanged(*world);

			EXPECT_FALSE(setsOutToStorage(colonist));
			const EvaluatedOption* reserved = chainOptionOf(colonist, "haul_from_container", OptionStatus::Reserved);
			ASSERT_NE(reserved, nullptr);
			EXPECT_EQ(reserved->reservedBy, ana);

			world->removeComponent<Task>(ana);
			EXPECT_TRUE(setsOutToStorage(colonist)) << "hers stays, and is all the shelf has to keep";
			world->destroyEntity(colonist);
			destroyWorldEntity(*world, giver);
			destroyWorldEntity(*world, taker);
		}
	}

	// Goods for another storage container leave the minimum. So do goods whose goal is gone: nothing wants them now.
	TEST_F(CraftFromStorageTest, OnlyGoodsForStorageOrForNothingLeaveTheMinimum) {
		const EntityID	station = makeStation({0.0F, 6.0F}, {{"Stone", 2}}, 1);
		const EntityID	container = storageHolding({3.0F, 0.0F}, "Stone", 5, {});
		const auto&		goals = GoalTaskRegistry::Get();
		ASSERT_TRUE(runUntil([&] {
			return goals.getGoalByDestination(station) != nullptr && goals.getGoalByDestination(container) != nullptr;
		}, 200));
		const uint64_t craft = goals.getGoalByDestination(station)->id;
		EXPECT_FALSE(leavesMinimum(*world, craft));
		EXPECT_TRUE(leavesMinimum(*world, goals.getGoalByDestination(container)->id));
		EXPECT_FALSE(leavesMinimum(*world, 0)) << "a colonist fetching for himself";
		GoalTaskRegistry::Get().removeGoalWithChildren(craft);
		EXPECT_TRUE(leavesMinimum(*world, craft));
	}

	// On a rung that bumps, a craft wants 8 of a storage container's 10 while a pull has 5: short by 3, he takes the pull's
	// share, though its minimum of 5 leaves nothing beyond that share.
	TEST_F(CraftFromStorageTest, ABumpingCraftCountsTheMinimumAsHisToTake) {
		ASSERT_TRUE(loadTuningWith({{R"(<rung name="committed_work"/>)", R"(<rung name="committed_work" bumps="true"/>)"}}));

		const EntityID source = storageHolding({3.0F, 0.0F}, "Stick", 10, {});
		setMinimum(source, "Stick", 5);
		const EntityID higher = ruledStorageContainer(
			{30.0F, 0.0F},
			{StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High}}
		);
		ASSERT_TRUE(runUntil([&] { return GoalTaskRegistry::Get().getGoalByDestination(higher) != nullptr; }, 200));
		const EntityID hauler = createColonist({0.0F, 0.0F});
		remember(hauler, {3.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		ASSERT_TRUE(setsOutToStorage(hauler));
		ASSERT_EQ(claimedUnits(hauler, ClaimKind::SourceQuantity), 5U);

		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stick", 8}}, 1);
		const auto& goals = GoalTaskRegistry::Get();
		const auto	craftOpen = [&] {
			const GoalTask* craft = goals.getGoalByDestination(station);
			return craft != nullptr && !goals.getChildGoals(craft->id).empty();
		};
		for (int frame = 0; frame < 200 && !craftOpen(); ++frame) {
			getTask(hauler)->restartDecisionTimer(); // he keeps the pull rather than take the craft himself
			world->update(0.016F);
		}
		ASSERT_TRUE(craftOpen());
		ASSERT_EQ(claimedUnits(hauler, ClaimKind::SourceQuantity), 5U);
		const EntityID crafter = createColonist({0.0F, 1.0F});
		ai->update(0.016F); // the decision alone: his own next check of the walk ends the bumped pull
		ASSERT_TRUE(running(crafter, "haul_from_container"));
		EXPECT_EQ(claimedUnits(crafter, ClaimKind::SourceQuantity), 8U);
		EXPECT_EQ(getTask(hauler)->bumpedBy, crafter);
	}

	// A storage container short of its minimum, of the highest priority and beside him, waits for a craft far off.
	TEST_F(CraftFromStorageTest, FillingAStorageContainerToItsMinimumNeverGoesBeforeACraft) {
		const EntityID station = makeStation({0.0F, 40.0F}, {{"Stone", 2}}, 1);
		const EntityID container = storageHolding({2.0F, 0.0F}, "Stick", 0, {}, StoragePriority::Critical);
		world->getComponent<StorageConfiguration>(container)->setRule(StorageRule{
			.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Critical, .minAmount = 5
		});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		makePile({0.0F, 30.0F}, stoneId, 2);
		remember(colonist, {0.0F, 30.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(colonist), "haul_from_pile");
		// Everything the stocking takes turns up as he sets out for the stones.
		makePile({1.0F, 0.0F}, stickId, 5);
		remember(colonist, {1.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		remember(colonist, {2.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		decide(colonist);
		const auto& options = world->getComponent<DecisionTrace>(colonist)->options;
		ASSERT_TRUE(std::ranges::any_of(options, [](const EvaluatedOption& option) {
			return option.belowMinimumBonus > 0.0F && option.storagePriorityBias == 3 * assets::PriorityConfig::Get().getStoragePriorityWeight();
		}));
		ASSERT_TRUE(runUntil([&] { return crafted(station) || stored(container, "Stick") > 0 || carried(colonist, "Stick") > 0; }));
		EXPECT_TRUE(crafted(station)) << "he stocked the storage container first";
		EXPECT_TRUE(runUntil([&] { return stored(container, "Stick") == 5; })) << "and he fills it after";
	}

	TEST_F(CraftFromStorageTest, AStorageContainerRemovedOnTheWayReleasesTheFetch) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 2}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stone", 5, {colonist});
		ASSERT_TRUE(setsOutToStorage(colonist));
		destroyWorldEntity(*world, container);
		EXPECT_FALSE(runUntil([&] { return crafted(station); }, 300));
		EXPECT_FALSE(hauling(colonist));
		EXPECT_FALSE(claimOf(*getTask(colonist), ClaimKind::SourceQuantity).has_value());
		EXPECT_EQ(carried(colonist, "Stone"), 0U);

		makePile({-3.0F, 0.0F}, stoneId, 2);
		remember(colonist, {-3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		EXPECT_TRUE(runUntil([&] { return crafted(station); })) << "and he takes the material when more turns up";
	}

	TEST_F(CraftFromStorageTest, GoodsTakenOutOnTheWayAreMadeUpFromElsewhere) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 3}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID near = storageHolding({3.0F, 0.0F}, "Stone", 5, {colonist});
		const EntityID far = storageHolding({-9.0F, 0.0F}, "Stone", 5, {colonist});
		ASSERT_TRUE(setsOutToStorage(colonist));
		ASSERT_EQ(getTask(colonist)->chain.source.entity(), near);
		takeOut(near, "Stone", 4);
		ASSERT_TRUE(runUntil([&] { return carried(colonist, "Stone") > 0; }));
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::Inbound), 1U) << "his claims follow what he lifted";
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::InFlight), 1U);
		ASSERT_TRUE(runUntil([&] { return crafted(station); }));
		EXPECT_EQ(stored(near, "Stone"), 0U);
		EXPECT_EQ(stored(far, "Stone"), 3U) << "the two that were gone";
		EXPECT_EQ(carried(colonist, "Stone"), 0U);
	}

	TEST_F(CraftFromStorageTest, AMinimumRaisedOnTheWayOrDuringTheWithdrawHoldsNothingBack) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 4}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stone", 5, {colonist});
		ASSERT_TRUE(setsOutToStorage(colonist));
		setMinimum(container, "Stone", 4);
		ASSERT_TRUE(runUntil([&] { return withdrawing(colonist, container); }));
		setMinimum(container, "Stone", 5);
		ASSERT_TRUE(runUntil([&] { return !withdrawing(colonist, container); }));
		EXPECT_EQ(carried(colonist, "Stone"), 4U) << "the whole of what the craft needs";
		ASSERT_TRUE(runUntil([&] { return crafted(station); }));
	}

	TEST_F(CraftFromStorageTest, AFetchWithNothingLeftToTakeEndsOnceAndClaimsNothing) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 4}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stone", 5, {colonist});
		ASSERT_TRUE(setsOutToStorage(colonist));
		const uint64_t root = getTask(colonist)->chain.goal.rootGoalId;
		// He has arrived, and has not yet begun to take.
		getTask(colonist)->state = TaskState::Arrived;
		takeOut(container, "Stone", 5);
		EXPECT_FALSE(runUntil([&] { return withdrawing(colonist, container) || hauling(colonist); }, 300));
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::SourceQuantity), 0U);
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 0U);
		EXPECT_FALSE(crafted(station));
	}

	// The second of two withdraws lifts nothing: he walks in what the first gave, still claimed.
	TEST_F(CraftFromStorageTest, AWithdrawThatLiftsNothingKeepsWhatHeCarries) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 4}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "Stone", 2, {colonist});
		const EntityID second = storageHolding({-9.0F, 0.0F}, "Stone", 2, {colonist});
		ASSERT_TRUE(runUntil([&] { return withdrawing(colonist, second); }));
		ASSERT_EQ(carried(colonist, "Stone"), 2U);
		takeOut(second, "Stone", 2);
		ASSERT_TRUE(runUntil([&] { return !withdrawing(colonist, second); }));
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::Inbound), 2U);
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::InFlight), 2U);
		ASSERT_TRUE(runUntil([&] { return stored(station, "Stone") == 2; }));
		EXPECT_FALSE(runUntil([&] { return hauling(colonist); }, 300));
	}

	TEST_F(CraftFromStorageTest, ABushBesideHimIsCutBeforeSticksStoredFarOffAreFetched) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stick", 2}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({25.0F, 0.0F}, "Stick", 2, {colonist});
		remember(colonist, {0.0F, 1.0F}, "StickBush", assets::CapabilityType::Harvestable);
		EXPECT_EQ(setsOutOn(colonist), "cut_and_carry_in");
		ASSERT_TRUE(runUntil([&] { return crafted(station); }));
		EXPECT_EQ(stored(container, "Stick"), 2U);
	}

	// The bush costs 186 game seconds; the box 197, of which the withdraw's 30 are 24.
	TEST_F(CraftFromStorageTest, TheWithdrawsTimeCountsBesideTheWalk) {
		makeStation({0.0F, 6.0F}, {{"Stick", 2}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({2.0F, 3.0F}, "Stick", 2, {colonist});
		remember(colonist, {0.0F, 1.0F}, "StickBush", assets::CapabilityType::Harvestable);
		EXPECT_EQ(setsOutOn(colonist), "cut_and_carry_in") << "the withdraw was priced as if it took no time";
	}

	// What a storage container lacks of its minimum is one need, cut or fetched: the bush costs 290 game seconds a stick, and
	// the far pile 489, not the 123 it would were its walk spread over all the container has room for. Goods past the
	// minimum are still hauled in: from the near pile, at 136, he takes all ten.
	TEST_F(CraftFromStorageTest, AMinimumIsWeighedAsOneNeedWhicheverWayItIsMet) {
		registerHarvestable("SlowStickBush", "Stick", 2, 3, /*durability=*/100.0F);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		ruledStorageContainer({0.0F, 6.0F}, {StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 4}});
		remember(colonist, {0.0F, 6.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(colonist, {0.0F, 1.0F}, "SlowStickBush", assets::CapabilityType::Harvestable);
		const auto pileOfTen = [&](glm::vec2 at) {
			makePile(at, stickId, 10);
			remember(colonist, at, "Stick", assets::CapabilityType::Carryable);
		};
		pileOfTen({-40.0F, 0.0F});
		ASSERT_EQ(setsOutOn(colonist), "cut_and_carry_in") << "walked past the bush for a pile bigger than the need";
		pileOfTen({-10.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::SourceQuantity), 10U);
	}

	// Each one's promise lowers the shortfall the other's trip is weighed for. Weighed for less than he has promised, the
	// first turns to the lone Stick, the second then to the pile of five, and so on at every decision. The second's own pick
	// is weighed for all the room, the first having covered the minimum: for five units the pile at (30, 30) would win.
	TEST_F(CraftFromStorageTest, TwoColonistsFillingOneMinimumKeepTheTripsTheySetOutOn) {
		ASSERT_TRUE(stockFromAnywhere());
		const EntityID first = createColonist({-18.0F, 9.0F});
		const EntityID second = createColonist({-3.0F, -13.0F});
		ruledStorageContainer(
			{-19.0F, 11.0F},
			{StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 5, .maxAmount = 16}}
		);
		const auto rememberStick = [&](glm::vec2 at) {
			for (const EntityID colonist : {first, second}) {
				remember(colonist, at, "Stick", assets::CapabilityType::Carryable);
			}
		};
		const auto pileOf = [&](uint32_t units, glm::vec2 at) {
			makePile(at, stickId, units);
			rememberStick(at);
		};
		remember(first, {-19.0F, 11.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(second, {-19.0F, 11.0F}, "StorageContainer", assets::CapabilityType::Storage);
		pileOf(5, {-57.0F, -15.0F});
		pileOf(4, {30.0F, -42.0F});
		pileOf(4, {30.0F, 30.0F});
		rememberStick({-47.0F, 12.0F});
		ASSERT_EQ(setsOutOn(first), "haul_from_pile");
		ASSERT_EQ(setsOutOn(second), "haul_from_pile");
		for (int decision = 0; decision < 40; ++decision) {
			EXPECT_EQ(getTask(first)->chain.source.position, fromLanding(-57.0F, -15.0F)) << "decision " << decision;
			EXPECT_EQ(getTask(second)->chain.source.position, fromLanding(30.0F, -42.0F)) << "decision " << decision;
			decide(decision % 2 == 0 ? first : second);
		}
		// What he has promised holds him to no source: a pile close by still turns him.
		pileOf(5, {-24.0F, 11.0F});
		decide(first);
		EXPECT_EQ(getTask(first)->chain.source.position, fromLanding(-24.0F, 11.0F));
	}

	// A cut goes for the minimum alone, so with another bringing most of it the cut he is on is asked for one unit. It is
	// weighed for the three it promised, as the pile beside it is.
	TEST_F(CraftFromStorageTest, ACutHeIsOnIsWeighedForWhatItPromised) {
		registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
		const EntityID cutter = createColonist({0.0F, 0.0F});
		ruledStorageContainer(
			{0.0F, 0.0F}, {StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 5, .maxAmount = 30}}
		);
		remember(cutter, {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(cutter, {10.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
		makePile({-14.0F, 0.0F}, stoneId, 3);
		remember(cutter, {-14.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(cutter), "cut_and_carry_in");
		ASSERT_EQ(claimedUnits(cutter, ClaimKind::InFlight), 3U);
		const EntityID hauler = createColonist({0.0F, 60.0F});
		remember(hauler, {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		makePile({0.0F, 61.0F}, stoneId, 4);
		remember(hauler, {0.0F, 61.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(hauler), "haul_from_pile");
		ASSERT_EQ(claimedUnits(hauler, ClaimKind::InFlight), 4U);
		decide(cutter);
		EXPECT_TRUE(running(cutter, "cut_and_carry_in"));
	}

	// A pull from another storage container promises as a pile's haul does: with another colonist bringing four of the five,
	// he keeps on for the box of five and does not turn to the nearer box of one.
	TEST_F(CraftFromStorageTest, APullHeIsOnIsWeighedForWhatItPromised) {
		const EntityID puller = createColonist({0.0F, 0.0F});
		const EntityID stocked = storageHolding({0.0F, 0.0F}, "Stick", 0, {puller}, StoragePriority::High);
		setMinimum(stocked, "Stick", 5);
		const EntityID five = storageHolding({30.0F, 0.0F}, "Stick", 5, {puller}, StoragePriority::Low);
		storageHolding({-20.0F, 0.0F}, "Stick", 1, {puller}, StoragePriority::Low);
		ASSERT_EQ(setsOutOn(puller), "haul_from_container");
		ASSERT_EQ(getTask(puller)->chain.source.entity(), five);
		const EntityID hauler = createColonist({0.0F, 8.0F});
		makePile({0.0F, 8.0F}, stickId, 4);
		remember(hauler, {0.0F, 8.0F}, "Stick", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(hauler), "haul_from_pile");
		ASSERT_EQ(claimedUnits(hauler, ClaimKind::InFlight), 4U);
		decide(puller);
		ASSERT_TRUE(running(puller, "haul_from_container"));
		EXPECT_EQ(getTask(puller)->chain.source.entity(), five);
	}

	// A Low storage container short of three, beside a High one that takes Stone by its category's rule, as a Storage Box does
	// until the player changes it: the rest of the Stone goes to the High one, lying loose or in his hands.
	TEST_F(CraftFromStorageTest, WhatLiesPastAMinimumGoesToAHigherContainerThatTakesTheCategory) {
		for (const bool inHand : {false, true}) {
			SCOPED_TRACE(inHand ? "in his hands" : "lying loose");
			const EntityID colonist = createColonist({0.0F, 0.0F});
			const auto	   box = [&](glm::vec2 at, const char* item, StoragePriority priority, uint32_t minimum) {
				  const EntityID made = ruledStorageContainer(
					  at, {StorageRule{.defName = item, .category = assets::ItemCategory::RawMaterial, .priority = priority, .minAmount = minimum}}
				  );
				  remember(colonist, at, "StorageContainer", assets::CapabilityType::Storage);
				  return made;
			};
			const EntityID low = box({4.0F, 0.0F}, "Stone", StoragePriority::Low, 3);
			const EntityID high = box({0.0F, 10.0F}, "*", StoragePriority::High, 0);
			if (inHand) {
				addItem(*world->getComponent<Inventory>(colonist), "Stone", 40);
			} else {
				makePile({2.0F, 2.0F}, stoneId, 40);
				remember(colonist, {2.0F, 2.0F}, "Stone", assets::CapabilityType::Carryable);
			}
			for (int frame = 0; frame < 2000 && stored(low, "Stone") + stored(high, "Stone") < 40U; ++frame) {
				world->update(0.016F);
				arriveEveryone();
			}
			EXPECT_EQ(stored(low, "Stone"), 3U);
			EXPECT_EQ(stored(high, "Stone"), 37U);
			world->destroyEntity(colonist);
			destroyWorldEntity(*world, low);
			destroyWorldEntity(*world, high);
		}
	}

	// A category rule pulls nothing out of storage, so beside a higher container that has only that, a refill out of storage
	// is a full load: two drawn at a time costs no trip each.
	TEST_F(CraftFromStorageTest, ARefillOutOfStorageIsAFullLoadBesideAHigherContainerThatTakesTheCategory) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID bench = storageHolding({4.0F, 0.0F}, "Stone", 10, {colonist}, StoragePriority::Low);
		setMinimum(bench, "Stone", 12);
		storageHolding({24.0F, 0.0F}, "Stone", 80, {colonist}, StoragePriority::Low);
		ruledStorageContainer({10.0F, 0.0F}, storageBoxRules(StoragePriority::High));
		remember(colonist, {10.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		ASSERT_EQ(setsOutOn(colonist), "haul_from_container");
		EXPECT_GT(getTask(colonist)->chain.goal.quantity, 12U);
	}

	// Stone in somebody's own container may go to the category's box too, which gives that no claim on what shared storage holds.
	TEST_F(CraftFromStorageTest, ARefillStaysAFullLoadWhileSomebodysOwnContainerIsEmptied) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID bench = storageHolding({4.0F, 0.0F}, "Stone", 10, {colonist}, StoragePriority::Low);
		setMinimum(bench, "Stone", 12);
		const EntityID shared = storageHolding({24.0F, 0.0F}, "Stone", 80, {colonist}, StoragePriority::Low);
		ruledStorageContainer({10.0F, 0.0F}, storageBoxRules(StoragePriority::High));
		remember(colonist, {10.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		const EntityID owner = createColonist({300.0F, 0.0F});
		world->addComponent<PlayerControlled>(owner);
		setOwner(*world, storageHolding({300.0F, 0.0F}, "Stone", 1, {colonist}), owner);
		ASSERT_EQ(setsOutOn(colonist), "haul_from_container");
		ASSERT_EQ(getTask(colonist)->chain.source.entity(), shared);
		EXPECT_GT(getTask(colonist)->chain.goal.quantity, 12U);
	}

	// He sets out for a full load from a storage container of the short one's own level, and others fill a higher one beside
	// him. He turns to it, and takes the shortage alone; that much he goes on for, past other work, though others then cover it.
	TEST_F(CraftFromStorageTest, ARefillThatTurnsToAHigherContainerTakesTheShortageAlone) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID low = storageHolding({0.0F, 4.0F}, "Stick", 0, {colonist}, StoragePriority::Low);
		setMinimum(low, "Stick", 3);
		const EntityID equal = storageHolding({40.0F, 0.0F}, "Stick", 40, {colonist}, StoragePriority::Low);
		const EntityID high = storageHolding({5.0F, 0.0F}, "Stick", 0, {colonist}, StoragePriority::High);
		makePile({0.0F, 1.0F}, stoneId, 5);
		remember(colonist, {0.0F, 1.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(colonist), "haul_from_container");
		ASSERT_EQ(getTask(colonist)->chain.source.entity(), equal);
		ASSERT_EQ(claimedUnits(colonist, ClaimKind::SourceQuantity), 40U);
		addItem(*world->getComponent<Inventory>(high), "Stick", 40);
		ecs::storageChanged(*world);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		EXPECT_EQ(getTask(colonist)->chain.source.entity(), high);
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::SourceQuantity), 3U);
		addItem(*world->getComponent<Inventory>(low), "Stick", 3);
		ecs::storageChanged(*world);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		EXPECT_EQ(getTask(colonist)->chain.source.entity(), high);
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::SourceQuantity), 3U);
	}

	// The same with the shortage covered before he has turned: the higher one can give him nothing, so he goes on for the full
	// load he set out for.
	TEST_F(CraftFromStorageTest, ARefillKeepsItsSourceWhileAHigherOneCanGiveItNothing) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID low = storageHolding({0.0F, 4.0F}, "Stick", 0, {colonist}, StoragePriority::Low);
		setMinimum(low, "Stick", 3);
		const EntityID equal = storageHolding({40.0F, 0.0F}, "Stick", 40, {colonist}, StoragePriority::Low);
		const EntityID high = storageHolding({5.0F, 0.0F}, "Stick", 0, {colonist}, StoragePriority::High);
		makePile({0.0F, 1.0F}, stoneId, 5);
		remember(colonist, {0.0F, 1.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(colonist), "haul_from_container");
		ASSERT_EQ(getTask(colonist)->chain.source.entity(), equal);
		addItem(*world->getComponent<Inventory>(high), "Stick", 40);
		addItem(*world->getComponent<Inventory>(low), "Stick", 3);
		ecs::storageChanged(*world);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		EXPECT_EQ(getTask(colonist)->chain.source.entity(), equal);
		EXPECT_EQ(claimedUnits(colonist, ClaimKind::SourceQuantity), 40U);
	}

	// Out and back to the source he is on is 60 m, 50 with the margin off it: one 25.5 m the other way holds him, one 24.5 m
	// turns him.
	TEST_F(CraftFromStorageTest, APileOrAStorageContainerHoldsByTheInProgressMargin) {
		for (const bool isStored : {false, true}) {
			for (const float other : {25.5F, 24.5F}) {
				SCOPED_TRACE(::testing::Message() << (isStored ? "in storage" : "lying loose") << ", the other at " << other);
				const EntityID		  colonist = createColonist({0.0F, 0.0F});
				std::vector<EntityID> made{storageHolding({0.0F, 0.0F}, "Stick", 0, {colonist}, StoragePriority::Low)};
				setMinimum(made.front(), "Stick", 5);
				const auto fiveSticks = [&](glm::vec2 at) {
					if (isStored) {
						made.push_back(storageHolding(at, "Stick", 5, {colonist}, StoragePriority::Low));
						return;
					}
					made.push_back(makePile(at, stickId, 5));
					remember(colonist, at, "Stick", assets::CapabilityType::Carryable);
				};
				const char* chain = isStored ? "haul_from_container" : "haul_from_pile";
				fiveSticks({30.0F, 0.0F});
				ASSERT_EQ(setsOutOn(colonist), chain);
				fiveSticks({-other, 0.0F});
				for (int frame = 0; frame < 200; ++frame) {
					world->update(0.016F);
				}
				decide(colonist);
				ASSERT_TRUE(running(colonist, chain));
				EXPECT_EQ(getTask(colonist)->chain.source.position, other < 25.0F ? fromLanding(-other, 0.0F) : fromLanding(30.0F, 0.0F));
				world->destroyEntity(colonist);
				for (const EntityID each : made) {
					destroyWorldEntity(*world, each);
				}
			}
		}
	}

	// Another's haul covers the whole shortage while he walks to the near box of five. Weighed for all the room there is, the
	// far box of sixty would turn him, and the other's trip would be weighed afresh in its turn.
	TEST_F(CraftFromStorageTest, APullHeIsOnKeepsItsSourceWhenAnotherCoversTheWholeShortage) {
		const EntityID puller = createColonist({0.0F, 0.0F});
		const EntityID stocked = storageHolding({0.0F, 0.0F}, "Stick", 0, {puller}, StoragePriority::High);
		setMinimum(stocked, "Stick", 5);
		const EntityID five = storageHolding({20.0F, 0.0F}, "Stick", 5, {puller}, StoragePriority::Low);
		storageHolding({-30.0F, 0.0F}, "Stick", 60, {puller}, StoragePriority::Low);
		ASSERT_EQ(setsOutOn(puller), "haul_from_container");
		ASSERT_EQ(getTask(puller)->chain.source.entity(), five);
		const EntityID hauler = createColonist({0.0F, 8.0F});
		makePile({0.0F, 8.0F}, stickId, 5);
		remember(hauler, {0.0F, 8.0F}, "Stick", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(hauler), "haul_from_pile");
		ASSERT_EQ(claimedUnits(hauler, ClaimKind::InFlight), 5U);
		decide(puller);
		ASSERT_TRUE(running(puller, "haul_from_container"));
		EXPECT_EQ(getTask(puller)->chain.source.entity(), five);
	}

	// With the minimum covered he goes for the pile, for all the room there is. A minimum one unit short again wants one from
	// the rock beside him, which is no reason to give up eight: the cut is weighed for the one, not for the pile's eight.
	TEST_F(CraftFromStorageTest, ACutForOneUnitDoesNotTurnHimFromAPileThatPromisedEight) {
		registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = ruledStorageContainer({0.0F, 0.0F}, storageBoxRules());
		remember(colonist, {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(colonist, {1.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
		makePile({-14.0F, 0.0F}, stoneId, 8);
		remember(colonist, {-14.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(colonist), "haul_from_pile");
		ASSERT_EQ(claimedUnits(colonist, ClaimKind::InFlight), 8U);
		setMinimum(container, "Stone", 1);
		const auto cutOffered = [&] { return chainOptionOf(colonist, "cut_and_carry_in", OptionStatus::Available) != nullptr; };
		for (int frame = 0; frame < 200 && !cutOffered() && running(colonist, "haul_from_pile"); ++frame) {
			world->update(0.016F);
		}
		EXPECT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_TRUE(cutOffered());
	}

	// A pull toward another storage container is no leg of a gathering, so it is not weighed against a cut as a craft's fetch
	// is: the nearer bush stocks the container's minimum first.
	TEST_F(CraftFromStorageTest, APullBetweenStorageContainersIsNotWeighedAgainstACut) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID stocked = storageHolding({0.0F, 6.0F}, "Stick", 0, {colonist}, StoragePriority::High);
		setMinimum(stocked, "Stick", 2);
		const EntityID source = storageHolding({20.0F, 0.0F}, "Stick", 2, {colonist}, StoragePriority::Low);
		remember(colonist, {0.0F, 1.0F}, "StickBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_carry_in") || running(colonist, "haul_from_container"); }));
		EXPECT_TRUE(running(colonist, "cut_and_carry_in"));
		EXPECT_EQ(stored(source, "Stick"), 2U);
	}

	TEST_F(CraftFromStorageTest, TheLastStoredGoodsKeepTheirHaulWhileHeCarriesThemIn) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 3}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "Stone", 3, {colonist});
		expectHaulServedBy(colonist, "Stone", 3, station, GoalStatus::Available, 1);
	}

	TEST_F(CraftFromStorageTest, SticksFromTwoStorageContainersComeInOneTrip) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stick", 4}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "Stick", 2, {colonist});
		storageHolding({-3.0F, 0.0F}, "Stick", 2, {colonist});
		ASSERT_TRUE(runUntil([&] { return stored(station, "Stick") > 0; }));
		EXPECT_EQ(stored(station, "Stick"), 4U);
	}

	// Hunger interrupts the walk to the station: he eats, and carries the same goods in, the storage container never
	// getting them back.
	TEST_F(CraftFromStorageTest, AFetchInterruptedByANeedResumesWithTheGoods) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 3}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stone", 5, {colonist});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		ASSERT_TRUE(runUntil([&] { return carried(colonist, "Stone") == 3; }));
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		ASSERT_EQ(getTask(colonist)->load.size(), 1U);
		ASSERT_TRUE(runUntil([&] { return crafted(station); }));
		EXPECT_EQ(stored(container, "Stone"), 2U);
		EXPECT_EQ(carried(colonist, "Stone"), 0U);
	}

	// The job is cancelled while its stones are in his hands: they go back to storage, with none lost.
	TEST_F(CraftFromStorageTest, GoodsFetchedForACancelledJobGoBackToStorage) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 3}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stone", 5, {colonist});
		ASSERT_TRUE(runUntil([&] { return carried(colonist, "Stone") == 3; }));
		world->getComponent<WorkQueue>(station)->removeJob("Recipe_Flow");
		ASSERT_TRUE(runUntil([&] { return stored(container, "Stone") == 5; }));
		EXPECT_EQ(carried(colonist, "Stone") + stored(station, "Stone"), 0U);
	}

	/// A hauler stocking stones one at a time, beside a bench's box kept at ten Wood out of a far store of 60.
	class RefillFirstTest : public CraftFromStorageTest {
	  protected:
		EntityID stoneBox = kInvalidEntity;
		EntityID benchBox = kInvalidEntity;
		EntityID woodStore = kInvalidEntity;

		EntityID boxFor(glm::vec2 at, const char* item, uint32_t held, uint32_t minimum = 0) {
			const EntityID box = ruledStorageContainer(
				at, {StorageRule{.defName = item, .category = assets::ItemCategory::RawMaterial, .minAmount = minimum}}
			);
			addItem(*world->getComponent<Inventory>(box), item, held);
			return box;
		}

		void makeBoxes() {
			stoneBox = boxFor({0.0F, 10.0F}, "Stone", 0);
			benchBox = boxFor({10.0F, 0.0F}, "Wood", 10, 10);
			woodStore = boxFor({30.0F, 0.0F}, "Wood", 60);
		}

		EntityID createHauler(glm::vec2 at) {
			const EntityID hauler = createColonist(at);
			for (const glm::vec2 box : {glm::vec2{0.0F, 10.0F}, glm::vec2{10.0F, 0.0F}, glm::vec2{30.0F, 0.0F}}) {
				remember(hauler, box, "StorageContainer", assets::CapabilityType::Storage);
			}
			return hauler;
		}

		/// `count` lone stones a metre apart along `row`, which `hauler` has seen.
		void scatterStones(EntityID hauler, float row, int count) {
			for (int stone = 0; stone < count; ++stone) {
				const glm::vec2 at{-2.0F - static_cast<float>(stone), row};
				makePile(at, stoneId, 1);
				remember(hauler, at, "Stone", assets::CapabilityType::Carryable);
			}
		}

		/// `count` piles of two Wood a metre apart, which every one of `haulers` has seen.
		void scatterWood(std::span<const EntityID> haulers, int count) {
			for (int pile = 0; pile < count; ++pile) {
				const glm::vec2 at{-2.0F - static_cast<float>(pile), 0.0F};
				makePile(at, woodId, 2);
				for (const EntityID hauler : haulers) {
					remember(hauler, at, "Wood", assets::CapabilityType::Carryable);
				}
			}
		}

		[[nodiscard]] bool goesForAnother(EntityID hauler, const char* item) {
			return running(hauler, "haul_from_pile") && carried(hauler, item) > 0 && !getTask(hauler)->chain.goodsTaken;
		}

		[[nodiscard]] bool bringsIn(EntityID hauler) { return getTask(hauler)->deliveryChosen && onWorkDelivery(*getTask(hauler)); }

		/// Run frames until each of `haulers` has lifted `units` of `item`, one who has standing where he lifted it.
		[[nodiscard]] bool lift(std::span<const EntityID> haulers, const char* item, uint32_t units = 1) {
			const auto lifted = [&](EntityID hauler) { return carried(hauler, item) >= units; };
			for (int frame = 0; frame < 6000 && !std::ranges::all_of(haulers, lifted); ++frame) {
				for (const EntityID hauler : haulers) {
					Task& task = *getTask(hauler);
					if (task.state == TaskState::Moving && !lifted(hauler)) {
						ecs::setPosition(*world, hauler, task.targetPosition);
						task.state = TaskState::Arrived;
					}
				}
				world->update(0.016F);
			}
			return std::ranges::all_of(haulers, lifted);
		}

		/// Nobody arrives anywhere until the goal systems have polled and everybody has decided since.
		void letEverybodyDecide() {
			for (int frame = 0; frame < 150; ++frame) {
				world->update(0.016F);
			}
		}

		/// The world as the test began.
		void startOver() {
			TearDown();
			shippedChains = {};
			SetUp();
		}
	};

	// With one stone in hand and more in sight, or none, the box falls short: he takes no other, brings the one in, and only
	// then goes for the Wood.
	TEST_F(RefillFirstTest, AHaulerWithGoodsInHandDeliversThemAndRefills) {
		for (const int stones : {5, 1}) {
			SCOPED_TRACE(stones);
			startOver();
			makeBoxes();
			const EntityID hauler = createHauler({0.0F, 0.0F});
			scatterStones(hauler, 0.0F, stones);
			ASSERT_TRUE(lift(std::array{hauler}, "Stone"));
			takeOut(benchBox, "Wood", 3);
			letEverybodyDecide();
			EXPECT_TRUE(bringsIn(hauler));
			uint32_t mostStones = 0;
			uint32_t broughtBeforeWood = 0;
			ASSERT_TRUE(runUntil([&] {
				mostStones = std::max(mostStones, carried(hauler, "Stone"));
				broughtBeforeWood = carried(hauler, "Wood") == 0 && stored(benchBox, "Wood") == 7 ? stored(stoneBox, "Stone") : broughtBeforeWood;
				return stored(benchBox, "Wood") >= 10;
			}));
			EXPECT_EQ(mostStones, 1U) << "he picked up another";
			EXPECT_EQ(broughtBeforeWood, 1U) << "he went for the Wood with the stone still on him";
			EXPECT_TRUE(runUntil([&] { return stored(stoneBox, "Stone") == static_cast<uint32_t>(stones); })) << "and the rest come in after";
		}
	}

	// A trip that fills a minimum itself still takes all he can add to it, another box short beside it or not.
	TEST_F(RefillFirstTest, ATripFillingAMinimumStillTakesAFullLoad) {
		makeBoxes();
		setMinimum(stoneBox, "Stone", 5);
		const EntityID hauler = createHauler({0.0F, 0.0F});
		scatterStones(hauler, 0.0F, 5);
		ASSERT_TRUE(lift(std::array{hauler}, "Stone"));
		takeOut(benchBox, "Wood", 3);
		letEverybodyDecide();
		EXPECT_TRUE(goesForAnother(hauler, "Stone"));
		ASSERT_TRUE(runUntil([&] { return stored(stoneBox, "Stone") > 0; }));
		EXPECT_EQ(stored(stoneBox, "Stone"), 5U);
	}

	// What he gathers for a craft is not stocking: he brings all four it needs in one trip.
	TEST_F(RefillFirstTest, GatheringForACraftGoesOnBesideAShortBox) {
		makeBoxes();
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stone", 4}}, 1);
		const EntityID hauler = createHauler({0.0F, 0.0F});
		scatterStones(hauler, 0.0F, 4);
		ASSERT_TRUE(lift(std::array{hauler}, "Stone"));
		takeOut(benchBox, "Wood", 3);
		letEverybodyDecide();
		EXPECT_TRUE(goesForAnother(hauler, "Stone"));
		ASSERT_TRUE(runUntil([&] { return stored(station, "Stone") > 0; }));
		EXPECT_EQ(stored(station, "Stone"), 4U);
	}

	// Only a bush is known for what the box lacks. He turns for it when he may cut, and goes on with his trip when he may not.
	TEST_F(RefillFirstTest, ABoxHeMayNotFillDoesNotEndHisTrip) {
		for (const bool mayCut : {true, false}) {
			SCOPED_TRACE(mayCut ? "he may cut" : "he may not cut");
			startOver();
			makeBoxes();
			const EntityID stickBox = boxFor({10.0F, 5.0F}, "Stick", 4, 4);
			const EntityID hauler = createHauler({0.0F, 0.0F});
			remember(hauler, {3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
			if (!mayCut) {
				const auto& rows = ecs::testing::shippedEntries().workRows;
				setWorkPriority(*world, rows, hauler, ecs::testing::shippedEntries().findWorkRow("gathering"), kWorkForbidden);
			}
			scatterStones(hauler, 0.0F, 5);
			ASSERT_TRUE(lift(std::array{hauler}, "Stone"));
			takeOut(stickBox, "Stick", 2);
			letEverybodyDecide();
			EXPECT_EQ(bringsIn(hauler), mayCut);
			ASSERT_TRUE(runUntil([&] { return stored(stoneBox, "Stone") > 0; }));
			EXPECT_EQ(stored(stoneBox, "Stone"), mayCut ? 1U : 5U);
		}
	}

	// Another sets out for the Wood as he turns, and gives it up again: he goes on with the delivery he chose throughout.
	TEST_F(RefillFirstTest, AShortageTakenUpAndLetGoDoesNotTurnHimBack) {
		makeBoxes();
		const EntityID hauler = createHauler({0.0F, 0.0F});
		scatterStones(hauler, 0.0F, 5);
		ASSERT_TRUE(lift(std::array{hauler}, "Stone"));
		takeOut(benchBox, "Wood", 3);
		letEverybodyDecide();
		ASSERT_TRUE(bringsIn(hauler));
		const uint64_t delivery = getTask(hauler)->instanceId;
		const EntityID other = createHauler({30.0F, 1.0F});
		for (int round = 0; round < 4; ++round) {
			decide(other);
			ASSERT_TRUE(running(other, "haul_from_container"));
			decide(hauler);
			EXPECT_EQ(getTask(hauler)->instanceId, delivery) << "round " << round;
			ai->enterControl(other);
			decide(hauler);
			EXPECT_EQ(getTask(hauler)->instanceId, delivery) << "round " << round;
			ai->releaseControl(other);
		}
	}

	// Seven Wood is one load: one of the two brings his stone in and goes for it, and the other goes on with his trip, at every
	// decision and once the Wood is on its way. Thirty short is more than one brings, so both turn.
	TEST_F(RefillFirstTest, OnlyAsManyTripsAreCutShortAsTheShortageTakes) {
		for (const bool oneCoversIt : {true, false}) {
			SCOPED_TRACE(oneCoversIt ? "one load" : "more than one load");
			startOver();
			makeBoxes();
			const std::array<EntityID, 2> haulers{createHauler({0.0F, 0.0F}), createHauler({0.0F, 1.0F})};
			scatterStones(haulers[0], 0.0F, 5);
			scatterStones(haulers[1], 1.0F, 5);
			ASSERT_TRUE(lift(haulers, "Stone"));
			if (oneCoversIt) {
				takeOut(benchBox, "Wood", 7);
			} else {
				setMinimum(benchBox, "Wood", 40);
			}
			for (int poll = 0; poll < 3; ++poll) {
				letEverybodyDecide();
				EXPECT_EQ(std::ranges::count_if(haulers, [&](EntityID hauler) { return bringsIn(hauler); }), oneCoversIt ? 1 : 2);
				EXPECT_EQ(std::ranges::count_if(haulers, [&](EntityID hauler) { return goesForAnother(hauler, "Stone"); }), oneCoversIt ? 1 : 0);
			}
			if (!oneCoversIt) {
				continue;
			}
			const EntityID goesOn = bringsIn(haulers[0]) ? haulers[1] : haulers[0];
			uint32_t	   most = 0;
			ASSERT_TRUE(runUntil([&] {
				most = std::max(most, carried(goesOn, "Stone"));
				return stored(benchBox, "Wood") >= 10;
			}));
			EXPECT_EQ(most, 5U) << "the other's trip was cut short too";
		}
	}

	// An armful leaves no hand for the box's Log, and is all that stands in the way of it: he brings the armful in as it is, and
	// goes for the Log next, whether it is stored, lies loose, or is still to be cut.
	TEST_F(RefillFirstTest, AnArmfulInTheWayOfTheRefillIsBroughtInFirst) {
		enum class Source : uint8_t { Container, Pile, Cut };
		for (const Source source : {Source::Container, Source::Pile, Source::Cut}) {
			SCOPED_TRACE(static_cast<int>(source));
			startOver();
			registerItem("Log", 2, 2.5F);
			const uint32_t logId = assets::AssetRegistry::Get().getDefNameId("Log");
			const EntityID woodBox = boxFor({0.0F, 10.0F}, "Wood", 0);
			const EntityID logBox = boxFor({10.0F, 0.0F}, "Log", 5, 5);
			const EntityID hauler = createHauler({0.0F, 0.0F});
			scatterWood(std::array{hauler}, 3);
			ASSERT_TRUE(lift(std::array{hauler}, "Wood"));
			switch (source) {
				case Source::Container:
					boxFor({30.0F, 0.0F}, "Log", 20);
					break;
				case Source::Pile:
					makePile({6.0F, 0.0F}, logId, 4);
					remember(hauler, {6.0F, 0.0F}, "Log", assets::CapabilityType::Carryable);
					break;
				case Source::Cut:
					registerHarvestable("LogBush", "Log", 2, 2);
					remember(hauler, {6.0F, 0.0F}, "LogBush", assets::CapabilityType::Harvestable);
					break;
			}
			takeOut(logBox, "Log", 2);
			letEverybodyDecide();
			EXPECT_TRUE(bringsIn(hauler));
			const DecisionTrace& trace = *world->getComponent<DecisionTrace>(hauler);
			EXPECT_TRUE(std::ranges::any_of(trace.options, [&](const EvaluatedOption& option) {
				return option.chainItem == logId && option.status == OptionStatus::NoRoom;
			})) << "the Log is shown as one he has no room for";
			ASSERT_TRUE(trace.next.has_value()) << "nothing tells the others that he goes for it";
			EXPECT_EQ(trace.next->item, logId);
			ASSERT_TRUE(runUntil([&] { return stored(logBox, "Log") >= 5; }));
			EXPECT_EQ(stored(woodBox, "Wood"), 2U);
		}
	}

	// Without it he is shown as having no room for goods nobody would fetch.
	TEST_F(RefillFirstTest, OnlyAPileHeMayHaulIsOneHeHasNoRoomFor) {
		for (const float pastBox : {30.0F, 70.0F}) {
			for (const bool askedFor : {false, true}) {
				SCOPED_TRACE(::testing::Message() << pastBox << " m from the container, asked for " << askedFor);
				startOver();
				registerItem("Log", 2, 2.5F);
				const uint32_t logId = assets::AssetRegistry::Get().getDefNameId("Log");
				boxFor({0.0F, 10.0F}, "Wood", 0);
				boxFor({10.0F, 0.0F}, "Log", 0);
				const EntityID hauler = createHauler({0.0F, 0.0F});
				scatterWood(std::array{hauler}, 3);
				ASSERT_TRUE(lift(std::array{hauler}, "Wood"));
				const EntityID logs = makePile({10.0F + pastBox, 0.0F}, logId, 4);
				world->getComponent<ResourceStack>(logs)->askedFor = askedFor;
				remember(hauler, {10.0F + pastBox, 0.0F}, "Log", assets::CapabilityType::Carryable);
				letEverybodyDecide();
				const DecisionTrace& trace = *world->getComponent<DecisionTrace>(hauler);
				EXPECT_EQ(std::ranges::any_of(trace.options, [&](const EvaluatedOption& option) {
					return option.chainItem == logId && option.status == OptionStatus::NoRoom;
				}), pastBox < 50.0F || askedFor);
			}
		}
	}

	// The box that falls short takes the very armful he is gathering for another: he brings it there, and drops none of it.
	TEST_F(RefillFirstTest, AnArmfulForOneBoxGoesToTheOneThatFallsShortOfIt) {
		const EntityID woodBox = boxFor({0.0F, 10.0F}, "Wood", 0);
		world->getComponent<StorageConfiguration>(woodBox)->rules.back().priority = StoragePriority::High;
		const EntityID shortBox = boxFor({10.0F, 0.0F}, "Wood", 5, 5);
		const EntityID hauler = createHauler({0.0F, 0.0F});
		scatterWood(std::array{hauler}, 3);
		ASSERT_TRUE(lift(std::array{hauler}, "Wood"));
		ASSERT_EQ(deliveryDestination(*getTask(hauler)), static_cast<uint64_t>(woodBox));
		takeOut(shortBox, "Wood", 3);
		letEverybodyDecide();
		EXPECT_TRUE(bringsIn(hauler));
		EXPECT_EQ(deliveryDestination(*getTask(hauler)), static_cast<uint64_t>(shortBox));
		uint32_t most = 0;
		ASSERT_TRUE(runUntil([&] {
			most = std::max(most, carried(hauler, "Wood"));
			return stored(shortBox, "Wood") > 2;
		}));
		EXPECT_EQ(most, 2U) << "he lifted another pile first";
		EXPECT_EQ(stored(woodBox, "Wood"), 0U);
	}

	// Two stores hold two Logs each and the box is five short: the first to turn brings two, so the other turns as well.
	TEST_F(RefillFirstTest, ARefillCoversNoMoreThanItsSourceHolds) {
		registerItem("Log", 2, 2.5F);
		boxFor({0.0F, 10.0F}, "Wood", 0);
		const EntityID logBox = boxFor({10.0F, 0.0F}, "Log", 5, 5);
		boxFor({30.0F, 0.0F}, "Log", 2);
		boxFor({30.0F, 3.0F}, "Log", 2);
		const std::array<EntityID, 2> haulers{createHauler({0.0F, 0.0F}), createHauler({0.0F, 1.0F})};
		for (const EntityID hauler : haulers) {
			remember(hauler, {30.0F, 3.0F}, "StorageContainer", assets::CapabilityType::Storage);
		}
		scatterWood(haulers, 6);
		ASSERT_TRUE(lift(haulers, "Wood"));
		takeOut(logBox, "Log", 5);
		letEverybodyDecide();
		EXPECT_EQ(std::ranges::count_if(haulers, [&](EntityID hauler) { return bringsIn(hauler); }), 2);
	}

	// The shelf is short of an axe, and the one lying about is somebody else's: it fills the minimum too, so he turns for it.
	TEST_F(RefillFirstTest, SomebodysAxeForAShortShelfEndsHisTrip) {
		registerItem("Axe", 1, 1.0F, 1, false, assets::ItemCategory::Tool);
		const_cast<assets::AssetDefinition&>(*assets::AssetRegistry::Get().getDefinition("Axe")).itemProperties->stackSize = 1;
		stoneBox = boxFor({0.0F, 10.0F}, "Stone", 0);
		const StorageRule axes{.defName = "Axe", .category = assets::ItemCategory::Tool, .minAmount = 1};
		const EntityID	  hauler = createHauler({0.0F, 0.0F});
		scatterStones(hauler, 0.0F, 5);
		ASSERT_TRUE(lift(std::array{hauler}, "Stone"));
		const EntityID owner = createColonist({60.0F, 0.0F});
		world->addComponent<PlayerControlled>(owner);
		const EntityID pile = makePile({6.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("Axe"), 1);
		const EntityID axe = world->getComponent<ResourceStack>(pile)->uniqueItem;
		setOwner(*world, axe, owner);
		remember(hauler, {6.0F, 0.0F}, "Axe", assets::CapabilityType::Carryable);
		const EntityID shelf = ruledStorageContainer({10.0F, 0.0F}, {axes});
		letEverybodyDecide();
		EXPECT_TRUE(bringsIn(hauler));
		uint32_t mostStones = 0;
		ASSERT_TRUE(runUntil([&] {
			mostStones = std::max(mostStones, carried(hauler, "Stone"));
			return holdsItem(*world->getComponent<Inventory>(shelf), axe);
		}));
		EXPECT_EQ(mostStones, 1U);
		EXPECT_EQ(stored(stoneBox, "Stone"), 1U);
		EXPECT_EQ(ownerOf(*world, axe), owner);
	}

	/// What a hauler does next is one score (hauling-priority.md): distance, level, what is missing of a minimum, more of what
	/// he carries, and waiting. The Sticks stand for whatever else there is to bring in, the spec's coat among it.
	// One decision of a colonist as his next would be, beside the same one asking for the source of all he has no room for.
	struct NoRoomPruning {
		struct Pick {
			uint64_t goal = 0;
			uint32_t item = 0;
			uint32_t chain = 0;
			float	 score = 0.0F;
			std::optional<world::WorldPoint> target;
			std::optional<std::tuple<uint64_t, uint32_t, uint32_t, world::WorldPoint>> next;

			bool operator==(const Pick&) const = default;

			friend void PrintTo(const Pick& pick, std::ostream* out) {
				*out << "goal " << pick.goal << " item " << pick.item << " chain " << pick.chain << " score " << pick.score;
				if (pick.next.has_value()) {
					*out << ", next goal " << std::get<0>(*pick.next) << " item " << std::get<1>(*pick.next) << " units " << std::get<2>(*pick.next);
				}
			}
		};
		struct Compared {
			Pick pruned;
			Pick askingAll;
			int	 asked = 0;
			int	 leftOut = 0;
		};

		static void forgetOwnWays(World& world) { world.getSystem<AIDecisionSystem>().ownWaysAsked.clear(); }

		/// The walks in, in game seconds, of what the last colonist to decide would come back for.
		static std::vector<float> walksBackIn(World& world) {
			std::vector<float> walks;
			for (const auto& back : world.getSystem<AIDecisionSystem>().returnTrips) {
				walks.push_back(back.trip.walkInSeconds);
			}
			return walks;
		}

		static Compared compare(World& world, EntityID colonist) {
			AIDecisionSystem& system = world.getSystem<AIDecisionSystem>();
			system.ensureClaimIndex();
			const auto& point = world.getComponent<Location>(colonist)->point;
			DecisionTrace trace = *world.getComponent<DecisionTrace>(colonist);
			// Both decide on the same draws.
			foundation::Pcg32 draws = world.drawsFor(colonist, DrawPurpose::Decision);
			const auto		  decide = [&](DecisionTrace& into) {
				   draws = world.drawsFor(colonist, DrawPurpose::Decision);
				   return system.buildDecisionTrace(
					   colonist, point, *world.getComponent<NeedsComponent>(colonist), *world.getComponent<Memory>(colonist),
					   *world.getComponent<Task>(colonist), *world.getComponent<Inventory>(colonist),
					   *world.getComponent<SourceReachMemo>(colonist), draws, into
				   );
			};
			Compared				compared;
			const DecisionTrace before = trace;
			(void)decide(trace);
			compared.pruned = pickOf(system, trace);
			for (const auto& awaiting : system.awaitingRoom) {
				++(awaiting.found.has_value() ? compared.asked : compared.leftOut);
			}

			DecisionTrace all = before;
			AIDecisionSystem::ChainDecision decision = decide(all);
			all = {};
			system.forgetLastDecision();
			system.addChainOptions(decision, all);
			for (EvaluatedOption& option : all.options) {
				if (auto* awaiting = system.awaitingRoomOf(option); awaiting != nullptr) {
					system.findSourceOf(decision, *awaiting, option);
				}
			}
			system.scoreOptions(decision, all.options);
			std::sort(all.options.begin(), all.options.end(), EvaluatedOption::higherPriority);
			const auto first = std::ranges::find(all.options, OptionStatus::Available, &EvaluatedOption::status);
			if (first != all.options.end()) {
				first->status = OptionStatus::Selected;
			}
			system.noteNextWork(decision, all);
			compared.askingAll = pickOf(system, all);
			return compared;
		}

	  private:
		static Pick pickOf(const AIDecisionSystem& system, const DecisionTrace& trace) {
			Pick				   pick;
			const EvaluatedOption* selected = trace.getSelected();
			if (selected != nullptr) {
				pick = {
					.goal = selected->chainGoalId, .item = selected->chainItem, .chain = selected->chain.index, .score = selected->score,
					.target = selected->targetPosition
				};
			}
			if (trace.next.has_value()) {
				pick.next = std::tuple(trace.next->rootGoalId, trace.next->item, trace.next->units, trace.next->source.position);
			}
			return pick;
		}
	};

	class HaulingScoreTest : public RefillFirstTest {
	  protected:
		EntityID stickBox = kInvalidEntity;

		/// A box for the Stones and one beside it for the Sticks, each short of `minimum` by what it does not hold.
		void makeTwoBoxes(float row, uint32_t stones, uint32_t stoneMinimum, uint32_t stickMinimum) {
			stoneBox = boxFor({0.0F, row}, "Stone", stones, stoneMinimum);
			stickBox = boxFor({3.0F, row}, "Stick", 0, stickMinimum);
		}

		EntityID haulerWhoKnowsThem(glm::vec2 at, float row) {
			const EntityID hauler = createColonist(at);
			remember(hauler, {0.0F, row}, "StorageContainer", assets::CapabilityType::Storage);
			remember(hauler, {3.0F, row}, "StorageContainer", assets::CapabilityType::Storage);
			return hauler;
		}

		EntityID lay(std::span<const EntityID> knownBy, glm::vec2 at, uint32_t item, uint32_t quantity) {
			const EntityID pile = makePile(at, item, quantity);
			for (const EntityID hauler : knownBy) {
				remember(hauler, at, assets::AssetRegistry::Get().getDefName(item), assets::CapabilityType::Carryable);
			}
			return pile;
		}

		void hasWaited(EntityID pile, double hours) {
			world->getComponent<ResourceStack>(pile)->waitingSince =
				world->getSystem<TimeSystem>().simulationSeconds() - (hours * kSimulationSecondsPerGameHour);
		}

		/// Goods of another kind in the load `hauler` has for `container`, `refill` for cut or picked up for its minimum.
		void alsoCarries(EntityID hauler, uint32_t item, uint32_t units, EntityID container, bool refill = false) {
			const std::vector<const GoalTask*> roots = GoalTaskRegistry::Get().getGoalsByOwner(GoalOwner::StorageGoalSystem);
			const auto root = std::ranges::find_if(roots, [&](const GoalTask* goal) {
				return goal->destinationEntity == container && !goal->parentGoalId.has_value();
			});
			ASSERT_NE(root, roots.end());
			const uint64_t instance = GoalTaskRegistry::Get().allocateClaimSeq();
			SuspendedWork  record{
				 .instanceId = instance,
				 .claimSeq = instance,
				 .rootGoalId = (*root)->id,
				 .goalId = (*root)->id,
				 .itemDefNameId = item,
				 .stocks = true,
				 .boundFor = refill ? container : kInvalidEntity,
			 };
			ASSERT_TRUE(record.claims.push(Claim::inbound(static_cast<uint64_t>(container), item, units)));
			ASSERT_TRUE(record.claims.push(Claim::inFlight((*root)->id, item, units)));
			auto&			   inventory = *world->getComponent<Inventory>(hauler);
			const std::string& name = assets::AssetRegistry::Get().getDefName(item);
			if (itemIsTwoHand(assets::AssetRegistry::Get(), name)) {
				inventory.leftHand = ItemStack{name, units};
				inventory.rightHand = ItemStack{name, units};
			} else {
				addItem(inventory, name, units);
			}
			getTask(hauler)->load.push_back(record);
		}

		/// What the last decision of `hauler` scored a pile of `item`, the margin of the job he is on aside.
		[[nodiscard]] std::optional<float> scoreOf(EntityID hauler, uint32_t item) {
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(hauler)->options) {
				if (option.chainItem == item && option.targetDefNameId == item) {
					return option.score - static_cast<float>(option.hysteresisBonus);
				}
			}
			return std::nullopt;
		}
	};

	// The examples of hauling-priority.md with a stone in hand. The goods lie straight past him as seen from the containers, so
	// each adds its distance twice to his walk in, however far that is; one for another container adds the way between the two
	// as well, a metre when they stand side by side. Where the coat wins it joins his stone if it goes to the same container, and
	// both go in at one visit; else he brings his stone in and takes the coat next, never putting the stone down for it.
	TEST_F(HaulingScoreTest, WithGoodsInHandHeChoosesAsTheSpecsExamplesSay) {
		enum class Does : uint8_t { AddsStone, AddsCoat, BringsIn };
		struct Example {
			const char* name;
			float		stoneMeters;
			float		stoneScore;
			float		coatScore;
			double		coatHours;
			bool		coat;
			bool		oneContainer;
			Does		does;
			float		coatBoxPast = 0.0F; // its container this far past the coat, not beside the stones'
		};
		constexpr float kCoatMeters = 6.0F;
		for (const float walkIn : {20.0F, 100.0F, 300.0F}) {
			for (const Example& each : {
					 Example{"a stone near by", 15.0F, 275.0F, 221.0F, 0.0, true, true, Does::AddsStone},
					 Example{"a stone farther off", 40.0F, 83.0F, 221.0F, 0.0, true, true, Does::AddsCoat},
					 Example{"the same, the coat for another container", 40.0F, 83.0F, 215.0F, 0.0, true, false, Does::BringsIn},
					 Example{"the same, the coat's container far past it", 40.0F, 83.0F, -354.0F, 0.0, true, false, Does::AddsStone, 100.0F},
					 Example{"a stone far off", 150.0F, -475.0F, 221.0F, 0.0, true, true, Does::AddsCoat},
					 Example{"a stone farther off and nothing else", 40.0F, 83.0F, 0.0F, 0.0, false, true, Does::AddsStone},
					 Example{"a stone far off and nothing else", 150.0F, -475.0F, 0.0F, 0.0, false, true, Does::BringsIn},
					 Example{"a coat after a day", 15.0F, 275.0F, 421.0F, 24.0, true, true, Does::AddsCoat},
				 }) {
				SCOPED_TRACE(::testing::Message() << each.name << ", the container " << walkIn << " m off");
				startOver();
				ASSERT_TRUE(stockFromAnywhere());
				stoneBox = boxFor({0.0F, 0.0F}, "Stone", 0);
				const StorageRule sticks{.defName = "Stick", .category = assets::ItemCategory::RawMaterial};
				const glm::vec2	  coatBox = each.coatBoxPast > 0.0F ? glm::vec2{walkIn + kCoatMeters + each.coatBoxPast, 0.0F} : glm::vec2{0.0F, 1.0F};
				if (each.oneContainer) {
					world->getComponent<StorageConfiguration>(stoneBox)->rules.push_back(sticks);
				} else {
					ruledStorageContainer(coatBox, {sticks});
				}
				const std::array<EntityID, 1> hauler{createColonist({walkIn, 0.0F})};
				remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
				remember(hauler[0], coatBox, "StorageContainer", assets::CapabilityType::Storage);
				lay(hauler, {walkIn, 0.0F}, stoneId, 1);
				lay(hauler, {walkIn + each.stoneMeters, 0.0F}, stoneId, 1);
				ASSERT_TRUE(lift(hauler, "Stone"));
				if (each.coat) {
					hasWaited(lay(hauler, {walkIn + kCoatMeters, 0.0F}, stickId, 1), each.coatHours);
					for (int frame = 0; frame < 200 && !scoreOf(hauler[0], stickId).has_value(); ++frame) {
						world->update(0.016F);
					}
					EXPECT_NEAR(scoreOf(hauler[0], stickId).value_or(0.0F), each.coatScore, 1.0F);
					EXPECT_NEAR(scoreOf(hauler[0], stoneId).value_or(0.0F), each.stoneScore, 1.0F);
				}
				letEverybodyDecide();
				EXPECT_EQ(bringsIn(hauler[0]), each.does == Does::BringsIn);
				ASSERT_EQ(goesForAnother(hauler[0], "Stone"), each.does != Does::BringsIn);
				if (each.does != Does::BringsIn) {
					EXPECT_EQ(getTask(hauler[0])->chain.goal.item, each.does == Does::AddsCoat ? stickId : stoneId);
				}
				if (each.does == Does::AddsCoat) {
					ASSERT_TRUE(lift(hauler, "Stick"));
					letEverybodyDecide();
					ASSERT_TRUE(runUntil([&] { return stored(stoneBox, "Stone") + stored(stoneBox, "Stick") > 0; }));
					const uint32_t stones = each.stoneMeters < 100.0F ? 2U : 1U; // with the coat on him there is only the stone to add
					EXPECT_EQ(carried(hauler[0], "Stone") + stored(stoneBox, "Stone"), stones);
					EXPECT_EQ(carried(hauler[0], "Stick") + stored(stoneBox, "Stick"), 1U) << "he went in without it";
				}
				if (each.does == Does::BringsIn && each.coat) {
					ASSERT_TRUE(runUntil([&] { return carried(hauler[0], "Stick") > 0; }));
					EXPECT_EQ(stored(stoneBox, "Stone"), 1U) << "he put the stone down, or went for the other first";
				}
			}
		}
	}

	// Goods for storage that something took him off are brought in before a Stick close by that scores better, whichever way they
	// outlived their haul: on its record after a need or a sleep, or with no haul left once the player lets him go.
	TEST_F(HaulingScoreTest, ALoadHeWasTakenOffIsBroughtInBeforeABetterHaul) {
		enum class Takes : uint8_t { Need, Sleep, Player };
		struct Case {
			const char* name;
			Takes		takes;
			const char* item;
		};
		// An armful is put down to sleep, so only what a hand holds is his after one.
		for (const Case& each :
			 {Case{"a need, in one hand", Takes::Need, "Stone"}, Case{"a need, an armful", Takes::Need, "Wood"},
			  Case{"a sleep, in one hand", Takes::Sleep, "Stone"}, Case{"the player, in one hand", Takes::Player, "Stone"},
			  Case{"the player, an armful", Takes::Player, "Wood"}}) {
			SCOPED_TRACE(each.name);
			startOver();
			ASSERT_TRUE(stockFromAnywhere());
			const EntityID				  box = boxFor({0.0F, 0.0F}, each.item, 0);
			const EntityID				  nearBox = boxFor({63.0F, 0.0F}, "Stick", 0);
			const std::array<EntityID, 1> hauler{createColonist({60.0F, 0.0F})};
			makeHuman(hauler[0]);
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			remember(hauler[0], {63.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			lay(hauler, {60.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId(each.item), 2);
			ASSERT_TRUE(lift(hauler, each.item));
			ASSERT_EQ(carried(hauler[0], each.item), 2U);

			auto& needs = *world->getComponent<NeedsComponent>(hauler[0]);
			switch (each.takes) {
				case Takes::Need:
					needs.get("digestion").value = 5.0F;
					decide(hauler[0]);
					ASSERT_NE(getTask(hauler[0])->chain.needs, 0U);
					ASSERT_EQ(getTask(hauler[0])->load.size(), 1U);
					break;
				case Takes::Sleep:
					needs.get("energy").value = 5.0F;
					decide(hauler[0]);
					ASSERT_TRUE(running(hauler[0], "human/sleep"));
					getTask(hauler[0])->clear();
					needs.get("energy").value = 100.0F;
					break;
				case Takes::Player:
					ai->enterControl(hauler[0]);
					world->update(0.016F);
					ai->releaseControl(hauler[0]);
					break;
			}
			ASSERT_EQ(carried(hauler[0], each.item), 2U);
			lay(hauler, {62.0F, 0.0F}, stickId, 1);
			ASSERT_TRUE(runUntil([&] { return stored(box, each.item) + stored(nearBox, "Stick") > 0; }));
			EXPECT_EQ(stored(box, each.item), 2U) << "he went for the Stick first";
			EXPECT_TRUE(runUntil([&] { return stored(nearBox, "Stick") == 1; }));
		}
	}

	// Arms full of a load for storage, he asks for the sources of other goods only while one could be what he does, and does and
	// goes for next what he would had he asked for them all, over storage containers, piles, bushes, and priorities drawn at
	// random.
	TEST_F(HaulingScoreTest, SourcesLeftUnaskedForWantOfRoomChangeNoPick) {
		const std::array<const char*, 4> items{"Wood", "Log", "Beam", "Trunk"};
		int								 leftOut = 0;
		int								 asked = 0;
		int								 broughtIn = 0;
		int								 wentNext = 0;
		int								 addedMore = 0;
		for (uint32_t seed = 1; seed <= 150; ++seed) {
			SCOPED_TRACE(::testing::Message() << "seed " << seed);
			startOver();
			ASSERT_TRUE(stockFromAnywhere());
			for (const char* bulky : {"Log", "Beam", "Trunk"}) {
				registerItem(bulky, 2, 2.5F);
				registerHarvestable(std::string(bulky) + "Bush", bulky, 2, 2);
			}
			std::mt19937 draws(seed);
			const auto	 upTo = [&](uint32_t most) { return static_cast<uint32_t>(draws() % (most + 1U)); };
			const auto	 somewhere = [&] { return glm::vec2{static_cast<float>(upTo(1200)) / 10.0F - 60.0F, static_cast<float>(upTo(1200)) / 10.0F - 60.0F}; };
			const std::array<EntityID, 1> hauler{createColonist({0.0F, 0.0F})};
			const uint32_t				  boxes = 3 + upTo(7);
			for (uint32_t box = 0; box < boxes; ++box) {
				const glm::vec2			 at = somewhere();
				std::vector<StorageRule> rules;
				for (const char* item : items) {
					if (box == 0 || upTo(2) != 0) {
						const auto* definition = assets::AssetRegistry::Get().getDefinition(item);
						rules.push_back(
							{.defName = item, .category = definition->category, .priority = upTo(3) == 0 ? static_cast<StoragePriority>(upTo(3)) : StoragePriority::Medium, .minAmount = upTo(4) == 0 ? upTo(12) : 0U}
						);
					}
				}
				ruledStorageContainer(at, std::move(rules));
				remember(hauler[0], at, "StorageContainer", assets::CapabilityType::Storage);
			}
			lay(hauler, {0.0F, 0.0F}, woodId, 2);
			ASSERT_TRUE(lift(hauler, "Wood"));
			const uint32_t piles = upTo(25);
			for (uint32_t pile = 0; pile < piles; ++pile) {
				const EntityID laid = lay(hauler, somewhere(), assets::AssetRegistry::Get().getDefNameId(items[upTo(3)]), 1 + upTo(4));
				hasWaited(laid, static_cast<double>(upTo(30)));
			}
			for (uint32_t bush = upTo(6); bush > 0; --bush) {
				remember(hauler[0], somewhere(), upTo(1) == 0 ? "LogBush" : "BeamBush", assets::CapabilityType::Harvestable);
			}
			if (upTo(1) == 0) {
				for (const char* row : {"stock_materials", "gather_plants"}) {
					const auto& entries = ecs::testing::shippedEntries();
					setWorkPriority(*world, entries.workRows, hauler[0], entries.findWorkRow(row), workPriorityAt(1 + static_cast<int>(upTo(8))));
				}
			}
			for (int round = 0; round < 2; ++round) {
				letEverybodyDecide();
				const NoRoomPruning::Compared compared = NoRoomPruning::compare(*world, hauler[0]);
				EXPECT_EQ(compared.pruned, compared.askingAll) << "round " << round;
				leftOut += compared.leftOut;
				asked += compared.asked;
				broughtIn += bringsIn(hauler[0]);
				addedMore += goesForAnother(hauler[0], "Wood");
				wentNext += compared.pruned.next.has_value();
			}
		}
		EXPECT_GT(leftOut, 0) << "every source was asked for";
		EXPECT_GT(asked, 0) << "none was";
		EXPECT_GT(broughtIn, 0);
		EXPECT_GT(addedMore, 0);
		EXPECT_GT(wentNext, 0);
	}

	// What one colonist can lift, holds, knows of, or has room for later is never read for the next to decide in the same update.
	TEST_F(HaulingScoreTest, EachOfTwoDecidingTogetherReadsHisOwnLoad) {
		enum class Differs : uint8_t { Lift, Held, KnownPile, RoomLater };
		for (const Differs differs : {Differs::Lift, Differs::Held, Differs::KnownPile, Differs::RoomLater}) {
			for (const bool otherFirst : {true, false}) {
				if (differs == Differs::RoomLater && !otherFirst) {
					continue; // the other reads no room later that he could be given
				}
				SCOPED_TRACE(::testing::Message() << "reading " << static_cast<int>(differs) << (otherFirst ? ", the other first" : ", he first"));
				startOver();
				registerItem("Log", 2, 2.5F);
				boxFor({0.0F, 10.0F}, "Wood", 0);
				boxFor({5.0F, 10.0F}, "Log", 0);
				boxFor({10.0F, 10.0F}, "Stone", 0);
				std::array<EntityID, 2> both{};
				for (EntityID& colonist : both) {
					colonist = createColonist({0.0F, 0.0F});
					for (const float meters : {0.0F, 5.0F, 10.0F}) {
						remember(colonist, {meters, 10.0F}, "StorageContainer", assets::CapabilityType::Storage);
					}
				}
				const EntityID				  other = both[otherFirst ? 0 : 1];
				const std::array<EntityID, 1> he{both[otherFirst ? 1 : 0]};
				const bool					  gathers = differs == Differs::KnownPile || differs == Differs::RoomLater;
				const bool					  stones = differs == Differs::Held;
				// Loaded before anyone decides, so whoever decides first, each reading of the other's is his alone.
				auto& load = *world->getComponent<Inventory>(other);
				if (stones) {
					addItem(load, "Stone", 3);
				} else {
					load.leftHand = ItemStack{"Wood", 2};
					load.rightHand = ItemStack{"Wood", 2};
				}
				if (gathers) {
					lay(he, {0.0F, 0.0F}, woodId, 2);
					ASSERT_TRUE(lift(he, "Wood"));
				}
				const uint32_t wanted = stones ? stoneId : assets::AssetRegistry::Get().getDefNameId("Log");
				lay(he, {3.0F, 5.0F}, wanted, 2);
				if (differs != Differs::KnownPile) {
					remember(other, {3.0F, 5.0F}, stones ? "Stone" : "Log", assets::CapabilityType::Carryable);
				}
				if (differs != Differs::RoomLater) { // there he decides with his armful just lifted, still out for more
					letEverybodyDecide();
				}
				decideAll({both[0], both[1]});
				const Task& task = *getTask(he[0]);
				if (gathers) {
					EXPECT_TRUE(bringsIn(he[0]));
					const auto& next = world->getComponent<DecisionTrace>(he[0])->next;
					EXPECT_TRUE(next.has_value() && next->item == wanted) << "he does not go for the Logs next";
				} else {
					EXPECT_TRUE(running(he[0], "haul_from_pile"));
					EXPECT_EQ(task.chain.goal.item, wanted);
					EXPECT_EQ(task.chain.goal.heldAtOffer, 0U);
				}
			}
		}
	}

	// The storage container he is walking his load to stops taking it: it goes to the other one that takes it before a Stick close
	// by that scores better, and an armful is not put down for that Stick.
	TEST_F(HaulingScoreTest, ALoadItsStorageContainerStopsTakingGoesToAnotherFirst) {
		for (const char* item : {"Stone", "Wood"}) {
			SCOPED_TRACE(item);
			startOver();
			ASSERT_TRUE(stockFromAnywhere());
			const EntityID				  box = boxFor({0.0F, 0.0F}, item, 0);
			const EntityID				  farther = boxFor({0.0F, 30.0F}, item, 0);
			const EntityID				  nearBox = boxFor({63.0F, 0.0F}, "Stick", 0);
			const std::array<EntityID, 1> hauler{createColonist({60.0F, 0.0F})};
			for (const glm::vec2 at : {glm::vec2{0.0F, 0.0F}, glm::vec2{0.0F, 30.0F}, glm::vec2{63.0F, 0.0F}}) {
				remember(hauler[0], at, "StorageContainer", assets::CapabilityType::Storage);
			}
			lay(hauler, {60.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId(item), 2);
			ASSERT_TRUE(lift(hauler, item));
			ASSERT_EQ(carried(hauler[0], item), 2U);
			ASSERT_EQ(deliveryDestination(*getTask(hauler[0])), static_cast<uint64_t>(box));
			world->getComponent<StorageConfiguration>(box)->refuseItem(item, assets::ItemCategory::RawMaterial);
			ecs::storageChanged(*world);
			lay(hauler, {62.0F, 0.0F}, stickId, 1);
			ASSERT_TRUE(runUntil([&] { return stored(farther, item) + stored(nearBox, "Stick") > 0; }));
			EXPECT_EQ(stored(farther, item), 2U) << "he went for the Stick first";
			EXPECT_TRUE(runUntil([&] { return stored(nearBox, "Stick") == 1; }));
		}
	}

	// Sticks he cuts for the minimum of a Low box far off go there and not into the Critical one beside the bush, though that
	// scores better, a need or the player taking him off them or not. Emptied, it is filled the same way again.
	TEST_F(HaulingScoreTest, SticksCutForAMinimumGoToTheBoxThatIsShort) {
		enum class TakenOffBy : uint8_t { Nothing, Need, Player };
		for (const TakenOffBy takenOffBy : {TakenOffBy::Nothing, TakenOffBy::Need, TakenOffBy::Player}) {
			SCOPED_TRACE(static_cast<int>(takenOffBy));
			startOver();
			registerHarvestable("FullStickBush", "Stick", 5, 5);
			// Nobody has seen the Critical box, so no Sticks are pulled out of it.
			const EntityID critical = boxFor({0.0F, 0.0F}, "Stick", 40);
			world->getComponent<StorageConfiguration>(critical)->rules.back().priority = StoragePriority::Critical;
			// Within what he goes back for, as arriving puts him beside it between two cuts.
			const EntityID low = boxFor({40.0F, 0.0F}, "Stick", 0, 20);
			world->getComponent<StorageConfiguration>(low)->rules.back().priority = StoragePriority::Low;
			const std::array<EntityID, 1> cutters{createColonist({-3.0F, 0.0F})};
			const EntityID cutter = cutters[0];
			remember(cutter, {-3.0F, 0.0F}, "FullStickBush", assets::CapabilityType::Harvestable);
			for (int round = 0; round < 2; ++round) {
				SCOPED_TRACE(::testing::Message() << "round " << round);
				ASSERT_TRUE(lift(cutters, "Stick", 20));
				if (round == 0 && takenOffBy == TakenOffBy::Need) {
					auto& needs = *world->getComponent<NeedsComponent>(cutter);
					needs.get("digestion").value = 5.0F;
					decide(cutter);
					ASSERT_NE(getTask(cutter)->chain.needs, 0U);
					ASSERT_EQ(getTask(cutter)->load.size(), 1U);
				}
				if (round == 0 && takenOffBy == TakenOffBy::Player) {
					ai->enterControl(cutter);
					world->update(0.016F);
					ai->releaseControl(cutter);
				}
				ASSERT_TRUE(runUntil([&] { return carried(cutter, "Stick") == 0; }));
				EXPECT_EQ(stored(low, "Stick"), 20U);
				EXPECT_EQ(stored(critical, "Stick"), 40U);
				takeOut(low, "Stick", 20);
			}
		}
	}

	// Twelve Sticks for a Low box two short. Of a pile, he goes on with what scores better 60 m off: ten for a Low box as many
	// short, or for a Critical one short of nothing, and one where the Critical has room for one. Cut, with only a Low box short
	// of nothing there, all twelve go in at once. Beside a Stone in his load it is the same, though others have made up the two
	// by the time he comes.
	TEST_F(HaulingScoreTest, WhatALoadHoldsPastAMinimumGoesWhereItScoresBest) {
		struct Case {
			const char*		name;
			bool			isCut;
			StoragePriority otherLevel;
			uint32_t		otherMinimum;
			uint32_t		otherMaximum;
			uint32_t		goesOn;
			bool			besideAStone = false;
		};
		for (const Case& each :
			 {Case{"a Low one short", false, StoragePriority::Low, 10, 0, 10},
			  Case{"a Low one short, beside a Stone", false, StoragePriority::Low, 10, 0, 10, true}, Case{"a Critical one", false, StoragePriority::Critical, 0, 0, 10},
			  Case{"a Critical one with room for one", false, StoragePriority::Critical, 0, 1, 1},
			  Case{"a Low one, and they are cut", true, StoragePriority::Low, 0, 0, 0}}) {
			SCOPED_TRACE(each.name);
			startOver();
			ASSERT_TRUE(stockFromAnywhere());
			registerHarvestable("FullStickBush", "Stick", 12, 12);
			const EntityID near = boxFor({10.0F, 0.0F}, "Stick", 0, 2);
			world->getComponent<StorageConfiguration>(near)->rules.back().priority = StoragePriority::Low;
			const EntityID far = boxFor({70.0F, 0.0F}, "Stick", 0, each.otherMinimum);
			StorageRule&   rule = world->getComponent<StorageConfiguration>(far)->rules.back();
			rule.priority = each.otherLevel;
			if (each.otherMaximum > 0) {
				rule.maxAmount = each.otherMaximum;
			}
			const std::array<EntityID, 1> colonist{createColonist({-3.0F, 0.0F})};
			if (each.isCut) {
				remember(colonist[0], {-3.0F, 0.0F}, "FullStickBush", assets::CapabilityType::Harvestable);
			} else if (each.besideAStone) {
				world->getComponent<StorageConfiguration>(near)->rules.push_back(
					{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Low}
				);
				lay(colonist, {-3.0F, 0.0F}, stoneId, 1);
				ASSERT_TRUE(lift(colonist, "Stone"));
				alsoCarries(colonist[0], stickId, 12, near, true);
				addItem(*world->getComponent<Inventory>(near), "Stick", 2);
			} else {
				lay(colonist, {-3.0F, 0.0F}, stickId, 12);
			}
			const uint32_t before = stored(near, "Stick");
			ASSERT_TRUE(runUntil([&] { return stored(near, "Stick") > before; }));
			EXPECT_EQ(stored(near, "Stick") - before, 12U - each.goesOn);
			EXPECT_EQ(carried(colonist[0], "Stick"), each.goesOn);
			EXPECT_TRUE(runUntil([&] { return stored(far, "Stick") == each.goesOn; }));
		}
	}

	// Two kinds he carries for one box go in at one visit, with more of one lying beside it or not. Where the box stops taking one
	// on his way the other still goes in, and then that one goes to another that takes it.
	TEST_F(HaulingScoreTest, TwoKindsGoInAtOneVisit) {
		for (const bool refused : {false, true}) {
			SCOPED_TRACE(refused ? "one refused" : "both taken");
			startOver();
			const EntityID box = boxFor({0.0F, 0.0F}, "Stone", 0);
			world->getComponent<StorageConfiguration>(box)->rules.push_back(
				{.defName = "Stick", .category = assets::ItemCategory::RawMaterial}
			);
			const EntityID				  other = boxFor({0.0F, 20.0F}, "Stick", 0);
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			remember(hauler[0], {0.0F, 20.0F}, "StorageContainer", assets::CapabilityType::Storage);
			lay(hauler, {20.0F, 0.0F}, stoneId, 2);
			ASSERT_TRUE(lift(hauler, "Stone", 2));
			alsoCarries(hauler[0], stickId, 2, box);
			letEverybodyDecide();
			ASSERT_TRUE(bringsIn(hauler[0]));
			ASSERT_EQ(getTask(hauler[0])->load.size(), 1U);
			lay(hauler, {1.0F, 1.0F}, stickId, 3);
			if (refused) {
				world->getComponent<StorageConfiguration>(box)->refuseItem("Stick", assets::ItemCategory::RawMaterial);
				ecs::storageChanged(*world);
			}

			const EntityID takesSticks = refused ? other : box;
			uint32_t	   mostSticks = 0;
			ASSERT_TRUE(runUntil([&] {
				mostSticks = std::max(mostSticks, carried(hauler[0], "Stick"));
				return stored(takesSticks, "Stick") > 0U;
			}));
			EXPECT_EQ(stored(box, "Stone"), 2U) << "the Sticks went first, or the Stones were put down";
			EXPECT_EQ(stored(takesSticks, "Stick"), 2U);
			EXPECT_EQ(mostSticks, 2U) << "he turned to the pile with goods still on him";
			EXPECT_TRUE(runUntil([&] { return stored(takesSticks, "Stick") == 5U; }));
		}
	}

	// A need on his way in, or between the two puts, leaves him every kind of his load with its claims, and all of it goes in
	// after.
	TEST_F(HaulingScoreTest, ANeedLeavesHimHisWholeLoad) {
		for (const bool betweenPuts : {false, true}) {
			SCOPED_TRACE(betweenPuts ? "between two puts" : "on his way in");
			startOver();
			int drops = 0;
			ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) { ++drops; }));
			const EntityID box = boxFor({0.0F, 0.0F}, "Stone", 0);
			for (const char* item : {"Stick", "Wood"}) {
				world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = item, .category = assets::ItemCategory::RawMaterial});
			}
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			lay(hauler, {20.0F, 0.0F}, stoneId, 2);
			ASSERT_TRUE(lift(hauler, "Stone", 2));
			alsoCarries(hauler[0], stickId, 2, box);
			alsoCarries(hauler[0], woodId, 1, box);
			letEverybodyDecide();
			ASSERT_TRUE(bringsIn(hauler[0]));
			const auto kindsIn = [&] { return world->getComponent<Inventory>(box)->items.size(); };
			if (betweenPuts) {
				ASSERT_TRUE(runUntil([&] { return kindsIn() == 1U; }));
			}
			Need& digestion = world->getComponent<NeedsComponent>(hauler[0])->get("digestion");
			digestion.value = 5.0F;
			decide(hauler[0]);
			ASSERT_NE(getTask(hauler[0])->chain.needs, 0U);
			EXPECT_EQ(getTask(hauler[0])->load.size(), betweenPuts ? 2U : 3U);
			EXPECT_EQ(carried(hauler[0], "Wood") + stored(box, "Wood"), 1U);
			digestion.value = 100.0F;
			getTask(hauler[0])->clear();
			decide(hauler[0]);
			ASSERT_TRUE(running(hauler[0], "carry_in"));
			EXPECT_EQ(getTask(hauler[0])->load.size(), betweenPuts ? 1U : 2U) << "the rest of his load has no claims";
			ASSERT_TRUE(runUntil([&] { return kindsIn() == 3U; }));
			EXPECT_EQ(drops, 0);
			EXPECT_EQ(stored(box, "Stone"), 2U);
			EXPECT_EQ(stored(box, "Stick"), 2U);
			EXPECT_EQ(stored(box, "Wood"), 1U);
		}
	}

	/// One hauler who walks a frame's walk a frame, and the storage container his goods are for, which would sooner have Sticks.
	class HaulerOnHisWayTest : public HaulingScoreTest {
	  protected:
		struct Pile {
			glm::vec2	at;
			const char* item;
			uint32_t	units;
		};

		EntityID haulerAmong(glm::vec2 at, const std::vector<Pile>& piles) {
			startOver();
			registerGoods("Stick", 0.5F, 100);
			registerGoods("SmallStone", 1.5F, 10);
			registerGoods("PlantFiber", 0.1F, 20);
			constexpr glm::vec2 kContainer{0.0F, 0.0F};
			const StorageRule	sticks{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High};
			std::vector<StorageRule> rules = storageBoxRules();
			rules.push_back(sticks);
			ruledStorageContainer(kContainer, rules);
			const EntityID hauler = createColonist(at);
			remember(hauler, kContainer, "StorageContainer", assets::CapabilityType::Storage);
			for (const Pile& each : piles) {
				lay({&hauler, 1}, each.at, idOf(each.item), each.units);
			}
			return hauler;
		}

		/// Walk him till he starts to lift something, `seen` coming into his sight once he is two metres on: its item, or nothing
		/// if what he does first is no pickup.
		std::string liftsNext(EntityID hauler, std::optional<Pile> seen) {
			const world::WorldPoint from = world->getComponent<Location>(hauler)->point;
			const Task&				task = *getTask(hauler);
			for (int frame = 0; frame < 3000 && !world->getComponent<Action>(hauler)->isActive(); ++frame) {
				if (seen.has_value() && metersApart(from, world->getComponent<Location>(hauler)->point) > 2.0F) {
					lay({&hauler, 1}, seen->at, idOf(seen->item), seen->units);
					seen.reset();
				}
				world->update(kFrame);
				walkAFrame(hauler);
			}
			const bool lifts = world->getComponent<Action>(hauler)->isActive() && !task.chain.goal.carried && !task.chain.goodsTaken;
			return lifts ? assets::AssetRegistry::Get().getDefName(task.chain.goal.item) : "";
		}

		static uint32_t idOf(const char* item) { return assets::AssetRegistry::Get().getDefNameId(item); }

	  private:
		static constexpr float kFrame = 1.0F / 60.0F;

		void walkAFrame(EntityID hauler) {
			Task&					task = *getTask(hauler);
			const world::WorldPoint at = world->getComponent<Location>(hauler)->point;
			const glm::dvec2		left = world::offsetExact(at, task.targetPosition);
			const double			step = static_cast<double>(world->getComponent<MovementTarget>(hauler)->speed * kFrame);
			if (task.state != TaskState::Moving) {
				return;
			}
			const bool there = glm::length(left) <= step;
			ecs::setPosition(*world, hauler, there ? task.targetPosition : at + left * (step / glm::length(left)));
			task.state = there ? TaskState::Arrived : task.state;
		}

		static void registerGoods(const char* name, float massKg, uint32_t stack) {
			assets::AssetDefinition goods;
			goods.defName = name;
			goods.label = name;
			goods.handsRequired = 1;
			goods.category = assets::ItemCategory::RawMaterial;
			goods.capabilities.carryable = assets::CarryableCapability{1};
			goods.itemProperties = assets::ItemProperties{.stackSize = stack, .massKg = massKg};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(goods));
		}
	};

	// With Sticks in hand he sets out for a pile of something else beside him, as the Sticks he knows of are cheaper to come back
	// for. A step toward the pile is one toward them as well, and must not turn him; a pile well worth more does.
	TEST_F(HaulerOnHisWayTest, OnlyARealGainTurnsAHaulerFromThePileHeWalksTo) {
		struct Case {
			const char*								  name;
			glm::vec2								  at;
			std::vector<std::pair<const char*, uint32_t>> load;
			Pile									  beside;
			std::vector<Pile>						  sticks;
			std::optional<Pile>						  seenOnHisWay;
			const char*								  lifts;
		};
		const Pile	fiber{{-26.37F, 6.45F}, "PlantFiber", 5};
		const Pile	farSticks{{-19.07F, -20.05F}, "Stick", 4};
		const std::vector<std::pair<const char*, uint32_t>> sticksAndFiber{{"Stick", 15}, {"PlantFiber", 10}};
		const std::vector<Case> cases{
			{"Sticks on either side, one pile nearer than the other",
			 {-15.93F, -5.81F},
			 {{"Stick", 6}},
			 {{-14.67F, -8.51F}, "SmallStone", 5},
			 {{{-7.80F, 3.40F}, "Stick", 5}, {{-4.13F, -14.23F}, "Stick", 6}},
			 std::nullopt,
			 "SmallStone"},
			{"far Sticks", {-25.25F, 11.64F}, sticksAndFiber, fiber, {farSticks}, std::nullopt, "PlantFiber"},
			{"Sticks a hair past the most he walks to add to his load",
			 {30.0F, 0.0F},
			 {{"Stick", 6}},
			 {{34.0F, 0.0F}, "SmallStone", 5},
			 {{{80.2F, 0.0F}, "Stick", 20}},
			 std::nullopt,
			 "SmallStone"},
			{"many Sticks near by", {-25.25F, 11.64F}, sticksAndFiber, fiber, {farSticks}, Pile{{-19.0F, 6.0F}, "Stick", 40}, "Stick"},
		};
		for (const Case& each : cases) {
			SCOPED_TRACE(each.name);
			std::vector<Pile> piles = each.sticks;
			piles.push_back(each.beside);
			for (const auto& [item, units] : each.load) {
				piles.push_back({each.at, item, units});
			}
			const EntityID hauler = haulerAmong(each.at, piles);
			ASSERT_TRUE(lift({&hauler, 1}, each.load.back().first, each.load.back().second));
			for (int frame = 0; frame < 5 && getTask(hauler)->chain.goodsTaken; ++frame) {
				world->update(0.016F);
			}
			ASSERT_EQ(getTask(hauler)->chain.goal.item, idOf(each.beside.item));

			EXPECT_EQ(liftsNext(hauler, each.seenOnHisWay), each.lifts);
		}
	}

	/// Haulers on ground with a small island nobody can get to, and nobody has tried to.
	class HaulingOnRealGroundTest : public HaulingScoreTest {
	  protected:
		static constexpr glm::vec2 kIsland{40.0F, 40.0F};

		void SetUp() override {
			HaulingScoreTest::SetUp();
			nav = &world->registerSystem<NavigationSystem>();
			nav->setGround(landWithAnIsland());
			nav->setPlacementData(&emptyPlacement.executor);
			ai->setNavigationSystem(nav);
		}

		/// A start of his with goods for `container` just failed there.
		void refuseCarryingInTo(EntityID colonist, EntityID container) {
			const GoalTask* root = nullptr;
			for (int frame = 0; frame < 200 && root == nullptr; ++frame) {
				world->getSystem<StorageGoalSystem>().update(0.016F);
				root = GoalTaskRegistry::Get().getGoalByDestination(container);
			}
			ASSERT_NE(root, nullptr);
			ChainTarget there;
			there.identity = EntityKey{container};
			ai->chainRefusals.push_back(
				{.creature = colonist,
				 .chain = ecs::testing::shippedEntries().findChain("carry_in").index,
				 .goalId = root->id,
				 .kind = there.kind(),
				 .target = {.identity = there.identity},
				 .until = std::numeric_limits<uint64_t>::max()}
			);
		}

		EmptyPlacement	  emptyPlacement;
		NavigationSystem* nav = nullptr;

	  private:
		/// The island is 8 m across, in water 6 m wide on each side.
		static world::globe::GroundKeeper* landWithAnIsland() {
			struct Land {
				world::globe::test_support::MadeUpGround made{world::WorldGrid::active().planet()};

				Land() {
					const auto lake = [&](glm::dvec2 northShore, double alongMeters, double acrossMeters) {
						const world::WorldPoint shore = kLanding + (glm::dvec2(kIsland) + northShore);
						const glm::dvec2		east = world::offsetExact(shore, shore + glm::dvec2{50.0, 0.0});
						made.addLake({.shore = shore.place(), .heading = std::atan2(east.y, east.x), .shoreMeters = alongMeters, .acrossMeters = acrossMeters});
					};
					lake({0.0, 10.0}, 20.0, 6.0);
					lake({0.0, -4.0}, 20.0, 6.0);
					lake({-7.0, 10.0}, 6.0, 20.0);
					lake({7.0, 10.0}, 6.0, 20.0);
					made.stand(kLanding.place(), 150.0);
					placeEveryChunk(made.keeper());
				}
			};
			static Land land;
			return &land.made.keeper();
		}
	};

	/// Whether a hauler puts the same goods down again at a container that just took none of them. Asked after every frame, once
	/// he is where he walks to. A put that takes nothing ends his chain within the frame, so all that shows is no chain at all.
	class EmptyPutWatch {
	  public:
		[[nodiscard]] bool triesAgain(const Task& task, uint32_t held) {
			if (held != heldBefore) {
				tookNothing.reset();
				arrivedAt.reset();
				heldBefore = held;
			}
			if (held == 0) {
				return false;
			}
			if (!task.chain.active()) {
				const bool again = tookNothing.has_value() && !arrivedAt.has_value();
				if (arrivedAt.has_value()) {
					tookNothing = std::exchange(arrivedAt, std::nullopt);
				}
				return again;
			}
			arrivedAt.reset();
			if (!onWorkDelivery(task) || !task.chain.goal.stocks || task.state == TaskState::Moving) {
				return false;
			}
			arrivedAt = Put{.container = deliveryDestination(task), .item = task.chain.goal.item};
			return tookNothing == arrivedAt;
		}

	  private:
		struct Put {
			uint64_t container = 0;
			uint32_t item = 0;

			bool operator==(const Put&) const = default;
		};
		uint32_t		   heldBefore = 0;
		std::optional<Put> arrivedAt;
		std::optional<Put> tookNothing;
	};

	// What he is taking to one container stays there when the better one is none he could take it on to, whatever stands in the
	// way, and he puts it down at the first try. With nothing in the way it goes on.
	TEST_F(HaulingOnRealGroundTest, OnlyAContainerHeCouldBringThemToKeepsHisGoodsFromAnother) {
		enum class Way : uint8_t { Open, NoWay, Refused, Owned, Forbidden, Full, TooFar };
		struct Case {
			const char* name;
			Way			way;
		};
		for (const Case& each :
			 {Case{"nothing in the way", Way::Open}, Case{"on an island, and never tried", Way::NoWay},
			  Case{"a start there just failed", Way::Refused}, Case{"somebody's own", Way::Owned},
			  Case{"he may stock no materials", Way::Forbidden}, Case{"no slot left", Way::Full}, Case{"too far for any work", Way::TooFar}}) {
			SCOPED_TRACE(each.name);
			startOver();
			const glm::vec2				  betterAt = each.way == Way::TooFar ? glm::vec2{0.0F, kWorkDistanceLimitMeters + 20.0F}
											  : each.way == Way::NoWay ? kIsland : glm::vec2{0.0F, 20.0F};
			const EntityID				  box = boxFor({20.0F, 20.0F}, "Stick", 0);
			const std::array<EntityID, 1> hauler{createColonist({28.0F, 20.0F})};
			const EntityID				  owner = createColonist({16.0F, 16.0F});
			world->addComponent<PlayerControlled>(owner);
			remember(hauler[0], {20.0F, 20.0F}, "StorageContainer", assets::CapabilityType::Storage);
			nav->finishPendingBuilds();
			lay(hauler, {28.0F, 20.0F}, stickId, 10);
			ASSERT_TRUE(lift(hauler, "Stick", 10));
			letEverybodyDecide();
			ASSERT_EQ(deliveryDestination(*getTask(hauler[0])), static_cast<uint64_t>(box));

			const EntityID better = ruledStorageContainer(
				betterAt, {{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Critical}},
				each.way == Way::Full ? 0 : 50
			);
			remember(hauler[0], betterAt, "StorageContainer", assets::CapabilityType::Storage);
			if (each.way == Way::Refused) {
				refuseCarryingInTo(hauler[0], better);
				ASSERT_FALSE(HasFatalFailure());
			} else if (each.way == Way::Owned) {
				setOwner(*world, better, owner);
			} else if (each.way == Way::Forbidden) {
				setWorkPriority(
					*world, ecs::testing::shippedEntries().workRows, hauler[0], ecs::testing::shippedEntries().findWorkRow("stock_materials"),
					{.forbidden = true}
				);
			}
			letEverybodyDecide(); // its goal is there before he puts his load down
			EmptyPutWatch watch;
			bool		  triedAgain = false;
			const EntityID goesTo = each.way == Way::Open ? better : box;
			EXPECT_TRUE(runUntil(
				[&] {
					triedAgain = triedAgain || watch.triesAgain(*getTask(hauler[0]), carried(hauler[0], "Stick"));
					return triedAgain || stored(goesTo, "Stick") == 10U;
				}
			));
			EXPECT_FALSE(triedAgain) << "he put nothing down, and tried again";
			EXPECT_EQ(stored(goesTo, "Stick"), 10U);
		}
	}

	// What he does with Wood in his arms for a box, or for a building site, by where he stands with it and what he would do next.
	// A lift or a put under way is let finish by all but its work being switched off. A choice he keeps to is never begun again,
	// and the Wood is brought in in the end, never set down but for work on a rung above. A leg bumped off its target is
	// ArmfulBetweenCutsTest.ABumpedCutCarriesItsArmfulInRatherThanHoldTheLeg.
	TEST_F(HaulingScoreTest, AnArmfulIsBroughtInBeforeAllThatDoesNotOutrankIt) {
		enum class At : uint8_t { WoodWalksIn, WoodGoesIn, WalksToACoat, TakesTheCoat, StoneWalksIn, StoneGoesIn, BetweenPuts, LeftForTheSite };
		enum class Next : uint8_t { OrdinaryNeed, UrgentNeed, CriticalNeed, Order, Better, Off, OffAndUrgent, OffAndBetter, CutOfWood, Building, Nothing };
		enum class Then : uint8_t { GoesOn, BringsWoodIn, AddsTheStick, Relieves, Builds };
		constexpr std::array<const char*, 8> kAt{"Wood walks in", "Wood goes in", "walks to a Coat", "takes the Coat", "Stone walks in", "Stone goes in", "between puts", "taken off his way to a site"};
		constexpr std::array<const char*, 11> kNext{"an ordinary need", "an urgent need", "a critical need", "an order", "a better haul", "his work is off", "off, and an urgent need", "off, and a better haul", "a marked cut of Wood", "a building to work on", "nothing"};
		using enum Then;
		constexpr std::array<std::array<Then, 11>, 8> kThen{{
			{GoesOn, GoesOn, Relieves, Relieves, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, Builds, GoesOn},
			{GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn},
			{GoesOn, GoesOn, Relieves, Relieves, AddsTheStick, BringsWoodIn, BringsWoodIn, AddsTheStick, GoesOn, Builds, GoesOn},
			{GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, BringsWoodIn, BringsWoodIn, AddsTheStick, GoesOn, GoesOn, GoesOn},
			{GoesOn, GoesOn, Relieves, Relieves, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, Builds, GoesOn},
			{GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn, GoesOn},
			{BringsWoodIn, BringsWoodIn, Relieves, Relieves, BringsWoodIn, BringsWoodIn, BringsWoodIn, BringsWoodIn, BringsWoodIn, Builds, BringsWoodIn},
			{BringsWoodIn, BringsWoodIn, Relieves, Relieves, BringsWoodIn, BringsWoodIn, BringsWoodIn, BringsWoodIn, BringsWoodIn, BringsWoodIn, BringsWoodIn},
		}};
		for (std::size_t row = 0; row < kAt.size(); ++row) {
			for (std::size_t column = 0; column < kNext.size(); ++column) {
				SCOPED_TRACE(::testing::Message() << kAt[row] << ", " << kNext[column]);
				const auto at = static_cast<At>(row);
				const auto next = static_cast<Next>(column);
				const Then then = kThen[row][column];
				startOver();
				int drops = 0;
				ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) { ++drops; }));
				registerItem("Coat", 1, 1.0F, 1, false, assets::ItemCategory::Clothing);
				const uint32_t coatId = assets::AssetRegistry::Get().getDefNameId("Coat");
				const EntityID box = boxFor({0.0F, 0.0F}, "Wood", 0);
				auto&		   rules = world->getComponent<StorageConfiguration>(box)->rules;
				rules.push_back({.defName = "Coat", .category = assets::ItemCategory::Clothing});
				rules.push_back({.defName = "Stone", .category = assets::ItemCategory::RawMaterial});
				rules.push_back({.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Critical});
				const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
				remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
				Task&  task = *getTask(hauler[0]);
				float& digestion = world->getComponent<NeedsComponent>(hauler[0])->get("digestion").value;
				const bool		   forSite = at == At::LeftForTheSite;
				std::optional<Site> site;
				if (forSite) {
					site = constructionSite({0.0F, 30.0F}, "Wood", 10);
				}

				const bool stone = at == At::StoneWalksIn || at == At::StoneGoesIn || at == At::BetweenPuts;
				const bool coat = at == At::WalksToACoat || at == At::TakesTheCoat;
				lay(hauler, {20.0F, 0.0F}, stone ? stoneId : woodId, 2);
				ASSERT_TRUE(lift(hauler, stone ? "Stone" : "Wood", 2));
				if (stone) {
					alsoCarries(hauler[0], woodId, 2, box);
				}
				if (coat) {
					lay(hauler, {23.0F, 0.0F}, coatId, 1);
				}
				letEverybodyDecide();
				ASSERT_EQ(task.chain.goal.item, stone ? stoneId : coat ? coatId : woodId);
				ASSERT_EQ(onWorkDelivery(task), !coat);
				if (at == At::WoodGoesIn || at == At::TakesTheCoat || at == At::StoneGoesIn) {
					ASSERT_TRUE(runUntil([&] { return world->getComponent<Action>(hauler[0])->isActive(); }));
				} else if (at == At::BetweenPuts) {
					ASSERT_TRUE(runUntil([&] { return stored(box, "Stone") == 2U; }));
					ASSERT_FALSE(task.chain.active());
				} else if (forSite) {
					ASSERT_EQ(task.chain.destination.entity(), site->blueprint);
					digestion = 5.0F;
					decide(hauler[0]);
					ASSERT_EQ(task.load.size(), 1U);
					digestion = 100.0F;
					task.clear();
				}

				if (next == Next::Better || next == Next::OffAndBetter) {
					lay(hauler, coat ? glm::vec2{22.0F, 1.0F} : glm::vec2{1.0F, 1.0F}, stickId, 1);
					for (std::uint32_t update = 0; update < StorageGoalSystem::kPassUpdates; ++update) {
						world->getSystem<StorageGoalSystem>().update(ticks::kSeconds);
					}
				}
				if (next == Next::Off || next == Next::OffAndUrgent || next == Next::OffAndBetter) {
					setWorkPriority(
						*world, ecs::testing::shippedEntries().workRows, hauler[0],
						ecs::testing::shippedEntries().findWorkRow(coat ? "stock_clothing" : "stock_materials"), {.forbidden = true}
					);
				}
				Site building;
				if (next == Next::Building) {
					building = buildSite({22.0F, 3.0F}, {{22.0F, 2.0F}});
				} else if (next == Next::CutOfWood) {
					registerHarvestable("Oak", "Wood", 2, 2);
					GoalTask mark;
					mark.type = GoalType::Marked;
					mark.owner = GoalOwner::MarkRegistry;
					mark.destinationPosition = kLanding + glm::vec2{22.0F, 2.0F};
					mark.destinationDefNameId = assets::AssetRegistry::Get().getDefNameId("Oak");
					mark.marked = MarkedThing{
						.key = placeKey(mark.destinationPosition, mark.destinationDefNameId), .kind = ecs::testing::shippedEntries().findMark("harvest")
					};
					GoalTaskRegistry::Get().createGoal(std::move(mark));
					remember(hauler[0], {22.0F, 2.0F}, "Oak", assets::CapabilityType::Harvestable);
				}
				if (next == Next::Order) {
					ChainTarget here;
					here.identity = PointPlace{};
					here.position = kLanding + glm::vec2{20.0F, 5.0F};
					here.goal = here.position;
					digestion = 60.0F;
					ASSERT_EQ(
						ai->issueOrder(hauler[0], ecs::testing::shippedEntries().findOrder("relieve_here"), here), AIDecisionSystem::OrderRefusal::None
					);
				} else if (next == Next::CriticalNeed) {
					digestion = 5.0F;
				} else if (next == Next::UrgentNeed || next == Next::OffAndUrgent) {
					digestion = 15.0F;
				} else if (next == Next::OrdinaryNeed) {
					digestion = 25.0F;
				}

				const auto&	   action = *world->getComponent<Action>(hauler[0]);
				const bool	   acts = action.isActive();
				const uint64_t before = task.instanceId;
				decide(hauler[0]);
				const uint64_t instance = task.instanceId;
				for (int again = 0; again < 3; ++again) {
					decide(hauler[0]);
					EXPECT_EQ(task.instanceId, instance) << "begun again";
				}
				if (then == GoesOn) {
					EXPECT_EQ(instance, before);
					EXPECT_EQ(action.isActive(), acts) << "begun again";
				}
				const auto& rungs = assets::PriorityConfig::Get().decisionRungs();
				if (then == GoesOn && (next == Next::OrdinaryNeed || next == Next::UrgentNeed || next == Next::OffAndUrgent)) {
					const EvaluatedOption* selected = world->getComponent<DecisionTrace>(hauler[0])->getSelected();
					ASSERT_NE(selected, nullptr);
					EXPECT_EQ(selected->tier, next == Next::OrdinaryNeed ? rungs.ordinaryNeed : rungs.urgentNeed) << "he had no need to put off";
				}
				EXPECT_EQ(task.chain.entryKind == ChainEntryKind::Work, then != Relieves);
				if (then == Builds) {
					EXPECT_EQ(task.chain.destination.entity(), building.blueprint);
				}
				if (then == GoesOn && next == Next::CutOfWood) {
					const EvaluatedOption* selected = world->getComponent<DecisionTrace>(hauler[0])->getSelected();
					ASSERT_NE(selected, nullptr);
					EXPECT_EQ(selected->tier, rungs.committedWork) << "the cut was no better pick";
				}
				if (then == BringsWoodIn) {
					EXPECT_TRUE(onWorkDelivery(task));
					EXPECT_EQ(task.chain.goal.item, woodId);
				} else if (then == AddsTheStick) {
					EXPECT_TRUE(goesForAnother(hauler[0], "Wood"));
					EXPECT_EQ(task.chain.goal.item, stickId);
				}
				if (next == Next::Building && !forSite) {
					continue; // it outranks the Wood, now or once he has let go of what he is at
				}
				EXPECT_EQ(carried(hauler[0], "Wood"), 2U);
				digestion = 100.0F;
				EXPECT_TRUE(runUntil([&] {
					return forSite ? world->getComponent<StructureBlueprint>(site->blueprint)->remaining("Wood") == 8U : stored(box, "Wood") == 2U;
				}));
				EXPECT_EQ(drops, 0);
			}
		}
	}

	// Loads of several kinds, two haulers, piles and bushes of three kinds and boxes for some or all of them, drawn at random and
	// walked a step at a time. Whatever a hauler holds is claimed, one box is all it goes to, he never stands about with it or sets
	// it down, he never turns from a source to go back to one he turned from with the same goods on him, and never from a put of
	// nothing to the same one again. The box he would soonest fill stands where nobody can get to it.
	TEST_F(HaulingOnRealGroundTest, LoadsOfSeveralKindsAreBroughtInWhole) {
		const std::array<const char*, 3> items{"Stone", "Stick", "Wood"};
		int								 mixed = 0;
		int								 armfulMixed = 0;
		for (uint32_t seed = 1; seed <= 30; ++seed) {
			SCOPED_TRACE(::testing::Message() << "seed " << seed);
			startOver();
			ASSERT_TRUE(stockFromAnywhere());
			uint32_t dropped = 0;
			const auto drop = countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { dropped += quantity; });
			ai->setDropResourceCallback(drop);
			std::mt19937 draws(seed);
			const auto	 upTo = [&](uint32_t most) { return static_cast<uint32_t>(draws() % (most + 1U)); };
			const auto	 somewhere = [&] { return glm::vec2{static_cast<float>(upTo(600)) / 10.0F - 30.0F, static_cast<float>(upTo(600)) / 10.0F - 30.0F}; };
			const std::array<EntityID, 2> haulers{createColonist({0.0F, 0.0F}), createColonist({4.0F, 0.0F})};
			std::vector<EntityID>		  boxes;
			for (uint32_t box = 0; box < 1 + upTo(2); ++box) {
				const glm::vec2			 at = somewhere();
				std::vector<StorageRule> rules;
				for (const char* item : items) {
					if (box == 0 || upTo(1) == 0) {
						rules.push_back({.defName = item, .category = assets::ItemCategory::RawMaterial, .minAmount = upTo(2) == 0 ? upTo(6) : 0U});
					}
				}
				boxes.push_back(ruledStorageContainer(at, std::move(rules)));
				for (const EntityID hauler : haulers) {
					remember(hauler, at, "StorageContainer", assets::CapabilityType::Storage);
				}
			}
			uint32_t laid = 0;
			for (uint32_t pile = 6 + upTo(8); pile > 0; --pile) {
				const uint32_t  units = 1 + upTo(2);
				const glm::vec2 at = somewhere(); // on its own, for the same places whichever argument a compiler takes first
				lay(haulers, at, assets::AssetRegistry::Get().getDefNameId(items[upTo(2)]), units);
				laid += units;
			}
			for (uint32_t bush = upTo(2); bush > 0; --bush) {
				const glm::vec2 at = somewhere();
				remember(haulers[upTo(1)], at, "StickBush", assets::CapabilityType::Harvestable);
			}
			struct Walk {
				world::WorldPoint			   source;
				uint32_t					   held = 0;
				std::vector<world::WorldPoint> turnedFrom;
				int							   idleFrames = 0;
				int							   unclaimedFrames = 0;
				int							   pastMinimumFrames = 0;
				EmptyPutWatch				   puts;
			};
			std::vector<StorageRule> soonest;
			for (const char* item : items) {
				soonest.push_back({.defName = item, .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Critical, .minAmount = 5});
			}
			const EntityID onIsland = ruledStorageContainer(kIsland, std::move(soonest));
			nav->finishPendingBuilds();
			std::array<Walk, 2> walks;
			ClaimIndex			scratch;
			const auto			in = [&] {
				uint32_t all = 0;
				for (const EntityID box : boxes) {
					all += stored(box, "Stone") + stored(box, "Stick") + stored(box, "Wood");
				}
				return all;
			};
			for (int frame = 0; frame < 12000 && in() < laid; ++frame) {
				world->update(0.016F);
				const auto violation = ai->claimIndex().findViolation(*world, scratch);
				ASSERT_FALSE(violation.has_value()) << "frame " << frame << ", " << *violation;
				for (std::size_t each = 0; each < haulers.size(); ++each) {
					Task&	 task = *getTask(haulers[each]);
					Walk&	 walk = walks[each];
					uint32_t held = 0;
					int		 kinds = 0;
					bool	 unclaimed = false;
					bool	 pastMinimum = false;
					std::set<uint64_t> roots;
					for (const char* item : items) {
						const uint32_t units = carried(haulers[each], item);
						const uint32_t itemId = assets::AssetRegistry::Get().getDefNameId(item);
						uint32_t	   claimed = 0;
						const auto	   read = [&](const auto& claims) {
							for (const Claim& claim : claims) {
								if (claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == itemId) {
									claimed += claim.quantity();
									roots.insert(claim.target().goalId());
								}
							}
						};
						read(task.claims);
						for (const SuspendedWork& record : task.load) {
							read(record.claims);
						}
						held += units;
						kinds += units > 0 ? 1 : 0;
						const bool forMinimum = containerBoundFor(task, itemId) != kInvalidEntity;
						unclaimed = unclaimed || (claimed < units && !forMinimum);
						pastMinimum = pastMinimum || (claimed < units && forMinimum);
					}
					mixed += kinds > 1 ? 1 : 0;
					armfulMixed += kinds > 1 && carried(haulers[each], "Wood") > 0 ? 1 : 0;
					ASSERT_TRUE(held == 0 || roots.size() <= 1U) << "frame " << frame << ", a load for two containers";
					// Goods left from a put are claimed by the decision after it. A minimum claims no more than it is short of, so what
					// he cut or picked up past one has no claim until the fill is in, the length of a walk.
					walk.unclaimedFrames = unclaimed ? walk.unclaimedFrames + 1 : 0;
					ASSERT_LE(walk.unclaimedFrames, 1) << "frame " << frame << ", goods on hauler " << each << " unclaimed";
					walk.pastMinimumFrames = pastMinimum ? walk.pastMinimumFrames + 1 : 0;
					ASSERT_LT(walk.pastMinimumFrames, 600) << "frame " << frame << ", goods past a minimum on hauler " << each << " unclaimed";
					walk.idleFrames = held > 0 && task.chain.entryKind != ChainEntryKind::Work ? walk.idleFrames + 1 : 0;
					ASSERT_LT(walk.idleFrames, 100) << "frame " << frame << ", hauler " << each << " stands about with goods";

					const bool fetches = task.chain.entryKind == ChainEntryKind::Work && !task.chain.goodsTaken && !onWorkDelivery(task);
					if (held != walk.held) {
						walk.source = {};
						walk.held = held;
						walk.turnedFrom.clear();
					}
					if (held > 0 && fetches && task.chain.source.position != walk.source) {
						walk.turnedFrom.push_back(walk.source);
						walk.source = task.chain.source.position;
						ASSERT_EQ(std::ranges::count(walk.turnedFrom, walk.source), 0) << "frame " << frame << ", back to one he turned from";
					}
					if (task.state == TaskState::Moving) {
						auto& at = *world->getComponent<Location>(haulers[each]);
						const auto		way = glm::vec2(world::offset(at.point, task.targetPosition));
						constexpr float kStep = 0.5F;
						if (glm::length(way) <= kStep) {
							ecs::setPosition(*world, haulers[each], task.targetPosition);
							task.state = TaskState::Arrived;
						} else {
							ecs::setPosition(*world, haulers[each], at.point + glm::normalize(way) * kStep);
						}
					}
					ASSERT_FALSE(walk.puts.triesAgain(task, held)) << "frame " << frame << ", hauler " << each << " put nothing down and tries again";
				}
			}
			EXPECT_GE(in(), laid);
			EXPECT_EQ(dropped, 0U);
			EXPECT_TRUE(world->getComponent<Inventory>(onIsland)->items.empty());
		}
		EXPECT_GT(mixed, 0);
		EXPECT_GT(armfulMixed, 0) << "no armful went with small goods";
	}

	// His Stones and Sticks each have a slot in the box when he sets out in, and one slot is left when he gets there: one kind goes
	// in, and the other to a box that has room, or on the ground where there is none.
	TEST_F(HaulingScoreTest, TwoKindsAndOneLastSlot) {
		for (const bool another : {true, false}) {
			SCOPED_TRACE(another ? "another box has room" : "no other box");
			startOver();
			uint32_t dropped = 0;
			ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { dropped += quantity; }));
			const std::vector<StorageRule> both{
				{.defName = "Stone", .category = assets::ItemCategory::RawMaterial}, {.defName = "Stick", .category = assets::ItemCategory::RawMaterial}
			};
			const EntityID				  box = ruledStorageContainer({0.0F, 0.0F}, both, 2);
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			lay(hauler, {20.0F, 0.0F}, stoneId, 2);
			ASSERT_TRUE(lift(hauler, "Stone", 2));
			lay(hauler, {22.0F, 0.0F}, stickId, 2);
			letEverybodyDecide();
			ASSERT_TRUE(lift(hauler, "Stick", 2));
			letEverybodyDecide();
			ASSERT_TRUE(bringsIn(hauler[0]));
			ASSERT_EQ(getTask(hauler[0])->load.size(), 1U);
			EntityID other = kInvalidEntity;
			if (another) {
				other = ruledStorageContainer({0.0F, 20.0F}, both);
				remember(hauler[0], {0.0F, 20.0F}, "StorageContainer", assets::CapabilityType::Storage);
			}
			addItem(*world->getComponent<Inventory>(box), "Wood", 1);
			ecs::storageChanged(*world);

			const auto elsewhere = [&] { return another ? stored(other, "Stone") + stored(other, "Stick") : dropped; };
			EXPECT_TRUE(runUntil([&] { return stored(box, "Stone") + stored(box, "Stick") == 2U && elsewhere() == 2U; }, 2000));
			EXPECT_EQ(carried(hauler[0], "Stone") + carried(hauler[0], "Stick"), 0U);
		}
	}

	// Another kind joins under the limit more of the same does, and brings his whole load's hurry with it: past that he goes in,
	// or comes back for it. One that scores best but doesn't join sends him in before he adds more of what he has.
	TEST_F(HaulingScoreTest, AnotherKindJoinsOnlyWhereItIsWorthTheWalkItAdds) {
		struct Case {
			const char* name;
			float		stickMeters;
			bool		adds;
			uint32_t	stoneMinimum = 0; // all of it in his hands
			double		stickHours = 0.0;
			float		stoneMeters = 0.0F; // another stone, 0 for none
		};
		for (const Case& each : {
				 Case{"a stick near by", 45.0F, true},
				 Case{"a stick too far", 55.0F, false},
				 Case{"stones an empty box needs in hand, a stick near by", 6.0F, true, 10},
				 Case{"the same, a stick a little too far", 13.0F, false, 10},
				 Case{"a stone he would add", 0.0F, true, 0, 0.0, 47.0F},
				 Case{"the same, beside a stick too far that has waited", 55.0F, false, 0, 48.0, 47.0F},
			 }) {
			SCOPED_TRACE(each.name);
			startOver();
			ASSERT_TRUE(stockFromAnywhere());
			const EntityID box = boxFor({0.0F, 0.0F}, "Stone", 0, each.stoneMinimum);
			world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = "Stick", .category = assets::ItemCategory::RawMaterial});
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			const uint32_t inHand = std::max(each.stoneMinimum, 1U);
			lay(hauler, {20.0F, 0.0F}, stoneId, inHand);
			ASSERT_TRUE(lift(hauler, "Stone", inHand));
			if (each.stickMeters > 0.0F) {
				hasWaited(lay(hauler, {20.0F + each.stickMeters, 0.0F}, stickId, 1), each.stickHours);
			}
			if (each.stoneMeters > 0.0F) {
				lay(hauler, {20.0F + each.stoneMeters, 0.0F}, stoneId, 1);
			}
			letEverybodyDecide();
			EXPECT_EQ(goesForAnother(hauler[0], "Stone"), each.adds);
			EXPECT_EQ(bringsIn(hauler[0]), !each.adds);
			if (each.adds && each.stickMeters > 0.0F) {
				ASSERT_EQ(getTask(hauler[0])->load.size(), 1U);
				EXPECT_EQ(getTask(hauler[0])->load[0].boundFor, each.stoneMinimum > 0 ? box : kInvalidEntity) << "stones for a minimum are still for it";
			}
		}
	}

	// His arms full, small goods for the same box would still fit; but another box is short of a Log his arms could take next, so he
	// goes in first.
	TEST_F(HaulingScoreTest, SmallGoodsWaitForWhatHisArmsAreWantedFor) {
		registerItem("Log", 2, 2.5F);
		const uint32_t logId = assets::AssetRegistry::Get().getDefNameId("Log");
		const EntityID box = boxFor({0.0F, 0.0F}, "Wood", 0);
		world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = "Stone", .category = assets::ItemCategory::RawMaterial});
		boxFor({0.0F, 5.0F}, "Log", 0, 1);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(hauler[0], {0.0F, 5.0F}, "StorageContainer", assets::CapabilityType::Storage);
		world->getComponent<Inventory>(hauler[0])->carryCapacityKg = 200.0F;
		lay(hauler, {20.0F, 0.0F}, woodId, 40);
		ASSERT_TRUE(lift(hauler, "Wood"));
		lay(hauler, {24.0F, 0.0F}, stoneId, 2);
		lay(hauler, {24.0F, 5.0F}, logId, 1);
		letEverybodyDecide();
		EXPECT_TRUE(bringsIn(hauler[0]));
	}

	// A pile he can carry only some of doesn't join: he goes in, and comes back with room for all of it.
	TEST_F(HaulingScoreTest, APileTooBigForTheRoomHeHasDoesNotJoin) {
		for (const bool fits : {true, false}) {
			SCOPED_TRACE(fits ? "it all fits" : "some of it fits");
			startOver();
			registerItem("Ore", 1, 12.0F);
			const uint32_t oreId = assets::AssetRegistry::Get().getDefNameId("Ore");
			const EntityID box = boxFor({0.0F, 0.0F}, "Stone", 0);
			world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = "Ore", .category = assets::ItemCategory::RawMaterial});
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			world->getComponent<Inventory>(hauler[0])->carryCapacityKg = 36.0F;
			lay(hauler, {20.0F, 0.0F}, stoneId, 1);
			ASSERT_TRUE(lift(hauler, "Stone"));
			lay(hauler, {23.0F, 0.0F}, oreId, fits ? 2 : 3);
			letEverybodyDecide();
			EXPECT_EQ(goesForAnother(hauler[0], "Stone"), fits);
			EXPECT_EQ(bringsIn(hauler[0]), !fits);
		}
	}

	// What he has too little room for may be cheap to come back for though he never thought of taking it now: beside the
	// container, it keeps him from adding a pile that comes to more a unit than a trip out for it.
	TEST_F(HaulingScoreTest, ThePileBesideTheContainerIsWhatHeWouldComeBackFor) {
		for (const bool besideContainer : {false, true}) {
			SCOPED_TRACE(besideContainer ? "eight beside the container" : "eight beside him alone");
			startOver();
			registerItem("Ore", 1, 2.5F);
			const uint32_t oreId = assets::AssetRegistry::Get().getDefNameId("Ore");
			boxFor({0.0F, 0.0F}, "Ore", 0);
			const std::array<EntityID, 1> hauler{createColonist({40.0F, 0.0F})};
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			world->getComponent<Inventory>(hauler[0])->carryCapacityKg = 25.0F;
			lay(hauler, {40.0F, 0.0F}, oreId, 8);
			ASSERT_TRUE(lift(hauler, "Ore", 8));
			lay(hauler, {41.0F, 0.0F}, oreId, 8);
			if (besideContainer) {
				lay(hauler, {-4.0F, 0.0F}, oreId, 8);
			}
			lay(hauler, {20.0F, 11.0F}, oreId, 2);
			letEverybodyDecide();
			EXPECT_EQ(goesForAnother(hauler[0], "Ore"), !besideContainer);
			EXPECT_EQ(bringsIn(hauler[0]), besideContainer);
		}
	}

	// A pile laid down for the container is favored, by less the more units he would come back for, and other work may yet raise
	// those: the nearest pile nobody favors is noted beside it.
	TEST_F(HaulingScoreTest, TheFavoredPileAndTheNearerPlainOneAreBothWhatHeMightComeBackFor) {
		registerItem("Ore", 1, 2.5F);
		const uint32_t oreId = assets::AssetRegistry::Get().getDefNameId("Ore");
		const EntityID box = boxFor({0.0F, 0.0F}, "Ore", 0, 40);
		const std::array<EntityID, 1> hauler{createColonist({40.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		world->getComponent<Inventory>(hauler[0])->carryCapacityKg = 25.0F;
		lay(hauler, {40.0F, 0.0F}, oreId, 8);
		ASSERT_TRUE(lift(hauler, "Ore", 8));
		lay(hauler, {41.0F, 0.0F}, oreId, 8);
		lay(hauler, {20.0F, 11.0F}, oreId, 2);
		lay(hauler, {-4.0F, 0.0F}, oreId, 8);
		world->getComponent<ResourceStack>(lay(hauler, {-6.0F, 0.0F}, oreId, 8))->boundFor = box;
		std::vector<float> walks;
		for (int frame = 0; frame < 150 && walks.empty(); ++frame) {
			world->update(0.016F);
			walks = NoRoomPruning::walksBackIn(*world);
		}
		constexpr float kSecondsPerMeter = 30.0F; // at 2 m a second, a game minute each second
		for (const float meters : {4.0F, 6.0F}) {
			EXPECT_TRUE(std::ranges::any_of(walks, [&](float seconds) {
				return std::abs(seconds - (meters * kSecondsPerMeter)) < kSecondsPerMeter / 2.0F;
			})) << meters << " m from the container, of " << ::testing::PrintToString(walks);
		}
	}

	// Between two puts, or before the first, whichever of his goods goes in first, his armful waits in his arms for its own turn.
	TEST_F(HaulingScoreTest, AnArmfulForStorageStaysInHisArmsWhileHePutsHisOtherGoodsIn) {
		enum class After : uint8_t { Split, Refused, Drafted, Destroyed };
		struct Case {
			const char* name;
			After		after;
		};
		for (const Case& each :
			 {Case{"the box takes two of it", After::Split}, Case{"the box takes no more of it", After::Refused},
			  Case{"the player had him", After::Drafted}, Case{"the box is gone", After::Destroyed}}) {
			SCOPED_TRACE(each.name);
			startOver();
			uint32_t dropped = 0;
			ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { dropped += quantity; }));
			const bool	   split = each.after == After::Split;
			const EntityID box = boxFor({0.0F, 0.0F}, "Wood", 0, split ? 2 : 0);
			world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = "Stone", .category = assets::ItemCategory::RawMaterial});
			const EntityID other = boxFor({0.0F, 20.0F}, "Wood", 0, split ? 10 : 0);
			world->getComponent<StorageConfiguration>(other)->rules.push_back({.defName = "Stone", .category = assets::ItemCategory::RawMaterial});
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			world->getComponent<Inventory>(hauler[0])->carryCapacityKg = 200.0F;
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			remember(hauler[0], {0.0F, 20.0F}, "StorageContainer", assets::CapabilityType::Storage);
			lay(hauler, {20.0F, 0.0F}, stoneId, 2);
			ASSERT_TRUE(lift(hauler, "Stone", 2));
			alsoCarries(hauler[0], woodId, 12, box, split);
			letEverybodyDecide();
			ASSERT_TRUE(bringsIn(hauler[0]));
			switch (each.after) {
				case After::Split:
					ASSERT_TRUE(runUntil([&] { return stored(box, "Wood") > 0U; }));
					ASSERT_EQ(stored(box, "Wood"), 2U);
					ASSERT_EQ(stored(box, "Stone"), 0U) << "the Stones went first";
					break;
				case After::Refused:
					world->getComponent<StorageConfiguration>(box)->refuseItem("Wood", assets::ItemCategory::RawMaterial);
					ecs::storageChanged(*world);
					break;
				case After::Drafted:
					ai->enterControl(hauler[0]);
					world->update(0.016F);
					ai->releaseControl(hauler[0]);
					break;
				case After::Destroyed:
					world->destroyEntity(box);
					ecs::storageChanged(*world);
					break;
			}
			const auto in = [&](const char* item) { return (world->isAlive(box) ? stored(box, item) : 0U) + stored(other, item); };
			if (each.after != After::Split) {
				ASSERT_TRUE(runUntil([&] { return in("Stone") + in("Wood") > 0U; }));
				ASSERT_EQ(in("Wood"), 0U) << "the Wood went first";
			}
			EXPECT_TRUE(runUntil([&] { return in("Stone") == 2U && in("Wood") == 12U; }));
			EXPECT_EQ(dropped, 0U);
		}
	}

	// His arms free, he lifts as much of a pile too big for them now as he would with his load down.
	TEST_F(HaulingScoreTest, APileOfMoreThanAnArmfulJoins) {
		for (const bool smaller : {false, true}) {
			SCOPED_TRACE(smaller ? "a small one behind it" : "alone");
			startOver();
			const EntityID box = boxFor({0.0F, 0.0F}, "Stone", 0);
			world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = "Wood", .category = assets::ItemCategory::RawMaterial});
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			world->getComponent<Inventory>(hauler[0])->carryCapacityKg = 200.0F;
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			lay(hauler, {20.0F, 0.0F}, stoneId, 1);
			ASSERT_TRUE(lift(hauler, "Stone"));
			const uint32_t armful = ecs::pickupUnitsThatFit(*world->getComponent<Inventory>(hauler[0]), assets::AssetRegistry::Get(), "Wood", 0.0F);
			lay(hauler, {23.0F, 0.0F}, woodId, 2 * armful);
			if (smaller) {
				lay(hauler, {26.0F, 0.0F}, woodId, 1);
			}
			letEverybodyDecide();
			ASSERT_TRUE(goesForAnother(hauler[0], "Stone"));
			EXPECT_EQ(getTask(hauler[0])->chain.goal.item, woodId);
			ASSERT_TRUE(runUntil([&] { return stored(box, "Stone") + stored(box, "Wood") > 0U; }));
			EXPECT_EQ(carried(hauler[0], "Wood") + stored(box, "Wood"), armful);
		}
	}

	// With room left for three sticks, twenty near him hide no two a little farther on. Those he adds with one stone on him. With
	// eight he leaves them, as once those are down he can lift so many that coming back costs less a stick.
	TEST_F(HaulingScoreTest, APileHeCantLiftAllOfHidesNoSmallerOneThatFits) {
		struct Case {
			uint32_t stones;
			bool	 smaller;
			bool	 adds;
		};
		for (const Case& each : {Case{1, false, false}, Case{1, true, true}, Case{8, true, false}}) {
			SCOPED_TRACE(std::to_string(each.stones) + (each.smaller ? ", a small one behind it" : ", alone"));
			startOver();
			const EntityID box = boxFor({0.0F, 0.0F}, "Stone", 0);
			world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = "Stick", .category = assets::ItemCategory::RawMaterial});
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			lay(hauler, {20.0F, 0.0F}, stoneId, each.stones);
			ASSERT_TRUE(lift(hauler, "Stone", each.stones));
			Inventory&	his = *world->getComponent<Inventory>(hauler[0]);
			const auto& registry = assets::AssetRegistry::Get();
			const auto	sticksThatFit = [&] { return ecs::pickupUnitsThatFit(his, registry, "Stick", ecs::carriedCargoMassKg(his, registry)); };
			for (his.carryCapacityKg = 0.0F; sticksThatFit() < 3;) {
				his.carryCapacityKg += 0.05F;
			}
			ASSERT_EQ(sticksThatFit(), 3U);
			lay(hauler, {23.0F, 0.0F}, stickId, 20);
			if (each.smaller) {
				lay(hauler, {26.0F, 0.0F}, stickId, 2);
			}
			letEverybodyDecide();
			ASSERT_EQ(goesForAnother(hauler[0], "Stone"), each.adds);
			EXPECT_EQ(bringsIn(hauler[0]), !each.adds);
			if (each.adds) {
				EXPECT_EQ(getTask(hauler[0])->chain.source.position, fromLanding(26.0F, 0.0F));
				ASSERT_TRUE(runUntil([&] { return stored(box, "Stone") > 0U; }));
				EXPECT_EQ(carried(hauler[0], "Stick") + stored(box, "Stick"), 2U);
			}
		}
	}

	// A load goes into the container it set out for, which is short of nothing, but for the kind another is short of: that is
	// weighed there, and goes on.
	TEST_F(HaulingScoreTest, AKindAnotherContainerIsShortOfGoesOnFromOneThatIsNot) {
		const EntityID box = boxFor({0.0F, 0.0F}, "Stone", 0);
		world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = "Stick", .category = assets::ItemCategory::RawMaterial});
		const EntityID				  other = boxFor({0.0F, 20.0F}, "Stick", 0, 3);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(hauler[0], {0.0F, 20.0F}, "StorageContainer", assets::CapabilityType::Storage);
		lay(hauler, {20.0F, 0.0F}, stoneId, 2);
		ASSERT_TRUE(lift(hauler, "Stone", 2));
		alsoCarries(hauler[0], stickId, 5, box);
		letEverybodyDecide();
		ASSERT_TRUE(bringsIn(hauler[0]));
		ASSERT_EQ(getTask(hauler[0])->chain.destination.entity(), box);
		ASSERT_TRUE(runUntil([&] { return stored(box, "Stick") > 0U; }));
		EXPECT_EQ(stored(box, "Stick"), 2U);
		EXPECT_EQ(carried(hauler[0], "Stick"), 3U);
		EXPECT_TRUE(runUntil([&] { return stored(box, "Stone") == 2U && stored(other, "Stick") == 3U; }));
	}

	// A full armful goes with small goods for the same box, and nothing is set down.
	TEST_F(HaulingScoreTest, SmallGoodsGoWithAFullArmful) {
		uint32_t dropped = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { dropped += quantity; }));
		const EntityID box = boxFor({0.0F, 0.0F}, "Wood", 0);
		world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = "Stone", .category = assets::ItemCategory::RawMaterial});
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		world->getComponent<Inventory>(hauler[0])->carryCapacityKg = 200.0F;
		lay(hauler, {20.0F, 0.0F}, woodId, 40);
		lay(hauler, {24.0F, 0.0F}, stoneId, 2);
		ASSERT_TRUE(lift(hauler, "Wood"));
		const uint32_t armful = carried(hauler[0], "Wood");
		ASSERT_EQ(ecs::pickupUnitsThatFit(*world->getComponent<Inventory>(hauler[0]), assets::AssetRegistry::Get(), "Wood", 0.0F), 0U);
		ASSERT_TRUE(runUntil([&] { return stored(box, "Wood") + stored(box, "Stone") > 0U; }));
		EXPECT_EQ(carried(hauler[0], "Wood") + stored(box, "Wood"), armful);
		EXPECT_EQ(carried(hauler[0], "Stone") + stored(box, "Stone"), 2U);
		EXPECT_EQ(dropped, 0U);
	}

	// Two heavy kinds leave no room for the Anvil another box is short of, which he could lift with both down: he brings them in
	// rather than add a Stick, and goes for it next.
	TEST_F(HaulingScoreTest, HeGoesInForWhatOnlyHisWholeLoadStandsInTheWayOf) {
		for (const char* heavy : {"Ore", "Clay", "Anvil"}) {
			registerItem(heavy, 1, std::string(heavy) == "Anvil" ? 30.0F : 12.0F);
		}
		const auto	   id = [](const char* name) { return assets::AssetRegistry::Get().getDefNameId(name); };
		const EntityID box = boxFor({0.0F, 0.0F}, "Ore", 0);
		for (const char* item : {"Clay", "Stick"}) {
			world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = item, .category = assets::ItemCategory::RawMaterial});
		}
		const EntityID				  anvils = boxFor({0.0F, 5.0F}, "Anvil", 0, 1);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(hauler[0], {0.0F, 5.0F}, "StorageContainer", assets::CapabilityType::Storage);
		lay(hauler, {20.0F, 0.0F}, id("Ore"), 1);
		ASSERT_TRUE(lift(hauler, "Ore"));
		lay(hauler, {21.0F, 0.0F}, id("Clay"), 1);
		letEverybodyDecide();
		ASSERT_TRUE(lift(hauler, "Clay"));
		lay(hauler, {23.0F, 0.0F}, stickId, 1);
		lay(hauler, {20.0F, 5.0F}, id("Anvil"), 1);
		letEverybodyDecide();
		ASSERT_EQ(carried(hauler[0], "Ore"), 1U);
		EXPECT_TRUE(bringsIn(hauler[0]));
		ASSERT_TRUE(runUntil([&] { return stored(anvils, "Anvil") == 1U; }));
		EXPECT_EQ(stored(box, "Ore") + stored(box, "Clay"), 2U);
		EXPECT_EQ(stored(box, "Stick"), 0U);
	}

	// Two kinds that cost him near enough the same, one either side of him: he takes one and then the other, and never turns
	// from the one he set out for though his steps bring the other's score up and down.
	TEST_F(HaulingScoreTest, TwoNearEqualKindsDoNotTurnHimBack) {
		const EntityID box = boxFor({0.0F, 0.0F}, "Wood", 0);
		for (const char* item : {"Stone", "Stick"}) {
			world->getComponent<StorageConfiguration>(box)->rules.push_back({.defName = item, .category = assets::ItemCategory::RawMaterial});
		}
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		lay(hauler, {20.0F, 0.0F}, woodId, 1);
		ASSERT_TRUE(lift(hauler, "Wood"));
		lay(hauler, {20.0F, 10.0F}, stoneId, 1);
		lay(hauler, {20.0F, -10.1F}, stickId, 1);
		letEverybodyDecide();
		ASSERT_TRUE(goesForAnother(hauler[0], "Wood"));
		const uint32_t first = getTask(hauler[0])->chain.goal.item;
		const char*	   firstName = first == stoneId ? "Stone" : "Stick";
		for (int step = 0; step < 100 && carried(hauler[0], firstName) == 0U; ++step) {
			Task& task = *getTask(hauler[0]);
			if (task.state == TaskState::Moving) {
				const world::WorldPoint at = world->getComponent<Location>(hauler[0])->point;
				const auto				way = glm::vec2(world::offset(at, task.targetPosition));
				const bool				there = glm::length(way) <= 0.5F;
				ecs::setPosition(*world, hauler[0], there ? task.targetPosition : at + glm::normalize(way) * 0.5F);
				task.state = there ? TaskState::Arrived : task.state;
			}
			decide(hauler[0]);
			ASSERT_EQ(getTask(hauler[0])->chain.goal.item, first) << "step " << step;
			for (int frame = 0; frame < 20; ++frame) {
				world->update(0.016F);
			}
		}
		EXPECT_EQ(carried(hauler[0], firstName), 1U);
		ASSERT_TRUE(runUntil([&] { return stored(box, "Stone") + stored(box, "Stick") + stored(box, "Wood") > 0U; }));
		EXPECT_EQ(carried(hauler[0], "Stone") + stored(box, "Stone") + carried(hauler[0], "Stick") + stored(box, "Stick"), 2U);
	}

	// After a need he may add another kind again, though he had set out in with what he holds.
	TEST_F(HaulingScoreTest, ANeedEndsHisSettingOutIn) {
		const EntityID box = ruledStorageContainer(
			{0.0F, 0.0F},
			{{.defName = "Stone", .category = assets::ItemCategory::RawMaterial}, {.defName = "Stick", .category = assets::ItemCategory::RawMaterial}}
		);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		lay(hauler, {20.0F, 0.0F}, stoneId, 1);
		ASSERT_TRUE(lift(hauler, "Stone"));
		letEverybodyDecide();
		ASSERT_TRUE(bringsIn(hauler[0]));
		lay(hauler, {22.0F, 0.0F}, stickId, 1);
		letEverybodyDecide();
		ASSERT_TRUE(bringsIn(hauler[0])) << "he turned back once he had set out in";
		Need& digestion = world->getComponent<NeedsComponent>(hauler[0])->get("digestion");
		digestion.value = 5.0F;
		decide(hauler[0]);
		ASSERT_NE(getTask(hauler[0])->chain.needs, 0U);
		digestion.value = 100.0F;
		getTask(hauler[0])->clear();
		decide(hauler[0]);
		EXPECT_TRUE(goesForAnother(hauler[0], "Stone"));
		ASSERT_TRUE(runUntil([&] { return stored(box, "Stone") + stored(box, "Stick") > 0; }));
		EXPECT_EQ(carried(hauler[0], "Stick") + stored(box, "Stick"), 1U);
	}

	// Asleep with two kinds on him he claims neither, so what he brought is anyone's to fetch; awake he brings both in.
	TEST_F(HaulingScoreTest, HeSleepsWithTwoKindsOnHim) {
		const EntityID box = ruledStorageContainer(
			{0.0F, 0.0F},
			{{.defName = "Stone", .category = assets::ItemCategory::RawMaterial}, {.defName = "Stick", .category = assets::ItemCategory::RawMaterial}}
		);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		makeHuman(hauler[0]);
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		lay(hauler, {20.0F, 0.0F}, stoneId, 1);
		ASSERT_TRUE(lift(hauler, "Stone"));
		lay(hauler, {22.0F, 0.0F}, stickId, 1);
		letEverybodyDecide();
		ASSERT_TRUE(lift(hauler, "Stick"));
		Need& energy = world->getComponent<NeedsComponent>(hauler[0])->get("energy");
		energy.value = 5.0F;
		decide(hauler[0]);
		ASSERT_TRUE(running(hauler[0], "human/sleep"));
		EXPECT_EQ(getTask(hauler[0])->load.size(), 2U);
		EXPECT_EQ(indexedClaimsOf(hauler[0]), 0U);
		getTask(hauler[0])->clear();
		energy.value = 100.0F;
		EXPECT_TRUE(runUntil([&] { return stored(box, "Stone") == 1U && stored(box, "Stick") == 1U; }));
	}

	// Berries he cut for a box with one slot beside his Stones' fill that slot and no more, however many the bush gave.
	TEST_F(HaulingScoreTest, FoodCutBesideOtherGoodsLeavesTheirSlot) {
		registerHarvestable("FullBerryBush", "Berry", 5, 5);
		const EntityID box = ruledStorageContainer(
			{0.0F, 0.0F},
			{{.defName = "Stone", .category = assets::ItemCategory::RawMaterial},
			 {.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .minAmount = 100}},
			2
		);
		const uint32_t				  berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		const uint32_t				  stack = static_cast<uint32_t>(assets::AssetRegistry::Get().getDefinition("Berry")->itemProperties->stackSize);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		// The goal to cut for opens once somebody knows a bush.
		const EntityID onlooker = createColonist({0.0F, 5.0F});
		world->addComponent<PlayerControlled>(onlooker, PlayerControlled{});
		remember(onlooker, {22.0F, 0.0F}, "FullBerryBush", assets::CapabilityType::Harvestable);
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		letEverybodyDecide();
		lay(hauler, {20.0F, 0.0F}, stoneId, 1);
		ASSERT_TRUE(lift(hauler, "Stone"));
		remember(hauler[0], {22.0F, 0.0F}, "FullBerryBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] {
			// Another fills the berries' stack but for two as he cuts.
			if (stored(box, "Berry") == 0U && world->getComponent<Action>(hauler[0])->isActive() && running(hauler[0], "cut_and_carry_in")) {
				addItem(*world->getComponent<Inventory>(box), "Berry", stack - 2U);
			}
			return carried(hauler[0], "Berry") > 0U;
		}));
		ASSERT_EQ(carried(hauler[0], "Stone"), 1U);
		uint32_t claimed = 0;
		for (const Claim& claim : getTask(hauler[0])->claims) {
			claimed += claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == berryId ? claim.quantity() : 0U;
		}
		EXPECT_EQ(claimed, 2U);
		EXPECT_TRUE(runUntil([&] { return stored(box, "Stone") == 1U; }));
	}

	// Two loads for a box twenty short, fifteen and twelve, with another seven short: each leaves room for what the other
	// brings, so between them they fill both and no more.
	TEST_F(HaulingScoreTest, TwoLoadsForOneShortageFillItOnce) {
		const EntityID near = boxFor({10.0F, 0.0F}, "Stick", 0, 20);
		const EntityID far = boxFor({70.0F, 0.0F}, "Stick", 0, 7);
		const std::array<EntityID, 2> haulers{createColonist({-3.0F, 0.0F}), createColonist({-3.0F, 4.0F})};
		lay({&haulers[0], 1}, {-3.0F, 0.0F}, stickId, 15);
		lay({&haulers[1], 1}, {-3.0F, 4.0F}, stickId, 12);
		ASSERT_TRUE(runUntil([&] { return stored(near, "Stick") + stored(far, "Stick") == 27U; }));
		EXPECT_EQ(stored(near, "Stick"), 20U);
		EXPECT_EQ(stored(far, "Stick"), 7U);
	}

	// Stones on him for a box that takes Sticks too. Sticks lying by, or on a bush, are his to fetch while the box has a slot
	// beside those his Stones will fill, on his haul or with a need between. With none he fetches none, though what he holds of
	// both still fills it.
	TEST_F(HaulingScoreTest, HeFetchesNothingForASlotTheGoodsInHisHandWillFill) {
		struct Case {
			const char* name;
			uint32_t	carries;
			uint32_t	there;
			uint32_t	slots;
			bool		inNeed;
			bool		fetches;
		};
		for (const Case& each :
			 {Case{"a Stone for the one slot", 1, 0, 1, false, false}, Case{"a slot beside his Stone's", 1, 0, 2, false, true},
			  Case{"a need took him off his Stone", 1, 0, 1, true, false}, Case{"his Stone goes on a stack there", 1, 5, 2, false, true},
			  Case{"more than a stack for two slots", 45, 0, 2, false, false}, Case{"more than a stack for three", 45, 0, 3, false, true}}) {
			for (const bool cut : {false, true}) {
				SCOPED_TRACE(::testing::Message() << each.name << (cut ? ", a bush" : ", a pile"));
				startOver();
				registerHarvestable("FullStickBush", "Stick", 1, 1);
				const EntityID box = ruledStorageContainer(
					{0.0F, 0.0F},
					{StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial},
					 StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 1}},
					each.slots
				);
				addItem(*world->getComponent<Inventory>(box), "Stone", each.there);
				const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
				remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
				lay(hauler, {20.0F, 0.0F}, stoneId, each.carries);
				ASSERT_TRUE(lift(hauler, "Stone", each.carries));
				Need& digestion = world->getComponent<NeedsComponent>(hauler[0])->get("digestion");
				if (each.inNeed) {
					digestion.value = 5.0F;
					decide(hauler[0]);
					ASSERT_EQ(getTask(hauler[0])->load.size(), 1U);
				}
				if (cut) {
					remember(hauler[0], {26.0F, 0.0F}, "FullStickBush", assets::CapabilityType::Harvestable);
				} else {
					lay(hauler, {26.0F, 0.0F}, stickId, 1);
				}
				letEverybodyDecide();
				const auto& options = world->getComponent<DecisionTrace>(hauler[0])->options;
				EXPECT_EQ(
					std::ranges::any_of(
						options,
						[&](const EvaluatedOption& option) {
							return option.chainItem == stickId && (option.status == OptionStatus::Available || option.status == OptionStatus::Selected);
						}
					),
					each.fetches
				);

				digestion.value = 100.0F;
				addItem(*world->getComponent<Inventory>(hauler[0]), "Stick", 1);
				ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(box)->freeSlots() == 0U; }));
			}
		}
	}

	// Three Sticks are on their way to a box that takes ten and is five short. Of the twelve another cuts for the two missing,
	// seven go in.
	TEST_F(HaulingScoreTest, ALoadLeavesRoomUnderTheMaximumForWhatOthersBring) {
		registerHarvestable("FullStickBush", "Stick", 12, 12);
		const EntityID box = boxFor({10.0F, 0.0F}, "Stick", 0, 5);
		world->getComponent<StorageConfiguration>(box)->rules.back().maxAmount = 10;
		const std::array<EntityID, 1> bringer{createColonist({0.0F, 10.0F})};
		lay(bringer, {-30.0F, 10.0F}, stickId, 3);
		ASSERT_EQ(setsOutOn(bringer[0]), "haul_from_pile");
		const EntityID cutter = createColonist({-3.0F, 0.0F});
		remember(cutter, {-3.0F, 0.0F}, "FullStickBush", assets::CapabilityType::Harvestable);
		for (int frame = 0; frame < 6000 && stored(box, "Stick") == 0U; ++frame) {
			world->update(0.016F);
			if (Task& task = *getTask(cutter); task.state == TaskState::Moving) {
				ecs::setPosition(*world, cutter, task.targetPosition);
				task.state = TaskState::Arrived;
			}
		}
		EXPECT_EQ(stored(box, "Stick"), 7U);
	}

	// Forty Sticks out of a Low box, for another's minimum of three. He goes on with the rest in one trip, to the High box that
	// names them and not to the nearer Critical one that takes them by category, and none is fetched again.
	TEST_F(HaulingScoreTest, APullIsSharedOutInOneTripAmongThoseThatMayPull) {
		const std::array<EntityID, 1> hauler{createColonist({0.0F, 0.0F})};
		const auto					  box = [&](glm::vec2 at, const char* item, StoragePriority level, uint32_t held, uint32_t minimum) {
			 const EntityID made = boxFor(at, item, 0, minimum);
			 addItem(*world->getComponent<Inventory>(made), "Stick", held);
			 world->getComponent<StorageConfiguration>(made)->rules.back().priority = level;
			 remember(hauler[0], at, "StorageContainer", assets::CapabilityType::Storage);
			 return made;
		};
		box({-20.0F, 0.0F}, "Stick", StoragePriority::Low, 40, 0);
		const EntityID low = box({10.0F, 0.0F}, "Stick", StoragePriority::Low, 0, 3);
		const EntityID high = box({20.0F, 0.0F}, "Stick", StoragePriority::High, 0, 0);
		box({12.0F, 0.0F}, "*", StoragePriority::Critical, 0, 0);
		ASSERT_TRUE(runUntil([&] { return stored(low, "Stick") > 0U; }));
		EXPECT_EQ(stored(low, "Stick"), 3U);
		EXPECT_EQ(carried(hauler[0], "Stick"), 37U);
		ASSERT_TRUE(runUntil([&] { return carried(hauler[0], "Stick") == 0U; }));
		EXPECT_EQ(stored(high, "Stick"), 37U);
		EXPECT_FALSE(runUntil([&] { return stored(low, "Stick") != 3U || stored(high, "Stick") != 37U; }, 2000));
	}

	// The pile cut for the box lies 100 m off, one like it at 3 m, and a bush at 30 m: he takes the first, and cuts nothing.
	TEST_F(HaulingScoreTest, AFarPileCutForTheMinimumIsTakenBeforeANearBush) {
		registerHarvestable("FullStickBush", "Stick", 5, 5);
		const EntityID				  box = boxFor({0.0F, 0.0F}, "Stick", 0, 5);
		const std::array<EntityID, 1> hauler{createColonist({0.0F, 0.0F})};
		world->getComponent<ResourceStack>(lay(hauler, {-100.0F, 0.0F}, stickId, 5))->boundFor = box;
		lay(hauler, {3.0F, 0.0F}, stickId, 5);
		remember(hauler[0], {0.0F, 30.0F}, "FullStickBush", assets::CapabilityType::Harvestable);
		ASSERT_EQ(setsOutOn(hauler[0]), "haul_from_pile");
		EXPECT_EQ(getTask(hauler[0])->chain.source.position, fromLanding(-100.0F, 0.0F));
	}

	// One Stick cut for the box lies 100 m off, and it is ten short: the ten at 3 m are the better load, bush or no bush.
	TEST_F(HaulingScoreTest, AFarScrapCutForTheMinimumHidesNoFullPile) {
		for (const bool bush : {false, true}) {
			SCOPED_TRACE(bush);
			startOver();
			registerHarvestable("FullStickBush", "Stick", 10, 10);
			const EntityID				  box = boxFor({0.0F, 0.0F}, "Stick", 0, 10);
			const std::array<EntityID, 1> hauler{createColonist({0.0F, 0.0F})};
			world->getComponent<ResourceStack>(lay(hauler, {-100.0F, 0.0F}, stickId, 1))->boundFor = box;
			lay(hauler, {3.0F, 0.0F}, stickId, 10);
			if (bush) {
				remember(hauler[0], {0.0F, 30.0F}, "FullStickBush", assets::CapabilityType::Harvestable);
			}
			ASSERT_EQ(setsOutOn(hauler[0]), "haul_from_pile");
			EXPECT_EQ(getTask(hauler[0])->chain.source.position, fromLanding(3.0F, 0.0F));
		}
	}

	// Sticks in hand for a box, and one more straight past him, which adds twice its distance to his walk in. While his load
	// leaves the box short he goes about 100 m out of his way for it, 23 m once the load covers all an empty box is short of,
	// and the less of the minimum that is, the farther. What he leaves he comes back for.
	TEST_F(HaulingScoreTest, HeAddsToHisLoadOnlyWhatIsWorthTheWalkItAdds) {
		struct Case {
			const char* name;
			uint32_t	held;
			uint32_t	minimum;
			uint32_t	inHand;
			float		stickMeters;
			bool		adds;
			bool		byCategory = false;
			uint32_t	othersBring = 0;
			bool		cuts = false;
		};
		for (const Case& each : {
				 Case{"all an empty box needs, a stick far off", 0, 10, 10, 100.0F, false},
				 Case{"the same, a stick near by", 0, 10, 10, 6.0F, true},
				 Case{"the same, a little too far", 0, 10, 10, 13.0F, false},
				 Case{"all a category needs", 0, 10, 10, 13.0F, false, true},
				 Case{"the last tenth", 90, 100, 10, 35.0F, true},
				 Case{"the last tenth, too far", 90, 100, 10, 42.0F, false},
				 Case{"half, and another brings the rest", 0, 20, 10, 15.0F, true, false, 10},
				 Case{"half, and another brings the rest, too far", 0, 20, 10, 25.0F, false, false, 10},
				 Case{"half, and nobody brings the rest", 0, 20, 10, 25.0F, true},
				 Case{"half, and a bush", 0, 20, 10, 45.0F, true, false, 0, true},
				 Case{"half, and a bush too far", 0, 20, 10, 55.0F, false, false, 0, true},
			 }) {
			SCOPED_TRACE(each.name);
			startOver();
			ASSERT_TRUE(stockFromAnywhere());
			registerHarvestable("FullStickBush", "Stick", 5, 5);
			const EntityID box = boxFor({0.0F, 0.0F}, each.byCategory ? "*" : "Stick", 0, each.minimum);
			addItem(*world->getComponent<Inventory>(box), "Stick", each.held);
			const glm::vec2 past{20.0F + each.stickMeters, 0.0F};
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			if (each.cuts) {
				// The goal to cut for opens once somebody knows a bush.
				const EntityID onlooker = createColonist({0.0F, 5.0F});
				world->addComponent<PlayerControlled>(onlooker, PlayerControlled{});
				remember(onlooker, past, "FullStickBush", assets::CapabilityType::Harvestable);
				letEverybodyDecide();
				ASSERT_FALSE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Harvest).empty());
			}
			lay(hauler, {20.0F, 0.0F}, stickId, each.inHand);
			if (each.othersBring > 0) {
				const std::array<EntityID, 1> other{createColonist({-20.0F, 0.0F})};
				lay(other, {-20.0F, 0.0F}, stickId, each.othersBring);
				ASSERT_TRUE(lift(std::array{hauler[0], other[0]}, "Stick", 10));
			} else {
				ASSERT_TRUE(lift(hauler, "Stick", each.inHand));
			}
			if (each.cuts) {
				remember(hauler[0], past, "FullStickBush", assets::CapabilityType::Harvestable);
			} else {
				lay(hauler, past, stickId, 1);
			}
			letEverybodyDecide();
			EXPECT_EQ(bringsIn(hauler[0]), !each.adds);
			if (!each.cuts) {
				EXPECT_EQ(goesForAnother(hauler[0], "Stick"), each.adds);
				const uint32_t all = each.held + each.inHand + each.othersBring + 1U;
				EXPECT_TRUE(runUntil([&] { return stored(box, "Stick") == all; })) << "he left it for good";
			}
		}
	}

	// Twenty stones 60 m past him cost less a stone than the one at 10 m, but add too much to his walk in: he adds the one.
	TEST_F(HaulingScoreTest, AFarBiggerPileHidesNoNearOneThatJoinsTheLoad) {
		ASSERT_TRUE(stockFromAnywhere());
		const EntityID				  box = boxFor({0.0F, 0.0F}, "Stone", 0);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		lay(hauler, {20.0F, 0.0F}, stoneId, 1);
		ASSERT_TRUE(lift(hauler, "Stone"));
		lay(hauler, {80.0F, 0.0F}, stoneId, 20);
		lay(hauler, {30.0F, 0.0F}, stoneId, 1);
		letEverybodyDecide();
		ASSERT_TRUE(goesForAnother(hauler[0], "Stone"));
		EXPECT_EQ(getTask(hauler[0])->chain.source.position, fromLanding(30.0F, 0.0F));
		EXPECT_TRUE(runUntil([&] { return stored(box, "Stone") == 22U; }));
	}

	// A cut of twenty 60 m past him costs less a stick to come back for than the one at 20 m, but adds too much to be set
	// against it: he adds the one.
	TEST_F(HaulingScoreTest, AFarCutHidesNoNearPileThatJoinsTheLoad) {
		registerHarvestable("BigStickBush", "Stick", 20, 20);
		boxFor({0.0F, 0.0F}, "Stick", 0, 25);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		const EntityID				  onlooker = createColonist({0.0F, 5.0F});
		world->addComponent<PlayerControlled>(onlooker, PlayerControlled{});
		remember(onlooker, {80.0F, 0.0F}, "BigStickBush", assets::CapabilityType::Harvestable);
		letEverybodyDecide();
		ASSERT_FALSE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Harvest).empty());
		lay(hauler, {20.0F, 0.0F}, stickId, 5);
		ASSERT_TRUE(lift(hauler, "Stick", 5));
		remember(hauler[0], {80.0F, 0.0F}, "BigStickBush", assets::CapabilityType::Harvestable);
		lay(hauler, {40.0F, 0.0F}, stickId, 1);
		letEverybodyDecide();
		ASSERT_TRUE(goesForAnother(hauler[0], "Stick"));
		EXPECT_EQ(getTask(hauler[0])->chain.source.position, fromLanding(40.0F, 0.0F));
	}

	// Another takes on the rest of the minimum once he is on his way to one more: his load is then all the box waits for, but
	// that counts from his next choice.
	TEST_F(HaulingScoreTest, WhatAnotherTakesOnDoesNotTurnHimFromASourceHeSetOutFor) {
		boxFor({0.0F, 0.0F}, "Stick", 0, 10);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		const std::array<EntityID, 1> other{createColonist({-20.0F, 0.0F})};
		lay(hauler, {20.0F, 0.0F}, stickId, 5);
		ASSERT_TRUE(lift(hauler, "Stick", 5));
		lay(hauler, {60.0F, 0.0F}, stickId, 1);
		letEverybodyDecide();
		ASSERT_TRUE(goesForAnother(hauler[0], "Stick"));
		ecs::setPosition(*world, hauler[0], fromLanding(30.0F, 0.0F));
		lay(other, {-25.0F, 0.0F}, stickId, 5);
		letEverybodyDecide();
		ASSERT_EQ(getTask(other[0])->chain.source.position, fromLanding(-25.0F, 0.0F));
		letEverybodyDecide();
		EXPECT_TRUE(goesForAnother(hauler[0], "Stick"));
		EXPECT_EQ(getTask(hauler[0])->chain.source.position, fromLanding(60.0F, 0.0F));
	}

	// He sets out for twenty stones that add 96 m, and a way round something takes him 4 m back, where they add 104 m. He goes
	// on for them, a lone stone nearer by or none.
	TEST_F(HaulingScoreTest, AWayRoundDoesNotTurnHimFromASourceHeSetOutFor) {
		for (const bool nearer : {false, true}) {
			SCOPED_TRACE(nearer);
			startOver();
			ASSERT_TRUE(stockFromAnywhere());
			boxFor({0.0F, 0.0F}, "Stone", 0);
			const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
			lay(hauler, {20.0F, 0.0F}, stoneId, 1);
			ASSERT_TRUE(lift(hauler, "Stone"));
			lay(hauler, {68.0F, 0.0F}, stoneId, 20);
			letEverybodyDecide();
			ASSERT_TRUE(goesForAnother(hauler[0], "Stone"));
			ecs::setPosition(*world, hauler[0], fromLanding(16.0F, 0.0F));
			if (nearer) {
				lay(hauler, {36.0F, 0.0F}, stoneId, 1);
			}
			letEverybodyDecide();
			EXPECT_TRUE(goesForAnother(hauler[0], "Stone"));
			EXPECT_EQ(getTask(hauler[0])->chain.source.position, fromLanding(68.0F, 0.0F));
			// A distance that costs nothing sets no limit.
			ASSERT_TRUE(loadTuningWith({{"<factor>300.0</factor>", "<factor>0</factor>"}, kStockFromAnywhere}));
			letEverybodyDecide();
			EXPECT_TRUE(goesForAnother(hauler[0], "Stone"));
		}
	}

	// With all an empty box needs in hand he sets out for a stick that adds 12 m, and then no longer knows of it. The only
	// other adds 100 m, which he would not have set out for: he brings his in.
	TEST_F(HaulingScoreTest, AFartherSourceTakesNoAllowanceFromTheOneHeSetOutFor) {
		boxFor({0.0F, 0.0F}, "Stick", 0, 10);
		const std::array<EntityID, 1> hauler{createColonist({20.0F, 0.0F})};
		lay(hauler, {20.0F, 0.0F}, stickId, 10);
		ASSERT_TRUE(lift(hauler, "Stick", 10));
		lay(hauler, {26.0F, 0.0F}, stickId, 1);
		letEverybodyDecide();
		ASSERT_TRUE(goesForAnother(hauler[0], "Stick"));
		lay(hauler, {70.0F, 0.0F}, stickId, 1);
		world->getComponent<Memory>(hauler[0])->forgetWorldEntity(fromLanding(26.0F, 0.0F), stickId);
		decide(hauler[0]);
		EXPECT_TRUE(bringsIn(hauler[0]));
	}

	// With all the box lacks in hand, a far Stick cut for it is worth no more than any other: he brings his in and goes for the
	// Stones the box beside it is short of. With less in hand he adds the Stick first.
	TEST_F(HaulingScoreTest, APileCutForTheMinimumIsWorthNoMoreOnceHisLoadCoversIt) {
		for (const uint32_t inHand : {10U, 5U}) {
			SCOPED_TRACE(inHand);
			startOver();
			makeTwoBoxes(0.0F, 0, 5, 10);
			const std::array<EntityID, 1> hauler{haulerWhoKnowsThem({0.0F, 0.0F}, 0.0F)};
			lay(hauler, {-3.0F, 0.0F}, stickId, inHand);
			ASSERT_TRUE(lift(hauler, "Stick", inHand));
			world->getComponent<ResourceStack>(lay(hauler, {-40.0F, 0.0F}, stickId, 1))->boundFor = stickBox;
			lay(hauler, {-6.0F, 0.0F}, stoneId, 5);
			letEverybodyDecide();
			EXPECT_EQ(bringsIn(hauler[0]), inHand == 10);
			EXPECT_EQ(goesForAnother(hauler[0], "Stick"), inHand == 5);
		}
	}

	// The ten he carries are the Critical box's, so the pile beside him cut for the Low one is worth as much as ever: he brings
	// his in and goes back for it, and doesn't add it to the Critical box's load.
	TEST_F(HaulingScoreTest, ALoadForAnotherContainerLeavesAPileCutForTheMinimumItsWorth) {
		const EntityID critical = boxFor({0.0F, 0.0F}, "Stick", 0, 10);
		world->getComponent<StorageConfiguration>(critical)->rules.back().priority = StoragePriority::Critical;
		const EntityID low = boxFor({60.0F, 0.0F}, "Stick", 0, 10);
		world->getComponent<StorageConfiguration>(low)->rules.back().priority = StoragePriority::Low;
		const std::array<EntityID, 1> hauler{createColonist({30.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(hauler[0], {60.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		lay(hauler, {30.0F, 0.0F}, stickId, 10);
		ASSERT_TRUE(lift(hauler, "Stick", 10));
		ASSERT_EQ(deliveryDestination(*getTask(hauler[0])), static_cast<uint64_t>(critical));
		world->getComponent<ResourceStack>(lay(hauler, {31.0F, 0.0F}, stickId, 10))->boundFor = low;
		letEverybodyDecide();
		EXPECT_TRUE(bringsIn(hauler[0]));
		EXPECT_EQ(deliveryDestination(*getTask(hauler[0])), static_cast<uint64_t>(critical));
		ASSERT_TRUE(runUntil([&] { return stored(critical, "Stick") + stored(low, "Stick") == 20U; }));
		EXPECT_EQ(stored(low, "Stick"), 10U);
	}

	// He set out with empty hands for a pile cut for the box. Another fills the box on his way, and he goes on, past the
	// Stones for an empty one.
	TEST_F(HaulingScoreTest, HeGoesOnForAPileCutForAMinimumOthersMeetOnHisWay) {
		makeTwoBoxes(0.0F, 0, 5, 5);
		const std::array<EntityID, 1> hauler{haulerWhoKnowsThem({0.0F, 0.0F}, 0.0F)};
		world->getComponent<ResourceStack>(lay(hauler, {-60.0F, 0.0F}, stickId, 5))->boundFor = stickBox;
		ASSERT_EQ(setsOutOn(hauler[0]), "haul_from_pile");
		addItem(*world->getComponent<Inventory>(stickBox), "Stick", 5);
		ecs::storageChanged(*world);
		lay(hauler, {-6.0F, 0.0F}, stoneId, 5);
		letEverybodyDecide();
		ASSERT_TRUE(scoreOf(hauler[0], stoneId).has_value());
		EXPECT_TRUE(running(hauler[0], "haul_from_pile"));
		EXPECT_EQ(getTask(hauler[0])->chain.goal.item, stickId);
	}

	// Another has the nearest pile cut for the box, so he goes for the next one cut for it, not for the one beside him.
	TEST_F(HaulingScoreTest, TheNextPileCutForTheMinimumIsTakenOnceTheNearestIsSpokenFor) {
		const EntityID				  box = boxFor({0.0F, 0.0F}, "Stick", 0, 10);
		const std::array<EntityID, 2> haulers{createColonist({0.0F, 0.0F}), createColonist({0.0F, 1.0F})};
		world->getComponent<ResourceStack>(lay(haulers, {-50.0F, 0.0F}, stickId, 5))->boundFor = box;
		world->getComponent<ResourceStack>(lay(haulers, {-60.0F, 0.0F}, stickId, 5))->boundFor = box;
		lay(haulers, {3.0F, 0.0F}, stickId, 5);
		ASSERT_EQ(setsOutOn(haulers[0]), "haul_from_pile");
		ASSERT_EQ(getTask(haulers[0])->chain.source.position, fromLanding(-50.0F, 0.0F));
		ASSERT_EQ(setsOutOn(haulers[1]), "haul_from_pile");
		EXPECT_EQ(getTask(haulers[1])->chain.source.position, fromLanding(-60.0F, 0.0F));
	}

	// Two pull fifteen each for a box twenty short and put down at once, five each, as either leaves room for the other. The
	// ten it still lacks come out of what they hold, though the Critical box beside it has fallen short on their way.
	TEST_F(HaulingScoreTest, TwoPullsPutDownTogetherStillFillTheMinimum) {
		const std::array<EntityID, 2> haulers{createColonist({0.0F, 0.0F}), createColonist({0.0F, 4.0F})};
		const auto					  box = [&](glm::vec2 at, StoragePriority level, uint32_t held, uint32_t minimum) {
			 const EntityID made = boxFor(at, "Stick", 0, minimum);
			 addItem(*world->getComponent<Inventory>(made), "Stick", held);
			 world->getComponent<StorageConfiguration>(made)->rules.back().priority = level;
			 for (const EntityID hauler : haulers) {
				 remember(hauler, at, "StorageContainer", assets::CapabilityType::Storage);
			 }
			 return made;
		};
		box({-20.0F, 0.0F}, StoragePriority::Low, 15, 0);
		box({-20.0F, 4.0F}, StoragePriority::Low, 15, 0);
		const EntityID low = box({10.0F, 0.0F}, StoragePriority::Low, 0, 20);
		const EntityID critical = box({12.0F, 0.0F}, StoragePriority::Critical, 0, 0);
		ASSERT_TRUE(runUntil([&] { return carried(haulers[0], "Stick") + carried(haulers[1], "Stick") == 30; }));
		world->getComponent<StorageConfiguration>(critical)->rules.back().minAmount = 40;
		ecs::storageChanged(*world);
		ASSERT_TRUE(runUntil([&] { return stored(low, "Stick") > 0U; }));
		ASSERT_EQ(stored(low, "Stick"), 10U) << "they did not put down together";
		ASSERT_TRUE(runUntil([&] { return stored(low, "Stick") + stored(critical, "Stick") == 30U; }));
		EXPECT_EQ(stored(low, "Stick"), 20U);
	}

	// Of two piles he could fill a minimum from, he takes the one cut for it, though the other is nearer.
	TEST_F(HaulingScoreTest, APileCutForTheMinimumIsTakenBeforeANearerOne) {
		const EntityID				  box = boxFor({40.0F, 0.0F}, "Stick", 0, 5);
		const std::array<EntityID, 1> hauler{createColonist({0.0F, 0.0F})};
		lay(hauler, {2.0F, 0.0F}, stickId, 5);
		world->getComponent<ResourceStack>(lay(hauler, {-4.0F, 0.0F}, stickId, 5))->boundFor = box;
		ASSERT_EQ(setsOutOn(hauler[0]), "haul_from_pile");
		EXPECT_EQ(getTask(hauler[0])->chain.source.position, fromLanding(-4.0F, 0.0F));
	}

	// Another fills the Low box while he is cutting for it: what he has cut goes to the better one.
	TEST_F(HaulingScoreTest, SticksCutForAMinimumAnotherMeetsCompeteByScore) {
		registerHarvestable("FullStickBush", "Stick", 5, 5);
		const EntityID critical = boxFor({0.0F, 0.0F}, "Stick", 40);
		world->getComponent<StorageConfiguration>(critical)->rules.back().priority = StoragePriority::Critical;
		const EntityID low = boxFor({100.0F, 0.0F}, "Stick", 0, 20);
		world->getComponent<StorageConfiguration>(low)->rules.back().priority = StoragePriority::Low;
		const std::array<EntityID, 1> cutter{createColonist({-3.0F, 0.0F})};
		remember(cutter[0], {-3.0F, 0.0F}, "FullStickBush", assets::CapabilityType::Harvestable);
		// He is at the bush still, not brought to the Low box as runUntil would.
		ASSERT_TRUE(lift(cutter, "Stick"));
		ASSERT_EQ(deliveryDestination(*getTask(cutter[0])), static_cast<uint64_t>(low));
		addItem(*world->getComponent<Inventory>(low), "Stick", 20);
		ecs::storageChanged(*world);
		ASSERT_TRUE(runUntil([&] { return carried(cutter[0], "Stick") == 0; }));
		EXPECT_EQ(stored(low, "Stick"), 20U);
		EXPECT_GT(stored(critical, "Stick"), 40U);
	}

	// A pile fetched for a minimum is bound the same way: the empty box scores best until he has the Sticks, and then the one
	// beside the pile is made Critical and does.
	TEST_F(HaulingScoreTest, APileFetchedForAMinimumGoesToTheBoxThatIsShort) {
		const EntityID nearBox = boxFor({5.0F, 0.0F}, "Stick", 0);
		world->getComponent<StorageConfiguration>(nearBox)->rules.back().priority = StoragePriority::High;
		const EntityID low = boxFor({100.0F, 0.0F}, "Stick", 0, 5);
		world->getComponent<StorageConfiguration>(low)->rules.back().priority = StoragePriority::Low;
		const std::array<EntityID, 1> hauler{createColonist({-60.0F, 0.0F})};
		lay(hauler, {0.0F, 0.0F}, stickId, 5);
		ASSERT_EQ(setsOutOn(hauler[0]), "haul_from_pile");
		ASSERT_EQ(deliveryDestination(*getTask(hauler[0])), static_cast<uint64_t>(low));
		ASSERT_TRUE(lift(hauler, "Stick"));
		ASSERT_EQ(deliveryDestination(*getTask(hauler[0])), static_cast<uint64_t>(low));
		world->getComponent<StorageConfiguration>(nearBox)->rules.back().priority = StoragePriority::Critical;
		ecs::storageChanged(*world);
		ASSERT_TRUE(runUntil([&] { return stored(low, "Stick") + stored(nearBox, "Stick") > 0; }));
		EXPECT_EQ(stored(low, "Stick"), 5U);
	}

	// Stones fetched for a craft that is cancelled were never for storage: they wait in his pack for a Stick close by that scores
	// better, and go in after it.
	TEST_F(HaulingScoreTest, WhatIsLeftOfACraftCompetesByScore) {
		const EntityID				  nearBox = boxFor({63.0F, 0.0F}, "Stick", 0);
		const EntityID				  station = makeStation({58.0F, 0.0F}, {{"Stone", 3}}, 1);
		const std::array<EntityID, 1> hauler{createColonist({60.0F, 0.0F})};
		remember(hauler[0], {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(hauler[0], {63.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		lay(hauler, {60.0F, 0.0F}, stoneId, 3);
		ASSERT_TRUE(lift(hauler, "Stone"));
		ASSERT_EQ(deliveryDestination(*getTask(hauler[0])), static_cast<uint64_t>(station));
		const EntityID box = boxFor({0.0F, 0.0F}, "Stone", 0);
		world->getComponent<WorkQueue>(station)->removeJob("Recipe_Flow");
		lay(hauler, {62.0F, 0.0F}, stickId, 1);
		ASSERT_TRUE(runUntil([&] { return stored(box, "Stone") + stored(nearBox, "Stick") > 0; }));
		EXPECT_EQ(stored(nearBox, "Stick"), 1U) << "he walked the stones in first";
		EXPECT_TRUE(runUntil([&] { return stored(box, "Stone") == 3; }));
	}

	// The spec's examples with empty hands, and a container one short whose goods are as near as the rest. He stands at the
	// containers, so each trip is twice the way to its goods.
	TEST_F(HaulingScoreTest, WithEmptyHandsHeChoosesAsTheSpecsExamplesSay) {
		struct Example {
			const char*		name;
			uint32_t		stones;
			uint32_t		stoneMinimum;
			StoragePriority stoneLevel;
			float			stoneMeters;
			float			stoneScore;
			uint32_t		stickMinimum;
			float			stickMeters;
			float			stickScore;
			bool			stick;
		};
		for (const Example& each : {
				 Example{"one short of twenty, or empty", 19, 20, StoragePriority::Medium, 30.0F, 907.5F, 20, 30.0F, 1050.0F, true},
				 Example{"Critical above its minimum, or empty", 5, 5, StoragePriority::Critical, 30.0F, 600.0F, 20, 30.0F, 1050.0F, true},
				 Example{"above its minimum and near, or empty and far", 5, 5, StoragePriority::Medium, 5.0F, 233.0F, 20, 100.0F, 715.0F, true},
				 Example{"one short and very far, or near", 19, 20, StoragePriority::Medium, 250.0F, 241.0F, 0, 5.0F, 233.0F, false},
				 Example{"one short and farther still, or near", 19, 20, StoragePriority::Medium, 300.0F, 170.0F, 0, 5.0F, 233.0F, true},
				 Example{"one short and near, or near", 19, 20, StoragePriority::Medium, 5.0F, 1141.0F, 0, 5.0F, 233.0F, false},
			 }) {
			SCOPED_TRACE(each.name);
			startOver();
			makeTwoBoxes(0.0F, each.stones, each.stoneMinimum, each.stickMinimum);
			world->getComponent<StorageConfiguration>(stoneBox)->rules.back().priority = each.stoneLevel;
			ecs::setPosition(*world, stickBox, kLanding);
			const std::array<EntityID, 1> hauler{haulerWhoKnowsThem({0.0F, 0.0F}, 0.0F)};
			lay(hauler, {-each.stoneMeters, 0.0F}, stoneId, 5);
			lay(hauler, {each.stickMeters, 0.0F}, stickId, 5);
			ASSERT_EQ(setsOutOn(hauler[0]), "haul_from_pile");
			EXPECT_EQ(getTask(hauler[0])->chain.goal.item, each.stick ? stickId : stoneId);
			EXPECT_NEAR(scoreOf(hauler[0], stoneId).value_or(0.0F), each.stoneScore, 1.0F);
			EXPECT_NEAR(scoreOf(hauler[0], stickId).value_or(0.0F), each.stickScore, 1.0F);
		}
	}

	// One Stick is one trip's work, and so is a small pile for a box short of many more: one of the two brings his stone in for
	// it, and the other goes on filling his load. A second pile is work for the other.
	TEST_F(HaulingScoreTest, OnlyOneHaulerTurnsForOnePile) {
		struct Case {
			const char* name;
			uint32_t	stickMinimum;
			int			piles;
		};
		for (const Case& each : {Case{"a Stick", 0, 1}, Case{"one pile for a refill", 20, 1}, Case{"two piles for a refill", 20, 2}}) {
			SCOPED_TRACE(each.name);
			startOver();
			makeTwoBoxes(20.0F, 0, 0, each.stickMinimum);
			const std::array<EntityID, 2> haulers{haulerWhoKnowsThem({0.0F, 0.0F}, 20.0F), haulerWhoKnowsThem({0.0F, 1.0F}, 20.0F)};
			for (std::size_t hauler = 0; hauler < haulers.size(); ++hauler) {
				const std::span<const EntityID> his(&haulers[hauler], 1);
				lay(his, {-1.0F, static_cast<float>(hauler)}, stoneId, 1);
				lay(his, {-45.0F, static_cast<float>(hauler)}, stoneId, 1);
			}
			ASSERT_TRUE(lift(haulers, "Stone"));
			for (int pile = 0; pile < each.piles; ++pile) {
				lay(haulers, {3.0F + (2.0F * static_cast<float>(pile)), 0.0F}, stickId, 1);
			}
			for (int poll = 0; poll < 3; ++poll) {
				letEverybodyDecide();
				EXPECT_EQ(std::ranges::count_if(haulers, [&](EntityID hauler) { return bringsIn(hauler); }), each.piles);
				EXPECT_EQ(std::ranges::count_if(haulers, [&](EntityID hauler) { return goesForAnother(hauler, "Stone"); }), 2 - each.piles);
			}
		}
	}

	// A pile waits from when its first goods were put there, and of two hauls alike the one that has waited longer goes first.
	// What the world scattered has waited for nobody.
	TEST_F(HaulingScoreTest, WhatHasWaitedLongestGoesFirst) {
		makeTwoBoxes(4.0F, 0, 0, 0);
		boxFor({6.0F, 4.0F}, "Wood", 0);
		const std::array<EntityID, 1> hauler{haulerWhoKnowsThem({3.0F, 0.0F}, 4.0F)};
		remember(hauler[0], {6.0F, 4.0F}, "StorageContainer", assets::CapabilityType::Storage);
		const EntityID stones = lay(hauler, {0.0F, 0.0F}, stoneId, 1);
		const EntityID sticks = lay(hauler, {3.0F, -1.0F}, stickId, 1);
		const EntityID wood = lay(hauler, {6.0F, 0.0F}, woodId, 1);
		EXPECT_EQ(world->getComponent<ResourceStack>(stones)->waitingSince, world->getSystem<TimeSystem>().simulationSeconds());
		hasWaited(stones, 5.0);
		hasWaited(wood, 10.0);
		world->getComponent<ResourceStack>(sticks)->waitingSince.reset();
		ResourceStack& pile = *world->getComponent<ResourceStack>(wood);
		const auto	   since = pile.waitingSince;
		layOnPile(pile, makeGoods(*world, "Wood", 1));
		EXPECT_EQ(pile.waitingSince, since) << "what joined it later made it young";

		ASSERT_EQ(setsOutOn(hauler[0]), "haul_from_pile");
		EXPECT_EQ(getTask(hauler[0])->chain.goal.item, woodId);
		const auto waitingBonusOf = [&](uint32_t item) {
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(hauler[0])->options) {
				if (option.chainItem == item) {
					return option.waitingBonus;
				}
			}
			return -1.0F;
		};
		EXPECT_NEAR(waitingBonusOf(woodId), 100.0F, 1.0F);
		EXPECT_NEAR(waitingBonusOf(stoneId), 50.0F, 1.0F);
		EXPECT_EQ(waitingBonusOf(stickId), 0.0F);
	}

	/// Storage containers given to somebody. The shared goods in one may only leave it.
	class OwnedStorageTest : public CraftFromStorageTest {
	  protected:
		void SetUp() override {
			CraftFromStorageTest::SetUp();
			ai->setDropResourceCallback(countedDrops([this](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
				setDown += quantity;
			}));
			hauler = createColonist({0.0F, 0.0F});
			owner = createColonist({60.0F, 0.0F});
			world->addComponent<PlayerControlled>(owner);
		}

		[[nodiscard]] bool settles(EntityID container, uint32_t stones) {
			return runUntil([&] { return stored(container, "Stone") == stones && !hauling(hauler); });
		}

		EntityID hauler = kInvalidEntity;
		EntityID owner = kInvalidEntity;
		uint32_t setDown = 0;
	};

	// Neither loose goods nor a cut toward its minimum, whoever brings them; both once it is shared again.
	TEST_F(OwnedStorageTest, NothingSharedIsBroughtOrCutForIt) {
		const EntityID container = storageHolding({0.0F, 8.0F}, "Stone", 0, {hauler});
		setMinimum(container, "Stick", 2);
		makePile({3.0F, 0.0F}, stoneId, 4);
		for (const EntityID colonist : {hauler, owner}) {
			remember(colonist, {3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
			remember(colonist, {-3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		}
		giveTo(*world, container, owner);
		world->removeComponent<PlayerControlled>(owner);
		EXPECT_FALSE(runUntil([&] { return !world->getComponent<Inventory>(container)->items.empty(); }, 600));
		const GoalTask* goal = GoalTaskRegistry::Get().getGoalByDestination(container);
		ASSERT_NE(goal, nullptr);
		EXPECT_TRUE(goal->acceptedDefNameIds.empty() && goal->acceptedCategories.empty());
		EXPECT_TRUE(GoalTaskRegistry::Get().getChildGoals(goal->id).empty());
		giveTo(*world, container, kInvalidEntity);
		EXPECT_TRUE(runUntil([&] { return stored(container, "Stone") == 4 && stored(container, "Stick") >= 2; }));
	}

	// The shared box ranks below it, takes stones by their category alone, and may not have them until it is given away; then
	// all go, its minimum included. What another shared box holds stays there, and so does the owner's own thing.
	TEST_F(OwnedStorageTest, GivenAwayItIsEmptiedIntoSharedStorage) {
		const EntityID given = storageHolding({3.0F, 0.0F}, "Stone", 5, {hauler}, StoragePriority::Critical);
		setMinimum(given, "Stone", 3);
		world->getComponent<StorageConfiguration>(given)->rules.back().priority = StoragePriority::Critical;
		registerItem("Axe", 1, 1.0F, 1, false, assets::ItemCategory::Tool);
		const_cast<assets::AssetDefinition&>(*assets::AssetRegistry::Get().getDefinition("Axe")).itemProperties->stackSize = 1;
		Inventory& store = *world->getComponent<Inventory>(given);
		store.items.push_back(stackOf(*world, "Axe"));
		const EntityID axe = store.items.back().uniqueItem;
		const EntityID box = storageHolding({0.0F, 8.0F}, "Stone", 0, {hauler}, StoragePriority::Medium);
		EXPECT_FALSE(runUntil([&] { return stored(box, "Stone") > 0; }, 300));
		setOwner(*world, axe, owner);
		giveTo(*world, given, owner);
		const EntityID lower = storageHolding({-3.0F, 0.0F}, "Stone", 4, {hauler}, StoragePriority::Low);
		const auto	   toPull = [&] {
			const OpenWorkCount open = countOpenWork(*world, ecs::testing::shippedEntries());
			std::vector<PlaceKey> stores;
			for (const OpenWork& work : open.work) {
				stores.insert(stores.end(), work.stores.begin(), work.stores.end());
			}
			return stores;
		};
		world->update(0.016F);
		EXPECT_EQ(toPull(), std::vector{placeKey(world->getComponent<Location>(given)->point, assets::AssetRegistry::Get().getDefNameId("StorageContainer"))});
		ASSERT_TRUE(settles(box, 5));
		EXPECT_TRUE(toPull().empty());
		EXPECT_FALSE(runUntil([&] { return stored(box, "Stone") != 5; }, 300));
		EXPECT_EQ(stored(given, "Stone"), 0U);
		EXPECT_EQ(stored(lower, "Stone"), 4U);
		EXPECT_TRUE(holdsItem(*world->getComponent<Inventory>(given), axe));
	}

	// Stones the shared box takes by their category, but for being ruled out by name, stay where they are.
	TEST_F(OwnedStorageTest, GivenAwayItKeepsWhatTheSharedStorageRulesOut) {
		const EntityID given = storageHolding({3.0F, 0.0F}, "Stone", 5, {hauler});
		const EntityID box = storageHolding({0.0F, 8.0F}, "Stone", 0, {hauler});
		world->getComponent<StorageConfiguration>(box)->refuseItem("Stone", assets::ItemCategory::RawMaterial);
		giveTo(*world, given, owner);
		EXPECT_FALSE(runUntil([&] { return hauling(hauler) || stored(given, "Stone") != 5; }, 600));
		ASSERT_NE(GoalTaskRegistry::Get().getGoalByDestination(box), nullptr);
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalByDestination(box)->acceptedDefNameIds.empty());

		world->getComponent<StorageConfiguration>(box)->takeItem("Stone", assets::ItemCategory::RawMaterial);
		storageChanged(*world);
		EXPECT_TRUE(settles(box, 5));
	}

	// A box of the lowest level that names the stones has already looked in vain when the container changes hands.
	TEST_F(OwnedStorageTest, TheChangeOfOwnerEndsTheWaitOnIt) {
		const EntityID given = storageHolding({3.0F, 0.0F}, "Stone", 5, {hauler}, StoragePriority::Low);
		const EntityID box = ruledStorageContainer(
			{0.0F, 8.0F}, {StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Low}}
		);
		EXPECT_FALSE(runUntil([&] { return stored(box, "Stone") > 0; }, 300));
		giveTo(*world, given, owner);
		EXPECT_TRUE(settles(box, 5));
	}

	TEST_F(OwnedStorageTest, WithNoSharedStorageForThemTheGoodsStay) {
		const EntityID given = storageHolding({3.0F, 0.0F}, "Stone", 5, {hauler});
		ruledStorageContainer({0.0F, 8.0F}, {StorageRule{.defName = "*", .category = assets::ItemCategory::Food}});
		giveTo(*world, given, owner);
		EXPECT_FALSE(runUntil([&] { return hauling(hauler) || stored(given, "Stone") != 5; }, 600));
	}

	// Given away while stones are on their way to it: before they are lifted, on the walk, and as they are being put in.
	TEST_F(OwnedStorageTest, GoodsOnTheirWayAreNotPutIn) {
		const EntityID container = storageHolding({0.0F, 8.0F}, "Stone", 0, {hauler});
		const EntityID pile = makePile({3.0F, 0.0F}, stoneId, 4);
		remember(hauler, {3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		const auto givenAway = [&] {
			giveTo(*world, container, owner);
			world->update(0.016F);
			EXPECT_FALSE(hauling(hauler));
			EXPECT_FALSE(claimOf(*getTask(hauler), ClaimKind::Inbound).has_value());
			EXPECT_FALSE(claimOf(*getTask(hauler), ClaimKind::InFlight).has_value());
			EXPECT_FALSE(claimOf(*getTask(hauler), ClaimKind::SourceQuantity).has_value());
		};
		ASSERT_TRUE(runUntil([&] { return hauling(hauler); }, 200));
		givenAway();
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 4U);

		giveTo(*world, container, kInvalidEntity);
		ASSERT_TRUE(runUntil([&] { return carried(hauler, "Stone") == 4; }));
		givenAway();
		EXPECT_TRUE(runUntil([&] { return carried(hauler, "Stone") == 0; }));
		EXPECT_EQ(stored(container, "Stone"), 0U);
		EXPECT_EQ(setDown, 4U);

		giveTo(*world, container, kInvalidEntity);
		addItem(*world->getComponent<Inventory>(hauler), "Stone", 4);
		const auto puttingIn = [&] {
			const auto& action = *world->getComponent<Action>(hauler);
			return action.isActive() && action.hasPutReceiver();
		};
		ASSERT_TRUE(runUntil(puttingIn));
		giveTo(*world, container, owner);
		EXPECT_TRUE(runUntil([&] { return carried(hauler, "Stone") == 0; }));
		EXPECT_EQ(stored(container, "Stone"), 0U);
		EXPECT_EQ(setDown, 8U);
	}

	TEST_F(OwnedStorageTest, ItIsStockedAgainOnceItsOwnerDies) {
		followDestroyedHoldersAndOwners(*world);
		world->addComponent<Colonist>(owner);
		const EntityID container = storageHolding({0.0F, 8.0F}, "Stone", 0, {hauler});
		setMinimum(container, "Stick", 2);
		makePile({3.0F, 0.0F}, stoneId, 4);
		remember(hauler, {3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		remember(hauler, {-3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		giveTo(*world, container, owner);
		ASSERT_FALSE(runUntil([&] { return !world->getComponent<Inventory>(container)->items.empty(); }, 300));
		world->destroyEntity(owner);
		EXPECT_TRUE(runUntil([&] { return stored(container, "Stone") == 4 && stored(container, "Stick") >= 2; }));
	}

	// Nothing can be pulled out of a crate, so what is in somebody's is no goods to move out until it is set up again.
	TEST_F(OwnedStorageTest, WhatIsInSomebodysCrateIsNotAskedFor) {
		const EntityID given = storageHolding({3.0F, 0.0F}, "Stone", 5, {hauler});
		const EntityID box = storageHolding({0.0F, 8.0F}, "Stone", 0, {hauler});
		giveTo(*world, given, owner);
		package(*world, given, Packaged{});
		const auto asked = [&] {
			const auto* goal = GoalTaskRegistry::Get().getGoalByDestination(box);
			return goal != nullptr && !goal->acceptedDefNameIds.empty();
		};
		EXPECT_FALSE(runUntil(asked, 200));
		EXPECT_NE(GoalTaskRegistry::Get().getGoalByDestination(box), nullptr);
		world->removeComponent<Packaged>(given);
		EXPECT_TRUE(runUntil(asked, 200));
	}

	// Another shared box takes what he already carries.
	TEST_F(OwnedStorageTest, GoodsOnTheirWayGoToAnotherSharedContainer) {
		const EntityID container = storageHolding({0.0F, 8.0F}, "Stone", 0, {hauler}, StoragePriority::High);
		const EntityID other = storageHolding({0.0F, -8.0F}, "Stone", 0, {hauler}, StoragePriority::Low);
		makePile({3.0F, 0.0F}, stoneId, 4);
		remember(hauler, {3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runUntil([&] { return carried(hauler, "Stone") == 4; }));
		giveTo(*world, container, owner);
		EXPECT_TRUE(settles(other, 4));
		EXPECT_EQ(setDown, 0U);
	}

	/// A Coat takes four of any one cloth and comes out made of it. Each cloth is a stack of its own kind; what a station
	/// puts out lies by it, where everybody has seen it.
	class ClothCraftTest : public CraftFromStorageTest {
	  protected:
		static constexpr uint32_t kCoatCloth = 4;

		void SetUp() override {
			CraftFromStorageTest::SetUp();
			registerCloth("ReedCloth", 40);
			registerCloth("WoolCloth", 40);
			auto garment = std::make_shared<assets::GarmentDef>();
			garment->materialGroup = "cloth";
			assets::AssetDefinition coat;
			coat.defName = "Coat";
			coat.label = "Coat";
			coat.category = assets::ItemCategory::Clothing;
			coat.capabilities.carryable = assets::CarryableCapability{1};
			coat.itemProperties = assets::ItemProperties{};
			coat.itemProperties->stackSize = 1;
			coat.itemProperties->massKg = 1.0F;
			coat.garment = std::move(garment);
			assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_Coat";
			recipe.label = recipe.defName;
			recipe.workAmount = 50.0F;
			recipe.inputs = {{.count = kCoatCloth, .group = "cloth"}};
			recipe.outputs = {{.defName = "Coat", .count = 1}};
			assets::RecipeRegistry::Get().registerTestRecipe(std::move(recipe));
			const auto land = [this](Goods goods, world::WorldPoint at, world::WorldPoint) { landings.emplace_back(std::move(goods), at); };
			ai->setDropResourceCallback(land);
			actions->setDropResourceCallback(land);
			world->getSystem<CraftingGoalSystem>().setDropResourceCallback([this](Goods goods, world::WorldPoint at, world::WorldPoint) {
				putOut[goods.defName()] += goods.quantity();
				landings.emplace_back(std::move(goods), at);
			});
		}

		void TearDown() override {
			for (auto& [goods, at] : landings) {
				spend(*world, std::move(goods));
			}
			landings.clear();
			CraftFromStorageTest::TearDown();
		}

		static void registerCloth(const char* name, uint32_t stackSize) {
			assets::AssetDefinition cloth;
			cloth.defName = name;
			cloth.label = name;
			cloth.category = assets::ItemCategory::RawMaterial;
			cloth.placement.groups = {"cloth"};
			cloth.capabilities.carryable = assets::CarryableCapability{1};
			cloth.itemProperties = assets::ItemProperties{};
			cloth.itemProperties->stackSize = stackSize;
			cloth.itemProperties->massKg = 0.5F;
			cloth.itemProperties->color.emplace();
			// A cloth that is its own thing can be somebody's, as a blanket is.
			if (stackSize == 1) {
				cloth.capabilities.sleepable = assets::SleepableCapability{};
			}
			assets::AssetRegistry::Get().registerTestDefinition(std::move(cloth));
		}

		static uint32_t id(const char* item) { return assets::AssetRegistry::Get().getDefNameId(item); }

		EntityID tailorsBench(glm::vec2 position, uint32_t coats = 1, const char* only = nullptr) {
			const EntityID station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + position);
			world->addComponent<WorkQueue>(station).addJob("Recipe_Coat", coats, only != nullptr ? id(only) : 0U);
			world->addComponent<Inventory>(station, Inventory::createForStorage());
			return station;
		}

		/// One that has begun on a coat of reed.
		EntityID benchWithHalfACoat(glm::vec2 position) {
			const EntityID station = tailorsBench(position);
			addItem(*world->getComponent<Inventory>(station), "ReedCloth", 2);
			world->getComponent<WorkQueue>(station)->getNextJob()->settledMaterial = id("ReedCloth");
			return station;
		}

		/// One poll of the stations, with nobody doing anything meanwhile.
		void pollStations() {
			for (std::uint32_t update = 0; update < CraftingGoalSystem::kPassUpdates; ++update) {
				world->getSystem<CraftingGoalSystem>().update(ticks::kSeconds);
			}
		}

		/// Two cloths are all `colonist` can carry at once, half a coat.
		void carriesTwo(EntityID colonist) { world->getComponent<Inventory>(colonist)->carryCapacityKg = 1.0F; }

		[[nodiscard]] const CraftingJob& job(EntityID station) { return *world->getComponent<WorkQueue>(station)->getNextJob(); }

		/// Runs until `done`, what the stations put out landing each frame, and says whether a station ever held two cloths.
		template <typename Done> bool sew(Done done, int maxFrames = 6000) {
			return runUntil(
				[&] {
					for (auto& [goods, at] : std::exchange(landings, {})) {
						const std::string item = goods.defName();
						// A unique item has a pile to itself.
						const uint32_t perPile = goods.uniqueItems().empty() ? goods.quantity() : 1U;
						while (!goods.empty()) {
							const EntityID pile = world->createEntity();
							ecs::setPosition(*world, pile, at);
							world->addComponent<Appearance>(pile, Appearance{item});
							ecs::makeLoosePile(*world, pile, at, goods.split(perPile));
						}
						if (landingsSeen) {
							seen(item, at);
						}
					}
					for (auto [station, queue, store] : world->view<WorkQueue, Inventory>()) {
						mixed = mixed || (store.getQuantity("ReedCloth") > 0 && store.getQuantity("WoolCloth") > 0);
					}
					return done();
				},
				maxFrames
			);
		}

		/// Everybody has seen the `item` lying at `at`.
		void seen(const std::string& item, world::WorldPoint at) {
			for (auto [colonist, memory] : world->view<Memory>()) {
				memory.rememberWorldEntity(at, id(item.c_str()), static_cast<uint16_t>(1U << static_cast<size_t>(assets::CapabilityType::Carryable)));
			}
		}

		/// What each coat in the world is made of, in name order.
		[[nodiscard]] std::vector<std::string> coats() {
			std::vector<std::string> materials;
			for (auto [entity, item] : world->view<UniqueItem>()) {
				if (item.defName == "Coat") {
					materials.push_back(item.material);
				}
			}
			std::ranges::sort(materials);
			return materials;
		}

		/// Units of `item` in the world's stores, packs, hands, and piles.
		[[nodiscard]] uint32_t everywhere(const char* item) {
			uint32_t total = 0;
			for (auto [entity, inventory] : world->view<Inventory>()) {
				total += availableQuantity(inventory, item);
			}
			for (auto [entity, pile] : world->view<ResourceStack>()) {
				const auto* appearance = world->getComponent<Appearance>(entity);
				total += appearance != nullptr && appearance->defName == item ? pile.quantity : 0U;
			}
			return total;
		}

		std::vector<std::pair<Goods, world::WorldPoint>> landings;
		std::map<std::string, uint32_t>					 putOut;
		bool											 landingsSeen = true;
		bool											 mixed = false;
	};

	// Three of the near cloth can't make a coat and four of the far one can.
	TEST_F(ClothCraftTest, SettlesOnAClothItCanFinishWithHoweverNearTheOther) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID reed = storageHolding({1.0F, 0.0F}, "ReedCloth", 3, {colonist});
		storageHolding({20.0F, 0.0F}, "WoolCloth", 4, {colonist});
		ASSERT_TRUE(sew([&] { return crafted(station); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"WoolCloth"});
		EXPECT_EQ(stored(reed, "ReedCloth"), 3U);
		EXPECT_TRUE(putOut.empty());
		EXPECT_TRUE(world->getComponent<Inventory>(station)->items.empty());
	}

	// Two reeds at hand and two farther off than anyone goes for work make no coat, and the bench doesn't start on them.
	TEST_F(ClothCraftTest, ClothFartherOffThanAnyoneGoesForWorkIsNotCounted) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID reed = storageHolding({3.0F, 0.0F}, "ReedCloth", 2, {colonist});
		storageHolding({kWorkDistanceLimitMeters + 100.0F, 0.0F}, "ReedCloth", 2, {colonist});
		storageHolding({12.0F, 0.0F}, "WoolCloth", 4, {colonist});
		ASSERT_TRUE(sew([&] { return crafted(station); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"WoolCloth"});
		EXPECT_EQ(stored(reed, "ReedCloth"), 2U);
	}

	// Cloth in the pack of somebody that far off counts while they are bringing it, and not otherwise.
	TEST_F(ClothCraftTest, ClothInAPackFarOffCountsOnlyOnItsWay) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 4, {colonist});
		const assets::RecipeDef& recipe = *assets::RecipeRegistry::Get().getRecipe("Recipe_Coat");
		ASSERT_TRUE(sew([&] { return carried(colonist, "ReedCloth") == 4; }));
		ecs::setPosition(*world, colonist, kLanding + glm::vec2(kWorkDistanceLimitMeters + 100.0F, 0.0F));
		EXPECT_TRUE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
		getTask(colonist)->clear();
		EXPECT_FALSE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
	}

	// Nor does stopping to eat on the way take it off the count: the bench keeps its half, though there is wool for a coat.
	TEST_F(ClothCraftTest, ClothInAPackFarOffCountsWhileItsCarrierEats) {
		const EntityID station = benchWithHalfACoat({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 2, {colonist});
		storageHolding({6.0F, 0.0F}, "WoolCloth", 4, {colonist, createColonist({6.0F, 3.0F})});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		ASSERT_TRUE(sew([&] { return carried(colonist, "ReedCloth") == 2 && !world->getComponent<Action>(colonist)->isActive(); }));
		ecs::setPosition(*world, colonist, kLanding + glm::vec2(kWorkDistanceLimitMeters + 100.0F, 0.0F));
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		ASSERT_EQ(getTask(colonist)->load.size(), 1U);
		pollStations();
		EXPECT_EQ(stored(station, "ReedCloth"), 2U);
		getTask(colonist)->load.clear();
		pollStations();
		EXPECT_EQ(stored(station, "ReedCloth"), 0U) << "nobody is bringing the rest";
	}

	// Two benches, each with a colonist too far from the other's to bring it anything, and two cloths both could fetch. The
	// west one has begun and counts on them: it keeps its half, as the east one can be brought all it needs from its own side.
	TEST_F(ClothCraftTest, AFarBenchHoldsBackOnlyWhatItMustTakeOfTheSharedCloth) {
		constexpr float kApart = 1.5F * kWorkDistanceLimitMeters;
		const EntityID	west = benchWithHalfACoat({0.0F, 6.0F});
		tailorsBench({kApart, 6.0F}, 1, "ReedCloth");
		const EntityID ann = createColonist({0.0F, 0.0F});
		const EntityID bo = createColonist({kApart, 0.0F});
		storageHolding({0.5F * kApart, 0.0F}, "ReedCloth", 2, {ann, bo});
		storageHolding({kApart + 3.0F, 0.0F}, "ReedCloth", 4, {bo});
		storageHolding({3.0F, 0.0F}, "WoolCloth", 4, {ann});
		pollStations();
		EXPECT_EQ(stored(west, "ReedCloth"), 2U);
		// A second bench over there counts on the same four, and the two between them take the shared ones.
		tailorsBench({kApart, 12.0F}, 1, "ReedCloth");
		pollStations();
		EXPECT_EQ(stored(west, "ReedCloth"), 0U);
	}

	// Either would do, so the nearer one settles it as he sets out, and the rest of the coat is the same cloth though the
	// other is nearer by then.
	TEST_F(ClothCraftTest, TheFirstClothSetOutForIsTheWholeCoats) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 2, {colonist});
		storageHolding({30.0F, 0.0F}, "ReedCloth", 2, {colonist});
		const EntityID wool = storageHolding({-8.0F, 0.0F}, "WoolCloth", 4, {colonist});
		ASSERT_TRUE(runUntil([&] { return running(colonist, "haul_from_container"); }));
		EXPECT_EQ(job(station).settledMaterial, id("ReedCloth"));
		EXPECT_TRUE(job(station).openMaterials.empty());
		ASSERT_TRUE(sew([&] { return crafted(station); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"ReedCloth"});
		EXPECT_EQ(stored(wool, "WoolCloth"), 4U);
		EXPECT_FALSE(mixed);
	}

	// Seven cloths and no coat: nothing is brought, one goal says what is waited for, and the eighth starts it.
	TEST_F(ClothCraftTest, BringsNothingUntilThereIsEnoughOfOne) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID reed = storageHolding({3.0F, 0.0F}, "ReedCloth", 3, {colonist});
		const EntityID wool = storageHolding({-3.0F, 0.0F}, "WoolCloth", 3, {colonist});
		EXPECT_FALSE(sew([&] { return stored(reed, "ReedCloth") + stored(wool, "WoolCloth") < 6; }, 1500));
		const auto&		goals = GoalTaskRegistry::Get();
		const GoalTask* craft = goals.getGoalByDestination(station);
		ASSERT_NE(craft, nullptr);
		const auto waits = goals.getChildGoals(craft->id);
		ASSERT_EQ(waits.size(), 1U);
		EXPECT_EQ(waits.front()->status, GoalStatus::NoSource);
		EXPECT_EQ(waits.front()->acceptedDefNameIds, (std::vector<uint32_t>{id("ReedCloth"), id("WoolCloth")}));

		addItem(*world->getComponent<Inventory>(wool), "WoolCloth", 1);
		ecs::storageChanged(*world);
		ASSERT_TRUE(sew([&] { return crafted(station); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"WoolCloth"});
	}

	// Two reeds are in when the others are taken: the station puts them out and the coat is made of wool.
	TEST_F(ClothCraftTest, WhenItsClothRunsOutItGivesItUpForOneThatWillDo) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 2, {colonist});
		const EntityID farther = storageHolding({12.0F, 0.0F}, "ReedCloth", 2, {colonist});
		carriesTwo(colonist);
		ASSERT_TRUE(sew([&] { return stored(station, "ReedCloth") > 0; }));
		const uint32_t in = stored(station, "ReedCloth");
		ASSERT_LT(in, kCoatCloth);
		takeOut(farther, "ReedCloth", stored(farther, "ReedCloth"));
		const uint32_t reedLeft = everywhere("ReedCloth");
		const EntityID wool = storageHolding({30.0F, 0.0F}, "WoolCloth", 4, {colonist});
		ASSERT_TRUE(sew([&] { return crafted(station); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"WoolCloth"});
		EXPECT_EQ(stored(wool, "WoolCloth"), 0U);
		EXPECT_GE(putOut["ReedCloth"], in);
		EXPECT_EQ(everywhere("ReedCloth"), reedLeft) << "none lost";
		EXPECT_TRUE(world->getComponent<Inventory>(station)->items.empty());
		EXPECT_FALSE(mixed);
	}

	// With no other cloth it still puts them out, so what it can't use is there for whoever can, and takes them back when
	// there is enough.
	TEST_F(ClothCraftTest, WhenItsClothRunsOutAndNoOtherWillDoItWaitsWithAnEmptyStore) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 2, {colonist});
		const EntityID farther = storageHolding({12.0F, 0.0F}, "ReedCloth", 2, {colonist});
		carriesTwo(colonist);
		ASSERT_TRUE(sew([&] { return stored(station, "ReedCloth") > 0; }));
		takeOut(farther, "ReedCloth", stored(farther, "ReedCloth"));
		ASSERT_TRUE(sew([&] { return world->getComponent<Inventory>(station)->items.empty() && !putOut.empty(); }));
		EXPECT_FALSE(sew([&] { return stored(station, "ReedCloth") > 0; }, 1500));
		EXPECT_EQ(job(station).material(), 0U);
		addItem(*world->getComponent<Inventory>(farther), "ReedCloth", 4);
		ecs::storageChanged(*world);
		ASSERT_TRUE(sew([&] { return crafted(station); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"ReedCloth"});
		EXPECT_TRUE(world->getComponent<Inventory>(station)->items.empty());
	}

	// The box the rest of its cloth is in goes back in its crate, cloth and all. The bench puts its own out once and nobody
	// carries that in and out again; with the box set down the coat is made.
	TEST_F(ClothCraftTest, WhenAContainerOfItsClothIsPackedUpItLetsGoOnceAndWaits) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 2, {colonist});
		const EntityID farther = storageHolding({12.0F, 0.0F}, "ReedCloth", 2, {colonist});
		carriesTwo(colonist);
		ASSERT_TRUE(sew([&] { return stored(station, "ReedCloth") > 0; }));
		ASSERT_EQ(stored(farther, "ReedCloth"), 2U);
		world->addComponent<Packaged>(farther, Packaged{});
		ASSERT_TRUE(sew([&] { return world->getComponent<Inventory>(station)->items.empty() && !putOut.empty(); }));
		EXPECT_FALSE(sew([&] { return stored(station, "ReedCloth") > 0; }, 3000));
		EXPECT_EQ(putOut["ReedCloth"], 2U);
		EXPECT_EQ(everywhere("ReedCloth"), 4U);

		world->removeComponent<Packaged>(farther);
		ecs::storageChanged(*world);
		ASSERT_TRUE(sew([&] { return crafted(station); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"ReedCloth"});
		EXPECT_EQ(putOut["ReedCloth"], 2U);
		EXPECT_TRUE(world->getComponent<Inventory>(station)->items.empty());
	}

	// Seven of one cloth for two benches that want four each: one coat, and nothing held at the other. Four of another cloth
	// then make the second.
	TEST_F(ClothCraftTest, TwoBenchesShareScarceClothWithoutEachHoldingHalf) {
		const EntityID west = tailorsBench({-5.0F, 6.0F});
		const EntityID east = tailorsBench({5.0F, 6.0F});
		const EntityID ann = createColonist({-5.0F, 0.0F});
		const EntityID bo = createColonist({5.0F, 0.0F});
		storageHolding({0.0F, 0.0F}, "ReedCloth", 7, {ann, bo});
		ASSERT_TRUE(sew([&] { return coats().size() == 1; }));
		EXPECT_FALSE(sew([&] { return coats().size() == 2; }, 1500));
		EXPECT_NE(crafted(west), crafted(east));
		EXPECT_EQ(stored(west, "ReedCloth") + stored(east, "ReedCloth"), 0U);
		EXPECT_EQ(everywhere("ReedCloth"), 3U);

		storageHolding({0.0F, -10.0F}, "WoolCloth", 4, {ann, bo});
		ASSERT_TRUE(sew([&] { return crafted(west) && crafted(east); }));
		EXPECT_EQ(coats(), (std::vector<std::string>{"ReedCloth", "WoolCloth"}));
		EXPECT_FALSE(mixed);
	}

	// Each bench holds half a coat of the only cloth and there is no more: one gives its half up, and the other is finished
	// with it.
	TEST_F(ClothCraftTest, TwoBenchesHoldingHalfACoatEachMakeOne) {
		const EntityID west = tailorsBench({-5.0F, 6.0F});
		const EntityID east = tailorsBench({5.0F, 6.0F});
		createColonist({0.0F, 0.0F});
		for (const EntityID bench : {west, east}) {
			addItem(*world->getComponent<Inventory>(bench), "ReedCloth", 2);
			world->getComponent<WorkQueue>(bench)->getNextJob()->settledMaterial = id("ReedCloth");
		}
		ASSERT_TRUE(sew([&] { return !putOut.empty(); }));
		EXPECT_EQ(putOut["ReedCloth"], 2U);
		EXPECT_EQ(stored(west, "ReedCloth") + stored(east, "ReedCloth"), 2U);
		ASSERT_TRUE(sew([&] { return crafted(west) || crafted(east); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"ReedCloth"});
		EXPECT_EQ(everywhere("ReedCloth"), 0U);
		EXPECT_EQ(putOut["ReedCloth"], 2U) << "only the one bench gave any up";
	}

	/// Two benches with half a coat each, the only cloth there is, and nobody near as the first puts its half out.
	class UnseenClothTest : public ClothCraftTest {
	  protected:
		void SetUp() override {
			ClothCraftTest::SetUp();
			landingsSeen = false;
			benches = {benchWithHalfACoat({-5.0F, 6.0F}), benchWithHalfACoat({5.0F, 6.0F})};
			colonist = createColonist({0.0F, 0.0F});
			ASSERT_TRUE(sew([&] { return !putOut.empty(); }));
			// Several polls on, the other still holds its half, and nobody goes for what they have not seen.
			EXPECT_FALSE(sew([&] { return putOut["ReedCloth"] > 2 || running(colonist, "haul_from_pile"); }, 600));
			ASSERT_EQ(held(), 2U);
			for (auto [entity, stack] : world->view<ResourceStack>()) {
				pile = entity;
			}
			ASSERT_NE(pile, kInvalidEntity);
		}

		[[nodiscard]] uint32_t held() { return stored(benches[0], "ReedCloth") + stored(benches[1], "ReedCloth"); }

		std::array<EntityID, 2> benches{};
		EntityID				colonist = kInvalidEntity;
		EntityID				pile = kInvalidEntity;
	};

	TEST_F(UnseenClothTest, TheOtherBenchKeepsItsHalfUntilSomebodyFindsIt) {
		seen("ReedCloth", world->getComponent<Location>(pile)->point);
		ASSERT_TRUE(sew([&] { return crafted(benches[0]) || crafted(benches[1]); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"ReedCloth"});
		EXPECT_EQ(putOut["ReedCloth"], 2U);
	}

	TEST_F(UnseenClothTest, TheOtherBenchLetsGoOnceItIsGone) {
		destroyWorldEntity(*world, pile);
		EXPECT_TRUE(sew([&] { return held() == 0; }, 120));
	}

	TEST_F(UnseenClothTest, TheOtherBenchLetsGoAfterADayWithNobodyFindingIt) {
		world->getSystem<TimeSystem>().skipTime(kSimulationSecondsPerGameDay);
		EXPECT_TRUE(sew([&] { return held() == 0; }, 120));
	}

	// Hunger takes him from a half-made coat: the bench keeps its cloth and the work, though nearer wool has come in, and he
	// finishes the same coat.
	TEST_F(ClothCraftTest, AnInterruptedCoatResumesInItsCloth) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 4, {colonist});
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		ASSERT_TRUE(sew([&] { return job(station).workDone > 5.0F; }));
		const EntityID wool = storageHolding({0.0F, 5.0F}, "WoolCloth", 8, {colonist});
		world->getComponent<Action>(colonist)->clear();
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		const float workDone = job(station).workDone;
		ASSERT_GT(workDone, 0.0F);
		ASSERT_TRUE(sew([&] {
			if (!crafted(station)) {
				EXPECT_EQ(job(station).settledMaterial, id("ReedCloth"));
				EXPECT_GE(job(station).workDone, workDone);
			}
			return crafted(station);
		}));
		EXPECT_EQ(coats(), std::vector<std::string>{"ReedCloth"});
		EXPECT_EQ(stored(wool, "WoolCloth"), 8U);
		EXPECT_TRUE(putOut.empty());
	}

	// Four quilts lie in store and one is Ann's: three are no coat. One given away once it is in the station goes out, still
	// hers, and takes the rest of the coat with it.
	TEST_F(ClothCraftTest, ClothSomebodyOwnsIsNotCountedAndLeavesTheStation) {
		registerCloth("Quilt", 1);
		assets::RecipeRegistry::Get().clear();
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_Coat";
		recipe.workAmount = 5000.0F;
		recipe.inputs = {{.count = kCoatCloth, .group = "cloth"}};
		recipe.outputs = {{.defName = "Coat", .count = 1}};
		assets::RecipeRegistry::Get().registerTestRecipe(std::move(recipe));
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID ann = world->createEntity();
		const EntityID quilts = storageHolding({3.0F, 0.0F}, "Quilt", 0, {colonist});
		ASSERT_EQ(addItem(*world, *world->getComponent<Inventory>(quilts), "Quilt", 4), 4U);
		const EntityID hers = world->getComponent<Inventory>(quilts)->items.front().uniqueItem;
		setOwner(*world, hers, ann);
		EXPECT_FALSE(sew([&] { return stored(quilts, "Quilt") < 4; }, 1500));

		setOwner(*world, hers, kInvalidEntity);
		ASSERT_TRUE(sew([&] { return job(station).workDone > 0.0F; }));
		ASSERT_EQ(stored(station, "Quilt"), 4U);
		setOwner(*world, hers, ann);
		ASSERT_TRUE(sew([&] { return world->getComponent<Inventory>(station)->items.empty(); }));
		EXPECT_EQ(ownerOf(*world, hers), ann);
		EXPECT_EQ(everywhere("Quilt"), 4U);
		EXPECT_FLOAT_EQ(job(station).workDone, 0.0F) << "the work was in the cloth it gave up";
		EXPECT_TRUE(coats().empty());
	}

	// Ordered in reed, it waits for reed with wool enough beside it.
	TEST_F(ClothCraftTest, AnOrderInOneClothWaitsForIt) {
		const EntityID station = tailorsBench({0.0F, 6.0F}, 1, "ReedCloth");
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID wool = storageHolding({3.0F, 0.0F}, "WoolCloth", 8, {colonist});
		EXPECT_FALSE(sew([&] { return stored(wool, "WoolCloth") < 8; }, 1500));
		const auto&		goals = GoalTaskRegistry::Get();
		const GoalTask* craft = goals.getGoalByDestination(station);
		ASSERT_NE(craft, nullptr);
		const auto waits = goals.getChildGoals(craft->id);
		ASSERT_EQ(waits.size(), 1U);
		EXPECT_EQ(waits.front()->status, GoalStatus::NoSource);
		EXPECT_EQ(waits.front()->acceptedDefNameIds, std::vector<uint32_t>{id("ReedCloth")});
		storageHolding({-3.0F, 0.0F}, "ReedCloth", 4, {colonist});
		ASSERT_TRUE(sew([&] { return crafted(station); }));
		EXPECT_EQ(coats(), std::vector<std::string>{"ReedCloth"});
		EXPECT_EQ(stored(wool, "WoolCloth"), 8U);
	}

	class ClothCraftOnRealGroundTest : public ClothCraftTest {
	  protected:
		void SetUp() override {
			ClothCraftTest::SetUp();
			nav = &world->registerSystem<NavigationSystem>();
			nav->setGround(ecs::testing::openLand());
			nav->setPlacementData(&emptyPlacement.executor);
			ai->setNavigationSystem(nav);
		}

		EmptyPlacement	  emptyPlacement;
		NavigationSystem* nav = nullptr;
	};

	// A cloth nobody finds a way to makes no coat.
	TEST_F(ClothCraftOnRealGroundTest, ClothEverybodyFoundNoWayToIsNotCounted) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 2, {colonist});
		const EntityID islandReed = storageHolding({9.0F, 0.0F}, "ReedCloth", 2, {colonist});
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		const PlaceKey island = placeKey(world->getComponent<Location>(islandReed)->point, id("StorageContainer"));
		const assets::RecipeDef& recipe = *assets::RecipeRegistry::Get().getRecipe("Recipe_Coat");
		EXPECT_TRUE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
		world->getComponent<SourceReachMemo>(colonist)->recordVerdict(island, {}, 0);
		EXPECT_FALSE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
	}

	// Half its cloth is in and the rest is there with no way to it: the bench keeps its half through every poll, however
	// often the way comes and goes, and gives it up once another cloth will do.
	TEST_F(ClothCraftOnRealGroundTest, WhenTheRestIsOnlyOutOfReachItKeepsWhatItHasUntilAnotherWillDo) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(station), "ReedCloth", 2);
		world->getComponent<WorkQueue>(station)->getNextJob()->settledMaterial = id("ReedCloth");
		const EntityID islandReed = storageHolding({9.0F, 0.0F}, "ReedCloth", 2, {colonist});
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		const PlaceKey island = placeKey(world->getComponent<Location>(islandReed)->point, id("StorageContainer"));
		const auto	   poll = [&](bool wayThere) {
			auto& memo = *world->getComponent<SourceReachMemo>(colonist);
			memo = {};
			if (!wayThere) {
				memo.recordVerdict(island, {}, 0);
			}
			for (std::uint32_t update = 0; update < CraftingGoalSystem::kPassUpdates; ++update) {
				world->getSystem<CraftingGoalSystem>().update(ticks::kSeconds);
			}
		};
		for (const bool wayThere : {false, true, false, true, false}) {
			poll(wayThere);
			EXPECT_EQ(job(station).settledMaterial, id("ReedCloth"));
			EXPECT_EQ(stored(station, "ReedCloth"), 2U);
		}
		EXPECT_TRUE(putOut.empty());

		storageHolding({3.0F, 0.0F}, "WoolCloth", 4, {colonist});
		poll(false);
		EXPECT_EQ(putOut["ReedCloth"], 2U);
		EXPECT_EQ(job(station).openMaterials, std::vector<uint32_t>{id("WoolCloth")});
	}

	// Cloth in the pack its carrier laid by to sleep comes back on with him, so a bench waiting for it keeps what it has.
	TEST_F(ClothCraftTest, ClothInAPackLaidByToSleepStillCounts) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(station), "ReedCloth", 2);
		const assets::RecipeDef& recipe = *assets::RecipeRegistry::Get().getRecipe("Recipe_Coat");
		EXPECT_FALSE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
		const EntityID pack = world->createEntity();
		LaidByPack	   laidBy{.colonist = colonist, .goods = {}};
		ASSERT_EQ(addItem(laidBy.goods, "ReedCloth", 2), 2U);
		world->addComponent<LaidByPack>(pack, std::move(laidBy));
		ClothesChange change;
		change.steps.push_back({.kind = ClothesStep::Kind::PutOn, .item = pack, .putOnFor = {}, .laidBy = true});
		world->addComponent<ClothesChange>(colonist, std::move(change));
		EXPECT_TRUE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
	}

	// With no way to that pack he can't bring what is in it, but it is only out of reach, and counts again once there is one.
	TEST_F(ClothCraftOnRealGroundTest, ClothInAPackLaidByWithNoWayToItIsOutOfReach) {
		const EntityID station = tailorsBench({0.0F, 6.0F});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(station), "ReedCloth", 2);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		const world::WorldPoint at = kLanding + glm::vec2(9.0F, 0.0F);
		registerCloth("Satchel", 1);
		Goods		   satchel = makeGoods(*world, "Satchel", 1);
		const EntityID pack = satchel.uniqueItems().front();
		setOwner(*world, pack, colonist);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, at);
		world->addComponent<Appearance>(pile, Appearance{"Satchel"});
		ecs::makeLoosePile(*world, pile, at, std::move(satchel));
		LaidByPack laidBy{.colonist = colonist, .goods = {}};
		ASSERT_EQ(addItem(laidBy.goods, "ReedCloth", 2), 2U);
		world->addComponent<LaidByPack>(pack, std::move(laidBy));
		ClothesChange change;
		change.steps.push_back({.kind = ClothesStep::Kind::PutOn, .item = pack, .putOnFor = {}, .laidBy = true});
		world->addComponent<ClothesChange>(colonist, std::move(change));

		const assets::RecipeDef& recipe = *assets::RecipeRegistry::Get().getRecipe("Recipe_Coat");
		EXPECT_TRUE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
		world->getComponent<SourceReachMemo>(colonist)->recordVerdict(placeKey(at, id("Satchel")), {}, 0);
		EXPECT_FALSE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
		EXPECT_TRUE(CraftMaterials(*world).enoughOnceReached(station, recipe, id("ReedCloth")));
		*world->getComponent<SourceReachMemo>(colonist) = {};
		EXPECT_TRUE(CraftMaterials(*world).enough(station, recipe, id("ReedCloth")));
	}

	// What a cancelled job had brought in leaves the station, which has no use for it.
	TEST_F(ClothCraftTest, ACancelledJobLeavesNothingInTheStation) {
		const EntityID station = tailorsBench({0.0F, 6.0F}, 2);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "ReedCloth", 4, {colonist});
		ASSERT_TRUE(sew([&] { return stored(station, "ReedCloth") > 0; }));
		world->getComponent<WorkQueue>(station)->removeJob("Recipe_Coat");
		ASSERT_TRUE(sew([&] { return world->getComponent<Inventory>(station)->items.empty(); }));
		EXPECT_EQ(everywhere("ReedCloth"), 4U);
	}

	/// Construction sites, supplied the way the stations above are.
	class SiteFromStorageTest : public CraftFromStorageTest {
	  protected:
		void SetUp() override {
			CraftFromStorageTest::SetUp();
			world->registerSystem<ConstructionSystem>();
		}

		/// A foundation blueprint on clear ground, wanting `needed` of `item`.
		EntityID foundationWanting(glm::vec2 position, const char* item, uint32_t needed) {
			const EntityID blueprint = world->createEntity();
			ecs::setPosition(*world, blueprint, kLanding + position);
			world->addComponent<Structure>(blueprint, Structure{StructureKind::Foundation, /*graphId=*/0});
			StructureBlueprint structure;
			structure.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
			structure.required = {{item, needed}};
			structure.workTotal = 1.0e6F; // never finished: what it was brought stays on its manifest
			world->addComponent<StructureBlueprint>(blueprint, std::move(structure));
			return blueprint;
		}

		[[nodiscard]] bool supplied(EntityID site) { return world->getComponent<StructureBlueprint>(site)->materialsComplete(); }

		[[nodiscard]] uint32_t delivered(EntityID site, const char* item) {
			const auto& manifest = world->getComponent<StructureBlueprint>(site)->delivered;
			const auto	found = std::ranges::find(manifest, item, &std::pair<std::string, uint32_t>::first);
			return found == manifest.end() ? 0U : found->second;
		}
	};

	// Without it a colony with a large minimum somewhere far off builds nothing until that is met.
	TEST_F(SiteFromStorageTest, AHouseWithItsMaterialsAtHandIsNotHeldUpByALargeMinimumFarOff) {
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stick", 30);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID far = storageHolding({0.0F, -400.0F}, "Stone", 0, {colonist});
		setMinimum(far, "Stone", 200);
		makePile({3.0F, 0.0F}, stickId, 40);
		remember(colonist, {3.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		makePile({-3.0F, 0.0F}, stoneId, 100);
		remember(colonist, {-3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runUntil([&] { return supplied(site) || stored(far, "Stone") > 0 || carried(colonist, "Stone") > 0; }));
		EXPECT_TRUE(supplied(site));
	}

	TEST_F(SiteFromStorageTest, WhatHeCarriesForASiteGoesThereBeforeAContainerIsFilledWithSomethingElse) {
		const EntityID site = foundationWanting({0.0F, 200.0F}, "Stone", 4);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		makePile({0.0F, 0.0F}, stoneId, 4);
		remember(colonist, {0.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		const auto standFor = [&](int updates) {
			for (int update = 0; update < updates; ++update) {
				world->update(0.016F);
			}
		};
		standFor(300);
		ASSERT_EQ(carried(colonist, "Stone"), 4U);
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stick", 0, {colonist}, StoragePriority::Critical);
		setMinimum(container, "Stick", 8);
		makePile({-3.0F, 0.0F}, stickId, 20);
		remember(colonist, {-3.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		standFor(200);
		EXPECT_EQ(getTask(colonist)->chain.goal.item, stoneId);
		EXPECT_TRUE(runUntil([&] { return supplied(site); }));
	}

	// It would be drawn out again for the site, and carried twice.
	TEST_F(SiteFromStorageTest, AContainerIsNotFilledWithWhatASiteStillWants) {
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stone", 400);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 6.0F}, "Stone", 20, {colonist});
		setMinimum(container, "Stone", 20);
		makePile({-15.0F, 0.0F}, stoneId, 600);
		remember(colonist, {-15.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		uint32_t held = 20;
		bool	 refilled = false;
		ASSERT_TRUE(runUntil([&] {
			refilled = refilled || stored(container, "Stone") > held;
			held = stored(container, "Stone");
			return supplied(site);
		}));
		EXPECT_FALSE(refilled);
		EXPECT_TRUE(runUntil([&] { return stored(container, "Stone") >= 20; }));
	}

	// Stored whatever its container's priority, then loose, nearest first, and neither left for a nearer cut that is slow.
	// Storage takes nothing back from the site.
	TEST_F(SiteFromStorageTest, StoredAndLooseMaterialBothServeBeforeASlowCut) {
		registerHarvestable("SlowStickBush", "Stick", 2, 3, /*durability=*/200.0F);
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stick", 4);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({4.0F, 0.0F}, "Stick", 2, {colonist}, StoragePriority::Critical);
		const EntityID pile = makePile({-20.0F, 0.0F}, stickId, 5);
		remember(colonist, {-20.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		remember(colonist, {0.0F, 1.0F}, "SlowStickBush", assets::CapabilityType::Harvestable);
		bool	   cut = false;
		bool	   rose = false;
		uint32_t   last = 2;
		ASSERT_TRUE(runUntil([&] {
			cut = cut || running(colonist, "cut_and_carry_in");
			rose = rose || (!supplied(site) && stored(container, "Stick") > last);
			last = stored(container, "Stick");
			return supplied(site);
		}));
		EXPECT_FALSE(cut);
		EXPECT_FALSE(rose);
		EXPECT_EQ(delivered(site, "Stick"), 4U);
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity + stored(container, "Stick") + carried(colonist, "Stick"), 3U)
			<< "exactly the four the site wanted were taken";
	}

	TEST_F(SiteFromStorageTest, ABushBesideHimIsCutForASiteBeforeSticksStoredFarOffAreFetched) {
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stick", 2);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({20.0F, 0.0F}, "Stick", 2, {colonist});
		remember(colonist, {0.0F, 1.0F}, "StickBush", assets::CapabilityType::Harvestable);
		EXPECT_EQ(setsOutOn(colonist), "cut_and_carry_in");
		ASSERT_TRUE(runUntil([&] { return supplied(site); }));
		EXPECT_EQ(stored(container, "Stick"), 2U);
	}

	// The site wants twenty and he is on his way to the one Stick he knows of when he learns of twenty the other way. For one
	// unit the walks are too close to turn him; for all the site wants the twenty are far the cheaper. A storage container
	// short of its minimum by twenty is the same, whether a rule for Sticks or one for their category sets it.
	TEST_F(SiteFromStorageTest, ASourceTooSmallForTheSiteHoldsHimForNoLessThanTheSiteWants) {
		struct Case {
			const char* name;
			const char* minimumRule; // null for a site
			bool		isStored;
		};
		for (const auto& [name, minimumRule, isStored] :
			 {Case{"a site, lying loose", nullptr, false},
			  Case{"a site, in storage", nullptr, true},
			  Case{"a minimum of Sticks", "Stick", false},
			  Case{"a minimum of the category", "*", false}}) {
			SCOPED_TRACE(name);
			const EntityID wanting =
				minimumRule == nullptr
					? foundationWanting({0.0F, 6.0F}, "Stick", 20)
					: ruledStorageContainer(
						  {0.0F, 6.0F}, {StorageRule{.defName = minimumRule, .category = assets::ItemCategory::RawMaterial, .minAmount = 20}}
					  );
			const EntityID colonist = createColonist({0.0F, 0.0F});
			if (minimumRule != nullptr) {
				remember(colonist, {0.0F, 6.0F}, "StorageContainer", assets::CapabilityType::Storage);
			}
			const auto sticks = [&, inStorage = isStored](glm::vec2 at, uint32_t units) {
				if (inStorage) {
					return storageHolding(at, "Stick", units, {colonist});
				}
				remember(colonist, at, "Stick", assets::CapabilityType::Carryable);
				return makePile(at, stickId, units);
			};
			const EntityID one = sticks({30.0F, 0.0F}, 1);
			const char*	   chain = isStored ? "haul_from_container" : "haul_from_pile";
			ASSERT_EQ(setsOutOn(colonist), chain);
			ASSERT_EQ(claimedUnits(colonist, ClaimKind::InFlight), 1U);
			const EntityID twenty = sticks({-26.0F, 0.0F}, 20);
			for (int frame = 0; frame < 200; ++frame) {
				world->update(0.016F);
			}
			decide(colonist);
			ASSERT_TRUE(running(colonist, chain));
			EXPECT_EQ(getTask(colonist)->chain.source.position, fromLanding(-26.0F, 0.0F));
			EXPECT_EQ(claimedUnits(colonist, ClaimKind::InFlight), 20U);
			world->destroyEntity(colonist);
			for (const EntityID each : {wanting, one, twenty}) {
				destroyWorldEntity(*world, each);
			}
		}
	}

	// The pile is gone from what the colony knows the moment he lifts it: his goods still have their Haul, and both it and
	// the site have him working.
	TEST_F(SiteFromStorageTest, TheLastKnownGoodsKeepTheirHaulWhileHeCarriesThemIn) {
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stone", 5);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		makePile({3.0F, 0.0F}, stoneId, 5);
		remember(colonist, {3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		expectHaulServedBy(colonist, "Stone", 5, site, GoalStatus::Available, 1);
		ASSERT_TRUE(runUntil([&] { return supplied(site); }));
	}

	// Two of the seven are nowhere to be found, which is what the wait says; the five on their way still have a carrier.
	TEST_F(SiteFromStorageTest, GoodsShortOfTheNeedStillWaitOnASourceForTheRest) {
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stone", 7);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		makePile({3.0F, 0.0F}, stoneId, 5);
		remember(colonist, {3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		expectHaulServedBy(colonist, "Stone", 5, site, GoalStatus::NoSource, 1);
	}

	TEST_F(SiteFromStorageTest, AKnownBushDoesNotCloseTheHaulHeIsCarryingFor) {
		if (construction::tooCloseToPole(ecs::test::kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stick", 4);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({3.0F, 0.0F}, "Stick", 4, {colonist});
		remember(colonist, {0.0F, 1.0F}, "StickBush", assets::CapabilityType::Harvestable);
		expectHaulServedBy(colonist, "Stick", 4, site, GoalStatus::Available, 2);
	}

	// The site waits while nobody has seen the stones there are, and then takes them all, the storage container's minimum
	// or no.
	TEST_F(SiteFromStorageTest, AnUnknownStorageContainerLeavesTheSiteWaitingAndAKnownOneGivesItsMinimumToo) {
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stone", 2);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stone", 2, {});
		setMinimum(container, "Stone", 2);
		EXPECT_FALSE(runUntil([&] { return hauling(colonist); }, 300));
		const uint64_t umbrella = GoalTaskRegistry::Get().getGoalByDestination(site)->id;
		const auto	   ways = GoalTaskRegistry::Get().getChildGoals(umbrella);
		ASSERT_EQ(ways.size(), 1U);
		EXPECT_EQ(ways.front()->type, GoalType::Haul);
		EXPECT_EQ(ways.front()->status, GoalStatus::NoSource);

		remember(colonist, {3.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		ASSERT_TRUE(runUntil([&] { return supplied(site); }));
		EXPECT_EQ(stored(container, "Stone"), 0U);
		runUntil([] { return false; }, 60);
		EXPECT_TRUE(GoalTaskRegistry::Get().getChildGoals(umbrella).empty()) << "a supplied site asks for nothing";
	}

	// Three stones for a site and a station that want two each: no unit is promised twice, and none is lost.
	TEST_F(SiteFromStorageTest, ASiteAndAStationNeverClaimTheSameStoredUnits) {
		const EntityID site = foundationWanting({-5.0F, 6.0F}, "Stone", 2);
		const EntityID station = makeStation({5.0F, 6.0F}, {{"Stone", 2}}, 1);
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		const EntityID container = storageHolding({0.0F, -4.0F}, "Stone", 3, {first, second});
		bool		   overClaimed = false;
		runUntil([&] {
			overClaimed = overClaimed || claimedOf(container) > stored(container, "Stone");
			return false;
		}, 1200);
		EXPECT_FALSE(overClaimed);
		EXPECT_NE(supplied(site), crafted(station)) << "one stone short for the other";
		const uint32_t used = crafted(station) ? 2U : 0U;
		EXPECT_EQ(
			used + delivered(site, "Stone") + stored(station, "Stone") + stored(container, "Stone") + carried(first, "Stone") +
				carried(second, "Stone"),
			3U
		);
	}

	// The site is cancelled while its stones are in his hands: they go back to storage, with none lost.
	TEST_F(SiteFromStorageTest, GoodsFetchedForACancelledSiteGoBackToStorage) {
		const EntityID site = foundationWanting({0.0F, 6.0F}, "Stone", 3);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Stone", 5, {colonist});
		ASSERT_TRUE(runUntil([&] { return carried(colonist, "Stone") == 3; }));
		destroyWorldEntity(*world, site);
		ASSERT_TRUE(runUntil([&] { return stored(container, "Stone") == 5; }));
		EXPECT_EQ(carried(colonist, "Stone"), 0U);
	}

	enum class SiteTaken : std::uint8_t { InThePass, BetweenUpdates, BeforeThePass, WithItsWall, WithWorkDone };
	struct SiteTakenAway {
		const char* name;
		SiteTaken	how;
		uint32_t	sticksLeft;		// of the 2 the site held
		uint32_t	wallLeft = 0;	// of the 4 Wood in a door's wall
		const char* item = "Stone";
	};
	std::ostream& operator<<(std::ostream& out, const SiteTakenAway& taken) { return out << taken.name; }

	class SiteTakenAwayTest : public SiteFromStorageTest, public ::testing::WithParamInterface<SiteTakenAway> {
	  protected:
		static constexpr float kUpdate = 0.016F;

		void SetUp() override {
			SiteFromStorageTest::SetUp();
			sites = &world->getSystem<ConstructionSystem>();
			const auto land = [this](Goods goods, world::WorldPoint at, world::WorldPoint) { landings.emplace_back(std::move(goods), at); };
			ai->setDropResourceCallback(land);
			actions->setDropResourceCallback(land);
			sites->setDropResourceCallback(land);
			// As the game's: half of what a torn-down structure is made of, its record at once, and its entity with the
			// deferred removals.
			const auto takenDown = [this](EntityID entity) {
				const world::WorldPoint at = placeOf(*world, entity);
				for (const auto& [defName, quantity] : world->getComponent<StructureBlueprint>(entity)->salvage(50.0F)) {
					landings.emplace_back(makeGoods(*world, defName, quantity), at);
				}
				if (const Structure& structure = *world->getComponent<Structure>(entity); structure.kind == StructureKind::Opening) {
					topology.removeOpening(structure.graphId);
				} else if (structure.kind == StructureKind::Wall) {
					topology.removeSegment(structure.graphId);
				}
				removals.push_back(entity);
			};
			sites->setStructureDeconstructedCallback(takenDown);
			actions->setStructureDeconstructedCallback(takenDown);
		}

		/// One update, and the game's deferred edits at its end: removals, then drops.
		void update() {
			world->update(kUpdate);
			++updates;
			for (const EntityID entity : std::exchange(removals, {})) {
				world->destroyEntity(entity);
			}
			for (auto& [goods, at] : std::exchange(landings, {})) {
				const std::string defName = goods.defName();
				const EntityID	  pile = world->createEntity();
				world->addComponent<Appearance>(pile, Appearance{defName});
				makeLoosePile(*world, pile, at, std::move(goods));
			}
		}

		/// Lying loose, in an inventory, or on a site's manifest.
		[[nodiscard]] uint32_t everywhere(const char* item) {
			uint32_t total = 0;
			for (auto [entity, inventory] : world->view<Inventory>()) {
				total += availableQuantity(inventory, item);
			}
			for (auto [entity, pile, appearance] : world->view<ResourceStack, Appearance>()) {
				total += appearance.defName == item ? pile.quantity : 0U;
			}
			for (auto [entity, blueprint] : world->view<StructureBlueprint>()) {
				total += delivered(entity, item);
			}
			return total;
		}

		/// A built wall of 4 Wood.
		EntityID builtWall() {
			const auto segment = topology.commitSegment(
				construction::test::landingFrame(), {-2000, 6000}, {2000, 6000}, "Wood", "Standard", construction::kInvalidFoundation, topology.version()
			);
			EXPECT_TRUE(segment.ok());
			topology.setSegmentState(segment.id, construction::FoundationState::Built);
			const EntityID wall = world->createEntity();
			ecs::setPosition(*world, wall, fromLanding(0.0F, 6.0F));
			world->addComponent<Structure>(wall, Structure{StructureKind::Wall, segment.id});
			StructureBlueprint built;
			built.phase = StructureBlueprint::BuildPhase::Complete;
			built.required = built.delivered = {{"Wood", 4}};
			built.workTotal = built.workDone = 1.0F;
			world->addComponent<StructureBlueprint>(wall, std::move(built));
			topology.setSegmentEntity(segment.id, wall);
			sites->setConstructionWorld(&topology);
			return wall;
		}

		void makeDoorIn(EntityID wall, EntityID site) {
			const construction::OpeningId door =
				topology.addOpening(world->getComponent<Structure>(wall)->graphId, 0.5F, "Door", "Wood", "Regular");
			*world->getComponent<Structure>(site) = Structure{StructureKind::Opening, door};
			topology.setOpeningEntity(door, site);
		}

		construction::ConstructionWorld					 topology;
		ConstructionSystem*								 sites = nullptr;
		std::vector<std::pair<Goods, world::WorldPoint>> landings;
		std::vector<EntityID>							 removals;
		std::uint32_t									 updates = 0;
	};

	// The site is taken from him in the update his put on it ends in, or just before that update, and takes none of what he
	// brought: all of it goes back to storage. What was built gives back half of what is in it. He tries no second put on it,
	// but where the order comes just after a pass over the sites: its goal stands until the next one, so he may try again.
	TEST_P(SiteTakenAwayTest, WhatHeBroughtGoesBackToStorageWhole) {
		const SiteTaken how = GetParam().how;
		const char*		item = GetParam().item;
		const EntityID	wall = how == SiteTaken::WithItsWall ? builtWall() : kInvalidEntity;
		const EntityID	site = foundationWanting({0.0F, 6.0F}, item, 3);
		const EntityID	ordered = wall != kInvalidEntity ? wall : site;
		if (wall != kInvalidEntity) {
			makeDoorIn(wall, site);
		}
		auto&			manifest = *world->getComponent<StructureBlueprint>(site);
		manifest.required.emplace_back("Stick", 2);
		ASSERT_EQ(manifest.recordDelivery("Stick", 2), 2U);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const EntityID container = storageHolding({3.0F, 0.0F}, item, 5, {colonist});
		const uint32_t inWall = wall != kInvalidEntity ? 4U : 0U;
		const auto	   ofWall = [&] { return item == std::string_view("Wood") ? 0U : everywhere("Wood"); };

		Action&	   action = *world->getComponent<Action>(colonist);
		const auto putting = [&] {
			return action.isActive() && std::holds_alternative<PutReceiver>(action.rowTarget) &&
				   std::get<PutReceiver>(action.rowTarget).receiverEntityId == static_cast<uint64_t>(site);
		};
		for (int frame = 0; frame < 6000 && !putting(); ++frame) {
			update();
			arriveEveryone();
		}
		ASSERT_TRUE(putting());
		const auto giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(5);
		while (putting() && action.elapsed < action.duration - (kUpdate * kClockRate)) {
			ASSERT_LT(std::chrono::steady_clock::now(), giveUp) << "the put never neared its end: " << action.elapsed << " of " << action.duration << " s";
			update();
		}
		ASSERT_TRUE(putting());
		ASSERT_EQ(carried(colonist, item), 3U);
		ASSERT_EQ(everywhere(item), 5U);
		ASSERT_EQ(everywhere("Stick"), 2U);
		ASSERT_EQ(ofWall(), inWall);

		if (how == SiteTaken::BetweenUpdates) {
			sites->cancelBlueprint(site);
		} else {
			// An order only marks what it takes until the pass, so the put is kept short of its end until the pass is next,
			// or has just run.
			const float			elapsed = action.elapsed;
			const std::uint32_t toPass = how == SiteTaken::BeforeThePass ? 0U : 1U;
			while ((updates + toPass) % ConstructionSystem::kPassUpdates != 0) {
				action.elapsed = 0.0F;
				update();
			}
			action.elapsed = elapsed;
			StructureBlueprint& down = *world->getComponent<StructureBlueprint>(ordered);
			down.workDone = how == SiteTaken::WithWorkDone ? 1.0F : down.workDone;
			down.demolishing = true;
		}
		update();
		ASSERT_FALSE(putting()) << "the put ended in this update";
		if (how == SiteTaken::BeforeThePass) {
			ASSERT_TRUE(world->isAlive(site)) << "the pass is still to come";
		} else if (how == SiteTaken::WithWorkDone) {
			const GoalTask* teardown = GoalTaskRegistry::Get().getGoalByDestination(site);
			ASSERT_NE(teardown, nullptr);
			ASSERT_EQ(teardown->type, GoalType::Deconstruct) << "the pass ran in this update";
		} else {
			ASSERT_FALSE(world->isAlive(site)) << "the site went in this update";
		}
		EXPECT_EQ(carried(colonist, item), 3U);
		EXPECT_EQ(everywhere(item), 5U);
		EXPECT_EQ(everywhere("Stick"), 2U);
		EXPECT_EQ(ofWall(), inWall);

		bool putAgain = false;
		for (int frame = 0; frame < 6000 && (stored(container, item) < 5 || world->isAlive(site) || world->isAlive(ordered)); ++frame) {
			arriveEveryone();
			update();
			putAgain = putAgain || putting();
		}
		EXPECT_TRUE(!putAgain || how == SiteTaken::BeforeThePass);
		EXPECT_FALSE(world->isAlive(site));
		EXPECT_FALSE(world->isAlive(ordered));
		EXPECT_EQ(carried(colonist, item), 0U);
		EXPECT_EQ(stored(container, item), 5U);
		EXPECT_EQ(everywhere(item), 5U);
		EXPECT_EQ(everywhere("Stick"), GetParam().sticksLeft);
		EXPECT_EQ(ofWall(), GetParam().wallLeft);
	}

	INSTANTIATE_TEST_SUITE_P(
		EachWay,
		SiteTakenAwayTest,
		::testing::Values(
			SiteTakenAway{"cancelled_in_the_update_it_ends_in", SiteTaken::InThePass, 2},
			SiteTakenAway{"cancelled_in_the_update_it_ends_in_two_hands", SiteTaken::InThePass, 2, 0, "Wood"},
			SiteTakenAway{"cancelled_between_updates", SiteTaken::BetweenUpdates, 2},
			SiteTakenAway{"ordered_just_after_a_pass", SiteTaken::BeforeThePass, 2},
			SiteTakenAway{"a_door_with_its_wall", SiteTaken::WithItsWall, 2, 2},
			SiteTakenAway{"ordered_down_with_work_done", SiteTaken::WithWorkDone, 1}
		),
		[](const auto& info) { return std::string(info.param.name); }
	);

	/// A colonist between two cuts of a gathering for `site`: its task is the next cut, toward a tree it
	/// has not reached, and it holds an armful of three wood under that cut's cargo claims.
	class ArmfulBetweenCutsTest : public ChainClaimsTest {
	  protected:
		void SetUp() override {
			ChainClaimsTest::SetUp();
			ai->setDropResourceCallback(countedDrops([this](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { dropped += quantity; }));
			gathered = constructionSite({0.0F, 30.0F}, "Wood", 10);
			colonist = createColonist({0.0F, 0.0F});
			auto& inventory = *world->getComponent<Inventory>(colonist);
			ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 3), 3U);
			ASSERT_EQ(
				startHandedLeg(
					colonist,
					{.work = "cut_for_goal",
					 .source = plantSource({50.0F, 50.0F}, ecs::test::numberedKey(1), woodId),
					 .destination = gathered.blueprint,
					 .destinationAt = {0.0F, 30.0F},
					 .root = gathered.umbrella,
					 .item = woodId,
					 .cargo = 3,
					 .rung = "committed_work"}
				),
				ChainRun::Running
			);
			const Task& task = *getTask(colonist);
			ASSERT_TRUE(cutting(colonist));
			ASSERT_EQ(task.state, TaskState::Moving);
			ASSERT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 3U);
			ASSERT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 3U);
		}

		uint32_t heldWood() { return ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Wood"); }

		Site	 gathered{};
		EntityID colonist = kInvalidEntity;
		uint32_t dropped = 0;
	};

	// Another site nearer by wants the same wood (its cut, or the armful carried there) and is picked: no
	// leg of this gathering, so the colonist keeps its armful and its leg rather than dropping the wood.
	TEST_F(ArmfulBetweenCutsTest, AnotherSitesPickDoesNotDropTheArmful) {
		registerHarvestable("Oak", "Wood", 2, 2);
		const Site other = constructionSite({3.0F, 0.0F}, "Wood", 10);
		GoalTask cut;
		cut.type = GoalType::Harvest;
		cut.owner = GoalOwner::ConstructionGoalSystem;
		cut.destinationEntity = other.blueprint;
		cut.destinationPosition = fromLanding(3.0F, 0.0F);
		cut.yieldDefNameId = woodId;
		cut.parentGoalId = other.umbrella;
		GoalTaskRegistry::Get().createGoal(std::move(cut));
		remember(colonist, {2.0F, 0.0F}, "Oak", assets::CapabilityType::Harvestable);

		decide(colonist);
		const EvaluatedOption* chosen = world->getComponent<DecisionTrace>(colonist)->getSelected();
		ASSERT_NE(chosen, nullptr);
		ASSERT_EQ(GoalTaskRegistry::Get().rootOf(chosen->chainGoalId), other.umbrella) << "a pick for the other site";
		EXPECT_TRUE(isNear(getTask(colonist)->targetPosition, glm::vec2(50.0F, 50.0F))) << "the leg it was on is kept";
		EXPECT_EQ(heldWood(), 3U);
		EXPECT_EQ(dropped, 0U);
	}

	// A cut bumped off its tree (task-claims.md, Bumping) ends at the next decision though it carries an armful: the guard
	// that keeps the armful from a same-tier pick keeps it here by carrying it in, and the leg toward the taken tree goes.
	// The bump is set as AIDecisionSystem::bumpHolder leaves it: the claim on the tree gone, the task marked.
	TEST_F(ArmfulBetweenCutsTest, ABumpedCutCarriesItsArmfulInRatherThanHoldTheLeg) {
		registerHarvestable("Oak", "Wood", 2, 2);
		const Site other = constructionSite({3.0F, 0.0F}, "Wood", 10);
		GoalTask cut;
		cut.type = GoalType::Harvest;
		cut.owner = GoalOwner::ConstructionGoalSystem;
		cut.destinationEntity = other.blueprint;
		cut.destinationPosition = fromLanding(3.0F, 0.0F);
		cut.yieldDefNameId = woodId;
		cut.parentGoalId = other.umbrella;
		GoalTaskRegistry::Get().createGoal(std::move(cut));
		remember(colonist, {2.0F, 0.0F}, "Oak", assets::CapabilityType::Harvestable);
		const EntityID bumper = createColonist({60.0F, 60.0F});
		Task& bumpedTask = *getTask(colonist);
		bumpedTask.claims.eraseIf([](const Claim& claim) { return claim.kind() == ClaimKind::Use; });
		bumpedTask.bumpedBy = bumper;

		decide(colonist);
		EXPECT_TRUE(running(colonist, "carry_in")) << "the armful is kept by carrying it in";
		EXPECT_EQ(getTask(colonist)->chain.goal.rootGoalId, gathered.umbrella);
		EXPECT_EQ(getTask(colonist)->bumpedBy, kInvalidEntity);
		EXPECT_EQ(heldWood(), 3U);
		EXPECT_EQ(dropped, 0U);
	}

	// The root is gone and nothing else is on offer: no delivery is left to protect, so the cut is let go
	// and the armful nobody wants is put down rather than walked off with on a wander.
	TEST_F(ArmfulBetweenCutsTest, ALostRootPutsTheArmfulDown) {
		GoalTaskRegistry::Get().removeGoal(gathered.umbrella);
		decide(colonist);
		EXPECT_TRUE(running(colonist, "human/stroll"));
		EXPECT_EQ(heldWood(), 0U);
		EXPECT_EQ(dropped, 3U);
	}

	// A top-up cut that arrives to find its tree gone from memory starts nothing and ends there, holding
	// no Arrived task the two-hand guard could keep; the armful is carried in at the next decision.
	TEST_F(ArmfulBetweenCutsTest, ACutWhoseTreeIsGoneEndsAndTheArmfulIsCarriedIn) {
		act(colonist, {50.0F, 50.0F});
		EXPECT_FALSE(getTask(colonist)->isActive());
		EXPECT_EQ(heldWood(), 3U);

		decide(colonist);
		EXPECT_TRUE(running(colonist, "carry_in"));
		EXPECT_TRUE(getTask(colonist)->chain.goal.carried);
		EXPECT_EQ(getTask(colonist)->chain.goal.rootGoalId, gathered.umbrella);
		EXPECT_EQ(dropped, 0U);
	}

	// =============================================================================
	// Batching: a colonist gathering for a root fills its trip before walking (task-claims.md,
	// Batching). Colonists walk (MovementSystem and PhysicsSystem, no mesh: direct steering) and every
	// cut starts its plant's regrowth, so nothing teleports and each plant gives once.
	// =============================================================================

	class ChainWalkTest : public ChainClaimsTest {
	  protected:
		void SetUp() override {
			ChainClaimsTest::SetUp();
			world->registerSystem<MovementSystem>();
			world->registerSystem<PhysicsSystem>();
			registerItem("Fibre", 1, kFibreKg);
			assets::AssetDefinition reed;
			reed.defName = "Reed";
			reed.label = "Reed";
			reed.capabilities.harvestable = assets::HarvestableCapability{};
			reed.capabilities.harvestable->yieldDefName = "Fibre";
			reed.capabilities.harvestable->amountMin = 3;
			reed.capabilities.harvestable->amountMax = 3;
			reed.capabilities.harvestable->durability = 1.0F;
			reed.capabilities.harvestable->regrowthTime = 600.0F;
			reed.capabilities.harvestable->destructive = false;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(reed));
			fibreId = assets::AssetRegistry::Get().getDefNameId("Fibre");
			actions->setTakeSourceCallback([this](const std::string&, world::WorldPoint at, ActionSystem::SourceTake take, float) {
				if (std::find(felled.begin(), felled.end(), at) != felled.end()) {
					return ActionSystem::SourceState::Gone;
				}
				if (take == ActionSystem::SourceTake::Remove) {
					felled.push_back(at);
					return ActionSystem::SourceState::Ready;
				}
				const bool wasCut = std::find(cut.begin(), cut.end(), at) != cut.end();
				if (take == ActionSystem::SourceTake::Regrow && !wasCut) {
					cut.push_back(at);
				}
				return wasCut ? ActionSystem::SourceState::OnCooldown : ActionSystem::SourceState::Ready;
			});
			ai->setSourceRegrowthCallback([this](uint32_t, world::WorldPoint at, double) {
				return std::find(cut.begin(), cut.end(), at) != cut.end() ? std::optional<double>{1.0e9} : std::nullopt;
			});
			actions->setDropResourceCallback(countedDrops([this](const std::string& defName, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
				drops.push_back({assets::AssetRegistry::Get().getDefNameId(defName), {x, y}, quantity});
			}));
		}

		/// Land the drops queued this frame as loose piles, merged into a pile already at the spot, and let
		/// every watcher see them (vision, in the game).
		void landDrops() {
			for (const Drop& drop : drops) {
				EntityID pile = actions->loosePiles().find(*world, drop.item, kLanding + drop.at);
				if (pile != kInvalidEntity) {
					world->getComponent<ResourceStack>(pile)->quantity += drop.quantity;
				} else {
					pile = world->createEntity();
					ecs::setPosition(*world, pile, kLanding + drop.at);
					makeLoosePile(*world, pile, drop.item, kLanding + drop.at, drop.quantity);
					piles.emplace_back(pile, drop.item);
				}
				for (EntityID watcher : watchers) {
					remember(watcher, drop.at, assets::AssetRegistry::Get().getDefName(drop.item), assets::CapabilityType::Carryable);
				}
				dropped += drop.quantity;
			}
			drops.clear();
		}

		uint32_t onTheGround(uint32_t item) {
			uint32_t total = 0;
			for (const auto& [pile, pileItem] : piles) {
				if (pileItem == item && world->isAlive(pile)) {
					total += world->getComponent<ResourceStack>(pile)->quantity;
				}
			}
			return total;
		}

		/// A blueprint wanting `needed` fibre and its construction umbrella with a cutting child.
		Site fibreSite(glm::vec2 position, uint32_t needed) {
			const Site site = constructionSite(position, "Fibre", needed);
			childOf(site, position);
			return site;
		}

		void childOf(const Site& site, glm::vec2 position, uint32_t item = 0) {
			GoalTask harvest;
			harvest.type = GoalType::Harvest;
			harvest.owner = GoalOwner::ConstructionGoalSystem;
			harvest.destinationEntity = site.blueprint;
			harvest.destinationPosition = kLanding + position;
			harvest.yieldDefNameId = item != 0 ? item : fibreId;
			harvest.parentGoalId = site.umbrella;
			GoalTaskRegistry::Get().createGoal(std::move(harvest));
		}

		void rememberReeds(EntityID colonist, std::initializer_list<glm::vec2> reeds) {
			for (const glm::vec2 reed : reeds) {
				remember(colonist, reed, "Reed", assets::CapabilityType::Harvestable);
			}
		}

		uint32_t delivered(const Site& site) {
			const auto* blueprint = world->getComponent<StructureBlueprint>(site.blueprint);
			return blueprint->required.front().second - blueprint->remaining(blueprint->required.front().first);
		}

		/// Run frames until `done` holds; each delivery to the site and each cut the colonist lands is
		/// counted.
		template <typename Done> bool walkUntil(const Site& site, EntityID colonist, Done done, int maxFrames = 4000) {
			uint32_t lastDelivered = delivered(site);
			uint32_t lastCarried = carriedFibre(colonist);
			for (int frame = 0; frame < maxFrames; ++frame) {
				world->update(0.1F);
				landDrops();
				const uint32_t nowDelivered = delivered(site);
				const uint32_t nowCarried = carriedFibre(colonist);
				trips += nowDelivered > lastDelivered ? 1 : 0;
				cuts += nowCarried > lastCarried ? 1 : 0;
				lastDelivered = nowDelivered;
				lastCarried = nowCarried;
				if (done()) {
					return true;
				}
			}
			return false;
		}

		/// Run 0.1 s frames, landing drops, until `done` holds.
		template <typename Done> bool run(Done done, int maxFrames = 4000) {
			for (int frame = 0; frame < maxFrames; ++frame) {
				world->update(0.1F);
				landDrops();
				if (done()) {
					return true;
				}
			}
			return false;
		}

		uint32_t carriedFibre(EntityID colonist) { return ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Fibre"); }

		uint32_t perTrip() { return ecs::cargoUnitsPerTrip(assets::AssetRegistry::Get(), "Fibre", Inventory::createForColonist().carryCapacityKg); }

		static constexpr float kFibreKg = 3.5F;
		uint32_t			   fibreId = 0;
		std::vector<world::WorldPoint> cut;
		std::vector<world::WorldPoint> felled;
		struct Drop {
			uint32_t  item = 0;
			glm::vec2 at{0.0F, 0.0F};
			uint32_t  quantity = 0;
		};
		std::vector<Drop>							drops;
		std::vector<std::pair<EntityID, uint32_t>> piles;
		std::vector<EntityID>						watchers;
		uint32_t									dropped = 0;
		int					   trips = 0;
		int					   cuts = 0;
	};

	// Twenty fibre at three a cut: the colonist cuts until its trip is full and only then walks, so the
	// trips are as few as its carry allows, not one per cut. Per trip the cut demand never passes what
	// the trip can still take.
	TEST_F(ChainWalkTest, AColonistFillsItsTripBeforeWalking) {
		const Site	   site = fibreSite({0.0F, 12.0F}, 20);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {{2.0F, 0.0F}, {3.0F, 1.0F}, {4.0F, 0.0F}, {5.0F, 1.0F}, {6.0F, 0.0F}, {7.0F, 1.0F}, {8.0F, 0.0F}, {9.0F, 1.0F}});
		ASSERT_EQ(perTrip(), 10U);

		uint32_t mostCarried = 0;
		uint32_t mostInFlight = 0;
		ASSERT_TRUE(walkUntil(site, colonist, [&] {
			mostCarried = std::max(mostCarried, carriedFibre(colonist));
			mostInFlight = std::max(mostInFlight, ai->claimIndex().inFlight(site.umbrella, fibreId, {}));
			return delivered(site) == 20;
		})) << "delivered " << delivered(site);
		EXPECT_EQ(trips, 3) << "nine, nine, and the last two";
		EXPECT_EQ(cuts, 7);
		EXPECT_EQ(cut.size(), 7U);
		EXPECT_EQ(mostCarried, 9U) << "a tenth unit is no room for a cut of three";
		EXPECT_LE(mostInFlight, perTrip()) << "the cuts of one trip never claim more than it carries";
		EXPECT_EQ(dropped, 0U) << "no cut landed more than fit";
		EXPECT_EQ(delivered(site) + carriedFibre(colonist), 3U * static_cast<uint32_t>(cut.size())) << "every unit the reeds gave is accounted for";
	}

	// A first cut into a pack with room for one unit lands one and drops the other two beside the reed as
	// a pile, which is carried in before another reed is cut: nothing a cut gives is lost.
	TEST_F(ChainWalkTest, WhatACutCannotCarryDropsAsAPile) {
		registerItem("Rock", 1, 31.0F);
		const Site	   site = fibreSite({0.0F, 12.0F}, 3);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		watchers = {colonist};
		auto& inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Rock", 1);
		rememberReeds(colonist, {{2.0F, 0.0F}, {4.0F, 0.0F}});
		ASSERT_EQ(pickupUnitsThatFit(inventory, assets::AssetRegistry::Get(), "Fibre", carriedCargoMassKg(inventory, assets::AssetRegistry::Get())), 1U);

		ASSERT_TRUE(walkUntil(site, colonist, [&] { return dropped > 0; }));
		EXPECT_EQ(dropped, 2U) << "the two that did not fit";
		EXPECT_EQ(carriedFibre(colonist), 1U);
		ASSERT_TRUE(walkUntil(site, colonist, [&] { return delivered(site) == 3; })) << "delivered " << delivered(site);
		EXPECT_EQ(cut.size(), 1U) << "the pile is carried in before the second reed is cut";
		EXPECT_EQ(delivered(site) + carriedFibre(colonist) + onTheGround(fibreId), 3U);
	}

	// A fell gives seven logs; an armful holds five. The two that fall are carried in before another tree
	// is felled (a fell takes far longer than the walk back to them), and the second tree falls only once the room left takes
	// all the site still wants.
	TEST_F(ChainWalkTest, AFellsOverflowIsFetchedBeforeAnotherTreeFalls) {
		registerItem("Log", 2, 7.0F);
		assets::AssetDefinition pine;
		pine.defName = "Pine";
		pine.label = "Pine";
		pine.capabilities.harvestable = assets::HarvestableCapability{};
		pine.capabilities.harvestable->yieldDefName = "Log";
		pine.capabilities.harvestable->amountMin = 7;
		pine.capabilities.harvestable->amountMax = 7;
		pine.capabilities.harvestable->durability = 200.0F;
		pine.capabilities.harvestable->destructive = true;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(pine));
		const uint32_t logId = assets::AssetRegistry::Get().getDefNameId("Log");
		ASSERT_EQ(ecs::cargoUnitsPerTrip(assets::AssetRegistry::Get(), "Log", Inventory::createForColonist().carryCapacityKg), 5U);

		const Site site = constructionSite({0.0F, 12.0F}, "Log", 10);
		childOf(site, {0.0F, 12.0F}, logId);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		watchers = {colonist};
		for (const glm::vec2 tree : {glm::vec2{3.0F, 0.0F}, glm::vec2{6.0F, 0.0F}, glm::vec2{9.0F, 0.0F}}) {
			remember(colonist, tree, "Pine", assets::CapabilityType::Harvestable);
		}
		const auto logs = [&] { return ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Log"); };

		int		 firstPickup = -1;
		int		 secondFell = -1;
		uint32_t lastGround = 0;
		for (int frame = 0; frame < 4000 && delivered(site) < 10; ++frame) {
			world->update(0.1F);
			landDrops();
			const uint32_t ground = onTheGround(logId);
			if (firstPickup < 0 && ground < lastGround) {
				firstPickup = frame;
			}
			lastGround = ground;
			if (secondFell < 0 && felled.size() == 2) {
				secondFell = frame;
			}
		}
		ASSERT_EQ(delivered(site), 10U);
		ASSERT_GE(firstPickup, 0) << "the overflow was never picked up";
		ASSERT_GE(secondFell, 0);
		EXPECT_LT(firstPickup, secondFell) << "the pile is taken up before another tree falls";
		EXPECT_EQ(felled.size(), 2U) << "five, then two from the pile and three from a second tree";
		EXPECT_EQ(delivered(site) + logs() + onTheGround(logId), 7U * static_cast<uint32_t>(felled.size())) << "every log is accounted for";
	}

	// While the first colonist gathers, what it carries and the cut it has accepted are its in-flight:
	// a second colonist sees the need covered and does not cut.
	TEST_F(ChainWalkTest, ASecondColonistDoesNotCutWhatTheFirstCarriesAndHasAccepted) {
		const Site	   site = fibreSite({0.0F, 12.0F}, 6);
		const EntityID first = createColonist({0.0F, 0.0F});
		rememberReeds(first, {{2.0F, 0.0F}, {4.0F, 0.0F}, {6.0F, 0.0F}});

		ASSERT_TRUE(walkUntil(site, first, [&] { return cutting(first) && claimOf(*getTask(first), ClaimKind::Inbound).has_value(); }))
			<< "the first never went on to a second cut";
		const Task& gathering = *getTask(first);
		EXPECT_EQ(claimOf(gathering, ClaimKind::Inbound)->quantity(), 3U) << "the first cut's goods ride along";
		EXPECT_EQ(claimOf(gathering, ClaimKind::InFlight)->quantity(), 6U) << "carried plus the accepted cut";

		const EntityID second = createColonist({0.0F, 1.0F});
		rememberReeds(second, {{2.0F, 0.0F}, {4.0F, 0.0F}, {6.0F, 0.0F}});
		decide(second);
		EXPECT_FALSE(cutting(second));
		EXPECT_EQ(chainOptionOf(second, "cut_and_carry_in", OptionStatus::Available), nullptr);
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, fibreId, {}), 6U);
	}

	// A partly full trip whose other sources are regrowing or reserved is delivered as it is.
	// Once the colonist has chosen to carry its cut in, a reed that becomes ready on the way does not turn
	// it back: the chosen carry-in outranks a top-up cut for the same site.
	TEST_F(ChainWalkTest, AChosenCarryInIsNotTurnedBackByAReadySource) {
		const Site		site = fibreSite({0.0F, 12.0F}, 20);
		const glm::vec2 later{4.0F, 0.0F};
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {{2.0F, 0.0F}, later});
		cut.push_back(kLanding + later); // regrowing until the colonist is on its way
		ASSERT_TRUE(walkUntil(site, colonist, [&] { return carryingIn(colonist) && getTask(colonist)->deliveryChosen; }));
		// The reed is ready, and he sees it so: a regrowing source is not asked about again before the time it gave.
		std::erase(cut, kLanding + later);
		world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding + later, assets::AssetRegistry::Get().getDefNameId("Reed"));
		rememberReeds(colonist, {later});
		decide(colonist);
		const Task& task = *getTask(colonist);
		EXPECT_TRUE(carryingIn(colonist));
		EXPECT_TRUE(task.deliveryChosen);
		EXPECT_TRUE(isNear(task.targetPosition, glm::vec2(0.0F, 12.0F)));
		const EvaluatedOption* ready = chainOptionOf(colonist, "cut_and_carry_in", OptionStatus::Available);
		ASSERT_NE(ready, nullptr) << "the ready reed is on offer";
		EXPECT_EQ(ready->gatheringRank, 0) << "but no longer as a leg of the trip";
	}

	// A need between two cuts keeps the cut's goods as its suspended record, and the next cut adopts them;
	// taking the colonist under player control then leaves no claim, and the goods with the colonist.
	TEST_F(ChainWalkTest, ANeedBetweenCutsKeepsTheGoodsForTheNextCut) {
		const Site	   site = fibreSite({0.0F, 12.0F}, 20);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {{2.0F, 0.0F}, {4.0F, 0.0F}, {6.0F, 0.0F}});
		ASSERT_TRUE(walkUntil(site, colonist, [&] { return cutting(colonist) && claimOf(*getTask(colonist), ClaimKind::Inbound).has_value(); }));
		Task&		   task = *getTask(colonist);
		const uint64_t gathering = task.instanceId;

		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		ASSERT_EQ(task.load.size(), 1U);
		EXPECT_EQ(task.load[0].instanceId, gathering);
		EXPECT_EQ(cargoOnClaims(task.load[0].claims, site.umbrella, fibreId), 3U) << "the cut's goods, not its uncut yield";
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, fibreId, {}), 3U);

		removeItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 100.0F;
		task.clear();
		decide(colonist);
		ASSERT_TRUE(cutting(colonist));
		EXPECT_EQ(task.instanceId, gathering) << "the next cut adopts the record";
		EXPECT_TRUE(task.load.empty());
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 3U);

		ai->enterControl(colonist);
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, fibreId, {}), 0U);
		EXPECT_EQ(carriedFibre(colonist), 3U) << "the goods stay with the colonist";
	}

	TEST_F(ChainWalkTest, APartlyFullTripIsDeliveredWhenNoOtherSourceIsFree) {
		const Site		site = fibreSite({0.0F, 12.0F}, 20);
		const glm::vec2 own{2.0F, 0.0F};
		const glm::vec2 taken{-6.0F, 0.0F};
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {own, taken});
		const EntityID other = createColonist({-5.0F, 0.0F});
		rememberReeds(other, {taken});
		world->addComponent<Skills>(other, Skills{}).setLevel("Farming", 0.0F);

		decideAll({other, colonist});
		ASSERT_TRUE(cutting(other));
		ASSERT_EQ(
			std::get<PlaceKey>(getTask(other)->chain.source.identity), placeKey(kLanding + taken, assets::AssetRegistry::Get().getDefNameId("Reed"))
		);
		// Walk until the colonist has decided again with its first cut in hand, and chosen to carry it in.
		ASSERT_TRUE(walkUntil(site, colonist, [&] { return carriedFibre(colonist) == 3U && carryingIn(colonist) && getTask(colonist)->deliveryChosen; }
		));
		const Task& task = *getTask(colonist);
		EXPECT_TRUE(carryingIn(colonist));
		EXPECT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 3U) << "three of a trip of " << perTrip();
		// Its own reed is regrowing; the far one is the other colonist's (held, or already cut).
		EXPECT_EQ(chainOptionOf(colonist, "cut_and_carry_in", OptionStatus::Available), nullptr);
		EXPECT_NE(chainOptionOf(colonist, "cut_and_carry_in", OptionStatus::Regrowing), nullptr);
		ASSERT_TRUE(walkUntil(site, colonist, [&] { return carriedFibre(colonist) == 0U; }, 400));
		EXPECT_GE(delivered(site), 3U);
	}

	// Two colonists gather for one site and their cuts interleave until its need is met exactly: what they
	// claim together never passes the need, no reed is cut beyond it, and every unit cut is delivered.
	TEST_F(ChainWalkTest, TwoGatherersMeetANeedExactly) {
		const Site					 site = fibreSite({0.0F, 12.0F}, 12);
		const EntityID				 first = createColonist({0.0F, 0.0F});
		const EntityID				 second = createColonist({1.0F, 0.0F});
		const std::vector<glm::vec2> reeds{{2.0F, 0.0F}, {3.0F, 1.0F}, {4.0F, 0.0F}, {5.0F, 1.0F}, {-2.0F, 0.0F}, {-3.0F, 1.0F}, {-4.0F, 0.0F}};
		for (const EntityID colonist : {first, second}) {
			for (const glm::vec2 reed : reeds) {
				remember(colonist, reed, "Reed", assets::CapabilityType::Harvestable);
			}
		}

		std::array<int, 2>		cutsBy{};
		std::array<uint32_t, 2> lastCarried{};
		uint32_t				mostInFlight = 0;
		const auto				settled = [&] {
			 return delivered(site) == 12 && carriedFibre(first) + carriedFibre(second) == 0 &&
					!running(first, "cut_and_carry_in") && !running(second, "cut_and_carry_in");
		};
		bool done = false;
		for (int frame = 0; frame < 6000 && !done; ++frame) {
			world->update(0.1F);
			landDrops();
			const std::array<EntityID, 2> both{first, second};
			for (size_t i = 0; i < both.size(); ++i) {
				const uint32_t now = carriedFibre(both[i]);
				cutsBy[i] += now > lastCarried[i] ? 1 : 0;
				lastCarried[i] = now;
			}
			mostInFlight = std::max(mostInFlight, ai->claimIndex().inFlight(site.umbrella, fibreId, {}));
			done = settled();
		}
		ASSERT_TRUE(done) << "delivered " << delivered(site);
		EXPECT_GT(cutsBy[0], 0);
		EXPECT_GT(cutsBy[1], 0) << "both cut";
		EXPECT_LE(mostInFlight, 12U) << "together they never claim past the need";
		EXPECT_EQ(cut.size(), 4U) << "four cuts of three and none beyond";
		EXPECT_EQ(dropped, 0U);
		walkUntil(site, first, [] { return false; }, 300);
		EXPECT_EQ(cut.size(), 4U);
		EXPECT_EQ(delivered(site), 12U);
	}

	// Gathering, his route to the next reed fails. What he carries stays claimed (nobody re-cuts it); the
	// reed and the uncut yield are free, so another colonist takes them, and he delivers what he has
	// rather than standing on the stranded cut.
	TEST_F(ChainWalkTest, ARouteFailureMidGatheringDeliversWhatHeHas) {
		const Site		site = fibreSite({0.0F, 12.0F}, 6);
		const glm::vec2 next{4.0F, 0.0F};
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {{2.0F, 0.0F}, next});
		ASSERT_TRUE(walkUntil(site, colonist, [&] { return cutting(colonist) && claimOf(*getTask(colonist), ClaimKind::Inbound).has_value(); }));
		const PlaceKey nextKey = placeKey(kLanding + next, assets::AssetRegistry::Get().getDefNameId("Reed"));
		ASSERT_EQ(std::get<PlaceKey>(getTask(colonist)->chain.source.identity), nextKey);
		const uint64_t gathering = getTask(colonist)->instanceId;

		// No nav in this headless world, so the failed route is set by hand, as failRoute leaves it: stopped,
		// its prompt decision had. The claim index the next decider builds holds only what it carries.
		getTask(colonist)->navState = NavState::CantFindWayTo;
		getTask(colonist)->routeFailureDecided = true;
		getTask(colonist)->restartDecisionTimer();
		world->getComponent<MovementTarget>(colonist)->active = false;
		const EntityID other = createColonist({5.0F, 0.0F});
		rememberReeds(other, {next});
		decide(other);
		ASSERT_EQ(getTask(colonist)->instanceId, gathering);
		const ClaimExclusion notOther{.colonist = other};
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, fibreId, notOther), 3U) << "what he carries, not the uncut yield";
		EXPECT_EQ(ai->claimIndex().inboundItems(site.blueprint, fibreId, notOther), 3U);
		ASSERT_TRUE(cutting(other));
		EXPECT_EQ(std::get<PlaceKey>(getTask(other)->chain.source.identity), nextKey);

		ASSERT_TRUE(walkUntil(site, colonist, [&] { return delivered(site) == 6 && carriedFibre(colonist) + carriedFibre(other) == 0; }, 1500))
			<< "delivered " << delivered(site);
		EXPECT_EQ(cut.size(), 2U);
		EXPECT_EQ(dropped, 0U);
	}

	// The storage container a colonist gathers for loses its rules between two cuts, and its goal system retires the
	// root on its own poll. The gathering ends: no further cut, no claim toward the gone root, and the
	// goods he cut stay with him.
	TEST_F(ChainWalkTest, ARootRemovedBetweenCutsEndsTheGathering) {
		world->registerSystem<StorageGoalSystem>();
		const glm::vec2 containerPos{0.0F, 12.0F};
		const EntityID	container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerPos);
		world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Fibre", .category = assets::ItemCategory::RawMaterial, .minAmount = 9, .maxAmount = 9});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {{2.0F, 0.0F}, {4.0F, 0.0F}, {6.0F, 0.0F}, {8.0F, 0.0F}});

		uint64_t   root = 0;
		const auto onTheSecondCut = [&] {
			const Task& task = *getTask(colonist);
			if (!cutting(colonist) || !claimOf(task, ClaimKind::Inbound).has_value()) {
				return false;
			}
			root = task.chain.goal.rootGoalId;
			return true;
		};
		for (int frame = 0; frame < 2000 && !onTheSecondCut(); ++frame) {
			world->update(0.1F);
			landDrops();
		}
		ASSERT_NE(root, 0U) << "he never went on to a second cut";
		world->getComponent<StorageConfiguration>(container)->rules.clear();
		const size_t cutsBefore = cut.size();

		for (int frame = 0; frame < 600; ++frame) {
			world->update(0.1F);
			landDrops();
		}
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(root), nullptr) << "the goal system retired the root";
		EXPECT_FALSE(cutting(colonist));
		EXPECT_LE(cut.size(), cutsBefore + 1) << "at most the cut under way finishes";
		EXPECT_EQ(ai->claimIndex().inFlight(root, fibreId, {}), 0U);
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);
		EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Fibre"), 0U);
		EXPECT_EQ(carriedFibre(colonist) + onTheGround(fibreId), 3U * static_cast<uint32_t>(cut.size())) << "nothing cut is lost";
	}

	// A minimum of twelve over a maximum of six: he cuts the six the container takes and no more, and the cut is retired.
	TEST_F(ChainWalkTest, AMinimumAboveTheMaximumIsCutForOnlyUpToTheMaximum) {
		world->registerSystem<StorageGoalSystem>();
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + glm::vec2{0.0F, 12.0F});
		world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Fibre", .category = assets::ItemCategory::RawMaterial, .minAmount = 12, .maxAmount = 6});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {{2.0F, 0.0F}, {4.0F, 0.0F}, {6.0F, 0.0F}, {8.0F, 0.0F}});

		const auto stored = [&] { return world->getComponent<Inventory>(container)->getQuantity("Fibre"); };
		for (int frame = 0; frame < 3000 && stored() < 6U; ++frame) {
			world->update(0.1F);
			landDrops();
		}
		ASSERT_EQ(stored(), 6U);
		for (int frame = 0; frame < 600; ++frame) {
			world->update(0.1F);
			landDrops();
		}
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Harvest), 0U) << "the cut is retired at the maximum";
		EXPECT_FALSE(cutting(colonist));
		EXPECT_EQ(cut.size(), 2U) << "two reeds of three and none beyond";
		EXPECT_EQ(carriedFibre(colonist) + onTheGround(fibreId), 0U);
		EXPECT_EQ(stored(), 6U);
	}

	// A storage container one unit short of full asks for many more by its minimum: a reed gives three, so a cut for the
	// storage container would leave two carried about. It is not taken, and the trace says why.
	TEST_F(ChainWalkTest, NoCutForAStorageContainerWithRoomForLessThanItLands) {
		const glm::vec2 containerPos{0.0F, 12.0F};
		const EntityID	container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerPos);
		world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		auto store = Inventory::createForStorage();
		store.maxCapacity = 1;
		addItem(store, "Fibre", 39);
		world->addComponent<Inventory>(container, std::move(store));
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Fibre", .category = assets::ItemCategory::RawMaterial, .minAmount = 50});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		GoalTask umbrella;
		umbrella.type = GoalType::Haul;
		umbrella.owner = GoalOwner::StorageGoalSystem;
		umbrella.destinationEntity = container;
		umbrella.destinationPosition = kLanding + containerPos;
		umbrella.acceptedDefNameIds = {fibreId};
		const uint64_t umbrellaId = GoalTaskRegistry::Get().createGoal(std::move(umbrella));
		// The stocking cut as StorageGoalSystem makes it, naming the item it stocks.
		GoalTask cut;
		cut.type = GoalType::Harvest;
		cut.owner = GoalOwner::StorageGoalSystem;
		cut.destinationEntity = container;
		cut.destinationPosition = kLanding + containerPos;
		cut.acceptedDefNameIds = {fibreId};
		cut.yieldDefNameId = fibreId;
		cut.parentGoalId = umbrellaId;
		GoalTaskRegistry::Get().createGoal(std::move(cut));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {{2.0F, 0.0F}});

		decide(colonist);
		EXPECT_FALSE(running(colonist, "cut_and_carry_in"));
		EXPECT_NE(chainOptionOf(colonist, "cut_and_carry_in", OptionStatus::NoRoom), nullptr);
	}

	// Nine fibre carried toward a site that wants more, room for one: a remembered pile of five is no leg
	// worth walking for one unit, the top-up cut's rule, so he delivers what he has.
	TEST_F(ChainWalkTest, APileIsNoLegForTheLastUnitOfRoom) {
		const Site	   site = fibreSite({0.0F, 12.0F}, 20);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		ASSERT_EQ(addItem(*world->getComponent<Inventory>(colonist), "Fibre", 9), 9U);
		ASSERT_EQ(
			startHandedLeg(
				colonist,
				{.work = "cut_for_goal",
				 .source = plantSource({50.0F, 50.0F}, ecs::test::numberedKey(1), fibreId),
				 .destination = site.blueprint,
				 .destinationAt = {0.0F, 12.0F},
				 .root = site.umbrella,
				 .item = fibreId,
				 .cargo = 9,
				 .rung = "committed_work"}
			),
			ChainRun::Running
		);
		Task& task = *getTask(colonist);
		ASSERT_TRUE(cutting(colonist));
		ASSERT_EQ(claimOf(task, ClaimKind::Inbound)->quantity(), 9U);
		ASSERT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 9U);
		const glm::vec2 pilePos{30.0F, 0.0F};
		const EntityID	pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, fibreId, kLanding + pilePos, 5);
		remember(colonist, pilePos, "Fibre", assets::CapabilityType::Carryable);

		decide(colonist);
		EXPECT_TRUE(running(colonist, "carry_in")) << "the carry-in, not the pile";
		EXPECT_TRUE(task.chain.goal.carried);
		EXPECT_EQ(task.chain.goal.rootGoalId, site.umbrella);
	}

	// With an armful of wood from his first cut he walks to a second tree, which is felled by someone else
	// on the way: he carries in what he has instead of standing at the stump.
	TEST_F(ChainWalkTest, ATreeGoneOnTheWayToATopUpCutSendsTheArmfulIn) {
		assets::AssetDefinition pine;
		pine.defName = "Pine";
		pine.label = "Pine";
		pine.capabilities.harvestable = assets::HarvestableCapability{};
		pine.capabilities.harvestable->yieldDefName = "Wood";
		pine.capabilities.harvestable->amountMin = 3;
		pine.capabilities.harvestable->amountMax = 3;
		pine.capabilities.harvestable->durability = 1.0F;
		pine.capabilities.harvestable->regrowthTime = 600.0F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(pine));
		const Site site = constructionSite({0.0F, 12.0F}, "Wood", 10);
		childOf(site, {0.0F, 12.0F}, woodId);
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		const glm::vec2 second{6.0F, 0.0F};
		remember(colonist, {2.0F, 0.0F}, "Pine", assets::CapabilityType::Harvestable);
		remember(colonist, second, "Pine", assets::CapabilityType::Harvestable);
		const auto heldWood = [&] { return ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Wood"); };

		ASSERT_TRUE(run([&] {
			const Task& task = *getTask(colonist);
			return heldWood() == 3 && cutting(colonist) && task.state == TaskState::Moving && glm::distance(world::offset(kLanding, task.targetPosition), second) < 1.0F;
		})) << "he never went on to the second tree";
		world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding + second, assets::AssetRegistry::Get().getDefNameId("Pine"));
		felled.push_back(kLanding + second);

		ASSERT_TRUE(run([&] { return delivered(site) == 3; }, 600)) << "delivered " << delivered(site);
		EXPECT_EQ(dropped, 0U);
		EXPECT_EQ(heldWood(), 0U);
	}

	// His cut for a site has landed and a meal interrupts the carry-in, so the goods wait in his suspended
	// record. Fed, he picks a clear of the same site at his feet over the walk to the site: a clear brings
	// nothing toward the need, so it never takes the goods over as the next leg (no handover, no adopted
	// record). It is a task of its own, and the goods are carried in after.
	TEST_F(ChainWalkTest, ABuildSiteClearIsNeverTheNextLegOfAGathering) {
		const Site	   site = fibreSite({0.0F, 30.0F}, 3);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		rememberReeds(colonist, {{1.0F, 0.0F}});
		world->addComponent<Skills>(colonist, Skills{}).setLevel("Farming", 10.0F);
		ASSERT_TRUE(run([&] { return carryingIn(colonist) && carriedFibre(colonist) == 3U; }));
		const uint64_t gathering = getTask(colonist)->instanceId;

		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		ASSERT_EQ(getTask(colonist)->load.size(), 1U);
		ASSERT_EQ(getTask(colonist)->load[0].instanceId, gathering);

		// A slow plant, so the clear lasts long enough to be seen. It yields the gathered item, as the cut
		// did, so only the clear rule keeps it from taking the goods on.
		assets::AssetDefinition thistle;
		thistle.defName = "Thistle";
		thistle.label = "Thistle";
		thistle.capabilities.harvestable = assets::HarvestableCapability{};
		thistle.capabilities.harvestable->yieldDefName = "Fibre";
		thistle.capabilities.harvestable->amountMin = 1;
		thistle.capabilities.harvestable->amountMax = 1;
		thistle.capabilities.harvestable->durability = 30.0F;
		thistle.capabilities.harvestable->destructive = true;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(thistle));
		const glm::vec2 weed = world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point) + glm::vec2{0.4F, 0.4F};
		GoalTask		mark;
		mark.type = GoalType::Marked;
		mark.owner = GoalOwner::MarkRegistry;
		mark.destinationPosition = kLanding + weed; // inside its footprint, as MarkRegistry places a region mark's goal
		mark.marked = MarkedThing{
			.key = placeKey(kLanding + weed, assets::AssetRegistry::Get().getDefNameId("Thistle")),
			.kind = ecs::testing::shippedEntries().findMark("harvest"),
			.region = site.blueprint,
		};
		mark.parentGoalId = site.umbrella;
		const uint64_t clearGoal = GoalTaskRegistry::Get().createGoal(std::move(mark));
		remember(colonist, weed, "Thistle", assets::CapabilityType::Harvestable);

		bool cleared = false;
		bool clearTookTheGoods = false;
		ASSERT_TRUE(run([&] {
			const Task& task = *getTask(colonist);
			if (!cleared && running(colonist, "cut_marked") && task.chain.goal.goalId == clearGoal) {
				cleared = true;
				clearTookTheGoods = task.instanceId == gathering || claimOf(task, ClaimKind::Inbound).has_value();
			}
			return delivered(site) == 3U;
		})) << "delivered " << delivered(site);
		ASSERT_TRUE(cleared) << "the clear at his feet was never taken, so this test shows nothing";
		EXPECT_FALSE(clearTookTheGoods) << "the clear is its own task, holding no cargo";
	}

	// Critically hungry in the middle of committed_work, with food only in a storage container: he leaves the work, takes a
	// meal from the storage container, eats, and goes back to finish the work.
	TEST_F(ChainWalkTest, CriticalHungerLeavesWorkForAStorageContainerAndReturns) {
		const Site		site = fibreSite({0.0F, 12.0F}, 6);
		const glm::vec2 containerPos{-6.0F, 0.0F};
		const EntityID	container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerPos);
		world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		auto store = Inventory::createForStorage();
		addItem(store, "Berry", 5);
		world->addComponent<Inventory>(container, std::move(store));
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, containerPos, "StorageContainer", assets::CapabilityType::Storage);
		rememberReeds(colonist, {{2.0F, 0.0F}, {4.0F, 0.0F}});
		ASSERT_TRUE(walkUntil(site, colonist, [&] { return cutting(colonist) && claimOf(*getTask(colonist), ClaimKind::Inbound).has_value(); }));
		ASSERT_EQ(getTask(colonist)->priorityTier, rungNamed("committed_work"));
		const uint64_t gathering = getTask(colonist)->instanceId;

		auto& hunger = world->getComponent<NeedsComponent>(colonist)->get("hunger");
		hunger.value = 5.0F;
		bool	 leftTheWork = false;
		uint64_t resumedBy = 0;
		ASSERT_TRUE(walkUntil(site, colonist, [&] {
			const Task& task = *getTask(colonist);
			leftTheWork |= mealStorageOf(colonist) == static_cast<uint64_t>(container);
			if (leftTheWork && cutting(colonist)) {
				resumedBy = task.instanceId;
			}
			return delivered(site) == 6;
		})) << "delivered " << delivered(site);
		EXPECT_TRUE(leftTheWork) << "the critical need took him off committed_work to the storage container";
		EXPECT_LT(world->getComponent<Inventory>(container)->getQuantity("Berry"), 5U);
		EXPECT_GE(hunger.value, 10.0F) << "he ate";
		EXPECT_EQ(resumedBy, gathering) << "the next cut took his gathering back up";
		EXPECT_EQ(cut.size(), 2U);
	}

	// A sleeper carrying stones a craft wants holds no claim on them while it sleeps, so another colonist
	// fetches and delivers the same need from a pile. Awake, the sleeper's record is dropped, nobody
	// delivers past the need, and the stones stay in his pack.
	TEST_F(ChainWalkTest, AWokenSleeperWhoseGoodsWereFetchedByAnotherDropsHisRecord) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stone", 3);
		childGoal(GoalType::Haul, root, station, stationPos, stoneId);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, stoneId, kLanding + pilePos, 5);
		const EntityID sleeper = createColonist({-3.0F, 0.0F});
		makeHuman(sleeper);
		addItem(*world->getComponent<Inventory>(sleeper), "Stone", 3);
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "carry_in"));
		const uint64_t carryIn = getTask(sleeper)->instanceId;
		world->getComponent<NeedsComponent>(sleeper)->get("energy").value = 5.0F;
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "human/sleep"));
		ASSERT_EQ(getTask(sleeper)->load.size(), 1U);

		const EntityID other = createColonist({3.5F, 0.0F});
		remember(other, pilePos, "Stone", assets::CapabilityType::Carryable);
		const auto* store = world->getComponent<Inventory>(station);
		uint32_t	mostStored = 0;
		const auto	energy = [&] { return world->getComponent<NeedsComponent>(sleeper)->get("energy").value; };
		ASSERT_TRUE(run([&] {
			mostStored = std::max(mostStored, store->getQuantity("Stone"));
			return energy() > 5.0F && !running(sleeper, "human/sleep");
		}, 6000)) << "he never woke";
		run([&] {
			mostStored = std::max(mostStored, store->getQuantity("Stone"));
			return false;
		}, 200);
		EXPECT_TRUE(getTask(sleeper)->load.empty()) << "the record is dropped";
		EXPECT_NE(getTask(sleeper)->instanceId, carryIn);
		EXPECT_EQ(mostStored, 3U) << "the other delivered the need, and nobody past it";
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 2U) << "fetched once";
		EXPECT_EQ(world->getComponent<Inventory>(sleeper)->getQuantity("Stone"), 3U) << "his stones stay in his pack";
	}

	// =============================================================================
	// The AI respects claims: what others hold is subtracted while a colonist decides, and a target
	// taken whole is shown Reserved, naming its holder. Positions are real and nothing teleports; each
	// update runs the validator.
	// =============================================================================

	// A cut and a whole-pile fetch, each re-decided while the colonist walks: its own claims are left
	// out of what it reads, so it never sees its own target as taken and drops it.
	TEST_F(ChainClaimsTest, AClaimantKeepsItsTargetAcrossReevaluations) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 bushPos{4.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stick", 20);
		childGoal(GoalType::Harvest, root, station, stationPos, stickId);
		const EntityID cutter = createColonist({0.0F, 0.0F});
		remember(cutter, bushPos, "StickBush", assets::CapabilityType::Harvestable);

		const glm::vec2 containerPos{0.0F, -10.0F};
		const glm::vec2 pilePos{-4.0F, 0.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		storageGoal(container, containerPos);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, stoneId, kLanding + pilePos, 8);
		const EntityID hauler = createColonist({0.0F, 0.0F});
		remember(hauler, pilePos, "Stone", assets::CapabilityType::Carryable);

		decideAll({cutter, hauler});
		const Task& cut = *getTask(cutter);
		const Task& haul = *getTask(hauler);
		ASSERT_TRUE(cutting(cutter));
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		ASSERT_EQ(haul.chain.goal.quantity, 8U) << "the whole pile";
		const uint64_t cutInstance = cut.instanceId;
		const uint64_t haulInstance = haul.instanceId;

		for (int step = 1; step <= 4; ++step) {
			const float t = static_cast<float>(step) / 5.0F;
			ecs::setPosition(*world, cutter, kLanding + (bushPos * t));
			ecs::setPosition(*world, hauler, kLanding + (pilePos * t));
			decideAll({cutter, hauler});
			EXPECT_EQ(cut.instanceId, cutInstance) << "step " << step;
			EXPECT_EQ(haul.instanceId, haulInstance) << "step " << step;
			EXPECT_EQ(chainOptionOf(cutter, "cut_and_carry_in", OptionStatus::Reserved), nullptr);
			EXPECT_EQ(chainOptionOf(hauler, "haul_from_pile", OptionStatus::Reserved), nullptr);
			ASSERT_NE(chainOptionOf(hauler, "haul_from_pile", OptionStatus::Selected), nullptr);
			EXPECT_EQ(haul.chain.goal.quantity, 8U) << "its own claim on the pile is not subtracted";
		}
	}

	// Two colonists, one bush, a craft that needs far more than one cut: in-flight would let both cut,
	// the Use claim does not. The second sees the bush Reserved by the first and takes other work.
	TEST_F(ChainClaimsTest, TwoColonistsOneTreeOneCutsTheOtherWorksElsewhere) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stick", 20);
		childGoal(GoalType::Harvest, root, station, stationPos, stickId);

		const glm::vec2 containerPos{0.0F, -8.0F};
		const glm::vec2 pilePos{-3.0F, 0.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		storageGoal(container, containerPos);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, stoneId, kLanding + pilePos, 4);

		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		for (EntityID colonist : {first, second}) {
			remember(colonist, bushPos, "StickBush", assets::CapabilityType::Harvestable);
			remember(colonist, pilePos, "Stone", assets::CapabilityType::Carryable);
		}

		decideAll({first, second});
		const auto cutting = [&](EntityID colonist) { return running(colonist, "cut_and_carry_in"); };
		ASSERT_EQ(cutting(first) + cutting(second), 1) << "exactly one cuts";
		const EntityID cutter = cutting(first) ? first : second;
		const EntityID other = cutter == first ? second : first;
		EXPECT_TRUE(running(other, "haul_from_pile")) << "the other takes other work";
		const EvaluatedOption* reserved = chainOptionOf(other, "cut_and_carry_in", OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr) << "the bush is shown, not hidden";
		EXPECT_EQ(reserved->reservedBy, cutter);
		EXPECT_EQ(chainOptionOf(other, "cut_and_carry_in", OptionStatus::Available), nullptr);
	}

	// A craft short three stones, one loose stone known to two colonists: the fetch is sized to the one
	// unit there is, and the other colonist sees it Reserved instead of walking to an empty pile.
	TEST_F(ChainClaimsTest, TheLastUnitOfAnIngredientIsFetchedOnce) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stone", 3);
		childGoal(GoalType::Haul, root, station, stationPos, stoneId);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, stoneId, kLanding + pilePos, 1);
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		for (EntityID colonist : {first, second}) {
			remember(colonist, pilePos, "Stone", assets::CapabilityType::Carryable);
		}

		decideAll({first, second});
		const auto fetching = [&](EntityID colonist) { return running(colonist, "haul_from_pile"); };
		ASSERT_EQ(fetching(first) + fetching(second), 1) << "exactly one fetches";
		const EntityID fetcher = fetching(first) ? first : second;
		const EntityID other = fetcher == first ? second : first;
		EXPECT_EQ(getTask(fetcher)->chain.goal.quantity, 1U) << "no more than the pile holds";
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 1U);
		const EvaluatedOption* reserved = chainOptionOf(other, "haul_from_pile", OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_EQ(reserved->reservedBy, fetcher);

		// Later decisions agree.
		decide(other);
		EXPECT_FALSE(hauling(other));
	}

	// Three colonists, three different items, a storage container with one free slot: inbound slots are shared, so
	// only one haul is accepted.
	TEST_F(ChainClaimsTest, ThreeHaulsOfThreeItemsShareOneFreeSlot) {
		registerItem("Clay", 1, 0.5F, 5);
		const uint32_t clayId = assets::AssetRegistry::Get().getDefNameId("Clay");
		const glm::vec2 containerPos{0.0F, 10.0F};
		const EntityID	container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerPos);
		world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		auto store = Inventory::createForStorage();
		store.maxCapacity = 1;
		world->addComponent<Inventory>(container, std::move(store));
		StorageConfiguration config;
		for (const char* item : {"Stone", "Stick", "Clay"}) {
			config.setRule(StorageRule{.defName = item, .category = assets::ItemCategory::RawMaterial});
		}
		world->addComponent<StorageConfiguration>(container, std::move(config));
		GoalTask goal;
		goal.type = GoalType::Haul;
		goal.owner = GoalOwner::StorageGoalSystem;
		goal.destinationEntity = container;
		goal.destinationPosition = kLanding + containerPos;
		goal.acceptedDefNameIds = {stoneId, stickId, clayId};
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		std::vector<EntityID> haulers;
		const std::pair<const char*, uint32_t> items[] = {{"Stone", stoneId}, {"Stick", stickId}, {"Clay", clayId}};
		for (size_t i = 0; i < 3; ++i) {
			const glm::vec2 pilePos{-4.0F + 4.0F * static_cast<float>(i), 0.0F};
			const EntityID	pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + pilePos);
			makeLoosePile(*world, pile, items[i].second, kLanding + pilePos, 5);
			const EntityID colonist = createColonist({pilePos.x, -1.0F});
			remember(colonist, pilePos, items[i].first, assets::CapabilityType::Carryable);
			haulers.push_back(colonist);
		}

		decideAll({haulers[0], haulers[1], haulers[2]});
		int hauling = 0;
		for (EntityID colonist : haulers) {
			hauling += running(colonist, "haul_from_pile") ? 1 : 0;
		}
		EXPECT_EQ(hauling, 1) << "one free slot takes one item's haul";
		EXPECT_EQ(ai->claimIndex().inboundSlots(container, {}, [](uint32_t) { return InboundStackRoom{.partialRoom = 0, .stackSize = 40}; }), 1U);
	}

	// A pile of 100 and two haulers, each carrying at most 70 a trip: the second's fetch is sized to
	// what the first left, and together they never claim more than the pile holds.
	TEST_F(ChainClaimsTest, TwoHaulersSplitAPileUpToItsQuantity) {
		const glm::vec2 containerPos{0.0F, 10.0F};
		const glm::vec2 pilePos{4.0F, 0.0F};
		const EntityID	container = makeStorageContainer(containerPos, StoragePriority::Medium);
		storageGoal(container, containerPos);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + pilePos);
		makeLoosePile(*world, pile, stoneId, kLanding + pilePos, 100);
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		const EntityID third = createColonist({1.0F, 0.0F});
		for (EntityID colonist : {first, second, third}) {
			remember(colonist, pilePos, "Stone", assets::CapabilityType::Carryable);
		}

		decide(first);
		ASSERT_TRUE(running(first, "haul_from_pile"));
		const uint32_t firstTakes = getTask(first)->chain.goal.quantity;
		ASSERT_LT(firstTakes, 100U) << "one trip can't take the whole pile";
		decide(second);
		ASSERT_TRUE(running(second, "haul_from_pile"));
		EXPECT_EQ(getTask(second)->chain.goal.quantity, 100U - firstTakes) << "sized to what the first left";
		const ClaimTarget source = ClaimTarget::worldKey(placeKey(kLanding + pilePos, stoneId));
		EXPECT_EQ(ai->claimIndex().sourceClaimed(source, stoneId, {}), 100U);

		decide(third);
		EXPECT_FALSE(running(third, "haul_from_pile")) << "nothing left to claim";
		ASSERT_NE(chainOptionOf(third, "haul_from_pile", OptionStatus::Reserved), nullptr);
	}

	// One cut covers the craft; while the cutter carries it in, the source's Use has dropped but the
	// in-flight still covers the need, so nobody cuts again.
	TEST_F(ChainClaimsTest, NobodyRecutsWhileACutIsCarriedIn) {
		registerHarvestable("FullBush", "Stick", 3, 3);
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stick", 3);
		childGoal(GoalType::Harvest, root, station, stationPos, stickId);
		const EntityID cutter = createColonist({0.0F, 0.0F});
		const EntityID other = createColonist({0.0F, 1.0F});
		for (EntityID colonist : {cutter, other}) {
			remember(colonist, bushPos, "FullBush", assets::CapabilityType::Harvestable);
			remember(colonist, {-3.0F, 0.0F}, "FullBush", assets::CapabilityType::Harvestable);
		}

		decide(cutter);
		const Task& task = *getTask(cutter);
		ASSERT_TRUE(running(cutter, "cut_and_carry_in"));
		act(cutter, world::offset(kLanding, task.targetPosition));
		ASSERT_TRUE(running(cutter, "cut_and_carry_in"));
		ASSERT_GE(task.chain.frames[0].step, 3U) << "the cut is being carried in";
		ASSERT_FALSE(claimOf(task, ClaimKind::Use).has_value()) << "the source is free, the need is not";
		ASSERT_EQ(claimOf(task, ClaimKind::InFlight)->quantity(), 3U);

		for (int frame = 0; frame < 3; ++frame) {
			decide(other);
			EXPECT_FALSE(running(other, "cut_and_carry_in")) << "frame " << frame;
			EXPECT_EQ(chainOptionOf(other, "cut_and_carry_in", OptionStatus::Available), nullptr);
		}
	}

	// A bush held by a colonist who then takes player control, or dies, is offered again at once.
	TEST_F(ChainClaimsTest, ASourceIsFreedWhenItsHolderTakesControlOrDies) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stick", 20);
		childGoal(GoalType::Harvest, root, station, stationPos, stickId);
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		for (EntityID colonist : {first, second}) {
			remember(colonist, bushPos, "StickBush", assets::CapabilityType::Harvestable);
		}

		decide(first);
		ASSERT_TRUE(running(first, "cut_and_carry_in"));
		decide(second);
		ASSERT_FALSE(running(second, "cut_and_carry_in"));

		ai->enterControl(first);
		decide(second);
		ASSERT_TRUE(running(second, "cut_and_carry_in")) << "free once its holder is under player control";

		ai->releaseControl(first);
		decide(first);
		ASSERT_FALSE(running(first, "cut_and_carry_in"));
		world->destroyEntity(second);
		decide(first);
		EXPECT_TRUE(running(first, "cut_and_carry_in")) << "free once its holder is gone";
	}

	// A colonist whose route to its claimed bush has failed holds nothing it has not reached while it stays
	// failed, neither its Use of the bush nor the cut's expected yield: another colonist deciding meanwhile
	// is offered the bush and takes it, and the failed colonist, seeing it taken, lets it go.
	TEST_F(ChainClaimsTest, AFailedRouteHoldsNothingItHasNotReached) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stick", 20);
		childGoal(GoalType::Harvest, root, station, stationPos, stickId);
		const EntityID stuck = createColonist({0.0F, 0.0F});
		const EntityID other = createColonist({0.5F, 0.0F});
		for (EntityID colonist : {stuck, other}) {
			remember(colonist, bushPos, "StickBush", assets::CapabilityType::Harvestable);
		}
		decide(stuck);
		ASSERT_TRUE(running(stuck, "cut_and_carry_in"));
		const uint64_t instance = getTask(stuck)->instanceId;

		// No nav in this headless world, so the failed route is set by hand, as failRoute leaves it, its
		// prompt decision had.
		getTask(stuck)->navState = NavState::CantFindWayTo;
		getTask(stuck)->routeFailureDecided = true;
		getTask(stuck)->restartDecisionTimer();
		world->getComponent<MovementTarget>(stuck)->active = false;
		decide(other);
		ASSERT_EQ(getTask(stuck)->instanceId, instance);
		EXPECT_EQ(indexedClaimsOf(stuck), 0U);
		EXPECT_TRUE(running(other, "cut_and_carry_in")) << "the stranded colonist's bush is offered";
		EXPECT_EQ(
			std::get<PlaceKey>(getTask(other)->chain.source.identity),
			placeKey(kLanding + bushPos, assets::AssetRegistry::Get().getDefNameId("StickBush"))
		);
		decide(stuck);
		EXPECT_FALSE(running(stuck, "cut_and_carry_in")) << "and the stranded colonist, seeing it taken, lets it go at his next decision";
	}

	// The same stranded colonist, with nobody else wanting the bush: once its route succeeds (here at once:
	// with no nav there is no verdict, so he picks the cut again and is routed), its claims are back and
	// others see the bush taken.
	TEST_F(ChainClaimsTest, AFailedRouteThatSucceedsTakesItsClaimsBack) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stick", 20);
		childGoal(GoalType::Harvest, root, station, stationPos, stickId);
		const EntityID stuck = createColonist({0.0F, 0.0F});
		remember(stuck, bushPos, "StickBush", assets::CapabilityType::Harvestable);
		decide(stuck);
		ASSERT_TRUE(running(stuck, "cut_and_carry_in"));
		getTask(stuck)->navState = NavState::CantFindWayTo; // as failRoute leaves it: stopped
		world->getComponent<MovementTarget>(stuck)->active = false;
		decide(stuck);
		ASSERT_TRUE(running(stuck, "cut_and_carry_in"));
		EXPECT_EQ(getTask(stuck)->navState, NavState::Traveling);
		EXPECT_GT(indexedClaimsOf(stuck), 0U);

		const EntityID other = createColonist({0.5F, 0.0F});
		remember(other, bushPos, "StickBush", assets::CapabilityType::Harvestable);
		decide(other);
		EXPECT_FALSE(running(other, "cut_and_carry_in"));
		const EvaluatedOption* reserved = chainOptionOf(other, "cut_and_carry_in", OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_EQ(reserved->reservedBy, stuck);
	}

	// A hauler past its pickup whose route to the station fails keeps the claims on what it carries: the
	// root still reads those stones as on their way, so another colonist is not offered a fetch for them,
	// and once the route recovers the station gets exactly what it needs.
	TEST_F(ChainClaimsTest, AFailedRoutePastThePickupKeepsItsCargoClaimed) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const glm::vec2 pilePos{3.0F, 0.0F};
		const glm::vec2 otherPilePos{-4.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stone", 3);
		childGoal(GoalType::Haul, root, station, stationPos, stoneId);
		for (const glm::vec2 at : {pilePos, otherPilePos}) {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + at);
			makeLoosePile(*world, pile, stoneId, kLanding + at, 3);
		}
		const EntityID hauler = createColonist({0.0F, 0.0F});
		remember(hauler, pilePos, "Stone", assets::CapabilityType::Carryable);
		decide(hauler);
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		act(hauler, pilePos);
		ASSERT_EQ(getTask(hauler)->chain.depth, 1U) << "the pickup is done";
		ASSERT_EQ(getTask(hauler)->chain.frames[0].step, 1U) << "walking to the station";
		ASSERT_EQ(ecs::availableQuantity(*world->getComponent<Inventory>(hauler), "Stone"), 3U);

		// No nav in this headless world, so the failed route to the station is set by hand, as failRoute
		// leaves it: stopped, its prompt decision had.
		getTask(hauler)->navState = NavState::CantFindWayTo;
		getTask(hauler)->routeFailureDecided = true;
		getTask(hauler)->restartDecisionTimer();
		world->getComponent<MovementTarget>(hauler)->active = false;
		const EntityID other = createColonist({-3.0F, 0.0F});
		remember(other, otherPilePos, "Stone", assets::CapabilityType::Carryable);
		decide(other);
		EXPECT_FALSE(hauling(other)) << "nobody fetches what the hauler carries";
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 3U) << "the carried stones are still on their way";
		EXPECT_EQ(ai->claimIndex().inboundItems(station, stoneId, {}), 3U);

		// With no nav there is no verdict on the station, so his next decision routes the delivery again.
		decide(hauler);
		ASSERT_TRUE(hauling(hauler));
		EXPECT_EQ(getTask(hauler)->navState, NavState::Traveling);
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 3U) << "never more than it carries";
		act(hauler, stationPos);
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Stone"), 3U);
	}

	// Two colonists at one station with every input in its store: the first's craft selection holds the
	// station's slot, and the second sees it in use.
	TEST_F(ChainClaimsTest, AStationsSlotIsHeldByTheCrafterThatSelectedIt) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		craftRoot(station, stationPos, "Stone", 2);
		addItem(*world->getComponent<Inventory>(station), "Stone", 2);
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});

		decideAll({first, second});
		const auto crafting = [&](EntityID colonist) { return running(colonist, "craft_at_station"); };
		ASSERT_EQ(crafting(first) + crafting(second), 1);
		const EntityID crafter = crafting(first) ? first : second;
		const EntityID other = crafter == first ? second : first;
		const EvaluatedOption* reserved = chainOptionOf(other, "craft_at_station", OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_EQ(reserved->reservedBy, crafter);
		EXPECT_EQ(describeOption(*world, *reserved), "Crafting Recipe_Stone (station in use by another colonist)") << "the station's slot reads in use";
	}

	// The craft reads its station at each decision, its goal kept up only at its system's poll: a store short of the
	// job's inputs is a no-source row reading `awaiting`, whatever the goal's status; a store holding them is the craft;
	// a station in its crate is no row at all.
	TEST_F(ChainClaimsTest, ACraftReadsItsStationAsItStandsAtEachDecision) {
		const glm::vec2 stationPos{0.0F, 6.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		craftRoot(station, stationPos, "Stone", 2);
		const EntityID crafter = createColonist({0.0F, 0.0F});
		const EntityID other = createColonist({0.5F, 0.0F});
		const auto	   offersCraft = [&](EntityID colonist) {
			const auto	craft = ecs::testing::shippedEntries().findChain("craft_at_station");
			const auto& options = world->getComponent<DecisionTrace>(colonist)->options;
			return std::ranges::any_of(options, [&](const EvaluatedOption& option) { return option.chain == craft; });
		};

		decide(crafter);
		const EvaluatedOption* waiting = chainOptionOf(crafter, "craft_at_station", OptionStatus::NoSource);
		ASSERT_NE(waiting, nullptr) << "a craft waiting on its materials is shown";
		EXPECT_EQ(describeOption(*world, *waiting), "Crafting Recipe_Stone (awaiting materials)");
		EXPECT_FALSE(running(crafter, "craft_at_station"));

		addItem(*world->getComponent<Inventory>(station), "Stone", 2);
		decide(crafter);
		EXPECT_TRUE(running(crafter, "craft_at_station")) << "the store holds the job's inputs, its goal still waiting";

		world->addComponent<Packaged>(station, Packaged{});
		decide(other);
		EXPECT_FALSE(offersCraft(other)) << "a station in its crate is no craft";
		ASSERT_TRUE(running(crafter, "craft_at_station")) << "he has not decided again since it was packed up";
		act(crafter, stationPos);
		EXPECT_FALSE(running(crafter, "craft_at_station")) << "packed up as he got to it, it is not crafted at";
		EXPECT_FALSE(world->getComponent<Memory>(crafter)->lastPlaces.worked.has_value()) << "no craft was started to be ended";
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Stone"), 2U);
	}

	// A crafter walking to a station whose job is cancelled on the way holds nothing against a lower rung: his next
	// decision takes what is left, as an idle row.
	TEST_F(ChainClaimsTest, ACraftWhoseJobIsCancelledOnTheWayIsLetGoForALowerRung) {
		const glm::vec2 stationPos{0.0F, 20.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		craftRoot(station, stationPos, "Stone", 2);
		addItem(*world->getComponent<Inventory>(station), "Stone", 2);
		const EntityID crafter = createColonist({0.0F, 0.0F});
		decide(crafter);
		ASSERT_TRUE(running(crafter, "craft_at_station"));
		ASSERT_EQ(getTask(crafter)->state, TaskState::Moving);

		world->getComponent<WorkQueue>(station)->jobs.clear();
		decide(crafter);
		EXPECT_FALSE(running(crafter, "craft_at_station")) << "no craft is offered, so the walk is let go";
		EXPECT_EQ(getTask(crafter)->chain.entryKind, ChainEntryKind::Idle) << "for the idle row it ranked behind";
	}

	// Four colonists deciding in one update on a foundation with three builder spots: each of the first
	// three takes the nearest spot nobody holds, works from it, and holds it as that numbered slot; the
	// fourth finds every spot held, sees the Build option Reserved by a builder, and takes other work.
	TEST_F(ChainClaimsTest, EachBuilderOfAFoundationHoldsItsOwnSpot) {
		const std::vector<glm::vec2> spots{{-2.0F, 6.0F}, {0.0F, 6.0F}, {2.0F, 6.0F}};
		const Site					 site = buildSite({0.0F, 6.0F}, spots);
		const std::array<EntityID, 4> colonists{
			createColonist({0.0F, 0.0F}), createColonist({0.5F, 0.0F}), createColonist({-0.5F, 0.0F}), createColonist({1.0F, 0.0F})
		};

		decideAll({colonists[0], colonists[1], colonists[2], colonists[3]});
		std::array<EntityID, 3> holders{kInvalidEntity, kInvalidEntity, kInvalidEntity};
		for (const EntityID colonist : {colonists[0], colonists[1], colonists[2]}) {
			const Task& task = *getTask(colonist);
			ASSERT_TRUE(running(colonist, "build")) << "colonist " << colonist;
			ASSERT_LT(spotOf(colonist), spots.size());
			EXPECT_EQ(holders[spotOf(colonist)], kInvalidEntity) << "two builders on spot " << spotOf(colonist);
			holders[spotOf(colonist)] = colonist;
			EXPECT_TRUE(isNear(task.targetPosition, spots[spotOf(colonist)])) << "no mesh: he works from the spot itself";
			EXPECT_EQ(spotHolder(site.blueprint, spotOf(colonist)), colonist);
		}
		EXPECT_EQ(spotOf(colonists[0]), 1U) << "the nearest spot to the first to decide";

		EXPECT_FALSE(running(colonists[3], "build"));
		const EvaluatedOption* reserved = buildOptionOf(colonists[3], OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_NE(std::find(holders.begin(), holders.end(), reserved->reservedBy), holders.end());
	}

	// A builder deciding again keeps the spot it holds, even standing nearer another free one: the same
	// task, the same claim, no hop.
	TEST_F(ChainClaimsTest, ABuilderDecidingAgainKeepsItsSpot) {
		const std::vector<glm::vec2> spots{{-2.0F, 6.0F}, {2.0F, 6.0F}};
		const Site					 site = buildSite({0.0F, 6.0F}, spots);
		const EntityID				 builder = createColonist({-1.0F, 0.0F});
		decide(builder);
		ASSERT_TRUE(running(builder, "build"));
		ASSERT_EQ(spotOf(builder), 0U);
		const uint64_t instance = getTask(builder)->instanceId;

		ecs::setPosition(*world, builder, fromLanding(2.0F, 5.0F));
		decide(builder);
		EXPECT_EQ(spotOf(builder), 0U);
		EXPECT_EQ(getTask(builder)->instanceId, instance) << "kept as the same task";
		EXPECT_TRUE(isNear(getTask(builder)->targetPosition, spots[0]));
		EXPECT_EQ(spotHolder(site.blueprint, 0), builder);
		EXPECT_EQ(spotHolder(site.blueprint, 1), kInvalidEntity);
	}

	// A foundation with one spot: the builder holds it and a second colonist sees it Reserved. Starving,
	// the builder goes to eat, and the second colonist, deciding later in the same update, takes the spot.
	TEST_F(ChainClaimsTest, ANeedReplacingABuildFreesItsSpotForAnother) {
		const glm::vec2 spot{0.0F, 6.0F};
		const Site		site = buildSite({0.0F, 7.0F}, {spot});
		const EntityID	builder = createColonist({0.0F, 0.0F});
		const EntityID	waiting = createColonist({0.5F, 0.0F});
		decideAll({builder, waiting});
		ASSERT_TRUE(running(builder, "build"));
		ASSERT_FALSE(running(waiting, "build"));
		const EvaluatedOption* reserved = buildOptionOf(waiting, OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_EQ(reserved->reservedBy, builder);

		const glm::vec2 bushPos{-3.0F, 0.0F};
		remember(builder, bushPos, "BerryBush", assets::CapabilityType::Harvestable);
		world->getComponent<NeedsComponent>(builder)->get("hunger").value = 5.0F;
		decideAll({builder, waiting});
		ASSERT_TRUE(running(builder, "human/fetch_food"));
		ASSERT_TRUE(running(waiting, "build"));
		EXPECT_EQ(spotOf(waiting), 0U);
		EXPECT_EQ(spotHolder(site.blueprint, 0), waiting);
	}

	// A structure with no builder spots (a wall, an opening) caps no builders and nobody claims anything.
	// With no wall sides on its goal, as here, every colonist builds it from the centre.
	TEST_F(ChainClaimsTest, AWallsBuildTakesNoSpotAndNoClaim) {
		const glm::vec2 centre{0.0F, 6.0F};
		buildSite(centre, {});
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.5F, 0.0F});
		decideAll({first, second});
		for (const EntityID colonist : {first, second}) {
			ASSERT_TRUE(running(colonist, "build"));
			EXPECT_EQ(spotOf(colonist), kAnySlot);
			EXPECT_TRUE(isNear(getTask(colonist)->targetPosition, centre));
			EXPECT_EQ(indexedClaimsOf(colonist), 0U);
		}
	}

	// A builder's stored spot the goal no longer has (it left Available and came back with fewer spots)
	// is never read: the next decision is a fresh pick of a spot the goal has now. The new spot lies
	// within the target tolerance of the old one, so only the spot index tells the two tasks apart.
	TEST_F(ChainClaimsTest, AStoredSpotTheGoalNoLongerHasIsAFreshPick) {
		const std::vector<glm::vec2> spots{{-2.0F, 6.0F}, {0.0F, 6.0F}, {4.0F, 6.0F}};
		const Site					 site = buildSite({0.0F, 6.0F}, spots);
		const EntityID				 builder = createColonist({4.0F, 0.0F});
		decide(builder);
		ASSERT_EQ(spotOf(builder), 2U);
		const uint64_t instance = getTask(builder)->instanceId;

		GoalTaskRegistry::Get().getGoalMutable(site.umbrella)->builderSpots = {fromLanding(4.2F, 6.0F)};
		decide(builder);
		ASSERT_TRUE(running(builder, "build"));
		EXPECT_EQ(spotOf(builder), 0U);
		EXPECT_NE(getTask(builder)->instanceId, instance) << "a fresh pick, not the same task";
		EXPECT_TRUE(isNear(getTask(builder)->targetPosition, glm::vec2(4.2F, 6.0F)));
		EXPECT_EQ(spotHolder(site.blueprint, 0), builder);
		EXPECT_EQ(spotHolder(site.blueprint, 2), kInvalidEntity);
	}

	// Three builders on a foundation's three spots, then a cut leaves a smaller floor whose umbrella, kept,
	// takes two spots on what is left (ConstructionSystem::followReshapedFoundation), the old east spot on
	// the part cut away. At their next decisions no spot has two builders, each builder works from a spot
	// of the new ring, the one whose index the ring no longer has holds no spot and sees the Build taken,
	// and nobody is left working toward the ground the cut took.
	TEST_F(ChainClaimsTest, BuildersOfAFoundationCutSmallerEachTakeASpotOfWhatIsLeft) {
		const std::vector<glm::vec2>  spots{{-2.0F, 6.0F}, {0.0F, 6.0F}, {4.0F, 6.0F}};
		const Site					  site = buildSite({0.0F, 6.0F}, spots);
		const std::array<EntityID, 3> builders{createColonist({-2.0F, 0.0F}), createColonist({0.0F, 0.0F}), createColonist({4.0F, 0.0F})};
		decideAll({builders[0], builders[1], builders[2]});
		for (const EntityID builder : builders) {
			ASSERT_TRUE(running(builder, "build"));
		}
		ASSERT_EQ(spotOf(builders[2]), 2U) << "on the east spot, which the cut takes";

		const std::vector<glm::vec2> left{{-2.6F, 6.0F}, {0.6F, 6.0F}};
		GoalTaskRegistry::Get().getGoalMutable(site.umbrella)->builderSpots = test::pointsFromLanding(left);
		for (int round = 0; round < 3; ++round) {
			decideAll({builders[0], builders[1], builders[2]});
		}

		std::array<EntityID, 2> holders{kInvalidEntity, kInvalidEntity};
		int						building = 0;
		for (const EntityID builder : builders) {
			if (!running(builder, "build")) {
				EXPECT_EQ(indexedClaimsOf(builder), 0U) << "a builder with no spot holds no claim";
				continue;
			}
			++building;
			const uint16_t spot = spotOf(builder);
			ASSERT_LT(spot, left.size()) << "builder " << builder;
			EXPECT_EQ(holders[spot], kInvalidEntity) << "two builders on spot " << spot;
			holders[spot] = builder;
			EXPECT_TRUE(isNear(getTask(builder)->targetPosition, left[spot])) << "he works from the spot's new place";
			EXPECT_EQ(spotHolder(site.blueprint, spot), builder);
		}
		EXPECT_EQ(building, 2);
		EXPECT_EQ(spotHolder(site.blueprint, 2), kInvalidEntity) << "no claim is left on the spot the cut took";
	}

	// Three builders at work on a foundation's three spots when a cut leaves two: spot 0 moves 3 cm, spot 1 moves
	// 3 m, spot 2 is gone. The builder on spot 0 keeps working. The other two stop as their action next advances,
	// their tasks end with their claims, and the work done stays on the site. Deciding again, the one on spot 1
	// works from its new place, and the third, with no spot free, takes other work.
	TEST_F(ChainClaimsTest, ABuilderWhoseSpotACutMovesAwayOrTakesStopsAndDecidesAgain) {
		const std::vector<glm::vec2>  spots{{-2.0F, 6.0F}, {0.0F, 6.0F}, {4.0F, 6.0F}};
		const Site					  site = buildSite({0.0F, 6.0F}, spots);
		const std::array<EntityID, 3> builders{createColonist({-2.0F, 0.0F}), createColonist({0.0F, 0.0F}), createColonist({4.0F, 0.0F})};
		decideAll({builders[0], builders[1], builders[2]});
		for (std::size_t index = 0; index < builders.size(); ++index) {
			Task& task = *getTask(builders[index]);
			ASSERT_TRUE(running(builders[index], "build"));
			ASSERT_EQ(spotOf(builders[index]), index);
			ecs::setPosition(*world, builders[index], task.targetPosition);
			task.state = TaskState::Arrived;
		}
		actions->update(0.25F);
		actions->update(0.25F);
		for (const EntityID builder : builders) {
			ASSERT_TRUE(world->getComponent<Action>(builder)->isActive()) << "builder " << builder << " at work";
		}
		const float workBefore = world->getComponent<StructureBlueprint>(site.blueprint)->workDone;
		ASSERT_GT(workBefore, 0.0F);

		const std::vector<glm::vec2> left{{-2.03F, 6.0F}, {3.0F, 6.0F}};
		GoalTaskRegistry::Get().getGoalMutable(site.umbrella)->builderSpots = test::pointsFromLanding(left);
		actions->update(0.25F);
		actions->update(0.25F);
		EXPECT_TRUE(world->getComponent<Action>(builders[0])->isActive()) << "a spot moved 3 cm keeps its builder";
		EXPECT_TRUE(running(builders[0], "build"));
		for (const EntityID builder : {builders[1], builders[2]}) {
			EXPECT_FALSE(world->getComponent<Action>(builder)->isActive()) << "builder " << builder;
			EXPECT_FALSE(getTask(builder)->isActive()) << "builder " << builder << "'s task ends";
		}
		EXPECT_GE(world->getComponent<StructureBlueprint>(site.blueprint)->workDone, workBefore) << "no work done is lost";

		decideAll({builders[0], builders[1], builders[2]});
		EXPECT_EQ(spotOf(builders[0]), 0U);
		ASSERT_TRUE(running(builders[1], "build"));
		EXPECT_EQ(spotOf(builders[1]), 1U);
		EXPECT_TRUE(isNear(getTask(builders[1])->targetPosition, left[1]));
		EXPECT_FALSE(running(builders[2], "build"));
		EXPECT_NE(buildOptionOf(builders[2], OptionStatus::Reserved), nullptr) << "every spot left is held";
		EXPECT_EQ(spotHolder(site.blueprint, 2), kInvalidEntity);
	}

	// A foundation with builder spots on a real floor, its builders at work, and the cut that leaves one spot.
	class LoneBuilderSpotTest : public ChainClaimsTest {
	  protected:
		/// The site on `floor` (metres) with `spots`, its blueprint a foundation the topology holds.
		Site floorSite(glm::vec2 lowCorner, glm::vec2 highCorner, std::vector<glm::vec2> spots) {
			const Site site = buildSite({(lowCorner.x + highCorner.x) / 2.0F, (lowCorner.y + highCorner.y) / 2.0F}, std::move(spots));
			const auto committed = topology.commitFoundation(construction::test::landingFrame(), ring(lowCorner, highCorner), "Wood");
			EXPECT_TRUE(committed.ok());
			foundation = committed.id;
			world->addComponent<Structure>(site.blueprint, Structure{StructureKind::Foundation, foundation});
			world->getComponent<StructureBlueprint>(site.blueprint)->workTotal = 1.0e6F; // never finished here
			actions->setConstructionWorld(&topology);
			ai->setConstructionWorld(&topology);
			return site;
		}
		static geometry::Ring ring(glm::vec2 lowCorner, glm::vec2 highCorner) {
			const auto millimetres = [](float meters) {
				return static_cast<std::int64_t>(std::lround(meters * 1000.0F));
			};
			return {
				{millimetres(lowCorner.x), millimetres(lowCorner.y)},
				{millimetres(highCorner.x), millimetres(lowCorner.y)},
				{millimetres(highCorner.x), millimetres(highCorner.y)},
				{millimetres(lowCorner.x), millimetres(highCorner.y)}
			};
		}
		/// Each builder decides, takes the spot it is given, stands at it, and works a few ticks.
		void startBuilding(std::initializer_list<EntityID> builders) {
			decideAll(builders);
			for (const EntityID builder : builders) {
				Task& task = *getTask(builder);
				ASSERT_TRUE(running(builder, "build"));
				ecs::setPosition(*world, builder, task.targetPosition);
				task.state = TaskState::Arrived;
			}
			actions->update(0.25F);
			actions->update(0.25F);
			for (const EntityID builder : builders) {
				ASSERT_TRUE(world->getComponent<Action>(builder)->isActive());
			}
		}
		/// The cut: the floor becomes `lowCorner` to `highCorner` and the umbrella takes `spots`, as
		/// ConstructionSystem::followReshapedFoundation leaves it.
		void cut(const Site& site, glm::vec2 lowCorner, glm::vec2 highCorner, std::vector<glm::vec2> spots) {
			ASSERT_EQ(construction::test::reshapeFoundation(topology, foundation, construction::test::points(ring(lowCorner, highCorner))), construction::CommitStatus::Ok);
			GoalTaskRegistry::Get().getGoalMutable(site.umbrella)->builderSpots = test::pointsFromLanding(spots);
		}
		[[nodiscard]] bool working(EntityID builder) {
			return world->getComponent<Action>(builder)->isActive() && running(builder, "build");
		}

		construction::ConstructionWorld topology;
		construction::FoundationId		foundation = construction::kInvalidFoundation;
	};

	// Two builders, a cut that leaves one spot at the far end: the one whose index is gone stops, and so does
	// the one keeping index 0, whose spot is now metres from where he stands, off the floor.
	TEST_F(LoneBuilderSpotTest, ACutFromTwoSpotsToOneStopsTheBuilderLeftOffTheFloor) {
		const Site	   site = floorSite({-4.0F, 4.0F}, {8.0F, 8.0F}, {{-2.0F, 6.0F}, {2.0F, 6.0F}});
		const EntityID west = createColonist({-2.0F, 0.0F});
		const EntityID east = createColonist({2.0F, 0.0F});
		startBuilding({west, east});
		ASSERT_EQ(spotOf(west), 0U);

		cut(site, {4.0F, 4.0F}, {8.0F, 8.0F}, {{6.0F, 6.0F}});
		actions->update(0.25F);
		actions->update(0.25F);
		EXPECT_FALSE(working(west)) << "index 0 kept, but he stands off the floor that is left";
		EXPECT_FALSE(working(east)) << "index 1 is gone";
	}

	// One builder on a floor's lone spot; a cut moves the spot metres away and leaves him off the floor.
	TEST_F(LoneBuilderSpotTest, ALoneSpotACutMovesFarStopsItsBuilder) {
		const Site	   site = floorSite({-2.0F, 4.0F}, {8.0F, 8.0F}, {{0.0F, 6.0F}});
		const EntityID builder = createColonist({0.0F, 0.0F});
		startBuilding({builder});
		cut(site, {4.0F, 4.0F}, {8.0F, 8.0F}, {{6.0F, 6.0F}});
		actions->update(0.25F);
		actions->update(0.25F);
		EXPECT_FALSE(working(builder));
		decide(builder);
		ASSERT_TRUE(running(builder, "build"));
		EXPECT_TRUE(isNear(getTask(builder)->targetPosition, glm::vec2(6.0F, 6.0F))) << "he takes the spot where it now lies";
	}

	// A cut that moves a lone spot a few centimetres, the builder still on the floor: he keeps working.
	TEST_F(LoneBuilderSpotTest, ALoneSpotACutBarelyMovesKeepsItsBuilder) {
		const Site	   site = floorSite({-2.0F, 4.0F}, {2.0F, 8.0F}, {{0.0F, 6.0F}});
		const EntityID builder = createColonist({0.0F, 0.0F});
		startBuilding({builder});
		// The floor's edge now runs 3 cm short of him, and his spot moves 1 m off where he stands.
		cut(site, {-2.0F, 4.0F}, {-0.03F, 8.0F}, {{-1.0F, 6.0F}});
		for (int tick = 0; tick < 8; ++tick) {
			actions->update(0.25F);
		}
		EXPECT_TRUE(working(builder));
	}

	// The edge of the rule: a lone builder left 0.4 m off the floor's edge works on, and one left 0.6 m off it
	// stops, half the minimum spot spacing (1 m) being the most a lone spot's stand point may lie off it.
	TEST_F(LoneBuilderSpotTest, ALoneBuilderWorksOnUpToHalfTheSpotSpacingOffTheFloor) {
		const Site	   site = floorSite({-2.0F, 4.0F}, {2.0F, 8.0F}, {{0.0F, 4.0F}});
		const EntityID builder = createColonist({0.0F, 0.0F});
		startBuilding({builder});
		ASSERT_TRUE(isNear(getTask(builder)->targetPosition, glm::vec2(0.0F, 4.0F))) << "he stands on the floor's north edge";

		cut(site, {-2.0F, 4.4F}, {2.0F, 8.0F}, {{0.0F, 6.0F}});
		for (int tick = 0; tick < 8; ++tick) {
			actions->update(0.25F);
		}
		EXPECT_TRUE(working(builder)) << "0.4 m off the edge";

		cut(site, {-2.0F, 4.6F}, {2.0F, 8.0F}, {{0.0F, 6.0F}});
		actions->update(0.25F);
		actions->update(0.25F);
		EXPECT_FALSE(working(builder)) << "0.6 m off the edge";

		// A floor round a courtyard, 4 m each way, and the builder in the middle of it: neither at work there nor offered it.
		ASSERT_EQ(
			topology.reshapeFoundation(
				foundation, construction::test::landingFrame(),
				geometry::RegionPolygon{ring({-6.0F, -2.0F}, {6.0F, 10.0F}), {ring({-2.0F, 2.0F}, {2.0F, 6.0F})}}
			),
			construction::CommitStatus::Ok
		);
		GoalTaskRegistry::Get().getGoalMutable(site.umbrella)->builderSpots = {fromLanding(0.0F, 4.0F)};
		decide(builder);
		EXPECT_FALSE(running(builder, "build")) << "its spot is in the courtyard";
		GoalTaskRegistry::Get().getGoalMutable(site.umbrella)->builderSpots = {fromLanding(0.0F, 8.0F)};
		startBuilding({builder});
		ecs::setPosition(*world, builder, fromLanding(0.0F, 4.0F));
		getTask(builder)->chain.source.goal = fromLanding(0.0F, 4.0F);
		actions->update(0.25F);
		actions->update(0.25F);
		EXPECT_FALSE(working(builder)) << "he stands in the courtyard";
	}

	// A lone spot whose only stand point lies 2 m off the floor is not offered, and the colonist, deciding and
	// acting tick after tick, never starts a Build there: the selection takes no spot the build would end.
	TEST_F(LoneBuilderSpotTest, ALoneSpotWithNoStandPointOnTheFloorIsNotOfferedAndNothingLoops) {
		floorSite({-2.0F, 4.0F}, {2.0F, 8.0F}, {{0.0F, 10.0F}});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		int			   buildStarts = 0;
		bool		   wasBuilding = false;
		for (int tick = 0; tick < 60; ++tick) {
			decide(colonist);
			Task& task = *getTask(colonist);
			if (task.isActive()) {
				ecs::setPosition(*world, colonist, task.targetPosition);
				task.state = TaskState::Arrived;
			}
			actions->update(0.25F);
			const bool building = world->getComponent<Action>(colonist)->isActive() && running(colonist, "build");
			if (building && !wasBuilding) {
				++buildStarts;
			}
			wasBuilding = building;
		}
		EXPECT_EQ(buildStarts, 0);
		EXPECT_EQ(buildOptionOf(colonist, OptionStatus::Selected), nullptr);
	}

	// Several spots keep the selection's slack, untouched by the lone spot's floor rule: a builder whose spot
	// moves 1 m (under the 2 m slack of spots 4 m apart) works on, though he stands off the floor that is left.
	TEST_F(LoneBuilderSpotTest, SeveralSpotsKeepTheSlackRule) {
		const Site	   site = floorSite({-4.0F, 4.0F}, {4.0F, 8.0F}, {{-2.0F, 4.0F}, {2.0F, 4.0F}});
		const EntityID builder = createColonist({-2.0F, 0.0F});
		startBuilding({builder});
		ASSERT_EQ(spotOf(builder), 0U);
		cut(site, {-4.0F, 5.0F}, {4.0F, 8.0F}, {{-2.0F, 5.0F}, {2.0F, 5.0F}});
		for (int tick = 0; tick < 8; ++tick) {
			actions->update(0.25F);
		}
		EXPECT_TRUE(working(builder));
	}

	// A lone builder on a floor nobody cuts works on, tick after tick.
	TEST_F(LoneBuilderSpotTest, ALoneBuilderOnAnUntouchedFloorKeepsWorking) {
		floorSite({-2.0F, 4.0F}, {2.0F, 8.0F}, {{0.0F, 6.0F}});
		const EntityID builder = createColonist({0.0F, 0.0F});
		startBuilding({builder});
		for (int tick = 0; tick < 200; ++tick) {
			actions->update(0.25F);
			ASSERT_TRUE(working(builder)) << "tick " << tick;
		}
	}

	// A foundation ordered demolished while its builder works it, before ConstructionSystem's pass removes
	// its Build goal (no ConstructionSystem runs here, so the goal stays Available throughout): no decision
	// after the order offers the builder that Build, his task ends with its action and lets go of his spot,
	// and in the 30 updates after he takes neither back, and the site gains no work.
	TEST_F(ChainClaimsTest, ABuilderIsNotOfferedASiteOrderedDemolished) {
		const glm::vec2 spot{0.0F, 6.0F};
		const Site		site = buildSite({0.0F, 7.0F}, {spot});
		const EntityID	builder = createColonist({0.0F, 0.0F});
		decide(builder);
		ASSERT_TRUE(running(builder, "build"));
		ASSERT_EQ(spotHolder(site.blueprint, 0), builder);
		ecs::setPosition(*world, builder, kLanding + spot);
		getTask(builder)->state = TaskState::Arrived;
		actions->update(0.25F);
		actions->update(0.25F);
		auto* blueprint = world->getComponent<StructureBlueprint>(site.blueprint);
		ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(builder), "build"));
		ASSERT_GT(blueprint->workDone, 0.0F);

		blueprint->demolishing = true;
		const float workAtOrder = blueprint->workDone;
		ASSERT_EQ(GoalTaskRegistry::Get().getGoal(site.umbrella)->status, GoalStatus::Available);

		// The Build he holds runs on only until its action ends; it is never selected again.
		const uint64_t buildInstance = getTask(builder)->instanceId;
		int			   buildEndedAt = -1;
		for (int update = 0; update < 30; ++update) {
			world->update(0.016F);
			EXPECT_FALSE(offersBuildOf(builder, site.blueprint)) << "update " << update;
			const Task& task = *getTask(builder);
			if (running(builder, "build")) {
				EXPECT_EQ(buildEndedAt, -1) << "Build selected again at update " << update;
				EXPECT_EQ(task.instanceId, buildInstance) << "update " << update;
			} else {
				buildEndedAt = buildEndedAt < 0 ? update : buildEndedAt;
				EXPECT_EQ(spotHolder(site.blueprint, 0), kInvalidEntity) << "update " << update;
			}
		}
		EXPECT_GE(buildEndedAt, 0);
		EXPECT_LE(buildEndedAt, 2) << "the Build ends within the ticks its action takes to stop";
		EXPECT_FLOAT_EQ(blueprint->workDone, workAtOrder);
		ASSERT_EQ(GoalTaskRegistry::Get().getGoal(site.umbrella)->status, GoalStatus::Available) << "still in the gap";
	}

	// An idle colonist deciding in that gap is not offered the site ordered demolished, and is still offered
	// another that is not.
	TEST_F(ChainClaimsTest, AnIdleColonistIsOfferedOnlyTheSiteNotOrderedDemolished) {
		const Site	   demolished = buildSite({0.0F, 4.0F}, {{0.0F, 3.0F}});
		const Site	   standing = buildSite({0.0F, 12.0F}, {{0.0F, 11.0F}});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		world->getComponent<StructureBlueprint>(demolished.blueprint)->demolishing = true;

		decide(colonist);
		EXPECT_FALSE(offersBuildOf(colonist, demolished.blueprint));
		EXPECT_TRUE(offersBuildOf(colonist, standing.blueprint));
		ASSERT_TRUE(running(colonist, "build"));
		EXPECT_EQ(buildingOf(colonist), standing.blueprint);
		EXPECT_EQ(spotHolder(demolished.blueprint, 0), kInvalidEntity);
	}

	// A builder still walking to a site when it is ordered demolished lets it go at his next decision, though its Build
	// goal is still Available: no work is left to hold him to it, and his spot is free.
	TEST_F(ChainClaimsTest, AWalkingBuilderLetsGoOfASiteOrderedDemolishedAtHisNextDecision) {
		const Site	   site = buildSite({0.0F, 21.0F}, {{0.0F, 20.0F}});
		const EntityID builder = createColonist({0.0F, 0.0F});
		decide(builder);
		ASSERT_TRUE(running(builder, "build"));
		ASSERT_EQ(getTask(builder)->state, TaskState::Moving);
		ASSERT_EQ(spotHolder(site.blueprint, 0), builder);

		world->getComponent<StructureBlueprint>(site.blueprint)->demolishing = true;
		decide(builder);
		ASSERT_EQ(GoalTaskRegistry::Get().getGoal(site.umbrella)->status, GoalStatus::Available) << "still in the gap";
		EXPECT_FALSE(running(builder, "build"));
		EXPECT_EQ(spotHolder(site.blueprint, 0), kInvalidEntity);
	}

	// A build is committed work scored with the colonist's Construction skill, at the distance of the structure's own
	// place, not of the spot he works it from; it reads "Building structure", and its card "Building".
	TEST_F(ChainClaimsTest, ABuildIsCommittedWorkScoredBySkillAtItsStructuresDistance) {
		buildSite({0.0F, 6.0F}, {{-2.0F, 6.0F}});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Skills		   skills;
		skills.setLevel("Construction", 5.0F);
		world->addComponent<Skills>(colonist, skills);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "build"));
		const EvaluatedOption* selected = world->getComponent<DecisionTrace>(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_EQ(selected->tier, assets::PriorityConfig::Get().decisionRungs().committedWork);
		EXPECT_FLOAT_EQ(selected->skillLevel, 5.0F);
		EXPECT_EQ(selected->skillBonus, 50);
		EXPECT_NEAR(selected->distanceToTarget, 6.0F, kPlaceRoundingMeters) << "the structure's place, 6 m off, not the spot's 6.3 m";
		EXPECT_EQ(describeOption(*world, *selected), "Building structure");
		const std::string* card = ai->workCardOf(*getTask(colonist));
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Building");
	}

	// A foundation's spots read Reserved only while others hold every one of them, and the row names the holder of the
	// first spot, not of the one nearest the colonist.
	TEST_F(ChainClaimsTest, AFoundationsSpotsAllHeldReadReservedNamingTheFirstSpotsHolder) {
		const std::vector<glm::vec2>  spots{{-2.0F, 6.0F}, {0.0F, 6.0F}, {2.0F, 6.0F}};
		const Site					  site = buildSite({0.0F, 6.0F}, spots);
		const std::array<EntityID, 3> builders{createColonist({0.0F, 0.0F}), createColonist({0.5F, 0.0F}), createColonist({-0.5F, 0.0F})};
		decideAll({builders[0], builders[1], builders[2]});
		ASSERT_EQ(spotHolder(site.blueprint, 1), builders[0]);
		ASSERT_EQ(spotHolder(site.blueprint, 2), builders[1]);
		ASSERT_EQ(spotHolder(site.blueprint, 0), builders[2]);

		// As near the first's spot (1) as the second's (2): either could be named, and the first spot's holder is.
		const EntityID late = createColonist({1.0F, 0.0F});
		decide(late);
		const EvaluatedOption* reserved = buildOptionOf(late, OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_EQ(reserved->reservedBy, builders[2]);
	}

	// A structure ordered demolished with `workDone` of its work left to undo, and its Available Deconstruct goal (what
	// ConstructionSystem emits once nothing stands on it).
	EntityID teardownSite(glm::vec2 centre, float workDone, World& world) {
		const EntityID blueprint = world.createEntity();
		ecs::setPosition(world, blueprint, kLanding + centre);
		StructureBlueprint structure;
		structure.phase = StructureBlueprint::BuildPhase::Complete;
		structure.workTotal = 50.0F;
		structure.workDone = workDone;
		structure.demolishing = true;
		world.addComponent<StructureBlueprint>(blueprint, std::move(structure));
		GoalTask teardown;
		teardown.type = GoalType::Deconstruct;
		teardown.owner = GoalOwner::ConstructionGoalSystem;
		teardown.destinationEntity = blueprint;
		teardown.destinationPosition = kLanding + centre;
		teardown.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(teardown));
		return blueprint;
	}

	// A teardown is committed work scored with the colonist's Construction skill, read
	// as "Deconstructing structure" with the card "Deconstructing", and takes no claim, so a second colonist takes the
	// same structure down beside him.
	TEST_F(ChainClaimsTest, ATeardownIsCommittedWorkScoredBySkillAndTakesNoClaim) {
		const EntityID structure = teardownSite({0.0F, 6.0F}, 50.0F, *world);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Skills		   skills;
		skills.setLevel("Construction", 5.0F);
		world->addComponent<Skills>(colonist, skills);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "deconstruct"));
		EXPECT_EQ(getTask(colonist)->chain.destination.entity(), structure);
		const EvaluatedOption* selected = world->getComponent<DecisionTrace>(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_EQ(selected->tier, assets::PriorityConfig::Get().decisionRungs().committedWork);
		EXPECT_FLOAT_EQ(selected->skillLevel, 5.0F);
		EXPECT_EQ(selected->skillBonus, 50);
		EXPECT_EQ(describeOption(*world, *selected), "Deconstructing structure");
		const std::string* card = ai->workCardOf(*getTask(colonist));
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Deconstructing");
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);

		const EntityID second = createColonist({1.0F, 0.0F});
		decide(second);
		EXPECT_TRUE(running(second, "deconstruct")) << "nothing holds the structure";
	}

	// A structure with no work left to undo is offered nobody; a colonist arriving at one whose teardown another finished
	// ends his chain and decides again at once, with no refusal.
	TEST_F(ChainClaimsTest, ATeardownWithNoWorkLeftIsNotOfferedAndOneFinishedMeanwhileEndsAtOnce) {
		const EntityID done = teardownSite({0.0F, 6.0F}, 0.0F, *world);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		const auto&	   options = world->getComponent<DecisionTrace>(colonist)->options;
		const auto	   teardown = ecs::testing::shippedEntries().findChain("deconstruct");
		EXPECT_TRUE(std::ranges::none_of(options, [&](const EvaluatedOption& option) { return option.chain == teardown; }));
		EXPECT_FALSE(running(colonist, "deconstruct"));
		world->getComponent<StructureBlueprint>(done)->workDone = 20.0F;

		decide(colonist);
		ASSERT_TRUE(running(colonist, "deconstruct"));
		world->getComponent<StructureBlueprint>(done)->workDone = 0.0F;
		act(colonist, {0.0F, 6.0F});
		EXPECT_FALSE(getTask(colonist)->isActive());
		EXPECT_FALSE(getTask(colonist)->decideAtInterval) << "he decides again at once";
	}

	// A colonist on his way to take a structure down whose order is withdrawn before any work goes into it ends that chain
	// at his next decision, holding nothing, and takes the teardown still ordered; on arriving at one withdrawn meanwhile,
	// his chain ends at once. A structure he has started on keeps its order.
	TEST_F(ChainClaimsTest, AColonistOnHisWayToAWithdrawnTeardownLetsItGoAndTakesOtherWork) {
		// The construction system is here only for its withdraw; nothing updates it.
		auto&		   construction = world->registerSystem<ConstructionSystem>();
		const EntityID withdrawn = teardownSite({0.0F, 6.0F}, 50.0F, *world);
		const EntityID stillOrdered = teardownSite({0.0F, 30.0F}, 50.0F, *world);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "deconstruct"));
		ASSERT_EQ(getTask(colonist)->chain.destination.entity(), withdrawn) << "the nearer one";

		ASSERT_TRUE(construction.withdrawDemolition(withdrawn));
		EXPECT_FALSE(world->getComponent<StructureBlueprint>(withdrawn)->demolishing);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(withdrawn), nullptr);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "deconstruct"));
		EXPECT_EQ(getTask(colonist)->chain.destination.entity(), stillOrdered);
		EXPECT_EQ(indexedClaimsOf(colonist), 0U);
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(withdrawn)->workDone, 50.0F) << "no work undone on it";

		// Arriving at one withdrawn after he set out: the work refuses to start and he decides again at once.
		ASSERT_TRUE(construction.withdrawDemolition(stillOrdered));
		act(colonist, {0.0F, 30.0F});
		EXPECT_FALSE(getTask(colonist)->isActive());
		EXPECT_FALSE(getTask(colonist)->decideAtInterval);
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(stillOrdered)->workDone, 50.0F);

		const EntityID started = teardownSite({0.0F, 12.0F}, 30.0F, *world);
		world->getComponent<StructureBlueprint>(started)->teardownBegun = true;
		EXPECT_FALSE(construction.withdrawDemolition(started)) << "started work finishes";
		EXPECT_TRUE(world->getComponent<StructureBlueprint>(started)->demolishing);
		EXPECT_NE(GoalTaskRegistry::Get().getGoalByDestination(started), nullptr);
		EXPECT_FALSE(construction.withdrawDemolition(withdrawn)) << "nothing ordered to withdraw";
	}

	// A hungry colonist's food is held only by someone who will eat it. A bush a worker is cutting for a
	// craft is still its food (no worse off than before claims); a bush another hungry colonist is
	// walking to is Reserved, and it looks for other food.
	TEST_F(ChainClaimsTest, OnlyAnotherEaterHoldsAHungryColonistsFood) {
		const glm::vec2 stationPos{0.0F, 8.0F};
		const glm::vec2 bushPos{3.0F, 0.0F};
		const uint32_t	berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Berry", 20);
		childGoal(GoalType::Harvest, root, station, stationPos, berryId);

		const EntityID worker = createColonist({0.0F, 0.0F});
		const EntityID hungry = createColonist({0.0F, 1.0F});
		const EntityID alsoHungry = createColonist({0.0F, -1.0F});
		for (EntityID colonist : {worker, hungry, alsoHungry}) {
			remember(colonist, bushPos, "BerryBush", assets::CapabilityType::Harvestable);
		}
		decide(worker);
		ASSERT_TRUE(running(worker, "cut_and_carry_in"));

		world->getComponent<NeedsComponent>(hungry)->get("hunger").value = 30.0F;
		decide(hungry);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		EXPECT_EQ(foodSourceOf(hungry), placeKey(kLanding + bushPos, assets::AssetRegistry::Get().getDefNameId("BerryBush")))
			<< "a work claim never keeps a hungry colonist from known food";

		world->getComponent<NeedsComponent>(alsoHungry)->get("hunger").value = 30.0F;
		decide(alsoHungry);
		EXPECT_FALSE(running(alsoHungry, "human/fetch_food")) << "the only bush is someone else's meal";
		const EvaluatedOption* reserved = hungerOptionOf(alsoHungry, OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_EQ(reserved->reservedBy, hungry);

		// Starving now, it is the more urgent eater: the routine meal's claim no longer holds the bush.
		world->getComponent<NeedsComponent>(alsoHungry)->get("hunger").value = 5.0F;
		decide(alsoHungry);
		ASSERT_TRUE(running(alsoHungry, "human/fetch_food"));
		EXPECT_EQ(foodSourceOf(alsoHungry), placeKey(kLanding + bushPos, assets::AssetRegistry::Get().getDefNameId("BerryBush")));
	}

	// A worker cutting the nearest bush for a craft doesn't keep food from a hungry colonist, but a free
	// bush a little farther is preferred over walking into the worker; the idle gather likewise takes
	// the next free bush instead of showing the held one Reserved.
	TEST_F(ChainClaimsTest, FoodNobodyHoldsIsPreferredToFoodAWorkerHolds) {
		const glm::vec2 stationPos{0.0F, 8.0F};
		const glm::vec2 heldBush{3.0F, 0.0F};
		const glm::vec2 freeBush{-5.0F, 0.0F};
		const uint32_t	berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		const uint32_t	bushId = assets::AssetRegistry::Get().getDefNameId("BerryBush");
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Berry", 20);
		childGoal(GoalType::Harvest, root, station, stationPos, berryId);

		const EntityID worker = createColonist({0.0F, 0.0F});
		remember(worker, heldBush, "BerryBush", assets::CapabilityType::Harvestable);
		decide(worker);
		ASSERT_TRUE(running(worker, "cut_and_carry_in"));
		ASSERT_EQ(std::get<PlaceKey>(getTask(worker)->chain.source.identity), placeKey(kLanding + heldBush, bushId));

		const EntityID hungry = createColonist({0.0F, 1.0F});
		const EntityID idle = createColonist({0.0F, -1.0F});
		for (EntityID colonist : {hungry, idle}) {
			remember(colonist, heldBush, "BerryBush", assets::CapabilityType::Harvestable);
			remember(colonist, freeBush, "BerryBush", assets::CapabilityType::Harvestable);
		}
		world->getComponent<NeedsComponent>(hungry)->get("hunger").value = 5.0F;
		decide(hungry);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		EXPECT_EQ(foodSourceOf(hungry), placeKey(kLanding + freeBush, bushId));

		// The idle colonist knows the worker's bush and another free one farther off.
		const glm::vec2 otherFree{-7.0F, 0.0F};
		world->getComponent<Memory>(idle)->forgetWorldEntity(kLanding + freeBush, bushId);
		remember(idle, otherFree, "BerryBush", assets::CapabilityType::Harvestable);
		decide(idle);
		bool gathersFree = false;
		for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(idle)->options) {
			gathersFree |= &option == gatherOptionOf(idle) && option.targetPosition == kLanding + otherFree && option.status != OptionStatus::Reserved;
		}
		EXPECT_TRUE(gathersFree) << "the gather goes to the next free bush";
	}

	// =============================================================================
	// Hungry colonists walking to food:MovementSystem and PhysicsSystem move them (no mesh: direct
	// steering), and a berry bush regrows once cut, so each bush feeds once.
	// =============================================================================

	class HungerWalkTest : public ChainClaimsTest {
	  protected:
		void SetUp() override {
			ChainClaimsTest::SetUp();
			world->registerSystem<MovementSystem>();
			world->registerSystem<PhysicsSystem>();
			assets::AssetDefinition bush;
			bush.defName = "RipeBush";
			bush.label = "RipeBush";
			bush.capabilities.harvestable = assets::HarvestableCapability{};
			bush.capabilities.harvestable->yieldDefName = "Berry";
			bush.capabilities.harvestable->amountMin = 3;
			bush.capabilities.harvestable->amountMax = 3;
			bush.capabilities.harvestable->durability = 1.0F;
			bush.capabilities.harvestable->regrowthTime = 600.0F;
			bush.capabilities.harvestable->destructive = false;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(bush));
			berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
			bushId = assets::AssetRegistry::Get().getDefNameId("RipeBush");
			// Only bushes stand in this world; a pile is answered by the pile index, and a pickup whose
			// pile has gone finds nothing.
			actions->setTakeSourceCallback([this](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float) {
				if (defName != "RipeBush") {
					return ActionSystem::SourceState::Gone;
				}
				const bool wasCut = std::find(cut.begin(), cut.end(), at) != cut.end();
				if (take == ActionSystem::SourceTake::Regrow && !wasCut) {
					cut.push_back(at);
				}
				return wasCut ? ActionSystem::SourceState::OnCooldown : ActionSystem::SourceState::Ready;
			});
			ai->setSourceRegrowthCallback([this](uint32_t, world::WorldPoint at, double) {
				return std::find(cut.begin(), cut.end(), at) != cut.end() ? std::optional<double>{1.0e9} : std::nullopt;
			});
		}

		EntityID hungryColonist(glm::vec2 position, float hunger) {
			const EntityID colonist = createColonist(position);
			world->getComponent<NeedsComponent>(colonist)->get("hunger").value = hunger;
			return colonist;
		}

		void rememberBush(EntityID colonist, glm::vec2 position) { remember(colonist, position, "RipeBush", assets::CapabilityType::Harvestable); }

		float hunger(EntityID colonist) { return world->getComponent<NeedsComponent>(colonist)->get("hunger").value; }

		/// Run 0.1 s frames until `done` holds, calling `each` after every frame.
		template <typename Done, typename Each>
		bool walkUntil(Done done, Each each, int maxFrames = 3000) {
			for (int frame = 0; frame < maxFrames; ++frame) {
				world->update(0.1F);
				each();
				if (done()) {
					return true;
				}
			}
			return false;
		}
		template <typename Done> bool walkUntil(Done done, int maxFrames = 3000) {
			return walkUntil(done, [] {}, maxFrames);
		}

		/// A storage container holding `berries`, which every colonist named remembers (colony knowledge).
		EntityID foodStorageContainer(glm::vec2 position, uint32_t berries, std::initializer_list<EntityID> knownBy) {
			const EntityID container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + position);
			world->addComponent<Appearance>(container, Appearance{"StorageContainer", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			auto inventory = Inventory::createForStorage();
			if (berries > 0) {
				addItem(inventory, "Berry", berries);
			}
			world->addComponent<Inventory>(container, std::move(inventory));
			StorageConfiguration config;
			config.setRule(StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium});
			world->addComponent<StorageConfiguration>(container, std::move(config));
			for (EntityID colonist : knownBy) {
				remember(colonist, position, "StorageContainer", assets::CapabilityType::Storage);
			}
			return container;
		}

		EntityID berryPile(glm::vec2 position, uint32_t quantity, std::initializer_list<EntityID> knownBy) {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + position);
			makeLoosePile(*world, pile, berryId, kLanding + position, quantity);
			for (EntityID colonist : knownBy) {
				remember(colonist, position, "Berry", assets::CapabilityType::Carryable);
			}
			return pile;
		}

		uint32_t containerBerries(EntityID container) { return world->getComponent<Inventory>(container)->getQuantity("Berry"); }

		uint32_t					   berryId = 0;
		uint32_t					   bushId = 0;
		std::vector<world::WorldPoint> cut;
	};

	// A routinely hungry colonist far off claims the only bush first; a starving one beside it is the
	// more urgent eater and goes anyway. It eats. The routine eater sees the bush taken by someone at
	// least as urgent, gives it up, and once the bush is regrowing waits instead of walking back to it.
	TEST_F(HungerWalkTest, AStarvingColonistBeatsARoutineEaterThatClaimedFirst) {
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	routine = hungryColonist({30.0F, 0.0F}, 30.0F);
		const EntityID	starving = hungryColonist({0.0F, 0.0F}, 5.0F);
		rememberBush(routine, bushPos);
		rememberBush(starving, bushPos);
		const PlaceKey bushKey = placeKey(kLanding + bushPos, bushId);

		decide(routine);
		ASSERT_EQ(foodSourceOf(routine), bushKey);
		decide(starving);
		ASSERT_TRUE(running(starving, "human/fetch_food"));
		ASSERT_EQ(foodSourceOf(starving), bushKey) << "a less urgent eater's claim does not hold the bush";

		std::vector<uint64_t> routineMealsAtTheBush;
		const auto			  noteRoutine = [&] {
			const Task& task = *getTask(routine);
			if (running(routine, "human/fetch_food") && foodSourceOf(routine) == bushKey &&
				std::find(routineMealsAtTheBush.begin(), routineMealsAtTheBush.end(), task.instanceId) == routineMealsAtTheBush.end()) {
				routineMealsAtTheBush.push_back(task.instanceId);
			}
		};
		// His meal at the bush as he set out, before the walk's first frame finds it taken.
		noteRoutine();
		ASSERT_TRUE(walkUntil([&] { return hunger(starving) >= 95.0F; }, noteRoutine)) << "the starving colonist ate";
		walkUntil([] { return false; }, noteRoutine, 300);
		EXPECT_EQ(routineMealsAtTheBush.size(), 1U) << "the routine eater never went back for the bush";
		EXPECT_NE(foodSourceOf(routine), bushKey);
		EXPECT_NE(hungerOptionOf(routine, OptionStatus::Regrowing), nullptr) << "it waits for the bush to regrow";
	}

	// =============================================================================
	// Stored food: a hungry colonist eats from a storage container the colony knows or a loose pile it remembers,
	// nearest reachable first among every edible source. The pickup or withdraw puts one meal in its
	// pack, sized to take hunger to the eat's 95, and the chain goes on to eat it where he stands.
	// =============================================================================

	TEST_F(HungerWalkTest, AnEmptyPackEatsFromAKnownStorageContainer) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		const EntityID container = foodStorageContainer({4.0F, 0.0F}, 4, {colonist});

		decide(colonist);
		const Task& task = *getTask(colonist);
		ASSERT_TRUE(running(colonist, "human/fetch_food"));
		EXPECT_EQ(mealStorageOf(colonist), static_cast<uint64_t>(container));
		ASSERT_EQ(task.claims.size(), 1);
		EXPECT_EQ(task.claims[0].kind(), ClaimKind::SourceQuantity);
		EXPECT_TRUE(std::holds_alternative<EntityID>(task.claims[0].target()));
		EXPECT_EQ(task.claims[0].quantity(), 3U) << "one meal: three berries take hunger from 30 past 95";
		EXPECT_NE(task.reason.find("from storage"), std::string::npos) << task.reason;

		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_EQ(containerBerries(container), 1U);
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 0U) << "it took no more than the meal";
	}

	TEST_F(HungerWalkTest, AnEmptyPackEatsFromAKnownPile) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 5.0F);
		const EntityID pile = berryPile({4.0F, 0.0F}, 5, {colonist});

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/fetch_food"));
		EXPECT_EQ(mealItemOf(colonist), berryId);
		EXPECT_EQ(mealOf(colonist), 3U) << "three berries take hunger from 5 past 95";
		EXPECT_NE(getTask(colonist)->reason.find("from a pile"), std::string::npos) << getTask(colonist)->reason;

		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 2U);
	}

	// Food he carries is eaten first: with berries in his pack he fetches none from the pile he knows, and with no dining
	// table or chair known he eats where he stands, a berry each 2 game minutes until hunger reaches 95.
	TEST_F(HungerWalkTest, CarriedFoodIsEatenFirstWhereHeStands) {
		const glm::vec2 standing{0.0F, 0.0F};
		const EntityID	colonist = hungryColonist(standing, 30.0F);
		Inventory&		inventory = *world->getComponent<Inventory>(colonist);
		addItem(inventory, "Berry", 4);
		const EntityID pile = berryPile({4.0F, 0.0F}, 5, {colonist});

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		EXPECT_FALSE(running(colonist, "human/fetch_food")) << "he carries a meal";
		EXPECT_TRUE(getTask(colonist)->claims.empty()) << "nothing of the pile is claimed";
		EXPECT_NE(getTask(colonist)->reason.find("carried food"), std::string::npos) << getTask(colonist)->reason;

		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_EQ(inventory.getQuantity("Berry"), 1U) << "three berries take hunger from 30 past 95, and he stops there";
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 5U) << "the pile untouched";
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), standing), 0.5F) << "he ate where he stood";
	}

	// A meal whose pack runs dry short of 95 finishes once, with what it ate, and with no food known he does not start
	// another: one berry from 5 is 35, below seek, and the meal is over.
	TEST_F(HungerWalkTest, AMealWhosePackRunsDryFinishesOnce) {
		std::vector<ActionEvent> heard;
		actions->addActionObserver([&](const ActionEvent& event) {
			if (event.aboutDefinition == berryId) {
				heard.push_back(event);
			}
		});
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 5.0F);
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/eat_a_meal"));
		ASSERT_TRUE(walkUntil([&] { return !heard.empty() && heard.back().moment == ActionMoment::Finished; }));
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 0U);
		EXPECT_LT(hunger(colonist), 95.0F);
		EXPECT_GT(hunger(colonist), 30.0F) << "the one berry fed him";

		walkUntil([] { return false; }, 400);
		ASSERT_EQ(heard.size(), 2U) << "one meal, started and finished, and no other";
		EXPECT_EQ(heard[0].moment, ActionMoment::Started);
		EXPECT_EQ(heard[1].moment, ActionMoment::Finished);
		EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
	}

	// Every bush it knows is regrowing, so it waits on them; a storage container it knows then gains berries, and it
	// eats from the storage container instead of waiting out the regrowth.
	TEST_F(HungerWalkTest, AStorageContainerThatGainsFoodEndsTheWaitOnRegrowingBushes) {
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		rememberBush(colonist, bushPos);
		cut.push_back(kLanding + bushPos);
		const EntityID container = foodStorageContainer({-5.0F, 0.0F}, 0, {colonist});

		decide(colonist);
		ASSERT_NE(hungerOptionOf(colonist, OptionStatus::Regrowing), nullptr);
#ifdef DEVELOPMENT_BUILD
		ASSERT_TRUE(shippedChains.evaluator->waits(colonist)) << "it waits on the bush";
#endif

		addItem(*world->getComponent<Inventory>(container), "Berry", 4);
		storageChanged(*world);
		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_EQ(containerBerries(container), 1U) << "the meal of three berries from 30";
	}

	// One search over every kind, nearest reachable first: the bush, then (once it is cut) the storage container, then
	// (once the storage container is empty) the pile.
	TEST_F(HungerWalkTest, TheNearestReachableFoodWinsWhateverItsKind) {
		const glm::vec2 bushPos{3.0F, 0.0F};
		const glm::vec2 pilePos{-7.0F, 0.0F};
		const EntityID	colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		rememberBush(colonist, bushPos);
		const EntityID container = foodStorageContainer({0.0F, 5.0F}, 2, {colonist});
		berryPile(pilePos, 2, {colonist});

		decide(colonist);
		EXPECT_EQ(foodSourceOf(colonist), placeKey(kLanding + bushPos, bushId));
		EXPECT_EQ(mealItemOf(colonist), 0U);

		cut.push_back(kLanding + bushPos);
		decide(colonist);
		EXPECT_EQ(mealStorageOf(colonist), static_cast<uint64_t>(container));

		removeItem(*world->getComponent<Inventory>(container), "Berry", 2);
		storageChanged(*world);
		decide(colonist);
		EXPECT_EQ(mealStorageOf(colonist), 0U);
		EXPECT_EQ(mealItemOf(colonist), berryId);
		EXPECT_EQ(foodSourceOf(colonist), placeKey(kLanding + pilePos, berryId));
	}

	// Food preference (human/food_to_eat): quality weighs 4 and a metre -0.1, so Good stew (75) is worth 10 m more walk
	// than Normal berries (50). Stew at 12 m beats berries at 5 m (3 - 1.2 against 2 - 0.5); at 20 m it loses (3 - 2).
	// A gourmand weighs quality twice: stew at 20 m wins (6 - 2 against 4 - 0.5).
	TEST_F(HungerWalkTest, BetterFoodIsWorthAboutTenMetresMoreWalk) {
		assets::AssetDefinition stewDef;
		stewDef.defName = "MushroomStew";
		stewDef.label = "Mushroom stew";
		stewDef.capabilities.carryable = assets::CarryableCapability{1};
		stewDef.itemProperties = assets::ItemProperties{};
		stewDef.itemProperties->stackSize = 40;
		stewDef.itemProperties->massKg = 0.4F;
		stewDef.itemProperties->edible = assets::EdibleCapability{0.8F, 75.0F, true};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(stewDef));
		const uint32_t stewId = assets::AssetRegistry::Get().getDefNameId("MushroomStew");

		const glm::vec2 berriesAt{5.0F, 0.0F};
		const EntityID	near = hungryColonist({0.0F, 0.0F}, 30.0F);
		const EntityID	far = hungryColonist({0.0F, 40.0F}, 30.0F);
		const EntityID	gourmand = hungryColonist({0.0F, 80.0F}, 30.0F);
		world->addComponent<Traits>(gourmand, Traits{.ids = {"gourmand"}});
		const auto foodAround = [&](EntityID colonist, glm::vec2 at, float stewDistance) {
			berryPile(at + berriesAt, 2, {colonist});
			const EntityID stew = world->createEntity();
			const glm::vec2 stewAt = at + glm::vec2{-stewDistance, 0.0F};
			ecs::setPosition(*world, stew, kLanding + stewAt);
			makeLoosePile(*world, stew, stewId, kLanding + stewAt, 2);
			remember(colonist, stewAt, "MushroomStew", assets::CapabilityType::Carryable);
			return stewAt;
		};
		const glm::vec2 nearStew = foodAround(near, {0.0F, 0.0F}, 12.0F);
		foodAround(far, {0.0F, 40.0F}, 20.0F);
		const glm::vec2 gourmandStew = foodAround(gourmand, {0.0F, 80.0F}, 20.0F);

		decide(near);
		EXPECT_EQ(mealItemOf(near), stewId);
		EXPECT_EQ(foodSourceOf(near), placeKey(kLanding + nearStew, stewId));
		decide(far);
		EXPECT_EQ(mealItemOf(far), berryId);
		EXPECT_EQ(foodSourceOf(far), placeKey(kLanding + (glm::vec2{0.0F, 40.0F} + berriesAt), berryId));
		decide(gourmand);
		EXPECT_EQ(mealItemOf(gourmand), stewId);
		EXPECT_EQ(foodSourceOf(gourmand), placeKey(kLanding + gourmandStew, stewId));

		// The same trade between storage containers: stew 9.4 m off beats berries 1.4 m off (3 - 0.94 against 2 - 0.14).
		const EntityID stored = hungryColonist({0.0F, 120.0F}, 30.0F);
		foodStorageContainer({1.4F, 120.0F}, 4, {stored});
		const EntityID stewContainer = foodStorageContainer({-9.4F, 120.0F}, 0, {stored});
		addItem(*world->getComponent<Inventory>(stewContainer), "MushroomStew", 2);
		storageChanged(*world);
		decide(stored);
		EXPECT_EQ(mealStorageOf(stored), static_cast<uint64_t>(stewContainer));
		EXPECT_EQ(mealItemOf(stored), stewId);
		ASSERT_TRUE(walkUntil([&] { return hunger(stored) >= 95.0F; }));
		EXPECT_EQ(world->getComponent<Inventory>(stewContainer)->getQuantity("MushroomStew"), 1U) << "the stew is what he ate";
	}

	// A colonist walking to a bush to gather idly turns hungry beside a storage container and a pile: the bush it was
	// gathering from is not its meal, so the meal is the nearest food, not that bush.
	TEST_F(HungerWalkTest, TurningHungryOnTheWayToGatherEatsTheNearerFood) {
		const glm::vec2 pilePos{0.0F, 21.0F};
		const EntityID	containerEater = hungryColonist({0.0F, 0.0F}, 90.0F);
		const EntityID	pileEater = hungryColonist({0.0F, 20.0F}, 90.0F);
		rememberBush(containerEater, {10.0F, 0.0F});
		rememberBush(pileEater, {10.0F, 20.0F});
		const EntityID container = foodStorageContainer({-1.0F, 0.0F}, 10, {containerEater});
		berryPile(pilePos, 10, {pileEater});

		for (const EntityID colonist : {containerEater, pileEater}) {
			decide(colonist);
			ASSERT_TRUE(running(colonist, "human/gather_food"));
			ASSERT_EQ(mealOf(colonist), 0U) << "it is gathering, not eating";
		}

		world->getComponent<NeedsComponent>(containerEater)->get("hunger").value = 40.0F;
		decide(containerEater);
		EXPECT_EQ(mealStorageOf(containerEater), static_cast<uint64_t>(container)) << getTask(containerEater)->reason;

		world->getComponent<NeedsComponent>(pileEater)->get("hunger").value = 5.0F;
		decide(pileEater);
		EXPECT_EQ(foodSourceOf(pileEater), placeKey(kLanding + pilePos, berryId)) << getTask(pileEater)->reason;

		for (const EntityID colonist : {containerEater, pileEater}) {
			const uint64_t instanceId = getTask(colonist)->instanceId;
			const uint64_t storageId = mealStorageOf(colonist);
			const PlaceKey sourceKey = foodSourceOf(colonist);
			for (int pass = 0; pass < 2; ++pass) {
				decide(colonist);
				EXPECT_EQ(getTask(colonist)->instanceId, instanceId) << "the meal task is kept, not rebuilt";
				EXPECT_EQ(mealStorageOf(colonist), storageId) << "no flip-flop between targets";
				EXPECT_EQ(foodSourceOf(colonist), sourceKey) << "no flip-flop between targets";
			}
		}
	}

	// Not hungry, gathering toward a bush with a storage container nearer: stored food does not disturb the gather leg.
	TEST_F(HungerWalkTest, AColonistGatheringKeepsItsBushWithAStoredStorageContainerNearer) {
		const glm::vec2 bushPos{10.0F, 0.0F};
		const EntityID	colonist = hungryColonist({0.0F, 0.0F}, 90.0F);
		rememberBush(colonist, bushPos);
		foodStorageContainer({-1.0F, 0.0F}, 10, {colonist});

		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/gather_food"));
		ASSERT_EQ(mealOf(colonist), 0U) << "it is gathering, not eating";
		ASSERT_EQ(foodSourceOf(colonist), placeKey(kLanding + bushPos, bushId));
		const uint64_t instanceId = getTask(colonist)->instanceId;

		for (int pass = 0; pass < 2; ++pass) {
			decide(colonist);
			EXPECT_EQ(getTask(colonist)->instanceId, instanceId);
			EXPECT_EQ(mealStorageOf(colonist), 0U) << getTask(colonist)->reason;
			EXPECT_EQ(foodSourceOf(colonist), placeKey(kLanding + bushPos, bushId));
		}
	}

	// Gathering toward a bush, he is handed food on the way: his idle row's `carried_food < 1` no longer holds, so the
	// gather is a running chain no option names, and he yields it to a wander on the same rung.
	TEST_F(HungerWalkTest, AGathererWhoseRowNoLongerAppliesYieldsToAWander) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 90.0F);
		rememberBush(colonist, {10.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/gather_food"));
		const std::string* card = ai->idleCardOf(*getTask(colonist));
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Gathering food") << "the card is the running row's own";

		addItem(*world->getComponent<Inventory>(colonist), "Berry", 1);
		decide(colonist);
		EXPECT_FALSE(running(colonist, "human/gather_food")) << "the gather is not held once his pack has food";
		EXPECT_TRUE(running(colonist, "human/stroll"));
		EXPECT_EQ(gatherOptionOf(colonist), nullptr) << "the row is not offered while he carries food";
	}

	// One berry left in a storage container and two routinely hungry colonists: the first to claim it keeps it from the
	// other, who looks elsewhere. The second then turns critical: now it is the more urgent and the berry
	// is its meal. Only one of them eats it.
	TEST_F(HungerWalkTest, TheLastBerryInAStorageContainerGoesToTheMoreUrgentEater) {
		const EntityID first = hungryColonist({10.0F, 0.0F}, 30.0F);
		const EntityID second = hungryColonist({-10.0F, 0.0F}, 30.0F);
		const EntityID container = foodStorageContainer({0.0F, 0.0F}, 1, {first, second});

		decide(first);
		ASSERT_EQ(mealStorageOf(first), static_cast<uint64_t>(container));
		decide(second);
		EXPECT_FALSE(running(second, "human/fetch_food")) << "the berry is the first's meal";
		const EvaluatedOption* reserved = hungerOptionOf(second, OptionStatus::Reserved);
		ASSERT_NE(reserved, nullptr);
		EXPECT_EQ(reserved->reservedBy, first);

		world->getComponent<NeedsComponent>(second)->get("hunger").value = 5.0F;
		decide(second);
		ASSERT_EQ(mealStorageOf(second), static_cast<uint64_t>(container)) << "the critical eater outranks the routine one";

		ASSERT_TRUE(walkUntil([&] { return containerBerries(container) == 0; }));
		walkUntil([] { return false; }, 400);
		EXPECT_EQ(hunger(first), 30.0F) << "the routine eater gave the berry up";
		EXPECT_EQ(hunger(second), 35.0F) << "the critical one ate it";
	}

	// A hauler has claimed a pile of berries for a storage container; a starving colonist takes them anyway (a
	// work claim never holds food against a hungry colonist). The hauler arrives to nothing and its haul
	// ends.
	TEST_F(HungerWalkTest, AStarvingColonistTakesBerriesAHaulerClaimed) {
		const glm::vec2 storePos{0.0F, 12.0F};
		const EntityID	store = world->createEntity();
		ecs::setPosition(*world, store, kLanding + storePos);
		world->addComponent<Inventory>(store, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium});
		world->addComponent<StorageConfiguration>(store, std::move(config));
		GoalTask goal;
		goal.type = GoalType::Haul;
		goal.owner = GoalOwner::StorageGoalSystem;
		goal.destinationEntity = store;
		goal.destinationPosition = kLanding + storePos;
		goal.acceptedDefNameIds = {berryId};
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		const EntityID hauler = createColonist({9.0F, 0.0F});
		const EntityID starving = hungryColonist({0.0F, 0.0F}, 5.0F);
		const EntityID pile = berryPile({3.0F, 0.0F}, 2, {hauler, starving});

		decide(hauler);
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		decide(starving);
		ASSERT_TRUE(running(starving, "human/fetch_food"));
		EXPECT_EQ(mealOf(starving), 2U) << "the hauler's claim doesn't hold the berries";

		bool		haulEnded = false;
		const auto	noteHauler = [&] { haulEnded |= !running(hauler, "haul_from_pile"); };
		ASSERT_TRUE(walkUntil([&] { return hunger(starving) >= 50.0F && !world->getComponent<Action>(starving)->isActive(); }, noteHauler));
		walkUntil([&] { return haulEnded; }, noteHauler, 300);
		EXPECT_TRUE(haulEnded);
		EXPECT_FALSE(world->isAlive(pile) && world->getComponent<ResourceStack>(pile)->quantity > 0) << "the pile was eaten";
		EXPECT_EQ(world->getComponent<Inventory>(store)->getQuantity("Berry"), 0U);
		EXPECT_EQ(world->getComponent<Inventory>(hauler)->getQuantity("Berry"), 0U) << "the hauler came away with nothing";
	}

	// A pack with no room for a berry still eats: the colonist puts away what it carries that is not
	// food, then takes its meal.
	TEST_F(HungerWalkTest, AFullPackStillEatsStoredFood) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		auto&		   pack = *world->getComponent<Inventory>(colonist);
		pack.maxCapacity = 1;
		addItem(pack, "Stone", 3);
		const auto& registry = assets::AssetRegistry::Get();
		ASSERT_EQ(ecs::pickupUnitsThatFit(pack, registry, "Berry", ecs::carriedCargoMassKg(pack, registry)), 0U);
		berryPile({4.0F, 0.0F}, 3, {colonist});

		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Stone"), 0U) << "the stone was put away";
	}

	// Bushes are his only food and his pack has no room for a berry: the cut makes room as a pile or storage container
	// would, so he eats from the first bush instead of coming back to it while it stands ready.
	TEST_F(HungerWalkTest, AFullPackStillEatsFromABush) {
		const glm::vec2 bushPos{4.0F, 0.0F};
		const EntityID	colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		auto&			pack = *world->getComponent<Inventory>(colonist);
		pack.maxCapacity = 1;
		addItem(pack, "Stone", 3);
		rememberBush(colonist, bushPos);
		rememberBush(colonist, {-6.0F, 0.0F});

		decide(colonist);
		ASSERT_EQ(foodSourceOf(colonist), placeKey(kLanding + bushPos, bushId));
		EXPECT_GT(mealOf(colonist), 0U) << "a meal is sized whatever the pack holds";

		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_EQ(cut, std::vector<world::WorldPoint>{kLanding + bushPos}) << "one bush cut, once";
	}

	// Making room to eat frees what limits the pack and no more, and never costs a tool.
	class MakeRoomToEatTest : public HungerWalkTest {
	  protected:
		void SetUp() override {
			HungerWalkTest::SetUp();
			assets::AssetDefinition axe;
			axe.defName = "Axe";
			axe.label = "Axe";
			axe.handsRequired = 1;
			axe.category = assets::ItemCategory::Tool;
			axe.itemProperties = assets::ItemProperties{};
			axe.itemProperties->stackSize = 1;
			axe.itemProperties->massKg = 2.0F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
		}

		/// A suspended record on the colonist that carries the axe in his pack toward a craft that wants one.
		void recordCarryingTheAxe(EntityID colonist) {
			const glm::vec2 stationPos{0.0F, 30.0F};
			const EntityID	station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + stationPos);
			const uint64_t root = craftRoot(station, stationPos, "Axe", 1);
			const uint32_t axeId = assets::AssetRegistry::Get().getDefNameId("Axe");
			const uint64_t instance = GoalTaskRegistry::Get().allocateClaimSeq();
			SuspendedWork  record{.instanceId = instance, .claimSeq = instance, .rootGoalId = root, .itemDefNameId = axeId};
			ASSERT_TRUE(record.claims.push(Claim::inbound(static_cast<uint64_t>(station), axeId, 1)));
			ASSERT_TRUE(record.claims.push(Claim::inFlight(root, axeId, 1)));
			getTask(colonist)->load = {record};
		}

		ItemStack ownAxe(EntityID colonist) {
			ItemStack axe = stackOf(*world, "Axe");
			setOwner(*world, axe.uniqueItem, colonist);
			return axe;
		}

		Inventory& pack(EntityID colonist) { return *world->getComponent<Inventory>(colonist); }
		bool	   holdsAxe(EntityID colonist) {
			  const Inventory& inventory = pack(colonist);
			  return inventory.hasItem("Axe") || std::any_of(inventory.belt.begin(), inventory.belt.end(), [](const auto& slot) {
						 return slot.has_value() && slot->defName == "Axe";
					 }) || inventory.isHolding("Axe");
		}
	};

	// No slot for a berry: the stone's slot is freed, not the axe's.
	TEST_F(MakeRoomToEatTest, AFullPackGivesUpGoodsNotItsTool) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		pack(colonist).maxCapacity = 2;
		addItem(pack(colonist), "Stone", 3);
		addItem(*world, pack(colonist), "Axe", 1);
		berryPile({4.0F, 0.0F}, 3, {colonist});

		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_TRUE(pack(colonist).hasItem("Axe")) << "the axe stays packed";
		EXPECT_EQ(pack(colonist).getQuantity("Stone"), 0U);
	}

	// Every slot holds a tool: one moves to the belt, so the meal fits and the tool is kept.
	TEST_F(MakeRoomToEatTest, APackOfToolsMovesOneToTheBelt) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		pack(colonist).maxCapacity = 1;
		addItem(*world, pack(colonist), "Axe", 1);
		berryPile({4.0F, 0.0F}, 3, {colonist});

		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_TRUE(holdsAxe(colonist));
	}

	// Weight is the limit: one stone is enough to free for a meal of three berries, so the rest stay, and the axe,
	// which weighs nothing as cargo, is not touched.
	TEST_F(MakeRoomToEatTest, OverweightGivesUpJustEnoughForTheMeal) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		pack(colonist).carryCapacityKg = 5.0F;
		addItem(pack(colonist), "Stone", 10);
		addItem(*world, pack(colonist), "Axe", 1);
		const auto& registry = assets::AssetRegistry::Get();
		ASSERT_EQ(ecs::pickupUnitsThatFit(pack(colonist), registry, "Berry", ecs::carriedCargoMassKg(pack(colonist), registry)), 0U);
		const EntityID pile = berryPile({4.0F, 0.0F}, 4, {colonist});

		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }));
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 1U) << "a meal of three";
		EXPECT_EQ(pack(colonist).getQuantity("Stone"), 9U) << "one stone freed the weight three berries need";
		EXPECT_TRUE(pack(colonist).hasItem("Axe"));
	}

	// Goods under no claim go first: a critically hungry colonist carrying stones toward a craft keeps
	// them (its suspended record's cargo) and puts away the stick, though the stones are the last stack.
	TEST_F(MakeRoomToEatTest, ClaimedCargoGoesLast) {
		const glm::vec2 stationPos{0.0F, 30.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stone", 3);
		childGoal(GoalType::Haul, root, station, stationPos, stoneId);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		pack(colonist).maxCapacity = 2;
		addItem(pack(colonist), "Stick", 1);
		addItem(pack(colonist), "Stone", 3);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "carry_in"));
		const EntityID pile = berryPile({4.0F, 0.0F}, 4, {colonist});
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;

		ASSERT_TRUE(walkUntil([&] { return pack(colonist).hasItem("Berry"); }));
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 1U) << "a meal of three";
		EXPECT_EQ(pack(colonist).getQuantity("Stick"), 0U) << "the stick was under no claim";
		EXPECT_EQ(pack(colonist).getQuantity("Stone"), 3U) << "the stones the carry-in claims stay";
		ASSERT_TRUE(walkUntil([&] { return world->getComponent<Inventory>(station)->getQuantity("Stone") == 3U; }))
			<< "and are delivered once it has eaten";
	}

	// Every pack slot holds a tool and a suspended record carries the axe: the hammer, which no claim carries, is the
	// one that moves to the belt.
	TEST_F(MakeRoomToEatTest, AToolUnderNoClaimMovesBeforeOneARecordCarries) {
		assets::AssetDefinition hammer;
		hammer.defName = "Hammer";
		hammer.label = "Hammer";
		hammer.handsRequired = 1;
		hammer.category = assets::ItemCategory::Tool;
		hammer.itemProperties = assets::ItemProperties{};
		hammer.itemProperties->stackSize = 1;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(hammer));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		pack(colonist).maxCapacity = 2;
		addItem(*world, pack(colonist), "Hammer", 1);
		addItem(*world, pack(colonist), "Axe", 1);
		ASSERT_NO_FATAL_FAILURE(recordCarryingTheAxe(colonist));
		berryPile({4.0F, 0.0F}, 3, {colonist});
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;

		ASSERT_TRUE(walkUntil([&] { return pack(colonist).hasItem("Berry"); }));
		EXPECT_TRUE(pack(colonist).hasItem("Axe")) << "the axe its record carries stays in the pack";
		ASSERT_TRUE(pack(colonist).belt[0].has_value());
		EXPECT_EQ(pack(colonist).belt[0]->defName, "Hammer");
	}

	// The only tool in the pack is the one a suspended record carries: it moves to a free hand, where carried goods
	// are counted, and not to the belt, so the record keeps it.
	TEST_F(MakeRoomToEatTest, AToolARecordCarriesMovesToAHandNotTheBelt) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		pack(colonist).maxCapacity = 1;
		addItem(*world, pack(colonist), "Axe", 1);
		ASSERT_NO_FATAL_FAILURE(recordCarryingTheAxe(colonist));
		berryPile({4.0F, 0.0F}, 3, {colonist});
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;

		ASSERT_TRUE(walkUntil([&] { return pack(colonist).hasItem("Berry"); }));
		EXPECT_TRUE(pack(colonist).isHolding("Axe"));
		EXPECT_FALSE(pack(colonist).belt[0].has_value());
		const Task& task = *getTask(colonist);
		ASSERT_EQ(task.load.size(), 1U);
		EXPECT_EQ(cargoOnClaims(task.load[0].claims, task.load[0].rootGoalId, task.load[0].itemDefNameId), 1U);
	}

	// Both hands hold tools and the only tool in the pack is the one a suspended record carries: with no hand free it is set
	// down, and he eats. Eating comes before the delivery, and the axe on his belt would pass for his own.
	TEST_F(MakeRoomToEatTest, WithNoHandFreeAToolARecordCarriesIsSetDownAndHeEats) {
		assets::AssetDefinition hammer;
		hammer.defName = "Hammer";
		hammer.label = "Hammer";
		hammer.handsRequired = 1;
		hammer.category = assets::ItemCategory::Tool;
		hammer.itemProperties = assets::ItemProperties{};
		hammer.itemProperties->stackSize = 1;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(hammer));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		pack(colonist).maxCapacity = 1;
		addItem(*world, pack(colonist), "Axe", 1);
		pack(colonist).leftHand = stackOf(*world, "Hammer");
		pack(colonist).rightHand = stackOf(*world, "Hammer");
		ASSERT_TRUE(stowToBelt(*world, pack(colonist), "Hammer"));
		ASSERT_NO_FATAL_FAILURE(recordCarryingTheAxe(colonist));
		berryPile({4.0F, 0.0F}, 3, {colonist});
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;

		std::vector<std::string> setDown;
		actions->setDropResourceCallback(countedDrops([&](const std::string& item, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			setDown.insert(setDown.end(), quantity, item);
		}));
		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; })) << "he eats";
		EXPECT_FALSE(holdsAxe(colonist));
		EXPECT_EQ(setDown, std::vector<std::string>{"Axe"});
		EXPECT_TRUE(getTask(colonist)->load.empty()) << "the station wants one again";
	}

	// The same with an axe of his own behind the one his record carries: his own stays, and the goods are set down.
	TEST_F(MakeRoomToEatTest, HisOwnAxeBehindTheOneARecordCarriesStays) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		pack(colonist).maxCapacity = 2;
		addItem(*world, pack(colonist), "Axe", 2);
		const EntityID cargo = pack(colonist).items[0].uniqueItem;
		const EntityID his = pack(colonist).items[1].uniqueItem;
		setOwner(*world, his, colonist);
		for (std::optional<ItemStack>& slot : pack(colonist).belt) {
			slot = ownAxe(colonist);
		}
		pack(colonist).leftHand = ownAxe(colonist);
		pack(colonist).rightHand = ownAxe(colonist);
		ASSERT_NO_FATAL_FAILURE(recordCarryingTheAxe(colonist));

		makeRoomToEat(*world, pack(colonist), *getTask(colonist), "Berry", 3, kLanding, [&](Goods goods, world::WorldPoint, world::WorldPoint) {
			EXPECT_EQ(goods.uniqueItems().front(), cargo);
			spend(*world, std::move(goods));
		});
		EXPECT_FALSE(holdsItem(pack(colonist), cargo));
		EXPECT_TRUE(holdsItem(pack(colonist), his));
	}

	// Turning critical on the way to a pile, he keeps the same task but its meal grows to what the
	// critical hunger needs, and the share of the pile it claims grows with it.
	TEST_F(HungerWalkTest, AMealGrowsWhenHungerTurnsCriticalOnTheWay) {
		const EntityID	colonist = hungryColonist({0.0F, 0.0F}, 45.0F);
		const glm::vec2 pilePos{8.0F, 0.0F};
		berryPile(pilePos, 5, {colonist});
		decide(colonist);
		ASSERT_EQ(mealOf(colonist), 2U) << "two berries take hunger from 45 past 95";
		const uint64_t instance = getTask(colonist)->instanceId;

		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		decide(colonist);
		ASSERT_EQ(getTask(colonist)->instanceId, instance) << "the same meal, kept";
		EXPECT_EQ(getTask(colonist)->priorityTier, rungNamed("critical_need"));
		EXPECT_EQ(mealOf(colonist), 3U) << "three berries take hunger from 5 past 95";
		EXPECT_EQ(ai->claimIndex().sourceClaimed(ClaimTarget::worldKey(placeKey(kLanding + pilePos, berryId)), berryId, {}), 3U);
	}

	// A critically hungry colonist whose only food is regrowing goes on with the work he has, deciding on
	// the re-decide interval rather than every frame, and doesn't freeze: food that turns up in a storage container is
	// his meal within one interval. (With no work he wanders, and a walking wander looks every half second of play.)
	TEST_F(HungerWalkTest, ACriticalColonistWithNoFoodDecidesOnTheInterval) {
		const glm::vec2 bushPos{3.0F, 0.0F};
		const EntityID	colonist = hungryColonist({0.0F, 0.0F}, 5.0F);
		rememberBush(colonist, bushPos);
		cut.push_back(kLanding + bushPos);
		const EntityID container = foodStorageContainer({-5.0F, 0.0F}, 0, {colonist});
		const glm::vec2 stationPos{0.0F, 6.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		childGoal(GoalType::Harvest, craftRoot(station, stationPos, "Stick", 20), station, stationPos, stickId);
		remember(colonist, {40.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable); // far: he is still walking at the end

		constexpr float kFrame = 0.02F;
		constexpr int	kFramesPerInterval = static_cast<int>(0.5F / kFrame) + 2; // kReEvalInterval of frames, the deciding frame, and float rounding
		world->update(kFrame);
		ASSERT_NE(hungerOptionOf(colonist, OptionStatus::Regrowing), nullptr) << "he waits on the bush";
		ASSERT_TRUE(running(colonist, "cut_and_carry_in")) << "and works meanwhile";

		const auto* trace = world->getComponent<DecisionTrace>(colonist);
		auto		lastDecision = trace->evaluatedAt;
		int			decisions = 0;
		for (int frame = 0; frame < 150; ++frame) { // 3 s
			world->update(kFrame);
			if (trace->evaluatedAt != lastDecision) {
				lastDecision = trace->evaluatedAt;
				++decisions;
			}
		}
		ASSERT_LT(hunger(colonist), 10.0F) << "still critical";
		ASSERT_EQ(getTask(colonist)->state, TaskState::Moving) << "still on his way to the cut";
		EXPECT_GE(decisions, 5) << "he never freezes";
		EXPECT_LE(decisions, 7) << "about one decision per 0.5 s interval over 3 s, not one per frame";

		addItem(*world->getComponent<Inventory>(container), "Berry", 2);
		storageChanged(*world);
		int framesToChoose = 0;
		while (framesToChoose < 10 * kFramesPerInterval && mealStorageOf(colonist) != static_cast<uint64_t>(container)) {
			world->update(kFrame);
			++framesToChoose;
		}
		EXPECT_LE(framesToChoose, kFramesPerInterval) << "the storage container's food is his meal within one interval";
		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 50.0F && !world->getComponent<Action>(colonist)->isActive(); }));
	}

	// A storage container holding two kinds of food hands out the same one whatever the platform's heap order: ties
	// between items in one storage container (which share its key) go to the lower item id.
	TEST_F(HungerWalkTest, AStorageContainerWithTwoFoodsHandsOutTheLowerItemId) {
		registerItem("Nut", 1, 0.1F, 1, /*edible=*/true);
		const uint32_t nutId = assets::AssetRegistry::Get().getDefNameId("Nut");
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		const EntityID container = foodStorageContainer({4.0F, 0.0F}, 2, {colonist});
		addItem(*world->getComponent<Inventory>(container), "Nut", 2);
		storageChanged(*world);

		decide(colonist);
		ASSERT_EQ(mealStorageOf(colonist), static_cast<uint64_t>(container));
		EXPECT_EQ(mealItemOf(colonist), std::min(berryId, nutId));
	}

	// A storage container with no appearance has no world key, so no colonist knows it, and it is never a food source.
	TEST_F(HungerWalkTest, AStorageContainerWithNoAppearanceIsNoFoodSource) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		const EntityID container = foodStorageContainer({4.0F, 0.0F}, 2, {colonist});
		world->removeComponent<Appearance>(container);

		decide(colonist);
		EXPECT_FALSE(running(colonist, "human/fetch_food"));
		EXPECT_NE(hungerOptionOf(colonist, OptionStatus::NoSource), nullptr);
	}

	// The storage container he walks to is packaged to be moved before he gets there: he decides again, eats from the
	// pile he also knows, and never goes back to the storage container.
	TEST_F(HungerWalkTest, AStorageContainerPackagedOnTheWaySendsHimToOtherFood) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		const EntityID container = foodStorageContainer({8.0F, 0.0F}, 3, {colonist});
		const EntityID pile = berryPile({-12.0F, 0.0F}, 4, {colonist});
		decide(colonist);
		ASSERT_EQ(mealStorageOf(colonist), static_cast<uint64_t>(container));
		world->addComponent<Packaged>(container, Packaged{});

		std::vector<uint64_t> containerTasks;
		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }, [&] {
			const Task& task = *getTask(colonist);
			if (task.isActive() && mealStorageOf(colonist) == static_cast<uint64_t>(container) &&
				std::find(containerTasks.begin(), containerTasks.end(), task.instanceId) == containerTasks.end()) {
				containerTasks.push_back(task.instanceId);
			}
		}));
		EXPECT_EQ(containerBerries(container), 3U);
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 1U) << "he ate a meal of three from the pile";
		EXPECT_EQ(containerTasks.size(), 1U) << "no second trip to the packaged storage container";
	}

	// The last berry in the storage container he walks to is taken by a more urgent eater before he gets there: he
	// decides again and eats from the pile, and never loops on the empty storage container.
	TEST_F(HungerWalkTest, AStorageContainerEmptiedByAnotherEaterSendsHimToOtherFood) {
		const EntityID colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		const EntityID starving = hungryColonist({9.0F, 0.0F}, 5.0F);
		const EntityID container = foodStorageContainer({8.0F, 0.0F}, 1, {colonist, starving});
		const EntityID pile = berryPile({-12.0F, 0.0F}, 4, {colonist});
		decide(colonist);
		ASSERT_EQ(mealStorageOf(colonist), static_cast<uint64_t>(container));
		decide(starving);
		ASSERT_EQ(mealStorageOf(starving), static_cast<uint64_t>(container)) << "the more urgent eater outranks him";

		std::vector<uint64_t> containerTasks;
		const auto			  noteContainerTrip = [&] {
			const Task& task = *getTask(colonist);
			if (task.isActive() && mealStorageOf(colonist) == static_cast<uint64_t>(container) &&
				std::find(containerTasks.begin(), containerTasks.end(), task.instanceId) == containerTasks.end()) {
				containerTasks.push_back(task.instanceId);
			}
		};
		// His trip to the storage container as he set out, before the walk's first frame finds its berry taken.
		noteContainerTrip();
		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }, noteContainerTrip));
		EXPECT_EQ(containerBerries(container), 0U);
		EXPECT_GT(hunger(starving), 5.0F) << "the starving one ate the berry";
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 1U) << "he ate a meal of three from the pile";
		EXPECT_EQ(containerTasks.size(), 1U) << "no second trip to the empty storage container";
	}

	// A pile he remembers was taken since he saw it. He goes to look (nobody else claims it), forgets it
	// when he finds nothing, and eats from a bush instead.
	TEST_F(HungerWalkTest, AGonePileIsForgottenAndOtherFoodFound) {
		const glm::vec2 pilePos{3.0F, 0.0F};
		const glm::vec2 bushPos{-6.0F, 0.0F};
		const EntityID	colonist = hungryColonist({0.0F, 0.0F}, 30.0F);
		const EntityID	pile = berryPile(pilePos, 2, {colonist});
		destroyWorldEntity(*world, pile);
		rememberBush(colonist, bushPos);
		const PlaceKey pileKey = placeKey(kLanding + pilePos, berryId);
		decide(colonist);
		ASSERT_EQ(foodSourceOf(colonist), pileKey) << "a stale pile is still worth a look";

		std::vector<uint64_t> pileTasks;
		ASSERT_TRUE(walkUntil([&] { return hunger(colonist) >= 95.0F; }, [&] {
			const Task& task = *getTask(colonist);
			if (task.isActive() && foodSourceOf(colonist) == pileKey && std::find(pileTasks.begin(), pileTasks.end(), task.instanceId) == pileTasks.end()) {
				pileTasks.push_back(task.instanceId);
			}
		}));
		EXPECT_EQ(world->getComponent<Memory>(colonist)->getWorldEntity(pileKey), nullptr) << "he forgot the pile";
		EXPECT_EQ(cut, std::vector<world::WorldPoint>{kLanding + bushPos}) << "and ate from the bush";
		EXPECT_EQ(pileTasks.size(), 1U) << "one look, no loop";
	}

	// Gathering food is idle work and makes no room: with a pack that has none for a berry, it is not
	// offered, so he never walks to a bush he would cut nothing from.
	TEST_F(HungerWalkTest, GatheringFoodNeedsRoomForTheYield) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		auto&		   pack = *world->getComponent<Inventory>(colonist);
		pack.maxCapacity = 1;
		addItem(pack, "Stone", 3);
		rememberBush(colonist, {4.0F, 0.0F});

		decide(colonist);
		EXPECT_FALSE(running(colonist, "human/gather_food"));
		const EvaluatedOption* gather = optionOf(colonist, OptionStatus::NoRoom);
		ASSERT_NE(gather, nullptr);
		EXPECT_EQ(gather, gatherOptionOf(colonist));
		EXPECT_EQ(describeOption(*world, *gather), "Gathering food (no room to carry it)") << "the row's own text for no room";
	}

	// The same race decided at the pile: the starving colonist lifts the berries before the hauler gets
	// there, and the hauler's pickup collects nothing, which ends its haul instead of walking an empty
	// pack to the storage container.
	TEST_F(HungerWalkTest, AHaulerArrivingAfterAHungryColonistAteEndsItsHaul) {
		const glm::vec2 storePos{0.0F, 12.0F};
		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	store = world->createEntity();
		ecs::setPosition(*world, store, kLanding + storePos);
		world->addComponent<Inventory>(store, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium});
		world->addComponent<StorageConfiguration>(store, std::move(config));
		GoalTask goal;
		goal.type = GoalType::Haul;
		goal.owner = GoalOwner::StorageGoalSystem;
		goal.destinationEntity = store;
		goal.destinationPosition = kLanding + storePos;
		goal.acceptedDefNameIds = {berryId};
		GoalTaskRegistry::Get().createGoal(std::move(goal));

		const EntityID hauler = createColonist({9.0F, 0.0F});
		const EntityID starving = hungryColonist({0.0F, 0.0F}, 5.0F);
		berryPile(pilePos, 2, {hauler, starving});
		decide(hauler);
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		decide(starving);
		ASSERT_EQ(mealOf(starving), 2U);

		act(starving, pilePos);
		EXPECT_EQ(world->getComponent<Inventory>(starving)->getQuantity("Berry"), 0U) << "he took both and ate them where he stood";
		EXPECT_GT(hunger(starving), 60.0F) << "two berries from 5";
		act(hauler, pilePos);
		EXPECT_FALSE(getTask(hauler)->isActive()) << "the haul ends at an empty pile";
		EXPECT_EQ(world->getComponent<Inventory>(hauler)->getQuantity("Berry"), 0U);
	}

	// =============================================================================
	// Sleep releases the hold: a colonist that falls asleep carrying goods for a root keeps them as its
	// suspended record, but while it sleeps the record holds no in-flight or inbound, so another colonist
	// is offered the fetch. Awake, the record is adopted if the root still wants the goods, and discarded
	// otherwise.
	// =============================================================================

	class SleepReleaseTest : public ChainClaimsTest {
	  protected:
		void SetUp() override {
			ChainClaimsTest::SetUp();
			station = world->createEntity();
			ecs::setPosition(*world, station, kLanding + stationPos);
			root = craftRoot(station, stationPos, "Stone", 3);
			childGoal(GoalType::Haul, root, station, stationPos, stoneId);
			sleeper = createColonist({0.0F, 0.0F});
			makeHuman(sleeper);
			addItem(*world->getComponent<Inventory>(sleeper), "Stone", 3);
		}

		/// The sleeper takes the carry-in, then falls asleep with the stones.
		void carryThenSleep() {
			decide(sleeper);
			ASSERT_TRUE(running(sleeper, "carry_in"));
			carryIn = getTask(sleeper)->instanceId;
			world->getComponent<NeedsComponent>(sleeper)->get("energy").value = 5.0F;
			decide(sleeper);
			ASSERT_TRUE(running(sleeper, "human/sleep"));
			ASSERT_EQ(getTask(sleeper)->load.size(), 1U);
			ASSERT_EQ(getTask(sleeper)->load[0].instanceId, carryIn);
		}

		/// The sleep ends as ActionSystem ends it, and the colonist decides awake.
		void wake() {
			getTask(sleeper)->clear();
			world->getComponent<NeedsComponent>(sleeper)->get("energy").value = 100.0F;
			decide(sleeper);
		}

		const glm::vec2 stationPos{0.0F, 6.0F};
		EntityID		station = kInvalidEntity;
		EntityID		sleeper = kInvalidEntity;
		uint64_t		root = 0;
		uint64_t		carryIn = 0;
	};

	// Bound for a bed metres off, the carrier holds nothing on his walk: another colonist is offered the goods then.
	TEST_F(SleepReleaseTest, AnotherColonistIsOfferedWhatACarrierWalkingToHisBedCarries) {
		assets::AssetDefinition bed;
		bed.defName = "Bed";
		bed.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bed));
		remember(sleeper, {8.0F, 0.0F}, "Bed", assets::CapabilityType::Sleepable);
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "carry_in"));
		world->getComponent<NeedsComponent>(sleeper)->get("energy").value = 5.0F;
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "human/sleep"));
		ASSERT_EQ(getTask(sleeper)->state, TaskState::Moving) << "walking to the bed";
		ASSERT_EQ(getTask(sleeper)->load.size(), 1U);
		EXPECT_EQ(indexedClaimsOf(sleeper), 1U) << "bound for sleep, he holds his bed and his record holds nothing";
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 0U);

		const EntityID other = createColonist({0.5F, 0.0F});
		remember(other, {3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		decide(other);
		ASSERT_TRUE(running(other, "haul_from_pile"));
		EXPECT_EQ(getTask(other)->chain.goal.quantity, 3U) << "the whole need is offered while he walks";
		EXPECT_EQ(getTask(sleeper)->state, TaskState::Moving) << "still on his walk";
	}

	TEST_F(SleepReleaseTest, AnotherColonistIsOfferedWhatASleeperCarries) {
		carryThenSleep();
		EXPECT_EQ(indexedClaimsOf(sleeper), 0U) << "asleep, its record holds nothing";
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 0U);

		const glm::vec2 pilePos{3.0F, 0.0F};
		const EntityID	other = createColonist({0.5F, 0.0F});
		remember(other, pilePos, "Stone", assets::CapabilityType::Carryable);
		decide(other);
		ASSERT_TRUE(running(other, "haul_from_pile"));
		EXPECT_EQ(getTask(other)->chain.goal.quantity, 3U) << "the whole need is offered";

		// Awake, the need is covered by the other's fetch: no carry-in is offered and the record goes.
		uint32_t setDown = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { setDown += quantity; }));
		wake();
		EXPECT_TRUE(getTask(sleeper)->load.empty());
		EXPECT_NE(getTask(sleeper)->instanceId, carryIn);
		decide(sleeper);
		EXPECT_EQ(world->getComponent<Inventory>(sleeper)->getQuantity("Stone"), 0U);
		EXPECT_EQ(setDown, 3U) << "nothing else takes it";
	}

	TEST_F(SleepReleaseTest, AWokenColonistDeliversWhatIsStillWanted) {
		carryThenSleep();
		wake();
		ASSERT_TRUE(running(sleeper, "carry_in"));
		EXPECT_EQ(getTask(sleeper)->instanceId, carryIn) << "the carry-in adopted the record";
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 3U);
	}

	// Asleep, he has put down what filled both arms: the packaged thing stands where the world says, his placement of it
	// is open to anyone, and awake he picks it up from there.
	TEST_F(SleepReleaseTest, FurnitureIsSetDownToSleepAndItsPlacementGoesOn) {
		registerItem("Shelf", 2, 12.0F);
		const glm::vec2 itemPos{3.0F, 0.0F};
		const glm::vec2 stoodAt{5.0F, 1.0F};
		const glm::vec2 clearOfHim{6.5F, 1.0F};
		actions->setSetDownSpotCallback([&](world::WorldPoint at) {
			EXPECT_TRUE(isNear(at, stoodAt));
			return kLanding + clearOfHim;
		});
		const EntityID shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + itemPos);
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		makeHuman(colonist);
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		act(colonist, itemPos);
		auto& inventory = *world->getComponent<Inventory>(colonist);
		ASSERT_EQ(inventory.carryingPackagedEntity, static_cast<uint64_t>(shelf));

		ecs::setPosition(*world, colonist, kLanding + stoodAt);
		world->getComponent<NeedsComponent>(colonist)->get("energy").value = 0.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "human/sleep"));
		act(colonist, stoodAt);
		ASSERT_TRUE(world->getComponent<Action>(colonist)->asleep());
		EXPECT_FALSE(inventory.carryingPackagedEntity.has_value());
		EXPECT_FALSE(inventory.leftHand.has_value());
		EXPECT_FALSE(inventory.rightHand.has_value());
		EXPECT_FALSE(world->getComponent<Packaged>(shelf)->beingCarried);
		EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(shelf)->point, clearOfHim));
		EXPECT_TRUE(world->getComponent<Packaged>(shelf)->targetPosition.has_value()) << "where the player wants it";

		world->getComponent<Action>(colonist)->clear();
		getTask(colonist)->clear();
		world->getComponent<NeedsComponent>(colonist)->get("energy").value = 100.0F;
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		EXPECT_TRUE(isNear(getTask(colonist)->chain.target.position, clearOfHim)) << "picked up where it was set down";
	}

	TEST_F(SleepReleaseTest, AnArmfulIsPutDownToSleepAndItsRecordGoes) {
		childGoal(GoalType::Haul, craftRoot(station, stationPos, "Wood", 4), station, stationPos, woodId);
		uint32_t dropped = 0;
		actions->setDropResourceCallback(countedDrops([&](const std::string& item, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			EXPECT_EQ(item, "Wood");
			dropped += quantity;
		}));
		const EntityID carrier = createColonist({0.0F, 0.0F});
		makeHuman(carrier);
		auto& inventory = *world->getComponent<Inventory>(carrier);
		ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 4), 4U);
		decide(carrier);
		ASSERT_TRUE(running(carrier, "carry_in"));
		world->getComponent<NeedsComponent>(carrier)->get("energy").value = 5.0F;
		decide(carrier);
		ASSERT_TRUE(running(carrier, "human/sleep"));
		ASSERT_EQ(getTask(carrier)->load.size(), 1U);
		act(carrier, {0.0F, 0.0F});
		ASSERT_TRUE(world->getComponent<Action>(carrier)->asleep());
		EXPECT_EQ(dropped, 4U);
		EXPECT_EQ(inventory.getQuantity("Wood"), 0U);
		EXPECT_TRUE(getTask(carrier)->load.empty()) << "nothing is left of his delivery to go on with";
	}

	// Critically thirsty with no water he knows, he sets down what fills both his arms as he sets out to look: an armful
	// where he stands, whether or not he was on his way with it, and a packaged thing where the world says, its placement
	// open to anyone.
	TEST_F(SleepReleaseTest, WhatFillsBothArmsIsSetDownToSearchForWater) {
		childGoal(GoalType::Haul, craftRoot(station, stationPos, "Wood", 4), station, stationPos, woodId);
		uint32_t dropped = 0;
		ai->setDropResourceCallback(countedDrops([&](const std::string& item, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			EXPECT_EQ(item, "Wood");
			dropped += quantity;
		}));
		const EntityID carrier = createColonist({0.0F, 0.0F});
		auto&		   inventory = *world->getComponent<Inventory>(carrier);
		ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 4), 4U);
		decide(carrier);
		ASSERT_TRUE(running(carrier, "carry_in"));
		world->getComponent<NeedsComponent>(carrier)->get("thirst").value = 5.0F;
		decide(carrier);
		ASSERT_TRUE(running(carrier, "common/wander"));
		EXPECT_EQ(dropped, 4U);
		EXPECT_EQ(inventory.getQuantity("Wood"), 0U);
		EXPECT_TRUE(getTask(carrier)->load.empty()) << "nothing is left of his delivery to go on with";

		ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 4), 4U);
		getTask(carrier)->clear();
		decide(carrier);
		ASSERT_TRUE(running(carrier, "common/wander"));
		EXPECT_EQ(dropped, 8U);

		registerItem("Shelf", 2, 12.0F);
		const glm::vec2 itemPos{3.0F, 0.0F};
		const EntityID	shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + itemPos);
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = fromLanding(8.0F, 0.0F)});
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "place_packaged"));
		act(sleeper, itemPos);
		ASSERT_EQ(world->getComponent<Inventory>(sleeper)->carryingPackagedEntity, static_cast<uint64_t>(shelf));
		world->getComponent<NeedsComponent>(sleeper)->get("thirst").value = 5.0F;
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "common/wander"));
		EXPECT_FALSE(world->getComponent<Inventory>(sleeper)->carryingPackagedEntity.has_value());
		EXPECT_FALSE(world->getComponent<Packaged>(shelf)->beingCarried);
		EXPECT_TRUE(world->getComponent<Packaged>(shelf)->targetPosition.has_value()) << "where the player wants it";
	}

	// A carcass he set down to sleep is the same carcass where it lies.
	TEST_F(SleepReleaseTest, AUniqueItemPutDownToSleepIsStillItself) {
		assets::AssetDefinition carcass;
		carcass.defName = "Carcass";
		carcass.handsRequired = 2;
		carcass.itemProperties = assets::ItemProperties{};
		carcass.itemProperties->stackSize = 1;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(carcass));
		std::vector<EntityID> down;
		actions->setDropResourceCallback([&](Goods goods, world::WorldPoint, world::WorldPoint) {
			down.insert(down.end(), goods.uniqueItems().begin(), goods.uniqueItems().end());
			EXPECT_TRUE(uniqueItemFaults(*world, goods.uniqueItems()).empty());
			spend(*world, std::move(goods));
		});
		auto& inventory = *world->getComponent<Inventory>(sleeper);
		ASSERT_TRUE(pickUp(*world, inventory, "Carcass", 2));
		const EntityID held = inventory.leftHand->uniqueItem;
		world->getComponent<NeedsComponent>(sleeper)->get("energy").value = 5.0F;
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "human/sleep"));
		act(sleeper, {0.0F, 0.0F});
		ASSERT_TRUE(world->getComponent<Action>(sleeper)->asleep());
		EXPECT_EQ(down, std::vector<EntityID>{held});
		EXPECT_FALSE(inventory.leftHand.has_value() || inventory.rightHand.has_value());
	}

	TEST_F(SleepReleaseTest, WhatOneHandHoldsStaysWithTheSleeper) {
		actions->setDropResourceCallback(countedDrops([](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) { ADD_FAILURE(); }));
		carryThenSleep();
		act(sleeper, {0.0F, 0.0F});
		ASSERT_TRUE(world->getComponent<Action>(sleeper)->asleep());
		EXPECT_EQ(world->getComponent<Inventory>(sleeper)->getQuantity("Stone"), 3U);
		EXPECT_EQ(getTask(sleeper)->load.size(), 1U);
	}

	// A need other than sleep keeps the record holding, as before.
	TEST_F(SleepReleaseTest, ARecordKeptByEatingStillHolds) {
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "carry_in"));
		addItem(*world->getComponent<Inventory>(sleeper), "Berry", 1);
		world->getComponent<NeedsComponent>(sleeper)->get("hunger").value = 5.0F;
		decide(sleeper);
		ASSERT_TRUE(running(sleeper, "human/eat_a_meal"));
		ASSERT_EQ(getTask(sleeper)->load.size(), 1U);
		EXPECT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 3U);
	}

	// The failed-route rule (ClaimIndex::addCurrent) on routes a NavigationSystem plans over real ground,
	// where the tests above set the nav state by hand.
	class ClaimsOnRealRoutesTest : public ChainClaimsTest {
	  protected:
		EmptyPlacement emptyPlacement;

		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			const std::filesystem::path root = test_support::repoRoot();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((root / "assets" / "config" / "construction").string()));
			ChainClaimsTest::SetUp();
			nav = &world->registerSystem<NavigationSystem>();
			nav->setGround(ecs::testing::openLand());
			nav->setPlacementData(&emptyPlacement.executor);
			nav->setConstructionWorld(&construction);
			ai->setNavigationSystem(nav);
			world->registerSystem<MovementSystem>();
			world->registerSystem<PhysicsSystem>();
		}

		void TearDown() override {
			ChainClaimsTest::TearDown();
			assets::ConstructionRegistry::Get().clear();
		}

		size_t carried(EntityID colonist, const char* item) {
			return ecs::availableQuantity(*world->getComponent<Inventory>(colonist), item);
		}

		bool delivering(EntityID colonist, EntityID destination) {
			const Task& task = *getTask(colonist);
			return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.destination.entity() == destination;
		}

		// A hauler at (-7, 0) who knows a pile of `count` `item` at (-6, 0); runs until he has lifted all of
		// it and is walking it to `destination`.
		EntityID haulerWalking(EntityID destination, uint32_t item, uint32_t count) {
			const glm::vec2 pilePos{-6.0F, 0.0F};
			const EntityID	pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + pilePos);
			const std::string name = assets::AssetRegistry::Get().getDefName(item);
			makeLoosePile(*world, pile, item, kLanding + pilePos, count);
			const EntityID hauler = createColonist({-7.0F, 0.0F});
			remember(hauler, pilePos, name, assets::CapabilityType::Carryable);
			nav->finishPendingBuilds();
			EXPECT_TRUE(nav->hasMesh()) << "the hauler meshed nothing";
			for (int tick = 0; tick < 200 && carried(hauler, name.c_str()) < count; ++tick) {
				world->update(kTick);
			}
			EXPECT_EQ(carried(hauler, name.c_str()), count) << "he never lifted the pile";
			EXPECT_TRUE(delivering(hauler, destination));
			EXPECT_TRUE(running(hauler, "haul_from_pile"));
			const ChainProgress& chain = getTask(hauler)->chain;
			EXPECT_EQ(chain.depth, 1U) << "the pickup is done";
			EXPECT_EQ(chain.frames[0].step, 1U) << "walking to the destination";
			EXPECT_EQ(getTask(hauler)->navState, NavState::Traveling);
			return hauler;
		}

		// Runs until the walled-off hauler's route to `destination` fails and he decides again. While his
		// failed task stands he holds Inbound and InFlight for his cargo and nothing else, and it stands for
		// at most one update: his next decision lets the delivery go.
		void runUntilHeLetsTheDeliveryGo(EntityID hauler, EntityID destination, uint32_t item) {
			int failedUpdates = 0;
			for (int tick = 0; tick < 100 && delivering(hauler, destination); ++tick) {
				world->update(kTick);
				if (!delivering(hauler, destination) || getTask(hauler)->navState != NavState::CantFindWayTo) {
					continue;
				}
				++failedUpdates;
				ai->claimIndex().forEachClaim([&](const Claim& claim, const ClaimHolder& holder) {
					if (holder.colonist == hauler) {
						EXPECT_TRUE(claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight);
						EXPECT_EQ(claim.itemDefNameId(), item);
					}
				});
			}
			ASSERT_FALSE(delivering(hauler, destination)) << "the route through the known walls never failed";
			EXPECT_LE(failedUpdates, 1) << "the failed delivery outlived his next decision";
		}

		static constexpr float kTick = 0.1F;
		// Taking a wall down moves the mesh's connectivity epoch, not his belief, so his no-known-way
		// verdict stands until it is kVerdictMinTicks AI updates old; then 30 s to walk round and deliver.
		static constexpr int			kTicksForTheWayToOpen = static_cast<int>(SourceReachMemo::kVerdictMinTicks) + 300;
		construction::ConstructionWorld construction;
		NavigationSystem*				nav = nullptr;
	};

	// A hauler past his pickup is walled off from the station mid-walk by walls he knows. His next decision
	// lets the delivery go: it is not offered while he believes he cannot reach the station, his claims
	// toward the root are released, and the stones stay in his pack as uncommitted goods. Once a wall comes
	// down and the verdict ages out, he is offered the delivery again, and delivers exactly what the
	// station wants. Every AI update's validator passes throughout (it aborts on a violation).
	TEST_F(ClaimsOnRealRoutesTest, AWalledOffHaulerLetsTheDeliveryGoAndTakesItUpOnceTheWayOpens) {
		const glm::vec2 stationPos{8.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stone", 3);
		childGoal(GoalType::Haul, root, station, stationPos, stoneId);
		const EntityID hauler = haulerWalking(station, stoneId, 3);
		ASSERT_FALSE(HasFailure());

		const auto west = wallIn(construction, {6000, -2000}, {10000, 2000}, hauler);
		ASSERT_FALSE(west.empty());
		runUntilHeLetsTheDeliveryGo(hauler, station, stoneId);
		ASSERT_FALSE(HasFailure());

		for (int tick = 0; tick < 50; ++tick) {
			world->update(kTick);
			ASSERT_FALSE(delivering(hauler, station)) << "tick " << tick;
			ASSERT_EQ(carried(hauler, "Stone"), 3U) << "tick " << tick;
			ASSERT_EQ(indexedClaimsOf(hauler), 0U) << "tick " << tick;
			ASSERT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 0U) << "tick " << tick;
		}

		for (const auto id : west) {
			ASSERT_TRUE(construction.removeSegment(id));
		}
		for (int tick = 0; tick < kTicksForTheWayToOpen && world->getComponent<Inventory>(station)->getQuantity("Stone") < 3; ++tick) {
			world->update(kTick);
		}
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Stone"), 3U) << "he never delivered once the wall was down";
		EXPECT_EQ(carried(hauler, "Stone"), 0U);
	}

	// While the first hauler is walled off, a colonist on the station's side of the wall is offered the
	// fetch and makes it. When the wall comes down the first hauler's stones are surplus there: the
	// station is never over-supplied, and he keeps them.
	TEST_F(ClaimsOnRealRoutesTest, AColonistInsideTheWallsFetchesAndTheFreedHaulerDoesNotOverDeliver) {
		const glm::vec2 stationPos{8.0F, 0.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		const uint64_t root = craftRoot(station, stationPos, "Stone", 3);
		childGoal(GoalType::Haul, root, station, stationPos, stoneId);
		const EntityID hauler = haulerWalking(station, stoneId, 3);
		ASSERT_FALSE(HasFailure());

		const auto west = wallIn(construction, {6000, -2000}, {10000, 2000}, hauler);
		runUntilHeLetsTheDeliveryGo(hauler, station, stoneId);
		ASSERT_FALSE(HasFailure());
		ASSERT_EQ(ai->claimIndex().inFlight(root, stoneId, {}), 0U);

		const glm::vec2 innerPilePos{9.0F, 1.0F};
		const EntityID	innerPile = world->createEntity();
		ecs::setPosition(*world, innerPile, kLanding + innerPilePos);
		makeLoosePile(*world, innerPile, stoneId, kLanding + innerPilePos, 3);
		const EntityID inside = createColonist({7.0F, -1.0F});
		remember(inside, innerPilePos, "Stone", assets::CapabilityType::Carryable);

		const auto stationStone = [&] { return world->getComponent<Inventory>(station)->getQuantity("Stone"); };
		bool	   insideFetched = false;
		for (int tick = 0; tick < 300 && stationStone() < 3; ++tick) {
			world->update(kTick);
			insideFetched = insideFetched || delivering(inside, station);
			ASSERT_EQ(carried(hauler, "Stone"), 3U) << "tick " << tick;
		}
		EXPECT_TRUE(insideFetched);
		ASSERT_EQ(stationStone(), 3U) << "the colonist inside never fetched";

		for (const auto id : west) {
			ASSERT_TRUE(construction.removeSegment(id));
		}
		for (int tick = 0; tick < kTicksForTheWayToOpen; ++tick) {
			world->update(kTick);
			ASSERT_LE(stationStone(), 3U) << "tick " << tick;
			ASSERT_FALSE(delivering(hauler, station)) << "tick " << tick;
		}
		EXPECT_EQ(carried(hauler, "Stone"), 3U) << "his stones are surplus at the station";
		EXPECT_EQ(indexedClaimsOf(hauler), 0U);
	}

	// A two-hand armful bound for a site he is walled off from is put down where he stands when he lets
	// the delivery go, not carried around: a pile anyone can fetch.
	TEST_F(ClaimsOnRealRoutesTest, AWalledOffHaulerPutsHisArmfulDown) {
		std::vector<uint32_t> drops;
		ai->setDropResourceCallback(countedDrops([&](const std::string& name, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			EXPECT_EQ(name, "Wood");
			drops.push_back(quantity);
		}));
		const glm::vec2 sitePos{8.0F, 0.0F};
		const Site		site = constructionSite(sitePos, "Wood", 4);
		const EntityID	hauler = haulerWalking(site.blueprint, woodId, 4);
		ASSERT_FALSE(HasFailure());

		wallIn(construction, {6000, -2000}, {10000, 2000}, hauler);
		runUntilHeLetsTheDeliveryGo(hauler, site.blueprint, woodId);
		ASSERT_FALSE(HasFailure());

		ASSERT_EQ(drops.size(), 1U) << "the armful he cannot deliver is carried around";
		EXPECT_EQ(drops.front(), 4U);
		EXPECT_EQ(carried(hauler, "Wood"), 0U);
		EXPECT_EQ(indexedClaimsOf(hauler), 0U);
		EXPECT_EQ(ai->claimIndex().inFlight(site.umbrella, woodId, {}), 0U);
	}

	// =============================================================================
	// Colonists bound for one point: separation keeps them apart, so no more than one of them can stand
	// on it. Each must still act once it is within reach of the point, or both stand there for good.
	// =============================================================================

	class CrowdedTargetTest : public ChainClaimsTest {
	  protected:
		void SetUp() override {
			ChainClaimsTest::SetUp();
			time = &world->getSystem<TimeSystem>();
			world->registerSystem<MovementSystem>();
			world->registerSystem<PhysicsSystem>();
			world->registerSystem<CollisionSystem>();
		}

		EntityID walker(glm::vec2 position) {
			const EntityID colonist = createColonist(position);
			return colonist;
		}

		template <typename Done> bool runUntil(Done done, int maxFrames = 600) {
			for (int frame = 0; frame < maxFrames; ++frame) {
				world->update(0.1F);
				if (done()) {
					return true;
				}
			}
			return false;
		}

		TimeSystem* time = nullptr;
	};

	TEST_F(CrowdedTargetTest, TwoCarriersBothDepositAtOneStation) {
		GoalTaskRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();
		const glm::vec2 stationPos{0.0F, 6.0F};
		const EntityID	station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + stationPos);
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_Kit";
		recipe.label = recipe.defName;
		recipe.inputs.push_back({"Stone", 2});
		recipe.inputs.push_back({"Stick", 1});
		recipe.workAmount = assets::kTestRecipeWorkAmount;
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		world->addComponent<WorkQueue>(station).addJob(recipe.defName, 1);
		world->addComponent<Inventory>(station, Inventory::createForStorage());
		GoalTask craft;
		craft.type = GoalType::Craft;
		craft.owner = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = station;
		craft.destinationPosition = kLanding + stationPos;
		craft.status = GoalStatus::Blocked;
		GoalTaskRegistry::Get().createGoal(std::move(craft));

		// Equally far on either side, so they come in together.
		const EntityID stoneCarrier = walker({-4.0F, 6.0F});
		const EntityID stickCarrier = walker({4.0F, 6.0F});
		addItem(*world->getComponent<Inventory>(stoneCarrier), "Stone", 2);
		addItem(*world->getComponent<Inventory>(stickCarrier), "Stick", 1);

		const auto* store = world->getComponent<Inventory>(station);
		const bool	delivered =
			runUntil([&] { return store->getQuantity("Stone") == 2 && store->getQuantity("Stick") == 1; });
		EXPECT_TRUE(delivered) << "station holds " << store->getQuantity("Stone") << " stone and " << store->getQuantity("Stick")
							   << " stick; the carriers stand "
							   << glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(stoneCarrier)->point), stationPos) << " m and "
							   << glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(stickCarrier)->point), stationPos) << " m from it";
		world->destroyEntity(stoneCarrier);
		world->destroyEntity(stickCarrier);
		world->destroyEntity(station);
	}

	TEST_F(CrowdedTargetTest, ThreeThirstyColonistsAllDrinkAtOneShorePoint) {
		assets::AssetDefinition water;
		water.defName = "Water";
		water.label = "Water";
		assets::AssetRegistry::Get().registerTestDefinition(std::move(water));
		const glm::vec2		   shore{0.0F, 6.0F};
		std::vector<EntityID> drinkers;
		for (const glm::vec2 start : {glm::vec2{-4.0F, 6.0F}, glm::vec2{4.0F, 6.0F}, glm::vec2{0.0F, 2.0F}}) {
			const EntityID colonist = walker(start);
			makeHuman(colonist);
			world->getComponent<NeedsComponent>(colonist)->get("thirst").value = 8.0F;
			remember(colonist, shore, "Water", assets::CapabilityType::Drinkable);
			drinkers.push_back(colonist);
		}

		const bool allDrank = runUntil([&] {
			return std::all_of(drinkers.begin(), drinkers.end(), [&](EntityID colonist) {
				return world->getComponent<NeedsComponent>(colonist)->get("thirst").value > 50.0F;
			});
		});
		EXPECT_TRUE(allDrank);
		for (const EntityID colonist : drinkers) {
			EXPECT_GT(world->getComponent<NeedsComponent>(colonist)->get("thirst").value, 50.0F)
				<< "colonist " << colonist << " stands " << glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), shore)
				<< " m from the shore point";
			world->destroyEntity(colonist);
		}
	}

	// On a real mesh a builder works from the stand point the mesh gives for its spot. The nearest spot
	// sits on a built wall, whose stand point is pushed off it further than half the way to the next
	// spot, so it is passed over for that next spot in the same decision.
	TEST_F(ClaimsOnRealRoutesTest, ABuilderStandsAtItsSpotsStandPointAndPassesOverOneTheMeshCannotServe) {
		const auto wall =
			construction.commitSegment(construction::test::landingFrame(), {1000, 0}, {3000, 0}, "Wood", "Standard", construction::kInvalidFoundation, construction.version());
		ASSERT_TRUE(wall.ok());
		for (const auto id : wall.createdSegments) {
			construction.setSegmentState(id, construction::FoundationState::Built);
		}
		const EntityID builder = createColonist({0.0F, -3.0F});
		nav->finishPendingBuilds();
		world->update(kTick);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());

		const std::vector<glm::vec2> spots{{2.0F, 0.0F}, {2.0F, 0.7F}, {-4.0F, 0.0F}};
		const float					 radius = world->getComponent<AgentRadius>(builder)->radiusMeters;
		const auto					 onTheWall = test::metersFromLanding(nav->nearestPathablePoint(kLanding + spots[0], radius));
		ASSERT_TRUE(onTheWall.has_value());
		ASSERT_GE(glm::distance(*onTheWall, spots[0]), 0.35F) << "the wall no longer pushes the stand point off the first spot";
		const auto standPoint = test::metersFromLanding(nav->nearestPathablePoint(kLanding + spots[1], radius));
		ASSERT_TRUE(standPoint.has_value());

		const Site site = buildSite({1.0F, 2.0F}, spots);
		decide(builder);
		ASSERT_TRUE(running(builder, "build"));
		EXPECT_EQ(spotOf(builder), 1U);
		EXPECT_EQ(world::offset(kLanding, getTask(builder)->targetPosition), *standPoint);
		EXPECT_EQ(spotHolder(site.blueprint, 1), builder);
		EXPECT_EQ(spotHolder(site.blueprint, 0), kInvalidEntity);
	}

	// Builders deciding in one update on the site above share its stand points, each the one the mesh gives
	// at the builder's own radius. The first two, of one radius, both pass over the spot on the wall, the
	// second taking the far spot once the first holds the next; the third, narrow enough to stand off the
	// wall within the limit, works the spot on it.
	TEST_F(ClaimsOnRealRoutesTest, BuildersDecidingInOneUpdateGetTheStandPointsOfTheirOwnRadius) {
		const auto wall =
			construction.commitSegment(construction::test::landingFrame(), {1000, 0}, {3000, 0}, "Wood", "Standard", construction::kInvalidFoundation, construction.version());
		ASSERT_TRUE(wall.ok());
		for (const auto id : wall.createdSegments) {
			construction.setSegmentState(id, construction::FoundationState::Built);
		}
		const EntityID first = createColonist({0.0F, -3.0F});
		const EntityID second = createColonist({-0.5F, -3.0F});
		const EntityID narrow = createColonist({0.5F, -3.0F});
		constexpr float kNarrowRadius = 0.05F;
		world->getComponent<AgentRadius>(narrow)->radiusMeters = kNarrowRadius;
		nav->finishPendingBuilds();
		world->update(kTick);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());

		const std::vector<glm::vec2> spots{{2.0F, 0.0F}, {2.0F, 0.7F}, {-4.0F, 0.0F}};
		constexpr float				 kSlack = 0.35F;
		const float					 radius = world->getComponent<AgentRadius>(first)->radiusMeters;
		const auto					 onTheWall = test::metersFromLanding(nav->nearestPathablePoint(kLanding + spots[0], radius));
		ASSERT_TRUE(onTheWall.has_value());
		ASSERT_GE(glm::distance(*onTheWall, spots[0]), kSlack) << "the wall no longer pushes the stand point off the first spot";
		const auto nextStand = test::metersFromLanding(nav->nearestPathablePoint(kLanding + spots[1], radius));
		const auto farStand = test::metersFromLanding(nav->nearestPathablePoint(kLanding + spots[2], radius));
		const auto narrowStand = test::metersFromLanding(nav->nearestPathablePoint(kLanding + spots[0], kNarrowRadius));
		ASSERT_TRUE(nextStand.has_value() && farStand.has_value() && narrowStand.has_value());
		ASSERT_LT(glm::distance(*narrowStand, spots[0]), kSlack) << "the narrow builder cannot stand off the wall within the limit";

		const Site site = buildSite({1.0F, 2.0F}, spots);
		decideAll({first, second, narrow});
		for (const EntityID colonist : {first, second, narrow}) {
			ASSERT_TRUE(running(colonist, "build")) << "colonist " << colonist;
		}
		EXPECT_EQ(spotOf(first), 1U);
		EXPECT_EQ(world::offset(kLanding, getTask(first)->targetPosition), *nextStand);
		EXPECT_EQ(spotOf(second), 2U);
		EXPECT_EQ(world::offset(kLanding, getTask(second)->targetPosition), *farStand);
		EXPECT_EQ(spotOf(narrow), 0U);
		EXPECT_EQ(world::offset(kLanding, getTask(narrow)->targetPosition), *narrowStand);
		EXPECT_EQ(spotHolder(site.blueprint, 0), narrow);
	}

	// The site above with its first spot on the wall: once a builder holds the other, a second of his radius finds one
	// spot free but not serving him and the other held. That is no source for him, not Reserved: Reserved is every spot
	// held by others.
	TEST_F(ClaimsOnRealRoutesTest, AFreeSpotThatDoesNotServeHimMakesTheBuildNoSourceNotReserved) {
		const auto wall =
			construction.commitSegment(construction::test::landingFrame(), {1000, 0}, {3000, 0}, "Wood", "Standard", construction::kInvalidFoundation, construction.version());
		ASSERT_TRUE(wall.ok());
		for (const auto id : wall.createdSegments) {
			construction.setSegmentState(id, construction::FoundationState::Built);
		}
		const EntityID first = createColonist({0.0F, -3.0F});
		const EntityID second = createColonist({-0.5F, -3.0F});
		nav->finishPendingBuilds();
		world->update(kTick);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());

		const Site site = buildSite({1.0F, 2.0F}, {{2.0F, 0.0F}, {2.0F, 0.7F}});
		decideAll({first, second});
		ASSERT_EQ(spotHolder(site.blueprint, 1), first);
		EXPECT_FALSE(running(second, "build"));
		EXPECT_NE(buildOptionOf(second, OptionStatus::NoSource), nullptr);
		EXPECT_EQ(buildOptionOf(second, OptionStatus::Reserved), nullptr);
	}

	// A foundation whose own place holds a route verdict of his, its one spot clear of any: he works it from the spot.
	// The place itself is never walked to, so it is not tested.
	TEST_F(ClaimsOnRealRoutesTest, ASiteWhosePlaceHeCannotReachIsBuiltFromASpotHeCan) {
		const EntityID builder = createColonist({0.0F, -3.0F});
		nav->finishPendingBuilds();
		world->update(kTick);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		const glm::vec2 centre{6.0F, 0.0F};
		world->getComponent<SourceReachMemo>(builder)->recordVerdict(
			placeKey(kLanding + centre, 0),
			{.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = world->getComponent<Memory>(builder)->beliefVersion}, 0
		);

		const Site site = buildSite(centre, {{4.0F, 0.0F}});
		decide(builder);
		ASSERT_TRUE(running(builder, "build"));
		EXPECT_EQ(spotOf(builder), 0U);
		EXPECT_EQ(spotHolder(site.blueprint, 0), builder);
	}

	// A hungry colonist in a walled room knows three berry piles; the nearest lies in the room's inner corner, closer
	// to both faces than his disc fits. Chosen among the three in one route request, it is walked to
	// where his disc stands beside it, and he eats from it there instead of being held short of it (WOR-1244).
	TEST_F(ClaimsOnRealRoutesTest, AFoodPileInAnInnerCornerIsEatenFromWhereHisDiscFits) {
		world->registerSystem<WallCollisionSystem>().setConstructionWorld(&construction);
		const uint32_t	berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		const EntityID	colonist = createColonist({1.0F, 1.0F});
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		wallIn(construction, {-2000, -2000}, {2000, 2000}, colonist);
		// 1 cm from both faces: where the walls hold him, 0.4 m out from each, is 0.41 m from it, past his reach.
		const glm::vec2 inTheCorner{2.0F - 0.10F - 0.01F, 2.0F - 0.10F - 0.01F};
		EntityID		cornerPile = kInvalidEntity;
		for (const glm::vec2 at : {inTheCorner, glm::vec2{-1.5F, -1.0F}, glm::vec2{-1.5F, 1.4F}}) {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + at);
			makeLoosePile(*world, pile, berryId, kLanding + at, 5);
			remember(colonist, at, "Berry", assets::CapabilityType::Carryable);
			cornerPile = at == inTheCorner ? pile : cornerPile;
		}
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());

		bool choseAmongSources = false;
		for (int tick = 0; tick < 600 && world->getComponent<NeedsComponent>(colonist)->get("hunger").value < 50.0F; ++tick) {
			world->update(kTick);
			choseAmongSources = choseAmongSources || getTask(colonist)->sourceChoices.size() > 1;
		}
		EXPECT_TRUE(choseAmongSources) << "test setup: the pile was never one of several sources";
		EXPECT_GE(world->getComponent<NeedsComponent>(colonist)->get("hunger").value, 50.0F) << "held short of the pile, he never ate";
		EXPECT_LT(world->getComponent<ResourceStack>(cornerPile)->quantity, 5U) << "he ate from the pile in the corner";
	}

	// A placed crate walled off from him, or one bound for a spot that is, is given up once he has found no way, and he
	// builds.
	TEST_F(ClaimsOnRealRoutesTest, ACrateOrItsSpotOutOfReachHoldsNobodyUp) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		wallIn(construction, {6000, -2000}, {10000, 2000}, colonist);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		const glm::vec2 within{8.0F, 0.0F};
		const glm::vec2 outside{0.0F, 2.0F};
		const EntityID	crate = world->createEntity();
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		for (const bool crateWithin : {true, false}) {
			SCOPED_TRACE(crateWithin);
			ecs::setPosition(*world, crate, kLanding + (crateWithin ? within : outside));
			world->removeComponent<Packaged>(crate);
			world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + (crateWithin ? outside : within)});
			getTask(colonist)->clear();
			*world->getComponent<SourceReachMemo>(colonist) = SourceReachMemo{};
			decide(colonist);
			ASSERT_TRUE(running(colonist, "place_packaged")) << "he knows of no wall in the way until he asks for a route";
			const Site site = buildSite({-4.0F, 0.0F}, {{-3.0F, 0.0F}});
			int	 lifts = 0;
			bool held = false;
			const auto* structure = world->getComponent<StructureBlueprint>(site.blueprint);
			for (int tick = 0; tick < 3000 && structure->workDone < structure->workTotal; ++tick) {
				world->update(kTick);
				const bool holds = world->getComponent<Inventory>(colonist)->carryingPackagedEntity.has_value();
				lifts += holds && !held ? 1 : 0;
				held = holds;
			}
			EXPECT_GE(structure->workDone, structure->workTotal) << "the site is built";
			EXPECT_LE(lifts, crateWithin ? 0 : 1);
			EXPECT_TRUE(world->hasComponent<Packaged>(crate));
		}
	}

	// In a wall he knows of no route can start, which says nothing of the crate: he asks once a decision, and goes as soon as
	// he is out of it.
	TEST_F(ClaimsOnRealRoutesTest, AColonistInsideAWallHoldsNothingAgainstTheCrate) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const auto	   wall = construction.commitSegment(
			construction::test::landingFrame(), {0, -2000}, {0, 2000}, "Wood", "Standard", construction::kInvalidFoundation, construction.version()
		);
		ASSERT_TRUE(wall.ok());
		for (const auto id : wall.createdSegments) {
			construction.setSegmentState(id, construction::FoundationState::Built);
			world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(id));
		}
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		const world::WorldPoint spot = fromLanding(6.0F, 0.0F);
		const EntityID			crate = world->createEntity();
		ecs::setPosition(*world, crate, spot);
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = spot});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		ASSERT_EQ(getTask(colonist)->navState, NavState::CantFindWayTo);

		const auto holdsNothing = [&] {
			const SourceReachMemo& memo = *world->getComponent<SourceReachMemo>(colonist);
			return memo.verdictCount() == 0 && memo.waysToProve.empty();
		};
		EXPECT_TRUE(holdsNothing());
		const std::uint64_t asked = nav->routeStats().requests;
		constexpr int		kTicks = 50; // 5 s, ten decisions on the interval
		for (int tick = 0; tick < kTicks; ++tick) {
			world->update(kTick);
			ASSERT_TRUE(holdsNothing()) << "tick " << tick;
		}
		EXPECT_GE(nav->routeStats().requests - asked, 5U) << "he stopped asking";
		EXPECT_LE(nav->routeStats().requests - asked, 12U) << "he asks oftener than he decides";

		ecs::setPosition(*world, colonist, fromLanding(1.0F, 0.0F));
		for (int tick = 0; tick < 600 && world->hasComponent<Packaged>(crate); ++tick) {
			world->update(kTick);
			ASSERT_TRUE(holdsNothing()) << "tick " << tick;
		}
		EXPECT_FALSE(world->hasComponent<Packaged>(crate));
	}

	// A wall comes to stand where he asked from for the way to a crate he once found none to, before the answer is in. That says
	// nothing of the crate: he asks again once he stands where a route can start, and sets it up.
	TEST_F(ClaimsOnRealRoutesTest, AWayAskedForFromWhereAWallNowStandsIsNoVerdictOnTheCrate) {
		for (const bool isOffItAlready : {false, true}) {
			SCOPED_TRACE(isOffItAlready);
			const float				north = isOffItAlready ? 40.0F : 0.0F;
			const auto				northMillimeters = static_cast<std::int64_t>(north) * 1000;
			const world::WorldPoint from = fromLanding(0.0F, north);
			const world::WorldPoint beside = fromLanding(1.0F, north);
			const world::WorldPoint spot = fromLanding(6.0F, north);
			const EntityID			colonist = createColonist({0.0F, north});
			// He knows of the wall before it is built, so its building leaves his belief as it was.
			const auto wall = construction.commitSegment(
				construction::test::landingFrame(), {0, northMillimeters - 2000}, {0, northMillimeters + 2000}, "Wood", "Standard",
				construction::kInvalidFoundation, construction.version()
			);
			ASSERT_TRUE(wall.ok());
			for (const auto id : wall.createdSegments) {
				world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(id));
			}
			nav->finishPendingBuilds();
			ASSERT_TRUE(nav->hasMesh());
			const EntityID crate = world->createEntity();
			ecs::setPosition(*world, crate, spot);
			world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world->addComponent<Packaged>(crate, Packaged{.targetPosition = spot});
			const auto memo = [&]() -> SourceReachMemo& { return *world->getComponent<SourceReachMemo>(colonist); };
			const auto canStart = [&] {
				const Memory& memory = *world->getComponent<Memory>(colonist);
				return nav->canStartFrom(from, {&memory.knownSegments, &memory.knownOpenings}, colonist);
			};
			memo().waysToProve.push_back({.target = verdictKeyOf(EntityKey{crate}, spot)});
			ASSERT_TRUE(canStart());
			decide(colonist);
			ASSERT_FALSE(running(colonist, "place_packaged"));
			ASSERT_EQ(memo().waysToProve.size(), 1U);
			const std::uint64_t ticket = memo().waysToProve.front().ticket;
			ASSERT_TRUE(nav->routeTicketLive(ticket));
			ASSERT_TRUE(memo().waysToProve.front().askedFrom == from);

			for (const auto id : wall.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
			nav->finishPendingBuilds();
			ASSERT_FALSE(canStart()) << "test setup: the wall isn't where he asked from";
			ASSERT_TRUE(nav->routeTicketLive(ticket)) << "test setup: the wall came after the answer";
			ASSERT_EQ(memo().waysToProve.front().beliefVersion, world->getComponent<Memory>(colonist)->beliefVersion);

			for (int tick = 0; tick < 50 && !isOffItAlready; ++tick) {
				ecs::setPosition(*world, colonist, from);
				world->update(kTick);
				ASSERT_EQ(memo().verdictCount(), 0U) << "tick " << tick;
				ASSERT_EQ(memo().waysToProve.size(), 1U) << "tick " << tick;
				ASSERT_TRUE(memo().waysToProve.front().ticket == ticket) << "he asked from inside the wall, tick " << tick;
			}
			EXPECT_EQ(nav->routeTicketLive(ticket), isOffItAlready) << "he never took the answer";

			ecs::setPosition(*world, colonist, beside);
			for (int tick = 0; tick < 600 && world->hasComponent<Packaged>(crate); ++tick) {
				world->update(kTick);
				ASSERT_EQ(memo().verdictCount(), 0U) << "tick " << tick;
			}
			EXPECT_FALSE(world->hasComponent<Packaged>(crate));
			EXPECT_TRUE(memo().waysToProve.empty());
			world->destroyEntity(colonist);
		}
	}

	// A crate bound for a room with no door yet, while others' walls go up elsewhere, some of them in his sight: he lifts it
	// at most once and builds on, and installs it soon after a door opens, with building still to do.
	TEST_F(ClaimsOnRealRoutesTest, ACrateForARoomWithNoDoorYetWaitsForTheDoorWhileHeBuilds) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		const auto	   west = wallIn(construction, {6000, -2000}, {10000, 2000}, colonist);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, kLanding + glm::vec2{0.0F, 2.0F});
		world->addComponent<Appearance>(crate, Appearance{"Crate", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + glm::vec2{8.0F, 0.0F}});
		std::vector<Site> sites;
		for (const float north : {-6.0F, -3.0F, 0.0F, 3.0F, 6.0F}) {
			sites.push_back(buildSite({-4.0F, north}, {{-3.0F, north}}));
			world->getComponent<StructureBlueprint>(sites.back().blueprint)->workTotal = 300.0F;
		}
		const auto built = [&](const Site& site) {
			const auto* structure = world->getComponent<StructureBlueprint>(site.blueprint);
			return structure->workDone >= structure->workTotal;
		};
		int				 lifts = 0;
		int				 epochMoves = 0;
		bool			 held = false;
		std::int64_t	 wallsUp = 0;
		const auto		 tickOn = [&](int tick) {
			if (tick % 20 == 0) {
				const std::int64_t east = -30000 - 1000 * wallsUp++;
				const auto		   wall = construction.commitSegment(
					construction::test::landingFrame(), {east, 20000}, {east, 22000}, "Wood", "Standard", construction::kInvalidFoundation, construction.version()
				);
				ASSERT_TRUE(wall.ok());
				construction.setSegmentState(wall.createdSegments.front(), construction::FoundationState::Built);
				if (tick % 400 == 0) {
					world->getComponent<Memory>(colonist)->rememberSegment(static_cast<std::uint64_t>(wall.createdSegments.front()));
				}
			}
			const std::uint64_t epoch = nav->connectivityEpoch();
			world->update(kTick);
			epochMoves += nav->connectivityEpoch() != epoch ? 1 : 0;
			const bool holds = world->getComponent<Inventory>(colonist)->carryingPackagedEntity.has_value();
			lifts += holds && !held ? 1 : 0;
			held = holds;
		};
		for (int tick = 0; tick < 6000 && !std::ranges::all_of(sites, built); ++tick) {
			tickOn(tick);
		}
		EXPECT_TRUE(std::ranges::all_of(sites, built));
		EXPECT_GT(epochMoves, 20);
		EXPECT_LE(lifts, 1);
		EXPECT_TRUE(world->hasComponent<Packaged>(crate));

		// The door opens as a route to the spot is out, asked before he knew of it, and nothing else moves after.
		const auto askedAgain = [&] {
			const auto& failed = world->getComponent<SourceReachMemo>(colonist)->waysToProve;
			return !failed.empty() && nav->routeTicketLive(failed.front().ticket);
		};
		const Site later = buildSite({-4.0F, 9.0F}, {{-3.0F, 9.0F}});
		world->getComponent<StructureBlueprint>(later.blueprint)->workTotal = 100000.0F;
		for (int tick = 0; tick < 1200 && !askedAgain(); ++tick) {
			tickOn(tick);
		}
		ASSERT_TRUE(askedAgain());
		const auto door = construction.addOpening(west.front(), 0.5F, "Door", "Wood", "Regular");
		ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
		world->getComponent<Memory>(colonist)->rememberOpening(static_cast<std::uint64_t>(door));
		for (int tick = 0; tick < 1200 && world->hasComponent<Packaged>(crate); ++tick) {
			tickOn(1);
		}
		EXPECT_FALSE(world->hasComponent<Packaged>(crate));
		EXPECT_LE(lifts, 2);
		EXPECT_FALSE(built(later));
	}

	struct WoodToFetch {
		const char* name;
		bool		walledIn = false;
		bool		chopperWalledIn = false; // with the wood and her tree
		bool		chopperKnowsADoor = false; // in the walls round the wood
		bool		inStorage = false;
		bool		nowhereToStand = false;
		bool		packaged = false;
		float		woodEast = 14.0F;
		float		haulersEast = 1.0F; // 400 m is ground nobody has joined to the chopper's
		const char* carries = "hauling"; // the one row for carrying the haulers have on, if any
		bool		chopperKnows = true;
		bool		cuts = false;
	};
	class WoodToFetchTest : public ClaimsOnRealRoutesTest, public ::testing::WithParamInterface<WoodToFetch> {};

	// A chopper who may not haul leaves the bench's wood to the pile that is there, but not one its hauler can't get to: he
	// has found no way in, there is nowhere to stand beside it, or it is on ground neither of them is on. Wood on the hauler's
	// own ground counts, though the chopper has no way there, and so does wood on the chopper's that he knows of, though the
	// hauler has none. With nobody to carry it the chopper answers for himself.
	TEST_P(WoodToFetchTest, OnlyWoodSomeoneCanGetToStopsTheCutting) {
		const WoodToFetch& wood = GetParam();
		world->registerSystem<StorageGoalSystem>();
		world->registerSystem<CraftingGoalSystem>();
		registerHarvestable("Oak", "Wood", 6, 6, 100.0F);
		const auto forbid = [&](EntityID colonist, std::string_view row) {
			const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
			setWorkPriority(*world, entries.workRows, colonist, entries.findWorkRow(row), kWorkForbidden);
		};
		const EntityID chopper = createColonist({0.0F, 0.0F});
		forbid(chopper, "hauling");
		forbid(chopper, "crafting");
		remember(chopper, {-10.0F, 0.0F}, "Oak", assets::CapabilityType::Harvestable);
		const EntityID hauler = createColonist({wood.haulersEast, 0.0F});
		const EntityID unaware = createColonist({wood.haulersEast + 1.0F, 0.0F}); // may haul too, and has never heard of the wood
		for (const EntityID each : {hauler, unaware}) {
			forbid(each, "gathering");
			forbid(each, "hauling");
			if (wood.carries != nullptr) {
				const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
				setWorkPriority(*world, entries.workRows, each, entries.findWorkRow(wood.carries), workPriorityOn());
			}
		}
		if (wood.nowhereToStand) {
			for (const std::int64_t y : {-350, 350}) {
				const auto commit = construction.commitSegment(
					construction::test::landingFrame(), {11000, y}, {17000, y}, "Wood", "Standard", construction::kInvalidFoundation,
					construction.version()
				);
				ASSERT_TRUE(commit.ok());
				for (const auto id : commit.createdSegments) {
					construction.setSegmentState(id, construction::FoundationState::Built);
				}
			}
		} else if (wood.walledIn) {
			const auto west = wallIn(construction, {10000, -4000}, {18000, 4000}, hauler);
			if (wood.chopperKnowsADoor) {
				const auto door = construction.addOpening(west.front(), 0.5F, "Door", "Wood", "Regular");
				ASSERT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
				world->getComponent<Memory>(chopper)->rememberOpening(static_cast<std::uint64_t>(door));
			}
			for (const auto& wall : construction.segments()) {
				world->getComponent<Memory>(unaware)->rememberSegment(static_cast<std::uint64_t>(wall.id));
			}
		}
		if (wood.chopperWalledIn) {
			wallIn(construction, {-14000, -4000}, {8000, 9000}, hauler);
			for (const auto& wall : construction.segments()) {
				for (const EntityID each : {unaware, chopper}) {
					world->getComponent<Memory>(each)->rememberSegment(static_cast<std::uint64_t>(wall.id));
				}
			}
		}
		const glm::vec2 at{wood.woodEast, 0.0F};
		if (wood.inStorage) {
			const EntityID container = makeStorageContainer(at, StoragePriority::Medium);
			ecs::addItem(*world->getComponent<Inventory>(container), "Wood", 20);
			if (wood.packaged) {
				world->addComponent<Packaged>(container, Packaged{});
			}
		} else {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + at);
			makeLoosePile(*world, pile, woodId, kLanding + at, 20);
		}
		for (const EntityID colonist : {chopper, hauler}) {
			if (colonist == chopper && !wood.chopperKnows) {
				continue;
			}
			remember(
				colonist, at, wood.inStorage ? "StorageContainer" : "Wood",
				wood.inStorage ? assets::CapabilityType::Storage : assets::CapabilityType::Carryable
			);
		}
		assets::RecipeDef recipe;
		recipe.defName = recipe.label = "Recipe_Bench";
		recipe.workAmount = 10.0F;
		recipe.inputs = {{"Wood", 4}};
		recipe.outputs.push_back({"Berry", 0, 1});
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const EntityID station = world->createEntity();
		ecs::setPosition(*world, station, kLanding + glm::vec2{0.0F, 6.0F});
		world->addComponent<WorkQueue>(station).addJob(recipe.defName);
		world->addComponent<Inventory>(station, Inventory::createForStorage());
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());

		bool cut = false;
		for (int tick = 0; tick < 200 && !cut; ++tick) {
			world->update(kTick);
			cut = running(chopper, "cut_and_leave");
		}
		EXPECT_EQ(cut, wood.cuts);
	}

	INSTANTIATE_TEST_SUITE_P(
		CutAndLeave,
		WoodToFetchTest,
		::testing::Values(
			WoodToFetch{.name = "InTheOpen"},
			WoodToFetch{.name = "InAStorageContainer", .inStorage = true},
			WoodToFetch{.name = "InAPackagedStorageContainer", .inStorage = true, .packaged = true, .cuts = true},
			WoodToFetch{.name = "WalledIn", .walledIn = true, .cuts = true},
			WoodToFetch{.name = "WalledInAStorageContainer", .walledIn = true, .inStorage = true, .cuts = true},
			WoodToFetch{.name = "WalledInWithTheChopper", .chopperWalledIn = true, .woodEast = 4.0F, .haulersEast = 20.0F},
			WoodToFetch{.name = "BehindADoorTheChopperKnows", .walledIn = true, .chopperKnowsADoor = true},
			WoodToFetch{.name = "NowhereToStand", .nowhereToStand = true, .cuts = true},
			WoodToFetch{.name = "NobodyCarries", .carries = nullptr},
			WoodToFetch{.name = "TheHaulerOnOtherGround", .haulersEast = 400.0F},
			WoodToFetch{.name = "TheHaulerOnOtherGroundAndTheChopperUnaware", .haulersEast = 400.0F, .chopperKnows = false, .cuts = true},
			WoodToFetch{.name = "OnGroundNobodyIsOn", .woodEast = 200.0F, .haulersEast = 400.0F, .cuts = true},
			WoodToFetch{.name = "OnTheGroundOfOneWhoSuppliesOnlyWorkbenches", .woodEast = 395.0F, .haulersEast = 400.0F, .carries = "supply_workbench"}
		),
		[](const auto& info) { return std::string(info.param.name); }
	);

	// The only hauler is on ground not joined to hers. She fells one of her trees for the container and leaves the
	// rest standing, as the wood lies where she can get to it.
	TEST_F(ClaimsOnRealRoutesTest, ACutterStopsAtWhatIsNeededThoughNoHaulerCanGetToHer) {
		world->registerSystem<StorageGoalSystem>();
		world->registerSystem<CraftingGoalSystem>();
		registerHarvestable("Oak", "Wood", 6, 6, 1.0F);
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		const EntityID				chopper = createColonist({0.0F, 0.0F});
		const EntityID				hauler = createColonist({400.0F, 0.0F});
		for (const char* row : {"hauling", "crafting"}) {
			setWorkPriority(*world, entries.workRows, chopper, entries.findWorkRow(row), kWorkForbidden);
		}
		setWorkPriority(*world, entries.workRows, hauler, entries.findWorkRow("gathering"), kWorkForbidden);
		for (const float west : {4.0F, 8.0F, 12.0F}) {
			remember(chopper, {-west, 0.0F}, "Oak", assets::CapabilityType::Harvestable);
		}
		const EntityID container = makeStorageContainer({0.0F, 6.0F}, StoragePriority::Medium);
		world->getComponent<StorageConfiguration>(container)->setRule(
			StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 1}
		);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		struct Fallen {
			world::WorldPoint at;
			world::WorldPoint from;
			uint32_t		  quantity = 0;
		};
		std::vector<Fallen> fallen;
		actions->setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint at, uint32_t quantity, world::WorldPoint from) {
			fallen.push_back({.at = at, .from = from, .quantity = quantity});
		}));
		uint32_t lying = 0;
		for (int tick = 0; tick < 1500; ++tick) {
			world->update(kTick);
			for (const Fallen& wood : std::exchange(fallen, {})) {
				lying += wood.quantity;
				if (const EntityID there = actions->loosePiles().find(*world, woodId, wood.at); there != kInvalidEntity) {
					world->getComponent<ResourceStack>(there)->quantity += wood.quantity;
				} else {
					const EntityID pile = world->createEntity();
					ecs::setPosition(*world, pile, wood.at);
					makeLoosePile(*world, pile, woodId, wood.at, wood.quantity);
				}
				rememberLandedPile(*world, woodId, wood.at, wood.from);
			}
		}
		EXPECT_EQ(lying, 6U);
	}

	// Shut in with stone to store, he asks for no route to the storage containers outside, one after another. A site is asked
	// about, as it is worked from all round.
	TEST_F(ClaimsOnRealRoutesTest, OneShutInTriesNoStorageContainerOutside) {
		world->registerSystem<StorageGoalSystem>();
		const EntityID colonist = createColonist({0.0F, 0.0F});
		wallIn(construction, {-4000, -4000}, {4000, 4000}, colonist);
		constexpr int kContainers = 6;
		std::vector<EntityID> containers;
		for (int container = 0; container < kContainers; ++container) {
			containers.push_back(makeStorageContainer({12.0F, -10.0F + (4.0F * static_cast<float>(container))}, StoragePriority::Medium));
		}
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, fromLanding(2.0F, 0.0F));
		makeLoosePile(*world, pile, stoneId, fromLanding(2.0F, 0.0F), 3);
		remember(colonist, {2.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		Memory&					memory = *world->getComponent<Memory>(colonist);
		SourceReachMemo&		reach = *world->getComponent<SourceReachMemo>(colonist);
		const world::WorldPoint at = world->getComponent<Location>(colonist)->point;
		const float				radius = world->getComponent<AgentRadius>(colonist)->radiusMeters;
		reach.keep({.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = memory.beliefVersion}, 0);
		reach.recordGround(
			{.at = at, .radius = radius, .extent = nav->extentWalkedFrom(at, radius, {&memory.knownSegments, &memory.knownOpenings}, colonist)}
		);
		ASSERT_TRUE(reach.isShutIn());
		int hauls = 0;
		uint64_t lastHaul = 0;
		for (int tick = 0; tick < 200; ++tick) {
			world->update(kTick);
			const Task& task = *getTask(colonist);
			if (running(colonist, "haul_from_pile") && task.instanceId != lastHaul) {
				lastHaul = task.instanceId;
				++hauls;
			}
		}
		ASSERT_TRUE(reach.isShutIn());
		const EntityID container = containers.front();
		const world::WorldPoint lies = world->getComponent<Location>(container)->point;
		EXPECT_TRUE(knowsNoWayTo(*world, reach, nav, EntityKey{container}, lies));
		world->removeComponent<StorageConfiguration>(container);
		EXPECT_FALSE(knowsNoWayTo(*world, reach, nav, EntityKey{container}, lies));
		EXPECT_EQ(hauls, 0);
		EXPECT_EQ(reach.verdictCount(), 0U);
	}

	struct WoodByHer {
		const char*			 name;
		std::optional<float> north = {};
		bool				 isRefused = true; // to the hauler
		bool				 isFoundAtOnce = false;
	};
	class WoodByHerTest : public ClaimsOnRealRoutesTest, public ::testing::WithParamInterface<WoodByHer> {};

	// The hauler has found no way to the wood, but for one pile in the last case. What lies in the room with her, this far from her, is found though her look
	// has too few steps for all that lies in the closed rooms on either side of it: at once where it is the nearest or
	// nobody has been refused it, and else after a few counts more.
	TEST_P(WoodByHerTest, IsFoundPastManyPilesSheCantGetTo) {
		world->registerSystem<StorageGoalSystem>();
		registerHarvestable("Oak", "Wood", 6, 6, 100.0F);
		assets::AssetDefinition oak = *assets::AssetRegistry::Get().getDefinition("Oak");
		oak.capabilities.harvestable->orderKind = "chop";
		assets::AssetRegistry::Get().registerTestDefinition(std::move(oak));
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		const EntityID				chopper = createColonist({0.0F, 0.0F});
		const EntityID				hauler = createColonist({400.0F, 0.0F}); // on ground not joined to hers
		setWorkPriority(*world, entries.workRows, chopper, entries.findWorkRow("hauling"), kWorkForbidden);
		setWorkPriority(*world, entries.workRows, hauler, entries.findWorkRow("gathering"), kWorkForbidden);
		remember(chopper, {-2.0F, 0.0F}, "Oak", assets::CapabilityType::Harvestable);
		const EntityID box = makeStorageContainer({0.0F, 30.0F}, StoragePriority::Medium);
		world->getComponent<StorageConfiguration>(box)->setRule(
			StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 20}
		);
		wallIn(construction, {-4000, -4000}, {4000, 24000}, hauler);
		wallIn(construction, {-20000, -12000}, {-8000, 12000}, hauler);
		wallIn(construction, {8000, -12000}, {20000, 12000}, hauler);
		// Each wall of the colony makes the look dearer.
		for (std::int64_t wall = 0; wall < 150; ++wall) {
			const std::int64_t west = -30000 + ((wall % 30) * 2000);
			const std::int64_t south = 60000 + ((wall / 30) * 3000);
			const auto		   commit = construction.commitSegment(
				construction::test::landingFrame(), {west, south}, {west + 1000, south}, "Wood", "Standard", construction::kInvalidFoundation,
				construction.version()
			);
			ASSERT_TRUE(commit.ok());
			for (const auto id : commit.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
		}
		for (const auto& wall : construction.segments()) {
			world->getComponent<Memory>(chopper)->rememberSegment(static_cast<std::uint64_t>(wall.id));
		}
		std::vector<PlaceKey> keys;
		const auto			  lay = [&](glm::vec2 at, uint32_t units) {
			   const EntityID pile = world->createEntity();
			   ecs::setPosition(*world, pile, kLanding + at);
			   makeLoosePile(*world, pile, woodId, kLanding + at, units);
			   remember(chopper, at, "Wood", assets::CapabilityType::Carryable);
			   keys.push_back(placeKey(kLanding + at, woodId));
		};
		for (const float side : {-14.0F, 14.0F}) {
			for (int pile = 0; pile < 40; ++pile) {
				lay({side + (2.0F * static_cast<float>(pile % 4)) - 3.0F, -9.0F + (2.0F * static_cast<float>(pile / 4))}, 1);
			}
		}
		if (GetParam().north.has_value()) {
			lay({0.0F, *GetParam().north}, 20);
			if (!GetParam().isRefused) {
				keys.pop_back();
			}
		}
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		// What he found stands, whatever he has seen since.
		const auto hasNoWay = [&] {
			SourceReachMemo&		   his = *world->getComponent<SourceReachMemo>(hauler);
			const SourceReachMemo::Key now{
				.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = world->getComponent<Memory>(hauler)->beliefVersion
			};
			for (const PlaceKey& key : keys) {
				his.recordVerdict(key, now, 1);
			}
		};
		int cutting = 0;
		int cuts = 0;
		const auto felling = entries.findWorkRow("fell_trees");
		for (int update = 0; update < 120; ++update) {
			// A tree she began before she had asked about them all is set down, and only then may she start on another.
			if (update == 60 || update == 65) {
				setWorkPriority(*world, entries.workRows, chopper, felling, update == 60 ? kWorkForbidden : workPriorityOn());
			}
			hasNoWay();
			requestDecision(*getTask(chopper));
			world->update(kTick);
			cutting = running(chopper, "cut_and_leave") ? cutting + 1 : 0;
			cuts += cutting == 1;
		}
		EXPECT_EQ(cutting == 0, GetParam().north.has_value());
		if (GetParam().isFoundAtOnce) {
			EXPECT_EQ(cuts, 0);
		}
		// Which she asks about first next time goes by what came of it this time, so two games that differ there are not the same.
		// What nobody was refused she counts without a look.
		if (GetParam().isRefused) {
			const ecs::SimulationChecksum before = ecs::checksumOf(*world, nullptr, nullptr, nullptr);
			NoRoomPruning::forgetOwnWays(*world);
			EXPECT_EQ(before.partsUnlike(ecs::checksumOf(*world, nullptr, nullptr, nullptr)), std::vector{ecs::ChecksumPart::Routes});
		}
	}

	INSTANTIATE_TEST_SUITE_P(
		Wood,
		WoodByHerTest,
		::testing::Values(
			WoodByHer{.name = "None"},
			WoodByHer{.name = "Near", .north = 2.0F, .isFoundAtOnce = true},
			WoodByHer{.name = "Far", .north = 20.0F},
			WoodByHer{.name = "FarAndNobodyRefusedIt", .north = 20.0F, .isRefused = false, .isFoundAtOnce = true}
		),
		[](const auto& info) { return std::string(info.param.name); }
	);

	/// A cutter shut in who may not bring her goods in, by the row that is off.
	class ShutInCutterTest : public ClaimsOnRealRoutesTest, public ::testing::WithParamInterface<const char*> {};

	// What she leaves where she cuts it never goes to the storage container by her, so one outside her walls stops neither the
	// cutting nor its work row.
	TEST_P(ShutInCutterTest, CutsForAStorageContainerOutside) {
		world->registerSystem<StorageGoalSystem>();
		registerHarvestable("Oak", "Stone", 6, 6, 100.0F);
		assets::AssetDefinition oak = *assets::AssetRegistry::Get().getDefinition("Oak");
		oak.capabilities.harvestable->orderKind = "chop";
		assets::AssetRegistry::Get().registerTestDefinition(std::move(oak));
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		const EntityID				chopper = createColonist({0.0F, 0.0F});
		setWorkPriority(*world, entries.workRows, chopper, entries.findWorkRow(GetParam()), kWorkForbidden);
		const EntityID box = makeStorageContainer({12.0F, 0.0F}, StoragePriority::Medium);
		world->getComponent<StorageConfiguration>(box)->setRule(
			StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 30}
		);
		wallIn(construction, {-4000, -4000}, {4000, 4000}, chopper);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		remember(chopper, {-2.0F, 0.0F}, "Oak", assets::CapabilityType::Harvestable);
		// The container's goals are there before she may cut for them.
		const auto row = entries.findWorkRow("fell_trees");
		setWorkPriority(*world, entries.workRows, chopper, row, kWorkForbidden);
		for (int tick = 0; tick < 50; ++tick) {
			world->update(kTick);
		}
		setWorkPriority(*world, entries.workRows, chopper, row, {});
		Memory&					memory = *world->getComponent<Memory>(chopper);
		SourceReachMemo&		reach = *world->getComponent<SourceReachMemo>(chopper);
		const world::WorldPoint at = world->getComponent<Location>(chopper)->point;
		const float				radius = world->getComponent<AgentRadius>(chopper)->radiusMeters;
		reach.keep({.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = memory.beliefVersion}, 0);
		reach.recordGround(
			{.at = at, .radius = radius, .extent = nav->extentWalkedFrom(at, radius, {&memory.knownSegments, &memory.knownOpenings}, chopper)}
		);
		ASSERT_TRUE(reach.isShutIn());
		const OpenWorkCount open = countOpenWork(*world, entries);
		ASSERT_GT(open.open[row.index], 0U);
		EXPECT_EQ(WorkStalls(*world, entries, open).of(row).stall, WorkStall::YetToLook);
		bool cut = false;
		for (int tick = 0; tick < 50 && !cut; ++tick) {
			world->update(kTick);
			cut = running(chopper, "cut_and_leave");
		}
		EXPECT_TRUE(cut);
		ASSERT_TRUE(reach.isShutIn());
		ASSERT_TRUE(knowsNoWayTo(*world, reach, nav, EntityKey{box}, world->getComponent<Location>(box)->point));
	}

	INSTANTIATE_TEST_SUITE_P(RowsOff, ShutInCutterTest, ::testing::Values("hauling", "stock_materials"));

	// The only food he knows lies in a gap between two walls narrower than his disc: there is nowhere to stand
	// beside it, so it is no source, and no route is asked for it decision after decision.
	TEST_F(ClaimsOnRealRoutesTest, FoodWithNowhereToStandBesideItIsNoSourceAndNoRouteIsAsked) {
		for (const std::int64_t y : {2000, 2700}) {
			const auto commit =
				construction.commitSegment(construction::test::landingFrame(), {-3000, y}, {3000, y}, "Wood", "Standard", construction::kInvalidFoundation, construction.version());
			ASSERT_TRUE(commit.ok());
			for (const auto id : commit.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
		}
		const uint32_t	berryId = assets::AssetRegistry::Get().getDefNameId("Berry");
		const EntityID	colonist = createColonist({0.0F, 0.0F});
		world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		const glm::vec2 inTheGap{0.0F, 2.0F + 0.10F + 0.05F};
		const EntityID	pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding + inTheGap);
		makeLoosePile(*world, pile, berryId, kLanding + inTheGap, 5);
		remember(colonist, inTheGap, "Berry", assets::CapabilityType::Carryable);
		nav->finishPendingBuilds();
		ASSERT_TRUE(nav->hasMesh());
		ASSERT_TRUE(nav->standPointsBeside(kLanding + inTheGap, fromLanding(0.0F, 0.0F), world->getComponent<AgentRadius>(colonist)->radiusMeters).empty());

		const std::uint64_t asked = nav->routeStats().requests;
		for (int tick = 0; tick < 50; ++tick) {
			world->update(kTick);
			EXPECT_NE(getTask(colonist)->workTarget(), kLanding + inTheGap) << "tick " << tick;
		}
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 5U);
		EXPECT_LE(nav->routeStats().requests - asked, 10U) << "routes asked for food he cannot stand beside";
	}

	// Work on a mark carrying cargo follows the mark's goal as a region joins it and then lets it go: the chain, its
	// suspended record, and their InFlight claims move to the new root each time, so the cargo stays theirs and the root
	// left behind counts none of it.
	TEST_F(ChainClaimsTest, CargoOnAMarkFollowsItsGoalAsARegionJoinsAndLeaves) {
		MarkRegistry		  marks;
		const world::WorldPoint at = kLanding + glm::vec2{2.0F, 2.0F};
		const uint64_t		  markGoal = marks.mark({0}, woodId, at, 0.0).goalId;
		GoalTask			  build;
		build.destinationPosition = world::test::origin();
		build.type = GoalType::Build;
		build.owner = GoalOwner::ConstructionGoalSystem;
		build.destinationPosition = kLanding;
		const uint64_t umbrella = GoalTaskRegistry::Get().createGoal(std::move(build));

		Task task;
		task.instanceId = 5;
		task.chain.depth = 1;
		task.chain.entryKind = ChainEntryKind::Work;
		task.chain.goal.goalId = markGoal;
		task.chain.goal.rootGoalId = markGoal;
		task.chain.goal.item = woodId;
		ASSERT_TRUE(task.claims.push(Claim::inbound(9, woodId, 2)));
		ASSERT_TRUE(task.claims.push(Claim::inFlight(markGoal, woodId, 2)));
		task.load = {SuspendedWork{.instanceId = 3, .claimSeq = 3, .rootGoalId = markGoal, .goalId = markGoal, .itemDefNameId = woodId}};
		ASSERT_TRUE(task.load[0].claims.push(Claim::inbound(9, woodId, 1)));
		ASSERT_TRUE(task.load[0].claims.push(Claim::inFlight(markGoal, woodId, 1)));
		ASSERT_EQ(claimedCargo(task, markGoal, woodId), 3U);

		const MarkRegion site{.owner = 77, .rootGoalId = umbrella, .footprint = rectangleFootprint({0.0F, 0.0F}, {5.0F, 5.0F})};
		const std::vector<RegionThing> standing{{.kind = {0}, .defNameId = woodId, .position = at}};
		marks.keepRegion(site, standing, 1.0);
		followMovedRoots(task);
		EXPECT_EQ(task.chain.goal.goalId, markGoal) << "the same goal";
		EXPECT_EQ(task.chain.goal.rootGoalId, umbrella);
		EXPECT_EQ(task.load[0].rootGoalId, umbrella);
		EXPECT_EQ(claimedCargo(task, umbrella, woodId), 3U) << "the cargo is the work's under its new root";
		EXPECT_EQ(claimedCargo(task, markGoal, woodId), 0U) << "no phantom in flight toward the old root";
		EXPECT_EQ(taskCargo(task), 2U);

		marks.keepRegion(site, {}, 2.0);
		followMovedRoots(task);
		EXPECT_EQ(task.chain.goal.rootGoalId, markGoal);
		EXPECT_EQ(task.load[0].rootGoalId, markGoal);
		EXPECT_EQ(claimedCargo(task, markGoal, woodId), 3U);
		EXPECT_EQ(claimedCargo(task, umbrella, woodId), 0U);
		marks.clear();
	}

	// Following roots touches only work whose goal moved: a goal under a standing root, one whose parent is gone, and an
	// InFlight claim toward another root are all left as they were.
	TEST_F(ChainClaimsTest, FollowingRootsLeavesWhatDidNotMove) {
		GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const auto		  goal = [&goals](GoalType type, std::optional<uint64_t> parent) {
			   GoalTask made;
			made.destinationPosition = world::test::origin();
			made.type = type;
			made.owner = GoalOwner::ConstructionGoalSystem;
			made.parentGoalId = parent;
			made.destinationPosition = kLanding;
			return goals.createGoal(std::move(made));
		};
		const auto workOn = [&](uint64_t goalId, uint64_t root) {
			Task task;
			task.instanceId = 5;
			task.chain.depth = 1;
			task.chain.entryKind = ChainEntryKind::Work;
			task.chain.goal.goalId = goalId;
			task.chain.goal.rootGoalId = root;
			task.chain.goal.item = woodId;
			EXPECT_TRUE(task.claims.push(Claim::inbound(9, woodId, 2)));
			EXPECT_TRUE(task.claims.push(Claim::inFlight(root, woodId, 2)));
			return task;
		};
		const uint64_t build = goal(GoalType::Build, std::nullopt);

		Task stable = workOn(goal(GoalType::Harvest, build), build);
		followMovedRoots(stable);
		EXPECT_EQ(stable.chain.goal.rootGoalId, build);
		EXPECT_EQ(claimedCargo(stable, build, woodId), 2U) << "a goal under a standing root keeps its claims";

		constexpr uint64_t kGoneRoot = 999;
		Task orphaned = workOn(goal(GoalType::Harvest, kGoneRoot), kGoneRoot);
		followMovedRoots(orphaned);
		EXPECT_EQ(orphaned.chain.goal.rootGoalId, kGoneRoot) << "a broken parent chain reads as the root gone, not moved";
		EXPECT_EQ(claimedCargo(orphaned, kGoneRoot, woodId), 2U);

		const uint64_t moved = goal(GoalType::Marked, std::nullopt);
		const uint64_t other = goal(GoalType::Build, std::nullopt);
		Task carrying = workOn(moved, moved);
		ASSERT_TRUE(carrying.claims.push(Claim::inFlight(other, stoneId, 3)));
		goals.reparentGoal(moved, build, std::nullopt);
		followMovedRoots(carrying);
		EXPECT_EQ(carrying.chain.goal.rootGoalId, build);
		const bool otherKept = std::ranges::any_of(carrying.claims, [&](const Claim& claim) {
			return claim.kind() == ClaimKind::InFlight && claim.target().goalId() == other && claim.itemDefNameId() == stoneId;
		});
		EXPECT_TRUE(otherKept) << "an InFlight toward another root stays where it was";
	}

	// =============================================================================
	// The player's work table in the decision (ecs/WorkPriorities.h): a row switched off is not offered, and a row's
	// priority weighs its work against the rest of its rung and one source of goods against another.
	// =============================================================================

	class WorkTableDecisionTest : public CraftFromStorageTest {
	  protected:
		static assets::EntryHandle<assets::WorkRow> rowNamed(std::string_view id) {
			const auto row = ecs::testing::shippedEntries().findWorkRow(id);
			EXPECT_TRUE(row.valid()) << id;
			return row;
		}

		void set(EntityID colonist, std::string_view row, WorkPrioritySetting setting) {
			setWorkPriority(*world, ecs::testing::shippedEntries().workRows, colonist, rowNamed(row), setting);
		}

		[[nodiscard]] std::size_t optionsOn(EntityID colonist, std::string_view chain) const {
			return static_cast<std::size_t>(std::ranges::count(
				world->getComponent<DecisionTrace>(colonist)->options, ecs::testing::shippedEntries().findChain(chain), &EvaluatedOption::chain
			));
		}

		void registerTree(
			const std::string& name, const std::string& yield, uint32_t amount = 2, const char* cut = "chop", const char* tool = ""
		) {
			assets::AssetDefinition def;
			def.defName = name;
			def.label = name;
			def.capabilities.harvestable = assets::HarvestableCapability{};
			def.capabilities.harvestable->yieldDefName = yield;
			def.capabilities.harvestable->amountMin = amount;
			def.capabilities.harvestable->amountMax = amount;
			def.capabilities.harvestable->durability = 100.0F;
			def.capabilities.harvestable->orderKind = cut;
			def.capabilities.harvestable->requiredToolType = tool;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
		}

		/// The world as the test began.
		void startOver() {
			TearDown();
			shippedChains = {};
			SetUp();
		}

		/// Run frames, nobody arriving, until `done` holds.
		template <typename Done> bool runStill(Done done, int maxFrames = 200) {
			for (int frame = 0; frame < maxFrames && !done(); ++frame) {
				world->update(0.016F);
			}
			return done();
		}
	};

	/// A storage container short of its minimum of Stone, against a building site beside the colonist.
	class RefillAgainstWorkTest : public WorkTableDecisionTest {
	  protected:
		static constexpr uint32_t kMinimum = 8;

		EntityID boxOf(glm::vec2 at, uint32_t held, StoragePriority level, uint32_t minimum = kMinimum) {
			const EntityID box = ruledStorageContainer(
				at,
				{StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .priority = level, .minAmount = minimum}}
			);
			addItem(*world->getComponent<Inventory>(box), "Stone", held);
			ecs::storageChanged(*world);
			return box;
		}

		/// A colonist on his way to the site beside him.
		EntityID createBuilder() {
			buildSite({0.0F, 1.0F}, {{0.0F, 0.5F}});
			const EntityID builder = createColonist({0.0F, 0.0F});
			decide(builder);
			EXPECT_TRUE(running(builder, "build"));
			return builder;
		}

		void stonesAt(EntityID colonist, glm::vec2 at) {
			makePile(at, stoneId, 20);
			remember(colonist, at, "Stone", assets::CapabilityType::Carryable);
		}

		/// The goal systems poll and he decides, arriving nowhere.
		void letHimDecide() {
			runStill([] { return false; }, 200);
		}

		/// Whether he leaves the site for a trip of `meters` that fills a container holding `held`.
		[[nodiscard]] bool leavesToFill(uint32_t held, StoragePriority level, float meters) {
			startOver();
			const EntityID builder = createBuilder();
			boxOf({meters, 0.0F}, held, level);
			stonesAt(builder, {meters * 0.5F, 0.0F});
			letHimDecide();
			return running(builder, "haul_from_pile");
		}
	};

	// The distances are the design's (hauling-priority.md, Against other work), which the numbers in priority-tuning.xml give.
	TEST_F(RefillAgainstWorkTest, HowFarARefillTakesHimFromHisWorkGoesByWhatIsMissingAndItsLevel) {
		struct Case {
			StoragePriority level;
			uint32_t		held;
			float			meters;
		};
		for (const Case& each : std::initializer_list<Case>{
				 {StoragePriority::Low, 6, 20.0F},
				 {StoragePriority::Low, 0, 120.0F},
				 {StoragePriority::Medium, 6, 100.0F},
				 {StoragePriority::Medium, 4, 150.0F},
				 {StoragePriority::Medium, 0, 300.0F},
				 {StoragePriority::High, 6, 260.0F},
				 {StoragePriority::High, 0, 660.0F},
			 }) {
			SCOPED_TRACE(::testing::Message() << storagePriorityToString(each.level) << " holding " << each.held);
			float wins = 1.0F;
			float loses = 1500.0F;
			ASSERT_TRUE(leavesToFill(each.held, each.level, wins));
			ASSERT_FALSE(leavesToFill(each.held, each.level, loses));
			while (loses - wins > 1.0F) {
				const float between = (wins + loses) * 0.5F;
				(leavesToFill(each.held, each.level, between) ? wins : loses) = between;
			}
			EXPECT_NEAR(wins, each.meters, 3.0F + (each.meters * 0.03F));
		}
	}

	TEST_F(RefillAgainstWorkTest, StockingPastTheMinimumAndAShortageUnderAQuarterWaitForHisWork) {
		EXPECT_FALSE(leavesToFill(kMinimum, StoragePriority::Critical, 3.0F));
		EXPECT_FALSE(leavesToFill(kMinimum - 1, StoragePriority::Critical, 3.0F));
		EXPECT_TRUE(leavesToFill(kMinimum - 2, StoragePriority::Critical, 3.0F));
	}

	// He cuts for it as he hauls for it.
	TEST_F(RefillAgainstWorkTest, HeLeavesHisWorkToCutForAShortContainer) {
		registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
		const EntityID builder = createBuilder();
		boxOf({10.0F, 0.0F}, 0, StoragePriority::Medium);
		remember(builder, {8.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
		letHimDecide();
		EXPECT_TRUE(running(builder, "cut_and_carry_in"));
	}

	// Empty, it is worth a trip of 200 m, and with a quarter missing it isn't. Begun when empty it is filled to its minimum all
	// the same, and what is taken out after that sends nobody until a quarter is gone, and then only from nearby.
	TEST_F(RefillAgainstWorkTest, ARefillGoesOnUntilTheMinimumIsMetAndIsNotBegunAgainForOneStone) {
		ASSERT_FALSE(leavesToFill(6, StoragePriority::Medium, 200.0F));
		startOver();
		const EntityID builder = createBuilder();
		const EntityID box = boxOf({200.0F, 0.0F}, 0, StoragePriority::Medium);
		letHimDecide();
		ASSERT_TRUE(running(builder, "build")) << "he knows of no stones";
		addItem(*world->getComponent<Inventory>(box), "Stone", 6);
		ecs::storageChanged(*world);
		stonesAt(builder, {100.0F, 0.0F});
		letHimDecide();
		EXPECT_TRUE(running(builder, "haul_from_pile")) << "he left it two short";

		addItem(*world->getComponent<Inventory>(box), "Stone", 2);
		ecs::storageChanged(*world);
		letHimDecide();
		EXPECT_TRUE(running(builder, "build")) << "others have met it, and he has nothing on him for it";
		startOver();
		const EntityID other = createBuilder();
		const EntityID full = boxOf({200.0F, 0.0F}, kMinimum, StoragePriority::Medium);
		stonesAt(other, {100.0F, 0.0F});
		letHimDecide();
		for (const uint32_t taken : {1U, 1U}) {
			takeOut(full, "Stone", taken);
			letHimDecide();
			EXPECT_TRUE(running(other, "build"));
		}
	}

	// What he has picked up for the container goes in, though work he could do turns up beside him.
	TEST_F(RefillAgainstWorkTest, GoodsInHisHandsForAShortContainerGoInBeforeNewWork) {
		const EntityID hauler = createColonist({0.0F, 0.0F});
		const EntityID box = boxOf({400.0F, 0.0F}, 6, StoragePriority::Medium);
		stonesAt(hauler, {0.0F, 0.0F});
		ASSERT_TRUE(runStill([&] { return carried(hauler, "Stone") > 0; }, 600));
		buildSite({0.0F, 1.0F}, {{0.0F, 0.5F}});
		letHimDecide();
		EXPECT_FALSE(running(hauler, "build"));
		ASSERT_TRUE(runUntil([&] { return stored(box, "Stone") >= kMinimum; }));
		EXPECT_TRUE(runUntil([&] { return running(hauler, "build"); })) << "and then he builds";
	}

	/// Sticks nobody is short of fill a builder's pack, bound for a container 30 m off, and wait while he builds.
	class FullPackRefillTest : public RefillAgainstWorkTest {
	  protected:
		static constexpr glm::vec2 kSticksGoTo{0.0F, 30.0F};

		EntityID sticksBox = kInvalidEntity;

		/// Full of sticks, each from a pile where he stands. A `minimum` is what he lifts them for, and others meet it before he builds.
		std::vector<EntityID> fullBuilders(const std::vector<glm::vec2>& at, uint32_t minimum = 0) {
			sticksBox = ruledStorageContainer(
				kSticksGoTo, {StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = minimum}}
			);
			std::vector<EntityID> builders;
			for (const glm::vec2 place : at) {
				builders.push_back(createColonist(place));
				makePile(place, stickId, 40);
				remember(builders.back(), place, "Stick", assets::CapabilityType::Carryable);
			}
			EXPECT_TRUE(runStill([&] { return std::ranges::all_of(builders, [&](EntityID each) { return carried(each, "Stick") > 0; }); }, 600));
			if (minimum > 0) {
				addItem(*world->getComponent<Inventory>(sticksBox), "Stick", minimum);
				ecs::storageChanged(*world);
				for (const EntityID builder : builders) {
					getTask(builder)->clear(); // as after a need, or he would finish the delivery
				}
			}
			std::vector<glm::vec2> spots;
			for (const EntityID builder : builders) {
				Inventory& his = *world->getComponent<Inventory>(builder);
				his.maxCapacity = his.usedSlots();
				EXPECT_EQ(ecs::pickupUnitsThatFit(his, assets::AssetRegistry::Get(), "Stone", 0.0F), 0U);
				spots.push_back({static_cast<float>(spots.size()), 0.5F});
			}
			buildSite({0.0F, 1.0F}, spots);
			letHimDecide();
			for (const EntityID builder : builders) {
				EXPECT_TRUE(running(builder, "build"));
			}
			return builders;
		}

		[[nodiscard]] bool takesSticksIn(EntityID builder) { return getTask(builder)->chain.destination.entity() == sticksBox; }
	};

	// An empty container may be worth leaving the site for, but he can lift no stone for it, so the sticks go in first. One too far
	// off, the walk with the sticks counted, or with no stone he knows of, leaves them waiting.
	TEST_F(FullPackRefillTest, WhatIsInTheWayOfARefillGoesInFirst) {
		struct Case {
			float meters;
			bool  knowsStones;
			bool  leaves;
			uint32_t sticksMinimum = 0;
		};
		for (const Case& each :
			 {Case{20.0F, true, true}, Case{20.0F, false, false}, Case{240.0F, true, true}, Case{240.0F, true, true, 20}, Case{290.0F, true, false}}) {
			SCOPED_TRACE(::testing::Message() << each.meters << (each.knowsStones ? "" : ", no stones") << ", minimum " << each.sticksMinimum);
			startOver();
			const EntityID builder = fullBuilders({{0.0F, 0.0F}}, each.sticksMinimum).front();
			boxOf({each.meters, 0.0F}, 0, StoragePriority::Medium);
			if (each.knowsStones) {
				stonesAt(builder, {each.meters * 0.5F, 0.0F});
			}
			letHimDecide();
			EXPECT_EQ(running(builder, "build"), !each.leaves);
			EXPECT_EQ(takesSticksIn(builder), each.leaves);
			if (!each.leaves) {
				continue;
			}
			const auto& next = world->getComponent<DecisionTrace>(builder)->next;
			ASSERT_TRUE(next.has_value()) << "the others can't see what he goes for";
			EXPECT_EQ(next->item, stoneId);
			// The refill looks dearer from where he is with the sticks, and he goes on.
			for (int decision = 0; decision < 40; ++decision) {
				requestDecision(*getTask(builder));
				world->update(0.016F);
				ASSERT_TRUE(takesSticksIn(builder)) << decision;
			}
			if (each.meters < 100.0F) {
				EXPECT_TRUE(runUntil([&] { return running(builder, "haul_from_pile"); })) << "and then he goes for the stones";
			}
		}
	}

	// With room there for some of the sticks he would be as full after as before.
	TEST_F(FullPackRefillTest, WhatTakesOnlySomeMakesNoRoom) {
		const EntityID builder = fullBuilders({{0.0F, 0.0F}}).front();
		world->getComponent<StorageConfiguration>(sticksBox)->setRule(
			StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .maxAmount = 5}
		);
		ecs::storageChanged(*world);
		boxOf({20.0F, 0.0F}, 0, StoragePriority::Medium);
		stonesAt(builder, {10.0F, 0.0F});
		letHimDecide();
		EXPECT_TRUE(running(builder, "build"));
	}

	// Planks left of a site are on him too, with a container for them nearer than the one for the sticks.
	TEST_F(FullPackRefillTest, WhatIsLeftOfASiteDoesNotStandInTheSticksPlace) {
		registerItem("Plank", 1, 0.2F);
		const EntityID builder = fullBuilders({{0.0F, 0.0F}}).front();
		Inventory&	   his = *world->getComponent<Inventory>(builder);
		++his.maxCapacity;
		addItem(his, "Plank", 5);
		getTask(builder)->abandon(assets::AssetRegistry::Get().getDefNameId("Plank"), 5);
		his.maxCapacity = his.usedSlots();
		ruledStorageContainer({0.0F, 10.0F}, {StorageRule{.defName = "Plank", .category = assets::ItemCategory::RawMaterial}});
		boxOf({20.0F, 0.0F}, 0, StoragePriority::Medium);
		stonesAt(builder, {10.0F, 0.0F});
		letHimDecide();
		EXPECT_TRUE(takesSticksIn(builder));
	}

	// The sticks go where they would go anyway, and that walk is the one weighed.
	TEST_F(FullPackRefillTest, TheWalkToTheContainerHeWouldChooseCounts) {
		for (const float farAway : {100.0F, 290.0F}) {
			SCOPED_TRACE(farAway);
			startOver();
			const EntityID builder = fullBuilders({{0.0F, 0.0F}}).front();
			const EntityID critical = ruledStorageContainer(
				{0.0F, -farAway}, {StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Critical}}
			);
			boxOf({20.0F, 0.0F}, 0, StoragePriority::Medium);
			stonesAt(builder, {10.0F, 0.0F});
			letHimDecide();
			EXPECT_EQ(getTask(builder)->chain.destination.entity() == critical, farAway < 200.0F);
			EXPECT_EQ(running(builder, "build"), farAway > 200.0F);
		}
	}

	// The load of one covers what is missing, so the other builds on.
	TEST_F(FullPackRefillTest, OnlyOneOfTwoMakesRoom) {
		const std::vector<EntityID> builders = fullBuilders({{0.0F, 0.0F}, {1.0F, 0.0F}});
		boxOf({20.0F, 0.0F}, 0, StoragePriority::Medium);
		for (const EntityID builder : builders) {
			stonesAt(builder, {10.0F, 0.0F});
		}
		letHimDecide();
		for (int decision = 0; decision < 40; ++decision) {
			for (const EntityID builder : builders) {
				requestDecision(*getTask(builder));
			}
			world->update(0.016F);
			ASSERT_EQ(std::ranges::count_if(builders, [&](EntityID each) { return takesSticksIn(each); }), 1) << decision;
			ASSERT_EQ(std::ranges::count_if(builders, [&](EntityID each) { return running(each, "build"); }), 1) << decision;
		}
	}

	// A thing to install goes before the rest of his work, and before what would make room for a refill too.
	TEST_F(FullPackRefillTest, AThingToInstallGoesFirst) {
		registerItem("Shelf", 2, 12.0F);
		const EntityID builder = fullBuilders({{0.0F, 0.0F}}).front();
		const EntityID shelf = world->createEntity();
		ecs::setPosition(*world, shelf, fromLanding(3.0F, -3.0F));
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = fromLanding(8.0F, -3.0F)});
		boxOf({20.0F, 0.0F}, 0, StoragePriority::Medium);
		stonesAt(builder, {10.0F, 0.0F});
		for (int decision = 0; decision < 40; ++decision) {
			requestDecision(*getTask(builder));
			world->update(0.016F);
			ASSERT_FALSE(takesSticksIn(builder)) << decision;
		}
		EXPECT_TRUE(running(builder, "place_packaged"));
	}

	// The order of the refills themselves is as it was: the one that scores best of those that beat the work.
	TEST_F(RefillAgainstWorkTest, OfTwoRefillsThatBeatHisWorkTheUsualScoreDecides) {
		const EntityID builder = createBuilder();
		boxOf({10.0F, 0.0F}, 0, StoragePriority::Low);
		const EntityID medium = boxOf({0.0F, 10.0F}, 6, StoragePriority::Medium);
		stonesAt(builder, {2.0F, 0.0F});
		letHimDecide();
		ASSERT_TRUE(running(builder, "haul_from_pile"));
		EXPECT_EQ(getTask(builder)->chain.destination.entity(), medium);
	}

	// Twenty beyond the limit cost less apiece than the one to cut near by, which alone is worth leaving his work for.
	TEST_F(RefillAgainstWorkTest, ACheaperPileBeyondTheLimitDoesNotHideANearCut) {
		ASSERT_FALSE(leavesToFill(4, StoragePriority::Medium, 200.0F));
		startOver();
		const EntityID builder = createBuilder();
		boxOf({10.0F, 0.0F}, 20, StoragePriority::Medium, 40);
		registerHarvestable("StoneRock", "Stone", 1, 1, /*durability=*/10.0F);
		remember(builder, {-25.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
		stonesAt(builder, {-95.0F, 0.0F});
		letHimDecide();
		EXPECT_TRUE(running(builder, "haul_from_pile"));
	}

	TEST_F(RefillAgainstWorkTest, ALoweredMinimumIsWeighedAfresh) {
		const EntityID builder = createBuilder();
		const EntityID box = boxOf({200.0F, 0.0F}, 2, StoragePriority::Medium, 20);
		letHimDecide();
		ASSERT_TRUE(world->hasComponent<MinimumsBeingMet>(box));
		setMinimum(box, "Stone", 3);
		stonesAt(builder, {100.0F, 0.0F});
		letHimDecide();
		EXPECT_TRUE(running(builder, "build")) << "one of three is missing, and nine in ten no longer";
	}

	TEST_F(RefillAgainstWorkTest, ACategoryShortOfItsTotalIsWeighedByThat) {
		const EntityID builder = createBuilder();
		const EntityID box = ruledStorageContainer(
			{60.0F, 0.0F}, {StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 8}}
		);
		stonesAt(builder, {30.0F, 0.0F});
		letHimDecide();
		EXPECT_TRUE(running(builder, "haul_from_pile"));
		ASSERT_TRUE(world->hasComponent<MinimumsBeingMet>(box));
		addItem(*world->getComponent<Inventory>(box), "Stick", 8);
		ecs::storageChanged(*world);
		letHimDecide();
		EXPECT_FALSE(world->hasComponent<MinimumsBeingMet>(box));
	}

	/// Goods for a storage container at (200, 0), with somebody who knows of them at (0, 0).
	class StockingDistanceTest : public RefillAgainstWorkTest {
	  protected:
		static constexpr float kBoxAt = 200.0F;

		/// Whether somebody goes for a pile `meters` short of the container, which keeps `minimum` and is empty.
		[[nodiscard]] bool goesForPile(float meters, uint32_t minimum) {
			startOver();
			const EntityID hauler = createColonist({0.0F, 0.0F});
			boxOf({kBoxAt, 0.0F}, 0, StoragePriority::Critical, minimum);
			stonesAt(hauler, {kBoxAt - meters, 0.0F});
			letHimDecide();
			return running(hauler, "haul_from_pile");
		}

		/// The same for stones in a Low container.
		[[nodiscard]] bool goesForStored(float meters, uint32_t minimum) {
			startOver();
			const EntityID hauler = createColonist({0.0F, 0.0F});
			boxOf({kBoxAt, 0.0F}, 0, StoragePriority::Critical, minimum);
			storageHolding({kBoxAt - meters, 0.0F}, "Stone", 20, {hauler}, StoragePriority::Low);
			ecs::storageChanged(*world);
			letHimDecide();
			return running(hauler, "haul_from_container");
		}
	};

	// Without it somebody walks across the map for one stone nobody needs, or a minimum far from everything is never met.
	TEST_F(StockingDistanceTest, StockingTakesWhatLiesNearTheContainerAndARefillGoesFarther) {
		EXPECT_TRUE(goesForPile(49.0F, 0)) << "150 m from him, and near the container";
		EXPECT_FALSE(goesForPile(51.0F, 0));
		EXPECT_FALSE(goesForPile(199.0F, 0)) << "beside him, and far from the container";
		EXPECT_TRUE(goesForPile(199.0F, 8));
		EXPECT_TRUE(goesForStored(49.0F, 0));
		EXPECT_FALSE(goesForStored(51.0F, 0));
		EXPECT_TRUE(goesForStored(199.0F, 8));
	}

	// Without it the far pile, which he meets first, hides the one he may haul.
	TEST_F(StockingDistanceTest, AFarPileBesideHimDoesNotHideOneNearTheContainer) {
		const EntityID hauler = createColonist({0.0F, 0.0F});
		boxOf({kBoxAt, 0.0F}, 0, StoragePriority::Medium, 0);
		stonesAt(hauler, {2.0F, 0.0F});
		stonesAt(hauler, {kBoxAt - 20.0F, 0.0F});
		letHimDecide();
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		EXPECT_EQ(getTask(hauler)->chain.source.position, kLanding + glm::vec2(kBoxAt - 20.0F, 0.0F));
	}

	// Without it a minimum set goes unnoticed while the answer from before it is kept.
	TEST_F(StockingDistanceTest, AMinimumSetLaterSendsHimFarther) {
		const EntityID hauler = createColonist({0.0F, 0.0F});
		const EntityID box = boxOf({kBoxAt, 0.0F}, 0, StoragePriority::Medium, 0);
		stonesAt(hauler, {2.0F, 0.0F});
		letHimDecide();
		ASSERT_FALSE(running(hauler, "haul_from_pile"));
		setMinimum(box, "Stone", 8);
		letHimDecide();
		EXPECT_TRUE(running(hauler, "haul_from_pile"));
	}

	// Without it a trip for one container's minimum goes on for another that is short of nothing.
	TEST_F(StockingDistanceTest, ATripGoesOnForTheContainerItBeganForAlone) {
		const EntityID hauler = createColonist({0.0F, 0.0F});
		const EntityID box = boxOf({kBoxAt, 0.0F}, 0, StoragePriority::Medium, 8);
		boxOf({kBoxAt, 5.0F}, 0, StoragePriority::Medium, 0);
		stonesAt(hauler, {2.0F, 0.0F});
		letHimDecide();
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		world->getComponent<StorageConfiguration>(box)->refuseItem("Stone", assets::ItemCategory::RawMaterial);
		ecs::storageChanged(*world);
		letHimDecide();
		EXPECT_FALSE(running(hauler, "haul_from_pile"));
	}

	// Without it the Work table tells of hauling that nobody will do.
	TEST_F(StockingDistanceTest, TheWorkTableCountsNoneThatIsTooFar) {
		const EntityID hauler = createColonist({0.0F, 0.0F});
		world->addComponent<PlayerControlled>(hauler, PlayerControlled{});
		const EntityID box = boxOf({kBoxAt, 0.0F}, 0, StoragePriority::Medium, 0);
		stonesAt(hauler, {2.0F, 0.0F});
		storageHolding({100.0F, 0.0F}, "Stone", 20, {hauler}, StoragePriority::Low);
		ecs::storageChanged(*world);
		const auto isCounted = [&] {
			letHimDecide();
			const OpenWorkCount count = countOpenWork(*world, ecs::testing::shippedEntries());
			return std::ranges::any_of(count.work, [&](const OpenWork& each) {
				const GoalTask* root = GoalTaskRegistry::Get().getGoal(each.rootGoalId);
				return root != nullptr && root->destinationEntity == box;
			});
		};
		EXPECT_FALSE(isCounted());
		for (auto [pile, stack] : world->view<ResourceStack>()) {
			stack.askedFor = true;
		}
		EXPECT_TRUE(isCounted());
		for (auto [pile, stack] : world->view<ResourceStack>()) {
			stack.askedFor = false;
		}
		setMinimum(box, "Stone", 8);
		EXPECT_TRUE(isCounted());
		setMinimum(box, "Stone", 0);
		stonesAt(hauler, {kBoxAt - 20.0F, 0.0F});
		EXPECT_TRUE(isCounted());
	}

	// Without it what he holds stays on him for good.
	TEST_F(StockingDistanceTest, WhatHeHasAlreadyIsBroughtInFromAnywhere) {
		const EntityID hauler = createColonist({0.0F, 0.0F});
		boxOf({kBoxAt, 0.0F}, 0, StoragePriority::Medium, 0);
		addItem(*world->getComponent<Inventory>(hauler), "Stone", 3);
		letHimDecide();
		EXPECT_TRUE(running(hauler, "carry_in"));
	}

	class SeedFromAfarTest : public StockingDistanceTest {
	  protected:
		std::optional<fields::FieldStore> store;
		fields::WorkedGround			  worked;
	};

	// Without it the seed cut for a field lies by the plants for good, or is fetched from afar with enough in storage.
	TEST_F(SeedFromAfarTest, SeedAFieldLacksIsHauledInFromAfarAndNoLongerOnceNoneDoes) {
		const uint32_t	  crop = ecs::test::defineCrop();
		const std::string seed = ecs::test::kSeed;
		store.emplace(fields::test::kRules);
		auto& strips = world->registerSystem<StripSystem>();
		strips.setFields(&*store, &worked);
		strips.setGroundTaken([](EntityID) { return std::span<const TileGround>{}; });
		const auto added = store->add(construction::test::landingFrame(), {{0, 0}, {20'000, 0}, {20'000, 1'000}, {0, 1'000}}, 0);
		ASSERT_EQ(added.refusal, "");
		ASSERT_EQ(store->setCrop(added.id, crop), "");
		store->setEntity(added.id, world->createEntity());

		const EntityID hauler = createColonist({0.0F, 0.0F});
		const EntityID box = ruledStorageContainer({kBoxAt, 0.0F}, {StorageRule{.defName = seed, .category = assets::ItemCategory::Food}});
		makePile({kBoxAt - 100.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId(seed), 5);
		remember(hauler, {kBoxAt - 100.0F, 0.0F}, ecs::test::kSeed, assets::CapabilityType::Carryable);
		ecs::storageChanged(*world);
		letHimDecide();
		EXPECT_TRUE(running(hauler, "haul_from_pile"));

		ecs::test::setSeedIn(*world, box, 10); // all the field wants
		ecs::storageChanged(*world);
		letHimDecide();
		EXPECT_TRUE(running(hauler, "haul_from_pile")) << "he turned back halfway";

		getTask(hauler)->clear();
		letHimDecide();
		EXPECT_FALSE(running(hauler, "haul_from_pile"));
	}

	// Without it the seed in the container a sower draws on is topped up again and again, and never sown.
	TEST_F(SeedFromAfarTest, AFieldIsSownBeforeTheContainerItsSeedIsInIsFilled) {
		const uint32_t					crop = ecs::test::defineCrop();
		const geometry::Ring			outline{{0, 0}, {10'000, 0}, {10'000, 1'000}, {0, 1'000}};
		const world::Frame				frame = construction::test::landingFrame();
		const std::array<TileGround, 1> ground{{{.corners = frame.ring(outline), .known = true}}};
		store.emplace(fields::test::kRules);
		world->registerSystem<WeatherSystem>(ecs::test::planetAt(120, 0));
		world->registerSystem<CropSystem>().setFields(&*store, &worked);
		auto& strips = world->registerSystem<StripSystem>();
		strips.setFields(&*store, &worked);
		strips.setGroundTaken([&ground](EntityID) { return std::span<const TileGround>(ground); });
		const auto added = store->add(frame, outline, 0);
		ASSERT_EQ(added.refusal, "");
		ASSERT_EQ(store->setCrop(added.id, crop), "");
		const EntityID field = world->createEntity();
		store->setEntity(added.id, field);
		worked.join(fields::axesOf(store->all().front()), {{outline, {}}});
		GoalTask root;
		root.type = GoalType::Field;
		root.owner = GoalOwner::ConstructionGoalSystem;
		root.destinationEntity = field;
		root.destinationPosition = kLanding;
		root.status = GoalStatus::Blocked;
		GoalTaskRegistry::Get().createGoal(std::move(root));

		const EntityID sower = createColonist({-2.0F, 0.5F});
		const EntityID box = ruledStorageContainer(
			{3.0F, -3.0F},
			{StorageRule{.defName = ecs::test::kSeed, .category = assets::ItemCategory::Food, .priority = StoragePriority::High, .minAmount = 20}}
		);
		remember(sower, {3.0F, -3.0F}, "StorageContainer", assets::CapabilityType::Storage);
		ecs::test::setSeedIn(*world, box, 5);
		makePile({2.0F, -3.0F}, assets::AssetRegistry::Get().getDefNameId(ecs::test::kSeed), 20);
		remember(sower, {2.0F, -3.0F}, ecs::test::kSeed, assets::CapabilityType::Carryable);
		ecs::storageChanged(*world);
		letHimDecide();
		EXPECT_TRUE(running(sower, "sow"));
	}

	struct SwitchedOffWork {
		const char* name;
		const char* row;
		const char* chain;
		bool		begun = false; // he is there and at it, not on his way
	};

	class SwitchedOffWorkTest : public WorkTableDecisionTest, public ::testing::WithParamInterface<SwitchedOffWork> {};

	// Work under way stops within a decision of its row being switched off, the row itself or one above it, and is not
	// offered again until the player switches it back on.
	TEST_P(SwitchedOffWorkTest, SwitchedOffWorkStopsAndIsNotOffered) {
		const SwitchedOffWork& work = GetParam();
		const std::string	   name = work.name;
		registerTree("StickTree", "Stick");
		const EntityID colonist = createColonist({0.0F, 0.0F});
		if (name == "build") {
			buildSite({10.0F, 0.0F}, {{8.0F, 0.0F}});
		} else if (name == "craft") {
			const EntityID station = makeStation({10.0F, 0.0F}, {{"Stone", 1}}, 1);
			addItem(*world->getComponent<Inventory>(station), "Stone", 1);
		} else if (name == "haul") {
			ruledStorageContainer({10.0F, 0.0F}, storageBoxRules());
			makePile({5.0F, 0.0F}, stoneId, 3);
			remember(colonist, {5.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		} else {
			makeStation({10.0F, 0.0F}, {{"Stick", 2}}, 1);
			remember(colonist, {5.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		}
		ASSERT_TRUE(runStill([&] { return running(colonist, work.chain); }));
		if (work.begun) {
			arriveEveryone();
			ASSERT_TRUE(runStill([&] { return world->getComponent<Action>(colonist)->isActive(); }));
		}

		set(colonist, work.row, kWorkForbidden);
		ASSERT_TRUE(runStill([&] { return !running(colonist, work.chain); })) << "he went on with work switched off";
		EXPECT_EQ(optionsOn(colonist, work.chain), 0U);
		clearWorkPriority(*world, ecs::testing::shippedEntries().workRows, colonist, rowNamed(work.row));
		EXPECT_TRUE(runStill([&] { return running(colonist, work.chain); }));

		const auto& rows = ecs::testing::shippedEntries().workRows;
		auto		top = rowNamed(work.row);
		while (rows[top.index].parent.valid()) {
			top = rows[top.index].parent;
		}
		set(colonist, rows[top.index].id, kWorkForbidden);
		EXPECT_TRUE(runStill([&] { return !running(colonist, work.chain); })) << "switched off by the group above";
	}

	INSTANTIATE_TEST_SUITE_P(
		EachWork,
		SwitchedOffWorkTest,
		::testing::Values(
			SwitchedOffWork{"cut", "fell_trees", "cut_and_carry_in"},
			SwitchedOffWork{"cut_begun", "fell_trees", "cut_and_carry_in", true},
			SwitchedOffWork{"haul", "stock_materials", "haul_from_pile"},
			SwitchedOffWork{"craft", "crafting", "craft_at_station", true},
			SwitchedOffWork{"build", "raise_structures", "build"}
		),
		[](const ::testing::TestParamInfo<SwitchedOffWork>& info) { return std::string(info.param.name); }
	);

	enum class Cancel : uint8_t { RowOff, LeftColony, Bumped, GoalGone, RootGone, NowhereToStand };

	struct CanceledWork {
		const char* name;
		bool		crafts; // at a craft, or at a cut
		Cancel		cancel;
		bool		stops; // or the decision lets him finish
	};

	/// Somebody well into a long craft or cut.
	class WhileHeActsTest : public WorkTableDecisionTest {
	  protected:
		static constexpr float kUpdate = ticks::kSeconds;

		[[nodiscard]] uint64_t decisions() const { return ai->decisionCounts().total(MoverKind::Colonist).made; }
		[[nodiscard]] uint64_t decisionsFor(DecisionCause cause) const { return ai->decisionCounts().of(MoverKind::Colonist, cause).made; }

		EntityID crafter() {
			const EntityID station = makeStation({10.0F, 0.0F}, {{"Stone", 1}}, 1, "Berry", 1.0e6F);
			addItem(*world->getComponent<Inventory>(station), "Stone", 1);
			return begun("craft_at_station");
		}

		EntityID cutter() {
			registerHarvestable("SlowStickTree", "Stick", 2, 2, /*durability=*/10000.0F);
			makeStation({10.0F, 0.0F}, {{"Stick", 2}}, 1);
			return begun("cut_and_carry_in");
		}

		/// Until he has decided on his action and nothing more is due.
		void untilHeIsSettled() {
			const auto updatesDeciding = [&] {
				const uint64_t before = decisions();
				world->update(kUpdate);
				return decisions() != before;
			};
			int quiet = 0;
			for (int update = 0; update < 100 && quiet < 5; ++update) {
				quiet = updatesDeciding() ? 0 : quiet + 1;
			}
			ASSERT_EQ(quiet, 5);
		}

		/// The updates until he is off the task he is at, at most `most`.
		[[nodiscard]] int updatesUntilHeStops(EntityID colonist, int most) {
			const uint64_t task = getTask(colonist)->instanceId;
			int			   updates = 0;
			while (updates < most && getTask(colonist)->instanceId == task && world->getComponent<Action>(colonist)->isActive()) {
				world->update(kUpdate);
				++updates;
			}
			return updates;
		}

	  private:
		EntityID begun(std::string_view chain) {
			const EntityID colonist = createColonist({0.0F, 0.0F});
			for (Need& need : world->getComponent<NeedsComponent>(colonist)->all()) {
				need.value = 100.0F;
			}
			if (chain == "cut_and_carry_in") {
				remember(colonist, {5.0F, 0.0F}, "SlowStickTree", assets::CapabilityType::Harvestable);
			}
			EXPECT_TRUE(runStill([&] { return running(colonist, chain); }));
			arriveEveryone();
			EXPECT_TRUE(runStill([&] { return world->getComponent<Action>(colonist)->isActive(); }));
			return colonist;
		}
	};

	class CanceledWorkTest : public WhileHeActsTest, public ::testing::WithParamInterface<CanceledWork> {};

	// What takes his work from him stops him in the update after it, though he looks for nothing
	// better. Where he may finish all the same he is asked once, and not at every update.
	TEST_P(CanceledWorkTest, StopsInTheNextUpdateOrIsAskedOnce) {
		const CanceledWork& work = GetParam();
		const EntityID colonist = work.crafts ? crafter() : cutter();
		ASSERT_NO_FATAL_FAILURE(untilHeIsSettled());
		Task& task = *getTask(colonist);
		switch (work.cancel) {
			case Cancel::RowOff:
				set(colonist, work.crafts ? "crafting" : "gathering", kWorkForbidden);
				break;
			case Cancel::LeftColony:
				leaveColony(*world, colonist);
				break;
			case Cancel::Bumped:
				task.bumpedBy = world->createEntity();
				break;
			case Cancel::GoalGone:
				GoalTaskRegistry::Get().removeGoal(task.chain.goal.goalId);
				break;
			case Cancel::RootGone:
				GoalTaskRegistry::Get().removeGoal(task.chain.goal.rootGoalId);
				break;
			case Cancel::NowhereToStand:
				GoalTaskRegistry::Get().updateGoal(task.chain.goal.rootGoalId, [](GoalTask& goal) { goal.status = GoalStatus::NowhereToStand; });
				break;
		}
		ai->resetDecisionCounts();
		constexpr int kUpdates = 10;
		EXPECT_EQ(updatesUntilHeStops(colonist, kUpdates), work.stops ? 1 : kUpdates);
		EXPECT_LE(decisionsFor(DecisionCause::WorkLost), 1U);
		EXPECT_EQ(decisionsFor(DecisionCause::WorkLost) + decisionsFor(DecisionCause::LeftColony) + decisionsFor(DecisionCause::WorkTableChanged), 1U);
	}

	INSTANTIATE_TEST_SUITE_P(
		EachCancel,
		CanceledWorkTest,
		::testing::Values(
				CanceledWork{"craft_row_off", true, Cancel::RowOff, true}, CanceledWork{"craft_left_colony", true, Cancel::LeftColony, true},
				CanceledWork{"craft_bumped", true, Cancel::Bumped, true}, CanceledWork{"craft_goal_gone", true, Cancel::GoalGone, false},
				CanceledWork{"craft_nowhere_to_stand", true, Cancel::NowhereToStand, true}, CanceledWork{"cut_row_off", false, Cancel::RowOff, true},
				CanceledWork{"cut_left_colony", false, Cancel::LeftColony, true}, CanceledWork{"cut_bumped", false, Cancel::Bumped, true},
				CanceledWork{"cut_goal_gone", false, Cancel::GoalGone, false}, CanceledWork{"cut_root_gone", false, Cancel::RootGone, false},
				CanceledWork{"cut_nowhere_to_stand", false, Cancel::NowhereToStand, false}
		),
		[](const auto& info) { return std::string(info.param.name); }
	);

	TEST_F(WhileHeActsTest, AtWorkHeDecidesNothingUntilSomethingWakesHim) {
		const EntityID colonist = crafter();
		ASSERT_NO_FATAL_FAILURE(untilHeIsSettled());
		ai->resetDecisionCounts();
		const auto run = [&](int updates) {
			for (int update = 0; update < updates; ++update) {
				world->update(kUpdate);
			}
		};
		makeStation({0.0F, 30.0F}, {{"Stone", 1}}, 1);
		run(200);
		EXPECT_TRUE(running(colonist, "craft_at_station"));
		EXPECT_EQ(decisions(), 0U) << "other work of his rung among what came up";

		Need& thirst = world->getComponent<NeedsComponent>(colonist)->get("thirst");
		thirst.value = thirst.seekThreshold - 1.0F;
		run(5);
		EXPECT_EQ(decisionsFor(DecisionCause::NeedChanged), 1U) << "a need he goes for";
		thirst.value = 100.0F;
		run(5);
		EXPECT_EQ(decisionsFor(DecisionCause::NeedChanged), 2U) << "and one that is met";
		EXPECT_EQ(decisions(), 2U);

		world->getComponent<Action>(colonist)->waiting = true;
		run(40);
		EXPECT_GE(decisionsFor(DecisionCause::Look), 1U) << "with his work done and only waiting, he looks about";
	}

	// An urgent need he can do nothing for lets him work on, and he takes what meets it up as it comes to be had.
	TEST_F(WhileHeActsTest, AnUrgentNeedHeCouldNotMeetIsAskedAboutAgain) {
		const EntityID colonist = crafter();
		getTask(colonist)->searchAgainAt = 1'000'000; // he has given the search up
		Need& thirst = world->getComponent<NeedsComponent>(colonist)->get("thirst");
		thirst.value = thirst.criticalThreshold * 0.5F;
		for (int update = 0; update < 100; ++update) {
			world->update(kUpdate);
		}
		ASSERT_TRUE(running(colonist, "craft_at_station")) << "test setup: " << getTask(colonist)->reason;
		remember(colonist, {0.0F, 5.0F}, "Crate", assets::CapabilityType::Drinkable);
		EXPECT_LE(updatesUntilHeStops(colonist, 40), 11);
		EXPECT_EQ(getTask(colonist)->chain.needs, ecs::testing::shippedNeeds().bitOf("thirst"));
	}

	// Work of a higher rung than what he is at takes him off it within a second of its goal opening.
	TEST_F(WhileHeActsTest, NewWorkWakesWhoeverItCouldOutrank) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		for (Need& need : world->getComponent<NeedsComponent>(colonist)->all()) {
			need.value = 100.0F;
		}
		world->getComponent<NeedsComponent>(colonist)->get("recreation").value = 25.0F;
		ASSERT_TRUE(runUntil([&] { return running(colonist, "human/enjoy_nature") && world->getComponent<Action>(colonist)->isActive(); }));
		ASSERT_NO_FATAL_FAILURE(untilHeIsSettled());
		ai->resetDecisionCounts();

		const uint64_t before = GoalTaskRegistry::Get().openings();
		const EntityID station = makeStation({10.0F, 0.0F}, {{"Stone", 1}}, 1, "Berry", 1.0e6F);
		addItem(*world->getComponent<Inventory>(station), "Stone", 1);
		for (int update = 0; update < 200 && GoalTaskRegistry::Get().openings() == before; ++update) {
			world->update(kUpdate);
		}
		ASSERT_NE(GoalTaskRegistry::Get().openings(), before);
		EXPECT_LE(updatesUntilHeStops(colonist, 40), 21);
		EXPECT_TRUE(running(colonist, "craft_at_station"));
		EXPECT_EQ(decisionsFor(DecisionCause::WorkOpened), 1U);
		EXPECT_EQ(decisionsFor(DecisionCause::Look), 0U);
	}

	// The decision that finds an action begun is made in the next update, once for each action.
	TEST_F(WhileHeActsTest, HeDecidesOnceAsAnActionStarts) {
		ai->resetDecisionCounts();
		const EntityID colonist = cutter();
		for (int update = 0; update < 10; ++update) {
			world->update(kUpdate);
		}
		ASSERT_TRUE(cutting(colonist));
		EXPECT_EQ(decisionsFor(DecisionCause::ActionStarted), 1U);
	}

	// What the player forbids or allows him is looked at once as it changes, and a priority of what he may do anyway
	// waits for the action to end.
	TEST_F(WhileHeActsTest, AChangeToWhatHeMayDoIsLookedAtOnce) {
		const EntityID colonist = crafter();
		ASSERT_NO_FATAL_FAILURE(untilHeIsSettled());
		const auto decisionsOver = [&](int updates) {
			ai->resetDecisionCounts();
			for (int update = 0; update < updates; ++update) {
				world->update(kUpdate);
			}
			EXPECT_EQ(decisions(), decisionsFor(DecisionCause::WorkTableChanged));
			return decisions();
		};
		set(colonist, "fell_trees", kWorkForbidden);
		EXPECT_EQ(decisionsOver(1), 1U);
		EXPECT_EQ(decisionsOver(5), 0U);
		set(colonist, "fell_trees", workPriorityOn());
		EXPECT_EQ(decisionsOver(4), 1U);
		set(colonist, "fell_trees", workPriorityAt(1));
		EXPECT_EQ(decisionsOver(5), 0U);
		EXPECT_TRUE(running(colonist, "craft_at_station"));
	}

	// Control taken ends his work, and given back he has work again, each in the next update.
	TEST_F(WhileHeActsTest, ControlTakenAndGivenBackIsCaughtInTheNextUpdate) {
		const EntityID colonist = crafter();
		ASSERT_NO_FATAL_FAILURE(untilHeIsSettled());
		ASSERT_EQ(ai->enterControl(colonist), AIDecisionSystem::OrderRefusal::None);
		world->update(kUpdate);
		EXPECT_FALSE(getTask(colonist)->isActive());
		EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());

		ai->releaseControl(colonist);
		world->update(kUpdate);
		EXPECT_TRUE(running(colonist, "craft_at_station"));
	}

	// Hauling decides again as goods are lifted with more to do, and as a put ends, one that found no room included.
	TEST_F(WhileHeActsTest, AHaulerDecidesAfterAPutThatTookNothing) {
		const EntityID container = ruledStorageContainer({10.0F, 0.0F}, storageBoxRules());
		makePile({5.0F, 0.0F}, stoneId, 3);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {5.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		for (const bool full : {false, true}) {
			SCOPED_TRACE(full);
			ASSERT_TRUE(runUntil([&] {
				return carried(colonist, "Stone") > 0 && hauling(colonist) && getTask(colonist)->state == TaskState::Arrived &&
					   world->getComponent<Action>(colonist)->isActive() && getTask(colonist)->targetPosition == fromLanding(10.0F, 0.0F);
			}));
			world->update(0.001F);
			if (full) {
				Inventory& store = *world->getComponent<Inventory>(container);
				store.items.clear();
				store.maxCapacity = 0;
			}
			const uint32_t held = carried(colonist, "Stone");
			for (int update = 0; update < 2000 && world->getComponent<Action>(colonist)->isActive(); ++update) {
				world->update(0.016F);
			}
			EXPECT_EQ(carried(colonist, "Stone"), full ? held : 0U);
			const uint64_t before = decisions();
			world->update(0.001F);
			EXPECT_EQ(decisions(), before + 1U);
			makePile({5.0F, 2.0F}, stoneId, 3);
			remember(colonist, {5.0F, 2.0F}, "Stone", assets::CapabilityType::Carryable);
		}
	}

	// A cut's row is by the plant, which the source query picks: it passes over the kinds switched off, whether the kind's
	// own row is or all but it.
	TEST_F(WorkTableDecisionTest, ACutPassesOverOnlyThePlantsSwitchedOff) {
		registerTree("StickTree", "Stick");
		registerHarvestable("StickReed", "Stick", 2, 2, 100.0F);
		makeStation({0.0F, 6.0F}, {{"Stick", 2}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {5.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		remember(colonist, {20.0F, 0.0F}, "StickReed", assets::CapabilityType::Harvestable);
		const auto cutsAt = [&](float east) {
			return runStill([&] { return cutting(colonist) && getTask(colonist)->chain.source.position == kLanding + glm::vec2(east, 0.0F); });
		};
		ASSERT_TRUE(cutsAt(5.0F));
		set(colonist, "fell_trees", kWorkForbidden);
		EXPECT_TRUE(cutsAt(20.0F)) << "the reed, with trees off";
		set(colonist, "gathering", kWorkForbidden);
		set(colonist, "fell_trees", workPriorityOn());
		EXPECT_TRUE(cutsAt(5.0F)) << "the tree, with all other gathering off";
	}

	// A cut's row isn't known until a plant is picked: with Gathering off he still forages, which is under Food, and with
	// Food off he still gathers.
	TEST_F(WorkTableDecisionTest, ForagingIsItsOwnWhileGatheringIsOff) {
		registerItem("Root", 1, 0.1F, 1, /*edible=*/true, assets::ItemCategory::Food);
		registerTree("RootPlant", "Root", 2, "harvest");
		registerTree("StickPlant", "Stick", 2, "harvest");
		makeStation({0.0F, 6.0F}, {{"Root", 2}, {"Stick", 2}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {20.0F, 0.0F}, "RootPlant", assets::CapabilityType::Harvestable);
		remember(colonist, {5.0F, 0.0F}, "StickPlant", assets::CapabilityType::Harvestable);
		const auto cutsAt = [&](float east) {
			return runStill([&] { return cutting(colonist) && getTask(colonist)->chain.source.position == kLanding + glm::vec2(east, 0.0F); });
		};
		ASSERT_TRUE(cutsAt(5.0F));
		set(colonist, "gathering", kWorkForbidden);
		EXPECT_TRUE(cutsAt(20.0F)) << "the roots";
		set(colonist, "gathering", workPriorityOn());
		set(colonist, "food", kWorkForbidden);
		EXPECT_TRUE(cutsAt(5.0F)) << "the sticks";
	}

	// A cut is stopped in mid-swing though he carries goods from an earlier one of the same trip, and those goods still go
	// where they were bound.
	TEST_F(WorkTableDecisionTest, ASecondCutStopsAndTheFirstOnesGoodsAreDelivered) {
		registerTree("StickTree", "Stick");
		const EntityID station = makeStation({0.0F, 40.0F}, {{"Stick", 6}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		for (const float east : {3.0F, 4.0F, 5.0F, 6.0F}) {
			remember(colonist, {east, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		}
		ASSERT_TRUE(runUntil([&] {
			return carried(colonist, "Stick") == 2 && cutting(colonist) && world->getComponent<Action>(colonist)->isActive();
		}));
		set(colonist, "gathering", kWorkForbidden);
		world->update(0.016F);
		world->update(0.016F);
		EXPECT_FALSE(cutting(colonist)) << "he swung on";
		ASSERT_TRUE(runUntil([&] { return stored(station, "Stick") > 0; }));
		EXPECT_EQ(stored(station, "Stick"), 2U);
		EXPECT_FALSE(runUntil([&] { return cutting(colonist); }, 600));
	}

	// Furniture he is on his way to is left where it lies; furniture in his arms is still set up.
	TEST_F(WorkTableDecisionTest, FurnitureInHandIsSetUpAndFurnitureOnlyWalkedToIsLeft) {
		registerItem("Shelf", 2, 12.0F);
		const glm::vec2 itemPos{3.0F, 0.0F};
		const EntityID	shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + itemPos);
		world->addComponent<Appearance>(shelf, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(shelf, Packaged{.targetPosition = fromLanding(12.0F, 0.0F)});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		set(colonist, "construction", kWorkForbidden);
		decide(colonist);
		EXPECT_FALSE(running(colonist, "place_packaged"));

		set(colonist, "construction", workPriorityOn());
		decide(colonist);
		ASSERT_TRUE(running(colonist, "place_packaged"));
		act(colonist, itemPos);
		ASSERT_EQ(world->getComponent<Inventory>(colonist)->carryingPackagedEntity, static_cast<uint64_t>(shelf));
		set(colonist, "construction", kWorkForbidden);
		decide(colonist);
		EXPECT_TRUE(running(colonist, "place_packaged"));
		EXPECT_TRUE(runUntil([&] { return !world->hasComponent<Packaged>(shelf); }, 3000));
		EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(shelf)->point, (glm::vec2{12.0F, 0.0F})));
	}

	// Recreation is a row of the table, but a need's chain is no work: switched off, what he is at is finished as ever.
	TEST_F(WorkTableDecisionTest, ANeedsChainIsNotStoppedAsSwitchedOffWork) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		Need&		   recreation = world->getComponent<NeedsComponent>(colonist)->get("recreation");
		recreation.value = 25.0F;
		ASSERT_TRUE(runUntil([&] { return running(colonist, "human/enjoy_nature") && world->getComponent<Action>(colonist)->isActive(); }));
		ASSERT_EQ(getTask(colonist)->chain.row, rowNamed("enjoy_nature"));
		set(colonist, "recreation", kWorkForbidden);
		recreation.value = 90.0F; // met, so his task is all that keeps him at it
		EXPECT_FALSE(runStill([&] { return !running(colonist, "human/enjoy_nature"); }, 100));
	}

	// The table is the colony's work. With every row off he still picks himself something to eat, one bush's worth, and
	// none for the bench that wants it.
	TEST_F(WorkTableDecisionTest, WithEveryRowOffHeStillGathersHisOwnFoodAndNoneForTheColony) {
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Berry", 20}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {5.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		remember(colonist, {8.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runStill([&] { return cutting(colonist); })) << "for the bench";
		const auto& rows = ecs::testing::shippedEntries().workRows;
		for (uint32_t row = 0; row < rows.size(); row = rows[row].branchEnd) {
			setWorkPriority(*world, rows, colonist, {row}, kWorkForbidden);
		}
		ASSERT_TRUE(runStill([&] { return running(colonist, "human/gather_food"); }));
		EXPECT_EQ(getTask(colonist)->chain.entryKind, ChainEntryKind::Idle);
		EXPECT_FALSE(getTask(colonist)->chain.row.valid());
		ASSERT_TRUE(runUntil([&] { return carried(colonist, "Berry") > 0; }));
		const uint32_t picked = carried(colonist, "Berry");
		EXPECT_FALSE(runUntil([&] { return cutting(colonist) || carried(colonist, "Berry") > picked; }, 600));
		EXPECT_EQ(stored(station, "Berry"), 0U);
	}

	// Goods on their way are delivered though their row is switched off, ahead of other work of their rung, and then no more
	// are fetched.
	TEST_F(WorkTableDecisionTest, ADeliveryUnderWayIsFinished) {
		const EntityID container = ruledStorageContainer({30.0F, 0.0F}, storageBoxRules());
		const EntityID colonist = createColonist({0.0F, 0.0F});
		for (const float south : {0.0F, 2.0F}) {
			makePile({5.0F, south}, stoneId, 3);
			remember(colonist, {5.0F, south}, "Stone", assets::CapabilityType::Carryable);
		}
		remember(colonist, {4.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runStill([&] { return running(colonist, "haul_from_pile"); }));
		for (int frame = 0; frame < 500 && carried(colonist, "Stone") < 3; ++frame) {
			arriveEveryone();
			world->update(0.016F);
		}
		const uint32_t inHand = carried(colonist, "Stone");
		ASSERT_GT(inHand, 0U);
		uint32_t setDown = 0;
		ai->setDropResourceCallback(ecs::countedDrops([&](const std::string&, world::WorldPoint, uint32_t quantity, world::WorldPoint) { setDown += quantity; }));
		set(colonist, "hauling", kWorkForbidden);
		setMinimum(container, "Stick", 5); // a cut on the same rung, right beside him
		EXPECT_FALSE(runStill([&] { return cutting(colonist); }, 100)) << "he left his goods for a cut";
		ASSERT_TRUE(runUntil([&] { return stored(container, "Stone") > 0; }));
		EXPECT_EQ(stored(container, "Stone"), inHand);
		EXPECT_EQ(setDown, 0U);
		EXPECT_FALSE(runUntil([&] { return carried(colonist, "Stone") > 0; }, 600)) << "the second pile";
	}

	// Within a rung a number outweighs a longer walk: Crafting at 1 takes him past a haul 25 m nearer. A rung is never
	// crossed: with Stock at 1 and Crafting at 9 he still crafts before he stocks.
	TEST_F(WorkTableDecisionTest, APriorityOutweighsDistanceWithinItsRungAndNeverCrossesIt) {
		const EntityID station = makeStation({30.0F, 0.0F}, {{"Stone", 1}}, 1);
		addItem(*world->getComponent<Inventory>(station), "Stone", 1);
		constructionSite({-5.0F, 0.0F}, "Stone", 3);
		ruledStorageContainer({-4.0F, 0.0F}, storageBoxRules(StoragePriority::Critical));
		const EntityID colonist = createColonist({0.0F, 0.0F});
		makePile({-3.0F, 0.0F}, stoneId, 3);
		remember(colonist, {-3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runStill([&] { return running(colonist, "haul_from_pile"); }));
		ASSERT_EQ(getTask(colonist)->priorityTier, rungNamed("committed_work"));

		set(colonist, "crafting", workPriorityAt(1));
		EXPECT_TRUE(runStill([&] { return running(colonist, "craft_at_station"); }));

		set(colonist, "supply", kWorkForbidden);
		set(colonist, "stock", workPriorityAt(1));
		set(colonist, "crafting", workPriorityAt(9));
		EXPECT_FALSE(runStill([&] { return !running(colonist, "craft_at_station"); }));
	}

	// Where his goods come from is weighed by the same steps: with felling last and supplying first he fetches the stored
	// Sticks 40 m off, a tree standing beside him. Numbers changed once he is on his way turn him to no other source of them.
	TEST_F(WorkTableDecisionTest, AStoredSourceIsTakenOverANearerTreeByPriority) {
		const auto colonistBesideTheTree = [&] {
			registerTree("StickTree", "Stick");
			makeStation({0.0F, 6.0F}, {{"Stick", 2}}, 1);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			storageHolding({40.0F, 0.0F}, "Stick", 4, {colonist});
			remember(colonist, {0.0F, 1.0F}, "StickTree", assets::CapabilityType::Harvestable);
			return colonist;
		};
		const auto fellLastAndSupplyFirst = [&](EntityID colonist) {
			set(colonist, "fell_trees", workPriorityAt(9));
			set(colonist, "supply", workPriorityAt(1));
		};
		const EntityID onHisWay = colonistBesideTheTree();
		ASSERT_EQ(setsOutOn(onHisWay), "cut_and_carry_in");
		fellLastAndSupplyFirst(onHisWay);
		EXPECT_FALSE(runStill([&] { return !running(onHisWay, "cut_and_carry_in"); }));

		startOver();
		const EntityID colonist = colonistBesideTheTree();
		fellLastAndSupplyFirst(colonist);
		EXPECT_EQ(setsOutOn(colonist), "haul_from_container");
		EXPECT_FALSE(runStill([&] { return !running(colonist, "haul_from_container"); })) << "the tree is the cheaper trip";
	}

	// One box is short of two and the other has room. Whoever is on the pile covers the two, so the other's cut is let go of;
	// were the first then turned to a cut by its better number, the pile would be the other's to take, and so on for good.
	TEST_F(WorkTableDecisionTest, TwoColonistsWhoWouldSoonerCutDoNotKeepTradingTheirTrips) {
		registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
		const std::array colonists{createColonist({-14.0F, 19.0F}), createColonist({24.0F, -8.0F})};
		const auto		 knownToBoth = [&](glm::vec2 at, const char* name, assets::CapabilityType capability) {
			  for (const EntityID colonist : colonists) {
				  remember(colonist, at, name, capability);
			  }
		};
		const auto box = [&](glm::vec2 at, uint32_t minimum, uint32_t most, uint32_t holds) {
			const EntityID container = ruledStorageContainer(
				at, {StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = minimum, .maxAmount = most}}
			);
			addItem(*world->getComponent<Inventory>(container), "Stone", holds);
			knownToBoth(at, "StorageContainer", assets::CapabilityType::Storage);
		};
		box({-16.0F, 29.0F}, 8, 13, 9);
		box({25.0F, -6.0F}, 9, 12, 7);
		makePile({10.0F, 16.0F}, stoneId, 2);
		makePile({50.0F, 22.0F}, stoneId, 4);
		knownToBoth({10.0F, 16.0F}, "Stone", assets::CapabilityType::Carryable);
		knownToBoth({50.0F, 22.0F}, "Stone", assets::CapabilityType::Carryable);
		knownToBoth({9.0F, -3.0F}, "StoneRock", assets::CapabilityType::Harvestable);
		for (const EntityID colonist : colonists) {
			set(colonist, "hauling", workPriorityAt(9));
			set(colonist, "gathering", workPriorityAt(1));
		}
		std::array<std::optional<world::WorldPoint>, 2> source{};
		int turns = 0;
		runStill([&] {
			for (std::size_t each = 0; each < colonists.size(); ++each) {
				const auto& chain = getTask(colonists[each])->chain;
				if (chain.source.resolved() && source[each] != chain.source.position) {
					source[each] = chain.source.position;
					++turns;
				}
			}
			return false;
		}, 1500);
		EXPECT_GE(turns, 2) << "both set out";
		EXPECT_LE(turns, 6);
	}

	// The fetch he is on forbidden, its number holds nothing back: he goes straight to the stone beside him, and not for a
	// decision to the pebbles farther off that Gathering's better number alone would send him to.
	TEST_F(WorkTableDecisionTest, AForbiddenFetchHoldsNoNumberBack) {
		registerItem("Pebble", 1, 1.0F);
		registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
		registerHarvestable("PebbleRock", "Pebble", 3, 3, /*durability=*/10.0F);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		setMinimum(ruledStorageContainer({0.0F, 5.0F}, storageBoxRules()), "Stone", 3);
		setMinimum(ruledStorageContainer({4.0F, 5.0F}, storageBoxRules()), "Pebble", 3);
		makePile({5.0F, 0.0F}, stoneId, 1);
		remember(colonist, {5.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		remember(colonist, {-5.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
		remember(colonist, {-20.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		set(colonist, "gathering", workPriorityAt(9));
		set(colonist, "hauling", workPriorityAt(1));
		ASSERT_EQ(setsOutOn(colonist), "haul_from_pile");
		set(colonist, "gathering", workPriorityAt(1));
		set(colonist, "hauling", kWorkForbidden);
		ASSERT_TRUE(runStill([&] { return running(colonist, "cut_and_leave"); }));
		EXPECT_EQ(getTask(colonist)->chain.goal.item, stoneId);
	}

	// A pull is weighed against a cut by score, not by trip, and holds the same way. The box is short of its minimum and he is
	// on his way to one of its level when he learns of a rock beside it. Where both wait for him he cuts.
	TEST_F(WorkTableDecisionTest, ABetterNumberTurnsNobodyFromAPullToACut) {
		for (const bool onHisWay : {true, false}) {
			SCOPED_TRACE(onHisWay ? "on the pull" : "both wait");
			startOver();
			registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			setMinimum(ruledStorageContainer({0.0F, 5.0F}, storageBoxRules()), "Stone", 3);
			storageHolding({20.0F, 0.0F}, "Stone", 8, {colonist});
			set(colonist, "hauling", workPriorityAt(9));
			set(colonist, "gathering", workPriorityAt(1));
			if (onHisWay) {
				ASSERT_EQ(setsOutOn(colonist), "haul_from_container");
			}
			remember(colonist, {20.0F, 1.0F}, "StoneRock", assets::CapabilityType::Harvestable);
			EXPECT_EQ(runStill([&] { return cutting(colonist); }), !onHisWay);
			EXPECT_GT(optionsOn(colonist, "cut_and_carry_in"), 0U) << "the rock was a choice";
		}
	}

	// Being short of a minimum is worth more than three levels, and his numbers count beside it: of two boxes both short, or a
	// Low one short and a High one that isn't, Hauling at 1 and Gathering at 9 have him bring the pile. With his numbers alike
	// the short one goes first, before a Critical one too.
	TEST_F(WorkTableDecisionTest, AShortStorageContainerIsWeighedAgainstLevelsAndHisNumbers) {
		struct Case {
			const char*		name;
			StoragePriority pilesLevel;
			uint32_t		pilesMinimum;
			StoragePriority rocksLevel;
			bool			prefersHauling;
			bool			hauls;
		};
		for (const Case& each : {
				 Case{"both short", StoragePriority::Medium, 3, StoragePriority::Medium, true, true},
				 Case{"the rock's alone short", StoragePriority::Medium, 0, StoragePriority::Low, false, false},
				 Case{"the rock's alone short, the pile's Critical", StoragePriority::Critical, 0, StoragePriority::Low, false, false},
				 Case{"the rock's alone short, his numbers for the pile", StoragePriority::High, 0, StoragePriority::Low, true, true},
			 }) {
			SCOPED_TRACE(each.name);
			startOver();
			registerItem("Pebble", 1, 1.0F);
			registerHarvestable("PebbleRock", "Pebble", 3, 3, /*durability=*/10.0F);
			const auto boxFor = [&](glm::vec2 at, const char* item, StoragePriority level, uint32_t minimum) {
				const StorageRule rule{
					.defName = item, .category = assets::ItemCategory::RawMaterial, .priority = level, .minAmount = minimum
				};
				ruledStorageContainer(at, {rule});
			};
			boxFor({-5.0F, 5.0F}, "Stone", each.pilesLevel, each.pilesMinimum);
			boxFor({5.0F, 5.0F}, "Pebble", each.rocksLevel, 3);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			if (each.prefersHauling) {
				set(colonist, "hauling", workPriorityAt(1));
				set(colonist, "gathering", workPriorityAt(9));
			}
			makePile({-10.0F, 0.0F}, stoneId, 6);
			remember(colonist, {-10.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
			remember(colonist, {10.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
			EXPECT_EQ(setsOutOn(colonist), each.hauls ? "haul_from_pile" : "cut_and_carry_in");
			EXPECT_GT(optionsOn(colonist, "haul_from_pile"), 0U);
			EXPECT_GT(optionsOn(colonist, "cut_and_carry_in"), 0U);
		}
	}

	// Who may only haul fills a box short of its minimum from the pile, and leaves the rock. Who may only cut brings nothing
	// in, from the pile or the other box, and the pile being enough for the box he cuts nothing either.
	TEST_F(WorkTableDecisionTest, AShortStorageContainerIsFilledByTheWorkLeftOnForHim) {
		for (const char* off : {"hauling", "gathering"}) {
			SCOPED_TRACE(off);
			startOver();
			registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			const EntityID box = ruledStorageContainer({0.0F, 5.0F}, storageBoxRules());
			setMinimum(box, "Stone", 6);
			const EntityID other = storageHolding({10.0F, 0.0F}, "Stone", 4, {colonist});
			set(colonist, off, kWorkForbidden);
			makePile({-3.0F, 0.0F}, stoneId, 9);
			remember(colonist, {-3.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
			remember(colonist, {4.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
			const bool onlyCuts = std::string_view(off) == "hauling";
			const auto doesWhatIsOff = [&] {
				return onlyCuts ? running(colonist, "haul_from_pile") || running(colonist, "haul_from_container")
								: running(colonist, "cut_and_carry_in");
			};
			EXPECT_EQ(runUntil([&] { return doesWhatIsOff() || stored(box, "Stone") >= 6; }), !onlyCuts);
			EXPECT_FALSE(runUntil([&] { return doesWhatIsOff() || cutting(colonist); }, 600)) << "or cuts past the minimum";
			EXPECT_EQ(stored(box, "Stone"), onlyCuts ? 0U : 9U);
			EXPECT_EQ(stored(other, "Stone"), 4U);
			EXPECT_EQ(carried(colonist, "Stone"), 0U);
		}
	}

	// Every row on one number is no preference: he goes for what he goes for with nothing set. The box is two Sticks short, so
	// the tree and the pile of twelve are both weighed for two, and three steps the other way are enough to turn him.
	TEST_F(WorkTableDecisionTest, EveryRowOnOneNumberPicksWhatNothingSetPicks) {
		struct Setting {
			int			hauling = 0; // 0 for nothing set
			int			gathering = 0;
			const char* goesFor = "haul_from_pile";
		};
		for (const Setting setting : {Setting{}, Setting{1, 1}, Setting{3, 3}, Setting{9, 9}, Setting{1, 2}, Setting{4, 1, "cut_and_carry_in"}}) {
			SCOPED_TRACE(::testing::Message() << "Hauling " << setting.hauling << ", Gathering " << setting.gathering);
			startOver();
			registerTree("StickTree", "Stick");
			setMinimum(ruledStorageContainer({0.0F, 5.0F}, storageBoxRules()), "Stick", 2);
			makePile({-8.0F, 0.0F}, stickId, 12);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			remember(colonist, {-8.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
			remember(colonist, {8.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
			if (setting.hauling != 0) {
				set(colonist, "hauling", workPriorityAt(setting.hauling));
				set(colonist, "gathering", workPriorityAt(setting.gathering));
			}
			EXPECT_EQ(setsOutOn(colonist), setting.goesFor);
			EXPECT_GT(optionsOn(colonist, "cut_and_carry_in"), 0U) << "the tree was a choice";
		}
	}

	// The rock is slow work, so the pile is the cheaper trip whatever his numbers. With Gathering before Hauling he cuts all the
	// same, and goes on with it; with the two on one number, or none set, he hauls the pile, ahead of the Sticks lying nearer.
	TEST_F(WorkTableDecisionTest, WhoeverPutsGatheringFirstCutsThoughAPileIsTheCheaperTrip) {
		struct Setting {
			int			hauling = 0; // 0 for nothing set
			int			gathering = 0;
			const char* goesFor = "haul_from_pile";
		};
		for (const Setting setting : {Setting{}, Setting{1, 1}, Setting{9, 9}, Setting{1, 9}, Setting{9, 1, "cut_and_carry_in"}}) {
			SCOPED_TRACE(::testing::Message() << "Hauling " << setting.hauling << ", Gathering " << setting.gathering);
			startOver();
			registerHarvestable("StoneRock", "Stone", 2, 2, /*durability=*/4000.0F);
			setMinimum(ruledStorageContainer({0.0F, 5.0F}, storageBoxRules()), "Stone", 6);
			makePile({-8.0F, 0.0F}, stoneId, 6);
			makePile({-2.0F, 0.0F}, stickId, 6);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			remember(colonist, {-8.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
			remember(colonist, {-2.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
			remember(colonist, {8.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
			if (setting.hauling != 0) {
				set(colonist, "hauling", workPriorityAt(setting.hauling));
				set(colonist, "gathering", workPriorityAt(setting.gathering));
			}
			ASSERT_EQ(setsOutOn(colonist), setting.goesFor);
			EXPECT_EQ(getTask(colonist)->chain.goal.item, stoneId);
			EXPECT_FALSE(runStill([&] { return !running(colonist, setting.goesFor); }));
			EXPECT_GT(optionsOn(colonist, "cut_and_carry_in"), 0U) << "the rock was a choice";
		}
	}

	// He is on his way to cut what a box lacks when another sets out for it with a full load of a pile only the other knows.
	// The shortage is covered, and he goes on for what he set out for.
	TEST_F(WorkTableDecisionTest, HeGoesOnToHisCutThoughAnotherCoversTheShortage) {
		registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
		setMinimum(ruledStorageContainer({0.0F, 5.0F}, storageBoxRules()), "Stone", 2);
		makePile({-8.0F, 0.0F}, stoneId, 6);
		makePile({2.0F, 0.0F}, stickId, 6);
		const EntityID cutter = createColonist({0.0F, 0.0F});
		remember(cutter, {8.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
		remember(cutter, {2.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(cutter), "cut_and_carry_in");
		const EntityID hauler = createColonist({0.0F, 0.0F});
		remember(hauler, {-8.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_EQ(setsOutOn(hauler), "haul_from_pile");
		ASSERT_EQ(getTask(hauler)->chain.goal.item, stoneId);
		for (int decision = 0; decision < 40; ++decision) {
			SCOPED_TRACE(decision);
			decide(decision % 2 == 0 ? cutter : hauler);
			ASSERT_TRUE(running(cutter, "cut_and_carry_in"));
			ASSERT_TRUE(running(hauler, "haul_from_pile"));
			ASSERT_EQ(getTask(hauler)->chain.goal.item, stoneId);
		}
	}

	// He is on his way to a pile of eight when a minimum comes up one short. The rock would bring the one, and a number its
	// row shares with the pile's counts for no more over the one than over the eight he has promised.
	TEST_F(WorkTableDecisionTest, ATripForFewerUnitsGainsNoMoreFromAPriority) {
		for (const int level : {0, 1, 9}) {
			SCOPED_TRACE(::testing::Message() << "level " << level);
			startOver();
			registerHarvestable("StoneRock", "Stone", 3, 3, /*durability=*/10.0F);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			const EntityID container = ruledStorageContainer({0.0F, 0.0F}, storageBoxRules());
			remember(colonist, {0.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
			remember(colonist, {1.0F, 0.0F}, "StoneRock", assets::CapabilityType::Harvestable);
			makePile({-14.0F, 0.0F}, stoneId, 8);
			remember(colonist, {-14.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
			if (level != 0) {
				set(colonist, "hauling", workPriorityAt(level));
				set(colonist, "gathering", workPriorityAt(level));
			}
			ASSERT_EQ(setsOutOn(colonist), "haul_from_pile");
			ASSERT_EQ(claimedUnits(colonist, ClaimKind::InFlight), 8U);
			setMinimum(container, "Stone", 1);
			const auto cutOffered = [&] { return chainOptionOf(colonist, "cut_and_carry_in", OptionStatus::Available) != nullptr; };
			runStill([&] { return cutOffered() || !running(colonist, "haul_from_pile"); });
			EXPECT_TRUE(running(colonist, "haul_from_pile"));
			EXPECT_TRUE(cutOffered());
		}
	}

	// What he would come back for is weighed the same way. With eight Bales in his arms he is on his way to two more when the minimum drops to
	// nine, he passes reeds on his way in, and he sees a pile by the box, too big for the room he has left. Cutting the one
	// still short costs more now than coming back to the pile, and less than coming back to the reeds. He would come back to
	// the pile, a trip for two, the reeds' being for one, so he walks in.
	TEST_F(WorkTableDecisionTest, EveryRowOnOneNumberComesBackForWhatNothingSetComesBackFor) {
		struct Setting {
			int hauling = 0; // 0 for nothing set
			int gathering = 0;
		};
		for (const Setting setting : {Setting{}, Setting{1, 1}, Setting{9, 9}}) {
			SCOPED_TRACE(::testing::Message() << "Hauling " << setting.hauling << ", Gathering " << setting.gathering);
			startOver();
			registerItem("Bale", 1, 3.5F, 10);
			registerHarvestable("BaleReed", "Bale", 1, 1, 10.0F);
			const uint32_t baleId = assets::AssetRegistry::Get().getDefNameId("Bale");
			const EntityID box = ruledStorageContainer({0.0F, 0.0F}, storageBoxRules());
			setMinimum(box, "Bale", 10);
			const EntityID colonist = createColonist({30.0F, 30.0F});
			makePile({30.0F, 30.0F}, baleId, 8);
			makePile({30.0F, 0.0F}, baleId, 2);
			remember(colonist, {30.0F, 30.0F}, "Bale", assets::CapabilityType::Carryable);
			remember(colonist, {30.0F, 0.0F}, "Bale", assets::CapabilityType::Carryable);
			if (setting.hauling != 0) {
				set(colonist, "hauling", workPriorityAt(setting.hauling));
				set(colonist, "gathering", workPriorityAt(setting.gathering));
			}
			ASSERT_TRUE(runStill([&] { return running(colonist, "haul_from_pile"); }));
			arriveEveryone();
			const auto onToTheTwo = [&] {
				return carried(colonist, "Bale") == 8 && running(colonist, "haul_from_pile") && !getTask(colonist)->chain.goodsTaken;
			};
			ASSERT_TRUE(runStill(onToTheTwo));
			makePile({-1.0F, 0.0F}, baleId, 10);
			remember(colonist, {-1.0F, 0.0F}, "Bale", assets::CapabilityType::Carryable);
			remember(colonist, {5.0F, 5.0F}, "BaleReed", assets::CapabilityType::Harvestable);
			setMinimum(box, "Bale", 9);
			ASSERT_TRUE(runStill([&] { return optionsOn(colonist, "cut_and_carry_in") > 0; })) << "the reeds were a choice";
			decide(colonist);
			EXPECT_TRUE(running(colonist, "carry_in"));
		}
	}

	// With nine Bales in his arms, reeds on his way in, and a pile by the box, he walks in, to come back to the pile. Where he
	// would sooner cut he would come back to the reeds instead, and cutting them now costs less than that.
	TEST_F(WorkTableDecisionTest, APriorityPicksWhatHeWouldComeBackForToo) {
		for (const bool soonerCuts : {false, true}) {
			SCOPED_TRACE(soonerCuts ? "Gathering first" : "nothing set");
			startOver();
			registerItem("Bale", 1, 3.5F, 10);
			registerHarvestable("BaleReed", "Bale", 1, 1, 30.0F);
			const uint32_t baleId = assets::AssetRegistry::Get().getDefNameId("Bale");
			setMinimum(ruledStorageContainer({0.0F, 0.0F}, storageBoxRules()), "Bale", 11);
			const EntityID colonist = createColonist({40.0F, 0.0F});
			makePile({40.0F, 1.0F}, baleId, 9);
			makePile({-2.0F, 0.0F}, baleId, 10);
			remember(colonist, {40.0F, 1.0F}, "Bale", assets::CapabilityType::Carryable);
			remember(colonist, {5.0F, 0.0F}, "BaleReed", assets::CapabilityType::Harvestable);
			ASSERT_TRUE(runStill([&] { return running(colonist, "haul_from_pile") || cutting(colonist); }));
			ASSERT_TRUE(running(colonist, "haul_from_pile"));
			if (soonerCuts) {
				set(colonist, "hauling", workPriorityAt(9));
				set(colonist, "gathering", workPriorityAt(1));
			}
			remember(colonist, {-2.0F, 0.0F}, "Bale", assets::CapabilityType::Carryable);
			arriveEveryone();
			ASSERT_TRUE(runStill([&] { return carried(colonist, "Bale") == 9; }));
			decide(colonist);
			EXPECT_EQ(cutting(colonist), soonerCuts);
			EXPECT_GT(optionsOn(colonist, "cut_and_carry_in"), 0U) << "the reeds were a choice";
		}
	}

	// A pile beside the box costs as much now as coming back for it would, so with one Bale in his arms he goes on to it,
	// wherever rounding puts the two costs.
	TEST_F(WorkTableDecisionTest, MoreFromAPileBesideTheBoxIsTakenOnTheWayInFromAnyDistance) {
		for (int step = 0; step < 20; ++step) {
			const float distance = 11.0F + (static_cast<float>(step) * 1.37F);
			SCOPED_TRACE(::testing::Message() << distance << " m");
			startOver();
			registerItem("Bale", 1, 3.5F, 10);
			const uint32_t baleId = assets::AssetRegistry::Get().getDefNameId("Bale");
			setMinimum(ruledStorageContainer({0.0F, 0.0F}, storageBoxRules()), "Bale", 6);
			const EntityID colonist = createColonist({distance, 0.0F});
			makePile({distance, 0.0F}, baleId, 1);
			makePile({0.0F, 0.0F}, baleId, 5);
			remember(colonist, {distance, 0.0F}, "Bale", assets::CapabilityType::Carryable);
			ASSERT_TRUE(runStill([&] { return running(colonist, "haul_from_pile"); }));
			remember(colonist, {0.0F, 0.0F}, "Bale", assets::CapabilityType::Carryable);
			arriveEveryone();
			ASSERT_TRUE(runStill([&] { return carried(colonist, "Bale") == 1; }));
			decide(colonist);
			EXPECT_TRUE(running(colonist, "haul_from_pile"));
			EXPECT_FALSE(getTask(colonist)->chain.goodsTaken);
		}
	}

	// The rows a colonist's settings name are of the config they were made with: wired with another, he has none.
	TEST_F(WorkTableDecisionTest, AnotherConfigForgetsThePlayersTable) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		set(kEveryone, "hauling", kWorkForbidden);
		ASSERT_TRUE(world->hasComponent<WorkPriorities>(colonist));
		ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), shippedChains);
		EXPECT_FALSE(world->hasComponent<WorkPriorities>(colonist));
		EXPECT_EQ(workPriorityOf(*world, kEveryone, rowNamed("hauling")).setting, workPriorityOn());
	}

	// A table with every row set to the middle is a table nobody has touched: the same options, in the same order, at the
	// same scores.
	TEST_F(WorkTableDecisionTest, EveryRowAtTheMiddleChangesNothing) {
		registerTree("StickTree", "Stick");
		makeStation({0.0F, 6.0F}, {{"Stick", 2}, {"Stone", 2}}, 1);
		buildSite({12.0F, 0.0F}, {{10.0F, 0.0F}});
		const EntityID colonist = createColonist({0.0F, 0.0F});
		storageHolding({20.0F, 0.0F}, "Stick", 4, {colonist});
		makePile({-7.0F, 0.0F}, stoneId, 3);
		remember(colonist, {-7.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		remember(colonist, {0.0F, 9.0F}, "StickTree", assets::CapabilityType::Harvestable);
		remember(colonist, {0.0F, 12.0F}, "StickBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runStill([&] { return getTask(colonist)->chain.entryKind == ChainEntryKind::Work && getTask(colonist)->chain.active(); }));
		decide(colonist);
		const std::vector<EvaluatedOption> untouched = world->getComponent<DecisionTrace>(colonist)->options;
		for (const assets::WorkRow& row : ecs::testing::shippedEntries().workRows) {
			if (!row.parent.valid()) {
				set(colonist, row.id, workPriorityOn());
			}
		}
		ASSERT_FALSE(world->getComponent<WorkPriorities>(colonist)->settings.empty());
		decide(colonist);
		const std::vector<EvaluatedOption>& set = world->getComponent<DecisionTrace>(colonist)->options;
		ASSERT_EQ(set.size(), untouched.size());
		ASSERT_GT(set.size(), 4U);
		for (std::size_t at = 0; at < set.size(); ++at) {
			SCOPED_TRACE(set[at].reason);
			EXPECT_EQ(set[at].chain, untouched[at].chain);
			EXPECT_EQ(set[at].row, untouched[at].row);
			EXPECT_EQ(set[at].status, untouched[at].status);
			EXPECT_EQ(set[at].tier, untouched[at].tier);
			EXPECT_EQ(set[at].gatheringRank, untouched[at].gatheringRank);
			EXPECT_EQ(set[at].score, untouched[at].score);
		}
	}

	/// Colonists the player forbids to carry goods in, who leave what they cut where they cut it. Goods let go of land at the
	/// end of the update they were let go in, in a pile at that spot, as the game lays them; nobody sees anything here, so a
	/// pile is known only to whoever is told of it.
	class CutAndLeaveTest : public WorkTableDecisionTest {
	  protected:
		static constexpr uint32_t kTreeYield = 6;

		void SetUp() override {
			WorkTableDecisionTest::SetUp();
			registerTree("Oak", "Wood", kTreeYield);
			const auto letGo = [this](Goods goods, world::WorldPoint at, world::WorldPoint from) {
				Falling landing{.item = goods.defName(), .at = at, .boundFor = goods.boundFor, .from = from};
				landing.quantity = unitsOf(std::move(goods));
				falling.push_back(landing);
			};
			actions->setDropResourceCallback(letGo);
			ai->setDropResourceCallback(letGo);
		}

		EntityID createChopper(glm::vec2 position, std::initializer_list<glm::vec2> trees) {
			const EntityID chopper = createColonist(position);
			set(chopper, "hauling", kWorkForbidden);
			for (const glm::vec2 tree : trees) {
				remember(chopper, tree, "Oak", assets::CapabilityType::Harvestable);
			}
			return chopper;
		}

		void update(float seconds = 0.016F) {
			world->update(seconds);
			for (const Falling& goods : std::exchange(falling, {})) {
				const uint32_t item = assets::AssetRegistry::Get().getDefNameId(goods.item);
				const EntityID there = actions->loosePiles().find(*world, item, goods.at);
				Goods		   laid = makeGoods(*world, goods.item, goods.quantity);
				laid.boundFor = goods.boundFor;
				if (there != kInvalidEntity) {
					layOnPile(*world->getComponent<ResourceStack>(there), std::move(laid));
				} else {
					const EntityID pile = world->createEntity();
					world->addComponent<Appearance>(pile, Appearance{goods.item, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
					makeLoosePile(*world, pile, goods.at, std::move(laid));
				}
				rememberLandedPile(*world, item, goods.at, goods.from);
				if (watcher != kInvalidEntity) {
					world->getComponent<Memory>(watcher)->rememberWorldEntity(
						goods.at, item, assets::AssetRegistry::Get().getCapabilityMask(item)
					);
				}
			}
		}

		/// Update, arriving each colonist at his target at once, until `done` holds.
		template <typename Done> bool runLanding(Done done, int maxFrames = 3000) {
			for (int frame = 0; frame < maxFrames && !done(); ++frame) {
				update();
				arriveEveryone();
			}
			return done();
		}

		uint32_t lying(uint32_t item) {
			uint32_t units = 0;
			for (auto [pile, stack, look] : world->view<ResourceStack, Appearance>()) {
				units += assets::AssetRegistry::Get().getDefNameId(look.defName) == item ? stack.quantity : 0U;
			}
			return units;
		}

#ifdef DEVELOPMENT_BUILD
		uint64_t shortfallsCounted() const { return ai->cutShortfallsCounted; }
		uint64_t suppliesCounted() const { return ai->m_needs.goodsAbout.suppliesCounted; }
#endif
		/// The start he just made failed on the first thing it walked to.
		void refuseStart(EntityID colonist) {
			Task& task = *getTask(colonist);
			ai->chainRefusals.push_back(
				{.creature = colonist,
				 .chain = task.chain.frames[0].chain.index,
				 .goalId = task.chain.goal.goalId,
				 .kind = task.chain.stepTarget.kind(),
				 .target = {.identity = task.chain.stepTarget.identity},
				 .until = 1000000}
			);
			task.clear();
		}

		/// Sees every pile land.
		EntityID watcher = kInvalidEntity;

	  private:
		struct Falling {
			std::string		  item;
			world::WorldPoint at;
			uint32_t		  quantity = 0;
			EntityID		  boundFor = kInvalidEntity;
			world::WorldPoint from;
		};
		std::vector<Falling> falling;
	};

	// Two boxes each ask for a tree's worth of Wood, and for more of the category, which the Sticks lying about cover. The Wood
	// lying about is enough for one of them, so he fells one tree for the other, and no second.
	TEST_F(CutAndLeaveTest, LooseWoodCountsOnceAgainstTheMinimumsOfTwoBoxes) {
		for (const glm::vec2 at : {glm::vec2{0.0F, 5.0F}, glm::vec2{5.0F, 5.0F}}) {
			ruledStorageContainer(
				at, {StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = kTreeYield + 4},
					 StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = kTreeYield}}
			);
		}
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-10.0F, 0.0F}, {-20.0F, 0.0F}});
		makePile({3.0F, 0.0F}, woodId, kTreeYield);
		remember(chopper, {3.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);
		makePile({4.0F, 0.0F}, stickId, 40);
		remember(chopper, {4.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runLanding([&] { return lying(woodId) > 0U; }));
		EXPECT_FALSE(runLanding([&] { return lying(woodId) > kTreeYield; }));
	}

	// The Critical box right beside the stump falls as short as the Low one a hundred metres off that the tree was felled for.
	// The hauler, who had no part in the felling, takes the Wood to the Low one.
	TEST_F(CutAndLeaveTest, WoodGoesToTheMinimumItWasCutForPastANearerCriticalBoxAsShort) {
		const auto box = [&](glm::vec2 at, StoragePriority priority) {
			return ruledStorageContainer(
				at, {StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = priority, .minAmount = kTreeYield}}
			);
		};
		const EntityID critical = box({-30.0F, 5.0F}, StoragePriority::Critical);
		addItem(*world->getComponent<Inventory>(critical), "Wood", kTreeYield);
		const EntityID low = box({70.0F, 0.0F}, StoragePriority::Low);
		createChopper({-28.0F, 0.0F}, {{-30.0F, 0.0F}});
		ASSERT_TRUE(runLanding([&] { return lying(woodId) == kTreeYield; }));
		world->visitEach<ResourceStack>([&](EntityID, const ResourceStack& pile) {
			EXPECT_EQ(pile.boundFor, low);
			return true;
		});
		takeOut(critical, "Wood", kTreeYield);
		const EntityID hauler = createColonist({-28.0F, 1.0F});
		set(hauler, "gathering", kWorkForbidden);
		remember(hauler, {-30.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runLanding([&] { return stored(low, "Wood") + stored(critical, "Wood") > 0U; }));
		EXPECT_EQ(stored(low, "Wood"), kTreeYield);
	}

	// One only fells and leaves the Wood lying, and the other only hauls it. It goes to the empty Low box with a minimum before
	// the Critical one as near, or the Low one would stay short and be felled for until the Critical one was full.
	TEST_F(CutAndLeaveTest, WoodLeftLyingFillsTheMinimumItWasCutForBeforeACriticalBox) {
		registerTree("Ash", "Wood", 5);
		const auto box = [&](glm::vec2 at, StoragePriority priority, uint32_t minimum) {
			return ruledStorageContainer(
				at, {StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = priority, .minAmount = minimum}}
			);
		};
		const EntityID critical = box({0.0F, 8.0F}, StoragePriority::Critical, 0);
		const EntityID low = box({0.0F, -8.0F}, StoragePriority::Low, 20);
		const EntityID chopper = createChopper({-20.0F, 0.0F}, {});
		for (int tree = 0; tree < 8; ++tree) {
			remember(chopper, {-20.0F - (3.0F * static_cast<float>(tree)), 0.0F}, "Ash", assets::CapabilityType::Harvestable);
		}
		const EntityID hauler = createColonist({0.0F, 0.0F});
		set(hauler, "gathering", kWorkForbidden);
		watcher = hauler;
		ASSERT_TRUE(runLanding([&] { return stored(low, "Wood") + stored(critical, "Wood") >= 20U; }, 12000));
		EXPECT_EQ(stored(low, "Wood"), 20U);
		bool cutAgain = false;
		runLanding([&] {
			cutAgain = cutAgain || running(chopper, "cut_and_leave");
			return false;
		});
		EXPECT_FALSE(cutAgain);
		EXPECT_EQ(stored(low, "Wood"), 20U);
		EXPECT_EQ(stored(critical, "Wood") + lying(woodId) + carried(hauler, "Wood"), 0U);
	}

	// Wood wanted, two choppers who may not haul: what they have cut, let lie, and are cutting never passes the need by more
	// than one tree. They stop there, with nothing in hand.
	TEST_F(CutAndLeaveTest, TwoChoppersNeverCutMoreThanOneTreePastTheNeed) {
		constexpr uint32_t kNeed = 14; // two trees and a bit: the third is one chopper's, however they keep in step
		setMinimum(ruledStorageContainer({0.0F, 8.0F}, storageBoxRules()), "Wood", kNeed);
		const std::vector<EntityID> choppers{
			createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}, {-30.0F, 9.0F}, {-30.0F, 18.0F}}),
			createChopper({1.0F, 0.0F}, {{30.0F, 0.0F}, {30.0F, 9.0F}, {30.0F, 18.0F}})
		};
		uint32_t most = 0;
		int		 atOnce = 0;
		runLanding([&] {
			const auto cutting = static_cast<int>(std::ranges::count_if(choppers, [&](EntityID each) { return running(each, "cut_and_leave"); }));
			most = std::max(most, lying(woodId) + static_cast<uint32_t>(cutting) * kTreeYield);
			atOnce = std::max(atOnce, cutting);
			for (const EntityID chopper : choppers) {
				EXPECT_EQ(carried(chopper, "Wood"), 0U);
			}
			return false;
		}, 6000);
		EXPECT_EQ(atOnce, 2);
		EXPECT_EQ(lying(woodId), 18U) << "three trees cover 14";
		EXPECT_LE(most, kNeed + kTreeYield);
	}

	// Six raw materials wanted, one chopper knowing an oak and the other a pine, neither allowed to haul: the wood one is
	// cutting, and what then lies there, is all six, so the pine stands. It covers one who would carry his Resin in too.
	TEST_F(CutAndLeaveTest, OneYieldCutAndLeftMeetsTheCategoryForEveryOther) {
		registerItem("Resin", 1, 0.5F);
		registerTree("Pine", "Resin", kTreeYield);
		const uint32_t resin = assets::AssetRegistry::Get().getDefNameId("Resin");
		const EntityID container = ruledStorageContainer({0.0F, 8.0F}, storageBoxRules());
		world->getComponent<StorageConfiguration>(container)->setRule(
			StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = kTreeYield}
		);
		const EntityID oaks = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		ASSERT_TRUE(runStill([&] { return running(oaks, "cut_and_leave"); }));
		const EntityID pines = createChopper({1.0F, 0.0F}, {});
		const EntityID carrier = createColonist({2.0F, 0.0F});
		for (const EntityID each : {pines, carrier}) {
			remember(each, {10.0F, 0.0F}, "Pine", assets::CapabilityType::Harvestable);
		}
		EXPECT_FALSE(runStill([&] { return running(pines, "cut_and_leave") || running(carrier, "cut_and_carry_in"); }));
		world->destroyEntity(carrier);
		bool cut = false;
		runLanding([&] {
			cut = cut || running(pines, "cut_and_leave");
			return false;
		});
		EXPECT_FALSE(cut);
		EXPECT_EQ(lying(woodId), kTreeYield);
		EXPECT_EQ(lying(resin), 0U);
		const auto children = GoalTaskRegistry::Get().getChildGoals(GoalTaskRegistry::Get().getGoalByDestination(container)->id);
		EXPECT_TRUE(std::ranges::none_of(children, [&](const GoalTask* child) { return child->yieldDefNameId == woodId; }))
			<< "the only oak is felled, so the wood counts with no cut open for it";

		// Two more are wanted than the wood comes to.
		set(oaks, "gathering", kWorkForbidden);
		world->getComponent<StorageConfiguration>(container)->setRule(
			StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = kTreeYield + 2}
		);
		ecs::storageChanged(*world);
		EXPECT_TRUE(runStill([&] { return running(pines, "cut_and_leave"); }));
	}

	// Twenty Wood are wanted by one storage container by name, and six raw materials by another. The six that lie there are
	// the first one's, so the pine is cut for the second.
	TEST_F(CutAndLeaveTest, GoodsAnotherContainerWantsByNameLeaveTheCategoryShort) {
		registerItem("Resin", 1, 0.5F);
		registerTree("Pine", "Resin", kTreeYield);
		setMinimum(ruledStorageContainer({0.0F, 8.0F}, {}), "Wood", 20);
		const EntityID container = ruledStorageContainer({4.0F, 8.0F}, storageBoxRules());
		world->getComponent<StorageConfiguration>(container)->setRule(
			StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = kTreeYield}
		);
		// He may do nothing, but knows an oak, which keeps a cut for Wood open.
		set(createChopper({-1.0F, 0.0F}, {{-30.0F, 0.0F}}), "gathering", kWorkForbidden);
		const EntityID pines = createChopper({0.0F, 0.0F}, {});
		makePile({-6.0F, 0.0F}, woodId, kTreeYield);
		remember(pines, {-6.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);
		remember(pines, {10.0F, 0.0F}, "Pine", assets::CapabilityType::Harvestable);
		EXPECT_TRUE(runStill([&] { return running(pines, "cut_and_leave"); }));
	}

	// Wood short of its own minimum, and six of it being cut to be left: a pull of Stone for the category leaves room for
	// those six, and is made once the category is short of more than them, however much Wood is still lacking.
	TEST_F(CutAndLeaveTest, APullForTheCategoryLeavesRoomForWhatIsBeingCut) {
		const EntityID container = ruledStorageContainer({0.0F, 8.0F}, storageBoxRules());
		const auto	   keep = [&](uint32_t minimum) {
			world->getComponent<StorageConfiguration>(container)->setRule(
				StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = minimum}
			);
			setMinimum(container, "Wood", minimum);
		};
		keep(kTreeYield);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		ASSERT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		const EntityID hauler = createColonist({1.0F, 0.0F});
		storageHolding({6.0F, 0.0F}, "Stone", 20, {hauler});
		ecs::storageChanged(*world);
		EXPECT_FALSE(setsOutToStorage(hauler));
		keep(kTreeYield + 4);
		EXPECT_TRUE(setsOutToStorage(hauler));
		EXPECT_TRUE(running(chopper, "cut_and_leave"));
	}

	// What there is comes before a tree. A bench beside a box that holds its wood is not a chopper's to cut for. The box
	// emptied, he cuts, and claims nothing toward the bench: wood stored while he is at it is the crafter's to fetch.
	TEST_F(CutAndLeaveTest, ACrafterIsNeverKeptFromStoredWoodByATreeBeingCut) {
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}, {-30.0F, 9.0F}});
		const EntityID container = storageHolding({3.0F, 0.0F}, "Wood", 2, {chopper});
		makeStation({0.0F, 6.0F}, {{"Wood", 2}}, 1);
		EXPECT_FALSE(runStill([&] { return running(chopper, "cut_and_leave"); })) << "the box holds what the bench wants";

		ecs::removeItem(*world->getComponent<Inventory>(container), "Wood", 2);
		ecs::storageChanged(*world);
		ASSERT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		const EntityID crafter = createColonist({1.0F, 0.0F});
		remember(crafter, {3.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		ecs::addItem(*world->getComponent<Inventory>(container), "Wood", 2);
		ecs::storageChanged(*world);
		EXPECT_EQ(setsOutOn(crafter), "haul_from_container");
	}

	// The tree a chopper is felling to leave covers the bench for a colonist who would carry his own cut in, and wood on its
	// way to storage covers it for the chopper: nobody cuts a second time for goods already coming.
	TEST_F(CutAndLeaveTest, GoodsComingAreNotCutForAgain) {
		makeStation({0.0F, 6.0F}, {{"Wood", 2}}, 1);
		ruledStorageContainer({0.0F, -30.0F}, storageBoxRules());
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}, {-30.0F, 9.0F}});
		ASSERT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		const EntityID other = createColonist({1.0F, 0.0F});
		set(other, "supply", kWorkForbidden);
		set(other, "supply_workbenches", workPriorityOn());
		remember(other, {30.0F, 0.0F}, "Oak", assets::CapabilityType::Harvestable);
		EXPECT_FALSE(runStill([&] { return running(other, "cut_and_carry_in"); }));

		ASSERT_TRUE(runLanding([&] { return lying(woodId) == kTreeYield; }));
		set(other, "supply_workbenches", kWorkForbidden);
		remember(other, {-30.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);
		for (int frame = 0; frame < 2000 && carried(other, "Wood") < kTreeYield; ++frame) {
			arriveEveryone();
			update();
		}
		ASSERT_EQ(carried(other, "Wood"), kTreeYield);
		ASSERT_EQ(lying(woodId), 0U);
		EXPECT_FALSE(runStill([&] { return running(chopper, "cut_and_leave"); })) << "a hauler has lifted the wood for the box";
		EXPECT_EQ(carried(other, "Wood"), kTreeYield);
	}

	// A pile someone has set out for is counted once, off what the bench wants: the rest is still to cut.
	TEST_F(CutAndLeaveTest, APileOnItsWayIsNotCountedTwice) {
		makeStation({0.0F, 6.0F}, {{"Wood", 8}}, 1);
		makePile({20.0F, 0.0F}, woodId, 6);
		const EntityID hauler = createColonist({1.0F, 0.0F});
		set(hauler, "gathering", kWorkForbidden);
		remember(hauler, {20.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runStill([&] { return running(hauler, "haul_from_pile"); }));
		ASSERT_EQ(claimedUnits(hauler, ClaimKind::SourceQuantity), 6U);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		EXPECT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
	}

	// Of wood someone has claimed part of, to bring to the bench, only the rest is there for the storage container.
	TEST_F(CutAndLeaveTest, WoodPartlyClaimedCountsForTheRest) {
		for (const bool inStorage : {false, true}) {
			for (const uint32_t minimum : {6U, 7U}) {
				SCOPED_TRACE(::testing::Message() << (inStorage ? "stored" : "lying") << ", minimum " << minimum);
				startOver();
				const EntityID hauler = createColonist({1.0F, 0.0F});
				set(hauler, "gathering", kWorkForbidden);
				set(hauler, "stock", kWorkForbidden);
				if (inStorage) {
					storageHolding({20.0F, 0.0F}, "Wood", 8, {hauler});
				} else {
					makePile({20.0F, 0.0F}, woodId, 8);
					remember(hauler, {20.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);
				}
				makeStation({0.0F, 6.0F}, {{"Wood", 2}}, 1);
				ASSERT_TRUE(runStill([&] { return claimedUnits(hauler, ClaimKind::SourceQuantity) == 2; }));
				setMinimum(ruledStorageContainer({0.0F, 8.0F}, storageBoxRules()), "Wood", minimum);
				const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
				EXPECT_EQ(runStill([&] { return running(chopper, "cut_and_leave"); }), minimum > 6);
			}
		}
	}

	// A hauler brings the bench two of the fourteen in his arms. The twelve over are as good as lying there, counted once.
	TEST_F(CutAndLeaveTest, WoodInAHaulersArmsPastWhatHeIsBringingCounts) {
		makeStation({0.0F, 6.0F}, {{"Wood", 2}}, 1);
		const EntityID hauler = createColonist({1.0F, 0.0F});
		set(hauler, "gathering", kWorkForbidden);
		runStill([] { return false; }); // the bench asks before he has the wood, or he would set it down as unwanted
		ASSERT_EQ(ecs::liftArmful(*world->getComponent<Inventory>(hauler), assets::AssetRegistry::Get(), "Wood", 14), 14U);
		ASSERT_TRUE(runStill([&] { return running(hauler, "carry_in"); }));
		ASSERT_EQ(claimedUnits(hauler, ClaimKind::InFlight), 2U);
		const EntityID container = ruledStorageContainer({0.0F, 8.0F}, storageBoxRules());
		setMinimum(container, "Wood", 12);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		EXPECT_FALSE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		setMinimum(container, "Wood", 13);
		EXPECT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		EXPECT_EQ(carried(hauler, "Wood"), 14U);
	}

	// With no room in his pack he cuts a one-hand plant once like any other: the whole yield lies beside it, he knows of it,
	// and his pack is as it was. So for a plant that gives over several cuts.
	TEST_F(CutAndLeaveTest, AFullPackKeepsNothingFromBeingLeft) {
		for (const bool pooled : {false, true}) {
			SCOPED_TRACE(pooled ? "a pool" : "one yield");
			startOver();
			registerItem("Pebble", 1, 1.5F);
			registerItem("Junk", 1, 1.0F);
			assets::AssetDefinition rock;
			rock.defName = rock.label = "PebbleRock";
			rock.capabilities.harvestable = assets::HarvestableCapability{};
			rock.capabilities.harvestable->yieldDefName = "Pebble";
			rock.capabilities.harvestable->amountMin = rock.capabilities.harvestable->amountMax = 3;
			rock.capabilities.harvestable->durability = 100.0F;
			rock.capabilities.harvestable->orderKind = "mine";
			rock.capabilities.harvestable->totalResourceMin = rock.capabilities.harvestable->totalResourceMax = pooled ? 9 : 0;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(rock));
			uint32_t pool = 9;
			actions->setDecrementResourceCallback([&pool](const std::string&, world::WorldPoint, uint32_t asked) {
				const uint32_t drawn = std::min(asked, pool);
				pool -= drawn;
				return ActionSystem::ResourceDraw{drawn, pool == 0};
			});
			setMinimum(ruledStorageContainer({0.0F, 8.0F}, storageBoxRules()), "Pebble", 3);
			const EntityID chopper = createChopper({0.0F, 0.0F}, {});
			set(chopper, "supply", workPriorityOn()); // so he keeps what is in his pack
			remember(chopper, {-10.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
			auto& inventory = *world->getComponent<Inventory>(chopper);
			ecs::addItem(inventory, "Junk", 35);
			const uint32_t pebble = assets::AssetRegistry::Get().getDefNameId("Pebble");
			ASSERT_EQ(ecs::pickupUnitsThatFit(inventory, assets::AssetRegistry::Get(), "Pebble", ecs::carriedCargoMassKg(inventory, assets::AssetRegistry::Get())), 0U);
			int	 cuts = 0;
			bool atIt = false;
			runLanding([&] {
				const bool now = running(chopper, "cut_and_leave") && world->getComponent<Action>(chopper)->isActive();
				cuts += now && !atIt ? 1 : 0;
				atIt = now;
				return false;
			});
			EXPECT_EQ(cuts, 1);
			EXPECT_EQ(lying(pebble), 3U);
			EXPECT_EQ(pool, pooled ? 6U : 9U);
			EXPECT_EQ(world->getComponent<Memory>(chopper)->worldEntitiesOfDef(pebble).size(), 1U);
			EXPECT_EQ(carried(chopper, "Pebble"), 0U);
			EXPECT_EQ(carried(chopper, "Junk"), 35U);
		}
	}

	class CutAndLeaveOnRealGroundTest : public CutAndLeaveTest {
	  protected:
		EmptyPlacement emptyPlacement;
	};

	// On real ground the one hauler has never seen the pile, and nobody has failed to get to it: it is there to fetch, so of
	// ten trees the one that covers the need falls.
	TEST_F(CutAndLeaveOnRealGroundTest, APileTheHaulerHasNotSeenYetStopsTheCutting) {
		NavigationSystem& nav = world->registerSystem<NavigationSystem>();
		nav.setGround(ecs::testing::openLand());
		nav.setPlacementData(&emptyPlacement.executor);
		ai->setNavigationSystem(&nav);
		setMinimum(ruledStorageContainer({0.0F, 8.0F}, storageBoxRules()), "Wood", 5);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {});
		for (int tree = 0; tree < 10; ++tree) {
			remember(chopper, {-4.0F, -18.0F + 4.0F * static_cast<float>(tree)}, "Oak", assets::CapabilityType::Harvestable);
		}
		const EntityID hauler = createColonist({10.0F, 0.0F});
		set(hauler, "gathering", kWorkForbidden);
		nav.finishPendingBuilds();
		ASSERT_TRUE(nav.connected(world->getComponent<Location>(chopper)->point, world->getComponent<Location>(hauler)->point));
		runLanding([] { return false; }, 2000);
		EXPECT_EQ(lying(woodId), kTreeYield);
		EXPECT_TRUE(world->getComponent<Memory>(hauler)->worldEntitiesOfDef(woodId).empty());
	}

	// The bench has first call on what lies there, and the storage container what is over.
	TEST_F(CutAndLeaveTest, WoodForTheBenchIsNotCountedForTheStorageContainerToo) {
		makeStation({0.0F, 6.0F}, {{"Wood", kTreeYield}}, 1);
		setMinimum(ruledStorageContainer({0.0F, 8.0F}, storageBoxRules()), "Wood", kTreeYield);
		createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}, {-30.0F, 9.0F}, {-30.0F, 18.0F}});
		runLanding([] { return false; });
		EXPECT_EQ(lying(woodId), 2 * kTreeYield);
	}

	struct WoodInStorage {
		const char*								   name;
		uint32_t								   bench; // what a bench wants; 0 for no bench
		std::vector<std::pair<uint32_t, uint32_t>> containers; // each one's wood and minimum
		bool									   cuts;
	};
	class WoodInStorageTest : public CutAndLeaveTest, public ::testing::WithParamInterface<WoodInStorage> {};

	// Stored wood saves a tree for whoever may take it: a bench all there is, a storage container short of its minimum what
	// another of its own level holds past its own, the bench's share off that first.
	TEST_P(WoodInStorageTest, SavesATreeForWhoeverMayTakeIt) {
		const WoodInStorage& wood = GetParam();
		const EntityID		 chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		if (wood.bench > 0) {
			makeStation({0.0F, 6.0F}, {{"Wood", wood.bench}}, 1);
		}
		float east = 0.0F;
		for (const auto& [held, minimum] : wood.containers) {
			setMinimum(storageHolding({east += 4.0F, 8.0F}, "Wood", held, {chopper}), "Wood", minimum);
		}
		EXPECT_EQ(runStill([&] { return running(chopper, "cut_and_leave"); }), wood.cuts);
	}

	INSTANTIATE_TEST_SUITE_P(
		CutAndLeave,
		WoodInStorageTest,
		::testing::Values(
			WoodInStorage{"ABenchTakesAMinimum", 2, {{2, 2}}, false}, WoodInStorage{"AnotherHasItToSpare", 0, {{16, 10}, {0, 6}}, false},
			WoodInStorage{"AnotherIsAtItsMinimum", 0, {{10, 10}, {0, 6}}, true},
			WoodInStorage{"TheBenchHasTheSpareWood", 6, {{16, 10}, {0, 6}}, true},
			WoodInStorage{"SpareWoodIsNotSharedTwice", 0, {{16, 10}, {0, 6}, {0, 6}}, true}
		),
		[](const auto& info) { return std::string(info.param.name); }
	);

	// A load brought for one storage container's minimum is more than that one lacks, and the rest is there for the next.
	TEST_F(CutAndLeaveTest, WhatALoadBringsPastAMinimumIsThereForTheNextStorageContainer) {
		const EntityID near = ruledStorageContainer({0.0F, 8.0F}, storageBoxRules());
		setMinimum(near, "Wood", 2);
		makePile({20.0F, 0.0F}, woodId, 6);
		const EntityID hauler = createColonist({1.0F, 0.0F});
		set(hauler, "gathering", kWorkForbidden);
		remember(hauler, {20.0F, 0.0F}, "Wood", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runStill([&] { return running(hauler, "haul_from_pile"); }));
		ASSERT_EQ(claimedUnits(hauler, ClaimKind::SourceQuantity), 6U);
		const EntityID next = ruledStorageContainer({4.0F, 8.0F}, storageBoxRules());
		setMinimum(next, "Wood", 4);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		EXPECT_FALSE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		setMinimum(next, "Wood", 5);
		EXPECT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(getTask(hauler)->chain.goal.rootGoalId)->destinationEntity, near) << "he is still bringing it there";
	}

	struct ContainerWithNoMinimum {
		const char*		name;
		StoragePriority priority;
		glm::vec2		position;
	};
	class ContainerWithNoMinimumTest : public CutAndLeaveTest, public ::testing::WithParamInterface<ContainerWithNoMinimum> {};

	// Beside a storage container that takes any wood and asks for none, the one that asks for ten gets them, and the
	// cutting stops there: the hauler does not take each load to the other while the chopper fells the forest.
	TEST_P(ContainerWithNoMinimumTest, TheOneWithAMinimumIsFilledAndTheCuttingStops) {
		const ContainerWithNoMinimum& other = GetParam();
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-20.0F, 0.0F}, {-20.0F, 9.0F}, {-20.0F, 18.0F}, {-20.0F, 27.0F}, {-20.0F, 36.0F}});
		watcher = createColonist({2.0F, 0.0F});
		set(watcher, "gathering", kWorkForbidden);
		const EntityID asking = ruledStorageContainer({8.0F, 5.0F}, storageBoxRules());
		setMinimum(asking, "Wood", 10);
		const EntityID taking = storageHolding(other.position, "Wood", 0, {chopper, watcher}, other.priority);
		runLanding([] { return false; }, 6000);
		EXPECT_GE(stored(asking, "Wood"), 10U);
		EXPECT_EQ(stored(asking, "Wood") + stored(taking, "Wood") + lying(woodId), 2 * kTreeYield);
	}

	INSTANTIATE_TEST_SUITE_P(
		CutAndLeave,
		ContainerWithNoMinimumTest,
		::testing::Values(
			ContainerWithNoMinimum{"OfItsLevelAndNearer", StoragePriority::Medium, {-5.0F, 5.0F}},
			ContainerWithNoMinimum{"OfAHigherLevel", StoragePriority::High, {25.0F, 5.0F}},
			ContainerWithNoMinimum{"OfAHigherLevelAndNearer", StoragePriority::High, {-5.0F, 5.0F}}
		),
		[](const auto& info) { return std::string(info.param.name); }
	);

	// Goods farther off than anyone goes for work are nobody's to fetch.
	TEST_F(CutAndLeaveTest, WoodTooFarOffToFetchDoesNotStopTheCutting) {
		constexpr float kFar = kWorkDistanceLimitMeters + 100.0F;
		makeStation({0.0F, 6.0F}, {{"Wood", 2}}, 1);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		storageHolding({kFar, 0.0F}, "Wood", 20, {chopper});
		makePile({0.0F, kFar}, woodId, 20);
		remember(chopper, {0.0F, kFar}, "Wood", assets::CapabilityType::Carryable);
		EXPECT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
	}

	// A cut to be left serves whoever wants the goods. The bench he set out for supplied by someone else, he goes on to the
	// same plant for the other one, though he has heard of one a little nearer.
	TEST_F(CutAndLeaveTest, TheGoalHeCutForMetHeGoesOnToTheSamePlant) {
		const std::vector<EntityID> stations{
			makeStation({0.0F, 6.0F}, {{"Wood", 2}}, 1), makeStation({3.0F, 6.0F}, {{"Wood", 2}}, 1)
		};
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		set(chopper, "crafting", kWorkForbidden);
		ASSERT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		const uint64_t setOutOn = getTask(chopper)->instanceId;
		const EntityID cutFor = GoalTaskRegistry::Get().getGoal(getTask(chopper)->chain.goal.rootGoalId)->destinationEntity;
		ASSERT_EQ(std::ranges::count(stations, cutFor), 1);
		remember(chopper, {-27.0F, 0.0F}, "Oak", assets::CapabilityType::Harvestable);
		ecs::addItem(*world->getComponent<Inventory>(cutFor), "Wood", 2);
		ecs::storageChanged(*world);
		runStill([] { return false; });
		EXPECT_EQ(optionsOn(chopper, "cut_and_leave"), 1U) << "only the other bench still wants wood";
		EXPECT_TRUE(running(chopper, "cut_and_leave"));
		EXPECT_EQ(getTask(chopper)->instanceId, setOutOn);
	}

	// Each kind of carrying decides for its own goods: one who may stock but not supply carries his cut to the box, and
	// leaves the one he makes for the bench.
	TEST_F(CutAndLeaveTest, WhatHeMayNotCarryIsDecidedByWhoWantsIt) {
		const EntityID container = ruledStorageContainer({0.0F, 8.0F}, storageBoxRules());
		setMinimum(container, "Wood", 2);
		const EntityID colonist = createChopper({0.0F, 0.0F}, {{-10.0F, 0.0F}, {-10.0F, 9.0F}});
		set(colonist, "hauling", workPriorityOn());
		set(colonist, "supply", kWorkForbidden);
		ASSERT_TRUE(runLanding([&] { return stored(container, "Wood") == kTreeYield; }));
		EXPECT_EQ(lying(woodId), 0U);

		ecs::removeItem(*world->getComponent<Inventory>(container), "Wood", stored(container, "Wood"));
		setMinimum(container, "Wood", 0);
		makeStation({0.0F, 6.0F}, {{"Wood", 2}}, 1);
		ASSERT_TRUE(runLanding([&] { return running(colonist, "cut_and_leave"); }));
		EXPECT_TRUE(runLanding([&] { return lying(woodId) == kTreeYield; }));
	}

#ifdef DEVELOPMENT_BUILD
	// How short the colony is of an item is worked out once a decision, however many goals want it.
	TEST_F(CutAndLeaveTest, AnItemsShortfallIsCountedOnceADecision) {
		for (const float east : {0.0F, 4.0F, 8.0F}) {
			setMinimum(ruledStorageContainer({east, 8.0F}, storageBoxRules()), "Wood", 10);
		}
		makeStation({0.0F, 6.0F}, {{"Wood", 2}}, 1);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}, {-30.0F, 9.0F}});
		ASSERT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		const uint64_t before = shortfallsCounted();
		decide(chopper);
		EXPECT_GE(optionsOn(chopper, "cut_and_leave"), 4U);
		EXPECT_EQ(shortfallsCounted() - before, 1U);
	}

	// So is what the goods about would meet of a category, however many storage containers are short of it.
	TEST_F(CutAndLeaveTest, WhatMeetsACategoryIsCountedOnceADecision) {
		registerItem("Resin", 1, 0.5F);
		registerTree("Pine", "Resin", kTreeYield);
		for (const float east : {0.0F, 4.0F, 8.0F}) {
			world->getComponent<StorageConfiguration>(ruledStorageContainer({east, 8.0F}, storageBoxRules()))
				->setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10});
		}
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-30.0F, 0.0F}});
		remember(chopper, {-30.0F, 9.0F}, "Pine", assets::CapabilityType::Harvestable);
		makePile({-6.0F, 0.0F}, stoneId, 2);
		remember(chopper, {-6.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		const uint64_t before = suppliesCounted();
		decide(chopper);
		EXPECT_GE(optionsOn(chopper, "cut_and_leave"), 6U) << "each yield for each storage container";
		EXPECT_EQ(suppliesCounted() - before, 3U) << "Wood, Resin, and Stone";
	}
#endif

	// Switching hauling off, he sets down what he has of the colony's goods, and keeps his food and his tool. What he set
	// down is there for the bench he might not supply, so he cuts no more of it.
	TEST_F(CutAndLeaveTest, GoodsHeMayNoLongerCarryAreSetDownAndHisOwnThingsKept) {
		registerItem("Axe", 1, 1.0F, 1, false, assets::ItemCategory::Tool);
		registerTree("StickTree", "Stick", 2);
		makeStation({0.0F, 6.0F}, {{"Stick", 5}}, 1);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		remember(colonist, {-10.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		set(colonist, "supply", kWorkForbidden);
		set(colonist, "gathering", kWorkForbidden);
		auto&		   inventory = *world->getComponent<Inventory>(colonist);
		ecs::addItem(inventory, "Stick", 5);
		ecs::addItem(inventory, "Berry", 2);
		ecs::addItem(inventory, "Axe", 1);
		inventory.leftHand = ItemStack{"Stone", 3};
		runLanding([] { return false; }, 60);
		EXPECT_EQ(lying(stickId), 0U);

		set(colonist, "gathering", workPriorityOn());
		set(colonist, "hauling", kWorkForbidden);
		EXPECT_FALSE(runLanding([&] { return running(colonist, "cut_and_leave"); }, 60));
		EXPECT_EQ(lying(stickId), 5U);
		EXPECT_EQ(lying(stoneId), 3U);
		EXPECT_EQ(carried(colonist, "Stick") + carried(colonist, "Stone"), 0U);
		EXPECT_EQ(carried(colonist, "Berry"), 2U);
		EXPECT_EQ(carried(colonist, "Axe"), 1U);
	}

	// At a craft he puts them down in the update after, and crafts on.
	TEST_F(CutAndLeaveTest, GoodsForbiddenWhileHeCraftsAreSetDownInTheNextUpdate) {
		const EntityID station = makeStation({10.0F, 0.0F}, {{"Stone", 1}}, 1, "Berry", 1.0e6F);
		addItem(*world->getComponent<Inventory>(station), "Stone", 1);
		ruledStorageContainer({0.0F, 20.0F}, storageBoxRules());
		const EntityID colonist = createColonist({0.0F, 0.0F});
		ASSERT_TRUE(runStill([&] { return running(colonist, "craft_at_station"); }));
		arriveEveryone();
		ASSERT_TRUE(runStill([&] { return world->getComponent<Action>(colonist)->isActive(); }));
		ecs::addItem(*world->getComponent<Inventory>(colonist), "Stick", 5);
		runStill([] { return false; }, 40);
		ASSERT_EQ(carried(colonist, "Stick"), 5U);

		set(colonist, "hauling", kWorkForbidden);
		world->update(0.016F);
		EXPECT_EQ(carried(colonist, "Stick"), 0U);
		EXPECT_TRUE(running(colonist, "craft_at_station") && world->getComponent<Action>(colonist)->isActive());
	}

	// A spare he holds from before hauling was forbidden meets no need he can't bring it to. He sets it down for the one who
	// supplies the bench, and goes on cutting for the jobs after.
	TEST_F(CutAndLeaveTest, ASpareInHisPackHoldsUpNoWork) {
		registerTree("StickTree", "Stick", 2);
		const EntityID station = makeStation({0.0F, 6.0F}, {{"Stick", 1}}, 4);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {});
		ecs::addItem(*world->getComponent<Inventory>(chopper), "Stick", 1);
		for (const float south : {0.0F, 9.0F, 18.0F}) {
			remember(chopper, {-10.0F, south}, "StickTree", assets::CapabilityType::Harvestable);
		}
		set(chopper, "crafting", kWorkForbidden);
		watcher = createColonist({2.0F, 0.0F});
		set(watcher, "gathering", kWorkForbidden);
		EXPECT_TRUE(runLanding([&] { return crafted(station); }));
		EXPECT_EQ(carried(chopper, "Stick"), 0U);
	}

	// Free to stock and not to supply, he keeps a spare stick for a storage container, and it holds up no cut for the bench. An
	// armful he would set down before the cut is there for the bench already, so he never sets out for a tree.
	TEST_F(CutAndLeaveTest, OnlyAnArmfulHeWouldSetDownCountsForTheBenchHeMayNotSupply) {
		registerTree("StickTree", "Stick", 2);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{5.0F, 0.0F}}); // the oak nearer, so it would be cut first
		set(chopper, "hauling", workPriorityOn());
		set(chopper, "supply", kWorkForbidden);
		remember(chopper, {-10.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		makeStation({0.0F, 6.0F}, {{"Stick", 1}, {"Wood", 2}}, 1);
		// The bench asks before he has the wood in hand: with nobody asking he would set it down as unwanted.
		set(chopper, "gathering", kWorkForbidden);
		runLanding([] { return false; }, 120);
		set(chopper, "gathering", workPriorityOn());
		auto& inventory = *world->getComponent<Inventory>(chopper);
		ecs::addItem(inventory, "Stick", 1);
		ASSERT_EQ(ecs::liftArmful(inventory, assets::AssetRegistry::Get(), "Wood", 2), 2U);
		bool wentForWood = false;
		runLanding([&] {
			wentForWood |= running(chopper, "cut_and_leave") && world->getComponent<Task>(chopper)->chain.goal.item == woodId;
			return false;
		});
		EXPECT_EQ(lying(stickId), 2U);
		EXPECT_EQ(carried(chopper, "Stick"), 1U);
		EXPECT_EQ(lying(woodId), 2U);
		EXPECT_FALSE(wentForWood) << "he set out for a tree with its wood in hand";
	}

	// The wood in his hands covers part of what the bench wants. He sets it down before he goes to cut the rest, not at the
	// tree, where it would be the farther to carry.
	TEST_F(CutAndLeaveTest, AnArmfulOfTheSameWoodIsSetDownBeforeTheCut) {
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{30.0F, 0.0F}});
		set(chopper, "hauling", workPriorityOn());
		set(chopper, "supply", kWorkForbidden);
		set(chopper, "gathering", kWorkForbidden);
		makeStation({0.0F, 6.0F}, {{"Wood", 8}}, 1);
		runLanding([] { return false; }, 120);
		set(chopper, "gathering", workPriorityOn());
		ASSERT_EQ(ecs::liftArmful(*world->getComponent<Inventory>(chopper), assets::AssetRegistry::Get(), "Wood", 2), 2U);
		ASSERT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
		EXPECT_EQ(carried(chopper, "Wood"), 0U);
	}

	/// One Smock, which is its own thing and grows on a bush, where the test puts it.
	class CutAndLeaveOwnThingsTest : public CutAndLeaveTest {
	  protected:
		void SetUp() override {
			CutAndLeaveTest::SetUp();
			assets::AssetDefinition smock;
			smock.defName = smock.label = "Smock";
			smock.category = assets::ItemCategory::RawMaterial;
			smock.capabilities.carryable = assets::CarryableCapability{1};
			smock.itemProperties = assets::ItemProperties{.stackSize = 1};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(smock));
			registerTree("SmockBush", "Smock", 1);
		}
	};

	// Forbidden to haul, he sets down the shared one in his pack and keeps his own.
	TEST_F(CutAndLeaveOwnThingsTest, WhatIsHisIsNoGoodsToSetDown) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		auto&		   inventory = *world->getComponent<Inventory>(colonist);
		std::array<EntityID, 2> smocks{};
		for (EntityID& smock : smocks) {
			Goods one = makeGoods(*world, "Smock", 1);
			smock = one.uniqueItems().front();
			ASSERT_TRUE(inventory.addItem(std::move(one)).empty());
		}
		setOwner(*world, smocks[0], colonist);
		set(colonist, "hauling", kWorkForbidden);
		runLanding([] { return false; }, 60);
		EXPECT_TRUE(holdsItem(inventory, smocks[0]));
		EXPECT_FALSE(holdsItem(inventory, smocks[1]));
	}

	// The bench can have only what is shared and nobody is on their way for by its id: any other smock, lying or stored,
	// leaves it to be cut.
	TEST_F(CutAndLeaveOwnThingsTest, OnlyWhatTheBenchMayHaveStopsTheCutting) {
		for (const bool inStorage : {false, true}) {
			for (const std::string_view whose : {"nobody's", "somebody's", "claimed"}) {
				SCOPED_TRACE(::testing::Message() << (inStorage ? "stored, " : "lying, ") << whose);
				startOver();
				const EntityID		chopper = createChopper({0.0F, 0.0F}, {});
				constexpr glm::vec2 kAt{20.0F, 0.0F};
				EntityID			smock = kInvalidEntity;
				if (inStorage) {
					const EntityID container = storageHolding(kAt, "Wood", 0, {chopper});
					Goods one = makeGoods(*world, "Smock", 1);
					smock = one.uniqueItems().front();
					ASSERT_TRUE(world->getComponent<Inventory>(container)->addItem(std::move(one)).empty());
				} else {
					smock = world->getComponent<ResourceStack>(makePile(kAt, assets::AssetRegistry::Get().getDefNameId("Smock"), 1))->uniqueItem;
					remember(chopper, kAt, "Smock", assets::CapabilityType::Carryable);
				}
				const EntityID other = world->createEntity();
				if (whose == "somebody's") {
					setOwner(*world, smock, other);
				} else if (whose == "claimed") {
					Task onHisWay;
					onHisWay.chain.depth = 1;
					onHisWay.instanceId = onHisWay.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
					ASSERT_TRUE(onHisWay.claims.push(Claim::use(smock)));
					world->addComponent<Task>(other, onHisWay);
				}
				ecs::storageChanged(*world);
				remember(chopper, {-10.0F, 0.0F}, "SmockBush", assets::CapabilityType::Harvestable);
				makeStation({0.0F, 6.0F}, {{"Smock", 1}}, 1);
				EXPECT_EQ(runStill([&] { return running(chopper, "cut_and_leave"); }), whose != "nobody's");
			}
		}
	}

	// Beside one that is somebody's in the same storage container, the shared one is still one.
	TEST_F(CutAndLeaveOwnThingsTest, ASharedOneStoredWithSomebodysIsCountedOnce) {
		const EntityID chopper = createChopper({0.0F, 0.0F}, {});
		const EntityID container = storageHolding({20.0F, 0.0F}, "Wood", 0, {chopper});
		Goods		   two = makeGoods(*world, "Smock", 2);
		setOwner(*world, two.uniqueItems().front(), world->createEntity());
		ASSERT_TRUE(world->getComponent<Inventory>(container)->addItem(std::move(two)).empty());
		ecs::storageChanged(*world);
		remember(chopper, {-10.0F, 0.0F}, "SmockBush", assets::CapabilityType::Harvestable);
		makeStation({0.0F, 6.0F}, {{"Smock", 2}}, 1);
		EXPECT_TRUE(runStill([&] { return running(chopper, "cut_and_leave"); }));
	}

	struct HaulingChangedMidCut {
		const char* name;
		const char* chain; // the chain he runs before the change, and goes on running
		bool		forbiddenFirst;
	};
	class HaulingChangedMidCutTest : public CutAndLeaveTest, public ::testing::WithParamInterface<HaulingChangedMidCut> {};

	// Hauling switched on or off in mid-cut leaves him at the plant he is cutting. The wood lands beside it either way: he is
	// free to carry it in after, or may no longer.
	TEST_P(HaulingChangedMidCutTest, TheCutGoesOn) {
		const HaulingChangedMidCut& change = GetParam();
		const EntityID container = ruledStorageContainer({0.0F, 8.0F}, storageBoxRules());
		setMinimum(container, "Wood", 2);
		const EntityID chopper = createChopper({0.0F, 0.0F}, {{-10.0F, 0.0F}, {-10.0F, 9.0F}});
		set(chopper, "hauling", change.forbiddenFirst ? kWorkForbidden : workPriorityOn());
		const auto midCut = [&] { return running(chopper, change.chain) && world->getComponent<Action>(chopper)->isActive(); };
		ASSERT_TRUE(runLanding(midCut));
		set(chopper, "hauling", change.forbiddenFirst ? workPriorityOn() : kWorkForbidden);
		const float begun = world->getComponent<Action>(chopper)->elapsed;
		runLanding([] { return false; }, 60);
		ASSERT_TRUE(midCut()) << "he let go of the cut";
		EXPECT_GT(world->getComponent<Action>(chopper)->elapsed, begun) << "he began it again";

		ASSERT_TRUE(runLanding([&] { return lying(woodId) == kTreeYield; }));
		runLanding([] { return false; }, 1500);
		EXPECT_EQ(stored(container, "Wood"), change.forbiddenFirst ? kTreeYield : 0U);
		EXPECT_EQ(lying(woodId), change.forbiddenFirst ? 0U : kTreeYield);
	}

	INSTANTIATE_TEST_SUITE_P(
		CutAndLeave,
		HaulingChangedMidCutTest,
		::testing::Values(
			HaulingChangedMidCut{"SwitchedOn", "cut_and_leave", true}, HaulingChangedMidCut{"SwitchedOff", "cut_and_carry_in", false}
		),
		[](const auto& info) { return std::string(info.param.name); }
	);

	/// Trees that take an axe, and the axe.
	class FetchToolTest : public CutAndLeaveTest {
	  protected:
		static constexpr glm::vec2 kWoodStore{0.0F, 8.0F};

		void SetUp() override {
			CutAndLeaveTest::SetUp();
			registerTree("AxeOak", "Wood", kTreeYield, "chop", "Axe");
			registerItem("Axe", 1, 1.5F, 1, false, assets::ItemCategory::Tool);
			assets::AssetDefinition axe = *assets::AssetRegistry::Get().getDefinition("Axe");
			axe.toolType = "Axe";
			axe.itemProperties->stackSize = 1;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
			axeId = assets::AssetRegistry::Get().getDefNameId("Axe");
		}

		EntityID createFeller(glm::vec2 position, std::initializer_list<glm::vec2> trees) {
			const EntityID feller = createColonist(position);
			for (const glm::vec2 tree : trees) {
				remember(feller, tree, "AxeOak", assets::CapabilityType::Harvestable);
			}
			return feller;
		}

		/// A storage container that wants `minimum` Wood.
		EntityID wantWood(uint32_t minimum) {
			const EntityID container = ruledStorageContainer(kWoodStore, storageBoxRules());
			setMinimum(container, "Wood", minimum);
			return container;
		}

		/// The axe itself, lying there.
		EntityID looseAxe(glm::vec2 position, std::initializer_list<EntityID> known) {
			const EntityID pile = makePile(position, axeId, 1);
			for (const EntityID colonist : known) {
				remember(colonist, position, "Axe", assets::CapabilityType::Carryable);
			}
			return world->getComponent<ResourceStack>(pile)->uniqueItem;
		}

		/// An axe on his belt that is `owner`'s.
		void beltAxeOf(EntityID colonist, EntityID owner) {
			ItemStack axe = stackOf(*world, "Axe");
			setOwner(*world, axe.uniqueItem, owner);
			world->getComponent<Inventory>(colonist)->belt[0] = std::move(axe);
		}

		/// A storage container that takes tools alone and keeps `minimum` of its `axes`, which `seenBy` has seen, so the colony
		/// knows it.
		EntityID axeShelf(glm::vec2 position, uint32_t axes, uint32_t minimum, EntityID seenBy) {
			const EntityID shelf = ruledStorageContainer(
				position, {StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = StoragePriority::Medium, .minAmount = minimum}}
			);
			addItem(*world, *world->getComponent<Inventory>(shelf), "Axe", axes);
			ecs::storageChanged(*world);
			remember(seenBy, position, "StorageContainer", assets::CapabilityType::Storage);
			return shelf;
		}

		/// Where he is walking, from the landing.
		glm::vec2 heading(EntityID colonist) { return world::offset(kLanding, getTask(colonist)->chain.stepTarget.position); }

		/// The tree his cut is of, from the landing.
		glm::vec2 tree(EntityID colonist) { return world::offset(kLanding, getTask(colonist)->chain.source.position); }

		[[nodiscard]] bool fetching(EntityID colonist) { return running(colonist, "get_tool"); }

		/// He is at an action that lasts, whatever becomes of what he holds.
		void busy(EntityID colonist) {
			if (!world->hasComponent<Action>(colonist)) {
				world->addComponent<Action>(colonist, Action{});
			}
			Action& action = *world->getComponent<Action>(colonist);
			static const ActionValues kLasting{};
			action = Action{};
			action.values = &kLasting;
			action.state = ActionState::InProgress;
			action.duration = 1.0e9F;
		}

		void sendToSleep(EntityID colonist) {
			world->getComponent<NeedsComponent>(colonist)->get("energy").value = 0.0F;
			ASSERT_TRUE(runLanding([&] { return world->getComponent<Action>(colonist)->asleep(); }));
		}

		/// He is at the take of `item` itself.
		bool taking(EntityID colonist, EntityID item) {
			const Action& action = *world->getComponent<Action>(colonist);
			return action.isActive() && action.hasTakeSource() && action.takeSource().uniqueItem == item;
		}

		/// What anybody lets go of lies as the game lays it: the thing itself, in a pile that has its place.
		void layDownWhatIsLetGo() {
			const auto lay = [this](Goods goods, world::WorldPoint at, world::WorldPoint) {
				const EntityID pile = world->createEntity();
				ecs::setPosition(*world, pile, at);
				world->addComponent<Appearance>(pile, Appearance{goods.defName()});
				makeLoosePile(*world, pile, at, std::move(goods));
			};
			ai->setDropResourceCallback(lay);
			actions->setDropResourceCallback(lay);
		}

		/// A pack of `colonist`'s lying at `at`, laid by with an axe of theirs in it, and that axe.
		std::pair<EntityID, EntityID> axeInLaidByPack(EntityID colonist, glm::vec2 at) {
			registerItem("Backpack", 1, 1.0F, 1, false, assets::ItemCategory::Clothing);
			assets::AssetDefinition backpack = *assets::AssetRegistry::Get().getDefinition("Backpack");
			backpack.itemProperties->stackSize = 1;
			backpack.garment = std::make_shared<assets::GarmentDef>();
			assets::AssetRegistry::Get().registerTestDefinition(std::move(backpack));
			const EntityID pack =
				world->getComponent<ResourceStack>(makePile(at, assets::AssetRegistry::Get().getDefNameId("Backpack"), 1))->uniqueItem;
			setOwner(*world, pack, colonist);
			LaidByPack laidBy{.colonist = colonist, .goods = Inventory::createForColonist()};
			addItem(*world, laidBy.goods, "Axe", 1);
			const EntityID axe = laidBy.goods.items.front().uniqueItem;
			world->addComponent<LaidByPack>(pack, std::move(laidBy));
			return {pack, axe};
		}

		/// Why nobody fells.
		WorkStall whyNotFelled() {
			const OpenWorkCount open = countOpenWork(*world, ecs::testing::shippedEntries());
			return WorkStalls(*world, ecs::testing::shippedEntries(), open).of(rowNamed("fell_trees")).stall;
		}

		/// The axes in his hands, on his belt, and in his pack.
		uint32_t axesOn(EntityID colonist) {
			const auto& inventory = *world->getComponent<Inventory>(colonist);
			return carried(colonist, "Axe") + static_cast<uint32_t>(std::ranges::count_if(inventory.belt, [](const auto& slot) {
					   return slot.has_value() && slot->defName == "Axe";
				   }));
		}

		/// The axes themselves, in his hands, on his belt, and in his pack, or in a storage container.
		std::vector<EntityID> axesIn(EntityID holder) {
			std::vector<EntityID> axes;
			forEachHeldStack(*world->getComponent<Inventory>(holder), [&](const ItemStack& stack) {
				if (stack.defName == "Axe") {
					axes.push_back(stack.uniqueItem);
				}
				return true;
			});
			return axes;
		}

		/// The axes lying about.
		uint32_t looseAxes() {
			uint32_t axes = 0;
			world->visitEach<ResourceStack>([&](EntityID, const ResourceStack& pile) {
				const auto* thing = world->getComponent<UniqueItem>(pile.uniqueItem);
				axes += thing != nullptr && thing->defName == "Axe" ? pile.quantity : 0U;
				return true;
			});
			return axes;
		}

		uint32_t axeId = 0;
	};

	struct AxeSource {
		const char* name;
		uint32_t	onAShelf; // the axes on a storage container there, 0 for a loose one
		uint32_t	minimum;
	};
	class AxeSourceTest : public FetchToolTest, public ::testing::WithParamInterface<AxeSource> {};

	// A tree beside him and one beside the axe: he takes the one beside the axe, as the shorter walk of the two. It is one
	// task from the first step, for that tree by name, holding the tree and one axe however much wood is wanted, and as far
	// as the walk by way of the axe. A storage container's minimum keeps nothing from him.
	TEST_P(AxeSourceTest, HeSetsOutForTheAxeAndTheTreeBesideIt) {
		const AxeSource& source = GetParam();
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{-8.0F, 0.0F}, {33.0F, 0.0F}});
		if (source.onAShelf > 0) {
			axeShelf({30.0F, 0.0F}, source.onAShelf, source.minimum, feller);
		} else {
			looseAxe({30.0F, 0.0F}, {feller});
		}
		set(feller, "stock_materials", workPriorityOn());
		set(feller, "stock_tools", kWorkForbidden);
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		EXPECT_TRUE(running(feller, "cut_and_carry_in"));
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(30.0F, 0.0F)));
		EXPECT_TRUE(isNear(tree(feller), glm::vec2(33.0F, 0.0F)));
		EXPECT_EQ(getTask(feller)->reason, "Cutting AxeOak for Wood");
		EXPECT_EQ(claimedUnits(feller, ClaimKind::SourceQuantity), 1U);
		EXPECT_EQ(claimedUnits(feller, ClaimKind::Use), 1U);
		const EvaluatedOption* option = chainOptionOf(feller, "cut_and_carry_in", OptionStatus::Selected);
		ASSERT_NE(option, nullptr);
		EXPECT_EQ(option->targetDefNameId, assets::AssetRegistry::Get().getDefNameId("AxeOak"));
		EXPECT_NEAR(option->distanceToTarget, 33.0F + glm::distance(glm::vec2(33.0F, 0.0F), kWoodStore), 0.01F);

		// He keeps to it while it stands, though an axe is now by the tree beside him.
		looseAxe({-5.0F, 0.0F}, {feller});
		const uint64_t setOutOn = getTask(feller)->instanceId;
		for (int decision = 0; decision < 5; ++decision) {
			decide(feller);
		}
		EXPECT_EQ(getTask(feller)->instanceId, setOutOn);
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(30.0F, 0.0F)));
	}

	INSTANTIATE_TEST_SUITE_P(
		FetchTool,
		AxeSourceTest,
		::testing::Values(AxeSource{"Loose", 0, 0}, AxeSource{"Stored", 3, 0}, AxeSource{"StoredBelowAMinimum", 1, 2}),
		[](const auto& info) { return std::string(info.param.name); }
	);

	// The player is told the wood waits on an axe exactly where nobody who knows a tree would go and cut it, wherever the
	// one axe is. Another colonist, who knows no tree and does nothing, stands by.
	TEST_F(FetchToolTest, TheColonyWaitsOnAToolOnlyWhereNobodyWouldGoForOne) {
		constexpr glm::vec2 kAt{5.0F, 0.0F};
		const auto			twoHanded = [&] {
			 assets::AssetDefinition axe = *assets::AssetRegistry::Get().getDefinition("Axe");
			 axe.handsRequired = 2;
			 assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
		};
		struct Place {
			const char*									name;
			bool										hisToHave;
			std::function<void(EntityID feller, EntityID other)> put;
		};
		const std::vector<Place> places{
			{"nowhere", false, [&](EntityID, EntityID) {}},
			{"lying where he has seen it", true, [&](EntityID feller, EntityID) { looseAxe(kAt, {feller}); }},
			{"lying where only another has", false, [&](EntityID, EntityID other) { looseAxe(kAt, {other}); }},
			{"in a storage container", true, [&](EntityID, EntityID other) { axeShelf(kAt, 1, 0, other); }},
			{"in one short of its minimum", true, [&](EntityID, EntityID other) { axeShelf(kAt, 1, 2, other); }},
			{"in one nobody has seen", false,
			 [&](EntityID, EntityID other) {
				 axeShelf(kAt, 1, 0, other);
				 world->getComponent<Memory>(other)->clear();
			 }},
			{"in a crated one", false, [&](EntityID, EntityID other) { world->addComponent<Packaged>(axeShelf(kAt, 1, 0, other), Packaged{}); }},
			{"lying, and the other's", false, [&](EntityID feller, EntityID other) { setOwner(*world, looseAxe(kAt, {feller}), other); }},
			{"lying, and his own", true, [&](EntityID feller, EntityID) { setOwner(*world, looseAxe(kAt, {feller}), feller); }},
			{"in a storage container, and his own", true,
			 [&](EntityID feller, EntityID other) {
				 setOwner(*world, axesIn(axeShelf(kAt, 1, 0, other)).front(), feller);
				 ecs::storageChanged(*world);
			 }},
			{"lying where only another has, and his own", true,
			 [&](EntityID feller, EntityID other) { setOwner(*world, looseAxe(kAt, {other}), feller); }},
			{"in one nobody has seen, and his own", true,
			 [&](EntityID feller, EntityID other) {
				 const EntityID axe = axesIn(axeShelf(kAt, 1, 0, other)).front();
				 world->getComponent<Memory>(other)->clear();
				 setOwner(*world, axe, feller);
			 }},
			{"lying, and one of two hands his own", true,
			 [&](EntityID feller, EntityID) {
				 assets::AssetDefinition felling = *assets::AssetRegistry::Get().getDefinition("Axe");
				 felling.defName = "FellingAxe";
				 felling.handsRequired = 2;
				 assets::AssetRegistry::Get().registerTestDefinition(std::move(felling));
				 setOwner(*world, makePile({-5.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("FellingAxe"), 1), feller);
				 looseAxe(kAt, {feller});
			 }},
			{"in a storage container, and the other's", false,
			 [&](EntityID, EntityID other) {
				 setOwner(*world, axesIn(axeShelf(kAt, 1, 0, other)).front(), other);
				 ecs::storageChanged(*world);
			 }},
			{"on his belt, and the other's", false, [&](EntityID feller, EntityID other) { beltAxeOf(feller, other); }},
			{"on his belt, and his own", true, [&](EntityID feller, EntityID) { beltAxeOf(feller, feller); }},
			{"lying, of two hands", false,
			 [&](EntityID feller, EntityID) {
				 twoHanded();
				 looseAxe(kAt, {feller});
			 }},
			{"in a storage container, of two hands", false,
			 [&](EntityID, EntityID other) {
				 twoHanded();
				 axeShelf(kAt, 1, 0, other);
			 }},
			{"on the other", false, [&](EntityID, EntityID other) { addItem(*world, *world->getComponent<Inventory>(other), "Axe", 1); }},
			{"on the other, of two hands", false,
			 [&](EntityID, EntityID other) {
				 twoHanded();
				 addItem(*world, *world->getComponent<Inventory>(other), "Axe", 1);
			 }},
			{"in his pack, of two hands", true,
			 [&](EntityID feller, EntityID) {
				 twoHanded();
				 addItem(*world, *world->getComponent<Inventory>(feller), "Axe", 1);
			 }},
		};
		for (const Place& place : places) {
			SCOPED_TRACE(place.name);
			startOver();
			wantWood(20);
			const EntityID other = createColonist({0.0F, -3.0F});
			world->addComponent<PlayerControlled>(other, PlayerControlled{});
			const EntityID feller = createFeller({0.0F, 0.0F}, {{10.0F, 0.0F}});
			place.put(feller, other);
			EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), place.hisToHave ? "" : "Axe");
			EXPECT_EQ(runStill([&] { return running(feller, "cut_and_carry_in"); }), place.hisToHave);
		}
	}

	// The only axe is on one the player forbids to fell, and the other who knows the tree has none: the wood waits on an axe,
	// as a mark on the tree would. Allowed again, he fells. With both forbidden the axe isn't what is wrong.
	TEST_F(FetchToolTest, AnAxeOnOneForbiddenToFellCutsNothing) {
		wantWood(20);
		const EntityID owner = createFeller({0.0F, 0.0F}, {{10.0F, 0.0F}});
		const EntityID other = createFeller({0.0F, -3.0F}, {{10.0F, 0.0F}});
		addItem(*world, *world->getComponent<Inventory>(owner), "Axe", 1);
		const auto missing = [&] { return collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId); };
		EXPECT_EQ(missing(), "");
		set(owner, "fell_trees", kWorkForbidden);
		EXPECT_EQ(missing(), "Axe");
		EXPECT_FALSE(runStill([&] { return running(owner, "cut_and_carry_in") || running(other, "cut_and_carry_in"); }));
		EXPECT_FALSE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Harvest).empty()) << "the cut still stands open";
		set(other, "fell_trees", kWorkForbidden);
		EXPECT_EQ(missing(), "");
		set(owner, "fell_trees", workPriorityOn());
		EXPECT_EQ(missing(), "");
		EXPECT_TRUE(runStill([&] { return running(owner, "cut_and_carry_in"); }));
	}

	// Two who fell and one axe on a Shelf: whoever takes it has it for good, from one tree to the next and while he hauls, and
	// the other fells nothing until there is another. Then each keeps to his own.
	TEST_F(FetchToolTest, TwoFellersNeedTwoAxes) {
		const EntityID		  container = wantWood(300);
		std::vector<glm::vec2> trees;
		for (int tree = 0; tree < 50; ++tree) {
			trees.push_back({20.0F + (3.0F * static_cast<float>(tree % 10)), 3.0F * static_cast<float>(tree / 10)});
		}
		std::vector<EntityID> fellers;
		for (const float south : {0.0F, 2.0F}) {
			fellers.push_back(createFeller({0.0F, south}, {}));
			set(fellers.back(), "stock_tools", kWorkForbidden);
			for (const glm::vec2 tree : trees) {
				remember(fellers.back(), tree, "AxeOak", assets::CapabilityType::Harvestable);
			}
		}
		const EntityID shelf = axeShelf({5.0F, 0.0F}, 1, 1, fellers[0]);
		ASSERT_TRUE(runLanding([&] { return axesOn(fellers[0]) + axesOn(fellers[1]) == 1U; }));
		const EntityID has = axesOn(fellers[0]) == 1U ? fellers[0] : fellers[1];
		const EntityID lacks = has == fellers[0] ? fellers[1] : fellers[0];
		const EntityID hisAxe = axesIn(has).front();
		EXPECT_EQ(ownerOf(*world, hisAxe), has);
		bool changedHands = false;
		ASSERT_TRUE(runLanding([&] {
			changedHands = changedHands || axesOn(has) != 1U || running(lacks, "cut_and_carry_in");
			return changedHands || stored(container, "Wood") >= 30U;
		}, 20000)) << stored(container, "Wood");
		EXPECT_FALSE(changedHands);
		EXPECT_EQ(axesOn(has), 1U);
		EXPECT_EQ(axesOn(lacks), 0U);

		addItem(*world, *world->getComponent<Inventory>(shelf), "Axe", 2);
		ecs::storageChanged(*world);
		ASSERT_TRUE(runLanding([&] { return axesOn(lacks) == 1U; }));
		EXPECT_TRUE(running(lacks, "cut_and_carry_in"));
		ASSERT_TRUE(runLanding([&] { return stored(container, "Wood") >= 90U; }, 20000)) << stored(container, "Wood");
		EXPECT_EQ(axesIn(has), std::vector{hisAxe});
		ASSERT_EQ(axesOn(lacks), 1U);
		EXPECT_EQ(ownerOf(*world, axesIn(lacks).front()), lacks);
		EXPECT_EQ(stored(shelf, "Axe"), 1U) << "nobody with an axe fetches a second";
	}

	// His axe lies far off and a shared one by him: he goes past the shared one for his own.
	TEST_F(FetchToolTest, AnOwnerGoesBackForHisOwnAxe) {
		for (const bool inStorage : {false, true}) {
			SCOPED_TRACE(inStorage ? "in storage" : "loose");
			startOver();
			wantWood(20);
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			const EntityID his = inStorage ? axesIn(axeShelf({30.0F, 0.0F}, 2, 0, feller)).back() : looseAxe({30.0F, 0.0F}, {feller});
			setOwner(*world, his, feller);
			ecs::storageChanged(*world);
			const EntityID shared = looseAxe({5.0F, 0.0F}, {feller});
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));
			EXPECT_TRUE(isNear(heading(feller), glm::vec2(30.0F, 0.0F)));
			ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{his});
			EXPECT_EQ(ownerOf(*world, his), feller);
			EXPECT_NE(actions->loosePiles().find(*world, axeId, kLanding + glm::vec2{5.0F, 0.0F}), kInvalidEntity);
			EXPECT_EQ(ownerOf(*world, shared), kInvalidEntity);
		}
	}

	// His own lies past the distance anyone works at, or the walk by way of it to the tree does, or it was moved while he
	// wasn't there to see, which he finds out by going there. He goes for no other colonist's, and with no shared one he says
	// what he lacks and does other work. A shared one is his from the take on, and only then is the old one anybody's.
	TEST_F(FetchToolTest, AnOwnerWhoseOwnAxeIsOutOfReachTakesASharedOne) {
		struct Away {
			const char* name;
			glm::vec2	at;
			bool		moved;
			WorkStall	told;
		};
		const std::vector<Away> aways{
			{"past the limit", {kWorkDistanceLimitMeters + 500.0F, 0.0F}, false, WorkStall::Unreachable},
			{"too far by way of it", {-1500.0F, 0.0F}, false, WorkStall::Unreachable},
			{"moved unseen", {20.0F, 0.0F}, true, WorkStall::Missing},
		};
		for (const Away& away : aways) {
			for (const bool inStorage : {false, true}) {
				SCOPED_TRACE(std::string(away.name) + (inStorage ? ", the shared one in storage" : ", the shared one loose"));
				startOver();
				wantWood(20);
				const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
				set(feller, "stock_tools", kWorkForbidden);
				const EntityID his = looseAxe(away.at, {});
				setOwner(*world, his, feller);
				glm::vec2 now = away.at;
				if (away.moved) {
					actions->setTakeSourceCallback([](const std::string& def, world::WorldPoint, ActionSystem::SourceTake, float) {
						return def == "Axe" ? ActionSystem::SourceState::Gone : ActionSystem::SourceState::Ready;
					});
					now += glm::vec2{0.0F, 10.0F};
					const EntityID pile = findItem(*world, his)->holder;
					ecs::setPosition(*world, pile, kLanding + now);
					actions->loosePiles().add(pile, axeId, kLanding + now);
				}
				const EntityID ann = createColonist({0.0F, -3.0F});
				world->addComponent<PlayerControlled>(ann, PlayerControlled{});
				const EntityID hers = looseAxe({2.0F, 0.0F}, {feller});
				setOwner(*world, hers, ann);
				if (away.moved) {
					EXPECT_TRUE(runStill([&] { return fetching(feller); })) << "for all he knows it is there";
					EXPECT_TRUE(isNear(heading(feller), away.at));
					ASSERT_TRUE(runLanding([&] { return !fetching(feller); }));
				}
				EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
				EXPECT_EQ(whyNotFelled(), away.told);
				EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "Axe");
				makePile({0.0F, 4.0F}, stoneId, 3);
				remember(feller, {0.0F, 4.0F}, "Stone", assets::CapabilityType::Carryable);
				ASSERT_TRUE(runStill([&] { return running(feller, "haul_from_pile"); })) << "he does other work";
				EXPECT_EQ(ownerOf(*world, his), feller);

				const EntityID shared = inStorage ? axesIn(axeShelf({0.0F, 5.0F}, 1, 0, feller)).front() : looseAxe({5.0F, 0.0F}, {feller});
				ASSERT_TRUE(runLanding([&] { return fetching(feller) || axesOn(feller) > 0; }));
				EXPECT_EQ(ownerOf(*world, his), feller) << "not before he has the other";
				ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
				EXPECT_EQ(axesIn(feller), std::vector{shared});
				EXPECT_EQ(ownerOf(*world, shared), feller);
				EXPECT_EQ(ownerOf(*world, his), kInvalidEntity);
				EXPECT_EQ(ownerOf(*world, hers), ann);

				const EntityID bo = createFeller(now, {now + glm::vec2{10.0F, 0.0F}});
				remember(bo, now, "Axe", assets::CapabilityType::Carryable);
				makeStation(now + glm::vec2{0.0F, 8.0F}, {{"Wood", 4}}, 1);
				ASSERT_TRUE(runLanding([&] { return axesOn(bo) > 0; }));
				EXPECT_EQ(axesIn(bo), std::vector{his});
				EXPECT_EQ(ownerOf(*world, his), bo);
				EXPECT_EQ(axesIn(feller), std::vector{shared});
			}
		}
	}

	// Somebody is setting his own aside: he hasn't lost it, and goes for it once it is let go of.
	TEST_F(FetchToolTest, AnOwnerWhoseAxeIsBeingSetAsideTakesNoOther) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		const EntityID his = looseAxe({30.0F, 0.0F}, {feller});
		setOwner(*world, his, feller);
		looseAxe({5.0F, 0.0F}, {feller});
		const EntityID other = createColonist({0.0F, -3.0F});
		world->addComponent<PlayerControlled>(other, PlayerControlled{});
		Task& task = *getTask(other);
		ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "carry_in"));
		task.claims.clear();
		task.instanceId = task.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
		ASSERT_TRUE(task.claims.push(Claim::use(his)));
		ai->appendClaims(other, task);
		decide(feller);
		EXPECT_FALSE(fetching(feller));
		EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "Axe");
		task.clear();
		ai->appendClaims(other, task);
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "");
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(30.0F, 0.0F)));
	}

	// His own is a little past the limit and the shared one lies toward it. Walking there brings his own back within the limit,
	// and he keeps to the one he set out for.
	TEST_F(FetchToolTest, OnHisWayToASharedAxeHeDoesNotTurnBackForHisOwn) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		const EntityID his = looseAxe({kWorkDistanceLimitMeters + 5.0F, 0.0F}, {feller});
		setOwner(*world, his, feller);
		remember(feller, {kWorkDistanceLimitMeters + 1.0F, 0.0F}, "AxeOak", assets::CapabilityType::Harvestable);
		const EntityID shared = looseAxe({30.0F, 0.0F}, {feller});
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		ASSERT_TRUE(isNear(heading(feller), glm::vec2(30.0F, 0.0F)));
		const uint64_t setOutOn = getTask(feller)->instanceId;
		ecs::setPosition(*world, feller, kLanding + glm::vec2{20.0F, 0.0F});
		for (int decision = 0; decision < 5; ++decision) {
			decide(feller);
			world->update(0.016F);
			ASSERT_TRUE(fetching(feller));
			EXPECT_EQ(getTask(feller)->instanceId, setOutOn);
			EXPECT_TRUE(isNear(heading(feller), glm::vec2(30.0F, 0.0F)));
		}
		ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{shared});
		EXPECT_EQ(ownerOf(*world, his), kInvalidEntity);
	}

	// Given one of his own on the way to a shared one, he turns to it.
	TEST_F(FetchToolTest, GivenAnAxeOnTheWayToASharedOneHeGoesForHisOwn) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		looseAxe({5.0F, 0.0F}, {feller});
		const EntityID other = looseAxe({30.0F, 0.0F}, {feller});
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		ASSERT_TRUE(isNear(heading(feller), glm::vec2(5.0F, 0.0F)));
		const uint64_t setOutOn = getTask(feller)->instanceId;
		giveTo(*world, other, feller);
		world->update(0.016F);
		EXPECT_TRUE(fetching(feller));
		EXPECT_EQ(getTask(feller)->instanceId, setOutOn);
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(30.0F, 0.0F)));
		ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{other});
	}

	// Given the one another has on his belt, far off, he knows where it is once that one has set it down.
	TEST_F(FetchToolTest, GivenTheAxeAnotherCarriesHeGoesForItWhereItIsSetDown) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		looseAxe({5.0F, 0.0F}, {feller});
		const EntityID carrier = createColonist({60.0F, 0.0F});
		set(carrier, "stock_tools", kWorkForbidden);
		beltAxeOf(carrier, carrier);
		const EntityID axe = axesIn(carrier).front();
		// Laid as the game lays it: the axe itself, in a pile that has its place.
		std::vector<std::pair<Goods, world::WorldPoint>> letGo;
		ai->setDropResourceCallback([&letGo](Goods goods, world::WorldPoint at, world::WorldPoint) { letGo.emplace_back(std::move(goods), at); });
		giveTo(*world, axe, feller);
		world->update(0.016F);
		ASSERT_EQ(letGo.size(), 1U);
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, letGo.front().second);
		makeLoosePile(*world, pile, letGo.front().second, std::move(letGo.front().first));
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		EXPECT_TRUE(axesIn(carrier).empty());
		EXPECT_EQ(findItem(*world, axe)->place, ItemPlace::Pile);
		EXPECT_GT(heading(feller).x, 50.0F);
		ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{axe});
	}

	// The player gives him the axe a sleeper has, wherever on them it is or in the pack they laid by. He leaves the shared one
	// beside him, walks to it, and takes it, and the sleeper sleeps on. Till it was given he left it alone.
	TEST_F(FetchToolTest, GivenTheAxeASleeperHasHeTakesIt) {
		for (const char* where : {"laid by", "pack", "belt", "hand"}) {
			SCOPED_TRACE(where);
			startOver();
			wantWood(20);
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			const EntityID sleeper = createColonist({50.0F, 0.0F});
			sendToSleep(sleeper);
			layDownWhatIsLetGo();
			EntityID axe = kInvalidEntity;
			if (std::string_view(where) == "laid by") {
				axe = axeInLaidByPack(sleeper, {60.0F, 0.0F}).second;
			} else {
				auto&	  inventory = *world->getComponent<Inventory>(sleeper);
				ItemStack stack = stackOf(*world, "Axe");
				axe = stack.uniqueItem;
				if (std::string_view(where) == "pack") {
					inventory.items.push_back(std::move(stack));
				} else {
					(std::string_view(where) == "belt" ? inventory.belt[0] : inventory.rightHand) = std::move(stack);
				}
			}
			setOwner(*world, axe, sleeper);
			EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
			EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "Axe");

			const EntityID shared = looseAxe({5.0F, 0.0F}, {feller});
			giveTo(*world, axe, feller);
			EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "");
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));
			EXPECT_TRUE(isNear(heading(feller), glm::vec2(std::string_view(where) == "laid by" ? 60.0F : 50.0F, 0.0F)));
			ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{axe});
			EXPECT_TRUE(axesIn(sleeper).empty());
			EXPECT_TRUE(world->getComponent<Action>(sleeper)->asleep());
			EXPECT_EQ(ownerOf(*world, axe), feller);
			EXPECT_EQ(ownerOf(*world, shared), kInvalidEntity);
			EXPECT_EQ(looseAxes(), 1U);
			ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
		}
	}

	// The sleeper with the axe he was given is past the limit: he takes a shared one, and lets the given one go as he does. With
	// none, the wood waits on an axe, he does other work, and it stays his.
	TEST_F(FetchToolTest, GivenTheAxeOfASleeperTooFarOffHeTakesASharedOne) {
		for (const bool laidBy : {false, true}) {
			SCOPED_TRACE(laidBy ? "laid by" : "on them");
			startOver();
			wantWood(20);
			constexpr glm::vec2 kFar{kWorkDistanceLimitMeters + 500.0F, 0.0F};
			const EntityID		feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			const EntityID sleeper = createColonist(kFar);
			sendToSleep(sleeper);
			EntityID axe = kInvalidEntity;
			if (laidBy) {
				axe = axeInLaidByPack(sleeper, kFar).second;
			} else {
				beltAxeOf(sleeper, sleeper);
				axe = axesIn(sleeper).front();
			}
			giveTo(*world, axe, feller);
			EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
			EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "Axe");
			EXPECT_EQ(whyNotFelled(), WorkStall::Unreachable);
			makePile({0.0F, 4.0F}, stoneId, 3);
			remember(feller, {0.0F, 4.0F}, "Stone", assets::CapabilityType::Carryable);
			EXPECT_TRUE(runStill([&] { return running(feller, "haul_from_pile"); })) << "he does other work";
			EXPECT_EQ(ownerOf(*world, axe), feller);

			const EntityID shared = looseAxe({5.0F, 0.0F}, {feller});
			ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{shared});
			EXPECT_EQ(ownerOf(*world, shared), feller);
			EXPECT_EQ(ownerOf(*world, axe), kInvalidEntity);
		}
	}

	// He is on his way to the pack the axe he was given is in, and its owner is up and has it on again: he goes to them if they
	// are at something there, and to where they set it down if they aren't.
	TEST_F(FetchToolTest, TheAxeHeWasGivenIsPickedUpWithThePackWhileHeIsOnHisWay) {
		for (const bool atSomething : {true, false}) {
			SCOPED_TRACE(atSomething ? "at something" : "at nothing");
			startOver();
			wantWood(20);
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			const EntityID carrier = createColonist({60.0F, 0.0F});
			world->addComponent<Colonist>(carrier, Colonist{"Ann"});
			world->addComponent<PlayerControlled>(carrier, PlayerControlled{});
			layDownWhatIsLetGo();
			const auto [pack, axe] = axeInLaidByPack(carrier, {60.0F, 0.0F});
			busy(carrier);
			giveTo(*world, axe, feller);
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));

			const EntityID pile = findItem(*world, pack)->holder;
			ASSERT_TRUE(putOn(*world, carrier, liftFromPile(*world->getComponent<ResourceStack>(pile), "Backpack", 1)).empty());
			world->destroyEntity(pile);
			ecs::setPosition(*world, carrier, kLanding + glm::vec2{70.0F, 0.0F});
			if (!atSomething) {
				world->getComponent<Action>(carrier)->clear();
			}
			ASSERT_TRUE(runStill([&] { return fetching(feller) && isNear(heading(feller), glm::vec2(70.0F, 0.0F)); }));
			ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{axe});
			EXPECT_TRUE(axesIn(carrier).empty());
			EXPECT_EQ(looseAxes(), 0U);
			EXPECT_EQ(ownerOf(*world, axe), feller);
		}
	}

	// He takes the axe he was given out of the hands of somebody cutting with it. Their cut ends there: the tree stands, and
	// nothing of it is held for them. With another axe on them they cut on.
	TEST_F(FetchToolTest, TheAxeHeWasGivenIsTakenFromSomebodyCuttingWithIt) {
		for (const bool another : {false, true}) {
			SCOPED_TRACE(another ? "with another on them" : "with no other");
			startOver();
			wantWood(20);
			const EntityID carrier = createFeller({50.0F, 0.0F}, {{52.0F, 0.0F}});
			set(carrier, "stock_tools", kWorkForbidden);
			beltAxeOf(carrier, carrier);
			const EntityID axe = axesIn(carrier).front();
			const auto	   cutting = [&] {
				const Action& action = *world->getComponent<Action>(carrier);
				return action.isActive() && action.hasTakeSource() && action.takeSource().sourceDefName == "AxeOak";
			};
			ASSERT_TRUE(runLanding(cutting));
			world->getComponent<Action>(carrier)->duration = 1.0e9F;
			layDownWhatIsLetGo();
			if (another) {
				ItemStack second = stackOf(*world, "Axe");
				setOwner(*world, second.uniqueItem, carrier);
				world->getComponent<Inventory>(carrier)->belt[1] = std::move(second);
			}
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			giveTo(*world, axe, feller);
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));
			EXPECT_TRUE(cutting());
			ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{axe});
			EXPECT_EQ(cutting(), another);
			EXPECT_EQ(claimedUnits(carrier, ClaimKind::Use), another ? 1U : 0U);
			EXPECT_EQ(carried(carrier, "Wood"), 0U);
			EXPECT_EQ(looseAxes(), 0U);
			ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{axe});
		}
	}

	// He is taking the axe he was given off a sleeper, or out of the pack they laid by, when the player shares it again or gives it to
	// a third: it stays where it is.
	TEST_F(FetchToolTest, AnAxeNoLongerHisIsNotTakenFromWhoeverHasIt) {
		for (const bool laidBy : {false, true}) {
			for (const bool toAThird : {false, true}) {
				SCOPED_TRACE(std::string(laidBy ? "laid by" : "on them") + (toAThird ? ", given to a third" : ", shared"));
				startOver();
				wantWood(20);
				const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
				set(feller, "stock_tools", kWorkForbidden);
				const EntityID sleeper = createColonist({50.0F, 0.0F});
				sendToSleep(sleeper);
				const EntityID third = createColonist({0.0F, -3.0F});
				world->addComponent<PlayerControlled>(third, PlayerControlled{});
				EntityID axe = kInvalidEntity;
				if (laidBy) {
					axe = axeInLaidByPack(sleeper, {52.0F, 0.0F}).second;
				} else {
					beltAxeOf(sleeper, sleeper);
					axe = axesIn(sleeper).front();
				}
				giveTo(*world, axe, feller);
				ASSERT_TRUE(runLanding([&] { return taking(feller, axe); }));
				giveTo(*world, axe, toAThird ? third : kInvalidEntity);
				EXPECT_FALSE(runLanding([&] { return axesOn(feller) > 0; }, 300));
				EXPECT_EQ(ownerOf(*world, axe), toAThird ? third : kInvalidEntity);
				EXPECT_EQ(carrierOf(*world, axe), sleeper);
				EXPECT_FALSE(running(feller, "cut_and_carry_in"));

				const EntityID shared = looseAxe({5.0F, 0.0F}, {feller});
				ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
				EXPECT_EQ(axesIn(feller), std::vector{shared});
			}
		}
	}

	// Whoever has the axe he was given is off as he is taking it from them: he takes it where they are next at something, never
	// from a distance.
	TEST_F(FetchToolTest, WhoeverHasTheAxeHeWasGivenWalksOffAsHeTakesIt) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		const EntityID carrier = createColonist({50.0F, 0.0F});
		world->addComponent<PlayerControlled>(carrier, PlayerControlled{});
		beltAxeOf(carrier, carrier);
		const EntityID axe = axesIn(carrier).front();
		busy(carrier);
		giveTo(*world, axe, feller);
		ASSERT_TRUE(runLanding([&] { return taking(feller, axe); }));
		ecs::setPosition(*world, carrier, kLanding + glm::vec2{70.0F, 0.0F});
		float apart = 0.0F; // as he takes it: he is off to the tree in that same frame
		ASSERT_TRUE(runLanding([&] {
			if (axesOn(feller) > 0) {
				return true;
			}
			apart = world::distanceMeters(world->getComponent<Location>(feller)->point, world->getComponent<Location>(carrier)->point);
			return false;
		}));
		EXPECT_EQ(axesIn(feller), std::vector{axe});
		EXPECT_LT(apart, 2.0F);
	}

	// Given the axe a sleeper has, he goes to them and not to where he last saw it lie.
	TEST_F(FetchToolTest, GivenAnAxeSomebodyHasHeForgetsWhereItLay) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		const EntityID sleeper = createColonist({50.0F, 0.0F});
		sendToSleep(sleeper);
		const EntityID axe = looseAxe({5.0F, 0.0F}, {feller});
		giveTo(*world, axe, feller);
		giveTo(*world, axe, kInvalidEntity);
		const EntityID pile = findItem(*world, axe)->holder;
		Goods		   lifted = liftFromPile(*world->getComponent<ResourceStack>(pile), "Axe", 1);
		ASSERT_TRUE(world->getComponent<Inventory>(sleeper)->stowToBelt(std::move(lifted)).empty());
		world->destroyEntity(pile);
		giveTo(*world, axe, feller);
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(50.0F, 0.0F)));
	}

	// Whoever has the axe he was given is gone before he gets there: he goes for the shared one.
	TEST_F(FetchToolTest, WhoeverHasTheAxeHeWasGivenDiesWhileHeIsOnHisWay) {
		followDestroyedHoldersAndOwners(*world);
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		const EntityID sleeper = createColonist({50.0F, 0.0F});
		sendToSleep(sleeper);
		beltAxeOf(sleeper, sleeper);
		const EntityID shared = looseAxe({5.0F, 0.0F}, {feller});
		giveTo(*world, axesIn(sleeper).front(), feller);
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(50.0F, 0.0F)));
		world->destroyEntity(sleeper);
		ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{shared});
	}

	// The axe he was given is goods on somebody bringing it in: taken as they put it away, their haul ends with it.
	TEST_F(FetchToolTest, TheAxeHeWasGivenIsTakenFromSomebodyHaulingIt) {
		const EntityID shelf = ruledStorageContainer({0.0F, 40.0F}, {StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = StoragePriority::Medium}});
		const EntityID hauler = createColonist({0.0F, 30.0F});
		remember(hauler, {0.0F, 40.0F}, "StorageContainer", assets::CapabilityType::Storage);
		const EntityID axe = looseAxe({0.0F, 32.0F}, {hauler});
		ASSERT_TRUE(runLanding([&] { return axesOn(hauler) > 0 && world->getComponent<Action>(hauler)->isActive(); }));
		world->getComponent<Action>(hauler)->duration = 1.0e9F;
		layDownWhatIsLetGo();
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		makeStation({3.0F, 0.0F}, {{"Wood", 4}}, 1);
		giveTo(*world, axe, feller);
		ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{axe});
		EXPECT_FALSE(running(hauler, "haul_from_pile"));
		EXPECT_EQ(claimedUnits(hauler, ClaimKind::InFlight), 0U);
		EXPECT_EQ(stored(shelf, "Axe") + axesOn(hauler) + looseAxes(), 0U);
	}

	// His own is in the pack he laid by, and he is up without it. Cutting with a shared one he has on him doesn't cost him it.
	TEST_F(FetchToolTest, AnOwnAxeInThePackHeLaidByIsNotLost) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		const EntityID his = axeInLaidByPack(feller, {-5.0F, 0.0F}).second;
		setOwner(*world, his, feller);
		beltAxeOf(feller, kInvalidEntity);
		const EntityID shared = axesIn(feller).front();
		ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
		EXPECT_EQ(ownerOf(*world, his), feller);
		EXPECT_EQ(ownerOf(*world, shared), kInvalidEntity);
	}

	// Given the shared one he has on him, he has two, in reach or not: he took none in place of the old one, and cutting with
	// what is his already lets go of nothing.
	TEST_F(FetchToolTest, GivenTheAxeOnHimHeKeepsBothAsHeCuts) {
		for (const bool inReach : {false, true}) {
			SCOPED_TRACE(inReach ? "his old one in reach" : "his old one out of reach");
			startOver();
			wantWood(20);
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			const EntityID old = looseAxe({inReach ? 60.0F : kWorkDistanceLimitMeters + 500.0F, 0.0F}, {feller});
			setOwner(*world, old, feller);
			beltAxeOf(feller, kInvalidEntity);
			const EntityID given = axesIn(feller).front();
			giveTo(*world, given, feller);
			ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
			EXPECT_EQ(ownerOf(*world, given), feller);
			EXPECT_EQ(ownerOf(*world, old), feller);
		}
	}

	// He has given up on his own and the player gives him another: his old one is anybody's once he has that. One he could
	// have had he keeps, since the player chose to give him a second.
	TEST_F(FetchToolTest, GivenAnotherInPlaceOfOneHeGaveUpOnHeLetsTheOldOneGo) {
		for (const bool inReach : {false, true}) {
			SCOPED_TRACE(inReach ? "his old one in reach" : "his old one out of reach");
			startOver();
			wantWood(20);
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			const EntityID old = looseAxe({inReach ? 60.0F : kWorkDistanceLimitMeters + 500.0F, 0.0F}, {feller});
			setOwner(*world, old, feller);
			if (!inReach) {
				EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
			}
			const EntityID given = looseAxe({5.0F, 0.0F}, {feller});
			giveTo(*world, given, feller);
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));
			EXPECT_EQ(ownerOf(*world, old), feller) << "not before he has the other";
			ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{given});
			EXPECT_EQ(ownerOf(*world, given), feller);
			EXPECT_EQ(ownerOf(*world, old), inReach ? feller : kInvalidEntity);
		}
	}

	// By way of his own there is only a tree he can't cut now, and the one he could is too far. He takes the shared one.
	TEST_F(FetchToolTest, AnOwnAxeThatServesOnlyATreeHeCantCutIsGivenUpOn) {
		const glm::vec2 far{-1550.0F, 0.0F};
		for (const bool claimed : {true, false}) {
			SCOPED_TRACE(claimed ? "another is at it" : "it is regrowing");
			startOver();
			wantWood(20);
			const EntityID feller = createFeller({0.0F, 0.0F}, {far, {600.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			const EntityID his = looseAxe({-1500.0F, 0.0F}, {feller});
			setOwner(*world, his, feller);
			const EntityID shared = looseAxe({5.0F, 0.0F}, {feller});
			if (claimed) {
				const EntityID other = createColonist({-1550.0F, 1.0F});
				world->addComponent<PlayerControlled>(other, PlayerControlled{});
				Task& task = *getTask(other);
				ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "carry_in"));
				task.claims.clear();
				task.instanceId = task.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
				ASSERT_TRUE(task.claims.push(Claim::use(placeKey(kLanding + far, assets::AssetRegistry::Get().getDefNameId("AxeOak")))));
			} else {
				ai->setSourceRegrowthCallback([far](uint32_t, world::WorldPoint at, double) {
					return isNear(world::offset(kLanding, at), far) ? std::optional<double>{1.0e9} : std::nullopt;
				});
			}
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));
			EXPECT_TRUE(isNear(heading(feller), glm::vec2(5.0F, 0.0F)));
			EXPECT_TRUE(isNear(tree(feller), glm::vec2(600.0F, 0.0F)));
			ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{shared});
			EXPECT_EQ(ownerOf(*world, his), kInvalidEntity);
		}
	}

	// The nearest shared one is too far the other way from the only tree, and the next serves.
	TEST_F(FetchToolTest, ASharedAxeByWayOfWhichTheTreeIsTooFarGivesWayToTheNext) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{1600.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		looseAxe({-500.0F, 0.0F}, {feller});
		EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
		EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "Axe");
		const EntityID next = looseAxe({600.0F, 0.0F}, {feller});
		EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "");
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(600.0F, 0.0F)));
		ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{next});
	}

	// Given the very one he is walking to, he walks on and takes it, in the same task.
	TEST_F(FetchToolTest, GivenTheAxeHeIsWalkingToHeWalksOn) {
		for (const bool inStorage : {false, true}) {
			SCOPED_TRACE(inStorage ? "in storage" : "loose");
			startOver();
			wantWood(20);
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			const EntityID axe = inStorage ? axesIn(axeShelf({5.0F, 0.0F}, 1, 0, feller)).front() : looseAxe({5.0F, 0.0F}, {feller});
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));
			const uint64_t setOutOn = getTask(feller)->instanceId;
			giveTo(*world, axe, feller);
			for (int frame = 0; frame < 30; ++frame) {
				world->update(0.016F);
				ASSERT_TRUE(fetching(feller));
				ASSERT_EQ(getTask(feller)->instanceId, setOutOn);
			}
			EXPECT_TRUE(isNear(heading(feller), glm::vec2(5.0F, 0.0F)));
			ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{axe});
		}
	}

	// He can't put the pack he laid by to sleep back on just now, and the axe in it is a shared one. He fells with that one all
	// the same, though his own lies further on.
	TEST_F(FetchToolTest, AnOwnerTakesTheSharedAxeInThePackHeLaidBy) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		setOwner(*world, looseAxe({30.0F, 0.0F}, {feller}), feller);

		const auto [pack, shared] = axeInLaidByPack(feller, {5.0F, 0.0F});
		fileLaidByStep(*world, feller, pack, {});
		ASSERT_TRUE(runStill([&] { return getTask(feller)->chain.entryKind == ChainEntryKind::Change; }));
		refuseStart(feller);

		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		const uint64_t setOutOn = getTask(feller)->instanceId;
		for (int frame = 0; frame < 30; ++frame) {
			world->update(0.016F);
			ASSERT_TRUE(fetching(feller));
			ASSERT_EQ(getTask(feller)->instanceId, setOutOn);
		}
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(5.0F, 0.0F)));
		ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{shared});
		EXPECT_EQ(ownerOf(*world, shared), kInvalidEntity) << "he has one of his own";
	}

	// A shared axe he has on him is one he could fell with. With his own out of reach it is his from the cut on, and his own
	// anybody's.
	TEST_F(FetchToolTest, AnOwnerOutOfReachOfHisOwnFellsWithASharedAxeHeCarries) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		const EntityID his = looseAxe({kWorkDistanceLimitMeters + 500.0F, 0.0F}, {feller});
		setOwner(*world, his, feller);
		addItem(*world, *world->getComponent<Inventory>(feller), "Axe", 1);
		const EntityID shared = axesIn(feller).front();
		EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "");
		ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{shared});
		EXPECT_EQ(ownerOf(*world, shared), feller);
		EXPECT_EQ(ownerOf(*world, his), kInvalidEntity);
	}

	// An axe that is somebody's lies beside a feller, who leaves it whatever its owner is doing, and goes for a shared one.
	TEST_F(FetchToolTest, AnotherColonistsAxeIsLeftWhateverHeIsDoing) {
		struct Doing {
			const char*					  name;
			std::function<bool(EntityID)> begun;
		};
		const std::vector<Doing> doings{
			{"idle",
			 [&](EntityID owner) {
				 world->addComponent<PlayerControlled>(owner, PlayerControlled{});
				 return true;
			 }},
			{"asleep",
			 [&](EntityID owner) {
				 world->getComponent<NeedsComponent>(owner)->get("energy").value = 0.0F;
				 return runLanding([&] { return world->getComponent<Action>(owner)->asleep(); });
			 }},
			{"working",
			 [&](EntityID owner) {
				 makePile({-40.0F, 0.0F}, stoneId, 3);
				 remember(owner, {-40.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
				 return runStill([&] { return running(owner, "haul_from_pile"); });
			 }},
		};
		for (const Doing& doing : doings) {
			SCOPED_TRACE(doing.name);
			startOver();
			wantWood(20);
			const EntityID owner = createColonist({0.0F, -3.0F});
			ASSERT_TRUE(doing.begun(owner));
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			setOwner(*world, looseAxe({2.0F, 0.0F}, {feller, owner}), owner);
			EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
			looseAxe({10.0F, 0.0F}, {feller});
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));
			EXPECT_TRUE(isNear(heading(feller), glm::vec2(10.0F, 0.0F)));
		}
	}

	// The one axe is held by its id for somebody else: there is none for him now.
	TEST_F(FetchToolTest, AnAxeClaimedByItsIdIsAnothersToGet) {
		for (const bool inStorage : {false, true}) {
			SCOPED_TRACE(inStorage ? "in storage" : "loose");
			startOver();
			const EntityID other = createColonist({0.0F, -3.0F});
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			const EntityID axe = inStorage ? axesIn(axeShelf({5.0F, 0.0F}, 1, 0, feller)).front() : looseAxe({5.0F, 0.0F}, {feller});
			const auto access = [&] {
				return ObtainableTools(*world, assets::AssetRegistry::Get()).accessOf("Axe", feller, world->getComponent<Memory>(feller));
			};
			EXPECT_EQ(access(), ToolAccess::CouldGet);
			Task& task = *getTask(other);
			task.instanceId = task.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
			ASSERT_TRUE(task.claims.push(Claim::use(axe)));
			ai->appendClaims(other, task);
			EXPECT_EQ(access(), ToolAccess::OthersGet);
		}
	}

	// A place key's cell stands off the ground here and there, so that its middle has the next cell's key.
	TEST_F(FetchToolTest, AnAxeIsFoundWhereItsKeysMiddleHasAnotherKey) {
		std::vector<glm::vec2> spots;
		for (int step = 0; step < 400 && spots.size() < 4; ++step) {
			const glm::vec2 spot{3.0F + (0.013F * static_cast<float>(step)), 1.0F};
			const PlaceKey	key = placeKey(kLanding + spot, axeId);
			if (placeKey(placeKeyCentre(key), axeId) != key) {
				spots.push_back(spot);
			}
		}
		if (spots.empty()) {
			GTEST_SKIP() << "the ground cuts the cells here so that every middle keeps its key";
		}
		for (const glm::vec2 spot : spots) {
			SCOPED_TRACE(::testing::Message() << spot.x);
			startOver();
			const EntityID other = createColonist({0.0F, -3.0F});
			const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			const EntityID axe = looseAxe(spot, {feller});
			const auto	   tools = [&] { return ObtainableTools(*world, assets::AssetRegistry::Get()); };
			Memory&		   memory = *world->getComponent<Memory>(feller);
			EXPECT_EQ(tools().accessOf("Axe", feller, &memory), ToolAccess::CouldGet);

			Task& task = *getTask(other);
			task.instanceId = task.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
			ASSERT_TRUE(task.claims.push(Claim::use(axe)));
			ai->appendClaims(other, task);
			EXPECT_EQ(tools().accessOf("Axe", feller, &memory), ToolAccess::OthersGet) << "claimed by its id";
			task.claims.clear();

			setOwner(*world, axe, other);
			EXPECT_EQ(tools().accessOf("Axe", feller, &memory), ToolAccess::None) << "another's own";
			setOwner(*world, axe, feller);
			EXPECT_TRUE(tools().lostTools("Axe", feller, memory).empty()) << "his own, lying where he knows";

			// His own was there once, and another's lies there now.
			const PlaceKey key = placeKey(kLanding + spot, axeId);
			const EntityID gone = world->createEntity();
			world->addComponent<UniqueItem>(gone, UniqueItem{.defName = "Axe"});
			setOwner(*world, gone, feller);
			memory.rememberOwnTool(gone, key);
			EXPECT_FALSE(looksForOwnToolAt(*world, &world->getSystem<ActionSystem>().loosePiles(), feller, memory, key));
		}
	}

	// Cid may only craft and Ann only fell, and there is no axe. The one he makes is nobody's: it comes out beside the station,
	// where she takes it and fells.
	TEST_F(FetchToolTest, TheAxeTheCrafterMakesIsTheFellersToTake) {
		const EntityID container = wantWood(kTreeYield);
		const EntityID cid = createColonist({0.0F, -2.0F});
		const EntityID ann = createFeller({3.0F, -2.0F}, {{20.0F, 0.0F}});
		for (const char* row : {"food", "construction", "gathering", "hauling"}) {
			set(cid, row, kWorkForbidden);
			set(ann, row, kWorkForbidden);
		}
		set(ann, "crafting", kWorkForbidden);
		set(ann, "fell_trees", workPriorityOn());
		EXPECT_FALSE(runStill([&] { return fetching(ann); }));
		const EntityID station = makeStation({0.0F, -4.0F}, {{"Stone", 1}}, 1, "Axe");
		addItem(*world->getComponent<Inventory>(station), "Stone", 1);
		watcher = ann;
		bool	 made = false;
		EntityID ownerWhenMade = kInvalidEntity;
		ASSERT_TRUE(runLanding([&] {
			for (auto [item, thing] : world->view<UniqueItem>()) {
				if (!made && thing.defName == "Axe") {
					made = true;
					ownerWhenMade = ownerOf(*world, item);
				}
			}
			return axesOn(ann) == 1U;
		}));
		EXPECT_TRUE(made);
		EXPECT_EQ(ownerWhenMade, kInvalidEntity);
		EXPECT_EQ(ownerOf(*world, axesIn(ann).front()), ann);
		EXPECT_EQ(axesOn(cid), 0U);
		ASSERT_TRUE(runLanding([&] { return lying(woodId) == kTreeYield || stored(container, "Wood") == kTreeYield; }));
		EXPECT_EQ(axesOn(ann), 1U);
	}

	// Two colonists and one axe, loose or on a Shelf: the first to choose it goes, and the other is offered no tree. What he
	// lacks is an axe; with another too far off he has no way to one.
	TEST_F(FetchToolTest, OneAxeIsOneColonistsToFetch) {
		for (const bool stored : {false, true}) {
			SCOPED_TRACE(stored ? "in storage" : "loose");
			startOver();
			wantWood(20);
			const EntityID first = createFeller({0.0F, 0.0F}, {{10.0F, 0.0F}, {10.0F, 9.0F}});
			if (stored) {
				axeShelf({5.0F, 0.0F}, 1, 1, first);
			} else {
				looseAxe({5.0F, 0.0F}, {first});
			}
			ASSERT_TRUE(runStill([&] { return fetching(first); }));
			const EntityID second = createFeller({1.0F, 0.0F}, {{10.0F, 0.0F}, {10.0F, 9.0F}});
			if (!stored) {
				remember(second, {5.0F, 0.0F}, "Axe", assets::CapabilityType::Carryable);
			}
			EXPECT_FALSE(runStill([&] { return running(second, "cut_and_carry_in"); }));
			const auto keeps = [&](EntityID colonist) {
				const OpenWorkCount open = countOpenWork(*world, ecs::testing::shippedEntries());
				return WorkStalls(*world, ecs::testing::shippedEntries(), open).of(rowNamed("fell_trees"), colonist);
			};
			EXPECT_EQ(keeps(second).stall, WorkStall::Missing);
			EXPECT_EQ(keeps(second).missing, (std::vector<MissingForWork>{{.tool = "Axe"}}));
			EXPECT_EQ(keeps(first).stall, WorkStall::EveryoneBusy);
			EXPECT_EQ(whyNotFelled(), WorkStall::EveryoneBusy);
			looseAxe({kWorkDistanceLimitMeters + 500.0F, 0.0F}, {second});
			EXPECT_FALSE(runStill([&] { return running(second, "cut_and_carry_in"); }));
			EXPECT_EQ(keeps(second).stall, WorkStall::Unreachable);
			looseAxe({6.0F, 0.0F}, {second});
			EXPECT_TRUE(runStill([&] { return fetching(second); }));
		}
	}

	// The axe he would fell with is also wanted on a Shelf the other way, short of its minimum: it goes with him to the trees,
	// however far off they and the Shelf are. He hauls it where the player lets him fell nothing or puts hauling first, and so
	// does somebody with nothing to fell.
	TEST_F(FetchToolTest, TheAxeHeWouldFellWithIsNotHauledOffFirst) {
		const auto begin = [&](float shelfAway, std::initializer_list<glm::vec2> trees) {
			startOver();
			const EntityID colonist = createFeller({0.0F, 0.0F}, trees);
			axeShelf({-shelfAway, 0.0F}, 0, 1, colonist);
			update();
			wantWood(20);
			looseAxe({0.0F, -2.0F}, {colonist});
			return colonist;
		};
		for (const float shelfAway : {20.0F, 100.0F, 500.0F}) {
			for (const float treesAway : {20.0F, 60.0F, 300.0F}) {
				SCOPED_TRACE(std::to_string(shelfAway) + " m to the Shelf, " + std::to_string(treesAway) + " m to the tree");
				const EntityID feller = begin(shelfAway, {{treesAway, 0.0F}});
				ASSERT_TRUE(runStill([&] { return fetching(feller) || running(feller, "haul_from_pile"); }));
				EXPECT_TRUE(fetching(feller));
			}
		}
		const auto hauls = [&](EntityID colonist) {
			return runStill([&] { return fetching(colonist) || running(colonist, "haul_from_pile"); }) && !fetching(colonist);
		};
		const EntityID forbidden = begin(100.0F, {{60.0F, 0.0F}});
		set(forbidden, "fell_trees", kWorkForbidden);
		EXPECT_TRUE(hauls(forbidden));
		const EntityID haulsFirst = begin(100.0F, {{60.0F, 0.0F}});
		set(haulsFirst, "stock_tools", workPriorityAt(1));
		EXPECT_TRUE(hauls(haulsFirst));
		EXPECT_TRUE(hauls(begin(100.0F, {})));
	}

	// Going for the axe is part of the cut: it is felling, whatever he may haul, and a colonist who may not fell fetches none.
	TEST_F(FetchToolTest, TheFetchIsTheCutsOwnRow) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{10.0F, 0.0F}});
		looseAxe({5.0F, 0.0F}, {feller});
		set(feller, "hauling", kWorkForbidden);
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		EXPECT_TRUE(running(feller, "cut_and_leave"));
		set(feller, "fell_trees", kWorkForbidden);
		EXPECT_TRUE(runStill([&] { return !fetching(feller); }));
		EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_leave"); }));
	}

	// An axe goes in a hand, on the belt, or in the pack, whatever he carries weighs; with all three full he is offered no
	// tree. Nor is he where the axe, or the walk by way of it to the tree, is past the distance anyone works at.
	TEST_F(FetchToolTest, HeGoesOnlyForAnAxeHeCouldTake) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{10.0F, 0.0F}});
		registerItem("Brick", 1, 30.0F, 1, false, assets::ItemCategory::Tool);
		auto& inventory = *world->getComponent<Inventory>(feller);
		looseAxe({kWorkDistanceLimitMeters + 500.0F, 0.0F}, {feller});
		EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
		EXPECT_EQ(whyNotFelled(), WorkStall::Unreachable);
		looseAxe({-(kWorkDistanceLimitMeters - 100.0F), 0.0F}, {feller});
		EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); })) << "the tree is the other way";
		EXPECT_EQ(whyNotFelled(), WorkStall::Unreachable);
		looseAxe({5.0F, 0.0F}, {feller});
		inventory.leftHand = ItemStack{"Brick", 1};
		inventory.rightHand = ItemStack{"Brick", 1};
		while (stowToBelt(inventory, "Brick")) {}
		for (uint32_t slot = 0; slot < inventory.maxCapacity; ++slot) {
			registerItem("Filler" + std::to_string(slot), 1, 0.1F, 1, false, assets::ItemCategory::Tool);
			addItem(inventory, "Filler" + std::to_string(slot), 40);
		}
		ASSERT_FALSE(roomForTool(inventory, assets::AssetRegistry::Get(), axeId));
		EXPECT_FALSE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
		EXPECT_EQ(whyNotFelled(), WorkStall::NoRoom);
		inventory.leftHand.reset();
		EXPECT_TRUE(runStill([&] { return fetching(feller); }));
	}

	class FetchToolOnRealGroundTest : public FetchToolTest {
	  protected:
		EmptyPlacement				   emptyPlacement;
		construction::ConstructionWorld construction;

		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			construction = {};
			FetchToolTest::SetUp();
		}

		void TearDown() override {
			FetchToolTest::TearDown();
			assets::ConstructionRegistry::Get().clear();
		}
	};

	// The one axe behind walls, loose or in storage: nobody can get to it, and that is what the row says.
	TEST_F(FetchToolOnRealGroundTest, AnAxeWalledOffLeavesNobodyAWayToTheCut) {
		for (const bool stored : {false, true}) {
			SCOPED_TRACE(stored ? "in storage" : "loose");
			startOver();
			NavigationSystem& nav = world->registerSystem<NavigationSystem>();
			nav.setGround(ecs::testing::openLand());
			nav.setPlacementData(&emptyPlacement.executor);
			nav.setConstructionWorld(&construction);
			ai->setNavigationSystem(&nav);
			wantWood(20);
			const EntityID feller = createFeller({-7.0F, 0.0F}, {{-12.0F, 0.0F}});
			set(feller, "stock_tools", kWorkForbidden);
			if (stored) {
				axeShelf({8.0F, 0.0F}, 1, 0, feller);
			} else {
				looseAxe({8.0F, 0.0F}, {feller});
			}
			wallIn(construction, {6000, -2000}, {10000, 2000}, feller);
			nav.finishPendingBuilds();
			for (int frame = 0; frame < 600; ++frame) {
				update(0.1F);
			}
			EXPECT_FALSE(running(feller, "cut_and_carry_in"));
			EXPECT_EQ(axesOn(feller), 0U);
			EXPECT_EQ(whyNotFelled(), WorkStall::Unreachable);
		}
	}

	// His own is behind walls: with no other he does without and is told missing an axe, and he goes for a shared one once there
	// is one.
	TEST_F(FetchToolOnRealGroundTest, AnOwnerWalledOffFromHisAxeTakesASharedOne) {
		NavigationSystem& nav = world->registerSystem<NavigationSystem>();
		nav.setGround(ecs::testing::openLand());
		nav.setPlacementData(&emptyPlacement.executor);
		nav.setConstructionWorld(&construction);
		ai->setNavigationSystem(&nav);
		wantWood(20);
		const EntityID feller = createFeller({-7.0F, 0.0F}, {{-12.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		const EntityID his = looseAxe({8.0F, 0.0F}, {feller});
		setOwner(*world, his, feller);
		wallIn(construction, {6000, -2000}, {10000, 2000}, feller);
		nav.finishPendingBuilds();
		for (int frame = 0; frame < 100; ++frame) {
			update(0.1F);
		}
		EXPECT_FALSE(running(feller, "cut_and_carry_in"));
		EXPECT_EQ(whyNotFelled(), WorkStall::Unreachable);
		EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "Axe");
		const EntityID shared = looseAxe({-7.0F, 6.0F}, {feller});
		EXPECT_EQ(collectColonyHarvest(*world, assets::AssetRegistry::Get()).missingToolFor(woodId), "");
		ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
		EXPECT_EQ(axesIn(feller), std::vector{shared});
		EXPECT_EQ(ownerOf(*world, shared), feller);
		EXPECT_EQ(ownerOf(*world, his), kInvalidEntity);
	}

	// A route finds no way to his own, and he sets out for a shared one. The verdict runs out on the way, and he walks on.
	TEST_F(FetchToolOnRealGroundTest, AVerdictOnHisOwnAxeThatRunsOutDoesNotTurnHimBack) {
		NavigationSystem& nav = world->registerSystem<NavigationSystem>();
		nav.setGround(ecs::testing::openLand());
		nav.setPlacementData(&emptyPlacement.executor);
		nav.setConstructionWorld(&construction);
		ai->setNavigationSystem(&nav);
		wantWood(20);
		const EntityID feller = createFeller({-7.0F, 0.0F}, {{-12.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		const EntityID his = looseAxe({8.0F, 0.0F}, {feller});
		setOwner(*world, his, feller);
		looseAxe({-7.0F, 12.0F}, {feller});
		nav.finishPendingBuilds();
		const auto decideNow = [&] { decide(feller); };
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		ASSERT_TRUE(isNear(heading(feller), glm::vec2(8.0F, 0.0F)));
		auto&				memory = *world->getComponent<Memory>(feller);
		const SourceReachMemo::Key key{.connectivityEpoch = nav.connectivityEpoch(), .beliefVersion = memory.beliefVersion};
		world->getComponent<SourceReachMemo>(feller)->recordVerdict(placeKey(kLanding + glm::vec2{8.0F, 0.0F}, axeId), key, 1);
		getTask(feller)->navState = NavState::CantFindWayTo;
		decideNow();
		ASSERT_TRUE(fetching(feller));
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(-7.0F, 12.0F)));
		const uint64_t setOutOn = getTask(feller)->instanceId;
		++memory.beliefVersion;
		for (int decision = 0; decision < 5; ++decision) {
			decideNow();
			ASSERT_TRUE(fetching(feller));
			EXPECT_FALSE(world->getComponent<SourceReachMemo>(feller)->hasVerdict(placeKey(kLanding + glm::vec2{8.0F, 0.0F}, axeId)));
			EXPECT_EQ(getTask(feller)->instanceId, setOutOn);
			EXPECT_TRUE(isNear(heading(feller), glm::vec2(-7.0F, 12.0F)));
		}
	}

	// He takes the one axe, cuts with it, and brings the wood in, all in the task he set out in, and keeps the axe.
	TEST_P(AxeSourceTest, HeTakesOneAndCutsWithIt) {
		const AxeSource& source = GetParam();
		const EntityID	 container = wantWood(kTreeYield);
		const EntityID	 feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		EntityID		 shelf = kInvalidEntity;
		if (source.onAShelf > 0) {
			shelf = axeShelf({30.0F, 0.0F}, source.onAShelf, source.minimum, feller);
		}
		const std::vector<EntityID> axes = shelf != kInvalidEntity ? axesIn(shelf) : std::vector{looseAxe({30.0F, 0.0F}, {feller})};
		set(feller, "stock_tools", kWorkForbidden);
		ASSERT_TRUE(runLanding([&] { return fetching(feller); }));
		const uint64_t setOutOn = getTask(feller)->instanceId;
		ASSERT_TRUE(runLanding([&] { return axesOn(feller) > 0; }));
		EXPECT_EQ(getTask(feller)->instanceId, setOutOn);
		EXPECT_FALSE(fetching(feller));
		EXPECT_EQ(claimedUnits(feller, ClaimKind::SourceQuantity), 0U);
		EXPECT_EQ(claimedUnits(feller, ClaimKind::Use), 1U) << "the tree is still his";
		EXPECT_EQ(getTask(feller)->chain.takenItem, 0U) << "the axe is none of the goods";
		ASSERT_EQ(axesOn(feller), 1U);
		const EntityID his = axesIn(feller).front();
		EXPECT_NE(std::ranges::find(axes, his), axes.end()) << "the same axe";
		EXPECT_EQ(ownerOf(*world, his), feller);
		ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
		EXPECT_EQ(getTask(feller)->instanceId, setOutOn);
		ASSERT_TRUE(runLanding([&] { return stored(container, "Wood") == kTreeYield; }));
		EXPECT_EQ(axesOn(feller), 1U);
		EXPECT_EQ(lying(axeId), 0U);
		if (source.onAShelf > 0) {
			EXPECT_EQ(stored(shelf, "Axe"), source.onAShelf - 1U);
		}
	}

	// The axe gone on the way: he goes for the next he knows of, in the same task, and with none he drops the cut, the tree
	// anybody's again.
	TEST_F(FetchToolTest, AnAxeGoneOnTheWaySendsHimToTheNext) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		looseAxe({30.0F, 0.0F}, {feller});
		looseAxe({40.0F, 0.0F}, {feller});
		const auto lose = [&](glm::vec2 at) {
			world->destroyEntity(actions->loosePiles().find(*world, axeId, kLanding + at));
			world->getComponent<Memory>(feller)->forgetWorldEntity(kLanding + at, axeId);
		};
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		const uint64_t setOutOn = getTask(feller)->instanceId;
		lose({30.0F, 0.0F});
		world->update(0.016F);
		ASSERT_TRUE(fetching(feller));
		EXPECT_EQ(getTask(feller)->instanceId, setOutOn);
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(40.0F, 0.0F)));
		EXPECT_EQ(claimedUnits(feller, ClaimKind::SourceQuantity), 1U);
		lose({40.0F, 0.0F});
		world->update(0.016F);
		EXPECT_FALSE(running(feller, "cut_and_carry_in"));
		EXPECT_EQ(indexedClaimsOf(feller), 0U);
	}

	// The walk by way of the next axe is held to the distance anyone works at, as the first one's was.
	TEST_F(FetchToolTest, TheNextAxeMayNotTakeHimPastTheWorkLimit) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{-300.0F, 0.0F}});
		looseAxe({5.0F, 0.0F}, {feller});
		looseAxe({kWorkDistanceLimitMeters - 100.0F, 0.0F}, {feller});
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		ASSERT_TRUE(isNear(heading(feller), glm::vec2(5.0F, 0.0F)));
		world->destroyEntity(actions->loosePiles().find(*world, axeId, kLanding + glm::vec2{5.0F, 0.0F}));
		world->getComponent<Memory>(feller)->forgetWorldEntity(kLanding + glm::vec2{5.0F, 0.0F}, axeId);
		world->update(0.016F);
		EXPECT_FALSE(fetching(feller));
		EXPECT_EQ(indexedClaimsOf(feller), 0U);
	}

	// The tree by the far Shelf's axe is another's to cut, and the other too far by way of there, until the near Shelf has an
	// axe too. A decision that found nothing to cut for that holds no longer than the axe he would go for stays the same.
	TEST_F(FetchToolTest, AnAxePutNearerOpensTheCut) {
		wantWood(200);
		const EntityID cutter = createFeller({1885.0F, 0.0F}, {{1890.0F, 0.0F}});
		world->getComponent<Inventory>(cutter)->rightHand = stackOf(*world, "Axe");
		ASSERT_TRUE(runStill([&] { return running(cutter, "cut_and_carry_in"); }));
		const EntityID feller = createFeller({0.0F, 0.0F}, {{1890.0F, 0.0F}, {-300.0F, 0.0F}});
		set(feller, "stock_tools", kWorkForbidden);
		axeShelf({kWorkDistanceLimitMeters - 100.0F, 0.0F}, 1, 0, feller);
		const EntityID near = axeShelf({5.0F, 0.0F}, 0, 0, feller);
		EXPECT_FALSE(runStill([&] { return fetching(feller); }));
		decide(feller);
		decide(feller);
		ASSERT_FALSE(fetching(feller));
#ifdef DEVELOPMENT_BUILD
		ASSERT_TRUE(shippedChains.evaluator->waits(feller)) << "it remembers there is nothing to cut";
#endif
		addItem(*world, *world->getComponent<Inventory>(near), "Axe", 1);
		ecs::storageChanged(*world);
		decide(feller);
		EXPECT_TRUE(fetching(feller));
	}

	// An axe a start failed on gives way to the next one he knows of.
	TEST_F(FetchToolTest, AnAxeAStartFailedOnGivesWayToTheNext) {
		wantWood(20);
		const EntityID feller = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		looseAxe({5.0F, 0.0F}, {feller});
		ASSERT_TRUE(runStill([&] { return fetching(feller); }));
		refuseStart(feller);
		decide(feller);
		EXPECT_FALSE(fetching(feller));
		looseAxe({-6.0F, 0.0F}, {feller});
		decide(feller);
		ASSERT_TRUE(fetching(feller));
		EXPECT_TRUE(isNear(heading(feller), glm::vec2(-6.0F, 0.0F)));

		// The only one there is stays his to go for toward another goal: the start failed on the way there for this one.
		startOver();
		wantWood(20);
		const EntityID another = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
		looseAxe({5.0F, 0.0F}, {another});
		ASSERT_TRUE(runStill([&] { return fetching(another); }));
		refuseStart(another);
		decide(another);
		ASSERT_FALSE(fetching(another));
		makeStation({3.0F, 0.0F}, {{"Wood", 4}}, 1);
		EXPECT_TRUE(runStill([&] { return fetching(another); }));
	}

	// An axe he is carrying to a Shelf is goods, not his. Turning to a cut that takes one he keeps the one in his load, whether
	// or not another lies by, and needs none of it with his own on his belt. The rest of the load is set down for anybody, and wanted on
	// the Shelf again.
	TEST_F(FetchToolTest, AnAxeHeIsCarryingInIsHisOnceHeCutsWithIt) {
		struct Load {
			const char* name;
			bool		hasHisOwn;
			uint32_t	axes;
			bool		anotherLies;
		};
		for (const Load& load :
			 {Load{"one", false, 1, true}, Load{"the only one", false, 1, false}, Load{"two", false, 2, true}, Load{"one, and one of his own", true, 1, true}}) {
			SCOPED_TRACE(load.name);
			startOver();
			// A loose axe is a pile of its own, so two at once come out of storage, for a Shelf that asks for them.
			const bool	   pulled = load.axes > 1;
			const uint32_t minimum = pulled ? load.axes : 0U;
			const EntityID shelf = ruledStorageContainer(
				{0.0F, 40.0F},
				{StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = StoragePriority::Medium, .minAmount = minimum}}
			);
			const EntityID feller = createFeller({0.0F, 0.0F}, {{60.0F, 0.0F}});
			remember(feller, {0.0F, 40.0F}, "StorageContainer", assets::CapabilityType::Storage);
			if (load.hasHisOwn) {
				world->getComponent<Inventory>(feller)->belt[0] = stackOf(*world, "Axe");
			}
			EntityID pulledFrom = kInvalidEntity;
			if (pulled) {
				pulledFrom = axeShelf({5.0F, 0.0F}, load.axes, 0, feller);
			} else {
				looseAxe({5.0F, 0.0F}, {feller});
			}
			const uint32_t his = load.hasHisOwn ? 1U : 0U;
			ASSERT_TRUE(runLanding([&] { return world->getComponent<Action>(feller)->isActive(); }));
			ASSERT_TRUE(runStill([&] { return axesOn(feller) == his + load.axes; }, 4000));
			ASSERT_TRUE(running(feller, pulled ? "haul_from_container" : "haul_from_pile"));
			EXPECT_EQ(ObtainableTools(*world, assets::AssetRegistry::Get()).hasOwn("Axe", feller), load.hasHisOwn);
			for (const EntityID axe : axesIn(feller)) {
				EXPECT_EQ(ownerOf(*world, axe), kInvalidEntity) << "hauling one makes it nobody's";
			}
			const uint64_t shelfGoal = getTask(feller)->chain.goal.rootGoalId;
			if (load.anotherLies) {
				looseAxe({5.0F, 1.0F}, {feller});
			}
			makeStation({3.0F, 0.0F}, {{"Wood", 4}}, 1);
			bool fetched = false;
			ASSERT_TRUE(runStill([&] {
				fetched = fetched || fetching(feller);
				return running(feller, "cut_and_carry_in");
			}));
			update();
			update();
			EXPECT_FALSE(fetched || fetching(feller));
			EXPECT_TRUE(ObtainableTools(*world, assets::AssetRegistry::Get()).hasOwn("Axe", feller));
			EXPECT_EQ(axesOn(feller), 1U);
			// Set down beside storage that takes it, it goes in there.
			EXPECT_EQ(lying(axeId) + (pulled ? stored(pulledFrom, "Axe") : 0U), his + load.axes - 1U);
			EXPECT_EQ(ai->claimIndex().inFlight(shelfGoal, axeId, {}), 0U);
			ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
			ASSERT_EQ(axesOn(feller), 1U);
			EXPECT_EQ(ownerOf(*world, axesIn(feller).front()), feller);
			EXPECT_EQ(stored(shelf, "Axe"), 0U);
			if (load.anotherLies) {
				EXPECT_TRUE(runLanding([&] { return stored(shelf, "Axe") >= 1U; }, 12000)) << "it takes another";
				EXPECT_EQ(axesOn(feller), 1U);
			}
		}
	}

	// The axe he is carrying to a Shelf is no use to one who owns another: he sets it down and goes for his own. With that out
	// of reach he keeps the one he carries, and lets go of his own, but of none given to him since.
	TEST_F(FetchToolTest, AnOwnerCarryingASharedAxeInGoesForHisOwn) {
		for (const auto& [inReach, givenSince] : {std::pair{true, false}, std::pair{false, false}, std::pair{false, true}}) {
			SCOPED_TRACE(inReach ? "in reach" : givenSince ? "out of reach, and given another since" : "out of reach");
			startOver();
			const EntityID shelf = ruledStorageContainer({0.0F, 40.0F}, {StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = StoragePriority::Medium}});
			const EntityID feller = createFeller({0.0F, 0.0F}, {{60.0F, 0.0F}});
			remember(feller, {0.0F, 40.0F}, "StorageContainer", assets::CapabilityType::Storage);
			const EntityID his = looseAxe({inReach ? 30.0F : kWorkDistanceLimitMeters + 500.0F, 0.0F}, {feller});
			setOwner(*world, his, feller);
			const EntityID hauled = looseAxe({5.0F, 0.0F}, {feller});
			ASSERT_TRUE(runLanding([&] { return world->getComponent<Action>(feller)->isActive(); }));
			ASSERT_TRUE(runStill([&] { return axesOn(feller) == 1U; }, 4000));
			ASSERT_EQ(axesIn(feller), std::vector{hauled});
			if (inReach) {
				// While his own is on somebody he waits for it, whatever he hauls.
				const EntityID other = createColonist({90.0F, 0.0F});
				world->addComponent<PlayerControlled>(other, PlayerControlled{});
				beltAxeOf(other, feller);
				busy(other);
				ObtainableTools tools(*world, assets::AssetRegistry::Get());
				EXPECT_FALSE(tools.waysTo("Axe", feller, *world->getComponent<Memory>(feller)).has);
				setOwner(*world, axesIn(other).front(), other);
			}
			makeStation({3.0F, 0.0F}, {{"Wood", 4}}, 1);
			if (!inReach) {
				ASSERT_TRUE(runStill([&] { return running(feller, "cut_and_carry_in"); }));
				EXPECT_FALSE(fetching(feller));
				const EntityID given = givenSince ? looseAxe({70.0F, 0.0F}, {feller}) : kInvalidEntity;
				giveTo(*world, given, feller);
				ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
				EXPECT_EQ(axesIn(feller), std::vector{hauled});
				EXPECT_EQ(stored(shelf, "Axe"), 0U);
				if (givenSince) {
					EXPECT_EQ(ownerOf(*world, given), feller) << "the player gave it to him";
					EXPECT_EQ(ownerOf(*world, hauled), kInvalidEntity);
					continue;
				}
				EXPECT_EQ(ownerOf(*world, hauled), feller);
				EXPECT_EQ(ownerOf(*world, his), kInvalidEntity);
				continue;
			}
			ASSERT_TRUE(runStill([&] { return fetching(feller); }));
			EXPECT_TRUE(isNear(heading(feller), glm::vec2(30.0F, 0.0F)));
			ASSERT_TRUE(runLanding([&] { return carried(feller, "Wood") > 0; }));
			EXPECT_EQ(axesIn(feller), std::vector{his});
			EXPECT_EQ(ownerOf(*world, hauled), kInvalidEntity);
		}
	}

	// The axe in his load is anybody's to get until it is given to him, from that moment on. The shared one on his belt never was.
	TEST_F(FetchToolTest, AnAxeGivenToWhoeverHaulsItIsNobodyElsesToGet) {
		ruledStorageContainer({0.0F, 40.0F}, {StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = StoragePriority::Medium}});
		const EntityID hauler = createColonist({0.0F, 0.0F});
		remember(hauler, {0.0F, 40.0F}, "StorageContainer", assets::CapabilityType::Storage);
		const EntityID other = createColonist({0.0F, -3.0F});
		world->addComponent<PlayerControlled>(other, PlayerControlled{});
		const EntityID axe = looseAxe({5.0F, 0.0F}, {hauler});
		ASSERT_TRUE(runLanding([&] { return axesOn(hauler) == 1U; }));
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		const auto othersToGet = [&] {
			return ObtainableTools(*world, assets::AssetRegistry::Get()).couldHave("Axe", other, *world->getComponent<Memory>(other));
		};
		EXPECT_TRUE(othersToGet());
		beltAxeOf(hauler, kInvalidEntity);
		setOwner(*world, axe, hauler);
		EXPECT_FALSE(othersToGet());
		EXPECT_TRUE(ObtainableTools(*world, assets::AssetRegistry::Get()).hasOwn("Axe", hauler));
	}

	// Called away before he has it, he leaves the axe to anybody. Called away after, or the tree gone, he keeps it: it is
	// his, not goods whose delivery ended.
	TEST_F(FetchToolTest, TheAxeIsHisFromTheTakeOn) {
		const auto hungry = [&](EntityID colonist) {
			remember(colonist, {-5.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
			world->getComponent<NeedsComponent>(colonist)->get("hunger").value = 5.0F;
		};
		for (const bool calledAway : {true, false}) {
			SCOPED_TRACE(calledAway ? "hungry" : "the tree gone");
			startOver();
			wantWood(20);
			const EntityID first = createFeller({0.0F, 0.0F}, {{33.0F, 0.0F}});
			looseAxe({30.0F, 0.0F}, {first});
			ASSERT_TRUE(runStill([&] { return fetching(first); }));
			hungry(first);
			ASSERT_TRUE(runStill([&] { return !fetching(first); }));
			const EntityID second = createFeller({28.0F, 5.0F}, {{33.0F, 0.0F}});
			remember(second, {30.0F, 0.0F}, "Axe", assets::CapabilityType::Carryable);
			ASSERT_TRUE(runStill([&] { return fetching(second); })) << "nobody holds it";
			ASSERT_TRUE(runLanding([&] { return axesOn(second) == 1U; }));
			ASSERT_TRUE(running(second, "cut_and_carry_in"));
			if (calledAway) {
				hungry(second);
			} else {
				world->getComponent<Memory>(second)->forgetWorldEntity(kLanding + glm::vec2{33.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("AxeOak"));
			}
			ASSERT_TRUE(runStill([&] { return !running(second, "cut_and_carry_in"); }));
			EXPECT_EQ(axesOn(second), 1U);
			EXPECT_EQ(lying(axeId), 0U);
		}
	}

	// The axe is no part of his load, and needs no room in the pack: laden so that its weight would not fit, or with every
	// slot of the pack taken, he gets it all the same.
	TEST_F(FetchToolTest, NeitherAFullLoadNorAFullPackKeepsHimFromAnAxe) {
		const auto setUpFor = [&](const char* tree, const char* yield) {
			registerTree(tree, yield, 2, "chop", "Axe");
			setMinimum(ruledStorageContainer(kWoodStore, storageBoxRules()), yield, 2);
			const EntityID feller = createColonist({0.0F, 0.0F});
			remember(feller, {10.0F, 0.0F}, tree, assets::CapabilityType::Harvestable);
			looseAxe({5.0F, 0.0F}, {feller});
			return feller;
		};
		const EntityID laden = setUpFor("AxeStickTree", "Stick");
		auto&		   load = *world->getComponent<Inventory>(laden);
		registerItem("Ballast", 1, load.carryCapacityKg - 1.0F, 1, false, assets::ItemCategory::RawMaterial);
		ASSERT_EQ(addItem(load, "Ballast", 1), 1U);
		ASSERT_TRUE(runLanding([&] { return carried(laden, "Stick") == 2U; }));
		EXPECT_EQ(axesOn(laden), 1U);

		startOver();
		const EntityID packed = setUpFor("AxeWoodTree", "Wood");
		auto&		   pack = *world->getComponent<Inventory>(packed);
		for (uint32_t slot = 0; slot < pack.maxCapacity; ++slot) {
			const std::string filler = "Filler" + std::to_string(slot);
			registerItem(filler, 1, 0.1F, 1, false, assets::ItemCategory::Tool);
			ASSERT_EQ(addItem(pack, filler, 1), 1U);
		}
		ASSERT_EQ(pack.addableCount("Axe"), 0U);
		pack.leftHand = ItemStack{"Filler0", 1};
		pack.rightHand = ItemStack{"Filler1", 1};
		ASSERT_TRUE(runLanding([&] { return fetching(packed); }));
		const uint64_t setOutOn = getTask(packed)->instanceId;
		ASSERT_TRUE(runLanding([&] { return axesOn(packed) == 1U; }));
		EXPECT_EQ(carried(packed, "Axe"), 0U) << "it is on his belt";
		EXPECT_EQ(getTask(packed)->instanceId, setOutOn);
		EXPECT_FALSE(fetching(packed));
		EXPECT_TRUE(running(packed, "cut_and_carry_in"));
	}

	// A cut that lands nothing, with goods of the same trip in hand: those are what he puts in the storage container, and the
	// axe he took on the way stays his.
	TEST_F(FetchToolTest, TheAxeIsNeverDepositedForTheGoods) {
		registerTree("AxeStickTree", "Stick", 2, "chop", "Axe");
		registerTree("StickTree", "Stick", 2, "chop");
		std::vector<StorageRule> rules = storageBoxRules();
		rules.push_back({.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = StoragePriority::Medium});
		const EntityID container = ruledStorageContainer({0.0F, 40.0F}, rules);
		setMinimum(container, "Stick", 6);
		// The goal to cut for opens once somebody knows a tree: one who does nothing himself, so that the feller begins here.
		const EntityID onlooker = createColonist({0.0F, 0.0F});
		world->addComponent<PlayerControlled>(onlooker, PlayerControlled{});
		remember(onlooker, {1.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runStill([&] { return !GoalTaskRegistry::Get().getGoalsOfType(GoalType::Harvest).empty(); }, 5000));
		const EntityID feller = createColonist({0.0F, 0.0F});
		remember(feller, {1.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		remember(feller, {7.0F, 0.0F}, "AxeStickTree", assets::CapabilityType::Harvestable);
		looseAxe({5.0F, 0.0F}, {feller});
		actions->setTakeSourceCallback([](const std::string& def, world::WorldPoint, ActionSystem::SourceTake, float) {
			return def == "AxeStickTree" ? ActionSystem::SourceState::Gone : ActionSystem::SourceState::Ready;
		});
		set(feller, "stock_tools", kWorkForbidden);
		ASSERT_TRUE(runLanding([&] { return axesOn(feller) == 1U; })) << "more is close by, by way of the axe";
		ASSERT_EQ(carried(feller, "Stick"), 2U);
		ASSERT_TRUE(runLanding([&] { return !running(feller, "cut_and_carry_in"); }));
		EXPECT_EQ(stored(container, "Stick"), 2U);
		EXPECT_EQ(stored(container, "Axe"), 0U);
		EXPECT_EQ(axesOn(feller), 1U);
	}

	// The wood in his hands goes where it is wanted. He does not set it down to fell a tree marked meanwhile, more of the same,
	// the axe elsewhere.
	TEST_F(FetchToolTest, AnArmfulIsNotSetDownForMoreOfItByWayOfAnAxe) {
		const EntityID container = wantWood(0);
		ASSERT_TRUE(runStill([&] { return !GoalTaskRegistry::Get().getGoalsOfType(GoalType::Haul).empty(); }));
		const EntityID feller = createFeller({0.0F, 0.0F}, {{10.0F, 0.0F}});
		looseAxe({5.0F, 0.0F}, {feller});
		ASSERT_EQ(liftArmful(*world->getComponent<Inventory>(feller), assets::AssetRegistry::Get(), "Wood", 4), 4U);
		ASSERT_TRUE(runStill([&] { return running(feller, "carry_in"); }));
		GoalTask mark;
		mark.type = GoalType::Marked;
		mark.owner = GoalOwner::MarkRegistry;
		mark.destinationPosition = kLanding + glm::vec2{10.0F, 0.0F};
		mark.destinationDefNameId = assets::AssetRegistry::Get().getDefNameId("AxeOak");
		mark.marked = MarkedThing{.key = placeKey(mark.destinationPosition, mark.destinationDefNameId), .kind = ecs::testing::shippedEntries().findMark("chop")};
		GoalTaskRegistry::Get().createGoal(std::move(mark));
		decide(feller);
		ASSERT_NE(chainOptionOf(feller, "cut_marked", OptionStatus::Selected), nullptr) << "committed work outranks stocking";
		ASSERT_TRUE(runLanding([&] { return stored(container, "Wood") == 4U; }));
		EXPECT_EQ(lying(woodId), 0U);
		EXPECT_TRUE(runLanding([&] { return running(feller, "cut_marked"); })) << "and then the mark";
	}

	// A placed crate waiting to be installed against the colony's other work (`goesFirst`).
	class InstallFirstTest : public WorkTableDecisionTest {
	  protected:
		void SetUp() override {
			WorkTableDecisionTest::SetUp();
			registerItem("Shelf", 2, 12.0F);
		}

		EntityID crateAt(glm::vec2 at, glm::vec2 spot) {
			const EntityID crate = world->createEntity();
			ecs::setPosition(*world, crate, kLanding + at);
			world->addComponent<Appearance>(crate, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + spot});
			return crate;
		}

		/// A site 2 m off waiting for sticks, and a pile of them beside him that he knows.
		void siteToSupply(EntityID colonist) {
			constructionSite({2.0F, 2.0F}, "Stick", 4);
			makePile({1.0F, 0.0F}, stickId, 4);
			remember(colonist, {1.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		}

		[[nodiscard]] bool carries(EntityID colonist, EntityID crate) const {
			return world->getComponent<Inventory>(colonist)->carryingPackagedEntity == static_cast<uint64_t>(crate);
		}

		/// The colonist at the landing, having lifted a crate from 3 m east, bound for `spot`.
		EntityID carrierOf(EntityID& crate, glm::vec2 spot) {
			const EntityID colonist = createColonist({0.0F, 0.0F});
			crate = crateAt({3.0F, 0.0F}, spot);
			decide(colonist);
			act(colonist, {3.0F, 0.0F});
			EXPECT_TRUE(carries(colonist, crate));
			return colonist;
		}

		static WorkPrioritySetting oneStepAboveOn() { return workPriorityAt(4); }
	};

	TEST_F(InstallFirstTest, ACrateIsInstalledBeforeBuilding) {
		for (const float away : {3.0F, 20.0F, 55.0F}) {
			SCOPED_TRACE(away);
			startOver();
			const EntityID colonist = createColonist({0.0F, 0.0F});
			buildSite({1.0F, 0.0F}, {{0.5F, 0.0F}}); // a foundation
			buildSite({0.0F, 1.0F}, {});			 // a wall
			crateAt({away, 0.0F}, {away, 4.0F});
			decide(colonist);
			EXPECT_TRUE(running(colonist, "place_packaged"));
		}
	}

	// Late in a session every supply run has its whole age bonus.
	TEST_F(InstallFirstTest, ACrateIsInstalledBeforeASiteIsSupplied) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		siteToSupply(colonist);
		ai->update(100000.0F);
		getTask(colonist)->clear();
		decide(colonist);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		crateAt({20.0F, 0.0F}, {20.0F, 4.0F});
		decide(colonist);
		EXPECT_TRUE(running(colonist, "place_packaged"));
	}

	TEST_F(InstallFirstTest, ACrateIsInstalledBeforeStorageIsFilledShortOfItsMinimumOrNot) {
		for (const uint32_t minimum : {4U, 0U}) {
			SCOPED_TRACE(minimum);
			startOver();
			const EntityID colonist = createColonist({0.0F, 0.0F});
			ruledStorageContainer(
				{2.0F, 2.0F},
				{StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Critical, .minAmount = minimum}}
			);
			makePile({1.0F, 0.0F}, stickId, 4);
			remember(colonist, {1.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
			ASSERT_TRUE(runStill([&] { return running(colonist, "haul_from_pile"); }));
			crateAt({3.0F, 0.0F}, {3.0F, 4.0F});
			decide(colonist);
			EXPECT_TRUE(running(colonist, "place_packaged"));
		}
	}

	TEST_F(InstallFirstTest, ACrateInHisHandsIsInstalledBeforeWhatHeHoldsGoesToAShortContainer) {
		EntityID	   crate = kInvalidEntity;
		const EntityID colonist = carrierOf(crate, {300.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(colonist), "Stick", 4);
		getTask(colonist)->abandon(stickId, 4, GoodsBound{.stocks = true}); // left over from a haul he was called away from
		ruledStorageContainer(
			{3.0F, 2.0F},
			{StorageRule{
				.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Critical, .minAmount = 8
			}}
		);
		ecs::storageChanged(*world);
		runStill([] { return false; }, 200);
		EXPECT_TRUE(carries(colonist, crate));
		EXPECT_TRUE(running(colonist, "place_packaged"));
	}

	// One step is enough at a like distance, whatever else at the crate's own number the crate goes before; beside a site
	// far off, the crate at hand is nearer by more than the step.
	TEST_F(InstallFirstTest, BuildingRankedOneStepAboveInstallingGoesFirst) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		set(colonist, "raise_structures", oneStepAboveOn());
		const Site site = buildSite({5.0F, 0.0F}, {{4.5F, 0.0F}});
		crateAt({5.0F, 1.0F}, {5.0F, 4.0F});
		decide(colonist);
		EXPECT_TRUE(running(colonist, "build"));
		siteToSupply(colonist);
		ai->update(100000.0F);
		getTask(colonist)->clear();
		decide(colonist);
		EXPECT_TRUE(running(colonist, "build")) << "supplying outscores it, and the crate goes before supplying";
		GoalTaskRegistry::Get().removeGoal(site.umbrella);
		world->destroyEntity(site.blueprint);
		buildSite({50.0F, 0.0F}, {{49.5F, 0.0F}});
		getTask(colonist)->clear();
		decide(colonist);
		EXPECT_TRUE(running(colonist, "place_packaged"));
	}

	TEST_F(InstallFirstTest, AnUrgentNeedGoesBeforeBoth) {
		EntityID	   crate = kInvalidEntity;
		const EntityID colonist = carrierOf(crate, {40.0F, 0.0F});
		buildSite({4.0F, 0.0F}, {{3.5F, 0.0F}});
		remember(colonist, {3.0F, 5.0F}, "Crate", assets::CapabilityType::Drinkable);
		world->getComponent<NeedsComponent>(colonist)->get("thirst").value = 15.0F;
		decide(colonist);
		EXPECT_TRUE(running(colonist, "common/drink_at_water"));
	}

	// A crate in his hands goes to its spot, however far, past a site and another crate at his feet.
	TEST_F(InstallFirstTest, ACrateInHandIsNotLeftForASiteOrAnotherCrate) {
		EntityID	   crate = kInvalidEntity;
		const EntityID colonist = carrierOf(crate, {55.0F, 0.0F});
		buildSite({4.0F, 0.0F}, {{3.5F, 0.0F}});
		decide(colonist);
		EXPECT_TRUE(carries(colonist, crate)) << "left for a site";
		crateAt({3.0F, 0.5F}, {3.0F, 1.0F});
		// Back from a need he has no task, and nothing holds him to the crate but that he carries it.
		getTask(colonist)->clear();
		decide(colonist);
		EXPECT_TRUE(carries(colonist, crate)) << "left for another crate";
		EXPECT_TRUE(running(colonist, "place_packaged"));
	}

	// Set beforehand or on his way, a number for other work never ends a carry, however near he walks to that work.
	TEST_F(InstallFirstTest, WorkRankedAboveDoesNotEndACarry) {
		EntityID	   crate = kInvalidEntity;
		const EntityID colonist = createColonist({0.0F, 0.0F});
		set(colonist, "raise_structures", workPriorityAt(3));
		buildSite({40.0F, 0.0F}, {{39.5F, 0.0F}});
		crate = crateAt({3.0F, 0.0F}, {55.0F, 0.0F});
		decide(colonist);
		act(colonist, {3.0F, 0.0F});
		ASSERT_TRUE(carries(colonist, crate));
		for (const float x : {15.0F, 26.0F, 32.0F, 38.0F, 45.0F}) {
			SCOPED_TRACE(x);
			ecs::setPosition(*world, colonist, fromLanding(x, 0.0F));
			decide(colonist);
			ASSERT_TRUE(carries(colonist, crate) && running(colonist, "place_packaged"));
		}
		set(colonist, "raise_structures", workPriorityAt(1));
		decide(colonist);
		EXPECT_TRUE(carries(colonist, crate));
		EXPECT_TRUE(running(colonist, "place_packaged"));
	}

	TEST_F(InstallFirstTest, ForbiddingInstallingEndsACarryForGood) {
		EntityID	   crate = kInvalidEntity;
		const EntityID colonist = carrierOf(crate, {40.0F, 0.0F});
		const Site	   site = buildSite({4.0F, 0.0F}, {{3.5F, 0.0F}});
		set(colonist, "furniture_install", kWorkForbidden);
		decide(colonist);
		EXPECT_FALSE(carries(colonist, crate));
		EXPECT_TRUE(running(colonist, "build"));
		GoalTaskRegistry::Get().removeGoal(site.umbrella);
		world->destroyEntity(site.blueprint);
		getTask(colonist)->clear();
		decide(colonist);
		EXPECT_FALSE(running(colonist, "place_packaged")) << "lifted again while forbidden";
	}

	// Each crate is lifted once, whatever stands by it: a second crate bound far the other way, a site, or a site he ranks
	// above it that is too far off to come before the crate at his feet.
	TEST_F(InstallFirstTest, EachCrateIsLiftedOnce) {
		enum class Beside : uint8_t { Crate, Site, HigherSite };
		for (const Beside beside : {Beside::Crate, Beside::Site, Beside::HigherSite}) {
			SCOPED_TRACE(static_cast<int>(beside));
			startOver();
			const EntityID colonist = createColonist({0.0F, 0.0F});
			const EntityID first = crateAt({3.0F, 0.0F}, {55.0F, 0.0F});
			const EntityID second = beside == Beside::Crate ? crateAt({3.0F, 1.0F}, {-55.0F, 0.0F}) : kInvalidEntity;
			if (beside == Beside::Site) {
				buildSite({4.0F, 0.0F}, {{3.5F, 0.0F}});
			} else if (beside == Beside::HigherSite) {
				buildSite({3.0F, 25.0F}, {{3.0F, 24.5F}});
				set(colonist, "raise_structures", oneStepAboveOn());
			}
			int	 lifts = 0;
			bool held = false;
			const auto installed = [&](EntityID crate) { return crate == kInvalidEntity || !world->hasComponent<Packaged>(crate); };
			runUntil([&] {
				const bool holds = world->getComponent<Inventory>(colonist)->carryingPackagedEntity.has_value();
				if (holds && !held) {
					++lifts;
					// One decision where he lifted it, as the walk to its spot has him make.
					ecs::setPosition(*world, colonist, fromLanding(3.0F, 0.0F));
					decide(colonist);
				}
				held = world->getComponent<Inventory>(colonist)->carryingPackagedEntity.has_value();
				return lifts > 20 || (installed(first) && installed(second));
			}, 60000);
			EXPECT_EQ(lifts, beside == Beside::Crate ? 2 : 1);
			EXPECT_TRUE(installed(first) && installed(second));
		}
	}

	// A piece of building or a craft begun is finished before he goes for a crate.
	TEST_F(InstallFirstTest, WorkBegunIsNotLeftForACrate) {
		for (const char* chain : {"build", "craft_at_station"}) {
			SCOPED_TRACE(chain);
			startOver();
			const EntityID colonist = createColonist({0.0F, 0.0F});
			if (std::string_view(chain) == "build") {
				buildSite({1.0F, 0.0F}, {{0.5F, 0.0F}});
			} else {
				const EntityID station = makeStation({10.0F, 0.0F}, {{"Stone", 1}}, 1, "Berry", 1000.0F);
				addItem(*world->getComponent<Inventory>(station), "Stone", 1);
			}
			const auto atIt = [&] { return running(colonist, chain) && world->getComponent<Action>(colonist)->isActive(); };
			ASSERT_TRUE(runUntil(atIt));
			crateAt({2.0F, 0.0F}, {2.0F, 4.0F});
			decide(colonist);
			EXPECT_TRUE(atIt());
			decide(colonist);
			EXPECT_TRUE(atIt());
			EXPECT_TRUE(runUntil([&] { return running(colonist, "place_packaged"); }, 60000)) << "and then the crate";
		}
	}

	// An armful on its way to a storage container is delivered before he goes for the crate.
	TEST_F(InstallFirstTest, AnArmfulIsDeliveredBeforeACrateIsFetched) {
		const EntityID container = ruledStorageContainer(
			{30.0F, 0.0F}, {StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium}}
		);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		ASSERT_EQ(liftArmful(*world->getComponent<Inventory>(colonist), assets::AssetRegistry::Get(), "Wood", 4), 4U);
		ASSERT_TRUE(runStill([&] { return running(colonist, "carry_in"); }));
		crateAt({2.0F, 0.0F}, {2.0F, 4.0F});
		decide(colonist);
		EXPECT_TRUE(running(colonist, "carry_in"));
		EXPECT_TRUE(runUntil([&] { return stored(container, "Wood") == 4U; }, 600));
		EXPECT_TRUE(runUntil([&] { return running(colonist, "place_packaged"); }, 600));
	}

	// So are goods that go in his pack: a crate placed on his way leaves them the colony's and bound for their container.
	TEST_F(InstallFirstTest, FoodBoundForStorageIsDeliveredBeforeACrateIsFetched) {
		const EntityID container = ruledStorageContainer(
			{30.0F, 0.0F}, {StorageRule{.defName = "Berry", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium}}
		);
		const EntityID colonist = createColonist({0.0F, 0.0F});
		makePile({1.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId("Berry"), 4);
		remember(colonist, {1.0F, 0.0F}, "Berry", assets::CapabilityType::Carryable);
		ASSERT_TRUE(runStill([&] { return running(colonist, "haul_from_pile"); }));
		act(colonist, {1.0F, 0.0F});
		ASSERT_EQ(taskCargo(*getTask(colonist)), 4U);
		ecs::setPosition(*world, colonist, fromLanding(25.0F, 0.0F));
		crateAt({-25.0F, 0.0F}, {-25.0F, 4.0F});
		decide(colonist);
		EXPECT_EQ(taskCargo(*getTask(colonist)), 4U);
		EXPECT_FALSE(running(colonist, "place_packaged"));
		EXPECT_TRUE(runUntil([&] { return running(colonist, "place_packaged"); }, 600));
		EXPECT_EQ(stored(container, "Berry"), 4U);
	}

	// So are goods he put aside for a drink on the way: they go in before the crate beside the water. An armful he drinks
	// after, unless he is dying of thirst, when he sets it down and it is his no longer.
	TEST_F(InstallFirstTest, GoodsPutAsideForADrinkAreDeliveredBeforeACrateIsFetched) {
		for (const auto& [item, thirst] : {std::pair{"Berry", 5.0F}, std::pair{"Wood", 15.0F}}) {
			SCOPED_TRACE(item);
			const bool drinksFirst = thirst < 10.0F;
			startOver();
			const EntityID container = ruledStorageContainer(
				{30.0F, 0.0F}, {StorageRule{.defName = item, .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium}}
			);
			const EntityID colonist = createColonist({0.0F, 0.0F});
			makePile({1.0F, 0.0F}, assets::AssetRegistry::Get().getDefNameId(item), 4);
			remember(colonist, {1.0F, 0.0F}, item, assets::CapabilityType::Carryable);
			ASSERT_TRUE(runStill([&] { return running(colonist, "haul_from_pile"); }));
			act(colonist, {1.0F, 0.0F});
			ASSERT_EQ(taskCargo(*getTask(colonist)), 4U);
			remember(colonist, {3.0F, 5.0F}, "Crate", assets::CapabilityType::Drinkable);
			world->getComponent<NeedsComponent>(colonist)->get("thirst").value = thirst;
			decide(colonist);
			ASSERT_EQ(running(colonist, "common/drink_at_water"), drinksFirst);
			crateAt({3.0F, 4.0F}, {4.0F, 4.0F});
			EXPECT_TRUE(runUntil([&] { return running(colonist, "place_packaged"); }, 6000));
			EXPECT_GT(world->getComponent<NeedsComponent>(colonist)->get("thirst").value, 50.0F);
			EXPECT_EQ(stored(container, item), 4U);
		}
	}

	TEST_F(InstallFirstTest, GoodsInHandGoToTheirSiteBeforeACrateIsFetched) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		constructionSite({30.0F, 0.0F}, "Stick", 2);
		addItem(*world->getComponent<Inventory>(colonist), "Stick", 2);
		crateAt({2.0F, 0.0F}, {2.0F, 4.0F});
		decide(colonist);
		EXPECT_TRUE(running(colonist, "carry_in"));
	}

	TEST_F(InstallFirstTest, OneInstallsWhileTheOtherBuilds) {
		const EntityID ann = createColonist({0.0F, 0.0F});
		const EntityID bo = createColonist({0.0F, 1.0F});
		buildSite({1.0F, 0.0F}, {{0.5F, 0.0F}, {1.5F, 0.0F}});
		crateAt({20.0F, 0.0F}, {30.0F, 4.0F});
		decideAll({ann, bo});
		EXPECT_NE(running(ann, "place_packaged"), running(bo, "place_packaged"));
		EXPECT_NE(running(ann, "build"), running(bo, "build"));
	}

	// A crate with no spot, in another's hands, or forbidden him holds nobody up.
	TEST_F(InstallFirstTest, ACrateHeCannotInstallHoldsNobodyUp) {
		const EntityID colonist = createColonist({0.0F, 0.0F});
		buildSite({1.0F, 0.0F}, {{0.5F, 0.0F}});
		world->getComponent<Packaged>(crateAt({2.0F, 0.0F}, {2.0F, 4.0F}))->targetPosition.reset();
		world->getComponent<Packaged>(crateAt({3.0F, 0.0F}, {3.0F, 4.0F}))->beingCarried = true;
		decide(colonist);
		EXPECT_TRUE(running(colonist, "build"));
		crateAt({4.0F, 0.0F}, {4.0F, 4.0F});
		set(colonist, "furniture_install", kWorkForbidden);
		decide(colonist);
		EXPECT_TRUE(running(colonist, "build"));
	}

	/// Ana, who does nothing, and Bob, who hauls what he remembers. What is let go of lies as the game lays it.
	class HaulForOwnerTest : public FetchToolTest {
	  protected:
		void SetUp() override {
			FetchToolTest::SetUp();
			layDownWhatIsLetGo();
			ana = createColonist({200.0F, 0.0F});
			world->addComponent<PlayerControlled>(ana, PlayerControlled{});
			bob = createColonist({0.0F, 0.0F});
		}

		/// Ana's axe, lying where Bob has seen it.
		EntityID herAxe(glm::vec2 position) {
			const EntityID axe = looseAxe(position, {bob});
			setOwner(*world, axe, ana);
			return axe;
		}

		/// A coat or an axe of Bob's own, lying where he has seen it.
		EntityID hisOwn(bool coat, glm::vec2 position) {
			if (coat) {
				registerItem("Coat", 1, 1.0F, 1, false, assets::ItemCategory::Clothing);
				assets::AssetDefinition definition = *assets::AssetRegistry::Get().getDefinition("Coat");
				definition.itemProperties->stackSize = 1;
				definition.garment = std::make_shared<assets::GarmentDef>();
				assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
			}
			const char* const name = coat ? "Coat" : "Axe";
			const EntityID	  pile = makePile(position, assets::AssetRegistry::Get().getDefNameId(name), 1);
			remember(bob, position, name, assets::CapabilityType::Carryable);
			const EntityID thing = world->getComponent<ResourceStack>(pile)->uniqueItem;
			setOwner(*world, thing, bob);
			return thing;
		}

		/// Whether `item` lies on the ground, where Bob has seen it from now on.
		[[nodiscard]] bool liesWhereBobSees(EntityID item) {
			const auto where = findItem(*world, item);
			if (!where.has_value() || where->place != ItemPlace::Pile) {
				return false;
			}
			const uint32_t definition = assets::AssetRegistry::Get().getDefNameId(world->getComponent<UniqueItem>(item)->defName);
			world->getComponent<Memory>(bob)->rememberWorldEntity(
				placeKeyCentre(placeKey(world->getComponent<Location>(where->holder)->point, definition)), definition,
				assets::AssetRegistry::Get().getCapabilityMask(definition)
			);
			return true;
		}

		/// A shelf everybody has seen that takes every tool and garment, `owner`'s when there is one.
		EntityID shelf(glm::vec2 position, StoragePriority priority = StoragePriority::Medium, EntityID owner = kInvalidEntity) {
			const EntityID container = ruledStorageContainer(
				position, {StorageRule{.defName = "*", .category = assets::ItemCategory::Tool, .priority = priority},
						   StorageRule{.defName = "*", .category = assets::ItemCategory::Clothing, .priority = priority}}
			);
			remember(bob, position, "StorageContainer", assets::CapabilityType::Storage);
			remember(ana, position, "StorageContainer", assets::CapabilityType::Storage);
			if (owner != kInvalidEntity) {
				giveTo(*world, container, owner);
			}
			ecs::storageChanged(*world);
			return container;
		}

		void keepOneAxe(EntityID container, StoragePriority priority = StoragePriority::Medium) {
			world->getComponent<StorageConfiguration>(container)->setRule(
				StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = priority, .minAmount = 1}
			);
			ecs::storageChanged(*world);
		}

		EntityID herAxeOn(EntityID container) {
			addItem(*world, *world->getComponent<Inventory>(container), "Axe", 1);
			const EntityID axe = axesIn(container).back();
			setOwner(*world, axe, ana);
			ecs::storageChanged(*world);
			return axe;
		}

		[[nodiscard]] EntityID holderOf(EntityID item) {
			const auto where = findItem(*world, item);
			return where.has_value() ? where->holder : kInvalidEntity;
		}

		[[nodiscard]] bool carries(EntityID colonist, EntityID item) { return holdsItem(*world->getComponent<Inventory>(colonist), item); }

		[[nodiscard]] bool arrives(EntityID item, EntityID container) {
			return runLanding([&] { return holderOf(item) == container; });
		}

		/// `colonist` goes for `item` and lifts it, and is yet to walk on.
		[[nodiscard]] bool lifts(EntityID colonist, EntityID item) {
			return runLanding([&] { return taking(colonist, item); }) && runStill([&] { return carries(colonist, item); }, 1000);
		}

		/// Somebody who does nothing else has claims on bringing an axe to `container`.
		void bringsAnAxeTo(EntityID container) {
			const EntityID other = createColonist({220.0F, 0.0F});
			world->addComponent<PlayerControlled>(other, PlayerControlled{});
			Task& task = *getTask(other);
			ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "carry_in"));
			task.claims.clear();
			task.instanceId = task.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
			ASSERT_TRUE(task.claims.push(Claim::inbound(container, axeId, 1)));
			ASSERT_TRUE(task.claims.push(Claim::inFlight(GoalTaskRegistry::Get().getGoalByDestination(container)->id, axeId, 1)));
			ai->appendClaims(other, task);
		}

		/// Ten decisions and more, in which `item` never leaves where it is.
		[[nodiscard]] bool stays(EntityID item) {
			const EntityID holder = holderOf(item);
			return !runLanding([&] { return holderOf(item) != holder; }, 1500);
		}

		EntityID ana = kInvalidEntity;
		EntityID bob = kInvalidEntity;
	};

	// Bob brings her axe in, never his to cut with: for his own tree he goes for the shared one farther off.
	TEST_F(HaulForOwnerTest, HerAxeGoesToHerBoxAndIsNeverHisToUse) {
		const EntityID box = shelf({10.0F, 0.0F}, StoragePriority::Low, ana);
		const EntityID axe = herAxe({5.0F, 0.0F});
		ASSERT_TRUE(arrives(axe, box));
		EXPECT_EQ(ownerOf(*world, axe), ana);
		const auto& places = world->getComponent<Memory>(ana)->ownToolPlaces;
		EXPECT_NE(std::ranges::find(places, axe, &Memory::OwnToolPlace::tool), places.end()) << "she knows where it was put";

		wantWood(6);
		remember(bob, {-10.0F, 0.0F}, "AxeOak", assets::CapabilityType::Harvestable);
		const EntityID shared = looseAxe({40.0F, 0.0F}, {bob});
		ASSERT_TRUE(runLanding([&] { return carried(bob, "Wood") > 0; }));
		EXPECT_EQ(axesIn(bob), std::vector{shared});
		EXPECT_EQ(holderOf(axe), box);
		EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
	}

	TEST_F(HaulForOwnerTest, WithNoBoxOfHersItGoesOnASharedShelf) {
		const EntityID axe = herAxe({5.0F, 0.0F});
		EXPECT_TRUE(stays(axe)) << "nowhere takes it";
		shelf({10.0F, 0.0F}, StoragePriority::Medium, bob);
		EXPECT_TRUE(stays(axe)) << "his own shelf takes none of hers";
		const EntityID shared = shelf({10.0F, 4.0F});
		ASSERT_TRUE(arrives(axe, shared));
		EXPECT_EQ(ownerOf(*world, axe), ana);
	}

	// Given a box, she has her axe in it, off a shelf that ranks higher and is left short of its minimum.
	TEST_F(HaulForOwnerTest, HerAxeLeavesTheSharedShelfForTheBoxSheIsGiven) {
		const EntityID shared = shelf({5.0F, 0.0F}, StoragePriority::High);
		keepOneAxe(shared, StoragePriority::High);
		const EntityID axe = herAxeOn(shared);
		EXPECT_TRUE(stays(axe));
		EXPECT_EQ(storageLevelOf(*world, assets::AssetRegistry::Get(), shared, axeId).shortage(), 0U) << "hers counts";
		const EntityID box = shelf({15.0F, 0.0F}, StoragePriority::Low, ana);
		ASSERT_TRUE(arrives(axe, box));
		EXPECT_EQ(storageLevelOf(*world, assets::AssetRegistry::Get(), shared, axeId).shortage(), 1U);
		EXPECT_TRUE(stays(axe));
	}

	TEST_F(HaulForOwnerTest, AFarLowBoxOfHersLosesToACriticalShelfBesideIt) {
		const EntityID axe = herAxe({5.0F, 0.0F});
		shelf({85.0F, 0.0F}, StoragePriority::Low, ana);
		const EntityID shared = shelf({5.0F, 2.0F}, StoragePriority::Critical);
		ASSERT_TRUE(arrives(axe, shared));
		EXPECT_TRUE(stays(axe));
	}

	// Without it he crosses the map to put away one thing nobody is waiting for.
	TEST_F(HaulForOwnerTest, HerAxeIsNotPutAwayInABoxFarFromIt) {
		const EntityID axe = herAxe({5.0F, 0.0F});
		shelf({60.0F, 0.0F}, StoragePriority::Critical, ana);
		EXPECT_TRUE(stays(axe));
		const EntityID near = shelf({54.0F, 0.0F}, StoragePriority::Low, ana);
		EXPECT_TRUE(arrives(axe, near));
	}

	TEST_F(HaulForOwnerTest, NothingMovesBetweenEquals) {
		const EntityID axe = herAxeOn(shelf({5.0F, 0.0F}, StoragePriority::Medium, ana));
		shelf({10.0F, 0.0F}, StoragePriority::Medium, ana);
		EXPECT_TRUE(stays(axe)) << "two of her boxes";
	}

	// One axe between two shelves that each want one: swapped, it would go back and forth for good.
	TEST_F(HaulForOwnerTest, HerAxeDoesNotGoBetweenTwoShortShelves) {
		const EntityID first = shelf({5.0F, 0.0F});
		const EntityID second = shelf({10.0F, 0.0F});
		keepOneAxe(first);
		keepOneAxe(second);
		const EntityID axe = herAxeOn(first);
		EXPECT_TRUE(stays(axe));
		EXPECT_EQ(storageLevelOf(*world, assets::AssetRegistry::Get(), first, axeId).shortage(), 0U);
		EXPECT_EQ(storageLevelOf(*world, assets::AssetRegistry::Get(), second, axeId).shortage(), 1U);
	}

	// Thirst takes him off it: he keeps it nowhere of his own, and it still gets there.
	TEST_F(HaulForOwnerTest, CalledAwayWithItHeDoesNotKeepIt) {
		const EntityID box = shelf({40.0F, 0.0F}, StoragePriority::Medium, ana);
		const EntityID axe = herAxe({5.0F, 0.0F});
		makeHuman(bob);
		remember(bob, {-20.0F, 0.0F}, "Crate", assets::CapabilityType::Drinkable);
		ASSERT_TRUE(runLanding([&] { return carries(bob, axe); }));
		Need& thirst = world->getComponent<NeedsComponent>(bob)->get("thirst");
		thirst.value = 5.0F;
		ASSERT_TRUE(runStill([&] { return running(bob, "common/drink_at_water"); }, 600));
		update();
		update();
		EXPECT_FALSE(carries(bob, axe));
		EXPECT_EQ(findItem(*world, axe)->place, ItemPlace::Pile);
		const PlaceKey lies = placeKey(world->getComponent<Location>(holderOf(axe))->point, axeId);
		world->getComponent<Memory>(bob)->rememberWorldEntity(
			placeKeyCentre(lies), axeId, assets::AssetRegistry::Get().getCapabilityMask(axeId)
		);
		ASSERT_TRUE(runLanding([&] {
			thirst.value = std::max(thirst.value, 5.0F);
			return holderOf(axe) == box;
		}));
		EXPECT_EQ(ownerOf(*world, axe), ana);
	}

	// Nobody takes a thing from her, out of her pack, or from under her as she changes or goes for it.
	TEST_F(HaulForOwnerTest, WhatSheHasOrIsAfterIsLeftAlone) {
		const EntityID box = shelf({10.0F, 0.0F}, StoragePriority::Critical, ana);
		beltAxeOf(ana, ana);
		const EntityID worn = axesIn(ana).front();
		EXPECT_TRUE(stays(worn));
		const auto [pack, packed] = axeInLaidByPack(ana, {5.0F, 0.0F});
		EXPECT_TRUE(stays(packed));

		const EntityID axe = herAxe({5.0F, 3.0F});
		world->addComponent<ClothesChange>(ana).steps = {{.kind = ClothesStep::Kind::TakeBack, .item = axe}};
		EXPECT_TRUE(stays(axe)) << "set down for a moment";
		world->removeComponent<ClothesChange>(ana);

		Task& task = *getTask(ana);
		ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "carry_in"));
		task.claims.clear();
		task.instanceId = task.claimSeq = GoalTaskRegistry::Get().allocateClaimSeq();
		ASSERT_TRUE(task.claims.push(Claim::use(axe)));
		ai->appendClaims(ana, task);
		EXPECT_TRUE(stays(axe)) << "she is on her way to it";
		task.clear();
		ai->appendClaims(ana, task);
		EXPECT_TRUE(arrives(axe, box));
	}

	// She fells with it again: she takes it out of the box, past a shared one.
	TEST_F(HaulForOwnerTest, SheFindsItWhereItWasPut) {
		const EntityID box = shelf({10.0F, 0.0F}, StoragePriority::Medium, ana);
		const EntityID axe = herAxe({5.0F, 0.0F});
		ASSERT_TRUE(arrives(axe, box));
		looseAxe({190.0F, 0.0F}, {ana});
		set(bob, "hauling", kWorkForbidden);
		set(ana, "stock_tools", kWorkForbidden);
		wantWood(6);
		remember(ana, {150.0F, 0.0F}, "AxeOak", assets::CapabilityType::Harvestable);
		world->removeComponent<PlayerControlled>(ana);
		ASSERT_TRUE(runLanding([&] { return carried(ana, "Wood") > 0; }));
		EXPECT_EQ(axesIn(ana), std::vector{axe});
	}

	// Given on while he carries it: to another it goes to theirs, to him it is his, and shared it goes with the shared things.
	TEST_F(HaulForOwnerTest, GivenAwayOnTheWayItGoesWhereItNowBelongs) {
		enum class To : uint8_t { Cyd, Bob, Everybody };
		for (const To to : {To::Cyd, To::Bob, To::Everybody}) {
			SCOPED_TRACE(static_cast<int>(to));
			startOver();
			const EntityID hers = shelf({40.0F, 0.0F}, StoragePriority::Medium, ana);
			const EntityID cyd = createColonist({200.0F, 5.0F});
			world->addComponent<PlayerControlled>(cyd, PlayerControlled{});
			const EntityID his = shelf({40.0F, 10.0F}, StoragePriority::Medium, cyd);
			const EntityID shared = shelf({40.0F, -10.0F});
			const EntityID axe = herAxe({5.0F, 0.0F});
			ASSERT_TRUE(runLanding([&] { return carries(bob, axe); }));
			ASSERT_FALSE(holderOf(axe) == hers);
			const EntityID owner = to == To::Cyd ? cyd : to == To::Bob ? bob : kInvalidEntity;
			giveTo(*world, axe, owner);
			if (to == To::Bob) {
				EXPECT_TRUE(stays(axe));
				EXPECT_TRUE(carries(bob, axe));
			} else {
				EXPECT_TRUE(arrives(axe, to == To::Cyd ? his : shared));
			}
			EXPECT_EQ(ownerOf(*world, axe), owner);
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}
	}

	TEST_F(HaulForOwnerTest, SheDiesWhileHeCarriesIt) {
		followDestroyedHoldersAndOwners(*world);
		world->addComponent<Colonist>(ana);
		const EntityID box = shelf({40.0F, 0.0F}, StoragePriority::Medium, ana);
		const EntityID axe = herAxe({5.0F, 0.0F});
		ASSERT_TRUE(runLanding([&] { return carries(bob, axe); }));
		world->destroyEntity(ana);
		EXPECT_TRUE(arrives(axe, box)) << "both are shared now";
		EXPECT_EQ(ownerOf(*world, axe), kInvalidEntity);
	}

	// Asleep where he stands, a hauler keeps nothing of hers through the night.
	TEST_F(HaulForOwnerTest, FallingAsleepWithItHePutsItDown) {
		shelf({40.0F, 0.0F}, StoragePriority::Medium, ana);
		const EntityID axe = herAxe({5.0F, 0.0F});
		ASSERT_TRUE(runLanding([&] { return carries(bob, axe); }));
		sendToSleep(bob);
		EXPECT_FALSE(carries(bob, axe));
		ASSERT_TRUE(findItem(*world, axe).has_value());
		EXPECT_EQ(findItem(*world, axe)->place, ItemPlace::Pile);
	}

	// What he hauls for himself is no more his to keep than another's: whatever takes him off it, it goes down there, and in once
	// he is back at it.
	TEST_F(HaulForOwnerTest, CalledAwayWithHisOwnHeSetsItDownToo) {
		enum class By : uint8_t { Thirst, Sleep, Player };
		for (const By by : {By::Thirst, By::Sleep, By::Player}) {
			for (const bool coat : {false, true}) {
				SCOPED_TRACE(static_cast<int>(by));
				SCOPED_TRACE(coat ? "his coat" : "his axe");
				startOver();
				const EntityID box = shelf({40.0F, 0.0F}, StoragePriority::Medium, bob);
				const EntityID thing = hisOwn(coat, {5.0F, 0.0F});
				if (by == By::Thirst) {
					makeHuman(bob);
					remember(bob, {-20.0F, 0.0F}, "Crate", assets::CapabilityType::Drinkable);
				}
				ASSERT_TRUE(lifts(bob, thing));
				Need& thirst = world->getComponent<NeedsComponent>(bob)->get("thirst");
				switch (by) {
					case By::Thirst:
						thirst.value = 5.0F;
						ASSERT_TRUE(runStill([&] { return running(bob, "common/drink_at_water"); }, 600));
						break;
					case By::Sleep: sendToSleep(bob); break;
					case By::Player:
						ai->enterControl(bob);
						ASSERT_TRUE(ai->issuePlayerMoveOrder(bob, kLanding + glm::vec2(-10.0F, 0.0F)).has_value());
						break;
				}
				update();
				EXPECT_FALSE(carries(bob, thing));
				const bool lies = liesWhereBobSees(thing);
				EXPECT_TRUE(lies);
				if (!lies) {
					continue;
				}
				EXPECT_EQ(ownerOf(*world, thing), bob);
				if (by == By::Player) {
					ai->releaseControl(bob);
				} else if (by == By::Sleep) {
					world->getComponent<NeedsComponent>(bob)->get("energy").value = 100.0F;
					world->getComponent<Action>(bob)->clear();
					getTask(bob)->clear();
				}
				EXPECT_TRUE(runLanding([&] {
					thirst.value = std::max(thirst.value, 5.0F);
					return holderOf(thing) == box;
				}));
				EXPECT_EQ(ownerOf(*world, thing), bob);
				EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
			}
		}
	}

	// Work that outranks the haul takes an axe: the one he hauls stays with him for it, unless he has another of his own.
	TEST_F(HaulForOwnerTest, TheAxeHisWorkTakesStaysWithHim) {
		for (const bool hasAnother : {false, true}) {
			SCOPED_TRACE(hasAnother);
			startOver();
			remember(bob, {60.0F, 0.0F}, "AxeOak", assets::CapabilityType::Harvestable);
			shelf({0.0F, 40.0F}, StoragePriority::Medium, bob);
			const EntityID hauled = hisOwn(false, {5.0F, 0.0F});
			if (hasAnother) {
				beltAxeOf(bob, bob);
			}
			ASSERT_TRUE(lifts(bob, hauled));
			makeStation({3.0F, 0.0F}, {{"Wood", 4}}, 1);
			ASSERT_TRUE(runStill([&] { return running(bob, "cut_and_carry_in"); }));
			update();
			EXPECT_EQ(carries(bob, hauled), !hasAnother);
			EXPECT_EQ(liesWhereBobSees(hauled), hasAnother);
			EXPECT_EQ(axesOn(bob), 1U);
		}
	}

	// Shared on the way, the axe he hauls is no tool of his to keep: he sets it down and goes for his own, a walk away.
	TEST_F(HaulForOwnerTest, AnAxeSharedOnTheWayIsNotKeptForHisWork) {
		remember(bob, {60.0F, 0.0F}, "AxeOak", assets::CapabilityType::Harvestable);
		shelf({0.0F, 40.0F});
		const EntityID hauled = herAxe({5.0F, 0.0F});
		ASSERT_TRUE(lifts(bob, hauled));
		const EntityID his = hisOwn(false, {30.0F, 0.0F});
		setOwner(*world, hauled, kInvalidEntity);
		makeStation({3.0F, 0.0F}, {{"Wood", 4}}, 1);
		ASSERT_TRUE(runStill([&] { return getTask(bob)->chain.goal.uniqueItem != hauled; }));
		update();
		EXPECT_FALSE(carries(bob, hauled));
		ASSERT_TRUE(runLanding([&] { return carried(bob, "Wood") > 0; }));
		EXPECT_EQ(axesIn(bob), std::vector{his});
		EXPECT_EQ(ownerOf(*world, hauled), kInvalidEntity);
	}

	// Given what he hauls and called away in the same pause, he keeps it.
	TEST_F(HaulForOwnerTest, GivenItAsHeIsCalledAwayHeKeepsIt) {
		shelf({40.0F, 0.0F}, StoragePriority::Medium, ana);
		const EntityID axe = herAxe({5.0F, 0.0F});
		ASSERT_TRUE(lifts(bob, axe));
		giveTo(*world, axe, bob);
		ai->enterControl(bob);
		update();
		update();
		EXPECT_TRUE(carries(bob, axe));
		EXPECT_EQ(ownerOf(*world, axe), bob);
	}

	// Only what the colony is short of is a refill: her own box asks nothing of it.
	TEST_F(HaulForOwnerTest, TheMinimumOfHerOwnBoxIsNoRefill) {
		for (const bool hers : {true, false}) {
			SCOPED_TRACE(hers);
			startOver();
			keepOneAxe(shelf({40.0F, 0.0F}, StoragePriority::Medium, hers ? ana : kInvalidEntity));
			const EntityID axe = herAxe({5.0F, 0.0F});
			ASSERT_TRUE(runLanding([&] { return carries(bob, axe); }));
			EXPECT_EQ(getTask(bob)->chain.goal.refills, !hers);
		}
	}

	// The last place on a shelf is spoken for by whichever is on its way there, hers or a shared one, by its slots or by the
	// most it holds.
	TEST_F(HaulForOwnerTest, WhatIsComingByItsIdAndByNameShareTheRoom) {
		for (const bool hersFirst : {true, false}) {
			for (const bool byRule : {true, false}) {
				SCOPED_TRACE(hersFirst ? "hers first" : "shared first");
				SCOPED_TRACE(byRule ? "the most it holds" : "its slots");
				startOver();
				const EntityID container = shelf({40.0F, 0.0F});
				if (byRule) {
					world->getComponent<StorageConfiguration>(container)->setRule(
						StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = StoragePriority::Medium, .maxAmount = 1}
					);
				} else {
					world->getComponent<Inventory>(container)->maxCapacity = 1;
				}
				const auto lay = [&](bool hers) { return hers ? herAxe({5.0F, 0.0F}) : looseAxe({5.0F, 3.0F}, {bob}); };
				const EntityID first = lay(hersFirst);
				ASSERT_TRUE(runLanding([&] { return carries(bob, first); }));
				const uint64_t root = GoalTaskRegistry::Get().getGoalByDestination(container)->id;
				EXPECT_EQ(ai->claimIndex().inFlight(root, axeId, {}), 1U);
				EXPECT_EQ(ai->claimIndex().inboundItems(container, axeId, {}), 1U);

				const EntityID cyd = createColonist({0.0F, 5.0F});
				remember(cyd, {5.0F, 0.0F}, "Axe", assets::CapabilityType::Carryable);
				remember(cyd, {5.0F, 3.0F}, "Axe", assets::CapabilityType::Carryable);
				const EntityID second = lay(!hersFirst);
				EXPECT_FALSE(runStill([&] { return getTask(cyd)->chain.entryKind == ChainEntryKind::Work; }, 400));
				EXPECT_TRUE(arrives(first, container));
				EXPECT_TRUE(stays(second));
			}
		}
	}

	// On her way to her axe she holds it by its id, and that alone keeps the haulers off it.
	TEST_F(HaulForOwnerTest, HerOwnWalkToItKeepsHaulersOff) {
		shelf({10.0F, 0.0F}, StoragePriority::Critical, ana);
		const EntityID axe = looseAxe({5.0F, 0.0F}, {ana});
		setOwner(*world, axe, ana);
		set(ana, "stock_tools", kWorkForbidden);
		wantWood(6);
		remember(ana, {150.0F, 0.0F}, "AxeOak", assets::CapabilityType::Harvestable);
		world->removeComponent<PlayerControlled>(ana);
		ASSERT_TRUE(runStill([&] { return fetching(ana); }, 400));
		remember(bob, {5.0F, 0.0F}, "Axe", assets::CapabilityType::Carryable);
		EXPECT_FALSE(runStill([&] { return getTask(bob)->chain.goal.uniqueItem == axe; }, 1000));
		EXPECT_TRUE(fetching(ana));
		ASSERT_TRUE(runLanding([&] { return carries(ana, axe); }));
	}

	// Hers alone is left to haul, and the table says so: open while it lies there and on its way in, once.
	TEST_F(HaulForOwnerTest, TheWorkTableCountsIt) {
		shelf({40.0F, 0.0F}, StoragePriority::Medium, ana);
		const auto open = [&] {
			return countOpenWork(*world, ecs::testing::shippedEntries()).open[rowNamed("stock_tools").index];
		};
		const EntityID axe = looseAxe({5.0F, 0.0F}, {});
		setOwner(*world, axe, ana);
		EXPECT_FALSE(runLanding([&] { return carries(bob, axe); }, 200));
		EXPECT_EQ(open(), 1U) << "she knows where it is";
		remember(bob, {5.0F, 0.0F}, "Axe", assets::CapabilityType::Carryable);
		ASSERT_TRUE(lifts(bob, axe));
		EXPECT_EQ(open(), 1U);
		runStill([] { return false; }, 100);
		EXPECT_EQ(open(), 1U) << "off the list of what lies about, and still on its way";
		ASSERT_TRUE(runLanding([&] { return !carries(bob, axe); }));
		EXPECT_EQ(open(), 0U);
	}

	TEST_F(HaulForOwnerTest, TheWorkTableSaysWhyNobodyHaulsIt) {
		shelf({40.0F, 0.0F}, StoragePriority::Medium, ana);
		const auto stall = [&] {
			const OpenWorkCount count = countOpenWork(*world, ecs::testing::shippedEntries());
			return WorkStalls(*world, ecs::testing::shippedEntries(), count).of(rowNamed("stock_tools")).stall;
		};
		set(ana, "hauling", kWorkForbidden);
		set(bob, "hauling", kWorkForbidden);
		herAxe({5.0F, 0.0F});
		runStill([] { return false; }, 100);
		EXPECT_EQ(stall(), WorkStall::NobodyAllowed);
		const EntityID cyd = createColonist({0.0F, 5.0F});
		busy(cyd);
		EXPECT_EQ(stall(), WorkStall::Unseen);
		remember(cyd, {5.0F, 0.0F}, "Axe", assets::CapabilityType::Carryable);
		EXPECT_NE(stall(), WorkStall::Unseen);
		EXPECT_NE(stall(), WorkStall::None);
	}

	// The best shelf has one place, and another axe is on its way to it: hers is counted toward the next, where he would take it.
	TEST_F(HaulForOwnerTest, TheWorkTableCountsItTowardTheShelfThatStillTakesIt) {
		const EntityID best = shelf({30.0F, 0.0F}, StoragePriority::High);
		world->getComponent<StorageConfiguration>(best)->setRule(
			StorageRule{.defName = "Axe", .category = assets::ItemCategory::Tool, .priority = StoragePriority::High, .maxAmount = 1}
		);
		const EntityID next = shelf({40.0F, 0.0F});
		world->addComponent<PlayerControlled>(bob, PlayerControlled{});
		herAxe({5.0F, 0.0F});
		runStill([] { return false; }, 100);
		const auto goesTo = [&] {
			const OpenWorkCount count = countOpenWork(*world, ecs::testing::shippedEntries());
			const auto			piece = std::ranges::find_if(count.work, [](const OpenWork& each) { return !each.ownedPlaces.empty(); });
			return piece != count.work.end() ? GoalTaskRegistry::Get().getGoal(piece->rootGoalId)->destinationEntity : kInvalidEntity;
		};
		EXPECT_EQ(goesTo(), best);
		bringsAnAxeTo(best);
		EXPECT_EQ(goesTo(), next);
	}

	// A thing already where nothing better takes it is weighed against no container; it is again once one does.
	TEST_F(HaulForOwnerTest, AThingInItsBestShelfIsNotWeighed) {
		const auto weighed = [&] {
			runStill([] { return false; }, 100);
			return world->getSystem<StorageGoalSystem>().getThingsWeighed();
		};
		world->addComponent<PlayerControlled>(bob, PlayerControlled{});
		const EntityID shared = shelf({30.0F, 0.0F});
		const EntityID axe = herAxeOn(shared);
		EXPECT_EQ(weighed(), 0U);
		shelf({32.0F, 0.0F}, StoragePriority::Low);
		EXPECT_EQ(weighed(), 0U);
		const EntityID better = shelf({40.0F, 0.0F}, StoragePriority::High);
		EXPECT_EQ(weighed(), 1U);
		world->destroyEntity(better);
		EXPECT_EQ(weighed(), 0U);
		const EntityID lowShort = shelf({42.0F, 0.0F}, StoragePriority::Low);
		world->getComponent<StorageConfiguration>(lowShort)->rules.front().minAmount = 1;
		EXPECT_EQ(weighed(), 1U) << "one short of its minimum takes from any level";
		world->destroyEntity(lowShort);
		shelf({44.0F, 0.0F}, StoragePriority::Low, ana);
		EXPECT_EQ(weighed(), 1U);
		EXPECT_EQ(holderOf(axe), shared);
	}

	/// Over ground where a way to a container can be known to fail.
	class HaulForOwnerOnRealGroundTest : public HaulForOwnerTest {
	  protected:
		void SetUp() override {
			HaulForOwnerTest::SetUp();
			nav = &world->registerSystem<NavigationSystem>();
			nav->setGround(ecs::testing::openLand());
			nav->setPlacementData(&emptyPlacement.executor);
			ai->setNavigationSystem(nav);
			nav->finishPendingBuilds();
		}

		/// A shelf that asks for axes, so it may take one out of a shared shelf of a lower level.
		EntityID axeRack(glm::vec2 position, StoragePriority priority) {
			const EntityID container = axeShelf(position, 0, 0, bob);
			world->getComponent<StorageConfiguration>(container)->rules.front().priority = priority;
			ecs::storageChanged(*world);
			return container;
		}

		void noWayTo(EntityID colonist, EntityID container) {
			world->getComponent<SourceReachMemo>(colonist)->recordVerdict(
				verdictKeyOf(EntityKey{container}, world->getComponent<Location>(container)->point),
				{.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = world->getComponent<Memory>(colonist)->beliefVersion}, 0
			);
		}

		EmptyPlacement	  emptyPlacement;
		NavigationSystem* nav = nullptr;
	};

	// Bob knows no way to the best shelf, so hers goes on the next one and stays there. Cyd, who can get there, takes it up to the
	// best, and Bob never brings it back.
	TEST_F(HaulForOwnerOnRealGroundTest, WithNoWayToTheBestItGoesToTheNextAndOnlyEverUp) {
		for (const bool onceHeHasIt : {false, true}) {
			SCOPED_TRACE(onceHeHasIt);
			startOver();
			const EntityID best = axeRack({30.0F, 0.0F}, StoragePriority::High);
			const EntityID next = axeRack({40.0F, 0.0F}, StoragePriority::Medium);
			const EntityID axe = herAxe({5.0F, 0.0F});
			if (onceHeHasIt) {
				ASSERT_TRUE(lifts(bob, axe));
				ASSERT_EQ(getTask(bob)->chain.destination.entity(), best);
				ASSERT_TRUE(runStill([&] { return getTask(bob)->navState == NavState::Traveling; }));
				noWayTo(bob, best);
				getTask(bob)->navState = NavState::CantFindWayTo;
				const uint64_t root = GoalTaskRegistry::Get().getGoalByDestination(next)->id;
				ASSERT_TRUE(runStill([&] { return getTask(bob)->chain.destination.entity() == next; }, 1));
				EXPECT_TRUE(carries(bob, axe));
				EXPECT_EQ(ai->claimIndex().inboundItems(next, axeId, {}), 1U);
				EXPECT_EQ(ai->claimIndex().inboundItems(best, axeId, {}), 0U);
				EXPECT_EQ(ai->claimIndex().inFlight(root, axeId, {}), 1U);
			}
			const auto without = [&](auto done, int frames) {
				return runLanding(
					[&] {
						noWayTo(bob, best);
						return done();
					},
					frames
				);
			};
			ASSERT_TRUE(without([&] { return holderOf(axe) == next; }, 3000));
			EXPECT_FALSE(without([&] { return holderOf(axe) != next; }, 600));
			createColonist({0.0F, 5.0F});
			ASSERT_TRUE(without([&] { return holderOf(axe) == best; }, 3000));
			EXPECT_FALSE(without([&] { return holderOf(axe) != best; }, 600));
		}
	}

	// Turned from the best on the way, he goes by what others are bringing, as when he set out: not to the shelf whose last
	// place, or whose shortage, somebody else is about to fill.
	TEST_F(HaulForOwnerOnRealGroundTest, TurnedAwayHePassesOverWhatAnotherWillFill) {
		for (const bool byRoom : {true, false}) {
			SCOPED_TRACE(byRoom);
			startOver();
			const EntityID best = axeRack({30.0F, 0.0F}, StoragePriority::High);
			const EntityID spokenFor = axeRack({40.0F, 0.0F}, byRoom ? StoragePriority::Medium : StoragePriority::Low);
			const EntityID left = axeRack({50.0F, 0.0F}, byRoom ? StoragePriority::Low : StoragePriority::Medium);
			StorageRule&   rule = world->getComponent<StorageConfiguration>(spokenFor)->rules.front();
			(byRoom ? rule.maxAmount : rule.minAmount) = 1;
			ASSERT_TRUE(runStill([&] { return GoalTaskRegistry::Get().getGoalByDestination(spokenFor) != nullptr; }));
			bringsAnAxeTo(spokenFor);
			const EntityID axe = herAxe({5.0F, 0.0F});
			ASSERT_TRUE(lifts(bob, axe));
			ASSERT_EQ(getTask(bob)->chain.destination.entity(), best);
			ASSERT_TRUE(runStill([&] { return getTask(bob)->navState == NavState::Traveling; }));
			noWayTo(bob, best);
			getTask(bob)->navState = NavState::CantFindWayTo;
			ASSERT_TRUE(runStill([&] { return getTask(bob)->chain.destination.entity() != best; }, 1));
			EXPECT_EQ(getTask(bob)->chain.destination.entity(), left);
			EXPECT_FALSE(getTask(bob)->chain.goal.refills);
		}
	}

	// Bob knows no way to the best shelf and could bring it to the next, so the table doesn't call it out of reach.
	TEST_F(HaulForOwnerOnRealGroundTest, TheWorkTableAsksForAWayToAnyShelfThatTakesIt) {
		const EntityID best = axeRack({30.0F, 0.0F}, StoragePriority::High);
		const EntityID next = axeRack({40.0F, 0.0F}, StoragePriority::Medium);
		set(ana, "hauling", kWorkForbidden);
		world->addComponent<PlayerControlled>(bob, PlayerControlled{});
		herAxe({5.0F, 0.0F});
		runStill([] { return false; }, 100);
		const auto stall = [&] {
			const OpenWorkCount count = countOpenWork(*world, ecs::testing::shippedEntries());
			return WorkStalls(*world, ecs::testing::shippedEntries(), count).of(rowNamed("stock_tools")).stall;
		};
		noWayTo(bob, best);
		EXPECT_EQ(stall(), WorkStall::EveryoneBusy);
		noWayTo(bob, next);
		EXPECT_EQ(stall(), WorkStall::Unreachable);
	}

	// A shelf that is gone, or stands elsewhere, is forgotten; one that is still there isn't.
	TEST_F(HaulForOwnerOnRealGroundTest, OnlyAShelfStillThereHasAWayToProve) {
		const EntityID gone = shelf({30.0F, 0.0F});
		const EntityID moved = shelf({40.0F, 0.0F});
		const EntityID stays = shelf({50.0F, 0.0F});
		auto&		   ways = world->getComponent<SourceReachMemo>(bob)->waysToProve;
		for (const EntityID each : {gone, moved, stays}) {
			const world::WorldPoint at = world->getComponent<Location>(each)->point;
			ways.push_back({.target = verdictKeyOf(EntityKey{each}, at), .container = each, .at = at});
		}
		world->destroyEntity(gone);
		ecs::setPosition(*world, moved, kLanding + glm::vec2(40.0F, 10.0F));
		runStill([] { return false; }, 100);
		const auto& left = world->getComponent<SourceReachMemo>(bob)->waysToProve;
		ASSERT_EQ(left.size(), 1U);
		EXPECT_EQ(left.front().container, stays);
	}

	// Nobody can stand at the best shelf: it is passed over before he sets out and as he comes.
	TEST_F(HaulForOwnerOnRealGroundTest, AShelfNobodyCanStandAtTakesNothingOfHers) {
		for (const bool onceHeHasIt : {false, true}) {
			SCOPED_TRACE(onceHeHasIt);
			startOver();
			assets::AssetDefinition cramped;
			cramped.defName = "Cramped";
			cramped.assetType = assets::AssetType::Parts;
			cramped.capabilities.storage = assets::StorageCapability{};
			assets::PartsAsset parts{.bodyTopMeters = 0.6F};
			parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.6F, 0.3F}, {0.6F, 0.3F}, {0.6F, 1.1F}, {-0.6F, 1.1F}}}}});
			cramped.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
			cramped.partsColliders.push_back(
				{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.6F, -0.3F}, {0.6F, -0.3F}, {0.6F, 0.3F}, {-0.6F, 0.3F}}}
			);
			assets::AssetRegistry::Get().registerTestDefinition(std::move(cramped));
			auto&		   placed = world->registerSystem<PlacedItemSystem>();
			const EntityID best = axeRack({30.0F, 0.0F}, StoragePriority::High);
			world->addComponent<Appearance>(best, Appearance{"Cramped"});
			world->addComponent<Rotation>(best, Rotation{0.0F});
			const EntityID next = axeRack({40.0F, 0.0F}, StoragePriority::Medium);
			ASSERT_TRUE(runLanding([&] {
				nav->finishPendingBuilds();
				return placed.items().find(best) != nullptr;
			}));
			const auto block = [&] { placed.items().setUse(best, false, UseState::Blocked, {}, false); };
			if (!onceHeHasIt) {
				block();
			}
			const EntityID axe = herAxe({5.0F, 0.0F});
			ASSERT_TRUE(lifts(bob, axe));
			block();
			ASSERT_TRUE(nowhereToStand(*world, best));
			ASSERT_TRUE(runStill([&] { return getTask(bob)->chain.destination.entity() == next; }, 2));
			EXPECT_TRUE(carries(bob, axe));
			EXPECT_TRUE(arrives(axe, next));
		}
	}

	/// Walls about (20, 0), which Bob has seen and knows of no way through until he asks for a route.
	class HaulToAWalledInBoxTest : public HaulForOwnerOnRealGroundTest {
	  protected:
		static constexpr glm::vec2 kBox{20.0F, 0.0F};

		void SetUp() override {
			HaulForOwnerOnRealGroundTest::SetUp();
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			walls = std::make_unique<construction::ConstructionWorld>();
			nav->setConstructionWorld(walls.get());
			world->registerSystem<MovementSystem>();
			world->registerSystem<PhysicsSystem>();
			west = wallIn(*walls, {18000, -2000}, {22000, 2000}, bob);
			nav->finishPendingBuilds();
			ASSERT_TRUE(nav->hasMesh());
			wallsUp = 0;
			epochMoves = 0;
			lifted = 0;
			held = false;
		}

		void TearDown() override {
			nav->setConstructionWorld(nullptr);
			assets::ConstructionRegistry::Get().clear();
			HaulForOwnerOnRealGroundTest::TearDown();
		}

		/// Until `done`, counting how often Bob lifts `item`, with walls going up elsewhere, so that every verdict lapses, or not.
		template <typename Done> void runTicks(int ticks, bool wallsGoUp, EntityID item, Done done) {
			for (int tick = 0; tick < ticks && !done(); ++tick) {
				if (wallsGoUp && tick % 20 == 0) {
					const std::int64_t east = -30000 - 1000 * wallsUp++;
					const auto		   wall = walls->commitSegment(
						construction::test::landingFrame(), {east, 20000}, {east, 22000}, "Wood", "Standard", construction::kInvalidFoundation,
						walls->version()
					);
					ASSERT_TRUE(wall.ok());
					walls->setSegmentState(wall.createdSegments.front(), construction::FoundationState::Built);
				}
				const std::uint64_t epoch = nav->connectivityEpoch();
				world->update(0.1F);
				epochMoves += nav->connectivityEpoch() != epoch ? 1 : 0;
				const bool holds = carries(bob, item);
				lifted += holds && !held ? 1 : 0;
				held = holds;
			}
		}

		void openADoor() {
			const auto door = walls->addOpening(west.front(), 0.5F, "Door", "Wood", "Regular");
			ASSERT_TRUE(walls->setOpeningState(door, construction::FoundationState::Built));
			world->getComponent<Memory>(bob)->rememberOpening(static_cast<std::uint64_t>(door));
		}

		std::unique_ptr<construction::ConstructionWorld> walls;
		std::vector<construction::SegmentId>			 west;
		std::int64_t									 wallsUp = 0;
		int												 epochMoves = 0;
		int												 lifted = 0;
		bool											 held = false;
	};

	// Her axe is on a shared shelf. He finds out once that there is no way to her box, puts it back, and brings it when a door
	// opens.
	TEST_F(HaulToAWalledInBoxTest, OffASharedShelfItIsTriedOnce) {
		const EntityID box = shelf(kBox, StoragePriority::Medium, ana);
		const EntityID shared = shelf({10.0F, 6.0F});
		const EntityID axe = herAxeOn(shared);
		ASSERT_NO_FATAL_FAILURE(runTicks(6000, true, axe, [] { return false; }));
		EXPECT_GT(epochMoves, 20);
		EXPECT_EQ(lifted, 1) << "he knows of no wall in the way until he asks for a route";
		EXPECT_EQ(holderOf(axe), shared);

		ASSERT_NO_FATAL_FAILURE(openADoor());
		ASSERT_NO_FATAL_FAILURE(runTicks(2000, false, axe, [&] { return holderOf(axe) == box; }));
		EXPECT_EQ(holderOf(axe), box);
	}

	// It is his own box and his own thing: one trip takes it on to the shared shelf, or it lies where he had to stop until there is
	// a way. He never keeps it.
	TEST_F(HaulToAWalledInBoxTest, HisOwnGoesToTheSharedShelfOrLiesThere) {
		for (const bool coat : {false, true}) {
			for (const bool sharedOpen : {true, false}) {
				SCOPED_TRACE(coat ? "his coat" : "his axe");
				SCOPED_TRACE(sharedOpen ? "a shared shelf" : "no other shelf");
				startOver();
				const EntityID box = shelf(kBox, StoragePriority::Medium, bob);
				const EntityID shared = sharedOpen ? shelf({10.0F, 6.0F}) : kInvalidEntity;
				const EntityID thing = hisOwn(coat, {5.0F, 0.0F});
				ASSERT_NO_FATAL_FAILURE(runTicks(2000, false, thing, [&] { return lifted > 0; }));
				ASSERT_EQ(getTask(bob)->chain.destination.entity(), box) << "he sets out for his own";
				const auto settled = [&] { return sharedOpen ? holderOf(thing) == shared : liesWhereBobSees(thing); };
				ASSERT_NO_FATAL_FAILURE(runTicks(2000, false, thing, settled));
				EXPECT_TRUE(settled());
				ASSERT_NO_FATAL_FAILURE(runTicks(3000, true, thing, [] { return false; }));
				EXPECT_TRUE(settled());
				EXPECT_EQ(lifted, 1);
				EXPECT_EQ(ownerOf(*world, thing), bob);

				ASSERT_NO_FATAL_FAILURE(openADoor());
				ASSERT_NO_FATAL_FAILURE(runTicks(2000, false, thing, [&] { return holderOf(thing) == box; }));
				EXPECT_EQ(holderOf(thing), box);
				EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
			}
		}
	}

	/// Bob, his hands, belt, and pack full of tools of his own, each of its own kind, and a tree that takes the axe at (5, 0).
	class SpareToolTest : public HaulForOwnerTest {
	  protected:
		void SetUp() override {
			HaulForOwnerTest::SetUp();
			// The drops land at the end of the frame, as the game's do.
			const auto later = [this](Goods goods, world::WorldPoint at, world::WorldPoint) { letGo.emplace_back(std::move(goods), at); };
			ai->setDropResourceCallback(later);
			actions->setDropResourceCallback(later);
			set(bob, "hauling", kWorkForbidden);
			wantWood(6);
			remember(bob, {10.0F, 0.0F}, "AxeOak", assets::CapabilityType::Harvestable);
		}

		void TearDown() override {
			for (auto& [goods, at] : std::exchange(letGo, {})) {
				spend(*world, std::move(goods));
			}
			HaulForOwnerTest::TearDown();
		}

		ItemStack toolOfHis(const std::string& name) {
			if (assets::AssetRegistry::Get().getDefinition(name) == nullptr) {
				assets::AssetDefinition definition = *assets::AssetRegistry::Get().getDefinition("Axe");
				definition.defName = name;
				definition.label = name;
				definition.toolType = name;
				assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
			}
			ItemStack stack = stackOf(*world, name);
			setOwner(*world, stack.uniqueItem, bob);
			return stack;
		}

		void fillBob() {
			Inventory& inventory = pack();
			inventory.maxCapacity = 2;
			inventory.leftHand = toolOfHis("Pickaxe");
			inventory.rightHand = toolOfHis("Hammer");
			inventory.belt[0] = toolOfHis("Saw");
			inventory.belt[1] = toolOfHis("Shovel");
			inventory.items = {toolOfHis("Trowel"), toolOfHis("Sickle")};
		}

		/// The last thing in his pack is a second pickaxe from now on.
		EntityID giveHimASpare() {
			spend(*world, pack().takeFromSlot(1, 1));
			pack().items.push_back(toolOfHis("Pickaxe"));
			return pack().items.back().uniqueItem;
		}

		Inventory& pack() { return *world->getComponent<Inventory>(bob); }

		[[nodiscard]] std::vector<EntityID> toolsOn() {
			std::vector<EntityID> tools;
			forEachHeldStack(pack(), [&](const ItemStack& stack) {
				if (stack.uniqueItem != kInvalidEntity) {
					tools.push_back(stack.uniqueItem);
				}
				return true;
			});
			return tools;
		}

		template <typename Done> bool run(Done done, int maxFrames = 3000) {
			return runLanding(
				[&] {
					for (auto& [goods, at] : std::exchange(letGo, {})) {
						const EntityID pile = world->createEntity();
						ecs::setPosition(*world, pile, at);
						world->addComponent<Appearance>(pile, Appearance{goods.defName()});
						makeLoosePile(*world, pile, at, std::move(goods));
					}
					return done();
				},
				maxFrames
			);
		}

		std::vector<std::pair<Goods, world::WorldPoint>> letGo;
	};

	// The second pickaxe makes the room for the axe, and nothing else leaves him: not one tool while each is the only one of its
	// kind. It goes on the Shelf at hand, or lies at his feet until somebody hauls it, and he never goes back for it.
	TEST_F(SpareToolTest, ASpareMakesRoomForTheToolTheWorkTakes) {
		for (const bool shelfAtHand : {false, true}) {
			SCOPED_TRACE(shelfAtHand);
			startOver();
			fillBob();
			const EntityID axe = looseAxe({5.0F, 0.0F}, {bob});
			const std::vector<EntityID> first = toolsOn();
			ASSERT_EQ(first.size(), 6U);
			EXPECT_FALSE(run([&] { return fetching(bob); }, 300));
			EXPECT_EQ(whyNotFelled(), WorkStall::NoRoom);
			EXPECT_EQ(toolsOn(), first);

			const EntityID		  spare = giveHimASpare();
			std::vector<EntityID> kept = toolsOn();
			std::erase(kept, spare);
			const EntityID atHand = shelfAtHand ? shelf({5.0F, 1.0F}) : kInvalidEntity;
			ASSERT_TRUE(run([&] { return carries(bob, axe); }));
			const auto keepsTheRest = [&] {
				return !carries(bob, spare) && carries(bob, axe) && std::ranges::all_of(kept, [&](EntityID tool) { return carries(bob, tool); });
			};
			EXPECT_TRUE(keepsTheRest());
			ASSERT_TRUE(run([&] { return lying(woodId) > 0; })) << "he fells with it";
			EXPECT_TRUE(keepsTheRest());
			EXPECT_EQ(ownerOf(*world, spare), bob);

			const EntityID lies = holderOf(spare);
			if (shelfAtHand) {
				EXPECT_EQ(lies, atHand);
			} else {
				ASSERT_TRUE(world->hasComponent<ResourceStack>(lies));
				EXPECT_TRUE(isNear(world::offset(kLanding, world->getComponent<Location>(lies)->point), glm::vec2(5.0F, 0.0F)));
			}
			EXPECT_FALSE(run([&] { return holderOf(spare) != lies; }, 1500)) << "he leaves it there";
			EXPECT_TRUE(keepsTheRest());
			if (!shelfAtHand) {
				const EntityID cyd = createColonist({0.0F, 3.0F});
				remember(cyd, {5.0F, 0.0F}, "Pickaxe", assets::CapabilityType::Carryable);
				const EntityID later = shelf({12.0F, 0.0F});
				EXPECT_TRUE(run([&] { return holderOf(spare) == later; }));
				EXPECT_FALSE(run([&] { return holderOf(spare) != later; }, 1500));
				EXPECT_EQ(ownerOf(*world, spare), bob);
			}
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}
	}

	// With a slot to spare he keeps both, a Shelf that wants them beside him or not.
	TEST_F(SpareToolTest, WithRoomForItASpareStaysOnHim) {
		shelf({5.0F, 1.0F}, StoragePriority::Critical);
		pack().items = {toolOfHis("Pickaxe"), toolOfHis("Pickaxe")};
		const std::vector<EntityID> both = toolsOn();
		const EntityID				axe = looseAxe({5.0F, 0.0F}, {bob});
		ASSERT_TRUE(run([&] { return lying(woodId) > 0; }));
		run([] { return false; }, 1500);
		EXPECT_TRUE(carries(bob, axe) && carries(bob, both[0]) && carries(bob, both[1]));
	}

} // namespace ecs::test
