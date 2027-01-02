#include "scenes/game/world/placement/PlacementSystem.h"
#include <construction/ConstructionPoints.test.h>

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/GroundRefusal.h"
#include "BaseShader.h"
#include "scenes/game/world/CreekWorldFixture.test.h"
#include "scenes/game/world/PlayerVisibilityFixture.test.h"

#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/AssetRegistry.test.h>
#include <assets/ConstructionRegistry.h>
#include <assets/TurnQuanta.h>
#include <assets/UseAreaRoom.h>
#include <assets/placement/PlacementExecutor.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <construction/ConstructionWorld.h>
#include <construction/DrawnAreas.h>
#include <construction/ItemClearance.h>
#include <fields/FieldEntity.h>
#include <ecs/ChunkHolding.h>
#include <core/Vec2i64.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/CreaturePose.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorldSource.h>
#include <ecs/components/Action.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Body.h>
#include <ecs/components/Location.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/ChainWiring.test.h>
#include <ecs/ClothesChange.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PlacedNothing.test.h>
#include <ecs/systems/UseRoom.h>
#include <ecs/components/ChunkHolder.h>
#include <world/coordinates/WorldGrid.h>
#include <ecs/systems/OpenLand.test.h>
#include <world/globe/MadeUpGround.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/rendering/InstancedEntityRenderer.h>
#include <world/rendering/PackagedLayout.h>
#include <world/rendering/PileLayout.h>
#include <world/rendering/TemplateBounds.h>

#include <ecs/ItemCounts.test.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <fields/FieldTestSupport.h>

namespace {

	using ecs::test::metersFromLanding;
	using ecs::test::pointFromLanding;
	using ecs::test::pointsFromLanding;
	using world_sim::testing::kSeenPoint;
	using world_sim::testing::kUnseenPoint;
	using world_sim::testing::kViewportHeight;
	using world_sim::testing::kViewportWidth;

	constexpr const char* kCrate = "Test_PlacementCrate";
	constexpr float		  kCrateHalfExtent = 3.0F;

	// A parts def whose body is a square `halfExtent` either side of its pivot, 0.8 m tall, with no use area.
	assets::AssetDefinition partsSquare(const char* defName, float halfExtent) {
		assets::AssetDefinition square;
		square.defName = defName;
		square.assetType = assets::AssetType::Parts;
		square.parts = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
		square.partsColliders.push_back(
			{.type = assets::CollisionShapeType::Polygon,
			 .pointsMeters = {{-halfExtent, -halfExtent}, {halfExtent, -halfExtent}, {halfExtent, halfExtent}, {-halfExtent, halfExtent}}}
		);
		return square;
	}

	class PlacementVisibilityTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			if (construction::tooCloseToPole(ecs::test::kLanding)) {
				GTEST_SKIP() << "nobody builds this near a pole";
			}
			assets::AssetRegistry::Get().registerTestDefinition(partsSquare(kCrate, kCrateHalfExtent));

			seen.world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			navigation = &seen.world.registerSystem<ecs::NavigationSystem>();
			seen.world.registerSystem<ecs::PlacedItemSystem>();
			navigation->setGround(ecs::testing::openLand());
			navigation->setPlacementData(&emptyPlacement.executor);
			const ecs::EntityID mesher = seen.world.createEntity();
			ecs::setPosition(seen.world, mesher, ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}));
			seen.world.addComponent<ecs::AgentRadius>(mesher, ecs::AgentRadius{});
			ecs::Memory memory;
			memory.sightRadius = 100.0F;
			seen.world.addComponent<ecs::Memory>(mesher, std::move(memory));
			seen.world.update(0.016F);
			navigation->finishPendingBuilds();

			placement = std::make_unique<world_sim::PlacementSystem>(world_sim::PlacementSystem::Args{
				.world = &seen.world, .camera = &seen.camera, .placementExecutor = nullptr, .navigation = navigation, .worldSeed = 7, .callbacks = {}
			});
			placement->selectBuildItem(kCrate);
		}

		void hover(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			hovered = screen;
			placement->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		}

		bool release() { return placement->handleRelease(hovered.x, hovered.y, kViewportWidth, kViewportHeight, false); }

		glm::vec2 hovered{0.0F, 0.0F};

		world_sim::testing::SeenWorld seen;
		ecs::EmptyPlacement			  emptyPlacement;
		ecs::NavigationSystem*		  navigation = nullptr;
		std::unique_ptr<world_sim::PlacementSystem> placement;
	};

} // namespace

TEST_F(PlacementVisibilityTest, GhostIsValidOnSeenGroundAndInvalidOnUnseenGround) {
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(kSeenPoint)));
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(kUnseenPoint))) << "the mesh reaches past what is seen";
	hover(kSeenPoint);
	EXPECT_TRUE(placement->ghostValid());
	hover(kUnseenPoint);
	EXPECT_FALSE(placement->ghostValid());
}

TEST_F(PlacementVisibilityTest, FootprintHalfOnUnseenGroundIsInvalid) {
	const glm::vec2 edge{world_sim::testing::kSeenRadiusMeters - 2.0F, 0.0F};
	ASSERT_TRUE(seen.visibility.isSeen(ecs::test::pointFromLanding(edge)));
	hover(edge);
	EXPECT_FALSE(placement->ghostValid());
}

TEST_F(PlacementVisibilityTest, ClickRefusesOnUnseenGroundAndPlacesOnSeenGround) {
	hover(kUnseenPoint);
	EXPECT_FALSE(release());
	EXPECT_EQ(placement->state(), world_sim::PlacementState::Placing);
	hover(kSeenPoint);
	EXPECT_TRUE(release());
}

// The dev verbs skip the explored rule: furniture is spawned on meshed, unseen, buildable ground the ghost refuses.
TEST_F(PlacementVisibilityTest, ADevSpawnOnUnseenMeshedGroundIsTaken) {
	assets::AssetDefinition shelf = partsSquare("Test_PlacementUnseenShelf", 0.4F);
	shelf.capabilities.storage = assets::StorageCapability{};
	assets::AssetRegistry::Get().registerTestDefinition(shelf);
	ASSERT_FALSE(seen.visibility.isSeen(ecs::test::pointFromLanding(kUnseenPoint)));
	const std::string refusal = world_sim::spawnGroundRefusal(*placement, navigation, shelf.defName, ecs::test::pointFromLanding({kUnseenPoint.x, kUnseenPoint.y}), 0);
	EXPECT_TRUE(refusal.empty()) << refusal;
	EXPECT_EQ(
		placement->refusalAt(shelf.defName, pointFromLanding({kUnseenPoint.x, kUnseenPoint.y}), 0, ecs::kInvalidEntity, world_sim::PlacementSystem::PlacementRules::Player),
		construction::PlacementRefusal::Unexplored
	) << "the player's rules refuse it";
}

// No furniture within 50 km of either pole, by the player or a dev verb; what a colonist lets go of there lies where they
// stand all the same.
TEST_F(PlacementVisibilityTest, NothingIsPlacedTooCloseToAPole) {
	using Rules = world_sim::PlacementSystem::PlacementRules;
	const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
	const auto					   placeFromPole = [&planet](double kilometers, double sign) {
		const double degrees = kilometers * 1e6 / static_cast<double>(planet.radiusMillimeters()) * 180.0 / std::numbers::pi;
		return world::WorldPoint(geometry::globe::placeAtLatitudeLongitude(planet, sign * (90.0 - degrees), 31.0));
	};
	for (const double sign : {1.0, -1.0}) {
		for (const Rules rules : {Rules::Player, Rules::Dev}) {
			EXPECT_EQ(placement->refusalAt(kCrate, placeFromPole(49.9, sign), 0, ecs::kInvalidEntity, rules), construction::PlacementRefusal::TooCloseToPole);
			EXPECT_NE(placement->refusalAt(kCrate, placeFromPole(50.1, sign), 0, ecs::kInvalidEntity, rules), construction::PlacementRefusal::TooCloseToPole);
		}
		const world::WorldPoint colonistAt = placeFromPole(49.9, sign);
		placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), colonistAt, colonistAt);
		std::uint32_t lying = 0;
		for (auto [entity, location, stack] : seen.world.view<ecs::Location, ecs::ResourceStack>()) {
			lying += world::distanceMeters(location.point, colonistAt) < 1.0 ? stack.quantity : 0U;
		}
		EXPECT_EQ(lying, 4U);
	}
	EXPECT_EQ(construction::placementRefusalLabel(construction::PlacementRefusal::TooCloseToPole), "The ground is unbuildable");
}

TEST_F(PlacementVisibilityTest, RevealTurnsTheRuleOff) {
	seen.visibility.setRevealed(true);
	hover(kUnseenPoint);
	EXPECT_TRUE(placement->ghostValid());
	EXPECT_TRUE(release());
}

namespace {

	using world_sim::testing::kCreekHalfWidthMeters;
	using world_sim::testing::kCreekY;

	constexpr const char* kBox = "Test_PlacementBox";
	constexpr float		  kBoxHalfExtent = 0.4F;

	// Nothing is set up in a stream a colonist could wade: the placement tool refuses a target whose
	// footprint touches the creek, the way it refuses water.
	class PlacementFordTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			if (construction::tooCloseToPole(ecs::test::kLanding)) {
				GTEST_SKIP() << "nobody builds this near a pole";
			}
			assets::AssetRegistry::Get().registerTestDefinition(partsSquare(kBox, kBoxHalfExtent));

			navigation = &meshWorld();
			// 40 px per metre, where the screen-pixel catch distances are the metres these cases were written for.
			seen.camera.setZoom(assets::kSnapTuningPixelsPerMeter / world_sim::testing::kPixelsPerMeter);
			placement = std::make_unique<world_sim::PlacementSystem>(world_sim::PlacementSystem::Args{
				.world = &seen.world, .camera = &seen.camera, .placementExecutor = nullptr, .navigation = navigation, .worldSeed = 7, .callbacks = {}
			});
			placement->selectBuildItem(kBox);
		}
		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		virtual ecs::NavigationSystem& meshWorld() { return world_sim::testing::meshCreekWorld(seen.world, emptyPlacement); }

		void hover(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			hovered = screen;
			placement->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		}

		bool release() { return placement->handleRelease(hovered.x, hovered.y, kViewportWidth, kViewportHeight, false); }

		glm::vec2 hovered{0.0F, 0.0F};

		const world_sim::DevLanding	  landing{ecs::test::kLanding};
		world_sim::testing::SeenWorld seen;
		ecs::EmptyPlacement			  emptyPlacement;
		ecs::NavigationSystem*		  navigation = nullptr;
		std::unique_ptr<world_sim::PlacementSystem> placement;
	};

} // namespace

TEST_F(PlacementFordTest, TargetInTheCreekIsRefusedAndBesideItIsPlaced) {
	const glm::vec2 inCreek{10.0F, kCreekY};
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(inCreek))) << "a colonist wades the creek";
	ASSERT_FALSE(navigation->isPointBuildableOnceCleared(pointFromLanding(inCreek))) << "the creek is a ford in the mesh";

	hover(inCreek);
	EXPECT_FALSE(placement->ghostValid());
	EXPECT_FALSE(release());
	EXPECT_EQ(placement->state(), world_sim::PlacementState::Placing);

	// The centre is on the bank, the footprint reaches into the creek.
	const glm::vec2 overhanging{10.0F, kCreekY + kCreekHalfWidthMeters + kBoxHalfExtent * 0.5F};
	ASSERT_TRUE(navigation->isAreaBuildableNow(pointsFromLanding({overhanging})));
	hover(overhanging);
	EXPECT_FALSE(placement->ghostValid()) << "the footprint is tested, not only its centre";

	const glm::vec2 onTheBank{10.0F, kCreekY + 2.0F};
	hover(onTheBank);
	EXPECT_TRUE(placement->ghostValid());
	EXPECT_TRUE(release());
}

// Moving an installed item re-packages it and picks its new spot with the same tool: a spot in the
// creek is refused and leaves it without a target, one on the bank becomes its target.
TEST_F(PlacementFordTest, MovingAnInstalledItemIntoTheCreekIsRefused) {
	placement->cancel();
	const ecs::EntityID item = seen.world.createEntity();
	ecs::setPosition(seen.world, item, ecs::test::pointFromLanding(glm::vec2{10.0F, kCreekY - 3.0F}));
	seen.world.addComponent<ecs::Packaged>(item, ecs::Packaged{std::nullopt, false});
	placement->beginRelocation(item, kBox);

	hover({10.0F, kCreekY});
	EXPECT_FALSE(placement->ghostValid());
	EXPECT_FALSE(release());
	EXPECT_FALSE(seen.world.getComponent<ecs::Packaged>(item)->targetPosition.has_value());

	const glm::vec2 onTheBank{10.0F, kCreekY + 2.0F};
	hover(onTheBank);
	ASSERT_TRUE(release());
	const std::optional<world::WorldPoint> target = seen.world.getComponent<ecs::Packaged>(item)->targetPosition;
	ASSERT_TRUE(target.has_value());
	EXPECT_LT(glm::distance(metersFromLanding(*target), onTheBank), 0.01F);
}

// A click straight after Move, with no pointer move and no update between, places at the click.
TEST_F(PlacementFordTest, AClickRightAfterMoveTakesTheClickedSpot) {
	placement->cancel();
	const ecs::EntityID item = seen.world.createEntity();
	ecs::setPosition(seen.world, item, ecs::test::pointFromLanding(glm::vec2{10.0F, kCreekY - 3.0F}));
	seen.world.addComponent<ecs::Packaged>(item, ecs::Packaged{std::nullopt, false});
	placement->beginRelocation(item, kBox);

	const glm::vec2 onTheBank{10.0F, kCreekY + 2.0F};
	const glm::vec2 click = seen.screenOf(onTheBank);
	ASSERT_TRUE(placement->handlePress(click.x, click.y, kViewportWidth, kViewportHeight));
	ASSERT_TRUE(placement->handleRelease(click.x, click.y, kViewportWidth, kViewportHeight, false));
	const std::optional<world::WorldPoint> target = seen.world.getComponent<ecs::Packaged>(item)->targetPosition;
	ASSERT_TRUE(target.has_value());
	EXPECT_LT(glm::distance(metersFromLanding(*target), onTheBank), 0.01F);
}

// The shipped box is set up by its body: refused where its front reaches the ford, accepted wholly on the bank.
TEST_F(PlacementFordTest, ShippedBoxReachingIntoTheFordIsRefusedAndOnTheBankIsAccepted) {
	const std::filesystem::path boxXml = test_support::repoRoot() / "assets" / "world" / "storage" / "StorageBox" / "StorageBox.xml";
	ASSERT_TRUE(std::filesystem::exists(boxXml)) << "the shipped StorageBox is not at " << boxXml.string();
	ASSERT_TRUE(assets::loadTestViewConfig()) << "a parts def is read under the view config";
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(boxXml.string(), assets::AssetChecks::Game));
	ASSERT_TRUE(world_sim::PlacementSystem::isPartsDef("StorageBox"));

	// Its lid reaches 0.27 m north and south of its pivot.
	const float bank = kCreekY + kCreekHalfWidthMeters;
	EXPECT_FALSE(placement->footprintBuildableNow("StorageBox", pointFromLanding({10.0F, bank + 0.15F}), 0));
	EXPECT_TRUE(placement->footprintBuildableNow("StorageBox", pointFromLanding({10.0F, bank + 0.5F}), 0));
}

// A storage container set up 3 km from every mover, as the dev spawn sets one up, holds its chunk: the chunk generates
// with nothing else near and stays once the camera has been over it and left.
TEST_F(PlacementFordTest, AFarStorageContainerHoldsItsChunkWithNoMoverNear) {
	ASSERT_TRUE(assets::loadTestViewConfig()) << "a parts def is read under the view config";
	const std::filesystem::path xml = test_support::repoRoot() / "assets" / "world" / "storage" / "StorageBox" / "StorageBox.xml";
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(xml.string(), assets::AssetChecks::Game));
	world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
	world::globe::GroundKeeper&				 keeper = ground.keeper();
	seen.world.chunkHolds().attach(&keeper);

	const world::WorldPoint at = ecs::test::pointFromLanding(glm::vec2{3000.0F, 3000.0F});
	const ecs::EntityID		box = placement->spawnEntity("StorageBox", at, 0);
	keeper.finish();
	const ecs::ChunkHolder* holder = seen.world.getComponent<ecs::ChunkHolder>(box);
	EXPECT_TRUE(holder != nullptr && holder->kind == world::HoldKind::Furniture);
	EXPECT_TRUE(keeper.loader().isHeldBy(at.chunk(), world::HoldKind::Furniture));
	EXPECT_NE(keeper.ground(at.chunk(), world::globe::GroundScope::Simulation), nullptr);

	const auto view = ground.stand(at.place(), 100.0, world::HoldKind::View);
	keeper.release(view);
	keeper.finish();
	EXPECT_NE(keeper.ground(at.chunk(), world::globe::GroundScope::Simulation), nullptr) << "the camera gone, the storage container keeps it";
	seen.world.chunkHolds().attach(nullptr);
}

// A plain piece of furniture, neither a station nor a storage container, holds the chunks under it as Furniture.
TEST_F(PlacementFordTest, PlainFurnitureHoldsItsChunk) {
	world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
	seen.world.chunkHolds().attach(&ground.keeper());
	const world::WorldPoint at = pointFromLanding({10.0F, kCreekY - 8.0F});
	const ecs::EntityID		box = placement->spawnEntity(kBox, at, 0);
	const ecs::ChunkHolder* holder = seen.world.getComponent<ecs::ChunkHolder>(box);
	EXPECT_TRUE(holder != nullptr && holder->kind == world::HoldKind::Furniture);
	EXPECT_TRUE(ground.keeper().loader().isHeldBy(at.chunk(), world::HoldKind::Furniture));
	EXPECT_TRUE(seen.world.chunkHolds().strayHolders(seen.world).empty());
	seen.world.chunkHolds().attach(nullptr);
}

// A storage container's rules start as the categories its definition lists, set up or still in its crate: the
// shipped Shelf takes an axe and nothing else here, the shipped Storage Box wood, berries, and shirts and no axe.
TEST_F(PlacementFordTest, AShippedStorageContainerStartsWithTheCategoriesItsDefinitionLists) {
	ASSERT_TRUE(assets::loadTestViewConfig()) << "a parts def is read under the view config";
	auto&						registry = assets::AssetRegistry::Get();
	const std::filesystem::path storage = test_support::repoRoot() / "assets" / "world" / "storage";
	for (const char* name : {"StorageBox", "Shelf"}) {
		ASSERT_TRUE(registry.loadDefinitions((storage / name / (std::string(name) + ".xml")).string(), assets::AssetChecks::Game)) << name;
	}

	using Categories = std::vector<assets::ItemCategory>;
	const auto startsWith = [this](ecs::EntityID container, const Categories& held, const char* what) {
		const ecs::StorageConfiguration* config = seen.world.getComponent<ecs::StorageConfiguration>(container);
		ASSERT_NE(config, nullptr) << what;
		Categories wildcards;
		for (const ecs::StorageRule& rule : config->rules) {
			EXPECT_TRUE(rule.isWildcard()) << what;
			wildcards.push_back(rule.category);
		}
		EXPECT_EQ(wildcards, held) << what;
		const auto holds = [&held](assets::ItemCategory category) {
			return std::ranges::find(held, category) != held.end();
		};
		EXPECT_EQ(config->acceptsItem("AxePrimitive", assets::ItemCategory::Tool), holds(assets::ItemCategory::Tool)) << what;
		EXPECT_EQ(config->acceptsItem("Wood", assets::ItemCategory::RawMaterial), holds(assets::ItemCategory::RawMaterial)) << what;
		EXPECT_EQ(config->acceptsItem("Berry", assets::ItemCategory::Food), holds(assets::ItemCategory::Food)) << what;
		EXPECT_EQ(config->acceptsItem("Shirt", assets::ItemCategory::Clothing), holds(assets::ItemCategory::Clothing)) << what;
	};
	const Categories	   shelf{assets::ItemCategory::Tool};
	const Categories	   storageBox{assets::ItemCategory::RawMaterial, assets::ItemCategory::Food, assets::ItemCategory::Clothing};
	const cedar::Vec2 bank{10.0F, kCreekY + 5.0F};
	startsWith(placement->spawnEntity("Shelf", ecs::test::pointFromLanding(bank), 0), shelf, "a Shelf set up");
	startsWith(placement->spawnCrate("Shelf", pointFromLanding({bank.x, bank.y})), shelf, "a Shelf in its crate");
	startsWith(placement->spawnEntity("StorageBox", ecs::test::pointFromLanding({bank.x + 4.0F, bank.y}), 0), storageBox, "a Storage Box set up");
	startsWith(placement->spawnCrate("StorageBox", pointFromLanding({bank.x + 4.0F, bank.y})), storageBox, "a Storage Box in its crate");
}

namespace {

