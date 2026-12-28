#include "scenes/game/dev/DevWorldRefusal.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <construction/BuildableGround.h>
#include <construction/ConstructionWorld.h>
#include <construction/CourtyardFloor.test.h>
#include <construction/SnapEngine.h>
#include <construction/SnapGuidesDetail.h>
#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <ecs/Goods.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/PlacedItemIndex.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/FieldArea.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Transform.h>
#include <ecs/AnimalKeys.test.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/components/WorkQueue.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

	constexpr const char* kRock = "Test_DevRock";
	constexpr const char* kTree = "Test_DevTree";
	constexpr const char* kBox = "Test_DevBox";

	std::vector<world::WorldPoint> points(std::initializer_list<glm::dvec2> meters) {
		std::vector<world::WorldPoint> made;
		for (const glm::dvec2 each : meters) {
			made.push_back(ecs::test::fromLanding(each.x, each.y));
		}
		return made;
	}

	const std::vector<world::WorldPoint>& square() {
		static const std::vector<world::WorldPoint> corners = points({{0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}, {0.0, 10.0}});
		return corners;
	}

	ecs::EntityID stand(ecs::World& world, const char* def, double east, double south) {
		const ecs::EntityID entity = world.createEntity();
		ecs::setPosition(world, entity, ecs::test::fromLanding(east, south));
		world.addComponent<ecs::Appearance>(entity, ecs::Appearance{def, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		return entity;
	}

	class DevWorldRefusalTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			auto& registry = assets::AssetRegistry::Get();
			for (const char* name : {kRock, kTree}) {
				assets::AssetDefinition def;
				def.defName = name;
				def.label = name;
				def.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.5F, 0.5F}});
				if (std::string(name) == kTree) {
					def.capabilities.harvestable = assets::HarvestableCapability{};
				}
				registry.registerTestDefinition(def);
			}
			// A box a metre square, which keeps the half metre each side of it clear.
			assets::AssetDefinition box;
			box.defName = kBox;
			box.assetType = assets::AssetType::Parts;
			assets::PartsAsset parts{.bodyTopMeters = 0.8F};
			parts.clearance.polygons.push_back({.outer = {{-1.0F, -1.0F}, {1.0F, -1.0F}, {1.0F, 1.0F}, {-1.0F, 1.0F}}});
			box.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
			box.partsColliders.push_back(
				{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.5F, -0.5F}, {0.5F, -0.5F}, {0.5F, 0.5F}, {-0.5F, 0.5F}}}
			);
			registry.registerTestDefinition(box);

			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		}
		void TearDown() override {
			assets::ConstructionRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		std::string standing(const std::vector<world::WorldPoint>& footprint, bool skipsClearing) {
			return world_sim::standingThingRefusal(world, assets::AssetRegistry::Get(), footprint, skipsClearing);
		}

		ecs::World world;
	};

} // namespace

TEST_F(DevWorldRefusalTest, KillRefusesTheEntityOfAConstructionRecordOrAField) {
	const ecs::EntityID foundation = world.createEntity();
	world.addComponent<ecs::Structure>(foundation, ecs::Structure{ecs::StructureKind::Foundation, 1});
	EXPECT_NE(world_sim::killRefusal(world, foundation).find("is a foundation"), std::string::npos);
	const ecs::EntityID field = world.createEntity();
	world.addComponent<ecs::FieldArea>(field, ecs::FieldArea{.fieldId = 1});
	EXPECT_NE(world_sim::killRefusal(world, field).find("is a field"), std::string::npos);

	const ecs::EntityID thing = stand(world, kRock, 1.0, 1.0);
	EXPECT_EQ(world_sim::killRefusal(world, thing), "");
	world.destroyEntity(thing);
	EXPECT_NE(world_sim::killRefusal(world, thing).find("no entity"), std::string::npos);
}

// Its holder keeps its id, so the holder is what goes.
TEST_F(DevWorldRefusalTest, KillRefusesAnItemAndNamesItsHolder) {
	assets::AssetDefinition coat;
	coat.defName = "Coat";
	coat.itemProperties = assets::ItemProperties{};
	coat.itemProperties->stackSize = 1;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));
	const ecs::EntityID box = world.createEntity();
	auto&				inventory = world.addComponent<ecs::Inventory>(box, ecs::Inventory::createForStorage());
	ecs::Goods			coats = ecs::makeGoods(world, "Coat", 2);
	coats = inventory.addItem(std::move(coats));
	ASSERT_TRUE(coats.empty());
	EXPECT_NE(world_sim::killRefusal(world, inventory.items[1].uniqueItem).find("kill #" + std::to_string(static_cast<unsigned long long>(box))), std::string::npos);
	EXPECT_EQ(world_sim::killRefusal(world, box), "");

	ecs::Goods onItsWay = inventory.removeItem("Coat", 1);
	EXPECT_NE(world_sim::killRefusal(world, onItsWay.uniqueItems().front()).find("on its way"), std::string::npos);
	ecs::spend(world, std::move(onItsWay));
}

