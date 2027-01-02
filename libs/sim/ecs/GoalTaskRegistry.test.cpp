#include "GoalTaskRegistry.h"

#include "UniqueItems.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Packaged.h"
#include "components/StorageConfiguration.h"
#include "components/StructureBlueprint.h"
#include "components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.test.h>
#include <assets/RecipeRegistry.h>

#include "ItemCounts.test.h"

#include <gtest/gtest.h>
#include <ecs/LandingPoints.test.h>

#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <world/coordinates/WorldPointTestSupport.h>

namespace ecs::test {

	class GoalTaskRegistryTest : public ::testing::Test {
	  protected:
		void SetUp() override { GoalTaskRegistry::Get().clear(); }
		void TearDown() override { GoalTaskRegistry::Get().clear(); }

		static uint64_t make(GoalType type, GoalOwner owner, EntityID destination, std::optional<uint64_t> parent = std::nullopt) {
			GoalTask goal;
			goal.destinationPosition = world::test::origin();
			goal.type = type;
			goal.owner = owner;
			goal.destinationEntity = destination;
			goal.destinationPosition = kLanding;
			goal.parentGoalId = parent;
			return GoalTaskRegistry::Get().createGoal(std::move(goal));
		}

		static std::set<uint64_t> ids(const std::vector<const GoalTask*>& goals) {
			std::set<uint64_t> out;
			for (const GoalTask* goal : goals) {
				out.insert(goal->id);
			}
			return out;
		}

		// Every lookup the registry offers must describe the same goal set, every goal being of one type.
		static void expectIndexesAgreeWithGoalSet() {
			auto&						 registry = GoalTaskRegistry::Get();
			std::vector<const GoalTask*> all;
			for (size_t type = 0; type <= static_cast<size_t>(GoalType::Marked); ++type) {
				const auto ofType = registry.getGoalsOfType(static_cast<GoalType>(type));
				all.insert(all.end(), ofType.begin(), ofType.end());
			}
			EXPECT_EQ(all.size(), registry.goalCount());

			std::map<GoalOwner, std::set<uint64_t>> byOwner;
			std::map<GoalType, std::set<uint64_t>>	byType;
			std::map<uint64_t, std::set<uint64_t>>	byParent;
			for (const GoalTask* goal : all) {
				EXPECT_EQ(registry.getGoal(goal->id), goal);
				byOwner[goal->owner].insert(goal->id);
				byType[goal->type].insert(goal->id);
				if (goal->parentGoalId.has_value()) {
					byParent[*goal->parentGoalId].insert(goal->id);
				} else if (goal->destinationEntity != kInvalidEntity) {
					const GoalTask* found = registry.getGoalByDestination(goal->destinationEntity);
					ASSERT_NE(found, nullptr);
					EXPECT_EQ(found->id, goal->id);
				}
			}

			for (const auto& [owner, expected] : byOwner) {
				EXPECT_EQ(ids(registry.getGoalsByOwner(owner)), expected);
				EXPECT_EQ(registry.goalCount(owner), expected.size());
			}
			for (const auto& [type, expected] : byType) {
				EXPECT_EQ(ids(registry.getGoalsOfType(type)), expected);
				EXPECT_EQ(registry.goalCount(type), expected.size());
			}
			for (const auto& [parent, expected] : byParent) {
				EXPECT_EQ(ids(registry.getChildGoals(parent)), expected);
			}

			// Owners with no goals left answer empty rather than stale.
			for (GoalOwner owner :
				 {GoalOwner::StorageGoalSystem,
				  GoalOwner::CraftingGoalSystem,
				  GoalOwner::BuildGoalSystem,
				  GoalOwner::ConstructionGoalSystem}) {
				if (!byOwner.contains(owner)) {
					EXPECT_TRUE(registry.getGoalsByOwner(owner).empty());
					EXPECT_EQ(registry.goalCount(owner), 0U);
				}
			}
		}
	};