	// The shipped TestPartsBox, a parts item 1.2 m by 0.6 m (rotatable-placed-items 14).
	void loadTestPartsBox() {
		const std::filesystem::path xml = test_support::repoRoot() / "assets" / "world" / "misc" / "TestPartsBox" / "TestPartsBox.xml";
		ASSERT_TRUE(assets::loadTestViewConfig()) << "a parts def is read under the view config";
		ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(xml.string(), assets::AssetChecks::Game));
		ASSERT_TRUE(world_sim::PlacementSystem::isPartsDef("TestPartsBox"));
	}

	// The shipped test station: a bench 1.2 m by 0.6 m worked only from a drawn strip 0.3 m to 1.1 m in front of it.
	void loadTestPartsStation() {
		ASSERT_TRUE(assets::loadTestViewConfig());
		ASSERT_TRUE(
			assets::AssetRegistry::Get().loadDefinitions(
				(test_support::repoRoot() / "assets" / "world" / "misc" / "TestPartsStation" / "TestPartsStation.xml").string(),
				assets::AssetChecks::Game
			)
		);
		ASSERT_NE(assets::AssetRegistry::Get().getDefinition("TestPartsStation"), nullptr);
	}

	// The shipped construction config, which the wall tests need; call it through ASSERT_NO_FATAL_FAILURE.
	void loadConstructionConfig() {
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	}

	const ecs::Rotation* placedRotation(ecs::World& world, const char* defName) {
		for (auto [entity, appearance, rotation] : world.view<ecs::Appearance, ecs::Rotation>()) {
			if (appearance.defName == defName) {
				return &rotation;
			}
		}
		return nullptr;
	}

} // namespace

// Q and E step the turn by the angle step, Alt by a degree; the item is placed at the turn shown, and the next
// placement of it starts there (rotatable-placed-items 14.1, 14.3).
TEST_F(PlacementFordTest, TurnKeysTurnTheItemAndItIsPlacedAtThatTurn) {
	loadTestPartsBox();
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	EXPECT_EQ(placement->ghostTurnQuanta(), 0U) << "front down the first time";
	hover({10.0F, kCreekY + 3.0F});
	EXPECT_TRUE(placement->handleTurnKey(1, false));
	EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(15.0));
	EXPECT_TRUE(placement->handleTurnKey(1, false));
	EXPECT_TRUE(placement->handleTurnKey(-1, true));
	EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(29.0));
	ASSERT_TRUE(placement->ghostValid());
	ASSERT_TRUE(release());

	const ecs::Rotation* rotation = placedRotation(seen.world, "TestPartsBox");
	ASSERT_NE(rotation, nullptr);
	EXPECT_EQ(assets::turnQuantaFromRadians(rotation->radians), assets::turnQuantaFromDegrees(29.0));

	placement->selectBuildItem("TestPartsBox");
	EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(29.0)) << "the last turn used for it";
}

// After a pick from a panel the pointer is still over the panel: nothing is drawn until it reaches the world, and the turn
// keys turn the item meanwhile.
TEST_F(PlacementFordTest, NoGhostIsDrawnUntilThePointerGivesItAPosition) {
	loadTestPartsBox();
	cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
	cedar::Primitives::setViewport(kViewportWidth, kViewportHeight);
	{
		const auto views = std::make_unique<worldview::InstancedEntityRenderer>();
		const auto drawn = [&] {
			cedar::Primitives::beginFrameStats();
			cedar::Primitives::beginFrame();
			placement->render(*views, kViewportWidth, kViewportHeight, 1.0F);
			cedar::Primitives::endFrame();
			return cedar::Primitives::getStats().triangleCount;
		};
		placement->selectBuildItem("TestPartsBox");
		EXPECT_EQ(drawn(), 0U);
		EXPECT_TRUE(placement->handleTurnKey(1, false));
		EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(15.0));
		EXPECT_FALSE(placement->ghostValid());
		EXPECT_EQ(drawn(), 0U);

		hover({10.0F, kCreekY + 3.0F});
		EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(15.0));
		EXPECT_GT(drawn(), 0U);
	}
	cedar::Primitives::shutdown();
}

// Whether the last placement was left or finished, a new pick's ghost has no position until the pointer moves.
TEST_F(PlacementFordTest, ANewPickForgetsWhereTheLastGhostStood) {
	hover({10.0F, kCreekY + 3.0F});
	ASSERT_TRUE(placement->ghostPosition().isSomewhere());
	placement->selectBuildItem(kBox);
	EXPECT_FALSE(placement->ghostPosition().isSomewhere()) << "picked over one being placed";

	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, ecs::test::pointFromLanding(glm::vec2{10.0F, kCreekY + 6.0F}));
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	placement->beginRelocation(crate, kBox);
	hover({10.0F, kCreekY + 3.0F});
	ASSERT_TRUE(release());
	ASSERT_FALSE(placement->isActive()) << "finished by the click, not cancelled";
	placement->beginRelocation(crate, kBox);
	EXPECT_FALSE(placement->ghostPosition().isSomewhere()) << "a crate's Place after it was given a spot";
}

// A wall built beside a still ghost reaches it on the next update: the construction world's revision is part of what
// a move settles on, so the ghost slides flush without the pointer moving.
TEST_F(PlacementFordTest, AWallBuiltBesideAStillGhostSlidesItOnTheNextUpdate) {
	loadTestPartsBox();
	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	construction::ConstructionWorld walls;
	placement->setConstructionWorld(&walls);
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	const glm::vec2 pivot{10.0F, kCreekY + 4.0F};
	hover(pivot);
	ASSERT_LT(glm::distance(glm::vec2{metersFromLanding(placement->ghostPosition()).x, metersFromLanding(placement->ghostPosition()).y}, pivot), 0.001F);

	// The box's back edge is 0.3 m north of its pivot; a 0.2 m wall whose south face is 0.15 m beyond it.
	const double centreline = static_cast<double>(pivot.y) - 0.3 - 0.15 - 0.1;
	ASSERT_TRUE(walls
					.commitSegment(
						construction::test::landingFrame(), geometry::quantize({pivot.x - 2.0F, static_cast<float>(centreline)}),
						geometry::quantize({pivot.x + 2.0F, static_cast<float>(centreline)}), "Wood", "Standard", construction::kInvalidFoundation, 0
					)
					.ok());
	hover(pivot);
	EXPECT_NEAR(metersFromLanding(placement->ghostPosition()).y, pivot.y - 0.15F, 0.002F) << "slid flush with the pointer still";
	placement->setConstructionWorld(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

// The flush slide's edge catch is 12 screen pixels, so a zoom under a still pointer settles the ghost again: a wall
// 0.5 m off is past the catch at 40 px per metre (0.3 m) and inside it at 8 (1.5 m).
TEST_F(PlacementFordTest, AZoomUnderAStillPointerSettlesTheFlushSlideAgain) {
	loadTestPartsBox();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld walls;
	placement->setConstructionWorld(&walls);
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	const glm::vec2 pivot{10.0F, kCreekY + 4.0F};
	// The box's back edge is 0.3 m north of its pivot; a 0.2 m wall whose south face is 0.5 m beyond it.
	const double centreline = static_cast<double>(pivot.y) - 0.3 - 0.5 - 0.1;
	ASSERT_TRUE(walls
					.commitSegment(
						construction::test::landingFrame(), geometry::quantize({pivot.x - 2.0F, static_cast<float>(centreline)}),
						geometry::quantize({pivot.x + 2.0F, static_cast<float>(centreline)}), "Wood", "Standard", construction::kInvalidFoundation, 0
					)
					.ok());
	hover(pivot);
	EXPECT_NEAR(metersFromLanding(placement->ghostPosition()).y, pivot.y, 0.002F) << "past the catch at 40 px per metre";
	seen.camera.setZoom(1.0F);
	hover(pivot);
	EXPECT_NEAR(metersFromLanding(placement->ghostPosition()).y, pivot.y - 0.5F, 0.002F) << "inside it at 8 px per metre";
	placement->setConstructionWorld(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

// A ghost over another item reads "Overlaps an item", installed or pending: the overlap is tested before the ground,
// which the installed item's collider in the mesh also refuses. A box flush against another is placeable. A still ghost
// learns of a target given under it on the next update, through the placed items' revision (rotatable-placed-items
// 11.3, 14.2).
TEST_F(PlacementFordTest, AGhostOverAnotherItemIsRefusedWithItsReason) {
	loadTestPartsBox();
	placement->cancel();
	const cedar::Vec2 boxAt{10.0F, kCreekY + 4.0F};
	placement->spawnEntity("TestPartsBox", ecs::test::pointFromLanding(boxAt), assets::turnQuantaFromDegrees(45.0));
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	placement->selectBuildItem("TestPartsBox");

	hover({boxAt.x + 0.3F, boxAt.y});
	EXPECT_FALSE(placement->ghostValid());
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OverlapsItem);
	EXPECT_FALSE(release());

	const cedar::Vec2 squareAt{boxAt.x - 4.0F, boxAt.y};
	placement->spawnEntity("TestPartsBox", ecs::test::pointFromLanding(squareAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	hover({squareAt.x + 1.2F, squareAt.y});
	EXPECT_TRUE(placement->ghostValid()) << "flush against a box in the mesh";

	const glm::vec2		crateTarget{boxAt.x, boxAt.y + 3.0F};
	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, ecs::test::pointFromLanding(glm::vec2{boxAt.x - 6.0F, boxAt.y}));
	seen.world.addComponent<ecs::Appearance>(crate, ecs::Appearance{"TestPartsBox"});
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{.targetPosition = pointFromLanding(crateTarget)});
	seen.world.update(0.016F);
	hover({crateTarget.x + 0.3F, crateTarget.y});
	EXPECT_FALSE(placement->ghostValid());
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OverlapsItem);

	const glm::vec2 clear{boxAt.x + 4.0F, boxAt.y};
	hover(clear);
	ASSERT_TRUE(placement->ghostValid());
	EXPECT_EQ(placement->ghostRefusal(), std::nullopt);
	// A target moves nothing in the mesh, so only the index's revision can tell the still ghost.
	seen.world.getComponent<ecs::Packaged>(crate)->targetPosition = pointFromLanding(clear);
	hover(clear);
	EXPECT_TRUE(placement->ghostValid()) << "the index has not seen it before the update";
	seen.world.update(0.016F);
	hover(clear);
	EXPECT_FALSE(placement->ghostValid()) << "settled again with the pointer still";
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OverlapsItem);
}

// A body across a wall, blueprint or built, reads "A wall is in the way"; a blueprint wall drawn through a still ghost
// reaches it on the next move through the construction world's version.
TEST_F(PlacementFordTest, AGhostAcrossAWallIsRefused) {
	loadTestPartsBox();
	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	construction::ConstructionWorld walls;
	placement->setConstructionWorld(&walls);
	const glm::vec2 pivot{10.0F, kCreekY + 4.0F};
	const auto		wallThrough = [&](glm::vec2 point) {
		 ASSERT_TRUE(walls
						 .commitSegment(
							 construction::test::landingFrame(), geometry::quantize({point.x - 3.0F, point.y}), geometry::quantize({point.x + 3.0F, point.y}), "Wood", "Standard",
							 construction::kInvalidFoundation, 0
						 )
						 .ok());
	};
	wallThrough(pivot);
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	hover({pivot.x, pivot.y});
	EXPECT_FALSE(placement->ghostValid());
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::WallInTheWay);

	const glm::vec2 still{pivot.x, pivot.y + 2.0F};
	hover(still);
	ASSERT_TRUE(placement->ghostValid());
	wallThrough(still);
	hover(still);
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::WallInTheWay) << "a blueprint wall beside a still ghost";
	placement->setConstructionWorld(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

// A body on the part of a built floor a pending removal is taking off reads "Being removed", ahead of the ground rule;
// one standing on the floor that stays is fine.
TEST_F(PlacementFordTest, AGhostOnAPartBeingRemovedIsRefused) {
	loadTestPartsBox();
	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	construction::ConstructionWorld floors;
	placement->setConstructionWorld(&floors);
	const glm::vec2 corner{6.0F, kCreekY + 2.0F};
	const auto		millimetres = [&](float x, float y) {
		 return geometry::quantize({corner.x + x, corner.y + y});
	};
	const auto floor =
		construction::test::commitFoundation(floors, construction::test::points(geometry::Ring{millimetres(0, 0), millimetres(8, 0), millimetres(8, 8), millimetres(0, 8)}), "Wood");
	ASSERT_TRUE(floor.ok());
	ASSERT_TRUE(floors.setState(floor.id, construction::FoundationState::Built));
	ASSERT_TRUE(construction::test::commitRemoval(
					floors,
					floor.id,
					construction::test::points(geometry::Ring{millimetres(4, 4), millimetres(8, 4), millimetres(8, 8), millimetres(4, 8)}),
					construction::test::points(geometry::Ring{
						millimetres(0, 0), millimetres(8, 0), millimetres(8, 4), millimetres(4, 4), millimetres(4, 8), millimetres(0, 8)
					})
	)
					.ok());
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	hover({corner.x + 6.0F, corner.y + 6.0F});
	EXPECT_FALSE(placement->ghostValid());
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::BeingRemoved);
	hover({corner.x + 2.0F, corner.y + 2.0F});
	EXPECT_TRUE(placement->ghostValid()) << "on the floor that stays";

	// An item standing on the kept floor, moved onto the part, is refused the same way.
	const ecs::EntityID standing = placement->spawnEntity("TestPartsBox", ecs::test::pointFromLanding({corner.x + 2.0F, corner.y + 2.0F}), 0);
	EXPECT_EQ(
		placement->refusalAt(
			"TestPartsBox", pointFromLanding({corner.x + 6.0F, corner.y + 6.0F}), 0, standing, world_sim::PlacementSystem::PlacementRules::Player
		),
		construction::PlacementRefusal::BeingRemoved
	);
	placement->setConstructionWorld(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

// Nothing new is set up on a field. One is drawn over what stands there, or is waiting to be set up there, all the same.
TEST_F(PlacementFordTest, AGhostOnAFieldIsRefusedByItsName) {
	loadTestPartsBox();
	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	const construction::ConstructionWorld floors;
	fields::FieldStore					  store(fields::test::kRules);
	const construction::DrawnAreas		  areas(floors, store);
	placement->setDrawnAreas(&areas);
	const glm::vec2		corner{6.0F, kCreekY + 2.0F};
	const glm::vec2		target = corner + glm::vec2{2.0F, 2.0F};
	const ecs::EntityID standing = placement->spawnEntity("TestPartsBox", pointFromLanding(corner + glm::vec2{6.0F, 2.0F}), 0);
	const ecs::EntityID crate = placement->spawnEntity("TestPartsBox", pointFromLanding(corner + glm::vec2{-4.0F, 2.0F}), 0);
	ecs::package(seen.world, crate, ecs::Packaged{.targetPosition = pointFromLanding(target)});
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	const glm::vec2 free = corner + glm::vec2{5.0F, 6.0F};
	hover(free);
	ASSERT_TRUE(placement->ghostValid());

	const auto square = [&corner](float side) {
		return geometry::Ring{
			geometry::quantize(corner), geometry::quantize(corner + glm::vec2{side, 0.0F}), geometry::quantize(corner + glm::vec2{side, side}),
			geometry::quantize(corner + glm::vec2{0.0F, side})
		};
	};
	ASSERT_EQ(fields::makeField(seen.world, store, areas, construction::test::landingFrame(), square(8.0F), 0).refusal, "");
	hover(free);
	EXPECT_FALSE(placement->ghostValid()) << "settled again with the pointer still";
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OnField);
	EXPECT_EQ(placement->ghostRefusalLabel(), "Overlaps Field 1");
	EXPECT_FALSE(release());
	hover(corner + glm::vec2{8.7F, 6.0F});
	EXPECT_TRUE(placement->ghostValid()) << "beside it";

	// The placing ordered before the field, by a colonist beside the crate. The chains outlive the world, whose actions read them.
	static ecs::testing::WiredChains chains = ecs::testing::WiredChains::of(
		ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
	);
	ASSERT_TRUE(chains.errors.empty()) << chains.errors.front();
	seen.world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions());
	ecs::testing::wireChains(seen.world, ecs::testing::shippedEntries(), chains);
	const ecs::EntityID colonist = seen.addColonist(corner + glm::vec2{-4.0F, 2.0F}, 10.0F);
	seen.world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
	seen.world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
	seen.world.addComponent<ecs::Task>(colonist, ecs::Task{});
	seen.world.addComponent<ecs::Action>(colonist, ecs::Action{});
	ecs::ChainTarget lifted;
	lifted.identity = ecs::EntityKey{crate};
	lifted.position = seen.world.getComponent<ecs::Location>(crate)->point;
	lifted.goal = lifted.position;
	ecs::ChainTarget spot;
	spot.identity = ecs::PointPlace{};
	spot.position = pointFromLanding(target);
	spot.goal = spot.position;
	ASSERT_EQ(
		ecs::testing::startChainAt(
			seen.world, ecs::testing::shippedEntries(), colonist, "place_packaged", 0,
			{.target = lifted, .destination = spot, .entryKind = ecs::ChainEntryKind::Work}
		),
		ecs::ChainRun::Running
	);
	seen.world.update(0.1F);
	seen.world.update(2.0F);
	ASSERT_EQ(seen.world.getComponent<ecs::Inventory>(colonist)->carryingPackagedEntity, static_cast<std::uint64_t>(crate));
	// Nothing here walks him, so he is put at the spot.
	ecs::setPosition(seen.world, colonist, pointFromLanding(target));
	auto* task = seen.world.getComponent<ecs::Task>(colonist);
	task->state = ecs::TaskState::Arrived;
	task->targetPosition = pointFromLanding(target);
	seen.world.getComponent<ecs::Action>(colonist)->clear();
	seen.world.update(0.1F);
	seen.world.update(2.0F);
	EXPECT_FALSE(seen.world.hasComponent<ecs::Packaged>(crate)) << "set up on the field";
	EXPECT_EQ(seen.world.getComponent<ecs::Location>(crate)->point, pointFromLanding(target));
	EXPECT_TRUE(seen.world.isAlive(standing));
	placement->setDrawnAreas(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

// The flush slide is not taken when it would move a ghost from a spot it can stand on to one it can't: a wall in the
// creek with its face 0.1 m out from the bank would slide the box's back edge into the water.
TEST_F(PlacementFordTest, AFlushSlideOntoRefusedGroundIsNotTaken) {
	loadTestPartsBox();
	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	construction::ConstructionWorld walls;
	placement->setConstructionWorld(&walls);
	const float bank = kCreekY + kCreekHalfWidthMeters;
	// A 0.2 m wall: its south face at bank - 0.1.
	ASSERT_TRUE(walls
					.commitSegment(
						construction::test::landingFrame(), geometry::quantize({6.0F, bank - 0.2F}), geometry::quantize({14.0F, bank - 0.2F}), "Wood", "Standard",
						construction::kInvalidFoundation, 0
					)
					.ok());
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	// The box's back edge 0.15 m south of the bank, 0.25 m from the face: within the slide's reach.
	const glm::vec2 pointer{10.0F, bank + 0.15F + 0.3F};
	hover(pointer);
	EXPECT_TRUE(placement->ghostValid());
	EXPECT_NEAR(metersFromLanding(placement->ghostPosition()).y, pointer.y, 0.001F) << "not slid into the creek";
	EXPECT_EQ(placement->refusalAt("TestPartsBox", pointFromLanding({pointer.x, bank - 0.1F + 0.3F}), 0, ecs::kInvalidEntity, world_sim::PlacementSystem::PlacementRules::Player), construction::PlacementRefusal::NotBuildableGround)
		<< "where the slide would have put it";
	placement->setConstructionWorld(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

// Press fixes the position; past the click distance the front follows the pointer, snapped to the step; a release after
// the turn began places nothing and a click places.
TEST_F(PlacementFordTest, PressAndDragTurnsTheFrontToThePointer) {
	loadTestPartsBox();
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	const glm::vec2 pivot{10.0F, kCreekY + 3.0F};
	const glm::vec2 pressAt = seen.screenOf(pivot);
	ASSERT_TRUE(placement->handlePress(pressAt.x, pressAt.y, kViewportWidth, kViewportHeight));
	placement->handleMouseMove(pressAt.x + 2.0F, pressAt.y, kViewportWidth, kViewportHeight, false);
	EXPECT_EQ(placement->ghostTurnQuanta(), 0U) << "within the click distance";

	const glm::vec2 rightAndALittleDown = seen.screenOf(pivot + glm::vec2{2.0F, 0.2F});
	placement->handleMouseMove(rightAndALittleDown.x, rightAndALittleDown.y, kViewportWidth, kViewportHeight, false);
	EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(270.0)) << "front to the right, snapped";
	EXPECT_LT(glm::distance(glm::vec2{metersFromLanding(placement->ghostPosition()).x, metersFromLanding(placement->ghostPosition()).y}, pivot), 0.01F) << "stays at the press";
	placement->handleMouseMove(rightAndALittleDown.x, rightAndALittleDown.y, kViewportWidth, kViewportHeight, true);
	EXPECT_NE(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(270.0)) << "Alt: the raw direction";

	const uint32_t rawTurn = placement->ghostTurnQuanta();
	EXPECT_FALSE(placement->handleRelease(rightAndALittleDown.x, rightAndALittleDown.y, kViewportWidth, kViewportHeight, true)) << "the release of a turning drag places nothing";
	EXPECT_TRUE(placement->isActive());
	EXPECT_EQ(placement->ghostTurnQuanta(), rawTurn) << "the turn stays";
	EXPECT_EQ(placedRotation(seen.world, "TestPartsBox"), nullptr);

	// Back in ordinary placement the ghost follows the pointer at that turn, and a plain click places it there.
	const glm::vec2 elsewhere = seen.screenOf(pivot + glm::vec2{0.0F, 3.0F});
	placement->handleMouseMove(elsewhere.x, elsewhere.y, kViewportWidth, kViewportHeight, false);
	EXPECT_EQ(placement->ghostTurnQuanta(), rawTurn);
	ASSERT_TRUE(placement->handlePress(elsewhere.x, elsewhere.y, kViewportWidth, kViewportHeight));
	placement->handleMouseMove(elsewhere.x + 2.0F, elsewhere.y, kViewportWidth, kViewportHeight, false);
	ASSERT_TRUE(placement->handleRelease(elsewhere.x + 2.0F, elsewhere.y, kViewportWidth, kViewportHeight, false)) << "a click places";
	const ecs::Rotation* rotation = placedRotation(seen.world, "TestPartsBox");
	ASSERT_NE(rotation, nullptr);
	EXPECT_NEAR(static_cast<double>(assets::turnQuantaFromRadians(rotation->radians)) / 100.0, 275.7, 0.1);
}

// A release carries its own position: no move call between the press and the release is needed to see the turn.
TEST_F(PlacementFordTest, ReleaseWithoutAMoveSeesTheClickOrTheTurn) {
	loadTestPartsBox();
	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	const glm::vec2 pivot{10.0F, kCreekY + 3.0F};
	const glm::vec2 pressAt = seen.screenOf(pivot);
	ASSERT_TRUE(placement->handlePress(pressAt.x, pressAt.y, kViewportWidth, kViewportHeight));
	EXPECT_TRUE(placement->handleRelease(pressAt.x, pressAt.y, kViewportWidth, kViewportHeight, false)) << "a click places";

	placement->cancel();
	placement->selectBuildItem("TestPartsBox");
	ASSERT_TRUE(placement->handlePress(pressAt.x, pressAt.y, kViewportWidth, kViewportHeight));
	const glm::vec2 farAway = seen.screenOf(pivot + glm::vec2{2.0F, 0.0F});
	EXPECT_FALSE(placement->handleRelease(farAway.x, farAway.y, kViewportWidth, kViewportHeight, false)) << "a drag released far away places nothing";
	EXPECT_TRUE(placement->isActive());
	EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(270.0)) << "the turn stays";
}

// A pick takes over from the item being placed: the ghost is the new item's, and the click places that one alone.
TEST_F(PlacementFordTest, PickingAnotherItemWhileOneIsBeingPlacedPlacesTheNewOne) {
	loadTestPartsBox();
	ASSERT_EQ(placement->selectedDefName(), kBox);
	placement->selectBuildItem("TestPartsBox");
	EXPECT_EQ(placement->selectedDefName(), "TestPartsBox");
	hover({10.0F, kCreekY + 3.0F});
	ASSERT_TRUE(release());
	EXPECT_NE(placedRotation(seen.world, "TestPartsBox"), nullptr);
	EXPECT_EQ(placedRotation(seen.world, kBox), nullptr);
}

// A new item stays on the pointer at its turn after each click, so several go down in a row, none on the spot just taken,
// until Escape; a crate's spot ends placement after one.
TEST_F(PlacementFordTest, ANewItemStaysOnThePointerOncePlacedAndACrateDoesNot) {
	hover({10.0F, kCreekY + 3.0F});
	ASSERT_TRUE(placement->handleTurnKey(1, false));
	const uint32_t turn = placement->ghostTurnQuanta();
	ASSERT_NE(turn, 0U);
	for (const float x : {10.0F, 13.0F, 16.0F}) {
		hover({x, kCreekY + 3.0F});
		ASSERT_TRUE(release()) << "at x " << x;
		EXPECT_EQ(placement->state(), world_sim::PlacementState::Placing);
		EXPECT_EQ(placement->selectedDefName(), kBox);
		EXPECT_EQ(placement->ghostTurnQuanta(), turn);
		EXPECT_TRUE(placement->ghostPosition().isSomewhere()) << "kept between placings";
		EXPECT_FALSE(release()) << "a second click on the spot just taken";
		hover({x, kCreekY + 3.0F});
		EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OverlapsItem) << "the pointer still";
	}
	size_t placed = 0;
	for (auto [entity, appearance] : seen.world.view<ecs::Appearance>()) {
		placed += appearance.defName == kBox ? 1U : 0U;
	}
	EXPECT_EQ(placed, 3U);
	placement->cancel();
	EXPECT_FALSE(placement->isActive());

	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, ecs::test::pointFromLanding({16.0F, kCreekY + 8.0F}));
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	placement->beginRelocation(crate, kBox);
	hover({13.0F, kCreekY + 6.0F});
	ASSERT_TRUE(release());
	EXPECT_FALSE(placement->isActive()) << "a crate is one item";
}

