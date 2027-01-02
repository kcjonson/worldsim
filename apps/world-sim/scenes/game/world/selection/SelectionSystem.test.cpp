#include "scenes/game/world/selection/SelectionSystem.h"
#include "scenes/game/world/selection/SelectionPick.h"
#include <construction/ConstructionPoints.test.h>
#include <construction/CourtyardFloor.test.h>

#include "scenes/game/world/HumanFigureFixture.test.h"
#include "scenes/game/world/PlayerVisibilityFixture.test.h"

#include "world/rendering/DrawnFrame.test.h"
#include "world/rendering/DynamicEntityRenderSystem.h"
#include "world/rendering/LooseItem.h"
#include "world/rendering/PackagedLayout.h"
#include "world/rendering/TurnedView.test.h"

#include <ecs/EntityPosition.h>
#include <ecs/PlaceRounding.test.h>
#include <assets/AssetRegistry.h>
#include <assets/AssetRegistry.test.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ChunkHolding.h>
#include <ecs/ColonyMembership.h>
#include <ecs/Goods.h>
#include <ecs/SetDown.h>
#include <ecs/WorldSource.h>
#include <ecs/SpawnedThings.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Transform.h>
#include <ecs/AnimalKeys.test.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/TimeSystem.h>
#include <fields/FieldStore.h>

#include <assets/PartsAsset.test.h>
#include <core/Vec2i64.h>
#include <predicates/Predicates.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <numbers>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <fields/FieldTestSupport.h>
#include <world/coordinates/WorldPointTestSupport.h>

namespace {

	using world_sim::testing::kSeenPoint;
	using world_sim::testing::kUnseenPoint;
	using world_sim::testing::kViewportHeight;
	using world_sim::testing::kViewportWidth;

	constexpr const char* kTree = "Test_SelectableTree";
	constexpr const char* kPile = "Test_SelectablePile";
	constexpr const char* kMarker = "Test_SelectableMarker";
	constexpr const char* kPlain = "Test_SelectablePlain";
	constexpr const char* kNoted = "Test_SelectableNoted";

	class SelectionVisibilityTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetDefinition tree;
			tree.defName = kTree;
			tree.capabilities.harvestable = assets::HarvestableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(tree);

			assets::AssetDefinition marker;
			marker.defName = kMarker;
			marker.capabilities.waste = assets::WasteCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(marker);
			assets::AssetDefinition plain;
			plain.defName = kPlain;
			assets::AssetRegistry::Get().registerTestDefinition(plain);
			plain.defName = kNoted;
			plain.note = "Hello.";
			assets::AssetRegistry::Get().registerTestDefinition(plain);

			placement = std::make_unique<assets::PlacementExecutor>(assets::AssetRegistry::Get());
			selection = std::make_unique<world_sim::SelectionSystem>(world_sim::SelectionSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.placementExecutor = placement.get(),
				.constructionWorld = &construction,
				.fields = &fieldStore,
				.movers = &movers,
				.callbacks = {}
			});
		}

		void clickAt(glm::vec2 meters) {
			worldview::test::showNow(seen.world, movers);
			selection->clearSelection();
			const glm::vec2 screen = seen.screenOf(meters);
			selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
		}

		template <typename Kind>
		[[nodiscard]] bool selected() const {
			return std::holds_alternative<Kind>(selection->current());
		}

		ecs::EntityID addPile(glm::vec2 at) {
			const ecs::EntityID pile = seen.world.createEntity();
			ecs::setPosition(seen.world, pile, ecs::test::pointFromLanding(at));
			seen.world.addComponent<ecs::Appearance>(pile, ecs::Appearance{kPile, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			seen.world.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{3});
			return pile;
		}

		ecs::EntityID addMarker(glm::vec2 at, const char* defName = kMarker) {
			const ecs::EntityID thing = seen.world.createEntity();
			ecs::setPosition(seen.world, thing, ecs::test::pointFromLanding(at));
			seen.world.addComponent<ecs::Rotation>(thing, ecs::Rotation{});
			seen.world.addComponent<ecs::Appearance>(thing, ecs::Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			return thing;
		}

		void placeTrees(const std::vector<glm::vec2>& positions, const char* defName = kTree) {
			std::unordered_map<world::ChunkCoordinate, assets::AsyncChunkPlacementResult> byChunk;
			for (const glm::vec2 at : positions) {
				const world::ChunkCoordinate	   coord  = ecs::test::pointFromLanding(at).chunk();
				assets::AsyncChunkPlacementResult& result = byChunk.try_emplace(coord, assets::AsyncChunkPlacementResult{.coord = coord}).first->second;
				assets::PlacedEntity tree;
				tree.defName = defName;
				tree.offset = assets::ChunkOffset::of(ecs::test::pointFromLanding(at));
				result.spatialIndex.insert(tree);
			}
			for (auto& [coord, result] : byChunk) {
				placement->storeChunkResult(std::move(result));
			}
		}

		world_sim::testing::SeenWorld				seen;
		construction::ConstructionWorld				construction;
		fields::FieldStore							fieldStore{fields::test::kRules};
		worldview::DrawnMovers						movers;
		std::unique_ptr<assets::PlacementExecutor>	placement;
		std::unique_ptr<world_sim::SelectionSystem> selection;
	};

} // namespace

TEST_F(SelectionVisibilityTest, ColonistIsSelectableOnUnseenGround) {
	const ecs::EntityID colonist = seen.addColonist(kUnseenPoint, 5.0F);
	clickAt(kUnseenPoint);
	ASSERT_TRUE(selected<world_sim::ColonistSelection>());
	EXPECT_EQ(std::get<world_sim::ColonistSelection>(selection->current()).entityId, colonist);
}

TEST_F(SelectionVisibilityTest, PilePlacedThingAndFoundationAreSelectableOnlyWhereSeen) {
	addPile(kSeenPoint);
	addPile(kUnseenPoint);
	clickAt(kSeenPoint);
	EXPECT_TRUE(selected<world_sim::ResourcePileSelection>());
	clickAt(kUnseenPoint);
	EXPECT_TRUE(selected<world_sim::NoSelection>());

	placeTrees({{20.0F, 20.0F}, {50.0F, 20.0F}});
	clickAt({20.0F, 20.0F});
	EXPECT_TRUE(selected<world_sim::WorldEntitySelection>());
	clickAt({50.0F, 20.0F});
	EXPECT_TRUE(selected<world_sim::NoSelection>());

	construction::test::commitFoundation(construction, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{30.0F, -10.0F}, {60.0F, -10.0F}, {60.0F, 10.0F}, {30.0F, 10.0F}}), "Wood");
	clickAt({35.0F, 0.0F});
	EXPECT_TRUE(selected<world_sim::FoundationSelection>());
	clickAt({50.0F, 0.0F});
	EXPECT_TRUE(selected<world_sim::NoSelection>());
}

// The store takes a field over a foundation, which the tool refuses, so a click has the two under it as on a shared edge.
TEST_F(SelectionVisibilityTest, AFieldIsSelectedWhereSeenAndAfterAFoundationItTouches) {
	const fields::FieldStore::Added field = fieldStore.add(
		construction::test::landingFrame(), geometry::Ring{{7000, 0}, {60000, 0}, {60000, 8000}, {7000, 8000}}, 0
	);
	ASSERT_EQ(field.refusal, "");
	ASSERT_TRUE(construction::test::commitFoundation(
					construction, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}), "Wood"
	).ok());
	clickAt({12.0F, 4.0F});
	ASSERT_TRUE(selected<world_sim::FieldSelection>());
	EXPECT_EQ(std::get<world_sim::FieldSelection>(selection->current()).id, field.id);
	clickAt({7.5F, 4.0F});
	EXPECT_TRUE(selected<world_sim::FoundationSelection>());
	clickAt({50.0F, 4.0F});
	EXPECT_TRUE(selected<world_sim::NoSelection>()) << "nobody has seen that end of it";
	clickAt({12.0F, 9.0F});
	EXPECT_TRUE(selected<world_sim::NoSelection>());
}

TEST_F(SelectionVisibilityTest, AThingWithANoteIsSelectableThoughNothingCanBeDoneWithIt) {
	placeTrees({kSeenPoint}, kPlain);
	clickAt(kSeenPoint);
	EXPECT_TRUE(selected<world_sim::NoSelection>());
	placeTrees({kSeenPoint}, kNoted);
	clickAt(kSeenPoint);
	EXPECT_TRUE(selected<world_sim::WorldEntitySelection>());
}

