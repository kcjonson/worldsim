#pragma once

// A world where colonists change their clothes through the shipped chains, for the tests of changing and of choosing.

#include "../ClothesChange.h"
#include "../ColonyClothing.h"
#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../Ownership.h"
#include "../ShippedConfig.test.h"
#include "../UniqueItems.h"
#include "../Wearing.h"
#include "../WhereItGoes.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Mood.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/PlayerOrder.h"
#include "../components/ResourceStack.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "../components/UniqueItem.h"
#include "../components/WorkPriorities.h"
#include "../components/WorkQueue.h"
#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "BuildGoalSystem.h"
#include "ChainWiring.test.h"
#include "ColonyStock.h"
#include "ConstructionSystem.h"
#include "CraftingGoalSystem.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "NeedsDecaySystem.h"
#include "ObtainableTools.h"
#include "OpenLand.test.h"
#include "PlacedNothing.test.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/MoodConfig.h>
#include <assets/PartsAsset.h>
#include <assets/RecipeRegistry.h>
#include <assets/figure/FigureDef.h>

#include "../ItemCounts.test.h"

#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ecs::test {

	class DressingTest : public ::testing::Test {
	  protected:
		static constexpr float	  kFrame = 0.016F;
		float					  playedAFrame = kFrame; // longer to hurry a long run

		void SetUp() override {
			world = std::make_unique<World>();
			GoalTaskRegistry::Get().clear();
			ASSERT_TRUE(loadShippedPriorityConfig());
			followDestroyedHoldersAndOwners(*world);
			registerGarment("Shirt", {assets::ClothingSlot::Tops});
			registerGarment("Trousers", {assets::ClothingSlot::Bottoms});
			registerGarment("Coat", {assets::ClothingSlot::Outerwear});
			registerGarment("Breastplate", {assets::ClothingSlot::Outerwear}).armour = true;
			registerGarment("Backpack", {}).onBack = true;
			registerItem("Berry", assets::ItemCategory::Food, 20);
			registerItem("Stone", assets::ItemCategory::RawMaterial, 20);
			assets::AssetDefinition box;
			box.defName = "Wardrobe";
			box.capabilities.storage = assets::StorageCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(box));

			ai = &world->registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			world->registerSystem<TimeSystem>(testPlanetClock());
			actions = &world->registerSystem<ActionSystem>(testing::shippedActions());
			world->registerSystem<BuildGoalSystem>();
			world->registerSystem<MarkSystem>();
			// The drops land at the end of the frame, as the game's do.
			const auto drop = [this](Goods goods, world::WorldPoint at, world::WorldPoint) { drops.emplace_back(std::move(goods), at); };
			ai->setDropResourceCallback(drop);
			actions->setDropResourceCallback(drop);
			actions->setLayGearByCallback(drop);
			chains = testing::WiredChains::of(
				testing::shippedEntries(), testing::shippedActions(), &testing::shippedThoughtTypes(), testing::shippedVocabulary()
			);
			ASSERT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
			testing::wireChains(*world, testing::shippedEntries(), chains);
			ada = createColonist({0.0F, 0.0F});
		}

		void TearDown() override {
			for (auto& [goods, at] : drops) {
				spend(*world, std::move(goods));
			}
			assets::MoodConfig::Get().clear();
			assets::ConstructionRegistry::Get().clear();
			assets::RecipeRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
			GoalTaskRegistry::Get().clear();
			world.reset();
		}

		/// Open ground with a navigation mesh, where a route may be known to fail.
		void meshGround() {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			nav = &world->registerSystem<NavigationSystem>();
			nav->setGround(testing::openLand());
			nav->setPlacementData(&placement.executor);
			nav->setConstructionWorld(&construction);
			ai->setNavigationSystem(nav);
			nav->finishPendingBuilds();
		}

		/// Until what `colonist` believes of the ground next changes, there is no way for them to the `defName` at `position`.
		void noWayTo(EntityID colonist, const std::string& defName, glm::vec2 position) {
			world->getComponent<SourceReachMemo>(colonist)->recordVerdict(
				placeKey(kLanding + position, assets::AssetRegistry::Get().getDefNameId(defName)),
				{.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = world->getComponent<Memory>(colonist)->beliefVersion}, 0
			);
		}

		/// "Bed", with somewhere to lie on it.
		static void registerBed() {
			assets::AssetDefinition bed;
			bed.defName = "Bed";
			bed.assetType = assets::AssetType::Parts;
			assets::PartsAsset parts;
			parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-1.0F, -0.5F}, {1.0F, -0.5F}, {1.0F, 0.5F}, {-1.0F, 0.5F}}}}});
			bed.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
			bed.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(bed));
		}
		/// One that ada knows of.
		EntityID makeBed(glm::vec2 position) {
			const EntityID bed = world->createEntity();
			setPosition(*world, bed, kLanding + position);
			world->addComponent<Rotation>(bed, Rotation{0.0F});
			world->addComponent<Appearance>(bed, Appearance{"Bed"});
			remember(ada, position, "Bed", assets::CapabilityType::Sleepable);
			return bed;
		}

		static assets::AssetDefinition& registerItem(const std::string& name, assets::ItemCategory category, uint32_t stackSize) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.label = name;
			definition.handsRequired = 1;
			definition.category = category;
			definition.capabilities.carryable = assets::CarryableCapability{5};
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = stackSize;
			definition.itemProperties->massKg = 1.0F;
			if (category == assets::ItemCategory::Food) {
				definition.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
			}
			auto& registry = assets::AssetRegistry::Get();
			registry.registerTestDefinition(std::move(definition));
			return const_cast<assets::AssetDefinition&>(*registry.getDefinition(name));
		}

		static assets::GarmentDef& registerGarment(const std::string& name, std::vector<assets::ClothingSlot> wornIn) {
			auto garment = std::make_shared<assets::GarmentDef>();
			garment->wornIn = std::move(wornIn);
			registerItem(name, assets::ItemCategory::Clothing, 1).garment = garment;
			return *garment;
		}

		EntityID createColonist(glm::vec2 position) {
			const EntityID colonist = world->createEntity();
			setPosition(*world, colonist, kLanding + position);
			world->addComponent<Colonist>(colonist, Colonist{"Ada"});
			world->addComponent<AgentRadius>(colonist, AgentRadius{});
			world->addComponent<Velocity>(colonist, Velocity{{0.0F, 0.0F}});
			world->addComponent<MovementTarget>(colonist, MovementTarget{kLanding + position, 2.0F, false});
			world->addComponent<NeedsComponent>(colonist, testing::shippedNeeds());
			world->addComponent<Memory>(colonist, Memory{});
			world->addComponent<Inventory>(colonist, Inventory::createForColonist());
			world->addComponent<Task>(colonist, Task{});
			world->addComponent<Action>(colonist, Action{});
			world->addComponent<DecisionTrace>(colonist, DecisionTrace{});
			world->addComponent<SourceReachMemo>(colonist, SourceReachMemo{});
			world->addComponent<Appearance>(colonist, Appearance{"Human"});
			joinColony(*world, colonist);
			world->removeComponent<WorkPriorities>(colonist); // allowed every kind of work
			return colonist;
		}

		/// A storage container that takes clothes, which Ada has seen; `slots` stacks of room.
		EntityID wardrobe(glm::vec2 position, uint32_t slots = 8) {
			const EntityID container = world->createEntity();
			setPosition(*world, container, kLanding + position);
			world->addComponent<Appearance>(container, Appearance{"Wardrobe"});
			Inventory store = Inventory::createForStorage();
			store.maxCapacity = slots;
			world->addComponent<Inventory>(container, std::move(store));
			world->addComponent<StorageConfiguration>(container, StorageConfiguration::createAcceptAll({assets::ItemCategory::Clothing}));
			remember(ada, position, "Wardrobe", assets::CapabilityType::Storage);
			return container;
		}

		void remember(EntityID colonist, glm::vec2 position, const std::string& defName, assets::CapabilityType capability) {
			world->getComponent<Memory>(colonist)->rememberWorldEntity(
				kLanding + position, assets::AssetRegistry::Get().getDefNameId(defName), static_cast<uint16_t>(1U << static_cast<size_t>(capability))
			);
		}

		EntityID store(EntityID holder, const std::string& defName) {
			Goods		   goods = makeGoods(*world, defName, 1);
			const EntityID item = goods.uniqueItems().front();
			EXPECT_EQ(spend(*world, inventoryOf(holder).addItem(std::move(goods))), 0U);
			garmentMoved(*world, item);
			return item;
		}

		EntityID wearing(EntityID colonist, const std::string& defName) {
			Goods		   goods = makeGoods(*world, defName, 1);
			const EntityID item = goods.uniqueItems().front();
			EXPECT_TRUE(putOn(*world, colonist, std::move(goods)).empty());
			return item;
		}

		EntityID lying(const std::string& defName, glm::vec2 position) {
			Goods		   goods = makeGoods(*world, defName, 1);
			const EntityID item = goods.uniqueItems().front();
			land(std::move(goods), kLanding + position);
			return item;
		}

		void land(Goods goods, world::WorldPoint at) {
			const EntityID pile = world->createEntity();
			setPosition(*world, pile, at);
			world->addComponent<Appearance>(pile, Appearance{goods.defName()});
			makeLoosePile(*world, pile, at, std::move(goods));
		}

		/// A tree at `position`, cut with `tool`, marked for chopping and known to `colonist`: committed work.
		void treeToChop(EntityID colonist, glm::vec2 position, const std::string& tool = {}) {
			auto&			  registry = assets::AssetRegistry::Get();
			const std::string defName = tool + "Tree";
			if (registry.getDefinition(defName) == nullptr) {
				assets::AssetDefinition tree;
				tree.defName = defName;
				tree.capabilities.harvestable = assets::HarvestableCapability{};
				tree.capabilities.harvestable->orderKind = "chop";
				tree.capabilities.harvestable->yieldDefName = "Stone";
				tree.capabilities.harvestable->amountMin = 1;
				tree.capabilities.harvestable->amountMax = 1;
				tree.capabilities.harvestable->durability = 10.0F;
				tree.capabilities.harvestable->requiredToolType = tool;
				registry.registerTestDefinition(std::move(tree));
			}
			remember(colonist, position, defName, assets::CapabilityType::Harvestable);
			world->getSystem<MarkSystem>().registry().mark(
				testing::shippedEntries().findMark("chop"), registry.getDefNameId(defName), kLanding + position, 0.0
			);
		}

		/// Frames until `done` holds, everybody at the end of their walk at once and what was dropped on the ground.
		template <typename Done>
		bool runUntil(Done done, int mostFrames = 4000) {
			for (int frame = 0; frame < mostFrames; ++frame) {
				if (done()) {
					return true;
				}
				world->update(playedAFrame);
				for (auto& [goods, at] : std::exchange(drops, {})) {
					land(std::move(goods), at);
				}
				for (auto [entity, task, position] : world->view<Task, Location>()) {
					if (task.state == TaskState::Moving && !walking) {
						setPosition(*world, entity, task.targetPosition);
						task.state = TaskState::Arrived;
					}
				}
			}
			return done();
		}

		bool runUntilChanged(EntityID colonist) {
			return runUntil([&] { return !isChanging(*world, colonist); });
		}

		/// `colonist`'s hands, belt, and pack, each full of an axe of their own.
		std::vector<EntityID> fillWithAxes(EntityID colonist) {
			Inventory&			  inventory = inventoryOf(colonist);
			std::vector<EntityID> axes;
			const auto			  fill = [&](auto&& put) {
				   Goods axe = makeGoods(*world, "Axe", 1);
				   axes.push_back(axe.uniqueItems().front());
				   setOwner(*world, axes.back(), colonist);
				   ASSERT_TRUE(put(std::move(axe)).empty());
			};
			for (int hand = 0; hand < 2; ++hand) {
				fill([&](Goods axe) { return inventory.pickUp(std::move(axe)); });
			}
			for (int slot = 0; slot < 2; ++slot) {
				fill([&](Goods axe) { return inventory.stowToBelt(std::move(axe)); });
			}
			while (inventory.hasSpace()) {
				fill([&](Goods axe) { return inventory.addItem(std::move(axe)); });
			}
			return axes;
		}

		/// A crate to be set up at (6, 0), work for anybody: lying at `position`, or already in somebody's arms.
		EntityID crateToPlace(glm::vec2 position, bool beingCarried) {
			const EntityID crate = world->createEntity();
			setPosition(*world, crate, kLanding + position);
			world->addComponent<Appearance>(crate, Appearance{"Wardrobe"});
			world->addComponent<Packaged>(crate, Packaged{.targetPosition = kLanding + glm::vec2{6.0F, 0.0F}, .beingCarried = beingCarried});
			return crate;
		}

		void runFrames(int frames) {
			runUntil([] { return false; }, frames);
		}

		void tellAda(std::vector<ClothesStep> steps) { EXPECT_TRUE(changeClothes(*world, ada, steps).empty()); }

		static ClothesStep on(EntityID item, std::string condition = {}) {
			return {.kind = ClothesStep::Kind::PutOn, .item = item, .putOnFor = {.definition = std::move(condition)}};
		}
		static ClothesStep off(EntityID item) { return {.kind = ClothesStep::Kind::TakeOff, .item = item}; }

		[[nodiscard]] bool isRunning(EntityID colonist, std::string_view chain) {
			return testing::isRunning(testing::shippedEntries(), *world->getComponent<Task>(colonist), chain);
		}
		[[nodiscard]] bool performs(EntityID colonist, std::string_view action) {
			return testing::isPerforming(*world->getComponent<Action>(colonist), action);
		}

		Inventory&				   inventoryOf(EntityID holder) { return *world->getComponent<Inventory>(holder); }
		[[nodiscard]] ItemWhere	   whereIs(EntityID item) { return findItem(*world, item).value_or(ItemWhere{}); }
		[[nodiscard]] std::string  reasonOf(EntityID item) { return world->getComponent<UniqueItem>(item)->putOnFor.definition; }
		[[nodiscard]] PutAwayPlace placeFor(EntityID item) { return whereItGoes(*world, ada, item, 30.0F); }
		void					   setNeed(EntityID colonist, const char* need, float value) {
			  world->getComponent<NeedsComponent>(colonist)->get(need).value = value;
		}

		std::unique_ptr<World>							 world;
		AIDecisionSystem*								 ai = nullptr;
		ActionSystem*									 actions = nullptr;
		testing::WiredChains							 chains;
		std::vector<std::pair<Goods, world::WorldPoint>> drops;
		EntityID										 ada = kInvalidEntity;
		bool											 walking = false; ///< nobody arrives while set
		construction::ConstructionWorld					 construction;
		EmptyPlacement									 placement;
		NavigationSystem*								 nav = nullptr; ///< with meshGround
	};

} // namespace ecs::test
