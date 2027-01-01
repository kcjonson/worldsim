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
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/MadeUpGround.h>

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <memory>
#include <numbers>
#include <set>
#include <vector>

namespace ecs {

	namespace {

		using world::ChunkCoordinate;
		using world::HoldKind;
		using world::globe::GroundChange;
		using world::globe::GroundChangeKind;
		using world::globe::GroundScope;

		/// A colonist's range: 30 m sight plus the 16 m buffer.
		constexpr float kColonistRange = 46.0F;

		const world::WorldPoint kMiddle = world::test::origin();
		const ChunkCoordinate	kHome = kMiddle.chunk();

		constexpr glm::dvec2 kEastward(1.0, 0.0);
		constexpr glm::dvec2 kNorthward(0.0, -1.0);

		// Where the chunk of the test place ends on the way from its middle, within a metre.
		world::WorldPoint borderToward(glm::dvec2 heading) {
			double meters = 0.0;
			while ((kMiddle + heading * meters).chunk() == kHome) {
				meters += 1.0;
			}
			return kMiddle + heading * meters;
		}

		// Ground that nobody holds yet, and a world whose holds go to it.
		class ChunkHoldsTest : public ::testing::Test {
		  protected:
			void SetUp() override { world->chunkHolds().attach(&keeper()); }

			world::globe::GroundKeeper& keeper() { return ground.keeper(); }

			EntityID addMover(world::WorldPoint at, float range = kColonistRange) {
				const EntityID entity = world->createEntity();
				setPosition(*world, entity, at);
				world->chunkHolds().holdAsMover(entity, at, range);
				return entity;
			}

			bool isHeld(ChunkCoordinate chunk, HoldKind kind) { return keeper().loader().isHeldBy(chunk, kind); }
			bool isHeld(ChunkCoordinate chunk) {
				return isHeld(chunk, HoldKind::View) || keeper().loader().isHeldByOtherThan(chunk, HoldKind::View);
			}
			bool isThere(ChunkCoordinate chunk) { return keeper().ground(chunk, GroundScope::Simulation) != nullptr; }

			std::set<ChunkCoordinate> chunksWithin(world::WorldPoint at, double meters) {
				const geometry::globe::Place place = at.place();
				std::set<ChunkCoordinate>	 out;
				for (const world::globe::ChunkNear& near : keeper().loader().near(std::span(&place, 1), meters)) {
					out.insert(near.name);
				}
				return out;
			}
			std::set<ChunkCoordinate> heldAbout(world::WorldPoint at) {
				std::set<ChunkCoordinate> out = chunksWithin(at, 2000.0);
				std::erase_if(out, [this](ChunkCoordinate chunk) { return !isHeld(chunk); });
				return out;
			}

			// The place so many metres from `chunk` on the way from its border through the middle of the test place's chunk.
			world::WorldPoint awayFrom(ChunkCoordinate chunk, world::WorldPoint border, double meters) {
				const glm::dvec2 inward = world::directionTo(border, kMiddle);
				double			 along = meters;
				while (chunksWithin(border + inward * along, meters).contains(chunk)) {
					along += 1.0;
				}
				return border + inward * along;
			}

			world::globe::test_support::MadeUpGround ground{world::WorldGrid::active().planet()};
			// Declared after the ground, so it gives its holds back first.
			std::unique_ptr<World> world = std::make_unique<World>();
		};

		std::size_t countOf(const std::vector<GroundChange>& changes, ChunkCoordinate chunk, GroundChangeKind kind) {
			return static_cast<std::size_t>(std::ranges::count(changes, GroundChange{chunk, kind}));
		}

	} // namespace

