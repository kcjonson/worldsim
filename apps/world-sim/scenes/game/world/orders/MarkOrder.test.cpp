// The single order from the selection panel (colony-orders.md, Single order: the selection panel): one button, Chop on an
// unmarked tree and Cancel chop on one the player marked, never both, none on a thing a region marked, and none once the
// thing no longer stands. A harvestable spawned at runtime has the button as a placed one does, and a huntable creature has
// Hunt and Cancel hunt.

#include "HuntSightings.h"
#include "MarkOrder.h"

#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <ecs/EntityPosition.h>
#include <ecs/SpawnedThings.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/AnimalKeys.test.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/LandingPoints.test.h>
#include <world/rendering/DrawnFrame.test.h>
#include <world/rendering/TurnedView.test.h>
#include <ecs/ShippedConfig.test.h>

#include <gtest/gtest.h>

namespace world_sim {

	namespace {
		const world::GroundTurn kGround = worldview::test::groundRound(ecs::test::kLanding);
		constexpr const char* kTree = "Mark_Order_Test_Tree";

		const assets::EntryLibrary& entries() {
			return ecs::testing::shippedEntries();
		}

		// A region's mark: one a foundation blueprint holds.
		constexpr ecs::EntityID kSite = 5;

		class MarkOrderTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::AssetDefinition tree;
				tree.defName = kTree;
				tree.label = "Mark Order Test Tree";
				tree.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "chop"};
				assets::AssetRegistry::Get().registerTestDefinition(std::move(tree));

