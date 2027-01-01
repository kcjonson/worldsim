#pragma once

// GameUI - the game scene's ui, mounted under the scene's root: the top bar, the roster down the left,
// the selected entity's panel and its task list at the bottom left, the minimap, resources and global
// task list down the right, the gameplay bar, construction strip and key guide at the bottom middle, the zoom
// column at the bottom right, toasts, the dialogs and the pause menu. It feeds
// them from the world each frame; salal's ui lays them out, draws them and takes their input, so a
// press on any of them never reaches the world.

#include "scenes/game/ui/dialogs/ColonistDetailsDialog.h"
#include "scenes/game/ui/dialogs/ConditionsDialog.h"
#include "scenes/game/ui/dialogs/CraftingDialog.h"
#include "scenes/game/ui/dialogs/OutfitsDialog.h"
#include "scenes/game/ui/dialogs/PauseMenuDialog.h"
#include "scenes/game/ui/dialogs/RenameFieldDialog.h"
#include "scenes/game/ui/dialogs/StorageConfigDialog.h"
#include "scenes/game/ui/dialogs/WorkPrioritiesDialog.h"
#include "scenes/game/ui/models/ColonistListModel.h"
#include "scenes/game/ui/models/GlobalTaskListModel.h"
#include "scenes/game/ui/models/ResourcesModel.h"
#include "scenes/game/ui/models/TimeModel.h"
#include "scenes/game/ui/views/ColonistListView.h"
#include "scenes/game/ui/views/ConstructionConfigStrip.h"
#include "scenes/game/ui/views/DebugOverlay.h"
#include "scenes/game/ui/views/DrawingKeyGuide.h"
#include "scenes/game/ui/views/EntityInfoView.h"
#include "scenes/game/ui/views/GameplayBar.h"
#include "scenes/game/ui/views/GlobalTaskListView.h"
#include "scenes/game/ui/views/RegionMinimapPanel.h"
#include "scenes/game/ui/views/ResourcesPanel.h"
#include "scenes/game/ui/views/TaskListView.h"
#include "scenes/game/ui/views/TopBar.h"
#include "scenes/game/ui/views/ZoomControlPanel.h"
#include "scenes/game/world/selection/SelectionTypes.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/Entries.h>
#include <assets/RecipeRegistry.h>
#include <assets/TraitRegistry.h>
#include <ecs/World.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <fields/FieldStore.h>
#include <world/camera/WorldCamera.h>
#include <world/globe/GroundKeeper.h>

#include <sitka/Component.h>
#include <sitka/components/Toast.h>

#include <functional>
#include <memory>
#include <optional>

namespace worldview {
	class DrawnMovers;
}

namespace world_sim {

	/// Callback to query remaining resource count for a world entity
	using ResourceQueryCallback = std::function<std::optional<uint32_t>(const std::string& defName, world::WorldPoint point)>;