TEST_F(DevWorldRefusalTest, ARockOnTheFootprintOrOverItsEdgeIsInTheWayOfABlueprintAndAFloor) {
	stand(world, kRock, 30.0, 30.0);
	EXPECT_EQ(standing(square(), false), "");
	const ecs::EntityID overTheEdge = stand(world, kRock, 10.3, 5.0);
	for (const bool skipsClearing : {false, true}) {
		EXPECT_NE(standing(square(), skipsClearing).find("#" + std::to_string(static_cast<unsigned long long>(overTheEdge))), std::string::npos);
	}
}

TEST_F(DevWorldRefusalTest, ATreeIsInTheWayOnlyOfWhatSkipsItsClearing) {
	stand(world, kTree, 5.0, 5.0);
	EXPECT_EQ(standing(square(), false), "");
	EXPECT_NE(standing(square(), true).find(kTree), std::string::npos);
}

TEST_F(DevWorldRefusalTest, APileIsMovedOffSoIsNotInTheWay) {
	const ecs::EntityID pile = stand(world, kRock, 5.0, 5.0);
	world.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{});
	EXPECT_EQ(standing(square(), true), "");
}

TEST_F(DevWorldRefusalTest, AWallIsHeldToItsBandsGround) {
	const auto chain = points({{0.0, 5.0}, {10.0, 5.0}});
	const auto refusal = [&] { return world_sim::standingOnWallsRefusal(world, assets::AssetRegistry::Get(), chain, 100, true); };
	stand(world, kRock, 5.0, 8.0);
	EXPECT_EQ(refusal(), "");
	stand(world, kRock, 5.0, 5.4);
	EXPECT_NE(refusal().find(kRock), std::string::npos);
}

// Only a foundation still to be built clears its ground (ConstructionSystem), so only a wall on one may be given a line
// with a tree on it.
TEST_F(DevWorldRefusalTest, AWallsHostClearsItsGroundOnlyUntilItIsBuiltOn) {
	constexpr construction::FoundationId kFoundation = 7;
	const ecs::EntityID					 foundation = world.createEntity();
	world.addComponent<ecs::Structure>(foundation, ecs::Structure{ecs::StructureKind::Foundation, kFoundation});
	EXPECT_FALSE(world_sim::hostClearsItsGround(world, kFoundation)) << "no blueprint";
	auto& blueprint = world.addComponent<ecs::StructureBlueprint>(foundation, ecs::StructureBlueprint{});

	using BuildPhase = ecs::StructureBlueprint::BuildPhase;
	const std::pair<BuildPhase, bool> phases[] = {
		{BuildPhase::Clearing, true},
		{BuildPhase::AwaitingMaterials, true},
		{BuildPhase::UnderConstruction, false},
		{BuildPhase::Complete, false},
	};
	for (const auto& [phase, clears] : phases) {
		blueprint.phase = phase;
		EXPECT_EQ(world_sim::hostClearsItsGround(world, kFoundation), clears) << static_cast<int>(phase);
	}
	blueprint.phase = BuildPhase::Clearing;
	EXPECT_FALSE(world_sim::hostClearsItsGround(world, construction::kInvalidFoundation)) << "freestanding";
	EXPECT_FALSE(world_sim::hostClearsItsGround(world, kFoundation + 1));
	blueprint.demolishing = true;
	EXPECT_FALSE(world_sim::hostClearsItsGround(world, kFoundation)) << "cancelled";
}

