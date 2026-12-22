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
#include "scenes/game/ui/GameUI.h"
#include "scenes/game/world/DeferredEditsSystem.h"
#include "scenes/game/world/EscapeKey.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/nav/NavOverlay.h"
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
#include "scenes/game/world/vision/VisionOverlay.h"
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
#include <numbers>
#include <cedar/metrics/GPUTimer.h>
#include <cedar/metrics/MetricsCollector.h>
#include <cedar/metrics/PerformanceMetrics.h>
#include <cedar/primitives/Primitives.h>
#include <scene/Scene.h>
#include <theme/Keys.h>
#include <cedar/utils/Log.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/TerrainSpeeds.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/rendering/ChunkRenderer.h>
#include <world/rendering/EntityRenderer.h>
#include <world/rendering/NightShade.h>
#include <world/rendering/PackagedLayout.h> // crate footprint (drop spacing)
#include <world/rendering/PileLayout.h>	   // pile footprint (drop spacing)
#include <world/rendering/RoomFillCache.h>
#include <world/rendering/RoomShadeRenderer.h>
#include <world/rendering/TemplateBounds.h>
#include <world/rendering/VisibilityCoverRenderer.h>

#include <assets/AssetRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/GroundSpeedModifiers.h>
#include <assets/MemoryConfig.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/TerrainConfig.h>
#include <assets/placement/AsyncChunkProcessor.h>
#include <assets/placement/PlacementExecutor.h>

// ECS
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>
#include <ecs/ChainEntries.h>
#include <ecs/ColonistRules.h>
#include <ecs/ColonyMembership.h>
#include <ecs/CreaturePose.h>
#include <ecs/components/Location.h>
#include <ecs/figure/BodyRoll.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/SystemSeeds.h>
#include <ecs/WildAnimals.h>
#include <ecs/World.h>
#include <ecs/WorldSource.h>
#include <ecs/components/Action.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/AnimationState.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Attributes.h>
#include <ecs/components/Body.h>
#include <ecs/components/Worn.h>
#include <ecs/figure/WornRoll.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Colony.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Knowledge.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Room.h>
#include <ecs/components/Skills.h>
#include <ecs/components/SourceReachMemo.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/StructureHealth.h>
#include <ecs/components/Task.h>
#include <ecs/components/Traits.h>
#include <ecs/EntityPosition.h>
#include <ecs/PointText.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/WorkingStation.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/BuildGoalSystem.h>
#include <ecs/systems/CollisionSystem.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/CraftingGoalSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/MoodSystem.h>
#include <ecs/systems/MovementSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PostureSystem.h>
#include <ecs/systems/NeedsDecaySystem.h>
#include <ecs/systems/PhysicsSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <ecs/systems/PlacedObstacleCollisionSystem.h>
#include <ecs/systems/StorageGoalSystem.h>
#include <ecs/systems/ThoughtSourceSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>
#include <ecs/systems/WallCollisionSystem.h>
#include <world/rendering/DynamicEntityRenderSystem.h>

