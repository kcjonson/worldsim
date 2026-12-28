// The skeleton figures' frame (skeleton-figures.md, sections 5.1, 5.9, 5.14): what the sim says becomes a key, a mesh
// is built only for a key no figure stood at, and the record is keyed where the design says.

#include "FigureDrawing.h"

#include "DrawnFrame.test.h"
#include "DynamicEntityRenderSystem.h"
#include "PackagedLayout.h"
#include "TurnedView.test.h"

#include <assets/AssetRegistry.h>
#include <assets/ItemView.h>
#include <assets/MoodConfig.h>
#include <assets/TurnQuanta.h>
#include <assets/ViewConfig.h>
#include <ecs/ChunkHolding.h>
#include <ecs/ColliderEntityIndex.h>
#include <ecs/EntityPosition.h>
#include <ecs/SetDown.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/Wearing.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Body.h>
#include <construction/BuildableGround.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/FacingDirection.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Posture.h>
#include <ecs/figure/WornLooks.h>
#include <ecs/figure/WornRoll.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PostureSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

	const world::WorldPoint kLanding = world::test::origin();
	constexpr float			kPi = std::numbers::pi_v<float>;
	constexpr float			kFrameSeconds = 0.1F;

	class FigureDrawingTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			const std::filesystem::path repo = test_support::repoRoot() / "assets";
			std::filesystem::copy(repo / "world" / "creatures" / "Human", temporary.path() / "Human");
			std::filesystem::copy(repo / "world" / "garments", temporary.path() / "garments", std::filesystem::copy_options::recursive);
			std::filesystem::copy(repo / "world" / "materials", temporary.path() / "materials", std::filesystem::copy_options::recursive);
			// Colours no shipped material has, to tell one garment's cloth from the others'.
			for (const auto& [name, group, color] :
				 {std::tuple{"StandInGreen", "cloth", "#20A050"}, std::tuple{"StandInViolet", "cloth", "#7030B0"},
				  std::tuple{"StandInMetal", "metal", "#D0B020"}}) {
				std::filesystem::create_directories(temporary.path() / name);
				std::ofstream(temporary.path() / name / (std::string(name) + ".xml"))
					<< "<AssetDefinitions><AssetDef><defName>" << name << "</defName><assetType>simple</assetType><item><color name=\"" << name
					<< "\">" << color << "</color></item><placement><groups><group>" << group << "</group></groups></placement></AssetDef></AssetDefinitions>";
			}
			std::filesystem::copy(repo / "world" / "beds" / "StrawBed", temporary.path() / "StrawBed");
			std::filesystem::copy(repo / "world" / "furniture" / "Chair", temporary.path() / "Chair");
			std::filesystem::copy(repo / "world" / "stations" / "Workbench", temporary.path() / "Workbench");
			std::filesystem::copy(repo / "world" / "flora" / "BerryBush", temporary.path() / "BerryBush");
			std::filesystem::copy(repo / "world" / "misc" / "Wood", temporary.path() / "Wood");
			std::filesystem::copy(repo / "world" / "ui" / "PackagingCrate", temporary.path() / "PackagingCrate");
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(repo / "config", assets::kViewConfigFile));
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.setSharedScriptsPath(repo / "shared" / "scripts");
			registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
			human = registry.getDefinition("Human");
			ASSERT_TRUE(human != nullptr && human->figure != nullptr);
			time.setSpeed(ecs::GameSpeed::Normal);
			worldview::test::lookAt(render, kLanding);
			colonist = add({0.0F, 0.0F});
		}
		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		ecs::EntityID add(glm::vec2 at) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, kLanding + at);
			world.addComponent<ecs::Rotation>(entity, ecs::Rotation{kPi / 2.0F});
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{"Human", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world.addComponent<ecs::AgentRadius>(entity, ecs::AgentRadius{});
			world.addComponent<ecs::Velocity>(entity, ecs::Velocity{{0.0F, 0.0F}});
			return entity;
		}

		void draw(float seconds = kFrameSeconds) { worldview::test::drawFrame(world, movers, render, seconds); }

		/// One frame, and the colonist's record in it.
		const assets::EntitySprite& frame(float seconds = kFrameSeconds) {
			draw(seconds);
			for (const assets::EntitySprite& sprite : render.getRenderData()) {
				if (sprite.figureMesh != nullptr) {
					return sprite;
				}
			}
			ADD_FAILURE() << "no figure record";
			static const assets::EntitySprite none;
			return none;
		}

		/// A frame, and one more of no time once the meshes it asked for are built, so every figure is drawn at its pose.
		const assets::EntitySprite& settled(float seconds = kFrameSeconds) {
			draw(seconds);
			render.figureDrawing().waitForBuilds();
			return frame(0.0F);
		}

		/// The meshes built since this was last asked.
		uint64_t built() {
			const uint64_t total = render.figureCounters().meshBuildsTotal;
			return total - std::exchange(builtBefore, total);
		}

		/// Replaces the one `from` in a file of the temporary assets with `to`, and loads the registry again.
		void rewrite(const char* file, const std::string& from, const std::string& to) {
			const std::filesystem::path path = temporary.path() / file;
			std::string					text;
			{
				std::ifstream in(path, std::ios::binary);
				text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			}
			const size_t at = text.find(from);
			ASSERT_NE(at, std::string::npos) << from;
			text.replace(at, from.size(), to);
			{
				std::ofstream out(path, std::ios::binary | std::ios::trunc);
				out << text;
			}
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
			human = registry.getDefinition("Human");
			ASSERT_TRUE(human != nullptr && human->figure != nullptr);
		}

		/// Gives the Breastplate more lines down each shin than one mesh holds, each with the attributes `tag` too. A line has
		/// two vertices a point, so these come to 72,000 on one shin.
		void overfillTheBreastplate(const std::string& tag) {
			const std::string greave = R"(<plate bone="shin" from="0.1" to="0.6" standOff="0.015"/>)";
			std::string		  marked = greave + R"(<shell bone="shin" from="0.1" to="0.6" standOff="0.004">)";
			for (int index = 0; index < 12000; ++index) {
				marked += R"(<line color="trim" width="0.01" points="0.2,0 0.35,0 0.5,0")" + tag + "/>";
			}
			rewrite("garments/Breastplate/Breastplate.xml", greave, marked + "</shell>");
			const assets::AssetDefinition* breastplate = assets::AssetRegistry::Get().getDefinition("Breastplate");
			ASSERT_TRUE(breastplate != nullptr && breastplate->garment != nullptr);
			ASSERT_EQ(breastplate->garment->shells.size(), 1U);
			ASSERT_EQ(breastplate->garment->shells.front().decals.size(), 12000U);
		}

		/// Puts `sleeper` to bed in a Straw Bed at `at`, which the world's PlacedItemSystem must know.
		void asleepInABedAt(ecs::EntityID sleeper, world::WorldPoint at) {
			ecs::setPosition(world, sleeper, at + glm::vec2{0.0F, 0.8F});
			world.addComponent<ecs::Action>(sleeper, ecs::Action{});
			world.addComponent<ecs::Task>(sleeper, ecs::Task{});
			world.getComponent<ecs::Action>(sleeper)->values = &sleeping;
			world.getComponent<ecs::Task>(sleeper)->state = ecs::TaskState::Arrived;
			ecs::ChainTarget& target = world.getComponent<ecs::Task>(sleeper)->chain.stepTarget;
			const uint32_t	  defNameId = assets::AssetRegistry::Get().getDefNameId("StrawBed");
			target.identity = ecs::placeKey(at, defNameId);
			target.defNameId = defNameId;
			target.position = at;
		}

		/// Puts a Wooden Chair at `at`, turned `turnRadians`, and seats `sitter` in it. The world's PlacedItemSystem
		/// must know the chair.
		ecs::EntityID seatedInAChairAt(ecs::EntityID sitter, world::WorldPoint at, float turnRadians) {
			const ecs::EntityID chair = world.createEntity();
			ecs::setPosition(world, chair, at);
			world.addComponent<ecs::Rotation>(chair, ecs::Rotation{turnRadians});
			world.addComponent<ecs::Appearance>(chair, ecs::Appearance{"Chair", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			ecs::setPosition(world, sitter, at + glm::vec2{-0.7F * std::sin(turnRadians), 0.7F * std::cos(turnRadians)});
			world.addComponent<ecs::Action>(sitter, ecs::Action{});
			world.addComponent<ecs::Task>(sitter, ecs::Task{});
			world.getComponent<ecs::Action>(sitter)->values = &eating;
			world.getComponent<ecs::Task>(sitter)->state = ecs::TaskState::Arrived;
			ecs::ChainTarget& target = world.getComponent<ecs::Task>(sitter)->chain.stepTarget;
			const uint32_t	  defNameId = assets::AssetRegistry::Get().getDefNameId("Chair");
			target.identity = ecs::placeKey(at, defNameId);
			target.defNameId = defNameId;
			target.position = at;
			return chair;
		}

		/// A Straw Bed at `at`, turned `turnRadians`, with `sleeper` asleep in it.
		ecs::EntityID bedOf(ecs::EntityID sleeper, world::WorldPoint at, float turnRadians) {
			const ecs::EntityID bed = world.createEntity();
			ecs::setPosition(world, bed, at);
			world.addComponent<ecs::Rotation>(bed, ecs::Rotation{turnRadians});
			world.addComponent<ecs::Appearance>(bed, ecs::Appearance{"StrawBed", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			asleepInABedAt(sleeper, at);
			return bed;
		}

		/// The colonist on or in `item` at `at` keeps his mesh while the view moves without laying the item again, has
		/// another once it is, and is always drawn as he would be on one that stands so in a view with no turn.
		void keepsHisMeshWhileItsItemDoes(ecs::EntityID item, world::WorldPoint at) {
			const float turn = world.getComponent<ecs::Rotation>(item)->radians;
			const auto	seenFrom = [&](const world::WorldPoint& middle) {
				 worldview::test::lookAt(render, middle);
				 const assets::EntitySprite figure = frame(0.0F);
				 const auto itemStrip = std::ranges::find_if(render.getRenderData(), [](const assets::EntitySprite& sprite) { return sprite.itemLayout != nullptr; });
				 EXPECT_NE(itemStrip, render.getRenderData().end());
				 EXPECT_EQ(figure.rotation, itemStrip->rotation) << "turned past how they are laid, the two as one";
				 return figure;
			};
			const auto reachOf = [](const assets::EntitySprite& figure) {
				glm::vec2 low{std::numeric_limits<float>::max()};
				glm::vec2 high{std::numeric_limits<float>::lowest()};
				for (const auto& vertex : figure.figureMesh->mesh.vertices) {
					low = glm::min(low, glm::vec2(vertex.x, vertex.y));
					high = glm::max(high, glm::vec2(vertex.x, vertex.y));
				}
				return std::pair{low, high};
			};
			static_cast<void>(seenFrom(at));
			static_cast<void>(built());
			for (int step = 1; step <= 20; ++step) {
				static_cast<void>(seenFrom(at + glm::vec2{3.0F * static_cast<float>(step), 1.0F * static_cast<float>(step)}));
			}
			EXPECT_EQ(built(), 0U);

			const world::WorldPoint before = worldview::test::middleTurning(at, 0.45);
			const world::WorldPoint past = worldview::test::middleTurning(at, 0.55);
			EXPECT_NEAR(seenFrom(before).rotation, 0.45 * worldview::test::kDegree, 1e-5);
			EXPECT_EQ(built(), 0U) << "his item is laid as it was";
			const assets::EntitySprite stepped = seenFrom(past);
			const auto [laidLow, laidHigh] = reachOf(stepped);
			EXPECT_NEAR(stepped.rotation, 0.05 * worldview::test::kDegree, 1e-5);
			EXPECT_EQ(built(), 1U) << "his item is laid again, and he with it";

			world.getComponent<ecs::Rotation>(item)->radians = turn + 0.5F * kPi / 180.0F;
			const auto [squareLow, squareHigh] = reachOf(seenFrom(at));
			// Reaches, since a sitter's own are cut by where his place in the seat rounds to.
			const float quantum = static_cast<float>(assets::kTurnQuantumDegrees) * kPi / 180.0F;
			EXPECT_LT(glm::distance(laidLow, squareLow), 2.0F * quantum);
			EXPECT_LT(glm::distance(laidHigh, squareHigh), 2.0F * quantum);
		}

		/// The depth keys of the records the last frame drew a figure at `ground` with, in stream order.
		[[nodiscard]] std::vector<float> figureKeysAt(glm::vec2 ground) {
			std::vector<float> keys;
			for (const assets::EntitySprite& sprite : render.getRenderData()) {
				if (sprite.figureMesh != nullptr && glm::distance(sprite.position, ground) < 0.2F) {
					keys.push_back(sprite.anchorY);
				}
			}
			return keys;
		}

		/// A packaged `defName` a colonist has lifted: what Inventory::carryingPackagedEntity names.
		ecs::EntityID lifted(const char* defName) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, kLanding + glm::vec2{40.0F, 40.0F});
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world.addComponent<ecs::Packaged>(entity, ecs::Packaged{.targetPosition = std::nullopt, .beingCarried = true, .targetRotation = std::nullopt});
			return entity;
		}

		[[nodiscard]] const worldview::DrawnAnimation& animation() const { return *render.animationOf(colonist); }
		void walking(glm::vec2 velocity) { world.getComponent<ecs::Velocity>(colonist)->value = velocity; }
		void asleepWhereHeStands() {
			world.addComponent<ecs::Action>(colonist, ecs::Action{});
			world.addComponent<ecs::Task>(colonist, ecs::Task{});
			world.getComponent<ecs::Action>(colonist)->values = &sleeping;
			world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Arrived;
		}

		test_support::TempFolder			  temporary{"figure-drawing"};
		const assets::AssetDefinition*		  human = nullptr;
		ecs::World							  world;
		ecs::TimeSystem&					  time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem render;
		worldview::DrawnMovers movers;
		ecs::EntityID						  colonist = ecs::kInvalidEntity;
		ecs::ActionValues					  sleeping{.asleep = true, .motion = "sleep"};
		ecs::ActionValues					  eating{.motion = "eat"};
		uint64_t							  builtBefore = 0;
	};

} // namespace