TEST_F(PlacementFordTest, ASpotChosenForACrateIsTakenBeforeAnyUpdate) {
	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, ecs::test::pointFromLanding({16.0F, kCreekY + 8.0F}));
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	placement->beginRelocation(crate, kBox);
	const glm::vec2 spot{13.0F, kCreekY + 6.0F};
	hover(spot);
	ASSERT_TRUE(release());

	placement->selectBuildItem(kBox);
	hover(spot);
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OverlapsItem);
	EXPECT_FALSE(release());
}

// With no update between: a spot given up, by a cancel or for another, is free at once, and a crate's own is never in its way.
TEST_F(PlacementFordTest, ASpotACrateNoLongerGoesToIsFreeBeforeAnyUpdate) {
	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, ecs::test::pointFromLanding({16.0F, kCreekY + 8.0F}));
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	const auto pick = [&](glm::vec2 spot) {
		placement->beginRelocation(crate, kBox);
		hover(spot);
		return release();
	};
	const auto refusedOn = [&](glm::vec2 spot) {
		placement->selectBuildItem(kBox);
		hover(spot);
		return placement->ghostRefusal();
	};
	const glm::vec2 first{10.0F, kCreekY + 3.0F};
	const glm::vec2 second{13.0F, kCreekY + 6.0F};
	ASSERT_TRUE(pick(first));
	placement->cancelInstall(crate);
	EXPECT_EQ(refusedOn(first), std::nullopt);

	ASSERT_TRUE(pick(second));
	EXPECT_EQ(refusedOn(first), std::nullopt);
	EXPECT_EQ(refusedOn(second), construction::PlacementRefusal::OverlapsItem);

	EXPECT_TRUE(pick(second + glm::vec2{0.2F, 0.0F})) << "over its own spot";
	ASSERT_TRUE(pick(first));
	EXPECT_EQ(refusedOn(second), std::nullopt) << "picked elsewhere with no cancel";
	EXPECT_EQ(refusedOn(first), construction::PlacementRefusal::OverlapsItem);
}

// Packed up in one pause, two installed items each go where the other stood: neither the index nor the ground the mesh
// still has them on is in the way, of a body or of the room to use one.
TEST_F(PlacementFordTest, TwoInstalledItemsSwapPlacesBeforeAnyUpdate) {
	loadTestPartsBox();
	loadTestPartsStation();
	placement->cancel();
	const glm::vec2		boxAt{10.0F, kCreekY + 3.0F};
	const glm::vec2		stationAt{14.0F, kCreekY + 5.0F};
	const ecs::EntityID box = placement->spawnEntity("TestPartsBox", pointFromLanding(boxAt), 0);
	const ecs::EntityID station = placement->spawnEntity("TestPartsStation", pointFromLanding(stationAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	navigation->finishPendingBuilds();
	ASSERT_TRUE(navigation->placedObstacleInNavMesh(box) && navigation->placedObstacleInNavMesh(station));
	const auto pick = [this](ecs::EntityID item, const char* defName, glm::vec2 spot) {
		placement->beginRelocation(item, defName);
		hover(spot);
		EXPECT_EQ(placement->ghostRefusal(), std::nullopt) << defName;
		return release();
	};

	ecs::package(seen.world, box, ecs::Packaged{});
	// The box's body lay under the station's strip here.
	EXPECT_EQ(
		placement->refusalAt("TestPartsStation", pointFromLanding(boxAt - glm::vec2{0.0F, 0.75F}), 0, station, world_sim::PlacementSystem::PlacementRules::Player),
		std::nullopt
	);
	ecs::package(seen.world, station, ecs::Packaged{});
	EXPECT_TRUE(pick(box, "TestPartsBox", stationAt));
	EXPECT_TRUE(pick(station, "TestPartsStation", boxAt));

	placement->selectBuildItem("TestPartsBox");
	hover(stationAt);
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OverlapsItem) << "taken again";

	// The ground under the old bodies opens as the patches land.
	const ecs::PlacedItemIndex& items = seen.world.getSystem<ecs::PlacedItemSystem>().items();
	for (int tick = 0; tick < 4; ++tick) {
		seen.world.update(0.016F);
	}
	for (const ecs::EntityID item : {box, station}) {
		const ecs::PlacedItemIndex::Entry* target = items.find(item);
		ASSERT_NE(target, nullptr);
		EXPECT_TRUE(target->pending);
		EXPECT_EQ(target->use, ecs::UseState::Usable) << target->defName;
	}
}

// Removed in a pause, a spot leaves the ground it was on free before any update.
TEST_F(PlacementFordTest, AnItemGoesWhereARemovedSpotWasBeforeAnyUpdate) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(
		assets::AssetRegistry::Get().loadDefinitions(
			(test_support::repoRoot() / "assets" / "world" / "beds" / "SleepingSpot" / "SleepingSpot.xml").string(), assets::AssetChecks::Game
		)
	);
	placement->cancel();
	const glm::vec2		at{10.0F, kCreekY + 3.0F};
	const ecs::EntityID spot = placement->spawnEntity("SleepingSpot", pointFromLanding(at), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	navigation->finishPendingBuilds();
	placement->selectBuildItem("SleepingSpot");
	hover(at);
	ASSERT_NE(placement->ghostRefusal(), std::nullopt);

	// As GameSimulation::takeApart removes it.
	seen.world.getSystem<ecs::PlacedItemSystem>().items().takeOut(spot);
	ecs::destroyWorldEntity(seen.world, spot);
	hover(at);
	EXPECT_EQ(placement->ghostRefusal(), std::nullopt);
	EXPECT_TRUE(release());
}

// Set up and moved on in one pause, a new item leaves the spot it was first put on free, for itself and for another.
TEST_F(PlacementFordTest, AnItemPlacedAndMovedBeforeAnyUpdateFreesItsFirstSpot) {
	loadTestPartsBox();
	placement->cancel();
	const glm::vec2 first{10.0F, kCreekY + 3.0F};
	const glm::vec2 second{14.0F, kCreekY + 5.0F};
	const auto		put = [this](glm::vec2 spot) {
		 hover(spot);
		 EXPECT_EQ(placement->ghostRefusal(), std::nullopt);
		 return release();
	};
	placement->selectBuildItem("TestPartsBox");
	ASSERT_TRUE(put(first));
	placement->cancel();
	ecs::EntityID item = ecs::kInvalidEntity;
	for (auto [entity, appearance] : seen.world.view<ecs::Appearance>()) {
		item = appearance.defName == "TestPartsBox" ? entity : item;
	}
	ASSERT_NE(item, ecs::kInvalidEntity);

	ecs::package(seen.world, item, ecs::Packaged{});
	placement->beginRelocation(item, "TestPartsBox");
	hover(first + glm::vec2{0.2F, 0.0F});
	EXPECT_EQ(placement->ghostRefusal(), std::nullopt) << "over its own first spot";
	EXPECT_TRUE(put(second));
	placement->selectBuildItem("TestPartsBox");
	EXPECT_TRUE(put(first));
	hover(second);
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OverlapsItem);
}

// An item packed up with a target, as the dev verb does, takes the target's spot at once.
TEST_F(PlacementFordTest, ATargetGivenAsAnItemIsPackedUpIsTakenBeforeAnyUpdate) {
	loadTestPartsBox();
	const glm::vec2		spot{13.0F, kCreekY + 6.0F};
	const ecs::EntityID crate = placement->spawnEntity("TestPartsBox", pointFromLanding({16.0F, kCreekY + 8.0F}), 0);
	ecs::package(seen.world, crate, ecs::Packaged{.targetPosition = pointFromLanding(spot), .targetRotation = 0.0F});
	placement->selectBuildItem("TestPartsBox");
	hover(spot);
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::OverlapsItem);
}