	// A mover pacing the border between two chunks a hundred times, out past its near range and back, has each made once:
	// it takes a chunk inside its near range and gives it back only past its far range.
	TEST_F(ChunkHoldsTest, PacingAChunkBorderMakesEachChunkOnce) {
		const world::WorldPoint border = borderToward(kEastward);
		const ChunkCoordinate	beyond = border.chunk();
		const auto				changes = keeper().subscribe(GroundScope::Simulation);
		const EntityID			mover = addMover(awayFrom(beyond, border, 126.0));
		keeper().finish();
		ASSERT_TRUE(isThere(beyond));
		const world::WorldPoint far = awayFrom(beyond, border, 212.0);
		const world::WorldPoint near = awayFrom(beyond, border, 12.0);
		for (int pass = 0; pass < 100; ++pass) {
			setPosition(*world, mover, pass % 2 == 0 ? far : near);
			keeper().finish();
		}
		const std::vector<GroundChange> happened = changes->take();
		for (const ChunkCoordinate chunk : {kHome, beyond}) {
			EXPECT_EQ(countOf(happened, chunk, GroundChangeKind::Ready), 1U);
			EXPECT_EQ(countOf(happened, chunk, GroundChangeKind::Dropped), 0U);
		}
	}

	// Two movers in one chunk: the chunk stays while one is left, and goes at the next update when the last does, no longer
	// placed, and its readers hear it.
	TEST_F(ChunkHoldsTest, AChunkStaysWhileOneOfItsMoversIsLeft) {
		const EntityID stays = addMover(kMiddle);
		const EntityID leaves = addMover(kMiddle + glm::dvec2(-6.0, -6.0));
		keeper().finish();
		const auto chunk = keeper().ground(kHome, GroundScope::Simulation);
		ASSERT_NE(chunk, nullptr);

		setPosition(*world, leaves, kMiddle + glm::dvec2(5000.0, 0.0));
		keeper().finish();
		EXPECT_EQ(keeper().ground(kHome, GroundScope::Simulation), chunk) << "the mover left behind keeps it";

		ASSERT_TRUE(keeper().markPlaced(kHome, keeper().version(kHome)));
		const auto changes = keeper().subscribe(GroundScope::Simulation);
		static_cast<void>(changes->take());
		world->destroyEntity(stays);
		keeper().update();
		EXPECT_FALSE(isThere(kHome)) << "the last mover gone, nothing holds it";
		EXPECT_FALSE(keeper().isPlaced(kHome, GroundScope::Simulation));
		EXPECT_EQ(countOf(changes->take(), kHome, GroundChangeKind::Dropped), 1U);
	}

	// Who follows the colonists' chunks hears of one when the first colonist comes near and when the last has gone, though a
	// building and the camera hold it all along.
	TEST_F(ChunkHoldsTest, AChunkIsTheColonistsFromTheFirstToComeToTheLastToGo) {
		const auto	   colonists = keeper().subscribe(GroundScope::Movers);
		const auto	   simulated = keeper().subscribe(GroundScope::Simulation);
		const EntityID building = world->createEntity();
		setChunkHolder(*world, building, kMiddle, {.kind = HoldKind::Building, .footprint = {.lower = {-1.0F, -1.0F}, .upper = {1.0F, 1.0F}}});
		keeper().hold({.kind = HoldKind::View, .outline = {kMiddle.place()}, .takeMeters = 1.0, .keepMeters = 1.0});
		keeper().finish();
		ASSERT_TRUE(keeper().markPlaced(kHome, keeper().version(kHome)));
		ASSERT_TRUE(isThere(kHome));
		EXPECT_TRUE(colonists->take().empty()) << "nobody has come";
		EXPECT_EQ(keeper().ground(kHome, GroundScope::Movers), nullptr);

		const world::WorldPoint faroff = kMiddle + glm::dvec2(5000.0, 0.0);
		const EntityID			first = addMover(faroff);
		const EntityID			second = addMover(faroff);
		keeper().finish();
		EXPECT_EQ(countOf(colonists->take(), kHome, GroundChangeKind::Ready), 0U);

		setPosition(*world, first, kMiddle);
		keeper().finish();
		const std::vector<GroundChange> come = colonists->take();
		EXPECT_EQ(countOf(come, kHome, GroundChangeKind::Ready), 1U);
		EXPECT_EQ(countOf(come, kHome, GroundChangeKind::Placed), 1U);
		EXPECT_NE(keeper().ground(kHome, GroundScope::Movers), nullptr);

		setPosition(*world, second, kMiddle);
		keeper().finish();
		setPosition(*world, first, faroff);
		keeper().finish();
		for (const GroundChange& change : colonists->take()) {
			EXPECT_NE(change.name, kHome) << "one of them was there throughout";
		}

		world->destroyEntity(second);
		keeper().finish();
		EXPECT_EQ(countOf(colonists->take(), kHome, GroundChangeKind::Dropped), 1U);
		EXPECT_EQ(keeper().ground(kHome, GroundScope::Movers), nullptr);
		EXPECT_TRUE(isHeld(kHome, HoldKind::Building));
		EXPECT_TRUE(isThere(kHome));
		const std::vector<GroundChange> all = simulated->take();
		EXPECT_EQ(countOf(all, kHome, GroundChangeKind::Ready), 1U);
		EXPECT_EQ(countOf(all, kHome, GroundChangeKind::Dropped), 0U) << "the building keeps it";
	}