				assets::PlacedEntity placed;
				placed.defName = kTree;
				placed.offset = assets::ChunkOffset::of(treeAt);
				assets::SpatialIndex index;
				index.insert(placed);
				assets::AsyncChunkPlacementResult result{};
				result.coord = treeAt.chunk();
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
			}

			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			[[nodiscard]] OrderWorld from(PlayerSight sight = {}) {
				worldview::test::showNow(world, movers);
				return {
					.placement = executor,
					.spawned = spawned(),
					.world = world,
					.movers = movers,
					.entries = entries(),
					.registry = assets::AssetRegistry::Get(),
					.marks = marks,
					.sight = std::move(sight),
					.sightings = &sightings,
				};
			}

			[[nodiscard]] std::optional<MarkButton> buttonFor(const Selection& selection, PlayerSight sight = {}) {
				return markButtonFor(from(std::move(sight)), selection);
			}

			void press(const Selection& selection, double now, PlayerSight sight = {}) {
				toggleMarkOn(from(std::move(sight)), marks, selection, now);
			}

			[[nodiscard]] const ecs::SpawnedHarvestables& spawned() const {
				spawnedHarvestables.refresh(world, assets::AssetRegistry::Get());
				return spawnedHarvestables;
			}

			void fell() { ASSERT_TRUE(executor.removeEntity(treeAt.chunk(), treeAt, kTree)); }

			const world::WorldPoint	  treeAt = ecs::test::pointFromLanding({3.0F, 4.0F});
			const Selection thing = WorldEntitySelection{.defName = kTree, .point = treeAt};
			assets::PlacementExecutor executor{assets::AssetRegistry::Get()};
			ecs::World						 world;
			mutable ecs::SpawnedHarvestables spawnedHarvestables;
			ecs::MarkRegistry				 marks;
			worldview::DrawnMovers			movers;
			HuntSightings					 sightings;
			worldview::TemplateBoundsCache boxes;
		};
	} // namespace

	TEST(MarkOrder, TheButtonReadsTheKindThenTheMarksCancelAndARegionsMarkHasNone) {
		const assets::EntryHandle<assets::MarkEntry> chop = entries().findMark("chop");
		const assets::EntryHandle<assets::MarkEntry> mine = entries().findMark("mine");
		ASSERT_TRUE(chop.valid());
		ASSERT_TRUE(mine.valid());

		EXPECT_FALSE(markButton(entries(), {}, nullptr).has_value()) << "a thing no mark takes";

		const std::optional<MarkButton> unmarked = markButton(entries(), chop, nullptr);
		ASSERT_TRUE(unmarked.has_value());
		EXPECT_EQ(unmarked->label, "Chop");
		EXPECT_FALSE(unmarked->cancels);

		// Cancel names the kind of the mark on the thing, whatever kind would take it now.
		const ecs::Mark					mined{.kind = mine};
		const std::optional<MarkButton> marked = markButton(entries(), chop, &mined);
		ASSERT_TRUE(marked.has_value());
		EXPECT_EQ(marked->label, "Cancel mine");
		EXPECT_TRUE(marked->cancels);

		const ecs::Mark regions{.kind = chop, .byPlayer = true, .regions = {kSite}};
		EXPECT_FALSE(markButton(entries(), chop, &regions).has_value());
	}

	TEST(MarkOrder, APressMarksTakesThePlayersOffAndLeavesARegions) {
		EXPECT_EQ(markPress(nullptr), MarkPress::Mark);
		const ecs::Mark players{.byPlayer = true};
		EXPECT_EQ(markPress(&players), MarkPress::Unmark);
		const ecs::Mark regions{.regions = {kSite}};
		EXPECT_EQ(markPress(&regions), MarkPress::Leave);
	}

	TEST_F(MarkOrderTest, PressingMarksThenTakesThePlayersMarkOff) {
		EXPECT_EQ(markKindOf(entries(), assets::AssetRegistry::Get(), kTree, MarkTargetType::Placed).index, entries().findMark("chop").index);
		EXPECT_FALSE(markKindOf(entries(), assets::AssetRegistry::Get(), "No_Such_Thing", MarkTargetType::Placed).valid());
		EXPECT_EQ(buttonFor(thing)->label, "Chop");

		press(thing, 12.0);
		const ecs::Mark* placed = marks.find(ecs::placeKey(treeAt, assets::AssetRegistry::Get().getDefNameId(kTree)));
		ASSERT_NE(placed, nullptr);
		EXPECT_EQ(placed->owner(), ecs::MarkOwner::Player);
		EXPECT_DOUBLE_EQ(placed->placedAt, 12.0);
		EXPECT_EQ(buttonFor(thing)->label, "Cancel chop");

		press(thing, 13.0);
		EXPECT_TRUE(marks.empty());
		EXPECT_EQ(buttonFor(thing)->label, "Chop");
	}

	TEST_F(MarkOrderTest, AFelledThingHasNoButtonAndAPressDoesNothing) {
		fell();
		EXPECT_FALSE(buttonFor(thing).has_value());
		press(thing, 12.0);
		EXPECT_TRUE(marks.empty());

		// A mark left on a thing felled under it stays for the sim to clear; the panel offers no cancel for it.
		const uint32_t treeDef = assets::AssetRegistry::Get().getDefNameId(kTree);
		marks.mark(entries().findMark("chop"), treeDef, treeAt, 0.0);
		EXPECT_FALSE(buttonFor(thing).has_value());
		press(thing, 12.0);
		EXPECT_EQ(marks.size(), 1U);
		marks.unmark(ecs::placeKey(treeAt, treeDef));
	}

	// A harvestable spawned at runtime (a dev spawn, a sapling) is an ECS entity the placement index never holds; it is
	// selected as a ground thing and its panel shows the same order. Once it is gone, there is none.
	TEST_F(MarkOrderTest, ASpawnedHarvestableHasItsOrderUntilItIsGone) {
		fell();
		const ecs::EntityID spawned = world.createEntity();
		ecs::setPosition(world, spawned, treeAt);
		world.addComponent<ecs::Appearance>(spawned, ecs::Appearance{.defName = kTree});
		ASSERT_TRUE(buttonFor(thing).has_value()) << "a spawned tree has no order button";
		EXPECT_EQ(buttonFor(thing)->label, "Chop");
		press(thing, 12.0);
		EXPECT_EQ(buttonFor(thing)->label, "Cancel chop");
		press(thing, 13.0);
		EXPECT_TRUE(marks.empty());

		world.destroyEntity(spawned);
		EXPECT_FALSE(buttonFor(thing).has_value());
	}

	// A site stands with the player's order on it, and a press takes it off. Its order has no tool of its own unless
	// something else takes it too.
	TEST_F(MarkOrderTest, ASitesOrderIsCancelledFromItsPanelAndGivenByNoTool) {
		constexpr const char* kSiteDef = "Mark_Order_Test_Site";
		auto&				  registry = assets::AssetRegistry::Get();
		const auto			  dig = entries().findMark("dig");
		ASSERT_TRUE(dig.valid());
		EXPECT_FALSE(isForSitesOnly(registry, entries().marks[dig.index])) << "nothing takes it";
		assets::AssetDefinition siteDef;
		siteDef.defName = kSiteDef;
		siteDef.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "dig", .becomes = "Mark_Order_Test_Hole"};
		registry.registerTestDefinition(std::move(siteDef));
		EXPECT_TRUE(isForSitesOnly(registry, entries().marks[dig.index]));
		EXPECT_FALSE(isForSitesOnly(registry, entries().marks[entries().findMark("chop").index]));

		const world::WorldPoint siteAt = ecs::test::pointFromLanding({6.0F, 1.0F});
		const ecs::EntityID		site = world.createEntity();
		ecs::setPosition(world, site, siteAt);
		world.addComponent<ecs::Appearance>(site, ecs::Appearance{.defName = kSiteDef});
		marks.mark(dig, registry.getDefNameId(kSiteDef), siteAt, 0.0);
		const Selection					selected = WorldEntitySelection{.defName = kSiteDef, .point = siteAt};
		const std::optional<MarkButton> cancel = buttonFor(selected);
		ASSERT_TRUE(cancel.has_value());
		EXPECT_EQ(cancel->label, "Cancel dig");
		press(selected, 1.0);
		EXPECT_TRUE(marks.empty());

		assets::AssetDefinition bank;
		bank.defName = "Mark_Order_Test_Bank";
		bank.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "dig"};
		registry.registerTestDefinition(std::move(bank));
		EXPECT_FALSE(isForSitesOnly(registry, entries().marks[dig.index]));
	}

	// A huntable creature is marked only while the player sees it, as the Hunt tool finds it. Out of sight, his mark on it
	// comes off by its held badge once he has seen it; never seen, it has no button. Once it is gone there is none.
	TEST_F(MarkOrderTest, AHuntableCreatureHasHuntWhileInSightAndCancelHuntWhileMarked) {
		constexpr const char* kDeer = "Mark_Order_Test_Deer";
		assets::AssetDefinition deerDef;
		deerDef.defName = kDeer;
		deerDef.noun = {.one = "deer", .other = "deer"};
		deerDef.capabilities.huntable = assets::HuntableCapability{.yieldDefName = "Carcass"};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(deerDef));
		const world::WorldPoint deerAt = ecs::test::pointFromLanding({6.0F, 1.0F});
		const ecs::EntityID		deer = world.createEntity();
		ecs::setPosition(world, deer, deerAt);
		world.addComponent<ecs::Appearance>(deer, ecs::Appearance{.defName = kDeer});
		world.addComponent<ecs::WildAnimal>(deer, ecs::test::testAnimal());
		world.addComponent<ecs::AgentRadius>(deer, ecs::AgentRadius{});
		const Selection	  selected = AnimalSelection{deer};
		const PlayerSight unseen{.visible = [](world::WorldPoint) { return false; }};

		EXPECT_EQ(markKindOf(entries(), assets::AssetRegistry::Get(), kDeer, MarkTargetType::Creature), entries().findMark("hunt"));
		EXPECT_FALSE(markKindOf(entries(), assets::AssetRegistry::Get(), kDeer, MarkTargetType::Placed).valid()) << "no placed thing is hunted";
		const std::optional<MarkButton> hunt = buttonFor(selected);
		ASSERT_TRUE(hunt.has_value());
		EXPECT_EQ(hunt->label, "Hunt");
		EXPECT_FALSE(buttonFor(selected, unseen).has_value());
		press(selected, 1.0, unseen);
		EXPECT_TRUE(marks.empty());

		press(selected, 2.0);
		const ecs::Mark* hunted = marks.find(ecs::test::testAnimalKey());
		ASSERT_NE(hunted, nullptr);
		EXPECT_EQ(hunted->position, deerAt);
		EXPECT_FALSE(buttonFor(selected, unseen).has_value()) << "never seen since its mark, it has no held badge to cancel by";

		sightings.update(world, movers, marks, {}, boxes, kGround);
		const std::optional<MarkButton> cancel = buttonFor(selected, unseen);
		ASSERT_TRUE(cancel.has_value());
		EXPECT_EQ(cancel->label, "Cancel hunt");
		EXPECT_TRUE(cancel->cancels);
		press(selected, 3.0, unseen);
		EXPECT_TRUE(marks.empty());

		world.destroyEntity(deer);
		EXPECT_FALSE(buttonFor(selected).has_value());
	}

} // namespace world_sim