namespace {

// The placed item index filled from the entities each frame, as the navigation system's walk fills it in the game:
// with no navigation system PlacedItemSystem empties it.
class InstalledItems : public ecs::ISystem {
  public:
	void update(float /*deltaTime*/) override {
		static_cast<void>(obstacles.refresh(*world, assets::AssetRegistry::Get()));
		world->getSystem<ecs::PlacedItemSystem>().items().refresh(obstacles, *world, assets::AssetRegistry::Get());
	}
	[[nodiscard]] int		  priority() const override { return 53; }
	[[nodiscard]] const char* name() const override { return "InstalledItems"; }

  private:
	ecs::ColliderEntityIndex obstacles;
};

} // namespace

TEST(FigureSteps, AreFewerAtACoarserLevelAndNeverPastTheDesigns) {
	EXPECT_EQ(worldview::figurePhaseSteps(4.0F), 8);
	EXPECT_EQ(worldview::figurePhaseSteps(24.0F), 16);
	EXPECT_EQ(worldview::figurePhaseSteps(48.0F), 32);
	EXPECT_EQ(worldview::figurePhaseSteps(96.0F), 32);
	EXPECT_EQ(worldview::figureTurnSteps(4.0F), 16);
	EXPECT_EQ(worldview::figureTurnSteps(24.0F), 32);
	EXPECT_EQ(worldview::figureTurnSteps(48.0F), 64);
	EXPECT_EQ(worldview::figureTurnSteps(96.0F), 64);
}

// A colonist standing still builds his mesh once and holds it: every later frame costs no build.
TEST_F(FigureDrawingTest, AHeldPoseBuildsOnceAndIsKeyedAtItsOrigin) {
	const assets::EntitySprite first = frame();
	EXPECT_EQ(render.figureCounters().meshesBuilt, 1U);
	EXPECT_EQ(animation().clip, "stand");
	EXPECT_FLOAT_EQ(first.anchorY, first.position.y) << "the ground under his hips";
	EXPECT_EQ(first.templateId, 0U);
	EXPECT_FALSE(first.figureMesh->mesh.indices.empty());

	const assets::EntitySprite second = frame();
	EXPECT_EQ(render.figureCounters().meshesBuilt, 0U) << "stand holds one pose whatever its clock";
	EXPECT_EQ(second.figureMesh, first.figureMesh);
	EXPECT_EQ(render.figureCounters().orderLoops, 0U);
	EXPECT_EQ(render.figureCounters().heldMeshes, 1U);
}

// What reads a figure as drawn asks for it by entity (sections 5.11 and 5.12): where he is, the crown of his head,
// whether a point of the world is on him, and the one ring round him. An entity no frame drew has none of it.
TEST_F(FigureDrawingTest, ADrawnFigureIsFoundClickedAndOutlinedOnItsShape) {
	const assets::EntitySprite standing = frame();
	worldview::FigureDrawing&  figures = render.figureDrawing();
	const std::optional<worldview::FigureDrawing::Placed> placed = figures.placed(colonist);
	ASSERT_TRUE(placed.has_value());
	EXPECT_EQ(placed->anchorY, standing.anchorY);
	EXPECT_EQ(placed->position, standing.position);
	EXPECT_LT(placed->crown.y, -0.6F) << "1.72 m is 0.6 m up the screen";

	EXPECT_TRUE(figures.covers(colonist, kLanding + glm::vec2{0.0F, -0.62F})) << "his head, high above his feet";
	EXPECT_TRUE(figures.covers(colonist, kLanding + glm::vec2{0.0F, -0.3F})) << "his chest";
	EXPECT_FALSE(figures.covers(colonist, kLanding + glm::vec2{0.3F, 0.0F})) << "the ground beside his legs";
	EXPECT_FALSE(figures.covers(colonist, kLanding + glm::vec2{0.0F, -1.0F})) << "the air over his head";

	const assets::AssetSilhouette* outline = figures.outlineOf(colonist);
	ASSERT_TRUE(outline != nullptr && outline->valid);
	ASSERT_EQ(outline->rings.size(), 1U) << "one body, one ring";
	std::int64_t top = 0;
	for (const geometry::Vec2i64& point : outline->rings.front()) {
		top = std::min(top, point.y);
	}
	EXPECT_NEAR(static_cast<float>(top) / 1000.0F, placed->crown.y, 0.03F) << "the ring's top is his crown, with the rim round it";
	EXPECT_EQ(figures.outlineOf(colonist), outline) << "kept while his key stays";

	const ecs::EntityID undrawn = world.createEntity();
	EXPECT_FALSE(figures.placed(undrawn).has_value());
	EXPECT_FALSE(figures.covers(undrawn, kLanding));
	EXPECT_EQ(figures.outlineOf(undrawn), nullptr);
}

// A figure nothing dressed is drawn in what its def's first outfit says each garment is made of.
TEST_F(FigureDrawingTest, WhatAnOutfitsGarmentIsMadeOfIsDrawn) {
	const auto drawnIn = [](const assets::EntitySprite& sprite, const char* hex) {
		const cedar::Color color = *assets::parseRgbHexColor(hex);
		return std::ranges::any_of(sprite.figureMesh->mesh.colors, [&](const cedar::Color& vertex) {
			return std::abs(vertex.r - color.r) < 1.0e-4F && std::abs(vertex.g - color.g) < 1.0e-4F && std::abs(vertex.b - color.b) < 1.0e-4F;
		});
	};
	EXPECT_TRUE(drawnIn(frame(), "#C8623F")) << "Material One, the first the wardrobe lists";

	rewrite("Human/Human.xml", "<wear garment=\"Shirt\"/>", "<wear garment=\"Shirt\" material=\"StandInGreen\"/>");
	const assets::EntitySprite& worn = frame();
	EXPECT_TRUE(drawnIn(worn, "#20A050"));
	EXPECT_FALSE(drawnIn(worn, "#C8623F"));
}

// A mesh is built under the view config, so when another starts running (a reload of view.xml) the held meshes and
// shapes go and the figure is built again under it.
TEST_F(FigureDrawingTest, AViewConfigChangeRebuildsTheMeshesAndShapes) {
	(void)frame();
	worldview::FigureDrawing& figures = render.figureDrawing();
	const float				  crown = figures.placed(colonist)->crown.y;
	EXPECT_TRUE(figures.covers(colonist, kLanding + glm::vec2{0.0F, -0.62F}));
	(void)frame();
	ASSERT_EQ(render.figureCounters().meshesBuilt, 0U);

	assets::ViewConfig steeper = assets::GameViewConfig::Get().config();
	steeper.heightRatio = 0.7F;
	assets::GameViewConfig::Get().run(steeper);
	(void)frame();
	EXPECT_EQ(render.figureCounters().meshesBuilt, 1U);
	EXPECT_EQ(render.figureCounters().heldMeshes, 1U) << "the mesh of the last config is let go";
	EXPECT_LT(figures.placed(colonist)->crown.y, crown - 0.5F) << "twice the rise a metre, his head far higher on the screen";
	EXPECT_TRUE(figures.covers(colonist, kLanding + glm::vec2{0.0F, -1.2F})) << "his head, where the new config draws it";
}

// A colonist is drawn as his own body (section 4.13): two bodies at one pose are two meshes,
// and his crown and the shape a click reads are his own height's.
TEST_F(FigureDrawingTest, AFigureIsDrawnAsItsOwnBody) {
	const assets::BodyRanges& ranges = human->figure->body.ranges;
	const auto				  bodyOf = [&](float height) {
		   const assets::BodyParameters& base = human->figure->body.base;
		   return ecs::Body{.height = height, .legs = base.legs, .shoulders = base.shoulders, .hips = base.hips, .girth = base.girth,
							.muscle = base.muscle, .chest = base.chest, .head = base.head, .skin = 0, .hairColor = 0,
							.hairStyle = base.hairStyle, .beard = assets::Beard::None};
	};
	const ecs::EntityID tall = add({3.0F, 0.0F});
	const ecs::EntityID small = add({9.0F, 0.0F});
	world.addComponent<ecs::Body>(tall, bodyOf(ranges.height.to));
	world.addComponent<ecs::Body>(small, bodyOf(ranges.height.from));
	draw();
	EXPECT_EQ(render.figureCounters().meshesBuilt, 3U) << "the base body's, the tall body's, and the small body's";
	EXPECT_EQ(render.figureCounters().people, 3U);
	ASSERT_EQ(render.getRenderData().size(), 3U);

	worldview::FigureDrawing& figures = render.figureDrawing();
	const float				  tallCrown = figures.placed(tall)->crown.y;
	const float				  smallCrown = figures.placed(small)->crown.y;
	EXPECT_LT(tallCrown, figures.placed(colonist)->crown.y) << "further up the screen than the base body's";
	EXPECT_GT(smallCrown, figures.placed(colonist)->crown.y);
	// A point just under the tall one's crown is on him, and the same point over the small one is air.
	const glm::vec2 underTallCrown{0.0F, tallCrown + 0.05F};
	EXPECT_TRUE(figures.covers(tall, kLanding + glm::vec2{3.0F, 0.0F} + underTallCrown));
	EXPECT_FALSE(figures.covers(small, kLanding + glm::vec2{9.0F, 0.0F} + underTallCrown));
	EXPECT_TRUE(figures.covers(small, kLanding + glm::vec2{9.0F, 0.0F} + glm::vec2{0.0F, smallCrown + 0.05F}));
}

