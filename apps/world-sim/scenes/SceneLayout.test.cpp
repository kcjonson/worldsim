// The main screens laid out at the window sizes and interface sizes the players have, linted clean, with a scrollbar
// only on what is meant to scroll. The splash and the loading scene aren't here: their updates bake the ground tiles
// and load the planet, which need the GPU and the quickstart planet; the view they show a failed load in is here on
// its own. The game scene needs both too, so its HUD and
// dialogs are the game's GameUI over a small world of their own.

#include "GameStartConfig.h"
#include <construction/ConstructionPoints.test.h>
#include <construction/DrawnAreas.h>
#include "NewGameSetup.h"
#include "SceneTesting.test.h"
#include "UserSettings.h"
#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/ui/GameUI.h"
#include "scenes/game/ui/adapters/WornByChoice.h"
#include "scenes/game/ui/dialogs/work/WorkRowNumbers.h"
#include "scenes/game/world/WorldPointer.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/placement/PlacementSystem.h"
#include "scenes/game/world/selection/LiveSelection.h"
#include "scenes/game/world/selection/SelectionTypes.h"
#include "scenes/landing/LandingSiteDetailsPanel.h"
#include "scenes/shared/LoadFailureView.h"
#include "scenes/shared/SalalUi.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/ViewConfig.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/ConstructionRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/TraitRegistry.h>
#include <ecs/ChunkHolding.h>
#include <ecs/ColliderEntityIndex.h>
#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/Goods.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/ThoughtTesting.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/WorkPriorities.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/ChainWiring.test.h>
#include <ecs/systems/CraftingGoalSystem.h>
#include <ecs/systems/MoodSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/WorkHistorySystem.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <nlohmann/json.hpp>
#include <outfits/ChooseClothes.h>
#include <outfits/ClothingConditions.h>
#include <outfits/ColonyOutfits.h>
#include <test-support/TempFolder.h>
#include <theme/Theme.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/DropdownButton.h>
#include <sitka/components/RadioGroup.h>
#include <sitka/components/Select.h>
#include <sitka/components/TabBar.h>
#include <sitka/components/TextInput.h>
#include <sitka/components/Toast.h>
#include <sitka/components/Toggle.h>
#include <sitka/shapes/Text.h>
#include <cedar/utils/ResourcePath.h>
#include <world/camera/WorldCamera.h>
#include <world/globe/MadeUpGround.h>
#include <world/rendering/DrawnFrame.test.h>
#include <world/rendering/WallView.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>
#include <ecs/TestPlanetClock.test.h>

namespace world_sim::testing {

	namespace {

		constexpr const char* kHudScene = "hud";
		// A quarter second at 60 Hz: past the task models' 0.2 s refresh.
		constexpr int kModelFillFrames = 15;
		// Edges closer than this count as touching, as in the lint.
		constexpr float kOverlapTolerance = 0.5F;

		// What GameScene shows over the world, fed as GameScene feeds it, over a world of one colonist, a crafting
		// spot, a storage container and a few structures being torn down. The colonist works on one, carries some gear and
		// remembers what's around, so the dossier's tabs have rows. `open` opens something on it once it's built.
		// The colonist's thoughts, written here so the layout doesn't hang on the shipped thought ids.
		constexpr std::string_view kHudThoughts = R"(
  <thought id="slept_on_ground" label="Slept on the ground" importance="normal">
    <feeling is="miserable" mood="-10" hours="24"/>
    <line>My back hates me now.</line>
  </thought>
  <thought id="bottled_up" label="Bottled up" importance="normal" stacks="true">
    <feeling is="resigned" mood="-2" hours="24"/>
  </thought>
  <thought id="very_hungry" label="Very hungry" importance="normal">
    <feeling is="annoyed"/>
  </thought>
  <thought id="saw_something_new" label="Saw something new" importance="major">
    <feeling is="delighted"/>
  </thought>
)";

		class HudScene final : public app::Scene {
		  public:
			static constexpr int   kToolViewportWidth = 1920;
			static constexpr int   kToolViewportHeight = 1080;
			static constexpr float kToolPixelsPerMeter = 8.0F; // the drawing tools' own scale
			struct Entities {
				ecs::EntityID colonist{0};
				ecs::EntityID newcomer{0}; // empty-handed, remembering nothing: a shorter dossier
				ecs::EntityID station{0};
				ecs::EntityID storageContainer{0};
			};
			using Open = std::function<void(HudScene&)>;

			// `wireBarCallbacks` gives the gameplay bar's tools something to call; left off, nothing is behind them.
			explicit HudScene(Open open, bool wireBarCallbacks = false)
				: open(std::move(open)),
				  wireBarCallbacks(wireBarCallbacks) {}

			[[nodiscard]] const char* name() const override { return kHudScene; }

			[[nodiscard]] GameUI&				  hud() { return *gameUI; }
			[[nodiscard]] const Entities&		  entities() const { return spawned; }
			[[nodiscard]] ecs::World&			  ecsWorld() { return world; }
			[[nodiscard]] ecs::ThoughtEventTypeId thoughtType(std::string_view name) const { return thoughtTypes.type(name); }
			[[nodiscard]] DrawingSystem&		  drawing() { return *drawingSystem; }
			[[nodiscard]] fields::FieldStore&	  fields() { return fieldStore; }
			// One more in the colony, who hasn't decided anything.
			ecs::EntityID addColonist(const std::string& name) {
				const ecs::EntityID colonist = world.createEntity();
				ecs::setPosition(world, colonist, ecs::test::kLanding);
				world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{name});
				ecs::joinColony(world, colonist);
				world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
				world.getSystem<ecs::MoodSystem>().startMood(colonist);
				return colonist;
			}
			// The clock and the work table's samples, a minute at a time; nobody decides or moves.
			void passMinutes(int minutes) {
				for (int minute = 0; minute < minutes; ++minute) {
					world.getSystem<ecs::TimeSystem>().skipTime(ecs::kSimulationSecondsPerGameMinute);
					world.getSystem<ecs::WorkHistorySystem>().update(0.0F);
				}
			}
			// The drawing tool's pointer at a point of the world, in metres.
			void pointToolAt(cedar::Vec2 meters) {
				const auto screen = camera.worldToScreen(ecs::test::pointFromLanding(glm::vec2(meters.x, meters.y)), kToolViewportWidth, kToolViewportHeight, kToolPixelsPerMeter);
				drawingSystem->handleMouseMove(screen.x, screen.y, kToolViewportWidth, kToolViewportHeight, false);
			}
			// What the strip's tool picker asked for, in order.
			[[nodiscard]] const std::vector<assets::DrawingMode>& modePicks() const { return pickedModes; }
			// What the gameplay bar's menus, the selection panel's demolish buttons and a double click on a colonist's card called, in order.
			std::vector<std::string> calls;
			// What the panel shows; the colonist when unset.
			std::optional<Selection> selection;
			/// The rows a field's handle is turning.
			std::optional<FieldRowTurn> fieldRowTurn;

			void onEnter(app::App& /*app*/) override {
				theme::apply(ui());
				GameUI::Args args{
					.root = root(),
					.traits = traits,
					.entries = ecs::testing::shippedEntries(),
					.onColonistSelected = [this](ecs::EntityID colonist) { selection = ColonistSelection{.entityId = colonist}; },
					.onSelected = [this](const Selection& selected) { selection = selected; },
					.onColonistFollowed = [this](ecs::EntityID colonist) { calls.push_back("follow " + std::to_string(colonist)); },
					.onOpenStorageConfig = [this](ecs::EntityID /*container*/, const std::string& /*defName*/) { calls.emplace_back("configure"); },
					.onDemolishFoundation = [this] { calls.emplace_back("demolish foundation"); },
					.onDemolishBuilding = [this] { calls.emplace_back("demolish building"); },
					.onDoorSetting =
						[this](construction::OpeningId door, construction::DoorSetting setting) {
							calls.push_back(std::format("door {} {}", door, static_cast<int>(setting)));
							drawingSystem->world().setDoorSetting(door, setting);
						},
					.onCropChosen =
						[this](fields::FieldId field, std::uint32_t crop) { EXPECT_EQ(fieldStore.setCrop(field, crop), ""); },
					.onTurnFieldRows = [this](fields::FieldId field) { calls.push_back("turn rows " + std::to_string(field)); },
					.onFieldRenamed =
						[this](fields::FieldId field, const std::string& name) { EXPECT_EQ(fieldStore.rename(field, name), ""); },
					.onRemoveField =
						[this](fields::FieldId field) {
							selection.reset();
							EXPECT_EQ(fieldStore.remove(field), "");
						},
					.onOwnerChosen = [this](ecs::EntityID item, ecs::EntityID colonist) { ecs::setOwner(world, item, colonist); },
					.onWearerChosen =
						[this](ecs::EntityID item, ecs::EntityID colonist) { chooseWearer(world, assets::AssetRegistry::Get(), item, colonist); },
					.onDrawingModeSelected =
						[this](assets::DrawingMode mode) {
							pickedModes.push_back(mode);
							drawingSystem->pickMode(mode);
						},
					.onBrushShapeSelected = [this](geometry::BrushShape shape) { drawingSystem->pickBrushShape(shape); },
					.onBrushStepped = [this](bool larger) { drawingSystem->stepBrush(larger); },
					.onOpeningThicknessSelected = [this](const std::string& name) { drawingSystem->setActiveOpeningThickness(name); },
					.onKeyGuideOpened = [this] { drawingSystem->toggleKeyGuide(); },
				};
				if (wireBarCallbacks) {
					args.onStructureSelected = [this](const std::string& structure) { calls.push_back("build " + structure); };
					args.onOrderSelected = [this](const std::string& kind) { calls.push_back("order " + kind); };
					args.onProductionSelected = [this](const std::string& defName) { calls.push_back("place " + defName); };
					args.onRoomsToggle = [] {};
					// GameScene's stepWallLook and setWallLook: the scene holds the view, steps it with the step the game
					// uses, and names it on the bar's button.
					args.onWallViewStep = [this] {
						wallLook = worldview::nextWallLook(wallLook);
						gameUI->setWallLook(wallLook);
					};
				}
				gameUI = std::make_unique<GameUI>(args);
				camera.setCenter(ecs::test::kLanding);
				drawingSystem =
					std::make_unique<DrawingSystem>(DrawingSystem::Args{.world = &world, .camera = &camera, .navigation = nullptr});
				areas.emplace(drawingSystem->world(), fieldStore);
				drawingSystem->setFields(fieldStore, *areas);
				gameUI->showCatalogue(
					assets::RecipeRegistry::Get(), assets::ConstructionRegistry::Get(), drawingSystem->foundations().material()
				);
				gameUI->showOrders(
					{{.id = "chop", .label = "Chop"},
					 {.id = "harvest", .label = "Harvest"},
					 {.id = "mine", .label = "Mine"},
					 {.id = "hunt", .label = "Hunt", .on = assets::CapabilityType::Huntable}}
				);
				gameUI->setMinimapContext(ecs::test::fromLanding(0.0, 0.0), 45.0, 10.0, 8.0F);

				ecs::setUpColonyOutfits(world, clothingConditions);
				world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
				world.registerSystem<ecs::MoodSystem>(assets::MoodConfig::Get());
				world.registerSystem<ecs::WorkHistorySystem>().setEntries(&ecs::testing::shippedEntries());
				for (const std::string& error : thoughtTypes.errors) {
					ADD_FAILURE() << error;
				}
				world.registerSystem<ecs::ThoughtSystem>(thoughtTypes.types);
				// The dossier's needs tab asks the decision which needs the colonist acts on.
				world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
				spawnColonist();
				placement = std::make_unique<PlacementSystem>(PlacementSystem::Args{
					.world = &world,
					.camera = &camera,
				});
				spawned.station = placement->spawnEntity("CraftingArea", ecs::test::pointFromLanding({4.0F, 0.0F}), 0);
				spawned.storageContainer = placement->spawnEntity("StorageBox", ecs::test::pointFromLanding({-4.0F, 0.0F}), 0);

				if (open) {
					open(*this);
				}
			}

			void update(const app::FrameContext& frame) override {
				worldview::test::showNow(world, movers, frame.dt);
				gameUI->setConstructionStatus(drawingSystem->status());
				gameUI->setKeyGuide(drawingSystem->activeTool(), drawingSystem->areaUse(), false, drawingSettings, drawingSystem->keyGuideCollapsed());
				gameUI->update(
					static_cast<float>(frame.dt),
					camera,
					ground.keeper(),
					world,
					movers,
					assets::AssetRegistry::Get(),
					assets::RecipeRegistry::Get(),
					selection.value_or(ColonistSelection{.entityId = spawned.colonist}),
					&drawingSystem->world(),
					nullptr,
					&fieldStore,
					fieldRowTurn
				);
			}

			void render(float /*alpha*/) override {}

			void onExit() override {
				gameUI.reset();
				ecs::GoalTaskRegistry::Get().clear();
			}

			// The Drawing Settings the key guide reads, as GameScene reads the player's.
			DrawingSettings drawingSettings{.showKeyGuide = true};