	// A second session in the same process must hand out the same claim sequence numbers as the first.
	TEST_F(GoalTaskRegistryTest, ClaimSequenceRestartsAfterClear) {
		auto& registry = GoalTaskRegistry::Get();

		const uint64_t first = registry.allocateClaimSeq();
		const uint64_t second = registry.allocateClaimSeq();
		EXPECT_NE(first, 0U);
		EXPECT_NE(first, second);

		registry.clear();
		EXPECT_EQ(registry.allocateClaimSeq(), first);
		EXPECT_EQ(registry.allocateClaimSeq(), second);
	}

	// Polls write their goals again and again as they were: only a goal that came to be workable counts.
	TEST_F(GoalTaskRegistryTest, OpeningsCountGoalsThatCameToBeWorkable) {
		auto&		   registry = GoalTaskRegistry::Get();
		const uint64_t start = registry.openings();
		const uint64_t goal = make(GoalType::Craft, GoalOwner::CraftingGoalSystem, EntityID{1});
		EXPECT_EQ(registry.openings(), start + 1);
		const auto turn = [&](GoalStatus status) { registry.updateGoal(goal, [&](GoalTask& each) { each.status = status; }); };
		turn(GoalStatus::Available);
		turn(GoalStatus::Blocked);
		turn(GoalStatus::Blocked);
		EXPECT_EQ(registry.openings(), start + 1);
		turn(GoalStatus::Available);
		EXPECT_EQ(registry.openings(), start + 2);
		registry.clear();
		EXPECT_EQ(registry.openings(), 0U);
	}

	// Pinned: removal cascades through grandchildren and leaves unrelated goals and their indexes alone.
	TEST_F(GoalTaskRegistryTest, RemoveGoalWithChildrenRemovesDescendantsOnly) {
		auto& registry = GoalTaskRegistry::Get();

		const uint64_t craft = make(GoalType::Craft, GoalOwner::CraftingGoalSystem, 10);
		const uint64_t haul = make(GoalType::Haul, GoalOwner::CraftingGoalSystem, 10, craft);
		const uint64_t grandchild = make(GoalType::Harvest, GoalOwner::CraftingGoalSystem, 10, haul);
		const uint64_t otherCraft = make(GoalType::Craft, GoalOwner::CraftingGoalSystem, 20);
		const uint64_t otherChild = make(GoalType::Haul, GoalOwner::CraftingGoalSystem, 20, otherCraft);

		registry.removeGoalWithChildren(craft);

		EXPECT_EQ(registry.getGoal(craft), nullptr);
		EXPECT_EQ(registry.getGoal(haul), nullptr);
		EXPECT_EQ(registry.getGoal(grandchild), nullptr);
		EXPECT_NE(registry.getGoal(otherCraft), nullptr);
		EXPECT_NE(registry.getGoal(otherChild), nullptr);
		EXPECT_EQ(registry.getGoalByDestination(10), nullptr);
		EXPECT_EQ(registry.goalCount(), 2U);
		expectIndexesAgreeWithGoalSet();
	}

	TEST_F(GoalTaskRegistryTest, IndexesAgreeWithGoalSetThroughCreateStatusChangeAndRemoval) {
		auto& registry = GoalTaskRegistry::Get();

		const uint64_t storage = make(GoalType::Haul, GoalOwner::StorageGoalSystem, 1);
		const uint64_t craft = make(GoalType::Craft, GoalOwner::CraftingGoalSystem, 2);
		const uint64_t harvest = make(GoalType::Harvest, GoalOwner::CraftingGoalSystem, 2, craft);
		make(GoalType::Haul, GoalOwner::CraftingGoalSystem, 2, craft);
		make(GoalType::Build, GoalOwner::ConstructionGoalSystem, 3);
		expectIndexesAgreeWithGoalSet();

		registry.updateGoal(craft, [](GoalTask& goal) { goal.status = GoalStatus::Blocked; });
		registry.updateGoal(harvest, [](GoalTask& goal) { goal.status = GoalStatus::NoSource; });
		expectIndexesAgreeWithGoalSet();

		registry.removeGoal(harvest);
		expectIndexesAgreeWithGoalSet();
		registry.removeGoalByDestination(1);
		EXPECT_EQ(registry.getGoal(storage), nullptr);
		expectIndexesAgreeWithGoalSet();
		registry.removeGoalWithChildren(craft);
		expectIndexesAgreeWithGoalSet();
		EXPECT_EQ(registry.goalCount(), 1U);
	}