// Cancel takes back the spot a crate was to be installed at, and the pick of another for it; the crate stays where it lies
// and can be placed again.
TEST_F(PlacementFordTest, CancellingAnInstallLeavesTheCrateToBePlacedAgain) {
	placement->cancel();
	const world::WorldPoint lies = ecs::test::pointFromLanding(glm::vec2{10.0F, kCreekY + 6.0F});
	const ecs::EntityID		item = seen.world.createEntity();
	ecs::setPosition(seen.world, item, lies);
	seen.world.addComponent<ecs::Appearance>(item, ecs::Appearance{kBox, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	seen.world.addComponent<ecs::Packaged>(item, ecs::Packaged{});
	const ecs::Packaged& packaged = *seen.world.getComponent<ecs::Packaged>(item);
	const auto			 place = [&] {
		placement->beginRelocation(item, kBox);
		hover({10.0F, kCreekY + 3.0F});
		return release();
	};
	ASSERT_TRUE(place());
	ASSERT_TRUE(packaged.targetPosition.has_value());

	placement->beginRelocation(item, kBox);
	placement->cancelInstall(item);
	EXPECT_FALSE(placement->isActive());
	EXPECT_FALSE(packaged.targetPosition.has_value());
	EXPECT_FALSE(packaged.targetRotation.has_value());
	EXPECT_EQ(seen.world.getComponent<ecs::Location>(item)->point, lies);

	ASSERT_TRUE(place());
	EXPECT_TRUE(packaged.targetPosition.has_value());

	placement->selectBuildItem(kBox);
	placement->cancelInstall(item);
	EXPECT_TRUE(placement->isActive()) << "another item on the pointer stays there";
}

// A pick during an item's move takes over too, and leaves the item as Escape does: a crate with no target. The
// click that places the new item sets none.
TEST_F(PlacementFordTest, PickingAnItemDuringAMoveLeavesTheMovedOneAsEscapeDoes) {
	loadTestPartsBox();
	const auto beginMove = [this](glm::vec2 meters) {
		const ecs::EntityID item = seen.world.createEntity();
		ecs::setPosition(seen.world, item, ecs::test::pointFromLanding(meters));
		seen.world.addComponent<ecs::Packaged>(item, ecs::Packaged{std::nullopt, false});
		placement->beginRelocation(item, kBox);
		return item;
	};
	const ecs::EntityID escaped = beginMove({10.0F, kCreekY + 6.0F});
	placement->cancel();
	const ecs::EntityID left = beginMove({14.0F, kCreekY + 6.0F});
	placement->selectBuildItem("TestPartsBox");
	EXPECT_EQ(placement->selectedDefName(), "TestPartsBox");
	hover({10.0F, kCreekY + 3.0F});
	ASSERT_TRUE(release());
	EXPECT_NE(placedRotation(seen.world, "TestPartsBox"), nullptr) << "a new item, not the moved one's target";
	for (const ecs::EntityID item : {escaped, left}) {
		const ecs::Packaged* packaged = seen.world.getComponent<ecs::Packaged>(item);
		ASSERT_NE(packaged, nullptr);
		EXPECT_FALSE(packaged->targetPosition.has_value());
		EXPECT_FALSE(packaged->targetRotation.has_value());
		EXPECT_FALSE(packaged->beingCarried);
	}
}

// Relocation starts from the item's own turn, and the turn given goes onto the crate's target.
TEST_F(PlacementFordTest, MovingATurnedItemStartsAtItsTurnAndCarriesTheNewOne) {
	loadTestPartsBox();
	placement->cancel();
	const ecs::EntityID item = seen.world.createEntity();
	ecs::setPosition(seen.world, item, ecs::test::pointFromLanding(glm::vec2{10.0F, kCreekY + 6.0F}));
	seen.world.addComponent<ecs::Rotation>(item, ecs::Rotation{assets::turnRadiansFromQuanta(assets::turnQuantaFromDegrees(45.0))});
	seen.world.addComponent<ecs::Packaged>(item, ecs::Packaged{std::nullopt, false});
	placement->beginRelocation(item, "TestPartsBox");
	EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(45.0));

	hover({10.0F, kCreekY + 3.0F});
	EXPECT_TRUE(placement->handleTurnKey(1, false));
	ASSERT_TRUE(release());
	const ecs::Packaged* packaged = seen.world.getComponent<ecs::Packaged>(item);
	ASSERT_TRUE(packaged->targetPosition.has_value());
	ASSERT_TRUE(packaged->targetRotation.has_value()) << "set with the position";
	EXPECT_EQ(assets::turnQuantaFromRadians(*packaged->targetRotation), assets::turnQuantaFromDegrees(60.0));

	placement->beginRelocation(item, "TestPartsBox");
	EXPECT_EQ(placement->ghostTurnQuanta(), assets::turnQuantaFromDegrees(60.0)) << "the turn chosen for the spot it waits for";
}

// Picking another spot for a crate ends by itself once it is installed or gone: at the next update with the pointer over
// the world or the interface, during a drag, and at a click that comes before one.
TEST_F(PlacementFordTest, PickingASpotEndsOnceTheCrateIsInstalledOrGone) {
	const glm::vec2 spot{10.0F, kCreekY + 3.0F};
	const auto		beginMove = [&] {
		placement->cancel();
		const ecs::EntityID item = seen.world.createEntity();
		ecs::setPosition(seen.world, item, ecs::test::pointFromLanding(glm::vec2{10.0F, kCreekY + 6.0F}));
		seen.world.addComponent<ecs::Packaged>(item, ecs::Packaged{});
		placement->beginRelocation(item, kBox);
		hover(spot);
		placement->leftButtonUp();
		EXPECT_TRUE(placement->isActive()) << "still a crate";
		return item;
	};

	seen.world.removeComponent<ecs::Packaged>(beginMove());
	hover(spot);
	EXPECT_FALSE(placement->isActive()) << "installed, the pointer still";

	seen.world.destroyEntity(beginMove());
	placement->leftButtonUp();
	EXPECT_FALSE(placement->isActive()) << "gone, the pointer over the interface";

	const ecs::EntityID dragged = beginMove();
	const glm::vec2		press = seen.screenOf(spot);
	ASSERT_TRUE(placement->handlePress(press.x, press.y, kViewportWidth, kViewportHeight));
	seen.world.removeComponent<ecs::Packaged>(dragged);
	hover({12.0F, kCreekY + 3.0F});
	EXPECT_FALSE(placement->isActive()) << "installed during a drag";
	EXPECT_TRUE(placement->takeReleaseOfCancelledPress()) << "the drag's release selects nothing";

	seen.world.removeComponent<ecs::Packaged>(beginMove());
	EXPECT_FALSE(release()) << "nothing to place";
	EXPECT_FALSE(placement->isActive());

	placement->selectBuildItem(kBox);
	hover(spot);
	placement->leftButtonUp();
	EXPECT_TRUE(placement->isActive()) << "a new item is no crate";
}

namespace {

	// A flat-only parts def: one flat square part `halfExtent` either side of its pivot, no body, no use area.
	assets::AssetDefinition flatSquare(const char* defName, float halfExtent) {
		assets::PartsAsset		 parts;
		assets::PartDefinition& part = parts.parts.emplace_back();
		part.name = "patch";
		part.footprint = {{-halfExtent, -halfExtent}, {halfExtent, -halfExtent}, {halfExtent, halfExtent}, {-halfExtent, halfExtent}};
		part.boundsMin = {-halfExtent, -halfExtent};
		part.boundsMax = {halfExtent, halfExtent};
		parts.placements.push_back({.part = 0});
		assets::AssetDefinition flat;
		flat.defName = defName;
		flat.assetType = assets::AssetType::Parts;
		flat.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		return flat;
	}

	constexpr const char* kPatch = "Test_PlacementPatch";
	constexpr const char* kTrunk = "Test_PlacementTrunk";

} // namespace

// A flat item's ground is its flat footprint (rotatable-placed-items 14.2 rule 5): half in the creek it is refused,
// beside it taken; over a world obstacle's collider (a trunk) it is refused as not buildable ground.
TEST_F(PlacementFordTest, AFlatFootprintIsTestedForGroundLikeABody) {
	assets::AssetRegistry::Get().registerTestDefinition(flatSquare(kPatch, 0.75F));
	const float bank = kCreekY + kCreekHalfWidthMeters;
	EXPECT_EQ(
		placement->refusalAt(kPatch, pointFromLanding({10.0F, bank + 0.3F}), 0, ecs::kInvalidEntity, world_sim::PlacementSystem::PlacementRules::Player),
		construction::PlacementRefusal::NotBuildableGround
	) << "half in the creek";
	EXPECT_EQ(placement->refusalAt(kPatch, pointFromLanding({10.0F, bank + 1.5F}), 0, ecs::kInvalidEntity, world_sim::PlacementSystem::PlacementRules::Player), std::nullopt);

	assets::AssetDefinition trunk;
	trunk.defName = kTrunk;
	trunk.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
	assets::AssetRegistry::Get().registerTestDefinition(trunk);
	const cedar::Vec2 trunkAt{14.0F, kCreekY + 4.0F};
	placement->spawnEntity(kTrunk, ecs::test::pointFromLanding(trunkAt), 0);
	for (int i = 0; i < 4; ++i) {
		seen.world.update(0.016F);
		navigation->finishPendingBuilds();
	}
	ASSERT_FALSE(navigation->isValidPosition(pointFromLanding({trunkAt.x, trunkAt.y}))) << "the trunk is in the mesh";
	EXPECT_EQ(
		placement->refusalAt(kPatch, pointFromLanding({trunkAt.x + 0.5F, trunkAt.y}), 0, ecs::kInvalidEntity, world_sim::PlacementSystem::PlacementRules::Player),
		construction::PlacementRefusal::NotBuildableGround
	) << "over the trunk";
}

// Two flat items never overlap (14.2 rule 1): stacked or half over each other is refused, flush beside is taken.
TEST_F(PlacementFordTest, FlatFootprintsDoNotOverlapButMayTouch) {
	assets::AssetRegistry::Get().registerTestDefinition(flatSquare(kPatch, 0.75F));
	placement->cancel();
	const cedar::Vec2 at{10.0F, kCreekY + 5.0F};
	placement->spawnEntity(kPatch, ecs::test::pointFromLanding(at), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	constexpr auto kPlayer = world_sim::PlacementSystem::PlacementRules::Player;
	EXPECT_EQ(placement->refusalAt(kPatch, pointFromLanding(at), 0, ecs::kInvalidEntity, kPlayer), construction::PlacementRefusal::OverlapsItem) << "stacked";
	EXPECT_EQ(placement->refusalAt(kPatch, pointFromLanding({at.x + 0.75F, at.y}), 0, ecs::kInvalidEntity, kPlayer), construction::PlacementRefusal::OverlapsItem)
		<< "half over it";
	EXPECT_EQ(placement->refusalAt(kPatch, pointFromLanding({at.x + 1.5F, at.y}), 0, ecs::kInvalidEntity, kPlayer), std::nullopt) << "touching";
	EXPECT_EQ(placement->refusalAt(kPatch, pointFromLanding({at.x + 1.0F, at.y + 1.0F}), 0, ecs::kInvalidEntity, kPlayer), construction::PlacementRefusal::OverlapsItem)
		<< "over its corner, diagonally";
}

// A flat footprint is held to the body rules (14.2 rules 1 and 2): over a box, pending or installed, it overlaps an item;
// a box set down on a flat item overlaps it; across a wall's band a wall is in the way. Flush against each is placeable.
TEST_F(PlacementFordTest, AFlatFootprintIsHeldToTheBodyRules) {
	assets::AssetRegistry::Get().registerTestDefinition(flatSquare(kPatch, 0.75F));
	placement->cancel();
	constexpr auto kPlayer = world_sim::PlacementSystem::PlacementRules::Player;
	const auto	   refusal = [&](const char* def, cedar::Vec2 at) { return placement->refusalAt(def, pointFromLanding(at), 0, ecs::kInvalidEntity, kPlayer); };

	const cedar::Vec2 boxAt{10.0F, kCreekY + 4.0F};
	placement->spawnEntity(kBox, ecs::test::pointFromLanding(boxAt), 0);
	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, ecs::test::pointFromLanding(glm::vec2{boxAt.x + 6.0F, boxAt.y + 4.0F}));
	seen.world.addComponent<ecs::Appearance>(crate, ecs::Appearance{kBox});
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{.targetPosition = pointFromLanding(glm::vec2{boxAt.x + 4.0F, boxAt.y})});
	for (int i = 0; i < 4; ++i) {
		seen.world.update(0.016F);
		navigation->finishPendingBuilds();
	}
	EXPECT_EQ(refusal(kPatch, {boxAt.x + 0.5F, boxAt.y}), construction::PlacementRefusal::OverlapsItem) << "over the installed box";
	EXPECT_EQ(refusal(kPatch, {boxAt.x + 4.5F, boxAt.y}), construction::PlacementRefusal::OverlapsItem) << "over the pending box";
	// Flush with where the box stands, as the tool slides it, not with the spot the box was rounded from.
	const world::WorldPoint flush = ecs::test::pointFromLanding(boxAt) + glm::vec2{kBoxHalfExtent + 0.75F, 0.0F};
	EXPECT_EQ(placement->refusalAt(kPatch, flush, 0, ecs::kInvalidEntity, kPlayer), std::nullopt) << "flush beside the installed box";

	const cedar::Vec2 patchAt{boxAt.x, boxAt.y + 5.0F};
	placement->spawnEntity(kPatch, ecs::test::pointFromLanding(patchAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	EXPECT_EQ(refusal(kBox, patchAt), construction::PlacementRefusal::OverlapsItem) << "a box on the patch";
	EXPECT_EQ(refusal(kBox, {patchAt.x + 0.75F + kBoxHalfExtent, patchAt.y}), std::nullopt) << "a box flush beside the patch";

	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	construction::ConstructionWorld walls;
	placement->setConstructionWorld(&walls);
	const float centreline = boxAt.y + 9.0F;
	ASSERT_TRUE(walls
					.commitSegment(
						construction::test::landingFrame(), geometry::quantize({boxAt.x - 3.0F, centreline}), geometry::quantize({boxAt.x + 3.0F, centreline}), "Wood", "Standard",
						construction::kInvalidFoundation, 0
					)
					.ok());
	EXPECT_EQ(refusal(kPatch, {boxAt.x, centreline + 0.5F}), construction::PlacementRefusal::WallInTheWay) << "across the wall's band";
	EXPECT_EQ(refusal(kPatch, {boxAt.x, centreline + 0.1F + 0.75F}), std::nullopt) << "flush against the wall's face";
	placement->setConstructionWorld(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

// A storage def with no <parts> is a load error (rotatable-placed-items 5, rule 14) and is never placed.
TEST_F(PlacementFordTest, AStorageDefWithNoPartsIsALoadErrorAndIsNotPlaceable) {
	const assets::TempAssetFolder folder;
	folder.write(
		"OldBox/OldBox.xml",
		"<AssetDefinitions><AssetDef><defName>OldBox</defName><assetType>simple</assetType><svgPath>box.svg</svgPath>"
		"<capabilities><storage><capacity>5</capacity></storage></capabilities></AssetDef></AssetDefinitions>"
	);
	folder.write("OldBox/box.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\"><rect width=\"10\" height=\"10\" fill=\"#808080\"/></svg>");
	auto& registry = assets::AssetRegistry::Get();
	ASSERT_TRUE(registry.loadDefinitions((folder.root / "OldBox" / "OldBox.xml").string(), assets::AssetChecks::Game));
	const auto& issues = registry.getValidationReport().issues;
	EXPECT_TRUE(std::ranges::any_of(issues, [](const assets::ValidationIssue& issue) {
		return issue.defName == "OldBox" && issue.severity == assets::Severity::Error && issue.field == "assetType";
	}));

	EXPECT_FALSE(world_sim::PlacementSystem::isPartsDef("OldBox"));
	ASSERT_EQ(placement->selectedDefName(), kBox);
	placement->selectBuildItem("OldBox");
	EXPECT_NE(placement->state(), world_sim::PlacementState::Placing) << "a refused pick still ends what was being placed";
	EXPECT_TRUE(
		placement->refusalAt("OldBox", pointFromLanding({10.0F, kCreekY + 3.0F}), 0, ecs::kInvalidEntity, world_sim::PlacementSystem::PlacementRules::Player).has_value()
	);
	const std::string spawn = world_sim::spawnGroundRefusal(*placement, navigation, "OldBox", ecs::test::pointFromLanding({10.0F, kCreekY + 3.0F}), 0);
	EXPECT_NE(spawn.find("no <parts>"), std::string::npos) << spawn;
}

namespace {

	// Furniture is never set up where a foundation is still to be built: an L-shaped unbuilt site on the
	// north bank of the creek, its notch cut from the south-east corner.
	class PlacementUnbuiltSiteTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			if (construction::tooCloseToPole(ecs::test::kLanding)) {
				GTEST_SKIP() << "nobody builds this near a pole";
			}
			assets::AssetRegistry::Get().registerTestDefinition(partsSquare(kBox, kBoxHalfExtent));

			placeFlora();
			navigation = &world_sim::testing::meshCreekWorld(seen.world, emptyPlacement);
			placement = std::make_unique<world_sim::PlacementSystem>(world_sim::PlacementSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.placementExecutor = &emptyPlacement.executor,
				.navigation = navigation,
				.worldSeed = 7,
				.callbacks = {},
				.constructionSites = [this] { return constructionSites; },
				.doorways = [this] { return doorways; },
				.sitesBeingCleared = [this] { return constructionSites; },
				.fields = [this] { return fields; }
			});
			placement->selectBuildItem(kBox);
		}
		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		// What stands in the world as it is meshed.
		virtual void placeFlora() {}

		void hover(glm::vec2 meters) {
			const glm::vec2 screen = seen.screenOf(meters);
			hovered = screen;
			placement->handleMouseMove(screen.x, screen.y, kViewportWidth, kViewportHeight, false);
		}

		bool release() { return placement->handleRelease(hovered.x, hovered.y, kViewportWidth, kViewportHeight, false); }

		// Every loose pile, where it lies and what it holds.
		std::vector<std::pair<glm::vec2, uint32_t>> lying() {
			std::vector<std::pair<glm::vec2, uint32_t>> piles;
			for (auto [pile, location, stack] : seen.world.view<ecs::Location, ecs::ResourceStack>()) {
				piles.emplace_back(metersFromLanding(location.point), stack.quantity);
			}
			return piles;
		}

		void takeUpEveryPile() {
			std::vector<ecs::EntityID> piles;
			for (const auto [pile, stack] : seen.world.view<ecs::ResourceStack>()) {
				piles.push_back(pile);
			}
			std::ranges::for_each(piles, [this](ecs::EntityID pile) { seen.world.destroyEntity(pile); });
		}

		// Whether a box meets the first field.
		bool meetsField(glm::vec2 center, glm::vec2 half) const {
			const std::vector<glm::vec2> box{center - half, {center.x + half.x, center.y - half.y}, center + half, {center.x - half.x, center.y + half.y}};
			return construction::ringMeetsRegion(box, metersFromLanding(fields.front().ring), {});
		}

		void expectEveryPileOffTheField() {
			for (const auto [pile, location, stack] : seen.world.view<ecs::Location, ecs::ResourceStack>()) {
				const ecs::GroundBox covered = placement->groundCoveredBy(pile);
				const glm::vec2		 center = metersFromLanding(location.point) + covered.center;
				EXPECT_FALSE(meetsField(center, covered.half)) << "pile at (" << center.x << ", " << center.y << ")";
			}
		}

		void expectACrateSetDownOffTheField(glm::vec2 at) {
			const glm::vec2 center = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(at))));
			EXPECT_FALSE(meetsField(center, {worldview::kPackagedGroundWidth * 0.5F, worldview::kPackagedGroundDepth * 0.5F}))
				<< "crate at (" << center.x << ", " << center.y << ")";
		}

		glm::vec2 hovered{0.0F, 0.0F};

		world_sim::testing::SeenWorld				seen;
		ecs::EmptyPlacement							emptyPlacement;
		ecs::NavigationSystem*						navigation = nullptr;
		std::unique_ptr<world_sim::PlacementSystem> placement;
		std::vector<ecs::FootprintBounds>			doorways;
		std::vector<ecs::FootprintBounds>			fields;
		std::vector<ecs::FootprintBounds>			constructionSites{
			  ecs::FootprintBounds{construction::test::points(geometry::Ring{{2000, 6000}, {10000, 6000}, {10000, 10000}, {6000, 10000}, {6000, 14000}, {2000, 14000}})}
		  };
	};

	class PlacementTrunkOnSiteTest : public PlacementUnbuiltSiteTest {
	  protected:
		explicit PlacementTrunkOnSiteTest(glm::vec2 trunkAt = {4.0F, 8.0F}) : cut(trunkAt) {}

		void placeFlora() override {
			assets::AssetDefinition trunk;
			trunk.defName = kTrunk;
			trunk.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
			assets::AssetRegistry::Get().registerTestDefinition(std::move(trunk));
			assets::AsyncChunkPlacementResult result;
			result.coord = stump.chunk();
			assets::PlacedEntity tree;
			tree.defName = kTrunk;
			tree.offset = assets::ChunkOffset::of(stump);
			result.spatialIndex.insert(tree);
			emptyPlacement.executor.storeChunkResult(std::move(result));
		}

		static constexpr const char* kTrunk = "Flora_StumpTestTree";
		const glm::vec2				 cut;
		const world::WorldPoint		 stump = pointFromLanding(cut);
	};

	// The trunk so near the creek that a pile at its stump is clear of the water by a few centimetres.
	class PlacementTrunkByTheStreamTest : public PlacementTrunkOnSiteTest {
	  protected:
		PlacementTrunkByTheStreamTest() : PlacementTrunkOnSiteTest({14.0F, kCreekY - 0.9F}) {}
	};

} // namespace

TEST_F(PlacementUnbuiltSiteTest, TargetInsideTheSiteIsRefusedAndOutsideItIsPlaced) {
	const glm::vec2 inside{4.0F, 8.0F};
	ASSERT_TRUE(navigation->isAreaBuildableNow(pointsFromLanding({inside}))) << "bare ground: only the site rules it out";
	hover(inside);
	EXPECT_FALSE(placement->ghostValid());
	EXPECT_FALSE(release());
	EXPECT_EQ(placement->state(), world_sim::PlacementState::Placing);

	hover({4.0F, 17.0F});
	EXPECT_TRUE(placement->ghostValid());
	EXPECT_TRUE(release());
}

// The site is its polygon: the notch of the L is inside its bounding box and takes furniture.
TEST_F(PlacementUnbuiltSiteTest, TargetInTheNotchOfTheLIsPlaced) {
	const glm::vec2 inNotch{8.0F, 12.0F};
	const auto&		site = constructionSites.front();
	const glm::vec2 low = ecs::test::metersFromLanding(site.frame.point(site.lowest));
	const glm::vec2 high = ecs::test::metersFromLanding(site.frame.point(site.highest));
	ASSERT_TRUE(inNotch.x > low.x && inNotch.x < high.x && inNotch.y > low.y && inNotch.y < high.y);
	ASSERT_FALSE(site.contains(ecs::test::pointFromLanding(inNotch)));
	hover(inNotch);
	EXPECT_TRUE(placement->ghostValid());
}

// A crate let go of on a site still being cleared lies there, one let go of beside it keeps off it, and the footprint gate
// refuses inside it.
TEST_F(PlacementUnbuiltSiteTest, ACrateLiesOnASiteOnlyWhereItIsLetGoOf) {
	const glm::vec2 inside{4.0F, 8.0F};
	EXPECT_LE(glm::distance(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(inside))), inside), 0.001F);
	const glm::vec2 beside{1.9F, 8.0F};
	const glm::vec2 spot = metersFromLanding(placement->crateSetDownSpot(pointFromLanding(beside)));
	EXPECT_FALSE(constructionSites.front().contains(ecs::test::pointFromLanding(worldview::packagedFootprintCenter(spot))));
	EXPECT_TRUE(navigation->isValidPosition(pointFromLanding(worldview::packagedFootprintCenter(spot))));
	EXPECT_FALSE(placement->footprintBuildableNow(kBox, pointFromLanding({inside.x, inside.y}), 0));
}

// Goods cut or let go of on a site lie on it where they were, and join a pile there; the site beside it still keeps them
// off, and gear laid by for the night goes off every site.
TEST_F(PlacementUnbuiltSiteTest, WhatIsCutOrLetGoOfOnASiteLiesThere) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
		(test_support::repoRoot() / "assets" / "world" / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game
	));
	constructionSites.emplace_back(construction::test::points(geometry::Ring{{-6000, 6000}, {2000, 6000}, {2000, 14000}, {-6000, 14000}}));
	const glm::vec2 cut{4.0F, 8.0F};
	const glm::vec2 cutter{5.0F, 8.0F};
	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(cut), pointFromLanding(cutter));
	ASSERT_EQ(lying().size(), 1U);
	EXPECT_LE(glm::distance(lying().front().first, cut), 0.001F);
	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(cut), pointFromLanding(cutter));
	ASSERT_EQ(lying().size(), 1U);
	EXPECT_EQ(lying().front().second, 8U);

	const glm::vec2 byTheOther{2.2F, 11.0F};
	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(byTheOther), pointFromLanding(cutter));
	ASSERT_EQ(lying().size(), 2U);
	EXPECT_GE(lying().back().first.x, 2.0F);

	const glm::vec2 letGo{7.0F, 8.0F};
	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(letGo), pointFromLanding(letGo));
	ASSERT_EQ(lying().size(), 3U);
	EXPECT_LE(glm::distance(lying().back().first, letGo), 0.001F);

	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(letGo), pointFromLanding(letGo), ecs::DropOrder::CloseFirst);
	ASSERT_EQ(lying().size(), 4U) << "it tops up no pile on a site";
	EXPECT_FALSE(ecs::anyFootprintContains(constructionSites, pointFromLanding(lying().back().first)));
}

// Kept off a field like a site, a sleeper's gear would lie away from him. Not kept off at all, a passer-by's goods would
// land on it, to be carried off again.
TEST_F(PlacementUnbuiltSiteTest, OnlyWhatIsLetGoOfOnAFieldLiesOnIt) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	for (const char* defName : {"Wood", "SmallStone"}) {
		ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
			(test_support::repoRoot() / "assets" / "world" / "misc" / defName / (std::string(defName) + ".xml")).string(), assets::AssetChecks::Game
		));
	}
	std::swap(fields, constructionSites);
	const glm::vec2 onIt{4.0F, 8.0F};
	const glm::vec2 asleep{7.0F, 8.0F};
	const glm::vec2 beside{1.9F, 8.0F};
	const auto		dropped = [&](glm::vec2 at, ecs::DropOrder order) {
		 placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(at), pointFromLanding(at), order);
		 return lying().back().first;
	};
	EXPECT_LE(glm::distance(dropped(onIt, ecs::DropOrder::WideFirst), onIt), 0.001F);
	EXPECT_LE(glm::distance(dropped(asleep, ecs::DropOrder::CloseFirst), asleep), 0.001F);
	takeUpEveryPile();
	// Eight full piles, more than there is room for around him on his own side.
	placement->dropPiles(ecs::GoodsForTest::of("Wood", 320), pointFromLanding(beside), pointFromLanding(beside), ecs::DropOrder::WideFirst);
	EXPECT_EQ(lying().size(), 8U);
	expectEveryPileOffTheField();

	const glm::vec2 crateOnIt{4.0F, 11.0F};
	EXPECT_LE(glm::distance(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(crateOnIt))), crateOnIt), 0.001F);
	takeUpEveryPile();
	expectACrateSetDownOffTheField(beside);

	// He stops short of where he is taking a thing, so one carried off is let go of here too.
	const glm::vec2 byTheEdge{2.1F, 8.0F};
	for (const char* defName : {"Wood", "SmallStone"}) {
		takeUpEveryPile();
		placement->dropPiles(ecs::GoodsForTest::of(defName, 4), pointFromLanding(byTheEdge), pointFromLanding(byTheEdge), ecs::DropOrder::CloseFirst);
		ASSERT_EQ(lying().size(), 1U);
		EXPECT_LE(glm::distance(lying().front().first, byTheEdge), 1.5F);
		expectEveryPileOffTheField();
	}
	takeUpEveryPile();
	expectACrateSetDownOffTheField(byTheEdge);
	EXPECT_LE(glm::distance(dropped(byTheEdge, ecs::DropOrder::WideFirst), byTheEdge), 0.001F) << "a cut leaves its goods at the stump";
}

