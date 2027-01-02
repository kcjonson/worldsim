// Game Scene - Main gameplay with chunk-based world rendering

#include "GameContext.h"
#include "GameStartConfig.h"
#include "GameWorldState.h"
#include "NewGameSetup.h"
#include "SceneTypes.h"
#include "scenes/settings/SettingsScene.h"
#include "UserSettings.h"
#include "scenes/game/dev/CameraCommand.h"
#include "scenes/game/dev/DevCommandHandler.h"
#include "scenes/game/dev/DevJson.h"
#include "scenes/game/dev/GpuHold.h"
#include "scenes/game/dev/UnmadeGround.h"
#include "scenes/game/ui/GameUI.h"
#include "scenes/game/ui/adapters/WornByChoice.h"
#include "scenes/game/world/Arrival.h"
#include "scenes/game/world/EscapeKey.h"
#include "scenes/game/world/GameSimulation.h"
#include "scenes/game/world/GameTicks.h"
#include "scenes/game/world/recording/OrderRecorder.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/construction/FieldRowHandle.h"
#include "scenes/game/world/construction/LockMarks.h"
#include "scenes/game/world/nav/NavOverlay.h"
#include "scenes/game/world/vision/VisionOverlay.h"
#include "scenes/game/world/HeldOrders.h"
#include "scenes/game/world/MoveOrderGoal.h"
#include "scenes/game/world/placement/PlacementSystem.h"
#include "scenes/game/world/mood/EpisodeMarkers.h"
#include "scenes/game/world/PlayerSight.h"
#include "scenes/game/world/orders/HuntSightings.h"
#include "scenes/game/world/orders/MarkMarkers.h"
#include "scenes/game/world/orders/MarkOrder.h"
#include "scenes/game/world/orders/OrderTool.h"
#include "scenes/game/world/placement/BlockedMarkers.h"
#include "scenes/game/world/rooms/RoomOverlay.h"
#include "scenes/game/world/selection/LiveSelection.h"
#include "scenes/game/world/selection/SelectionSystem.h"
#include "scenes/game/world/terrain/TerrainPolygonOverlay.h"
#include "scenes/game/world/WorldPointer.h"
#include "scenes/shared/SalalUi.h"
#include <theme/Theme.h>

#include <assets/ConstructionRegistry.h>

#include <GL/glew.h>

#include <algorithm>
#include <application/App.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cedar/graphics/Rect.h>
#include <limits>
#include <cedar/metrics/GPUTimer.h>
#include <cedar/metrics/MetricsCollector.h>
#include <cedar/metrics/PerformanceMetrics.h>
#include <cedar/primitives/Primitives.h>
#include <scene/Scene.h>
#include <span>
#include <theme/Keys.h>
#include <cedar/utils/Log.h>
#include <world/camera/WorldCamera.h>
#include <world/globe/GroundKeeper.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/rendering/Buildings.h>
#include <world/rendering/EntityRenderer.h>
#include <world/rendering/NightShade.h>
#include <world/rendering/RoomFillCache.h>
#include <world/rendering/RoomShadeRenderer.h>
#include <world/rendering/VisibilityCoverRenderer.h>

#include <assets/AssetRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/AsyncChunkProcessor.h>
#include <assets/placement/PlacementExecutor.h>

// ECS
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>
#include <ecs/ChainEntries.h>
#include <ecs/ColonistRules.h>
#include <ecs/components/Location.h>
#include <ecs/Goods.h>
#include <ecs/TakeApart.h>
#include <ecs/WildAnimals.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Packaged.h>
#include <ecs/EntityPosition.h>
#include <ecs/PointText.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/WorkingStation.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/CropSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>
#include <fields/FieldEntity.h>
#include <fields/FieldStore.h>
#include <world/rendering/DrawnMovers.h>
#include <world/rendering/PictureTime.h>
#include <world/rendering/DynamicEntityRenderSystem.h>

