// A garment on the ground is drawn: by itself, in what it is made of, each at an angle of its own.

#include "world/rendering/LooseItem.h"

#include "world/rendering/DrawnFrame.test.h"
#include "world/rendering/DynamicEntityRenderSystem.h"
#include "world/rendering/TemplateBounds.h"
#include "world/rendering/TurnedView.test.h"

#include <assets/AssetRegistry.h>
#include <assets/AssetRegistry.test.h>
#include <assets/ViewConfig.h>
#include <ecs/EntityPosition.h>
#include <ecs/Goods.h>
#include <ecs/WorldSource.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/TimeSystem.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace {

	const world::WorldPoint kLanding = world::test::origin();

	class LooseItemTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			worldview::test::lookAt(render, kLanding);
			registry.clear();
			registry.setSharedScriptsPath(test_support::repoRoot() / "assets" / "shared" / "scripts");
			for (const char* folder : {"materials", "garments", "creatures/Human"}) {
				registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / folder).string(), assets::AssetChecks::Authoring);
			}
			ASSERT_TRUE(assets::loadShippedViewConfig());
			ASSERT_NE(registry.getDefinition("Shirt"), nullptr);
		}
		void TearDown() override { registry.clear(); }

		void drop(const char* garment, const char* material, glm::vec2 at) {
			const ecs::EntityID pile = world.createEntity();
			ecs::setPosition(world, pile, kLanding + at);
			world.addComponent<ecs::Rotation>(pile, ecs::Rotation{});
			world.addComponent<ecs::Appearance>(pile, ecs::Appearance{garment, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			ecs::makeLoosePile(world, pile, kLanding + at, ecs::makeGoods(world, garment, 1, material));
		}

		assets::AssetRegistry&				  registry = assets::AssetRegistry::Get();
		ecs::World							  world;
		ecs::TimeSystem&					  time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem render;
		worldview::DrawnMovers movers;
	};

} // namespace

TEST_F(LooseItemTest, EveryGarmentOnTheGroundIsDrawn) {
	std::vector<std::string> garments;
	for (const std::string& name : registry.getDefinitionNames()) {
		if (registry.getDefinition(name)->garment != nullptr) {
			garments.push_back(name);
			drop(name.c_str(), "", {2.0F * static_cast<float>(garments.size()), 0.0F});
		}
	}
	ASSERT_FALSE(garments.empty());
	worldview::test::drawFrame(world, movers, render, 0.016F);
	const std::vector<assets::EntitySprite>& drawn = render.getRenderData();
	for (const std::string& name : garments) {
		const auto found = std::ranges::find(drawn, name, &assets::EntitySprite::defName);
		ASSERT_NE(found, drawn.end()) << name;
		const cedar::TessellatedMesh* mesh = registry.getTemplate(found->templateId);
		ASSERT_NE(mesh, nullptr) << name;
		EXPECT_FALSE(mesh->indices.empty()) << name;
	}
}

TEST_F(LooseItemTest, AHeapDoesNotLineUpAndTwoAlikeShareAMesh) {
	for (int i = 0; i < 6; ++i) {
		drop("Shirt", i < 3 ? "MaterialOne" : "MaterialTwo", {static_cast<float>(i), 0.0F});
	}
	worldview::test::drawFrame(world, movers, render, 0.016F);
	std::vector<float> turns;
	std::set<uint32_t> meshes;
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		turns.push_back(sprite.rotation);
		meshes.insert(sprite.templateId);
		EXPECT_LT(std::abs(sprite.rotation), 0.71F) << "still read as a shirt";
	}
	ASSERT_EQ(turns.size(), 6U);
	EXPECT_EQ(meshes, (std::set<uint32_t>{registry.garmentTemplate("Shirt", "MaterialOne"), registry.garmentTemplate("Shirt", "MaterialTwo")}));
	for (size_t i = 1; i < turns.size(); ++i) {
		EXPECT_GT(std::abs(turns[i] - turns[i - 1]), 0.15F) << "shirts dropped one after another";
	}

	worldview::test::drawFrame(world, movers, render, 0.016F);
	for (size_t i = 0; i < turns.size(); ++i) {
		EXPECT_EQ(render.getRenderData()[i].rotation, turns[i]) << "it stays as it lies";
	}
}

// A view config change rebuilds a garment's mesh under the same template, so the bounds kept by template go with it. Only
// the outline's width resizes one, a key view.xml's reload leaves to an asset load, so the config is run here directly.
TEST_F(LooseItemTest, AGarmentsKeptBoundsFollowTheViewConfig) {
	drop("LongCoat", "MaterialTwo", {3.0F, 2.0F});
	worldview::test::drawFrame(world, movers, render, 0.016F);
	const uint32_t				   coat = registry.garmentTemplate("LongCoat", "MaterialTwo");
	worldview::TemplateBoundsCache boxes;
	const cedar::Rect			   before = boxes.bounds(registry, coat);
	ASSERT_EQ(render.getRenderData().size(), 1U);
	const float	   keyBefore = render.getRenderData().front().anchorY;
	const uint64_t generation = registry.generation();

	assets::ViewConfig wider = assets::GameViewConfig::Get().config();
	wider.outlineWidthMeters += 0.2F;
	assets::GameViewConfig::Get().run(wider);
	registry.followViewConfig();
	ASSERT_EQ(registry.generation(), generation);
	const cedar::Rect rebuilt = worldview::templateBounds(registry.getTemplate(coat));
	ASSERT_GT(rebuilt.height, before.height + 0.1F);

	const cedar::Rect after = boxes.bounds(registry, coat);
	EXPECT_EQ(after.y, rebuilt.y);
	EXPECT_EQ(after.width, rebuilt.width);
	EXPECT_EQ(after.height, rebuilt.height);
	worldview::test::drawFrame(world, movers, render, 0.016F);
	EXPECT_LT(render.getRenderData().front().anchorY, keyBefore - 0.05F) << "keyed at the far edge it is drawn to now";
}
