#include "ChunkHolds.h"

#include "ChunkHolding.h"
#include "EntityPosition.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Location.h"
#include "components/Packaged.h"
#include "components/Transform.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>

#include <ecs/LandingPoints.test.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <memory>
#include <numbers>
#include <tuple>
#include <vector>

namespace ecs {

	namespace {

		using test::fromLanding;

		/// A colonist's range: 30 m sight plus the 16 m buffer.
		constexpr float kColonistRange = 46.0F;

		const world::ChunkCoordinate kOrigin = world::test::chunkAt(0, 0);
		const world::ChunkCoordinate kEast = world::test::chunkAt(1, 0);

		// A chunk manager whose camera sits far off with load radius 0, so every chunk near the landing is the movers'
		// doing, and a world whose holds go to it.
		class ChunkHoldsTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				chunks->setLoadRadius(0);
				chunks->setUnloadRadius(0);
				chunks->update(fromLanding(-100000.0F, -100000.0F));
				world->chunkHolds().attach(chunks.get());
			}

			EntityID addMover(glm::vec2 at, float range = kColonistRange) {
				const EntityID entity = world->createEntity();
				setPosition(*world, entity, fromLanding(at.x, at.y));
				world->chunkHolds().holdAsMover(entity, fromLanding(at.x, at.y), range);
				return entity;
			}

			// One frame of the chunk manager, its generation finished.
			void frame() {
				chunks->update(fromLanding(-100000.0F, -100000.0F));
				chunks->finishPendingGeneration();
				chunks->update(fromLanding(-100000.0F, -100000.0F));
			}