	// Pinned: a second top-level goal for the same destination replaces the first in place, keeping
	// the id and moving the owner and type index entries with it.
	TEST_F(GoalTaskRegistryTest, CreatingASecondTopLevelGoalForADestinationReplacesItKeepingTheId) {
		auto& registry = GoalTaskRegistry::Get();

		const uint64_t first = make(GoalType::Haul, GoalOwner::StorageGoalSystem, 5);
		const uint64_t second = make(GoalType::Craft, GoalOwner::CraftingGoalSystem, 5);

		EXPECT_EQ(second, first);
		EXPECT_EQ(registry.goalCount(), 1U);
		EXPECT_EQ(registry.getGoal(first)->type, GoalType::Craft);
		EXPECT_EQ(registry.goalCount(GoalOwner::StorageGoalSystem), 0U);
		EXPECT_EQ(registry.goalCount(GoalOwner::CraftingGoalSystem), 1U);
		expectIndexesAgreeWithGoalSet();
	}

	// Pinned: top-level goals on no entity are not deduplicated by destination; each is its own and none is indexed. Every
	// goal system makes its top-level goals on an entity, so the marks' goals are the only ones this reaches.
	TEST_F(GoalTaskRegistryTest, TopLevelGoalsOnNoEntityAreEachTheirOwn) {
		auto& registry = GoalTaskRegistry::Get();

		const uint64_t first = make(GoalType::Marked, GoalOwner::MarkRegistry, kInvalidEntity);
		const uint64_t second = make(GoalType::Marked, GoalOwner::MarkRegistry, kInvalidEntity);

		EXPECT_NE(second, first);
		EXPECT_EQ(registry.goalCount(), 2U);
		EXPECT_EQ(registry.getGoalByDestination(kInvalidEntity), nullptr);
		registry.removeMarkGoal(first);
		EXPECT_NE(registry.getGoal(second), nullptr);
		expectIndexesAgreeWithGoalSet();
	}

	// A crate in a doorway is marked to be carried off while it waits to be installed elsewhere: both goals stand, whichever
	// was made first.
	TEST_F(GoalTaskRegistryTest, AMarkOnACrateLeavesTheCratesOwnGoalAlone) {
		auto& registry = GoalTaskRegistry::Get();
		for (const bool markFirst : {true, false}) {
			registry.clear();
			const uint64_t early = markFirst ? make(GoalType::Marked, GoalOwner::MarkRegistry, 5) : 0;
			const uint64_t placing = make(GoalType::PlacePackaged, GoalOwner::BuildGoalSystem, 5);
			const uint64_t mark = markFirst ? early : make(GoalType::Marked, GoalOwner::MarkRegistry, 5);

			EXPECT_NE(mark, placing);
			ASSERT_NE(registry.getGoalByDestination(5), nullptr);
			EXPECT_EQ(registry.getGoalByDestination(5)->id, placing);
			registry.removeMarkGoal(mark);
			EXPECT_NE(registry.getGoal(placing), nullptr);
			expectIndexesAgreeWithGoalSet();
		}
	}

	// The goals gathered by place are every goal but the marks', a field's things under its root included, wherever each is
	// moved, whatever it is put under, and whichever go.
	TEST_F(GoalTaskRegistryTest, GoalsBesidesMarksAreFoundByWhereTheyAre) {
		auto&	   registry = GoalTaskRegistry::Get();
		const auto near = [&registry](world::WorldPoint from) {
			std::vector<uint64_t> found;
			registry.goalsBesidesMarksWithin(from, 100.0F, found);
			std::ranges::sort(found);
			return found;
		};
		const auto				moveTo = [](world::WorldPoint at) { return [at](GoalTask& goal) { goal.destinationPosition = at; }; };
		const world::WorldPoint farOff = kLanding + glm::vec2{700.0F, 0.0F};
		using Ids = std::vector<uint64_t>;

		const uint64_t field = make(GoalType::Field, GoalOwner::ConstructionGoalSystem, 1);
		const uint64_t haul = make(GoalType::Haul, GoalOwner::StorageGoalSystem, 2);
		const uint64_t playersMark = make(GoalType::Marked, GoalOwner::MarkRegistry, kInvalidEntity);
		const uint64_t fieldsMark = make(GoalType::Marked, GoalOwner::MarkRegistry, kInvalidEntity, field);
		EXPECT_EQ(near(kLanding), (Ids{field, haul}));

		registry.updateGoal(haul, moveTo(farOff));
		registry.updateGoal(playersMark, moveTo(farOff));
		registry.reparentGoal(fieldsMark, std::nullopt, std::nullopt);
		EXPECT_EQ(near(kLanding), Ids{field});
		EXPECT_EQ(near(farOff), Ids{haul});

		registry.removeMarkGoal(playersMark);
		registry.removeGoal(haul);
		EXPECT_EQ(near(farOff), Ids{});
		EXPECT_EQ(near(kLanding), Ids{field});
	}