		  private:
			void spawnColonist() {
				const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				spawned.colonist = world.createEntity();
				ecs::setPosition(world, spawned.colonist, ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}));
				world.addComponent<ecs::Colonist>(spawned.colonist, ecs::Colonist{"Ada Lovelace"});
				ecs::joinColony(world, spawned.colonist);
				world.addComponent<ecs::AgentRadius>(spawned.colonist, ecs::AgentRadius{});
				world.addComponent<ecs::NeedsComponent>(spawned.colonist, ecs::testing::shippedNeeds());
				world.getSystem<ecs::MoodSystem>().startMood(spawned.colonist);

				ecs::Inventory inventory = ecs::Inventory::createForColonist();
				inventory.leftHand = stackOf(world, "AxePrimitive");
				for (const char* item : {"Berry", "Stick", "SmallStone", "PlantFiber", "Wood"}) {
					addItem(inventory, item, 3);
				}
				world.addComponent<ecs::Inventory>(spawned.colonist, std::move(inventory));

				ecs::Memory memory{.owner = spawned.colonist};
				for (int index = 0; index < 12; ++index) {
					const char*	   defName = index % 2 == 0 ? "Flora_BerryBush" : "Flora_TreeOak";
					const uint32_t defNameId = registry.getDefNameId(defName);
					memory.rememberWorldEntity(ecs::test::pointFromLanding(glm::vec2{static_cast<float>(index) * 3.0F, 6.0F}), defNameId, registry.getCapabilityMask(defNameId));
				}
				world.addComponent<ecs::Memory>(spawned.colonist, std::move(memory));

				// Structures part torn down, each a Deconstruct goal with work left; the colonist works on the first, on the
				// shipped deconstruct chain, as the decision starts it.
				ecs::EntityID worked{0};
				uint64_t	  workedGoal = 0;
				for (int index = 0; index < 8; ++index) {
					const ecs::EntityID		structure = world.createEntity();
					ecs::StructureBlueprint blueprint;
					blueprint.workTotal = 100.0F;
					blueprint.workDone = 25.0F;
					world.addComponent<ecs::StructureBlueprint>(structure, blueprint);
					ecs::GoalTask goal;
					goal.type = ecs::GoalType::Deconstruct;
					goal.owner = ecs::GoalOwner::ConstructionGoalSystem;
					goal.destinationEntity = structure;
					goal.destinationPosition = ecs::test::pointFromLanding(glm::vec2{static_cast<float>(index) * 5.0F, -8.0F});
					const uint64_t goalId = ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
					if (index == 0) {
						worked = structure;
						workedGoal = goalId;
					}
				}
				world.addComponent<ecs::Task>(spawned.colonist, ecs::Task{});
				world.addComponent<ecs::Action>(spawned.colonist, ecs::Action{});
				world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions());
				chains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
				);
				for (const std::string& error : chains.errors) {
					ADD_FAILURE() << error;
				}
				ecs::testing::wireChains(world, ecs::testing::shippedEntries(), chains);
				ecs::ChainTarget tornDown;
				tornDown.identity = ecs::EntityKey{worked};
				tornDown.position = ecs::test::pointFromLanding(glm::vec2{0.0F, -8.0F});
				tornDown.goal = tornDown.position;
				EXPECT_EQ(
					ecs::testing::startChainAt(
						world, ecs::testing::shippedEntries(), spawned.colonist, "deconstruct", 0,
						{.destination = tornDown,
						 .goal = {.goalId = workedGoal},
						 .entryKind = ecs::ChainEntryKind::Work,
						 .work = ecs::testing::shippedEntries().findWork("deconstruct")}
					),
					ecs::ChainRun::Running
				);

				// A few low needs, each a row of the mood breakdown.
				ecs::NeedsComponent& needs = *world.getComponent<ecs::NeedsComponent>(spawned.colonist);
				needs.get("hunger").value = 20.0F;
				needs.get("thirst").value = 45.0F;
				needs.get("hygiene").value = 10.0F;
				needs.get("recreation").value = 60.0F;

				// A held thought, a stack of two, and one with no mood effect, summed into the mood as a tick does.
				auto& thoughtSystem = world.getSystem<ecs::ThoughtSystem>();
				for (const char* type : {"slept_on_ground", "bottled_up", "bottled_up", "very_hungry"}) {
					thoughtSystem.create({.colonist = spawned.colonist, .eventType = thoughtTypes.type(type)});
				}
				world.getSystem<ecs::MoodSystem>().update(0.0F);

				spawned.newcomer = world.createEntity();
				ecs::setPosition(world, spawned.newcomer, ecs::test::pointFromLanding(glm::vec2{2.0F, 0.0F}));
				world.addComponent<ecs::Colonist>(spawned.newcomer, ecs::Colonist{"Grace Hopper"});
				ecs::joinColony(world, spawned.newcomer);
				world.addComponent<ecs::AgentRadius>(spawned.newcomer, ecs::AgentRadius{});
				world.addComponent<ecs::NeedsComponent>(spawned.newcomer, ecs::testing::shippedNeeds());
				world.getSystem<ecs::MoodSystem>().startMood(spawned.newcomer);
				world.addComponent<ecs::Inventory>(spawned.newcomer, ecs::Inventory::createForColonist());
			}

			Open							 open;
			bool							 wireBarCallbacks;
			assets::TraitRegistry			 traits; // none: these colonists have no Traits
			ecs::testing::TestThoughtTypes	 thoughtTypes{kHudThoughts};
			ecs::testing::WiredChains		 chains; // outlives the world whose decision and actions read it
			const outfits::ClothingConditions clothingConditions =
				outfits::loadClothingConditions(
					ecs::testing::repoConfig() / "outfits" / "conditions", ecs::testing::shippedVocabulary(), {}
				).conditions; // the world's outfits read them
			ecs::World						 world;
			const world_sim::DevLanding		 landing{ecs::test::kLanding};
			worldview::DrawnMovers			 movers;
			world::WorldCamera				 camera;
			world::globe::test_support::MadeUpGround ground{world::WorldGrid::active().planet()};
			Entities						 spawned;
			worldview::WallLook				 wallLook = worldview::WallLook::ShortWalls;
			std::unique_ptr<GameUI>			 gameUI;
			fields::FieldStore				 fieldStore{fields::test::kRules};
			std::optional<construction::DrawnAreas> areas;
			std::unique_ptr<DrawingSystem>	 drawingSystem;
			std::unique_ptr<PlacementSystem> placement;
			std::vector<assets::DrawingMode> pickedModes;
		};

		constexpr const char* kFailureScene = "load_failure";
		constexpr std::size_t kFailureMessageCount = 12;

		// The view the splash and the loading scene show a failed load in, centred as they centre it, over more
		// messages than it shows, each long enough to wrap.
		class FailureScene final : public app::Scene {
		  public:
			[[nodiscard]] const char* name() const override { return kFailureScene; }
			void					  render(float /*alpha*/) override {}

			void onEnter(app::App& /*app*/) override {
				theme::apply(ui());
				std::vector<std::string> messages;
				for (std::size_t index = 0; index < kFailureMessageCount; ++index) {
					messages.push_back(
						std::format(
							"[behaviors] human/eating-{}.xml: <need id=\"hunger\"> seek must be a number, got "
							"\"abc\"; every level of a need is a number between 0 and 100, and a file with any error loads "
							"nothing, so each need it gave is missing too and named by the check that every need is given",
							index
						)
					);
				}
				root()
					.addChild<sitka::Component>({
						.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
						.layout =
							{.display = sitka::Display::Flex,
							 .flexDirection = sitka::FlexDirection::Column,
							 .alignItems = sitka::AlignItems::Center,
							 .justifyContent = sitka::JustifyContent::Center},
					})
					.addChild<LoadFailureView>(
						{.id = "load_failure", .messages = std::move(messages), .instruction = "Press Esc to return to the menu"}
					);
			}
		};

		constexpr const char* kLandingScene = "landing_details_panel";

		// The world creator's landing pane on its own: the scene shows it over a made world, which needs worldgen's run.
		class LandingDetailsScene final : public app::Scene {
		  public:
			[[nodiscard]] const char* name() const override { return kLandingScene; }
			void					  render(float /*alpha*/) override {}

			void onEnter(app::App& /*app*/) override {
				theme::apply(ui());
				panel.mount(
					root().addChild<sitka::Component>({
						.size = {320.0F, sitka::percent(100.0F)},
						.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column},
					}),
					ui().getTheme()
				);
				panel.show({
					.coords = "14.7 N  79.2 W",
					.biomeName = "Temperate Deciduous Forest",
					.tempRange = "9 to 22 C",
					.rainfall = "620 mm/yr",
					.difficulty = 2,
					.recommended = true,
					.verdict = "Fresh water at the landing",
				});
			}

		  private:
			LandingSiteDetailsPanel panel;
		};

		// The shipped construction config with `addition` put into materials.xml before its first `anchor`, loaded while
		// this lives.
		struct ShippedConstructionWith {
			std::filesystem::path	 folder = test_support::repoRoot() / "assets" / "config" / "construction";
			test_support::TempFolder temporary{"hud-construction-config"};
			bool					 loaded = false;

			ShippedConstructionWith(std::string_view anchor, std::string_view addition) {
				std::ifstream	  shipped(folder / "materials.xml");
				std::string		  materials((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
				const std::size_t before = materials.find(anchor);
				if (before == std::string::npos) {
					return;
				}
				materials.insert(before, addition);
				std::ofstream(temporary.path() / "materials.xml") << materials;
				assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
				registry.clear();
				loaded = registry.loadMaterials((temporary.path() / "materials.xml").string()) &&
						 registry.loadConstraints((folder / "constraints.xml").string()) &&
						 registry.loadSnapping((folder / "snapping.xml").string());
				registry.loadRendering((folder / "rendering.xml").string());
			}

			~ShippedConstructionWith() {
				assets::ConstructionRegistry::Get().clear();
				assets::ConstructionRegistry::Get().load(folder.string());
			}

			ShippedConstructionWith(const ShippedConstructionWith&) = delete;
			ShippedConstructionWith& operator=(const ShippedConstructionWith&) = delete;
		};

		class SceneLayout : public SceneTest {
		  protected:
			void SetUp() override {
				SceneTest::SetUp();
				// The menu's backdrop and Quick Start read the shipped planet; here, as on CI, there is none.
				ASSERT_FALSE(cedar::findResource(kQuickstartPlanetResource).has_value());
				NewGameSetup::Reset();
			}

			void TearDown() override {
				SceneTest::TearDown();
				ecs::GoalTaskRegistry::Get().clear();
				// A preset or a pick in the strip writes the Drawing Settings' foundation tool, and a save its outcome.
				UserSettings::Get() = playerSettings;
			}

			UserSettings playerSettings = UserSettings::Get();

			// The HUD over its world, the station and the storage container spawned, run long enough for its 5 Hz models to fill.
			HudScene& openHud(HudScene::Open open = {}, bool wireBarCallbacks = false) {
				app->scenes().add(kHudScene, [open, wireBarCallbacks] { return std::make_unique<HudScene>(open, wireBarCallbacks); });
				go(kHudScene);
				for (int tick = 0; tick < kModelFillFrames; ++tick) {
					frame();
				}
				auto* scene = static_cast<HudScene*>(app->scenes().top());
				EXPECT_NE(scene->entities().station, ecs::EntityID{0});
				EXPECT_NE(scene->entities().storageContainer, ecs::EntityID{0});
				return *scene;
			}

			// The panel of the open dialog `id`.
			[[nodiscard]] sitka::Ref<sitka::Rectangle> dialogPanel(std::string_view id) const {
				const auto* dialog = static_cast<const sitka::Dialog*>(shown(id));
				return dialog != nullptr ? dialog->panel() : sitka::Ref<sitka::Rectangle>{};
			}
			[[nodiscard]] sitka::Ref<sitka::Rectangle> dossierPanel() const { return dialogPanel("colonist_dossier"); }

			// The part of a dialog's column its content leaves empty; under 0, the column scrolls by that much.
			[[nodiscard]] float emptyUnder(const sitka::Component& column) const {
				float bottom = 0.0F;
				for (const sitka::Component* child : childrenOf(column)) {
					if (child->isVisible()) {
						bottom = std::max(bottom, child->getBounds().y + child->getBounds().height);
					}
				}
				return column.getSize().y - bottom;
			}
			[[nodiscard]] float emptyUnder(std::string_view columnId) const {
				const sitka::Component* column = shown(columnId);
				EXPECT_NE(column, nullptr) << columnId;
				return column != nullptr ? emptyUnder(*column) : 0.0F;
			}

			// The key guide as it shows: its panel, or its chip while collapsed.
			[[nodiscard]] const sitka::Component* keyGuideShown() const {
				const sitka::Component* panel = shown("key_guide_panel");
				return panel != nullptr ? panel : shown("key_guide_chip");
			}

			// `component`'s children, in order.
			[[nodiscard]] std::vector<const sitka::Component*> childrenOf(const sitka::Component& component) const {
				std::vector<const sitka::Component*> children;
				for (const sitka::ComponentId id : component.getChildren()) {
					children.push_back(app->scenes().top()->ui().find(id));
				}
				return children;
			}

			// A click at `place`, in ui px.
			void clickAt(cedar::Vec2 place) {
				using Type = sitka::InputEvent::Type;
				for (const Type type : {Type::PointerMove, Type::PointerDown, Type::PointerUp}) {
					platform->push({.type = type, .position = place * app->uiLayoutScale()});
				}
				frame();
				frame();
			}

			// The pointer rests at `place`, in ui px, for long enough for a hover to open.
			void restAt(cedar::Vec2 place) {
				platform->push({.type = sitka::InputEvent::Type::PointerMove, .position = place * app->uiLayoutScale()});
				platform->clock().advance((sitka::kTooltipDelayMs / 1000.0) + 0.1);
				for (int tick = 0; tick < 60; ++tick) {
					frame();
				}
			}

			[[nodiscard]] const sitka::Component* tooltip() const {
				const sitka::Context& context = app->scenes().top()->ui();
				for (const sitka::ComponentId id : context.overlays()) {
					if (const sitka::Component* overlay = context.find(id); std::string_view(overlay->typeName()) == "Tooltip") {
						return overlay;
					}
				}
				return nullptr;
			}

			// The texts under `component`, in order.
			[[nodiscard]] std::vector<const sitka::Text*> textsUnder(const sitka::Component& component) const {
				std::vector<const sitka::Text*> texts;
				for (const sitka::Component* child : childrenOf(component)) {
					if (std::string_view(child->typeName()) == "Text") {
						texts.push_back(static_cast<const sitka::Text*>(child));
					}
					for (const sitka::Text* text : textsUnder(*child)) {
						texts.push_back(text);
					}
				}
				return texts;
			}

			// What the texts shown in the component with this id say, in order.
			[[nodiscard]] std::vector<std::string> shownWords(std::string_view id) const {
				std::vector<std::string>			 texts;
				std::vector<const sitka::Component*> pending{shown(id)};
				while (!pending.empty()) {
					const sitka::Component* component = pending.back();
					pending.pop_back();
					if (component == nullptr || !component->isShown()) {
						continue;
					}
					if (std::string_view(component->typeName()) == "Text") {
						texts.push_back(static_cast<const sitka::Text*>(component)->getText());
					}
					const std::vector<const sitka::Component*> children = childrenOf(*component);
					pending.insert(pending.end(), children.rbegin(), children.rend());
				}
				return texts;
			}

			// What the hover open says; empty with none.
			[[nodiscard]] std::vector<std::string> hoverWords() const {
				std::vector<std::string> words;
				if (const sitka::Component* open = tooltip(); open != nullptr) {
					for (const sitka::Text* text : textsUnder(*open)) {
						words.push_back(text->getText());
					}
				}
				return words;
			}

			// Ada leaves the structure she takes down, and two hours pass with nobody at any of them.
			void stallTheDeconstruction(HudScene& scene) {
				*scene.ecsWorld().getComponent<ecs::Task>(scene.entities().colonist) = ecs::Task{};
				scene.passMinutes(130);
				frame();
				frame();
			}

			// The box of a row's status, or of its idle count.
			[[nodiscard]] cedar::Rect statusBox(std::string_view row) const {
				return childrenOf(*shown("numbers_" + std::string(row))).back()->screenBounds();
			}
			[[nodiscard]] cedar::Rect idleBox(std::string_view row) const {
				const std::vector<const sitka::Component*> columns = childrenOf(*shown("numbers_" + std::string(row)));
				return columns[columns.size() - 2]->screenBounds();
			}

			// Where the key guide meets the HUD round it, at every window size and interface size: it sits over the
			// strip, centred on it, and overlaps nothing.
			[[nodiscard]] std::string keyGuideCrowding() {
				return everywhere([this](const WindowSize& window) {
					(void)app::lintAt(*app, *platform, window.width, window.height);
					std::vector<std::string> found;
					const sitka::Component*	 guide = keyGuideShown();
					if (guide == nullptr) {
						found.emplace_back("no key guide");
						return found;
					}
					const cedar::Rect box = guide->screenBounds();
					if (const sitka::Component* strip = shown("construction_config_strip"); strip != nullptr) {
						const cedar::Rect stripBox = strip->screenBounds();
						if (box.y + box.height > stripBox.y + kOverlapTolerance) {
							found.push_back(
								std::format("{} ends {:g} below the strip's top", guide->getId(), box.y + box.height - stripBox.y)
							);
						}
						const float offCentre = (box.x + (box.width * 0.5F)) - (stripBox.x + (stripBox.width * 0.5F));
						if (std::abs(offCentre) > kOverlapTolerance) {
							found.push_back(std::format("{} is {:g} off the strip's centre", guide->getId(), offCentre));
						}
					} else {
						found.emplace_back("no strip");
					}
					overlaps(
						*guide,
						{"construction_config_strip",
						 "gameplay_bar",
						 "entity_panel",
						 "task_list",
						 "zoom_panel",
						 "colonist_list",
						 "right_stack",
						 "top_bar"},
						found
					);
					return found;
				});
			}

			// The debug readout over the HUD at every window size and interface size: it overlaps none of the HUD's panels and bars.
			[[nodiscard]] std::string debugReadoutCrowding() {
				return everywhere([this](const WindowSize& window) {
					(void)app::lintAt(*app, *platform, window.width, window.height);
					std::vector<std::string> found;
					const sitka::Component*	 readout = shown("debug_overlay");
					if (readout == nullptr) {
						found.emplace_back("no debug readout");
						return found;
					}
					overlaps(
						*readout,
						{"top_bar",
						 "colonist_list",
						 "right_stack",
						 "entity_panel",
						 "task_list",
						 "zoom_panel",
						 "key_guide",
						 "construction_config_strip",
						 "gameplay_bar",
						 "build_menu"},
						found
					);
					return found;
				});
			}

			// What of the drawing tools' strip is under the selected entity's panel or the zoom column, at every window size and
			// interface size.
			[[nodiscard]] std::string configStripCrowding() {
				return everywhere([this](const WindowSize& window) {
					(void)app::lintAt(*app, *platform, window.width, window.height);
					std::vector<std::string> found;
					const sitka::Component*	 strip = shown("construction_config_strip");
					if (strip == nullptr || shown("entity_panel") == nullptr) {
						found.emplace_back("no strip or no entity panel");
						return found;
					}
					for (const sitka::Component* part : childrenOf(*strip)) {
						if (part->isShown()) {
							overlaps(*part, {"entity_panel", "zoom_panel"}, found);
						}
					}
					return found;
				});
			}

			// A line in `found` for each shown component of `ids` that `component` overlaps.
			void overlaps(const sitka::Component& component, std::initializer_list<std::string_view> ids, std::vector<std::string>& found)
				const {
				for (const std::string_view id : ids) {
					if (const sitka::Component* other = shown(id); other != nullptr) {
						overlapsBox(component, id, other->screenBounds(), found);
					}
				}
			}

			static void overlapsBox(
				const sitka::Component& component, std::string_view name, const cedar::Rect& near, std::vector<std::string>& found
			) {
				const cedar::Rect box = component.screenBounds();
				const float		  across = std::min(box.x + box.width, near.x + near.width) - std::max(box.x, near.x);
				const float		  down = std::min(box.y + box.height, near.y + near.height) - std::max(box.y, near.y);
				if (across > kOverlapTolerance && down > kOverlapTolerance) {
					found.push_back(std::format("{} overlaps {} by {:g}x{:g}", component.getId(), name, across, down));
				}
			}
		};

		// Every helper on, for the tallest legend.
		DrawingSettings everyHelperOn() {
			return {
				.angleSteps = true,
				.guidesFromShape = true,
				.alignToExistingBuildings = true,
				.guidesFromNorthAndSouth = true,
				.guideCrossings = true,
				.commonLengths = true,
				.guideDistances = true,
				.angleReadout = true,
				.roundLengths = true,
				.showKeyGuide = true,
			};
		}

		// Each drawing tool, turned on in the HUD's drawing system; Add and Subtract on `floor`.
		struct DrawingToolOn {
			const char*														name;
			std::function<void(DrawingSystem&, construction::FoundationId)> activate;
		};

		std::vector<DrawingToolOn> everyDrawingTool() {
			return {
				{"Rectangle",
				 [](DrawingSystem& drawing, construction::FoundationId) {
					 drawing.activateAreaTool(drawing.foundations(), assets::DrawingMode::Rectangle);
				 }},
				{"Freeform",
				 [](DrawingSystem& drawing, construction::FoundationId) {
					 drawing.activateAreaTool(drawing.foundations(), assets::DrawingMode::Freeform);
				 }},
				{"Paint",
				 [](DrawingSystem& drawing, construction::FoundationId) {
					 drawing.activateAreaTool(drawing.fields(), assets::DrawingMode::Paint);
				 }},
				{"Wall", [](DrawingSystem& drawing, construction::FoundationId) { drawing.activateWallTool(); }},
				{"Door", [](DrawingSystem& drawing, construction::FoundationId) { drawing.activateOpeningTool("Door"); }},
				{"Modify", [](DrawingSystem& drawing, construction::FoundationId floor) { drawing.activateModifyTool(floor); }},
				{"Modify subtracting", [](DrawingSystem& drawing, construction::FoundationId floor) {
					 drawing.activateModifyTool(floor);
					 drawing.setSubtractToggle(true);
				 }},
			};
		}

		construction::FoundationId commitFloor(DrawingSystem& drawing) {
			const auto floor = construction::test::commitFoundation(
				drawing.world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 4.0F}, {0.0F, 4.0F}}), "Wood"
			);
			EXPECT_TRUE(floor.ok());
			return floor.id;
		}

		// The Settings list's content is taller than the reference canvas, so it scrolls there; it fits without
		// scrolling from this canvas height at the default interface size.
		constexpr float kSettingsListFitsFromCanvasHeight = 1080.0F;

		// The prototype modal's cap, which a dialog sized to its content keeps to.
		constexpr float kDialogMaxWidthShare = 0.92F;
		constexpr float kDialogMaxHeightShare = 0.88F;
		// An interface size at which the reference window is tall enough for a Storage Box with every category open.
		constexpr float kRoomForEveryRow = 0.8F;

		// Makes room in `holder` for `ofEach` axes of each of `kinds` stones and puts them there, all `owner`'s.
		void storeAxesOf(ecs::World& world, ecs::EntityID holder, ecs::EntityID owner, std::uint32_t kinds, std::uint32_t ofEach) {
			ecs::Inventory& store = *world.getComponent<ecs::Inventory>(holder);
			store.maxCapacity = kinds * ofEach;
			for (std::uint32_t kind = 0; kind < kinds; ++kind) {
				ASSERT_TRUE(store.addItem(ecs::makeGoods(world, "AxePrimitive", ofEach, "Stone " + std::to_string(100 + kind))).empty());
			}
			for (const ecs::ItemStack& stack : store.items) {
				ecs::setOwner(world, stack.uniqueItem, owner);
			}
		}

	} // namespace

	TEST_F(SceneLayout, TheMainMenuHoldsTogether) {
		go(scenes::MainMenu.name);
		ASSERT_NE(shown("menu_new_game"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
	}

	TEST_F(SceneLayout, SettingsHoldTogetherWithOnlyTheListScrollingWhereItCantFit) {
		go(scenes::Settings.name);
		ASSERT_NE(shown("settings_list"), nullptr);
		ASSERT_NE(shown("interface_size_choice"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({{.id = "settings_list", .belowCanvasHeight = kSettingsListFitsFromCanvasHeight}}), "");

		// A preset shows on the switches at once, and names the foundation tool.
		const auto switchedOn = [this](std::string_view id) {
			const auto* toggle = static_cast<const sitka::Toggle*>(shown(id));
			return toggle != nullptr && toggle->isOn();
		};
		press("drawing_preset_helpers");
		EXPECT_TRUE(switchedOn("drawing_angle_steps_toggle"));
		EXPECT_TRUE(switchedOn("drawing_angle_readout_toggle"));
		EXPECT_TRUE(switchedOn("drawing_round_lengths_toggle"));
		EXPECT_EQ(UserSettings::Get().drawing.foundationMode, assets::DrawingMode::Freeform);
		press("drawing_preset_basic");
		EXPECT_FALSE(switchedOn("drawing_angle_steps_toggle"));
		EXPECT_FALSE(switchedOn("drawing_angle_readout_toggle"));
		EXPECT_TRUE(switchedOn("drawing_round_lengths_toggle"));
		EXPECT_EQ(UserSettings::Get().drawing.foundationMode, assets::DrawingMode::Rectangle);
	}

	// The settings file sits in a folder that can't be made while a file has its name.
	// Opened again, the screen still says whether the last save failed.
	TEST_F(SceneLayout, SettingsSayWhenASaveFailsUntilOneWorks) {
		const test_support::TempFolder folder("settings-save");
		const std::filesystem::path	   blocked = folder.path() / "blocked";
		const std::filesystem::path	   settingsFile = blocked / "settings.json";
		app.reset();
		createApp(settingsFile);
		go(scenes::Settings.name);
		ASSERT_NE(shown("settings_list"), nullptr);
		EXPECT_EQ(shown("settings_save_error"), nullptr) << "nothing has been saved yet";

		// The two ways the screen saves: its own settings, and the app's interface size.
		const float defaultSize = app->uiScale();
		for (const std::string_view change : {"drawing_angle_steps_toggle", "interface_size_choice"}) {
			std::ofstream(blocked) << "not a folder";
			press(change);
			EXPECT_NE(shown("settings_save_error"), nullptr) << change;
			EXPECT_FALSE(std::filesystem::exists(settingsFile)) << change;

			press("settings_back");
			frame();
			ASSERT_NE(shown("menu_settings"), nullptr) << change;
			press("menu_settings");
			frame();
			EXPECT_NE(shown("settings_save_error"), nullptr) << change << ", opened again";

			ASSERT_TRUE(std::filesystem::remove(blocked));
			press("drawing_angle_steps_toggle");
			EXPECT_EQ(shown("settings_save_error"), nullptr) << change;
			EXPECT_TRUE(std::filesystem::exists(settingsFile)) << change;
			press("settings_back");
			frame();
			press("menu_settings");
			frame();
			ASSERT_NE(shown("settings_list"), nullptr) << change;
			EXPECT_EQ(shown("settings_save_error"), nullptr) << change << ", opened again after a save that worked";
			std::filesystem::remove_all(blocked);
		}
		EXPECT_NE(app->uiScale(), defaultSize) << "the second change moved the interface size";

		std::ofstream(blocked) << "not a folder";
		press("drawing_angle_steps_toggle");
		ASSERT_NE(shown("settings_save_error"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
	}

	TEST_F(SceneLayout, ScenarioSelectHoldsTogether) {
		go(scenes::ScenarioSelect.name);
		ASSERT_NE(shown("scenario_cards"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
	}

	TEST_F(SceneLayout, PartySelectHoldsTogether) {
		go(scenes::PartySelect.name);
		ASSERT_NE(shown("party_roster"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
	}

	// Configuring, before a world is made: generating and reviewing need worldgen's run and the globe's GL.
	TEST_F(SceneLayout, TheWorldCreatorHoldsTogether) {
		go(scenes::WorldCreator.name);
		ASSERT_NE(shown("wc_parameters"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
	}

	TEST_F(SceneLayout, TheHudHoldsTogether) {
		openHud();
		ASSERT_NE(shown("gameplay_bar"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
		// The colonist is selected, so its panel is up.
		EXPECT_EQ(debugReadoutCrowding(), "");
	}

	// The selected thing's panel, and the storage and task lists open, cover none of the gameplay bar or the zoom buttons at
	// any interface size there is.
	TEST_F(SceneLayout, TheOpenPanelsLeaveTheGameplayBarAndZoomButtonsClear) {
		HudScene&						scene = openHud();
		const auto						outline = geometry::Ring{{0, 0}, {10000, 0}, {10000, 8000}, {0, 8000}};
		const fields::FieldStore::Added field = scene.fields().add(construction::test::landingFrame(), outline, 45'000);
		ASSERT_EQ(field.refusal, "");
		const std::array<std::pair<const char*, Selection>, 5> selections{{
			{"nobody", NoSelection{}},
			{"a colonist", ColonistSelection{.entityId = scene.entities().colonist}},
			{"a station", CraftingStationSelection{.entityId = scene.entities().station, .defName = "CraftingArea", .point = {}}},
			{"a storage container",
			 FurnitureSelection{.entityId = scene.entities().storageContainer, .defName = "StorageBox", .point = {}, .isPackaged = false}},
			{"a field", FieldSelection{field.id}},
		}};
		auto* stored = scene.ecsWorld().getComponent<ecs::Inventory>(scene.entities().storageContainer);
		ASSERT_NE(stored, nullptr);
		for (int kind = 0; kind < 12; ++kind) {
			addItem(*stored, std::format("Kind of thing number {:02}", kind), 1);
		}
		press("resources_header");
		press("tasks_header");
		// Past the storage list's half second refresh.
		for (int tick = 0; tick < 40; ++tick) {
			frame();
		}
		ASSERT_NE(shown("resource_row_Kind of thing number 11"), nullptr);
		std::string found;
		for (const WindowSize& window : windowSizes()) {
			for (const float size : theme::kInterfaceSizes) {
				app->setUiScale(size);
				std::optional<cedar::Rect> before;
				for (const auto& [name, selection] : selections) {
					scene.selection = selection;
					(void)app::lintAt(*app, *platform, window.width, window.height);
					ASSERT_EQ(shown("entity_panel") != nullptr, !std::holds_alternative<NoSelection>(selection)) << name;
					std::vector<std::string> covered;
					overlaps(
						*shown("gameplay_bar"),
						{"entity_panel", "colonist_list", "zoom_panel", "resources_content", "tasks_content"},
						covered
					);
					overlaps(*shown("zoom_panel"), {"resources_content", "tasks_content"}, covered);
					if (shown("tasks_content")->getSize().y < 150.0F) {
						covered.emplace_back("the task list has no room");
					}
					if (const sitka::Component* panel = shown("entity_panel"); panel != nullptr) {
						overlaps(*panel, {"top_bar", "colonist_list", "debug_overlay"}, covered);
					}
					const cedar::Rect bar = shown("gameplay_bar")->screenBounds();
					if (before.has_value() && before->x != bar.x) {
						covered.emplace_back("selecting it moved the bar");
					}
					before = bar;
					for (const std::string& line : covered) {
						found += std::format("{}x{} at {:g}, {}: {}\n", window.width, window.height, size, name, line);
					}
				}
			}
		}
		EXPECT_EQ(found, "");
	}

	TEST_F(SceneLayout, TheStoragePanelShowsNoEmptyBoxForContainersHoldingNothing) {
		HudScene& scene = openHud();
		press("resources_header");
		EXPECT_EQ(shown("resources_content"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");

		auto* stored = scene.ecsWorld().getComponent<ecs::Inventory>(scene.entities().storageContainer);
		ASSERT_NE(stored, nullptr);
		addItem(*stored, "Stick", 3);
		// Past the panel's half second refresh.
		for (int tick = 0; tick < 40; ++tick) {
			frame();
		}
		EXPECT_NE(shown("resource_row_Stick"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
	}

	// A dropdown added to the bar has to come through here, so one cannot arrive without something behind it.
	TEST_F(SceneLayout, TheGameplayBarOffersOnlyOrdersBuildProductionZonesWorkConditionsOutfitsRoomsAndTheWallView) {
		openHud();
		const sitka::Component* bar = shown("gameplay_bar");
		ASSERT_NE(bar, nullptr);
		std::vector<std::string> ids;
		for (const auto& child : bar->getChildren()) {
			const sitka::Component* made = app->scenes().top()->ui().find(child);
			ASSERT_NE(made, nullptr);
			ids.emplace_back(made->getId());
		}
		EXPECT_EQ(
			ids,
			(std::vector<std::string>{
				"orders_dropdown",
				"build_dropdown",
				"production_dropdown",
				"zones_dropdown",
				"work_button",
				"conditions_button",
				"outfits_button",
				"rooms_toggle",
				"wall_view"
			})
		);
		// The wall view's cell: a button for each view's label, which only size it, and the button itself.
		const sitka::Component* cell = shown("wall_view");
		ASSERT_NE(cell, nullptr);
		ids.clear();
		for (const auto& child : cell->getChildren()) {
			const sitka::Component* made = app->scenes().top()->ui().find(child);
			ASSERT_NE(made, nullptr);
			ids.emplace_back(made->getId());
		}
		std::vector<std::string> expected;
		for (const worldview::WallLook look : worldview::kWallLooks) {
			expected.push_back(std::string("wall_view_width_") + worldview::wallViewName(look));
		}
		expected.emplace_back("wall_view_toggle");
		EXPECT_EQ(ids, expected);
	}

	// Walls-with-height 10.2: the button names the wall view shown, under every view a press steps to, and it is as wide
	// as its widest label needs, so the bar and every tool in it keep their boxes under each.
	TEST_F(SceneLayout, TheWallViewButtonNamesTheViewShown) {
		const auto labelOf = [this] {
			const auto* button = static_cast<const sitka::Button*>(shown("wall_view_toggle"));
			return button != nullptr ? button->getLabel() : std::string{};
		};
		const auto boundsOf = [this](const char* id) {
			const sitka::Component* component = shown(id);
			return component != nullptr ? component->screenBounds() : cedar::Rect{};
		};
		const auto sameBox = [](const cedar::Rect& first, const cedar::Rect& second) {
			return first.x == second.x && first.y == second.y && first.width == second.width && first.height == second.height;
		};

		openHud({}, true);
		EXPECT_EQ(labelOf(), "Short walls");
		const cedar::Rect rooms = boundsOf("rooms_toggle");
		const cedar::Rect shortButton = boundsOf("wall_view_toggle");
		const cedar::Rect bar = boundsOf("gameplay_bar");
		EXPECT_EQ(shortButton.height, rooms.height);
		EXPECT_EQ(shortButton.y, rooms.y);

		// Each view's label has a button of its own in the cell, sized by the layout and never drawn or pressed: the
		// button is as wide as the widest of them, and one of them is that wide with nothing to spare.
		const sitka::Component* cell = shown("wall_view");
		ASSERT_NE(cell, nullptr);
		std::vector<std::string> labels;
		float					 widest = 0.0F;
		float					 narrowest = shortButton.width;
		for (const auto& child : cell->getChildren()) {
			const sitka::Component* made = app->scenes().top()->ui().find(child);
			ASSERT_NE(made, nullptr);
			if (!made->getId().starts_with("wall_view_width_")) {
				continue;
			}
			labels.push_back(static_cast<const sitka::Button*>(made)->getLabel());
			widest = std::max(widest, made->screenBounds().width);
			narrowest = std::min(narrowest, made->screenBounds().width);
			// Nothing of it is drawn, and neither the pointer nor the keyboard reaches it.
			EXPECT_EQ(made->getStyle().opacity, std::optional<float>(0.0F)) << made->getId();
			EXPECT_FALSE(made->isFocusable()) << made->getId();
			EXPECT_EQ(made->getPointerEvents(), sitka::PointerEvents::None) << made->getId();
			EXPECT_FALSE(made->isEnabledInTree()) << made->getId();
		}
		EXPECT_EQ(labels, (std::vector<std::string>{"Short walls", "Full walls"}));
		EXPECT_EQ(shortButton.width, widest);
		EXPECT_LT(narrowest, widest) << "the two labels are not one width, so a button hugging its label would move the bar";

		press("wall_view_toggle");
		EXPECT_EQ(labelOf(), "Full walls");
		EXPECT_TRUE(sameBox(boundsOf("rooms_toggle"), rooms));
		EXPECT_TRUE(sameBox(boundsOf("wall_view_toggle"), shortButton));
		EXPECT_TRUE(sameBox(boundsOf("gameplay_bar"), bar));

		press("wall_view_toggle");
		EXPECT_EQ(labelOf(), "Short walls");

		// The same at every window size and interface size: a press moves nothing in the bar.
		EXPECT_EQ(
			everywhere([&](const testing::WindowSize& window) {
				(void)app::lintAt(*app, *platform, window.width, window.height);
				const std::array<const char*, 3> ids{"gameplay_bar", "rooms_toggle", "wall_view_toggle"};
				std::array<cedar::Rect, 3>		 before{};
				std::ranges::transform(ids, before.begin(), boundsOf);
				const std::string		 was = labelOf();
				std::vector<std::string> found;
				press("wall_view_toggle");
				if (labelOf() == was) {
					found.emplace_back("a press left the label at " + was);
				}
				for (std::size_t index = 0; index < ids.size(); ++index) {
					if (!sameBox(boundsOf(ids[index]), before[index])) {
						found.emplace_back(std::string(ids[index]) + " moved under " + labelOf());
					}
				}
				return found;
			}),
			""
		);

		// TheHudHoldsTogether lints the bar as a game starts; this is it naming the other view.
		if (labelOf() != "Full walls") {
			press("wall_view_toggle");
		}
		EXPECT_EQ(labelOf(), "Full walls");
		EXPECT_EQ(lintEverywhere(), "");
	}

	// A tool nothing is wired to must not look like one that works: it is drawn disabled, and cannot be chosen.
	TEST_F(SceneLayout, AGameplayBarToolWithNothingBehindItIsDisabled) {
		const auto itemsOf = [this](const char* id) {
			const auto* dropdown = static_cast<const sitka::DropdownButton*>(shown(id));
			EXPECT_NE(dropdown, nullptr) << id;
			return dropdown != nullptr ? dropdown->getItems() : std::vector<sitka::MenuItem>{};
		};
		const auto allEnabled = [](const std::vector<sitka::MenuItem>& items) {
			return std::ranges::all_of(items, [](const sitka::MenuItem& item) { return item.enabled; });
		};
		const auto noneEnabled = [](const std::vector<sitka::MenuItem>& items) {
			return std::ranges::none_of(items, [](const sitka::MenuItem& item) { return item.enabled; });
		};

		openHud();
		EXPECT_EQ(itemsOf("orders_dropdown").size(), 5U) << "each mark kind, Hunt included, then Cancel";
		EXPECT_TRUE(noneEnabled(itemsOf("orders_dropdown")));
		EXPECT_EQ(itemsOf("build_dropdown").size(), 4U);
		EXPECT_TRUE(noneEnabled(itemsOf("build_dropdown")));
		EXPECT_FALSE(itemsOf("production_dropdown").empty());
		EXPECT_TRUE(noneEnabled(itemsOf("production_dropdown")));
		EXPECT_TRUE(noneEnabled(itemsOf("zones_dropdown")));
		EXPECT_FALSE(shown("rooms_toggle")->isEnabledInTree());
		EXPECT_FALSE(shown("wall_view_toggle")->isEnabledInTree());

		openHud({}, true);
		EXPECT_TRUE(allEnabled(itemsOf("orders_dropdown")));
		EXPECT_TRUE(allEnabled(itemsOf("build_dropdown")));
		EXPECT_FALSE(itemsOf("production_dropdown").empty());
		EXPECT_TRUE(allEnabled(itemsOf("production_dropdown")));
		std::vector<std::string> zonesOffered;
		for (const sitka::MenuItem& item : itemsOf("zones_dropdown")) {
			if (item.enabled) {
				zonesOffered.push_back(item.id);
			}
		}
		EXPECT_EQ(zonesOffered, std::vector<std::string>{"zones_menu_field"});
		EXPECT_TRUE(shown("rooms_toggle")->isEnabledInTree());
		EXPECT_TRUE(shown("wall_view_toggle")->isEnabledInTree());
	}

	// Each entry of the bar's menus is found by an id that says what it does, and a click on it does that.
	TEST_F(SceneLayout, AnEntryOfTheGameplayBarsMenusIsPickedByItsId) {
		struct Entry {
			const char* dropdown;
			const char* id;
			const char* call;
		};
		HudScene& scene = openHud({}, true);
		for (const Entry& entry :
			 {Entry{"orders_dropdown", "orders_menu_chop", "order chop"},
			  Entry{"orders_dropdown", "orders_menu_cancel", "order "},
			  Entry{"build_dropdown", "build_menu_foundation", "build foundation"},
			  Entry{"build_dropdown", "build_menu_wall", "build wall"},
			  Entry{"build_dropdown", "build_menu_door", "build door"},
			  Entry{"build_dropdown", "build_menu_window", "build window"},
			  Entry{"zones_dropdown", "zones_menu_field", "build field"},
			  Entry{"production_dropdown", "production_menu_CraftingArea", "place CraftingArea"},
			  Entry{"production_dropdown", "production_menu_SleepingSpot", "place SleepingSpot"}}) {
			scene.calls.clear();
			press(entry.dropdown);
			press(entry.id);
			EXPECT_EQ(scene.calls, std::vector<std::string>{entry.call}) << entry.id;
		}
	}

	// The selection panel's action buttons are found by what they do. A label that changes in place (a blueprint's Cancel
	// once work goes into it) leaves the id; an action that changes in place (Demolish building, once walls stand) brings
	// its own, with no other row built again.
	TEST_F(SceneLayout, TheSelectionPanelsActionButtonsAreFoundByWhatTheyDo) {
		HudScene&						 scene = openHud();
		construction::ConstructionWorld& topology = scene.drawing().world();
		const auto						 floor =
			construction::test::commitFoundation(topology, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{20.0F, 0.0F}, {28.0F, 0.0F}, {28.0F, 8.0F}, {20.0F, 8.0F}}), "Wood");
		ASSERT_TRUE(floor.ok());
		const ecs::EntityID entity = scene.ecsWorld().createEntity();
		scene.ecsWorld().addComponent<ecs::StructureBlueprint>(entity, ecs::StructureBlueprint{.workTotal = 10.0F});
		topology.setEntity(floor.id, entity);
		const auto labelOf = [this](const char* id) {
			const auto* button = static_cast<const sitka::Button*>(shown(id));
			return button != nullptr ? button->getLabel() : std::string{"(none)"};
		};

		scene.selection = FoundationSelection{floor.id};
		frame();
		ASSERT_EQ(labelOf("entity_action_demolish_foundation"), "Cancel");
		const sitka::Component* const demolish = shown("entity_action_demolish_foundation");
		const sitka::ComponentId firstRow = shown("entity_info_slots")->getChildren().front();

		scene.ecsWorld().getComponent<ecs::StructureBlueprint>(entity)->workDone = 1.0F;
		frame();
		EXPECT_EQ(labelOf("entity_action_demolish_foundation"), "Demolish foundation");
		EXPECT_EQ(shown("entity_action_demolish_foundation"), demolish) << "the same button, relabelled";
		press("entity_action_demolish_foundation");
		EXPECT_EQ(scene.calls, std::vector<std::string>{"demolish foundation"});

		ASSERT_TRUE(topology.commitSegment(construction::test::landingFrame(), {21000, 1000}, {25000, 1000}, "Wood", "Standard", floor.id, topology.version()).ok());
		frame();
		EXPECT_EQ(labelOf("entity_action_demolish_building"), "Demolish building");
		EXPECT_EQ(shown("entity_action_demolish_foundation"), nullptr);
		EXPECT_TRUE(shown("entity_info_slots")->getChildren().front() == firstRow) << "the panel was not built again";
		press("entity_action_demolish_building");
		EXPECT_EQ(scene.calls, (std::vector<std::string>{"demolish foundation", "demolish building"}));

		const auto actions = [this] {
			std::vector<std::string> ids;
			for (const sitka::ComponentId child : shown("entity_info_slots")->getChildren()) {
				if (const std::string& id = app->scenes().top()->ui().find(child)->getId(); !id.empty()) {
					ids.push_back(id);
				}
			}
			return ids;
		};
		scene.selection = CraftingStationSelection{.entityId = scene.entities().station, .defName = "CraftingArea", .point = {}};
		frame();
		EXPECT_EQ(actions(), (std::vector<std::string>{"entity_action_open_crafting", "entity_action_move"}));
		FurnitureSelection box{.entityId = scene.entities().storageContainer, .defName = "StorageBox", .point = {}, .isPackaged = false};
		scene.selection = box;
		frame();
		EXPECT_EQ(actions(), (std::vector<std::string>{"entity_action_configure", "entity_action_move"}));
		box.isPackaged = true;
		scene.selection = box;
		frame();
		EXPECT_EQ(actions(), std::vector<std::string>{"entity_action_place"});
	}

	// Each of a door's settings is one click, on the door selected now and not one selected before it.
	TEST_F(SceneLayout, ADoorsSettingIsOneClickInItsPanel) {
		HudScene&						 scene = openHud();
		construction::ConstructionWorld& topology = scene.drawing().world();
		const auto						 wall =
			topology.commitSegment(construction::test::landingFrame(), {20000, 0}, {28000, 0}, "Wood", "Standard", construction::kInvalidFoundation, topology.version());
		ASSERT_TRUE(wall.ok());
		ASSERT_TRUE(topology.setSegmentState(wall.id, construction::FoundationState::Built));
		const auto selectedOption = [this] {
			const auto* group = static_cast<const sitka::RadioGroup*>(shown("entity_choice_door_setting"));
			return group != nullptr ? group->getSelected() : -1;
		};
		const auto pressOption = [this](std::size_t option) {
			frame();
			const sitka::Component* group = shown("entity_choice_door_setting");
			ASSERT_NE(group, nullptr);
			const std::vector<const sitka::Component*> options = childrenOf(*group);
			ASSERT_EQ(options.size(), 3U);
			const cedar::Rect bounds = options[option]->screenBounds();
			clickAt({bounds.x + (bounds.width * 0.5F), bounds.y + (bounds.height * 0.5F)});
		};

		for (const float along : {0.25F, 0.75F}) {
			const construction::OpeningId door = topology.addOpening(wall.id, along, "Door", "Wood", "Regular");
			ASSERT_NE(door, construction::kInvalidOpening);
			ASSERT_TRUE(topology.setOpeningState(door, construction::FoundationState::Built));
			scene.selection = OpeningSelection{door};
			frame();
			EXPECT_EQ(selectedOption(), 0);
			for (const int option : {2, 1, 0}) {
				scene.calls.clear();
				pressOption(static_cast<std::size_t>(option));
				EXPECT_EQ(scene.calls, std::vector<std::string>{std::format("door {} {}", door, option)});
				EXPECT_EQ(selectedOption(), option);
			}
			topology.setDoorSetting(door, construction::DoorSetting::LockedClosed);
			frame();
			EXPECT_EQ(selectedOption(), 2) << "set elsewhere, with the panel up";
		}
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
	}

	// A storage container's panel with nothing in it, three kinds, and forty, called on for more than its list shows at once,
	// under a long name, and with the note of a blocked one: it holds together, stays under the top bar and the roster with its
	// buttons in the window, and scrolls only its lists. What comes and goes updates it in place, wherever a list was scrolled to.
	TEST_F(SceneLayout, AStorageContainersPanelHoldsTogetherAndUpdatesInPlace) {
		HudScene&			scene = openHud();
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID box = scene.entities().storageContainer;
		scene.selection = FurnitureSelection{.entityId = box, .defName = "StorageBox", .point = {}, .isPackaged = false};
		using Words = std::vector<std::string>;
		const auto insideTheWindow = [this] {
			return everywhere([this](const WindowSize& window) {
				(void)app::lintAt(*app, *platform, window.width, window.height);
				std::vector<std::string> found;
				const cedar::Rect		 panel = shown("entity_panel")->screenBounds();
				const cedar::Rect		 topBar = shown("top_bar")->screenBounds();
				const float				 canvasHeight = app->scenes().top()->ui().getCanvas().y;
				if (panel.y < topBar.y + topBar.height || panel.y + panel.height > canvasHeight) {
					found.push_back(std::format("the panel is {:g} to {:g} on a canvas {:g} tall", panel.y, panel.y + panel.height, canvasHeight));
				}
				overlaps(*shown("entity_panel"), {"colonist_list", "zoom_panel"}, found);
				return found;
			});
		};
		const auto letItCountAgain = [this] {
			for (int tick = 0; tick < kModelFillFrames; ++tick) {
				frame();
			}
		};
		const auto slots = [&world, box] { return std::to_string(world.getComponent<ecs::Inventory>(box)->maxCapacity) + " slots"; };
		frame();
		EXPECT_EQ(shownWords("container_fullness"), (Words{"Empty", "0 / " + slots()}));
		EXPECT_EQ(shown("container_current"), nullptr);
		EXPECT_EQ(shown("container_calling_for"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		const sitka::Component* const move = shown("entity_action_move");

		for (const auto& [item, count] : {std::pair{"Stick", 3U}, std::pair{"Wood", 7U}, std::pair{"SmallStone", 3U}}) {
			addItem(*world.getComponent<ecs::Inventory>(box), item, count);
		}
		auto& config = *world.getComponent<ecs::StorageConfiguration>(box);
		config.setRule({.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 20});
		frame();
		EXPECT_EQ(shownWords("container_fullness"), Words{"3 / " + slots()});
		EXPECT_EQ(shownWords("container_current"), (Words{"Current", "Wood", "7", "Small Stone", "3", "Stick", "3"}));
		EXPECT_EQ(shownWords("container_calling_for"), (Words{"Calling for", "Wood", "7 / 20"}));
		EXPECT_EQ(shown("entity_action_move"), move) << "the lists came with no other row built again";
		{
			ecs::GoalTask goal;
			goal.type = ecs::GoalType::Haul;
			goal.owner = ecs::GoalOwner::StorageGoalSystem;
			goal.destinationEntity = box;
			goal.destinationPosition = ecs::test::pointFromLanding({3.0F, 0.0F});
			const std::uint64_t root = ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
			ecs::Task&			carrying = *world.getComponent<ecs::Task>(scene.entities().colonist);
			ASSERT_TRUE(carrying.claims.push(ecs::Claim::inFlight(root, assets::AssetRegistry::Get().getDefNameId("Wood"), 4)));
			letItCountAgain();
			EXPECT_EQ(shownWords("container_calling_for"), (Words{"Calling for", "Wood", "7 / 20", "4 on the way"}));
			EXPECT_EQ(lintEverywhere(), "");
			carrying.claims.clear();
			ecs::GoalTaskRegistry::Get().removeGoal(root);
			letItCountAgain();
			EXPECT_EQ(shownWords("container_calling_for"), (Words{"Calling for", "Wood", "7 / 20"}));
		}
		EXPECT_EQ(unexpectedScrollbars({}), "");
		EXPECT_EQ(lintEverywhere(), "");
		{
			const sitka::Component& list = *shown("container_current_list");
			const auto				rows = childrenOf(list);
			ASSERT_EQ(rows.size(), 3U);
			EXPECT_EQ(rows[0]->getBounds().y, rows[1]->getBounds().y) << "two columns";
			EXPECT_GT(rows[1]->getBounds().x, rows[0]->getBounds().x);
			EXPECT_EQ(rows[2]->getBounds().x, rows[0]->getBounds().x);
		}

		world.getComponent<ecs::Colonist>(scene.entities().colonist)->name = "Bartholomew Featherstonehaugh";
		for (int kind = 3; kind < 40; ++kind) {
			addItem(*world.getComponent<ecs::Inventory>(box), std::format("Kind of thing number {:02}", kind), 1);
		}
		std::uint32_t minimum = 30;
		for (const char* item : {"Stick", "SmallStone", "PlantFiber", "Berry", "AxePrimitive", "Shirt", "Trousers"}) {
			const assets::AssetDefinition* definition = assets::AssetRegistry::Get().getDefinition(item);
			ASSERT_NE(definition, nullptr) << item;
			config.setRule({.defName = item, .category = definition->category, .minAmount = minimum++});
		}
		frame();
		frame();
		sitka::Component* const list = shown("container_current_list");
		ASSERT_NE(list, nullptr);
		EXPECT_EQ(childrenOf(*list).size(), 40U);
		EXPECT_FLOAT_EQ(list->getSize().y, 240.0F);
		EXPECT_EQ(unexpectedScrollbars({{.id = "container_current_list"}, {.id = "container_calling_for_list"}, {.id = "colonist_list"}}), "");
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(insideTheWindow(), "");

		// Blocked from here on: the note is over both lists at their tallest, and later over Current under an owner's long name
		// (one somebody owns calls for nothing).
		ecs::ColliderEntityIndex obstacles;
		static_cast<void>(obstacles.refresh(world, assets::AssetRegistry::Get()));
		ecs::PlacedItemIndex& placedItems = world.registerSystem<ecs::PlacedItemSystem>().items();
		placedItems.refresh(obstacles, world, assets::AssetRegistry::Get());
		placedItems.setUse(box, false, ecs::UseState::Blocked, {}, false);
		frame();
		ASSERT_EQ(shownWords("entity_info_slots").front(), "Blocked: nowhere to stand");
		EXPECT_FLOAT_EQ(list->getSize().y, 240.0F);
		EXPECT_FLOAT_EQ(shown("container_calling_for_list")->getSize().y, 96.0F);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(insideTheWindow(), "");

		list->scrollTo({0.0F, 100.0F});
		frame();
		ASSERT_EQ(list->getScroll().y, 100.0F);
		const std::vector<sitka::ComponentId> before = list->getChildren();
		frame();
		EXPECT_EQ(list->getChildren(), before) << "nothing changed, so nothing was built";
		addItem(*world.getComponent<ecs::Inventory>(box), "Stick", 20);
		for (const char* item : {"Wood", "Stick", "SmallStone", "PlantFiber", "Berry", "AxePrimitive", "Shirt", "Trousers"}) {
			config.setRule({.defName = item, .category = assets::AssetRegistry::Get().getDefinition(item)->category});
		}
		frame();
		EXPECT_EQ(shown("container_calling_for"), nullptr);
		EXPECT_EQ(shown("container_current_list"), list);
		EXPECT_EQ(list->getScroll().y, 100.0F);
		EXPECT_EQ(list->getChildren()[0], before[2]) << "Stick's own row, moved up to the first";

		world.getComponent<ecs::Inventory>(box)->maxCapacity = 40;
		ecs::setOwner(world, box, scene.entities().colonist);
		frame();
		EXPECT_EQ(shownWords("container_fullness"), (Words{"Full", "40 / 40 slots"}));
		EXPECT_EQ(shownWords("entity_info_name"), Words{"Storage Box (Bartholomew Featherstonehaugh's)"});
		EXPECT_EQ(list->getScroll().y, 100.0F);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(insideTheWindow(), "");

		ecs::package(world, box, ecs::Packaged{});
		scene.selection = FurnitureSelection{.entityId = box, .defName = "StorageBox", .point = {}, .isPackaged = true};
		frame();
		EXPECT_EQ(shown("container_fullness"), nullptr);
		EXPECT_EQ(shown("container_current"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
	}

	// Both task lists and a stack of toasts, everything that grows over the play area at once, under each of the
	// gameplay bar's menus in turn.
	TEST_F(SceneLayout, TheHudHoldsTogetherWithItsPopupsOpen) {
		HudScene& scene = openHud([](HudScene& opened) {
			for (const sitka::ToastSeverity severity :
				 {sitka::ToastSeverity::Critical,
				  sitka::ToastSeverity::Warning,
				  sitka::ToastSeverity::Info,
				  sitka::ToastSeverity::Warning,
				  sitka::ToastSeverity::Info}) {
				opened.hud().pushNotification(
					"Ada Lovelace is starving", "She has nothing to eat within reach of the colony.", severity, 0.0F
				);
			}
		}, true);
		press("tasks_header");
		scene.hud().toggleTaskList();
		frame();
		const sitka::Component* globalTasks = shown("tasks_scroll");
		ASSERT_NE(globalTasks, nullptr);
		ASSERT_FALSE(globalTasks->getChildren().empty());
		ASSERT_NE(shown("task_list"), nullptr);
		const sitka::Component* toasts = shown("toast_stack");
		ASSERT_NE(toasts, nullptr);
		ASSERT_EQ(toasts->getChildren().size(), 5U);
		const sitka::Component* queue = shown("task_list_content");
		ASSERT_NE(queue, nullptr);
		ASSERT_FALSE(queue->getChildren().empty());
		for (const char* id : {"orders_dropdown", "build_dropdown", "production_dropdown", "zones_dropdown"}) {
			press(id);
			auto* dropdown = static_cast<sitka::DropdownButton*>(shown(id));
			ASSERT_NE(dropdown, nullptr) << id;
			ASSERT_TRUE(dropdown->isOpen()) << id;
			EXPECT_EQ(lintEverywhere(), "") << id;
			EXPECT_TRUE(dropdown->isOpen()) << id << " is still open after every window size and interface size";
			dropdown->closeMenu();
		}
		// The colony's task list is a fixed-height box whose rows scroll.
		EXPECT_EQ(unexpectedScrollbars({{.id = "tasks_scroll"}}), "");
		EXPECT_EQ(debugReadoutCrowding(), "");
		// Still open after every window size and interface size, so none drops out of the later ones unnoticed.
		EXPECT_NE(shown("task_list"), nullptr);
		EXPECT_NE(shown("tasks_scroll"), nullptr);
		EXPECT_NE(shown("toast_stack"), nullptr);
	}

	// Between two decisions the action's progress runs on, and the queue stays as the last one left it.
	TEST_F(SceneLayout, TheTaskPanelsActionRunsOnBetweenDecisions) {
		ecs::ActionValues takingApart;
		takingApart.label = "Taking it apart";
		HudScene&		   scene = openHud();
		const ecs::EntityID colonist = scene.entities().colonist;
		auto&			   action = *scene.ecsWorld().getComponent<ecs::Action>(colonist);
		action.values = &takingApart;
		action.duration = 10.0F;
		action.elapsed = 2.5F;
		ecs::DecisionTrace decided{.lastEvaluationTime = 1.0F};
		decided.options.push_back({.status = ecs::OptionStatus::Available, .tier = 0, .score = 5.0F});
		scene.ecsWorld().addComponent<ecs::DecisionTrace>(colonist, std::move(decided));
		scene.hud().toggleTaskList();
		frame();
		const auto says = [this](std::string_view words) {
			return std::ranges::any_of(childrenOf(*shown("task_list_content")), [&](const sitka::Component* line) {
				const auto* text = dynamic_cast<const sitka::Text*>(line);
				return text != nullptr && text->getText().find(words) != std::string::npos;
			});
		};
		ASSERT_NE(shown("task_list_content"), nullptr);
		ASSERT_TRUE(says("Taking it apart (25%)"));
		ASSERT_TRUE(says("score 5"));

		auto& trace = *scene.ecsWorld().getComponent<ecs::DecisionTrace>(colonist);
		scene.ecsWorld().getComponent<ecs::Action>(colonist)->elapsed = 7.5F;
		trace.options.front().score = 9.0F;
		frame();
		EXPECT_TRUE(says("Taking it apart (75%)"));
		EXPECT_TRUE(says("score 5")) << "the queue was built again with no decision made";

		trace.lastEvaluationTime = 2.0F;
		frame();
		EXPECT_TRUE(says("score 9"));
		scene.ecsWorld().getComponent<ecs::Action>(colonist)->clear();
		frame();
		EXPECT_TRUE(says("Idle"));
	}

	// The foundation tools' strip carries the tool picker beside the material cards. A material listed only under
	// <Wall> has no floor, so only the wall tool offers it.
	TEST_F(SceneLayout, TheHudHoldsTogetherWithEachDrawingModeOn) {
		const ShippedConstructionWith config("</Wall>", R"(<Material name="Material One">
			<costRatePerSquareMeter>2.0</costRatePerSquareMeter><workRatePerSquareMeter>540.0</workRatePerSquareMeter><hp>40.0</hp>
			<flammability>0.8</flammability><beauty>1.0</beauty><speedModifier>1.0</speedModifier>
			<pattern><palette><color>#808080FF</color></palette></pattern>
			<Preset name="Standard"><thicknessMeters>0.20</thicknessMeters><workMultiplier>6.0</workMultiplier>
				<costMultiplier>1.0</costMultiplier><hpMultiplier>1.0</hpMultiplier><insulation>0.4</insulation></Preset>
		</Material>)");
		ASSERT_TRUE(config.loaded);
		ASSERT_NE(assets::ConstructionRegistry::Get().getWallMaterial("Material One"), nullptr);
		HudScene& scene = openHud([](HudScene& opened) {
			opened.drawing().activateAreaTool(opened.drawing().foundations(), assets::DrawingMode::Rectangle);
		});
		frame();
		ASSERT_NE(shown("config_strip_tools"), nullptr);
		ASSERT_NE(shown("config_strip_tool_Rectangle"), nullptr);
		EXPECT_EQ(shown("config_strip_tool_Paint"), nullptr) << "no foundation is painted";
		EXPECT_EQ(shown("config_strip_brush"), nullptr);
		EXPECT_NE(shown("config_strip_card_Wood"), nullptr);
		EXPECT_EQ(shown("config_strip_card_Material One"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
		scene.drawing().activateAreaTool(scene.drawing().foundations(), assets::DrawingMode::Freeform);
		frame();
		ASSERT_NE(shown("config_strip_tools"), nullptr);
		EXPECT_EQ(shown("config_strip_card_Material One"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
		scene.drawing().activateWallTool();
		frame();
		EXPECT_NE(shown("config_strip_card_Material One"), nullptr);
		scene.drawing().activateAreaTool(scene.drawing().foundations(), assets::DrawingMode::Rectangle);
		frame();
		EXPECT_EQ(shown("config_strip_card_Material One"), nullptr);
	}

	// A card fires the pick with its tool, and the picked card follows the tool on.
	TEST_F(SceneLayout, ThePickerPicksItsToolAndMarksTheOneOn) {
		HudScene&  scene = openHud([](HudScene& opened) {
			 opened.drawing().activateAreaTool(opened.drawing().foundations(), assets::DrawingMode::Rectangle);
		 });
		const auto borderOf = [this](std::string_view id) {
			const sitka::Component* card = shown(id);
			return card != nullptr ? card->getStyle().borderWidth.value_or(0.0F) : 0.0F;
		};
		frame();
		EXPECT_GT(borderOf("config_strip_tool_Rectangle"), borderOf("config_strip_tool_Freeform"));
		press("config_strip_tool_Freeform");
		EXPECT_EQ(scene.modePicks(), std::vector<assets::DrawingMode>{assets::DrawingMode::Freeform});
		EXPECT_EQ(scene.drawing().status().mode, assets::DrawingMode::Freeform);
		frame();
		EXPECT_GT(borderOf("config_strip_tool_Freeform"), borderOf("config_strip_tool_Rectangle"));
		press("config_strip_tool_Rectangle");
		EXPECT_EQ(scene.modePicks().back(), assets::DrawingMode::Rectangle);
		EXPECT_TRUE(scene.drawing().isRectangleTool());
	}

	// A field's strip has the tool picker and its row direction, but no material: a field is made of nothing. The picker
	// goes on drawing a field.
	TEST_F(SceneLayout, AFieldsStripShowsItsRowsAndNoMaterials) {
		HudScene& scene = openHud([](HudScene& opened) {
			opened.drawing().activateAreaTool(opened.drawing().fields(), assets::DrawingMode::Rectangle);
		});
		const auto rowsRead = [this] {
			const auto* line = static_cast<const sitka::Text*>(shown("config_strip_readout_bottom"));
			return line != nullptr ? line->getText() : std::string{"(none)"};
		};
		frame();
		ASSERT_NE(shown("config_strip_tools"), nullptr);
		EXPECT_EQ(shown("config_strip_materials"), nullptr);
		EXPECT_EQ(rowsRead(), "Rows: -");
		EXPECT_EQ(lintEverywhere(), "");
		press("config_strip_tool_Freeform");
		frame();
		EXPECT_EQ(scene.drawing().areaUse(), AreaUse::Field);
		EXPECT_EQ(shown("config_strip_materials"), nullptr);
		EXPECT_EQ(rowsRead(), "Points: 0  Rows: -");
		EXPECT_EQ(shown("config_strip_brush"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
		press("config_strip_tool_Paint");
		frame();
		EXPECT_EQ(scene.drawing().status().mode, assets::DrawingMode::Paint);
		EXPECT_EQ(rowsRead(), "Rows: -");
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
		const float width = scene.drawing().status().brushWidthMeters;
		press("config_strip_brush_larger");
		EXPECT_GT(scene.drawing().status().brushWidthMeters, width);
		press("config_strip_brush_smaller");
		EXPECT_LE(scene.drawing().status().brushWidthMeters, width);
		press("config_strip_brush_Square");
		EXPECT_EQ(scene.drawing().status().brushShape, geometry::BrushShape::Square);
		press("config_strip_brush_Circle");
		EXPECT_EQ(scene.drawing().status().brushShape, geometry::BrushShape::Circle);
	}

	TEST_F(SceneLayout, AFieldsPanelRenamesItAndRemovesItOnASecondPress) {
		HudScene&						scene = openHud();
		const auto						outline = geometry::Ring{{0, 0}, {10000, 0}, {10000, 8000}, {0, 8000}};
		const fields::FieldStore::Added added = scene.fields().add(construction::test::landingFrame(), outline, 45'000);
		ASSERT_EQ(added.refusal, "");
		const auto nameShown = [this] { return shownWords("entity_info_name"); };
		const auto removeLabel = [this] {
			const auto* button = static_cast<const sitka::Button*>(shown("entity_action_remove_field"));
			return button != nullptr ? button->getLabel() : std::string{"(none)"};
		};
		scene.selection = FieldSelection{added.id};
		frame();
		frame();
		EXPECT_EQ(nameShown(), std::vector<std::string>{"Field 1"});
		const std::vector<std::string> rows = shownWords("entity_info_slots");
		EXPECT_NE(std::ranges::find(rows, "Area: 80.0 m\xC2\xB2"), rows.end());
		EXPECT_NE(std::ranges::find(rows, "Row direction: 45\xC2\xB0"), rows.end());
		EXPECT_EQ(lintEverywhere(), "");

		press("entity_action_turn_rows");
		EXPECT_EQ(scene.calls, std::vector<std::string>{"turn rows 1"});
		scene.fieldRowTurn = FieldRowTurn{.field = added.id, .rowMillidegrees = 60'000};
		frame();
		const std::vector<std::string> turned = shownWords("entity_info_slots");
		EXPECT_NE(std::ranges::find(turned, "Row direction: 60\xC2\xB0"), turned.end()) << "the rows as they turn, before they are set";
		scene.fieldRowTurn = FieldRowTurn{.field = added.id + 1, .rowMillidegrees = 60'000};
		frame();
		const std::vector<std::string> otherTurned = shownWords("entity_info_slots");
		EXPECT_NE(std::ranges::find(otherTurned, "Row direction: 45\xC2\xB0"), otherTurned.end()) << "another field's rows turn";
		scene.fieldRowTurn = FieldRowTurn{.field = added.id, .rowMillidegrees = 60'000};
		frame();
		scene.fieldRowTurn.reset();
		frame();
		const std::vector<std::string> letGo = shownWords("entity_info_slots");
		EXPECT_NE(std::ranges::find(letGo, "Row direction: 45\xC2\xB0"), letGo.end()) << "the turn was let go unset";

		press("entity_action_rename_field");
		frame();
		ASSERT_NE(shown("rename_field_name"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		for (const char letter : std::string(" east")) {
			platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = static_cast<char32_t>(letter)});
		}
		frame();
		press("rename_field_accept");
		frame();
		frame();
		EXPECT_EQ(shown("rename_field_name"), nullptr);
		EXPECT_EQ(scene.fields().get(added.id)->name, "Field 1 east");
		EXPECT_EQ(nameShown(), std::vector<std::string>{"Field 1 east"});

		press("entity_action_rename_field");
		frame();
		ASSERT_NE(shown("rename_field_name"), nullptr);
		platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = U'!'});
		platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = sitka::Key::Enter});
		platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = sitka::Key::Enter});
		frame();
		frame();
		EXPECT_EQ(shown("rename_field_name"), nullptr) << "Enter renames too";
		EXPECT_EQ(nameShown(), std::vector<std::string>{"Field 1 east!"});

		press("entity_action_remove_field");
		frame();
		EXPECT_NE(scene.fields().get(added.id), nullptr);
		EXPECT_EQ(removeLabel(), "Confirm removal");
		scene.selection.reset();
		frame();
		scene.selection = FieldSelection{added.id};
		frame();
		EXPECT_EQ(removeLabel(), "Remove field") << "selected again, it asks again";
		press("entity_action_remove_field");
		frame();
		press("entity_action_remove_field");
		frame();
		EXPECT_EQ(scene.fields().get(added.id), nullptr);
	}

	// Modify draws in Freeform whatever the foundation tool setting, so the strip shows no tool picker,
	// and no material cards: its Add and Subtract toggle instead.
	TEST_F(SceneLayout, ModifyShowsItsToggleAndNoToolPickerOrMaterials) {
		HudScene&  scene = openHud();
		const auto floor = construction::test::commitFoundation(
			scene.drawing().world(), construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 4.0F}, {0.0F, 4.0F}}), "Wood"
		);
		ASSERT_TRUE(floor.ok());
		UserSettings::Get().drawing.foundationMode = assets::DrawingMode::Rectangle;
		for (const bool subtract : {false, true}) {
			scene.drawing().activateModifyTool(floor.id);
			scene.drawing().setSubtractToggle(subtract);
			frame();
			ASSERT_NE(shown("construction_config_strip"), nullptr);
			EXPECT_NE(shown("config_strip_modify"), nullptr);
			EXPECT_NE(shown("config_strip_modify_Subtract"), nullptr);
			EXPECT_EQ(shown("config_strip_tools"), nullptr);
			EXPECT_EQ(shown("config_strip_tool_Rectangle"), nullptr);
			EXPECT_EQ(shown("config_strip_materials"), nullptr);
			EXPECT_EQ(lintEverywhere(), "");
		}
	}

	// A door or window preset thicker than the wall the tool is on is disabled while the pointer is on that wall. It is
	// picked from the strip, where the tool still holds the wall, and is enabled with no wall under the tool. No shipped
	// preset is over a shipped wall, so the config here has one more, 0.25 m, over the Standard wall's 0.20 m.
	TEST_F(SceneLayout, AnOpeningThicknessTheWallCannotTakeIsDisabledOnThatWallAndPickedFromTheStrip) {
		const ShippedConstructionWith config("<Type", "<Thickness name=\"Vault\"><thicknessMeters>0.25</thicknessMeters></Thickness>");
		ASSERT_TRUE(config.loaded);

		HudScene& scene = openHud([](HudScene& opened) {
			construction::ConstructionWorld& built = opened.drawing().world();
			const auto						 floor =
				construction::test::commitFoundation(built, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{-3.0F, -8.0F}, {3.0F, -8.0F}, {3.0F, -4.0F}, {-3.0F, -4.0F}}), "Wood");
			ASSERT_TRUE(floor.ok());
			built.setState(floor.id, construction::FoundationState::Built);
			const auto wall = built.commitSegment(construction::test::landingFrame(), {-2000, -6000}, {2000, -6000}, "Wood", "Standard", floor.id, built.version());
			ASSERT_TRUE(wall.ok());
			built.setSegmentState(wall.id, construction::FoundationState::Built);
			opened.drawing().activateOpeningTool("Door");
		});
		const auto enabled = [this](std::string_view id) {
			const sitka::Component* card = shown(id);
			return card != nullptr && card->isEnabledInTree();
		};
		const auto movePointerTo = [this](glm::vec2 windowPoint) {
			platform->push({.type = sitka::InputEvent::Type::PointerMove, .position = windowPoint});
			frame();
		};
		const auto centreOf = [this](std::string_view id) {
			const cedar::Rect bounds = shown(id)->screenBounds();
			return glm::vec2{bounds.x + (bounds.width * 0.5F), bounds.y + (bounds.height * 0.5F)} * app->uiLayoutScale();
		};
		const glm::vec2 onTheWorld{10.0F, 10.0F};
		movePointerTo(onTheWorld);
		ASSERT_NE(shown("config_strip_preset_Vault"), nullptr);
		EXPECT_TRUE(enabled("config_strip_preset_Vault")) << "the tool is on no wall yet";

		scene.pointToolAt({0.0F, -6.0F});
		frame();
		ASSERT_EQ(scene.drawing().status().openingThicknessesRefused, std::vector<std::string>{"Vault"});
		EXPECT_FALSE(enabled("config_strip_preset_Vault"));
		EXPECT_TRUE(enabled("config_strip_preset_Thick"));

		// The pointer goes to the strip and the tool is not moved: it holds the wall, and the card takes the click.
		movePointerTo(centreOf("config_strip_preset_Vault"));
		EXPECT_EQ(scene.drawing().status().openingThicknessesRefused, std::vector<std::string>{"Vault"});
		EXPECT_TRUE(enabled("config_strip_preset_Vault"));
		press("config_strip_preset_Vault");
		EXPECT_EQ(scene.drawing().status().openingThickness, "Vault");
		EXPECT_EQ(scene.drawing().status().message, "thicker than the wall");

		movePointerTo(onTheWorld);
		EXPECT_FALSE(enabled("config_strip_preset_Vault")) << "off the strip, the tool still on the wall";

		scene.pointToolAt({-20.0F, -30.0F});
		frame();
		EXPECT_TRUE(scene.drawing().status().openingThicknessesRefused.empty());
		EXPECT_TRUE(enabled("config_strip_preset_Vault"));
	}

	TEST_F(SceneLayout, TheHudHoldsTogetherWithTheWallToolOn) {
		openHud([](HudScene& opened) { opened.drawing().activateWallTool(); });
		frame();
		ASSERT_NE(shown("construction_config_strip"), nullptr);
		EXPECT_EQ(shown("config_strip_tools"), nullptr) << "the wall tool has no tool picker";
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
	}

	// Every tab, through the dialog's own tab bar. The panel is the height of its tallest tab that sets it, held on every
	// tab, and inside the cap; the tab scrolls only where the cap holds the panel shorter than that. Tasks and Log, lists
	// that grow with the colonist, and Inventory, whose lists scroll by themselves, fill the tab area the others set.
	TEST_F(SceneLayout, TheColonistDossierHoldsItsSizeOnEveryTabWithOnlyItsTabScrolling) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showColonistDetails(opened.entities().colonist); });
		const sitka::Ref<sitka::Rectangle> panel = dossierPanel();
		ASSERT_NE(panel.get(), nullptr);
		const float held = panel.get()->getSize().y;
		EXPECT_LT(held, kDialogMaxHeightShare * app->scenes().top()->ui().getCanvas().y) << "pinned to the cap on the reference";
		const ExpectedScrollbar tabScrolls{.id = "dossier_tab_area", .belowCanvasHeight = held / kDialogMaxHeightShare};
		const ExpectedScrollbar carriedScrolls{.id = "inventory_carried", .belowCanvasHeight = held / kDialogMaxHeightShare};
		const auto				panelSizes = [this, &panel] {
			 return everywhere([this, &panel](const WindowSize& window) {
				 (void)app::lintAt(*app, *platform, window.width, window.height);
				 const cedar::Vec2	  canvas = app->scenes().top()->ui().getCanvas();
				 const cedar::Vec2	  size = panel.get()->getSize();
				 std::vector<std::string> lines{std::format("{:g}x{:g}", size.x, size.y)};
				 if (size.x > (kDialogMaxWidthShare * canvas.x) + 0.5F || size.y > (kDialogMaxHeightShare * canvas.y) + 0.5F) {
					 lines.push_back(std::format("past the cap on a {:g}x{:g} canvas", canvas.x, canvas.y));
				 }
				 return lines;
			 });
		};
		std::string									firstSizes;
		static constexpr std::array<const char*, 9> kTabs{
			"dossier_bio",
			"dossier_needs",
			"dossier_skills",
			"dossier_social",
			"dossier_equipped",
			"dossier_inventory",
			"dossier_memory",
			"dossier_tasks",
			"dossier_log"
		};
		// The tabs fed from the colonist's inventory, memory and known work, each by the id its rows share.
		static const std::map<std::string_view, std::string_view> kRowIds{
			{"dossier_inventory", "inventory_pack_row"},
			{"dossier_memory", "memory_row"},
			{"dossier_tasks", "dossier_task_row"},
			{"dossier_needs", "mood_breakdown_row"},
			{"dossier_log", "thought_log_block"}
		};
		// The tabs that fill the room there is, which don't set the height.
		static const std::array<std::string_view, 3> kListTabs{"dossier_inventory", "dossier_tasks", "dossier_log"};
		// On the reference canvas, where the cap doesn't reach it, the tallest tab that sets the height fills the tab area exactly.
		float areaInside = 0.0F;
		float tallestTab = 0.0F;
		for (const char* tab : kTabs) {
			press(std::string("tab_") + tab);
			const auto* bar = static_cast<const sitka::TabBar*>(shown("dossier_tabs"));
			ASSERT_NE(bar, nullptr);
			ASSERT_EQ(bar->getSelectedId(), tab);
			const sitka::Component* area = shown("dossier_tab_area");
			ASSERT_NE(area, nullptr);
			ASSERT_EQ(area->getChildren().size(), 1U);
			const sitka::Component* view = app->scenes().top()->ui().find(area->getChildren().front());
			ASSERT_NE(view, nullptr);
			areaInside = area->getSize().y - area->getLayout().padding.vertical();
			if (std::ranges::find(kListTabs, std::string_view(tab)) == kListTabs.end()) {
				tallestTab = std::max(tallestTab, view->getSize().y);
			}
			if (const auto rows = kRowIds.find(tab); rows != kRowIds.end()) {
				ASSERT_GT(shownCount(rows->second), 0U) << "no rows on the " << tab << " tab";
			}
			if (std::string_view(tab) == "dossier_needs") {
				ASSERT_EQ(shownCount("mood_breakdown_need"), 4U) << "a row for each need costing something";
			}
			const std::string sizes = panelSizes();
			EXPECT_EQ(sizes.find("past the cap"), std::string::npos) << sizes;
			if (firstSizes.empty()) {
				firstSizes = sizes;
			} else {
				EXPECT_EQ(sizes, firstSizes) << "the panel moved on the " << tab << " tab";
			}
			EXPECT_EQ(lintEverywhere(), "") << "on the " << tab << " tab";
			EXPECT_EQ(unexpectedScrollbars({tabScrolls, carriedScrolls}), "") << "on the " << tab << " tab";
			EXPECT_NE(dossierPanel().get(), nullptr) << "after the sizes on the " << tab << " tab";
		}
		EXPECT_NEAR(areaInside, tallestTab, 1.0F) << "the tab area against its tallest tab that sets the height";
	}

	// Needs that fall under the open dossier grow its Needs tab and leave the panel as it opened. Then the entity
	// panel's Details again while it's open, for that colonist and then for another: the content follows to the Bio tab at
	// the top, the panel keeps the size it opened with. Closed through its own button and opened again, it measures afresh.
	TEST_F(SceneLayout, TheColonistDossierHoldsItsSizeAsItsDataGrowsAndWhenOpenedAgainWhileOpen) {
		const auto setNeeds = [](HudScene& scene, float value) {
			for (ecs::Need& need : scene.ecsWorld().getComponent<ecs::NeedsComponent>(scene.entities().colonist)->all()) {
				need.value = value;
			}
			scene.ecsWorld().getSystem<ecs::MoodSystem>().update(0.0F);
		};
		HudScene& scene = openHud([&setNeeds](HudScene& opened) {
			setNeeds(opened, 100.0F);
			opened.hud().showColonistDetails(opened.entities().colonist);
		});
		const sitka::Ref<sitka::Rectangle> panel = dossierPanel();
		ASSERT_NE(panel.get(), nullptr);
		const cedar::Vec2 opened = panel.get()->getSize();
		const auto			   settle = [this] {
			for (int tick = 0; tick < kModelFillFrames; ++tick) {
				frame();
			}
		};
		const auto title = [this] {
			const auto* dossier = static_cast<const sitka::Dialog*>(shown("colonist_dossier"));
			return dossier != nullptr ? dossier->getTitle() : std::string{};
		};

		press("tab_dossier_needs");
		const std::size_t rows = shownCount("mood_breakdown_need");
		setNeeds(scene, 5.0F);
		settle();
		ASSERT_GT(shownCount("mood_breakdown_need"), rows) << "lower needs grow the Needs tab, so a re-measure would change the height";
		EXPECT_EQ(panel.get()->getSize().x, opened.x);
		EXPECT_EQ(panel.get()->getSize().y, opened.y) << "with lower needs";
		sitka::Component* area = shown("dossier_tab_area");
		ASSERT_NE(area, nullptr);
		area->scrollTo({0.0F, 1.0e6F});
		ASSERT_GT(area->getScroll().y, 0.0F) << "the grown Needs tab scrolls in the held size";

		scene.hud().showColonistDetails(scene.entities().colonist);
		settle();
		EXPECT_EQ(panel.get()->getSize().x, opened.x);
		EXPECT_EQ(panel.get()->getSize().y, opened.y) << "for the same colonist";
		const auto* bar = static_cast<const sitka::TabBar*>(shown("dossier_tabs"));
		ASSERT_NE(bar, nullptr);
		EXPECT_EQ(bar->getSelectedId(), "dossier_bio");
		area = shown("dossier_tab_area");
		ASSERT_NE(area, nullptr);
		EXPECT_EQ(area->getScroll().y, 0.0F);

		scene.hud().showColonistDetails(scene.entities().newcomer);
		settle();
		EXPECT_EQ(title(), "Grace Hopper");
		EXPECT_EQ(panel.get()->getSize().x, opened.x);
		EXPECT_EQ(panel.get()->getSize().y, opened.y) << "for another colonist";
		EXPECT_EQ(lintEverywhere(), "");

		press("dossier_close");
		EXPECT_EQ(shown("colonist_dossier"), nullptr);
		scene.hud().showColonistDetails(scene.entities().colonist);
		settle();
		const sitka::Ref<sitka::Rectangle> reopened = dossierPanel();
		ASSERT_NE(reopened.get(), nullptr);
		EXPECT_EQ(title(), "Ada Lovelace");
		EXPECT_GT(reopened.get()->getSize().y, opened.y) << "with room for the grown Needs tab";
	}

	// Whatever a slot is set to, the figure, the boxes, and the sidebar stay where they are.
	TEST_F(SceneLayout, TheEquippedTabSetsTheSlotPressedAndMovesNothing) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showColonistDetails(opened.entities().colonist); });
		press("tab_dossier_equipped");
		frame();
		ecs::World&				world = scene.ecsWorld();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(world);
		const auto				ticksOf = [&](assets::ClothingSlot slot) {
			 return colony.clothingOf(scene.entities().colonist).slots[static_cast<std::size_t>(slot)];
		};
		const auto places = [this] {
			std::vector<float> found;
			for (const char* id : {"equipped_figure", "slot_Head", "slot_Underwear", "equipped_sidebar", "equipped_copy", "equipped_conditions"}) {
				const cedar::Rect box = shown(id)->screenBounds();
				found.insert(found.end(), {box.x, box.y, box.width, box.height});
			}
			return found;
		};
		const std::vector<float> before = places();
		EXPECT_EQ(shown("slot_types"), nullptr) << "on Auto there is no tree";

		press("slot_Outerwear");
		sitka::Component* choices = shown("slot_choices");
		ASSERT_NE(choices, nullptr);
		choices->getContext()->find(choices->getChildren()[1])->focus();
		platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = sitka::Key::Enter});
		platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = sitka::Key::Enter});
		frame();
		ASSERT_TRUE(ticksOf(assets::ClothingSlot::Outerwear).has_value());
		press("type_Coats_box");
		EXPECT_EQ(ticksOf(assets::ClothingSlot::Outerwear)->stateOf({.branches = {"Coats"}, .garment = {}}), outfits::TickState::Unticked);
		EXPECT_EQ(shown("type_LongCoat"), nullptr) << "folded";
		press("type_Coats_fold");
		ASSERT_NE(shown("type_LongCoat_box"), nullptr);
		EXPECT_EQ(places(), before);
		shown("type_LongCoat_box")->focus();
		press("type_Coats_fold");
		EXPECT_EQ(shown("type_LongCoat"), nullptr);
		EXPECT_TRUE(shown("type_Coats_box")->isFocused()) << "its row folded away with the focus on it";

		const outfits::OutfitId winter = colony.createOutfit("A very long name for a winter outfit indeed");
		colony.setSlot(winter, assets::ClothingSlot::Head, outfits::TypeTicks::startOf(assets::ClothingSlot::Head));
		colony.assign(scene.entities().colonist, winter);
		press("slot_Head");
		press("tab_dossier_inventory");
		press("tab_dossier_equipped");
		frame();
		EXPECT_EQ(places(), before);
	}

	TEST_F(SceneLayout, TheEquippedTabOpensItsColonistsConditions) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showColonistDetails(opened.entities().colonist); });
		press("tab_dossier_equipped");
		frame();
		EXPECT_EQ(static_cast<const sitka::Button*>(shown("equipped_conditions"))->getLabel(), "Ada Lovelace's conditions");
		press("equipped_conditions");
		frame();
		frame();
		ASSERT_NE(shown("conditions_whose"), nullptr);
		EXPECT_EQ(static_cast<const sitka::Select*>(shown("conditions_whose"))->getSelectedLabel(), "Ada Lovelace");
		scene.hud().hideConditions();
		frame();
		EXPECT_NE(shown("equipped_conditions"), nullptr) << "the details are still open";

		const std::string name = "Wilhelmina Bartholomew-Maximilian Featherstonehaugh";
		const ecs::EntityID wilhelmina = scene.addColonist(name);
		scene.hud().showColonistDetails(wilhelmina);
		press("tab_dossier_equipped");
		frame();
		const std::string& label = static_cast<const sitka::Button*>(shown("equipped_conditions"))->getLabel();
		EXPECT_TRUE(label.starts_with("Wilhelmina") && label.ends_with("...'s conditions")) << label;
		EXPECT_EQ(lintEverywhere(), "");
		press("equipped_conditions");
		frame();
		frame();
		const std::string whose = static_cast<const sitka::Select*>(shown("conditions_whose"))->getSelectedLabel();
		EXPECT_TRUE(whose.starts_with("Wilhelmina") && whose.ends_with("...")) << whose;
		const cedar::Rect field = shown("conditions_whose")->screenBounds();
		restAt({field.x + (field.width * 0.5F), field.y + (field.height * 0.5F)});
		EXPECT_EQ(hoverWords(), std::vector<std::string>{name});
	}

	// Long names are cut where they'd run out of their box, and whole in the hover. A garment's name and the reason under it
	// have two lines each before they move the choices.
	TEST_F(SceneLayout, TheEquippedTabHoldsLongNames) {
		const std::string name = "A very long name for a winter outfit indeed";
		HudScene&		  scene = openHud([&name](HudScene& opened) {
			outfits::ColonyOutfits& colony = *ecs::colonyOutfits(opened.ecsWorld());
			const outfits::OutfitId winter = colony.createOutfit(name);
			colony.setSlot(winter, assets::ClothingSlot::Outerwear, outfits::TypeTicks::startOf(assets::ClothingSlot::Outerwear));
			colony.assign(opened.entities().colonist, winter);
			opened.hud().showColonistDetails(opened.entities().colonist);
		});
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID colonist = scene.entities().colonist;
		press("tab_dossier_equipped");
		press("slot_Outerwear");
		frame();
		const auto middleOf = [](const sitka::Component& component) {
			const cedar::Rect box = component.screenBounds();
			return cedar::Vec2{box.x + (box.width * 0.5F), box.y + (box.height * 0.5F)};
		};
		const auto* outfit = static_cast<const sitka::Select*>(shown("equipped_outfit"));
		ASSERT_NE(outfit, nullptr);
		EXPECT_TRUE(outfit->getSelectedLabel().ends_with("...")) << outfit->getSelectedLabel();
		EXPECT_EQ(lintEverywhere(), "");
		restAt(middleOf(*shown("equipped_outfit")));
		EXPECT_EQ(hoverWords(), std::vector<std::string>{name});
		restAt(middleOf(*childrenOf(*shown("slot_choices")).front()));
		EXPECT_EQ(hoverWords(), std::vector<std::string>{name + ": All outerwear, Nothing"});
		press("equipped_outfit");
		frame();
		ASSERT_TRUE(static_cast<const sitka::Select*>(shown("equipped_outfit"))->isOpen());
		EXPECT_EQ(lintEverywhere(), "");
		press("equipped_outfit");

		const auto choicesTop = [this] { return shown("slot_choices")->screenBounds().y; };
		const float before = choicesTop();
		const ecs::EntityID owner = scene.addColonist("Bartholomew-Maximilian");
		ecs::dressIn(world, colonist, ecs::WornLooks{{{.defName = "PaddedJacket", .material = "MaterialOne"}}});
		ecs::setOwner(world, ecs::wornItems(*world.getComponent<ecs::Inventory>(colonist)).front(), owner);
		outfits::BySlot<outfits::SlotAnswer> answers;
		answers[static_cast<std::size_t>(assets::ClothingSlot::Outerwear)].notWorn = outfits::NotWorn{
			.askedBy = {.from = outfits::AskedFrom::Assigned, .condition = {}}, .why = outfits::WhyNot::SomebodyElses, .owner = owner
		};
		ecs::keepSlotAnswers(world, colonist, answers);
		press("tab_dossier_inventory");
		press("tab_dossier_equipped");
		frame();
		const auto lines = [this](const char* id) { return static_cast<const sitka::Text*>(shown(id))->measureExtent().lines; };
		ASSERT_NE(shown("slot_issue"), nullptr);
		EXPECT_EQ(lines("slot_text"), 2);
		EXPECT_EQ(lines("slot_issue"), 2);
		EXPECT_EQ(choicesTop(), before);
	}

	// A full pack and several hundred things owned elsewhere scroll inside the Inventory tab: the panel and the tab area stay
	// as they were, the load stays in view, and only the owned things in view have a row, whichever they are. A press on a
	// place closes it, and another opens it.
	TEST_F(SceneLayout, TheInventoryTabScrollsItsListsAndBuildsOnlyTheOwnedRowsInView) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showColonistDetails(opened.entities().colonist); });
		const float held = dossierPanel().get()->getSize().y;
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID colonist = scene.entities().colonist;
		ecs::Inventory&		pack = *world.getComponent<ecs::Inventory>(colonist);
		for (const char* item : {"AxePrimitive", "Granite", "Basalt", "Sandstone", "RiverCobble"}) {
			ASSERT_EQ(addItem(world, pack, item, 1), 1U) << item;
		}
		pack.leftHand = ecs::stackOf(world, "AxePrimitive");
		pack.rightHand = ecs::ItemStack{.defName = "Granite", .quantity = 1};
		storeAxesOf(world, scene.entities().storageContainer, colonist, 400, 2);
		const auto rowsFillTheView = [this] {
			const float rowHeight = shown("owned_thing")->getSize().y;
			// All but the place's heading, and a row that only shows in part.
			EXPECT_GE(static_cast<float>(shownCount("owned_thing") + 2U) * rowHeight, shown("owned_list")->getSize().y);
		};

		press("tab_dossier_inventory");
		rowsFillTheView();
		frame();
		frame();
		EXPECT_EQ(shownWords("inventory_left_hand"), (std::vector<std::string>{"Left hand", "Primitive Axe"}));
		EXPECT_EQ(shownWords("inventory_right_hand"), (std::vector<std::string>{"Right hand", "Granite"}));
		EXPECT_EQ(shownCount("inventory_pack_row"), 10U);
		EXPECT_EQ(dossierPanel().get()->getSize().y, held);
		EXPECT_EQ(shown("dossier_tab_area")->getScrollMax().y, 0.0F) << "the lists scroll, not the tab";
		const cedar::Rect area = shown("dossier_tab_area")->screenBounds();
		const cedar::Rect load = shown("inventory_load")->screenBounds();
		EXPECT_LE(load.y + load.height, area.y + area.height + 0.5F);
		EXPECT_EQ(static_cast<const sitka::Text*>(shown("owned_total"))->getText(), "800") << "things, not rows";
		EXPECT_EQ(shownWords("owned_thing").back(), "x2");

		sitka::Component* list = shown("owned_list");
		ASSERT_NE(list, nullptr);
		EXPECT_GT(list->getScrollMax().y, 10.0F * list->getSize().y);
		const auto onlyThoseInView = [this, &rowsFillTheView] {
			rowsFillTheView();
			const cedar::Rect bounds = shown("owned_list")->screenBounds();
			std::size_t		  inView = shownCount("owned_thing");
			EXPECT_GT(inView, 3U);
			EXPECT_LT(static_cast<float>(inView), (bounds.height / 10.0F)) << "rows past what's in view";
		};
		onlyThoseInView();
		const cedar::Rect view = list->screenBounds();
		// At the right of a short name, where there is no text under the wheel.
		sitka::Context&	  top = app->scenes().top()->ui();
		const cedar::Vec2 wheelAt{(view.x + (0.8F * view.width)) * app->uiLayoutScale(), (view.y + (0.5F * view.height)) * app->uiLayoutScale()};
		(void)top.dispatch({.type = sitka::InputEvent::Type::PointerMove, .position = wheelAt});
		EXPECT_TRUE(top.dispatch({.type = sitka::InputEvent::Type::Scroll, .position = wheelAt, .scroll = {0.0F, -1000.0F}}));
		frame();
		frame();
		EXPECT_EQ(shown("owned_list")->getScroll().y, shown("owned_list")->getScrollMax().y);
		onlyThoseInView();
		const cedar::Rect row = shown("owned_thing")->screenBounds();
		EXPECT_GE(row.y + row.height, view.y) << "the rows went with the scroll";
		EXPECT_LE(row.y, view.y + view.height);
		EXPECT_EQ(lintEverywhere(), "");

		list = shown("owned_list");
		list->scrollTo({0.0F, 0.0F});
		frame();
		const std::string place = "owned_place_" + std::to_string(scene.entities().storageContainer);
		press(place);
		frame();
		EXPECT_EQ(shownCount("owned_thing"), 0U);
		EXPECT_EQ(shown("owned_list")->getScrollMax().y, 0.0F);
		press(place);
		frame();
		frame();
		onlyThoseInView();
	}

	// With the owned list scrolled down, something new above the top line moves the scroll by as much, so what is read stays
	// where it is, and a list that ends above the scroll has its rows in the same frame.
	TEST_F(SceneLayout, TheOwnedListStaysWhereItIsReadWhenItChanges) {
		HudScene&			scene = openHud([](HudScene& opened) { opened.hud().showColonistDetails(opened.entities().colonist); });
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID colonist = scene.entities().colonist;
		const ecs::EntityID store = scene.entities().storageContainer;
		storeAxesOf(world, store, colonist, 200, 2);
		press("tab_dossier_inventory");
		frame();
		sitka::Component* list = shown("owned_list");
		ASSERT_NE(list, nullptr);
		const float line = shown("owned_thing")->getSize().y;
		list->scrollTo({0.0F, 50.5F * line});
		frame();

		// One fewer of a kind changes its row's count and moves nothing; the last of one takes its row from over what is read.
		const std::vector<ecs::ItemStack> stored = world.getComponent<ecs::Inventory>(store)->items;
		ecs::setOwner(world, stored[0].uniqueItem, ecs::kInvalidEntity);
		frame();
		EXPECT_FLOAT_EQ(shown("owned_list")->getScroll().y, 50.5F * line);
		ecs::setOwner(world, stored[1].uniqueItem, ecs::kInvalidEntity);
		frame();
		EXPECT_FLOAT_EQ(shown("owned_list")->getScroll().y, 49.5F * line);
		ecs::setOwner(world, stored[0].uniqueItem, colonist);
		frame();
		EXPECT_FLOAT_EQ(shown("owned_list")->getScroll().y, 50.5F * line);

		// Her own container comes before the others: a heading and three rows over what is read.
		const ecs::EntityID chest = world.createEntity();
		world.addComponent<ecs::Appearance>(chest, ecs::Appearance{"StorageBox"});
		world.addComponent<ecs::Inventory>(chest, ecs::Inventory{});
		ecs::setOwner(world, chest, colonist);
		storeAxesOf(world, chest, colonist, 3, 2);
		frame();
		EXPECT_FLOAT_EQ(shown("owned_list")->getScroll().y, 54.5F * line);
		world.destroyEntity(chest);
		frame();
		EXPECT_FLOAT_EQ(shown("owned_list")->getScroll().y, 50.5F * line);

		shown("owned_list")->scrollTo({0.0F, 1.0e6F});
		frame();
		for (std::size_t index = 80; index < stored.size(); ++index) {
			ecs::setOwner(world, stored[index].uniqueItem, ecs::kInvalidEntity);
		}
		frame();
		list = shown("owned_list");
		EXPECT_EQ(list->getScroll().y, list->getScrollMax().y);
		EXPECT_GE(static_cast<float>(shownCount("owned_thing") + 1U) * line, list->getSize().y);
	}

	// The wheel the ui takes never reaches the world: over the dossier and over the open task list it is the ui's, and
	// on the world beside them it is left for GameScene to zoom with.
	TEST_F(SceneLayout, TheWheelIsTheUisOverTheDossierAndTheTaskListAndTheWorldsBesideThem) {
		openHud([](HudScene& opened) { opened.hud().showColonistDetails(opened.entities().colonist); });
		press("tasks_header");
		const sitka::Context& context = app->scenes().top()->ui();
		const float		   scale = app->uiLayoutScale();
		// The ui reads the wheel at the pointer's last move, so the pointer goes there first.
		const auto wheelTakenAt = [&](cedar::Vec2 uiPoint) {
			const glm::vec2 point{uiPoint.x * scale, uiPoint.y * scale};
			sitka::Context&	top = app->scenes().top()->ui();
			(void)top.dispatch({.type = sitka::InputEvent::Type::PointerMove, .position = point});
			return top.dispatch({.type = sitka::InputEvent::Type::Scroll, .position = point, .scroll = {0.0F, 1.0F}});
		};
		const auto centerOf = [this](std::string_view id) {
			const sitka::Component* component = shown(id);
			EXPECT_NE(component, nullptr) << id;
			const cedar::Rect bounds = component != nullptr ? component->screenBounds() : cedar::Rect{};
			return cedar::Vec2{bounds.x + (bounds.width * 0.5F), bounds.y + (bounds.height * 0.5F)};
		};
		const sitka::Ref<sitka::Rectangle> panel = dossierPanel();
		ASSERT_NE(panel.get(), nullptr);
		const cedar::Rect		 panelBounds = panel.get()->screenBounds();
		EXPECT_TRUE(wheelTakenAt({panelBounds.x + (panelBounds.width * 0.5F), panelBounds.y + (panelBounds.height * 0.5F)}));
		EXPECT_TRUE(wheelTakenAt(centerOf("tasks_scroll")));

		std::optional<cedar::Vec2> bare;
		for (float y = 0.0F; y < context.getCanvas().y && !bare; y += 8.0F) {
			for (float x = 0.0F; x < context.getCanvas().x && !bare; x += 8.0F) {
				if (!context.hitTest({x, y}).valid()) {
					bare = cedar::Vec2{x, y};
				}
			}
		}
		ASSERT_TRUE(bare.has_value()) << "no world showing beside the panels";
		EXPECT_FALSE(wheelTakenAt(*bare));
	}

	// A wheel turned over a gap in a scrolling pane, clear of what is in it, scrolls it. Each is held to under half its
	// content's height, so that it has somewhere to scroll.
	TEST_F(SceneLayout, TheWheelScrollsAPaneFromBetweenWhatIsInIt) {
		const auto scrollsFromAGap = [this](std::string_view id) {
			SCOPED_TRACE(id);
			frame();
			sitka::Component* pane = shown(id);
			ASSERT_NE(pane, nullptr);
			pane->setMaxSize({sitka::kAuto, (pane->getSize().y - emptyUnder(*pane)) * 0.45F});
			frame();
			frame();
			ASSERT_GT(pane->getScrollMax().y, 0.0F);
			sitka::Context&				top = app->scenes().top()->ui();
			const cedar::Rect			box = pane->screenBounds();
			std::optional<cedar::Vec2> gap;
			for (float y = box.y + 1.0F; y < box.bottom() && !gap; y += 1.0F) {
				for (float x = box.x + 1.0F; x < box.right() && !gap; x += 2.0F) {
					bool onScrollbar = false;
					const sitka::Component* hit = top.find(top.hitTest({x, y}, &onScrollbar));
					bool inside = false;
					for (const sitka::Component* above = hit; above != nullptr && above != pane; above = above->parent().get()) {
						inside = inside || above->parent().get() == pane;
					}
					if (!onScrollbar && !inside) {
						gap = cedar::Vec2{x, y};
					}
				}
			}
			ASSERT_TRUE(gap.has_value());
			platform->clock().advance(1.0); // past the time a wheel stays with the scroller it began on
			const double	time = platform->clock().now();
			const glm::vec2 point = glm::vec2{gap->x, gap->y} * app->uiLayoutScale();
			(void)top.dispatch({.type = sitka::InputEvent::Type::PointerMove, .time = time, .position = point});
			(void)top.dispatch({.type = sitka::InputEvent::Type::Scroll, .time = time, .position = point, .scroll = {0.0F, -1.0F}});
			EXPECT_GT(pane->getScroll().y, 0.0F);
		};

		go(scenes::Settings.name);
		scrollsFromAGap("settings_list");
		go(scenes::PartySelect.name);
		scrollsFromAGap("roster_list");
		scrollsFromAGap("dossier_content");
		go(scenes::WorldCreator.name);
		scrollsFromAGap("parameters");
		app->scenes().add(kFailureScene, [] { return std::make_unique<FailureScene>(); });
		go(kFailureScene);
		scrollsFromAGap("load_failure_messages");
		app->scenes().add(kLandingScene, [] { return std::make_unique<LandingDetailsScene>(); });
		go(kLandingScene);
		scrollsFromAGap("landing_details");

		HudScene&			scene = openHud();
		GameUI&				hud = scene.hud();
		const ecs::EntityID ada = scene.entities().colonist;
		auto*				stored = scene.ecsWorld().getComponent<ecs::Inventory>(scene.entities().storageContainer);
		for (const char* item : {"Stick", "SmallStone", "PlantFiber", "Wood"}) {
			addItem(*stored, item, 1);
		}
		press("resources_header");
		press("tasks_header");
		hud.toggleTaskList();
		press("tab_log");
		// Past the storage panel's half second refresh.
		for (int tick = 0; tick < 40; ++tick) {
			frame();
		}
		for (const char* id : {"resources_scroll", "tasks_scroll", "task_list_content", "entity_info_log"}) {
			scrollsFromAGap(id);
		}
		scene.selection = FurnitureSelection{.entityId = scene.entities().storageContainer, .defName = "StorageBox", .point = {}, .isPackaged = false};
		frame();
		scrollsFromAGap("container_current_list");
		hud.showStorageContents(scene.entities().storageContainer, "StorageBox", "Stick");
		frame();
		scrollsFromAGap("contents_rows");
		hud.hideStorageConfigDialog();
		scene.selection.reset();
		frame();
		hud.showColonistDetails(ada);
		frame();
		scrollsFromAGap("dossier_tab_area");
		press("tab_dossier_equipped");
		scrollsFromAGap("equipped_sidebar");
		hud.hideColonistDetails();
		hud.showCraftingDialog(scene.entities().station, "CraftingArea");
		frame();
		for (const char* id : {"crafting_recipes", "crafting_details", "crafting_queue"}) {
			scrollsFromAGap(id);
		}
		hud.hideCraftingDialog();
		hud.showStorageConfigDialog(scene.entities().storageContainer, "StorageBox");
		frame();
		scrollsFromAGap("configuration_rows");
		hud.hideStorageConfigDialog();
		hud.showWorkPriorities();
		frame();
		press("work_filter");
		scrollsFromAGap("filter_colonists");
		hud.hideWorkPriorities();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(scene.ecsWorld());
		for (const char* name : {"Winter", "Summer", "Pyjamas"}) {
			colony.createOutfit(name);
		}
		const std::string row =
			"condition_" + std::to_string(static_cast<std::uint32_t>(*colony.addCondition(ada, {.definition = "sleep"})));
		hud.showConditions(ada);
		frame();
		frame();
		press("conditions_copy");
		scrollsFromAGap("copy_clothing_names");
		hud.hideConditions();
		hud.showConditions(ada);
		frame();
		frame();
		press(row + "_outfits");
		scrollsFromAGap("condition_outfit_names");
	}

	// A long log neither grows the dossier nor moves it: it opens at the size it opened at with a short one, and its Log
	// tab shows the newest page of notable thoughts until "Show older" adds the next.
	TEST_F(SceneLayout, TheColonistDossierIsTheSameSizeWithALongLogAndPagesIt) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showColonistDetails(opened.entities().colonist); });
		const sitka::Ref<sitka::Rectangle> panel = dossierPanel();
		ASSERT_NE(panel.get(), nullptr);
		const cedar::Vec2 shortLog = panel.get()->getSize();
		press("dossier_close");

		// Each one a thought of its own: a major one with no mood effect is never held, so nothing folds.
		const std::size_t kSightings = kThoughtLogPage + 10;
		auto&			  thoughts = scene.ecsWorld().getSystem<ecs::ThoughtSystem>();
		for (std::size_t sighting = 0; sighting < kSightings; ++sighting) {
			thoughts.create({.colonist = scene.entities().colonist, .eventType = scene.thoughtType("saw_something_new")});
		}
		scene.hud().showColonistDetails(scene.entities().colonist);
		for (int tick = 0; tick < kModelFillFrames; ++tick) {
			frame();
		}
		const sitka::Ref<sitka::Rectangle> reopened = dossierPanel();
		ASSERT_NE(reopened.get(), nullptr);
		EXPECT_EQ(reopened.get()->getSize().x, shortLog.x);
		EXPECT_EQ(reopened.get()->getSize().y, shortLog.y) << "with a long log";

		press("tab_dossier_log");
		EXPECT_EQ(reopened.get()->getSize().y, shortLog.y) << "on the Log tab";
		EXPECT_EQ(shownCount("thought_log_block"), kThoughtLogPage);
		sitka::Component* area = shown("dossier_tab_area");
		ASSERT_NE(area, nullptr);
		area->scrollTo({0.0F, 1.0e6F});
		press("thought_log_older");
		// The sightings, the night on the ground and the bottled-up stack; the hunger has no mood effect and isn't major.
		EXPECT_EQ(shownCount("thought_log_block"), kSightings + 2);
		EXPECT_EQ(shown("thought_log_older"), nullptr);
		EXPECT_EQ(reopened.get()->getSize().y, shortLog.y) << "after Show older";
		EXPECT_EQ(lintEverywhere(), "");
	}

	TEST_F(SceneLayout, TheCraftingDialogHoldsTogether) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showCraftingDialog(opened.entities().station, "CraftingArea"); });
		ASSERT_TRUE(scene.hud().isCraftingDialogVisible());
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
		EXPECT_TRUE(scene.hud().isCraftingDialogVisible());
	}

	TEST_F(SceneLayout, TheStorageDialogHoldsTogether) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showStorageConfigDialog(opened.entities().storageContainer, "StorageBox"); });
		ASSERT_TRUE(scene.hud().isStorageConfigVisible());
		EXPECT_EQ(lintEverywhere(), "");
		// A Storage Box holds more items than the dialog has rows for.
		EXPECT_EQ(unexpectedScrollbars({{.id = "configuration_rows"}}), "");
		EXPECT_TRUE(scene.hud().isStorageConfigVisible());
	}

	// A colony of 20 is wider than the smallest canvas, so there it scrolls both ways.
	TEST_F(SceneLayout, TheWorkTableHoldsTogether) {
		HudScene& scene = openHud([](HudScene& opened) {
			for (int index = 0; index < 18; ++index) {
				opened.addColonist("Bartholomew Okafor");
			}
			opened.hud().showWorkPriorities();
		});
		ASSERT_TRUE(scene.hud().isWorkPrioritiesVisible());
		EXPECT_EQ(shown("cell_supply_workbenches_everyone"), nullptr) << "nothing to do there";
		press("work_show_all");
		frame();
		ASSERT_NE(shown("cell_supply_workbenches_everyone"), nullptr);
		// A big colony's numbers with each reason a row can give, all but the last of them whole.
		using Tone = WorkPrioritiesModel::Tone;
		const std::vector<std::tuple<std::string_view, std::string, Tone>> reasons{
			{"food", "Nobody allowed", Tone::Critical},
			{"crafting", "Missing Plant Fiber", Tone::Warning},
			{"construction", "Not ready yet", Tone::Quiet},
			{"gathering", "Nobody allowed has seen it", Tone::Warning},
			{"hauling", "Nobody can reach it", Tone::Warning},
			{"recreation", "Missing Plant Fiber, Small Stone, Stick, Wood", Tone::Warning},
		};
		for (const auto& [row, status, tone] : reasons) {
			auto& numbers = *static_cast<WorkRowNumbers*>(shown("numbers_" + std::string(row)));
			numbers.show(
				{.open = 13146, .doneTenths = 4806, .trend = {0, 9000, 13146}, .allowed = 20, .idle = 20, .status = status, .tone = tone}
			);
			nlohmann::json node;
			numbers.describe(node);
			const std::string written = node["statusShown"];
			if (row == "recreation") {
				EXPECT_TRUE(written.starts_with("Missing Plant Fiber")) << written;
				EXPECT_TRUE(written.ends_with("...")) << written;
			} else {
				EXPECT_EQ(written, status);
			}
		}
		// The table's own: a roster this long runs under the selected colonist's panel behind it.
		std::string		   found;
		std::istringstream lines(lintEverywhere());
		for (std::string line; std::getline(lines, line);) {
			if (line.find("work_priorities") != std::string::npos) {
				found += line + "\n";
			}
		}
		EXPECT_EQ(found, "");
		EXPECT_TRUE(scene.hud().isWorkPrioritiesVisible());
	}

	// A colony with more conditions, outfits, and colonists than there is room for, every row with two outfits and a colonist's
	// with differences: the lists scroll, and nothing else does.
	TEST_F(SceneLayout, TheConditionsScreenHoldsTogetherFull) {
		HudScene& scene = openHud([](HudScene& opened) {
			outfits::ColonyOutfits&		   colony = *ecs::colonyOutfits(opened.ecsWorld());
			std::vector<outfits::OutfitId> made;
			for (int index = 0; index < 30; ++index) {
				made.push_back(colony.createOutfit(std::format("Warm clothes for the far north {}", index)));
			}
			colony.renameOutfit(made.front(), std::string(28, 'W'));
			for (std::size_t index = 0; index < 28; ++index) {
				const std::vector<assets::WorkRow>& rows = ecs::testing::shippedEntries().workRows;
				colony.addCondition({.definition = "activity", .work = rows[index % rows.size()].id, .outfits = {made[index], made[index + 1]}});
			}
			const outfits::ConditionId hours = colony.addCondition({.definition = "time", .fromHour = 22.0, .toHour = 6.0});
			colony.moveCondition(hours, 0);
			colony.addCondition({.definition = "always", .outfits = {made.front()}});
			for (int index = 0; index < 18; ++index) {
				opened.addColonist("Bartholomew Okafor");
			}
			const ecs::EntityID ada = opened.entities().colonist;
			colony.setOutfits(ada, hours, {made.front(), made.back()});
			colony.addCondition(ada, {.definition = "sleep", .outfits = {made.back()}});
			opened.hud().showConditions(ada);
		});
		ASSERT_TRUE(scene.hud().isConditionsVisible());
		// Its own: a roster this long runs under the selected colonist's panel behind it.
		const auto conditionsOnly = [](const std::string& everything) {
			std::string		   found;
			std::istringstream lines(everything);
			for (std::string line; std::getline(lines, line);) {
				if (line.find("condition") != std::string::npos) {
					found += line + "\n";
				}
			}
			return found;
		};
		// With what `opener` opens, which has `inside` in it.
		const auto holdsTogetherOver = [&](const std::string& opener, std::string_view inside) {
			SCOPED_TRACE(opener);
			press(opener);
			frame();
			ASSERT_NE(shown(inside), nullptr);
			EXPECT_EQ(conditionsOnly(lintEverywhere()), "");
			EXPECT_EQ(
				conditionsOnly(unexpectedScrollbars({{.id = "conditions_rows"}, {.id = "condition_outfit_names"}, {.id = "copy_clothing_names"}})), ""
			);
			EXPECT_NE(shown(inside), nullptr);
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = sitka::Key::Escape});
			platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = sitka::Key::Escape});
			frame();
			frame();
			ASSERT_EQ(shown(inside), nullptr);
		};
		EXPECT_EQ(conditionsOnly(lintEverywhere()), "");
		EXPECT_EQ(conditionsOnly(unexpectedScrollbars({{.id = "conditions_rows"}})), "");
		holdsTogetherOver("conditions_copy", "copy_clothing_do");

		// Everything that opens over the colony's.
		scene.hud().showConditions();
		frame();
		frame();
		const outfits::ConditionId first = ecs::colonyOutfits(scene.ecsWorld())->conditions().front().id;
		const std::string		   hoursRow = "condition_" + std::to_string(static_cast<std::uint32_t>(first));
		holdsTogetherOver(hoursRow + "_statement", "condition_from_hour");
		holdsTogetherOver(hoursRow + "_outfits", "condition_outfit_names");
		press(hoursRow + "_outfits");
		frame();
		for (const sitka::Text* name : textsUnder(*shown("condition_outfit_names"))) {
			const cedar::Rect menu = shown("condition_outfit_names")->screenBounds();
			EXPECT_LE(name->screenBounds().x + name->measureExtent().size.x, menu.x + menu.width) << name->getText();
		}
		scene.hud().hideConditions();
		scene.hud().showConditions();
		frame();
		frame();
		const cedar::Vec2 held = dialogPanel("conditions").get()->getSize();
		press("condition_add");
		frame();
		ASSERT_NE(shown("condition_picker"), nullptr);
		EXPECT_EQ(conditionsOnly(lintEverywhere()), "");
		EXPECT_EQ(conditionsOnly(unexpectedScrollbars({{.id = "conditions_rows"}, {.id = "condition_offers"}})), "");
		EXPECT_EQ(dialogPanel("conditions").get()->getSize(), held);
	}

	// The whole way through it with the pointer: a condition added, an outfit made for it, a colonist who differs, and back.
	TEST_F(SceneLayout, AConditionIsAddedGivenAnOutfitAndChangedForOne) {
		HudScene&				scene = openHud();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(scene.ecsWorld());
		scene.hud().showConditions();
		frame();
		frame();
		EXPECT_NE(shown("conditions_none"), nullptr);
		EXPECT_EQ(shown("conditions_footer"), nullptr) << "for one colonist's";
		press("condition_add");
		frame();
		press("offer_sleep_label");
		frame();
		EXPECT_EQ(shown("condition_picker"), nullptr);
		ASSERT_EQ(colony.conditions().size(), 1U);
		const std::string row = "condition_" + std::to_string(static_cast<std::uint32_t>(colony.conditions().front().id));
		ASSERT_NE(shown(row), nullptr);

		press(row + "_outfits");
		press("condition_new_outfit");
		for (const char letter : std::string("Pyjamas")) {
			platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = static_cast<char32_t>(letter)});
		}
		frame();
		press("condition_make_outfit");
		frame();
		ASSERT_EQ(colony.outfits().size(), 1U);
		EXPECT_EQ(colony.outfits().front().name, "Pyjamas");
		EXPECT_EQ(colony.conditions().front().outfits, std::vector{colony.outfits().front().id});
		const std::string pyjamas = "condition_outfit_" + std::to_string(static_cast<std::uint32_t>(colony.outfits().front().id));
		ASSERT_NE(shown(pyjamas), nullptr) << "it stays open";

		const ecs::EntityID ada = scene.entities().colonist;
		scene.hud().showConditions(ada);
		frame();
		frame();
		EXPECT_EQ(shown(row + "_undo"), nullptr);
		EXPECT_EQ(shown(row + "_handle"), nullptr) << "the colony's stay in its order";
		press(row + "_outfits");
		frame();
		press(pyjamas);
		frame();
		EXPECT_TRUE(colony.conditionsOf(ada).front().outfits.empty());
		EXPECT_FALSE(colony.conditions().front().outfits.empty());
		clickAt({dialogPanel("conditions").get()->screenBounds().x + 40.0F, dialogPanel("conditions").get()->screenBounds().y + 12.0F});
		press(row + "_undo");
		EXPECT_FALSE(colony.conditionsOf(ada).front().outfits.empty());
	}

	// The whole way through it: an outfit made and named, two slots ticked, copied, the copy renamed, and deleted.
	TEST_F(SceneLayout, AnOutfitIsMadeTickedCopiedAndDeleted) {
		HudScene&				scene = openHud();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(scene.ecsWorld());
		press("outfits_button");
		frame();
		frame();
		ASSERT_TRUE(scene.hud().isOutfitsVisible());
		EXPECT_NE(shown("outfits_none"), nullptr);
		EXPECT_EQ(shown("outfit_open"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		const cedar::Vec2 held = dialogPanel("outfits").get()->getSize();
		const auto		  type = [this](const std::string& letters) {
			   for (const char letter : letters) {
				   platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = static_cast<char32_t>(letter)});
			   }
			   frame();
		};
		const auto key = [this](sitka::Key pressed) {
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = pressed});
			platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = pressed});
			frame();
			frame();
		};
		const auto names = [&colony] {
			std::vector<std::string> all;
			for (const outfits::Outfit& each : colony.outfits()) {
				all.push_back(each.name);
			}
			return all;
		};
		using Names = std::vector<std::string>;

		press("outfit_new");
		frame();
		EXPECT_EQ(names(), Names{"New outfit"});
		type("Logging");
		key(sitka::Key::Enter);
		EXPECT_EQ(names(), Names{"Logging"});
		press("slot_Footwear");
		frame();
		press("type_Boots_box");
		press("slot_Outerwear");
		frame();
		press("type_Jackets_box");
		frame();
		const auto ticked = [&](std::size_t outfit, assets::ClothingSlot slot) {
			return !colony.outfits()[outfit].slots[static_cast<std::size_t>(slot)].noneTicked();
		};
		EXPECT_TRUE(ticked(0, assets::ClothingSlot::Footwear));
		EXPECT_TRUE(ticked(0, assets::ClothingSlot::Outerwear));
		EXPECT_FALSE(ticked(0, assets::ClothingSlot::Tops));

		// Named by going elsewhere, and by closing the dialog.
		press("outfit_copy");
		frame();
		EXPECT_EQ(names(), (Names{"Logging", "Logging copy"}));
		type("logging");
		press("slot_Tops");
		frame();
		EXPECT_EQ(names(), (Names{"Logging", "Logging copy"})) << "a name another has";
		EXPECT_EQ(static_cast<const sitka::TextInput*>(shown("outfit_name"))->getText(), "Logging copy");
		press("outfit_name");
		type(" two");
		key(sitka::Key::Escape);
		EXPECT_FALSE(scene.hud().isOutfitsVisible());
		EXPECT_EQ(names(), (Names{"Logging", "Logging copy two"}));

		scene.hud().showOutfits();
		frame();
		frame();
		EXPECT_EQ(static_cast<const sitka::TextInput*>(shown("outfit_name"))->getText(), "Logging copy two");
		EXPECT_EQ(dialogPanel("outfits").get()->getSize(), held);
		EXPECT_TRUE(ticked(1, assets::ClothingSlot::Footwear));
		press("outfit_delete");
		frame();
		EXPECT_EQ(names(), Names{"Logging"});
		press("outfit_delete");
		frame();
		EXPECT_NE(shown("outfits_none"), nullptr);
		EXPECT_EQ(dialogPanel("outfits").get()->getSize(), held);
	}

	// Held down for a while, a press just after a name is typed does what it would have: taking the name re-sorts the list,
	// which waits for the release.
	TEST_F(SceneLayout, APressHeldRightAfterANameIsTypedStillLands) {
		HudScene&				scene = openHud();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(scene.ecsWorld());
		colony.createOutfit("Alpha");
		const outfits::OutfitId logging = colony.createOutfit("Logging");
		scene.hud().showOutfits();
		frame();
		frame();
		const auto nameAndHold = [this](const std::string& name, const std::string& id) {
			for (const char letter : name) {
				platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = static_cast<char32_t>(letter)});
			}
			frame();
			const cedar::Rect box = shown(id)->screenBounds();
			const cedar::Vec2 place = cedar::Vec2{box.x + (box.width / 2.0F), box.y + (box.height / 2.0F)} * app->uiLayoutScale();
			using Type = sitka::InputEvent::Type;
			platform->push({.type = Type::PointerMove, .position = place});
			platform->push({.type = Type::PointerDown, .position = place});
			frame();
			frame();
			platform->push({.type = Type::PointerUp, .position = place});
			frame();
			frame();
		};
		const auto names = [&colony] {
			std::vector<std::string> all;
			for (const outfits::Outfit& each : colony.outfits()) {
				all.push_back(each.name);
			}
			return all;
		};
		using Names = std::vector<std::string>;

		press("outfit_new");
		frame();
		nameAndHold("Combat", "outfit_" + std::to_string(static_cast<std::uint32_t>(logging)));
		EXPECT_EQ(names(), (Names{"Alpha", "Logging", "Combat"}));
		EXPECT_EQ(static_cast<const sitka::TextInput*>(shown("outfit_name"))->getText(), "Logging");
		std::vector<std::string> listed;
		for (const sitka::Text* row : textsUnder(*shown("outfits_rows"))) {
			if (!row->getText().empty()) {
				listed.push_back(row->getText());
			}
		}
		EXPECT_EQ(listed, (Names{"Alpha", "Combat", "Logging"})) << "caught up on the release";

		press("outfit_new");
		frame();
		nameAndHold("Digging", "outfit_copy");
		EXPECT_EQ(names(), (Names{"Alpha", "Logging", "Combat", "Digging", "Digging copy"}));
		nameAndHold("Felling", "outfit_new");
		EXPECT_EQ(names(), (Names{"Alpha", "Logging", "Combat", "Digging", "Felling", "New outfit"}));
		nameAndHold("Hauling", "outfit_delete");
		EXPECT_EQ(names(), (Names{"Alpha", "Logging", "Combat", "Digging", "Felling"}));
	}

	// More outfits than there is room for, one with the longest name: the list scrolls, nothing else does, and a new one is
	// in view.
	TEST_F(SceneLayout, TheOutfitsScreenHoldsTogetherFull) {
		HudScene& scene = openHud([](HudScene& opened) {
			outfits::ColonyOutfits& colony = *ecs::colonyOutfits(opened.ecsWorld());
			const outfits::OutfitId longest = colony.createOutfit(std::string(28, 'W'));
			for (int index = 0; index < 60; ++index) {
				colony.createOutfit(std::format("Outfit {}", index));
			}
			for (std::size_t slot = 0; slot < assets::kClothingSlotNames.size(); ++slot) {
				colony.setSlot(
					longest, static_cast<assets::ClothingSlot>(slot), outfits::TypeTicks::startOf(static_cast<assets::ClothingSlot>(slot))
				);
			}
			opened.hud().showOutfits();
		});
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({{.id = "outfits_rows"}}), "");
		const outfits::OutfitId longest = ecs::colonyOutfits(scene.ecsWorld())->outfits().front().id;
		press("outfit_new");
		frame();
		const auto inView = [this](outfits::OutfitId id) {
			const cedar::Rect row = shown("outfit_" + std::to_string(static_cast<std::uint32_t>(id)))->screenBounds();
			const cedar::Rect list = shown("outfits_rows")->screenBounds();
			return row.y >= list.y && row.y + row.height <= list.y + list.height;
		};
		EXPECT_TRUE(inView(ecs::colonyOutfits(scene.ecsWorld())->outfits().back().id));
		shown("outfits_rows")->scrollTo({0.0F, 100000.0F});
		frame();
		ASSERT_TRUE(inView(longest));
		press("outfit_" + std::to_string(static_cast<std::uint32_t>(longest)));
		frame();
		EXPECT_EQ(static_cast<const sitka::TextInput*>(shown("outfit_name"))->getText(), std::string(28, 'W'));
		EXPECT_EQ(lintEverywhere(), "");
	}

	// Whatever was open over their list goes with them, so nothing in it is done to the colony's.
	TEST_F(SceneLayout, WhatIsOpenOverAColonistsConditionsGoesWhenTheyDo) {
		HudScene&				scene = openHud();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(scene.ecsWorld());
		colony.addCondition({.definition = "sleep"});
		struct Opened {
			std::string part;	// of the row, or an id of its own
			const char* inside; // what it opens has this in it
			const char* definition;
		};
		for (const Opened& each : {
				 Opened{"condition_add", "condition_search", "time"},
				 Opened{"_statement", "condition_search", "activity"},
				 Opened{"_statement", "condition_from_hour", "time"},
				 Opened{"_outfits", "condition_new_outfit", "time"},
				 Opened{"conditions_copy", "copy_clothing_do", "time"},
			 }) {
			SCOPED_TRACE(each.part + " " + each.inside);
			const ecs::EntityID bartholomew = scene.addColonist("Bartholomew");
			const auto			theirs = colony.addCondition(
				 bartholomew, {.definition = each.definition, .work = "fell_trees", .fromHour = 22.0, .toHour = 6.0}
			 );
			scene.hud().showConditions(bartholomew);
			frame();
			frame();
			press(each.part.starts_with('_') ? "condition_" + std::to_string(static_cast<std::uint32_t>(*theirs)) + each.part : each.part);
			frame();
			ASSERT_NE(shown(each.inside), nullptr);
			scene.ecsWorld().destroyEntity(bartholomew);
			frame();
			frame();
			EXPECT_EQ(shown(each.inside), nullptr);
			EXPECT_TRUE(scene.hud().isConditionsVisible());
			EXPECT_EQ(shown("conditions_footer"), nullptr) << "everyone's";
		}
		EXPECT_EQ(colony.conditions().size(), 1U);
	}

	// What is listed already can't be picked, but the work under it can be reached, with no pointer.
	TEST_F(SceneLayout, TheKeysReachTheWorkUnderALineAlreadyListed) {
		HudScene&				scene = openHud();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(scene.ecsWorld());
		colony.addCondition({.definition = "activity", .work = "crafting"});
		scene.hud().showConditions();
		frame();
		frame();
		press("condition_add");
		frame();
		const auto key = [this](sitka::Key pressed) {
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = pressed});
			platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = pressed});
			frame();
		};
		const auto downTo = [&](const std::string& id) {
			for (int press = 0; press < 20 && (shown(id) == nullptr || !shown(id)->isFocused()); ++press) {
				key(sitka::Key::Down);
			}
			return shown(id) != nullptr && shown(id)->isFocused();
		};
		key(sitka::Key::Tab);
		ASSERT_TRUE(downTo("offer_activity/crafting_fold"));
		key(sitka::Key::Right);
		ASSERT_TRUE(downTo("offer_activity/tailoring_label"));
		key(sitka::Key::Enter);
		frame();
		ASSERT_EQ(colony.conditions().size(), 2U);
		EXPECT_EQ(colony.conditions().back().work, "tailoring");
	}

	// Pressed in the dialog a row opens: the row is in a scroller, and the dialog is over it.
	TEST_F(SceneLayout, AConditionsWorkIsChosenFromItsRow) {
		HudScene&				scene = openHud();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(scene.ecsWorld());
		const auto				felling = colony.addCondition({.definition = "activity", .work = "fell_trees"});
		scene.hud().showConditions();
		frame();
		frame();
		press("condition_" + std::to_string(static_cast<std::uint32_t>(felling)) + "_statement");
		frame();
		ASSERT_NE(shown("condition_picker"), nullptr);
		press("offer_activity/crafting_fold");
		frame();
		ASSERT_NE(shown("offer_activity/tailoring_label"), nullptr);
		press("offer_activity/tailoring_label");
		frame();
		EXPECT_EQ(shown("condition_picker"), nullptr);
		EXPECT_EQ(colony.conditions().front().work, "tailoring");
	}

	// By its handle, with the pointer and with the keys.
	TEST_F(SceneLayout, AConditionIsDraggedToAnotherPlace) {
		HudScene&				scene = openHud();
		outfits::ColonyOutfits& colony = *ecs::colonyOutfits(scene.ecsWorld());
		const auto				sleep = colony.addCondition({.definition = "sleep"});
		const auto				felling = colony.addCondition({.definition = "activity", .work = "fell_trees"});
		const auto				hours = colony.addCondition({.definition = "time", .fromHour = 22.0, .toHour = 6.0});
		const auto				order = [&] {
			 std::vector<outfits::ConditionId> ids;
			 for (const outfits::TriggeringCondition& each : colony.conditions()) {
				 ids.push_back(each.id);
			 }
			 return ids;
		};
		const auto idOf = [](outfits::ConditionId id) { return "condition_" + std::to_string(static_cast<std::uint32_t>(id)); };
		const auto middleOf = [this](const std::string& id) {
			const cedar::Rect box = shown(id)->screenBounds();
			return cedar::Vec2{box.x + (box.width * 0.5F), box.y + (box.height * 0.5F)} * app->uiLayoutScale();
		};
		scene.hud().showConditions();
		frame();
		frame();
		using Type = sitka::InputEvent::Type;
		const auto dragTo = [&](outfits::ConditionId id, cedar::Vec2 place) {
			platform->push({.type = Type::PointerMove, .position = middleOf(idOf(id) + "_handle")});
			platform->push({.type = Type::PointerDown, .position = middleOf(idOf(id) + "_handle")});
			frame();
			platform->push({.type = Type::PointerMove, .position = place});
			frame();
			platform->push({.type = Type::PointerUp, .position = place});
			frame();
			frame();
		};
		dragTo(sleep, middleOf(idOf(hours)));
		EXPECT_EQ(order(), (std::vector{felling, hours, sleep}));

		// Just past the last row and the first, and well past them.
		const auto fromMiddle = [&](outfits::ConditionId id, float rows) {
			return middleOf(idOf(id)) + (cedar::Vec2{0.0F, rows * shown(idOf(id))->getSize().y} * app->uiLayoutScale());
		};
		dragTo(hours, fromMiddle(sleep, 0.8F));
		EXPECT_EQ(order(), (std::vector{felling, sleep, hours}));
		dragTo(sleep, fromMiddle(felling, -0.8F));
		EXPECT_EQ(order(), (std::vector{sleep, felling, hours}));
		dragTo(sleep, fromMiddle(hours, 2.0F));
		EXPECT_EQ(order(), (std::vector{sleep, felling, hours}));
		dragTo(sleep, middleOf(idOf(hours)));
		EXPECT_EQ(order(), (std::vector{felling, hours, sleep}));

		shown(idOf(sleep) + "_handle")->focus();
		for (const sitka::Key key : {sitka::Key::Enter, sitka::Key::Up, sitka::Key::Enter}) {
			platform->push({.type = Type::KeyDown, .key = key});
			platform->push({.type = Type::KeyUp, .key = key});
			frame();
		}
		EXPECT_EQ(order(), (std::vector{felling, sleep, hours}));
	}

	// Beside the digit as well as on it.
	TEST_F(SceneLayout, TheWorkTablesHoversOpenOverTheirWholeCell) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		stallTheDeconstruction(scene);
		const cedar::Rect idle = idleBox("deconstruct");
		const cedar::Rect status = statusBox("deconstruct");
		restAt({idle.x + 2.0F, idle.y + 12.0F});
		EXPECT_EQ(hoverWords(), (std::vector<std::string>{"Ada Lovelace", "Grace Hopper"}));
		restAt({idle.x - 4.0F, idle.y + 12.0F});
		EXPECT_EQ(tooltip(), nullptr) << "over how many are allowed";
		restAt({status.x + status.width - 2.0F, status.y + 12.0F});
		EXPECT_EQ(hoverWords(), (std::vector<std::string>{"Ada Lovelace", "Hasn't looked yet", "Grace Hopper", "Hasn't looked yet"}))
			<< "though the row has no status to show";
	}

	TEST_F(SceneLayout, TheWorkTableMarksTheRowUnderThePointerAndSaysWhatACellAndAHeadAreOf) {
		HudScene&		  scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		const std::string grace = std::to_string(scene.entities().newcomer);
		const auto		  middleOf = [this](std::string_view id) {
			   const cedar::Rect box = shown(id)->screenBounds();
			   return cedar::Vec2{box.x + (box.width * 0.5F), box.y + (box.height * 0.5F)};
		};
		// What marks a row's line, on or in it; a rectangle with no colour is white.
		const auto markOf = [this](const sitka::Component& line) -> const sitka::Component* {
			std::vector<const sitka::Component*> parts = childrenOf(line);
			parts.insert(parts.begin(), &line);
			const cedar::Color hover = app->scenes().top()->ui().getTheme().get(tokens::color::bgHover);
			const auto		   marks = std::ranges::find_if(parts, [&](const sitka::Component* part) {
				const cedar::Color color = part->getDeclaredStyle().backgroundColor.value_or(cedar::Color::white());
				return std::string_view(part->typeName()) == "Rectangle" &&
					   (color.toVec4() == hover.toVec4() || color.toVec4() == cedar::Color::white().toVec4());
			});
			return marks != parts.end() ? *marks : nullptr;
		};
		// The rows marked, those of the labels and then those of the cells.
		const auto marked = [&] {
			std::vector<std::string> rows;
			for (const char* half : {"work_labels", "work_cells"}) {
				for (const sitka::Component* line : childrenOf(*shown(half))) {
					if (markOf(*line) != nullptr) {
						rows.push_back(childrenOf(*line).front()->getId());
					}
				}
			}
			return rows;
		};
		using Ids = std::vector<std::string>;
		restAt(middleOf("cell_deconstruct_" + grace));
		EXPECT_EQ(hoverWords().front(), "Grace Hopper: Deconstruct");
		EXPECT_EQ(marked(), (Ids{"label_deconstruct", "row_deconstruct"}));
		const sitka::Component* line = shown("row_deconstruct")->parent().get();
		EXPECT_GT(markOf(*line)->drawKey(), shown("cell_deconstruct_" + grace)->drawKey()) << "over its cells: a forbidden one is black";
		restAt(middleOf("label_deconstruct"));
		EXPECT_EQ(tooltip(), nullptr);
		EXPECT_EQ(marked(), (Ids{"label_deconstruct", "row_deconstruct"}));
		// With nothing to say it reads nothing: a reading would count Grace out of the idle, with no game time passed.
		const auto idle = [&] { return textsUnder(*shown("work_idle")).front()->getText(); };
		const auto before = idle();
		scene.ecsWorld().addComponent<ecs::PlayerControlled>(scene.entities().newcomer, ecs::PlayerControlled{});
		restAt(middleOf("cell_food_everyone"));
		EXPECT_EQ(tooltip(), nullptr) << "a newcomer's is what it shows";
		EXPECT_EQ(idle(), before);
		EXPECT_EQ(marked(), (Ids{"label_food", "row_food"}));
		restAt(middleOf("cell_food_" + grace));
		EXPECT_NE(idle(), before) << "a colonist's cell reads";
		scene.ecsWorld().removeComponent<ecs::PlayerControlled>(scene.entities().newcomer);
		press("cell_food_" + grace);
		restAt(middleOf("cell_food_everyone"));
		EXPECT_EQ(hoverWords(), (std::vector<std::string>{"Everyone: Food", "A newcomer", "Starts with it on"}));
		// The mode changed by the keyboard under it, with no new reading.
		sitka::Context& context = app->scenes().top()->ui();
		const auto		chooseMode = [&](std::size_t segment) {
			 context.focus(context.find(shown("work_mode")->getChildren()[segment])->self());
			 platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = sitka::Key::Enter});
			 platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = sitka::Key::Enter});
			 for (int tick = 0; tick < 3; ++tick) {
				 frame();
			 }
		};
		chooseMode(1);
		EXPECT_EQ(hoverWords(), (std::vector<std::string>{"Everyone: Food", "A newcomer", "Starts with it at 5"}));
		chooseMode(0);
		EXPECT_EQ(hoverWords(), (std::vector<std::string>{"Everyone: Food", "A newcomer", "Starts with it on"}));
		restAt(middleOf("head_" + grace));
		EXPECT_EQ(hoverWords().front(), "Grace Hopper");
		EXPECT_EQ(marked(), Ids{});
		press("work_filter");
		restAt(middleOf("cell_deconstruct_" + grace));
		ASSERT_NE(shown("work_filter_menu"), nullptr);
		EXPECT_EQ(marked(), (Ids{"label_deconstruct", "row_deconstruct"}));
		EXPECT_EQ(tooltip(), nullptr) << "with a menu open";
	}

	// Dimmer than the same setting beside it, and still to be read on the table's dark.
	TEST_F(SceneLayout, ACellWithoutItsToolIsDimmerThanTheOneBesideItAndCanBeRead) {
		HudScene&					scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		const sitka::Theme&			theme = app->scenes().top()->ui().getTheme();
		const auto					luma = [&](const cedar::Color& color, float opacity) {
			 const float		alpha = color.a * opacity;
			 const auto		grey = [](const cedar::Color& of) { return (0.21F * of.r) + (0.72F * of.g) + (0.07F * of.b); };
			 return (grey(color) * alpha) + (grey(theme.get(tokens::color::bgPanel)) * (1.0F - alpha));
		};
		// How bright what a cell shows is: its setting, and his skill.
		const auto shownIn = [&](ecs::EntityID who) {
			std::vector<float>						   bright;
			std::vector<const sitka::Component*> pending{shown("cell_fell_trees_" + std::to_string(who))};
			for (float opacity = 1.0F; !pending.empty();) {
				const sitka::Component* part = pending.front();
				pending.erase(pending.begin());
				if (!part->isShown()) {
					continue;
				}
				opacity = part->getDeclaredStyle().opacity.value_or(childrenOf(*part).empty() ? opacity : 1.0F);
				const std::string_view type = part->typeName();
				if (type == "Icon" || type == "Text") {
					bright.push_back(luma(*part->getDeclaredStyle().color, opacity));
				}
				const std::vector<const sitka::Component*> under = childrenOf(*part);
				pending.insert(pending.begin(), under.begin(), under.end());
			}
			return bright;
		};
		press("work_show_all");
		for (const char* mode : {"Simple", "Detailed"}) {
			if (std::string_view(mode) == "Detailed") {
				const cedar::Rect choice = shown("work_mode")->screenBounds();
				clickAt({choice.x + (choice.width * 0.75F), choice.y + (choice.height * 0.5F)});
			}
			for (const std::optional<int> level : {std::optional<int>{}, std::optional(1), std::optional(5), std::optional(9)}) {
				SCOPED_TRACE(std::string(mode) + (level.has_value() ? " " + std::to_string(*level) : " off"));
				for (const ecs::EntityID who : {scene.entities().colonist, scene.entities().newcomer}) {
					ecs::setWorkPriority(
						scene.ecsWorld(), entries.workRows, who, entries.findWorkRow("fell_trees"),
						level.has_value() ? ecs::workPriorityAt(*level) : ecs::kWorkForbidden
					);
				}
				frame();
				frame();
				const std::vector<float> hasOne = shownIn(scene.entities().colonist);
				const std::vector<float> hasNone = shownIn(scene.entities().newcomer);
				ASSERT_EQ(hasOne.size(), 2U);
				ASSERT_EQ(hasNone.size(), 2U);
				for (std::size_t each = 0; each < 2; ++each) {
					EXPECT_LT(hasNone[each], hasOne[each] * 0.9F);
					EXPECT_GE(hasNone[each], luma(theme.get(tokens::color::textDisabled), 1.0F) - 0.001F);
				}
			}
		}
	}

	// Work turns up above it, by a reading of the numbers; what the player lists himself leaves the scroll alone.
	TEST_F(SceneLayout, RowsThatJoinTheWorkTableLeaveTheOneUnderThePointerWhereItIs) {
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		HudScene&					scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		const auto worksAt = [&](const char* id) {
			ASSERT_EQ(shown("label_" + std::string(id)), nullptr);
			scene.ecsWorld().getComponent<ecs::Task>(scene.entities().colonist)->chain.row = entries.findWorkRow(id);
			scene.passMinutes(1);
			frame();
			frame();
			ASSERT_NE(shown("label_" + std::string(id)), nullptr);
		};
		const auto top = [this](std::string_view id) { return shown(id)->screenBounds().y; };

		const auto key = [this](sitka::Key pressed, char32_t types = 0) {
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = pressed});
			if (types != 0) {
				platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = types});
			}
			platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = pressed});
			frame();
			frame();
			frame();
		};
		const auto focus = [this](std::string_view id) { ASSERT_TRUE(app->scenes().top()->ui().focus(shown(id)->self())); };

		// With fewer rows than it has room for, there is room below them while the pointer is anywhere in the table: on a row, a
		// strip over it, the scrollbar, or that room itself.
		const cedar::Rect few = shown("cell_hauling_everyone")->screenBounds();
		const cedar::Vec2 onHauling{few.x + 20.0F, few.y + 11.0F};
		const float		  firstRow = top("label_food");
		const auto		  chooseMode = [&](float across) {
			   const cedar::Rect choice = shown("work_mode")->screenBounds();
			   clickAt({choice.x + (choice.width * across), choice.y + (choice.height * 0.5F)});
		};
		chooseMode(0.75F);
		restAt(onHauling);
		focus("label_construction");
		key(sitka::Key::Enter);
		ASSERT_LT(top("cell_hauling_everyone"), few.y) << "folded";
		key(sitka::Key::Enter);
		EXPECT_EQ(top("cell_hauling_everyone"), few.y) << "what the player unfolds pushes down what is under it";
		EXPECT_EQ(shown("work_table")->getScrollMax().y, 0.0F);

		ASSERT_NO_FATAL_FAILURE(worksAt("clear_site"));
		EXPECT_EQ(top("cell_hauling_everyone"), few.y);
		const cedar::Rect table = shown("work_table")->screenBounds();
		const cedar::Rect last = shown("cell_recreation_everyone")->screenBounds();
		for (const cedar::Vec2 place :
			 {cedar::Vec2{few.x + 20.0F, last.bottom() + 6.0F}, cedar::Vec2{few.x + 20.0F, table.bottom() - 2.0F},
			  cedar::Vec2{table.right() - 5.0F, last.y}, onHauling}) {
			restAt(place);
			EXPECT_EQ(top("cell_hauling_everyone"), few.y) << place.x << ", " << place.y;
		}
		for (const bool byKey : {false, true}) {
			SCOPED_TRACE(byKey ? "by key" : "by a click");
			press("cell_hauling_everyone");
			frame();
			ASSERT_NE(shown("level_5"), nullptr);
			const cedar::Rect level = shown("level_5")->screenBounds();
			restAt({2.0F, 2.0F}); // off the table, with the strip open still
			EXPECT_EQ(top("cell_hauling_everyone"), few.y);
			restAt({level.x + 10.0F, level.y + 10.0F});
			EXPECT_EQ(top("cell_hauling_everyone"), few.y);
			ASSERT_NE(shown("work_levels"), nullptr);
			if (byKey) {
				key(sitka::Key::Num5);
			} else {
				press("level_5"); // as it was
				frame();
				frame();
			}
			EXPECT_EQ(shown("work_levels"), nullptr);
			EXPECT_EQ(top("cell_hauling_everyone"), few.y);
		}
		chooseMode(0.25F);
		frame();
		frame();
		EXPECT_EQ(top("label_food"), firstRow);
		EXPECT_EQ(shown("work_table")->getScrollMax().y, 0.0F);

		// Held by its number, and then by its label, the pointer never leaving the table as a search does away with the room.
		const auto		  on = [&](const char* id) {
			 const cedar::Rect box = shown(id)->screenBounds();
			 return cedar::Vec2{box.x + 20.0F, box.y + 11.0F};
		};
		for (const auto& [part, joins] : {std::pair("numbers_hauling", "hunting"), std::pair("label_hauling", "mine")}) {
			restAt(on(part));
			const float held = top(part);
			ASSERT_NO_FATAL_FAILURE(worksAt(joins));
			EXPECT_EQ(top(part), held) << part;
			ASSERT_GT(shown("work_table")->getScroll().y, 0.0F);
			focus("work_search");
			key(sitka::Key::W, 'w');
			EXPECT_EQ(shown("label_food"), nullptr);
			EXPECT_EQ(top("label_crafting"), firstRow);
			EXPECT_EQ(shown("work_table")->getScrollMax().y, 0.0F) << part;
			key(sitka::Key::Escape);
			EXPECT_EQ(shown("work_table")->getScrollMax().y, 0.0F) << part;
		}

		const float hauling = top("cell_hauling_everyone");
		restAt({few.x + 20.0F, hauling + 11.0F});
		ASSERT_NO_FATAL_FAILURE(worksAt("gather_plants"));
		EXPECT_EQ(top("cell_hauling_everyone"), hauling);
		const cedar::Vec2 underTheRows{few.x + 20.0F, table.bottom() - 2.0F};
		restAt(underTheRows);
		ASSERT_GT(shown("work_table")->getScroll().y, 0.0F);
		platform->push(
			{.type = sitka::InputEvent::Type::Scroll, .position = underTheRows * app->uiLayoutScale(), .scroll = {0.0F, 5.0F}}
		);
		frame();
		frame();
		frame();
		EXPECT_EQ(shown("work_table")->getScrollMax().y, 0.0F);

		for (const char* id : {"raise_structures", "stock_food", "stock_tools", "supply_crafting_area", "supply_workbench", "enjoy_nature"}) {
			ecs::setWorkPriority(scene.ecsWorld(), entries.workRows, scene.entities().newcomer, entries.findWorkRow(id), ecs::kWorkForbidden);
		}
		scene.hud().hideWorkPriorities();
		scene.hud().showWorkPriorities();
		frame();
		frame();
		const sitka::Component* down = shown("work_table");
		ASSERT_EQ(down->getScrollMax().y, 0.0F) << "as tall as its rows";

		const cedar::Rect pointed = shown("cell_enjoy_nature_everyone")->screenBounds();
		restAt({pointed.x + 20.0F, pointed.y + 11.0F});
		ASSERT_NO_FATAL_FAILURE(worksAt("furniture_install"));
		EXPECT_EQ(top("cell_enjoy_nature_everyone"), pointed.y);
		EXPECT_GT(down->getScroll().y, 0.0F);

		// With the pointer off the rows, the first in view.
		restAt({2.0F, 2.0F});
		const float first = top("label_crafting");
		ASSERT_LT(top("label_food"), shown("work_table")->screenBounds().y) << "scrolled past";
		ASSERT_NO_FATAL_FAILURE(worksAt("foraging"));
		EXPECT_EQ(top("label_crafting"), first);

		// The strip's own row, with the pointer on the strip. From part of a pixel down its cell is back in its place but for the
		// rounding, and the strip stays.
		shown("work_table")->scrollBy({0.0F, -0.231F});
		frame();
		const cedar::Rect choice = shown("work_mode")->screenBounds();
		clickAt({choice.x + (choice.width * 0.75F), choice.y + (choice.height * 0.5F)});
		press("cell_construction_everyone");
		frame();
		ASSERT_NE(shown("work_levels"), nullptr);
		const float		  cell = top("cell_construction_everyone");
		const cedar::Rect strip = shown("level_3")->screenBounds();
		restAt({strip.x + 10.0F, strip.y + 10.0F});
		ASSERT_NO_FATAL_FAILURE(worksAt("woodworking"));
		EXPECT_NEAR(top("cell_construction_everyone"), cell, 0.01F);
		EXPECT_NE(shown("work_levels"), nullptr);
		shown("work_table")->scrollBy({0.0F, -1.0F});
		frame();
		frame();
		EXPECT_EQ(shown("work_levels"), nullptr) << "it lies off its cell";

		const float scrolled = down->getScroll().y;
		press("work_show_all");
		frame();
		frame();
		ASSERT_NE(shown("label_supply_build_sites"), nullptr);
		EXPECT_EQ(down->getScroll().y, scrolled);
	}

	// Newcomers and the dead while it is open, its list scrolled and a place in it taken by the keys.
	TEST_F(SceneLayout, TheWorkTablesFilterMenuKeepsItsPlaceAsColonistsComeAndGo) {
		std::vector<ecs::EntityID> others;
		HudScene&				   scene = openHud([&others](HudScene& opened) {
			 for (int index = 0; index < 14; ++index) {
				 others.push_back(opened.addColonist("Bartholomew Okafor"));
			 }
			 opened.hud().showWorkPriorities();
		 });
		const auto key = [this](sitka::Key pressed) {
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = pressed});
			platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = pressed});
			for (int tick = 0; tick < 3; ++tick) {
				frame();
			}
		};
		const auto focused = [this] { return app->scenes().top()->ui().focused().get(); };
		const auto itemOf = [](ecs::EntityID colonist) { return "filter_" + std::to_string(colonist); };
		const auto change = [this] {
			frame();
			frame();
			frame();
		};
		press("work_filter");
		for (int down = 0; down < 40 && focused()->getId() != itemOf(others[9]); ++down) {
			key(sitka::Key::Down);
		}
		ASSERT_EQ(focused()->getId(), itemOf(others[9]));
		key(sitka::Key::Enter);
		restAt({2.0F, 2.0F});
		ASSERT_NE(shown("work_filter_menu"), nullptr);
		const float place = focused()->screenBounds().y;
		const float scrolled = shown("filter_colonists")->getScroll().y;
		ASSERT_GT(scrolled, 40.0F) << "past one name";

		const ecs::EntityID zed = scene.addColonist("Zed New");
		change();
		ASSERT_NE(shown("work_filter_menu"), nullptr);
		EXPECT_NE(shown(itemOf(zed)), nullptr);
		EXPECT_EQ(shown("filter_colonists")->getScroll().y, scrolled);
		EXPECT_EQ(focused()->getId(), itemOf(others[9]));
		EXPECT_NEAR(focused()->screenBounds().y, place, 0.5F);

		scene.ecsWorld().destroyEntity(others[0]);
		change();
		ASSERT_NE(shown("work_filter_menu"), nullptr);
		EXPECT_EQ(shown(itemOf(others[0])), nullptr);
		EXPECT_EQ(focused()->getId(), itemOf(others[9]));
		EXPECT_NEAR(focused()->screenBounds().y, place, 0.5F) << "the names above it moved up, and the list with them";
		EXPECT_NE(shown("head_" + std::to_string(others[9])), nullptr);
		EXPECT_EQ(shown("head_" + std::to_string(others[8])), nullptr) << "still filtered to the one";

		// The pointer is on a name, and the keyboard's place on one further down: the name under the pointer stays.
		const cedar::Rect pointed = shown(itemOf(others[6]))->screenBounds();
		restAt({pointed.x + 10.0F, pointed.y + (pointed.height * 0.5F)});
		scene.ecsWorld().destroyEntity(others[7]);
		change();
		EXPECT_EQ(shown(itemOf(others[7])), nullptr);
		EXPECT_NEAR(shown(itemOf(others[6]))->screenBounds().y, pointed.y, 0.5F);
		EXPECT_LT(focused()->screenBounds().y, place - 1.0F);

		// He who is shown and has the keyboard's place goes: everybody is shown again, and the next has it.
		scene.ecsWorld().destroyEntity(others[9]);
		change();
		ASSERT_NE(shown("work_filter_menu"), nullptr);
		EXPECT_NE(shown("head_" + std::to_string(others[8])), nullptr);
		ASSERT_NE(focused(), nullptr);
		EXPECT_EQ(focused()->getId(), itemOf(others[10]));
		press("filter_changed");
		press(itemOf(others[10]));
		change();
		EXPECT_EQ(shown("head_" + std::to_string(others[8])), nullptr) << "and the list is checked as before";
		EXPECT_NE(shown("head_" + std::to_string(others[10])), nullptr);
	}

	TEST_F(SceneLayout, TheWorkTablesSearchTakesWhatIsTypedAndEscapeClearsItBeforeItCloses) {
		HudScene&  scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		const auto key = [this](sitka::Key pressed, char32_t types = 0) {
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = pressed});
			if (types != 0) {
				platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = types});
			}
			platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = pressed});
			frame();
			frame();
		};
		const auto text = [this] { return static_cast<const sitka::TextInput*>(shown("work_search"))->getText(); };
		const auto inForce = [this] {
			nlohmann::json node;
			shown("work_filter")->describe(node);
			return node["value"].get<std::string>();
		};
		const uint64_t	  settings = ecs::workPrioritiesRevision(scene.ecsWorld());
		const cedar::Vec2 opened = dialogPanel("work_priorities").get()->getSize();
		press("work_search");
		key(sitka::Key::S, 's');
		key(sitka::Key::U, 'u');
		key(sitka::Key::P, 'p');
		ASSERT_TRUE(scene.hud().isWorkPrioritiesVisible());
		EXPECT_NE(shown("label_supply"), nullptr) << "with nothing going on in it";
		EXPECT_EQ(shown("label_food"), nullptr);
		key(sitka::Key::Num1, '1');
		EXPECT_EQ(text(), "sup1");
		EXPECT_NE(shown("work_nothing_found"), nullptr);
		EXPECT_EQ(ecs::workPrioritiesRevision(scene.ecsWorld()), settings);

		// Checked one after another, and Escape is the menu's while it is open.
		press("work_filter");
		press("filter_open_work");
		EXPECT_FALSE(shown("work_filter")->hasTooltip());
		press("filter_" + std::to_string(scene.entities().newcomer));
		press("filter_changed");
		EXPECT_EQ(inForce(), "Open work, Changed, Grace");
		EXPECT_TRUE(shown("work_filter")->hasTooltip()) << "more than the button has room for";
		press("filter_changed");
		EXPECT_EQ(inForce(), "Open work, Grace");
		EXPECT_EQ(shown("head_" + std::to_string(scene.entities().colonist)), nullptr);
		key(sitka::Key::Escape);
		EXPECT_EQ(shown("work_filter_menu"), nullptr);
		EXPECT_EQ(text(), "sup1");
		key(sitka::Key::Escape);
		EXPECT_EQ(text(), "");
		ASSERT_TRUE(scene.hud().isWorkPrioritiesVisible());
		EXPECT_NE(shown("label_deconstruct"), nullptr) << "it has work open";
		EXPECT_EQ(shown("label_food"), nullptr) << "and is filtered for still";
		EXPECT_EQ(dialogPanel("work_priorities").get()->getSize(), opened);
		EXPECT_EQ(lintEverywhere(), "");

		// Priorities in another's dossier over it shows him too.
		scene.hud().showWorkPriorities(scene.entities().colonist);
		frame();
		EXPECT_NE(shown("head_" + std::to_string(scene.entities().colonist)), nullptr);
		key(sitka::Key::Escape);
		EXPECT_FALSE(scene.hud().isWorkPrioritiesVisible());
	}

	// Its title and its lines are of one moment, and it follows the numbers beside it while it is open.
	TEST_F(SceneLayout, AnOpenHoverOfTheWorkTableSaysWhatTheNumbersDo) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		stallTheDeconstruction(scene);
		const auto decide = [&](ecs::EntityID who) {
			scene.ecsWorld().removeComponent<ecs::DecisionTrace>(who);
			scene.ecsWorld().addComponent<ecs::DecisionTrace>(who, ecs::DecisionTrace{.rowsOff = std::vector<uint32_t>{}});
		};
		const auto shownStatus = [&] {
			nlohmann::json node;
			static_cast<const WorkRowNumbers*>(shown("numbers_deconstruct"))->describe(node);
			return node["status"].get<std::string>();
		};
		// They have decided since the table was read.
		decide(scene.entities().colonist);
		decide(scene.entities().newcomer);
		EXPECT_EQ(shownStatus(), "");
		const cedar::Rect status = statusBox("deconstruct");
		platform->push(
			{.type = sitka::InputEvent::Type::PointerMove, .position = cedar::Vec2{status.x + 20.0F, status.y + 12.0F} * app->uiLayoutScale()}
		);
		platform->clock().advance((sitka::kTooltipDelayMs / 1000.0) + 0.1);
		for (int tick = 0; tick < 60 && tooltip() == nullptr; ++tick) {
			frame();
		}
		// What is asked of the world for it isn't asked again until the numbers beside it are read again.
		scene.ecsWorld().addComponent<ecs::PlayerControlled>(scene.entities().newcomer, ecs::PlayerControlled{});
		frame();
		frame();
		EXPECT_EQ(
			hoverWords(),
			(std::vector<std::string>{"Nobody can reach it", "Ada Lovelace", "Can't reach it", "Grace Hopper", "Can't reach it"})
		);
		EXPECT_EQ(shownStatus(), "Nobody can reach it");
		scene.ecsWorld().removeComponent<ecs::PlayerControlled>(scene.entities().newcomer);

		(void)scene.addColonist("Zed New");
		scene.passMinutes(1);
		frame();
		frame();
		EXPECT_EQ(
			hoverWords(),
			(std::vector<std::string>{"Ada Lovelace", "Can't reach it", "Grace Hopper", "Can't reach it", "Zed New", "Hasn't looked yet"})
		);
		ecs::GoalTaskRegistry::Get().clear();
		scene.passMinutes(1);
		frame();
		frame();
		EXPECT_EQ(tooltip(), nullptr) << "the work is gone";

		const cedar::Rect idle = shown("work_idle")->screenBounds();
		restAt({idle.x + 4.0F, idle.y + 12.0F});
		EXPECT_EQ(hoverWords(), (std::vector<std::string>{"Ada Lovelace", "Grace Hopper", "Zed New"}));
		EXPECT_EQ(textsUnder(*shown("work_idle")).front()->getText(), "3 idle");
		scene.ecsWorld().addComponent<ecs::PlayerControlled>(scene.entities().newcomer, ecs::PlayerControlled{});
		scene.passMinutes(1);
		frame();
		frame();
		EXPECT_EQ(hoverWords(), (std::vector<std::string>{"Ada Lovelace", "Zed New"}));
		EXPECT_EQ(textsUnder(*shown("work_idle")).front()->getText(), "2 idle");

		// A cell's too: she has got an axe since the table was read.
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		const ecs::EntityID			grace = scene.entities().newcomer;
		ecs::setWorkPriority(scene.ecsWorld(), entries.workRows, grace, entries.findWorkRow("fell_trees"), ecs::kWorkForbidden);
		frame();
		frame();
		const cedar::Rect felling = shown("cell_fell_trees_" + std::to_string(grace))->screenBounds();
		addItem(scene.ecsWorld(), *scene.ecsWorld().getComponent<ecs::Inventory>(grace), "AxePrimitive", 1);
		restAt({felling.x + 10.0F, felling.y + 10.0F});
		const std::vector<std::string> words = hoverWords();
		EXPECT_NE(std::ranges::find(words, "Axe, has one"), words.end());
	}

	// A name and a reason each longer than its share, each line's two side by side and all of it in the bubble.
	TEST_F(SceneLayout, TheWorkTablesHoverHoldsLongNamesAndReasons) {
		HudScene&	scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		ecs::World& world = scene.ecsWorld();
		world.getComponent<ecs::Colonist>(scene.entities().newcomer)->name = "Bartholomew Featherstonehaugh-Blackwood";
		(void)scene.addColonist("Bo");
		auto& goals = world.registerSystem<ecs::CraftingGoalSystem>();
		world.getComponent<ecs::WorkQueue>(scene.entities().station)->addJob("Workbench");
		for (int tick = 0; tick < 200; ++tick) {
			goals.update(1.0F / 60.0F);
		}
		scene.passMinutes(130);
		frame();
		(void)app::lintAt(*app, *platform, 1280, 720);
		const cedar::Rect status = statusBox("crafting");
		restAt({status.x + 20.0F, status.y + 12.0F});
		const std::vector<std::string> words = hoverWords();
		ASSERT_EQ(words.size(), 7U);
		EXPECT_EQ(words[0], "Missing Plant Fiber, Stick, Wood");
		EXPECT_EQ(words[4], words[0]);
		std::istringstream lines(app::lintAt(*app, *platform, 1280, 720));
		for (std::string line; std::getline(lines, line);) {
			EXPECT_EQ(line.find("ooltip"), std::string::npos) << line;
		}
		ASSERT_NE(tooltip(), nullptr);
		const cedar::Rect bubble = tooltip()->screenBounds();
		const std::vector<const sitka::Text*> texts = textsUnder(*tooltip());
		for (const sitka::Text* text : texts) {
			const cedar::Rect box = text->screenBounds();
			EXPECT_GE(box.x, bubble.x) << text->getText();
			EXPECT_LE(box.right(), bubble.right()) << text->getText();
			EXPECT_LE(box.bottom(), bubble.bottom()) << text->getText();
			EXPECT_LE(text->measureExtent().size.x, box.width + 0.5F) << text->getText();
			EXPECT_LE(text->measureExtent().size.y, box.height + 0.5F) << text->getText();
		}
		for (std::size_t line = 1; line < texts.size(); line += 2) {
			EXPECT_EQ(texts[line]->screenBounds().y, texts[line + 1]->screenBounds().y) << texts[line]->getText();
			EXPECT_LT(texts[line]->screenBounds().right(), texts[line + 1]->screenBounds().x) << texts[line]->getText();
		}
	}

	// Along the heads and the cells and back, by the keys, with more colonists and rows than fit: each focus ring is whole and
	// under no fade, and at the start again the table is as it opened.
	TEST_F(SceneLayout, TheWorkTablesFocusRingsAreWholeAndTheFirstBringsItBackToTheStart) {
		constexpr int kColonists = 16;
		(void)openHud([](HudScene& opened) {
			for (int index = 2; index < kColonists; ++index) {
				opened.addColonist("Bartholomew Okafor");
			}
			opened.hud().showWorkPriorities();
		});
		press("work_show_all");
		(void)app::lintAt(*app, *platform, 1280, 720);
		const sitka::Component* across = shown("work_across");
		const sitka::Component* down = shown("work_table");
		ASSERT_GT(across->getScrollMax().x, 100.0F);
		ASSERT_GT(down->getScrollMax().y, 20.0F);
		const float reach = focusRingReach(app->scenes().top()->ui().getTheme());
		const auto	key = [&](sitka::Key pressed, std::uint8_t mods = 0) {
			 platform->push({.type = sitka::InputEvent::Type::KeyDown, .mods = mods, .key = pressed});
			 platform->push({.type = sitka::InputEvent::Type::KeyUp, .mods = mods, .key = pressed});
			 for (int tick = 0; tick < 3; ++tick) {
				 frame();
			 }
			 const sitka::Component* focused = app->scenes().top()->ui().focused().get();
			 ASSERT_NE(focused, nullptr);
			 const cedar::Rect box = focused->screenBounds();
			 const auto		   says = [&] { return focused->getId() + " in " + focused->parent().get()->getId(); };
			 for (const sitka::Component* node = focused->parent().get(); node != nullptr; node = node->parent().get()) {
				 if (node->getOverflow() == sitka::Overflow::Visible) {
					 continue;
				 }
				 const cedar::Rect clip = node->screenBounds();
				 EXPECT_GE(box.x - reach, clip.x - 0.01F) << says();
				 EXPECT_GE(box.y - reach, clip.y - 0.01F) << says();
				 EXPECT_LE(box.right() + reach, clip.right() + 0.01F) << says();
				 EXPECT_LE(box.bottom() + reach, clip.bottom() + 0.01F) << says();
			 }
			 std::vector<std::string> covered;
			 if (focused->parent().get()->getId() != "") {
				 overlaps(*focused, {"work_more_left", "work_more_right"}, covered);
			 }
			 EXPECT_TRUE(covered.empty()) << (covered.empty() ? "" : covered.front()) << " " << says();
		};
		const auto focusId = [&] { return app->scenes().top()->ui().focused().get()->getId(); };
		const auto times = [&](int count, sitka::Key pressed, std::uint8_t mods = 0) {
			for (int press = 0; press < count; ++press) {
				ASSERT_NO_FATAL_FAILURE(key(pressed, mods));
			}
		};
		// Each colonist's portrait and arrow, and past them the first row that folds.
		for (int tabs = 0; focusId() != "dossier" && tabs < 6; ++tabs) {
			ASSERT_NO_FATAL_FAILURE(key(sitka::Key::Tab));
		}
		ASSERT_NO_FATAL_FAILURE(times((2 * kColonists) - 1, sitka::Key::Tab));
		EXPECT_EQ(focusId(), "menu");
		EXPECT_EQ(across->getScroll().x, across->getScrollMax().x);
		ASSERT_NO_FATAL_FAILURE(key(sitka::Key::Tab));
		EXPECT_EQ(focusId(), "label_food");
		ASSERT_NO_FATAL_FAILURE(times(2 * kColonists, sitka::Key::Tab, sitka::ModShift));
		EXPECT_EQ(focusId(), "dossier");
		EXPECT_EQ(across->getScroll().x, 0.0F);
		EXPECT_EQ(shown("work_more_left"), nullptr);

		// The cells, out to the last corner and back.
		for (int tabs = 0; !focusId().starts_with("cell_") && tabs < 60; ++tabs) {
			ASSERT_NO_FATAL_FAILURE(key(sitka::Key::Tab));
		}
		EXPECT_EQ(focusId(), "cell_food_everyone");
		const int rows = static_cast<int>(ecs::testing::shippedEntries().workRows.size());
		ASSERT_NO_FATAL_FAILURE(times(kColonists, sitka::Key::Right));
		ASSERT_NO_FATAL_FAILURE(times(rows - 1, sitka::Key::Down));
		EXPECT_TRUE(focusId().starts_with("cell_enjoy_nature_")) << focusId();
		EXPECT_EQ(down->getScroll().y, down->getScrollMax().y);
		ASSERT_NO_FATAL_FAILURE(times(rows - 2, sitka::Key::Up));
		EXPECT_EQ(down->getScroll().y, 0.0F) << "the second row, and the first above it";
		ASSERT_NO_FATAL_FAILURE(times(kColonists - 1, sitka::Key::Left));
		EXPECT_EQ(across->getScroll().x, 0.0F) << "the first colonist, and Everyone before him";
		ASSERT_NO_FATAL_FAILURE(key(sitka::Key::Up));
		ASSERT_NO_FATAL_FAILURE(key(sitka::Key::Left));
		EXPECT_EQ(focusId(), "cell_food_everyone");
		EXPECT_EQ(across->getScroll().x, 0.0F);
		EXPECT_EQ(down->getScroll().y, 0.0F);
		EXPECT_EQ(shown("work_more_left"), nullptr);
	}

	// From his dossier over the table: his column is marked and brought into view, and the rows stay.
	TEST_F(SceneLayout, WorkPrioritiesFromTheDossierOverTheTableTakesNoRowAway) {
		HudScene&				  scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		for (const ecs::WorkPrioritySetting setting : {ecs::kWorkForbidden, ecs::workPriorityOn()}) {
			ecs::setWorkPriority(scene.ecsWorld(), entries.workRows, scene.entities().colonist, entries.findWorkRow("mine"), setting);
			frame();
			frame();
			ASSERT_NE(shown("label_mine"), nullptr);
		}
		press("head_" + std::to_string(scene.entities().colonist));
		frame();
		press("dossier_work_priorities");
		frame();
		frame();
		EXPECT_EQ(shown("colonist_dossier"), nullptr);
		EXPECT_NE(shown("label_mine"), nullptr);
	}

	// Nothing is drawn again for a reading that says the same, and of one that doesn't only what differs.
	TEST_F(SceneLayout, TheWorkTableDrawsAgainOnlyTheNumbersThatChanged) {
		HudScene&  scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		const auto drawn = [this] {
			std::map<std::string, uint32_t> columns;
			for (const sitka::Component* line : childrenOf(*shown("work_labels"))) {
				nlohmann::json node;
				childrenOf(*line)[1]->describe(node);
				columns[childrenOf(*line)[1]->getId()] = node["columnsDrawn"];
			}
			return columns;
		};
		scene.ecsWorld().getComponent<ecs::Task>(scene.entities().colonist)->chain.row = ecs::testing::shippedEntries().findWorkRow("deconstruct");
		auto&	   history = scene.ecsWorld().getSystem<ecs::WorkHistorySystem>();
		const auto aMinuteOn = [&] {
			scene.ecsWorld().getSystem<ecs::TimeSystem>().skipTime(ecs::kSimulationSecondsPerGameMinute);
			history.update(0.0F);
			frame();
			frame();
		};
		aMinuteOn(); // the first sample: the trend begins, and nobody on the structures but her
		const std::map<std::string, uint32_t> first = drawn();
		ASSERT_TRUE(first.contains("numbers_deconstruct"));
		frame();
		aMinuteOn();
		EXPECT_EQ(drawn(), first) << "a minute of the hours done doesn't show";
		for (int minute = 0; minute < 5; ++minute) {
			aMinuteOn();
		}
		const auto brightness = [](const cedar::Color& color) { return (color.r + color.g + color.b) * color.a; };
		const auto allowedBrightness = [&](std::string_view row) {
			return brightness(*textsUnder(*childrenOf(*shown("numbers_" + std::string(row)))[3]).front()->getDeclaredStyle().color);
		};
		EXPECT_LT(allowedBrightness("food"), allowedBrightness("deconstruct")) << "nothing open";
		EXPECT_GT(allowedBrightness("food"), brightness(app->scenes().top()->ui().getTheme().get(tokens::color::textFaint)))
			<< "and still to be read";
		std::map<std::string, uint32_t> expected = first;
		++expected["numbers_construction"]; // six minutes of her work are 0.1 h
		++expected["numbers_deconstruct"];
		EXPECT_EQ(drawn(), expected);
	}

	// The keys are the topmost dialog's alone, whichever of the two was opened first, and Escape closes that one.
	TEST_F(SceneLayout, TheDossierOverTheWorkTableHoldsTheKeysUntilItCloses) {
		HudScene&  scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		const auto key = [this](sitka::Key pressed, bool repeat = false) {
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .repeat = repeat, .key = pressed});
			platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = pressed});
			frame();
			frame();
		};
		const auto focusIsIn = [this](std::string_view dialog) {
			for (const sitka::Component* node = app->scenes().top()->ui().focused().get(); node != nullptr; node = node->parent().get()) {
				if (node->getId() == dialog) {
					return true;
				}
			}
			return false;
		};
		const std::string head = "head_" + std::to_string(scene.entities().colonist);
		const uint64_t	  settings = ecs::workPrioritiesRevision(scene.ecsWorld());

		key(sitka::Key::P, true);
		ASSERT_TRUE(scene.hud().isWorkPrioritiesVisible()) << "the P that opened it, held";

		for (const bool dossierFirst : {false, true}) {
			SCOPED_TRACE(dossierFirst ? "a dossier open under the table" : "the table alone");
			if (dossierFirst) {
				scene.hud().showColonistDetails(scene.entities().newcomer);
				frame();
				scene.hud().showWorkPriorities();
				frame();
				EXPECT_TRUE(focusIsIn("work_priorities"));
			}
			press(head);
			frame();
			ASSERT_NE(shown("colonist_dossier"), nullptr);
			for (const sitka::Key covered :
				 {sitka::Key::X, sitka::Key::P, sitka::Key::Down, sitka::Key::Right, sitka::Key::Tab, sitka::Key::Tab}) {
				key(covered);
				EXPECT_TRUE(focusIsIn("colonist_dossier"));
			}
			EXPECT_EQ(ecs::workPrioritiesRevision(scene.ecsWorld()), settings);
			ASSERT_NE(shown("colonist_dossier"), nullptr);
			ASSERT_TRUE(scene.hud().isWorkPrioritiesVisible());

			key(sitka::Key::Escape);
			EXPECT_EQ(shown("colonist_dossier"), nullptr);
			ASSERT_TRUE(scene.hud().isWorkPrioritiesVisible());
			EXPECT_TRUE(focusIsIn("work_priorities"));
			key(sitka::Key::P);
			EXPECT_FALSE(scene.hud().isWorkPrioritiesVisible());
		}

		scene.hud().showColonistDetails(scene.entities().colonist);
		frame();
		press("dossier_work_priorities");
		frame();
		EXPECT_TRUE(focusIsIn("work_priorities"));
		press(head);
		frame();
		press("dossier_work_priorities");
		frame();
		EXPECT_EQ(shown("colonist_dossier"), nullptr) << "from the dossier over the table, back to the table";
		EXPECT_TRUE(focusIsIn("work_priorities"));
		key(sitka::Key::Escape);
		EXPECT_FALSE(scene.hud().isWorkPrioritiesVisible());
	}

	// Newcomers past the size it opened at, which was all its rows and columns needed.
	TEST_F(SceneLayout, TheWorkTableHoldsItsSizeAndFadesWhereColonistsRunOnPastIt) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		const sitka::Ref<sitka::Rectangle> panel = dialogPanel("work_priorities");
		ASSERT_NE(panel.get(), nullptr);
		const cedar::Vec2 opened = panel.get()->getSize();
		constexpr float kLeastRowsHeight = (12.0F * 24.0F) + 4.0F; // and the first and last's focus rings
		EXPECT_NEAR(shown("work_table")->getSize().y, kLeastRowsHeight, 0.5F) << "room for 12, with fewer listed";
		EXPECT_EQ(shown("work_across")->getScrollMax().x, 0.0F);
		EXPECT_NEAR(shown("work_across")->getSize().x, shown("work_cells")->getSize().x, 0.5F) << "as wide as its columns";
		EXPECT_EQ(shown("work_more_right"), nullptr);
		press("menu");
		ASSERT_NE(shown("work_column_menu"), nullptr);
		for (int index = 0; index < 4; ++index) {
			scene.addColonist("Bartholomew Okafor");
		}
		frame();
		frame();
		frame();
		EXPECT_EQ(panel.get()->getSize(), opened);
		EXPECT_EQ(shown("work_column_menu"), nullptr) << "it offers who there was as it opened";
		EXPECT_NE(shown("work_more_right"), nullptr);
		EXPECT_EQ(shown("work_more_left"), nullptr);
		sitka::Component* across = shown("work_across");
		across->scrollTo({across->getScrollMax().x * 0.5F, 0.0F});
		frame();
		EXPECT_NE(shown("work_more_right"), nullptr);
		EXPECT_NE(shown("work_more_left"), nullptr);
		across->scrollTo({across->getScrollMax().x, 0.0F});
		frame();
		EXPECT_EQ(shown("work_more_right"), nullptr);
		EXPECT_NE(shown("work_more_left"), nullptr);
	}

	// The names stay over the cells and the row labels beside them, so each is outside one of the two scrollers; the wheel
	// moves the table the same over all of it.
	TEST_F(SceneLayout, TheWheelGoesDownTheWorkTableAndWithShiftAcrossIt) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showWorkPriorities(); });
		for (int index = 0; index < 8; ++index) {
			scene.addColonist("Bartholomew Okafor");
		}
		press("work_show_all");
		(void)app::lintAt(*app, *platform, 1280, 720);
		frame();
		frame();
		frame();
		sitka::Component* down = shown("work_table");
		sitka::Component* across = shown("work_across");
		sitka::Component* heads = shown("work_heads");
		ASSERT_GT(down->getScrollMax().y, 0.0F);
		ASSERT_GT(across->getScrollMax().x, 0.0F);

		// The middle of each, and the gap to the left of a cell, all read before anything scrolls.
		const auto middleOf = [this](std::string_view id) {
			const cedar::Rect box = shown(id)->screenBounds();
			return cedar::Vec2{box.x + (box.width * 0.5F), box.y + (box.height * 0.5F)};
		};
		const cedar::Vec2 cell = middleOf("cell_foraging_everyone");
		const std::vector<std::pair<std::string_view, cedar::Vec2>> places{
			{"a cell", cell},
			{"between two cells", {shown("cell_foraging_everyone")->screenBounds().x - 0.5F, cell.y}},
			{"a name", middleOf("head_everyone")},
			{"a row that folds", middleOf("label_food")},
			{"a row that doesn't", middleOf("label_foraging")},
		};
		double time = 100.0;
		const auto wheelAt = [&](cedar::Vec2 uiPoint, std::uint8_t mods) {
			down->scrollTo({0.0F, 0.0F});
			across->scrollTo({0.0F, 0.0F});
			frame();
			const glm::vec2 point = glm::vec2{uiPoint.x, uiPoint.y} * app->uiLayoutScale();
			time += 1.0; // past the time a wheel stays with the scroller it began on
			sitka::Context& top = app->scenes().top()->ui();
			(void)top.dispatch({.type = sitka::InputEvent::Type::PointerMove, .time = time, .position = point});
			(void)top.dispatch({.type = sitka::InputEvent::Type::Scroll, .time = time, .mods = mods, .position = point, .scroll = {0.0F, -1.0F}});
			frame();
			EXPECT_EQ(heads->getScroll().x, across->getScroll().x);
			return cedar::Vec2{across->getScroll().x, down->getScroll().y};
		};
		for (const auto& [name, at] : places) {
			SCOPED_TRACE(name);
			const cedar::Vec2 plain = wheelAt(at, 0);
			EXPECT_EQ(plain.x, 0.0F);
			EXPECT_GT(plain.y, 0.0F);
			const cedar::Vec2 shifted = wheelAt(at, sitka::ModShift);
			EXPECT_GT(shifted.x, 0.0F);
			EXPECT_EQ(shifted.y, 0.0F);
		}
	}

	// As tall as its tallest recipe needs with the blocked note under it, and no taller, it keeps that size when its station
	// becomes blocked, whichever recipe is chosen, and however long the queue gets, the queue scrolling; opened again, it is
	// measured again.
	TEST_F(SceneLayout, TheCraftingDialogIsSizedByItsTallestRecipeAndHoldsIt) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showCraftingDialog(opened.entities().station, "CraftingArea"); });
		const sitka::Ref<sitka::Rectangle> panel = dialogPanel("crafting_dialog");
		ASSERT_NE(panel.get(), nullptr);
		const cedar::Vec2 opened = panel.get()->getSize();
		const auto		  recipes = assets::RecipeRegistry::Get().getRecipesForStation("CraftingArea");
		ASSERT_GT(recipes.size(), 1U);

		EXPECT_EQ(shown("crafting_blocked"), nullptr);
		const ecs::EntityID		 station = scene.entities().station;
		ecs::ColliderEntityIndex obstacles;
		static_cast<void>(obstacles.refresh(scene.ecsWorld(), assets::AssetRegistry::Get()));
		ecs::PlacedItemIndex& placedItems = scene.ecsWorld().registerSystem<ecs::PlacedItemSystem>().items();
		placedItems.refresh(obstacles, scene.ecsWorld(), assets::AssetRegistry::Get());
		placedItems.setUse(station, false, ecs::UseState::Blocked, {}, false);
		ASSERT_TRUE(ecs::nowhereToStand(scene.ecsWorld(), station));
		frame();

		float leastEmpty = std::numeric_limits<float>::infinity();
		for (const assets::RecipeDef* recipe : recipes) {
			press("crafting_recipe_" + recipe->defName);
			frame();
			EXPECT_EQ(panel.get()->getSize().x, opened.x) << recipe->defName;
			EXPECT_EQ(panel.get()->getSize().y, opened.y) << recipe->defName;
			for (const char* column : {"crafting_recipes", "crafting_details", "crafting_queue"}) {
				leastEmpty = std::min(leastEmpty, emptyUnder(column));
			}
			const sitka::Component* note = shown("crafting_blocked");
			ASSERT_NE(note, nullptr) << recipe->defName;
			const cedar::Rect noteBounds = note->screenBounds();
			const cedar::Rect column = shown("crafting_details")->screenBounds();
			EXPECT_GE(noteBounds.y, column.y) << recipe->defName;
			EXPECT_LE(noteBounds.y + noteBounds.height, column.y + column.height + 0.5F) << recipe->defName << ": the note is cut off";
			EXPECT_EQ(shown("crafting_details")->getScroll().y, 0.0F) << recipe->defName;
		}
		EXPECT_NEAR(leastEmpty, 0.0F, 0.5F) << "with the note, the tallest column fills the dialog and doesn't scroll";

		auto* queue = scene.ecsWorld().getComponent<ecs::WorkQueue>(scene.entities().station);
		ASSERT_NE(queue, nullptr);
		queue->addJob("Winter Overcoat Lined in Fur With Wooden Toggles in Reed Cloth"); // an unknown recipe's name is its label
		constexpr int kLongQueue = 30;
		for (int job = 0; job < kLongQueue; ++job) {
			queue->addJob("Recipe_Queued" + std::to_string(job));
		}
		frame();
		frame();
		EXPECT_LT(emptyUnder("crafting_queue"), 0.0F) << "the long queue scrolls";
		EXPECT_EQ(panel.get()->getSize().x, opened.x);
		EXPECT_EQ(panel.get()->getSize().y, opened.y) << "with a long queue";
		EXPECT_EQ(lintEverywhere(), "");

		scene.hud().hideCraftingDialog();
		frame();
		scene.hud().showCraftingDialog(scene.entities().station, "CraftingArea");
		frame();
		const sitka::Ref<sitka::Rectangle> reopened = dialogPanel("crafting_dialog");
		ASSERT_NE(reopened.get(), nullptr);
		EXPECT_GT(reopened.get()->getSize().y, opened.y) << "measured with the long queue";
	}

	// A station with more recipes than any window has room for: the dialog stops at the cap and its list scrolls.
	TEST_F(SceneLayout, TheCraftingDialogStopsAtTheCapWithItsListScrolling) {
		struct ShippedRecipesAgain {
			~ShippedRecipesAgain() {
				assets::RecipeRegistry::Get().clear();
				assets::RecipeRegistry::Get().loadRecipesFromFolder(test_support::repoRoot() / "assets" / "recipes");
			}
		};
		const ShippedRecipesAgain shippedAgain;
		constexpr int			  kManyRecipes = 80;
		for (int extra = 0; extra < kManyRecipes; ++extra) {
			assets::RecipeDef recipe;
			recipe.defName = "Recipe_Extra" + std::to_string(extra);
			recipe.label = "Extra " + std::to_string(extra);
			recipe.stationDefName = "CraftingArea";
			recipe.innate = true;
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		}
		openHud([](HudScene& opened) { opened.hud().showCraftingDialog(opened.entities().station, "CraftingArea"); });
		const sitka::Ref<sitka::Rectangle> panel = dialogPanel("crafting_dialog");
		ASSERT_NE(panel.get(), nullptr);
		EXPECT_EQ(
			everywhere([this, &panel](const WindowSize& window) {
				(void)app::lintAt(*app, *platform, window.width, window.height);
				std::vector<std::string> wrong;
				const float				 cap = kDialogMaxHeightShare * app->scenes().top()->ui().getCanvas().y;
				if (std::abs(panel.get()->getSize().y - cap) > 0.5F) {
					wrong.push_back(std::format("{:g} tall, not the cap's {:g}", panel.get()->getSize().y, cap));
				}
				if (emptyUnder("crafting_recipes") >= 0.0F) {
					wrong.emplace_back("the list doesn't scroll");
				}
				return wrong;
			}),
			""
		);
		EXPECT_EQ(lintEverywhere(), "");
	}

	// As tall as Configuration needs with every category open, it keeps that size as a category is closed and opened again,
	// rows are unticked, and the container becomes somebody's with a long name. Only the rows ever scroll.
	TEST_F(SceneLayout, TheStorageDialogIsSizedByItsOpenRowsAndHoldsIt) {
		HudScene& scene = openHud();
		app->setUiScale(kRoomForEveryRow);
		frame();
		const ecs::EntityID				   box = scene.entities().storageContainer;
		scene.hud().showStorageConfigDialog(box, "StorageBox");
		frame();
		frame();
		const sitka::Ref<sitka::Rectangle> panel = dialogPanel("storage_dialog");
		ASSERT_NE(panel.get(), nullptr);
		const cedar::Vec2 opened = panel.get()->getSize();
		ASSERT_LT(opened.y, kDialogMaxHeightShare * app->scenes().top()->ui().getCanvas().y) << "pinned to the cap on the reference";
		const auto holds = [&](const char* after) {
			SCOPED_TRACE(after);
			frame();
			EXPECT_EQ(panel.get()->getSize().x, opened.x);
			EXPECT_EQ(panel.get()->getSize().y, opened.y);
			EXPECT_EQ(unexpectedScrollbars({{.id = "configuration_rows", .belowCanvasHeight = opened.y / kDialogMaxHeightShare}}), "");
			EXPECT_EQ(lintEverywhere(), "");
			app->setUiScale(kRoomForEveryRow);
			frame();
		};
		holds("as it opened");
		EXPECT_EQ(shown("configuration_rows")->getScrollMax().y, 0.0F);
		EXPECT_NEAR(emptyUnder("configuration_rows"), shown("configuration_rows")->getLayout().padding.bottom, 1.0F)
			<< "just as tall as its rows";
		press("configuration_category_RawMaterial_fold");
		EXPECT_EQ(shown("configuration_item_Wood"), nullptr);
		holds("with a category closed");
		press("configuration_category_RawMaterial_name");
		ASSERT_NE(shown("configuration_item_Wood"), nullptr) << "its name opens it as its arrow does";
		EXPECT_NE(shown("configuration_item_Wood_priority"), nullptr) << "and unticks nothing";
		holds("with it open again");

		press("configuration_everything_tick");
		frame();
		if (shown("configuration_item_Wood_priority") != nullptr) {
			press("configuration_everything_tick");
			frame();
		}
		EXPECT_EQ(shown("configuration_item_Wood_priority"), nullptr) << "nothing to set on a row that isn't ticked";
		holds("with nothing ticked");
		press("configuration_everything_tick");
		holds("with everything ticked");
		EXPECT_NE(shown("configuration_item_Wood_minimum"), nullptr);

		scene.ecsWorld().getComponent<ecs::Colonist>(scene.entities().colonist)->name = "Bartholomew Maximilian Montgomery Featherstonhaugh";
		ecs::setOwner(scene.ecsWorld(), box, scene.entities().colonist);
		frame();
		EXPECT_EQ(shownWords("configuration_headings"), (std::vector<std::string>{"Takes", "Current", "Priority", "Maximum"}));
		EXPECT_EQ(shown("configuration_item_Wood_minimum"), nullptr);
		EXPECT_NE(shown("configuration_item_Wood_maximum"), nullptr);
		holds("somebody's");
	}

	// What is typed in a row, its focus, and its open menu are the player's while the world changes the row under them.
	TEST_F(SceneLayout, ARowOfTheStorageDialogIsEditedInPlace) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showStorageConfigDialog(opened.entities().storageContainer, "StorageBox"); });
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID box = scene.entities().storageContainer;
		sitka::Context&		context = app->scenes().top()->ui();
		const auto			ruleOf = [&] {
			 return *world.getComponent<ecs::StorageConfiguration>(box)->governingRule("Wood", assets::ItemCategory::RawMaterial);
		};
		const auto textOf = [this](const char* id) { return static_cast<const sitka::TextInput*>(shown(id))->getText(); };
		const auto type = [this](std::u32string_view text) {
			for (const char32_t character : text) {
				platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = character});
			}
			frame();
		};
		const auto key = [this](sitka::Key pressed) {
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .key = pressed});
			frame();
			platform->push({.type = sitka::InputEvent::Type::KeyUp, .key = pressed});
			frame();
		};
		press("configuration_everything_tick");
		frame();
		if (shown("configuration_item_Wood_minimum") == nullptr) {
			press("configuration_everything_tick");
			frame();
		}
		static_cast<sitka::Component*>(shown("configuration_item_Wood_minimum"))->focus();
		frame();
		type(U"1x-2");
		EXPECT_EQ(textOf("configuration_item_Wood_minimum"), "12") << "only digits";
		EXPECT_EQ(ruleOf().minAmount, 0U) << "half typed";
		addItem(*world.getComponent<ecs::Inventory>(box), "Wood", 3);
		frame();
		EXPECT_EQ(shownWords("configuration_item_Wood_current").front(), "3");
		EXPECT_EQ(textOf("configuration_item_Wood_minimum"), "12");
		EXPECT_TRUE(shown("configuration_item_Wood_minimum")->isFocused());
		key(sitka::Key::Escape);
		EXPECT_EQ(textOf("configuration_item_Wood_minimum"), "0");
		EXPECT_TRUE(scene.hud().isStorageConfigVisible()) << "the number's escape, not the dialog's";
		type(U"200");
		key(sitka::Key::Enter);
		EXPECT_EQ(ruleOf().minAmount, 200U);

		// A click selects the number and a second one places the caret; Enter selects it again.
		static_cast<sitka::Component*>(shown("configuration_item_Wood_priority"))->focus();
		frame();
		press("configuration_item_Wood_minimum");
		type(U"50");
		key(sitka::Key::Enter);
		EXPECT_EQ(ruleOf().minAmount, 50U);
		press("configuration_item_Wood_minimum");
		type(U"1");
		EXPECT_EQ(textOf("configuration_item_Wood_minimum"), "501");
		key(sitka::Key::Escape);
		EXPECT_EQ(textOf("configuration_item_Wood_minimum"), "50");
		type(U"7");
		EXPECT_EQ(textOf("configuration_item_Wood_minimum"), "7") << "Escape selects the number it puts back";
		key(sitka::Key::Enter);
		type(U"12");
		key(sitka::Key::Enter);
		EXPECT_EQ(ruleOf().minAmount, 12U);

		static_cast<sitka::Component*>(shown("configuration_item_Wood_maximum"))->focus();
		frame();
		type(U"8");
		static_cast<sitka::Component*>(shown("configuration_item_Wood_priority"))->focus();
		frame();
		frame();
		EXPECT_EQ(ruleOf().maxAmount, 8U) << "counted on leaving the field";
		EXPECT_EQ(textOf("configuration_item_Wood_minimum"), "8") << "what the maximum leaves of the minimum";
		static_cast<sitka::Component*>(shown("configuration_item_Wood_maximum"))->focus();
		frame();
		key(sitka::Key::Backspace);
		key(sitka::Key::Enter);
		frame();
		EXPECT_EQ(ruleOf().maxAmount, 0U) << "emptied";
		EXPECT_EQ(textOf("configuration_item_Wood_minimum"), "12");

		const std::size_t overlaysBefore = context.overlays().size();
		press("configuration_item_Wood_priority");
		ASSERT_GT(context.overlays().size(), overlaysBefore);
		addItem(*world.getComponent<ecs::Inventory>(box), "Wood", 1);
		frame();
		EXPECT_EQ(shownWords("configuration_item_Wood_current").front(), "4");
		EXPECT_GT(context.overlays().size(), overlaysBefore) << "its menu stays open";
		key(sitka::Key::Escape);

		// A 0 is typed over wherever the caret is.
		press("configuration_item_Stick_minimum");
		press("configuration_item_Stick_minimum");
		key(sitka::Key::Home);
		type(U"25");
		EXPECT_EQ(textOf("configuration_item_Stick_minimum"), "25");
		key(sitka::Key::Escape);
		type(U"12");
		key(sitka::Key::Enter);

		// Paste goes over the number as typing does, and one with no digit in it leaves the number alone.
		for (const auto& [pasted, read] : {std::pair{"none", "12"}, std::pair{"", "12"}, std::pair{"\n", "12"}, std::pair{"1,000", "1000"}}) {
			platform->setClipboardText(pasted);
			platform->push({.type = sitka::InputEvent::Type::KeyDown, .mods = sitka::ModControl, .key = sitka::Key::V});
			frame();
			EXPECT_EQ(textOf("configuration_item_Stick_minimum"), read);
		}
		// Over a part of it too.
		platform->setClipboardText("none");
		platform->push({.type = sitka::InputEvent::Type::KeyDown, .mods = sitka::ModShift, .key = sitka::Key::Left});
		platform->push({.type = sitka::InputEvent::Type::KeyDown, .mods = sitka::ModControl, .key = sitka::Key::V});
		frame();
		EXPECT_EQ(textOf("configuration_item_Stick_minimum"), "1000");
		key(sitka::Key::Escape);

		// A number longer than the field is left as it is by going through the field.
		world.getComponent<ecs::StorageConfiguration>(box)->setRule(
			{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 12345678}
		);
		frame();
		static_cast<sitka::Component*>(shown("configuration_item_Wood_minimum"))->focus();
		frame();
		static_cast<sitka::Component*>(shown("configuration_item_Wood_maximum"))->focus();
		frame();
		EXPECT_EQ(ruleOf().minAmount, 12345678U);
	}

	// A number half typed counts for the container it was typed for, whatever takes the dialog off it.
	TEST_F(SceneLayout, AHalfTypedNumberCountsAsTheStorageDialogGoes) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showStorageConfigDialog(opened.entities().storageContainer, "StorageBox"); });
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID box = scene.entities().storageContainer;
		const ecs::EntityID other = world.createEntity();
		world.addComponent<ecs::Appearance>(other, ecs::Appearance{"StorageBox"});
		world.addComponent<ecs::Inventory>(other, ecs::Inventory::createForStorage());
		world.addComponent<ecs::StorageConfiguration>(
			other, ecs::StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial})
		);
		const auto woodIn = [&world](ecs::EntityID container) {
			return *world.getComponent<ecs::StorageConfiguration>(container)->governingRule("Wood", assets::ItemCategory::RawMaterial);
		};
		const auto type = [this](const char* id, char32_t digit) {
			press(id);
			platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = digit});
			frame();
		};

		type("configuration_item_Wood_minimum", U'7');
		ASSERT_EQ(woodIn(box).minAmount, 0U);
		clickAt({3.0F, 3.0F});
		EXPECT_FALSE(scene.hud().isStorageConfigVisible());
		EXPECT_EQ(woodIn(box).minAmount, 7U) << "closed by a press beside it";

		scene.hud().showStorageConfigDialog(box, "StorageBox");
		frame();
		frame();
		type("configuration_item_Wood_maximum", U'9');
		ASSERT_EQ(woodIn(box).maxAmount, 0U);
		scene.hud().showStorageConfigDialog(other, "StorageBox");
		frame();
		frame();
		EXPECT_EQ(woodIn(box).maxAmount, 9U) << "moved to another container";
		EXPECT_EQ(woodIn(other).maxAmount, 0U);
		EXPECT_EQ(static_cast<const sitka::TextInput*>(shown("configuration_item_Wood_maximum"))->getText(), "");
	}

	// The icon says under a resting pointer what is wrong now, in the critical colour or, for a full container, the warning's.
	TEST_F(SceneLayout, TheStorageDialogsIconSaysWhatIsWrong) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showStorageConfigDialog(opened.entities().storageContainer, "StorageBox"); });
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID box = scene.entities().storageContainer;
		auto&				stored = *world.getComponent<ecs::Inventory>(box);
		constexpr const char* kIcon = "configuration_item_SmallStone_current_problem";
		using Words = std::vector<std::string>;
		const auto isColored = [&](sitka::ColorToken token) {
			const cedar::Color color = shown(kIcon)->getStyle().color.value_or(cedar::Color::white());
			return color.toVec4() == app->scenes().top()->ui().getTheme().get(token).toVec4();
		};
		addItem(stored, "Stick", 1);
		frame();
		EXPECT_EQ(shown(kIcon), nullptr);

		world.getComponent<ecs::StorageConfiguration>(box)->setRule(
			{.defName = "SmallStone", .category = assets::ItemCategory::RawMaterial, .minAmount = 5}
		);
		frame();
		ASSERT_NE(shown(kIcon), nullptr);
		EXPECT_TRUE(isColored(tokens::color::statusCrit));
		const cedar::Rect icon = shown(kIcon)->screenBounds();
		restAt({icon.x + (icon.width * 0.5F), icon.y + (icon.height * 0.5F)});
		EXPECT_EQ(hoverWords(), Words{"No known source"});

		stored.maxCapacity = 1;
		frame();
		frame();
		ASSERT_NE(shown(kIcon), nullptr);
		EXPECT_TRUE(isColored(tokens::color::statusWarn));
		EXPECT_EQ(hoverWords(), Words{"No room for more"}) << "the open hover follows";

		world.getComponent<ecs::StorageConfiguration>(box)->setRule(
			{.defName = "SmallStone", .category = assets::ItemCategory::RawMaterial, .priority = ecs::StoragePriority::High}
		);
		frame();
		frame();
		EXPECT_EQ(shown(kIcon), nullptr);
		EXPECT_EQ(tooltip(), nullptr);
	}

	// The Contents tab empty, with three kinds, and with forty under long names and an owner's: it holds together, in the
	// size the dialog opened with, and only its rows scroll. Opened with the forty in it, the dialog is as tall as they need.
	TEST_F(SceneLayout, TheStorageDialogsContentsHoldTogether) {
		HudScene&			scene = openHud();
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID box = scene.entities().storageContainer;
		auto&				stored = *world.getComponent<ecs::Inventory>(box);
		using Words = std::vector<std::string>;
		// As tall as it opens where there is room for all of it.
		const auto opensAt = [&] {
			app->setUiScale(kRoomForEveryRow);
			frame();
			scene.hud().showStorageConfigDialog(box, "StorageBox");
			frame();
			frame();
			const float height = dialogPanel("storage_dialog").get()->getSize().y;
			scene.hud().hideStorageConfigDialog();
			app->setUiScale(theme::kDefaultInterfaceSize);
			frame();
			return height;
		};
		const float withNothingInIt = opensAt();
		scene.hud().showStorageConfigDialog(box, "StorageBox");
		frame();
		frame();
		const sitka::Ref<sitka::Rectangle> panel = dialogPanel("storage_dialog");
		ASSERT_NE(panel.get(), nullptr);
		const cedar::Vec2 opened = panel.get()->getSize();
		const auto		  holds = [&](const char* with) {
			   SCOPED_TRACE(with);
			   frame();
			   EXPECT_EQ(panel.get()->getSize().x, opened.x);
			   EXPECT_EQ(panel.get()->getSize().y, opened.y);
			   EXPECT_EQ(lintEverywhere(), "");
		};
		EXPECT_EQ(shownWords("storage_dialog_fullness"), (Words{"Empty", "0 / " + std::to_string(stored.maxCapacity) + " slots"}));
		EXPECT_NE(shown("configuration_rows"), nullptr) << "Configure opens it on Configuration";
		EXPECT_EQ(shown("storage_contents_table"), nullptr);

		press("tab_storage_contents");
		frame();
		EXPECT_EQ(shown("configuration_rows"), nullptr);
		EXPECT_EQ(shownWords("storage_contents_table"), Words{"Empty"});
		holds("nothing in it");
		EXPECT_EQ(unexpectedScrollbars({}), "");

		addItem(stored, "Stick", 3);
		addItem(stored, "Wood", 7);
		ASSERT_TRUE(stored.addItem(ecs::makeGoods(world, "Shirt", 1, "MaterialOne")).empty());
		const ecs::EntityID shirt = stored.items.back().uniqueItem;
		frame();
		EXPECT_EQ(shownWords("contents_headings"), (Words{"Item", "Count", "Material"}));
		press("contents_category_RawMaterial");
		const sitka::Component* const category = shown("contents_category_RawMaterial");
		ASSERT_TRUE(category->isFocused());
		ecs::setOwner(world, stored.items.back().uniqueItem, scene.entities().colonist);
		frame();
		EXPECT_EQ(shownWords("contents_headings").back(), "Owner");
		EXPECT_EQ(shownWords("contents_category_RawMaterial"), (Words{"Raw Materials", "10", "-", "-"})) << "closed, it still counts them";
		EXPECT_EQ(shown("contents_category_RawMaterial"), category);
		EXPECT_TRUE(category->isFocused()) << "as the Owner column comes";
		ecs::setOwner(world, stored.items.back().uniqueItem, ecs::kInvalidEntity);
		frame();
		EXPECT_TRUE(category->isFocused()) << "and goes";
		press("contents_category_RawMaterial");
		frame();
		EXPECT_EQ(
			shownWords("contents_rows"),
			(Words{"Raw Materials", "10", "-", "Stick", "3", "-", "Wood", "7", "-", "Clothing", "1", "-", "Shirt", "1", "Material One"})
		);
		holds("three kinds");
		EXPECT_EQ(unexpectedScrollbars({}), "");

		world.getComponent<ecs::Colonist>(scene.entities().colonist)->name = "Bartholomew Featherstonehaugh";
		ecs::setOwner(world, stored.items.back().uniqueItem, scene.entities().colonist);
		ecs::setOwner(world, box, scene.entities().colonist);
		for (int kind = 3; kind < 40; ++kind) {
			addItem(stored, std::format("Kind of thing number {:02} with a longwindedandunbrokenappellationbesides", kind), 1);
		}
		frame();
		EXPECT_EQ(shownWords("contents_headings").back(), "Owner");
		holds("forty kinds");
		EXPECT_EQ(unexpectedScrollbars({{.id = "contents_rows"}, {.id = "container_current_list"}, {.id = "colonist_list"}}), "");

		// The Owner column comes and goes with an axe's owner, and the shirt's row keeps the focus and the list its place.
		ecs::setOwner(world, shirt, ecs::kInvalidEntity);
		ASSERT_TRUE(stored.addItem(ecs::makeGoods(world, "AxePrimitive", 1)).empty());
		const ecs::EntityID axe = stored.items.back().uniqueItem;
		frame();
		sitka::Component* const shirtRow = shown("contents_row_Shirt_MaterialOne_0");
		ASSERT_NE(shirtRow, nullptr);
		const sitka::ComponentId shirtRowId = shirtRow->self().componentId();
		shirtRow->focus();
		frame();
		ASSERT_TRUE(shirtRow->isFocused());
		sitka::Component* const rows = shown("contents_rows");
		rows->scrollTo({0.0F, 200.0F});
		frame();
		ASSERT_EQ(rows->getScroll().y, 200.0F);
		for (const ecs::EntityID owner : {scene.entities().colonist, ecs::kInvalidEntity}) {
			SCOPED_TRACE(owner != ecs::kInvalidEntity ? "as the Owner column comes" : "and goes");
			ecs::setOwner(world, axe, owner);
			frame();
			EXPECT_EQ(shownWords("contents_headings").back(), owner != ecs::kInvalidEntity ? "Owner" : "Material");
			const sitka::Component* const row = shown("contents_row_Shirt_MaterialOne_0");
			ASSERT_NE(row, nullptr);
			EXPECT_EQ(row->self().componentId(), shirtRowId);
			EXPECT_TRUE(row->isFocused());
			EXPECT_EQ(rows->getScroll().y, 200.0F);
		}
		ecs::setOwner(world, shirt, scene.entities().colonist);
		press("tab_storage_configuration");
		frame();
		EXPECT_EQ(panel.get()->getSize().x, opened.x) << "back on Configuration";
		EXPECT_EQ(panel.get()->getSize().y, opened.y) << "back on Configuration";

		scene.hud().hideStorageConfigDialog();
		frame();
		EXPECT_GT(opensAt(), withNothingInIt) << "Contents is the larger tab";
		scene.hud().showStorageConfigDialog(box, "StorageBox");
		frame();
		frame();
		const cedar::Vec2 taller = dialogPanel("storage_dialog").get()->getSize();
		EXPECT_EQ(taller.x, opened.x);
		press("tab_storage_contents");
		frame();
		EXPECT_EQ(dialogPanel("storage_dialog").get()->getSize().y, taller.y);
		EXPECT_EQ(lintEverywhere(), "");
	}

	// A press on an entry in the panel's Current opens the dialog on Contents at the item's first row. What comes and goes from
	// there on leaves the rows where they are scrolled to, and a closed category closed until the dialog is opened again.
	TEST_F(SceneLayout, AnEntryInThePanelOpensTheContentsAtItsRow) {
		HudScene&			scene = openHud();
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID box = scene.entities().storageContainer;
		auto&				stored = *world.getComponent<ecs::Inventory>(box);
		addItem(stored, "Wood", 90);
		for (int kind = 10; kind < 45; ++kind) {
			addItem(stored, std::format("Kind of thing number {}", kind), 1);
		}
		scene.selection = FurnitureSelection{.entityId = box, .defName = "StorageBox", .point = {}, .isPackaged = false};
		frame();
		frame();
		shown("container_current_list")->scrollTo({0.0F, 10000.0F});
		frame();
		press("container_current_Kind of thing number 44");
		frame();
		frame();
		sitka::Component* const rows = shown("contents_rows");
		ASSERT_NE(rows, nullptr);
		const auto rowOf = [this](const std::string& defName) { return shown("contents_row_" + defName + "__0"); };
		const auto inSight = [&](const sitka::Component* row) {
			const cedar::Rect box = rows->screenBounds();
			const cedar::Rect line = row->screenBounds();
			return line.y >= box.y - 0.5F && line.bottom() <= box.bottom() + 0.5F;
		};
		ASSERT_NE(rowOf("Kind of thing number 44"), nullptr);
		EXPECT_TRUE(inSight(rowOf("Kind of thing number 44")));
		const float scrolled = rows->getScroll().y;
		EXPECT_GT(scrolled, 0.0F);

		const sitka::ComponentId wood = rowOf("Wood")->self().componentId();
		addItem(stored, "Wood", 5);
		frame();
		EXPECT_EQ(shownWords("contents_row_Wood__0"), (std::vector<std::string>{"Wood", "95"}));
		EXPECT_EQ(rowOf("Wood")->self().componentId(), wood) << "its own row, updated in place";
		EXPECT_EQ(rows->getScroll().y, scrolled);
		press("tab_storage_configuration");
		frame();
		press("tab_storage_contents");
		frame();
		EXPECT_EQ(rows->getScroll().y, scrolled) << "after a look at Configuration";

		rows->scrollTo({0.0F, 0.0F});
		frame();
		press("contents_category_RawMaterial");
		frame();
		EXPECT_EQ(rowOf("Wood"), nullptr);
		addItem(stored, "Wood", 1);
		addItem(stored, "Stick", 1);
		frame();
		EXPECT_EQ(rowOf("Stick"), nullptr) << "still closed";
		scene.hud().showStorageContents(box, "StorageBox", "Kind of thing number 44");
		frame();
		EXPECT_NE(rowOf("Wood"), nullptr) << "every category is open again, not only the item's";
		EXPECT_TRUE(inSight(rowOf("Kind of thing number 44")));

		scene.hud().showStorageConfigDialog(box, "StorageBox");
		frame();
		EXPECT_NE(shown("configuration_rows"), nullptr);
	}

	// A press on a garment's row closes the dialog and opens the garment's own panel, whose arrow over the title goes back to
	// the container until the garment leaves it. A row of materials does nothing.
	TEST_F(SceneLayout, AGarmentsRowOpensItsOwnPanel) {
		HudScene&				  scene = openHud();
		ecs::World&				  world = scene.ecsWorld();
		const ecs::EntityID		  box = scene.entities().storageContainer;
		auto&					  stored = *world.getComponent<ecs::Inventory>(box);
		assets::PlacementExecutor placement{assets::AssetRegistry::Get()};
		const std::string		  material = "Cloth of a kind with a name long enough to go over the end of its line twice";
		world.getComponent<ecs::Colonist>(scene.entities().colonist)->name = "Bartholomew Featherstonehaugh";
		addItem(stored, "Wood", 3);
		ASSERT_TRUE(stored.addItem(ecs::makeGoods(world, "Shirt", 2, material)).empty());
		const ecs::EntityID shirt = stored.items[1].uniqueItem;
		ecs::setOwner(world, shirt, scene.entities().colonist);
		const std::string row = "contents_row_Shirt_" + material + "_" + std::to_string(scene.entities().colonist);
		const auto		  openContents = [&] {
			   scene.hud().showStorageContents(box, "StorageBox", "Shirt");
			   frame();
			   frame();
		};
		scene.selection = FurnitureSelection{.entityId = box, .defName = "StorageBox", .point = {}, .isPackaged = false};
		const Selection container = *scene.selection;
		openContents();
		const cedar::Rect wood = shown("contents_row_Wood__0")->screenBounds();
		clickAt({wood.x + (wood.width * 0.5F), wood.y + (wood.height * 0.5F)});
		EXPECT_TRUE(scene.hud().isStorageConfigVisible());
		EXPECT_TRUE(*scene.selection == container) << "materials open nothing";
		EXPECT_FALSE(shown("contents_row_Wood__0")->getCursor().has_value()) << "and don't look as if they did";
		ASSERT_NE(shown(row), nullptr);
		EXPECT_EQ(shown(row)->getCursor(), sitka::Cursor::Pointer);

		press(row);
		EXPECT_FALSE(scene.hud().isStorageConfigVisible());
		EXPECT_TRUE(*scene.selection == Selection(ItemSelection{.entityId = shirt, .container = box}));
		frame();
		frame();
		ASSERT_NE(shown("entity_info_back"), nullptr);
		EXPECT_LE(shown("entity_info_back")->screenBounds().bottom(), shown("entity_info_name")->screenBounds().y);
		EXPECT_EQ(shownWords("entity_info_name"), std::vector<std::string>{"Shirt, " + material});
		const std::vector<std::string> rows = shownWords("entity_info_slots");
		for (const char* menu : {"Owner:", "Worn by:"}) {
			EXPECT_NE(std::ranges::find(rows, menu), rows.end()) << menu;
		}
		EXPECT_EQ(lintEverywhere(), "");

		press("entity_info_back");
		frame();
		const auto* back = std::get_if<FurnitureSelection>(&*scene.selection);
		ASSERT_NE(back, nullptr);
		EXPECT_EQ(back->entityId, box);
		EXPECT_EQ(shown("entity_info_back"), nullptr);

		openContents();
		press(row);
		frame();
		ASSERT_NE(shown("entity_info_back"), nullptr);
		ASSERT_TRUE(world.getComponent<ecs::Inventory>(scene.entities().colonist)->addItem(stored.takeFromSlot(1, 1)).empty());
		scene.selection = liveSelection(
			*scene.selection,
			{.entities = world, .placement = placement, .construction = scene.drawing().world(), .fields = scene.fields(), .rooms = {}}
		);
		frame();
		EXPECT_EQ(shown("entity_info_back"), nullptr) << "it has left the container";
		EXPECT_EQ(shownWords("entity_info_name"), std::vector<std::string>{"Shirt, " + material}) << "and its panel is still open";
		EXPECT_EQ(lintEverywhere(), "");
	}

	// The dialog's owner menu is the panel's: whoever it names has the container, and the title says so.
	TEST_F(SceneLayout, TheStorageDialogsMenuGivesTheContainerAway) {
		HudScene&			scene = openHud();
		const ecs::EntityID box = scene.entities().storageContainer;
		scene.hud().showStorageConfigDialog(box, "StorageBox");
		frame();
		frame();
		EXPECT_EQ(shownWords("storage_dialog_owner"), (std::vector<std::string>{"Owner:", "Shared"}));
		const cedar::Rect menu = childrenOf(*shown("storage_dialog_owner")).back()->screenBounds();
		const glm::vec2	  middle = glm::vec2{menu.x + (menu.width * 0.5F), menu.y + (menu.height * 0.5F)} * app->uiLayoutScale();
		using Type = sitka::InputEvent::Type;
		for (const Type type : {Type::PointerMove, Type::PointerDown, Type::PointerUp}) {
			platform->push({.type = type, .position = middle});
		}
		frame();
		for (const sitka::Key key : {sitka::Key::Down, sitka::Key::Enter}) {
			platform->push({.type = Type::KeyDown, .key = key});
			platform->push({.type = Type::KeyUp, .key = key});
			frame();
		}
		EXPECT_EQ(ecs::ownerOf(scene.ecsWorld(), box), scene.entities().colonist);
		frame();
		const std::string name = scene.ecsWorld().getComponent<ecs::Colonist>(scene.entities().colonist)->name;
		EXPECT_EQ(shownWords("storage_dialog_owner"), (std::vector<std::string>{"Owner:", name}));
		const auto words = shownWords("storage_dialog");
		EXPECT_NE(std::ranges::find(words, "Storage Box (" + name + "'s)"), words.end());
	}

	// A picture is built once and kept until the ui's scale changes, or the view config or the assets reload.
	TEST_F(SceneLayout, AGarmentsPictureIsKept) {
		auto&			registry = assets::AssetRegistry::Get();
		GarmentPictures pictures;
		const auto*		shirt = &pictures.picture(registry, "Shirt", "", 20.0F, 1.0F);
		EXPECT_FALSE(shirt->indices.empty());
		EXPECT_FALSE(pictures.picture(registry, "Trousers", "", 20.0F, 1.0F).indices.empty());
		EXPECT_EQ(&pictures.picture(registry, "Shirt", "", 20.0F, 1.0F), shirt);
		EXPECT_EQ(pictures.size(), 2U);
		EXPECT_FALSE(pictures.picture(registry, "Shirt", "", 20.0F, 2.0F).indices.empty());
		EXPECT_EQ(pictures.size(), 1U) << "none is kept from the other scale";

		const auto addTrousers = [&] { (void)pictures.picture(registry, "Trousers", "", 20.0F, 2.0F); };
		addTrousers();
		ASSERT_EQ(pictures.size(), 2U);
		const assets::ViewConfig before = assets::GameViewConfig::Get().config();
		assets::ViewConfig		 wider = before;
		wider.outlineWidthMeters *= 2.0F;
		assets::GameViewConfig::Get().run(wider);
		addTrousers();
		EXPECT_EQ(pictures.size(), 1U) << "none is kept from the other view config";
		assets::GameViewConfig::Get().run(before);

		(void)pictures.picture(registry, "Shirt", "", 20.0F, 2.0F);
		addTrousers();
		ASSERT_EQ(pictures.size(), 2U);
		registry.overrideGeneratorParams("Shirt", {}); // moves the generation, as a reload does
		addTrousers();
		EXPECT_EQ(pictures.size(), 1U) << "none is kept from the assets before a reload";
	}

	// Packed into its crate or destroyed, a station or a storage container takes the dialog open on it the same frame,
	// and the menu open from it, the focus in it and the number half typed in it go too.
	TEST_F(SceneLayout, ACraftingOrStorageDialogClosesWithItsThing) {
		HudScene&				scene = openHud();
		ecs::World&				world = scene.ecsWorld();
		sitka::Context&			context = app->scenes().top()->ui();
		const std::size_t		overlaysBefore = context.overlays().size();
		const world::WorldPoint back = ecs::test::pointFromLanding(glm::vec2{4.0F, 6.0F});
		const auto				crated = [&world](ecs::EntityID thing) { ecs::package(world, thing, ecs::Packaged{}); };
		const auto				destroyed = [&world](ecs::EntityID thing) { world.destroyEntity(thing); };

		const ecs::EntityID station = scene.entities().station;
		const auto			openCrafting = [&] {
			 scene.hud().showCraftingDialog(station, "CraftingArea");
			 frame();
			 ASSERT_TRUE(scene.hud().isCraftingDialogVisible());
			 ASSERT_NE(context.focused().get(), nullptr);
		};
		const auto craftingEndsWhen = [&](const auto& taken) {
			openCrafting();
			taken(station);
			frame();
			EXPECT_FALSE(scene.hud().isCraftingDialogVisible());
			EXPECT_EQ(shown("crafting_dialog"), nullptr);
			EXPECT_EQ(context.overlays().size(), overlaysBefore);
			EXPECT_EQ(context.focused().get(), nullptr);
		};
		craftingEndsWhen(crated);
		ecs::install(world, station, back, std::nullopt);
		craftingEndsWhen(destroyed);

		const ecs::EntityID container = scene.entities().storageContainer;
		const auto			storageEndsWhen = [&](const auto& taken) {
			 scene.hud().showStorageConfigDialog(container, "StorageBox");
			 frame();
			 const auto* minimum = static_cast<const sitka::TextInput*>(shown("configuration_item_Wood_minimum"));
			 ASSERT_NE(minimum, nullptr);
			 press("configuration_item_Wood_minimum");
			 platform->push({.type = sitka::InputEvent::Type::Char, .codepoint = U'7'});
			 frame();
			 ASSERT_NE(minimum->getText(), "0");
			 press("configuration_item_Wood_priority");
			 ASSERT_GT(context.overlays().size(), overlaysBefore + 1) << "the priority menu over the dialog";
			 taken(container);
			 frame();
			 EXPECT_FALSE(scene.hud().isStorageConfigVisible());
			 EXPECT_EQ(shown("storage_dialog"), nullptr);
			 EXPECT_EQ(context.overlays().size(), overlaysBefore);
			 EXPECT_EQ(context.focused().get(), nullptr);
		};
		storageEndsWhen(crated);
		ecs::install(world, container, back, std::nullopt);
		storageEndsWhen(destroyed);
		EXPECT_EQ(lintEverywhere(), "");
	}

	TEST_F(SceneLayout, TheLoadFailureViewShowsTheFirstMessagesWrappedAndCountsTheRest) {
		app->scenes().add(kFailureScene, [] { return std::make_unique<FailureScene>(); });
		go(kFailureScene);
		EXPECT_EQ(shownCount("load_failure_message"), LoadFailureView::kShownMessages);
		const auto* more = static_cast<const sitka::Text*>(shown("load_failure_more"));
		ASSERT_NE(more, nullptr);
		EXPECT_EQ(more->getText(), std::format("and {} more", kFailureMessageCount - LoadFailureView::kShownMessages));
		const sitka::Component* messages = shown("load_failure_messages");
		ASSERT_NE(messages, nullptr);
		EXPECT_NEAR(messages->getSize().y, LoadFailureView::kMessagesMaxHeight, 0.01F);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({{.id = "load_failure_messages"}}), "");
	}

	// With every helper on (the tallest legend) and the task list open over the entity panel, for each tool, open and
	// collapsed: the HUD lints clean and the key guide meets nothing round it. The strip's cards stay clear of the selected
	// entity's panel, and go back to a centred strip's start once nothing is selected.
	TEST_F(SceneLayout, TheKeyGuideHoldsTogetherOpenAndCollapsedWithEachTool) {
		HudScene& scene = openHud([](HudScene& opened) { opened.drawingSettings = everyHelperOn(); });
		scene.hud().toggleTaskList();
		const construction::FoundationId floor = commitFloor(scene.drawing());
		for (const DrawingToolOn& tool : everyDrawingTool()) {
			tool.activate(scene.drawing(), floor);
			frame();
			EXPECT_EQ(configStripCrowding(), "") << tool.name;
			for (const bool collapsed : {false, true}) {
				if (scene.drawing().keyGuideCollapsed() != collapsed) {
					scene.drawing().toggleKeyGuide();
				}
				frame();
				ASSERT_NE(shown("task_list"), nullptr);
				ASSERT_NE(shown(collapsed ? "key_guide_chip" : "key_guide_panel"), nullptr) << tool.name;
				EXPECT_EQ(lintEverywhere(), "") << tool.name << (collapsed ? ", collapsed" : ", open");
				EXPECT_EQ(keyGuideCrowding(), "") << tool.name << (collapsed ? ", collapsed" : ", open");
			}
		}

		const auto cardsStart = [this] {
			(void)app::lintAt(*app, *platform, 1600, 1000);
			for (const sitka::Component* part : childrenOf(*shown("construction_config_strip"))) {
				if (part->isShown()) {
					return part->screenBounds().x;
				}
			}
			return 0.0F;
		};
		app->setUiScale(1.2F);
		const float moved = cardsStart();
		// The strip is 60% of the canvas, centred, and its cards start its padding in.
		const float centred = (app->scenes().top()->ui().getCanvas().x * 0.2F) + 12.0F;
		EXPECT_GT(moved, centred + kOverlapTolerance);
		scene.selection = NoSelection{};
		EXPECT_NEAR(cardsStart(), centred, kOverlapTolerance);
	}

	TEST_F(SceneLayout, TheKeyGuideShowsOnlyWhileAToolIsOnAndTheSettingIs) {
		HudScene& scene = openHud();
		EXPECT_EQ(shown("key_guide"), nullptr) << "no tool";
		scene.drawing().activateWallTool();
		frame();
		EXPECT_NE(shown("key_guide_panel"), nullptr);
		scene.drawingSettings.showKeyGuide = false;
		frame();
		EXPECT_EQ(shown("key_guide"), nullptr) << "the setting off";
		scene.drawingSettings.showKeyGuide = true;
		frame();
		EXPECT_NE(shown("key_guide_panel"), nullptr);
		scene.drawing().deactivate();
		frame();
		EXPECT_EQ(shown("key_guide"), nullptr) << "the tool off";

		scene.drawing().activateWallTool();
		scene.drawing().toggleKeyGuide();
		frame();
		const sitka::Component* chip = shown("key_guide_chip");
		ASSERT_NE(chip, nullptr);
		const std::vector<const sitka::Component*> chipText = childrenOf(*chip);
		ASSERT_EQ(chipText.size(), 1U);
		ASSERT_EQ(std::string_view(chipText[0]->typeName()), "Text");
		EXPECT_EQ(static_cast<const sitka::Text*>(chipText[0])->getText(), "Keys ?");
		scene.drawingSettings.showKeyGuide = false;
		frame();
		EXPECT_EQ(shown("key_guide"), nullptr) << "collapsed, the setting off";
		EXPECT_EQ(shown("key_guide_chip"), nullptr) << "collapsed, the setting off";
	}

	// The panel's rows are the content's: a key cap for each key, dim text for the words among them, a glyph for each
	// legend row, and the foot; built again when the tool or the settings change while it is open.
	TEST_F(SceneLayout, TheKeyGuideBuildsItsRowsFromItsContent) {
		HudScene& scene = openHud([](HudScene& opened) {
			opened.drawingSettings = {.angleSteps = true, .commonLengths = true, .showKeyGuide = true};
			opened.drawing().activateWallTool();
		});
		frame();
		const auto expectBuiltFrom = [this](const KeyGuideContent& content, const std::string& when) {
			const sitka::Component* keys = shown("key_guide_keys");
			ASSERT_NE(keys, nullptr) << when;
			const std::vector<const sitka::Component*> keyCells = childrenOf(*keys);
			ASSERT_EQ(keyCells.size(), content.keyRows.size() * 2) << when;
			for (std::size_t row = 0; row < content.keyRows.size(); ++row) {
				const std::vector<const sitka::Component*> parts = childrenOf(*keyCells[row * 2]);
				ASSERT_EQ(parts.size(), content.keyRows[row].keys.size()) << when << ", row " << row;
				for (std::size_t index = 0; index < parts.size(); ++index) {
					const KeyGuidePart& part = content.keyRows[row].keys[index];
					EXPECT_EQ(std::string_view(parts[index]->typeName()), part.chip ? "KeyCap" : "Text") << when << ", " << part.text;
				}
				ASSERT_EQ(std::string_view(keyCells[(row * 2) + 1]->typeName()), "Text") << when << ", row " << row;
				EXPECT_EQ(static_cast<const sitka::Text*>(keyCells[(row * 2) + 1])->getText(), content.keyRows[row].action) << when;
			}
			const sitka::Component* legend = shown("key_guide_legend");
			std::size_t			 glyphs = 0;
			if (legend != nullptr) {
				for (const sitka::Component* child : childrenOf(*legend)) {
					glyphs += std::string_view(child->typeName()) == "LegendGlyphView" ? 1 : 0;
				}
			}
			EXPECT_EQ(glyphs, content.legendRows.size()) << when;
			const sitka::Component* foot = shown("key_guide_foot");
			ASSERT_NE(foot, nullptr) << when;
			EXPECT_EQ(childrenOf(*foot).size(), content.foot.size()) << when;
		};
		expectBuiltFrom(keyGuideContent(ToolKind::Wall, AreaUse::Foundation, scene.drawingSettings), "the wall tool");
		EXPECT_FALSE(keyGuideContent(ToolKind::Wall, AreaUse::Foundation, scene.drawingSettings).legendRows.empty());

		scene.drawing().activateAreaTool(scene.drawing().foundations(), assets::DrawingMode::Freeform);
		frame();
		expectBuiltFrom(keyGuideContent(ToolKind::Freeform, AreaUse::Foundation, scene.drawingSettings), "the Freeform tool");

		scene.drawingSettings = everyHelperOn();
		frame();
		expectBuiltFrom(keyGuideContent(ToolKind::Freeform, AreaUse::Foundation, scene.drawingSettings), "every helper on");

		scene.drawingSettings = {.showKeyGuide = true};
		frame();
		expectBuiltFrom(keyGuideContent(ToolKind::Freeform, AreaUse::Foundation, scene.drawingSettings), "every helper off");
		EXPECT_EQ(shown("key_guide_legend"), nullptr);
	}

	// Collapsed under one tool it stays collapsed under the next, and a click on the chip opens it.
	TEST_F(SceneLayout, TheKeyGuideStaysCollapsedAcrossToolsAndItsChipOpensIt) {
		HudScene& scene = openHud([](HudScene& opened) {
			opened.drawing().activateAreaTool(opened.drawing().foundations(), assets::DrawingMode::Rectangle);
		});
		scene.drawing().toggleKeyGuide();
		frame();
		ASSERT_NE(shown("key_guide_chip"), nullptr);
		const construction::FoundationId floor = commitFloor(scene.drawing());
		for (const DrawingToolOn& tool : everyDrawingTool()) {
			tool.activate(scene.drawing(), floor);
			frame();
			EXPECT_NE(shown("key_guide_chip"), nullptr) << tool.name;
			EXPECT_EQ(shown("key_guide_panel"), nullptr) << tool.name;
		}
		scene.drawing().deactivate();
		scene.drawing().activateWallTool();
		frame();
		EXPECT_NE(shown("key_guide_chip"), nullptr) << "after the tool went off and on";
		press("key_guide_chip");
		EXPECT_FALSE(scene.drawing().keyGuideCollapsed());
		frame();
		EXPECT_NE(shown("key_guide_panel"), nullptr);
		EXPECT_EQ(shown("key_guide_chip"), nullptr);
	}

	TEST_F(SceneLayout, TheKeyGuideStartsOpenInANewGameScene) {
		HudScene& scene = openHud([](HudScene& opened) { opened.drawing().activateWallTool(); });
		scene.drawing().toggleKeyGuide();
		frame();
		ASSERT_NE(shown("key_guide_chip"), nullptr);
		go(scenes::MainMenu.name);
		go(kHudScene);
		auto& again = *static_cast<HudScene*>(app->scenes().top());
		again.drawing().activateWallTool();
		frame();
		EXPECT_NE(shown("key_guide_panel"), nullptr);
		EXPECT_EQ(shown("key_guide_chip"), nullptr);
	}

	// The routing GameScene gives a left release: on the panel it is the interface's, so the tool places nothing; just
	// above it, it is the world's, and the tool places the point.
	TEST_F(SceneLayout, AClickOnTheKeyGuideMissesTheToolAndOneJustAboveItPlacesAPoint) {
		if (construction::tooCloseToPole(ecs::test::kLanding)) {
			GTEST_SKIP() << "nobody builds this near a pole";
		}
		HudScene& scene = openHud([](HudScene& opened) {
			opened.drawing().activateAreaTool(opened.drawing().foundations(), assets::DrawingMode::Freeform);
		});
		frame();
		const sitka::Component* panel = shown("key_guide_panel");
		ASSERT_NE(panel, nullptr);
		const sitka::Context&	   context = app->scenes().top()->ui();
		const float			   scale = app->uiLayoutScale();
		const cedar::Vec2 window = context.getCanvas() * scale;
		const cedar::Rect bounds = panel->screenBounds();
		const auto			   releaseAt = [&](glm::vec2 point) {
			const PointerTarget target =
				pointerTarget(point, static_cast<int>(window.x), static_cast<int>(window.y), scale, [&context](glm::vec2 uiPoint) {
					return context.hitTest(uiPoint).valid();
				});
			return toolPointerAction(
				PointerInput::Release,
				sitka::MouseButton::Left,
				target,
				true,
				toolPointer(scene.drawing().activeTool()),
				scene.drawing().hasPendingPress()
			);
		};
		constexpr float kAbovePanel = 4.0F; // ui px over its top edge
		const glm::vec2 inside{(bounds.x + (bounds.width * 0.5F)) * scale, (bounds.y + (bounds.height * 0.5F)) * scale};
		const glm::vec2 above{inside.x, (bounds.y - kAbovePanel) * scale};
		EXPECT_NE(releaseAt(inside), PointerAction::DeliverClick);
		ASSERT_EQ(releaseAt(above), PointerAction::DeliverClick);
		scene.drawing().handleMouseMove(above.x, above.y, static_cast<int>(window.x), static_cast<int>(window.y), false);
		EXPECT_TRUE(scene.drawing().handleClick(above.x, above.y, static_cast<int>(window.x), static_cast<int>(window.y), false));
		EXPECT_EQ(scene.drawing().status().pointCount, 1);
	}

	TEST_F(SceneLayout, ThePauseMenuHoldsTogether) {
		HudScene& scene = openHud([](HudScene& opened) { opened.hud().showPauseMenu(); });
		ASSERT_TRUE(scene.hud().isPauseMenuVisible());
		ASSERT_NE(shown("pause_menu"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(unexpectedScrollbars({}), "");
		EXPECT_TRUE(scene.hud().isPauseMenuVisible());
	}

	// --- The colonist list ---

	namespace {

		// Colonists joining the HUD's two until there are `count`; every one's id, in the order the list has them.
		std::vector<ecs::EntityID> growColony(HudScene& scene, int count) {
			ecs::World&				   world = scene.ecsWorld();
			std::vector<ecs::EntityID> colony{scene.entities().colonist, scene.entities().newcomer};
			while (std::ssize(colony) < count) {
				const ecs::EntityID joining = world.createEntity();
				const auto			index = static_cast<float>(colony.size());
				ecs::setPosition(world, joining, ecs::test::pointFromLanding(glm::vec2{index, 2.0F}));
				world.addComponent<ecs::Colonist>(joining, ecs::Colonist{std::format("Settler{} Smith", colony.size())});
				ecs::joinColony(world, joining);
				world.addComponent<ecs::NeedsComponent>(joining, ecs::testing::shippedNeeds());
				world.getSystem<ecs::MoodSystem>().startMood(joining);
				world.addComponent<ecs::Inventory>(joining, ecs::Inventory::createForColonist());
				colony.push_back(joining);
			}
			return colony;
		}

		std::string cardId(ecs::EntityID colonist) {
			return "colonist_" + std::to_string(colonist);
		}

		// A card's place in the window, held against the list's: what the player sees of it.
		bool whollyIn(const sitka::Component& list, const sitka::Component& card) {
			const cedar::Rect view = list.screenBounds();
			const cedar::Rect box = card.screenBounds();
			return box.y >= view.y - kOverlapTolerance && box.bottom() <= view.bottom() + kOverlapTolerance;
		}

	} // namespace

	// Every window size and interface size the lint tries, a big colony and a bigger one, with nobody selected, with a
	// colonist's panel up and with his task list on it: a card for each colonist, inside the window, and nothing of the HUD on another part of it.
	TEST_F(SceneLayout, TheHudHoldsTogetherWithABigColony) {
		HudScene& scene = openHud();
		for (const int count : {24, 40}) {
			const std::vector<ecs::EntityID> colony = growColony(scene, count);
			for (const char* open : {"nothing", "his panel", "his panel and task list"}) {
				SCOPED_TRACE(std::format("{} colonists, {} open", count, open));
				const bool selected = std::string_view(open) != "nothing";
				const bool inspected = std::string_view(open) == "his panel and task list";
				scene.selection = selected ? Selection{ColonistSelection{.entityId = colony.front()}} : Selection{NoSelection{}};
				frame();
				if (inspected) {
					scene.hud().toggleTaskList();
				}
				frame();
				ASSERT_EQ(shown("entity_panel") != nullptr, selected);
				ASSERT_EQ(shown("task_list") != nullptr, inspected);
				for (const ecs::EntityID colonist : colony) {
					ASSERT_NE(shown(cardId(colonist)), nullptr) << cardId(colonist);
				}
				EXPECT_EQ(lintEverywhere(), "");
				EXPECT_EQ(unexpectedScrollbars({{.id = "colonist_list"}}), "");
				EXPECT_EQ(debugReadoutCrowding(), "");
				EXPECT_EQ(
					everywhere([this](const WindowSize& window) {
						(void)app::lintAt(*app, *platform, window.width, window.height);
						std::vector<std::string> found;
						overlaps(
							*shown("colonist_list"),
							{"top_bar", "entity_panel", "task_list", "right_stack", "gameplay_bar", "zoom_panel", "construction_config_strip"},
							found
						);
						return found;
					}),
					""
				);
			}
		}
	}

	// The list's place is the same whoever is selected, so a click opens the panel without moving the card under the
	// pointer, and with few colonists it is only as tall as their cards.
	TEST_F(SceneLayout, SelectingAColonistMovesNothingInTheList) {
		HudScene& scene = openHud();
		scene.selection = NoSelection{};
		frame();
		const sitka::Component* list = shown("colonist_list");
		ASSERT_NE(list, nullptr);
		EXPECT_FALSE(list->showsScrollbar());
		const sitka::Component* cards = shown("colonist_cards");
		ASSERT_NE(cards, nullptr);
		EXPECT_EQ(list->getSize().y, cards->getSize().y);

		const std::vector<ecs::EntityID> colony = growColony(scene, 24);
		frame();
		const cedar::Rect before = list->screenBounds();
		EXPECT_TRUE(list->showsScrollbar());
		scene.selection = ColonistSelection{.entityId = colony.front()};
		frame();
		frame();
		ASSERT_NE(shown("entity_panel"), nullptr);
		EXPECT_EQ(list->screenBounds().height, before.height);
		EXPECT_EQ(list->getScroll().y, 0.0F);

		// Somebody with a tall header: his name wraps, his mood has a cause, and his task takes two lines.
		ecs::World&			world = scene.ecsWorld();
		const ecs::EntityID wordy = colony[3];
		world.getComponent<ecs::Colonist>(wordy)->name = "Bartholomew Featherstonehaugh";
		const auto thirst = world.getComponent<ecs::NeedsComponent>(wordy)->slotOf("thirst").value();
		world.addComponent<ecs::Mood>(
			wordy, ecs::Mood{.value = 40.0F, .cause = {.kind = ecs::MoodCauseKind::Need, .needSlot = static_cast<uint8_t>(thirst)}, .band = 1}
		);
		world.addComponent<ecs::Task>(wordy, ecs::Task{.reason = "Fetching Plant Fiber from storage for a build site"});
		scene.selection = ColonistSelection{.entityId = wordy};
		frame();
		frame();
		const auto linesOf = [this](const char* id) { return shown(id)->getSize().y / shown("entity_info_mood_cause")->getSize().y; };
		ASSERT_NE(shown("entity_info_mood_cause"), nullptr);
		EXPECT_GE(linesOf("entity_info_task_name"), 1.9F);
		EXPECT_GE(linesOf("entity_info_name"), 1.9F);
		EXPECT_EQ(list->screenBounds().height, before.height) << "the panel is " << shown("entity_panel")->getSize().y;
	}

	TEST_F(SceneLayout, AColonyWithNobodyLeftShowsNoCardsAndLintsClean) {
		HudScene& scene = openHud();
		scene.selection = NoSelection{};
		ecs::leaveColony(scene.ecsWorld(), scene.entities().colonist);
		ecs::leaveColony(scene.ecsWorld(), scene.entities().newcomer);
		frame();
		frame();
		EXPECT_EQ(shown("colonist_cards"), nullptr);
		EXPECT_EQ(lintEverywhere(), "");

		const ecs::EntityID arrival = scene.addColonist("Mary Somerville");
		frame();
		frame();
		EXPECT_NE(shown(cardId(arrival)), nullptr);
	}

	// Someone selected elsewhere (in the world, say) comes into view by the least scroll that does it; a card the
	// player pressed stays under the pointer for the second press of a double click.
	TEST_F(SceneLayout, TheColonistListFollowsTheSelectionButNotAClickOnACard) {
		HudScene&						 scene = openHud();
		const std::vector<ecs::EntityID> colony = growColony(scene, 24);
		frame();
		const sitka::Component* list = shown("colonist_list");
		ASSERT_NE(list, nullptr);
		const auto select = [&](ecs::EntityID colonist) {
			scene.selection = ColonistSelection{.entityId = colonist};
			frame();
		};

		ASSERT_NE(shown(cardId(colony.back())), nullptr);
		EXPECT_FALSE(whollyIn(*list, *shown(cardId(colony.back()))));
		select(colony.back());
		EXPECT_TRUE(whollyIn(*list, *shown(cardId(colony.back()))));
		EXPECT_FLOAT_EQ(list->getScroll().y, list->getScrollMax().y);
		// The one above him is in view already.
		select(colony[22]);
		EXPECT_FLOAT_EQ(list->getScroll().y, list->getScrollMax().y);
		select(colony[2]);
		EXPECT_FLOAT_EQ(list->getScroll().y, shown(cardId(colony[2]))->getBounds().y);
		// The task list closes as the selection moves off its colonist, and the scroll is the least for the room that leaves.
		scene.hud().toggleTaskList();
		frame();
		frame();
		const float beforeRoom = list->getSize().y;
		select(colony[20]);
		ASSERT_GT(list->getSize().y, beforeRoom);
		EXPECT_FLOAT_EQ(list->getScroll().y, shown(cardId(colony[20]))->getBounds().bottom() - list->getSize().y);

		// The player's own scroll stands while the selection does.
		shown("colonist_list")->scrollTo({0.0F, 0.0F});
		frame();
		EXPECT_EQ(list->getScroll().y, 0.0F);

		// The card the list's end cuts through, pressed and so selected.
		const auto cut = std::ranges::find_if(colony, [&](ecs::EntityID each) { return !whollyIn(*list, *shown(cardId(each))); });
		ASSERT_NE(cut, colony.end());
		const float scroll = shown(cardId(*cut))->getBounds().bottom() - list->getSize().y - 10.0F;
		shown("colonist_list")->scrollTo({0.0F, scroll});
		frame();
		ASSERT_FALSE(whollyIn(*list, *shown(cardId(*cut))));
		press(cardId(*cut));
		EXPECT_EQ(scene.selection, Selection{ColonistSelection{.entityId = *cut}});
		EXPECT_EQ(list->getScroll().y, scroll);
		press(cardId(*cut));
		EXPECT_EQ(scene.calls, std::vector<std::string>{"follow " + std::to_string(*cut)});
	}

	// Whoever joins, leaves or dies, the cards the player is looking at stay where they are, at the list's end too.
	TEST_F(SceneLayout, AColonistJoiningOrLeavingDoesNotMoveTheListUnderThePlayer) {
		for (const float fromEnd : {500.0F, 20.0F, 0.0F}) {
			SCOPED_TRACE(std::format("{} px from the end", fromEnd));
			HudScene&						 scene = openHud();
			const std::vector<ecs::EntityID> colony = growColony(scene, 24);
			scene.selection = NoSelection{};
			frame();
			sitka::Component* list = shown("colonist_list");
			ASSERT_NE(list, nullptr);
			const auto scrollFromEnd = [&] {
				list->scrollTo({0.0F, list->getScrollMax().y - fromEnd});
				frame();
			};
			scrollFromEnd();
			const auto watched = std::ranges::find_if(colony, [&](ecs::EntityID each) { return whollyIn(*list, *shown(cardId(each))); });
			ASSERT_NE(watched, colony.end());
			const auto place = [&] { return shown(cardId(*watched))->screenBounds().y; };

			// One above the view leaves the colony and the rest close up over him.
			float before = place();
			ecs::leaveColony(scene.ecsWorld(), colony[1]);
			frame();
			EXPECT_EQ(shown(cardId(colony[1])), nullptr);
			EXPECT_FLOAT_EQ(place(), before);
			// One above the view dies, and the last takes his place in the world's order but not in the list's.
			scrollFromEnd();
			before = place();
			scene.ecsWorld().destroyEntity(colony[2]);
			frame();
			EXPECT_EQ(shown(cardId(colony[2])), nullptr);
			EXPECT_FLOAT_EQ(place(), before);

			growColony(scene, 25);
			frame();
			EXPECT_FLOAT_EQ(place(), before);
		}
	}

	// A click that closes the task list gives the list its room back only once a double click's second press is past, so
	// the card stays under the pointer for it.
	TEST_F(SceneLayout, TheColonistListKeepsItsSizeUntilADoubleClickIsOver) {
		HudScene&						 scene = openHud();
		const std::vector<ecs::EntityID> colony = growColony(scene, 24);
		scene.selection = ColonistSelection{.entityId = colony.front()};
		frame();
		sitka::Component* list = shown("colonist_list");
		ASSERT_NE(list, nullptr);
		const float full = list->getSize().y;
		scene.hud().toggleTaskList();
		frame();
		frame();
		const float room = list->getSize().y;
		ASSERT_LT(room, full);
		list->scrollTo(list->getScrollMax());
		frame();
		const std::string last = cardId(colony.back());
		const float		  before = shown(last)->screenBounds().y;

		press(last);
		frame();
		ASSERT_EQ(shown("task_list"), nullptr);
		EXPECT_FLOAT_EQ(shown(last)->screenBounds().y, before);
		press(last);
		EXPECT_EQ(scene.calls, std::vector<std::string>{"follow " + std::to_string(colony.back())});
		EXPECT_FLOAT_EQ(shown(last)->screenBounds().y, before);
		// The window resized meanwhile still fits it.
		EXPECT_EQ(lintEverywhere(), "");
		EXPECT_EQ(list->getSize().y, room);
		for (int tick = 0; tick < 60; ++tick) {
			frame();
		}
		EXPECT_EQ(list->getSize().y, full);
		EXPECT_FLOAT_EQ(list->getScroll().y, list->getScrollMax().y);
	}

	// Over the list, its gaps and its bar the wheel and the presses are the ui's, at the list's ends too; beside the cards
	// they are the world's, and with few colonists the strip the bar would be in is as well.
	TEST_F(SceneLayout, TheWheelIsTheColonistListsOverItAndTheWorldsBesideIt) {
		HudScene& scene = openHud();
		scene.selection = NoSelection{};
		frame();
		const float scale = app->uiLayoutScale();
		// False where the scene gets the wheel, to zoom with. The clock moves on past the kit's wheel latch.
		const auto wheelAt = [&](cedar::Vec2 uiPoint, float notches) {
			for (int tick = 0; tick < kModelFillFrames; ++tick) {
				frame();
			}
			const glm::vec2 point{uiPoint.x * scale, uiPoint.y * scale};
			sitka::Context& top = app->scenes().top()->ui();
			const double	time = platform->clock().now();
			(void)top.dispatch({.type = sitka::InputEvent::Type::PointerMove, .time = time, .position = point});
			return top.dispatch({.type = sitka::InputEvent::Type::Scroll, .time = time, .position = point, .scroll = {0.0F, notches}});
		};
		const auto worldAt = [&](cedar::Vec2 uiPoint) { return !app->scenes().top()->ui().hitTest(uiPoint).valid(); };
		const sitka::Component* list = shown("colonist_list");
		const sitka::Component* cards = shown("colonist_cards");
		ASSERT_NE(cards, nullptr);
		const float				barAt = cards->screenBounds().right() + 5.0F;
		const cedar::Vec2		card{cards->screenBounds().x + 20.0F, cards->screenBounds().y + 20.0F};
		EXPECT_TRUE(wheelAt(card, 1.0F));
		EXPECT_FALSE(wheelAt({barAt, card.y}, 1.0F));
		EXPECT_TRUE(worldAt({barAt, card.y}));
		EXPECT_TRUE(worldAt({card.x, cards->screenBounds().bottom() + 5.0F}));

		growColony(scene, 24);
		frame();
		frame();
		EXPECT_TRUE(wheelAt(card, 1.0F)) << "at the top already";
		EXPECT_EQ(list->getScroll().y, 0.0F);
		EXPECT_TRUE(wheelAt(card, -1.0F));
		EXPECT_GT(list->getScroll().y, 0.0F);
		EXPECT_TRUE(wheelAt({barAt, card.y}, -100.0F));
		EXPECT_FLOAT_EQ(list->getScroll().y, list->getScrollMax().y);
		EXPECT_TRUE(wheelAt(card, -1.0F)) << "at the end already";
		const cedar::Vec2 beside{list->screenBounds().right() + 2.0F, list->screenBounds().bottom() - 20.0F};
		EXPECT_FALSE(wheelAt(beside, 1.0F));
		EXPECT_TRUE(worldAt(beside));
		EXPECT_TRUE(worldAt({card.x, list->screenBounds().bottom() + 5.0F}));
	}

} // namespace world_sim::testing