TEST_F(PlacementUnbuiltSiteTest, NothingCarriedOffASlantedFieldLiesOnItsEdge) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
		(test_support::repoRoot() / "assets" / "world" / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game
	));
	constructionSites.clear();
	// 6 m by 5 m about (6, 10), turned 30 degrees.
	const geometry::Ring ring{{4652, 6335}, {9848, 9335}, {7348, 13665}, {2152, 10665}};
	fields.emplace_back(construction::test::points(ring));
	constexpr int kPointsAnEdge = 12;
	for (std::size_t index = 0; index < ring.size(); ++index) {
		const geometry::Vec2i64& corner = ring[index];
		const geometry::Vec2i64& next = ring[(index + 1) % ring.size()];
		const glm::vec2			 start = glm::vec2{static_cast<float>(corner.x), static_cast<float>(corner.y)} / 1000.0F;
		const glm::vec2			 edge = glm::vec2{static_cast<float>(next.x), static_cast<float>(next.y)} / 1000.0F - start;
		const glm::vec2			 inward = glm::normalize(glm::vec2{-edge.y, edge.x});
		for (int each = 1; each <= kPointsAnEdge; ++each) {
			const glm::vec2 at = start + edge * (static_cast<float>(each) / static_cast<float>(kPointsAnEdge + 1)) + inward * 0.1F;
			SCOPED_TRACE(testing::Message() << "let go of at (" << at.x << ", " << at.y << ")");
			ASSERT_TRUE(fields.front().contains(pointFromLanding(at)));
			placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(at), pointFromLanding(at), ecs::DropOrder::CloseFirst);
			ASSERT_EQ(lying().size(), 1U);
			expectEveryPileOffTheField();
			takeUpEveryPile();
			expectACrateSetDownOffTheField(at);
		}
	}
}

// The clearing leaves it alone, so it needn't leave the field, nor go past another beside it.
TEST_F(PlacementUnbuiltSiteTest, GearLaidByAtAFieldsEdgeStaysBesideItsSleeper) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	for (const char* folder : {"creatures/Human", "garments"}) {
		ASSERT_GT(
			assets::AssetRegistry::Get().loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / folder).string(), assets::AssetChecks::Game), 0U
		);
	}
	std::swap(fields, constructionSites);
	fields.emplace_back(construction::test::points(geometry::Ring{{-6000, 6000}, {2000, 6000}, {2000, 14000}, {-6000, 14000}}));
	const ecs::EntityID sleeper = seen.world.createEntity();
	const glm::vec2		byTheEdge{2.1F, 8.0F};
	ecs::Goods			pack = ecs::makeGoods(seen.world, "Backpack", 1);
	ASSERT_EQ(pack.uniqueItems().size(), 1U);
	ecs::fileLaidByStep(seen.world, sleeper, pack.uniqueItems().front(), {});
	placement->dropPiles(std::move(pack), pointFromLanding(byTheEdge), pointFromLanding(byTheEdge), ecs::DropOrder::CloseFirst);
	ASSERT_EQ(lying().size(), 1U);
	EXPECT_LE(glm::distance(lying().front().first, byTheEdge), 0.5F);
}

// Only a site that still has its loose things used or carried off takes goods, crates too: once building starts they would lie
// there for good, so they go off it. So does a part of a floor being taken up until its floor work opens, but nothing that came off a
// structure over it.
TEST_F(PlacementUnbuiltSiteTest, GoodsLieOnlyOnASiteStillClearingOrAwaitingMaterials) {
	using Phase = ecs::StructureBlueprint::BuildPhase;
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
		(test_support::repoRoot() / "assets" / "world" / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game
	));
	construction::ConstructionWorld topology;
	const auto						floor =
		construction::test::commitFoundation(topology, construction::test::points(geometry::Ring{{2000, 6000}, {10000, 6000}, {10000, 14000}, {2000, 14000}}), "wood");
	ASSERT_TRUE(floor.ok());
	const ecs::EntityID site = seen.world.createEntity();
	seen.world.addComponent<ecs::StructureBlueprint>(site, ecs::StructureBlueprint{});
	topology.setEntity(floor.id, site);
	placement = std::make_unique<world_sim::PlacementSystem>(world_sim::PlacementSystem::Args{
		.world = &seen.world,
		.camera = &seen.camera,
		.placementExecutor = &emptyPlacement.executor,
		.navigation = navigation,
		.worldSeed = 7,
		.callbacks = {},
		.constructionSites = [&topology] { return ecs::constructionSiteFootprints(topology); },
		.sitesBeingCleared = [this, &topology] { return ecs::sitesBeingCleared(seen.world, topology); },
		.partsBeingCleared = [this, &topology] { return ecs::partsBeingCleared(seen.world, topology); }
	});
	const glm::vec2 letGo{6.0F, 8.0F};
	const auto		staysWhenLetGoOf = [&](bool offAStructure = false) {
		 for (const auto [pile, stack] : seen.world.view<ecs::ResourceStack>()) {
			 seen.world.destroyEntity(pile);
		 }
		 placement->dropPiles(
			 ecs::GoodsForTest::of("Wood", 4), pointFromLanding(letGo), pointFromLanding(letGo), ecs::DropOrder::WideFirst, offAStructure
		 );
		 const auto piles = lying();
		 EXPECT_EQ(piles.size(), 1U);
		 const bool stays = !piles.empty() && glm::distance(piles.front().first, letGo) <= 0.001F;
		 EXPECT_NE(stays, !piles.empty() && !ecs::anyFootprintContains(ecs::constructionSiteFootprints(topology), pointFromLanding(piles.front().first)));
		 return stays;
	};
	const auto crateStaysWhenLetGoOf = [&] {
		for (const auto [pile, stack] : seen.world.view<ecs::ResourceStack>()) {
			seen.world.destroyEntity(pile);
		}
		const world::WorldPoint spot = placement->crateSetDownSpot(pointFromLanding(letGo));
		const bool				stays = glm::distance(metersFromLanding(spot), letGo) <= 0.001F;
		EXPECT_NE(stays, !ecs::anyFootprintContains(ecs::constructionSiteFootprints(topology), spot));
		return stays;
	};
	for (const auto& [phase, stays] : {std::pair{Phase::Clearing, true}, std::pair{Phase::AwaitingMaterials, true}, std::pair{Phase::UnderConstruction, false}}) {
		seen.world.getComponent<ecs::StructureBlueprint>(site)->phase = phase;
		EXPECT_EQ(staysWhenLetGoOf(), stays) << "phase " << static_cast<int>(phase);
		EXPECT_EQ(crateStaysWhenLetGoOf(), stays) << "a crate, phase " << static_cast<int>(phase);
	}

	seen.world.getComponent<ecs::StructureBlueprint>(site)->phase = Phase::Complete;
	ASSERT_TRUE(topology.setState(floor.id, construction::FoundationState::Built));
	const auto removal = construction::test::commitRemoval(
		topology, floor.id, construction::test::points(geometry::Ring{{2000, 6000}, {10000, 6000}, {10000, 10000}, {2000, 10000}}),
		construction::test::points(geometry::Ring{{2000, 10000}, {10000, 10000}, {10000, 14000}, {2000, 14000}})
	);
	ASSERT_TRUE(removal.ok());
	const ecs::EntityID order = seen.world.createEntity();
	seen.world.addComponent<ecs::StructureBlueprint>(order, ecs::StructureBlueprint{.demolishing = true});
	ASSERT_TRUE(topology.setRemovalEntity(removal.id, order));
	EXPECT_TRUE(staysWhenLetGoOf()) << "on a part being taken up";
	EXPECT_FALSE(staysWhenLetGoOf(/*offAStructure=*/true)) << "a wall's salvage would hold the floor under it";
	EXPECT_TRUE(crateStaysWhenLetGoOf()) << "it is carried off before the floor work opens";
	seen.world.getComponent<ecs::StructureBlueprint>(order)->teardownBegun = true;
	EXPECT_FALSE(staysWhenLetGoOf());
	EXPECT_FALSE(crateStaysWhenLetGoOf()) << "nobody would carry it off any more";
}

// The nav mesh still holds a felled tree's trunk as its goods land: they lie at its stump all the same.
TEST_F(PlacementTrunkOnSiteTest, WhatAFelledTreeGivesLiesAtItsStump) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
		(test_support::repoRoot() / "assets" / "world" / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game
	));
	ASSERT_FALSE(navigation->isValidPosition(stump)) << "the trunk is in the mesh";
	ASSERT_TRUE(emptyPlacement.executor.removeEntity(stump.chunk(), stump, kTrunk));
	ASSERT_FALSE(navigation->isValidPosition(stump)) << "the mesh has yet to hear of it";
	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), stump, pointFromLanding({4.8F, 8.0F}));
	ASSERT_EQ(lying().size(), 1U);
	EXPECT_LE(glm::distance(lying().front().first, cut), 0.001F) << "at (" << lying().front().first.x << ", " << lying().front().first.y << ")";
}

// More than one pile holds: only what would reach the water goes elsewhere.
TEST_F(PlacementTrunkByTheStreamTest, TheFirstPileStaysAtTheStumpWhenTheRestWouldReachTheStream) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
		(test_support::repoRoot() / "assets" / "world" / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game
	));
	ASSERT_TRUE(emptyPlacement.executor.removeEntity(stump.chunk(), stump, kTrunk));
	ASSERT_FALSE(navigation->isValidPosition(stump)) << "the mesh has yet to hear of it";
	const uint32_t stack = assets::AssetRegistry::Get().getDefinition("Wood")->itemProperties->stackSize;
	placement->dropPiles(ecs::GoodsForTest::of("Wood", stack * 4), stump, pointFromLanding(cut - glm::vec2{0.0F, 0.8F}));
	bool atStump = false;
	for (const auto& [pile, quantity] : lying()) {
		atStump = atStump || glm::distance(pile, cut) < 0.001F;
		EXPECT_GT(std::abs(pile.y - kCreekY), 0.85F) << "reaching the stream, at (" << pile.x << ", " << pile.y << ")";
	}
	EXPECT_TRUE(atStump);
}

// One that still stands (a part of its yield taken) keeps the goods out of its trunk.
TEST_F(PlacementTrunkOnSiteTest, WhatAStandingTreeGivesLiesBesideIt) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
		(test_support::repoRoot() / "assets" / "world" / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game
	));
	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), stump, pointFromLanding({4.8F, 8.0F}));
	ASSERT_EQ(lying().size(), 1U);
	EXPECT_GT(glm::distance(lying().front().first, cut), 0.2F);
}

// The open ground of a courtyard is no part of the site: what is dropped there stays there, whole.
TEST_F(PlacementUnbuiltSiteTest, WhatIsPutDownInACourtyardStaysInIt) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
		(test_support::repoRoot() / "assets" / "world" / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game
	));
	const geometry::Ring open{{5000, 9000}, {5000, 13000}, {9000, 13000}, {9000, 9000}};
	constructionSites = {ecs::FootprintBounds{
		construction::test::points(geometry::Ring{{2000, 6000}, {12000, 6000}, {12000, 16000}, {2000, 16000}}),
		std::vector<world::PointRing>{construction::test::points(open)}
	}};
	const auto expectInTheCourtyard = [](glm::vec2 low, glm::vec2 high, const char* what) {
		EXPECT_TRUE(low.x > 4.99F && low.y > 8.99F && high.x < 9.01F && high.y < 13.01F)
			<< what << " from (" << low.x << ", " << low.y << ") to (" << high.x << ", " << high.y << ")";
	};
	for (const glm::vec2 at : {glm::vec2{7.0F, 11.0F}, glm::vec2{5.2F, 11.0F}, glm::vec2{8.8F, 9.3F}}) {
		SCOPED_TRACE("at (" + std::to_string(at.x) + ", " + std::to_string(at.y) + ")");
		const glm::vec2 crate = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(at))));
		const glm::vec2 half{worldview::kPackagedGroundWidth * 0.5F, worldview::kPackagedGroundDepth * 0.5F};
		expectInTheCourtyard(crate - half, crate + half, "crate");

		placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(at), pointFromLanding(at));
		std::vector<ecs::EntityID> piles;
		for (auto [pile, location, stack] : seen.world.view<ecs::Location, ecs::ResourceStack>()) {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			const cedar::Rect	   drawn = worldview::pileBounds(
				 worldview::templateBounds(registry.getTemplate("Wood", {})),
				 1.0F,
				 worldview::pileItem(registry.getDefinition("Wood")),
				 stack.quantity
			 );
			const glm::vec2 low = metersFromLanding(location.point) + glm::vec2{drawn.x, drawn.y};
			expectInTheCourtyard(low, low + glm::vec2{drawn.width, drawn.height}, "wood");
			piles.push_back(pile);
		}
		EXPECT_EQ(piles.size(), 1U);
		for (const ecs::EntityID pile : piles) {
			seen.world.destroyEntity(pile);
		}
	}
}

namespace {

	constexpr world_sim::PlacementSystem::PlacementRules kPlayer = world_sim::PlacementSystem::PlacementRules::Player;

} // namespace

// Rules 8 and 9 (rotatable-placed-items 14.2): a station whose strip a box already fills has no room to use it, and a box
// set down in an installed station's strip would block it. Beside it, each is placeable.
TEST_F(PlacementFordTest, NoRoomToUseItAndBlocksAnotherItem) {
	loadTestPartsBox();
	loadTestPartsStation();
	placement->cancel();
	const cedar::Vec2 stationAt{10.0F, kCreekY + 5.0F};
	placement->spawnEntity("TestPartsStation", ecs::test::pointFromLanding(stationAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);

	const cedar::Vec2 inStrip{stationAt.x, stationAt.y + 0.75F};
	EXPECT_EQ(placement->refusalAt("TestPartsBox", pointFromLanding(inStrip), 0, ecs::kInvalidEntity, kPlayer), construction::PlacementRefusal::BlocksAnotherItem);
	EXPECT_EQ(placement->refusalAt("TestPartsBox", pointFromLanding({stationAt.x + 2.0F, stationAt.y}), 0, ecs::kInvalidEntity, kPlayer), std::nullopt);

	const cedar::Vec2 boxAt{stationAt.x + 5.0F, stationAt.y};
	placement->spawnEntity("TestPartsBox", ecs::test::pointFromLanding(boxAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	EXPECT_EQ(
		placement->refusalAt("TestPartsStation", pointFromLanding({boxAt.x, boxAt.y - 0.75F}), 0, ecs::kInvalidEntity, kPlayer), construction::PlacementRefusal::NoRoomToUse
	) << "its strip is under the box";
	EXPECT_EQ(placement->refusalAt("TestPartsStation", pointFromLanding({boxAt.x, boxAt.y + 1.5F}), 0, ecs::kInvalidEntity, kPlayer), std::nullopt)
		<< "its strip faces away from the box";
}

namespace {

	// A crate's drawn box around its footprint centre.
	std::vector<glm::vec2> groundBox(glm::vec2 center) {
		const glm::vec2 half{worldview::kPackagedGroundWidth * 0.5F, worldview::kPackagedGroundDepth * 0.5F};
		return {center - half, {center.x + half.x, center.y - half.y}, center + half, {center.x - half.x, center.y + half.y}};
	}

	// Whether `box` meets any of the rings.
	bool meetsAny(const std::vector<glm::vec2>& box, const std::vector<std::vector<glm::vec2>>& rings) {
		return std::ranges::any_of(rings, [&box](const std::vector<glm::vec2>& ring) { return construction::ringsMeet(box, ring); });
	}

	// A closed ring of built walls through `corners`, in order, with no opening.
	void buildWallRing(construction::ConstructionWorld& walls, const std::vector<glm::vec2>& corners) {
		for (std::size_t i = 0; i < corners.size(); ++i) {
			const construction::SegmentCommitResult result = walls.commitSegment(
				construction::test::landingFrame(), geometry::quantize(corners[i]),
				geometry::quantize(corners[(i + 1) % corners.size()]),
				"Wood",
				"Standard",
				construction::kInvalidFoundation,
				walls.version()
			);
			ASSERT_TRUE(result.ok());
			for (const construction::SegmentId id : result.createdSegments) {
				walls.setSegmentState(id, construction::FoundationState::Built);
			}
		}
	}

} // namespace

// A run of three crafts at a station worked from a strip: each crate is set down from where the crafter stood, side by
// side, none of them in the strip or on the station, each with no target, and the station keeps its room.
TEST_F(PlacementFordTest, ACraftedRunOfCratesSitsApartOffTheStationAndWaitsToBePlaced) {
	loadTestPartsStation();
	placement->cancel();
	const cedar::Vec2 stationAt{10.0F, kCreekY + 5.0F};
	const ecs::EntityID	   station = placement->spawnEntity("TestPartsStation", ecs::test::pointFromLanding(stationAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	const ecs::PlacedItemIndex& items = seen.world.getSystem<ecs::PlacedItemSystem>().items();
	const ecs::ItemOutlines		stationOutlines = items.find(station)->world;

	const glm::vec2					 crafterAt{stationAt.x, stationAt.y + 0.75F};
	std::vector<glm::vec2>		 centers;
	std::vector<ecs::EntityID> crates;
	for (int i = 0; i < 3; ++i) {
		const ecs::EntityID crate = placement->spawnCrate(kBox, pointFromLanding(crafterAt));
		crates.push_back(crate);
		centers.push_back(worldview::packagedFootprintCenter(metersFromLanding(seen.world.getComponent<ecs::Location>(crate)->point)));
	}

	for (std::size_t i = 0; i < crates.size(); ++i) {
		const ecs::Packaged* packaged = seen.world.getComponent<ecs::Packaged>(crates[i]);
		ASSERT_NE(packaged, nullptr);
		EXPECT_FALSE(packaged->targetPosition.has_value()) << "crate " << i << " has an install target";
		const glm::vec2				 center = centers[i];
		const std::vector<glm::vec2> box = groundBox(center);
		for (const std::vector<assets::AreaPolygon>& area : stationOutlines.useAreas) {
			for (const assets::AreaPolygon& polygon : area) {
				EXPECT_FALSE(construction::ringsMeet(box, polygon.outer)) << "crate " << i << " in the station's strip";
			}
		}
		EXPECT_FALSE(meetsAny(box, stationOutlines.reserved)) << "crate " << i << " on the station or its clearance";
		for (std::size_t j = 0; j < i; ++j) {
			EXPECT_FALSE(construction::ringsMeet(box, groundBox(centers[j]))) << "crates " << j << " and " << i << " overlap";
		}
	}

	seen.world.update(0.016F);
	seen.world.update(0.016F);
	EXPECT_EQ(items.find(station)->use, ecs::UseState::Usable);
}

// A crate set down by a crafter standing on a flat item (a crafting area's patch) lands off the patch.
TEST_F(PlacementFordTest, ACrateSetDownOnAFlatPatchLandsOffIt) {
	assets::AssetRegistry::Get().registerTestDefinition(flatSquare(kPatch, 0.75F));
	placement->cancel();
	const cedar::Vec2 patchAt{10.0F, kCreekY + 5.0F};
	const ecs::EntityID	   patch = placement->spawnEntity(kPatch, ecs::test::pointFromLanding(patchAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	const ecs::PlacedItemIndex::Entry* entry = seen.world.getSystem<ecs::PlacedItemSystem>().items().find(patch);
	ASSERT_NE(entry, nullptr);
	ASSERT_FALSE(entry->world.flat.empty());

	const glm::vec2 spot = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding({patchAt.x, patchAt.y}))));
	EXPECT_FALSE(meetsAny(groundBox(spot), entry->world.flat)) << "crate at (" << spot.x << ", " << spot.y << ") on the patch";
}

// A station on the bank of the creek, its strip facing the water: a crate crafted there lands on the bank, not in the
// ford a colonist could wade, and one set down by a colonist standing in the ford lands on the nearest bank.
TEST_F(PlacementFordTest, ACrateBesideAStationOnTheBankIsOffTheCreek) {
	loadTestPartsStation();
	placement->cancel();
	const cedar::Vec2 stationAt{10.0F, kCreekY - kCreekHalfWidthMeters - 1.5F};
	placement->spawnEntity("TestPartsStation", ecs::test::pointFromLanding(stationAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	const glm::vec2 crafterAt{stationAt.x, stationAt.y + 0.75F};
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding({crafterAt.x, kCreekY}))) << "the creek is a ford, walkable ground";
	ASSERT_FALSE(navigation->isAreaBuildableNow(pointsFromLanding({glm::vec2{crafterAt.x, kCreekY}})));

	const glm::vec2 crafted = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(crafterAt))));
	EXPECT_TRUE(navigation->isAreaBuildableNow(pointsFromLanding(construction::takenIn(groundBox(crafted)))))
		<< "crate at (" << crafted.x << ", " << crafted.y << ") reaches into the creek";

	const glm::vec2 wading{12.0F, kCreekY};
	const glm::vec2 setDown = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(wading))));
	EXPECT_TRUE(navigation->isAreaBuildableNow(pointsFromLanding(construction::takenIn(groundBox(setDown)))))
		<< "crate at (" << setDown.x << ", " << setDown.y << ") reaches into the creek";
	EXPECT_LT(glm::distance(setDown, wading), 3.0F) << "on the nearest bank";
}

