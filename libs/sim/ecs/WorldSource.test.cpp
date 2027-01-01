// A regrowing source through the pieces the game wires: the placement executor that holds its regrowth,
// takeWorldSource that cuts it, worldSourceRegrowingUntil that answers whether it is ready, and the
// TimeSystem clock both read.

#include "WorldSource.h"

#include "EntityPosition.h"
#include "Goods.h"
#include "LoosePileIndex.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Inventory.h"
#include "components/Packaged.h"
#include "components/ResourceStack.h"
#include "systems/TimeSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <world/chunk/ChunkCoordinate.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>

using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr const char* kBush = "Flora_WorldSourceTestBush";
		constexpr float		  kRegrowthSeconds = 3600.0F;

		class WorldSourceTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				auto& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();
				assets::AssetDefinition bush;
				bush.defName = kBush;
				bush.label = "World Source Test Bush";
				assets::HarvestableCapability cap;
				cap.yieldDefName = "Berry";
				cap.amountMin = 3;
				cap.amountMax = 3;
				cap.destructive = false;
				cap.regrowthTime = kRegrowthSeconds;
				bush.capabilities.harvestable = cap;
				registry.registerTestDefinition(std::move(bush));

				assets::AsyncChunkPlacementResult chunk{};
				chunk.coord = (kLanding + glm::vec2(bushAt.x, bushAt.y)).chunk();
				chunk.spatialIndex.insert({.defName = kBush, .offset = assets::ChunkOffset::of(kLanding + bushAt)});
				executor.storeChunkResult(std::move(chunk));

				time = &world.registerSystem<TimeSystem>(testPlanetClock());
			}

			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			ActionSystem::SourceState cut() {
				return takeWorldSource(executor, world, pendingRemoval, kBush, kLanding + bushAt, ActionSystem::SourceTake::Regrow, kRegrowthSeconds);
			}

			bool ready() {
				return !worldSourceRegrowingUntil(executor, assets::AssetRegistry::Get().getDefNameId(kBush), kLanding + bushAt, time->simulationSeconds()).has_value();
			}

			void run(int frames) {
				for (int i = 0; i < frames; ++i) {
					world.update(0.1F);
				}
			}

			const glm::vec2			  bushAt{10.0F, 10.0F};
			assets::PlacementExecutor executor{assets::AssetRegistry::Get()};
			World					  world;
			TimeSystem*				  time = nullptr;
			std::vector<EntityID>	  pendingRemoval;
		};
	} // namespace

	// A cut bush reads regrowing and pays nothing until its regrowth time has passed on the game clock,
	// whatever the speed, and not at all while paused. Then it reads ready and pays again.
	TEST_F(WorldSourceTest, CutBushRegrowsOnTheGameClock) {
		ASSERT_TRUE(ready());
		EXPECT_EQ(cut(), ActionSystem::SourceState::Ready) << "the first cut pays";
		EXPECT_FALSE(ready());
		EXPECT_EQ(cut(), ActionSystem::SourceState::OnCooldown) << "a second cut pays nothing";

		run(300); // 30 real seconds at 1x, 30 game minutes
		time->setSpeed(GameSpeed::VeryFast);
		run(29); // 2.9 real seconds more at 10x, 29 game minutes
		EXPECT_FALSE(ready()) << "59 game minutes in";

		time->pause();
		run(1000);
		EXPECT_FALSE(ready()) << "no regrowth while paused";
		time->resume();

		run(2);
		EXPECT_TRUE(ready()) << "61 game minutes in";
		EXPECT_EQ(cut(), ActionSystem::SourceState::Ready) << "it pays again";
		EXPECT_FALSE(ready()) << "and that cut starts a fresh regrowth";
	}

	// Unloading and reloading the bush's chunk changes neither state.
	TEST_F(WorldSourceTest, ChunkReloadKeepsRegrowthState) {
		const auto reload = [&] {
			const auto coord = (kLanding + glm::vec2(bushAt.x, bushAt.y)).chunk();
			executor.unloadChunk(coord);
			assets::AsyncChunkPlacementResult chunk{};
			chunk.coord = coord;
			chunk.spatialIndex.insert({.defName = kBush, .offset = assets::ChunkOffset::of(kLanding + bushAt)});
			executor.storeChunkResult(std::move(chunk));
		};

		reload();
		EXPECT_TRUE(ready()) << "a ready bush is still ready";
		ASSERT_EQ(cut(), ActionSystem::SourceState::Ready);
		reload();
		EXPECT_FALSE(ready()) << "a regrowing bush is still regrowing";
		EXPECT_EQ(cut(), ActionSystem::SourceState::OnCooldown);
	}

	// A crate is no spawned thing: a take at a crated bush finds nothing to cut and leaves the crate whole.
	TEST_F(WorldSourceTest, ACrateIsNeverCut) {
		const glm::vec2 crateAt{20.0F, 20.0F};
		const EntityID	crate = world.createEntity();
		setPosition(world, crate, kLanding + crateAt);
		world.addComponent<Appearance>(crate, Appearance{kBush});
		world.addComponent<Packaged>(crate, Packaged{});

		EXPECT_EQ(
			takeWorldSource(executor, world, pendingRemoval, kBush, kLanding + crateAt, ActionSystem::SourceTake::Remove, 0.0F),
			ActionSystem::SourceState::Gone
		);
		EXPECT_TRUE(world.isAlive(crate));
		EXPECT_TRUE(pendingRemoval.empty());

		world.removeComponent<Packaged>(crate);
		EXPECT_EQ(
			takeWorldSource(executor, world, pendingRemoval, kBush, kLanding + crateAt, ActionSystem::SourceTake::Remove, 0.0F),
			ActionSystem::SourceState::Ready
		) << "unpacked, it stands as a bush and is cut";
	}