// The part of a built floor a removal is taking off is selected before the floor and after a wall over it; a click
// again on the same spot goes down the stack, and round to the top.
TEST_F(SelectionVisibilityTest, APendingRemovalIsPickedAfterAWallAndBeforeItsFloor) {
	const auto floor =
		construction::test::commitFoundation(construction, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}), "Wood");
	ASSERT_TRUE(floor.ok());
	ASSERT_TRUE(construction.setState(floor.id, construction::FoundationState::Built));
	const auto wall = construction.commitSegment(construction::test::landingFrame(), {5000, 1000}, {7000, 1000}, "Wood", "Standard", floor.id, construction.version());
	ASSERT_TRUE(wall.ok());
	const auto removal = construction::test::commitRemoval(
		construction, floor.id, construction::test::points(geometry::Ring{{4000, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}}),
		construction::test::points(geometry::Ring{{0, 0}, {4000, 0}, {4000, 4000}, {8000, 4000}, {8000, 8000}, {0, 8000}})
	);
	ASSERT_TRUE(removal.ok());

	const auto clickAgain = [&](glm::vec2 meters) {
		const glm::vec2 screen = seen.screenOf(meters);
		selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
	};
	clickAt({6.0F, 3.0F});
	ASSERT_TRUE(selected<world_sim::FloorRemovalSelection>());
	EXPECT_EQ(std::get<world_sim::FloorRemovalSelection>(selection->current()).id, removal.id);
	clickAgain({6.0F, 3.0F});
	EXPECT_TRUE(selected<world_sim::FoundationSelection>()) << "again: the floor under it";
	clickAgain({6.0F, 3.0F});
	EXPECT_TRUE(selected<world_sim::FloorRemovalSelection>()) << "and round to the top";

	clickAt({6.0F, 1.0F});
	EXPECT_TRUE(selected<world_sim::WallSegmentSelection>());
	clickAgain({6.0F, 1.0F});
	EXPECT_TRUE(selected<world_sim::FloorRemovalSelection>());
	clickAgain({6.0F, 1.0F});
	EXPECT_TRUE(selected<world_sim::FoundationSelection>());

	clickAt({2.0F, 6.0F});
	EXPECT_TRUE(selected<world_sim::FoundationSelection>()) << "the floor that stays is the floor";

	ASSERT_TRUE(construction.removeRemoval(removal.id));
	clickAt({6.0F, 3.0F});
	EXPECT_TRUE(selected<world_sim::FoundationSelection>()) << "a cancelled removal is no longer there to pick";
}

TEST_F(SelectionVisibilityTest, TheOpenGroundOfACourtyardSelectsNoFoundation) {
	(void)construction::test::floorRoundACourtyard(construction, construction::test::landingFrame());
	clickAt({2.0F, 6.0F});
	EXPECT_TRUE(selected<world_sim::FoundationSelection>());
	clickAt({6.0F, 6.0F});
	EXPECT_TRUE(selected<world_sim::NoSelection>());
}

// A drawn thing (position, rotation, appearance) whose def has a capability and which holds no stack is a ground thing.
TEST_F(SelectionVisibilityTest, ThingWithCapabilityAndNoStackIsSelectableWhereSeen) {
	const ecs::EntityID seenMarker = addMarker(kSeenPoint);
	addMarker(kUnseenPoint);
	clickAt(kSeenPoint);
	ASSERT_TRUE(selected<world_sim::GroundThingSelection>());
	EXPECT_EQ(std::get<world_sim::GroundThingSelection>(selection->current()).entityId, seenMarker);
	clickAt(kUnseenPoint);
	EXPECT_TRUE(selected<world_sim::NoSelection>());
}

// A spawned tree is hit on all of its drawn shape, its crown farther from its foot than the selection radius included.
TEST_F(SelectionVisibilityTest, ATallSpawnedThingIsSelectedOnAllItDraws) {
	constexpr const char*	kTall = "Test_SelectableTall";
	assets::TempAssetFolder folder;
	folder.write(
		"Test_SelectableTall/tall.svg",
		"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 40 100\"><path d=\"M0,0 L40,0 L40,100 L0,100 Z\" fill=\"#808080\"/></svg>"
	);
	folder.write(
		"Test_SelectableTall/Test_SelectableTall.xml",
		"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Test_SelectableTall</defName><assetType>simple</assetType>"
		"<svgPath>tall.svg</svgPath><worldHeight>8.0</worldHeight><capabilities><waste/></capabilities></AssetDef></AssetDefinitions>"
	);
	auto& registry = assets::AssetRegistry::Get();
	registry.loadDefinitionsFromFolder(folder.root.string(), assets::AssetChecks::Authoring);
	ASSERT_NE(registry.getDefinition(kTall), nullptr);
	const assets::AssetSilhouette* shape = registry.getSilhouette(kTall, {});
	ASSERT_TRUE(shape != nullptr && shape->valid);
	glm::vec2 top{0.0F};
	for (const geometry::Ring& ring : shape->rings) {
		for (const geometry::Vec2i64& point : ring) {
			top.y = std::min(top.y, static_cast<float>(point.y) * 0.001F);
		}
	}
	ASSERT_LT(top.y, -3.0F) << "its top is farther from its foot than the selection radius";

	const ecs::EntityID tree = addMarker(kSeenPoint, kTall);
	clickAt(kSeenPoint + top + glm::vec2{0.0F, 0.2F});
	ASSERT_TRUE(selected<world_sim::GroundThingSelection>());
	EXPECT_EQ(std::get<world_sim::GroundThingSelection>(selection->current()).entityId, tree);
	clickAt(kSeenPoint + top - glm::vec2{0.0F, 0.2F});
	EXPECT_TRUE(selected<world_sim::NoSelection>()) << "over its top is the ground";
	addMarker(kSeenPoint);
	seen.world.destroyEntity(tree);
	clickAt(kSeenPoint + glm::vec2{0.0F, 2.5F});
	EXPECT_TRUE(selected<world_sim::NoSelection>()) << "a thing with no shape is hit no farther off than before";
}