// A station with its back 0.5 m from a wall: a crate set down in the gap behind it lands clear of the wall, a blueprint
// wall that is in no mesh included.
TEST_F(PlacementFordTest, ACrateSetDownBehindAStationIsClearOfTheWall) {
	loadTestPartsStation();
	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	construction::ConstructionWorld walls;
	placement->setConstructionWorld(&walls);
	placement->cancel();
	const cedar::Vec2 stationAt{10.0F, kCreekY + 6.0F};
	placement->spawnEntity("TestPartsStation", ecs::test::pointFromLanding(stationAt), 0);
	const float wallY = stationAt.y - 0.3F - 0.5F;
	ASSERT_TRUE(walls
					.commitSegment(
						construction::test::landingFrame(), geometry::quantize({6.0F, wallY}),
						geometry::quantize({14.0F, wallY}),
						"Wood",
						"Standard",
						construction::kInvalidFoundation,
						0
					)
					.ok());
	seen.world.update(0.016F);
	seen.world.update(0.016F);

	const glm::vec2 behind{stationAt.x, stationAt.y - 0.55F};
	const glm::vec2 spot = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(behind))));
	EXPECT_FALSE(meetsAny(groundBox(spot), construction::wallOutlines(walls, construction::test::landingFrame())))
		<< "crate at (" << spot.x << ", " << spot.y << ") meets the wall";
	placement->setConstructionWorld(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

namespace {

	// Built walls round where its tests' crate is set down: a closed room with no opening (buildRoom), or a wall of its own.
	class CrateInARoomTest : public PlacementFordTest {
	  protected:
		void buildRoom(const std::vector<glm::vec2>& corners) {
			ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
			navigation->setConstructionWorld(&walls);
			placement->setConstructionWorld(&walls);
			ASSERT_NO_FATAL_FAILURE(buildWallRing(walls, corners));
			for (int i = 0; i < 4; ++i) {
				seen.world.update(0.016F);
				navigation->finishPendingBuilds();
			}
		}
		void TearDown() override {
			if (placement != nullptr) {
				navigation->setConstructionWorld(nullptr);
				placement->setConstructionWorld(nullptr);
			}
			assets::ConstructionRegistry::Get().clear();
			PlacementFordTest::TearDown();
		}

		// A crate already down, its footprint about `center`.
		void crateAt(glm::vec2 center) {
			const ecs::EntityID crate = seen.world.createEntity();
			ecs::setPosition(seen.world, crate, pointFromLanding({center.x, center.y + worldview::kPackagedGroundDepth * 0.5F}));
			seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
		}

		construction::ConstructionWorld walls;
	};

	// What falls from full arms as their holder falls asleep: a square room of built walls, or none, and the shipped Wood,
	// Sleeping Spot, and Straw Bed.
	class DropBySleeperTest : public CrateInARoomTest {
	  protected:
		void SetUp() override {
			CrateInARoomTest::SetUp();
			if (IsSkipped()) {
				return;
			}
			ASSERT_TRUE(assets::loadTestViewConfig());
			const std::filesystem::path world = test_support::repoRoot() / "assets" / "world";
			ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions((world / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game));
			// A folder's load gives every def its id.
			ASSERT_GE(assets::AssetRegistry::Get().loadDefinitionsFromFolder((world / "beds").string(), assets::AssetChecks::Game), 2U);
			placement->cancel();
		}

		// Someone asleep at `at`, his feet the way of `heading`, on the item `defName` set down round `itemAt` when there is one.
		void sleeperAt(glm::vec2 at, const char* defName = nullptr, glm::vec2 itemAt = {}, float heading = std::numbers::pi_v<float> * 0.5F) {
			sleeper = seen.world.createEntity();
			ecs::setPosition(seen.world, sleeper, pointFromLanding(at));
			seen.world.addComponent<ecs::Rotation>(sleeper, ecs::Rotation{heading}); // feet toward +y unless told
			seen.world.addComponent<ecs::Body>(sleeper, ecs::Body{.height = 1.76F, .legs = 0.5F, .shoulders = 0.2F});
			sleeping.asleep = true;
			sleeping.motion = "sleep";
			seen.world.addComponent<ecs::Action>(sleeper, ecs::Action{}).values = &sleeping;
			ecs::Task& task = seen.world.addComponent<ecs::Task>(sleeper, ecs::Task{});
			task.state = ecs::TaskState::Arrived;
			if (defName != nullptr) {
				placement->spawnEntity(defName, pointFromLanding(itemAt), 0);
				for (int i = 0; i < 4; ++i) {
					seen.world.update(0.016F);
					navigation->finishPendingBuilds();
				}
				const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(defName);
				task.chain.stepTarget.identity = ecs::placeKey(pointFromLanding(itemAt), defNameId);
				task.chain.stepTarget.defNameId = defNameId;
				task.chain.stepTarget.position = pointFromLanding(itemAt);
				ASSERT_TRUE(ecs::creaturePose(seen.world, sleeper).point.has_value()) << "he lies on it";
			}
		}

		// Wood dropped at `at`, and where its one pile is.
		glm::vec2 droppedWood(glm::vec2 at) {
			placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(at), pointFromLanding(at));
			const std::vector<glm::vec2> piles = woodPiles();
			EXPECT_EQ(piles.size(), 1U);
			return piles.empty() ? glm::vec2{} : piles.back();
		}

		std::vector<glm::vec2> woodPiles() {
			std::vector<glm::vec2> piles;
			for (auto [entity, location, stack] : seen.world.view<ecs::Location, ecs::ResourceStack>()) {
				piles.push_back(metersFromLanding(location.point));
			}
			return piles;
		}

		// Whether a pile at `spot` keeps clear of a body lying along x from `head` with its feet toward +x.
		static bool clearOfBody(glm::vec2 spot, glm::vec2 head) {
			const glm::vec2 nearest{std::clamp(spot.x, head.x, head.x + 1.8F), head.y};
			return glm::distance(spot, nearest) > kWoodHalfLength;
		}

		static constexpr float kWoodHalfLength = 0.5F;
		ecs::ActionValues	   sleeping;
		ecs::EntityID		   sleeper = ecs::kInvalidEntity;

		// The rectangle a pile of `quantity` Wood is drawn in, lying at `spot`.
		static std::vector<glm::vec2> woodRectangle(glm::vec2 spot, uint32_t quantity) {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			const cedar::Rect	   logBounds = worldview::templateBounds(registry.getTemplate("Wood", {}));
			const cedar::Rect	   drawn = worldview::pileBounds(logBounds, 1.0F, worldview::pileItem(registry.getDefinition("Wood")), quantity);
			const glm::vec2		   low = spot + glm::vec2{drawn.x, drawn.y};
			return {low, {low.x + drawn.width, low.y}, {low.x + drawn.width, low.y + drawn.height}, {low.x, low.y + drawn.height}};
		}

		// The ground a sleeper takes, his hips at `hips`, less the 5 cm at his edges a pile may be over with nowhere else to lie.
		static std::vector<glm::vec2> bodyRectangle(glm::vec2 hips, float heading) {
			const glm::vec2 along = glm::vec2{std::cos(heading), std::sin(heading)} * 0.83F;
			const glm::vec2 across = glm::vec2{-std::sin(heading), std::cos(heading)} * 0.3F;
			return {hips - along - across, hips + along - across, hips + along + across, hips - along + across};
		}

		// Lays a breastplate and then a pack by for somebody standing at `at` to go to bed on the Straw Bed about `bedAt`,
		// and expects both beside the bed: near it, and off it, each other, and the walls.
		void expectGearBesideTheBed(glm::vec2 at, glm::vec2 bedAt) {
			constexpr glm::vec2 bedHalf{1.0F, 0.45F}; // its frame and headboard
			constexpr glm::vec2 flush{0.001F, 0.001F}; // against it is not on it
			ecs::setPosition(seen.world, sleeper, pointFromLanding(at));
			// It lands as the action that laid it by is over, and the sleep not begun, with him still standing there facing the bed.
			seen.world.getComponent<ecs::Rotation>(sleeper)->radians = std::atan2(bedAt.y - at.y, bedAt.x - at.x);
			seen.world.getComponent<ecs::Action>(sleeper)->values = nullptr;
			seen.world.getComponent<ecs::Task>(sleeper)->boundForSleep = true;
			std::vector<std::vector<glm::vec2>> kept = construction::wallOutlines(walls, construction::test::landingFrame());
			const auto rectangle = [](glm::vec2 low, glm::vec2 high) { return std::vector<glm::vec2>{low, {high.x, low.y}, high, {low.x, high.y}}; };
			kept.push_back(rectangle(bedAt - bedHalf + flush, bedAt + bedHalf - flush));
			std::vector<ecs::EntityID> gear;
			for (const char* defName : {"Breastplate", "Backpack"}) {
				SCOPED_TRACE(defName);
				assets::AssetRegistry&		registry = assets::AssetRegistry::Get();
				const assets::AssetDefinition* definition = registry.getDefinition(defName);
				ASSERT_NE(definition, nullptr);
				placement->dropPiles(ecs::makeGoods(seen.world, defName, 1), pointFromLanding(at), pointFromLanding(at), ecs::DropOrder::CloseFirst);
				std::optional<glm::vec2> lies;
				for (auto [pile, location, appearance, stack] : seen.world.view<ecs::Location, ecs::Appearance, ecs::ResourceStack>()) {
					if (appearance.defName == defName) {
						lies = metersFromLanding(location.point);
						gear.push_back(pile);
					}
				}
				ASSERT_TRUE(lies.has_value());
				const glm::vec2 offEdge = glm::max(glm::abs(*lies - bedAt) - bedHalf, glm::vec2{0.0F});
				EXPECT_LE(glm::length(offEdge), 1.5F) << "from the bed's edge, at (" << lies->x - bedAt.x << ", " << lies->y - bedAt.y << ")";
				const cedar::Rect drawn = worldview::pileBounds(
					worldview::templateBounds(registry.getTemplate(defName, {})), 1.0F, worldview::pileItem(definition), 1
				);
				const glm::vec2 low = *lies + glm::vec2{drawn.x, drawn.y};
				kept.push_back(rectangle(low, low + glm::vec2{drawn.width, drawn.height}));
				EXPECT_FALSE(meetsAny(kept.back(), {kept.begin(), kept.end() - 1})) << "on something, at (" << lies->x - bedAt.x << ", " << lies->y - bedAt.y << ")";
			}
			for (const ecs::EntityID pile : gear) {
				seen.world.destroyEntity(pile);
			}
		}

		// The shipped garments and the figure they are drawn on.
		static void loadGarments() {
			for (const char* folder : {"creatures/Human", "garments"}) {
				ASSERT_GT(
					assets::AssetRegistry::Get().loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / folder).string(), assets::AssetChecks::Game), 0U
				);
			}
		}

		void squareRoom(glm::vec2 center) {
			buildRoom(
				{{center.x - 1.5F, center.y - 1.5F}, {center.x + 1.5F, center.y - 1.5F}, {center.x + 1.5F, center.y + 1.5F}, {center.x - 1.5F, center.y + 1.5F}}
			);
		}

		// Drops `quantity` Wood at `at` in the room about `center`, and expects each pile's drawn rectangle, and a crate set
		// down there, inside it and off its walls; and off `body` when there is one.
		void expectInTheRoom(glm::vec2 center, glm::vec2 at, uint32_t quantity, const std::vector<glm::vec2>& body) {
			const std::vector<std::vector<glm::vec2>> wallRings = construction::wallOutlines(walls, construction::test::landingFrame());
			const auto								  expectKept = [&](const std::vector<glm::vec2>& box, const char* what) {
				  const glm::vec2 middle = (box[0] + box[2]) * 0.5F;
				  EXPECT_TRUE(std::abs(middle.x - center.x) < 1.5F && std::abs(middle.y - center.y) < 1.5F)
					  << what << " outside, at (" << middle.x - center.x << ", " << middle.y - center.y << ")";
				  // Taken in by the rounding of the spot and of the wall, each laid flush to a millimetre.
				  EXPECT_FALSE(meetsAny(construction::takenIn(box), wallRings))
					  << what << " in a wall, at (" << middle.x - center.x << ", " << middle.y - center.y << ")";
				  EXPECT_TRUE(body.empty() || !construction::ringsMeet(box, body))
					  << what << " on the sleeper, at (" << middle.x - center.x << ", " << middle.y - center.y << ")";
			};
			expectKept(groundBox(worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(at))))), "crate");
			placement->dropPiles(ecs::GoodsForTest::of("Wood", quantity), pointFromLanding(at), pointFromLanding(at));
			std::vector<ecs::EntityID> piles;
			for (auto [entity, location, stack] : seen.world.view<ecs::Location, ecs::ResourceStack>()) {
				expectKept(woodRectangle(metersFromLanding(location.point), stack.quantity), "wood");
				piles.push_back(entity);
			}
			EXPECT_EQ(piles.size(), 1U);
			for (const ecs::EntityID pile : piles) {
				seen.world.destroyEntity(pile);
			}
		}
	};

} // namespace

TEST_F(DropBySleeperTest, OnOpenGroundItLiesClearOfHim) {
	const glm::vec2 at{10.0F, kCreekY + 8.0F};
	sleeperAt(at);
	for (const bool asleep : {true, false}) {
		SCOPED_TRACE(asleep ? "asleep" : "laying his gear by, to lie down there next");
		sleeping.asleep = asleep;
		seen.world.getComponent<ecs::Task>(sleeper)->boundForSleep = !asleep;
		const glm::vec2 spot = droppedWood(at);
		const glm::vec2 nearest{at.x, std::clamp(spot.y, at.y - 0.9F, at.y + 0.9F)};
		EXPECT_GT(glm::distance(spot, nearest), kWoodHalfLength) << "wood at (" << spot.x << ", " << spot.y << ")";
		EXPECT_LT(glm::distance(spot, at), 4.0F);
		for (auto [pile, stack] : seen.world.view<ecs::ResourceStack>()) {
			seen.world.destroyEntity(pile);
			break;
		}
	}
}

// A fordable stream is walkable, so a pile could lie in it; it goes to the bank while the bank has room.
TEST_F(DropBySleeperTest, ADropBesideOrInTheStreamLiesOutOfTheWater) {
	const glm::vec2 onTheEdge{10.0F, kCreekY - kCreekHalfWidthMeters - 0.1F};
	const glm::vec2 wading{12.0F, kCreekY};
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(wading))) << "the creek is a ford, walkable ground";
	for (const glm::vec2 at : {onTheEdge, wading}) {
		const glm::vec2 spot = droppedWood(at);
		EXPECT_TRUE(navigation->isAreaBuildableNow(pointsFromLanding(construction::takenIn(woodRectangle(spot, 4)))))
			<< "wood at (" << spot.x << ", " << spot.y << ") reaches into the creek";
		EXPECT_LT(glm::distance(spot, at), 3.0F) << "on the nearest bank";
		for (auto [pile, stack] : seen.world.view<ecs::ResourceStack>()) {
			seen.world.destroyEntity(pile);
			break;
		}
	}
}

// Clear of the stream as drawn, though a full stack there would reach it.
TEST_F(DropBySleeperTest, APileClearOfTheStreamStaysWhereItWasDropped) {
	const float		depth = woodRectangle({0.0F, 0.0F}, 4)[2].y;
	const glm::vec2 at{14.0F, kCreekY - kCreekHalfWidthMeters - depth - 0.05F};
	EXPECT_LT(glm::distance(droppedWood(at), at), 0.01F);
}

TEST_F(DropBySleeperTest, APileAlreadyInTheStreamIsNotToppedUp) {
	droppedWood({14.0F, kCreekY + 8.0F});
	const glm::vec2 wading{12.0F, kCreekY};
	ecs::EntityID	wet = ecs::kInvalidEntity;
	for (auto [pile, stack] : seen.world.view<ecs::ResourceStack>()) {
		wet = pile;
	}
	ecs::setPosition(seen.world, wet, pointFromLanding(wading));

	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(wading), pointFromLanding(wading));
	EXPECT_EQ(seen.world.getComponent<ecs::ResourceStack>(wet)->quantity, 4U);
	EXPECT_EQ(woodPiles().size(), 2U);
}

// The stream rule reads fords only: a trunk the pile's rectangle reaches moves nothing.
TEST_F(DropBySleeperTest, ATrunkBesideADropMovesNeitherThePileNorItsTopUp) {
	assets::AssetDefinition trunk;
	trunk.defName = kTrunk;
	trunk.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
	assets::AssetRegistry::Get().registerTestDefinition(trunk);
	const glm::vec2 at{14.0F, kCreekY + 8.0F};
	const glm::vec2 trunkAt{at.x + 0.45F, at.y};
	placement->spawnEntity(kTrunk, pointFromLanding(trunkAt), 0);
	for (int i = 0; i < 4; ++i) {
		seen.world.update(0.016F);
		navigation->finishPendingBuilds();
	}
	ASSERT_FALSE(navigation->isValidPosition(pointFromLanding(trunkAt))) << "the trunk is in the mesh";
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(at)));

	EXPECT_LT(glm::distance(droppedWood(at), at), 0.01F);
	EXPECT_LT(glm::distance(droppedWood(at), at), 0.01F) << "topped up, not laid apart";
}

// The spot is flat, so walkable, and is where he walked to: only the item's outlines and where he is drawn keep the pile
// off. A crate goes by the same survey.
TEST_F(DropBySleeperTest, OnASleepingSpotItLiesOffHimAndTheSpot) {
	const glm::vec2 spotAt{10.0F, kCreekY + 8.0F};
	sleeperAt({spotAt.x + 0.3F, spotAt.y + 0.1F}, "SleepingSpot", spotAt);
	const auto onTheSpot = [&](glm::vec2 point, float margin) {
		return std::abs(point.x - spotAt.x) < 1.0F + margin && std::abs(point.y - spotAt.y) < 0.5F + margin;
	};
	const glm::vec2 wood = droppedWood({spotAt.x + 0.3F, spotAt.y + 0.1F});
	EXPECT_FALSE(onTheSpot(wood, kWoodHalfLength)) << "wood at (" << wood.x << ", " << wood.y << ")";
	EXPECT_TRUE(clearOfBody(wood, {spotAt.x - 0.6F, spotAt.y})) << "wood at (" << wood.x << ", " << wood.y << ")";
	const glm::vec2 crate = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(spotAt))));
	EXPECT_FALSE(onTheSpot(crate, 0.3F)) << "crate at (" << crate.x << ", " << crate.y << ")";
}

// With nobody on it, the spot's own outlines keep a pile off: it is flat, so its ground is walkable.
TEST_F(DropBySleeperTest, OnAnEmptySleepingSpotItLiesOffTheSpot) {
	const glm::vec2 spotAt{10.0F, kCreekY + 8.0F};
	placement->spawnEntity("SleepingSpot", pointFromLanding(spotAt), 0);
	for (int i = 0; i < 4; ++i) {
		seen.world.update(0.016F);
		navigation->finishPendingBuilds();
	}
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(spotAt)));
	const glm::vec2 wood = droppedWood(spotAt);
	EXPECT_GT(std::max(std::abs(wood.x - spotAt.x) - 1.0F, std::abs(wood.y - spotAt.y) - 0.5F), kWoodHalfLength)
		<< "wood at (" << wood.x << ", " << wood.y << ")";
}

// Where he is drawn, not where he stood: this item lays him out past its own ground, so nothing but his body is there.
TEST_F(DropBySleeperTest, OffTheItemThatLaysHimOutItLiesClearOfHisBody) {
	assets::AssetDefinition pad = partsSquare("Test_PadBesideHim", 0.2F);
	pad.usePose = assets::UsePose{.motion = "sleep", .point = glm::vec2{1.2F, 0.0F}, .facingRadians = -std::numbers::pi_v<float> * 0.5F};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(pad));
	const glm::vec2 padAt{10.0F, kCreekY + 8.0F};
	sleeperAt({padAt.x, padAt.y + 0.6F}, "Test_PadBesideHim", padAt);
	const glm::vec2 wood = droppedWood({padAt.x + 2.0F, padAt.y});
	EXPECT_TRUE(clearOfBody(wood, {padAt.x + 1.2F, padAt.y})) << "wood at (" << wood.x << ", " << wood.y << ")";
}