// A colonist is drawn in what he wears (section 4.13): two outfits on one body at one pose are two meshes, and
// a change of clothes is drawn once its mesh is built.
TEST_F(FigureDrawingTest, AFigureIsDrawnInWhatItWears) {
	const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	const auto					 drawnIn = [](const assets::EntitySprite& sprite, const char* hex) {
		  const cedar::Color color = *assets::parseRgbHexColor(hex);
		  return std::ranges::any_of(sprite.figureMesh->mesh.colors, [&](const cedar::Color& vertex) {
			  return std::abs(vertex.r - color.r) < 1.0e-4F && std::abs(vertex.g - color.g) < 1.0e-4F && std::abs(vertex.b - color.b) < 1.0e-4F;
		  });
	};
	ecs::WornLooks coat = ecs::wornOutfit(*human->figure->outfit("Coat"), registry);
	coat.garments.back().material = "StandInViolet";
	ecs::WornLooks green = coat;
	green.garments.back().material = "StandInGreen";
	const ecs::EntityID first = add({3.0F, 0.0F});
	const ecs::EntityID alike = add({6.0F, 0.0F});
	const ecs::EntityID other = add({9.0F, 0.0F});
	const auto dressed = [&](ecs::EntityID colonist, const ecs::WornLooks& looks) {
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{});
		world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
		ecs::dressIn(world, colonist, looks);
	};
	dressed(first, coat);
	dressed(alike, coat);
	dressed(other, green);
	draw();
	EXPECT_EQ(render.figureCounters().people, 3U) << "the def's first outfit, the coat, and the coat of another cloth";
	ASSERT_EQ(render.getRenderData().size(), 4U);
	EXPECT_TRUE(drawnIn(render.getRenderData()[1], "#7030B0")) << "the Long Coat is violet";
	EXPECT_FALSE(drawnIn(render.getRenderData()[0], "#7030B0"));
	EXPECT_TRUE(drawnIn(render.getRenderData()[3], "#20A050"));

	for (const ecs::WornLooks::Garment& garment : ecs::wornOutfit(*human->figure->outfit("Guard"), registry).garments) {
		const std::string material = garment.defName == "Breastplate" ? "StandInMetal" : garment.material; // one nothing else is of
		for (ecs::Goods& off : ecs::putOn(world, first, ecs::makeGoods(world, garment.defName, 1, material))) {
			ecs::spend(world, std::move(off));
		}
	}
	static_cast<void>(settled());
	EXPECT_TRUE(drawnIn(render.getRenderData()[1], "#D0B020")) << "the Breastplate's stand-in";
	EXPECT_TRUE(drawnIn(render.getRenderData()[2], "#7030B0")) << "the other still in his coat";

	for (const ecs::EntityID garment : ecs::wornItems(*world.getComponent<ecs::Inventory>(alike))) {
		ecs::spend(world, ecs::takeOff(world, alike, garment));
	}
	static_cast<void>(settled());
	EXPECT_FALSE(drawnIn(render.getRenderData()[2], "#7030B0")) << "bare once it is off";
}

// A figure with a mesh to draw meanwhile never makes a frame wait: all of them keep the ones they hold, whole, and draw
// their own the frame after they are built.
TEST_F(FigureDrawingTest, AFrameDoesNotWaitForAFinerMesh) {
	add({3.0F, 0.0F});
	add({6.0F, 0.0F});
	draw();
	EXPECT_EQ(render.figureCounters().meshesWaited, 3U) << "a figure with no mesh is built in the frame";
	const auto meshes = [&] {
		std::vector<const assets::FigureMesh*> drawn;
		for (const assets::EntitySprite& sprite : render.getRenderData()) {
			drawn.push_back(sprite.figureMesh);
		}
		return drawn;
	};
	const std::vector<const assets::FigureMesh*> coarse = meshes();
	ASSERT_EQ(coarse.size(), 3U);

	render.setScreenDensity(96.0F);
	draw();
	EXPECT_EQ(render.figureCounters().meshesWaited, 0U);
	EXPECT_EQ(render.figureCounters().meshesBehind, 3U);
	EXPECT_EQ(meshes(), coarse);
	render.figureDrawing().waitForBuilds();
	draw();
	EXPECT_EQ(render.figureCounters().meshesBuilt, 3U);
	EXPECT_EQ(render.figureCounters().meshesBehind, 0U);
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		EXPECT_EQ(std::ranges::find(coarse, sprite.figureMesh), coarse.end());
	}
	draw();
	EXPECT_EQ(render.figureCounters().meshesBuilt, 0U);
}

// What was being built when the registry was loaded again, when another view config started running, or when its figure
// went is never drawn, and every figure left is drawn again at once.
TEST_F(FigureDrawingTest, ABuildUnderWayWhenItsFigureOrItsDefsGoIsNotDrawn) {
	const ecs::EntityID leaves = add({3.0F, 0.0F});
	static_cast<void>(frame());
	const auto closerThenBack = [&] {
		render.setScreenDensity(96.0F);
		static_cast<void>(frame());
		render.setScreenDensity(24.0F);
	};
	closerThenBack();
	rewrite("Human/Human.xml", "<wear garment=\"Shirt\"/>", "<wear garment=\"Shirt\" material=\"StandInGreen\"/>");
	static_cast<void>(frame());
	EXPECT_EQ(render.figureCounters().meshesWaited, 2U);
	const uint64_t afterReload = render.figureCounters().meshBuildsTotal;
	render.figureDrawing().waitForBuilds();
	static_cast<void>(frame());
	EXPECT_EQ(render.figureCounters().meshBuildsTotal, afterReload);

	closerThenBack();
	assets::ViewConfig steeper = assets::GameViewConfig::Get().config();
	steeper.heightRatio = 0.7F;
	assets::GameViewConfig::Get().run(steeper);
	static_cast<void>(frame());
	EXPECT_EQ(render.figureCounters().meshesWaited, 2U);
	const uint64_t afterView = render.figureCounters().meshBuildsTotal;
	render.figureDrawing().waitForBuilds();
	static_cast<void>(frame());
	EXPECT_EQ(render.figureCounters().meshBuildsTotal, afterView);

	render.setScreenDensity(96.0F);
	static_cast<void>(frame());
	world.destroyEntity(leaves);
	static_cast<void>(settled());
	EXPECT_EQ(render.getRenderData().size(), 1U);
	EXPECT_EQ(render.figureCounters().heldMeshes, 1U);
}

// The sim settles a mood's posture (PostureSystem) and it is part of what a figure's mesh is built for (sections
// 4.10 and 5.14): a stander whose mood leaves its band builds one mesh, mood hovering at the edge the sim holds the band
// at builds none, an episode outranks his band, and asleep he has no posture.
TEST_F(FigureDrawingTest, AMoodChangeBuildsAStandersMeshOnce) {
	ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(test_support::repoRoot() / "assets" / "world" / "creatures" / "Human", "mood.xml"));
	world.registerSystem<ecs::PostureSystem>(assets::MoodConfig::Get());
	world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 80.0F, .target = 80.0F});
	const auto held = [&]() -> const std::string& { return world.getComponent<ecs::Posture>(colonist)->name; };
	const auto mood = [&](float value) {
		ecs::Mood& feels = *world.getComponent<ecs::Mood>(colonist);
		feels.value = value;
		feels.band = assets::MoodConfig::Get().heldBandIndex(value, feels.band);
	};

	const assets::FigureMesh* content = frame().figureMesh;
	EXPECT_EQ(held(), "content");
	EXPECT_EQ(built(), 1U);

	mood(40.0F);
	EXPECT_EQ(frame().figureMesh, content) << "drawn until the other is built";
	const assets::FigureMesh* tired = settled().figureMesh;
	EXPECT_EQ(held(), "tired");
	EXPECT_NE(tired, content);
	EXPECT_EQ(built(), 1U);

	for (const float hovering : {54.0F, 56.0F, 53.5F, 56.5F}) {
		mood(hovering);
		EXPECT_EQ(settled().figureMesh, tired) << hovering;
		EXPECT_EQ(built(), 0U) << hovering;
	}
	mood(58.0F);
	const assets::FigureMesh* again = settled().figureMesh;
	EXPECT_EQ(built(), 1U);
	mood(54.0F);
	EXPECT_EQ(settled().figureMesh, again);
	EXPECT_EQ(built(), 0U);

	world.addComponent<ecs::LowMoodEpisode>(colonist, ecs::LowMoodEpisode{});
	static_cast<void>(frame());
	EXPECT_EQ(held(), "upset");
	mood(5.0F);
	static_cast<void>(frame());
	EXPECT_EQ(held(), "upset") << "an episode comes before his band";
	world.removeComponent<ecs::LowMoodEpisode>(colonist);
	static_cast<void>(frame());
	EXPECT_EQ(held(), "hurt");

	world.getComponent<ecs::Posture>(colonist)->forced = "joyful";
	static_cast<void>(frame());
	EXPECT_EQ(held(), "joyful");
	world.getComponent<ecs::Posture>(colonist)->forced.reset();

	asleepWhereHeStands();
	static_cast<void>(frame());
	EXPECT_EQ(animation().clip, "sleep");
	EXPECT_TRUE(held().empty());
	assets::MoodConfig::Get().clear();
}

// A walker is drawn a frame behind his pose at the place he is, a new mesh at every step of his cycle, and no frame waits
// for one.
TEST_F(FigureDrawingTest, AWalkerIsDrawnAFrameBehindHisPoseWhereHeIs) {
	walking({0.0F, 1.0F});
	static_cast<void>(frame());
	const assets::FigureMesh* last = nullptr;
	for (int step = 1; step <= 12; ++step) {
		SCOPED_TRACE(step);
		ecs::setPosition(world, colonist, kLanding + glm::vec2{0.0F, 0.1F * static_cast<float>(step)});
		render.figureDrawing().waitForBuilds();
		const assets::EntitySprite walker = frame();
		EXPECT_NEAR(walker.position.y, 0.1F * static_cast<float>(step), ecs::test::kPlaceRoundingMeters);
		EXPECT_EQ(render.figureCounters().meshesWaited, 0U);
		EXPECT_EQ(render.figureCounters().meshesBehind, 1U);
		if (step > 1) {
			EXPECT_NE(walker.figureMesh, last);
		}
		last = walker.figureMesh;
	}
	EXPECT_EQ(render.figureCounters().heldMeshes, 1U) << "one figure, one mesh";
	EXPECT_EQ(render.figureCounters().posesTotal, render.figureCounters().posesDrawnTotal + 1) << "every pose but the newest was seen";
}

// The walk's cycle runs by the ground covered at the player's speed: held while paused, three times as far on fast.
TEST_F(FigureDrawingTest, TheWalkRunsOnGameTimeByItsStride) {
	walking({0.0F, 1.0F});
	(void)frame();
	EXPECT_EQ(animation().clip, "walk");
	const assets::FigureBody body = assets::resolveBody(*human->figure, human->figure->body.base);
	const float				 leg = body.value("thigh") + body.value("shin");
	EXPECT_NEAR(animation().phase, kFrameSeconds / (human->figure->clip("walk")->stride * leg), 1e-5F);

	const float held = animation().phase;
	time.pause();
	(void)frame(1.0F);
	EXPECT_EQ(animation().phase, held);

	time.setSpeed(ecs::GameSpeed::Normal);
	(void)frame();
	const float normal = animation().phase - held;
	time.setSpeed(ecs::GameSpeed::Fast);
	const float before = animation().phase;
	(void)frame();
	EXPECT_NEAR(animation().phase - before, 3.0F * normal, 1e-5F);
}