#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
	// Helper for timing measurements
	using Clock = std::chrono::high_resolution_clock;
	using TimePoint = std::chrono::time_point<Clock>;

	inline float elapsedMs(TimePoint start, TimePoint end) {
		return std::chrono::duration<float, std::milli>(end - start).count();
	}

	constexpr const char* kSceneName = "game";
	constexpr float		  kPixelsPerMeter = 8.0F;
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
			m_chunkManager = std::move(loadedState->chunkManager);
			m_camera = std::move(loadedState->camera);
			m_renderer = std::move(loadedState->renderer);
			m_entityRenderer = std::move(loadedState->entityRenderer);
			m_placementExecutor = std::move(loadedState->placementExecutor);
			m_colony = loadedState->colony;
			m_planet = std::move(loadedState->planet);
			landingSite = loadedState->landing;
			landingPoint = loadedState->landingPoint;
			devLanding.emplace(landingPoint);
			clockStart = loadedState->clockStart;
			m_party = std::move(loadedState->party);
			colonistRules = std::move(loadedState->colonistRules);
			actionEntries = std::move(loadedState->actionEntries);
			entries = std::move(loadedState->entries);
			chainEntries = std::move(loadedState->chainEntries);
			rowConditions = std::move(loadedState->rowConditions);
			needLevels = loadedState->needLevels;
			wildAnimals = loadedState->wildAnimals;
			LOG_INFO(Game, "Loaded world: %zu chunks, %zu placed", m_chunkManager->loadedChunkCount(), m_chunkManager->placedChunks().size());
			m_visibilityCover = std::make_unique<worldview::VisibilityCoverRenderer>();
			// The camera's View hold takes only chunks that can show; the rest would be drawn under the cover's opaque
			// fill. Every mover's hold still loads what it needs (player-visibility.md 3.9).
			m_chunkManager->setCameraLoads([this](world::ChunkCoordinate coord) {
				return ecsWorld == nullptr || worldview::cameraLoadsChunk(*ecsWorld, *m_camera, kPixelsPerMeter, coord);
			});

			// Create async processor for runtime chunk streaming
			m_asyncProcessor = std::make_unique<assets::AsyncChunkProcessor>(*m_chunkManager, *m_placementExecutor);
			// Starts with every chunk the loading scene placed, so their herds go down on the first frame
			herdChanges = m_chunkManager->subscribe();

			// Create unified game UI (contains overlay and info panel)
			// Note: Callbacks for placement/selection are set up after systems are created below
			gameUI = std::make_unique<world_sim::GameUI>(world_sim::GameUI::Args{
				.root = root(),
				.traits = *colonistRules.traits,
				.onZoomIn = [this]() { m_camera->zoomIn(); },
				.onZoomOut = [this]() { m_camera->zoomOut(); },
				.onZoomReset = [this]() { m_camera->setZoomIndex(world::kDefaultZoomIndex); },
				.onSelectionCleared = [this]() { m_selectionSystem->clearSelection(); },
				.onColonistSelected = [this](ecs::EntityID entityId) { m_selectionSystem->selectColonist(entityId); },
				.onColonistFollowed =
					[this](ecs::EntityID entityId) {
						// Center camera on colonist position
						if (const auto* location = ecsWorld->getComponent<ecs::Location>(entityId)) {
							m_camera->setCenter(location->point);
						}
					},
				.onColonistControlToggle =
					[this](ecs::EntityID entityId) {
						auto& ai = ecsWorld->getSystem<ecs::AIDecisionSystem>();
						if (m_controlledColonist == entityId) {
							releaseControlledColonist();
						} else {
							// A colonist in an episode cannot be taken over until it ends; the player is told so, and whoever he
							// controls stays his.
							if (ai.enterControl(entityId) == ecs::AIDecisionSystem::OrderRefusal::InEpisode) {
								toastNeedsAMoment(entityId);
								return;
							}
							// One colonist is controlled at a time; the prior one is let go.
							if (m_controlledColonist != 0) {
								ai.releaseControl(m_controlledColonist);
							}
							m_controlledColonist = entityId;
						}
					},
				.onBuildItemSelected =
					[this](const std::string& defName) {
						if (m_drawingSystem) {
							m_drawingSystem->deactivate();
						}
						orderTool.leave();
						m_placementSystem->selectBuildItem(defName);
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
					[this](const std::string& recipeDefName, uint32_t quantity) { handleQueueRecipe(recipeDefName, quantity); },
				.onCancelJob = [this](const std::string& recipeDefName) { handleCancelJob(recipeDefName); },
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
				.onMoveFurniture = [this]() { handleMoveFurniture(); },
				.onDemolishFoundation = [this]() { handleDemolishFoundation(); },
				.onDemolishBuilding = [this]() { handleDemolishBuilding(); },
				.onModifyFoundation = [this]() { handleModifyFoundation(); },
				.onDemolishWallSegment = [this]() { handleDemolishWallSegment(); },
				.onDemolishOpening = [this]() { handleDemolishOpening(); },
				.onCancelRemoval = [this]() { handleCancelRemoval(); },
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
							m_drawingSystem->pickFoundationTool(world_sim::UserSettings::Get().drawing.foundationTool);
						} else if (structure == "wall") {
							m_drawingSystem->activateWallTool();
						} else if (structure == "door") {
							m_drawingSystem->activateOpeningTool("Door");
						} else if (structure == "window") {
							m_drawingSystem->activateOpeningTool("Window");
						}
					},
				.onFoundationToolSelected =
					[this](assets::FoundationTool tool) {
						if (m_drawingSystem) {
							m_drawingSystem->pickFoundationTool(tool);
							LOG_INFO(Game, "Setting: foundation tool -> %s", world_sim::foundationToolName(tool));
							world_sim::UserSettings::Get().save(owner->settings());
						}
					},
				.onConstructionMaterialSelected =
					[this](const std::string& material) {
						if (m_drawingSystem) {
							m_drawingSystem->setActiveMaterial(material);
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
			m_placementSystem = std::make_unique<world_sim::PlacementSystem>(world_sim::PlacementSystem::Args{
				.world = ecsWorld.get(),
				.camera = m_camera.get(),
				.placementExecutor = m_placementExecutor.get(),
				.navigation = &ecsWorld->getSystem<ecs::NavigationSystem>(),
				.worldSeed = m_chunkManager->worldSeed(),
				.callbacks = {
					.onShowBuildMenu = [this](const std::vector<world_sim::BuildMenuItem>& items) { gameUI->showBuildMenu(items); },
					.onHideBuildMenu = [this]() { gameUI->hideBuildMenu(); },
					.onSelectionCleared = [this]() { m_selectionSystem->clearSelection(); }
				},
				.constructionSites = [this] { return constructionSites(); }
			});

			// Initialize DrawingSystem (foundation tool). Sibling of PlacementSystem;
			// owns the app's ConstructionWorld topology store. Created before the
			// SelectionSystem so the latter can hold a pointer to that store for
			// foundation hit-testing.
			m_drawingSystem = std::make_unique<world_sim::DrawingSystem>(world_sim::DrawingSystem::Args{
				.world = ecsWorld.get(),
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
							   ) { gameUI->pushNotification(title, message, sitka::ToastSeverity::Warning); }
				}
			});

			// Now that DrawingSystem owns the ConstructionWorld, give ConstructionSystem a handle
			// to it and wire the structure-lifecycle callbacks. ConstructionSystem lives in
			// libs/sim and doesn't know ConstructionWorld topology state; these callbacks are
			// the cross-layer signal (same pattern as ActionSystem's other callbacks).
			{
				auto& constructionSystem = ecsWorld->getSystem<ecs::ConstructionSystem>();
				constructionSystem.setConstructionWorld(&m_drawingSystem->world());
				m_placementSystem->setConstructionWorld(&m_drawingSystem->world());

				// NavigationSystem reads the same ConstructionWorld (walls/doors) to build
				// its navmesh input; wired here for the same reason ConstructionSystem is.
				ecsWorld->getSystem<ecs::NavigationSystem>().setConstructionWorld(&m_drawingSystem->world());

				// VisionSystem reads the same ConstructionWorld so walls occlude sight:
				// its GeometryIndex turns built walls into opaque occluders and gates
				// discovery by a per-observer visibility polygon.
				ecsWorld->getSystem<ecs::VisionSystem>().setConstructionWorld(&m_drawingSystem->world());

				// PlayerVisibilitySystem reads it for the footprints of the walls colonists have
				// seen, which join the seen record.
				ecsWorld->getSystem<ecs::PlayerVisibilitySystem>().setConstructionWorld(&m_drawingSystem->world());

				// WallCollisionSystem reads the same store for its built-wall safety net.
				ecsWorld->getSystem<ecs::WallCollisionSystem>().setConstructionWorld(&m_drawingSystem->world());

				// MovementSystem scales a mover's speed by the ground under him, which construction answers for built floors.
				ecsWorld->getSystem<ecs::MovementSystem>().setConstructionWorld(&m_drawingSystem->world());

				auto& actionSys = ecsWorld->getSystem<ecs::ActionSystem>();

				// A wall does not complete over a colonist the player controls or with its builder shut in;
				// ActionSystem reads its band and sides here, and says when a controlled colonist holds one.
				actionSys.setConstructionWorld(&m_drawingSystem->world());
				// A lone builder spot's stand point is judged against its floor, at selection as the build action does.
				ecsWorld->getSystem<ecs::AIDecisionSystem>().setConstructionWorld(&m_drawingSystem->world());
				actionSys.setWallHeldCallback([this](ecs::EntityID /*blueprintEntity*/, ecs::EntityID colonist) {
					const auto* person = ecsWorld->getComponent<ecs::Colonist>(colonist);
					const std::string who = person != nullptr && !person->name.empty() ? person->name : "A colonist";
					gameUI->pushNotification("Wall waiting", who + " is standing in it", sitka::ToastSeverity::Info);
				});

				// Build complete: flip the structure to Built (bumps ConstructionWorld version,
				// so the render picks up the new style next frame) and toast the player. Walls
				// and foundations share this callback; the Structure kind selects which topology
				// mutator to call. The SAME callback is given to both ActionSystem (normal builds)
				// and ConstructionSystem (DEV free-build), so a free-built structure flips state
				// and renders identically to a normally-built one.
				auto structureCompleted = [this](ecs::EntityID blueprintEntity) {
					const auto* structure = ecsWorld->getComponent<ecs::Structure>(blueprintEntity);
					if (structure == nullptr || structure->graphId == 0) {
						LOG_WARNING(Game, "Structure-completed: entity %u has no topology link", static_cast<uint32_t>(blueprintEntity));
						return;
					}
					if (structure->kind == ecs::StructureKind::Wall) {
						m_drawingSystem->world().setSegmentState(structure->graphId, construction::FoundationState::Built);
						gameUI->pushNotification("Construction complete", "Wall built", sitka::ToastSeverity::Info);
						LOG_INFO(
							Game,
							"Wall segment #%llu built (entity %u)",
							static_cast<unsigned long long>(structure->graphId),
							static_cast<uint32_t>(blueprintEntity)
						);
						return;
					}
					if (structure->kind == ecs::StructureKind::Opening) {
						m_drawingSystem->world().setOpeningState(structure->graphId, construction::FoundationState::Built);
						gameUI->pushNotification("Construction complete", "Opening built", sitka::ToastSeverity::Info);
						LOG_INFO(
							Game,
							"Opening #%llu built (entity %u)",
							static_cast<unsigned long long>(structure->graphId),
							static_cast<uint32_t>(blueprintEntity)
						);
						return;
					}
					m_drawingSystem->world().setState(structure->graphId, construction::FoundationState::Built);
					LOG_INFO(
						Game,
						"Foundation #%llu built (entity %u)",
						static_cast<unsigned long long>(structure->graphId),
						static_cast<uint32_t>(blueprintEntity)
					);

					// A finished extension merges into its target; its own entity goes on the
					// deferred-destroy queue (this fires inside a live system iteration).
					const auto* built = m_drawingSystem->world().get(structure->graphId);
					if (built != nullptr && built->mergeTarget != construction::kInvalidFoundation) {
						const construction::FoundationId mergeTarget = built->mergeTarget; // the merge erases the record
						const ecs::EntityID extensionEntity = m_drawingSystem->mergeExtension(structure->graphId);
						if (extensionEntity != ecs::kInvalidEntity) {
							if (const auto* selected = std::get_if<world_sim::FoundationSelection>(&m_selectionSystem->current());
								selected != nullptr && selected->id == structure->graphId) {
								m_selectionSystem->setSelection(world_sim::FoundationSelection{.id = mergeTarget});
							}
							m_pendingEntityRemoval.push_back(extensionEntity);
							gameUI->pushNotification("Construction complete", "Foundation extended", sitka::ToastSeverity::Info);
							return;
						}
					}
					gameUI->pushNotification("Construction complete", "Foundation built", sitka::ToastSeverity::Info);
				};
				actionSys.setStructureCompletedCallback(structureCompleted);
				constructionSystem.setStructureCompletedCallback(structureCompleted);

				// Deconstruct complete: drop the topology record now (the Structure kind selects
				// which mutator; a wall surfaces its openings' entities too) and DEFER the entity
				// destruction. This callback fires from inside ActionSystem::update's live view
				// iteration; destroying here would swap-and-pop the shared component pools and corrupt
				// that iteration, so entities go on the queue drainDeferredEdits empties (see
				// DeferredEditsSystem). This is the SINGLE removal path: the demolish buttons only mark
				// structures; the work-driven deconstruct lands here. The SAME lambda is wired to
				// ConstructionSystem for the no-work edge case (a marked blueprint with workDone <= 0
				// is removed immediately through here). Material return splits by path: a built teardown
				// salvages refundPercent% of its delivered[] HERE at completion (below); a no-work cancel
				// dumps 100% at order-time inside ConstructionSystem and clears delivered[] (so the salvage
				// below reads empty for it).
				auto structureDeconstructed = [this](ecs::EntityID blueprintEntity) {
					const auto*		structure = ecsWorld->getComponent<ecs::Structure>(blueprintEntity);
					const auto*		position = ecsWorld->getComponent<ecs::Location>(blueprintEntity);
					const world::WorldPoint dropPos = position != nullptr ? position->point : world::WorldPoint{};

					// A removal order completes only with no wall over its part. Its salvage, the part's share, drops only
					// then, and the order is destroyed only then: refused, it stays and waits again.
					if (structure != nullptr && structure->kind == ecs::StructureKind::FloorRemoval) {
						const std::optional<world_sim::DrawingSystem::Manifest> salvage =
							m_drawingSystem->completeRemoval(structure->graphId);
						if (!salvage.has_value()) {
							return;
						}
						for (const auto& [defName, salvageQty] : *salvage) {
							m_pendingSpawns.push_back({defName, dropPos, salvageQty, /*packaged=*/false, dropPos});
						}
						gameUI->pushNotification("Demolition complete", "Part of the foundation removed", sitka::ToastSeverity::Info);
						m_pendingEntityRemoval.push_back(blueprintEntity);
						return;
					}

					// Salvage refundPercent% of a BUILT structure's delivered[] manifest as loose piles queued
					// HERE, at tear-down completion (the structure is gone), not at the demolish-order tick when it
					// was still standing. The entity is still alive (destruction is deferred to the queue), so
					// delivered[] and Location read fine. A no-work cancel already dumped 100% and cleared
					// delivered[] at order-time in ConstructionSystem, so this reads empty for it and drops
					// nothing -- no double-dump.
					if (const auto* blueprint = ecsWorld->getComponent<ecs::StructureBlueprint>(blueprintEntity);
						blueprint != nullptr && !blueprint->delivered.empty()) {
						const float refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
						for (const auto& [defName, salvageQty] : blueprint->salvage(refundPercent)) {
							m_pendingSpawns.push_back({defName, dropPos, salvageQty, /*packaged=*/false, dropPos});
						}
					}

					if (structure != nullptr && structure->graphId != 0) {
						auto& constructionWorld = m_drawingSystem->world();
						switch (structure->kind) {
							case ecs::StructureKind::Opening:
								constructionWorld.removeOpening(structure->graphId);
								LOG_INFO(
									Game,
									"Opening #%llu deconstructed (entity %u)",
									static_cast<unsigned long long>(structure->graphId),
									static_cast<uint32_t>(blueprintEntity)
								);
								break;
							case ecs::StructureKind::Wall: {
								// removeSegment hands back the openings still on the wall (a
								// cancelled blueprint wall is removed with its opening records);
								// queue their mirror entities too.
								std::vector<ecs::EntityID> removedOpeningEntities;
								constructionWorld.removeSegment(structure->graphId, &removedOpeningEntities);
								for (const ecs::EntityID openingEntity : removedOpeningEntities) {
									m_pendingEntityRemoval.push_back(openingEntity);
								}
								LOG_INFO(
									Game,
									"Wall segment #%llu deconstructed (entity %u)",
									static_cast<unsigned long long>(structure->graphId),
									static_cast<uint32_t>(blueprintEntity)
								);
								break;
							}
							case ecs::StructureKind::Foundation:
							case ecs::StructureKind::Room:
								constructionWorld.removeFoundation(structure->graphId);
								LOG_INFO(
									Game,
									"Foundation #%llu deconstructed (entity %u)",
									static_cast<unsigned long long>(structure->graphId),
									static_cast<uint32_t>(blueprintEntity)
								);
								break;
							case ecs::StructureKind::FloorRemoval:
								// Completed above, before any salvage.
								break;
						}
					}
					m_pendingEntityRemoval.push_back(blueprintEntity);
				};
				actionSys.setStructureDeconstructedCallback(structureDeconstructed);
				constructionSystem.setStructureDeconstructedCallback(structureDeconstructed);

				// Room detection watches the same ConstructionWorld: when a closed loop of
				// built walls forms, it spawns a room entity and toasts the player. Identity
				// (id/name) persists across edits inside the system; here we only feed it the
				// topology handle and the room-formed seam (sim can't touch UI).
				auto& roomSystem = ecsWorld->getSystem<ecs::RoomDetectionSystem>();
				roomSystem.setConstructionWorld(&m_drawingSystem->world());
				roomSystem.setRoomFormedCallback([this](ecs::EntityID room) {
					const auto* roomComp = ecsWorld->getComponent<ecs::Room>(room);
					gameUI->pushNotification("Room formed", roomComp != nullptr ? roomComp->name : "New room", sitka::ToastSeverity::Info);
					LOG_INFO(
						Game, "Room formed: %s (entity %u)", roomComp != nullptr ? roomComp->name.c_str() : "?", static_cast<uint32_t>(room)
					);
				});
			}

			// Initialize SelectionSystem (after ECS, PlacementExecutor, and DrawingSystem)
			m_selectionSystem = std::make_unique<world_sim::SelectionSystem>(world_sim::SelectionSystem::Args{
				.world = ecsWorld.get(),
				.camera = m_camera.get(),
				.placementExecutor = m_placementExecutor.get(),
				.constructionWorld = &m_drawingSystem->world(),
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
				.world = ecsWorld.get(),
				.drawing = m_drawingSystem.get(),
				.placement = m_placementSystem.get(),
				.selection = m_selectionSystem.get(),
				.ui = gameUI.get(),
				.chunks = m_chunkManager.get(),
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
				.wildAnimals = &wildAnimals,
				.chunkDrawing = [this](world::ChunkCoordinate chunk) {
					const worldview::ChunkRenderer::ChunkTextureBytes textures = m_renderer->chunkTextureBytes(chunk);
					const worldview::EntityRenderer::ChunkBytes		  entities = m_entityRenderer->chunkBytes(chunk);
					return world_sim::ChunkDrawMemory{
						.textureGpu = textures.tiles + textures.water,
						.bakedGpu = entities.bakedGpu,
						.bakedPending = entities.bakedPending,
						.groundcover = entities.groundcover,
						.depthStatics = entities.depthStatics,
						.drawn = textures.drawnLastFrame
					};
				},
				.planet = m_planet,
				.landing = &landingSite,
				.spawnColonist = [this](world::WorldPoint pos, const std::string& name) { return spawnColonist(pos, name); },
				.dropLoose = [this](const std::string& defName, world::WorldPoint at, uint32_t quantity) {
					dropResourcePiles(defName, at, at, quantity);
				},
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
					ecsWorld->getSystem<worldview::DynamicEntityRenderSystem>().figureCounters();
				const std::string figuresJson = "{\"drawn\":" + std::to_string(levels.figuresDrawn) +
												",\"meshesRebuilt\":" + std::to_string(figures.meshesRebuilt) +
												",\"meshesDeferred\":" + std::to_string(figures.meshesDeferred) +
												",\"triangles\":" + std::to_string(levels.figureTriangles) +
												",\"buildMicroseconds\":" + std::to_string(figures.buildMicroseconds) +
												",\"vertices\":" + std::to_string(levels.figureVertices) +
												",\"orderLoops\":" + std::to_string(figures.orderLoops) +
												",\"cachedMeshes\":" + std::to_string(figures.cachedMeshes) +
												",\"cachedBytes\":" + std::to_string(figures.cachedBytes) +
												",\"people\":" + std::to_string(figures.people) +
												",\"coverScriptRuns\":" + std::to_string(figures.coverScriptRuns) +
												",\"coverScriptMicroseconds\":" + std::to_string(figures.coverScriptMicroseconds) +
												",\"coverRunsDeferred\":" + std::to_string(figures.coverRunsDeferred) +
												",\"cachedCloths\":" + std::to_string(figures.cachedCloths) +
												",\"meshBuildsTotal\":" + std::to_string(figures.meshBuildsTotal) +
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
				.world = ecsWorld.get(),
				.camera = m_camera.get(),
				.navigation = &ecsWorld->getSystem<ecs::NavigationSystem>(),
			});

			// Vision debug overlay: draws each colonist's visibility polygon and the
			// occluder wall segments when toggled on (V). Off by default.
			m_visionOverlay = std::make_unique<world_sim::VisionOverlay>(world_sim::VisionOverlay::Args{
				.world = ecsWorld.get(),
				.camera = m_camera.get(),
				.vision = &ecsWorld->getSystem<ecs::VisionSystem>(),
			});

			// Terrain polygon debug overlay: draws each loaded chunk's waterline
			// rings and clipped navRings when toggled on (G). Off by default.
			m_terrainPolygonOverlay = std::make_unique<world_sim::TerrainPolygonOverlay>(world_sim::TerrainPolygonOverlay::Args{
				.camera = m_camera.get(),
				.chunks = m_chunkManager.get(),
			});

			gameUI->showCatalogue(assets::RecipeRegistry::Get(), assets::ConstructionRegistry::Get(), m_drawingSystem->activeMaterial());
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

		// What salal's ui didn't take: Escape, the world's hotkeys, the key guide's toggle, a press or release
		// for the drawing tool, a release for placement or selection, and the scroll that zooms. The HUD takes
		// no focus, so a key the ui took is a dialog's. The tools' previews follow the pointer in update().
		bool handleEvent(const sitka::InputEvent& event) override {
			using Type = sitka::InputEvent::Type;
			windowPresence.observe(event.type);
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
			if (event.type == Type::Scroll) {
				if (!modalDialogOpen()) {
					m_pendingScroll += event.scroll.y;
				}
				return true;
			}
			int logicalW = 0;
			int logicalH = 0;
			cedar::Primitives::getLogicalViewport(logicalW, logicalH);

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
			// Right-click while a controlled colonist is selected: walk it to the clicked point
			// (snapped to the nearest walkable spot inside issuePlayerMoveOrder). Return before the
			// selection dispatch so right-click never changes the selection or falls through.
			if (event.mouseButton == sitka::MouseButton::Right && m_controlledColonist != 0) {
				const world::WorldPoint clicked = m_camera->screenToWorld(event.position.x, event.position.y, logicalW, logicalH, kPixelsPerMeter);
				auto&					ai = ecsWorld->getSystem<ecs::AIDecisionSystem>();
				const auto				ordered = world_sim::moveOrderGoal(*ecsWorld, m_controlledColonist, clicked);
				if (!ordered.has_value()) {
					return true;
				}
				if (const auto goal = ai.issuePlayerMoveOrder(m_controlledColonist, *ordered)) {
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
				std::vector<ecs::EntityID> held;
				if (event.mouseButton == sitka::MouseButton::Left) {
					held = heldBadgesUnder(glm::vec2(event.position.x, event.position.y), logicalW, logicalH);
				}
				if (!held.empty()) {
					m_selectionSystem->setSelection(world_sim::AnimalSelection{held.front()});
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

			// A Rectangle drag whose release the interface took, or that ended without the window's focus, never
			// reached handleEvent.
			const world_sim::PointerTarget pointer = pointerTargetOf(frame.input.pointer);
			const bool withTool =
				world_sim::pointerWithTool(pointer, windowPresence.pointerInWindow, windowPresence.windowFocused, backgroundLaunch);
			// One tool owns world input. Each pick of a drawing tool or placement leaves the order tool itself; this
			// catches the rest (the dev API's placement).
			if (orderTool.active() && (m_drawingSystem->isActive() || m_placementSystem->isActive())) {
				orderTool.leave();
			}
			const bool ordering = orderTool.active();
			if (!frame.input.mouse[static_cast<std::size_t>(sitka::MouseButton::Left)].down &&
				world_sim::toolPointerAction(
					world_sim::PointerInput::LeftButtonUpThisFrame,
					sitka::MouseButton::Left,
					pointer,
					withTool,
					activeToolPointer(),
					ordering ? orderTool.pressPending() : m_drawingSystem->hasPendingPress()
				) == world_sim::PointerAction::CancelPress) {
				if (ordering) {
					orderTool.cancelPress();
				} else {
					m_drawingSystem->cancelPress();
				}
			}
			if (!frame.input.mouse[static_cast<std::size_t>(sitka::MouseButton::Left)].down) {
				orderTool.leftButtonUp();
			}
			updateOrderPreview(frame.input.pointer, (frame.input.mods & sitka::ModControl) != 0);
			// Likewise a placement press whose release the interface took or the lost focus swallowed.
			if (!frame.input.mouse[static_cast<std::size_t>(sitka::MouseButton::Left)].down) {
				m_placementSystem->leftButtonUp();
			}

			// The drawing tool pauses while the pointer is not with it, outside the window or with the window in the
			// background, and resumes at the pointer on its next move.
			if (pointerWasWithTool && !withTool) {
				wallDoubleClick.forget();
				m_drawingSystem->pause();
			}
			pointerWasWithTool = withTool;

			// The drawing tool's and placement's previews follow the pointer every frame, so they track the world
			// moving under a still cursor, but not while the pointer is over the ui. Placement settles again only when
			// the pointer, Alt, the press, or a world revision moved, and every few frames for items placed nearby.
			// A mark badge's reason reads while the pointer is over it, so only while the pointer is over the world and
			// no tool has it.
			markPointer.reset();
			if (windowPresence.pointerInWindow && pointer == world_sim::PointerTarget::World) {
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

			// Fade out the player move-order marker.
			if (m_moveMarkerTtl > 0.0F) {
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
			while (m_scrollAccumulator >= kScrollThreshold) {
				m_camera->zoomIn();
				m_scrollAccumulator -= kScrollThreshold;
			}
			while (m_scrollAccumulator <= -kScrollThreshold) {
				m_camera->zoomOut();
				m_scrollAccumulator += kScrollThreshold;
			}

			auto updateStart = Clock::now();

			m_camera->update(dt);

			// The camera's View hold follows it, over all the window shows at this zoom; every mover holds its own chunks
			// as it moves (ecs::ChunkHolds), so panning away never unloads them.
			int viewportWidth = 0;
			int viewportHeight = 0;
			cedar::Primitives::getLogicalViewport(viewportWidth, viewportHeight);
			m_chunkManager->update(m_camera->center(), m_camera->visibleArea(viewportWidth, viewportHeight, kPixelsPerMeter).sizeMeters);

			// Place newly loaded chunks' entities and drop the placement data of unloaded ones
			processNewChunks();

			// Update ECS world (movement, physics, render system)
			// The entities are drawn from the camera's chunk, so their floats are small where it looks.
			auto& dynamicEntityRender = ecsWorld->getSystem<worldview::DynamicEntityRenderSystem>();
			dynamicEntityRender.setOrigin(m_camera->currentChunk());
			dynamicEntityRender.setScreenDensity(m_camera->zoom() * kPixelsPerMeter);
			{
				const world::VisibleArea shown = m_camera->visibleArea(viewportWidth, viewportHeight, kPixelsPerMeter);
				const glm::vec2			 low = world::offset(world::WorldPoint(m_camera->currentChunk(), glm::dvec2(0.0)), shown.low);
				dynamicEntityRender.setVisibleGround(low, low + glm::vec2(shown.sizeMeters));
			}
			ecsWorld->update(dt);

			// A selection ends with its thing, whatever took it, and follows a crate that is installed or packed up.
			if (world_sim::Selection live = world_sim::liveSelection(
					m_selectionSystem->current(),
					{.entities = *ecsWorld,
					 .placement = *m_placementExecutor,
					 .construction = m_drawingSystem->world(),
					 .rooms = ecsWorld->getSystem<ecs::RoomDetectionSystem>().rooms()}
				);
				live != m_selectionSystem->current()) {
				m_selectionSystem->setSelection(live);
			}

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
				*m_chunkManager,
				*ecsWorld,
				assetRegistry,
				recipeRegistry,
				m_selectionSystem->current(),
				&m_drawingSystem->world(),
				&ecsWorld->getSystem<ecs::RoomDetectionSystem>()
			);

			// Push drawing-tool status to the config strip (drives its readouts and
			// visibility), and the tool on to the key guide over it.
			gameUI->setConstructionStatus(m_drawingSystem->status());
			gameUI->setKeyGuide(
				m_drawingSystem->activeTool(),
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

			// Time tile rendering
			auto tileStart = Clock::now();
			m_tileGpuTimer.begin();
			m_renderer->render(*m_chunkManager, frameBound, renderFrame);
			m_tileGpuTimer.end();
			float tileMs = elapsedMs(tileStart, Clock::now());

			// Construction on the ground is the ground sub-layer of the world-depth-sorting layer model. Built floors
			// draw first and at once, with nothing queued since the terrain; then the flat construction (unbuilt
			// foundations, unbuilt walls and their openings), flushed before the entity pass: drawInstanced draws at
			// once while batched primitives wait for a flush, so anything it drew first would lie under this. Built
			// walls draw in the entity pass, strip by strip among the uprights. The wall views sync first: a graph
			// whose view cannot be built draws flat, as a rejected graph.
			m_entityRenderer->syncWalls(m_drawingSystem->world(), *ecsWorld, m_wallLook);
			m_entityRenderer->syncFloors(m_drawingSystem->world());
			m_entityRenderer->drawFloors(renderFrame);
			m_drawingSystem->renderCommitted(w, h, m_entityRenderer->wallsDrawnFlat());
			cedar::Primitives::flush();

			// Time entity rendering (includes dynamic ECS entities)
			auto		entityStart = Clock::now();
			auto&		renderSystem = ecsWorld->getSystem<worldview::DynamicEntityRenderSystem>();
			const auto& dynamicEntities = renderSystem.getRenderData();
			// Feed the selected entity's outline into the depth-sort pass so nearer
			// entities occlude it (construction outlines still draw flat below).
			m_entityRenderer->setSelectionOutline(m_selectionSystem->buildEntityOutline());
			// Marks placed since the last frame, paused or not, drawn by the things that draw their own.
			ecsWorld->getSystem<ecs::MarkSystem>().drawMarks();
			m_entityRenderer->render(m_renderer->placedChunksDrawn(), dynamicEntities, renderSystem.renderDataOrigin(), frameBound, renderFrame);
			float entityMs = elapsedMs(entityStart, Clock::now());
			if (!m_silhouettesRequested) {
				m_silhouettesRequested = true;
				requestSilhouettes();
			}

			// Night: one shade over the world, from the sun at the centre of the view (game-clock.md), under the cover. The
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
			m_visibilityCover->render(*ecsWorld, *m_camera, w, h, kPixelsPerMeter, frameSeconds);

			// In-progress drawing preview (rubber-band, snap guides, opening ghost)
			// rides above the entities like the placement ghost; committed
			// construction already went out in the ground sub-layer before the
			// entity pass.
			m_drawingSystem->renderPreview(w, h, ui().getScale());

			// Terrain polygon debug overlay (waterline rings + clipped navRings,
			// per chunk), sitting just above the tile ground. No-op unless on (G).
			m_terrainPolygonOverlay->render(w, h);

			// Rooms overlay (tint/outline/label) above committed construction and
			// entities. No-op unless toggled on (R).
			m_roomOverlay->render(w, h, ui().getScale());

			// Nav debug overlay (navmesh wireframe + agent routes) above wall bands.
			// No-op unless toggled on (N).
			m_navOverlay->render(w, h);

			// Vision debug overlay (visibility polygons + occluders). No-op unless on (V).
			m_visionOverlay->render(w, h);

			// Items with nowhere to stand.
			world_sim::BlockedMarkers::render(
				*ecsWorld, *m_camera, w, h, kPixelsPerMeter, ui().getScale(),
				{.fill = ui().getTheme().get(world_sim::tokens::color::statusWarn),
				 .rim = ui().getTheme().get(world_sim::tokens::color::bgVoid),
				 .mark = ui().getTheme().get(world_sim::tokens::color::textBright)}
			);

			// The player's marks, a hunted creature's over where he last saw it.
			const world_sim::PlayerSight sight = world_sim::PlayerSight::of(*ecsWorld);
			huntSightings.update(*ecsWorld, ecsWorld->getSystem<ecs::MarkSystem>().registry(), sight, spriteBoxes);
			markMarkers.render({
				.marks = ecsWorld->getSystem<ecs::MarkSystem>().registry(),
				.entries = entries,
				.placement = *m_placementExecutor,
				.spawned = spawnedHarvestables(),
				.world = *ecsWorld,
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
				*ecsWorld, *m_camera, w, h, kPixelsPerMeter, ui().getScale(),
				{.fill = ui().getTheme().get(world_sim::tokens::color::statusWarn), .rim = ui().getTheme().get(world_sim::tokens::color::bgVoid)},
				std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), spriteBoxes
			);

			// Render selection indicator in world-space (after entities, before UI)
			m_selectionSystem->renderIndicator(w, h);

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

			// Perf captures' GPU work, outside every scene timer and into its own target. No-op unless on.
			gpuHold->render(m_gpuTimer.getTimeMs());

			// Report timing breakdown to metrics system
			auto* metrics = owner->metrics();
			if (metrics != nullptr) {
				metrics->setTimingBreakdown(
					tileMs,
					entityMs,
					m_lastUpdateMs,
					m_renderer->lastTileCount(),
					m_entityRenderer->lastEntityCount(),
					m_renderer->lastChunkCount()
				);
				metrics->setEntityRenderStats(m_entityRenderer->lastDrawCallCount(), m_entityRenderer->lastTriangleCount());

				// Convert ECS system timings to Foundation format (reuse cache to avoid allocation)
				const auto& ecsTimings = ecsWorld->getSystemTimings();
				m_ecsTimingsCache.clear(); // Clear but keep capacity
				for (const auto& timing : ecsTimings) {
					m_ecsTimingsCache.push_back({timing.name, timing.durationMs});
				}
				metrics->setEcsSystemTimings(m_ecsTimingsCache);

				metrics->setGpuTimes(m_gpuTimer.getTimeMs(), m_tileGpuTimer.getTimeMs());
			}
		}

		// Back from Settings, where a preset may have changed the foundation tool.
		void onUncovered() override {
			if (m_drawingSystem) {
				m_drawingSystem->followFoundationToolSetting();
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
			m_drawingSystem.reset();

			gameUI.reset();
			ecsWorld.reset();
			queryEvaluator.reset();
			rowConditions = {};
			colonistRules = {};
			actionEntries = {};
			chainEntries = {};
			needLevels = {};
			wildAnimals = {};
			herdChunks = {};
			herdChanges.reset();
			entries = {};
			// The drawing cancels its bakes with the chunk manager's jobs, so it goes first
			m_visibilityCover.reset();
			m_entityRenderer.reset();
			m_renderer.reset();
			m_placementExecutor.reset();
			m_terrainSpeeds.reset();
			m_chunkManager.reset();
			m_camera.reset();
		}

		std::string exportState() const override {
			std::ostringstream oss;
			oss << R"({"scene":"game","chunks":)" << m_chunkManager->loadedChunkCount() << R"(,"chunksDrawn":)" << (m_renderer ? m_renderer->lastChunkCount() : 0) << R"(,"chunksAwaitingView":)" << (m_renderer ? m_renderer->lastAwaitingViewCount() : 0) << "}";
			return oss.str();
		}

		const char* name() const override { return kSceneName; }

	  private:
		// The world's one-press keys; false for a key that isn't one, or does nothing now. `freeform` is Alt held,
		// which turns a placed item by a degree instead of to the next stop.
		bool handleHotkey(sitka::Key key, bool freeform) {
			auto& timeSystem = ecsWorld->getSystem<ecs::TimeSystem>();
			switch (key) {
				case sitka::Key::Q: // turns the item being placed counter-clockwise
					return m_placementSystem->handleTurnKey(-1, freeform);
				case sitka::Key::E: // and clockwise
					return m_placementSystem->handleTurnKey(1, freeform);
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
				case sitka::Key::B: // build mode, never while the drawing tool owns world input
					if (m_drawingSystem->isActive()) {
						return false;
					}
					orderTool.leave();
					m_placementSystem->toggleBuildMenu();
					return true;
				case sitka::Key::R: // the rooms overlay, through the method the GameplayBar's Rooms button uses
					setRoomOverlayActive(!m_roomOverlay->isActive());
					return true;
				case sitka::Key::N: // the nav debug overlay: navmesh wireframe and agent routes
					setNavOverlayActive(!m_navOverlay->isActive());
					return true;
				case sitka::Key::V: // the vision debug overlay: visibility polygons and occluders
					setVisionOverlayActive(!m_visionOverlay->isActive());
					return true;
				case sitka::Key::G: // the terrain polygon debug overlay: waterline rings and clipped navRings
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
					m_camera->setZoomIndex(world::kDefaultZoomIndex);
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
			ecsWorld->getSystem<ecs::AIDecisionSystem>().releaseControl(m_controlledColonist);
			m_controlledColonist = 0;
			m_moveMarkerTtl = 0.0F;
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

		/// Initialize ECS world with systems and spawn initial entities.
		void initializeECS() {
			LOG_INFO(Game, "Initializing ECS World");

			ecsWorld = std::make_unique<ecs::World>();

			std::random_device entropy;
			const uint64_t	   sessionSeed = (uint64_t{entropy()} << 32) | entropy();
			const auto		   systemSeeds = ecs::deriveSystemSeeds(sessionSeed);
			LOG_INFO(Game, "Session seed: %llu", static_cast<unsigned long long>(sessionSeed));

			// Register systems in priority order (lower = runs first)
			auto& assetRegistry = assets::AssetRegistry::Get();
			auto& recipeRegistry = assets::RecipeRegistry::Get();
			ecsWorld->registerSystem<ecs::TimeSystem>(ecs::TimeSystem::Args{
				.orbit = std::make_shared<const worldgen::PlanetOrbit>(m_planet->orbit),
				.clockStart = clockStart,
				.locator = world::PlanetLocator(world::WorldGrid::active().sheetMapping(m_planet->derived.planetRadiusMeters)),
			}); // Priority 10 - runs first
			ecsWorld->registerSystem<ecs::ThoughtSystem>(*colonistRules.thoughtTypes, systemSeeds.thought); // Priority 11 - ends mood effects
			ecsWorld->registerSystem<ecs::MoodSystem>(assets::MoodConfig::Get());			// Priority 12 - mood follows needs and thoughts
			ecsWorld->registerSystem<ecs::VisionSystem>();									// Priority 45
			ecsWorld->registerSystem<ecs::PlayerVisibilitySystem>();							// Priority 46
			ecsWorld->registerSystem<ecs::NeedsDecaySystem>();								// Priority 50
			ecsWorld->registerSystem<ecs::MarkSystem>();									// Priority 54 - the player's marks, each a goal
			ecsWorld->registerSystem<ecs::StorageGoalSystem>();								// Priority 55 - goals before AI
			ecsWorld->registerSystem<ecs::CraftingGoalSystem>();							// Priority 56 - goals before AI
			ecsWorld->registerSystem<ecs::BuildGoalSystem>();								// Priority 57 - goals before AI
			ecsWorld->registerSystem<ecs::ConstructionSystem>();							// Priority 58 - foundation lifecycle goals
			ecsWorld->registerSystem<ecs::RoomDetectionSystem>();							// Priority 59 - derive rooms from built walls
			ecsWorld->registerSystem<ecs::NavigationSystem>();								// Priority 51 - cached navmesh + path queries
			ecsWorld->registerSystem<ecs::PlacedItemSystem>();							// Priority 52 - placed items and install targets, for placement
			// Priority 60
			ecsWorld->registerSystem<ecs::AIDecisionSystem>(assetRegistry, recipeRegistry, systemSeeds.aiDecision);
			ecsWorld->registerSystem<ecs::MovementSystem>();								// Priority 100
			ecsWorld->registerSystem<ecs::PhysicsSystem>();									// Priority 200
			ecsWorld->registerSystem<ecs::CollisionSystem>();			// Priority 250 - positional separation after physics
			ecsWorld->registerSystem<ecs::WallCollisionSystem>();		// Priority 260 - wall safety-net after agent separation
			ecsWorld->registerSystem<ecs::PlacedObstacleCollisionSystem>(); // Priority 270 - placed-obstacle safety-net after wall collision
			ecsWorld->registerSystem<ecs::ActionSystem>(actionEntries, systemSeeds.action); // Priority 350
			ecsWorld->registerSystem<ecs::PostureSystem>(assets::MoodConfig::Get());		// Priority 360 - the stance a mood gives
			ecsWorld->registerSystem<ecs::ThoughtSourceSystem>(*colonistRules.thoughtTypes, systemSeeds.thoughtSource)
				.listenTo(ecsWorld->getSystem<ecs::ActionSystem>(), ecsWorld->getSystem<ecs::VisionSystem>()); // Priority 360
			ecsWorld->registerSystem<world_sim::DeferredEditsSystem>([this] { drainDeferredEdits(); }); // Priority 800
			ecsWorld->registerSystem<worldview::DynamicEntityRenderSystem>(); // Priority 900

			// Wire up VisionSystem with placement data for entity queries
			auto& visionSystem = ecsWorld->getSystem<ecs::VisionSystem>();
			visionSystem.setPlacementData(m_placementExecutor.get());
			visionSystem.setChunkManager(m_chunkManager.get());

			// Wire up "Aha!" notification callback for recipe discoveries
			visionSystem.addDiscoveryObserver([this](const ecs::VisionSystem::Discovery& discovery) {
				if (discovery.kind != ecs::VisionSystem::DiscoveryKind::Recipe) {
					return;
				}
				gameUI->pushNotification("Aha!", "Discovered: " + discovery.recipeLabel, sitka::ToastSeverity::Info);
				LOG_INFO(Game, "Recipe discovered: %s", discovery.recipeLabel.c_str());
			});

			// Wire NavigationSystem resources (same data VisionSystem consumes). The
			// ConstructionWorld pointer is wired after DrawingSystem is created, back in
			// initialize(), exactly like ConstructionSystem. The mesh follows the movers;
			// the camera has no say in it.
			// The world's holders hold their chunks here, whichever systems the world runs.
			ecsWorld->chunkHolds().attach(m_chunkManager.get());
			auto& navSystem = ecsWorld->getSystem<ecs::NavigationSystem>();
			navSystem.setChunkManager(m_chunkManager.get());

			// Every mover walks at the terrain's pace where no built floor is; each surface's modifier is resolved here,
			// once, from the ground defs, and the wading pace comes from the terrain config.
			m_terrainSpeeds = std::make_unique<world::TerrainSpeeds>(
				*m_chunkManager, assets::groundSpeedModifiers(assetRegistry), assets::TerrainConfig::Get().wadingSpeedModifier()
			);
			ecsWorld->getSystem<ecs::MovementSystem>().setTerrainSpeeds(m_terrainSpeeds.get());
			navSystem.setPlacementData(m_placementExecutor.get());

			// Tier-3 placed-obstacle safety net gathers placed colliders locally each frame.
			auto& placedObstacleCollisionSystem = ecsWorld->getSystem<ecs::PlacedObstacleCollisionSystem>();
			placedObstacleCollisionSystem.setPlacementData(m_placementExecutor.get());
			placedObstacleCollisionSystem.setDetailSource(&navSystem);

			// Wire up AIDecisionSystem with chunk manager for toilet location queries
			auto& aiDecisionSystem = ecsWorld->getSystem<ecs::AIDecisionSystem>();
			aiDecisionSystem.setChunkManager(m_chunkManager.get());

			// AI resolves a navmesh route for every move; with no route possible the colonist holds
			// (pre-mesh / off-area) or stops (believed wall), and an off-mesh colonist snaps to
			// valid ground. There is no straight-line beeline in the running game.
			aiDecisionSystem.setNavigationSystem(&navSystem);

			// Wire ConstructionSystem with placement data for footprint-clearing queries. The
			// ConstructionWorld pointer and completion callbacks are wired after DrawingSystem
			// (which owns the ConstructionWorld) is created, back in initialize().
			auto& constructionSystem = ecsWorld->getSystem<ecs::ConstructionSystem>();
			constructionSystem.setPlacementData(m_placementExecutor.get(), m_chunkManager.get());
			ecsWorld->getSystem<ecs::MarkSystem>().setPlacementData(m_placementExecutor.get());

			// An item a colonist can no longer use, told once as it becomes blocked.
			ecsWorld->getSystem<ecs::PlacedItemSystem>().setBlockedCallback([this](ecs::EntityID entity, const std::string& defName) {
				LOG_INFO(Game, "Item %llu (%s) blocked: nowhere to stand", static_cast<unsigned long long>(entity), defName.c_str());
				toastNowhereToStand(defName);
			});

			// Wire up ActionSystem for "item crafted" notifications
			auto& actionSystem = ecsWorld->getSystem<ecs::ActionSystem>();
			actionSystem.setItemCraftedCallback([this](const std::string& itemLabel, bool crated) {
				gameUI->pushNotification("Crafted", crated ? itemLabel + " (crated, needs placing)" : itemLabel, sitka::ToastSeverity::Info);
				LOG_INFO(Game, "Item crafted notification: %s", itemLabel.c_str());
			});

			// Crafted furniture comes out in a crate set down by the station, with no target: it stays a crate until
			// the player places it. ENQUEUE only, since this fires from inside the ActionSystem view loop.
			actionSystem.setSpawnPackagedAtCallback([this](const std::string& defName, world::WorldPoint stationPos) {
				m_pendingSpawns.push_back({defName, stationPos, 0, /*packaged=*/true, stationPos});
			});

			// Every loose drop (felling remainder, hand overflow, a stowed tool, a chain-interrupted
			// carry, a cancelled build site's staged materials) lands as a ResourceStack pile, not
			// Packaged. The callbacks fire from inside their system's view loop, so they ENQUEUE; the
			// drain runs dropResourcePiles (the single loose-drop path) in drainDeferredEdits.
			auto enqueueResourceDrop = [this](const std::string& defName, world::WorldPoint at, uint32_t quantity, world::WorldPoint fallback) {
				m_pendingSpawns.push_back({defName, at, quantity, /*packaged=*/false, fallback});
			};
			actionSystem.setDropResourceCallback(enqueueResourceDrop);
			constructionSystem.setDropResourceCallback(enqueueResourceDrop);
			aiDecisionSystem.setDropResourceCallback(enqueueResourceDrop);
			aiDecisionSystem.setSetDownSpotCallback([this](world::WorldPoint at) { return packageSetDownSpot(at); });
			actionSystem.setSetDownSpotCallback([this](world::WorldPoint at) { return packageSetDownSpot(at); });
			constructionSystem.setPackagedSetDownCallback([this](world::WorldPoint at) { return packageSetDownSpot(at); });
			const auto regrowingUntil = [this](uint32_t defNameId, world::WorldPoint at, double now) {
				return ecs::worldSourceRegrowingUntil(*m_placementExecutor, defNameId, at, now);
			};
			aiDecisionSystem.setSourceRegrowthCallback(regrowingUntil);
			// An episode takes a colonist from the player's direct control: the sim has already released him, so the scene
			// lets go of him too and tells the player as it does when he would take one in an episode.
			aiDecisionSystem.setControlTakenCallback([this](ecs::EntityID colonist) {
				if (colonist == m_controlledColonist) {
					m_controlledColonist = 0;
					m_moveMarkerTtl = 0.0F;
				}
				toastNeedsAMoment(colonist);
			});
			ecsWorld->getSystem<ecs::MoodSystem>().setBandDropCallback([this](ecs::EntityID colonist, const assets::MoodBand& band) {
				toastColonist(colonist, band.name, band.toast);
			});
			// An episode's toast comes as its act begins, so one that never gets that far tells the player nothing; a band's
			// quiet hours are the band toast's own and hold none of these back.
			actionSystem.setEpisodeActCallback([this, &decisions = aiDecisionSystem](ecs::EntityID colonist) {
				if (const std::optional<ecs::AIDecisionSystem::EpisodeToast> toast = decisions.episodeToastOf(colonist)) {
					toastColonist(colonist, toast->text, toast->level);
				}
			});

			// The chains of the behavior library: the decision offers them and the runner runs them, over one query
			// evaluator, which forgets a creature once it is destroyed.
			queryEvaluator = std::make_unique<queries::QueryEvaluator>(entries, assetRegistry, colonistRules.kinds, rowConditions);
			aiDecisionSystem.setChains(entries, *queryEvaluator, rowConditions);
			ecsWorld->getSystem<ecs::NeedsDecaySystem>().setRates(entries, rowConditions);
			// A foundation clearing its ground marks each thing with the kind its harvestable names.
			ecsWorld->getSystem<ecs::MarkSystem>().setEntries(&entries);
			actionSystem.setChains({
				.library = &entries,
				.chains = &chainEntries,
				.evaluator = queryEvaluator.get(),
				.chunks = m_chunkManager.get(),
				.regrowth = regrowingUntil,
				.recentSightingGameMinutes = assets::MemoryConfig::Get().recentSightingGameMinutes(),
				.appendClaims = [&aiDecisionSystem](ecs::EntityID creature, const ecs::Task& task) { aiDecisionSystem.appendClaims(creature, task); },
			});
			ecsWorld->addDestroyObserver([evaluator = queryEvaluator.get()](ecs::EntityID entity) { evaluator->forget(entity); });

			// Wire up ActionSystem to take a harvested or picked-up source from the world as the action
			// completes, reporting what it was just before: gone, standing, or regrowing.
			actionSystem.setTakeSourceCallback(
				[this](const std::string& defName, world::WorldPoint at, ecs::ActionSystem::SourceTake take, float regrowthSeconds) {
					return ecs::takeWorldSource(*m_placementExecutor, *ecsWorld, m_pendingEntityRemoval, defName, at, take, regrowthSeconds);
				}
			);

			// Wire up ActionSystem to remove a specific entity by id (a loose pile drained to
			// zero). The system already holds the exact entity, so there is no position scan to
			// alias between two same-material piles. Queue for the deferred drain like the others.
			actionSystem.setRemoveEntityByIdCallback([this](ecs::EntityID entity) { m_pendingEntityRemoval.push_back(entity); });


			// Wire up ActionSystem to withdraw from harvestable resource pools. Returns how much
			// was actually taken plus whether the pool is now empty (so the tree gets removed).
			actionSystem.setDecrementResourceCallback(
				[this](const std::string& defName, world::WorldPoint at, uint32_t requested) -> ecs::ActionSystem::ResourceDraw {
					const uint32_t			removed = m_placementExecutor->decrementResourceCount(at, defName, requested);
					const bool				depleted = !m_placementExecutor->getResourceCount(at, defName).has_value();
					return {removed, depleted};
				}
			);

			// The drop point picked in GameLoadingScene comes from the 2D river-channel
			// model, which can disagree with the terrain rings the navmesh reads, and it
			// can have trees/rocks placed right on top of it. Either strands the colonist
			// and makes the off-mesh recovery snap fire at spawn. prepareLandingClearing()
			// fixes it at the source: pick where each member stands on walkable terrain,
			// remove the placed entities around them so there is an open clearing, and
			// return those points with the clearing center.
			const size_t							crewSize = std::max<size_t>(m_party.size(), 1);
			const world::WorldPoint					drop = world_sim::landingDropPoint(landingPoint, landingSite.spawn);
			const ecs::NavigationSystem::GroupSpawn landing = prepareLandingClearing(drop, crewSize, navSystem);
			// The landing area is seen before the crew exists (player-visibility rule 8), round the same drop and
			// from the same radius as nav's landing limit.
			ecsWorld->getSystem<ecs::PlayerVisibilitySystem>().revealLanding(drop, ecs::NavigationSystem::kLandingSightMeters);
			// The clearing center is the colony's home anchor. Store it once here, in the one
			// place that owns colony state for the session; every other consumer reads it from
			// m_colony.originPosition rather than keeping its own copy.
			m_colony.originPosition = landing.center;
			LOG_INFO(Game, "Colony origin set to %s", ecs::pointText(m_colony.originPosition).c_str());

			// Keep the camera (set from the spawn in GameLoadingScene) in sync with the clearing.
			m_camera->setCenter(m_colony.originPosition);

			// The clearing center is also the region minimap's fixed window center;
			// hand it over with the landing coordinates once, here, where it is final.
			gameUI->setMinimapContext(
				m_colony.originPosition, landingSite.origin.latDeg, landingSite.origin.lonDeg, kPixelsPerMeter
			);

			// Hand the colony origin to the AI: if a stranded colonist ever finds no walkable
			// navmesh face in range, the off-mesh recovery snaps it back to home. The engine
			// can't see app-level GameWorldState, so the origin is pushed across the boundary;
			// the AI holds it as a read of this single store, not an independently computed copy.
			ecsWorld->getSystem<ecs::AIDecisionSystem>().setColonyOrigin(m_colony.originPosition);

			// Spawn the crew on the points the landing picked: each on clear ground of its
			// own, spread apart so members don't stack. An empty party (Quick Start, direct
			// scene jumps) spawns the single default colonist.
			std::vector<ecs::EntityID> crew;
			if (m_party.empty()) {
				crew.push_back(spawnColonist(landing.points.front(), "Bob"));
			} else {
				for (size_t i = 0; i < m_party.size(); ++i) {
					const auto entity = spawnColonist(landing.points[i], m_party[i].name);
					crew.push_back(entity);
					// Replace the default starting skills with the member's rolled set.
					if (auto* skills = ecsWorld->getComponent<ecs::Skills>(entity)) {
						skills->clear();
						for (const auto& [skillName, level] : m_party[i].skills) {
							skills->setLevel(skillName, level);
						}
					}
				}
			}

			// The crew saw the landing area as they came down (player-visibility rule 17): each knows
			// what is within the nav landing limit's radius of the drop. groupSpawnPoints has already
			// waited for that area's chunks and cleared round the crew, so nothing cleared is remembered.
			for (const ecs::EntityID member : crew) {
				visionSystem.rememberArea(member, drop, ecs::NavigationSystem::kLandingSightMeters);
				if (const auto* memory = ecsWorld->getComponent<ecs::Memory>(member)) {
					LOG_DEBUG(
						Game,
						"Landing memory: entity %llu knows %zu thing(s) of cap %zu",
						static_cast<unsigned long long>(member),
						memory->worldEntityCount(),
						ecs::Memory::kMaxWorldEntities
					);
				}
			}

			LOG_INFO(Game, "ECS initialized with %zu colonist(s)", crewSize);
		}

		/// Radius (world meters) of the open clearing carved around each colonist's landing spot.
		/// The party ring plus the widest crown's reach (a veteran oak, 4.9 m across at scale 1.2),
		/// so no tree left standing hides a colonist under its crown at landing.
		static constexpr float kLandingClearRadius = 4.5F;
		/// A party stands on a ring this far from the clearing center.
		static constexpr float kPartyRingRadius = 1.5F;
		/// Members never land closer than this, center to center (agent radius 0.3 m).
		static constexpr float kPartyMinSeparation = 0.8F;
		/// Every spawn point is walkable with this much clear ground around it: an agent's disc.
		static constexpr float kSpawnClearance = 0.3F;

		/// Turn the raw drop point into guaranteed-clear, on-mesh spawns for a crew of `crewSize`:
		///  1. pick the points on the ground nav mesh (the chunks' water rings, no entities):
		///     the clearing center is the nearest spot to the drop whose whole party ring stands on
		///     clear ground, so the ring never straddles a shore, and each member's point is clear
		///     ground of its own, kPartyMinSeparation from the others;
		///  2. clear the placed entities within kLandingClearRadius of every point, which the nav mesh
		///     takes out before groupSpawnPoints returns, so the crew drops onto open ground.
		[[nodiscard]] ecs::NavigationSystem::GroupSpawn
		prepareLandingClearing(world::WorldPoint rawSpawn, size_t crewSize, ecs::NavigationSystem& navSystem) {
			ecs::NavigationSystem::GroupSpawn landing = navSystem.groupSpawnPoints(
				rawSpawn,
				crewSize,
				kPartyRingRadius,
				kPartyMinSeparation,
				kSpawnClearance,
				[this](const ecs::NavigationSystem::GroupSpawn& spawn) {
					clearLandingArea(spawn.center, kLandingClearRadius);
					for (const world::WorldPoint& p : spawn.points) {
						if (world::distanceMeters(spawn.center, p) > kLandingClearRadius - kSpawnClearance) {
							clearLandingArea(p, kLandingClearRadius);
						}
					}
				}
			);
			if (landing.center != rawSpawn) {
				LOG_INFO(
					Game,
					"Landing: drop %s -> clearing center %s",
					ecs::pointText(rawSpawn).c_str(),
					ecs::pointText(landing.center).c_str()
				);
			}
			return landing;
		}

		/// Remove every placed entity (trees, rocks, ...) within `radius` of `center` so the spawn
		/// drops into an open clearing. Entities near the radius can straddle a chunk boundary, so we
		/// gather from every chunk the clearing circle overlaps, not just the spawn chunk. They leave
		/// the placement index, the one source the navmesh and the renderer read: the renderer bakes
		/// the sub-regions that lost a static again by itself.
		void clearLandingArea(world::WorldPoint center, float radius) {
			// Copy out each in-radius entity first: removeEntity mutates the index, which would
			// invalidate the query's pointers mid-loop.
			struct Victim {
				world::ChunkCoordinate chunk;
				std::string			   defName;
				world::WorldPoint	   point;
			};
			std::vector<Victim> victims;
			for (const assets::PlacementExecutor::PlacedHit& hit : m_placementExecutor->placedNear(center, radius)) {
				victims.push_back({hit.chunk, hit.entity->defName, hit.point});
			}
			size_t								 removed = 0;
			std::vector<world::ChunkCoordinate> touched;
			for (const Victim& victim : victims) {
				if (m_placementExecutor->removeEntity(victim.chunk, victim.point, victim.defName)) {
					++removed;
				}
				if (std::find(touched.begin(), touched.end(), victim.chunk) == touched.end()) {
					touched.push_back(victim.chunk);
				}
			}
			const size_t touchedChunks = touched.size();

			LOG_INFO(
				Game,
				"Landing: cleared %zu ent(s) within %.1f m of %s across %zu chunk(s)",
				removed,
				radius,
				ecs::pointText(center).c_str(),
				touchedChunks
			);
		}

		/// Spawn a new colonist entity at the given position.
		ecs::EntityID spawnColonist(world::WorldPoint newPosition, const std::string& newName) {
			auto entity = ecsWorld->createEntity();
			const assets::CreatureEntry* human = entries.findCreature(ecs::kHumanDefinition);

			ecs::setPosition(*ecsWorld, entity, newPosition);
			// He lands facing the viewer: a heading down the screen.
			ecsWorld->addComponent<ecs::Rotation>(entity, ecs::Rotation{std::numbers::pi_v<float> / 2.0F});
			ecsWorld->addComponent<ecs::Velocity>(entity, ecs::Velocity{{0.0F, 0.0F}});
			ecs::MovementTarget movement{.active = false};
			if (human != nullptr && human->walkSpeed) {
				movement.speed = *human->walkSpeed;
			}
			ecsWorld->addComponent<ecs::MovementTarget>(entity, movement);
			ecsWorld->addComponent<ecs::AnimationState>(entity, ecs::AnimationState{}); // Clip phase and eased turn
			ecsWorld->addComponent<ecs::Appearance>(entity, ecs::Appearance{std::string(ecs::kHumanDefinition), 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			ecsWorld->addComponent<ecs::Colonist>(entity, ecs::Colonist{newName});
			ecs::joinColony(*ecsWorld, entity);
			ecsWorld->addComponent<ecs::NeedsComponent>(entity, ecs::NeedsComponent(needLevels));
			ecsWorld->getSystem<ecs::MoodSystem>().startMood(entity);

			// Roll attributes, traits, the body, what he wears, and his hair from one generator seeded per entity, so
			// colonists vary deterministically. Each is rolled after the ones before it, so it changes none of them.
			std::mt19937		  colonistRng(static_cast<uint32_t>(entity));
			const ecs::Attributes attributes = ecs::rollAttributes(*colonistRules.attributes, colonistRng);
			ecsWorld->addComponent<ecs::Attributes>(entity, attributes);
			ecsWorld->addComponent<ecs::Traits>(entity, ecs::rollTraits(*colonistRules.traits, colonistRng));
			if (const assets::AssetDefinition* figure = assets::AssetRegistry::Get().getDefinition(std::string(ecs::kHumanDefinition));
				figure != nullptr && figure->figure != nullptr) {
				ecs::Body body = ecs::rollBody(*figure->figure, colonistRng);
				ecsWorld->addComponent<ecs::Worn>(entity, ecs::rollWorn(*figure->figure, assets::AssetRegistry::Get(), colonistRng));
				ecs::rollHair(*figure->figure, body, colonistRng);
				ecsWorld->addComponent<ecs::Body>(entity, body);
			}

			// Carry weight scales with Strength (an average colonist lands at the prior 35kg).
			auto inventory = ecs::Inventory::createForColonist();
			inventory.carryCapacityKg = ecs::Attributes::carryCapacityKg(attributes.strength);
			ecsWorld->addComponent<ecs::Inventory>(entity, std::move(inventory));
			ecsWorld->addComponent<ecs::Knowledge>(entity, ecs::Knowledge{});
			ecs::Memory& memory = ecsWorld->addComponent<ecs::Memory>(entity, ecs::Memory{.owner = entity});
			if (human != nullptr && human->sightRadius) {
				memory.sightRadius = *human->sightRadius;
			}
			ecsWorld->addComponent<ecs::Task>(entity, ecs::Task{});
			ecsWorld->addComponent<ecs::DecisionTrace>(entity, ecs::DecisionTrace{});
			ecsWorld->addComponent<ecs::SourceReachMemo>(entity, ecs::SourceReachMemo{});
			ecsWorld->addComponent<ecs::Action>(entity, ecs::Action{});
			ecsWorld->addComponent<ecs::AgentRadius>(entity, ecs::AgentRadius{});

			// Add skills with default starting values
			// Skills range 0-20 (see SkillLevels in Skills.h)
			ecs::Skills skills;
			skills.setLevel("Farming", 3.0F);	   // Novice farmer
			skills.setLevel("Crafting", 2.0F);	   // Novice crafter
			skills.setLevel("Construction", 1.0F); // Barely trained builder
			// Medicine: 0 (untrained) - omitted from map
			ecsWorld->addComponent<ecs::Skills>(entity, std::move(skills));

			const glm::dvec2 inChunk = newPosition.metersInChunk();
			LOG_INFO(
				Game,
				"Spawned colonist '%s' in chunk (%d, %d) at (%.1f, %.1f)",
				newName.c_str(),
				newPosition.chunk().column(),
				newPosition.chunk().row(),
				inChunk.x,
				inChunk.y
			);
			return entity;
		}

		/// Hands over the chunks placed since the last frame and queues placement jobs for newly generated ones,
		/// cancelling those of chunks that unloaded and dropping their placement data.
		void processNewChunks() {
			m_asyncProcessor->update();
			placeHerds();
		}

		/// The loaded ground as herd placement asks about it: a point of a chunk not loaded is no biome and no footing.
		ecs::HerdGround herdGround() const {
			const auto readyChunk = [this](world::WorldPoint point) {
				return m_chunkManager->getChunk(point.chunk());
			};
			return ecs::HerdGround{
				.biomeAt =
					[readyChunk](world::WorldPoint point) {
						const world::Chunk* chunk = readyChunk(point);
						if (chunk == nullptr) {
							return world::Biome::Count;
						}
						const glm::dvec2 inChunk = point.metersInChunk();
						const auto		 tile = [](double meters) {
							  return static_cast<uint16_t>(std::clamp(std::floor(meters), 0.0, static_cast<double>(world::kChunkSize - 1)));
						};
						return chunk->getTile(tile(inChunk.x), tile(inChunk.y)).primaryBiome;
					},
				.standable =
					[readyChunk](world::WorldPoint point) {
						const world::Chunk* chunk = readyChunk(point);
						return chunk != nullptr && !chunk->isInsideWater(point);
					},
			};
		}

		/// Puts down the herds of every chunk placed since the last call, once a session (ecs::HerdChunks).
		void placeHerds() {
			const auto& navigation = ecsWorld->getSystem<ecs::NavigationSystem>();
			for (const world::ChunkCoordinate& coord : herdChunks.fresh(herdChanges->take())) {
				const world::Chunk* chunk = m_chunkManager->getChunk(coord);
				if (chunk == nullptr) {
					continue;
				}
				herdChunks.record(coord);
				const std::vector<ecs::HerdAnimal> animals = ecs::herdsInChunk(entries, coord, chunk->worldSeed(), herdGround());
				for (const ecs::HerdAnimal& animal : animals) {
					// On meshed ground the animal stands on the nearest walkable point (not inside a trunk); off it, only
					// the water check holds until its ground is meshed.
					std::optional<world::WorldPoint> footing = animal.point;
					if (navigation.inSimArea(animal.point)) {
						footing = navigation.nearestPathablePoint(animal.point);
					}
					if (footing) {
						wildAnimals.spawn(*ecsWorld, animal.creature, *footing);
					}
				}
				if (!animals.empty()) {
					LOG_DEBUG(Game, "Herds: %zu animal(s) in chunk (%d, %d)", animals.size(), coord.column(), coord.row());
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

		/// Re-package an INSTALLED furniture item (a storage container, say) so it can be moved, then drive the
		/// existing relocation flow. Re-adds Packaged (targetPosition nullopt = awaiting the player's spot pick) and
		/// immediately enters placement mode. A storage container's Inventory rides along untouched -- contents survive the move
		/// (RimWorld-style). Once the player picks the spot, the placing work carries and installs it (Packaged
		/// removed, navmesh reclaims the old footprint via the entity-move path).
		void handleMoveFurniture() {
			const auto& sel = m_selectionSystem->current();
			auto*		furnitureSel = std::get_if<world_sim::FurnitureSelection>(&sel);
			if (furnitureSel == nullptr) {
				LOG_WARNING(Game, "Cannot move furniture: no furniture selected");
				return;
			}
			// Only installed furniture is movable here; an already-packaged one uses the Place flow.
			if (furnitureSel->isPackaged || ecsWorld->hasComponent<ecs::Packaged>(furnitureSel->entityId)) {
				LOG_WARNING(Game, "Cannot move furniture: entity %u is already packaged", static_cast<uint32_t>(furnitureSel->entityId));
				return;
			}

			// Re-package in place: nullopt target = awaiting the player's spot pick. Inventory stays put.
			ecs::package(*ecsWorld, furnitureSel->entityId, ecs::Packaged{std::nullopt, false});

			// Reuse the exact relocation pipeline a packaged item's [Place] button uses.
			orderTool.leave();
			m_placementSystem->beginRelocation(furnitureSel->entityId, furnitureSel->defName);
			LOG_INFO(
				Game,
				"Re-packaged installed furniture '%s' (entity %u) for move - awaiting placement",
				furnitureSel->defName.c_str(),
				static_cast<uint32_t>(furnitureSel->entityId)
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
				[this, colonist]() {
					if (!ecsWorld->isAlive(colonist)) {
						return;
					}
					m_selectionSystem->selectColonist(colonist);
					if (const auto* location = ecsWorld->getComponent<ecs::Location>(colonist)) {
						m_camera->setCenter(location->point);
					}
				}
			);
		}

		/// Handle recipe queue request from crafting station UI.
		/// Adds a crafting job to the selected station's WorkQueue.
		void handleQueueRecipe(const std::string& recipeDefName, uint32_t quantity) {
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
			workQueue->addJob(recipeDefName, quantity);
			LOG_INFO(Game, "Queued recipe '%s' x%u at station '%s'", recipeDefName.c_str(), quantity, stationSel->defName.c_str());
		}

		/// Handle cancel job request from crafting dialog.
		/// Removes a job from the crafting dialog's station WorkQueue.
		void handleCancelJob(const std::string& recipeDefName) {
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
			workQueue->removeJob(recipeDefName);
			LOG_INFO(Game, "Canceled job '%s' at station '%s'", recipeDefName.c_str(), stationSel->defName.c_str());
		}

		/// From the hips to the head or the feet of the tallest colonist, lying down.
		static constexpr float kSleeperRadius = 0.95F;

		/// What a ground drop keeps off and spaces around: every construction site, every pile and
		/// set-down crate (footprints from the shared layouts, so spacing matches what's drawn), and every sleeper. Only
		/// a pile of `dropDef` off the sites can take a top-up; an empty `dropDef` tops up nothing.
		struct GroundSurvey {
			std::vector<ecs::FootprintBounds> sites;
			std::vector<ecs::GroundOccupant>  occupants;
			std::vector<ecs::ResourceStack*>  stacks; // the piles' stacks, in occupants' order
			float							  dropRadius = 0.0F; // `dropDef`'s full-pile footprint at scale 1

			[[nodiscard]] bool onSite(world::WorldPoint p) const { return ecs::anyFootprintContains(sites, p); }
		};

		/// Every construction site (ecs::constructionSiteFootprints): what a ground drop keeps off and
		/// what furniture is never set up on.
		std::vector<ecs::FootprintBounds> constructionSites() const {
			return m_drawingSystem ? ecs::constructionSiteFootprints(m_drawingSystem->world()) : std::vector<ecs::FootprintBounds>{};
		}

		GroundSurvey surveyGround(const std::string& dropDef) {
			auto& registry = assets::AssetRegistry::Get();

			// Computed at each pile's own scale, from the pile layout itself.
			std::unordered_map<std::string, std::pair<cedar::Rect, worldview::PileItem>> layoutInputsByDef;
			auto pileRadius = [&](const std::string& pileDef, float scale) {
				auto it = layoutInputsByDef.find(pileDef);
				if (it == layoutInputsByDef.end()) {
					it = layoutInputsByDef
							 .emplace(
								 pileDef,
								 std::make_pair(
									 worldview::templateBounds(registry.getTemplate(pileDef, {})), worldview::pileItem(registry.getDefinition(pileDef))
								 )
							 )
							 .first;
				}
				return worldview::pileFootprintRadius(it->second.first, scale, it->second.second);
			};

			GroundSurvey survey;
			survey.sites = constructionSites();

			// Every pile and crate, not a radius around the drop: the spiral has no fixed reach, so
			// any cutoff could leave out something a crowded drop ends up next to.
			for (auto [entity, location, appearance, stack] : ecsWorld->view<ecs::Location, ecs::Appearance, ecs::ResourceStack>()) {
				const bool topUpTarget = !dropDef.empty() && appearance.defName == dropDef && !survey.onSite(location.point);
				survey.occupants.push_back({location.point, pileRadius(appearance.defName, appearance.scale), stack.quantity, topUpTarget});
				survey.stacks.push_back(&stack);
			}
			for (auto [entity, location, packaged] : ecsWorld->view<ecs::Location, ecs::Packaged>()) {
				if (packaged.beingCarried) {
					continue;
				}
				const world::Frame frame = world::Frame::at(location.point);
				survey.occupants.push_back(
					{frame.point(worldview::packagedFootprintCenter(frame.meters(location.point))), worldview::kPackagedFootprintRadius, 0, false}
				);
			}
			// A creature asleep on open ground lies across it, his hips where he stood. One in a bed is drawn there.
			for (auto [entity, location, action] : ecsWorld->view<ecs::Location, ecs::Action>()) {
				if (action.asleep() && !ecs::creaturePose(*ecsWorld, entity).point.has_value()) {
					survey.occupants.push_back({location.point, kSleeperRadius, 0, false});
				}
			}
			if (!dropDef.empty()) {
				survey.dropRadius = pileRadius(dropDef, 1.0F);
			}
			return survey;
		}

		/// Destroy the queued entities, then land the queued drops. Systems and input handlers queue both
		/// rather than destroy or spawn mid-iteration, which would swap-and-pop or reallocate the component
		/// pools under a live view. DeferredEditsSystem calls this inside the tick, after NavigationSystem has
		/// joined its patch job and before endTick starts the next, so a drop's nav probes never wait for one.
		/// Removals go first: a pile drained this tick must be gone before a drop could top it up.
		void drainDeferredEdits() {
			if (!m_pendingEntityRemoval.empty()) {
				for (ecs::EntityID entity : m_pendingEntityRemoval) {
					// Drop control if the controlled colonist is being destroyed, so a recycled
					// entity index can't later resolve m_controlledColonist to a different live entity.
					if (entity == m_controlledColonist) {
						m_controlledColonist = 0;
						m_moveMarkerTtl = 0.0F;
					}
					ecs::destroyWorldEntity(*ecsWorld, entity);
				}
				m_pendingEntityRemoval.clear();
			}

			// Crafted furniture lands as a crate set down by the station; a loose drop routes through
			// dropResourcePiles (merge, then stack-capped split). Each crate is surveyed after the one
			// before it is down, so a run of them sits side by side.
			if (!m_pendingSpawns.empty()) {
				for (const PendingSpawn& spawn : m_pendingSpawns) {
					if (spawn.packaged) {
						m_placementSystem->spawnCrate(spawn.defName, spawn.at, surveyGround({}).occupants);
					} else {
						dropResourcePiles(spawn.defName, spawn.at, spawn.fallback, spawn.quantity);
					}
				}
				m_pendingSpawns.clear();
			}
		}

		/// Lay `quantity` x `defName` on the ground at `at` as loose, haulable ResourceStack piles
		/// (not Packaged). Same-def piles near the spot are topped up to the item's stackSize first,
		/// then the rest spawns as new stack-capped piles on walkable spots (isValidPosition) off every
		/// construction site and clear of every pile and packaged crate around, searched outward from
		/// `at`, then from `fallback` (resourcePileDrops). No def / no itemProperties means unbounded
		/// -> one pile. The SINGLE loose-drop path: every sim drop callback, the cancelled site's
		/// salvage, and the dev `give where=loose` route through it.
		void dropResourcePiles(const std::string& defName, world::WorldPoint at, world::WorldPoint fallback, uint32_t quantity) {
			auto&		   registry = assets::AssetRegistry::Get();
			const auto*	   def = registry.getDefinition(defName);
			const uint32_t cap = (def != nullptr && def->itemProperties.has_value()) ? def->itemProperties->stackSize : UINT32_MAX;

			const GroundSurvey survey = surveyGround(defName);
			const auto		   onSite = [&survey](world::WorldPoint p) { return survey.onSite(p); };
			const auto&		   nav = ecsWorld->getSystem<ecs::NavigationSystem>();
			// In the room the goods are dropped in, or came from.
			const auto		   acrossFromSpot = m_placementSystem->acrossBuiltWalls(at);
			const auto		   acrossFromSource = m_placementSystem->acrossBuiltWalls(fallback);
			const auto		   isGround = [&](world::WorldPoint p) { return nav.isValidPosition(p) && (!acrossFromSpot(p) || !acrossFromSource(p)); };
			const auto plan = ecs::resourcePileDrops(cap, quantity, at, survey.dropRadius, survey.occupants, isGround, onSite, fallback);
			for (const auto& [index, added] : plan.topUps) {
				survey.stacks[index]->quantity += added;
			}
			const uint32_t defNameId = registry.getDefNameId(defName);
			for (const auto& [pos, qty] : plan.spawns) {
				ecs::makeLoosePile(*ecsWorld, m_placementSystem->spawnEntity(defName, pos, 0), defNameId, pos, qty);
			}
			LOG_INFO(
				Game,
				"Dropped %u x '%s' at %s: topped up %zu piles, spawned %zu",
				quantity,
				defName.c_str(),
				ecs::pointText(at).c_str(),
				plan.topUps.size(),
				plan.spawns.size()
			);
		}

		/// Where a packaged item a colonist sets down at his feet (`at`) goes (PlacementSystem::crateSetDownSpot).
		world::WorldPoint packageSetDownSpot(world::WorldPoint at) { return m_placementSystem->crateSetDownSpot(at, surveyGround({}).occupants); }

		/// A removal a demolition order or Cancel dropped: its order entity goes to the deferred destroy.
		void despawnCancelledRemoval(ecs::EntityID order) {
			if (order != ecs::kInvalidEntity) {
				m_pendingEntityRemoval.push_back(order);
			}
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
		/// callback removes the topology; a blueprint no work has gone into goes at the next construction tick.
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
				.entries = entries,
				.registry = assets::AssetRegistry::Get(),
				.marks = ecsWorld->getSystem<ecs::MarkSystem>().registry(),
				.sight = world_sim::PlayerSight::of(*ecsWorld),
				.sightings = &huntSightings,
			};
		}

		/// The hunted creatures out of sight whose held badge is under `at` (logical px), nearest first.
		[[nodiscard]] std::vector<ecs::EntityID> heldBadgesUnder(glm::vec2 at, int logicalWidth, int logicalHeight) {
			return huntSightings.heldBadgesUnder(
				at,
				{.camera = *m_camera, .viewportW = logicalWidth, .viewportH = logicalHeight, .pixelsPerMeter = kPixelsPerMeter, .uiScale = ui().getScale()},
				*ecsWorld, world_sim::PlayerSight::of(*ecsWorld)
			);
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
			const world_sim::OrderBox	box = world_sim::OrderBox::between(*anchor, pointerWorld);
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
				plan = world_sim::planDrag(*orderTool.current(), ctrl, world_sim::orderThingsIn(from, world_sim::OrderBox::between(released->press, point)));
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
				ecsWorld->getSystem<ecs::MarkSystem>().registry(), plan, ecsWorld->getSystem<ecs::TimeSystem>().simulationSeconds()
			);
		}

		std::unique_ptr<world::ChunkManager>		 m_chunkManager;
		std::unique_ptr<world::TerrainSpeeds>		 m_terrainSpeeds; // reads m_chunkManager, so declared after it
		std::unique_ptr<world::WorldCamera>			 m_camera;
		std::vector<ecs::PlayerVisibilitySystem::SeenBox> seenBoxes;
		// The mood episode markers, which keep when each burst was first drawn so its flash lasts in real time.
		world_sim::EpisodeMarkers episodeMarkers;
		// The mark badges, which keep each marked thing's top, and where the player last saw each hunted creature.
		world_sim::MarkMarkers	  markMarkers;
		world_sim::HuntSightings huntSightings;
		// The sprite boxes the episode markers, the hunt badges, and a drag's creature badge read a figure's top from.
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
		// Planet forwarded from GameWorldState for the /api/state?what=landing readback.
		std::shared_ptr<const worldgen::GeneratedWorld> m_planet;
		worldgen::LandingSite							landingSite;
		// The landing's origin on the grid, and the dev coordinates' anchor set to it for the session.
		world::WorldPoint						landingPoint;
		std::optional<world_sim::DevLanding>	devLanding;
		// Where planet time 0 is in the orbit, from the landing; the TimeSystem's clock starts there.
		worldgen::ClockStart clockStart;
		// The colony: home anchor for the session. Single source of truth for the colony
		// origin (the cleared, on-mesh clearing center), set once at landing. Read by the
		// camera-home sync and pushed to AIDecisionSystem for the off-mesh recovery snap.
		ecs::Colony m_colony;
		// Crew assembled in PartySelect, forwarded through GameWorldState.
		// Empty -> single default colonist.
		std::vector<world_sim::PartyMember>				   m_party;
		// The thought types ThoughtSystem creates from, and the vocabulary their conditions are written in.
		// Declared before ecsWorld, so the systems that read them are destroyed first.
		ecs::ColonistRules								   colonistRules;
		// The action entries ActionSystem's factories and AIDecisionSystem's hands rule read. Declared before
		// ecsWorld, like the rules.
		ecs::ActionEntries									actionEntries;
		// The behavior library, its chains resolved for the runner, its rows' conditions compiled against the rules'
		// vocabulary, and the one query evaluator the decision and the runner share. Declared before ecsWorld, which
		// holds handles into them.
		assets::EntryLibrary								entries;
		ecs::ChainEntries									chainEntries;
		conditions::RowConditions							rowConditions;
		// The human's need levels, drains, and mood costs, which each spawned colonist's needs are built from.
		ecs::NeedLevels										needLevels;
		// The wild creatures, which placeHerds and the dev spawn verb spawn.
		ecs::WildAnimals									wildAnimals;
		// The chunks whose herds were placed this session, and the chunk changes placeHerds reads them from.
		ecs::HerdChunks										herdChunks;
		std::shared_ptr<world::ChunkChanges>				herdChanges;
		std::unique_ptr<queries::QueryEvaluator>			queryEvaluator;
		std::unique_ptr<worldview::ChunkRenderer>		   m_renderer;
		std::unique_ptr<worldview::EntityRenderer>		   m_entityRenderer;
		// How built walls are drawn; short walls when a game starts, never saved (walls-with-height 10.1).
		worldview::WallLook								   m_wallLook = worldview::WallLook::ShortWalls;
		std::unique_ptr<worldview::VisibilityCoverRenderer> m_visibilityCover;
		worldview::NightShade								nightShade;
		// The rooms' areas as triangles, for the rooms overlay and the enclosed shade.
		worldview::RoomFillCache							roomFills;
		worldview::RoomShadeRenderer						roomShade;
		float												frameSeconds = 0.0F; // the last update's, for the cover's stop
		std::unique_ptr<assets::PlacementExecutor>		   m_placementExecutor;
		std::unique_ptr<world_sim::GameUI>				   gameUI;

		// ECS World containing all dynamic entities
		std::unique_ptr<ecs::World> ecsWorld;

		// Async chunk processor (shared implementation with GameLoadingScene)
		std::unique_ptr<assets::AsyncChunkProcessor> m_asyncProcessor;

		// Starts the background build of the selection silhouettes, the loaded world's placed templates first, once the
		// world is loaded and drawing, so the builds never compete with the load (AssetRegistry::prewarmSilhouettes).
		void requestSilhouettes() {
			const auto			  start = Clock::now();
			std::vector<uint32_t> placed;
			for (const world::ChunkCoordinate& coord : m_chunkManager->placedChunks()) {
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

		// Scroll accumulator for smooth zoom on high-precision input devices (Magic Mouse, trackpad)
		// Accumulates fractional scroll deltas and triggers zoom only when threshold is crossed
		float m_scrollAccumulator = 0.0F;
		float m_pendingScroll = 0.0F; // wheel the ui didn't take, since the last update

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

		// World interaction subsystems (extracted from GameScene)
		std::unique_ptr<world_sim::PlacementSystem>		  m_placementSystem;
		std::unique_ptr<world_sim::SelectionSystem>		  m_selectionSystem;
		std::unique_ptr<world_sim::DrawingSystem>		  m_drawingSystem;
		std::unique_ptr<world_sim::RoomOverlay>			  m_roomOverlay;
		std::unique_ptr<world_sim::TerrainPolygonOverlay> m_terrainPolygonOverlay;
		std::unique_ptr<world_sim::NavOverlay>			  m_navOverlay;
		std::unique_ptr<world_sim::VisionOverlay>		  m_visionOverlay;

		// Dev/test command + state-readback surface (/api/dev, /api/state) and the camera
		// control. Dev-only; constructed after the systems above exist, registered while
		// the scene is on the stack.
		std::unique_ptr<world_sim::DevCommandHandler> m_devHandler;
		std::vector<app::DevServer::Registration>	  m_devRegistrations;

		// Entities queued for destruction, drained by drainDeferredEdits so we
		// never destroyEntity mid-view-iteration (deconstruct callback, demolish).
		std::vector<ecs::EntityID> m_pendingEntityRemoval;

		// Drops requested from inside a system's view loop (a colonist stows a held tool to free
		// its hands, a fell drops its uncarried remainder, crafted furniture comes off a station).
		// spawnEntity grows the component pools, which would reallocate and dangle the live view's
		// bound refs -- so the callbacks ENQUEUE here and the real spawn happens at the drain,
		// in drainDeferredEdits, after the removal drain. `packaged` is crafted furniture
		// only (a crate set down from `at`); loose drops route through dropResourcePiles.
		struct PendingSpawn {
			std::string		  defName;
			world::WorldPoint at;
			uint32_t		  quantity = 0; // resource-pile count; unused for packaged items
			bool			  packaged = false;
			// A loose drop's fallback: where the goods came from (DropResourceCallback).
			world::WorldPoint fallback;
		};
		std::vector<PendingSpawn> m_pendingSpawns;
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