TEST_F(DropBySleeperTest, ByABedItLiesOffTheBedAndWhereOneStandsToUseIt) {
	const glm::vec2 bedAt{10.0F, kCreekY + 8.0F};
	const glm::vec2 standing{bedAt.x, bedAt.y + 0.8F};
	sleeperAt(standing, "StrawBed", bedAt);
	const glm::vec2 wood = droppedWood(standing);
	EXPECT_GT(std::max(std::abs(wood.x - bedAt.x) - 1.0F, std::abs(wood.y - bedAt.y) - 0.5F), kWoodHalfLength - 0.1F)
		<< "wood at (" << wood.x << ", " << wood.y << ")";
}

// Whichever side he stands on.
TEST_F(DropBySleeperTest, GearLaidByLiesBesideTheBed) {
	ASSERT_NO_FATAL_FAILURE(loadGarments());
	const glm::vec2 bedAt{10.0F, kCreekY + 8.0F};
	sleeperAt({bedAt.x, bedAt.y + 0.8F}, "StrawBed", bedAt);
	for (const glm::vec2 side : {glm::vec2{0.0F, 0.8F}, glm::vec2{0.0F, -0.8F}, glm::vec2{1.3F, 0.0F}, glm::vec2{-1.3F, 0.0F}}) {
		SCOPED_TRACE("standing at (" + std::to_string(side.x) + ", " + std::to_string(side.y) + ")");
		expectGearBesideTheBed(bedAt + side, bedAt);
	}
}

// With the bed's far side or its head along a wall there is less ground by it, and none of the gear goes through the wall.
TEST_F(DropBySleeperTest, GearLaidByABedAlongAWallLiesBesideItInTheRoom) {
	ASSERT_NO_FATAL_FAILURE(loadGarments());
	const glm::vec2 bedAt{10.0F, kCreekY + 8.0F};
	buildRoom({{bedAt.x - 1.2F, bedAt.y - 0.7F}, {bedAt.x + 3.3F, bedAt.y - 0.7F}, {bedAt.x + 3.3F, bedAt.y + 3.3F}, {bedAt.x - 1.2F, bedAt.y + 3.3F}});
	sleeperAt({bedAt.x, bedAt.y + 0.8F}, "StrawBed", bedAt);
	for (const glm::vec2 side : {glm::vec2{0.0F, 0.8F}, glm::vec2{1.3F, 0.0F}}) {
		SCOPED_TRACE("standing at (" + std::to_string(side.x) + ", " + std::to_string(side.y) + ")");
		expectGearBesideTheBed(bedAt + side, bedAt);
	}
}

// Whoever sets goods down knows of the pile at once, a new one or one they top up.
TEST_F(DropBySleeperTest, WhoeverSetsGoodsDownKnowsOfThePile) {
	const glm::vec2		at{10.0F, kCreekY + 8.0F};
	const ecs::EntityID colonist = seen.world.createEntity();
	ecs::setPosition(seen.world, colonist, pointFromLanding(at));
	seen.world.addComponent<ecs::ColonyMember>(colonist);
	auto&		   memory = seen.world.addComponent<ecs::Memory>(colonist);
	const uint32_t wood = assets::AssetRegistry::Get().getDefNameId("Wood");
	for (const char* pile : {"new", "topped up"}) {
		droppedWood(at);
		const std::vector<ecs::PlaceKey> known(memory.worldEntitiesOfDef(wood).begin(), memory.worldEntitiesOfDef(wood).end());
		EXPECT_EQ(known.size(), 1U) << pile;
		for (const ecs::PlaceKey& key : known) {
			memory.forgetWorldEntity(ecs::placeKeyCentre(key), wood);
		}
	}
}

// A 3 m room with a sleeper by one wall: the pile is inside, its whole footprint off the walls, and tops up no pile across
// one. With the floor full, the next lies on top of something inside.
TEST_F(DropBySleeperTest, InASmallRoomItStaysInsideAndOffTheWalls) {
	const glm::vec2 center{10.0F, kCreekY + 8.0F};
	ASSERT_NO_FATAL_FAILURE(squareRoom(center));
	const auto inside = [&](glm::vec2 point) { return std::abs(point.x - center.x) < 1.5F && std::abs(point.y - center.y) < 1.5F; };
	const glm::vec2 at{center.x - 0.9F, center.y};
	const glm::vec2 outside{center.x - 1.8F, center.y};
	ASSERT_LT(glm::distance(outside, at), ecs::kPileMergeRadius) << "near enough to top up, but for the wall";
	const ecs::EntityID across = placement->spawnEntity("Wood", pointFromLanding(outside), 0);
	ecs::makeLoosePile(seen.world, across, assets::AssetRegistry::Get().getDefNameId("Wood"), pointFromLanding(outside), 4);

	sleeperAt(at);
	placement->dropPiles(ecs::GoodsForTest::of("Wood", 4), pointFromLanding(at), pointFromLanding(at));
	std::vector<glm::vec2> piles = woodPiles();
	ASSERT_EQ(piles.size(), 2U) << "the pile outside took none of it";
	EXPECT_TRUE(inside(piles.back())) << "wood at (" << piles.back().x << ", " << piles.back().y << ")";
	const glm::vec2				 half{kWoodHalfLength, kWoodHalfLength};
	const std::vector<glm::vec2> box{
		piles.back() - half, {piles.back().x + half.x, piles.back().y - half.y}, piles.back() + half, {piles.back().x - half.x, piles.back().y + half.y}
	};
	EXPECT_FALSE(meetsAny(box, construction::wallOutlines(walls, construction::test::landingFrame())))
		<< "wood at (" << piles.back().x << ", " << piles.back().y << ") in a wall";

	for (const glm::vec2 crate : {center, glm::vec2{center.x + 0.8F, center.y + 0.8F}, glm::vec2{center.x + 0.8F, center.y - 0.8F}}) {
		crateAt(crate);
	}
	const uint32_t cap = assets::AssetRegistry::Get().getDefinition("Wood")->itemProperties->stackSize;
	placement->dropPiles(ecs::GoodsForTest::of("Wood", cap), pointFromLanding(at), pointFromLanding(at));
	piles = woodPiles();
	ASSERT_EQ(piles.size(), 3U);
	EXPECT_TRUE(inside(piles.back())) << "wood at (" << piles.back().x << ", " << piles.back().y << ") through a wall";
	// He lies along y, his hips where he stood.
	const auto offHim = [&](glm::vec2 point) {
		return glm::distance(point, glm::vec2{at.x, std::clamp(point.y, at.y - 0.9F, at.y + 0.9F)}) > kWoodHalfLength;
	};
	EXPECT_TRUE(offHim(piles.back())) << "wood at (" << piles.back().x << ", " << piles.back().y << ") on the sleeper";
	EXPECT_GE(glm::distance(piles.back(), piles[1]), ecs::kStackedPileSpacing - 0.001F);
	const glm::vec2 crate = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(at))));
	EXPECT_TRUE(inside(crate) && offHim(crate)) << "crate at (" << crate.x << ", " << crate.y << ")";
}

// Two axes dropped at once lie apart, each its own pile and still itself.
TEST_F(DropBySleeperTest, UniqueItemsDroppedTogetherLieInAPileEach) {
	assets::AssetDefinition axe = *assets::AssetRegistry::Get().getDefinition("Wood");
	axe.defName = "DropTestAxe";
	axe.itemProperties->stackSize = 1;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
	ecs::Goods						 axes = ecs::makeGoods(seen.world, "DropTestAxe", 2);
	const std::vector<ecs::EntityID> items(axes.uniqueItems().begin(), axes.uniqueItems().end());
	const world::WorldPoint			 at = pointFromLanding({10.0F, kCreekY + 8.0F});
	placement->dropPiles(std::move(axes), at, at);

	std::vector<ecs::EntityID> lying;
	for (auto [entity, stack] : seen.world.view<ecs::ResourceStack>()) {
		EXPECT_EQ(stack.quantity, 1U);
		lying.push_back(stack.uniqueItem);
	}
	std::ranges::sort(lying);
	EXPECT_EQ(lying, items) << "made in id order";
	EXPECT_TRUE(ecs::uniqueItemFaults(seen.world).empty());
}

// Wherever and however he lies in a 3 m room, the log beside him keeps its whole length off the walls, and off him.
TEST_F(DropBySleeperTest, InASmallRoomTheDrawnPileIsOffTheWallsHoweverHeLies) {
	const glm::vec2 center{10.0F, kCreekY + 8.0F};
	ASSERT_NO_FATAL_FAILURE(squareRoom(center));
	for (const glm::vec2 from : {glm::vec2{0.0F, 0.0F}, glm::vec2{0.5F, 0.0F}, glm::vec2{-0.9F, 0.1F}, glm::vec2{0.3F, -0.6F}, glm::vec2{-0.4F, 0.5F}}) {
		for (const float degrees : {0.0F, 30.0F, 90.0F, 100.0F, 135.0F, 180.0F, 250.0F, 270.0F}) {
			SCOPED_TRACE(testing::Message() << "hips (" << from.x << ", " << from.y << "), feet toward " << degrees);
			const float heading = degrees * std::numbers::pi_v<float> / 180.0F;
			sleeperAt(center + from, nullptr, {}, heading);
			expectInTheRoom(center, center + from, 4, bodyRectangle(center + from, heading));
			seen.world.destroyEntity(sleeper);
		}
	}
}

// Eight crates and a sleeper: a pile goes on top of a crate before it goes through a wall.
TEST_F(DropBySleeperTest, InARoomFullOfCratesTheDrawnPileIsOffTheWalls) {
	const glm::vec2 center{10.0F, kCreekY + 8.0F};
	ASSERT_NO_FATAL_FAILURE(squareRoom(center));
	for (const float x : {-0.94F, 0.0F, 0.94F}) {
		for (const float y : {-0.95F, -0.4F, 0.3F}) {
			if (x > -0.9F || y > -0.9F) {
				crateAt(center + glm::vec2{x, y});
			}
		}
	}
	for (const glm::vec2 from : {glm::vec2{0.1F, 0.9F}, glm::vec2{-0.8F, 1.0F}, glm::vec2{0.0F, 0.0F}}) {
		SCOPED_TRACE(testing::Message() << "hips (" << from.x << ", " << from.y << ")");
		sleeperAt(center + from);
		// Lying among the crates, he leaves the strip by the south wall free but for his feet.
		expectInTheRoom(center, center + from, 4, from.y == 0.0F ? bodyRectangle(center + from, std::numbers::pi_v<float> * 0.5F) : std::vector<glm::vec2>{});
		expectInTheRoom(center, center + from, 40, {});
		seen.world.destroyEntity(sleeper);
	}
}

namespace {

	// The creek 3.6 m wide: too deep to wade, so its banks are not joined.
	class DropByDeepWaterTest : public DropBySleeperTest {
	  protected:
		static constexpr float		  kDeepHalfWidth = 1.8F;
		ecs::NavigationSystem& meshWorld() override {
			static const std::unique_ptr<ecs::testing::LaidGround> ground = world_sim::testing::layCreek(kDeepHalfWidth, false);
			return world_sim::testing::meshWorldOver(seen.world, emptyPlacement, &ground->made.keeper());
		}
	};

} // namespace

TEST_F(DropByDeepWaterTest, ADropWhoseRectangleOverhangsDeepWaterStaysWhereItIs) {
	const glm::vec2 onTheEdge{10.0F, kCreekY - kDeepHalfWidth - 0.1F};
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(onTheEdge)));
	EXPECT_LT(glm::distance(droppedWood(onTheEdge), onTheEdge), 0.01F);
}

// A strip of bank with walls on three sides and deep water on the fourth, all but covered by a sleeper: a crate set down
// there lies over him, not on the clear bank he cannot reach. The walls stop at the water, since the ground under a wall
// is ground.
TEST_F(DropByDeepWaterTest, ACrateLiesOverASleeperBeforeItCrossesDeepWater) {
	ASSERT_NO_FATAL_FAILURE(
		buildRoom({{8.5F, 17.2F}, {11.5F, 17.2F}, {11.5F, 18.5F}, {12.5F, 18.5F}, {12.5F, 16.0F}, {7.5F, 16.0F}, {7.5F, 18.5F}, {8.5F, 18.5F}})
	);
	const glm::vec2 hips{10.0F, 17.85F};
	const glm::vec2 across{10.0F, 22.5F};
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(across)));
	ASSERT_FALSE(navigation->connected(pointFromLanding(hips), pointFromLanding(across))) << "deep water between them";
	sleeperAt(hips, nullptr, {}, 0.0F);
	const glm::vec2 spot = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(hips))));
	EXPECT_LT(spot.y, kCreekY) << "crate at (" << spot.x << ", " << spot.y << ")";
	EXPECT_FALSE(meetsAny(groundBox(spot), construction::wallOutlines(walls, construction::test::landingFrame())));
}

// A room 4 m long and 2.2 m deep, its crate set down by its east wall with crates already down at the two inside spots
// of the search's first ring: the nearest spot that fits is beyond the east wall, and the crate goes to the nearest inside.
TEST_F(CrateInARoomTest, ACrateInAClosedRoomStaysInsideThoughNearerGroundIsOutside) {
	const glm::vec2 center{10.0F, kCreekY + 8.0F};
	ASSERT_NO_FATAL_FAILURE(buildRoom(
		{{center.x - 3.6F, center.y - 1.2F},
		 {center.x + 0.6F, center.y - 1.2F},
		 {center.x + 0.6F, center.y + 1.2F},
		 {center.x - 3.6F, center.y + 1.2F}}
	));
	const glm::vec2 at{center.x, center.y + worldview::kPackagedGroundDepth * 0.5F};
	ASSERT_EQ(worldview::packagedFootprintCenter(at), center);
	const glm::vec2 outside{center.x + 2.608F, center.y + 0.699F};
	ASSERT_TRUE(navigation->isAreaBuildableNow(pointsFromLanding(construction::takenIn(groundBox(outside))))) << "buildable ground beyond the east wall";

	// One crate at the centre takes the search's first spot, which would otherwise fit inside; two more take the first ring's.
	crateAt(center);
	crateAt({center.x - 1.169F, center.y + 0.675F});
	crateAt({center.x - 1.169F, center.y - 0.675F});
	const glm::vec2 spot = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(at))));
	const bool		inside = spot.x > center.x - 3.5F && spot.x < center.x + 0.5F && std::abs(spot.y - center.y) < 1.1F;
	EXPECT_TRUE(inside) << "crate at (" << spot.x << ", " << spot.y << ") outside the room";
	EXPECT_FALSE(meetsAny(groundBox(spot), construction::wallOutlines(walls, construction::test::landingFrame())));
}

// A closed room over the creek holds only ford, which is no ground to build on: with no buildable ground it can reach,
// a crate set down inside stays inside on clear ground rather than going to the buildable bank beyond the wall.
TEST_F(CrateInARoomTest, WithNoBuildableGroundInReachACrateGoesOnClearGround) {
	ASSERT_NO_FATAL_FAILURE(buildRoom({{8.0F, kCreekY - 0.5F}, {12.0F, kCreekY - 0.5F}, {12.0F, kCreekY + 0.5F}, {8.0F, kCreekY + 0.5F}}));
	const glm::vec2 center{10.0F, kCreekY};
	const glm::vec2 at{center.x, center.y + worldview::kPackagedGroundDepth * 0.5F};
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(center))) << "the ford inside the room";
	ASSERT_FALSE(navigation->isAreaBuildableNow(pointsFromLanding(construction::takenIn(groundBox(center)))));
	const glm::vec2 bank{10.0F, kCreekY + 1.5F};
	ASSERT_TRUE(navigation->isAreaBuildableNow(pointsFromLanding(construction::takenIn(groundBox(bank))))) << "buildable bank beyond the wall";

	const glm::vec2 spot = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(at))));
	EXPECT_TRUE(navigation->isValidPosition(pointFromLanding(spot))) << "crate at (" << spot.x << ", " << spot.y << ") off clear ground";
	EXPECT_LT(std::abs(spot.y - kCreekY), kCreekHalfWidthMeters) << "crate at (" << spot.x << ", " << spot.y << ") beyond the wall";
	EXPECT_FALSE(meetsAny(groundBox(spot), construction::wallOutlines(walls, construction::test::landingFrame())));
}

// A room across the creek whose bank strips are too narrow for a crate off the ford, so no buildable ground is in reach.
// Its crate is set down by the east wall, whose box takes the search's first spot; the first ring's first spot is clear
// ground beyond the wall, and its third clear ground inside: the crate takes the one inside.
TEST_F(CrateInARoomTest, ReachableClearGroundIsTakenOverNearerClearGroundBeyondAWall) {
	ASSERT_NO_FATAL_FAILURE(buildRoom({{7.0F, kCreekY - 1.2F}, {10.5F, kCreekY - 1.2F}, {10.5F, kCreekY + 1.2F}, {7.0F, kCreekY + 1.2F}}));
	const glm::vec2 center{10.0F, kCreekY};
	const glm::vec2 at{center.x, center.y + worldview::kPackagedGroundDepth * 0.5F};
	const glm::vec2 beyond{center.x + 1.169F, center.y + 0.675F};
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding(beyond))) << "clear ground beyond the east wall";
	ASSERT_FALSE(meetsAny(groundBox(beyond), construction::wallOutlines(walls, construction::test::landingFrame())));

	const glm::vec2 spot = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(at))));
	EXPECT_TRUE(navigation->isValidPosition(pointFromLanding(spot))) << "crate at (" << spot.x << ", " << spot.y << ") off clear ground";
	EXPECT_LT(spot.x, 10.4F) << "crate at (" << spot.x << ", " << spot.y << ") beyond the wall";
	EXPECT_FALSE(meetsAny(groundBox(spot), construction::wallOutlines(walls, construction::test::landingFrame())));
}

// A planned wall blocks nobody's reach: with a crate already at the search's first spot, the next is beyond a planned wall
// just east of it, and the crate goes there, clear of the wall's band.
TEST_F(CrateInARoomTest, APlannedWallDoesNotKeepACrateFromTheGroundBeyondIt) {
	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	navigation->setConstructionWorld(&walls);
	placement->setConstructionWorld(&walls);
	const glm::vec2 center{10.0F, kCreekY + 8.0F};
	const float		wallX = center.x + 0.4F;
	ASSERT_TRUE(walls
					.commitSegment(
						construction::test::landingFrame(), geometry::quantize({wallX, center.y - 2.0F}),
						geometry::quantize({wallX, center.y + 2.0F}),
						"Wood",
						"Standard",
						construction::kInvalidFoundation,
						0
					)
					.ok());
	seen.world.update(0.016F);
	seen.world.update(0.016F);

	const glm::vec2 at{center.x, center.y + worldview::kPackagedGroundDepth * 0.5F};
	crateAt(center);
	const glm::vec2 spot = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(at))));
	EXPECT_GT(spot.x, wallX) << "crate at (" << spot.x << ", " << spot.y << ") on this side of the planned wall";
	EXPECT_FALSE(meetsAny(groundBox(spot), construction::wallOutlines(walls, construction::test::landingFrame())));
}

// With piles laid so close about a doorway that only a strip along its edge is free, wood let go of in it, or a crate set
// down there, lies on one of them before it reaches back into the doorway.
TEST_F(PlacementUnbuiltSiteTest, NothingIsSetDownReachingIntoADoorway) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	ASSERT_TRUE(assets::AssetRegistry::Get().loadDefinitions(
		(test_support::repoRoot() / "assets" / "world" / "misc" / "Wood" / "Wood.xml").string(), assets::AssetChecks::Game
	));
	constructionSites.clear();
	const glm::vec2				 center{-4.0F, 8.0F};
	const std::vector<glm::vec2> doorway{
		center + glm::vec2{-0.5F, -0.1F}, center + glm::vec2{0.5F, -0.1F}, center + glm::vec2{0.5F, 0.1F}, center + glm::vec2{-0.5F, 0.1F}
	};
	doorways.emplace_back(pointsFromLanding(doorway));
	for (const bool isCrowded : {false, true}) {
		SCOPED_TRACE(isCrowded ? "crowded" : "open ground");
		for (int column = -34; isCrowded && column <= 34; ++column) {
			for (int row = -34; row <= 34; ++row) {
				if (std::abs(column) > 1 || std::abs(row) > 1) {
					const ecs::EntityID crate = seen.world.createEntity();
					ecs::setPosition(seen.world, crate, pointFromLanding(center + glm::vec2{static_cast<float>(column), static_cast<float>(row)} * 0.6F));
					seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
				}
			}
		}
		const glm::vec2 crate = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(center))));
		EXPECT_FALSE(construction::ringsMeet(groundBox(crate), doorway)) << "crate at (" << crate.x << ", " << crate.y << ")";
		placement->dropPiles(ecs::GoodsForTest::of("Wood", 12), pointFromLanding(center), pointFromLanding(center));
		std::vector<ecs::EntityID> piles;
		for (auto [pile, location, stack] : seen.world.view<ecs::Location, ecs::ResourceStack>()) {
			const ecs::GroundBox covered = placement->groundCoveredBy(pile);
			const glm::vec2		 at = metersFromLanding(location.point) + covered.center;
			const std::vector<glm::vec2> box{
				at - covered.half, {at.x + covered.half.x, at.y - covered.half.y}, at + covered.half, {at.x - covered.half.x, at.y + covered.half.y}
			};
			EXPECT_FALSE(construction::ringsMeet(box, doorway)) << "wood at (" << at.x << ", " << at.y << ")";
			EXPECT_LT(glm::distance(at, center), 4.0F);
			piles.push_back(pile);
		}
		EXPECT_FALSE(piles.empty());
		for (const ecs::EntityID pile : piles) {
			seen.world.destroyEntity(pile);
		}
	}
}