	class GameUI {
	  public:
		struct Args {
			sitka::Ref<sitka::Component>					root; // the scene's root, which the views mount under
			const assets::TraitRegistry&			traits; // the world's, for the colonist dossier's Bio tab
			const assets::EntryLibrary&				entries; // the world's, for the work table's rows
			std::function<void()>					onZoomIn;
			std::function<void()>					onZoomOut;
			std::function<void()>					onZoomReset;
			std::function<void()>					onSelectionCleared;
			std::function<void(ecs::EntityID)>		onColonistSelected;
			std::function<void(const Selection&)>	onSelected; ///< Called to select a thing from the ui: one a container holds, or that container again
			std::function<void(ecs::EntityID)>		onColonistFollowed;		 ///< Called on double-click to follow
			std::function<void(ecs::EntityID)>		onColonistControlToggle; ///< Called when the colonist Control/Release button is clicked
			std::function<void(const std::string&)> onOrderSelected;		 ///< Called when an order tool is picked: a mark kind's id, "" for Cancel
			std::function<void(const std::string&)> onProductionSelected;	 ///< Called when production item selected (e.g., CraftingArea)
			QueueRecipeCallback						onQueueRecipe;			 ///< Called when recipe queued at station
			CancelJobCallback						onCancelJob;			 ///< Called when job canceled from queue
			std::function<void(ecs::EntityID, const std::string&)> onOpenCraftingDialog; ///< Called to open crafting dialog
			std::function<void(ecs::EntityID, const std::string&)> onOpenStorageConfig;	 ///< Called to open storage config dialog
			std::function<void()>								   onPause;				 ///< Called when pause button clicked
			std::function<void(ecs::GameSpeed)>					   onSpeedChange;		 ///< Called when speed changed
			std::function<void()>								   onMenuClick;			 ///< Called when menu button clicked
			std::function<void()>								   onPauseMenuClosed;	 ///< Called when the player closes the pause menu
			std::function<void()>								   onSettings; ///< Called when the pause menu's Settings is chosen
			std::function<void()>								   onMainMenu; ///< Called when the pause menu's Main Menu is chosen
			std::function<void()>								   onQuitGame; ///< Called when the pause menu's Quit Game is chosen
			std::function<void()> onPlaceFurniture;							   ///< Called when Place button clicked for packaged furniture
			std::function<void()> onCancelInstall;							   ///< Called when Cancel button clicked for packaged furniture with a spot chosen
			std::function<void()> onMoveFurniture;							   ///< Called when Move button clicked for installed furniture or a station
			std::function<void()> onDemolishFoundation;		///< Called when Demolish foundation clicked (clear foundation only)
			std::function<void()> onDemolishBuilding;		///< Called when Demolish building clicked (walls + openings + foundation)
			std::function<void()> onModifyFoundation;		///< Called when a foundation panel's Modify clicked
			std::function<void()> onDemolishWallSegment;	///< Called when Demolish button clicked for a wall segment
			std::function<void()> onDemolishOpening;		///< Called when Demolish button clicked for an opening
			std::function<void(construction::OpeningId door, construction::DoorSetting setting)>
								 onDoorSetting; ///< Called when what a door does is picked in its panel
			std::function<void()> onCancelRemoval;			///< Called when a floor removal panel's Cancel clicked
			std::function<void()> onTakeApart;				///< Called when a placed item's Deconstruct or Remove clicked
			std::function<void()> onCancelTakeApart;		///< Called when the Cancel of an item ordered taken apart clicked
			std::function<void(fields::FieldId field, std::uint32_t crop)> onCropChosen; ///< Called when a field's crop is picked; 0 for none
			std::function<void(fields::FieldId field)> onTurnFieldRows; ///< Called when a field panel's Turn rows clicked
			std::function<void(fields::FieldId field, const std::string& name)> onFieldRenamed; ///< Called with the name typed for a field
			std::function<void(fields::FieldId field)> onRemoveField; ///< Called on the second press of a field panel's Remove field
			ResourceQueryCallback queryResources;			///< Query remaining resource count for harvestable entities
			MarkOrderCallbacks	  markOrders;				///< A world thing's order button (Chop, Cancel chop) and its press
			std::function<void(ecs::EntityID item, ecs::EntityID colonist)> onOwnerChosen; ///< Called when an item is given to a colonist, or shared
			std::function<void(ecs::EntityID item, ecs::EntityID colonist)> onWearerChosen; ///< Called when a colonist is told to wear a garment, or nobody
			std::function<void(ecs::EntityID bed)> onCommunalChosen; ///< Called when a bed is set communal
			std::function<void(const std::string&)> onStructureSelected; ///< Called when a drawing tool (e.g. "foundation" or "field") is chosen
			std::function<void(assets::DrawingMode)>
				onDrawingModeSelected; ///< Called when the config strip's tool picker picks a drawing mode
			std::function<void(geometry::BrushShape)> onBrushShapeSelected; ///< Called when the config strip picks the Paint brush's shape
			std::function<void(bool larger)>		  onBrushStepped;		///< Called when the config strip's Smaller or Larger is clicked
			std::function<void(const std::string&)> onConstructionMaterialSelected; ///< Called when a config-strip material card is clicked
			std::function<void(const std::string&)> onConstructionThicknessSelected; ///< Called when a wall thickness preset is clicked
			std::function<void(const std::string&)> onOpeningThicknessSelected;		 ///< Called when a door or window thickness preset is clicked
			std::function<void(bool)>				onSubtractToggled; ///< Called when Modify's Add and Subtract toggle is clicked
			std::function<void()>					onRoomsToggle; ///< Called when the GameplayBar Rooms toggle is clicked
			std::function<void()>					onWallViewStep; ///< Called when the GameplayBar wall view button is clicked
			std::function<void()>					onKeyGuideOpened; ///< Called when the collapsed key guide's chip is clicked
		};