	// A colonist holds every chunk that meets at a corner it stands near, and keeps each out to its far range. It takes some
	// a little early, up to the step it may go before its chunks are looked for again.
	TEST_F(ChunkHoldsTest, AColonistNearACornerHoldsTheChunksThatMeetThere) {
		std::set<ChunkCoordinate> meeting;
		world::WorldPoint		  corner;
		const world::globe::GroundChunks& chunks = keeper().chunks();
		for (const world::globe::MeshPoint& point : chunks.border(kHome)) {
			const world::WorldPoint at = chunks.mesh().place(point);
			if (std::set<ChunkCoordinate> here = chunksWithin(at, 0.0); here.size() > meeting.size()) {
				meeting = std::move(here);
				corner = at;
			}
		}
		ASSERT_GE(meeting.size(), 3U) << "test setup: a corner of the chunk";

		const glm::dvec2 inward = world::directionTo(corner, kMiddle);
		const EntityID	 colonist = addMover(corner + inward * 17.0);
		std::set<ChunkCoordinate> held = heldAbout(corner);
		EXPECT_EQ(held, chunksWithin(corner + inward * 17.0, world::kMoverNearFloorMeters));
		EXPECT_TRUE(std::ranges::includes(held, meeting));

		for (const double metersIn : {190.0, 250.0, 300.0, 400.0}) {
			const world::WorldPoint at = corner + inward * metersIn;
			setPosition(*world, colonist, at);
			constexpr double				kStepMeters = (world::kMoverFarFloorMeters - world::kMoverNearFloorMeters) / 8.0;
			std::set<ChunkCoordinate>		due = chunksWithin(at, world::kMoverNearFloorMeters);
			std::set<ChunkCoordinate>		allowed = chunksWithin(at, world::kMoverNearFloorMeters + kStepMeters);
			const std::set<ChunkCoordinate> kept = chunksWithin(at, world::kMoverFarFloorMeters);
			for (const ChunkCoordinate& chunk : held) {
				if (kept.contains(chunk)) {
					due.insert(chunk);
					allowed.insert(chunk);
				}
			}
			held = heldAbout(corner);
			EXPECT_TRUE(std::ranges::includes(held, due)) << metersIn << " m in from the corner";
			EXPECT_TRUE(std::ranges::includes(allowed, held)) << metersIn << " m in from the corner";
			if (metersIn < world::kMoverFarFloorMeters) {
				EXPECT_TRUE(std::ranges::includes(held, meeting)) << metersIn << " m in from the corner";
			}
		}
		EXPECT_FALSE(std::ranges::includes(held, meeting)) << "those past its far range are given back";
	}

