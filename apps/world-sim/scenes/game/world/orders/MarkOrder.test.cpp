// The single order from the selection panel (colony-orders.md, Single order: the selection panel): one button, Chop on an
// unmarked tree and Cancel chop on one the player marked, never both, none on a thing a region marked, and none once the
// thing no longer stands. A harvestable spawned at runtime has the button as a placed one does.

#include "MarkOrder.h"

#include <assets/placement/SpatialIndex.h>
#include <ecs/EntityPosition.h>
#include <ecs/SpawnedThings.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <world/coordinates/WorldGrid.h>

#include <gtest/gtest.h>

namespace world_sim {

	namespace {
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
				placed.point = treeAt;
				assets::SpatialIndex index;
				index.insert(placed);
				assets::AsyncChunkPlacementResult result;
				result.coord = world::heldChunkOf(treeAt);
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
			}

			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			[[nodiscard]] MarkOrderArgs args() const {
				return {.entries = entries(), .registry = assets::AssetRegistry::Get(), .placement = executor, .spawned = spawned(), .thing = thing};
			}

			[[nodiscard]] const ecs::SpawnedHarvestables& spawned() const {
				spawnedHarvestables.refresh(world, assets::AssetRegistry::Get());
				return spawnedHarvestables;
			}

			void fell() { ASSERT_TRUE(executor.removeEntity(world::heldChunkOf(treeAt), treeAt, kTree)); }

			const world::WorldPoint	  treeAt = ecs::test::pointFromLanding({3.0F, 4.0F});
			const WorldEntitySelection thing{.defName = kTree, .point = treeAt};
			assets::PlacementExecutor executor{assets::AssetRegistry::Get()};
			ecs::World						 world;
			mutable ecs::SpawnedHarvestables spawnedHarvestables;
			ecs::MarkRegistry				 marks;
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
		EXPECT_EQ(markKindOf(entries(), assets::AssetRegistry::Get(), kTree).index, entries().findMark("chop").index);
		EXPECT_FALSE(markKindOf(entries(), assets::AssetRegistry::Get(), "No_Such_Thing").valid());
		EXPECT_EQ(markButtonFor(args(), marks)->label, "Chop");

		toggleMarkOn(args(), marks, 12.0);
		const ecs::Mark* placed = marks.find(ecs::placeKey(treeAt, assets::AssetRegistry::Get().getDefNameId(kTree)));
		ASSERT_NE(placed, nullptr);
		EXPECT_EQ(placed->owner(), ecs::MarkOwner::Player);
		EXPECT_DOUBLE_EQ(placed->placedAt, 12.0);
		EXPECT_EQ(markButtonFor(args(), marks)->label, "Cancel chop");

		toggleMarkOn(args(), marks, 13.0);
		EXPECT_TRUE(marks.empty());
		EXPECT_EQ(markButtonFor(args(), marks)->label, "Chop");
	}

	TEST_F(MarkOrderTest, AFelledThingHasNoButtonAndAPressDoesNothing) {
		fell();
		EXPECT_FALSE(markButtonFor(args(), marks).has_value());
		toggleMarkOn(args(), marks, 12.0);
		EXPECT_TRUE(marks.empty());

		// A mark left on a thing felled under it stays for the sim to clear; the panel offers no cancel for it.
		const uint32_t treeDef = assets::AssetRegistry::Get().getDefNameId(kTree);
		marks.mark(entries().findMark("chop"), treeDef, treeAt, 0.0);
		EXPECT_FALSE(markButtonFor(args(), marks).has_value());
		toggleMarkOn(args(), marks, 12.0);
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
		ASSERT_TRUE(markButtonFor(args(), marks).has_value()) << "a spawned tree has no order button";
		EXPECT_EQ(markButtonFor(args(), marks)->label, "Chop");
		toggleMarkOn(args(), marks, 12.0);
		EXPECT_EQ(markButtonFor(args(), marks)->label, "Cancel chop");
		toggleMarkOn(args(), marks, 13.0);
		EXPECT_TRUE(marks.empty());

		world.destroyEntity(spawned);
		EXPECT_FALSE(markButtonFor(args(), marks).has_value());
	}

} // namespace world_sim