		explicit GameUI(const Args& args);
		// Closes the dialogs, whose overlays call back into them; the scene destroys GameUI in onExit,
		// while its ui context still lives.
		~GameUI();
		GameUI(const GameUI&) = delete;
		GameUI& operator=(const GameUI&) = delete;
		GameUI(GameUI&&) = delete;
		GameUI& operator=(GameUI&&) = delete;

		/// What the bars along the top and the bottom cover of the world, in window px, at this interface scale.
		[[nodiscard]] static world::CoveredEdges coveredEdges(float interfaceScale);

		/// The clock and the sun at the centre of the view, as the last update read them.
		[[nodiscard]] const adapters::TimeData& time() const { return timeModel.data(); }

		void update(
			float								   deltaTime,
			const world::WorldCamera&			   camera,
			const world::globe::GroundKeeper&	   ground,
			ecs::World&							   ecsWorld,
			const worldview::DrawnMovers&		   movers,
			const assets::AssetRegistry&		   assetRegistry,
			const assets::RecipeRegistry&		   recipeRegistry,
			const Selection&					   selection,
			const construction::ConstructionWorld* constructionWorld = nullptr,
			const ecs::RoomDetectionSystem*		   roomDetection = nullptr,
			const fields::FieldStore*			   fieldStore = nullptr,
			const std::optional<FieldRowTurn>& fieldRowTurn = std::nullopt
		);

		// The minimap is measured from the crash site, its window's centre.
		void setMinimapContext(world::WorldPoint crashSite, double latDeg, double lonDeg, float pixelsPerMeter);

		void pushNotification(
			const std::string&	  title,
			const std::string&	  message,
			sitka::ToastSeverity	  severity = sitka::ToastSeverity::Info,
			float				  autoDismissTime = 5.0F, // seconds; 0 keeps it
			std::function<void()> onClick = nullptr
		);

		// What the bottom dock offers: the stations the player places directly, the construction materials, the
		// wall thicknesses of `wallMaterial`, and the door and window thicknesses.
		/// The Orders menu: each kind the order tools can pick things for, then Cancel.
		void showOrders(const std::vector<assets::MarkEntry>& kinds);

		void showCatalogue(
			const assets::RecipeRegistry&		recipes,
			const assets::ConstructionRegistry& construction,
			const std::string&					wallMaterial
		);
		// The wall thickness cards for `material`, when the player picks another.
		void			   showWallThicknesses(const assets::ConstructionRegistry& construction, const std::string& material);
		// The door and window thickness cards, the same for every opening type and material.
		void			   showOpeningThicknesses(const assets::ConstructionRegistry& construction);
		void			   setConstructionStatus(const DrawingStatus& status);
		// The key guide over the strip, for the drawing tool on (none while none is) and what an area tool draws.
		void setKeyGuide(std::optional<ToolKind> tool, AreaUse use, bool placing, const DrawingSettings& settings, bool collapsed);
		void			   setRoomsOverlayActive(bool active);
		// The wall view shown, which the GameplayBar's wall view button names.
		void			   setWallLook(worldview::WallLook look);