	// A mover's ranges are its own: a colonist's are the floors, and one that sees farther (R = 250 m) takes chunks out to R
	// and keeps them out to 2R.
	TEST_F(ChunkHoldsTest, ALongSightedMoverHoldsOutToItsRange) {
		EXPECT_EQ(world::moverNearRange(kColonistRange), world::kMoverNearFloorMeters);
		EXPECT_EQ(world::moverFarRange(kColonistRange), world::kMoverFarFloorMeters);
		EXPECT_EQ(world::moverNearRange(250.0F), 250.0F);
		EXPECT_EQ(world::moverFarRange(250.0F), 500.0F);

		const world::WorldPoint border = borderToward(kEastward);
		const ChunkCoordinate	beyond = border.chunk();
		const world::WorldPoint start = awayFrom(beyond, border, 212.0);
		const EntityID			mover = addMover(start, 250.0F);
		EXPECT_TRUE(isHeld(beyond, HoldKind::Mover));
		EXPECT_TRUE(std::ranges::includes(heldAbout(start), chunksWithin(start, 250.0)));
		// It looks again each eighth of the way from taking to keeping, so it takes that much more.
		EXPECT_TRUE(std::ranges::includes(chunksWithin(start, 250.0 + 250.0 / 8.0), heldAbout(start))) << "and none farther";
		setPosition(*world, mover, awayFrom(beyond, border, 412.0));
		EXPECT_TRUE(isHeld(beyond, HoldKind::Mover)) << "a colonist drops it, 2R keeps it";
		setPosition(*world, mover, awayFrom(beyond, border, 505.0));
		EXPECT_FALSE(isHeld(beyond, HoldKind::Mover));
	}

	// A position written past setPosition leaves the holder's chunks behind; the end-of-tick check names it.
	TEST_F(ChunkHoldsTest, AWriteThatSkipsSetPositionIsCaught) {
		const world::WorldPoint faroff = kMiddle + glm::dvec2(5000.0, 0.0);
		const EntityID			mover = addMover(kMiddle);
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
		world->getComponent<Location>(mover)->point = faroff;
		EXPECT_EQ(world->chunkHolds().strayHolders(*world), std::vector{mover});
		// Nothing left running on a worker when the death test forks.
		keeper().finish();
		EXPECT_DEBUG_DEATH(world->update(0.016F), "a chunk holder moved without setPosition");
		setPosition(*world, mover, faroff);
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
	}

	// Holds taken before the world has ground go to it when it attaches, and back when it detaches.
	TEST_F(ChunkHoldsTest, AttachingMovesEveryHold) {
		world->chunkHolds().attach(nullptr);
		const EntityID mover = addMover(kMiddle);
		EXPECT_FALSE(isHeld(kHome));
		world->chunkHolds().attach(&keeper());
		EXPECT_TRUE(isHeld(kHome, HoldKind::Mover));
		world->chunkHolds().attach(nullptr);
		EXPECT_FALSE(isHeld(kHome));
		world->chunkHolds().attach(&keeper());
		world->chunkHolds().release(mover);
		EXPECT_FALSE(isHeld(kHome));
		EXPECT_FALSE(world->chunkHolds().holds(mover));
	}

	// A crate carried 2 km and set down: it holds where it lies, so its old chunk goes once the carrier's far range is past
	// it, and the chunk it is set down in is held.
	TEST_F(ChunkHoldsTest, ACrateCarriedFarAndSetDownHoldsWhereItLies) {
		const world::WorldPoint faroff = kMiddle + glm::dvec2(2000.0, 0.0);
		const EntityID			crate = world->createEntity();
		setPosition(*world, crate, kMiddle);
		package(*world, crate, Packaged{});
		const EntityID carrier = addMover(kMiddle);
		keeper().finish();
		ASSERT_TRUE(isHeld(kHome, HoldKind::Crate));

		// Carried, the crate's Location stays where it was lifted until it is set down.
		world->getComponent<Packaged>(crate)->beingCarried = true;
		setPosition(*world, carrier, faroff);
		keeper().finish();
		EXPECT_TRUE(isThere(kHome)) << "the crate's Location is still there";

		setPosition(*world, crate, faroff);
		keeper().finish();
		EXPECT_FALSE(isHeld(kHome));
		EXPECT_FALSE(isThere(kHome));
		EXPECT_TRUE(isHeld(faroff.chunk(), HoldKind::Crate));
		EXPECT_TRUE(isThere(faroff.chunk()));
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
	}

