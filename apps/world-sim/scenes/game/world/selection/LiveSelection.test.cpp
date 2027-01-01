#include "scenes/game/world/selection/LiveSelection.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/figure/FigureDef.h>
#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ChunkHolding.h>
#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <ecs/Goods.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/WorldSource.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/AnimalKeys.test.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/components/WorkQueue.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>

#include <test-support/RepoRoot.h>

#include <gtest/gtest.h>

#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace world_sim {
	namespace {

		constexpr const char* kTree = "Test_LiveSelectionTree";
		constexpr const char* kItem = "Test_LiveSelectionItem";

		class LiveSelectionTest : public ::testing::Test {
		  protected:
			[[nodiscard]] Selection live(const Selection& selection) const {
				return liveSelection(
					selection,
					{.entities = entities, .placement = placement, .construction = construction, .fields = fieldStore, .rooms = rooms}
				);
			}

			/// `selection` is unchanged while its thing is there, and nothing once `remove` has taken it.
			template <typename Remove>
			void expectEndsWith(const Selection& selection, const Remove& remove) {
				EXPECT_TRUE(live(selection) == selection);
				remove();
				EXPECT_FALSE(hasSelection(live(selection)));
			}

			ecs::EntityID addEntity() {
				const ecs::EntityID entity = entities.createEntity();
				ecs::setPosition(entities, entity, ecs::test::pointFromLanding({3.0F, 4.0F}));
				return entity;
			}

			ecs::World											entities;
			assets::PlacementExecutor							placement{assets::AssetRegistry::Get()};
			construction::ConstructionWorld						construction;
			fields::FieldStore									fieldStore{fields::test::kRules};
			std::vector<ecs::RoomDetectionSystem::RoomRecord> rooms;
		};

		TEST_F(LiveSelectionTest, AFelledTreeAndAnUnloadedOneEndTheSelection) {
			const world::WorldPoint point = ecs::test::pointFromLanding({5.0F, 6.0F});
			const auto				plant = [&] {
				 assets::AsyncChunkPlacementResult result{.coord = point.chunk()};
				 assets::PlacedEntity			   tree;
				 tree.defName = kTree;
				 tree.offset = assets::ChunkOffset::of(point);
				 result.spatialIndex.insert(tree);
				 placement.storeChunkResult(std::move(result));
			};
			const Selection tree = WorldEntitySelection{.defName = kTree, .point = point};
			plant();
			expectEndsWith(tree, [&] { ASSERT_TRUE(placement.removeEntity(point.chunk(), point, kTree)); });
			plant();
			expectEndsWith(tree, [&] { placement.unloadChunk(point.chunk()); });
		}

		TEST_F(LiveSelectionTest, AThingInTheWorldEndsItsSelectionWhenItIsDestroyed) {
			const ecs::EntityID pile = addEntity();
			entities.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{3});
			const ecs::EntityID deer = addEntity();
			entities.addComponent<ecs::WildAnimal>(deer, ecs::test::testAnimal());
			const ecs::EntityID bioPile = addEntity();
			const ecs::EntityID shelf = addEntity();
			const ecs::EntityID station = addEntity();
			entities.addComponent<ecs::WorkQueue>(station);
			const world::WorldPoint point = ecs::test::pointFromLanding({3.0F, 4.0F});

			expectEndsWith(ResourcePileSelection{pile, kItem, point}, [&] { entities.destroyEntity(pile); });
			expectEndsWith(AnimalSelection{deer}, [&] { entities.destroyEntity(deer); });
			expectEndsWith(GroundThingSelection{bioPile, kItem, point}, [&] { entities.destroyEntity(bioPile); });
			expectEndsWith(FurnitureSelection{shelf, kItem, point, false}, [&] { entities.destroyEntity(shelf); });
			expectEndsWith(CraftingStationSelection{station, kItem, point}, [&] { entities.destroyEntity(station); });
		}

		TEST_F(LiveSelectionTest, AColonistWhoLeavesTheColonyIsNoLongerSelected) {
			const ecs::EntityID colonist = addEntity();
			ecs::joinColony(entities, colonist);
			expectEndsWith(ColonistSelection{colonist}, [&] { ecs::leaveColony(entities, colonist); });
		}

		TEST_F(LiveSelectionTest, ADemolishedStructureEndsItsSelection) {
			const auto foundation = construction::test::commitFoundation(
				construction, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {10.0F, 0.0F}, {10.0F, 10.0F}, {0.0F, 10.0F}}), "Wood"
			);
			ASSERT_TRUE(foundation.ok());
			const auto wall = construction.commitSegment(
				construction::test::landingFrame(), {1000, 1000}, {9000, 1000}, "Wood", "Standard", foundation.id, construction.version()
			);
			ASSERT_TRUE(wall.ok());
			const construction::OpeningId door = construction.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
			ASSERT_NE(door, construction::kInvalidOpening);

			expectEndsWith(OpeningSelection{door}, [&] { ASSERT_TRUE(construction.removeOpening(door)); });
			// A blueprint and what is built from it are one record.
			ASSERT_TRUE(construction.setSegmentState(wall.id, construction::FoundationState::Built));
			expectEndsWith(WallSegmentSelection{wall.id}, [&] { ASSERT_TRUE(construction.removeSegment(wall.id)); });

			ASSERT_TRUE(construction.setState(foundation.id, construction::FoundationState::Built));
			const auto removal = construction::test::commitRemoval(
				construction, foundation.id, construction::test::points(geometry::Ring{{5000, 0}, {10000, 0}, {10000, 5000}, {5000, 5000}}),
				construction::test::points(geometry::Ring{{0, 0}, {5000, 0}, {5000, 5000}, {10000, 5000}, {10000, 10000}, {0, 10000}})
			);
			ASSERT_TRUE(removal.ok());
			expectEndsWith(FloorRemovalSelection{removal.id}, [&] { ASSERT_TRUE(construction.removeRemoval(removal.id)); });
			expectEndsWith(FoundationSelection{foundation.id}, [&] { ASSERT_TRUE(construction.removeFoundation(foundation.id)); });
		}

		TEST_F(LiveSelectionTest, ARemovedFieldEndsItsSelection) {
			const fields::FieldStore::Added field =
				fieldStore.add(construction::test::landingFrame(), geometry::Ring{{0, 0}, {10000, 0}, {10000, 8000}, {0, 8000}}, 0);
			ASSERT_EQ(field.refusal, "");
			expectEndsWith(FieldSelection{field.id}, [&] { ASSERT_EQ(fieldStore.remove(field.id), ""); });
		}

		// A wall 6 m long that a joined foundation's wall runs into 2 m along: its middle is on the longer piece.
		TEST_F(LiveSelectionTest, AMergeKeepsTheFoundationAndThePieceWhereTheWallsMiddleWas) {
			auto& registry = assets::ConstructionRegistry::Get();
			registry.clear();
			ASSERT_TRUE(registry.load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			const auto floor = [&](std::int64_t west, std::int64_t east) {
				const auto placed = construction::test::commitFoundation(construction, construction::test::points(geometry::Ring{{west, 0}, {east, 0}, {east, 6000}, {west, 6000}}), "Wood");
				EXPECT_TRUE(placed.ok());
				construction.setState(placed.id, construction::FoundationState::Built);
				return placed.id;
			};
			const auto wall = [&](construction::FoundationId host, geometry::Vec2i64 from, geometry::Vec2i64 to) {
				const auto placed = construction.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", host, construction.version());
				EXPECT_TRUE(placed.ok());
				construction.setSegmentState(placed.id, construction::FoundationState::Built);
				return placed.id;
			};
			for (const std::int64_t across : {2000, 4000}) {
				construction = {};
				const construction::FoundationId west = floor(0, 5000);
				const construction::FoundationId east = floor(5000, 10000);
				const construction::SegmentId	 split = wall(west, {4898, 102}, {4898, 5898});
				(void)wall(east, {5102, across}, {9898, across});
				const construction::Merged merged = construction.mergeTouching({});
				ASSERT_EQ(construction.getSegment(split), nullptr) << "the wall is in two";
				EXPECT_TRUE(selectionAfterMerge(FoundationSelection{east}, merged) == Selection(FoundationSelection{west}));
				const Selection stays = selectionAfterMerge(WallSegmentSelection{split}, merged);
				EXPECT_TRUE(live(stays) == stays);
				const construction::WallSegment* piece = construction.getSegment(std::get<WallSegmentSelection>(stays).id);
				ASSERT_NE(piece, nullptr);
				const auto [low, high] = std::minmax({construction.getVertex(piece->v0)->millimeters.y, construction.getVertex(piece->v1)->millimeters.y});
				EXPECT_LT(low, 3000);
				EXPECT_GT(high, 3000);
			}
			registry.clear();
		}

		TEST_F(LiveSelectionTest, ARoomEndsItsSelectionWithItsRecord) {
			rooms.push_back({.roomId = 7});
			expectEndsWith(RoomSelection{7}, [&] { rooms.clear(); });
		}

		// A garment opened from a storage container's contents stays selected wherever it goes, until it is gone, with the
		// container if it is still inside. The way back to the container lasts while the garment is in it.
		TEST_F(LiveSelectionTest, AnItemOpenedFromAContainerIsFollowedWhereverItGoes) {
			ecs::followDestroyedHoldersAndOwners(entities);
			auto& registry = assets::AssetRegistry::Get();
			registry.clear();
			auto garment = std::make_shared<assets::GarmentDef>();
			garment->wornIn = {assets::ClothingSlot::Tops};
			assets::AssetDefinition definition;
			definition.defName = kItem;
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = 1;
			definition.garment = std::move(garment);
			registry.registerTestDefinition(std::move(definition));

			const auto withInventory = [this](ecs::Inventory inventory) {
				const ecs::EntityID holder = addEntity();
				entities.addComponent<ecs::Inventory>(holder, std::move(inventory));
				return holder;
			};
			const ecs::EntityID box = withInventory(ecs::Inventory::createForStorage());
			const ecs::EntityID otherBox = withInventory(ecs::Inventory::createForStorage());
			const ecs::EntityID colonist = withInventory(ecs::Inventory::createForColonist());
			entities.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ana"});
			const auto			held = [this](ecs::EntityID holder) -> ecs::Inventory& { return *entities.getComponent<ecs::Inventory>(holder); };
			ASSERT_TRUE(held(box).addItem(ecs::makeGoods(entities, kItem, 2)).empty());
			const ecs::EntityID item = held(box).items.front().uniqueItem;
			const Selection		opened = ItemSelection{.entityId = item, .container = box};
			const Selection		alone = ItemSelection{.entityId = item};
			EXPECT_TRUE(live(opened) == opened);

			ASSERT_TRUE(held(colonist).addItem(held(box).takeFromSlot(0, 1)).empty());
			EXPECT_TRUE(live(opened) == alone) << "carried";
			ASSERT_TRUE(ecs::putOn(entities, colonist, held(colonist).takeFromSlot(0, 1)).empty());
			ASSERT_EQ(held(colonist).worn.size(), 1U);
			EXPECT_TRUE(live(alone) == alone) << "worn";
			ASSERT_TRUE(held(otherBox).addItem(ecs::takeOff(entities, colonist, item)).empty());
			EXPECT_TRUE(live(opened) == alone) << "in another container";
			const ecs::EntityID pile = addEntity();
			ecs::layOnPile(entities.addComponent<ecs::ResourceStack>(pile), held(otherBox).takeFromSlot(0, 1));
			EXPECT_TRUE(live(alone) == alone) << "on the ground";
			ecs::spend(entities, ecs::liftFromPile(*entities.getComponent<ecs::ResourceStack>(pile), kItem, 1));
			EXPECT_FALSE(hasSelection(live(alone)));

			// The container goes, and the one still in it is out by then.
			const ecs::EntityID last = held(box).items.front().uniqueItem;
			ASSERT_TRUE(held(otherBox).addItem(held(box).takeFromSlot(0, 1)).empty());
			entities.destroyEntity(box);
			EXPECT_TRUE(live(ItemSelection{.entityId = last, .container = box}) == Selection(ItemSelection{.entityId = last}));
			expectEndsWith(ItemSelection{.entityId = last, .container = otherBox}, [&] { entities.destroyEntity(otherBox); });
			registry.clear();
		}

		TEST_F(LiveSelectionTest, FurnitureIsSelectedAsItStands) {
			const ecs::EntityID shelf = addEntity();
			entities.addComponent<ecs::Appearance>(shelf, ecs::Appearance{.defName = kItem});
			const world::WorldPoint point = ecs::test::pointFromLanding({3.0F, 4.0F});
			EXPECT_TRUE(furnitureSelection(entities, shelf) == Selection(FurnitureSelection{shelf, kItem, point, false}));
			ecs::package(entities, shelf, ecs::Packaged{});
			EXPECT_TRUE(furnitureSelection(entities, shelf) == Selection(FurnitureSelection{shelf, kItem, point, true}));
			entities.destroyEntity(shelf);
			EXPECT_FALSE(hasSelection(furnitureSelection(entities, shelf)));
		}

		// The entity is the same one in its crate and out of it, so the selection stays on it and reads what it is now.
		TEST_F(LiveSelectionTest, ACrateIsFollowedIntoWhatItInstallsAs) {
			const ecs::EntityID		shelf = addEntity();
			const ecs::EntityID		station = addEntity();
			const world::WorldPoint crated = ecs::test::pointFromLanding({3.0F, 4.0F});
			const world::WorldPoint installed = ecs::test::pointFromLanding({8.0F, 4.0F});
			entities.addComponent<ecs::WorkQueue>(station);
			for (const ecs::EntityID item : {shelf, station}) {
				ecs::package(entities, item, ecs::Packaged{});
				const Selection crate = FurnitureSelection{item, kItem, crated, true};
				EXPECT_TRUE(live(crate) == crate);
				ecs::install(entities, item, installed, std::nullopt);
			}

			const Selection asShelf = live(FurnitureSelection{shelf, kItem, crated, true});
			EXPECT_TRUE(asShelf == Selection(FurnitureSelection{shelf, kItem, installed, false}));
			const Selection asStation = live(FurnitureSelection{station, kItem, crated, true});
			EXPECT_TRUE(asStation == Selection(CraftingStationSelection{station, kItem, installed}));

			ecs::package(entities, shelf, ecs::Packaged{});
			EXPECT_TRUE(live(asShelf) == Selection(FurnitureSelection{shelf, kItem, installed, true}));
		}

		TEST_F(LiveSelectionTest, FurnitureAndStationsAreMovedOnlyWhereTheyStandInstalled) {
			const ecs::EntityID		shelf = addEntity();
			const ecs::EntityID		station = addEntity();
			const world::WorldPoint point = ecs::test::pointFromLanding({3.0F, 4.0F});
			entities.addComponent<ecs::WorkQueue>(station);
			const Selection asShelf = FurnitureSelection{shelf, kItem, point, false};
			const Selection asStation = CraftingStationSelection{station, kItem, point};
			for (const auto& [selection, entity] : {std::pair{asShelf, shelf}, std::pair{asStation, station}}) {
				const auto item = movableItem(entities, selection);
				ASSERT_TRUE(item.has_value());
				EXPECT_EQ(item->entityId, entity);
				EXPECT_EQ(item->defName, kItem);
				EXPECT_EQ(placedItem(entities, selection), entity);
				ecs::package(entities, entity, ecs::Packaged{});
				EXPECT_FALSE(movableItem(entities, selection).has_value()) << "in its crate it is placed, not moved";
				EXPECT_EQ(placedItem(entities, selection), entity) << "a crate is taken apart where it lies";
				entities.destroyEntity(entity);
				EXPECT_FALSE(movableItem(entities, selection).has_value()) << "gone";
				EXPECT_EQ(placedItem(entities, selection), ecs::kInvalidEntity);
			}
			EXPECT_FALSE(movableItem(entities, ColonistSelection{addEntity()}).has_value());
			EXPECT_FALSE(movableItem(entities, NoSelection{}).has_value());
		}

		TEST_F(LiveSelectionTest, AThingOrderedApartAThingDugAndItsSiteAreNotMoved) {
			const world::WorldPoint point = ecs::test::pointFromLanding({3.0F, 4.0F});
			const ecs::EntityID		shelf = addEntity();
			ASSERT_TRUE(movableItem(entities, FurnitureSelection{shelf, kItem, point, false}).has_value());
			ecs::StructureBlueprint apart;
			apart.demolishing = true;
			entities.addComponent<ecs::StructureBlueprint>(shelf, std::move(apart));
			EXPECT_FALSE(movableItem(entities, FurnitureSelection{shelf, kItem, point, false}).has_value());

			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition site;
			site.defName = "Test_LiveSelectionSite";
			site.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "dig", .becomes = "Test_LiveSelectionHole"};
			registry.registerTestDefinition(std::move(site));
			EXPECT_FALSE(movableItem(entities, FurnitureSelection{addEntity(), "Test_LiveSelectionSite", point, false}).has_value());
			EXPECT_FALSE(movableItem(entities, FurnitureSelection{addEntity(), "Test_LiveSelectionHole", point, false}).has_value());
			registry.clearDefinitions();
		}

	} // namespace
} // namespace world_sim