// A time between two updates is drawn whole: where a mover is, its side and turn, what it is doing, what is in its arms,
// and how far its cycle has run are the time's, whatever the world has come to since.
TEST_F(FigureDrawingTest, ATimeBetweenTwoUpdatesIsDrawnWhole) {
	const ecs::EntityID animal = world.createEntity();
	const auto			animalAt = [&](glm::vec2 at, ecs::CardinalDirection side) {
		 ecs::setPosition(world, animal, kLanding + at);
		 world.getComponent<ecs::FacingDirection>(animal)->direction = side;
	};
	world.addComponent<ecs::FacingDirection>(animal, ecs::FacingDirection{});
	world.addComponent<ecs::Rotation>(animal, ecs::Rotation{});
	world.addComponent<ecs::Appearance>(animal, ecs::Appearance{"Test_Sided", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	world.addComponent<ecs::AgentRadius>(animal, ecs::AgentRadius{});
	world.addComponent<ecs::Velocity>(animal, ecs::Velocity{{1.0F, 0.0F}});
	animalAt({5.0F, 0.0F}, ecs::CardinalDirection::Down);
	world.addComponent<ecs::Inventory>(colonist, ecs::Inventory{});
	auto* inventory = world.getComponent<ecs::Inventory>(colonist);
	inventory->leftHand = ecs::ItemStack{"Wood", 1};
	inventory->rightHand = ecs::ItemStack{"Wood", 1};
	walking({0.0F, 1.0F});
	draw(1.0F);
	const double first = movers.latest();
	const float	 phaseThen = animation().phase;

	ecs::setPosition(world, colonist, kLanding + glm::vec2{0.0F, 1.0F});
	animalAt({6.0F, 0.0F}, ecs::CardinalDirection::Right);
	inventory->leftHand.reset();
	inventory->rightHand.reset();
	movers.record(world, 1.0);
	walking({0.0F, 0.0F});
	ecs::setPosition(world, colonist, kLanding + glm::vec2{3.0F, 3.0F});
	world.getComponent<ecs::Rotation>(colonist)->radians = kPi;
	asleepWhereHeStands();
	animalAt({9.0F, 3.0F}, ecs::CardinalDirection::Up);
	movers.record(world, 1.0);

	movers.showAt(first + 0.5);
	render.collect(world, movers);
	const std::vector<assets::EntitySprite>& drawn = render.getRenderData();
	const auto figure = std::ranges::find_if(drawn, [](const assets::EntitySprite& sprite) { return sprite.figureMesh != nullptr; });
	ASSERT_NE(figure, drawn.end());
	EXPECT_LT(glm::distance(figure->position, glm::vec2(0.0F, 0.5F)), 2.0F * ecs::test::kPlaceRoundingMeters);
	EXPECT_NE(figure->figureSlice, assets::EntitySprite::kWholeFigure) << "the armful is still in his arms";
	const uint32_t wood = assets::AssetRegistry::Get().templateId("Wood", {});
	EXPECT_NE(std::ranges::find(drawn, wood, &assets::EntitySprite::templateId), drawn.end());
	const std::string right = "Test_Sided" + std::string(ecs::directionSuffix(ecs::CardinalDirection::Right));
	const auto		  sided = std::ranges::find(drawn, right, &assets::EntitySprite::defName);
	ASSERT_NE(sided, drawn.end()) << "the side of the update that walks it";
	EXPECT_LT(glm::distance(sided->position, glm::vec2(5.5F, 0.0F)), 2.0F * ecs::test::kPlaceRoundingMeters);

	EXPECT_EQ(animation().clip, "carry");
	EXPECT_NEAR(animation().turnRadians.value_or(kPi), 0.0F, 1e-5F) << "he turns only in the last update";
	const assets::FigureBody body = assets::resolveBody(*human->figure, human->figure->body.base);
	const float				 leg = body.value("thigh") + body.value("shin");
	const float				 walked = 0.5F / (human->figure->clip("carry")->stride * leg);
	EXPECT_NEAR(std::remainder(animation().phase - phaseThen - walked, 1.0F), 0.0F, 1e-4F) << "half a second of steps";
}

// A mood walks its own way (4.10), and his feet go on from where they were when it changes mid stride.
TEST_F(FigureDrawingTest, AMoodWalksItsOwnWay) {
	walking({0.0F, 1.0F});
	world.addComponent<ecs::Posture>(colonist, ecs::Posture{});
	for (int frames = 0; frames < 5; ++frames) {
		(void)frame();
	}
	EXPECT_EQ(animation().clip, "walk");
	const float phase = animation().phase;
	for (const auto& [posture, walk] : {std::pair{"tired", "trudge"}, {"upset", "stomp"}, {"hurt", "limp"}, {"joyful", "bounce"}, {"content", "walk"}}) {
		world.getComponent<ecs::Posture>(colonist)->name = posture;
		(void)frame(0.0F);
		EXPECT_EQ(animation().clip, walk);
		EXPECT_EQ(animation().phase, phase) << walk;
	}
}

// A change of heading is eased, 540 degrees a second, the short way round.
TEST_F(FigureDrawingTest, AChangeOfHeadingIsEased) {
	(void)frame();
	ASSERT_TRUE(animation().turnRadians.has_value());
	EXPECT_NEAR(*animation().turnRadians, 0.0F, 1e-5F) << "a heading down the screen faces the viewer";

	world.getComponent<ecs::Rotation>(colonist)->radians = kPi;
	(void)frame();
	EXPECT_NEAR(*animation().turnRadians, glm::radians(54.0F), 1e-4F) << "toward a quarter turn clockwise, a tenth of a second of it";
	(void)frame();
	EXPECT_NEAR(*animation().turnRadians, kPi / 2.0F, 1e-4F) << "and no further than the heading";
}

// The eased turn goes the short way round, a bounded step at a time.
TEST(EasedTurnTest, StepsTowardTheTargetTheShortWayRound) {
	const float degree = kPi / 180.0F;
	EXPECT_NEAR(worldview::easedTurn(0.0F, 90.0F * degree, 30.0F * degree), 30.0F * degree, 1e-5F);
	EXPECT_NEAR(worldview::easedTurn(80.0F * degree, 90.0F * degree, 30.0F * degree), 90.0F * degree, 1e-5F) << "it stops at the target";
	EXPECT_NEAR(worldview::easedTurn(170.0F * degree, -170.0F * degree, 5.0F * degree), 175.0F * degree, 1e-5F) << "across the wrap, not back round";
	EXPECT_NEAR(worldview::easedTurn(175.0F * degree, -170.0F * degree, 10.0F * degree), -175.0F * degree, 1e-5F) << "and wrapped";
}

// He is at the bedside until the update that has him in the bed: the record does not slide him over it.
TEST_F(FigureDrawingTest, LyingDownInABedIsAJump) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	const world::WorldPoint bed = kLanding + glm::vec2{0.0F, -0.8F};
	draw();
	bedOf(colonist, bed, 0.0F);
	draw();
	EXPECT_TRUE(movers.shown(colonist)->pose.point.has_value());
	const std::optional<worldview::DrawnMover> before = movers.at(colonist, movers.latest() - 0.01);
	ASSERT_TRUE(before.has_value());
	EXPECT_FALSE(before->pose.point.has_value());
	EXPECT_LT(world::distanceMeters(before->drawnAt(), kLanding), ecs::test::kPlaceRoundingMeters);
}

// The camera's density picks the level the mesh is cut at.
TEST_F(FigureDrawingTest, ACloserCameraDrawsAFinerMesh) {
	render.setScreenDensity(8.0F);
	const size_t far = frame().figureMesh->mesh.indices.size();
	render.setScreenDensity(96.0F);
	const size_t near = settled().figureMesh->mesh.indices.size();
	EXPECT_GT(near, far * 4);
}

// Asleep on the ground where he stood: he lies down at once, his hips where he stood, keyed at the point of him
// nearest the viewer. He has lain down once, and still once when one lying clip gives way to another; getting up and
// lying down again is twice.
TEST_F(FigureDrawingTest, ASleeperOnTheGroundLiesWhereHeStoodAndIsKeyedAtHisNearestPoint) {
	const assets::EntitySprite standing = frame();
	world.getComponent<ecs::Rotation>(colonist)->radians = 0.0F; // heading +x: a turn of a quarter back
	asleepWhereHeStands();
	const assets::EntitySprite lying = frame();
	EXPECT_EQ(animation().clip, "sleep");
	EXPECT_NEAR(*animation().turnRadians, -kPi / 2.0F, 1e-5F) << "lying down is not a turn on the spot";
	const assets::FigureBody body = assets::resolveBody(*human->figure, human->figure->body.base);
	EXPECT_NEAR(lying.position.x, standing.position.x - (body.value("spine") + body.value("neck")), 1e-4F) << "his head behind his hips";
	EXPECT_NEAR(lying.position.y, standing.position.y, 1e-4F);
	EXPECT_GT(lying.anchorY, lying.position.y) << "some joint lies nearer the viewer than his head";
	EXPECT_EQ(animation().timesLain, 1U);

	const std::string sleep = "<clip name=\"sleep\" period=\"4.5\" lying=\"true\" expression=\"asleep\">";
	rewrite("Human/clips.xml", sleep, "<clip name=\"doze\" period=\"4.5\" lying=\"true\"><drive channel=\"rootPitch\" offset=\"90\"/></clip>" + sleep);
	sleeping.motion = "doze";
	(void)frame();
	EXPECT_EQ(animation().clip, "doze");
	EXPECT_EQ(animation().timesLain, 1U) << "he did not get up between them";
	world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Pending;
	(void)frame();
	world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Arrived;
	(void)frame();
	EXPECT_EQ(animation().timesLain, 2U);
}

// Only figures by the camera hold meshes. One far from it has none and still walks its cycle; one near the ground it
// shows has one built ahead, which no step of his replaces till he is seen; and one the camera leaves lets go of his.
TEST_F(FigureDrawingTest, OnlyFiguresByTheCameraHoldMeshes) {
	const ecs::EntityID far = add({60.0F, 0.0F});
	world.getComponent<ecs::Velocity>(far)->value = {0.0F, 1.0F};
	worldview::FigureDrawing& figures = render.figureDrawing();
	const auto				  look = [&](float middle) {
		   render.setVisibleGround({middle - 5.0F, -5.0F}, {middle + 5.0F, 5.0F});
		   draw();
		   figures.waitForBuilds();
	};
	look(0.0F);
	EXPECT_EQ(render.figureCounters().meshesWaited, 1U);
	EXPECT_FALSE(figures.placed(far).has_value());
	EXPECT_EQ(render.animationOf(far)->clip, "walk");
	EXPECT_GT(render.animationOf(far)->phase, 0.0F) << "his cycle runs unseen";

	// Four metres short of the ground shown: past his own reach, within the ground built ahead for.
	static_cast<void>(built());
	look(51.0F);
	EXPECT_FALSE(figures.placed(colonist).has_value()) << "the camera has left him";
	for (int later = 0; later < 4; ++later) {
		look(51.0F);
	}
	EXPECT_EQ(built(), 1U);
	EXPECT_EQ(render.figureCounters().heldMeshes, 1U);
	EXPECT_TRUE(figures.placed(far).has_value());
	look(60.0F);
	EXPECT_EQ(render.figureCounters().meshesWaited, 0U) << "he comes into view with the one he has";
	EXPECT_EQ(render.figureCounters().meshesBehind, 1U);

	// A jump back is built for in its frame.
	look(0.0F);
	EXPECT_EQ(render.figureCounters().meshesWaited, 1U);
	EXPECT_TRUE(figures.placed(colonist).has_value());
	EXPECT_FALSE(figures.placed(far).has_value());
}

// A mesh past what one mesh holds at every level cannot be built. It is tried once: the figure keeps the mesh he held,
// and no later frame tries again.
TEST_F(FigureDrawingTest, AMeshThatCannotBeBuiltIsTriedOnce) {
	ASSERT_NO_FATAL_FAILURE(overfillTheBreastplate(""));
	const ecs::EntityID stander = add({3.0F, 0.0F});
	asleepWhereHeStands();
	draw();
	ASSERT_EQ(render.getRenderData().size(), 2U);
	const auto meshOf = [&](ecs::EntityID entity) {
		const glm::vec2 position = render.figureDrawing().placed(entity)->position;
		for (const assets::EntitySprite& sprite : render.getRenderData()) {
			if (sprite.figureMesh != nullptr && sprite.position == position) {
				return sprite.figureMesh;
			}
		}
		return static_cast<const assets::FigureMesh*>(nullptr);
	};
	const assets::FigureMesh* standing = meshOf(stander);
	const assets::FigureMesh* lying = meshOf(colonist);
	ASSERT_TRUE(standing != nullptr && lying != nullptr && standing != lying);
	static_cast<void>(built());

	world.addComponent<ecs::Colonist>(stander, ecs::Colonist{});
	world.addComponent<ecs::Inventory>(stander, ecs::Inventory::createForColonist());
	ecs::dressIn(world, stander, ecs::wornOutfit(*human->figure->outfit("Guard"), assets::AssetRegistry::Get()));
	render.setScreenDensity(96.0F);
	static_cast<void>(settled());
	EXPECT_EQ(built(), 1U) << "the sleeper's";
	ASSERT_EQ(render.getRenderData().size(), 2U);
	EXPECT_EQ(meshOf(stander), standing) << "he keeps the mesh he held";
	EXPECT_NE(meshOf(colonist), lying);
	for (int later = 0; later < 3; ++later) {
		static_cast<void>(settled());
		EXPECT_EQ(render.figureCounters().buildMicroseconds, 0U) << "not tried again";
		EXPECT_EQ(render.figureCounters().meshesBehind, 0U);
		EXPECT_EQ(meshOf(stander), standing);
	}
	EXPECT_EQ(built(), 0U);
}

// A figure with more vertices than one mesh holds is drawn as at the finest level under it that fits: nobody vanishes for what he wears.
TEST_F(FigureDrawingTest, AFigureTooFineForOneMeshIsDrawnAtTheNextLevelDown) {
	const auto verticesAt = [&](float density) {
		render.setScreenDensity(density);
		const assets::EntitySprite& sprite = settled();
		EXPECT_TRUE(sprite.figureMesh != nullptr);
		return sprite.figureMesh != nullptr ? sprite.figureMesh->mesh.vertices.size() : 0U;
	};
	world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{});
	world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
	ecs::dressIn(world, colonist, ecs::wornOutfit(*human->figure->outfit("Guard"), assets::AssetRegistry::Get()));
	const size_t nextLevel = verticesAt(48.0F);
	EXPECT_GT(verticesAt(96.0F), nextLevel);
	ASSERT_NO_FATAL_FAILURE(overfillTheBreastplate(R"( lod="96")"));
	EXPECT_EQ(verticesAt(96.0F), nextLevel);
	EXPECT_EQ(verticesAt(48.0F), nextLevel);
}

