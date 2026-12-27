#include "GameUI.h"

#include "scenes/game/world/selection/LiveSelection.h"
#include "scenes/shared/SalalUi.h"

#include <ecs/ColonyMembership.h>
#include <world/rendering/DrawnMovers.h>
#include <world/coordinates/Frame.h>
#include <cedar/primitives/Primitives.h>
#include <sitka/Context.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kEdge = 12.0F;			  // the HUD's distance from the viewport's edges
		constexpr float kRightStackTop = 60.0F;	  // just below the top bar
		constexpr float kDockBottom = 12.0F;	  // the gameplay bar's distance from the bottom
		// Under the other panels: the dock, whose box spans the bottom edge under the corner ones, and the debug readout,
		// which is in the room the left column's box leaves beside the roster. Only a box's children take the pointer.
		constexpr int kUnderLayer = -1;
		// A colonist's panel on its Needs tab, where a selection opens it, with any two of his name, what lowers his mood
		// and his task on two lines. The roster never takes this room, so selecting and deselecting move nothing in it.
		constexpr float kColonistPanelHeight = 380.0F;
		constexpr float kRosterLeastHeight = 100.0F; // two cards, whatever is open under them
		// Toasts stack up from the bottom right, above the zoom column, which owns the corner.
		constexpr float		  kToastBottom = 130.0F;
		constexpr std::size_t kMostToasts = 5;

		sitka::Layout absolute(sitka::Inset inset) {
			return {.position = sitka::Position::Absolute, .inset = inset};
		}

		sitka::Layout stack(sitka::Inset inset, sitka::AlignItems align, float gap) {
			return {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Column,
				.gap = gap,
				.alignItems = align,
				.position = sitka::Position::Absolute,
				.inset = inset,
			};
		}

	} // namespace

	GameUI::GameUI(const Args& args)
		: root(args.root),
		  onSelectionCleared(args.onSelectionCleared),
		  lockedInWarning(LockedInWarning::Args{
			  .show =
				  [this, goTo = args.onGoToColonist](ecs::EntityID first, const std::string& names, std::function<void()> onDismissed) {
					  showStandingWarning("Locked in", names, [goTo, first] { goTo(first); }, std::move(onDismissed));
				  },
			  .takeDown = [this] { takeDownStandingWarning(); },
		  }) {
		const sitka::Theme& theme = root.get()->getContext()->getTheme();
		// The HUD is the pointer's and the hotkeys': a click leaves no focus in it for Space or Enter to
		// press again. The dialogs opened from it are their own, and take focus as ever.
		root.get()->setDescendantsFocusable(false);

		topBar = root.addChild<TopBar>({
			.id = "top_bar",
			.layout = absolute({.top = 0.0F, .left = 0.0F}),
			.onPause = args.onPause,
			.onSpeedChange = args.onSpeedChange,
			.onMenuClick = args.onMenuClick,
		});
		// Beside the roster's top: no panel is anchored there, so a selection's panel or an open popup never lands on the
		// readout.
		debugOverlay = root.addChild<DebugOverlay>({
			.id = "debug_overlay",
			.layout = absolute({.top = TopBar::kHeight + kEdge, .left = kEdge + ColonistListView::kWidth + kEdge}),
			.zIndex = kUnderLayer,
		});
		zoomControlPanel = root.addChild<ZoomControlPanel>({
			.id = "zoom_panel",
			.layout = absolute({.right = kEdge, .bottom = kEdge}),
			.onZoomIn = args.onZoomIn,
			.onZoomOut = args.onZoomOut,
			.onZoomReset = args.onZoomReset,
		});

		// The bottom middle, top down: the key guide and the construction strip while a drawing tool is
		// active, then the gameplay bar.
		sitka::Ref<sitka::Component> dock = root.addChild<sitka::Component>({
			.id = "bottom_dock",
			.layout =
				stack({.right = 0.0F, .bottom = kDockBottom, .left = 0.0F}, sitka::AlignItems::Center, theme.get(tokens::spacing::space1)),
			.zIndex = kUnderLayer,
		});
		keyGuide = dock.addChild<DrawingKeyGuide>({.id = "key_guide", .onOpen = args.onKeyGuideOpened});
		configStrip = dock.addChild<ConstructionConfigStrip>({
			.id = "construction_config_strip",
			.onDrawingModeSelected = args.onDrawingModeSelected,
			.onMaterialSelected = args.onConstructionMaterialSelected,
			.onThicknessSelected = args.onConstructionThicknessSelected,
			.onOpeningThicknessSelected = args.onOpeningThicknessSelected,
			.onSubtractToggled = args.onSubtractToggled,
		});
		gameplayBar = dock.addChild<GameplayBar>({
			.id = "gameplay_bar",
			.onOrderSelected = args.onOrderSelected,
			.onProductionSelected = args.onProductionSelected,
			.onStructureSelected = args.onStructureSelected,
			.onWork = [this] { showWorkPriorities(); },
			.onConditions = [this] { showConditions(); },
			.onOutfits = [this] { showOutfits(); },
			.onRoomsToggle = args.onRoomsToggle,
			.onWallViewStep = args.onWallViewStep,
		});

		// The left, from the top bar to the bottom: the roster, then the bottom left's panels. The roster scrolls in the
		// room they leave.
		sitka::Layout columnLayout = stack({.top = TopBar::kHeight + kEdge, .bottom = 0.0F, .left = kEdge}, sitka::AlignItems::Start, 0.0F);
		columnLayout.justifyContent = sitka::JustifyContent::SpaceBetween;
		sitka::Ref<sitka::Component> left = root.addChild<sitka::Component>({.id = "left_column", .layout = columnLayout});
		colonistList = left.addChild<ColonistListView>({
			.id = "colonist_list",
			.margin = {0.0F, 0.0F, kEdge, 0.0F},
			.onColonistSelected = args.onColonistSelected,
			.onColonistFollowed = args.onColonistFollowed,
		});

		// The task list, while it's open, on the selected entity's panel. The task list is the one that gives way where the
		// two would leave the roster less than its least.
		bottomLeft = left.addChild<sitka::Component>({
			.id = "bottom_left",
			.minSize = {EntityInfoView::kWidth, kColonistPanelHeight},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .alignItems = sitka::AlignItems::Start,
				 .justifyContent = sitka::JustifyContent::End,
				 .flexShrink = 0.0F},
		});
		taskListPanel = bottomLeft.addChild<TaskListView>({.id = "task_list", .visible = false, .onClose = [this] { toggleTaskList(); }});
		infoPanel = bottomLeft.addChild<EntityInfoView>({
			.id = "entity_panel",
			.layout = {.flexShrink = 0.0F},
			.onClose =
				[this] {
					if (onSelectionCleared) {
						onSelectionCleared();
					}
				},
			.onDetails =
				[this] {
					if (selectedColonistId != 0) {
						showColonistDetails(selectedColonistId);
					}
				},
			.onToggleControl = args.onColonistControlToggle,
			.onGoTo = args.onColonistFollowed, // the roster's double-click follow
			.onPriorities = [this](ecs::EntityID colonist) { showWorkPriorities(colonist); },
			.onOpenCraftingDialog = args.onOpenCraftingDialog,
			.onPlace = args.onPlaceFurniture,
			.onCancelInstall = args.onCancelInstall,
			.onMoveFurniture = args.onMoveFurniture,
			.onOpenStorageConfig = args.onOpenStorageConfig,
			.onOpenStorageContents =
				[this](ecs::EntityID container, const std::string& containerDefName, const std::string& itemDefName) {
					showStorageContents(container, containerDefName, itemDefName);
				},
			.queryResources = args.queryResources,
			.onDemolishFoundation = args.onDemolishFoundation,
			.onDemolishBuilding = args.onDemolishBuilding,
			.onModifyFoundation = args.onModifyFoundation,
			.onDemolishWallSegment = args.onDemolishWallSegment,
			.onDemolishOpening = args.onDemolishOpening,
			.onDoorSetting = args.onDoorSetting,
			.onCancelRemoval = args.onCancelRemoval,
			.markOrders = args.markOrders,
			.onOwnerChosen = args.onOwnerChosen,
			.onWearerChosen = args.onWearerChosen,
			.onCommunalChosen = args.onCommunalChosen,
			.onSelected = args.onSelected,
		});

		// The right: the minimap, the resources and the global task list, restacking as they grow.
		sitka::Ref<sitka::Component> right = root.addChild<sitka::Component>({
			.id = "right_stack",
			.layout = stack(
				{.top = kRightStackTop, .right = theme.get(tokens::spacing::space3)},
				sitka::AlignItems::End,
				theme.get(tokens::spacing::space2)
			),
		});
		minimapPanel = right.addChild<RegionMinimapPanel>({.id = "region_minimap"});
		resourcesPanel = right.addChild<ResourcesPanel>({.id = "resources_panel"});
		globalTaskList = right.addChild<GlobalTaskListView>({.id = "global_task_list"});

		toastStack = sitka::ToastStack::open(
			*root.get(),
			{.id = "toast_stack",
			 .anchor = sitka::ToastAnchor::BottomRight,
			 .spacing = 8.0F,
			 .inset = {16.0F, 20.0F, kToastBottom, 16.0F},
			 .maxToasts = kMostToasts,
			 .toastWidth = 300.0F}
		);

		colonistDetailsDialog = std::make_unique<ColonistDetailsDialog>(ColonistDetailsDialog::Args{
			.traits = args.traits,
			.onClose = [this] { hideColonistDetails(); },
			.onWorkPriorities = [this](ecs::EntityID colonist) { showWorkPriorities(colonist); },
			.onConditions = [this](ecs::EntityID colonist) { showConditions(colonist); },
		});
		craftingDialog = std::make_unique<CraftingDialog>(CraftingDialog::Args{
			.onClose = [this] { hideCraftingDialog(); }, .onQueueRecipe = args.onQueueRecipe, .onCancelJob = args.onCancelJob
		});
		storageConfigDialog = std::make_unique<StorageConfigDialog>(StorageConfigDialog::Args{
			.onClose = [this] { hideStorageConfigDialog(); },
			.onNotify = [this](
							const std::string& title, const std::string& message
						) { pushNotification(title, message, sitka::ToastSeverity::Warning); },
			.onOwnerChosen = args.onOwnerChosen,
			.onOpenItem =
				[this, select = args.onSelected](ecs::EntityID item) {
					const ItemSelection opened{.entityId = item, .container = storageConfigDialog->getContainerId()};
					hideStorageConfigDialog();
					if (select) {
						select(opened);
					}
				},
		});
		workPrioritiesDialog = std::make_unique<WorkPrioritiesDialog>(WorkPrioritiesDialog::Args{
			.entries = args.entries,
			.onClose = [this] { hideWorkPriorities(); },
			.onOpenColonist = [this](ecs::EntityID colonist) { showColonistDetails(colonist); },
		});
		conditionsDialog = std::make_unique<ConditionsDialog>(
			ConditionsDialog::Args{.workRows = args.entries.workRows, .onClose = [this] { hideConditions(); }}
		);
		outfitsDialog = std::make_unique<OutfitsDialog>(OutfitsDialog::Args{.onClose = [this] { hideOutfits(); }});
		pauseMenuDialog = std::make_unique<PauseMenuDialog>(PauseMenuDialog::Args{
			.onClose = args.onPauseMenuClosed,
			.onSettings = args.onSettings,
			.onMainMenu = args.onMainMenu,
			.onQuitGame = args.onQuitGame,
		});

		fitViewport(root.get()->getContext()->getViewport());
	}

	GameUI::~GameUI() {
		takeDownStandingWarning();
		colonistDetailsDialog->close();
		craftingDialog->close();
		storageConfigDialog->close();
		workPrioritiesDialog->close();
		conditionsDialog->close();
		outfitsDialog->close();
		pauseMenuDialog->close();
	}

	void GameUI::fitViewport(cedar::Vec2 viewport) {
		if (viewport == fittedViewport) {
			return;
		}
		fittedViewport = viewport;
		bottomLeft.get()->setMaxSize({sitka::kAuto, viewport.y - TopBar::kHeight - kEdge - kRosterLeastHeight - kEdge});
	}

	void GameUI::setMinimapContext(world::WorldPoint crashSite, double latDeg, double lonDeg, float pixelsPerMeter) {
		worldPixelsPerMeter = pixelsPerMeter;
		minimapSite = crashSite;
		minimapPanel.get()->setContext(latDeg, lonDeg);
	}

	world::CoveredEdges GameUI::coveredEdges(float interfaceScale) {
		return {.top = TopBar::kHeight * interfaceScale, .bottom = (kDockBottom + GameplayBar::kHeight) * interfaceScale};
	}

	void GameUI::update(
		float								   deltaTime,
		const world::WorldCamera&			   camera,
		const world::globe::GroundKeeper&	   ground,
		ecs::World&							   ecsWorld,
		const worldview::DrawnMovers&		   movers,
		const assets::AssetRegistry&		   assetRegistry,
		const assets::RecipeRegistry&		   recipeRegistry,
		const Selection&					   selection,
		const construction::ConstructionWorld* constructionWorld,
		const ecs::RoomDetectionSystem*		   roomDetection
	) {
		fitViewport(root.get()->getContext()->getViewport());

		if (constructionWorld != nullptr) {
			lockedInWarning.update(ecsWorld, *constructionWorld);
		}

		timeModel.refresh(ecsWorld, camera.center());
		topBar.get()->updateData(timeModel, static_cast<int>(colonistListModel.colonists().size()));
		topBar.get()->setAlertCount(criticalToastCount());
		debugOverlay.get()->updateData(camera, ground);
		zoomControlPanel.get()->setZoomPercent(camera.zoomPercent());

		ecs::EntityID selectedColonist{0};
		if (const auto* colonistSel = std::get_if<ColonistSelection>(&selection)) {
			selectedColonist = colonistSel->entityId;
		}
		colonistListModel.setSelectedId(selectedColonist);
		colonistList.get()->update(colonistListModel, ecsWorld);

		if (worldPixelsPerMeter > 0.0F) {
			// The world is drawn over the window's logical px, not the ui's.
			int windowWidth = 0;
			int windowHeight = 0;
			cedar::Primitives::getLogicalViewport(windowWidth, windowHeight);
			// By the way there and how far it is, so what is past the edge of any frame still has its bearing.
			const auto onMap = [this](world::WorldPoint place) {
				  const glm::vec2 meters(world::directionTo(minimapSite, place) * world::distanceMeters(minimapSite, place));
				  return cedar::Vec2{meters.x, meters.y};
			};
			std::array<cedar::Vec2, 4> viewCorners;
			std::ranges::transform(camera.visibleGround(windowWidth, windowHeight, worldPixelsPerMeter).corners, viewCorners.begin(), onMap);
			std::vector<cedar::Vec2> dots;
			dots.reserve(colonistListModel.colonists().size());
			for (const adapters::ColonistData& colonist : colonistListModel.colonists()) {
				if (const std::optional<worldview::DrawnMover> shown = movers.shown(colonist.id)) {
					dots.push_back(onMap(shown->place));
				}
			}
			minimapPanel.get()->updateData(viewCorners, dots);
		}

		// Throttled: the resources at 2 Hz, the global tasks at 5 Hz.
		if (resourcesModel.refresh(ecsWorld, assetRegistry, deltaTime)) {
			resourcesPanel.get()->setResources(resourcesModel.rows(), resourcesModel.containerCount());
		}
		if (globalTaskListModel.refresh(ecsWorld, camera.center(), deltaTime)) {
			globalTaskList.get()->setTasks(globalTaskListModel.tasks());
		}
		globalTaskList.get()->setTaskCount(globalTaskListModel.taskCount());

		// The task list closes when the selection moves off its colonist.
		if (selectedColonist != selectedColonistId) {
			selectedColonistId = selectedColonist;
			if (taskListExpanded) {
				toggleTaskList();
			}
		}
		infoPanel.get()->update(ecsWorld, movers, assetRegistry, recipeRegistry, selection, constructionWorld, roomDetection);
		configStrip.get()->keepCardsRightOf(infoPanel.get()->isVisible() ? kEdge + EntityInfoView::kWidth : 0.0F);
		if (taskListExpanded && selectedColonistId != 0) {
			taskListPanel.get()->update(ecsWorld, selectedColonistId);
		}
		colonistList.get()->showSelected(selectedColonist);

		// A colonist who leaves the colony takes his dossier with him.
		if (colonistDetailsDialog->isOpen() && !ecs::isColonyMember(ecsWorld, colonistDetailsDialog->getColonistId())) {
			hideColonistDetails();
		}
		if (colonistDetailsDialog->isOpen()) {
			colonistDetailsDialog->update(ecsWorld, deltaTime);
		}
		// A dialog closes with its thing, whatever took it, and when it is packed up: a crate takes no orders and no rules.
		if (craftingDialog->isOpen() && itemState(ecsWorld, craftingDialog->getStationId()) != ItemState::Station) {
			hideCraftingDialog();
		}
		if (storageConfigDialog->isOpen() && itemState(ecsWorld, storageConfigDialog->getContainerId()) != ItemState::Furniture) {
			hideStorageConfigDialog();
		}
		if (craftingDialog->isOpen()) {
			craftingDialog->update(ecsWorld, recipeRegistry);
		}
		if (storageConfigDialog->isOpen()) {
			storageConfigDialog->update(ecsWorld, assetRegistry);
		}
		if (workPrioritiesDialog->isOpen()) {
			workPrioritiesDialog->update(ecsWorld);
		}
		if (conditionsDialog->isOpen()) {
			conditionsDialog->update(ecsWorld, deltaTime);
		}
		if (outfitsDialog->isOpen()) {
			outfitsDialog->update(ecsWorld);
		}
	}

	int GameUI::criticalToastCount() const {
		const std::vector<sitka::Ref<sitka::Toast>> shown = toastStack.get()->toasts();
		return static_cast<int>(std::ranges::count_if(shown, [](const sitka::Ref<sitka::Toast>& toast) {
			return toast.get() != nullptr && toast.get()->getSeverity() == sitka::ToastSeverity::Critical;
		}));
	}

	void GameUI::pushNotification(
		const std::string&	  title,
		const std::string&	  message,
		sitka::ToastSeverity	  severity,
		float				  autoDismissTime,
		std::function<void()> onClick
	) {
		addToast({
			.title = title,
			.message = message,
			.severity = severity,
			.autoDismissMs = static_cast<double>(autoDismissTime) * 1000.0,
			.onPress = std::move(onClick),
		});
	}

	sitka::Ref<sitka::Toast> GameUI::addToast(sitka::Toast::Args args) {
		const std::vector<sitka::Ref<sitka::Toast>> shown = toastStack.get()->toasts();
		if (shown.size() >= kMostToasts) {
			const sitka::Toast* standing = standingWarningUp ? standingWarning.get() : nullptr;
			const auto oldest = std::ranges::find_if(shown, [standing](const sitka::Ref<sitka::Toast>& toast) { return toast.get() != standing; });
			if (oldest != shown.end() && oldest->get() != nullptr) {
				oldest->get()->dismiss();
			}
		}
		return toastStack.get()->add(std::move(args));
	}

	void GameUI::showStandingWarning(
		const std::string& title, const std::string& message, std::function<void()> onPress, std::function<void()> onDismissed
	) {
		takeDownStandingWarning();
		standingWarning = addToast({
			.id = "standing_warning",
			.title = title,
			.message = message,
			.severity = sitka::ToastSeverity::Warning,
			.autoDismissMs = 0.0,
			.onPress = std::move(onPress),
			// Heard however it goes, so whoever takes it down lowers the flag first.
			.onDismiss =
				[this, onDismissed = std::move(onDismissed)] {
					if (std::exchange(standingWarningUp, false) && onDismissed) {
						onDismissed();
					}
				},
		});
		standingWarningUp = true;
	}

	void GameUI::takeDownStandingWarning() {
		if (std::exchange(standingWarningUp, false) && standingWarning.get() != nullptr) {
			standingWarning.get()->dismiss();
		}
	}

	void GameUI::toggleTaskList() {
		taskListExpanded = !taskListExpanded;
		taskListPanel.get()->setVisible(taskListExpanded);
	}

	bool GameUI::isTasksPanelOpen() const {
		return globalTaskList.get()->isExpanded();
	}

	void GameUI::toggleTasksPanel() {
		globalTaskList.get()->toggle();
	}

	bool GameUI::isStoragePanelOpen() const {
		return resourcesPanel.get()->isExpanded();
	}

	void GameUI::toggleStoragePanel() {
		resourcesPanel.get()->toggle();
	}

	void GameUI::showOrders(const std::vector<assets::MarkEntry>& kinds) {
		std::vector<std::pair<std::string, std::string>> items;
		items.reserve(kinds.size());
		for (const assets::MarkEntry& kind : kinds) {
			if (!kind.regionOnly) {
				items.emplace_back(kind.id, kind.label);
			}
		}
		gameplayBar.get()->setOrderItems(items);
	}

	void GameUI::showCatalogue(
		const assets::RecipeRegistry&		recipes,
		const assets::ConstructionRegistry& construction,
		const std::string&					wallMaterial
	) {
		std::vector<std::pair<std::string, std::string>> productionItems;
		for (const assets::RecipeDef* recipe : recipes.getInnateRecipes()) {
			if (recipe->isStationless() && !recipe->outputs.empty()) {
				productionItems.emplace_back(recipe->outputs[0].defName, recipe->label);
			}
		}
		gameplayBar.get()->setProductionItems(productionItems);

		std::vector<std::pair<std::string, float>> materials;
		for (const auto& [name, material] : construction.getAllMaterials()) {
			materials.emplace_back(name, material.costRatePerSquareMeter);
		}
		configStrip.get()->setMaterials(materials);

		showWallThicknesses(construction, wallMaterial);
		showOpeningThicknesses(construction);
	}

	// A material with no wall presets clears the cards, and the wall tool refuses a commit with a toast.
	void GameUI::showWallThicknesses(const assets::ConstructionRegistry& construction, const std::string& material) {
		std::vector<ConstructionConfigStrip::ThicknessPresetInfo> presets;
		if (const auto* wall = construction.getWallMaterial(material)) {
			for (const auto& preset : wall->wallThicknesses) {
				presets.push_back({preset.name, preset.thicknessMeters});
			}
		}
		configStrip.get()->setThicknessPresets(presets);
	}

	void GameUI::showOpeningThicknesses(const assets::ConstructionRegistry& construction) {
		std::vector<ConstructionConfigStrip::ThicknessPresetInfo> thicknesses;
		for (const assets::OpeningThickness& thickness : construction.openingThicknesses()) {
			thicknesses.push_back({thickness.name, thickness.thicknessMeters});
		}
		configStrip.get()->setOpeningThicknesses(thicknesses);
	}

	void GameUI::setConstructionStatus(const DrawingStatus& status) {
		configStrip.get()->setStatus(status);
	}

	void GameUI::setKeyGuide(std::optional<ToolKind> tool, AreaUse use, bool placing, const DrawingSettings& settings, bool collapsed) {
		keyGuide.get()->show(tool, use, placing, settings, collapsed);
	}

	void GameUI::setRoomsOverlayActive(bool active) {
		gameplayBar.get()->setRoomsActive(active);
	}

	void GameUI::setWallLook(worldview::WallLook look) {
		gameplayBar.get()->setWallLook(look);
	}

	void GameUI::showColonistDetails(ecs::EntityID colonistId) {
		colonistDetailsDialog->open(*root.get(), colonistId, workPrioritiesDialog->isOpen());
	}

	void GameUI::hideColonistDetails() {
		colonistDetailsDialog->close();
	}

	void GameUI::showCraftingDialog(ecs::EntityID stationId, const std::string& stationDefName) {
		craftingDialog->open(*root.get(), stationId, stationDefName);
	}

	void GameUI::hideCraftingDialog() {
		craftingDialog->close();
	}

	bool GameUI::isCraftingDialogVisible() const {
		return craftingDialog->isOpen();
	}

	void GameUI::showStorageConfigDialog(ecs::EntityID containerId, const std::string& containerDefName) {
		storageConfigDialog->open(*root.get(), containerId, containerDefName);
	}

	void GameUI::showStorageContents(ecs::EntityID containerId, const std::string& containerDefName, const std::string& itemDefName) {
		storageConfigDialog->openContents(*root.get(), containerId, containerDefName, itemDefName);
	}

	void GameUI::hideStorageConfigDialog() {
		storageConfigDialog->close();
	}

	bool GameUI::isStorageConfigVisible() const {
		return storageConfigDialog->isOpen();
	}

	void GameUI::showWorkPriorities(std::optional<ecs::EntityID> colonist) {
		if (workPrioritiesDialog->isOpen()) {
			hideColonistDetails(); // asked for from the dossier over it
		}
		workPrioritiesDialog->open(*root.get(), colonist);
	}

	void GameUI::hideWorkPriorities() {
		workPrioritiesDialog->close();
	}

	bool GameUI::isWorkPrioritiesVisible() const {
		return workPrioritiesDialog->isOpen();
	}

	void GameUI::showConditions(std::optional<ecs::EntityID> colonist) {
		conditionsDialog->open(*root.get(), colonist);
	}

	void GameUI::hideConditions() {
		conditionsDialog->close();
	}

	bool GameUI::isConditionsVisible() const {
		return conditionsDialog->isOpen();
	}

	void GameUI::showOutfits() {
		outfitsDialog->open(*root.get());
	}

	void GameUI::hideOutfits() {
		outfitsDialog->close();
	}

	bool GameUI::isOutfitsVisible() const {
		return outfitsDialog->isOpen();
	}

	void GameUI::showPauseMenu() {
		pauseMenuDialog->open(*root.get());
	}

	bool GameUI::isPauseMenuVisible() const {
		return pauseMenuDialog->isOpen();
	}

} // namespace world_sim