	// Removing the holding component without destroying its entity gives the hold back.
	TEST_F(ChunkHoldsTest, RemovingTheChunkHolderReleasesItsChunks) {
		const EntityID box = world->createEntity();
		setChunkHolder(*world, box, kMiddle, {.kind = HoldKind::Furniture, .footprint = {.lower = {-1.0F, -1.0F}, .upper = {1.0F, 1.0F}}});
		keeper().finish();
		ASSERT_TRUE(isHeld(kHome, HoldKind::Furniture));

		world->removeComponent<ChunkHolder>(box);
		EXPECT_TRUE(world->isAlive(box));
		EXPECT_FALSE(world->chunkHolds().holds(box));
		EXPECT_FALSE(isHeld(kHome));
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
	}

	// A ChunkHolder written past setChunkHolder holds nothing new; the end-of-tick check names it.
	TEST_F(ChunkHoldsTest, AFootprintWrittenPastSetChunkHolderIsCaught) {
		const EntityID box = world->createEntity();
		setChunkHolder(*world, box, kMiddle, {.kind = HoldKind::Furniture});
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
		world->getComponent<ChunkHolder>(box)->footprint.upper = {300.0F, 0.0F};
		EXPECT_EQ(world->chunkHolds().strayHolders(*world), std::vector{box});

		const EntityID unregistered = world->createEntity();
		setPosition(*world, unregistered, kMiddle);
		world->addComponent<ChunkHolder>(unregistered, ChunkHolder{});
		EXPECT_EQ(world->chunkHolds().strayHolders(*world), (std::vector{box, unregistered}));
	}

	// A structure reshaped so its Location crosses into the next chunk while its outline still covers the first: the first
	// is held throughout, so it is never dropped and made again.
	TEST_F(ChunkHoldsTest, AReshapeKeepsTheChunksBothOutlinesCover) {
		const world::WorldPoint border = borderToward(kEastward);
		const ChunkCoordinate	beyond = border.chunk();
		const auto				changes = keeper().subscribe(GroundScope::Simulation);
		const EntityID			site = world->createEntity();
		setChunkHolder(*world, site, kMiddle, {.kind = HoldKind::Site, .footprint = {.lower = {-1.0F, -1.0F}, .upper = {1.0F, 1.0F}}});
		keeper().finish();
		ASSERT_TRUE(isThere(kHome));

		// Grown over the border, its Location now past it.
		const world::WorldPoint past = border + world::directionTo(border, kMiddle) * -20.0;
		setChunkHolder(*world, site, past, {.kind = HoldKind::Site, .footprint = footprintAround(past, std::vector{kMiddle, past}, 1.0F)});
		keeper().finish();
		EXPECT_EQ(countOf(changes->take(), kHome, GroundChangeKind::Dropped), 0U);
		EXPECT_TRUE(isHeld(kHome, HoldKind::Site));
		EXPECT_TRUE(isHeld(beyond, HoldKind::Site));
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

	// Furniture turned so its body reaches across a border holds the chunk past it; a crate holds as a Crate until it is
	// installed, then as Furniture.
	TEST_F(ChunkHoldsTest, FurnitureTurnedAcrossABorderHoldsTheChunkPastIt) {
		registerLongBench();
		const world::WorldPoint border = borderToward(kNorthward);
		const ChunkCoordinate	beyond = border.chunk();
		const world::WorldPoint at = border + glm::dvec2(0.0, 7.0);
		const EntityID			bench = world->createEntity();
		setPosition(*world, bench, at);
		world->addComponent<Rotation>(bench, Rotation{0.0F});
		world->addComponent<Appearance>(bench, Appearance{kBench});
		package(*world, bench, Packaged{});
		EXPECT_TRUE(isHeld(kHome, HoldKind::Crate));
		EXPECT_FALSE(isHeld(beyond)) << "lying east to west, it stays south of the border";

		// Installed where it lies, turned a quarter.
		install(*world, bench, at, std::numbers::pi_v<float> * 0.5F);
		EXPECT_TRUE(isHeld(beyond, HoldKind::Furniture)) << "north to south, it reaches 3 m past the border";
		EXPECT_TRUE(isHeld(kHome, HoldKind::Furniture));
		EXPECT_FALSE(isHeld(kHome, HoldKind::Crate));
		EXPECT_TRUE(world->chunkHolds().strayHolders(*world).empty());
		assets::AssetRegistry::Get().clearDefinitions();
	}

} // namespace ecs