			std::unique_ptr<world::ChunkManager> chunks =
				std::make_unique<world::ChunkManager>(std::make_unique<world::SyntheticWorldSampler>(7U, world::SyntheticMap{}));
			// Declared after the manager, so it gives its holds back first.
			std::unique_ptr<World> world = std::make_unique<World>();
		};

	} // namespace

	// A mover pacing the border between two chunks a hundred times, out past its near range and back, loads each chunk
	// once: it takes a chunk inside its near range and gives it back only past its far range.
	TEST_F(ChunkHoldsTest, PacingAChunkBorderLoadsEachChunkOnce) {
		const std::shared_ptr<world::ChunkChanges> changes = chunks->subscribe();
		const EntityID							   mover = addMover({385.0F, 256.0F}); // 127 m short of (1, 0)
		frame();
		ASSERT_TRUE(chunks->groundReady(kEast));
		for (int pass = 0; pass < 100; ++pass) {
			setPosition(*world, mover, fromLanding(pass % 2 == 0 ? 300.0F : 500.0F, 256.0F));
			frame();
		}
		int originLoads = 0;
		int eastLoads = 0;
		for (const world::ChunkChange& change : changes->take()) {
			EXPECT_NE(change.kind, world::ChunkChangeKind::Unloaded) << world::chunkText(change.coordinate);
			if (change.kind == world::ChunkChangeKind::GroundReady) {
				originLoads += change.coordinate == kOrigin ? 1 : 0;
				eastLoads += change.coordinate == kEast ? 1 : 0;
			}
		}
		EXPECT_EQ(originLoads, 1);
		EXPECT_EQ(eastLoads, 1);
	}

	// Two movers in one chunk: the chunk stays while one is left, and unloads there and then when the last goes, no
	// longer placed, and its readers hear it.
	TEST_F(ChunkHoldsTest, AChunkStaysWhileOneOfItsMoversIsLeft) {
		const EntityID stays = addMover({256.0F, 256.0F});
		const EntityID leaves = addMover({250.0F, 250.0F});
		frame();
		EXPECT_EQ(chunks->holdCount(kOrigin, world::HoldKind::Mover), 2U);
		const world::Chunk* chunk = chunks->getChunk(kOrigin);

		setPosition(*world, leaves, fromLanding(5000.0F, 256.0F));
		frame();
		EXPECT_EQ(chunks->holdCount(kOrigin, world::HoldKind::Mover), 1U);
		EXPECT_EQ(chunks->getChunk(kOrigin), chunk) << "the mover left behind keeps it";

		chunks->markPlaced(kOrigin);
		const std::shared_ptr<world::ChunkChanges> changes = chunks->subscribe();
		(void)changes->take();
		world->destroyEntity(stays);
		EXPECT_FALSE(chunks->isLoaded(kOrigin)) << "the last mover gone, nothing holds it";
		EXPECT_FALSE(chunks->placed(kOrigin));
		EXPECT_EQ(changes->take(), (std::vector<world::ChunkChange>{{kOrigin, world::ChunkChangeKind::Unloaded}}));
	}

	// A colonist holds up to four chunks: the ones round a corner it stands near, kept out to its far range.
	TEST_F(ChunkHoldsTest, AColonistNearACornerHoldsFourChunks) {
		const EntityID colonist = addMover({500.0F, 500.0F});
		EXPECT_EQ(world->chunkHolds().chunksOf(colonist).size(), 4U);
		setPosition(*world, colonist, fromLanding(378.0F, 378.0F)); // halfway back to the chunk's centre
		EXPECT_EQ(world->chunkHolds().chunksOf(colonist).size(), 4U);
		setPosition(*world, colonist, fromLanding(256.0F, 256.0F));
		EXPECT_EQ(world->chunkHolds().chunksOf(colonist).size(), 1U);
	}

	// A mover's ranges are its own: a colonist's are the floors, and one that sees farther (R = 250 m) takes chunks out
	// to R and keeps them out to 2R.
	TEST_F(ChunkHoldsTest, ALongSightedMoverHoldsOutToItsRange) {
		EXPECT_EQ(world::moverNearRange(kColonistRange), world::kMoverNearFloorMeters);
		EXPECT_EQ(world::moverFarRange(kColonistRange), world::kMoverFarFloorMeters);
		EXPECT_EQ(world::moverNearRange(250.0F), 250.0F);
		EXPECT_EQ(world::moverFarRange(250.0F), 500.0F);

		const EntityID mover = addMover({300.0F, 256.0F}, 250.0F); // 212 m short of (1, 0)
		EXPECT_TRUE(chunks->heldBy(kEast, world::HoldKind::Mover));
		EXPECT_FALSE(chunks->heldBy(world::test::chunkAt(-1, 0), world::HoldKind::Mover)) << "300 m from the west border";
		setPosition(*world, mover, fromLanding(100.0F, 256.0F)); // 412 m off: a colonist drops it, 2R keeps it
		EXPECT_TRUE(chunks->heldBy(kEast, world::HoldKind::Mover));
		setPosition(*world, mover, fromLanding(5.0F, 256.0F)); // 507 m: past 2R
		EXPECT_FALSE(chunks->heldBy(kEast, world::HoldKind::Mover));
	}

	// A position written past setPosition leaves the holder's chunks behind; the end-of-tick check names it.
	TEST_F(ChunkHoldsTest, AWriteThatSkipsSetPositionIsCaught) {
		const EntityID mover = addMover({256.0F, 256.0F});
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
		world->getComponent<Location>(mover)->point = fromLanding(5000.0F, 256.0F);
		EXPECT_EQ(world->chunkHolds().strayHolders(*world), std::vector{mover});
		// No generation left running on a worker when the death test forks.
		chunks->finishPendingGeneration();
		EXPECT_DEBUG_DEATH(world->update(0.016F), "a chunk holder moved without setPosition");
		setPosition(*world, mover, fromLanding(5000.0F, 256.0F));
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
	}

	// Holds taken before the world has a manager go to it when it attaches, and back when it detaches.
	TEST_F(ChunkHoldsTest, AttachingMovesEveryHold) {
		world->chunkHolds().attach(nullptr);
		const EntityID mover = addMover({256.0F, 256.0F});
		EXPECT_FALSE(chunks->held(kOrigin));
		world->chunkHolds().attach(chunks.get());
		EXPECT_TRUE(chunks->heldBy(kOrigin, world::HoldKind::Mover));
		world->chunkHolds().release(mover);
		EXPECT_FALSE(chunks->held(kOrigin));
		EXPECT_FALSE(world->chunkHolds().holds(mover));
	}

	// A crate carried 2 km and set down: it holds where it lies, so its old chunk goes once the carrier's far range is
	// past it, and the chunk it is set down in is held.
	TEST_F(ChunkHoldsTest, ACrateCarriedFarAndSetDownHoldsWhereItLies) {
		const EntityID crate = world->createEntity();
		setPosition(*world, crate, fromLanding(256.0F, 256.0F));
		package(*world, crate, Packaged{});
		const EntityID carrier = addMover({256.0F, 256.0F});
		frame();
		ASSERT_TRUE(chunks->heldBy(kOrigin, world::HoldKind::Crate));

		// Carried, the crate's Location stays where it was lifted until it is set down.
		world->getComponent<Packaged>(crate)->beingCarried = true;
		setPosition(*world, carrier, fromLanding(2256.0F, 256.0F));
		frame();
		EXPECT_TRUE(chunks->isLoaded(kOrigin)) << "the crate's Location is still there";

		setPosition(*world, crate, fromLanding(2256.0F, 256.0F));
		frame();
		const world::ChunkCoordinate setDown = fromLanding(2256.0F, 256.0F).chunk();
		EXPECT_FALSE(chunks->held(kOrigin));
		EXPECT_FALSE(chunks->isLoaded(kOrigin));
		EXPECT_TRUE(chunks->heldBy(setDown, world::HoldKind::Crate));
		EXPECT_TRUE(chunks->groundReady(setDown));
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
	}

	// Removing the holding component without destroying its entity gives the hold back.
	TEST_F(ChunkHoldsTest, RemovingTheChunkHolderReleasesItsChunks) {
		const EntityID box = world->createEntity();
		setChunkHolder(
			*world, box, fromLanding(256.0F, 256.0F), {.kind = world::HoldKind::Furniture, .footprint = {.lower = {-1.0F, -1.0F}, .upper = {1.0F, 1.0F}}}
		);
		frame();
		ASSERT_TRUE(chunks->heldBy(kOrigin, world::HoldKind::Furniture));

		world->removeComponent<ChunkHolder>(box);
		EXPECT_TRUE(world->isAlive(box));
		EXPECT_FALSE(world->chunkHolds().holds(box));
		EXPECT_FALSE(chunks->held(kOrigin));
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
		frame();
	}

	// A ChunkHolder written past setChunkHolder holds nothing new; the end-of-tick check names it.
	TEST_F(ChunkHoldsTest, AFootprintWrittenPastSetChunkHolderIsCaught) {
		const EntityID box = world->createEntity();
		setChunkHolder(*world, box, fromLanding(256.0F, 256.0F), {.kind = world::HoldKind::Furniture});
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
		world->getComponent<ChunkHolder>(box)->footprint.upper = {300.0F, 0.0F};
		EXPECT_EQ(world->chunkHolds().strayHolders(*world), std::vector{box});

		const EntityID unregistered = world->createEntity();
		setPosition(*world, unregistered, fromLanding(256.0F, 256.0F));
		world->addComponent<ChunkHolder>(unregistered, ChunkHolder{});
		EXPECT_EQ(world->chunkHolds().strayHolders(*world), (std::vector{box, unregistered}));
		frame();
	}

	// A structure reshaped so its Location crosses into the next chunk while its outline still covers the first: the
	// first is held throughout, so it never unloads and loads again.
	TEST_F(ChunkHoldsTest, AReshapeKeepsTheChunksBothOutlinesCover) {
		const std::shared_ptr<world::ChunkChanges> changes = chunks->subscribe();
		const EntityID							   site = world->createEntity();
		setChunkHolder(
			*world, site, fromLanding(256.0F, 256.0F), {.kind = world::HoldKind::Site, .footprint = {.lower = {-1.0F, -1.0F}, .upper = {1.0F, 1.0F}}}
		);
		frame();
		ASSERT_TRUE(chunks->groundReady(kOrigin));
		std::ignore = changes->take();

		// Grown east over the border, its Location now east of it.
		setChunkHolder(
			*world, site, fromLanding(600.0F, 256.0F), {.kind = world::HoldKind::Site, .footprint = {.lower = {-400.0F, -1.0F}, .upper = {1.0F, 1.0F}}}
		);
		frame();
		for (const world::ChunkChange& change : changes->take()) {
			EXPECT_FALSE(change.coordinate == kOrigin && change.kind == world::ChunkChangeKind::Unloaded) << "the first chunk unloaded mid-reshape";
		}
		EXPECT_TRUE(chunks->heldBy(kOrigin, world::HoldKind::Site));
		EXPECT_TRUE(chunks->heldBy(kEast, world::HoldKind::Site));
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
	}

	namespace {

		constexpr const char* kBench = "Test_LongBench";

		// A parts item 20 m long east to west and half a metre deep.
		void registerLongBench() {
			assets::AssetDefinition bench;
			bench.defName = kBench;
			bench.assetType = assets::AssetType::Parts;
			bench.parts = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
			bench.partsColliders.push_back(
				{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-10.0F, -0.25F}, {10.0F, -0.25F}, {10.0F, 0.25F}, {-10.0F, 0.25F}}}
			);
			assets::AssetRegistry::Get().registerTestDefinition(bench);
		}

	} // namespace

	// Furniture turned so its body reaches across a border holds the chunk past it; a crate holds as a Crate until it
	// is installed, then as Furniture.
	TEST_F(ChunkHoldsTest, FurnitureTurnedAcrossABorderHoldsTheChunkPastIt) {
		registerLongBench();
		const world::ChunkCoordinate south = world::test::chunkAt(0, 1);
		const EntityID				 bench = world->createEntity();
		setPosition(*world, bench, fromLanding(256.0F, 505.0F)); // 7 m short of (0, 1)
		world->addComponent<Rotation>(bench, Rotation{0.0F});
		world->addComponent<Appearance>(bench, Appearance{kBench});
		package(*world, bench, Packaged{});
		EXPECT_TRUE(chunks->heldBy(kOrigin, world::HoldKind::Crate));
		EXPECT_FALSE(chunks->held(south)) << "lying east to west, it stays north of the border";

		// Installed where it lies, turned a quarter.
		install(*world, bench, fromLanding(256.0F, 505.0F), std::numbers::pi_v<float> * 0.5F);
		EXPECT_TRUE(chunks->heldBy(south, world::HoldKind::Furniture)) << "north to south, it reaches 3 m past the border";
		EXPECT_TRUE(chunks->heldBy(kOrigin, world::HoldKind::Furniture));
		EXPECT_FALSE(chunks->heldBy(kOrigin, world::HoldKind::Crate));
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
		frame();
		assets::AssetRegistry::Get().clearDefinitions();
	}

} // namespace ecs