#ifdef DEVELOPMENT_BUILD
	// A world with no TimeSystem has no clock to stamp a regrowth on, so cutting a bush there aborts
	// instead of starting a regrowth that would never end. Taking a source with nothing regrowing reads
	// no clock, so worlds that never cut a regrowing source need no TimeSystem.
	// Two live piles filed under one cell: a lookup names the lowest entity id, whatever order the
	// standard library's buckets hold them in.
	TEST(LoosePileIndexTest, TwoPilesInOneCellResolveToTheLowestEntity) {
		World				   world;
		LoosePileIndex		   index;
		const glm::vec2		   at{4.0F, 2.0F};
		const EntityID		   first = world.createEntity();
		const EntityID		   second = world.createEntity();
		for (EntityID pile : {first, second}) {
			world.addComponent<ResourceStack>(pile, ResourceStack{.quantity = 3});
		}
		index.add(second, 7, kLanding + at);
		index.add(first, 7, kLanding + at);
		EXPECT_EQ(index.find(world, 7, kLanding + at), std::min(first, second));
		world.getComponent<ResourceStack>(std::min(first, second))->quantity = 0;
		EXPECT_EQ(index.find(world, 7, kLanding + at), std::max(first, second)) << "a drained pile doesn't hide the live one";
	}

	TEST(LoosePileTest, APileIsBoundWhereTheLastBoundGoodsLaidOnItAre) {
		World		  world;
		ResourceStack pile;
		const auto	  layBoundFor = [&](EntityID container) {
			 Goods goods = makeGoods(world, "Stick", 2);
			 goods.boundFor = container;
			 layOnPile(pile, std::move(goods));
			 return pile.boundFor;
		};
		EXPECT_EQ(layBoundFor(EntityID{4}), EntityID{4});
		EXPECT_EQ(layBoundFor(EntityID{9}), EntityID{9});
		EXPECT_EQ(layBoundFor(kInvalidEntity), EntityID{9});
		EXPECT_EQ(pile.quantity, 6U);
	}

	// Without it wood the player asked for is forgotten as it joins other wood, or as he who lifted it is called away.
	TEST(LoosePileTest, WhatWasAskedForStaysSoThroughPilesHandsAndPacks) {
		World		  world;
		ResourceStack pile;
		layOnPile(pile, makeGoods(world, "Stick", 2));
		EXPECT_FALSE(pile.askedFor);
		Goods asked = makeGoods(world, "Stick", 2);
		asked.askedFor = true;
		layOnPile(pile, std::move(asked));
		layOnPile(pile, makeGoods(world, "Stick", 2));
		EXPECT_TRUE(pile.askedFor);

		Inventory pack;
		ASSERT_TRUE(pack.addItem(makeGoods(world, "Stick", 1)).empty());
		ASSERT_TRUE(pack.addItem(liftFromPile(pile, "Stick", 3)).empty());
		ResourceStack other;
		layOnPile(other, pack.removeItem("Stick", 4));
		EXPECT_EQ(other.quantity, 4U);
		EXPECT_TRUE(other.askedFor);
	}

	TEST(WorldSourceNoClockTest, CuttingWithoutAClockAborts) {
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		auto& registry = assets::AssetRegistry::Get();
		registry.clearDefinitions();
		assets::AssetDefinition bush;
		bush.defName = kBush;
		bush.capabilities.harvestable = assets::HarvestableCapability{};
		bush.capabilities.harvestable->yieldDefName = "Berry";
		registry.registerTestDefinition(std::move(bush));
		const glm::vec2			  at{10.0F, 10.0F};
		assets::PlacementExecutor executor{registry};
		assets::AsyncChunkPlacementResult chunk{};
		chunk.coord = (kLanding + glm::vec2(at.x, at.y)).chunk();
		chunk.spatialIndex.insert({.defName = kBush, .offset = assets::ChunkOffset::of(kLanding + at)});
		executor.storeChunkResult(std::move(chunk));
		World				  world;
		std::vector<EntityID> pendingRemoval;

		EXPECT_EQ(takeWorldSource(executor, world, pendingRemoval, kBush, kLanding + at, ActionSystem::SourceTake::Keep, 0.0F), ActionSystem::SourceState::Ready)
			<< "nothing regrows yet, so no clock is read";
		EXPECT_DEATH(
			(void)takeWorldSource(executor, world, pendingRemoval, kBush, kLanding + at, ActionSystem::SourceTake::Regrow, kRegrowthSeconds),
			""
		);
		registry.clearDefinitions();
	}
#endif

} // namespace ecs::test