	// Remaining need is counted in items at the root, from world truth: what the destination still
	// lacks, never a slot count or a counter on a goal.
	class RemainingNeedTest : public GoalTaskRegistryTest {
	  protected:
		void SetUp() override {
			GoalTaskRegistryTest::SetUp();
			auto& assets = assets::AssetRegistry::Get();
			assets.clearDefinitions();
			for (const char* name : {"Stone", "Stick"}) {
				assets::AssetDefinition def;
				def.defName = name;
				def.label = name;
				def.category = assets::ItemCategory::RawMaterial;
				def.itemProperties = assets::ItemProperties{};
				def.itemProperties->stackSize = 10;
				assets.registerTestDefinition(std::move(def));
			}
			stone = assets.getDefNameId("Stone");
			stick = assets.getDefNameId("Stick");
			assets::RecipeRegistry::Get().clear();
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_Need";
			recipe.label = "Need";
			recipe.inputs = {{.defName = "Stone", .count = 3}, {.defName = "Stick", .count = 1}};
			recipe.workAmount = assets::kTestRecipeWorkAmount;
			assets::RecipeRegistry::Get().registerTestRecipe(std::move(recipe));
		}
		void TearDown() override {
			assets::RecipeRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
			GoalTaskRegistryTest::TearDown();
		}

		World	 world;
		uint32_t stone = 0;
		uint32_t stick = 0;
	};