#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {
	// Helper for timing measurements
	using Clock = std::chrono::high_resolution_clock;
	using TimePoint = std::chrono::time_point<Clock>;

	inline float elapsedMs(TimePoint start, TimePoint end) {
		return std::chrono::duration<float, std::milli>(end - start).count();
	}

	constexpr const char* kSceneName = "game";
	constexpr float		  kPixelsPerMeter = world::kBasePixelsPerMeter;
	constexpr double	  kMostUpdateMilliseconds = 12.0; // of a frame's 16.7, the rest for drawing
	/// How long a toast about a colonist stays, seconds: long enough to press it and go to him.
	constexpr float kColonistToastSeconds = 8.0F;
	// The registry prewarms, and reads non-drawing template data at, the default view's density.
	static_assert(kPixelsPerMeter * world::kZoomLevels[world::kDefaultZoomIndex] == assets::kReferencePixelsPerMeter);

	class GameScene : public app::Scene {
		// The world's grid, from the loading scene. The first member, so it is destroyed after every system and worker
		// that reads points.
		std::unique_ptr<world::WorldGrid::Scope> worldGrid;

	  public:
		void onEnter(app::App& app) override {
			owner = &app;
			backgroundLaunch = app.context<world_sim::GameContext>().backgroundLaunch;
			// The pointer may have entered the window while another scene was on.
			windowPresence.pointerInWindow = app.input().frame().pointerInWindow;
			LOG_INFO(Game, "GameScene - Entering");
			theme::apply(ui());

			// The scene's factory builds it only over the loading scene's world (see the registration at the bottom)
			std::unique_ptr<world_sim::GameWorldState> loadedState = world_sim::GameWorldState::Take();
			worldGrid = std::move(loadedState->grid);
			ground = std::move(loadedState->ground);
			m_camera = std::move(loadedState->camera);
			m_camera->setBuildings(&buildings);
			m_entityRenderer = std::move(loadedState->entityRenderer);
			m_visibilityCover = std::make_unique<worldview::VisibilityCoverRenderer>();
			m_placementExecutor = std::move(loadedState->placementExecutor);
			m_planet = std::move(loadedState->planet);
			landingSite = loadedState->landing;
			devLanding.emplace(landingSite->origin);
			clockStart = loadedState->clockStart;
			m_party = std::move(loadedState->party);
			colonistRules = std::move(loadedState->colonistRules);
			actionEntries = std::move(loadedState->actionEntries);
			entries = std::move(loadedState->entries);
			chainEntries = std::move(loadedState->chainEntries);
			rowConditions = std::move(loadedState->rowConditions);
			clothingConditions = std::move(loadedState->clothingConditions);
			outfitWeights = loadedState->outfitWeights;
			fieldConfig = loadedState->fields;
			needLevels = loadedState->needLevels;
			wildAnimals = loadedState->wildAnimals;
			LOG_INFO(Game, "Loaded world: %zu chunks", ground->keeper().names(world::globe::GroundScope::All).size());

			// Create async processor for runtime chunk streaming
			m_asyncProcessor = std::make_unique<assets::AsyncChunkProcessor>(ground->placingWith(*m_placementExecutor));
			// Starts with every chunk the loading scene placed, so their herds go down on the first frame
			herdChanges = ground->keeper().subscribe(world::globe::GroundScope::All);

			// Create unified game UI (contains overlay and info panel)
			// Note: Callbacks for placement/selection are set up after systems are created below
			gameUI = std::make_unique<world_sim::GameUI>(world_sim::GameUI::Args{
				.root = root(),
				.traits = *colonistRules.traits,
				.entries = entries,
				.onZoomIn = [this]() { m_camera->zoomIn(); },
				.onZoomOut = [this]() { m_camera->zoomOut(); },
				.onZoomReset = [this]() { m_camera->setZoomIndex(world::kDefaultZoomIndex); },
				.onSelectionCleared = [this]() { m_selectionSystem->clearSelection(); },
				.onColonistSelected = [this](ecs::EntityID entityId) { m_selectionSystem->selectColonist(entityId); },
				.onSelected = [this](const world_sim::Selection& selection) { m_selectionSystem->setSelection(selection); },
				.onColonistFollowed =
					[this](ecs::EntityID entityId) {
						centerOn(entityId);
					},
				.onColonistControlToggle =
					[this](ecs::EntityID entityId) {
						if (m_controlledColonist == entityId) {
							releaseControlledColonist();
						} else {
							// A colonist in an episode cannot be taken over until it ends; the player is told so, and whoever he
							// controls stays his.
							if (heldOrders.control(*ecsWorld, entityId) == ecs::AIDecisionSystem::OrderRefusal::InEpisode) {
								toastNeedsAMoment(entityId);
								return;
							}
							// One colonist is controlled at a time; the prior one is let go.
							if (m_controlledColonist != 0) {
								heldOrders.release(*ecsWorld, m_controlledColonist);
							}
							m_controlledColonist = entityId;
						}
					},
				.onOrderSelected = [this](const std::string& kind) { pickOrderTool(kind); },
				.onProductionSelected =
					[this](const std::string& defName) {
						if (m_drawingSystem) {
							m_drawingSystem->deactivate();
						}
						orderTool.leave();
						m_placementSystem->selectBuildItem(defName);
					},
				.onQueueRecipe =
					[this](const std::string& recipeDefName, uint32_t quantity, uint32_t onlyMaterial) {
						handleQueueRecipe(recipeDefName, quantity, onlyMaterial);
					},
				.onCancelJob = [this](const std::string& recipeDefName, uint32_t onlyMaterial) { handleCancelJob(recipeDefName, onlyMaterial); },
				.onOpenCraftingDialog =
					[this](ecs::EntityID stationId, const std::string& defName) { gameUI->showCraftingDialog(stationId, defName); },
				.onOpenStorageConfig = [this](
										   ecs::EntityID containerId, const std::string& defName
									   ) { gameUI->showStorageConfigDialog(containerId, defName); },
				.onPause =
					[this]() {
						auto& timeSystem = ecsWorld->getSystem<ecs::TimeSystem>();
						timeSystem.togglePause();
					},
				.onSpeedChange =
					[this](ecs::GameSpeed speed) {
						auto& timeSystem = ecsWorld->getSystem<ecs::TimeSystem>();
						timeSystem.setSpeed(speed);
					},
				.onMenuClick = [this]() { openPauseMenu(); },
				.onPauseMenuClosed =
					[this]() {
						if (std::exchange(m_resumeAfterPauseMenu, false)) {
							ecsWorld->getSystem<ecs::TimeSystem>().resume();
						}
					},
				.onSettings = [this]() { world_sim::openSettings(owner->scenes()); },
				.onMainMenu = [this]() { owner->scenes().switchTo(world_sim::scenes::MainMenu.name); },
				.onQuitGame = [this]() { owner->requestExit(); },
				.onPlaceFurniture = [this]() { handlePlaceFurniture(); },
				.onCancelInstall = [this]() { handleCancelInstall(); },
				.onMoveFurniture = [this]() { handleMoveFurniture(); },
				.onDemolishFoundation = [this]() { handleDemolishFoundation(); },
				.onDemolishBuilding = [this]() { handleDemolishBuilding(); },
				.onModifyFoundation = [this]() { handleModifyFoundation(); },
				.onDemolishWallSegment = [this]() { handleDemolishWallSegment(); },
				.onDemolishOpening = [this]() { handleDemolishOpening(); },
				.onDoorSetting = [this](construction::OpeningId door, construction::DoorSetting setting) { m_drawingSystem->world().setDoorSetting(door, setting); },
				.onCancelRemoval = [this]() { handleCancelRemoval(); },
				.onTakeApart = [this]() { handleTakeApart(false); },
				.onCancelTakeApart = [this]() { handleTakeApart(true); },
				.onCropChosen = [this](fields::FieldId field, std::uint32_t crop) { handleCropChosen(field, crop); },
				.onTurnFieldRows = [this](fields::FieldId field) { rowHandle->toggle(field); },
				.onFieldRenamed = [this](fields::FieldId field, const std::string& name) { handleRenameField(field, name); },
				.onRemoveField = [this](fields::FieldId field) { handleRemoveField(field); },
				.queryResources = [this](const std::string& defName, world::WorldPoint point) -> std::optional<uint32_t> {
					return m_placementExecutor->getResourceCount(point, defName);
				},
				.markOrders =
					{.buttonFor = [this](const world_sim::Selection& thing) { return world_sim::markButtonFor(orderWorld(), thing); },
					 .toggle =
						 [this](const world_sim::Selection& thing) {
							 world_sim::toggleMarkOn(
								 orderWorld(),
								 ecsWorld->getSystem<ecs::MarkSystem>().registry(),
								 thing,
								 ecsWorld->getSystem<ecs::TimeSystem>().simulationSeconds()
							 );
						 }},
				.onOwnerChosen =
					[this](ecs::EntityID item, ecs::EntityID colonist) {
						if (ecsWorld->isAlive(item) && (colonist == ecs::kInvalidEntity || ecsWorld->hasComponent<ecs::Colonist>(colonist))) {
							ecs::giveTo(*ecsWorld, item, colonist);
						}
					},
				.onWearerChosen =
					[this](ecs::EntityID item, ecs::EntityID colonist) {
						world_sim::chooseWearer(*ecsWorld, assets::AssetRegistry::Get(), item, colonist);
					},
				.onCommunalChosen = [this](ecs::EntityID bed) { ecs::setCommunal(*ecsWorld, bed); },
				.onStructureSelected =
					[this](const std::string& structure) {
						if (!m_drawingSystem) {
							return;
						}
						// One tool owns world input: drop any active placement or order tool first.
						if (m_placementSystem) {
							m_placementSystem->cancel();
						}
						orderTool.leave();
						if (structure == "foundation") {
							m_drawingSystem->pickAreaTool(
								m_drawingSystem->foundations(), world_sim::UserSettings::Get().drawing.foundationMode
							);
						} else if (structure == "field") {
							m_drawingSystem->pickAreaTool(m_drawingSystem->fields(), world_sim::UserSettings::Get().drawing.fieldMode);
						} else if (structure == "wall") {
							m_drawingSystem->activateWallTool();
						} else if (structure == "door") {
							m_drawingSystem->activateOpeningTool("Door");
						} else if (structure == "window") {
							m_drawingSystem->activateOpeningTool("Window");
						}
					},
				.onDrawingModeSelected =
					[this](assets::DrawingMode mode) {
						if (m_drawingSystem) {
							m_drawingSystem->pickMode(mode);
							LOG_INFO(
								Game,
								"Setting: %s mode -> %s",
								m_drawingSystem->areaUse() == world_sim::AreaUse::Field ? "field" : "foundation",
								world_sim::drawingModeName(mode)
							);
							world_sim::UserSettings::Get().save(owner->settings());
						}
					},
				.onBrushShapeSelected =
					[this](geometry::BrushShape shape) {
						if (m_drawingSystem && m_drawingSystem->pickBrushShape(shape)) {
							world_sim::UserSettings::Get().save(owner->settings());
						}
					},
				.onBrushStepped = [this](bool larger) { stepBrush(larger); },
				.onConstructionMaterialSelected =
					[this](const std::string& material) {
						if (m_drawingSystem) {
							m_drawingSystem->foundations().setMaterial(material);
							gameUI->showWallThicknesses(assets::ConstructionRegistry::Get(), material);
						}
					},
				.onConstructionThicknessSelected =
					[this](const std::string& preset) {
						if (m_drawingSystem) {
							m_drawingSystem->setActiveThicknessPreset(preset);
						}
					},
				.onOpeningThicknessSelected =
					[this](const std::string& preset) {
						if (m_drawingSystem) {
							m_drawingSystem->setActiveOpeningThickness(preset);
						}
					},
				.onSubtractToggled =
					[this](bool subtract) {
						if (m_drawingSystem) {
							m_drawingSystem->setSubtractToggle(subtract);
						}
					},
				.onRoomsToggle =
					[this]() {
						// Button and R hotkey share this one method so they never drift.
						if (m_roomOverlay) {
							setRoomOverlayActive(!m_roomOverlay->isActive());
						}
					},
				.onWallViewStep = [this]() { stepWallLook(); },
				.onKeyGuideOpened =
					[this]() {
						if (m_drawingSystem) {
							m_drawingSystem->toggleKeyGuide();
						}
					},
			});
			// The cover's soft edges need a window with alpha and depth; without them every fill of the cover
			// draws nothing and the whole map would show, so the player is told.
			if (!worldview::coverTargetHoldsPartialMasks()) {
				LOG_ERROR(Game, "The window has no 8-bit alpha or 24-bit depth: the player visibility cover cannot be drawn");
				gameUI->pushNotification(
					"Display", "This display can't draw the cover over unexplored areas, so the whole map shows.", sitka::ToastSeverity::Critical
				);
			}

			// Initialize ECS World
			initializeECS();

			// Initialize PlacementSystem (after ECS so we have the world)
			m_placementSystem = std::make_unique<world_sim::PlacementSystem>(simulation->placementArgs(
				*m_camera, ground->worldSeed(), {.onSelectionCleared = [this]() { m_selectionSystem->clearSelection(); }}
			));

			// Initialize DrawingSystem (foundation tool). Sibling of PlacementSystem;
			// owns the app's ConstructionWorld topology store. Created before the
			// SelectionSystem so the latter can hold a pointer to that store for
			// foundation hit-testing.
			m_drawingSystem = std::make_unique<world_sim::DrawingSystem>(world_sim::DrawingSystem::Args{
				.world = ecsWorld,
				.camera = m_camera.get(),
				.navigation = &ecsWorld->getSystem<ecs::NavigationSystem>(),
				.validColor = ui().getTheme().get(world_sim::tokens::color::statusOk),
				.invalidColor = ui().getTheme().get(world_sim::tokens::color::statusCrit),
				.accentColor = ui().getTheme().get(world_sim::tokens::color::accent),
				.callbacks = {
					// The config strip's visibility follows the per-frame status push in update(); a tool turning
					// on or off also drops the wall double-click record, so a click made under one tool never pairs with one under another.
					.onToolActive = [this](bool /*active*/) { wallDoubleClick.forget(); },
					.onToast = [this](
								   const std::string& title, const std::string& message
							   ) { gameUI->pushNotification(title, message, sitka::ToastSeverity::Warning); },
					.onMerged = [this](const construction::Merged& merged) {
						const world_sim::Selection selected = world_sim::selectionAfterMerge(m_selectionSystem->current(), merged);
						if (selected != m_selectionSystem->current()) {
							m_selectionSystem->setSelection(selected);
						}
					}
				}
			});

			simulation->connect(*m_drawingSystem, *m_placementSystem);
			rowHandle.emplace(simulation->fields());
			if (auto* recordings = app.context<world_sim::GameContext>().orderRecordings; app::kDevServerCompiledIn && recordings != nullptr) {
				recorder = recordings->next({
					.start =
						{.sessionSeed = sessionSeed,
						 .worldSeed = ground->worldSeed(),
						 .drop = landingSite->drop.place,
						 .clockStart = clockStart,
						 .party = m_party},
					.world = *ecsWorld,
					.construction = m_drawingSystem->world(),
					.fields = simulation->fields(),
					.worked = simulation->workedGround(),
					.entries = entries,
				});
			}
			ticks.emplace(world_sim::GameTicks::Args{
				.simulation = *simulation,
				.drawing = *m_drawingSystem,
				.recorder = recorder.get(),
				.mostMilliseconds = kMostUpdateMilliseconds,
				.placeHerds = [this] { placeHerds(); },
				.giveHeldOrders = [this] { giveHeldOrders(); },
				.letGoOfLanding = [this] { ground->letGoOfLanding(); },
				.followWalks = [this] { moveOrder.follow(*ecsWorld); },
				.recordMovers = [this] { recordMovers(static_cast<double>(ticks::kSeconds)); },
			});

			// Initialize SelectionSystem (after ECS, PlacementExecutor, and DrawingSystem)
			m_selectionSystem = std::make_unique<world_sim::SelectionSystem>(world_sim::SelectionSystem::Args{
				.world = ecsWorld,
				.camera = m_camera.get(),
				.placementExecutor = m_placementExecutor.get(),
				.constructionWorld = &m_drawingSystem->world(),
				.fields = &simulation->fields(),
				.movers = &drawnMovers,
				.renderSystem = entityRender.get(),
				.callbacks = {.onSelectionChanged = [this](const world_sim::Selection& sel) {
					// Control is bound to selection: when the selection moves off the controlled
					// colonist (deselect, or selecting something else), release control and cancel
					// any pending move marker. Re-selecting the colonist later starts fresh via the
					// Control button. Re-selecting the same colonist is a no-op (guarded below).
					if (m_controlledColonist == 0) {
						return;
					}
					const auto* colonistSel = std::get_if<world_sim::ColonistSelection>(&sel);
					if (colonistSel == nullptr || colonistSel->entityId != m_controlledColonist) {
						releaseControlledColonist();
					}
				}}
			});

			// Dev/test command + readback handler. All the systems it pokes now exist; it
			// borrows the colonist-spawn helper (also used at world init) and the loose-drop path
			// via callbacks.
			m_devHandler = std::make_unique<world_sim::DevCommandHandler>(world_sim::DevCommandContext{
				.world = ecsWorld,
				.simulation = simulation.get(),
				.drawing = m_drawingSystem.get(),
				.placement = m_placementSystem.get(),
				.selection = m_selectionSystem.get(),
				.ui = gameUI.get(),
				.ground = &ground->keeper(),
				.navigation = &ecsWorld->getSystem<ecs::NavigationSystem>(),
				.placementIndex = m_placementExecutor.get(),
				.camera = m_camera.get(),
				.pixelsPerMeter = kPixelsPerMeter,
				.dialogOpen = [this] { return modalDialogOpen(); },
				.cover = m_visibilityCover.get(),
				.nightShade = &nightShade,
				.roomFills = &roomFills,
				.roomShade = &roomShade,
				.entries = &entries,
				.ticks = &*ticks,
				.collectCost = &collectCost,
				.movers = &drawnMovers,
				.wildAnimals = &wildAnimals,
				.chunkDrawing = [this](world::ChunkCoordinate chunk) {
					const worldview::EntityRenderer::ChunkBytes		  entities = m_entityRenderer->chunkBytes(chunk);
					return world_sim::ChunkDrawMemory{
						.textureGpu = ground->cardBytes(chunk),
						.bakedGpu = entities.bakedGpu,
						.bakedPending = entities.bakedPending,
						.groundcover = entities.groundcover,
						.depthStatics = entities.depthStatics,
						.drawn = std::ranges::find(ground->drawn(), chunk) != ground->drawn().end()
					};
				},
				.planet = m_planet,
				.landing = &*landingSite,
				.spawnColonists = [this](std::span<const world_sim::Arrival> arrivals) { return simulation->spawnColonists(arrivals); },
				.dropLoose = [this](ecs::Goods goods, world::WorldPoint at) { m_placementSystem->dropPiles(std::move(goods), at, at); },
				.queuedItems = [this] { return simulation->queuedItems(); },
				.setWallLook = [this](worldview::WallLook look) { setWallLook(look); },
			});
			m_devRegistrations = m_devHandler->registerWith(owner->devServer());

			// Remote camera control (/api/control?action=camera), applied in update like held keys
			m_devRegistrations.push_back(owner->devServer().control("camera", [this](const app::DevRequest& request) {
				std::string									  error;
				const std::optional<world_sim::CameraCommand> command =
					world_sim::parseCameraCommand(request.params, world_sim::entityLocations(*ecsWorld), error);
				if (!command) {
					return app::DevResponse{.status = 400, .body = R"({"error":")" + world_sim::jsonEscape(error) + "\"}"};
				}
				m_pendingCamera = *command;
				return app::DevResponse{.body = R"({"status":"ok","action":"camera"})"};
			}));

			// GPU hold for perf captures (/api/control?action=gpuhold, /api/state?what=gpuhold), off until asked
			gpuHold = std::make_unique<world_sim::GpuHold>();
			m_devRegistrations.push_back(owner->devServer().control("gpuhold", [this](const app::DevRequest& request) {
				std::string error;
				if (!gpuHold->configure(request.params, error)) {
					return app::DevResponse{.status = 400, .body = R"({"error":")" + error + "\"}"};
				}
				return app::DevResponse{.body = gpuHold->statusJson()};
			}));
			m_devRegistrations.push_back(owner->devServer().stateProvider("gpuhold", [this]() { return gpuHold->statusJson(); }));

			// The frames of a perf capture's pan and how much of each showed ground not made yet
			unmadeGround = {};
			m_devRegistrations.push_back(owner->devServer().control("unmadeground", [this](const app::DevRequest& request) {
				std::string						 error;
				const std::optional<std::string> body = unmadeGround.control(request.params, error);
				return body ? app::DevResponse{.body = *body} : app::DevResponse{.status = 400, .body = R"({"error":")" + error + "\"}"};
			}));

			// The depth-sorted upright stream's draws (trees and actors), which /api/metrics folds into
			// its totals, split out for perf captures (/api/state?what=uprights)
			// and the detail levels the trees drew at (/api/state?what=uprights)
			m_devRegistrations.push_back(owner->devServer().stateProvider("uprights", [this]() {
				const worldview::InstancedEntityRenderer::LevelStats& levels = m_entityRenderer->lastUprightLevels();
				auto number = [](float value) {
					char text[32];
					std::snprintf(text, sizeof(text), "%g", static_cast<double>(value));
					return std::string(text);
				};
				const auto usesJson = [&](const std::vector<worldview::InstancedEntityRenderer::LevelStats::Use>& entries) {
					std::string json;
					for (const auto& use : entries) {
						json += std::string(json.empty() ? "" : ",") + "{\"pxPerMeter\":" + number(use.pixelsPerMeter) +
								",\"instances\":" + std::to_string(use.instances) + "}";
					}
					return json;
				};
				const std::string uses = usesJson(levels.uses);
				// The skeleton figures (skeleton-figures 5.15): what the stream drew, and what the last update built.
				const worldview::FigureDrawing::Counters& figures =
					entityRender->figureCounters();
				const std::string figuresJson = "{\"drawn\":" + std::to_string(levels.figuresDrawn) +
												",\"meshesBuilt\":" + std::to_string(figures.meshesBuilt) +
												",\"meshesWaited\":" + std::to_string(figures.meshesWaited) +
												",\"meshesBehind\":" + std::to_string(figures.meshesBehind) +
												",\"triangles\":" + std::to_string(levels.figureTriangles) +
												",\"buildMicroseconds\":" + std::to_string(figures.buildMicroseconds) +
												",\"waitMicroseconds\":" + std::to_string(figures.waitMicroseconds) +
												",\"uploads\":" + std::to_string(levels.figureUploads) +
												",\"gpuBytes\":" + std::to_string(levels.figureBytes) +
												",\"orderLoops\":" + std::to_string(figures.orderLoops) +
												",\"heldMeshes\":" + std::to_string(figures.heldMeshes) +
												",\"heldBytes\":" + std::to_string(figures.heldBytes) +
												",\"people\":" + std::to_string(figures.people) +
												",\"coverScriptRuns\":" + std::to_string(figures.coverScriptRuns) +
												",\"coverScriptMicroseconds\":" + std::to_string(figures.coverScriptMicroseconds) +
												",\"coverRunsDeferred\":" + std::to_string(figures.coverRunsDeferred) +
												",\"cachedCloths\":" + std::to_string(figures.cachedCloths) +
												",\"meshBuildsTotal\":" + std::to_string(figures.meshBuildsTotal) +
												",\"posesTotal\":" + std::to_string(figures.posesTotal) +
												",\"posesDrawnTotal\":" + std::to_string(figures.posesDrawnTotal) +
												",\"coverScriptRunsTotal\":" + std::to_string(figures.coverScriptRunsTotal) + "}";
				return "{\"uprightDrawCalls\":" + std::to_string(m_entityRenderer->lastUprightDrawCallCount()) +
					   ",\"uprightTriangles\":" + std::to_string(m_entityRenderer->lastUprightTriangleCount()) +
					   ",\"uprightOverlapSplits\":" + std::to_string(m_entityRenderer->lastUprightOverlapSplits()) +
					   ",\"itemDrawCalls\":" + std::to_string(m_entityRenderer->lastItemDrawCallCount()) +
					   ",\"residentViews\":" + std::to_string(levels.residentViews) +
					   ",\"residentViewBytes\":" + std::to_string(levels.residentViewBytes) +
					   ",\"viewBuilds\":" + std::to_string(m_entityRenderer->itemViews().viewBuilds()) + ",\"viewLevels\":[" + usesJson(levels.viewUses) + "]" +
					   ",\"screenPxPerMeter\":" + number(levels.screenPixelsPerMeter) + ",\"levels\":[" + uses +
					   "],\"levelRequestsPending\":" + std::to_string(levels.pendingRequests) +
					   ",\"residentLevels\":" + std::to_string(levels.residentLevels) +
					   ",\"residentLevelBytes\":" + std::to_string(levels.residentBytes) + ",\"figures\":" + figuresJson + "}";
			}));

			// The wall views (walls-with-height 10.3): the level the camera picked, how many views each level holds on
			// the GPU, what each graph holds and drew, and the builds and draws, so a test sees that an unchanged base
			// rebuilds nothing and computes no key, and that a level asked for arrives.
			m_devRegistrations.push_back(owner->devServer().stateProvider("walls", [this]() {
				const worldview::WallViewsReport report = m_entityRenderer->wallReport();
				char							 lift[32];
				std::snprintf(lift, sizeof(lift), "%g", static_cast<double>(report.lift));
				char cameraLevel[32];
				std::snprintf(cameraLevel, sizeof(cameraLevel), "%g", static_cast<double>(report.level));
				std::string levels;
				for (const worldview::WallLevelReport& entry : report.levels) {
					char density[32];
					std::snprintf(density, sizeof(density), "%g", static_cast<double>(entry.pixelsPerMeter));
					levels += std::string(levels.empty() ? "" : ",") + "{\"pixelsPerMeter\":" + density +
							  ",\"viewsResident\":" + std::to_string(entry.viewsResident) + "}";
				}
				std::string graphs;
				for (const worldview::WallGraphReport& graph : report.graphs) {
					char level[32];
					std::snprintf(level, sizeof(level), "%g", static_cast<double>(graph.level));
					graphs += std::string(graphs.empty() ? "" : ",") + "{\"segments\":" + std::to_string(graph.segments) +
							  ",\"chunks\":" + std::to_string(graph.chunks) + ",\"strips\":" + std::to_string(graph.strips) +
							  ",\"regions\":" + std::to_string(graph.regions) + ",\"level\":" + level +
							  ",\"viewsResident\":" + std::to_string(graph.viewsResident) + ",\"heightSteps\":[";
					for (std::size_t segment = 0; segment < graph.heightSteps.size(); ++segment) {
						graphs += (segment == 0 ? "" : ",") + std::to_string(graph.heightSteps[segment]);
					}
					graphs += "]}";
				}
				return std::string("{\"view\":\"") + worldview::wallViewName(report.look) + "\",\"lift\":" + lift +
					   ",\"level\":" + cameraLevel + ",\"levels\":[" + levels + "],\"pending\":" + std::to_string(report.pending) +
					   ",\"stepsBehind\":" + std::to_string(report.stepsBehind) +
					   ",\"fullHeightSteps\":" + std::to_string(report.fullHeightSteps) +
					   ",\"graphs\":[" + graphs + "],\"stripsDrawn\":" + std::to_string(report.stripsDrawn) +
					   ",\"chunksDrawn\":" + std::to_string(report.chunksDrawn) + ",\"viewBuilds\":" + std::to_string(report.viewBuilds) +
					   ",\"levelBuilds\":" + std::to_string(report.levelBuilds) + ",\"viewKeys\":" + std::to_string(report.viewKeys) + "}";
			}));

			// The floor views (walls-with-height 17.10): the lift, and what each group of built foundations holds and
			// drew, so a test sees a floor's joints, faces, and seams, that an unchanged base rebuilds nothing, and that
			// a wall or a blueprint groups nothing again.
			m_devRegistrations.push_back(owner->devServer().stateProvider("floors", [this]() {
				const worldview::FloorViewsReport report = m_entityRenderer->floorReport();
				char							  lift[32];
				std::snprintf(lift, sizeof(lift), "%g", static_cast<double>(report.lift));
				std::string groups;
				for (const worldview::FloorGroupReport& group : report.groups) {
					char level[32];
					std::snprintf(level, sizeof(level), "%g", static_cast<double>(group.level));
					groups += std::string(groups.empty() ? "" : ",") + "{\"foundations\":" + std::to_string(group.foundations) +
							  ",\"chunks\":" + std::to_string(group.chunks) + ",\"level\":" + level + ",\"joints\":" + std::to_string(group.joints) +
							  ",\"faceEdges\":" + std::to_string(group.faceEdges) + ",\"seams\":" + std::to_string(group.seams) +
							  ",\"viewsResident\":" + std::to_string(group.viewsResident) + "}";
				}
				return std::string("{\"lift\":") + lift + ",\"groups\":[" + groups + "],\"viewBuilds\":" + std::to_string(report.viewBuilds) +
					   ",\"levelBuilds\":" + std::to_string(report.levelBuilds) + ",\"groupings\":" + std::to_string(report.groupings) + "}";
			}));

			// Rooms overlay: scene-owned world-space layer that tints/outlines/labels
			// detected rooms when toggled on (R). Reads the same RoomDetectionSystem
			// records live; off by default.
			m_roomOverlay = std::make_unique<world_sim::RoomOverlay>(world_sim::RoomOverlay::Args{
				.camera = m_camera.get(),
				.roomDetection = &ecsWorld->getSystem<ecs::RoomDetectionSystem>(),
				.fills = &roomFills,
			});

			// Nav debug overlay: draws the cached navmesh wireframe and live agent
			// routes when toggled on (N). Reads the NavigationSystem mesh + per-entity
			// NavPath components live; off by default.
			m_navOverlay = std::make_unique<world_sim::NavOverlay>(world_sim::NavOverlay::Args{
				.world = ecsWorld,
				.camera = m_camera.get(),
				.navigation = &ecsWorld->getSystem<ecs::NavigationSystem>(),
			});

			// Vision debug overlay: draws each colonist's sight and the bodies that
			// bound it when toggled on (V). Off by default.
			m_visionOverlay = std::make_unique<world_sim::VisionOverlay>(world_sim::VisionOverlay::Args{
				.world = ecsWorld,
				.camera = m_camera.get(),
				.vision = &ecsWorld->getSystem<ecs::VisionSystem>(),
			});

			// Water overlay: draws the shores of each chunk in view when toggled on (G). Off by default.
			m_terrainPolygonOverlay = std::make_unique<world_sim::TerrainPolygonOverlay>(world_sim::TerrainPolygonOverlay::Args{
				.camera = m_camera.get(),
				.ground = ground.get(),
			});

			gameUI->showCatalogue(
				assets::RecipeRegistry::Get(), assets::ConstructionRegistry::Get(), m_drawingSystem->foundations().material()
			);
			gameUI->showOrders(entries.marks);
		}

		// The pointer, in the window's logical px, on the world, on the ui, or outside the window.
		world_sim::PointerTarget pointerTargetOf(glm::vec2 windowPointer) {
			int logicalW = 0;
			int logicalH = 0;
			cedar::Primitives::getLogicalViewport(logicalW, logicalH);
			return world_sim::pointerTarget(windowPointer, logicalW, logicalH, ui().getScale(), [this](glm::vec2 uiPoint) {
				return ui().hitTest(uiPoint).valid();
			});
		}

		// A left release on the world, for the drawing tool on: a click, or the second click of a wall
		// double-click, which places nothing and ends the chain.
		void deliverClick(const sitka::InputEvent& event, int logicalWidth, int logicalHeight) {
			const auto& snapping = assets::ConstructionRegistry::Get().snapping();
			const world_sim::ReleaseAction action = wallDoubleClick.release(
				{.timeSeconds = event.time, .position = event.position},
				*m_drawingSystem->activeTool(),
				{.seconds = snapping.doubleClickSeconds, .pixels = snapping.doubleClickDistancePx}
			);
			if (action == world_sim::ReleaseAction::EndChain) {
				m_drawingSystem->finishChain();
				return;
			}
			m_drawingSystem->handleClick(
				event.position.x,
				event.position.y,
				logicalWidth,
				logicalHeight,
				(event.mods & sitka::ModAlt) != 0,
				(event.mods & sitka::ModControl) != 0
			);
		}

		// The Paint tool's brush a step larger or smaller, kept for next time. False when it has none to change.
		bool stepBrush(bool larger) {
			if (!m_drawingSystem || !m_drawingSystem->stepBrush(larger)) {
				return false;
			}
			// Not save(): a held key would write the file at every repeat. It goes to disk with the next pick, or at exit.
			world_sim::UserSettings::Get().store(owner->settings());
			return true;
		}

		// What salal's ui didn't take: Escape, the world's hotkeys, the key guide's toggle, a press or release
		// for the drawing tool, a release for placement or selection, and the scroll that zooms. The HUD takes
		// no focus, so a key the ui took is a dialog's. The tools' previews follow the pointer in update().
		bool handleEvent(const sitka::InputEvent& event) override {
			using Type = sitka::InputEvent::Type;
			windowPresence.observe(event.type);
			if (event.type == Type::FocusLost && activeToolPointer() == world_sim::ToolPointer::Stroke) {
				// The player hasn't let go, so the release that comes with it must find nothing to place.
				m_drawingSystem->cancelPress();
			}
			const world_sim::KeyGuideToggle::State keyGuideState{
				.toolActive = m_drawingSystem->isActive() || m_placementSystem->state() == world_sim::PlacementState::Placing,
				.modalDialogOpen = modalDialogOpen(),
				.showKeyGuide = world_sim::UserSettings::Get().drawing.showKeyGuide,
			};
			if (keyGuideToggle.takes(event, keyGuideState)) {
				m_drawingSystem->toggleKeyGuide();
				return true;
			}
			if (event.type == Type::KeyDown && !event.repeat) {
				if (event.key == sitka::Key::Escape) {
					handleEscape();
					return true;
				}
				// Typing in a dialog's field sends its keys here too, so a modal dialog holds them off the world.
				return !modalDialogOpen() && handleHotkey(event.key, (event.mods & sitka::ModAlt) != 0);
			}
			if (event.type == Type::Char) {
				// By the character, so the keys are where the player's layout has them.
				const assets::BrushConfig& brush = assets::ConstructionRegistry::Get().snapping().brush;
				const bool				   larger = event.codepoint == static_cast<char32_t>(brush.largerKey);
				const bool				   smaller = event.codepoint == static_cast<char32_t>(brush.smallerKey);
				return (larger || smaller) && !modalDialogOpen() && stepBrush(larger);
			}
			if (event.type == Type::Scroll) {
				if (!modalDialogOpen()) {
					m_pendingScroll += event.scroll.y;
				}
				return true;
			}
			int logicalW = 0;
			int logicalH = 0;
			cedar::Primitives::getLogicalViewport(logicalW, logicalH);

			// Every move of a stroke counts, where update() sees only where a frame leaves the pointer.
			if (event.type == Type::PointerMove && m_drawingSystem->isPainting() &&
				world_sim::toolReachesGround(pointerTargetOf(event.position), /*strokeHeld=*/true)) {
				m_drawingSystem->paintTo(event.position.x, event.position.y, logicalW, logicalH);
				return false;
			}
			if (event.type != Type::PointerDown && event.type != Type::PointerUp) {
				return false;
			}
			// The drawing tool takes presses and releases before placement and selection while it's active.
			const bool						freeform = (event.mods & sitka::ModAlt) != 0;
			const world_sim::PointerTarget target = pointerTargetOf(event.position);
			// A press on the world while placing a turnable item holds it there for a drag that turns it.
			if (event.type == Type::PointerDown && event.mouseButton == sitka::MouseButton::Left && target == world_sim::PointerTarget::World &&
				m_placementSystem->handlePress(event.position.x, event.position.y, logicalW, logicalH)) {
				return true;
			}
			if (rowHandle->isHeld()) {
				if (event.mouseButton == sitka::MouseButton::Right) {
					rowHandle->drop();
				} else if (event.type == Type::PointerUp && event.mouseButton == sitka::MouseButton::Left) {
					const std::optional<world_sim::FieldRowTurn> turned = rowHandle->release(rowHandleView(), event.position, freeform);
					if (turned.has_value() && target == world_sim::PointerTarget::World) {
						setFieldRows(*turned);
					}
				}
				return true;
			}
			if (event.type == Type::PointerDown && event.mouseButton == sitka::MouseButton::Left &&
				target == world_sim::PointerTarget::World && !worldToolActive() && rowHandle->press(rowHandleView(), event.position)) {
				return true;
			}
			const bool ordering = orderTool.active();
			switch (world_sim::toolPointerAction(
				event.type == Type::PointerDown ? world_sim::PointerInput::Press : world_sim::PointerInput::Release,
				event.mouseButton,
				target,
				world_sim::pointerWithTool(target, windowPresence.pointerInWindow, windowPresence.windowFocused, backgroundLaunch),
				activeToolPointer(),
				ordering ? orderTool.pressPending() : m_drawingSystem->hasPendingPress()
			)) {
				case world_sim::PointerAction::DeliverPress:
					if (ordering) {
						orderTool.press(
							event.position, m_camera->screenToWorld(event.position.x, event.position.y, logicalW, logicalH, kPixelsPerMeter)
						);
						return true;
					}
					return m_drawingSystem->handlePress(event.position.x, event.position.y, logicalW, logicalH, freeform);
				case world_sim::PointerAction::DeliverClick:
					if (ordering) {
						// This release is a fresh press's; a cancelled one's flag must not outlive it.
						(void)orderTool.takeReleaseOfCancelledPress();
						releaseOrder(event.position, (event.mods & sitka::ModControl) != 0, logicalW, logicalH);
						return true;
					}
					deliverClick(event, logicalW, logicalH);
					return true;
				case world_sim::PointerAction::CancelPress:
					if (ordering) {
						orderTool.cancelPress();
						return true;
					}
					m_drawingSystem->cancelPress();
					return true;
				case world_sim::PointerAction::EndStroke:
					m_drawingSystem->releaseStroke();
					return true;
				case world_sim::PointerAction::RightClick:
					if (ordering) {
						orderTool.leave();
						return true;
					}
					// Foundation: cancel the shape. Wall: end (commit) the chain and leave the tool.
					wallDoubleClick.forget();
					m_drawingSystem->rightClick();
					return true;
				case world_sim::PointerAction::Ignore:
					return false;
				case world_sim::PointerAction::PassOn:
					break;
			}

			const bool leftRelease = event.type == Type::PointerUp && event.mouseButton == sitka::MouseButton::Left;
			// The release of a drag placement or an order tool was cancelled under selects nothing.
			if (leftRelease && (m_placementSystem->takeReleaseOfCancelledPress() || orderTool.takeReleaseOfCancelledPress())) {
				return true;
			}
			if (m_placementSystem->isActive()) {
				// A right release leaves placement; a left one on the world places on a click, while the release of a turning
				// drag only ends the drag; anywhere else (outside the window, over the ui) it only lets go of the drag.
				if (event.mouseButton == sitka::MouseButton::Right) {
					m_placementSystem->cancel();
					return true;
				}
				if (leftRelease && target != world_sim::PointerTarget::World) {
					m_placementSystem->dropPress();
					return true;
				}
				return leftRelease && m_placementSystem->handleRelease(event.position.x, event.position.y, logicalW, logicalH, freeform);
			}

			// Entity selection on a release.
			// Right-click while a controlled colonist is selected: walk it to the clicked point, or as near
			// as it can get (moveOrderGoal). Return before the selection dispatch so right-click never changes
			// the selection or falls through.
			if (event.mouseButton == sitka::MouseButton::Right && m_controlledColonist != 0) {
				const world::WorldPoint clicked = m_camera->screenToWorld(event.position.x, event.position.y, logicalW, logicalH, kPixelsPerMeter);
				if (const auto goal = heldOrders.walk(*ecsWorld, m_controlledColonist, clicked)) {
					m_moveMarkerWorld = *goal;
					m_moveMarkerTtl = 1.0F;
				}
				return true;
			}

			// While the room overlay is active it owns the LEFT click: hit a room ->
			// RoomSelection, miss -> deselect. It never falls through to structure
			// selection (rooms aren't in the SelectionSystem ladder). Routed through
			// setSelection so the result flows through the same sink (current()).
			if (m_roomOverlay->isActive() && event.mouseButton == sitka::MouseButton::Left) {
				if (auto roomId = m_roomOverlay->handleClick(event.position.x, event.position.y, logicalW, logicalH)) {
					m_selectionSystem->setSelection(world_sim::RoomSelection{*roomId});
				} else {
					m_selectionSystem->clearSelection();
				}
			} else {
				// A hunted creature's held badge, drawn over everything it stands among, is picked before them, as an order
				// tool's click finds it first (orderThingsUnder). It is no stack a repeated click cycles through: setSelection
				// forgets the cycle, and the next click off the badge starts afresh.
				std::vector<ecs::AnimalKey> held;
				if (event.mouseButton == sitka::MouseButton::Left) {
					held = heldBadgesUnder(glm::vec2(event.position.x, event.position.y), logicalW, logicalH);
				}
				if (!held.empty()) {
					const ecs::EntityID animal = ecsWorld->liveAnimals().find(held.front());
					if (animal != ecs::kInvalidEntity) {
						m_selectionSystem->setSelection(world_sim::AnimalSelection{animal});
					} else {
						m_selectionSystem->clearSelection();
					}
				} else {
					m_selectionSystem->handleClick(event.position.x, event.position.y, logicalW, logicalH);
				}
			}
			return false;
		}

		void update(const app::FrameContext& frame) override {
			// The frame's snapshot is the window system's word at frame end; events moved the flag within the frame, and none are dispatched while paused.
			windowPresence.syncPointer(frame.input.pointerInWindow);
			const auto dt = static_cast<float>(frame.dt);
			frameSeconds = dt;
			// The camera's held keys are polled whatever the ui took, so a modal dialog holds them off the world.
			const bool worldKeys = !modalDialogOpen();
			const auto down = [&frame, worldKeys](sitka::Key key) {
				return worldKeys && theme::key(frame.input, key).down;
			};

			// A Rectangle drag or a stroke whose release the interface took, or a drag that ended without the window's
			// focus, never reached handleEvent.
			const world_sim::PointerTarget pointer = pointerTargetOf(frame.input.pointer);
			const bool withTool =
				world_sim::pointerWithTool(pointer, windowPresence.pointerInWindow, windowPresence.windowFocused, backgroundLaunch);
			// One tool owns world input. Each pick of a drawing tool or placement leaves the order tool itself; this
			// catches the rest (the dev API's placement).
			if (orderTool.active() && (m_drawingSystem->isActive() || m_placementSystem->isActive())) {
				orderTool.leave();
			}
			const bool ordering = orderTool.active();
			if (!frame.input.mouse[static_cast<std::size_t>(sitka::MouseButton::Left)].down) {
				const world_sim::PointerAction lostRelease = world_sim::toolPointerAction(
					world_sim::PointerInput::LeftButtonUpThisFrame,
					sitka::MouseButton::Left,
					pointer,
					withTool,
					activeToolPointer(),
					ordering ? orderTool.pressPending() : m_drawingSystem->hasPendingPress()
				);
				if (lostRelease == world_sim::PointerAction::EndStroke) {
					m_drawingSystem->releaseStroke();
				} else if (lostRelease == world_sim::PointerAction::CancelPress && ordering) {
					orderTool.cancelPress();
				} else if (lostRelease == world_sim::PointerAction::CancelPress) {
					m_drawingSystem->cancelPress();
				}
			}
			if (!frame.input.mouse[static_cast<std::size_t>(sitka::MouseButton::Left)].down) {
				orderTool.leftButtonUp();
				m_drawingSystem->leftButtonUp();
			}
			updateOrderPreview(frame.input.pointer, (frame.input.mods & sitka::ModControl) != 0);
			// Likewise a placement press whose release the interface took or the lost focus swallowed.
			if (!frame.input.mouse[static_cast<std::size_t>(sitka::MouseButton::Left)].down) {
				m_placementSystem->leftButtonUp();
			}

			if (rowHandle->isHeld()) {
				if (frame.input.mouse[static_cast<std::size_t>(sitka::MouseButton::Left)].down) {
					rowHandle->drag(rowHandleView(), frame.input.pointer, (frame.input.mods & sitka::ModAlt) != 0);
				} else {
					rowHandle->letGo();
				}
			}

			// The drawing tool pauses while the pointer is not with it, outside the window or with the window in the
			// background, and resumes at the pointer on its next move.
			if (pointerWasWithTool && !withTool) {
				wallDoubleClick.forget();
				m_drawingSystem->pause();
			}
			pointerWasWithTool = withTool;

			// The drawing tool's and placement's previews follow the pointer every frame, so they track the world
			// moving under a still cursor, but not while the pointer is over the ui, unless a stroke is held. Placement settles again only when
			// the pointer, Alt, the press, or a world revision moved, and every few frames for items placed nearby.
			// A mark badge's reason reads while the pointer is over it, so only while the pointer is over the world and
			// no tool has it.
			markPointer.reset();
			if (windowPresence.pointerInWindow && world_sim::toolReachesGround(pointer, m_drawingSystem->isPainting())) {
				if (!m_drawingSystem->isActive() && !m_placementSystem->isActive() && !orderTool.active()) {
					markPointer = frame.input.pointer;
				}
				int logicalW = 0;
				int logicalH = 0;
				cedar::Primitives::getLogicalViewport(logicalW, logicalH);
				const glm::vec2 at = frame.input.pointer;
				if (m_drawingSystem->isActive()) {
					if (withTool) {
						// Modify reads Ctrl here too, so a Ctrl press or release with the mouse still
						// recolours the preview on the next frame.
						m_drawingSystem->handleMouseMove(
							at.x,
							at.y,
							logicalW,
							logicalH,
							(frame.input.mods & sitka::ModAlt) != 0,
							(frame.input.mods & sitka::ModControl) != 0
						);
					}
				} else if (m_placementSystem->isActive()) {
					m_placementSystem->handleMouseMove(at.x, at.y, logicalW, logicalH, (frame.input.mods & sitka::ModAlt) != 0);
				}
			}

			// Outside the window no move reaches a held stroke, and what was painted on the way there must be seen before the
			// release places it.
			m_drawingSystem->refreshStroke();

			// Fade out the player move-order marker, once the walk it marks is given.
			if (m_moveMarkerTtl > 0.0F && !heldOrders.holdsWalk(m_controlledColonist)) {
				m_moveMarkerTtl -= dt;
			}

			// Camera movement
			float dx = 0.0F;
			float dy = 0.0F;

			if (down(sitka::Key::W) || down(sitka::Key::Up)) {
				dy -= 1.0F;
			}
			if (down(sitka::Key::S) || down(sitka::Key::Down)) {
				dy += 1.0F;
			}
			if (down(sitka::Key::A) || down(sitka::Key::Left)) {
				dx -= 1.0F;
			}
			if (down(sitka::Key::D) || down(sitka::Key::Right)) {
				dx += 1.0F;
			}

			// Remote camera control from the dev server (position/zoom set once,
			// pan persists like held movement keys until cleared)
			if (m_pendingCamera) {
				const world_sim::CameraCommand& cmd = *m_pendingCamera;
				if (cmd.center) {
					m_camera->setCenter(*cmd.center);
				}
				if (cmd.hasZoom) {
					m_camera->setZoom(cmd.zoom);
				}
				if (cmd.redrawTurnDegrees) {
					m_camera->setRedrawTurn(*cmd.redrawTurnDegrees);
				}
				if (cmd.hasPan) {
					m_debugPanX = cmd.panX;
					m_debugPanY = cmd.panY;
				}
				m_pendingCamera.reset();
			}

			dx += m_debugPanX;
			dy += m_debugPanY;

			// Normalize combined input so diagonal movement (keys or debug pan) is unit speed
			float inputLength = std::sqrt(dx * dx + dy * dy);
			if (inputLength > 1.0F) {
				dx /= inputLength;
				dy /= inputLength;
			}

			m_camera->move(dx, dy, dt);

			// Zoom with the wheel the ui left (snaps to discrete levels), accumulated so high-precision devices
			// (Magic Mouse, trackpad), many small deltas a gesture, step once a notch.
			constexpr float kScrollThreshold = 1.0F;
			m_scrollAccumulator += std::exchange(m_pendingScroll, 0.0F);
			int viewportWidth = 0;
			int viewportHeight = 0;
			cedar::Primitives::getLogicalViewport(viewportWidth, viewportHeight);
			const world::CoveredEdges covered = world_sim::GameUI::coveredEdges(ui().getScale());
			const auto				  zoomTo = [&](std::size_t index) {
				   if (!m_drawingSystem->isPainting()) {
					   m_camera->setZoomIndex(index);
				   } else if (m_camera->zoomAbout(frame.input.pointer, index, viewportWidth, viewportHeight, kPixelsPerMeter, covered)) {
					   // A stroke goes on from the ground it is on: any other would be painted in on the way to it.
					   m_drawingSystem->followZoom();
				   }
			};
			if (std::exchange(zoomResetAsked, false)) {
				zoomTo(world::kDefaultZoomIndex);
			}
			while (m_scrollAccumulator >= kScrollThreshold) {
				zoomTo(m_camera->zoomIndex() + 1);
				m_scrollAccumulator -= kScrollThreshold;
			}
			while (m_scrollAccumulator <= -kScrollThreshold) {
				zoomTo(m_camera->zoomIndex() - std::min<std::size_t>(m_camera->zoomIndex(), 1));
				m_scrollAccumulator += kScrollThreshold;
			}

			auto updateStart = Clock::now();

			m_camera->keepOffPoles(viewportHeight, kPixelsPerMeter, covered);
			m_camera->update(dt);

			std::vector<geometry::globe::Place> colonistPlaces;
			for (auto [colonist, person, location] : ecsWorld->view<ecs::Colonist, ecs::Location>()) {
				colonistPlaces.push_back(location.point.place());
			}
			// The ground follows the camera, over what the window can show at this zoom and ahead of a pan; every mover holds its own
			// (ecs::ChunkHolds), so panning away never drops them.
			ground->update(
				{.camera = *m_camera,
				 .viewport = {viewportWidth, viewportHeight},
				 .pixelsPerMeter = kPixelsPerMeter,
				 .metersPerSecond = m_camera->speedFor(dx, dy),
				 .canShow = worldview::groundThatCanShow(*ecsWorld, kPixelsPerMeter * m_camera->zoom()),
				 .mayJumpTo = std::move(colonistPlaces)}
			);

			// Place newly loaded chunks' entities and drop the placement data of unloaded ones
			processNewChunks();

			// The buildings as this frame draws and clicks them, before anything asks the camera where a thing stands.
			buildings.sync(m_drawingSystem->world());
			buildings.setPreview(m_drawingSystem->previewOutline());

			// Paused, the simulation isn't updated at all; the player still looks round and gives orders, and what the
			// simulation makes of them comes after.
			recordMoversMs = 0.0;
			if (ticks->frame(static_cast<double>(dt)) == 0) {
				recordMovers(0.0); // what the player put there or took away
			}
			collectEntities(dt, viewportWidth, viewportHeight);

			// A selection ends with its thing, whatever took it, and follows a crate that is installed or packed up.
			if (world_sim::Selection live = world_sim::liveSelection(
					m_selectionSystem->current(),
					{.entities = *ecsWorld,
					 .placement = *m_placementExecutor,
					 .construction = m_drawingSystem->world(),
					 .fields = simulation->fields(),
					 .rooms = ecsWorld->getSystem<ecs::RoomDetectionSystem>().rooms()}
				);
				live != m_selectionSystem->current()) {
				m_selectionSystem->setSelection(live);
			}

			rowHandle->keepOn(selectedField());

			// Feed the current selection's room id to the overlay so it can draw the
			// gold selected highlight; 0 (no room selected) clears it.
			{
				const auto&	  sel = m_selectionSystem->current();
				std::uint64_t selectedRoom = 0;
				if (const auto* roomSel = std::get_if<world_sim::RoomSelection>(&sel)) {
					selectedRoom = roomSel->roomId;
				}
				m_roomOverlay->setSelectedRoom(selectedRoom);
			}

			// Update unified game UI (overlay + info panel)
			auto& assetRegistry = assets::AssetRegistry::Get();
			auto& recipeRegistry = assets::RecipeRegistry::Get();
			gameUI->update(
				dt,
				*m_camera,
				ground->keeper(),
				*ecsWorld,
				drawnMovers,
				assetRegistry,
				recipeRegistry,
				m_selectionSystem->current(),
				&m_drawingSystem->world(),
				&ecsWorld->getSystem<ecs::RoomDetectionSystem>(),
				&simulation->fields(),
				rowHandle->turning()
			);

			// Push drawing-tool status to the config strip (drives its readouts and
			// visibility), and the tool on to the key guide over it.
			gameUI->setConstructionStatus(m_drawingSystem->status());
			gameUI->setKeyGuide(
				m_drawingSystem->activeTool(),
				m_drawingSystem->areaUse(),
				m_placementSystem->state() == world_sim::PlacementState::Placing,
				world_sim::UserSettings::Get().drawing,
				m_drawingSystem->keyGuideCollapsed()
			);

			m_lastUpdateMs = elapsedMs(updateStart, Clock::now());
		}

		void render(float /*alpha*/) override {
			glClearColor(0.05F, 0.08F, 0.12F, 1.0F);
			glClear(GL_COLOR_BUFFER_BIT);

			m_gpuTimer.begin();

			int w = 0;
			int h = 0;
			// Use logical viewport (DPI-independent) for consistent world-to-screen transforms
			// Physical viewport is 2x on Retina displays, which causes coordinate mismatches
			cedar::Primitives::getLogicalViewport(w, h);

			// The frame this frame is drawn in, at the camera's chunk (world-coordinates.md section 7).
			const assets::RenderFrame renderFrame(*m_camera, w, h, kPixelsPerMeter);
			// Everything outside the seen area is under the cover's opaque fill, so the world culls to it as to the view.
			const assets::DrawBound frameBound = worldview::coverDrawBound(*ecsWorld, renderFrame);
			roomFills.sync(ecsWorld->getSystem<ecs::RoomDetectionSystem>().rooms());

			// Time the ground
			auto tileStart = Clock::now();
			m_tileGpuTimer.begin();
			int framebufferWidth = 0;
			int framebufferHeight = 0;
			cedar::Primitives::getViewport(framebufferWidth, framebufferHeight);
			ground->draw(
				{.camera = *m_camera, .viewport = {w, h}, .pixelsPerMeter = kPixelsPerMeter},
				w > 0 && framebufferWidth > 0 ? static_cast<float>(framebufferWidth) / static_cast<float>(w) : 1.0F
			);
			m_tileGpuTimer.end();
			float tileMs = elapsedMs(tileStart, Clock::now());

			// Construction on the ground is the ground sub-layer of the world-depth-sorting layer model. Built floors
			// draw first and at once, with nothing queued since the terrain; then the flat construction (unbuilt
			// foundations, unbuilt walls and their openings), flushed before the entity pass: drawInstanced draws at
			// once while batched primitives wait for a flush, so anything it drew first would lie under this. Built
			// walls draw in the entity pass, strip by strip among the uprights. The wall views sync first: a graph
			// whose view cannot be built draws flat, as bare lines.
			m_entityRenderer->syncWalls(m_drawingSystem->world(), *ecsWorld, m_wallLook, renderFrame);
			m_entityRenderer->syncFloors(m_drawingSystem->world(), renderFrame);
			const auto& crops = ecsWorld->getSystem<ecs::CropSystem>();
			m_entityRenderer->drawTilledGround(
				{.worked = simulation->workedGround(), .plantings = crops.plantings(), .pace = crops.pace()}, renderFrame
			);
			m_entityRenderer->drawFloors(renderFrame);
			m_drawingSystem->renderCommitted(
				w, h, m_entityRenderer->wallsDrawnFlat(), {.selected = selectedField(), .turning = rowHandle->turning()}
			);
			cedar::Primitives::flush();

			// Time entity rendering (includes dynamic ECS entities)
			auto		entityStart = Clock::now();
			const auto& dynamicEntities = entityRender->getRenderData();
			// Feed the selected entity's outline into the depth-sort pass so nearer
			// entities occlude it (construction outlines still draw flat below).
			m_entityRenderer->setSelectionOutline(m_selectionSystem->buildEntityOutline());
			// Marks placed since the last frame, paused or not, drawn by the things that draw their own.
			ecsWorld->getSystem<ecs::MarkSystem>().drawMarks();
			m_entityRenderer->render(ground->drawn(), dynamicEntities, entityRender->renderDataOrigin(), frameBound, renderFrame);
			float entityMs = elapsedMs(entityStart, Clock::now());
			if (!m_silhouettesRequested) {
				m_silhouettesRequested = true;
				requestSilhouettes();
			}

			// Night: one shade over the world, from the sun at the centre of the view (game-clock.md). The
			// top bar's time read that sun this frame, after the camera and the clock moved.
			nightShade.render({
				.sunElevationRadians = gameUI->time().sunElevationRadians,
				.look = assets::GameViewConfig::Get().config().night,
				.viewportWidth = w,
				.viewportHeight = h,
			});

			// The enclosed look: each closed room a step darker than the ground outside it, by night as by day.
			roomShade.render({
				.rooms = ecsWorld->getSystem<ecs::RoomDetectionSystem>().rooms(),
				.fills = roomFills,
				.camera = *m_camera,
				.viewportWidth = w,
				.viewportHeight = h,
				.pixelsPerMeter = kPixelsPerMeter,
			});

			// Player visibility: unseen ground black, seen ground out of sight tinted. Over everything the
			// world draws, under every overlay, preview, marker and ghost drawn after it.
			m_visibilityCover->render(*ecsWorld, drawnMovers, *m_camera, w, h, kPixelsPerMeter, frameSeconds, m_wallLook);

			// In-progress drawing preview (rubber-band, snap guides, opening ghost)
			// rides above the entities like the placement ghost; committed
			// construction already went out in the ground sub-layer before the
			// entity pass.
			m_drawingSystem->renderPreview(w, h, ui().getScale());

			// The shores, just above the ground. No-op unless on (G).
			m_terrainPolygonOverlay->render(w, h);

			// Rooms overlay (tint/outline/label) above committed construction and
			// entities. No-op unless toggled on (R).
			m_roomOverlay->render(w, h, ui().getScale());

			// Nav debug overlay (navmesh wireframe + agent routes) above wall bands.
			// No-op unless toggled on (N).
			m_navOverlay->render(w, h);

			// Vision debug overlay (sight and its bodies). No-op unless on (V).
			m_visionOverlay->render(w, h);

			lockMarks.render(
				{.world = *ecsWorld,
				 .construction = m_drawingSystem->world(),
				 .camera = *m_camera,
				 .viewportWidth = w,
				 .viewportHeight = h,
				 .pixelsPerMeter = kPixelsPerMeter,
				 .uiScale = ui().getScale(),
				 .look = m_wallLook},
				ui().icons(),
				ui().getTheme()
			);

			// Items with nowhere to stand.
			world_sim::BlockedMarkers::render(
				*ecsWorld, *m_camera, w, h, kPixelsPerMeter, ui().getScale(),
				{.fill = ui().getTheme().get(world_sim::tokens::color::statusWarn),
				 .rim = ui().getTheme().get(world_sim::tokens::color::bgVoid),
				 .mark = ui().getTheme().get(world_sim::tokens::color::textBright)}
			);

			// The player's marks, a hunted creature's over where he last saw it.
			const world_sim::PlayerSight sight = world_sim::PlayerSight::of(*ecsWorld);
			huntSightings.update(
				*ecsWorld, drawnMovers, ecsWorld->getSystem<ecs::MarkSystem>().registry(), sight, spriteBoxes, m_camera->ground()
			);
			markMarkers.render({
				.marks = ecsWorld->getSystem<ecs::MarkSystem>().registry(),
				.entries = entries,
				.placement = *m_placementExecutor,
				.spawned = spawnedHarvestables(),
				.world = *ecsWorld,
				.movers = drawnMovers,
				.sightings = huntSightings,
				.sight = sight,
				.boxes = spriteBoxes,
				.camera = *m_camera,
				.viewportW = w,
				.viewportH = h,
				.pixelsPerMeter = kPixelsPerMeter,
				.uiScale = ui().getScale(),
				.theme = ui().getTheme(),
				.icons = ui().icons(),
				.pointer = markPointer,
				.preview = orderPreview.has_value() ? &*orderPreview : nullptr,
			});

			// Colonists in a mood episode.
			episodeMarkers.render(
				*ecsWorld, drawnMovers, entityRender->figureDrawing(), *m_camera, w, h, kPixelsPerMeter, ui().getScale(),
				{.fill = ui().getTheme().get(world_sim::tokens::color::statusWarn), .rim = ui().getTheme().get(world_sim::tokens::color::bgVoid)},
				std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), spriteBoxes
			);

			// Render selection indicator in world-space (after entities, before UI)
			m_selectionSystem->renderIndicator(w, h);
			if (!worldToolActive()) {
				rowHandle->render(rowHandleView());
			}

			// Player move-order destination marker: a brief gold ring at the last right-click walk
			// target for the controlled colonist. Drawn in world-space (converted to screen), fading
			// via its TTL. Radius is in screen pixels so it stays a constant size across zoom.
			if (m_moveMarkerTtl > 0.0F) {
				const auto s = m_camera->worldToScreen(m_moveMarkerWorld, w, h, kPixelsPerMeter);
				cedar::Primitives::drawCircle(
					cedar::Primitives::CircleArgs{
						.center = cedar::Vec2{s.x, s.y},
						.radius = 7.0F,
						.style = cedar::CircleStyle{.fill = cedar::Color(1.0F, 0.85F, 0.0F, 0.85F)}, // Gold, matches selection
						.id = "colonist-move-marker",
						.key = 100,
					}
				);
			}

			// Render placement ghost preview (if in placing mode)
			m_placementSystem->render(m_entityRenderer->itemViews(), w, h, ui().getScale());

			// Submit the world's batched draws now so the scene's GPU timer span ends after them;
			// the ui's draw order comes from SceneStack's sort barrier, not from this flush.
			cedar::Primitives::flush();

			m_gpuTimer.end();

			if (unmadeGround.running()) {
				unmadeGround.add(world_sim::unmadeGroundShare(
					*m_camera, {.width = w, .height = h, .pixelsPerMeter = kPixelsPerMeter},
					[this](world::ChunkCoordinate chunk) { return std::ranges::find(ground->drawn(), chunk) != ground->drawn().end(); }
				));
			}

			// Perf captures' GPU work, outside every scene timer and into its own target. No-op unless on.
			gpuHold->render(m_gpuTimer.getTimeMs());

			// Report timing breakdown to metrics system
			auto* metrics = owner->metrics();
			if (metrics != nullptr) {
				metrics->setTimingBreakdown(
					tileMs,
					entityMs,
					m_lastUpdateMs,
					0, // the ground is drawn whole, not in tiles
					m_entityRenderer->lastEntityCount(),
					static_cast<std::uint32_t>(ground->drawn().size())
				);
				metrics->setEntityRenderStats(m_entityRenderer->lastDrawCallCount(), m_entityRenderer->lastTriangleCount());

				// Convert ECS system timings to Foundation format (reuse cache to avoid allocation)
				const auto& ecsTimings = ecsWorld->getSystemTimings();
				m_ecsTimingsCache.clear(); // Clear but keep capacity
				for (const auto& timing : ecsTimings) {
					m_ecsTimingsCache.push_back({timing.name, timing.durationMs});
				}
				m_ecsTimingsCache.push_back({collectCost.name, collectMs});
				metrics->setEcsSystemTimings(m_ecsTimingsCache);

				metrics->setGpuTimes(m_gpuTimer.getTimeMs(), m_tileGpuTimer.getTimeMs());
			}
		}

		// Back from Settings, where a preset may have changed the drawing mode.
		void onUncovered() override {
			if (m_drawingSystem) {
				m_drawingSystem->followModeSetting();
			}
		}

		void onExit() override {
			LOG_INFO(Game, "GameScene - Exiting");

			// The silhouette builds this scene started; at most the build in progress is waited for.
			assets::AssetRegistry::Get().stopSilhouettePrewarm();

			// The dev routes and the camera control point into the systems below
			m_devRegistrations.clear();
			m_pendingCamera.reset();
			gpuHold.reset();

			// Cancels the queued placement jobs and waits for the running ones before the executor they read goes
			m_asyncProcessor.reset();

			// Clean up subsystems (order matters - systems may reference ECS/Camera)
			m_placementSystem.reset();
			m_selectionSystem.reset();
			ticks.reset();
			recorder.reset();
			m_drawingSystem.reset();

			gameUI.reset();
			entityRender.reset();
			drawnMovers = {};
			pictureTime = {};
			ecsWorld = nullptr;
			rowHandle.reset();
			simulation.reset();
			rowConditions = {};
			clothingConditions = {};
			colonistRules = {};
			actionEntries = {};
			chainEntries = {};
			needLevels = {};
			wildAnimals = {};
			herdChunks = {};
			herdChanges.reset();
			entries = {};
			// The drawing cancels its bakes with the ground keeper's jobs, so it goes first
			m_visibilityCover.reset();
			m_entityRenderer.reset();
			m_placementExecutor.reset();
			ground.reset();
			m_camera.reset();
		}

		std::string exportState() const override {
			std::ostringstream oss;
			oss << R"({"scene":"game","chunks":)" << ground->keeper().loader().madeCount() << R"(,"chunksDrawn":)" << ground->drawn().size() << R"(,"chunksAwaitingView":)" << ground->inView().size() - ground->drawn().size() << "}";
			return oss.str();
		}

		const char* name() const override { return kSceneName; }

	  private:
		// The world's one-press keys; false for a key that isn't one, or does nothing now. `freeform` is Alt held,
		// which turns a placed item, or a field's rows, by a degree instead of to the next stop.
		bool handleHotkey(sitka::Key key, bool freeform) {
			auto& timeSystem = ecsWorld->getSystem<ecs::TimeSystem>();
			switch (key) {
				case sitka::Key::Q: // turns the rows of the field being drawn, or the item being placed, counter-clockwise
					return m_drawingSystem->turnRows(-1, freeform) || m_placementSystem->handleTurnKey(-1, freeform);
				case sitka::Key::E: // and clockwise
					return m_drawingSystem->turnRows(1, freeform) || m_placementSystem->handleTurnKey(1, freeform);
				case sitka::Key::Backspace: // the last placed point, while drawing
					if (!m_drawingSystem->isActive()) {
						return false;
					}
					wallDoubleClick.forget();
					m_drawingSystem->removeLastPoint();
					return true;
				case sitka::Key::Enter: // finishes a wall chain; the foundation tool closes on its origin instead
					if (!m_drawingSystem->isActive()) {
						return false;
					}
					wallDoubleClick.forget();
					m_drawingSystem->finishChain();
					return true;
				case sitka::Key::R: // the rooms overlay, through the method the GameplayBar's Rooms button uses
					setRoomOverlayActive(!m_roomOverlay->isActive());
					return true;
				case sitka::Key::P: // the work table, which closes itself on the same key
					gameUI->showWorkPriorities();
					return true;
				case sitka::Key::N: // the nav debug overlay: navmesh wireframe and agent routes
					setNavOverlayActive(!m_navOverlay->isActive());
					return true;
				case sitka::Key::V: // the vision debug overlay: sight and the bodies that bound it
					setVisionOverlayActive(!m_visionOverlay->isActive());
					return true;
				case sitka::Key::G: // the water overlay: the shores
					setTerrainPolygonOverlayActive(!m_terrainPolygonOverlay->isActive());
					return true;
				case sitka::Key::T: // the per-colonist decision inspector
					gameUI->toggleTaskList();
					return true;
				case sitka::Key::Space:
					timeSystem.togglePause();
					return true;
				case sitka::Key::Num1:
					timeSystem.setSpeed(ecs::GameSpeed::Normal);
					return true;
				case sitka::Key::Num2:
					timeSystem.setSpeed(ecs::GameSpeed::Fast);
					return true;
				case sitka::Key::Num3:
					timeSystem.setSpeed(ecs::GameSpeed::VeryFast);
					return true;
				case sitka::Key::Home:
					zoomResetAsked = true;
					return true;
				default:
					return false;
			}
		}

		// A modal dialog covers the world: the keys and the wheel the ui leaves aren't the world's.
		bool modalDialogOpen() {
			for (const sitka::ComponentId id : ui().overlays()) {
				const sitka::Component* entry = ui().find(id);
				if (entry != nullptr && entry->getOverlayKind() == sitka::OverlayKind::Dialog) {
					return true;
				}
			}
			return false;
		}

		// Opens the pause menu, pausing the sim until it closes; a game already paused stays paused.
		void openPauseMenu() {
			if (gameUI->isPauseMenuVisible()) {
				return;
			}
			auto& timeSystem = ecsWorld->getSystem<ecs::TimeSystem>();
			m_resumeAfterPauseMenu = !timeSystem.isPaused();
			timeSystem.pause();
			gameUI->showPauseMenu();
		}

		void handleEscape() {
			if (rowHandle->isHeld()) {
				rowHandle->drop();
				return;
			}
			// The ui closes a dialog its focus is in; the dossier, opened from the world, has none, so it is closed here.
			sitka::Component* const overlay = topOverlay();
			switch (world_sim::escapeAction({
				.overlayOpen = overlay != nullptr,
				.orderToolActive = orderTool.active(),
				.drawingToolActive = m_drawingSystem->isActive(),
				.placementActive = m_placementSystem->isActive(),
				.taskListOpen = gameUI->isTaskListOpen(),
				.colonistControlled = m_controlledColonist != 0,
				.somethingSelected = m_selectionSystem->hasSelection(),
				.tasksPanelOpen = gameUI->isTasksPanelOpen(),
				.storagePanelOpen = gameUI->isStoragePanelOpen(),
			})) {
				case world_sim::EscapeAction::CloseOverlay:
					ui().dismissOverlay(overlay->self());
					break;
				case world_sim::EscapeAction::OrderTool:
					orderTool.escape();
					break;
				case world_sim::EscapeAction::DrawingTool:
					wallDoubleClick.forget();
					m_drawingSystem->cancel();
					break;
				case world_sim::EscapeAction::Placement:
					m_placementSystem->cancel();
					break;
				case world_sim::EscapeAction::CloseTaskList:
					gameUI->toggleTaskList();
					break;
				case world_sim::EscapeAction::ReleaseControl:
					releaseControlledColonist();
					break;
				case world_sim::EscapeAction::ClearSelection:
					m_selectionSystem->clearSelection();
					break;
				case world_sim::EscapeAction::CloseTasksPanel:
					gameUI->toggleTasksPanel();
					break;
				case world_sim::EscapeAction::CloseStoragePanel:
					gameUI->toggleStoragePanel();
					break;
				case world_sim::EscapeAction::OpenPauseMenu:
					openPauseMenu();
					break;
			}
		}

		/// Hands the controlled colonist back to his own decisions; his pending move order goes with it.
		void releaseControlledColonist() {
			heldOrders.release(*ecsWorld, m_controlledColonist);
			m_controlledColonist = 0;
			m_moveMarkerTtl = 0.0F;
		}

		/// What the player ordered in a pause. One in whom an episode began meanwhile is not his to drive after all.
		void giveHeldOrders() {
			for (const ecs::EntityID colonist : heldOrders.give(*ecsWorld)) {
				forgetControlOf(colonist);
				toastNeedsAMoment(colonist);
			}
		}

		// The topmost menu, dialog or panel; null when there is none.
		sitka::Component* topOverlay() {
			const std::vector<sitka::ComponentId> open = ui().overlays();
			for (auto it = open.rbegin(); it != open.rend(); ++it) {
				sitka::Component* entry = ui().find(*it);
				if (entry == nullptr || entry->getOverlayKind() == sitka::OverlayKind::Toast ||
					entry->getOverlayKind() == sitka::OverlayKind::Tooltip) {
					continue;
				}
				return entry;
			}
			return nullptr;
		}

		/// The simulation over the loaded ground, what it tells the player, and the crew's landing.
		void initializeECS() {
			std::random_device entropy;
			sessionSeed = (uint64_t{entropy()} << 32) | entropy();
			simulation = std::make_unique<world_sim::GameSimulation>(world_sim::GameSimulation::Args{
				.rules =
					{.colonists = colonistRules,
					 .actions = actionEntries,
					 .entries = entries,
					 .chains = chainEntries,
					 .rowConditions = rowConditions,
					 .clothingConditions = clothingConditions,
					 .outfitWeights = outfitWeights,
					 .fields = fieldConfig,
					 .needLevels = needLevels},
				.ground = ground->keeper(),
				.placement = *m_placementExecutor,
				.planet = m_planet,
				.clockStart = clockStart,
				.sessionSeed = sessionSeed,
				.notices = {
					.toast = [this](const std::string& title, const std::string& message, sitka::ToastSeverity severity) {
						gameUI->pushNotification(title, message, severity);
					},
					.nowhereToStand = [this](const std::string& defName) { toastNowhereToStand(defName); },
					// The sim has already released him, so the scene lets go of him too and tells the player as it does when
					// he would take one in an episode.
					.controlTaken = [this](ecs::EntityID colonist) {
						forgetControlOf(colonist);
						toastNeedsAMoment(colonist);
					},
					.colonist = [this](ecs::EntityID colonist, const std::string& message, assets::ToastLevel level) {
						toastColonist(colonist, message, level);
					},
					.destroying = [this](ecs::EntityID entity) { forgetControlOf(entity); },
				},
			});
			ecsWorld = &simulation->entities();
			entityRender = std::make_unique<worldview::DynamicEntityRenderSystem>();

			// Where the crew stands, cleared round them.
			const world::WorldPoint clearingCenter = simulation->land(landingSite->drop.place, m_party);
			LOG_INFO(Game, "Landing clearing at %s", ecs::pointText(clearingCenter).c_str());

			// Keep the camera (set from the spawn in GameLoadingScene) in sync with the clearing.
			m_camera->setCenter(clearingCenter);

			// The clearing center is also the region minimap's fixed window center;
			// hand it over with the landing coordinates once, here, where it is final.
			const worldgen::LatLon landingDegrees = worldgen::globe::latLonOf(landingSite->origin);
			gameUI->setMinimapContext(
				clearingCenter, landingDegrees.latDeg, landingDegrees.lonDeg, kPixelsPerMeter
			);
		}

		/// Records where the simulation's update left every mover.
		void recordMovers(double secondsOfPlay) {
			const auto start = std::chrono::steady_clock::now();
			drawnMovers.record(*ecsWorld, secondsOfPlay);
			recordMoversMs += ecs::millisecondsSince(start);
		}

		/// Makes this frame's records of the entities.
		void collectEntities(float realSeconds, int viewportWidth, int viewportHeight) {
			const auto start = std::chrono::steady_clock::now();
			drawnMovers.showAt(pictureTime.advance({
				.realSeconds = static_cast<double>(realSeconds),
				.timesNormal = ecs::timesNormal(ecsWorld->getSystem<ecs::TimeSystem>().speed()),
				.played = drawnMovers.latest() + ticks->owed(),
				.latest = drawnMovers.latest(),
			}));

			// The entities are drawn from the camera's chunk, so their floats are small where it looks.
			entityRender->setOrigin(m_camera->currentChunk(), m_camera->ground());
			entityRender->setScreenDensity(m_camera->zoom() * kPixelsPerMeter);
			const assets::RenderFrame	frame(*m_camera, viewportWidth, viewportHeight, kPixelsPerMeter);
			const assets::VisibleBounds shown = frame.visible(0.0F);
			entityRender->setVisibleGround({shown.minX, shown.minY}, {shown.maxX, shown.maxY});
			entityRender->collect(*ecsWorld, drawnMovers);

			const double milliseconds = recordMoversMs + ecs::millisecondsSince(start);
			collectMs = static_cast<float>(milliseconds);
			++collectCost.updates;
			collectCost.updateMilliseconds += milliseconds;
			collectCost.longestUpdateMilliseconds = std::max(collectCost.longestUpdateMilliseconds, milliseconds);
		}

		void forgetControlOf(ecs::EntityID colonist) {
			if (colonist == m_controlledColonist) {
				m_controlledColonist = 0;
				m_moveMarkerTtl = 0.0F;
			}
		}

		/// Hands over the chunks placed since the last frame and queues placement jobs for newly generated ones,
		/// cancelling those of chunks that unloaded and dropping their placement data.
		void processNewChunks() {
			m_asyncProcessor->update();
		}

		/// The loaded ground as herd placement asks about it: a point of a chunk not loaded is no biome and no footing.
		ecs::HerdGround herdGround() const {
			const auto answersAt = [this](world::WorldPoint point) {
				return ground->keeper().groundAt(point.place(), world::globe::GroundScope::All);
			};
			return ecs::HerdGround{
				.biomeAt =
					[answersAt](world::WorldPoint point) {
						const auto made = answersAt(point);
						return made != nullptr ? made->answers.biomeAt(point.place()).value_or(world::Biome::Count) : world::Biome::Count;
					},
				.standable =
					[answersAt](world::WorldPoint point) {
						const auto made = answersAt(point);
						return made != nullptr && !made->answers.isInsideWater(point.place());
					},
			};
		}

		/// Puts down the herds of every chunk placed since the last call, once a session (ecs::HerdChunks).
		void placeHerds() {
			const auto& navigation = ecsWorld->getSystem<ecs::NavigationSystem>();
			for (const world::ChunkCoordinate& coord : herdChunks.fresh(herdChanges->take())) {
				if (ground->keeper().ground(coord, world::globe::GroundScope::All) == nullptr) {
					continue;
				}
				herdChunks.record(coord);
				const std::vector<ecs::HerdAnimal> animals = ecs::herdsInChunk(entries, coord, ground->worldSeed(), herdGround());
				for (const ecs::HerdAnimal& animal : animals) {
					// On meshed ground the animal stands on the nearest walkable point (not inside a trunk); off it, only
					// the water check holds until its ground is meshed.
					std::optional<world::WorldPoint> footing = animal.point;
					if (navigation.inSimArea(animal.point)) {
						footing = navigation.nearestPathablePoint(animal.point);
					}
					if (footing) {
						wildAnimals.spawn(*ecsWorld, animal.key, animal.creature, *footing);
					}
				}
				if (!animals.empty()) {
					LOG_DEBUG(Game, "Herds: %zu animal(s) in chunk %s", animals.size(), world::chunkText(coord).c_str());
				}
			}
		}

		/// Handle furniture placement request from info panel.
		/// Enters placement mode to relocate the selected packaged furniture.
		void handlePlaceFurniture() {
			// Get currently selected furniture from selection system
			const auto& sel = m_selectionSystem->current();
			auto*		furnitureSel = std::get_if<world_sim::FurnitureSelection>(&sel);
			if (furnitureSel == nullptr || !furnitureSel->isPackaged) {
				LOG_WARNING(Game, "Cannot place furniture: no packaged furniture selected");
				return;
			}

			// Begin relocation via PlacementSystem
			orderTool.leave();
			m_placementSystem->beginRelocation(furnitureSel->entityId, furnitureSel->defName);
		}

		/// Cancel on a crate waiting to be installed: it stays a crate, and stays selected.
		void handleCancelInstall() {
			const auto* furnitureSel = std::get_if<world_sim::FurnitureSelection>(&m_selectionSystem->current());
			if (furnitureSel == nullptr) {
				LOG_WARNING(Game, "Cannot cancel an install: no furniture selected");
				return;
			}
			m_placementSystem->cancelInstall(furnitureSel->entityId);
		}

		/// Re-package an INSTALLED item (a storage container or a station, say) so it can be moved, then drive the
		/// existing relocation flow. Re-adds Packaged (targetPosition nullopt = awaiting the player's spot pick) and
		/// immediately enters placement mode. What a storage container holds rides along untouched, and so do a station's
		/// orders, materials, and saved work. Once the player picks the spot, the placing work carries and installs it.
		void handleMoveFurniture() {
			// One already packaged uses the Place flow.
			const std::optional<world_sim::MovableItem> item = world_sim::movableItem(*ecsWorld, m_selectionSystem->current());
			if (!item.has_value()) {
				LOG_WARNING(Game, "Cannot move item: nothing that can be moved is selected");
				return;
			}

			// Re-package in place: nullopt target = awaiting the player's spot pick. Inventory stays put.
			ecs::package(*ecsWorld, item->entityId, ecs::Packaged{std::nullopt, false});

			// Reuse the exact relocation pipeline a packaged item's [Place] button uses.
			orderTool.leave();
			m_placementSystem->beginRelocation(item->entityId, item->defName);
			LOG_INFO(
				Game,
				"Re-packaged installed item '%s' (entity %u) for move - awaiting placement",
				item->defName.c_str(),
				static_cast<uint32_t>(item->entityId)
			);
		}

		/// Tells the player an item has nowhere to stand: once as it becomes blocked, and at an order it refuses.
		void toastNowhereToStand(const std::string& defName) {
			const std::string label = assets::AssetRegistry::Get().labelOf(defName);
			gameUI->pushNotification(
				label + " blocked", "Nowhere to stand.", sitka::ToastSeverity::Warning
			);
		}

		/// Tells the player a colonist in an episode is not his to drive: when he would take one, and when an episode takes
		/// the one he drives.
		void toastNeedsAMoment(ecs::EntityID colonist) {
			const auto* person = ecsWorld->getComponent<ecs::Colonist>(colonist);
			gameUI->pushNotification(
				person != nullptr && !person->name.empty() ? person->name : "A colonist", assets::MoodConfig::Get().episodes().refusalText,
				sitka::ToastSeverity::Info
			);
		}

		/// Tells the player of a colonist under his name at mood's toast level; pressing it selects him and moves the camera
		/// to him (mood.md, Toasts and alerts).
		void toastColonist(ecs::EntityID colonist, const std::string& message, assets::ToastLevel level) {
			if (level == assets::ToastLevel::None) {
				return;
			}
			const auto* person = ecsWorld->getComponent<ecs::Colonist>(colonist);
			gameUI->pushNotification(
				person != nullptr && !person->name.empty() ? person->name : "A colonist",
				message,
				level == assets::ToastLevel::Crit ? sitka::ToastSeverity::Critical : sitka::ToastSeverity::Warning,
				kColonistToastSeconds,
				[this, colonist] { goToColonist(colonist); }
			);
		}

		/// Selects a colonist and moves the camera to him, if he is still there.
		void goToColonist(ecs::EntityID colonist) {
			if (!ecsWorld->isAlive(colonist)) {
				return;
			}
			m_selectionSystem->selectColonist(colonist);
			centerOn(colonist);
		}

		/// Moves the camera to where a colonist is drawn.
		void centerOn(ecs::EntityID colonist) {
			if (const std::optional<worldview::DrawnMover> shown = drawnMovers.shown(colonist)) {
				m_camera->setCenter(shown->place);
			}
		}

		/// Handle recipe queue request from crafting station UI.
		/// Adds a crafting job to the selected station's WorkQueue.
		void handleQueueRecipe(const std::string& recipeDefName, uint32_t quantity, uint32_t onlyMaterial) {
			// Get currently selected station from selection system
			const auto& sel = m_selectionSystem->current();
			auto*		stationSel = std::get_if<world_sim::CraftingStationSelection>(&sel);
			if (stationSel == nullptr) {
				LOG_WARNING(Game, "Cannot queue recipe: no station selected");
				return;
			}

			if (!ecs::isWorkingStation(*ecsWorld, stationSel->entityId)) {
				LOG_WARNING(Game, "Cannot queue recipe: '%s' is not an installed station", stationSel->defName.c_str());
				return;
			}
			auto* workQueue = ecsWorld->getComponent<ecs::WorkQueue>(stationSel->entityId);

			// A station with nowhere to stand takes no new order; the ones it has wait (rotatable-placed-items 12).
			if (ecs::nowhereToStand(*ecsWorld, stationSel->entityId)) {
				toastNowhereToStand(stationSel->defName);
				return;
			}

			// Add the job with specified quantity
			workQueue->addJob(recipeDefName, quantity, onlyMaterial);
			LOG_INFO(Game, "Queued recipe '%s' x%u at station '%s'", recipeDefName.c_str(), quantity, stationSel->defName.c_str());
		}

		/// Handle cancel job request from crafting dialog.
		/// Removes a job from the crafting dialog's station WorkQueue.
		void handleCancelJob(const std::string& recipeDefName, uint32_t onlyMaterial) {
			// The crafting dialog tracks which station it's open for
			if (!gameUI->isCraftingDialogVisible()) {
				LOG_WARNING(Game, "Cannot cancel job: crafting dialog not open");
				return;
			}

			// Get currently selected station from selection system (should match dialog)
			const auto& sel = m_selectionSystem->current();
			auto*		stationSel = std::get_if<world_sim::CraftingStationSelection>(&sel);
			if (stationSel == nullptr) {
				LOG_WARNING(Game, "Cannot cancel job: no station selected");
				return;
			}

			// Get the station's WorkQueue
			auto* workQueue = ecsWorld->getComponent<ecs::WorkQueue>(stationSel->entityId);
			if (workQueue == nullptr) {
				LOG_WARNING(Game, "Cannot cancel job: station has no WorkQueue");
				return;
			}

			// Remove the job
			workQueue->removeJob(recipeDefName, onlyMaterial);
			LOG_INFO(Game, "Canceled job '%s' at station '%s'", recipeDefName.c_str(), stationSel->defName.c_str());
		}

		/// A removal a demolition order or Cancel dropped: its order entity goes to the deferred destroy.
		void despawnCancelledRemoval(ecs::EntityID order) {
			if (order != ecs::kInvalidEntity) {
				simulation->removeLater(order);
			}
		}

		[[nodiscard]] fields::FieldId selectedField() const {
			const auto* selected = std::get_if<world_sim::FieldSelection>(&m_selectionSystem->current());
			return selected != nullptr ? selected->id : fields::kInvalidField;
		}

		[[nodiscard]] bool worldToolActive() const {
			return m_drawingSystem->isActive() || m_placementSystem->isActive() || orderTool.active();
		}

		[[nodiscard]] world_sim::FieldRowHandle::View rowHandleView() const {
			int logicalW = 0;
			int logicalH = 0;
			cedar::Primitives::getLogicalViewport(logicalW, logicalH);
			return {.camera = *m_camera, .viewportWidth = logicalW, .viewportHeight = logicalH, .pixelsPerMeter = kPixelsPerMeter};
		}

		void setFieldRows(const world_sim::FieldRowTurn& turned) {
			if (const std::string refusal = simulation->fields().setRows(turned.field, turned.rowMillidegrees); !refusal.empty()) {
				LOG_WARNING(Game, "Cannot turn the rows of field #%llu: %s", static_cast<unsigned long long>(turned.field), refusal.c_str());
			}
		}

		void handleCropChosen(fields::FieldId field, std::uint32_t crop) {
			if (const std::string refusal = simulation->fields().setCrop(field, crop); !refusal.empty()) {
				LOG_WARNING(Game, "Cannot pick the crop of field #%llu: %s", static_cast<unsigned long long>(field), refusal.c_str());
			}
		}

		void handleRenameField(fields::FieldId field, const std::string& name) {
			if (const std::string refusal = simulation->fields().rename(field, name); !refusal.empty()) {
				LOG_WARNING(Game, "Cannot rename field #%llu: %s", static_cast<unsigned long long>(field), refusal.c_str());
			}
		}

		void handleRemoveField(fields::FieldId id) {
			const fields::Field* field = simulation->fields().get(id);
			if (field == nullptr) {
				return;
			}
			const std::string name = field->name;
			// Its entity goes at once, so nothing may still have it selected.
			m_selectionSystem->clearSelection();
			if (const std::string refusal = fields::removeField(*ecsWorld, simulation->fields(), id); !refusal.empty()) {
				LOG_WARNING(Game, "Cannot remove field #%llu: %s", static_cast<unsigned long long>(id), refusal.c_str());
				return;
			}
			gameUI->pushNotification("Field removed", name, sitka::ToastSeverity::Info);
		}

		/// Handle Modify from a foundation's info panel: switch world input to the Modify
		/// tool on the selected foundation. The selection stays, so the panel keeps showing
		/// the foundation while its outline changes, and Esc leaves the tool back to it.
		void handleModifyFoundation() {
			const auto* foundationSel = std::get_if<world_sim::FoundationSelection>(&m_selectionSystem->current());
			if (foundationSel == nullptr) {
				LOG_WARNING(Game, "Cannot modify: no foundation selected");
				return;
			}
			m_placementSystem->cancel();
			orderTool.leave();
			m_drawingSystem->activateModifyTool(foundationSel->id);
		}

		/// Set the rooms-overlay active state and reflect it on the GameplayBar toggle
		/// button. The single entry point for the R hotkey and the button, so the two
		/// can never drift out of sync.
		void setRoomOverlayActive(bool active) {
			orderTool.leave();
			m_roomOverlay->setActive(active);
			if (gameUI) {
				gameUI->setRoomsOverlayActive(active);
			}
			LOG_INFO(Game, "Rooms overlay %s", active ? "ON" : "OFF");
		}

		/// Sets how walls are drawn (walls-with-height 10.1) and names it on the GameplayBar's button. The wall views
		/// read it at the next frame's sync; nothing else reads it.
		void setWallLook(worldview::WallLook look) {
			m_wallLook = look;
			if (gameUI) {
				gameUI->setWallLook(look);
			}
			LOG_INFO(Game, "Wall view: %s", worldview::wallViewName(look));
		}

		/// The GameplayBar's wall view button: on to the next view, and from the last back to the first.
		void stepWallLook() {
			setWallLook(worldview::nextWallLook(m_wallLook));
		}

		/// Set the nav debug overlay active state. Plain hotkey toggle (N); no
		/// GameplayBar button mirror.
		void setNavOverlayActive(bool active) {
			m_navOverlay->setActive(active);
			LOG_INFO(Game, "Nav overlay %s", active ? "ON" : "OFF");
		}

		/// Set the vision debug overlay active state. Plain hotkey toggle (V).
		void setVisionOverlayActive(bool active) {
			m_visionOverlay->setActive(active);
			LOG_INFO(Game, "Vision overlay %s", active ? "ON" : "OFF");
		}

		/// Set the terrain polygon debug overlay active state. Plain hotkey toggle (G).
		void setTerrainPolygonOverlayActive(bool active) {
			m_terrainPolygonOverlay->setActive(active);
			LOG_INFO(Game, "Terrain polygon overlay %s", active ? "ON" : "OFF");
		}

		/// Whether the panel's order on the structure `record` holds cancels it (world_sim::orderDownCancels), read
		/// before the order is given; false for a record that is gone.
		template <typename Record> [[nodiscard]] bool orderCancels(const Record* record) const {
			return record != nullptr && ecsWorld != nullptr && world_sim::orderDownCancels(*ecsWorld, record->entity);
		}

		/// Handle Demolish foundation, or Cancel on a blueprint, from a foundation's info panel
		/// (DrawingSystem::demolishFoundation): a colonist tears it down over time, and the deconstructed-completion
		/// callback removes the topology; a blueprint no work has gone into goes at once.
		void handleDemolishFoundation() {
			const auto* foundationSel = std::get_if<world_sim::FoundationSelection>(&m_selectionSystem->current());
			if (foundationSel == nullptr) {
				LOG_WARNING(Game, "Cannot demolish: no foundation selected");
				return;
			}
			const bool cancels = orderCancels(m_drawingSystem->world().get(foundationSel->id));
			const world_sim::DrawingSystem::DemolitionOrder order = m_drawingSystem->demolishFoundation(foundationSel->id);
			despawnCancelledRemoval(order.cancelledRemovalOrder);
			if (order.wallsStand) {
				// The panel hides this button while walls stand and offers Demolish building instead.
				gameUI->pushNotification("Walls still stand", "Use Demolish building", sitka::ToastSeverity::Warning);
				return;
			}
			if (!order.given) {
				LOG_WARNING(Game, "Cannot demolish foundation #%llu", static_cast<unsigned long long>(foundationSel->id));
				m_selectionSystem->clearSelection();
				return;
			}
			LOG_INFO(Game, "Marked foundation #%llu for demolition", static_cast<unsigned long long>(foundationSel->id));
			gameUI->pushNotification(cancels ? "Blueprint cancelled" : "Marked for demolition", "Foundation", sitka::ToastSeverity::Info);
			m_selectionSystem->clearSelection();
		}

		/// Handle Demolish building (the cascade) from a built foundation's panel (DrawingSystem::demolishBuilding).
		/// ConstructionSystem's cascade gate orders the teardown (openings, then walls, then the foundation); the
		/// deconstructed-completion callback owns the topology removal.
		void handleDemolishBuilding() {
			const auto* foundationSel = std::get_if<world_sim::FoundationSelection>(&m_selectionSystem->current());
			if (foundationSel == nullptr) {
				LOG_WARNING(Game, "Cannot demolish building: no foundation selected");
				return;
			}
			const bool cancels = orderCancels(m_drawingSystem->world().get(foundationSel->id));
			const world_sim::DrawingSystem::DemolitionOrder order = m_drawingSystem->demolishBuilding(foundationSel->id);
			despawnCancelledRemoval(order.cancelledRemovalOrder);
			if (!order.given) {
				LOG_WARNING(
					Game, "Cannot demolish building: foundation #%llu not found", static_cast<unsigned long long>(foundationSel->id)
				);
				m_selectionSystem->clearSelection();
				return;
			}
			LOG_INFO(
				Game,
				"Marked building for demolition: foundation #%llu, %zu wall(s), %zu opening(s)",
				static_cast<unsigned long long>(foundationSel->id),
				order.walls,
				order.openings
			);
			gameUI->pushNotification(
				cancels ? "Blueprints cancelled" : "Building marked for demolition", "Foundation, walls, and openings", sitka::ToastSeverity::Info
			);
			m_selectionSystem->clearSelection();
		}

		/// Handle Demolish from a wall segment's info panel (DrawingSystem::demolishWall). The segment, not the
		/// chain, is the demolition unit (design D6): a multi-segment wall keeps its other segments.
		void handleDemolishWallSegment() {
			const auto* wallSel = std::get_if<world_sim::WallSegmentSelection>(&m_selectionSystem->current());
			if (wallSel == nullptr) {
				LOG_WARNING(Game, "Cannot demolish: no wall segment selected");
				return;
			}
			const bool cancels = orderCancels(m_drawingSystem->world().getSegment(wallSel->id));
			if (!m_drawingSystem->demolishWall(wallSel->id).given) {
				LOG_WARNING(Game, "Cannot demolish wall segment #%llu", static_cast<unsigned long long>(wallSel->id));
				m_selectionSystem->clearSelection();
				return;
			}
			LOG_INFO(Game, "Marked wall segment #%llu for demolition", static_cast<unsigned long long>(wallSel->id));
			gameUI->pushNotification(cancels ? "Blueprint cancelled" : "Marked for demolition", "Wall segment", sitka::ToastSeverity::Info);
			m_selectionSystem->clearSelection();
		}

		/// Handle Demolish from an opening's info panel (DrawingSystem::demolishOpening). The opening is its own
		/// demolition unit, independent of the wall it sits on.
		void handleDemolishOpening() {
			const auto* openingSel = std::get_if<world_sim::OpeningSelection>(&m_selectionSystem->current());
			if (openingSel == nullptr) {
				LOG_WARNING(Game, "Cannot demolish: no opening selected");
				return;
			}
			const bool cancels = orderCancels(m_drawingSystem->world().getOpening(openingSel->id));
			if (!m_drawingSystem->demolishOpening(openingSel->id).given) {
				LOG_WARNING(Game, "Cannot demolish opening #%llu", static_cast<unsigned long long>(openingSel->id));
				m_selectionSystem->clearSelection();
				return;
			}
			LOG_INFO(Game, "Marked opening #%llu for demolition", static_cast<unsigned long long>(openingSel->id));
			gameUI->pushNotification(cancels ? "Blueprint cancelled" : "Marked for demolition", "Opening", sitka::ToastSeverity::Info);
			m_selectionSystem->clearSelection();
		}

		/// Handle Cancel from a floor removal's panel (DrawingSystem::cancelRemovalForPlayer). Nothing is selected
		/// after it, so a second click of a double-click lands on no panel: the foundation's Demolish building sits
		/// where Cancel was.
		void handleCancelRemoval() {
			const auto* removalSel = std::get_if<world_sim::FloorRemovalSelection>(&m_selectionSystem->current());
			if (removalSel == nullptr) {
				LOG_WARNING(Game, "Cannot cancel: no floor removal selected");
				return;
			}
			const ecs::EntityID order = m_drawingSystem->cancelRemovalForPlayer(removalSel->id);
			if (order == ecs::kInvalidEntity) {
				return;
			}
			despawnCancelledRemoval(order);
			gameUI->pushNotification("Removal cancelled", "The floor stays", sitka::ToastSeverity::Info);
			m_selectionSystem->clearSelection();
		}

		/// Handle Deconstruct, Remove, or the order's Cancel from a placed item's panel (GameSimulation::takeApart). An item
		/// that waits for a colonist stays selected, so its Cancel is at hand.
		void handleTakeApart(bool takesBack) {
			const ecs::EntityID item = world_sim::placedItem(*ecsWorld, m_selectionSystem->current());
			const auto*			appearance = ecsWorld->getComponent<ecs::Appearance>(item);
			if (appearance == nullptr) {
				LOG_WARNING(Game, "Cannot take apart: no placed item selected");
				return;
			}
			const std::string defName = appearance->defName;
			const std::string label = assets::AssetRegistry::Get().labelOf(defName);
			if (takesBack) {
				if (simulation->cancelTakeApart(item)) {
					gameUI->pushNotification("Order cancelled", label, sitka::ToastSeverity::Info);
				}
				return;
			}
			if (!ecs::canBeTakenApart(*ecsWorld, item) || ecs::isOrderedApart(*ecsWorld, item)) {
				LOG_WARNING(Game, "Cannot take '%s' apart", defName.c_str());
				return;
			}
			m_placementSystem->cancelInstall(item); // and the ghost picking a spot for it
			if (ecs::isMadeOfNothing(defName)) {
				m_selectionSystem->clearSelection();
				simulation->takeApart(item);
				gameUI->pushNotification("Removed", label, sitka::ToastSeverity::Info);
				return;
			}
			simulation->takeApart(item);
			gameUI->pushNotification("Marked to be taken apart", label, sitka::ToastSeverity::Info);
		}

		/// The spawned harvestables the marks are read against (MarkSystem::spawnedHarvestables), brought up to date.
		[[nodiscard]] const ecs::SpawnedHarvestables& spawnedHarvestables() const {
			return ecsWorld->getSystem<ecs::MarkSystem>().spawnedHarvestables();
		}

		/// The Orders menu's pick: the tool of the mark kind `kind`, or Cancel's for "". It takes world input from the
		/// drawing tool and placement.
		void pickOrderTool(const std::string& kind) {
			const assets::EntryHandle<assets::MarkEntry> handle = entries.findMark(kind);
			if (!kind.empty() && !handle.valid()) {
				return;
			}
			if (m_drawingSystem) {
				wallDoubleClick.forget();
				m_drawingSystem->deactivate();
			}
			m_placementSystem->cancel();
			orderTool.pick({.kind = handle});
		}

		/// How the tool on takes the pointer: the order tool's gesture, else the drawing tool's way.
		[[nodiscard]] std::optional<world_sim::ToolPointer> activeToolPointer() const {
			if (orderTool.active()) {
				return world_sim::ToolPointer::Gesture;
			}
			return world_sim::toolPointer(m_drawingSystem->activeTool());
		}

		/// What the order tools and the selection panel's order button find things in: what the player has seen, the
		/// creatures he sees now, and the hunted ones by their held badges.
		[[nodiscard]] world_sim::OrderWorld orderWorld() const {
			return {
				.placement = *m_placementExecutor,
				.spawned = spawnedHarvestables(),
				.world = *ecsWorld,
				.movers = drawnMovers,
				.entries = entries,
				.registry = assets::AssetRegistry::Get(),
				.marks = ecsWorld->getSystem<ecs::MarkSystem>().registry(),
				.sight = world_sim::PlayerSight::of(*ecsWorld),
				.sightings = &huntSightings,
			};
		}

		/// The hunted creatures out of sight whose held badge is under `at` (logical px), nearest first.
		[[nodiscard]] std::vector<ecs::AnimalKey> heldBadgesUnder(glm::vec2 at, int logicalWidth, int logicalHeight) {
			return huntSightings.heldBadgesUnder(
				at,
				{.camera = *m_camera, .viewportW = logicalWidth, .viewportH = logicalHeight, .pixelsPerMeter = kPixelsPerMeter, .uiScale = ui().getScale()},
				*ecsWorld, drawnMovers, world_sim::PlayerSight::of(*ecsWorld)
			);
		}

		/// The rectangle dragged from `press` to `pointer`, level on the screen.
		[[nodiscard]] world_sim::OrderBox orderBox(world::WorldPoint press, world::WorldPoint pointer) const {
			return world_sim::OrderBox::between(world::Frame::at(m_camera->center()), press, pointer);
		}

		/// The order tool's drag under way, drawn: what its release would do, worked out again only when what it is
		/// worked out from changes (OrderPreviewKey); the rectangle follows the camera every frame.
		void updateOrderPreview(glm::vec2 pointer, bool ctrl) {
			const std::optional<world_sim::OrderToolPick> tool = orderTool.current();
			if (!tool.has_value()) {
				orderPreview.reset();
				orderPreviewKey.reset();
				return;
			}
			if (!orderPreview.has_value() || orderPreview->tool != *tool) {
				orderPreview = world_sim::OrderPreview{.tool = *tool};
			}
			// The click distance is the drag threshold too, as the Rectangle drawing tool's: a press that moves less is the
			// same click a double-click would count, so the two never disagree on what a click is.
			const std::optional<world::WorldPoint> anchor =
				orderTool.dragAnchor(pointer, assets::ConstructionRegistry::Get().snapping().doubleClickDistancePx);
			if (!anchor.has_value()) {
				orderPreview->plan = nullptr;
				orderPreview->rectangle.reset();
				orderPreviewKey.reset();
				orderPreviewPlaced.clear();
				orderPreviewCreatures.clear();
				return;
			}
			int logicalW = 0;
			int logicalH = 0;
			cedar::Primitives::getLogicalViewport(logicalW, logicalH);
			const world::WorldPoint pointerWorld = m_camera->screenToWorld(pointer.x, pointer.y, logicalW, logicalH, kPixelsPerMeter);
			const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(*ecsWorld);
			const cedar::Vec2		pressScreen = m_camera->worldToScreen(*anchor, logicalW, logicalH, kPixelsPerMeter);
			orderPreview->rectangle = std::pair(glm::vec2(pressScreen.x, pressScreen.y), pointer);
			orderPreview->pointer = pointer;
			const world_sim::OrderPreviewKey key{
				.tool = *tool,
				.press = *anchor,
				.pointer = pointerWorld,
				.ctrl = ctrl,
				.marksVersion = ecsWorld->getSystem<ecs::MarkSystem>().registry().version(),
				.placementRevision = m_placementExecutor->indexRevision(),
				.spawnedVersion = spawnedHarvestables().version(),
				.seenEpoch = visibility != nullptr ? visibility->epoch() : 0,
			};
			const world_sim::OrderWorld from = orderWorld();
			const world_sim::OrderBox	box = orderBox(*anchor, pointerWorld);
			const bool					moved = orderPreviewKey != key;
			if (moved) {
				orderPreviewKey = key;
				orderPreviewPlaced = world_sim::placedOrderThings(from, box);
			}
			// Creatures walk about on their own, so the box is looked through for them every frame, and the plan worked out
			// again when the ones in it, or their marks, change.
			std::vector<world_sim::OrderThing> creatures = world_sim::creatureOrderThings(from, box);
			const auto sameCreatures = [&] {
				return std::ranges::equal(creatures, orderPreviewCreatures, [](const world_sim::OrderThing& one, const world_sim::OrderThing& other) {
					return one.target == other.target && one.mark == other.mark;
				});
			};
			if (moved || !sameCreatures()) {
				orderPreviewCreatures = std::move(creatures);
				std::vector<world_sim::OrderThing> inside = orderPreviewPlaced;
				inside.insert(inside.end(), orderPreviewCreatures.begin(), orderPreviewCreatures.end());
				++orderPreview->planRevision;
				orderPlan = world_sim::planDrag(*tool, ctrl, inside);
				orderPreview->label = world_sim::orderCountLabel(*tool, orderPlan, entries);
			}
			orderPreview->plan = &orderPlan;
		}

		/// The order tool's release at `at`: a drag changes what the rectangle holds on the world, a click the thing
		/// under it.
		void releaseOrder(glm::vec2 at, bool ctrl, int logicalWidth, int logicalHeight) {
			const std::optional<world_sim::OrderRelease> released =
				orderTool.release(at, assets::ConstructionRegistry::Get().snapping().doubleClickDistancePx);
			if (!released) {
				return; // its press landed on the interface
			}
			const world::WorldPoint		point = m_camera->screenToWorld(at.x, at.y, logicalWidth, logicalHeight, kPixelsPerMeter);
			const world_sim::OrderWorld from = orderWorld();
			world_sim::OrderPlan		plan;
			if (released->end == world_sim::GestureEnd::Drag) {
				plan = world_sim::planDrag(*orderTool.current(), ctrl, world_sim::orderThingsIn(from, orderBox(released->press, point)));
			} else {
				plan = world_sim::planClick(
					*orderTool.current(), ctrl,
					world_sim::orderThingsUnder(
						from, m_selectionSystem->animalsUnder(point), heldBadgesUnder(at, logicalWidth, logicalHeight),
						m_selectionSystem->thingsUnder(point, spawnedHarvestables())
					)
				);
			}
			world_sim::applyOrder(
				*ecsWorld, ecsWorld->getSystem<ecs::MarkSystem>().registry(), plan,
				ecsWorld->getSystem<ecs::TimeSystem>().simulationSeconds()
			);
		}

		std::unique_ptr<world_sim::WorldGround>		 ground;
		std::unique_ptr<world::WorldCamera>			 m_camera;
		// The mood episode markers, which keep when each burst was first drawn so its flash lasts in real time.
		world_sim::EpisodeMarkers episodeMarkers;
		// The mark badges, which keep each marked thing's top, and where the player last saw each hunted creature.
		world_sim::MarkMarkers	  markMarkers;
		world_sim::HuntSightings huntSightings;
		// The boxes the episode markers and the mark badges read a figure's or a marked thing's top from.
		worldview::TemplateBoundsCache spriteBoxes;
		// The pointer while it is over the world, for the hovered mark badge.
		std::optional<glm::vec2> markPointer;
		// The order tool on, if any, and the plan and drawing of its drag this frame.
		world_sim::OrderTool					 orderTool;
		world_sim::OrderPlan					 orderPlan;
		std::optional<world_sim::OrderPreview>	 orderPreview;
		std::optional<world_sim::OrderPreviewKey> orderPreviewKey;
		// The drag's placed things, found again only when its key changes, and its creatures as last found.
		std::vector<world_sim::OrderThing> orderPreviewPlaced;
		std::vector<world_sim::OrderThing> orderPreviewCreatures;

		// Direct player control of a colonist. m_controlledColonist is the entity currently driven
		// by the player (0 = none); it is always the selected colonist (control is released when the
		// selection changes away from it). The move marker is a short-lived gold ring at the last
		// right-click walk target, fading via its TTL (seconds).
		ecs::EntityID m_controlledColonist = 0;
		world::WorldPoint m_moveMarkerWorld;
		float		  m_moveMarkerTtl = 0.0F;
		world_sim::MoveOrder moveOrder;
		world_sim::HeldOrders heldOrders{moveOrder};
		// Planet forwarded from GameWorldState for the /api/state?what=landing readback.
		std::shared_ptr<const worldgen::GeneratedWorld> m_planet;
		std::optional<worldgen::globe::Landing>							landingSite;
		// The dev coordinates' anchor, set to the landing's origin for the session.
		std::optional<world_sim::DevLanding>	devLanding;
		// Where planet time 0 is in the orbit, from the landing; the TimeSystem's clock starts there.
		worldgen::ClockStart clockStart;
		// Crew assembled in PartySelect, forwarded through GameWorldState.
		// Empty -> single default colonist.
		std::vector<world_sim::PartyMember>				   m_party;
		// The thought types ThoughtSystem creates from, and the vocabulary their conditions are written in.
		// Declared before the simulation, so the systems that read them are destroyed first.
		ecs::ColonistRules								   colonistRules;
		// The action entries ActionSystem's factories and AIDecisionSystem's hands rule read. Declared before
		// the simulation, like the rules.
		ecs::ActionEntries									actionEntries;
		// The behavior library, its chains resolved for the runner, and its rows' conditions compiled against the rules'
		// vocabulary. Declared before the simulation, which holds handles into them.
		assets::EntryLibrary								entries;
		ecs::ChainEntries									chainEntries;
		conditions::RowConditions							rowConditions;
		// What can trigger an outfit; the world's ColonyOutfits holds on to it.
		outfits::ClothingConditions							clothingConditions;
		outfits::OutfitWeights								outfitWeights;
		fields::FieldConfig									fieldConfig;
		// The human's need levels, drains, and mood costs, which each spawned colonist's needs are built from.
		ecs::NeedLevels										needLevels;
		// The wild creatures, which placeHerds and the dev spawn verb spawn.
		ecs::WildAnimals									wildAnimals;
		// The chunks whose herds were placed this session, and the chunk changes placeHerds reads them from.
		ecs::HerdChunks										herdChunks;
		std::shared_ptr<world::globe::GroundChanges>				herdChanges;
		std::unique_ptr<worldview::EntityRenderer>		   m_entityRenderer;
		// How built walls are drawn; short walls when a game starts, never saved (walls-with-height 10.1).
		worldview::WallLook								   m_wallLook = worldview::WallLook::ShortWalls;
		std::unique_ptr<worldview::VisibilityCoverRenderer> m_visibilityCover;
		worldview::NightShade								nightShade;
		worldview::Buildings								buildings; // the camera reads them
		// The rooms' areas as triangles, for the rooms overlay and the enclosed shade.
		worldview::RoomFillCache							roomFills;
		worldview::RoomShadeRenderer						roomShade;
		float												frameSeconds = 0.0F; // the last update's, for the cover's stop
		std::unique_ptr<assets::PlacementExecutor>		   m_placementExecutor;
		std::unique_ptr<world_sim::GameUI>				   gameUI;

		std::unique_ptr<world_sim::GameSimulation> simulation;
		std::optional<world_sim::FieldRowHandle>   rowHandle; // reads the simulation's fields
		std::uint64_t							   sessionSeed = 0; // the simulation's generators start from it
		std::unique_ptr<world_sim::OrderRecorder>  recorder;		// with --record-orders
		std::optional<world_sim::GameTicks>		   ticks;			// updates the simulation
		// The simulation's world of all dynamic entities.
		ecs::World* ecsWorld = nullptr;
		// Where the movers are drawn, and the frame's records of them and of every other entity.
		worldview::DrawnMovers									drawnMovers;
		worldview::PictureTime									pictureTime; // what drawnMovers shows
		std::unique_ptr<worldview::DynamicEntityRenderSystem> entityRender;

		// Async chunk processor (shared implementation with GameLoadingScene)
		std::unique_ptr<assets::AsyncChunkProcessor> m_asyncProcessor;

		// Starts the background build of the selection silhouettes, the loaded world's placed templates first, once the
		// world is loaded and drawing, so the builds never compete with the load (AssetRegistry::prewarmSilhouettes).
		void requestSilhouettes() {
			const auto			  start = Clock::now();
			std::vector<uint32_t> placed;
			for (const world::ChunkCoordinate& coord : ground->keeper().names(world::globe::GroundScope::All)) {
				if (const assets::SpatialIndex* index = m_placementExecutor->getChunkIndex(coord); index != nullptr) {
					for (const assets::PlacedEntity& entity : index->allEntities()) {
						placed.push_back(entity.templateId);
					}
				}
			}
			std::sort(placed.begin(), placed.end());
			placed.erase(std::unique(placed.begin(), placed.end()), placed.end());
			assets::AssetRegistry::Get().prewarmSilhouettes(placed);
			LOG_DEBUG(
				Engine, "Asked for the selection silhouettes, %zu placed templates first, in %.1f ms", placed.size(), elapsedMs(start, Clock::now())
			);
		}

		// Whether the first frame has asked for the selection silhouettes (requestSilhouettes).
		bool m_silhouettesRequested = false;

		// Timing for metrics (persistent vectors to avoid per-frame heap allocation)
		float									 m_lastUpdateMs = 0.0F;
		cedar::GPUTimer						 m_gpuTimer;		// the whole scene render
		cedar::GPUTimer						 m_tileGpuTimer;	// the chunk ground and water pass
		std::vector<cedar::EcsSystemTiming> m_ecsTimingsCache; // Reused each frame
		// What recordMovers and collectEntities took last frame, and since the cost view's reset: no system, but listed
		// after them.
		double			recordMoversMs = 0.0;
		float			collectMs = 0.0F;
		ecs::SystemCost collectCost{.name = "CollectEntities"};

		// Scroll accumulator for smooth zoom on high-precision input devices (Magic Mouse, trackpad)
		// Accumulates fractional scroll deltas and triggers zoom only when threshold is crossed
		float m_scrollAccumulator = 0.0F;
		float m_pendingScroll = 0.0F; // wheel the ui didn't take, since the last update
		bool  zoomResetAsked = false; // Home, since the last update

		// The pause menu paused a running game, so closing it resumes
		bool m_resumeAfterPauseMenu = false;

		// The App this scene is on, from onEnter
		app::App* owner = nullptr;

		// Whether the drawing tools follow the pointer (world_sim::pointerWithTool): the window as
		// handleEvent's events tell it (the one source, for events and for update()), whether this is a
		// --background launch, and last frame's answer, so the tool is paused once.
		world_sim::WindowPresence windowPresence;
		bool					  backgroundLaunch = false;
		bool					  pointerWasWithTool = false;

		world_sim::KeyGuideToggle keyGuideToggle;

		world_sim::WallDoubleClick wallDoubleClick;

		// The camera control's last request, until update applies it, and the persistent pan
		// direction it set (held-key style)
		std::optional<world_sim::CameraCommand> m_pendingCamera;
		float									m_debugPanX = 0.0F;
		float									m_debugPanY = 0.0F;

		// Holds the GPU at its top clocks for a perf capture, while the gpuhold control has it on
		std::unique_ptr<world_sim::GpuHold> gpuHold;

		world_sim::UnmadeGroundRecording unmadeGround;

		// World interaction subsystems (extracted from GameScene)
		std::unique_ptr<world_sim::PlacementSystem>		  m_placementSystem;
		std::unique_ptr<world_sim::SelectionSystem>		  m_selectionSystem;
		std::unique_ptr<world_sim::DrawingSystem>		  m_drawingSystem;
		world_sim::LockMarks							  lockMarks;
		std::unique_ptr<world_sim::RoomOverlay>			  m_roomOverlay;
		std::unique_ptr<world_sim::TerrainPolygonOverlay> m_terrainPolygonOverlay;
		std::unique_ptr<world_sim::NavOverlay>			  m_navOverlay;
		std::unique_ptr<world_sim::VisionOverlay>		  m_visionOverlay;

		// Dev/test command + state-readback surface (/api/dev, /api/state) and the camera
		// control. Dev-only; constructed after the systems above exist, registered while
		// the scene is on the stack.
		std::unique_ptr<world_sim::DevCommandHandler> m_devHandler;
		std::vector<app::DevServer::Registration>	  m_devRegistrations;
	};

} // namespace

namespace world_sim::scenes {
	// The game scene runs only over the world, config, and colonist rules the loading scene loaded, so any switch
	// here without one waiting (the dev server's scene action, reload, --scene=game) builds the loading scene,
	// which switches back here when it's done.
	extern const world_sim::SceneInfo Game = {kSceneName, []() -> std::unique_ptr<app::Scene> {
		if (!world_sim::GameWorldState::HasPending()) {
			return world_sim::scenes::GameLoading.factory();
		}
		return std::make_unique<GameScene>();
	}};
} // namespace world_sim::scenes