// An order tool's click lists the placed and the spawned things under it as one, frontmost first: a placed tree between
// two spawned ones sorts between them, whichever kind each is.
TEST_F(SelectionVisibilityTest, AnOrderClickListsPlacedAndSpawnedThingsFrontmostTogether) {
	const glm::vec2 placedAt = kSeenPoint;
	const glm::vec2 southAt = kSeenPoint + glm::vec2(0.0F, 0.5F);
	const glm::vec2 northAt = kSeenPoint - glm::vec2(0.0F, 0.5F);
	placeTrees({placedAt});
	for (const glm::vec2 at : {southAt, northAt}) {
		const ecs::EntityID tree = seen.world.createEntity();
		ecs::setPosition(seen.world, tree, ecs::test::pointFromLanding(at));
		seen.world.addComponent<ecs::Appearance>(tree, ecs::Appearance{kTree, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	}
	ecs::SpawnedHarvestables spawned;
	spawned.refresh(seen.world, assets::AssetRegistry::Get());

	const std::vector<world_sim::ThingUnder> under = selection->thingsUnder(ecs::test::pointFromLanding(kSeenPoint), spawned);
	ASSERT_EQ(under.size(), 3U);
	EXPECT_EQ(under[1].point, ecs::test::pointFromLanding(placedAt)) << "the placed tree sorts between the spawned ones";
	const world::WorldPoint first = under[0].point;
	EXPECT_TRUE(first == ecs::test::pointFromLanding(southAt) || first == ecs::test::pointFromLanding(northAt));
	EXPECT_NE(under[0].point, under[2].point);
}

TEST_F(SelectionVisibilityTest, ThingWithoutCapabilitiesOrRotationIsNotSelectable) {
	addMarker(kSeenPoint, kPlain);
	clickAt(kSeenPoint);
	EXPECT_TRUE(selected<world_sim::NoSelection>());
	const ecs::EntityID undrawn = addMarker(kSeenPoint);
	seen.world.removeComponent<ecs::Rotation>(undrawn);
	clickAt(kSeenPoint);
	EXPECT_TRUE(selected<world_sim::NoSelection>());
}

TEST_F(SelectionVisibilityTest, ThingWithAStackStaysAPile) {
	const ecs::EntityID marker = addMarker(kSeenPoint);
	seen.world.addComponent<ecs::ResourceStack>(marker, ecs::ResourceStack{2});
	clickAt(kSeenPoint);
	EXPECT_TRUE(selected<world_sim::ResourcePileSelection>());
}

TEST_F(SelectionVisibilityTest, AMoverWithACapabilityIsNotAGroundThing) {
	const ecs::EntityID walker = addMarker(kSeenPoint);
	seen.world.addComponent<ecs::AgentRadius>(walker, ecs::AgentRadius{});
	clickAt(kSeenPoint);
	EXPECT_TRUE(selected<world_sim::NoSelection>());
	seen.world.removeComponent<ecs::AgentRadius>(walker);
	ecs::joinColony(seen.world, walker);
	clickAt(kSeenPoint);
	EXPECT_FALSE(selected<world_sim::GroundThingSelection>());
}

TEST_F(SelectionVisibilityTest, MoverThatIsNotAColonistIsSelectableOnlyWhileVisible) {
	seen.addColonist({0.0F, 0.0F}, 15.0F);
	const auto addAnimal = [this](glm::vec2 at) {
		const ecs::EntityID animal = addMarker(at, kPlain);
		seen.world.addComponent<ecs::AgentRadius>(animal, ecs::AgentRadius{});
		seen.world.addComponent<ecs::WildAnimal>(animal, ecs::WildAnimal{seen.world.liveAnimals().nextLooseKey(ecs::test::kLanding.chunk())});
	};
	addAnimal({10.0F, 0.0F});
	addAnimal({30.0F, 0.0F});
	seen.look();
	ASSERT_TRUE(seen.visibility.isVisible(ecs::test::pointFromLanding({10.0F, 0.0F})));
	ASSERT_TRUE(seen.visibility.isSeen(ecs::test::pointFromLanding({30.0F, 0.0F})));
	ASSERT_FALSE(seen.visibility.isVisible(ecs::test::pointFromLanding({30.0F, 0.0F})));
	clickAt({10.0F, 0.0F});
	EXPECT_TRUE(selected<world_sim::AnimalSelection>());
	clickAt({30.0F, 0.0F});
	EXPECT_TRUE(selected<world_sim::NoSelection>());
}

TEST_F(SelectionVisibilityTest, RevealTurnsTheRulesOff) {
	addPile(kUnseenPoint);
	placeTrees({{50.0F, 20.0F}});
	seen.visibility.setRevealed(true);
	clickAt(kUnseenPoint);
	EXPECT_TRUE(selected<world_sim::ResourcePileSelection>());
	clickAt({50.0F, 20.0F});
	EXPECT_TRUE(selected<world_sim::WorldEntitySelection>());
}

// ─── Placed parts items (rotatable-placed-items 15) ─────────────────────────────────────────────────────────

namespace {

	using namespace assets::parts_fixtures;

	// TestPartsBox-sized boxes on seen ground.
	class SelectionPartsTest : public PartsTest {
	  protected:
		void SetUp() override {
			PartsTest::SetUp();
			writeDef("Box", "<parts>" + block("box", -0.6F, -0.3F, 0.6F, 0.3F, 0.0F, 0.8F) + "</parts><placements>" + place("box") + "</placements>");
			// The crate a packaged thing stands on, the size of the shipped one: a deck and a post at each corner.
			writeDef(
				worldview::kCrateDefName,
				"<parts>" + block("deck", -0.48F, -0.33F, 0.48F, 0.33F, 0.0F, 0.0F) + block("post", -0.025F, -0.025F, 0.025F, 0.025F, 0.0F, 0.2F) +
					"</parts><placements>" + place("deck") + place("post", -0.455F, -0.305F) + place("post", 0.455F, -0.305F) +
					place("post", 0.455F, 0.305F) + place("post", -0.455F, 0.305F) + "</placements>"
			);
			ASSERT_NE(load("Box"), nullptr);
			placement = std::make_unique<assets::PlacementExecutor>(assets::AssetRegistry::Get());
			selection = std::make_unique<world_sim::SelectionSystem>(world_sim::SelectionSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.placementExecutor = placement.get(),
				.constructionWorld = &construction,
				.movers = &movers,
				.callbacks = {}
			});
		}

		ecs::EntityID addBox(glm::vec2 at, double degrees) { return addBox(ecs::test::pointFromLanding(at), degrees); }
		ecs::EntityID addBox(world::WorldPoint at, double degrees) {
			const ecs::EntityID box = seen.world.createEntity();
			ecs::setPosition(seen.world, box, at);
			seen.world.addComponent<ecs::Rotation>(box, ecs::Rotation{assets::turnRadiansFromQuanta(assets::turnQuantaFromDegrees(degrees))});
			seen.world.addComponent<ecs::Appearance>(box, ecs::Appearance{"Box", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			return box;
		}

		// Someone standing clear of the boxes takes `thing` up, and the picture shows him with it.
		ecs::EntityID carryOff(ecs::EntityID thing) {
			const ecs::EntityID carrier = worldview::test::addCarrier(seen.world, ecs::test::pointFromLanding({-6.0F, -6.0F}));
			worldview::test::lift(seen.world, carrier, thing);
			worldview::test::showNow(seen.world, movers);
			return carrier;
		}

		// Whole hundredths of a degree, so nothing is left between the turn and the one things are drawn for.
		static constexpr std::array<double, 6> kViewDegrees{0.0, 1.0, 5.0, 17.0, 45.0, 90.0};

		// Looks at `byThePole` so that what stands there is turned by so many degrees.
		world::ViewTurn turnView(double degrees) {
			seen.visibility.setRevealed(true);
			seen.camera.setRedrawTurn(0.0);
			seen.camera.setCenter(worldview::test::middleTurning(byThePole, degrees));
			return world::ViewTurn(seen.camera.ground().at(byThePole));
		}

		// The furniture a click at `meters` selects, or 0.
		ecs::EntityID clickAt(glm::vec2 meters) { return clickOn(seen.screenOf(meters)); }
		// The same for one so many metres right of `byThePole` and down the screen from it.
		ecs::EntityID clickByThePole(glm::vec2 seenMeters) {
			const cedar::Vec2 at = seen.camera.worldToScreen(byThePole, kViewportWidth, kViewportHeight, world_sim::testing::kPixelsPerMeter);
			return clickOn(glm::vec2(at.x, at.y) + seenMeters * world_sim::testing::kPixelsPerMeter * seen.camera.zoom());
		}
		ecs::EntityID clickOn(glm::vec2 screen) {
			selection->clearSelection();
			selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
			const auto* furniture = std::get_if<world_sim::FurnitureSelection>(&selection->current());
			return furniture != nullptr ? furniture->entityId : 0;
		}

		// Whether a point lies in a box's hit region at its turn.
		static bool inHitRegion(glm::vec2 boxAt, double degrees, glm::vec2 point) {
			assets::AssetRegistry&		  registry = assets::AssetRegistry::Get();
			const assets::ItemSilhouette* item = registry.itemSilhouette(registry.templateId("Box", {}), assets::turnQuantaFromDegrees(degrees));
			const geometry::Vec2i64		  local = geometry::quantize(cedar::Vec2{point.x - boxAt.x, point.y - boxAt.y});
			return std::any_of(item->silhouette.hitRegion.begin(), item->silhouette.hitRegion.end(), [&](const geometry::Ring& ring) {
				return geometry::pointInPolygon(local, ring) == geometry::PointInPolygon::Inside;
			});
		}
		// Whether that is the same all round the point, as far as places are rounded.
		static bool isPlain(glm::vec2 boxAt, double degrees, glm::vec2 point) {
			constexpr float kAside = ecs::test::kPlaceRoundingMeters;
			const bool		hit = inHitRegion(boxAt, degrees, point);
			return std::ranges::all_of(
				std::array{glm::vec2{kAside, 0.0F}, glm::vec2{-kAside, 0.0F}, glm::vec2{0.0F, kAside}, glm::vec2{0.0F, -kAside}},
				[&](glm::vec2 aside) { return inHitRegion(boxAt, degrees, point + aside) == hit; }
			);
		}

		const world::WorldPoint						byThePole = world::test::pointAt(worldview::test::kTurningPlace);
		world_sim::testing::SeenWorld				seen;
		construction::ConstructionWorld				construction;
		worldview::DrawnMovers						movers;
		std::unique_ptr<assets::PlacementExecutor>	placement;
		std::unique_ptr<world_sim::SelectionSystem> selection;
	};

} // namespace

// A packaged item is furniture in its crate, whatever else it carries.
TEST_F(SelectionPartsTest, APackagedItemStaysFurniture) {
	const glm::vec2		at{5.0F, 5.0F};
	const ecs::EntityID box = addBox(at, 0.0);
	seen.world.addComponent<ecs::Packaged>(box, ecs::Packaged{});
	EXPECT_EQ(clickAt(worldview::packagedFootprintCenter(at)), box) << "its crate stands on the middle of its ground";
}

// A turned box is clicked on its turned shape, and a click beside it selects nothing.
TEST_F(SelectionPartsTest, ATurnedItemIsClickedOnItsTurnedShape) {
	const glm::vec2		at{5.0F, 5.0F};
	const ecs::EntityID box = addBox(at, 35.0);
	EXPECT_EQ(clickAt(at), box);
	EXPECT_EQ(clickAt(at + glm::vec2{1.5F, 0.0F}), 0U);
	const glm::vec2 squareCorner = at + glm::vec2{0.58F, 0.28F}; // inside the box at turn 0
	ASSERT_FALSE(inHitRegion(at, 35.0, squareCorner));
	EXPECT_EQ(clickAt(squareCorner), 0U);
}

// With the view turned, a box is clicked on what it looks like from there: the shape of its own turn and the view's.
TEST_F(SelectionPartsTest, InATurnedViewAnItemIsClickedOnTheShapeSeen) {
	const ecs::EntityID box = addBox(byThePole, 35.0);
	for (const double viewDegrees : kViewDegrees) {
		SCOPED_TRACE(viewDegrees);
		turnView(viewDegrees);
		size_t hits = 0;
		for (float x = -0.9F; x <= 0.9F; x += 0.06F) {
			for (float y = -1.2F; y <= 0.9F; y += 0.06F) {
				const glm::vec2 seenFromIt{x, y};
				if (!isPlain({0.0F, 0.0F}, 35.0 + viewDegrees, seenFromIt)) {
					continue;
				}
				const bool hit = inHitRegion({0.0F, 0.0F}, 35.0 + viewDegrees, seenFromIt);
				hits += hit ? 1 : 0;
				EXPECT_EQ(clickByThePole(seenFromIt), hit ? box : 0U) << "at (" << x << ", " << y << ")";
			}
		}
		EXPECT_GT(hits, 100U);
	}
}

// And of two that overlap there, the one lower on the screen is picked, wherever it is on the map.
TEST_F(SelectionPartsTest, InATurnedViewTheItemDrawnInFrontIsPicked) {
	for (const double viewDegrees : kViewDegrees) {
		SCOPED_TRACE(viewDegrees);
		const world::ViewTurn view = turnView(viewDegrees);
		const glm::vec2		  frontSeen{0.3F, viewDegrees < 45.0 ? 0.9F : 1.25F}; // clear of the other on the ground
		const ecs::EntityID	  behind = addBox(byThePole, 35.0);
		const ecs::EntityID	  front = addBox(byThePole + view.toGround(frontSeen), 0.0);
		size_t				  overlapping = 0;
		for (float x = -0.9F; x <= 1.2F; x += 0.06F) {
			for (float y = -0.9F; y <= 1.8F; y += 0.06F) {
				const glm::vec2 seenFromIt{x, y};
				if (inHitRegion({0.0F, 0.0F}, 35.0 + viewDegrees, seenFromIt) && inHitRegion(frontSeen, viewDegrees, seenFromIt) &&
					isPlain(frontSeen, viewDegrees, seenFromIt)) {
					++overlapping;
					EXPECT_EQ(clickByThePole(seenFromIt), front) << "at (" << x << ", " << y << ")";
				}
			}
		}
		EXPECT_GT(overlapping, 0U);
		seen.world.destroyEntity(behind);
		seen.world.destroyEntity(front);
		seen.world.update(0.0F);
	}
}

// Where two placed boxes overlap on the screen, a click picks the one drawn in front there, not the nearer centre.
TEST_F(SelectionPartsTest, OfTwoOverlappingItemsTheOneDrawnInFrontIsPicked) {
	const glm::vec2		behindAt{5.0F, 5.0F};
	const glm::vec2		frontAt = behindAt + glm::vec2{0.6F, 0.7F};
	(void)addBox(behindAt, 35.0);
	const ecs::EntityID front = addBox(frontAt, 0.0);
	size_t				overlapping = 0;
	size_t				nearerTheBack = 0;
	for (float x = -0.5F; x <= 1.5F; x += 0.05F) {
		for (float y = -0.8F; y <= 1.2F; y += 0.05F) {
			const glm::vec2 point = behindAt + glm::vec2{x, y};
			if (!inHitRegion(behindAt, 35.0, point) || !inHitRegion(frontAt, 0.0, point)) {
				continue;
			}
			++overlapping;
			const glm::vec2 toBehind = point - behindAt;
			const glm::vec2 toFront = point - frontAt;
			nearerTheBack += (toBehind.x * toBehind.x) + (toBehind.y * toBehind.y) < (toFront.x * toFront.x) + (toFront.y * toFront.y) ? 1 : 0;
			EXPECT_EQ(clickAt(point), front) << "at (" << point.x << ", " << point.y << ")";
		}
	}
	EXPECT_GT(overlapping, 0U);
	EXPECT_GT(nearerTheBack, 0U) << "some of those clicks are nearer the box behind";
}

// A packaged thing whose def is not a parts def is drawn as a bare crate, and is picked and outlined as that crate.
TEST_F(SelectionPartsTest, APackagedThingWithNoPartsIsPickedAndOutlinedAsItsCrate) {
	const glm::vec2		at{0.0F, 5.0F}; // straight south of the camera, where the view turns nothing
	const ecs::EntityID thing = seen.world.createEntity();
	ecs::setPosition(seen.world, thing, ecs::test::pointFromLanding(at));
	seen.world.addComponent<ecs::Rotation>(thing, ecs::Rotation{0.0F});
	seen.world.addComponent<ecs::Appearance>(thing, ecs::Appearance{"NoSuchDef", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	seen.world.addComponent<ecs::Packaged>(thing, ecs::Packaged{});
	const worldview::CratedItem& crated = worldview::cratedItem("NoSuchDef");
	ASSERT_NE(crated.crateTemplate, 0U);
	ASSERT_EQ(crated.itemTemplate, 0U);
	EXPECT_EQ(clickAt(worldview::packagedFootprintCenter(at)), thing);
	const worldview::SelectionOutline outline = selection->buildEntityOutline();
	ASSERT_TRUE(outline.valid);
	EXPECT_EQ(outline.itemLayout, assets::AssetRegistry::Get().stripLayout(crated.crateTemplate, worldview::kGroundCrateTurnQuanta));
}

// A packaged item a colonist is carrying is not drawn where it was, so it isn't picked there. It is picked and outlined
// where the picture has it, which may be behind the simulation, through its lift, its set-down, and its install.
TEST_F(SelectionPartsTest, ACarriedPackagedItemIsNotPicked) {
	const glm::vec2		at{5.0F, 5.0F};
	const ecs::EntityID box = addBox(at, 0.0);
	seen.world.addComponent<ecs::Packaged>(box, ecs::Packaged{});
	const glm::vec2 crate = worldview::packagedFootprintCenter(at);
	EXPECT_EQ(clickAt(crate), box) << "packaged and on the ground";
	const auto outlined = [&] {
		selection->setSelection(world_sim::FurnitureSelection{box, "Box", ecs::test::pointFromLanding(at), true});
		return selection->buildEntityOutline().valid;
	};

	const ecs::EntityID carrier = worldview::test::addCarrier(seen.world, ecs::test::pointFromLanding({-6.0F, -6.0F}));
	worldview::test::showNow(seen.world, movers);
	worldview::test::lift(seen.world, carrier, box);
	movers.record(seen.world, 1.0);
	EXPECT_EQ(clickAt(crate), box) << "lifted, and still drawn on the ground";
	EXPECT_TRUE(outlined());
	movers.showAt(movers.latest());
	EXPECT_EQ(clickAt(crate), 0U);
	EXPECT_FALSE(outlined());

	auto&			inventory = *seen.world.getComponent<ecs::Inventory>(carrier);
	const glm::vec2 setDownAt{5.0F, 2.0F};
	const glm::vec2 setDownCrate = worldview::packagedFootprintCenter(setDownAt);
	ecs::setDownPackage(seen.world, inventory, ecs::test::pointFromLanding(setDownAt), {});
	movers.record(seen.world, 1.0);
	EXPECT_EQ(clickAt(setDownCrate), 0U) << "set down, and still drawn in his arms";
	EXPECT_FALSE(outlined());
	movers.showAt(movers.latest());
	EXPECT_EQ(clickAt(setDownCrate), box);
	EXPECT_TRUE(outlined());

	worldview::test::lift(seen.world, carrier, box);
	worldview::test::showNow(seen.world, movers);
	inventory.carryingPackagedEntity.reset();
	ecs::install(seen.world, box, ecs::test::pointFromLanding(at), std::nullopt);
	movers.record(seen.world, 1.0);
	EXPECT_EQ(clickAt(at), 0U) << "installed, and still drawn in his arms";
	EXPECT_FALSE(outlined());
	movers.showAt(movers.latest());
	EXPECT_EQ(clickAt(at), box);
	EXPECT_TRUE(outlined());
}

// The ghost at the spot a crate waits to be installed at picks the crate's item, on the shape it is drawn there at its
// target's turn, until it is installed: in a colonist's hands too, unless it has no spot (a crate carried off a site).
TEST_F(SelectionPartsTest, TheGhostOfAnItemWaitingToBeInstalledPicksIt) {
	const glm::vec2		crateAt{5.0F, 5.0F};
	const glm::vec2		ghostAt{9.0F, 5.0F};
	const ecs::EntityID box = addBox(crateAt, 0.0);
	seen.world.addComponent<ecs::Packaged>(box, ecs::Packaged{});
	ASSERT_EQ(clickAt(ghostAt), 0U) << "no spot chosen yet";

	auto& packaged = *seen.world.getComponent<ecs::Packaged>(box);
	packaged.targetPosition = ecs::test::pointFromLanding(ghostAt);
	packaged.targetRotation = assets::turnRadiansFromQuanta(assets::turnQuantaFromDegrees(35.0));
	EXPECT_EQ(clickAt(ghostAt), box);
	const auto* furniture = std::get_if<world_sim::FurnitureSelection>(&selection->current());
	ASSERT_NE(furniture, nullptr);
	EXPECT_TRUE(furniture->isPackaged) << "the panel its crate opens";
	EXPECT_EQ(furniture->point, ecs::test::pointFromLanding(crateAt));
	EXPECT_EQ(clickAt(worldview::packagedFootprintCenter(crateAt)), box) << "its crate still picks it";

	const glm::vec2 squareCorner{0.58F, 0.28F}; // inside the box at its own turn, 0
	ASSERT_TRUE(inHitRegion(ghostAt, 0.0, ghostAt + squareCorner));
	ASSERT_FALSE(inHitRegion(ghostAt, 35.0, ghostAt + squareCorner));
	EXPECT_EQ(clickAt(ghostAt + squareCorner), 0U) << "at the target's turn";

	static_cast<void>(carryOff(box));
	EXPECT_EQ(clickAt(ghostAt), box) << "carried";
	EXPECT_EQ(clickAt(worldview::packagedFootprintCenter(crateAt)), 0U) << "no longer where it lay";
	packaged.targetPosition.reset();
	EXPECT_EQ(clickAt(ghostAt), 0U) << "carried with no spot";
}

// A ghost draws over what lies under it, so it is picked first, and another click on the spot reaches the thing under it.
TEST_F(SelectionPartsTest, AGhostOverAnotherCrateIsPickedFirst) {
	const glm::vec2		at{5.0F, 5.0F};
	const ecs::EntityID under = addBox(at, 0.0);
	seen.world.addComponent<ecs::Packaged>(under, ecs::Packaged{});
	const glm::vec2 click = worldview::packagedFootprintCenter(at);
	ASSERT_EQ(clickAt(click), under);
	const ecs::EntityID waiting = addBox({9.0F, 5.0F}, 0.0);
	seen.world.addComponent<ecs::Packaged>(waiting, ecs::Packaged{.targetPosition = ecs::test::pointFromLanding(click)});
	EXPECT_EQ(clickAt(click), waiting);

	const glm::vec2 screen = seen.screenOf(click);
	selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
	const auto* second = std::get_if<world_sim::FurnitureSelection>(&selection->current());
	ASSERT_NE(second, nullptr);
	EXPECT_EQ(second->entityId, under);
}

// A station on the ground in its crate is crated furniture, to be placed, and not picked while carried; installed, it is
// a station.
TEST_F(SelectionPartsTest, ACratedStationIsPickedAsCratedFurnitureAndAnInstalledOneAsAStation) {
	const glm::vec2		stationAt{8.0F, 5.0F};
	const ecs::EntityID station = addBox(stationAt, 35.0);
	seen.world.addComponent<ecs::WorkQueue>(station, ecs::WorkQueue{});
	seen.world.addComponent<ecs::Packaged>(station, ecs::Packaged{});
	const glm::vec2 crateAt = worldview::packagedFootprintCenter(stationAt);
	EXPECT_EQ(clickAt(crateAt), station) << "a packaged station on the ground";
	const auto* crated = std::get_if<world_sim::FurnitureSelection>(&selection->current());
	ASSERT_NE(crated, nullptr);
	EXPECT_TRUE(crated->isPackaged) << "so its panel offers Place";
	const ecs::EntityID carrier = carryOff(station);
	EXPECT_EQ(clickAt(crateAt), 0U) << "carried";
	EXPECT_FALSE(std::holds_alternative<world_sim::CraftingStationSelection>(selection->current()));

	seen.world.getComponent<ecs::Inventory>(carrier)->carryingPackagedEntity.reset();
	ecs::install(seen.world, station, ecs::test::pointFromLanding(stationAt), std::nullopt);
	movers.record(seen.world, 1.0);
	const glm::vec2 screen = seen.screenOf(stationAt);
	selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
	EXPECT_FALSE(std::holds_alternative<world_sim::CraftingStationSelection>(selection->current())) << "still drawn in his arms";
	movers.showAt(movers.latest());
	selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
	const auto* installed = std::get_if<world_sim::CraftingStationSelection>(&selection->current());
	ASSERT_NE(installed, nullptr) << "installed, it is a station";
	EXPECT_EQ(installed->entityId, station);
}

// A packaged item set down just south of a placed one: its crate draws over the placed item where they overlap, so a
// click there picks the crate, whatever kinds the two are.
TEST_F(SelectionPartsTest, ACrateDrawnInFrontOfAPlacedItemIsPicked) {
	const glm::vec2		crateAt{5.0F, 5.6F};
	const glm::vec2		overlap{5.0F, 5.1F};
	const ecs::EntityID crate = addBox(crateAt, 0.0);
	seen.world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	ASSERT_EQ(clickAt(overlap), crate) << "the point is on the crate";
	(void)addBox({5.0F, 5.0F}, 0.0);
	ASSERT_TRUE(inHitRegion({5.0F, 5.0F}, 0.0, overlap)) << "and on the placed box behind it";
	EXPECT_EQ(clickAt(overlap), crate);
}

// An installed station outlines as its turned item; packaged it is crated furniture, outlined as the item that stands
// on its crate, at the size and the place it is drawn there, and with no outline at all while a colonist carries it.
TEST_F(SelectionPartsTest, APackagedStationOutlinesAsTheItemOnItsCrate) {
	const glm::vec2		at{0.0F, 5.0F}; // straight south of the camera, where the view turns nothing
	const ecs::EntityID station = addBox(at, 35.0);
	seen.world.addComponent<ecs::WorkQueue>(station, ecs::WorkQueue{});
	selection->setSelection(world_sim::CraftingStationSelection{station, "Box", ecs::test::pointFromLanding(at)});
	const worldview::SelectionOutline installed = selection->buildEntityOutline();
	ASSERT_TRUE(installed.valid);
	EXPECT_NE(installed.itemLayout, nullptr) << "installed: the turned item's strip pieces";

	seen.world.addComponent<ecs::Packaged>(station, ecs::Packaged{});
	selection->setSelection(world_sim::FurnitureSelection{station, "Box", ecs::test::pointFromLanding(at), true});
	const worldview::SelectionOutline packaged = selection->buildEntityOutline();
	ASSERT_TRUE(packaged.valid);
	ASSERT_NE(packaged.itemLayout, nullptr);
	const worldview::CratedItem& crated = worldview::cratedItem("Box");
	ASSERT_NE(crated.itemTemplate, 0U);
	EXPECT_LT(crated.scalePermille, 1000U) << "a box a metre wide is shrunk onto the crate";
	EXPECT_EQ(packaged.itemLayout, assets::AssetRegistry::Get().stripLayout(crated.itemTemplate, worldview::kGroundCrateTurnQuanta))
		<< "the fitted item's strip pieces as it stands on the crate, and not the installed item's at its turn";
	const glm::vec2 stands = worldview::ViewFrame(packaged.origin, seen.camera.ground()).meters(ecs::test::pointFromLanding(at));
	EXPECT_LT(
		glm::distance(packaged.itemPosition, worldview::cratedItemPosition(crated, worldview::packagedFootprintCenter(stands), 0.0F)),
		ecs::test::kPlaceRoundingMeters
	);

	static_cast<void>(carryOff(station));
	EXPECT_FALSE(selection->buildEntityOutline().valid) << "in a colonist's arms it is not where its entity is";
}

// A tool opened from a storage container's contents isn't drawn, so the container is outlined for it, as it is selected by
// itself, in its crate too. Taken out, the tool has no outline on a colonist and its own where it is laid down.
TEST_F(SelectionPartsTest, AnItemInAStorageContainerOutlinesTheContainerUntilItIsTakenOut) {
	folder.write("Mallet/mallet.svg", svg(0.2F, 0.4F));
	folder.write(
		"Mallet/Mallet.xml",
		"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Mallet</defName><assetType>simple</assetType><svgPath>mallet.svg</svgPath>"
		"<worldHeight>0.4</worldHeight><category>Tool</category><toolType>Mallet</toolType><item><stackSize>1</stackSize></item>"
		"<capabilities><carryable quantity=\"1\"/></capabilities></AssetDef></AssetDefinitions>"
	);
	ASSERT_NE(load("Mallet"), nullptr);
	const auto addContainer = [this](glm::vec2 at) {
		const ecs::EntityID container = addBox(at, 35.0);
		seen.world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		seen.world.addComponent<ecs::StorageConfiguration>(container, ecs::StorageConfiguration::createAcceptAll({assets::ItemCategory::Tool}));
		return container;
	};
	const glm::vec2		at{0.0F, 5.0F};
	const ecs::EntityID container = addContainer(at);
	const ecs::EntityID otherContainer = addContainer({4.0F, 5.0F});
	const ecs::EntityID carrier = worldview::test::addCarrier(seen.world, ecs::test::pointFromLanding({-6.0F, -6.0F}));
	const auto			held = [this](ecs::EntityID holder) -> ecs::Inventory& { return *seen.world.getComponent<ecs::Inventory>(holder); };
	ASSERT_TRUE(held(container).addItem(ecs::makeGoods(seen.world, "Mallet", 1)).empty());
	const ecs::EntityID item = held(container).items.front().uniqueItem;
	worldview::test::showNow(seen.world, movers);

	const auto outlineOf = [this](const world_sim::Selection& selected) {
		selection->setSelection(selected);
		return selection->buildEntityOutline();
	};
	const auto expectOutlined = [&](ecs::EntityID outlined, const char* when) {
		SCOPED_TRACE(when);
		const bool isPackaged = seen.world.hasComponent<ecs::Packaged>(outlined);
		const worldview::SelectionOutline byItself = outlineOf(world_sim::FurnitureSelection{outlined, "Box", ecs::test::pointFromLanding(at), isPackaged});
		const worldview::SelectionOutline inIt = outlineOf(world_sim::ItemSelection{.entityId = item, .container = container});
		ASSERT_TRUE(byItself.valid);
		ASSERT_TRUE(inIt.valid);
		EXPECT_EQ(inIt.itemLayout, byItself.itemLayout);
		EXPECT_EQ(inIt.itemPosition, byItself.itemPosition);
		EXPECT_EQ(inIt.pieces.size(), byItself.pieces.size());
	};
	expectOutlined(container, "in the container");
	seen.world.addComponent<ecs::Packaged>(container, ecs::Packaged{});
	expectOutlined(container, "in the container in its crate");

	// The selection stays as it is from here on, as the item goes from place to place.
	ASSERT_TRUE(held(carrier).addItem(held(container).takeFromSlot(0, 1)).empty());
	EXPECT_FALSE(selection->buildEntityOutline().valid) << "on a colonist";
	ecs::Goods			carried = held(carrier).takeFromSlot(0, 1);
	const ecs::EntityID pile = seen.world.createEntity();
	const glm::vec2		laidAt{0.0F, 8.0F};
	ecs::setPosition(seen.world, pile, ecs::test::pointFromLanding(laidAt));
	seen.world.addComponent<ecs::Rotation>(pile, ecs::Rotation{});
	seen.world.addComponent<ecs::Appearance>(pile, ecs::Appearance{"Mallet", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	ecs::makeLoosePile(seen.world, pile, ecs::test::pointFromLanding(laidAt), std::move(carried));
	const worldview::SelectionOutline onTheGround = selection->buildEntityOutline();
	ASSERT_TRUE(onTheGround.valid);
	EXPECT_EQ(onTheGround.itemLayout, nullptr) << "the tool's, and not the container's";
	const worldview::SelectionOutline ofThePile = outlineOf(world_sim::ResourcePileSelection{pile, "Mallet", ecs::test::pointFromLanding(laidAt)});
	ASSERT_EQ(onTheGround.pieces.size(), 1U);
	ASSERT_EQ(ofThePile.pieces.size(), 1U);
	EXPECT_EQ(onTheGround.pieces.front().anchorY, ofThePile.pieces.front().anchorY);

	ASSERT_TRUE(held(otherContainer).addItem(ecs::liftFromPile(*seen.world.getComponent<ecs::ResourceStack>(pile), "Mallet", 1)).empty());
	expectOutlined(otherContainer, "put away in another container");

	// Another item, selected next, is in its own container and not where the last one was found.
	ASSERT_TRUE(held(container).addItem(ecs::makeGoods(seen.world, "Mallet", 1)).empty());
	const ecs::EntityID				  anotherItem = held(container).items.front().uniqueItem;
	const worldview::SelectionOutline ofTheContainer = outlineOf(world_sim::FurnitureSelection{container, "Box", ecs::test::pointFromLanding(at), true});
	const worldview::SelectionOutline ofAnotherItem = outlineOf(world_sim::ItemSelection{.entityId = anotherItem, .container = container});
	ASSERT_TRUE(ofTheContainer.valid);
	ASSERT_TRUE(ofAnotherItem.valid);
	EXPECT_EQ(ofAnotherItem.itemPosition, ofTheContainer.itemPosition);
}

// The outline of a selected colonist is keyed by the very depth key DynamicEntityRenderSystem sorts him by, and sits
// behind him when his def has a motion. Both sides live in different libraries, so the test is here, where the system
// that builds the outline and the renderer are both reachable.
namespace {

	class SelectionAnimatedOutlineTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			const std::string square = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 60 100\">"
									   "<g id=\"leg\"><path d=\"M20,60 L40,60 L40,95 L20,95 Z\" fill=\"#403a45\"/></g>"
									   "<g id=\"torso\"><path d=\"M15,20 L45,20 L45,60 L15,60 Z\" fill=\"#808080\"/></g></svg>";
			folder.write("Test_Walker/walker.svg", square);
			folder.write(
				"Test_Walker/walker.motion.xml",
				"<Motion><clip name=\"walk\" stride=\"0.8\"><drive part=\"leg\" node=\"0\" channel=\"rotation\" fn=\"sine\" amp=\"14\" freq=\"1\" phase=\"0.0\"/></clip></Motion>"
			);
			folder.write(
				"Test_Walker/Test_Walker.xml",
				"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Test_Walker</defName><assetType>simple</assetType>"
				"<svgPath>walker.svg</svgPath><motion>walker.motion.xml</motion><worldHeight>1.0</worldHeight></AssetDef></AssetDefinitions>"
			);
			folder.write("Test_Still/Test_Still.svg", square);
			folder.write(
				"Test_Still/Test_Still.xml",
				"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Test_Still</defName><assetType>simple</assetType>"
				"<svgPath>Test_Still.svg</svgPath><worldHeight>1.0</worldHeight></AssetDef></AssetDefinitions>"
			);
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clearDefinitions();
			registry.loadDefinitionsFromFolder(folder.root.string(), assets::AssetChecks::Authoring);
			ASSERT_NE(registry.getDefinition("Test_Walker"), nullptr);
			ASSERT_NE(registry.getDefinition("Test_Still"), nullptr);
			render.setOrigin(seen.camera.currentChunk(), seen.camera.ground());
			selection = std::make_unique<world_sim::SelectionSystem>(world_sim::SelectionSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.placementExecutor = nullptr,
				.constructionWorld = &construction,
				.movers = &movers,
				.renderSystem = &render,
				.callbacks = {}
			});
		}

		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		// A colonist drawn as `defName` at (3, 4.37), selected.
		ecs::EntityID addSelected(const char* defName) {
			const ecs::EntityID colonist = seen.addColonist({3.0F, 4.37F}, 5.0F);
			seen.world.addComponent<ecs::Rotation>(colonist, ecs::Rotation{0.0F});
			seen.world.addComponent<ecs::Appearance>(colonist, ecs::Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			seen.world.addComponent<ecs::AgentRadius>(colonist, ecs::AgentRadius{});
			selection->setSelection(world_sim::ColonistSelection{colonist});
			return colonist;
		}

		assets::TempAssetFolder						folder;
		world_sim::testing::SeenWorld				seen;
		ecs::TimeSystem&							time = seen.world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem		render;
		worldview::DrawnMovers						movers;
		construction::ConstructionWorld				construction;
		std::unique_ptr<world_sim::SelectionSystem> selection;
	};

} // namespace

TEST_F(SelectionAnimatedOutlineTest, AWalkersOutlineIsKeyedByTheRendererAndSitsBehindHim) {
	(void)addSelected("Test_Walker");
	seen.look();
	worldview::test::drawFrame(seen.world, movers, render, 0.016F);
	const std::vector<assets::EntitySprite>& drawn = render.getRenderData();
	ASSERT_EQ(drawn.size(), 1U);

	const worldview::SelectionOutline outline = selection->buildEntityOutline();
	ASSERT_TRUE(outline.valid);
	ASSERT_EQ(outline.pieces.size(), 1U);
	EXPECT_EQ(outline.pieces.front().anchorY, drawn.front().anchorY) << "bit for bit, so an equal-key ring can sit behind him";
	EXPECT_TRUE(outline.behindOwner);
}

// A wild animal selected while out of sight (by its held hunt badge) draws no outline, which would show where it has
// gone; back in sight it has one again.
TEST_F(SelectionAnimatedOutlineTest, AWildAnimalOutOfSightHasNoOutline) {
	seen.addColonist({0.0F, 0.0F}, 10.0F);
	const ecs::EntityID deer = seen.world.createEntity();
	ecs::setPosition(seen.world, deer, ecs::test::pointFromLanding({4.0F, 0.0F}));
	seen.world.addComponent<ecs::Rotation>(deer, ecs::Rotation{0.0F});
	seen.world.addComponent<ecs::Appearance>(deer, ecs::Appearance{"Test_Still", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	seen.world.addComponent<ecs::AgentRadius>(deer, ecs::AgentRadius{});
	seen.world.addComponent<ecs::WildAnimal>(deer, ecs::test::testAnimal());
	seen.look();
	worldview::test::drawFrame(seen.world, movers, render, 0.016F);
	selection->setSelection(world_sim::AnimalSelection{deer});
	EXPECT_TRUE(selection->buildEntityOutline().valid) << "in sight";

	ecs::setPosition(seen.world, deer, ecs::test::pointFromLanding({40.0F, 0.0F}));
	worldview::test::drawFrame(seen.world, movers, render, 0.016F);
	ASSERT_FALSE(seen.visibility.isVisible(ecs::test::pointFromLanding({40.0F, 0.0F})));
	EXPECT_FALSE(selection->buildEntityOutline().valid) << "out of sight";
}

// The picture may be behind the simulation: a mover is clicked and outlined where the player sees it, and nothing is
// found where it has got to since.
TEST_F(SelectionAnimatedOutlineTest, AMoverIsClickedAndOutlinedWhereItIsDrawn) {
	const ecs::EntityID colonist = addSelected("Test_Still");
	const ecs::EntityID deer = seen.world.createEntity();
	ecs::setPosition(seen.world, deer, ecs::test::pointFromLanding({6.0F, 4.37F}));
	seen.world.addComponent<ecs::Rotation>(deer, ecs::Rotation{0.0F});
	seen.world.addComponent<ecs::Appearance>(deer, ecs::Appearance{"Test_Still", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	seen.world.addComponent<ecs::AgentRadius>(deer, ecs::AgentRadius{});
	seen.world.addComponent<ecs::WildAnimal>(deer, ecs::test::testAnimal());
	seen.visibility.setRevealed(true);
	movers.record(seen.world, 1.0);
	const double before = movers.latest();
	for (const ecs::EntityID mover : {colonist, deer}) {
		seen.world.addComponent<ecs::Velocity>(mover, ecs::Velocity{{1.0F, 0.0F}});
		ecs::setPosition(seen.world, mover, seen.world.getComponent<ecs::Location>(mover)->point + glm::vec2{1.0F, 0.0F});
	}
	movers.record(seen.world, 1.0);

	const auto clicked = [&](glm::vec2 meters) -> ecs::EntityID {
		selection->clearSelection();
		const glm::vec2 screen = seen.screenOf(meters);
		selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
		if (const auto* picked = std::get_if<world_sim::ColonistSelection>(&selection->current())) {
			return picked->entityId;
		}
		const auto* animal = std::get_if<world_sim::AnimalSelection>(&selection->current());
		return animal != nullptr ? animal->entityId : ecs::kInvalidEntity;
	};
	movers.showAt(before);
	render.collect(seen.world, movers);
	EXPECT_EQ(clicked({3.0F, 4.3F}), colonist);
	const worldview::SelectionOutline outline = selection->buildEntityOutline();
	ASSERT_TRUE(outline.valid);
	EXPECT_EQ(outline.pieces.front().anchorY, render.getRenderData().front().anchorY);
	const std::vector<cedar::Vec2>& ring = outline.pieces.front().lines.front();
	const auto [left, right] = std::ranges::minmax_element(ring, {}, &cedar::Vec2::x);
	EXPECT_NEAR((left->x + right->x) / 2.0F, render.getRenderData().front().position.x, 0.05F) << "round him as he is drawn";
	EXPECT_EQ(clicked({6.0F, 4.3F}), deer);
	EXPECT_EQ(clicked({4.0F, 4.3F}), ecs::kInvalidEntity) << "where he truly is";
	EXPECT_EQ(clicked({7.0F, 4.3F}), ecs::kInvalidEntity);
	movers.showAt(movers.latest());
	EXPECT_EQ(clicked({4.0F, 4.3F}), colonist) << "once the picture has got there";
}

TEST_F(SelectionAnimatedOutlineTest, AnEntityWithNoMotionHasItsOutlineOverIt) {
	(void)addSelected("Test_Still");
	seen.look();
	worldview::test::drawFrame(seen.world, movers, render, 0.016F);
	const std::vector<assets::EntitySprite>& drawn = render.getRenderData();
	ASSERT_EQ(drawn.size(), 1U);

	const worldview::SelectionOutline outline = selection->buildEntityOutline();
	ASSERT_TRUE(outline.valid);
	ASSERT_EQ(outline.pieces.size(), 1U);
	EXPECT_EQ(outline.pieces.front().anchorY, drawn.front().anchorY);
	EXPECT_FALSE(outline.behindOwner);
}

// A skeleton figure has no template silhouette: he is clicked and outlined on the shape his pose draws
// (skeleton-figures.md, section 5.11), which the render system holds.
namespace {

	class SelectionFigureTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ASSERT_TRUE(human.loaded);
			render.setOrigin(seen.camera.currentChunk(), seen.camera.ground());
			selection = std::make_unique<world_sim::SelectionSystem>(world_sim::SelectionSystem::Args{
				.world = &seen.world,
				.camera = &seen.camera,
				.placementExecutor = nullptr,
				.constructionWorld = &construction,
				.movers = &movers,
				.renderSystem = &render,
				.callbacks = {}
			});
			colonist = seen.addColonist(kStands, 5.0F);
			world_sim::testing::drawAsHuman(seen.world, colonist);
			worldview::test::drawFrame(seen.world, movers, render, 0.016F);
		}

		[[nodiscard]] bool clickSelectsHim(glm::vec2 meters) { return clickSelectsHimOn(seen.screenOf(meters)); }
		[[nodiscard]] bool clickSelectsHimOn(glm::vec2 screen) {
			selection->clearSelection();
			selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
			const auto* picked = std::get_if<world_sim::ColonistSelection>(&selection->current());
			return picked != nullptr && picked->entityId == colonist;
		}

		static constexpr glm::vec2					kStands{3.0F, 4.37F};
		world_sim::testing::HumanFigureAssets		human;
		world_sim::testing::SeenWorld				seen;
		worldview::DynamicEntityRenderSystem		render;
		worldview::DrawnMovers						movers;
		construction::ConstructionWorld				construction;
		std::unique_ptr<world_sim::SelectionSystem> selection;
		ecs::EntityID								colonist = ecs::kInvalidEntity;
	};

} // namespace

TEST_F(SelectionFigureTest, AFigureIsClickedOnHisDrawnShape) {
	EXPECT_TRUE(clickSelectsHim(kStands + glm::vec2{0.0F, -0.62F})) << "his head, high above his feet";
	EXPECT_TRUE(clickSelectsHim(kStands + glm::vec2{0.0F, -0.3F})) << "his chest";
	EXPECT_FALSE(clickSelectsHim(kStands + glm::vec2{0.3F, 0.0F})) << "the ground beside his legs";
	EXPECT_FALSE(clickSelectsHim(kStands + glm::vec2{0.0F, -1.0F})) << "the air over his head";
}

// He stands up the screen from his feet whichever way the view is turned, and is outlined there.
TEST_F(SelectionFigureTest, InATurnedViewAFigureStillStandsUpTheScreen) {
	const world::WorldPoint byThePole = world::test::pointAt(worldview::test::kTurningPlace);
	ecs::setPosition(seen.world, colonist, byThePole);
	seen.visibility.setRevealed(true);
	for (const double viewDegrees : {5.0, 45.0, 90.0, 180.0}) {
		SCOPED_TRACE(viewDegrees);
		seen.camera.setCenter(worldview::test::middleTurning(byThePole, viewDegrees));
		render.setOrigin(byThePole.chunk(), seen.camera.ground());
		worldview::test::drawFrame(seen.world, movers, render, 0.016F);
		const cedar::Vec2 feet = seen.camera.worldToScreen(byThePole, kViewportWidth, kViewportHeight, world_sim::testing::kPixelsPerMeter);
		const auto		  by = [&](float right, float down) {
			   return glm::vec2(feet.x, feet.y) + glm::vec2(right, down) * world_sim::testing::kPixelsPerMeter * seen.camera.zoom();
		};
		EXPECT_TRUE(clickSelectsHimOn(by(0.0F, -0.62F))) << "his head";
		EXPECT_FALSE(clickSelectsHimOn(by(0.4F, 0.0F))) << "the ground beside his legs";
		EXPECT_FALSE(clickSelectsHimOn(by(0.0F, -1.0F))) << "the air over his head";
		selection->setSelection(world_sim::ColonistSelection{colonist});
		const worldview::SelectionOutline outline = selection->buildEntityOutline();
		ASSERT_TRUE(outline.valid);
		EXPECT_EQ(outline.pieces.front().anchorY, render.getRenderData().front().anchorY);
	}
}

TEST_F(SelectionFigureTest, AFiguresOutlineIsHisShapeAtHisKeyAndBehindHim) {
	selection->setSelection(world_sim::ColonistSelection{colonist});
	const std::vector<assets::EntitySprite>& drawn = render.getRenderData();
	ASSERT_EQ(drawn.size(), 1U);

	const worldview::SelectionOutline outline = selection->buildEntityOutline();
	ASSERT_TRUE(outline.valid);
	ASSERT_EQ(outline.pieces.size(), 1U);
	EXPECT_EQ(outline.pieces.front().anchorY, drawn.front().anchorY) << "bit for bit, so the ring sits behind him";
	EXPECT_TRUE(outline.behindOwner);
	ASSERT_EQ(outline.pieces.front().lines.size(), 1U) << "one body, one ring";
	glm::vec2 low{1.0e9F};
	glm::vec2 high{-1.0e9F};
	for (const cedar::Vec2& point : outline.pieces.front().lines.front()) {
		low = glm::min(low, glm::vec2{point.x, point.y});
		high = glm::max(high, glm::vec2{point.x, point.y});
	}
	const glm::vec2 feet = drawn.front().position;
	EXPECT_LT(low.y, feet.y - 0.6F) << "over his head";
	EXPECT_GT(low.y, feet.y - 0.9F);
	EXPECT_GT(high.y, feet.y) << "under his feet";
	EXPECT_LT(high.y, feet.y + 0.2F);
	EXPECT_GT(low.x, feet.x - 0.45F);
	EXPECT_LT(high.x, feet.x + 0.45F);
}

TEST_F(SelectionFigureTest, AGarmentOnTheGroundIsClickedAndOutlinedWhereItLies) {
	// One that lies far round: of two dozen made together, some are turned nearly as far as any is.
	ecs::Goods made = ecs::makeGoods(seen.world, "LongCoat", 24, "MaterialOne");
	ecs::Goods one = made.split(1);
	const auto lies = [&] { return worldview::looseItem(seen.world, "LongCoat", {}, one.uniqueItems().front()); };
	while (lies().turnRadians < 0.6F && !made.empty()) {
		ecs::spend(seen.world, std::exchange(one, made.split(1)));
	}
	ecs::spend(seen.world, std::move(made));
	const worldview::LooseItem look = lies();
	ASSERT_GE(look.turnRadians, 0.6F);

	const glm::vec2		at{5.0F, 6.0F};
	const ecs::EntityID coat = seen.world.createEntity();
	ecs::setPosition(seen.world, coat, ecs::test::pointFromLanding(at));
	seen.world.addComponent<ecs::Rotation>(coat, ecs::Rotation{});
	seen.world.addComponent<ecs::Appearance>(coat, ecs::Appearance{"LongCoat", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	ecs::makeLoosePile(seen.world, coat, ecs::test::pointFromLanding(at), std::move(one));
	worldview::test::drawFrame(seen.world, movers, render, 0.016F);
	const auto drawn = std::ranges::find(render.getRenderData(), "LongCoat", &assets::EntitySprite::defName);
	ASSERT_NE(drawn, render.getRenderData().end());
	EXPECT_EQ(drawn->rotation, look.turnRadians);

	const auto clicked = [&](glm::vec2 meters) {
		selection->clearSelection();
		const glm::vec2 screen = seen.screenOf(meters);
		selection->handleClick(screen.x, screen.y, kViewportWidth, kViewportHeight);
		return !std::holds_alternative<world_sim::NoSelection>(selection->current());
	};
	// A corner of its hem as it lies is on grass were it square on, and a corner of it square on is on grass as it lies.
	constexpr glm::vec2				kHem{0.2F, 0.45F};
	const assets::InstanceTransform lying(at, look.turnRadians, 1.0F);
	const glm::vec2					hem = lying.toWorld({-kHem.x, kHem.y});
	EXPECT_TRUE(clicked(at));
	EXPECT_TRUE(clicked(hem));
	EXPECT_FALSE(clicked(at + kHem));

	ASSERT_TRUE(clicked(at));
	const worldview::SelectionOutline outline = selection->buildEntityOutline();
	ASSERT_TRUE(outline.valid);
	ASSERT_EQ(outline.pieces.size(), 1U);
	EXPECT_EQ(outline.pieces.front().anchorY, drawn->anchorY);
	// Turned back by its turn, the outline is the coat's own.
	const assets::AssetSilhouette* silhouette = assets::AssetRegistry::Get().getSilhouette(look.templateId);
	ASSERT_NE(silhouette, nullptr);
	const assets::InstanceTransform inTheView(drawn->position, look.turnRadians, 1.0F);
	size_t							points = 0;
	for (const std::vector<cedar::Vec2>& line : outline.pieces.front().lines) {
		for (const cedar::Vec2& point : line) {
			const glm::vec2 local = inTheView.toLocal({point.x, point.y});
			float			nearest = std::numeric_limits<float>::max();
			for (const geometry::Ring& ring : silhouette->rings) {
				for (const geometry::Vec2i64& corner : ring) {
					const cedar::Vec2 meters = geometry::dequantize(corner);
					nearest = std::min(nearest, glm::distance(local, {meters.x, meters.y}));
				}
			}
			EXPECT_LT(nearest, 0.003F) << "the outline's point " << points;
			++points;
		}
	}
	EXPECT_GT(points, 8U);
	EXPECT_LT(drawn->anchorY, drawn->position.y) << "under what stands on it";
}

// The candidates' order is total, so which wins never depends on the order the loop meets them: the larger anchor,
// then the nearer, then the lesser id; the empty pick beats nothing.
TEST(SelectionPickTest, TheWinnerDoesNotDependOnTheOrderCandidatesComeIn) {
	using world_sim::SelectionPick;
	const std::vector<SelectionPick> candidates{
		{.entity = 1, .anchorY = 5.0F, .distance = 2.0F},
		{.entity = 2, .anchorY = 5.6F, .distance = 1.0F}, // a crate in front
		{.entity = 3, .anchorY = 3.0F, .distance = 0.5F},
		{.entity = 4, .anchorY = 5.6F, .distance = 1.0F},
		{.entity = 5, .anchorY = 5.6F, .distance = 1.5F},
	};
	std::vector<size_t> order{0, 1, 2, 3, 4};
	do {
		SelectionPick best;
		for (const size_t index : order) {
			if (candidates[index].beats(best)) {
				best = candidates[index];
			}
		}
		EXPECT_EQ(best.entity, 2U) << "the largest anchor, the nearer of those, the lesser id of those";
	} while (std::next_permutation(order.begin(), order.end()));
	EXPECT_FALSE(SelectionPick{}.beats(candidates.front()));
	EXPECT_FALSE(SelectionPick{}.beats(SelectionPick{}));
}