TEST_F(DevWorldRefusalTest, AWallMayNotCrossAPlacedItemOrItsClearance) {
	const construction::ConstructionWorld constructionWorld;
	ecs::PlacedItemIndex				  items;
	items.setInstalled(ecs::EntityID{1}, kBox, ecs::test::fromLanding(5.0, 5.0), 0.0F, assets::AssetRegistry::Get());
	const auto refusal = [&](const std::vector<world::WorldPoint>& chain) {
		return world_sim::wallItemsRefusal(items, constructionWorld, chain, 100);
	};
	EXPECT_NE(refusal(points({{0.0, 5.0}, {10.0, 5.0}})).find("segment 1"), std::string::npos) << "through the body";
	EXPECT_NE(refusal(points({{0.0, 6.05}, {10.0, 6.05}})), "") << "the band in the clearance";
	EXPECT_EQ(refusal(points({{0.0, 6.2}, {10.0, 6.2}})), "");
	EXPECT_NE(refusal(points({{0.0, 0.0}, {5.0, 0.0}, {5.0, 10.0}})).find("segment 2"), std::string::npos);
	EXPECT_EQ(standing(square(), true), "") << "a floor goes under it";
}

TEST_F(DevWorldRefusalTest, AHostedWallChainStandsOnItsFoundation) {
	if (construction::tooCloseToPole(ecs::test::kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	construction::ConstructionWorld constructionWorld;
	const auto						commit = construction::test::commitFoundation(constructionWorld, square(), "Wood");
	ASSERT_TRUE(commit.ok());
	const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	ASSERT_NE(preset, nullptr);
	const auto refusal = [&](const std::vector<world::WorldPoint>& chain, construction::FoundationId host) {
		return world_sim::wallHostRefusal(constructionWorld, chain, *preset, host);
	};

	EXPECT_EQ(refusal(points({{1.0, 1.0}, {9.0, 1.0}}), commit.id), "");
	EXPECT_NE(refusal(points({{1.0, 1.0}, {14.0, 1.0}}), commit.id).find("wall off the foundation"), std::string::npos);
	EXPECT_NE(refusal(points({{1.0, 1.0}, {9.0, 1.0}}), commit.id + 1).find("no foundation"), std::string::npos);
	EXPECT_EQ(refusal(points({{40.0, 1.0}, {49.0, 1.0}}), construction::kInvalidFoundation), "") << "freestanding";
}

TEST_F(DevWorldRefusalTest, ABlueprintIsNotFinishedOverATreeStillStandingOnIt) {
	if (construction::tooCloseToPole(ecs::test::kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	construction::ConstructionWorld constructionWorld;
	const auto						commit = construction::test::commitFoundation(constructionWorld, square(), "Wood");
	ASSERT_TRUE(commit.ok());
	const world::Frame frame = constructionWorld.structureFrame(constructionWorld.get(commit.id)->structure);
	const auto			span = constructionWorld.commitSegment(
		 frame, frame.millimeters(ecs::test::fromLanding(1.0, 5.0)), frame.millimeters(ecs::test::fromLanding(9.0, 5.0)), "Wood",
		 "Standard", commit.id, constructionWorld.version()
	 );
	ASSERT_TRUE(span.ok());
	ASSERT_EQ(span.createdSegments.size(), 1U);

	const ecs::EntityID foundation = world.createEntity();
	world.addComponent<ecs::Structure>(foundation, ecs::Structure{ecs::StructureKind::Foundation, commit.id});
	world.addComponent<ecs::StructureBlueprint>(foundation, ecs::StructureBlueprint{});
	const ecs::EntityID wall = world.createEntity();
	world.addComponent<ecs::Structure>(wall, ecs::Structure{ecs::StructureKind::Wall, span.createdSegments.front()});
	world.addComponent<ecs::StructureBlueprint>(wall, ecs::StructureBlueprint{});

	const auto refusal = [&](ecs::EntityID entity) {
		return world_sim::standingOnBlueprintRefusal(world, assets::AssetRegistry::Get(), constructionWorld, entity);
	};
	const auto freeBuild = [&] { return world_sim::freeBuildRefusal(world, assets::AssetRegistry::Get(), constructionWorld); };
	EXPECT_EQ(freeBuild(), "");

	stand(world, kTree, 5.0, 5.0);
	EXPECT_NE(refusal(foundation).find(kTree), std::string::npos);
	EXPECT_NE(refusal(wall).find(kTree), std::string::npos);
	EXPECT_NE(freeBuild().find(kTree), std::string::npos);

	for (const ecs::EntityID entity : {foundation, wall}) {
		world.getComponent<ecs::StructureBlueprint>(entity)->phase = ecs::StructureBlueprint::BuildPhase::Complete;
		EXPECT_EQ(refusal(entity), "") << "already built";
	}
	EXPECT_EQ(freeBuild(), "");
}

TEST_F(DevWorldRefusalTest, AChainAskedForFlushStandsWhereTheWallToolPutsIt) {
	const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	ASSERT_NE(preset, nullptr);
	construction::ConstructionWorld constructionWorld;
	const auto						commit = construction::test::commitFoundation(constructionWorld, square(), "Wood");
	ASSERT_TRUE(commit.ok());
	const construction::Foundation& floor = *constructionWorld.get(commit.id);
	const world::Frame&				frame = constructionWorld.structureFrame(floor.structure);

	const double half = static_cast<double>(preset->halfThicknessMm) / 1000.0;
	for (const double off : {-0.0015, -0.001, 0.0, 0.001, 0.0015}) {
		std::vector<world::WorldPoint> chain;
		for (const world::WorldPoint& corner : floor.ring) {
			const glm::dvec2 meters = ecs::test::metersFromLanding(corner);
			chain.push_back(ecs::test::fromLanding(meters.x < 5.0 ? meters.x + half + off : meters.x - half - off,
												   meters.y < 5.0 ? meters.y + half + off : meters.y - half - off));
		}
		chain = world_sim::flushWithHost(constructionWorld, chain, preset->halfThicknessMm, commit.id);
		for (std::size_t index = 0; index < chain.size(); ++index) {
			EXPECT_EQ(frame.millimeters(chain[index]), construction::outerFaceFlushCorner(floor.ringMillimeters, index, preset->halfThicknessMm)) << off;
		}
		chain.push_back(chain.front());
		EXPECT_EQ(world_sim::wallHostRefusal(constructionWorld, chain, *preset, commit.id), "") << off;
	}

	const std::vector<world::WorldPoint> inset = points({{1.0, 1.0}, {9.0, 1.0}});
	EXPECT_EQ(world_sim::flushWithHost(constructionWorld, inset, preset->halfThicknessMm, commit.id), inset);
}

// The same round a courtyard, whose walls stand outside its corners.
TEST_F(DevWorldRefusalTest, AChainAskedForFlushWithACourtyardStandsOnTheFloor) {
	const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	ASSERT_NE(preset, nullptr);
	construction::ConstructionWorld	 constructionWorld;
	const world::Frame&				 frame = construction::test::landingFrame();
	const construction::FoundationId host = construction::test::placeFloor(constructionWorld, frame, construction::test::courtyardFloor());
	const construction::Foundation&	 floor = *constructionWorld.get(host);
	const world::Frame&				 stored = constructionWorld.structureFrame(floor.structure);
	const auto						 half = static_cast<double>(preset->halfThicknessMm) / 1000.0;
	std::vector<world::WorldPoint>	 chain;
	for (const world::WorldPoint& corner : floor.holes.front()) {
		const glm::dvec2 meters = ecs::test::metersFromLanding(corner);
		chain.push_back(
			ecs::test::fromLanding(meters.x < 6.0 ? meters.x - half : meters.x + half, meters.y < 7.0 ? meters.y - half : meters.y + half)
		);
	}
	chain = world_sim::flushWithHost(constructionWorld, chain, preset->halfThicknessMm, host);
	for (std::size_t index = 0; index < chain.size(); ++index) {
		EXPECT_EQ(stored.millimeters(chain[index]), construction::outerFaceFlushCorner(floor.region(), 1, index, preset->halfThicknessMm));
	}
	chain.push_back(chain.front());
	EXPECT_EQ(world_sim::wallHostRefusal(constructionWorld, chain, *preset, host), "");
}

// A corner that hardly bends, as one fitted to a neighbour does, is no corner to a wall ending beside it.
TEST_F(DevWorldRefusalTest, AFlushEndByANearlyStraightCornerStaysWhereItWasAlongTheWall) {
	const auto* preset = assets::ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	ASSERT_NE(preset, nullptr);
	const world::Frame& frame = construction::test::landingFrame();
	const std::int64_t	half = preset->halfThicknessMm;
	for (const std::int64_t bend : {0, 4, -4, 15, -15}) {
		construction::ConstructionWorld constructionWorld;
		const auto						commit =
			constructionWorld.commitFoundation(frame, geometry::Ring{{0, 0}, {5000, bend}, {10000, 0}, {10000, 10000}, {0, 10000}}, "Wood");
		ASSERT_TRUE(commit.ok());
		for (const std::int64_t along : {4930, 4980, 4999, 5000, 5001, 5020, 5070}) {
			const std::int64_t edge = bend - bend * std::abs(along - 5000) / 5000;
			const auto		   chain = world_sim::flushWithHost(
				constructionWorld,
				{frame.point(geometry::Vec2i64{along, edge + half}), frame.point(geometry::Vec2i64{along, 5000})},
				half,
				commit.id
			);
			const geometry::Vec2i64 end = frame.millimeters(chain.front());
			EXPECT_LE(std::abs(end.x - along), 1) << along << ", bend " << bend;
			EXPECT_NEAR(static_cast<double>(end.y), static_cast<double>(edge + half + construction::snap_guides::kFlushInsetSafetyMm), 1.0)
				<< along << ", bend " << bend;
			EXPECT_EQ(world_sim::wallHostRefusal(constructionWorld, chain, *preset, commit.id), "") << along << ", bend " << bend;
		}
	}
}

TEST_F(DevWorldRefusalTest, SelectByIdPicksWhatAClickOnTheEntityWould) {
	const auto select = [&](ecs::EntityID entity) {
		return world_sim::entitySelection(world, entity).value_or(world_sim::NoSelection{});
	};
	const auto turned = [&](const char* def) {
		const ecs::EntityID entity = stand(world, def, 1.0, 1.0);
		world.addComponent<ecs::Rotation>(entity, ecs::Rotation{});
		return entity;
	};

	const ecs::EntityID colonist = turned(kRock);
	world.addComponent<ecs::ColonyMember>(colonist, ecs::ColonyMember{});
	EXPECT_TRUE(std::holds_alternative<world_sim::ColonistSelection>(select(colonist)));

	const ecs::EntityID animal = turned(kRock);
	world.addComponent<ecs::WildAnimal>(animal, ecs::test::testAnimal());
	world.addComponent<ecs::AgentRadius>(animal, ecs::AgentRadius{});
	EXPECT_TRUE(std::holds_alternative<world_sim::AnimalSelection>(select(animal)));

	const ecs::EntityID station = turned(kBox);
	world.addComponent<ecs::WorkQueue>(station, ecs::WorkQueue{});
	EXPECT_TRUE(std::holds_alternative<world_sim::CraftingStationSelection>(select(station)));
	auto& crate = world.addComponent<ecs::Packaged>(station, ecs::Packaged{});
	ASSERT_TRUE(std::holds_alternative<world_sim::FurnitureSelection>(select(station))) << "a station in its crate";
	EXPECT_TRUE(std::get<world_sim::FurnitureSelection>(select(station)).isPackaged);
	crate.beingCarried = true;
	EXPECT_FALSE(world_sim::entitySelection(world, station).has_value()) << "in a colonist's hands";
	crate.targetPosition = ecs::test::pointFromLanding(glm::vec2{4.0F, 1.0F});
	EXPECT_TRUE(std::holds_alternative<world_sim::FurnitureSelection>(select(station))) << "by its ghost at the spot";

	const ecs::EntityID furniture = turned(kBox);
	ASSERT_TRUE(std::holds_alternative<world_sim::FurnitureSelection>(select(furniture)));
	EXPECT_FALSE(std::get<world_sim::FurnitureSelection>(select(furniture)).isPackaged);

	const ecs::EntityID pile = stand(world, kRock, 1.0, 1.0);
	world.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{});
	EXPECT_TRUE(std::holds_alternative<world_sim::ResourcePileSelection>(select(pile)));

	EXPECT_TRUE(std::holds_alternative<world_sim::GroundThingSelection>(select(turned(kTree))));
	EXPECT_FALSE(world_sim::entitySelection(world, stand(world, kTree, 2.0, 2.0)).has_value()) << "no turn";
	EXPECT_FALSE(world_sim::entitySelection(world, turned(kRock)).has_value()) << "no panel";

	const ecs::EntityID wall = world.createEntity();
	world.addComponent<ecs::Structure>(wall, ecs::Structure{ecs::StructureKind::Wall, 1});
	EXPECT_FALSE(world_sim::entitySelection(world, wall).has_value());
}

TEST(SelectionNames, OnlyASelectionOfThatEntity) {
	const ecs::EntityID entity = 5;
	EXPECT_TRUE(world_sim::selectionNames(world_sim::ColonistSelection{entity}, entity));
	EXPECT_TRUE(world_sim::selectionNames(world_sim::AnimalSelection{entity}, entity));
	EXPECT_TRUE(world_sim::selectionNames(world_sim::GroundThingSelection{.entityId = entity}, entity));
	EXPECT_FALSE(world_sim::selectionNames(world_sim::FurnitureSelection{.entityId = entity + 1}, entity));
	EXPECT_FALSE(world_sim::selectionNames(world_sim::WallSegmentSelection{.id = 5}, entity)) << "a record's id, not an entity's";
	EXPECT_FALSE(world_sim::selectionNames(world_sim::NoSelection{}, entity));
}