	TEST_F(RemainingNeedTest, StorageNeedIsItemCountedAgainstMaxOrRoomAndMinimumForHarvest) {
		auto&		   registry = GoalTaskRegistry::Get();
		const EntityID container = world.createEntity();
		auto		   inventory = Inventory::createForStorage();
		inventory.maxCapacity = 3;
		addItem(inventory, "Stone", 12); // two slots: 10 and 2
		world.addComponent<Inventory>(container, std::move(inventory));
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 15, .maxAmount = 20});
		config.setRule(StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial});
		world.addComponent<StorageConfiguration>(container, std::move(config));
		const uint64_t root = make(GoalType::Haul, GoalOwner::StorageGoalSystem, container);

		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 8U) << "max 20 less the 12 held";
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Harvest), 3U) << "minimum 15 less the 12 held";
		EXPECT_EQ(registry.remainingNeed(world, root, stick, NeedBasis::Stock), 10U) << "no max: one free slot of room";

		addItem(*world.getComponent<Inventory>(container), "Stone", 4);
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 4U) << "a deposit shows at once";
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Harvest), 0U);
	}

	// A category's minimum is one total: any item under it may be cut for all it lacks, one with a minimum of its own too, and
	// what comes of one item is off what the others may.
	TEST_F(RemainingNeedTest, ACategorysMinimumIsCutForAsOneTotal) {
		auto&		   registry = GoalTaskRegistry::Get();
		const EntityID container = world.createEntity();
		world.addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config = StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial});
		config.setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 50});
		config.setRule(StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial, .minAmount = 4});
		world.addComponent<StorageConfiguration>(container, std::move(config));
		const uint64_t root = make(GoalType::Haul, GoalOwner::StorageGoalSystem, container);

		EXPECT_EQ(registry.remainingNeed(world, root, stick, NeedBasis::Harvest), 50U);
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Harvest), 50U) << "no rule names Stone";
		addItem(*world.getComponent<Inventory>(container), "Stone", 48);
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Harvest), 2U);
		EXPECT_EQ(registry.remainingNeed(world, root, stick, NeedBasis::Harvest), 4U) << "its own is the larger now";
		EXPECT_GT(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 2U);

		// Ruled out by name, neither is wanted at all, though their category is taken and had a minimum.
		auto& rules = *world.getComponent<StorageConfiguration>(container);
		rules.refuseItem("Stone", assets::ItemCategory::RawMaterial);
		rules.refuseItem("Stick", assets::ItemCategory::RawMaterial);
		for (const uint32_t item : {stone, stick}) {
			EXPECT_EQ(registry.remainingNeed(world, root, item, NeedBasis::Stock), 0U);
			EXPECT_EQ(registry.remainingNeed(world, root, item, NeedBasis::Harvest), 0U);
		}
	}

	// A rule naming an item gives its priority and its own numbers, which hold beside its category's: the category's minimum
	// is short by what the item could still bring toward it.
	TEST_F(RemainingNeedTest, ANamedRulesNumbersAndItsCategorysBothHold) {
		auto&		   registry = GoalTaskRegistry::Get();
		const EntityID container = world.createEntity();
		auto		   inventory = Inventory::createForStorage();
		addItem(inventory, "Stone", 30);
		world.addComponent<Inventory>(container, std::move(inventory));
		StorageConfiguration config = StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial});
		config.setRule(
			StorageRule{
				.defName = "*", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Critical, .minAmount = 50
			}
		);
		config.setRule(
			StorageRule{
				.defName = "Stone",
				.category = assets::ItemCategory::RawMaterial,
				.priority = StoragePriority::Low,
				.minAmount = 5,
				.maxAmount = 40
			}
		);
		world.addComponent<StorageConfiguration>(container, config);
		const uint64_t root = make(GoalType::Haul, GoalOwner::StorageGoalSystem, container);

		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 10U) << "max 40 less the 30 held";
		const StorageLevel level = storageLevelOf(world, assets::AssetRegistry::Get(), container, stone);
		EXPECT_EQ(level.itemShort(), 0U);
		EXPECT_EQ(level.categoryShort(), 20U);
		EXPECT_EQ(level.shortage(), 10U) << "as much toward the category's as its own maximum lets in";
		EXPECT_EQ(config.getPriorityFor("Stone", assets::ItemCategory::RawMaterial), StoragePriority::Low);
		EXPECT_EQ(config.getPriorityFor("Stick", assets::ItemCategory::RawMaterial), StoragePriority::Critical);
		EXPECT_TRUE(config.acceptsItem("Stick", assets::ItemCategory::RawMaterial));
		EXPECT_FALSE(config.acceptsItem("Stick", assets::ItemCategory::Food));
	}

	// A packaged storage container is being moved: no haul, carry-in, or cut is aimed at it until it is placed.
	TEST_F(RemainingNeedTest, APackagedStorageContainerWantsNothing) {
		auto&		   registry = GoalTaskRegistry::Get();
		const EntityID container = world.createEntity();
		world.addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 5});
		world.addComponent<StorageConfiguration>(container, std::move(config));
		const uint64_t root = make(GoalType::Haul, GoalOwner::StorageGoalSystem, container);
		ASSERT_GT(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 0U);

		world.addComponent<Packaged>(container, Packaged{std::nullopt, false});
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 0U);
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Harvest), 0U);
		world.removeComponent<Packaged>(container);
		EXPECT_GT(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 0U) << "placed again, it wants stock again";
	}

	TEST_F(RemainingNeedTest, SomebodysOwnStorageContainerWantsNothing) {
		auto&		   registry = GoalTaskRegistry::Get();
		const EntityID container = world.createEntity();
		world.addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 5});
		world.addComponent<StorageConfiguration>(container, std::move(config));
		const uint64_t root = make(GoalType::Haul, GoalOwner::StorageGoalSystem, container);
		giveTo(world, container, world.createEntity());
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 0U);
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Harvest), 0U);
		giveTo(world, container, kInvalidEntity);
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Harvest), 5U);
	}

	TEST_F(RemainingNeedTest, CraftNeedIsTheNextJobsBillOfMaterialsLessTheStore) {
		auto&		   registry = GoalTaskRegistry::Get();
		const EntityID station = world.createEntity();
		world.addComponent<WorkQueue>(station).addJob("Recipe_Need", 2);
		auto& store = world.addComponent<Inventory>(station, Inventory::createForStorage());
		addItem(store, "Stone", 1);
		const uint64_t root = make(GoalType::Craft, GoalOwner::CraftingGoalSystem, station);
		const uint64_t child = make(GoalType::Haul, GoalOwner::CraftingGoalSystem, station, root);

		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 2U);
		EXPECT_EQ(registry.remainingNeed(world, root, stick, NeedBasis::Stock), 1U);
		EXPECT_EQ(registry.remainingNeed(world, child, stone, NeedBasis::Stock), 0U) << "need is asked of the root";

		addItem(store, "Stone", 2);
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 0U);
		removeItem(store, "Stone", 3); // a unit consumed its inputs
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 3U) << "the next unit needs them again";
	}

	// What somebody owns takes up a storage container's maximum like anything else, and fills no need of a station.
	TEST_F(RemainingNeedTest, SomebodysOwnItemFillsStorageButNoStation) {
		assets::AssetDefinition coatDefinition;
		coatDefinition.defName = "Coat";
		coatDefinition.category = assets::ItemCategory::RawMaterial;
		coatDefinition.itemProperties = assets::ItemProperties{};
		coatDefinition.itemProperties->stackSize = 1;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(coatDefinition));
		const uint32_t	  coat = assets::AssetRegistry::Get().getDefNameId("Coat");
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_FromCoats";
		recipe.inputs = {{.defName = "Coat", .count = 2}};
		recipe.workAmount = assets::kTestRecipeWorkAmount;
		assets::RecipeRegistry::Get().registerTestRecipe(std::move(recipe));

		const EntityID container = world.createEntity();
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Coat", .category = assets::ItemCategory::RawMaterial, .maxAmount = 2});
		world.addComponent<StorageConfiguration>(container, std::move(config));
		const EntityID station = world.createEntity();
		world.addComponent<WorkQueue>(station).addJob("Recipe_FromCoats", 1);
		const uint64_t stocking = make(GoalType::Haul, GoalOwner::StorageGoalSystem, container);
		const uint64_t craft = make(GoalType::Craft, GoalOwner::CraftingGoalSystem, station);
		for (const EntityID holder : {container, station}) {
			auto& store = world.addComponent<Inventory>(holder, Inventory::createForStorage());
			ASSERT_EQ(addItem(world, store, "Coat", 1), 1U);
		}
		const auto& registry = GoalTaskRegistry::Get();
		EXPECT_EQ(registry.remainingNeed(world, stocking, coat, NeedBasis::Stock), 1U);
		EXPECT_EQ(registry.remainingNeed(world, craft, coat, NeedBasis::Stock), 1U);
		const EntityID ana = world.createEntity();
		for (const EntityID holder : {container, station}) {
			setOwner(world, world.getComponent<Inventory>(holder)->items[0].uniqueItem, ana);
		}
		EXPECT_EQ(registry.remainingNeed(world, stocking, coat, NeedBasis::Stock), 1U);
		EXPECT_EQ(registry.remainingNeed(world, craft, coat, NeedBasis::Stock), 2U);
	}

	TEST_F(RemainingNeedTest, ConstructionNeedIsTheManifestWhileTheUmbrellaAcceptsTheItem) {
		auto&			   registry = GoalTaskRegistry::Get();
		const EntityID	   site = world.createEntity();
		StructureBlueprint blueprint;
		blueprint.required = {{"Stone", 6}};
		blueprint.recordDelivery("Stone", 2);
		world.addComponent<StructureBlueprint>(site, std::move(blueprint));
		const uint64_t root = make(GoalType::Build, GoalOwner::ConstructionGoalSystem, site);

		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 0U) << "materials are not due yet";
		registry.updateGoal(root, [&](GoalTask& goal) { goal.acceptedDefNameIds = {stone}; });
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Stock), 4U);
		EXPECT_EQ(registry.remainingNeed(world, root, stick, NeedBasis::Stock), 0U);
	}

} // namespace ecs::test