// Let go of beside a part of a floor being taken up, or a step short of its edge, a crate comes off the whole floor, though
// the floor that stays is the nearest ground clear of what lies there.
TEST_F(PlacementUnbuiltSiteTest, ACrateCarriedOffACutPartKeepsOffTheFloorThatStays) {
	ASSERT_TRUE(assets::loadTestViewConfig());
	construction::ConstructionWorld topology;
	const auto floor = construction::test::commitFoundation(
		topology, construction::test::points(geometry::Ring{{4000, 6000}, {7000, 6000}, {7000, 9000}, {4000, 9000}}), "wood"
	);
	ASSERT_TRUE(floor.ok());
	ASSERT_TRUE(topology.setState(floor.id, construction::FoundationState::Built));
	const geometry::Ring left{{4000, 7500}, {5500, 7500}, {5500, 6000}, {7000, 6000}, {7000, 9000}, {4000, 9000}};
	const auto			 removal = construction::test::commitRemoval(
		  topology, floor.id, construction::test::points(geometry::Ring{{4000, 6000}, {5500, 6000}, {5500, 7500}, {4000, 7500}}),
		  construction::test::points(left)
	  );
	ASSERT_TRUE(removal.ok());
	const ecs::EntityID order = seen.world.createEntity();
	seen.world.addComponent<ecs::StructureBlueprint>(order, ecs::StructureBlueprint{.demolishing = true});
	ASSERT_TRUE(topology.setRemovalEntity(removal.id, order));
	constructionSites = ecs::constructionSiteFootprints(topology);
	placement = std::make_unique<world_sim::PlacementSystem>(world_sim::PlacementSystem::Args{
		.world = &seen.world,
		.camera = &seen.camera,
		.placementExecutor = &emptyPlacement.executor,
		.navigation = navigation,
		.worldSeed = 7,
		.callbacks = {},
		.constructionSites = [&topology] { return ecs::constructionSiteFootprints(topology); },
		.sitesBeingCleared = [this, &topology] { return ecs::sitesBeingCleared(seen.world, topology); },
		.partsBeingCleared = [this, &topology] { return ecs::partsBeingCleared(seen.world, topology); }
	});
	placement->setConstructionWorld(&topology);
	const std::vector<glm::vec2> whole{{4.0F, 6.0F}, {7.0F, 6.0F}, {7.0F, 9.0F}, {4.0F, 9.0F}};
	const auto					 lands = [&](glm::vec2 letGo) {
		  return worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(letGo))));
	};
	for (const glm::vec2 letGo : {glm::vec2{5.0F, 5.5F}, glm::vec2{5.4F, 5.5F}, glm::vec2{5.2F, 6.3F}, glm::vec2{3.5F, 7.4F}}) {
		for (const bool taken : {false, true}) {
			SCOPED_TRACE(::testing::Message() << letGo.x << ", " << letGo.y << (taken ? ", a crate there" : ""));
			const ecs::EntityID crate = seen.world.createEntity();
			if (taken) {
				ecs::setPosition(seen.world, crate, pointFromLanding(letGo));
				seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
			}
			const glm::vec2 spot = lands(letGo);
			EXPECT_FALSE(construction::ringsMeet(groundBox(spot), whole)) << "crate at (" << spot.x << ", " << spot.y << ")";
			EXPECT_LT(glm::distance(spot, letGo), 3.0F);
			seen.world.destroyEntity(crate);
		}
	}
	// On the floor that stays he sets it down where he is.
	for (const glm::vec2 inside : {glm::vec2{6.2F, 8.2F}, glm::vec2{4.7F, 8.4F}}) {
		EXPECT_LT(glm::distance(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(inside))), inside), 0.001F);
	}
}

// A colonist standing in a doorway sets a crate down: the wall he stands in reads open to him, so the crate goes to
// buildable ground on one side rather than to the last resort, which here is the ford.
TEST_F(CrateInARoomTest, ACrateSetDownInADoorwayLandsOnReachableBuildableGround) {
	ASSERT_NO_FATAL_FAILURE(loadConstructionConfig());
	navigation->setConstructionWorld(&walls);
	placement->setConstructionWorld(&walls);
	const float								wallY = kCreekY - 1.2F;
	const construction::SegmentCommitResult result = walls.commitSegment(
		construction::test::landingFrame(), geometry::quantize({6.0F, wallY}), geometry::quantize({14.0F, wallY}), "Wood", "Standard", construction::kInvalidFoundation, 0
	);
	ASSERT_TRUE(result.ok());
	for (const construction::SegmentId id : result.createdSegments) {
		walls.setSegmentState(id, construction::FoundationState::Built);
	}
	const construction::OpeningId door = walls.addOpening(result.id, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, construction::kInvalidOpening);
	ASSERT_TRUE(walls.setOpeningState(door, construction::FoundationState::Built));
	for (int i = 0; i < 4; ++i) {
		seen.world.update(0.016F);
		navigation->finishPendingBuilds();
	}

	const glm::vec2 inTheDoorway{10.0F, wallY};
	const glm::vec2 spot = worldview::packagedFootprintCenter(metersFromLanding(placement->crateSetDownSpot(pointFromLanding(inTheDoorway))));
	EXPECT_TRUE(navigation->isAreaBuildableNow(pointsFromLanding(construction::takenIn(groundBox(spot)))))
		<< "crate at (" << spot.x << ", " << spot.y << ") off buildable ground";
	EXPECT_FALSE(meetsAny(groundBox(spot), construction::wallOutlines(walls, construction::test::landingFrame())));
}

namespace {

	// partsSquare with one part whose top is `heightMeters`: the item's height (assets::partsHeightMeters).
	assets::AssetDefinition partsSquareOfHeight(const char* defName, float halfExtent, float heightMeters) {
		assets::AssetDefinition square = partsSquare(defName, halfExtent);
		assets::PartsAsset		parts{.bodyTopMeters = heightMeters};
		assets::PartDefinition& part = parts.parts.emplace_back();
		part.name = "body";
		part.topMeters = heightMeters;
		square.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		return square;
	}

} // namespace

// The indoor height rule (walls-with-height 12) through each way an item is set up: the ghost of an item taller than a
// wall is refused in a built room with its reason and placed outside it, the dev verbs' rules refuse the same spot, and a
// crate being moved takes no target in the room. An item as tall as the wall goes in, and ground inside walls still
// planned is outdoors.
TEST_F(CrateInARoomTest, AnItemTallerThanAWallIsRefusedInARoomEachWayItIsSetUp) {
	constexpr const char* kOverWall = "Test_PlacementOverWall";
	constexpr const char* kWallHigh = "Test_PlacementWallHigh";
	assets::AssetRegistry::Get().registerTestDefinition(partsSquareOfHeight(kOverWall, kBoxHalfExtent, 3.0F));
	assets::AssetRegistry::Get().registerTestDefinition(partsSquareOfHeight(kWallHigh, kBoxHalfExtent, 2.5F));
	const glm::vec2 inside{10.0F, kCreekY + 8.0F};
	const glm::vec2 outside{inside.x + 6.0F, inside.y};
	ASSERT_NO_FATAL_FAILURE(buildRoom(
		{{inside.x - 3.0F, inside.y - 2.0F},
		 {inside.x + 3.0F, inside.y - 2.0F},
		 {inside.x + 3.0F, inside.y + 2.0F},
		 {inside.x - 3.0F, inside.y + 2.0F}}
	));
	constexpr auto kPlayer = world_sim::PlacementSystem::PlacementRules::Player;
	constexpr auto kDev = world_sim::PlacementSystem::PlacementRules::Dev;
	ASSERT_EQ(placement->refusalAt(kWallHigh, pointFromLanding({inside.x, inside.y}), 0, ecs::kInvalidEntity, kPlayer), std::nullopt)
		<< "the room's floor takes an item as tall as the wall";

	// Walls still planned enclose nothing: the ground inside a ring of blueprints round `outside` stays outdoors.
	const std::vector<glm::vec2> planned{
		{outside.x - 2.0F, outside.y - 2.0F},
		{outside.x + 2.0F, outside.y - 2.0F},
		{outside.x + 2.0F, outside.y + 2.0F},
		{outside.x - 2.0F, outside.y + 2.0F}
	};
	for (std::size_t corner = 0; corner < planned.size(); ++corner) {
		const glm::vec2 start = planned[corner];
		const glm::vec2 end = planned[(corner + 1) % planned.size()];
		ASSERT_TRUE(walls
						.commitSegment(
							construction::test::landingFrame(), geometry::quantize(start),
							geometry::quantize(end),
							"Wood",
							"Standard",
							construction::kInvalidFoundation,
							walls.version()
						)
						.ok());
	}
	EXPECT_EQ(placement->refusalAt(kOverWall, pointFromLanding({outside.x, outside.y}), 0, ecs::kInvalidEntity, kPlayer), std::nullopt)
		<< "inside planned walls";

	placement->cancel();
	placement->selectBuildItem(kOverWall);
	hover(inside);
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::TooTallIndoors);
	EXPECT_FALSE(release());
	hover(outside);
	EXPECT_EQ(placement->ghostRefusal(), std::nullopt);
	EXPECT_TRUE(release());

	EXPECT_EQ(
		placement->refusalAt(kOverWall, pointFromLanding({inside.x, inside.y}), 0, ecs::kInvalidEntity, kDev), construction::PlacementRefusal::TooTallIndoors
	);
	const std::string spawn = world_sim::spawnGroundRefusal(*placement, navigation, kOverWall, ecs::test::pointFromLanding({inside.x, inside.y}), 0);
	EXPECT_NE(spawn.find("Too tall for indoors"), std::string::npos) << spawn;

	const ecs::EntityID crate = seen.world.createEntity();
	ecs::setPosition(seen.world, crate, ecs::test::pointFromLanding(glm::vec2{outside.x, outside.y + 3.0F}));
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{std::nullopt, false});
	placement->beginRelocation(crate, kOverWall);
	hover(inside);
	EXPECT_EQ(placement->ghostRefusal(), construction::PlacementRefusal::TooTallIndoors);
	EXPECT_FALSE(release());
	EXPECT_FALSE(seen.world.getComponent<ecs::Packaged>(crate)->targetPosition.has_value());
}

// A flat item half on unseen ground reads "Unexplored" (14.2 rule 6), not "Use area unexplored".
TEST_F(PlacementVisibilityTest, AFlatFootprintHalfOnUnseenGroundIsUnexplored) {
	assets::AssetRegistry::Get().registerTestDefinition(flatSquare(kPatch, 0.75F));
	const cedar::Vec2 edge{world_sim::testing::kSeenRadiusMeters - 0.2F, 0.0F};
	EXPECT_EQ(placement->refusalAt(kPatch, pointFromLanding(edge), 0, ecs::kInvalidEntity, kPlayer), construction::PlacementRefusal::Unexplored);
}

// Rule 8 on the edge of what is seen: a station on seen ground whose strip lies on unseen ground reads "Use area
// unexplored"; the dev verbs' rules take it.
TEST_F(PlacementVisibilityTest, AUseAreaOnUnseenGroundIsUnexplored) {
	loadTestPartsStation();
	// Turned so its front faces +x, its body just inside the seen disc and its strip outside it.
	const cedar::Vec2 edge{world_sim::testing::kSeenRadiusMeters - 0.45F, 0.0F};
	const uint32_t		   facingEast = assets::turnQuantaFromDegrees(270.0);
	EXPECT_EQ(placement->refusalAt("TestPartsStation", pointFromLanding(edge), facingEast, ecs::kInvalidEntity, kPlayer), construction::PlacementRefusal::UseAreaUnexplored);
	EXPECT_EQ(
		placement->refusalAt("TestPartsStation", pointFromLanding(edge), facingEast, ecs::kInvalidEntity, world_sim::PlacementSystem::PlacementRules::Dev), std::nullopt
	);
}

// Installed there, the same station is not blocked but unexplored: no toast, no NowhereToStand, and its state says so
// (rotatable-placed-items 12).
TEST_F(PlacementVisibilityTest, AnInstalledStationWithItsStripUnseenIsUnexploredNotBlocked) {
	loadTestPartsStation();
	const cedar::Vec2 edge{world_sim::testing::kSeenRadiusMeters - 0.45F, 0.0F};
	const ecs::EntityID	   station = placement->spawnEntity("TestPartsStation", ecs::test::pointFromLanding(edge), assets::turnQuantaFromDegrees(270.0));
	for (int i = 0; i < 4; ++i) {
		seen.world.update(0.016F);
		navigation->finishPendingBuilds();
	}
	const ecs::PlacedItemIndex::Entry* entry = seen.world.getSystem<ecs::PlacedItemSystem>().items().find(station);
	ASSERT_NE(entry, nullptr);
	EXPECT_EQ(entry->use, ecs::UseState::Unexplored);
	EXPECT_FALSE(ecs::nowhereToStand(seen.world, station));
}

// The seen edge runs across a use area with room on both sides of it: every standing piece lies on seen ground, and a
// stand point asked for from the unseen side is on seen ground (rotatable-placed-items 4.2).
TEST_F(PlacementVisibilityTest, AUseAreaAcrossTheSeenEdgeStandsOnlyOnSeenGround) {
	assets::AssetDefinition bench;
	bench.defName = "Test_WideUseAreaBench";
	bench.assetType = assets::AssetType::Parts;
	assets::PartsAsset parts{.bodyTopMeters = 0.9F};
	// A strip 4 m by 2 m in front of the body (+y at turn 0), reaching 3.5 m to its right.
	parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.5F, 0.4F}, {3.5F, 0.4F}, {3.5F, 2.4F}, {-0.5F, 2.4F}}}}});
	bench.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
	bench.partsColliders.push_back(
		{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.5F, -0.3F}, {0.5F, -0.3F}, {0.5F, 0.3F}, {-0.5F, 0.3F}}}
	);
	assets::AssetRegistry::Get().registerTestDefinition(std::move(bench));
	// The strip spans x from 2 m inside the seen disc to 2 m outside it, y from -1 to 1.
	constexpr float		 kRadius = world_sim::testing::kSeenRadiusMeters;
	const glm::vec2		 at{kRadius - 1.5F, -1.4F};
	const ecs::EntityID item = seen.world.createEntity();
	ecs::setPosition(seen.world, item, ecs::test::pointFromLanding(at));
	seen.world.addComponent<ecs::Rotation>(item, ecs::Rotation{0.0F});
	seen.world.addComponent<ecs::Appearance>(item, ecs::Appearance{"Test_WideUseAreaBench"});
	for (int i = 0; i < 4; ++i) {
		seen.world.update(0.016F);
		navigation->finishPendingBuilds();
	}
	ASSERT_TRUE(navigation->isValidPosition(pointFromLanding({kRadius + 1.0F, 0.0F}))) << "the unseen half is meshed";
	const ecs::PlacedItemIndex::Entry* entry = seen.world.getSystem<ecs::PlacedItemSystem>().items().find(item);
	ASSERT_NE(entry, nullptr);
	EXPECT_EQ(entry->use, ecs::UseState::Usable);
	ASSERT_FALSE(entry->standing.empty());
	for (const geometry::RegionPolygon& piece : entry->standing.pieces) {
		EXPECT_TRUE(seen.visibility.isSeen(entry->frame.point(assets::pointInside(piece))));
		for (const geometry::Vec2i64& micrometres : piece.outer) {
			const glm::vec2 corner =
				metersFromLanding(entry->frame.point(glm::vec2{static_cast<float>(micrometres.x) * 1.0e-6F, static_cast<float>(micrometres.y) * 1.0e-6F}));
			EXPECT_LE(glm::length(corner), kRadius + 0.05F) << "standing reaches unseen ground at (" << corner.x << ", " << corner.y << ")";
		}
	}
	const std::optional<world::WorldPoint> stand =
		ecs::standPointIn(*navigation, entry->frame, entry->standing, pointFromLanding({kRadius + 3.0F, 0.0F}), geometry::nav::kNoComponent);
	ASSERT_TRUE(stand.has_value());
	const glm::vec2 standMeters = metersFromLanding(*stand);
	EXPECT_TRUE(seen.visibility.isSeen(*stand)) << "stand point (" << standMeters.x << ", " << standMeters.y << ") is unseen";
}

// An item moved a short way reads the ground under its own old body as open: a station slid back so its strip lies where
// its body stood has room (rule 8), and the same spot is refused to any other item.
TEST_F(PlacementFordTest, AStationMovedBackOverItsOwnSpotHasRoom) {
	loadTestPartsStation();
	placement->cancel();
	const cedar::Vec2 stationAt{10.0F, kCreekY + 5.0F};
	const ecs::EntityID	   station = placement->spawnEntity("TestPartsStation", ecs::test::pointFromLanding(stationAt), 0);
	seen.world.update(0.016F);
	seen.world.update(0.016F);
	navigation->finishPendingBuilds();
	ASSERT_TRUE(navigation->placedObstacleInNavMesh(station));
	const cedar::Vec2 back{stationAt.x, stationAt.y - 0.7F};
	EXPECT_EQ(placement->refusalAt("TestPartsStation", pointFromLanding(back), 0, station, kPlayer), std::nullopt);
	EXPECT_EQ(placement->refusalAt("TestPartsStation", pointFromLanding(back), 0, ecs::kInvalidEntity, kPlayer), construction::PlacementRefusal::NoRoomToUse);
}

namespace {

	constexpr const char* kPoolTree = "Test_SpawnPoolTree";

	// The pools a run of spawns rolls, at metres from the corner of `originChunk`: some a quarter metre apart on one axis
	// only, finer than a float measured from the landing holds 10,000 km out.
	std::vector<uint32_t> spawnedPools(world::ChunkCoordinate originChunk) {
		const world::test::TestPoints at{world::test::origin(originChunk)};
		const std::vector<glm::dvec2> offsets{
			{100.0, 200.0}, {100.25, 200.0}, {100.5, 200.0}, {100.75, 200.0}, {0.25, 0.25}, {3.0, 0.7}, {450.5, 10.2}, {-12.5, 30.0},
		};

		ecs::World				  world;
		assets::PlacementExecutor executor(assets::AssetRegistry::Get());
		// The chunk stored placed with nothing, as the game's chunks are before anything is spawned in them.
		executor.storeChunkResult(assets::AsyncChunkPlacementResult{.coord = originChunk});
		world_sim::PlacementSystem placement(world_sim::PlacementSystem::Args{
			.world = &world, .camera = nullptr, .placementExecutor = &executor, .navigation = nullptr, .worldSeed = 7, .callbacks = {}
		});
		std::vector<uint32_t> pools;
		for (const glm::dvec2 offset : offsets) {
			const world::WorldPoint point = at(offset.x, offset.y);
			placement.spawnEntity(kPoolTree, point, 0);
			pools.push_back(executor.getResourceCount(point, kPoolTree).value_or(0));
		}
		return pools;
	}

} // namespace

// A spawned harvestable's pool is keyed on its place exactly: spawns at one place roll one pool, and spawns at
// distinct places roll their own, a quarter metre apart and at the same spot of chunks 10,000 km apart alike.
TEST(PlacementSpawnGate, SpawnedPoolsAreTheSamePerPlaceAndDistinctBetweenPlaces) {
	assets::AssetDefinition tree;
	tree.defName = kPoolTree;
	assets::HarvestableCapability harvestable;
	harvestable.totalResourceMin = 1;
	harvestable.totalResourceMax = 1'000'000;
	tree.capabilities.harvestable = harvestable;
	assets::AssetRegistry::Get().registerTestDefinition(tree);

	const std::vector<uint32_t> atLanding = spawnedPools(world::test::chunkAt(0, 0));
	const std::vector<uint32_t> farOut = spawnedPools(world::test::chunkAt(19532, 0));
	EXPECT_EQ(spawnedPools(world::test::chunkAt(0, 0)), atLanding) << "spawns at one place rolled different pools";
	EXPECT_EQ(spawnedPools(world::test::chunkAt(19532, 0)), farOut) << "spawns at one place rolled different pools";
	std::vector<uint32_t> everyPool = atLanding;
	everyPool.insert(everyPool.end(), farOut.begin(), farOut.end());
	EXPECT_EQ(std::set<uint32_t>(everyPool.begin(), everyPool.end()).size(), everyPool.size()) << "two places rolled one pool";
	EXPECT_EQ(std::count(everyPool.begin(), everyPool.end(), 0U), 0) << "a spawn rolled no pool";
}
