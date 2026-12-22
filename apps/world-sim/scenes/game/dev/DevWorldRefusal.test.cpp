#include "scenes/game/dev/DevWorldRefusal.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <construction/ConstructionWorld.h>
#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/PlacedItemIndex.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>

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

	ecs::EntityID stand(ecs::World& world, const char* def, double east, double north) {
		const ecs::EntityID entity = world.createEntity();
		ecs::setPosition(world, entity, ecs::test::fromLanding(east, north));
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

TEST_F(DevWorldRefusalTest, KillRefusesAConstructionRecordsEntity) {
	const ecs::EntityID foundation = world.createEntity();
	world.addComponent<ecs::Structure>(foundation, ecs::Structure{ecs::StructureKind::Foundation, 1});
	EXPECT_NE(world_sim::killRefusal(world, foundation).find("is a foundation"), std::string::npos);

	const ecs::EntityID thing = stand(world, kRock, 1.0, 1.0);
	EXPECT_EQ(world_sim::killRefusal(world, thing), "");
	world.destroyEntity(thing);
	EXPECT_NE(world_sim::killRefusal(world, thing).find("no entity"), std::string::npos);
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
	items.hold(kBox, ecs::test::fromLanding(5.0, 5.0), 0.0F, assets::AssetRegistry::Get());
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
	construction::ConstructionWorld constructionWorld;
	const auto						commit = constructionWorld.commitFoundation(square(), "Wood");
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

TEST_F(DevWorldRefusalTest, SelectByIdPicksWhatAClickOnTheEntityWould) {
	const ecs::EntityID pile = stand(world, kRock, 1.0, 1.0);
	world.addComponent<ecs::ResourceStack>(pile, ecs::ResourceStack{});
	const auto selected = world_sim::entitySelection(world, pile);
	ASSERT_TRUE(selected.has_value());
	EXPECT_TRUE(std::holds_alternative<world_sim::ResourcePileSelection>(*selected));

	const ecs::EntityID tree = stand(world, kTree, 2.0, 2.0);
	EXPECT_TRUE(std::holds_alternative<world_sim::GroundThingSelection>(world_sim::entitySelection(world, tree).value()));
	EXPECT_FALSE(world_sim::entitySelection(world, stand(world, kRock, 3.0, 3.0)).has_value()) << "no panel";

	const ecs::EntityID wall = world.createEntity();
	world.addComponent<ecs::Structure>(wall, ecs::Structure{ecs::StructureKind::Wall, 1});
	EXPECT_FALSE(world_sim::entitySelection(world, wall).has_value());
}