		void			   showColonistDetails(ecs::EntityID colonistId);
		void			   hideColonistDetails();
		void			   showCraftingDialog(ecs::EntityID stationId, const std::string& stationDefName);
		void			   hideCraftingDialog();
		[[nodiscard]] bool isCraftingDialogVisible() const;
		void			   showStorageConfigDialog(ecs::EntityID containerId, const std::string& containerDefName);
		// The same dialog on what is in the container, at an item.
		void			   showStorageContents(ecs::EntityID containerId, const std::string& containerDefName, const std::string& itemDefName);
		void			   hideStorageConfigDialog();
		[[nodiscard]] bool isStorageConfigVisible() const;
		// The work table; with a colonist, at his column.
		void			   showWorkPriorities(std::optional<ecs::EntityID> colonist = std::nullopt);
		void			   hideWorkPriorities();
		[[nodiscard]] bool isWorkPrioritiesVisible() const;
		// The conditions that set off a change of clothes: the colony's, or a colonist's.
		void			   showConditions(std::optional<ecs::EntityID> colonist = std::nullopt);
		void			   hideConditions();
		[[nodiscard]] bool isConditionsVisible() const;

		// The colony's outfits, and what is in each.
		void			   showOutfits();
		void			   hideOutfits();
		[[nodiscard]] bool isOutfitsVisible() const;
		void			   showPauseMenu();
		[[nodiscard]] bool isPauseMenuVisible() const;
		// The selected colonist's task list, over the info panel.
		[[nodiscard]] bool isTaskListOpen() const { return taskListExpanded; }
		void			   toggleTaskList();
		// The collapsible Tasks and Storage panels under the minimap.
		[[nodiscard]] bool isTasksPanelOpen() const;
		void			   toggleTasksPanel();
		[[nodiscard]] bool isStoragePanelOpen() const;
		void			   toggleStoragePanel();

	  private:
		// What depends on the viewport's size: where the gameplay bar starts, and the most the bottom left and the right
		// stack take.
		void			  fitViewport(cedar::Vec2 viewport);
		[[nodiscard]] int criticalToastCount() const;

		sitka::Ref<sitka::Component>				   root;
		sitka::Ref<TopBar>						   topBar;
		sitka::Ref<DebugOverlay>				   debugOverlay;
		sitka::Ref<ZoomControlPanel>			   zoomControlPanel;
		sitka::Ref<GameplayBar>				   gameplayBar;
		sitka::Ref<DrawingKeyGuide>			   keyGuide;
		sitka::Ref<ConstructionConfigStrip>	   configStrip;
		sitka::Ref<ColonistListView>			   colonistList;
		sitka::Ref<sitka::Component>				   bottomLeft;
		sitka::Ref<EntityInfoView>				   infoPanel;
		sitka::Ref<TaskListView>				   taskListPanel;
		sitka::Ref<sitka::Component>				   rightStack;
		sitka::Ref<RegionMinimapPanel>			   minimapPanel;
		sitka::Ref<ResourcesPanel>				   resourcesPanel;
		sitka::Ref<GlobalTaskListView>			   globalTaskList;
		sitka::Ref<sitka::ToastStack>				   toastStack;
		std::unique_ptr<ColonistDetailsDialog> colonistDetailsDialog;
		std::unique_ptr<CraftingDialog>		   craftingDialog;
		std::unique_ptr<StorageConfigDialog>   storageConfigDialog;
		std::unique_ptr<WorkPrioritiesDialog>  workPrioritiesDialog;
		std::unique_ptr<ConditionsDialog>	   conditionsDialog;
		std::unique_ptr<OutfitsDialog>		   outfitsDialog;
		std::unique_ptr<RenameFieldDialog>	   renameFieldDialog;
		std::unique_ptr<PauseMenuDialog>	   pauseMenuDialog;

		TimeModel			timeModel;
		ColonistListModel	colonistListModel;
		GlobalTaskListModel globalTaskListModel;
		ResourcesModel		resourcesModel;

		bool				  taskListExpanded = false;
		ecs::EntityID		  selectedColonistId{0};
		float				  worldPixelsPerMeter = 0.0F;
		world::WorldPoint	  minimapSite;
		cedar::Vec2	  fittedViewport{0.0F, 0.0F};
		std::function<void()> onSelectionCleared;
	};

} // namespace world_sim