// Asleep in a Straw Bed he is drawn under its blanket, at the bed's own turn and after the bed. Its script runs once,
// the frame he lies down; the mesh is held while he sleeps, and a mesh at another zoom and his shape for a click are
// cut from the cloth that run gave. Standing again, the blanket is not on him, and the next time he lies down it is
// spread afresh.
TEST_F(FigureDrawingTest, ASleeperInABedIsUnderItsCoverAndItsScriptRunsOnce) {
	if (construction::tooCloseToPole(kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	const float				turn = 250.0F * kPi / 180.0F; // no step of a turn at any level
	const world::WorldPoint at = kLanding + glm::vec2{10.0F, 0.0F};
	const ecs::EntityID		bed = world.createEntity();
	ecs::setPosition(world, bed, at);
	world.addComponent<ecs::Rotation>(bed, ecs::Rotation{turn});
	world.addComponent<ecs::Appearance>(bed, ecs::Appearance{"StrawBed", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();

	const assets::AssetDefinition* strawBed = assets::AssetRegistry::Get().getDefinition("StrawBed");
	ASSERT_TRUE(strawBed != nullptr && strawBed->usePose.has_value() && strawBed->usePose->cover.has_value());
	for (const assets::ValidationIssue& issue : assets::AssetRegistry::Get().getValidationReport().issues) {
		EXPECT_NE(issue.defName, "StrawBed") << issue.message;
	}
	const cedar::Color blanket = *assets::parseRgbHexColor(strawBed->usePose->cover->params.getString("color"));
	const auto		   wearsIt = [&](const assets::EntitySprite& sprite) {
		return std::ranges::any_of(sprite.figureMesh->mesh.colors, [&](const cedar::Color& color) {
			return std::abs(color.r - blanket.r) < 1.0e-4F && std::abs(color.g - blanket.g) < 1.0e-4F && std::abs(color.b - blanket.b) < 1.0e-4F;
		});
	};
	EXPECT_FALSE(wearsIt(frame()));

	asleepInABedAt(colonist, at);

	render.setScreenDensity(24.0F);
	const assets::EntitySprite lying = frame();
	EXPECT_TRUE(wearsIt(lying));
	EXPECT_EQ(render.figureCounters().coverScriptRuns, 1U);
	EXPECT_NEAR(*animation().turnRadians, std::remainder(turn - kPi / 2.0F, 2.0F * kPi), 1e-5F);
	float bedFront = std::numeric_limits<float>::lowest();
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		if (sprite.itemLayout != nullptr) {
			bedFront = std::max(bedFront, sprite.anchorY);
		}
	}
	EXPECT_EQ(lying.anchorY, std::nextafter(bedFront, bedFront + 1.0F)) << "he and the blanket over him are drawn after the whole bed";
	// The cloth is the mattress's own rectangle at the bed's turn, not at a step of a turn: its foot corners are where
	// the mattress's are, 1.69 m from his head and 0.41 m either side.
	const glm::vec2 alongBed{std::cos(turn), std::sin(turn)};
	const glm::vec2 acrossBed{-std::sin(turn), std::cos(turn)};
	const float		heightRatio = assets::GameViewConfig::Get().config().heightRatio;
	for (const float side : {-0.41F, 0.41F}) {
		const glm::vec2 corner = alongBed * 1.69F + acrossBed * side - glm::vec2{0.0F, 0.36F * heightRatio};
		float			nearest = std::numeric_limits<float>::max();
		for (const auto& vertex : lying.figureMesh->mesh.vertices) {
			nearest = std::min(nearest, glm::distance(glm::vec2(vertex.x, vertex.y), corner));
		}
		EXPECT_LT(nearest, 0.03F) << "a corner of the cloth at the mattress's foot";
	}
	for (int later = 0; later < 3; ++later) {
		EXPECT_TRUE(wearsIt(frame()));
		EXPECT_EQ(render.figureCounters().meshesBuilt, 0U) << "held while he sleeps";
		EXPECT_EQ(render.figureCounters().coverScriptRuns, 0U);
	}

	static_cast<void>(built());
	render.setScreenDensity(96.0F);
	EXPECT_TRUE(wearsIt(settled()));
	EXPECT_EQ(built(), 1U) << "a finer mesh for a closer camera";
	EXPECT_EQ(render.figureCounters().coverScriptRuns, 0U) << "cut from the cloth he lay down under";
	static_cast<void>(render.figureDrawing().covers(colonist, at));
	EXPECT_EQ(render.figureCounters().coverScriptRuns, 0U) << "and so is his shape";

	world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Pending;
	EXPECT_FALSE(wearsIt(frame())) << "up again, he is out of it";
	EXPECT_EQ(render.figureCounters().coverScriptRuns, 0U);

	world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Arrived;
	EXPECT_TRUE(wearsIt(frame()));
	EXPECT_EQ(render.figureCounters().coverScriptRuns, 1U) << "another night, spread again";
}

// The view's moving turns what is away from its middle by a hair, and a mesh is for the turn his item is laid for.
TEST_F(FigureDrawingTest, ASleeperKeepsHisMeshWhileTheViewMoves) {
	if (construction::tooCloseToPole(kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	const world::WorldPoint at = kLanding + glm::vec2{10.0F, 0.0F};
	keepsHisMeshWhileItsItemDoes(bedOf(colonist, at, 250.0F * kPi / 180.0F), at);
}

TEST_F(FigureDrawingTest, ASitterKeepsHisMeshWhileTheViewMoves) {
	if (construction::tooCloseToPole(kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	const world::WorldPoint at = kLanding + glm::vec2{10.0F, 0.0F};
	keepsHisMeshWhileItsItemDoes(seatedInAChairAt(colonist, at, 2.6F), at);
}

// In bed his head is lifted off the ground his origin is on: where it ends is on the line through the head as drawn,
// and a head pointing down the screen has one like any other.
TEST_F(FigureDrawingTest, ASleeperInBedHasHisHeadsEndWhicheverWayHeLies) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	std::vector<ecs::EntityID> sleepers;
	for (int quarter = 0; quarter < 4; ++quarter) {
		const float			step = static_cast<float>(quarter);
		const ecs::EntityID sleeper = quarter == 0 ? colonist : add({0.0F, 0.0F});
		static_cast<void>(bedOf(sleeper, kLanding + glm::vec2{10.0F + 4.0F * step, 0.0F}, step * kPi / 2.0F));
		sleepers.push_back(sleeper);
	}
	static_cast<void>(settled());

	std::vector<glm::vec2> down;
	std::vector<glm::vec2> sideways;
	for (const ecs::EntityID sleeper : sleepers) {
		const auto placed = render.figureDrawing().placed(sleeper);
		ASSERT_TRUE(placed.has_value());
		ASSERT_TRUE(placed->lyingHead.has_value());
		const glm::vec2 away = placed->lyingHead->away;
		if (away.y > 0.9F) {
			down.push_back(placed->lyingHead->point);
		} else if (std::abs(away.x) > 0.9F) {
			sideways.push_back(placed->lyingHead->point);
		}
	}
	ASSERT_EQ(down.size(), 1U);
	ASSERT_EQ(sideways.size(), 2U);
	for (const glm::vec2 point : sideways) {
		EXPECT_LT(point.y, -0.08F) << "level with his head, not the ground under it";
		EXPECT_GT(down.front().y, point.y + 0.15F) << "past the top of his head, down the screen";
	}
}

// Drawn turned by a good part of a turn past how he is laid, as no step of the game's lets him be, he is clicked where he
// is drawn: his blanket's middle, a metre down the bed from his head.
TEST_F(FigureDrawingTest, ASleeperIsClickedWhereHeIsDrawnTurned) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	const world::WorldPoint at = world::test::pointAt(worldview::test::kTurningPlace);
	static_cast<void>(bedOf(colonist, at, 0.0F));
	const world::WorldPoint middle = worldview::test::middleTurning(at, 40.0);
	world::GroundTurn		ground = worldview::test::groundRound(middle);
	ground.setRedrawTurn(90.0);
	render.setOrigin(middle.chunk(), ground);
	EXPECT_NEAR(frame().rotation, 40.0 * worldview::test::kDegree, 1e-5);
	worldview::FigureDrawing& figures = render.figureDrawing();
	const auto				  placed = figures.placed(colonist);
	ASSERT_TRUE(placed.has_value());
	EXPECT_NEAR(placed->rotation, 40.0 * worldview::test::kDegree, 1e-5);
	const world::ViewTurn	   drawnTurned(static_cast<double>(placed->rotation));
	const float				   up = 0.4F * assets::GameViewConfig::Get().config().heightRatio;
	const worldview::ViewFrame view(middle.chunk(), ground);
	const auto				   under = [&](glm::vec2 fromHead) { return figures.covers(colonist, view.point(placed->position + fromHead)); };
	EXPECT_TRUE(under(drawnTurned.toView(glm::vec2{1.0F, -up})));
	EXPECT_FALSE(under({1.0F, -up})) << "where he would be with no turn";
}

// Five lie down in five beds in one frame, and a sixth a frame later. One cover script runs a frame, for whoever has
// waited longest: the five are covered one a frame and the sixth after them. A sleeper whose cloth is not spread yet
// is drawn lying with no cover, and once covered stays so. A reloaded registry readies the scripts again, so every
// cloth is spread afresh, still one a frame. One who has a mesh already is drawn covered the frame after his script ran.
TEST_F(FigureDrawingTest, CoverScriptsRunOneAFrameForWhoeverHasWaitedLongest) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	int		   beds = 0;
	const auto toBed = [&](ecs::EntityID sleeper) {
		const world::WorldPoint at = kLanding + glm::vec2{10.0F + 4.0F * static_cast<float>(beds++), 0.0F};
		const ecs::EntityID		bed = world.createEntity();
		ecs::setPosition(world, bed, at);
		world.addComponent<ecs::Rotation>(bed, ecs::Rotation{0.0F});
		world.addComponent<ecs::Appearance>(bed, ecs::Appearance{"StrawBed", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		asleepInABedAt(sleeper, at);
	};
	// A covered sleeper's mesh paints the cloth lying flat beside him, past his outline.
	const auto covered = [&](ecs::EntityID sleeper) {
		const auto placed = render.figureDrawing().placed(sleeper);
		return placed.has_value() && placed->paintsPastOutline;
	};
	std::vector<ecs::EntityID> five;
	for (int index = 0; index < 5; ++index) {
		five.push_back(add({0.0F, 0.0F}));
		toBed(five.back());
	}
	const auto nextFrame = [&] {
		render.figureDrawing().waitForBuilds();
		frame();
	};
	const auto coveredOfFive = [&] { return std::ranges::count_if(five, covered); };
	render.setScreenDensity(24.0F);

	nextFrame();
	EXPECT_EQ(render.figureCounters().coverScriptRuns, 1U);
	EXPECT_EQ(render.figureCounters().coverRunsDeferred, 4U);
	EXPECT_EQ(coveredOfFive(), 1);
	for (const ecs::EntityID sleeper : five) {
		EXPECT_TRUE(render.figureDrawing().placed(sleeper).has_value()) << "one still waiting is drawn, lying with no cover";
		EXPECT_EQ(render.animationOf(sleeper)->clip, "sleep");
	}
	toBed(colonist);
	for (int frames = 2; frames <= 5; ++frames) {
		nextFrame();
		EXPECT_EQ(render.figureCounters().coverScriptRuns, 1U) << "frame " << frames;
		EXPECT_EQ(render.figureCounters().coverRunsDeferred, static_cast<uint32_t>(6 - frames)) << "frame " << frames;
		EXPECT_EQ(coveredOfFive(), frames - 1) << "frame " << frames;
		EXPECT_FALSE(covered(colonist)) << "the last to lie down is the last covered, frame " << frames;
	}
	nextFrame();
	EXPECT_EQ(render.figureCounters().coverScriptRuns, 1U);
	EXPECT_EQ(render.figureCounters().coverRunsDeferred, 0U);
	EXPECT_EQ(coveredOfFive(), 5);
	EXPECT_FALSE(covered(colonist));
	nextFrame();
	EXPECT_TRUE(covered(colonist));
	for (int later = 0; later < 3; ++later) {
		nextFrame();
		EXPECT_EQ(render.figureCounters().coverScriptRuns, 0U);
		EXPECT_EQ(render.figureCounters().meshesBuilt, 0U);
		EXPECT_EQ(coveredOfFive(), 5) << "covered, he stays covered";
		EXPECT_TRUE(covered(colonist));
	}

	// The registry loaded again: every def is new, so the kept scripts and cloths are let go.
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	registry.clear();
	registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
	for (int frames = 1; frames <= 6; ++frames) {
		nextFrame();
		EXPECT_EQ(render.figureCounters().coverScriptRuns, 1U) << "after the reload, frame " << frames;
		EXPECT_EQ(coveredOfFive() + (covered(colonist) ? 1 : 0), std::max(frames - 1, 1)) << "after the reload, frame " << frames;
	}
	nextFrame();
	EXPECT_EQ(render.figureCounters().coverScriptRuns, 0U);
}

// Beside a bed, between its back and front edges with an arm over its end, he is drawn after it and is found at
// that key; behind it, in front of it, and a step clear of it he keeps his own (section 5.9).
TEST_F(FigureDrawingTest, AStandingFigureBesideAnItemIsKeyedAfterIt) {
	if (construction::tooCloseToPole(kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	const ecs::EntityID bed = world.createEntity();
	ecs::setPosition(world, bed, kLanding + glm::vec2{10.0F, 0.0F});
	world.addComponent<ecs::Rotation>(bed, ecs::Rotation{0.0F});
	world.addComponent<ecs::Appearance>(bed, ecs::Appearance{"StrawBed", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	const ecs::EntityID beside = add({11.3F, 0.1F});
	const ecs::EntityID behind = add({11.3F, -0.8F});
	const ecs::EntityID inFront = add({11.3F, 0.8F});
	const ecs::EntityID clear = add({12.2F, 0.1F});
	draw();

	float bedFront = 0.0F;
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		if (sprite.itemLayout != nullptr) {
			bedFront = std::max(bedFront, sprite.anchorY);
		}
	}
	EXPECT_NEAR(bedFront, 0.45F, ecs::test::kPlaceRoundingMeters);
	worldview::FigureDrawing& figures = render.figureDrawing();
	EXPECT_EQ(figures.placed(beside)->anchorY, std::nextafter(bedFront, 1.0F));
	EXPECT_EQ(figures.placed(behind)->anchorY, figures.placed(behind)->position.y);
	EXPECT_EQ(figures.placed(inFront)->anchorY, figures.placed(inFront)->position.y);
	EXPECT_EQ(figures.placed(clear)->anchorY, figures.placed(clear)->position.y);
	size_t afterBed = 0;
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		afterBed += sprite.figureMesh != nullptr && sprite.anchorY == std::nextafter(bedFront, 1.0F) ? 1 : 0;
	}
	EXPECT_EQ(afterBed, 1U) << "his record carries the key";
}

// Everyone keyed after one bed is drawn in order of depth, not in the order the entities came: the sleeper in it, then
// whoever stands beside it further north, then whoever stands further south, each a float after the last and each
// found at the key its record carries, which is where a selection outline behind it is drawn.
TEST_F(FigureDrawingTest, FiguresKeyedAfterOneItemAreOrderedNorthToSouthOverItsSleeper) {
	const world::WorldPoint at = kLanding + glm::vec2{10.0F, 0.0F};
	const ecs::EntityID		bed = world.createEntity();
	ecs::setPosition(world, bed, at);
	world.addComponent<ecs::Rotation>(bed, ecs::Rotation{0.0F});
	world.addComponent<ecs::Appearance>(bed, ecs::Appearance{"StrawBed", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	// The southern one first, so the entities' order is the wrong one.
	const ecs::EntityID south = add({11.3F, 0.3F});
	const ecs::EntityID north = add({11.3F, -0.2F});
	asleepInABedAt(colonist, at);
	draw();
	draw();

	float bedFront = std::numeric_limits<float>::lowest();
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		if (sprite.itemLayout != nullptr) {
			bedFront = std::max(bedFront, sprite.anchorY);
		}
	}
	const float				  infinity = std::numeric_limits<float>::infinity();
	worldview::FigureDrawing& figures = render.figureDrawing();
	const float				  sleeperKey = figures.placed(colonist)->anchorY;
	const float				  northKey = figures.placed(north)->anchorY;
	const float				  southKey = figures.placed(south)->anchorY;
	EXPECT_EQ(sleeperKey, std::nextafter(bedFront, infinity));
	EXPECT_EQ(northKey, std::nextafter(sleeperKey, infinity));
	EXPECT_EQ(southKey, std::nextafter(northKey, infinity));
	for (const float key : {sleeperKey, northKey, southKey}) {
		const auto carried = std::ranges::count_if(render.getRenderData(), [key](const assets::EntitySprite& sprite) {
			return sprite.figureMesh != nullptr && sprite.anchorY == key;
		});
		EXPECT_EQ(carried, 1) << "one record at each key";
	}
}

// A bush has no footprint and is keyed at its sprite's lower edge, so a colonist picking from its side would be drawn
// under it wherever he stood. Nearer the viewer than its middle, reaching into it, he is drawn after it; behind its
// middle it covers him.
TEST_F(FigureDrawingTest, AStandingFigureBesideABushIsKeyedAfterItFromItsMiddleForward) {
	const ecs::EntityID bush = world.createEntity();
	ecs::setPosition(world, bush, kLanding + glm::vec2{10.0F, 0.0F});
	world.addComponent<ecs::Rotation>(bush, ecs::Rotation{0.0F});
	world.addComponent<ecs::Appearance>(bush, ecs::Appearance{"Flora_BerryBush", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	const ecs::EntityID nearer = add({9.62F, 0.1F});
	const ecs::EntityID further = add({9.62F, -0.1F});
	const ecs::EntityID clear = add({8.9F, 0.1F});
	draw();

	float bushKey = 0.0F;
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		if (sprite.figureMesh == nullptr) {
			bushKey = sprite.anchorY;
		}
	}
	EXPECT_GT(bushKey, 0.2F) << "the lower edge of a sprite drawn about its middle";
	worldview::FigureDrawing& figures = render.figureDrawing();
	EXPECT_EQ(figures.placed(nearer)->anchorY, std::nextafter(bushKey, 1.0F));
	EXPECT_EQ(figures.placed(further)->anchorY, figures.placed(further)->position.y);
	EXPECT_EQ(figures.placed(clear)->anchorY, figures.placed(clear)->position.y);
}

// Seated in a chair he is a record a slice, each at a key of its own among the chair's strips (section 5.9). The keys
// are his mesh's own: just out of view, him up again and the chair taken away, he is found where he was drawn until the
// mesh he stands in is built.
TEST_F(FigureDrawingTest, ASitterIsARecordASliceAndOutlivesHisChair) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	render.setVisibleGround({-5.0F, -5.0F}, {25.0F, 5.0F});
	const world::WorldPoint at = kLanding + glm::vec2{10.0F, 0.0F};
	const ecs::EntityID		chair = seatedInAChairAt(colonist, at, 2.6F);
	draw();
	EXPECT_EQ(animation().clip, "sit");
	const std::vector<float> keys = figureKeysAt({10.0F - 0.06F * std::sin(2.6F), 0.06F * std::cos(2.6F)});
	ASSERT_GT(keys.size(), 1U) << "facing away, part of him is before the chair's back and part after its seat";
	std::vector<float> sorted = keys;
	std::ranges::sort(sorted);
	EXPECT_EQ(std::ranges::adjacent_find(sorted), sorted.end()) << "no two slices at one key";
	const worldview::FigureDrawing& figures = render.figureDrawing();
	EXPECT_EQ(figures.placed(colonist)->anchorY, sorted.back());

	render.setVisibleGround({13.5F, -5.0F}, {23.5F, 5.0F});
	world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Pending;
	world.destroyEntity(chair);
	draw();
	ASSERT_TRUE(figures.placed(colonist).has_value());
	EXPECT_EQ(figures.placed(colonist)->anchorY, sorted.back());
	render.figureDrawing().waitForBuilds();
	draw();
	ASSERT_TRUE(figures.placed(colonist).has_value());
	EXPECT_EQ(figures.placed(colonist)->anchorY, figures.placed(colonist)->position.y) << "on his feet";
}

// Sitting down is built in the frame, so he is never drawn standing in his chair. Another detail level in the same seat
// is not waited for.
TEST_F(FigureDrawingTest, AFrameWaitsForASitterOnlyWhenHeSitsDown) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	static_cast<void>(frame());
	static_cast<void>(seatedInAChairAt(colonist, kLanding + glm::vec2{10.0F, 0.0F}, 0.7F));
	EXPECT_FALSE(frame().figureMesh->slices.empty());
	EXPECT_EQ(render.figureCounters().meshesWaited, 1U);
	EXPECT_EQ(render.figureCounters().meshesBehind, 0U);
	render.setScreenDensity(96.0F);
	EXPECT_FALSE(frame().figureMesh->slices.empty());
	EXPECT_EQ(render.figureCounters().meshesWaited, 0U);
	EXPECT_EQ(render.figureCounters().meshesBehind, 1U);
}

// Sitting with nothing to sit in is sitting down all the same: he is not drawn standing for a frame.
TEST_F(FigureDrawingTest, AFrameWaitsForOneWhoSitsInNothing) {
	static_cast<void>(frame());
	const ecs::ActionValues sitting{.motion = "sit"};
	world.addComponent<ecs::Action>(colonist, ecs::Action{});
	world.addComponent<ecs::Task>(colonist, ecs::Task{});
	world.getComponent<ecs::Action>(colonist)->values = &sitting;
	world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Arrived;
	static_cast<void>(frame());
	EXPECT_EQ(animation().clip, "sit");
	EXPECT_EQ(render.figureCounters().meshesWaited, 1U);
	world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Pending;
	static_cast<void>(frame());
	EXPECT_EQ(render.figureCounters().meshesWaited, 1U) << "and getting up";
}

// A worker shoved a hair as he works is not waited for: his hands are off his reach by less than shows. Moved further,
// his hands go with the worktop in that frame.
TEST_F(FigureDrawingTest, AWorkerShovedAHairIsNotWaitedFor) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	const world::WorldPoint at = kLanding + glm::vec2{10.0F, 0.0F};
	const ecs::EntityID		bench = world.createEntity();
	ecs::setPosition(world, bench, at);
	world.addComponent<ecs::Rotation>(bench, ecs::Rotation{0.0F});
	world.addComponent<ecs::Appearance>(bench, ecs::Appearance{"Workbench", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	const ecs::ActionValues crafting{.motion = "work"};
	world.addComponent<ecs::Action>(colonist, ecs::Action{});
	world.addComponent<ecs::Task>(colonist, ecs::Task{});
	world.getComponent<ecs::Action>(colonist)->values = &crafting;
	world.getComponent<ecs::Task>(colonist)->state = ecs::TaskState::Arrived;
	ecs::ChainTarget& target = world.getComponent<ecs::Task>(colonist)->chain.stepTarget;
	target.defNameId = assets::AssetRegistry::Get().getDefNameId("Workbench");
	target.identity = ecs::placeKey(at, target.defNameId);
	target.position = at;
	// So near the worktop's far edge that his reach is short of his arms'.
	const auto standsAt = [&](float before) {
		ecs::setPosition(world, colonist, at + glm::vec2{0.0F, before});
		static_cast<void>(frame(0.0F));
	};
	standsAt(0.1F);
	EXPECT_EQ(animation().clip, "workAtSurface");
	standsAt(0.1F);
	EXPECT_EQ(render.figureCounters().meshesBehind, 0U);
	standsAt(0.103F);
	EXPECT_EQ(render.figureCounters().meshesWaited, 0U);
	EXPECT_EQ(render.figureCounters().meshesBehind, 1U) << "his own is built meanwhile";
	standsAt(0.13F);
	EXPECT_EQ(render.figureCounters().meshesWaited, 1U);
}

// Two sitters on chairs in a row, at one y and one turn: their chairs' strips share keys, and every slice of the two
// still has a key of its own, so one's outline is never under the other.
TEST_F(FigureDrawingTest, SittersInARowShareNoSliceKey) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	const ecs::EntityID other = add({0.0F, 0.0F});
	static_cast<void>(seatedInAChairAt(colonist, kLanding + glm::vec2{10.0F, 0.0F}, 2.6F));
	static_cast<void>(seatedInAChairAt(other, kLanding + glm::vec2{10.6F, 0.0F}, 2.6F));
	draw();
	std::vector<float> keys;
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		if (sprite.figureMesh != nullptr) {
			keys.push_back(sprite.anchorY);
		}
	}
	ASSERT_GT(keys.size(), 3U);
	std::ranges::sort(keys);
	EXPECT_EQ(std::ranges::adjacent_find(keys), keys.end());
}

// Facing the viewer his legs reach out before the chair. What of him is after the whole chair is keyed where his feet
// stand, so someone standing between his feet and the chair's front is drawn before his legs and after the chair.
TEST_F(FigureDrawingTest, ASittersLegsAreKeyedWhereTheyStand) {
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	static_cast<void>(seatedInAChairAt(colonist, kLanding + glm::vec2{10.0F, 0.0F}, 0.0F));
	const ecs::EntityID passer = add({10.5F, 0.3F});
	draw();
	float chairFront = std::numeric_limits<float>::lowest();
	for (const assets::EntitySprite& sprite : render.getRenderData()) {
		if (sprite.itemLayout != nullptr) {
			chairFront = std::max(chairFront, sprite.anchorY);
		}
	}
	const worldview::FigureDrawing& figures = render.figureDrawing();
	const float						sitter = figures.placed(colonist)->anchorY;
	const float						standing = figures.placed(passer)->anchorY;
	EXPECT_GT(sitter, 0.3F) << "his feet are well before the chair's front edge";
	EXPECT_LT(chairFront, standing);
	EXPECT_LT(standing, sitter);
}

// A click where the chair's back is drawn over a sitter who faces away is on the chair, not on him; his head, over
// the rail, is his.
TEST_F(FigureDrawingTest, AClickOnTheRailOverASittersBackIsNotOnHim) {
	if (construction::tooCloseToPole(kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	world.registerSystem<ecs::PlacedItemSystem>();
	world.registerSystem<InstalledItems>();
	const world::WorldPoint at = kLanding + glm::vec2{10.0F, 0.0F};
	static_cast<void>(seatedInAChairAt(colonist, at, kPi));
	draw();
	worldview::FigureDrawing& figures = render.figureDrawing();
	const auto				  placed = figures.placed(colonist);
	ASSERT_TRUE(placed.has_value());
	EXPECT_TRUE(figures.covers(colonist, placed->origin + placed->crown + glm::vec2{0.0F, 0.06F})) << "his head";

	assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
	const assets::AssetDefinition* chair = registry.getDefinition("Chair");
	const uint32_t				   quanta = assets::turnQuantaFromRadians(kPi);
	const assets::ItemLayout*	   layout = registry.stripLayout(registry.templateId("Chair", {}), quanta);
	const auto regions = assets::stripRegions(*chair->parts, layout->layout, assets::turnRadiansFromQuanta(quanta), assets::GameViewConfig::Get().config());
	// The last strip is the back, nearest the viewer at this turn: nothing of him is drawn over it but his head and
	// shoulders, which are above it on the screen.
	int onTheBack = 0;
	for (int column = -4; column <= 4; ++column) {
		for (int row = 0; row < 40; ++row) {
			const glm::vec2 local{0.05F * static_cast<float>(column), 0.2F - 0.01F * static_cast<float>(row)};
			if (assets::distanceOutsideStrip(regions.back(), local) <= 0.0F) {
				++onTheBack;
				EXPECT_FALSE(figures.covers(colonist, at + local)) << local.x << ", " << local.y;
			}
		}
	}
	EXPECT_GT(onTheBack, 20);
}

// A chair whose use pose seats a creature names the part he sits on.
TEST_F(FigureDrawingTest, ASeatWithNoPartToSitOnIsRefused) {
	const auto refused = [] {
		return std::ranges::any_of(assets::AssetRegistry::Get().getValidationReport().issues, [](const assets::ValidationIssue& issue) {
			return issue.defName == "Chair" && issue.message.find("so it needs on, the part he sits on") != std::string::npos;
		});
	};
	EXPECT_FALSE(refused());
	rewrite("Chair/Chair.xml", " on=\"seat\"", "");
	EXPECT_TRUE(refused());
}

// An armful (4.11) is drawn by its carrier: the under run of his mesh, the pile's sprites, the over run, at one depth
// key in that order. The mesh is cut for it the frame he picks it up and whole again the frame he puts it down, and a
// click on the pile is a click on him.
TEST_F(FigureDrawingTest, AnArmfulIsDrawnBetweenTheTwoRunsOfItsCarriersMesh) {
	frame();
	ASSERT_EQ(render.getRenderData().size(), 1U);
	world.addComponent<ecs::Inventory>(colonist, ecs::Inventory{});
	const auto armful = [&](uint32_t quantity) {
		auto* inventory = world.getComponent<ecs::Inventory>(colonist);
		inventory->leftHand = ecs::ItemStack{"Wood", quantity};
		inventory->rightHand = ecs::ItemStack{"Wood", quantity};
	};
	armful(1);
	draw();
	EXPECT_EQ(render.figureCounters().meshesBehind, 0U) << "built the frame he picked it up";
	const auto& carrying = render.getRenderData();
	ASSERT_EQ(carrying.size(), 3U);
	EXPECT_EQ(carrying[0].figureSlice, assets::EntitySprite::kUnderCarried);
	EXPECT_EQ(carrying[1].figureMesh, nullptr);
	EXPECT_EQ(carrying[1].templateId, assets::AssetRegistry::Get().templateId("Wood", {}));
	EXPECT_EQ(carrying[2].figureSlice, assets::EntitySprite::kOverCarried);
	EXPECT_EQ(carrying[0].figureMesh, carrying[2].figureMesh);
	EXPECT_EQ(carrying[1].anchorY, carrying[0].anchorY);
	EXPECT_EQ(carrying[2].anchorY, carrying[0].anchorY);
	const glm::vec2					pile = carrying[1].position;
	EXPECT_TRUE(render.figureDrawing().covers(colonist, kLanding + pile)) << "the pile is him to a click";

	world.getComponent<ecs::Inventory>(colonist)->leftHand.reset();
	draw();
	ASSERT_EQ(render.getRenderData().size(), 1U) << "one hand is not an armful";
	EXPECT_EQ(render.getRenderData()[0].figureSlice, assets::EntitySprite::kWholeFigure);
	EXPECT_EQ(render.figureCounters().meshesBehind, 0U) << "whole again the frame he put it down";

	armful(1);
	draw();
	ASSERT_EQ(render.getRenderData().size(), 3U);

	// Out of view nothing of it is read or drawn.
	render.setVisibleGround({500.0F, 500.0F}, {520.0F, 520.0F});
	draw();
	for (const assets::EntitySprite& record : render.getRenderData()) {
		EXPECT_NE(record.figureMesh, nullptr);
	}
}

// A parts item in his arms with no crate is carried at the size of its view, which a view config change draws again under
// the same template.
TEST_F(FigureDrawingTest, WhatHeCarriesFollowsTheViewConfig) {
	world.addComponent<ecs::Inventory>(colonist, ecs::Inventory{});
	world.getComponent<ecs::Inventory>(colonist)->leftHand = ecs::ItemStack{"Workbench", 1};
	world.getComponent<ecs::Inventory>(colonist)->rightHand = ecs::ItemStack{"Workbench", 1};
	const auto carriedAt = [&] {
		static_cast<void>(settled());
		const std::vector<assets::EntitySprite>& records = render.getRenderData();
		EXPECT_EQ(records.size(), 3U);
		return records.size() == 3U ? records[1].position : glm::vec2{0.0F};
	};
	static_cast<void>(carriedAt());

	assets::ViewConfig steeper = assets::GameViewConfig::Get().config();
	steeper.heightRatio = 0.7F;
	assets::GameViewConfig::Get().run(steeper);
	assets::AssetRegistry::Get().followViewConfig();
	const glm::vec2 followed = carriedAt();

	rewrite("Workbench/Workbench.xml", "<AssetDefinitions>", "<AssetDefinitions> ");
	const glm::vec2 anew = carriedAt();
	EXPECT_NEAR(followed.x, anew.x, 1e-5F) << "as a registry loaded under that config has it";
	EXPECT_NEAR(followed.y, anew.y, 1e-5F);
}

// Packaged furniture (4.11) is drawn by its carrier as the item on its crate, both parts items at his own turn step:
// their strips between the two runs of his mesh at his key, the deck first and something of the crate after the item,
// each with a layout asked for that frame. A click on the item is a click on him, a mesh cut for another thing is not
// what a new thing is drawn through, and another item in the crate is another drawing.
TEST_F(FigureDrawingTest, ACratedItemTurnsWithItsCarrierBetweenTheTwoRunsOfHisMesh) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	world.addComponent<ecs::Inventory>(colonist, ecs::Inventory{});
	auto* inventory = world.getComponent<ecs::Inventory>(colonist);
	inventory->leftHand = ecs::ItemStack{"Wood", 1};
	inventory->rightHand = ecs::ItemStack{"Wood", 1};
	frame();
	ASSERT_EQ(render.getRenderData().size(), 3U);
	const assets::FigureMesh* forWood = render.getRenderData()[0].figureMesh;

	inventory->leftHand.reset();
	inventory->rightHand.reset();
	const ecs::EntityID chair = lifted("Chair");
	inventory->carryingPackagedEntity = chair;
	const worldview::CratedItem crated = worldview::cratedItem("Chair");
	ASSERT_NE(crated.itemTemplate, 0U);
	const auto facing = [&](float turnRadians) {
		world.getComponent<ecs::Rotation>(colonist)->radians = turnRadians + kPi / 2.0F;
		static_cast<void>(settled(1.0F)); // more than any turn takes
	};
	// The records between the two runs: the deck first, the item, and something of the crate after it.
	const auto checkCrated = [&](const worldview::CratedItem& on, uint32_t turnQuanta) {
		const auto& records = render.getRenderData();
		ASSERT_GE(records.size(), 5U);
		EXPECT_EQ(records.front().figureSlice, assets::EntitySprite::kUnderCarried);
		EXPECT_EQ(records.back().figureSlice, assets::EntitySprite::kOverCarried);
		EXPECT_EQ(records.front().figureMesh, records.back().figureMesh);
		const assets::ItemLayout* crateLayout = registry.stripLayout(on.crateTemplate, turnQuanta);
		const assets::ItemLayout* itemLayout = registry.stripLayout(on.itemTemplate, turnQuanta);
		ASSERT_TRUE(crateLayout != nullptr && itemLayout != nullptr);
		ASSERT_EQ(records.size(), 2 + crateLayout->layout.strips.size() + itemLayout->layout.strips.size());
		size_t ofItem = 0;
		size_t lastItem = 0;
		for (size_t index = 1; index + 1 < records.size(); ++index) {
			const assets::EntitySprite& record = records[index];
			EXPECT_EQ(record.figureMesh, nullptr);
			EXPECT_EQ(record.anchorY, records.front().anchorY) << "at his key";
			EXPECT_EQ(record.layoutGeneration, registry.generation());
			if (record.templateId == on.itemTemplate) {
				EXPECT_EQ(record.itemLayout, itemLayout);
				++ofItem;
				lastItem = index;
			} else {
				EXPECT_EQ(record.templateId, on.crateTemplate);
				EXPECT_EQ(record.itemLayout, crateLayout);
			}
		}
		EXPECT_EQ(ofItem, itemLayout->layout.strips.size()) << "the whole item is drawn on it";
		EXPECT_EQ(records[1].templateId, on.crateTemplate);
		EXPECT_TRUE(crateLayout->layout.strips[records[1].strip].flat) << "the deck is under everything";
		EXPECT_LT(lastItem + 2, records.size()) << "something of the crate is drawn over the item";
	};
	facing(0.0F);
	EXPECT_EQ(render.figureCounters().meshesBehind, 0U);
	EXPECT_NE(render.getRenderData().front().figureMesh, forWood) << "a mesh cut for the wood has no place for a crate";
	checkCrated(crated, 0);
	{
		const glm::vec2 stands = render.getRenderData()[1].position;
		EXPECT_TRUE(render.figureDrawing().covers(colonist, kLanding + stands)) << "the thing on the crate is him to a click";
		EXPECT_FALSE(render.figureDrawing().covers(colonist, kLanding + stands + glm::vec2{1.5F, -0.1F}));
	}

	// At 8 headings it is the layouts at that heading, once his mesh at that heading is built.
	for (int heading = 0; heading < 8; ++heading) {
		SCOPED_TRACE(heading);
		const float turn = static_cast<float>(heading) * kPi / 4.0F;
		facing(turn);
		checkCrated(crated, assets::turnQuantaFromRadians(turn));
	}
	// Through a whole turn it turns only when he does: its turns are his mesh's, and no finer.
	const assets::FigureMesh* mesh = nullptr;
	const assets::ItemLayout*		layout = nullptr;
	int								turns = 0;
	for (int degree = 0; degree < 360; ++degree) {
		facing(static_cast<float>(degree) * kPi / 180.0F);
		const auto& records = render.getRenderData();
		ASSERT_GE(records.size(), 3U) << degree;
		if (records[0].figureMesh == mesh) {
			EXPECT_EQ(records[1].itemLayout, layout) << degree;
		} else {
			++turns;
		}
		mesh = records[0].figureMesh;
		layout = records[1].itemLayout;
	}
	EXPECT_GE(turns, 8);
	EXPECT_LE(turns, 64);

	// Walking a curve he comes back through headings he has just left, and no layout is worked out again: the ones in
	// recent use are kept.
	const auto quarterTurnAndBack = [&] {
		for (int degree = 0; degree <= 90; ++degree) {
			facing(static_cast<float>(degree) * kPi / 180.0F);
		}
		for (int degree = 90; degree >= 0; --degree) {
			facing(static_cast<float>(degree) * kPi / 180.0F);
		}
	};
	quarterTurnAndBack();
	const uint64_t made = registry.stripLayoutsMade();
	for (int again = 0; again < 3; ++again) {
		quarterTurnAndBack();
	}
	EXPECT_EQ(registry.stripLayoutsMade(), made);

	// Another item in the crate is another drawing, the frame what he carries changes.
	const worldview::CratedItem bed = worldview::cratedItem("StrawBed");
	ASSERT_NE(bed.itemTemplate, 0U);
	ASSERT_NE(bed.itemTemplate, crated.itemTemplate);
	inventory->carryingPackagedEntity = lifted("StrawBed");
	facing(0.0F);
	checkCrated(bed, 0);
}

// Lifted, carried off, set down, lifted again, and installed, a thing is drawn once at every time shown, on the ground, in
// his arms, or where it is set up, whether the picture shows the newest update or runs behind it.
TEST_F(FigureDrawingTest, ACarriedThingIsDrawnOnceAtEveryTimeShown) {
	enum class Drawn { WhereItLay, InHisArms, WhereSetDown, Installed };
	assets::AssetRegistry&		registry = assets::AssetRegistry::Get();
	const worldview::CratedItem crated = worldview::cratedItem("Chair");
	const uint32_t				installedTemplate = registry.templateId("Chair", {});
	const glm::vec2				lay{4.0F, 0.0F};
	const glm::vec2				setDown{0.0F, 4.0F};
	const glm::vec2				target{-4.0F, 0.0F};
	constexpr double			kTickSeconds = 0.05;
	world.addComponent<ecs::Inventory>(colonist, ecs::Inventory{});
	auto& inventory = *world.getComponent<ecs::Inventory>(colonist);

	for (const double ticksBehind : {0.0, 0.5, 2.5, 9.5}) {
		SCOPED_TRACE(ticksBehind);
		movers = {};
		const ecs::EntityID chair = world.createEntity();
		ecs::setPosition(world, chair, kLanding + lay);
		world.addComponent<ecs::Rotation>(chair, ecs::Rotation{});
		world.addComponent<ecs::Appearance>(chair, ecs::Appearance{"Chair", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world.addComponent<ecs::Packaged>(chair, ecs::Packaged{});

		std::vector<Drawn> recorded;
		const auto		   tick = [&](Drawn now) {
			movers.record(world, kTickSeconds);
			recorded.push_back(now);
			movers.showAt(movers.latest() - ticksBehind * kTickSeconds);
			render.collect(world, movers);
			const auto newest = static_cast<int>(recorded.size()) - 1;
			const auto shown = static_cast<std::size_t>(std::max(0, newest - static_cast<int>(std::ceil(ticksBehind))));
			const Drawn expected = recorded[shown];

			std::vector<glm::vec2> items;
			std::size_t			   crates = 0;
			for (const assets::EntitySprite& record : render.getRenderData()) {
				if (record.itemLayout == nullptr || record.strip != 0) {
					continue;
				}
				if (record.templateId == crated.itemTemplate || record.templateId == installedTemplate) {
					items.push_back(record.position);
				} else if (record.templateId == crated.crateTemplate) {
					++crates;
				}
			}
			ASSERT_EQ(items.size(), 1U) << "update " << newest;
			EXPECT_EQ(crates, expected == Drawn::Installed ? 0U : 1U) << "update " << newest;
			const std::array places{lay, glm::vec2{0.0F, 0.0F}, setDown, target};
			EXPECT_LT(glm::distance(items.front(), places[static_cast<std::size_t>(expected)]), 1.5F) << "update " << newest;
		};
		const auto ticks = [&](Drawn now) {
			for (int count = 0; count < 12; ++count) {
				tick(now);
			}
		};
		ticks(Drawn::WhereItLay);
		worldview::test::lift(world, colonist, chair);
		ticks(Drawn::InHisArms);
		ecs::setDownPackage(world, inventory, kLanding + setDown, {});
		ticks(Drawn::WhereSetDown);
		worldview::test::lift(world, colonist, chair);
		ticks(Drawn::InHisArms);
		inventory.carryingPackagedEntity.reset();
		ecs::install(world, chair, kLanding + target, std::nullopt);
		ticks(Drawn::Installed);
		world.destroyEntity(chair);
	}
}
