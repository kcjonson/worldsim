#pragma once

// EntityInfoView - the selected entity, in a Panel at the bottom left; hidden while nothing is selected.
// - A colonist: a header (mood-ringed Avatar, name, mood and task meters, the dossier and close
//   buttons), a TabBar (Needs, Bio, Gear, and Log, the colonist's thoughts) over the chosen tab's body, and an action row (Draft or
//   Release, Go to, and Priorities, which opens the work table at his column).
// - Anything else: the title and a dim subtitle with the close button, over the title an arrow back to what it was opened
//   from when there is that, then the model's InfoSlot rows,
//   built again when another thing is selected and updated in place while the same one is.
// kWidth wide unless its size says otherwise; its height follows the content.

#include "scenes/game/ui/components/NeedBar.h"
#include "scenes/game/ui/components/ThoughtLogList.h"
#include "scenes/game/ui/models/EntityInfoModel.h"
#include "scenes/game/ui/models/ThoughtLogModel.h"
#include "scenes/game/world/selection/SelectionTypes.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <construction/ConstructionWorld.h>
#include <ecs/World.h>
#include <fields/FieldStore.h>

#include <theme/Avatar.h>
#include <theme/Panel.h>

#include <sitka/components/Button.h>
#include <sitka/components/ProgressBar.h>
#include <sitka/components/TabBar.h>
#include <sitka/shapes/Text.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace worldview {
	class DrawnMovers;
}

namespace world_sim {

	class EntityInfoView : public theme::Panel {
	  public:
		static constexpr float kWidth = 320.0F;

		using OpenCraftingDialogCallback = EntityInfoModel::OpenCraftingDialogCallback;
		using OpenStorageConfigCallback = EntityInfoModel::OpenStorageConfigCallback;

		struct Args {
			UI_COMMON_ARGS
			std::function<void()>				   onClose;			// the close button
			std::function<void()>				   onDetails;		// the eye button, which opens the dossier
			std::function<void(ecs::EntityID)>	   onToggleControl; // Draft or Release
			std::function<void(ecs::EntityID)>	   onGoTo;			// centres the camera on the colonist
			std::function<void(ecs::EntityID)>	   onPriorities;	// opens the work table at the colonist's column
			OpenCraftingDialogCallback			   onOpenCraftingDialog;
			std::function<void()>				   onPlace;
			std::function<void()>				   onCancelInstall;
			std::function<void()>				   onMoveFurniture;
			OpenStorageConfigCallback			   onOpenStorageConfig;
			EntityInfoModel::OpenStorageContentsCallback onOpenStorageContents; // a press on an item a container holds
			EntityInfoModel::ResourceQueryCallback queryResources;
			std::function<void()>				   onDemolishFoundation;
			std::function<void()>				   onDemolishBuilding;
			std::function<void()>				   onModifyFoundation;
			std::function<void()>				   onDemolishWallSegment;
			std::function<void()>				   onDemolishOpening;
			std::function<void(construction::OpeningId door, construction::DoorSetting setting)> onDoorSetting;
			std::function<void()>				   onCancelRemoval;
			std::function<void()>				   onTakeApart;
			std::function<void()>				   onCancelTakeApart;
			std::function<void(fields::FieldId field, std::uint32_t crop)> onCropChosen; // grows that plant in it, or nothing (0)
			std::function<void(fields::FieldId field)> onTurnFieldRows; // puts the handle that turns its rows on it, or takes it off
			std::function<void(fields::FieldId field, const std::string& name)> onRenameField; // asks for another name than the one it has
			std::function<void(fields::FieldId field)> onRemoveField;						   // on the button's second press
			MarkOrderCallbacks					   markOrders;
			std::function<void(ecs::EntityID item, ecs::EntityID colonist)> onOwnerChosen; // gives an item to a colonist, or shares it
			std::function<void(ecs::EntityID item, ecs::EntityID colonist)> onWearerChosen; // tells a colonist to wear a garment, or nobody
			std::function<void(ecs::EntityID bed)> onCommunalChosen; // sets a bed communal
			std::function<void(const Selection&)> onSelected; // the arrow back selects what the panel's thing was opened from
		};

		explicit EntityInfoView(const Args& args);

		// Each frame, with the current selection: shows, hides or refreshes the panel as the model says.
		void update(
			ecs::World&							   world,
			const worldview::DrawnMovers&		   movers,
			const assets::AssetRegistry&		   assetRegistry,
			const assets::RecipeRegistry&		   recipeRegistry,
			const Selection&					   selection,
			const construction::ConstructionWorld* constructionWorld = nullptr,
			const ecs::RoomDetectionSystem*		   roomDetection = nullptr,
			const fields::FieldStore*			   fieldStore = nullptr,
			const std::optional<FieldRowTurn>& fieldRowTurn = std::nullopt
		);

		[[nodiscard]] const char* typeName() const override { return "EntityInfoView"; }

	  protected:
		void onMount() override;

	  private:
		void applyContent(const PanelContent& content, bool structural);
		void applyColonist(const ColonistPanelData& data, bool structural);
		void applyGeneric(const PanelContent& content, bool structural);
		void showSlots(const std::vector<InfoSlot>& slots);
		void showAvatar(const std::string& seed, float mood);
		void setActiveTab(const std::string& tabId);

		EntityInfoModel					   model;
		ThoughtLogModel					   thoughtLog;
		EntityInfoModel::Callbacks		   modelCallbacks;
		std::function<void()>			   onClose;
		std::function<void()>			   onDetails;
		std::function<void(ecs::EntityID)> onToggleControl;
		std::function<void(ecs::EntityID)> onGoTo;
		std::function<void(ecs::EntityID)> onPriorities;
		std::function<void()>			   onBack; // the shown content's
		ecs::EntityID					   selectedColonistId{0};
		std::string						   avatarSeed;
		// Bumped by each structural change, so the slot rows are built again rather than reused.
		std::uint32_t slotGeneration = 0;

		sitka::Ref<sitka::Component>			avatarSlot;
		sitka::Ref<theme::Avatar>			avatar;
		sitka::Ref<sitka::Button>				backButton;
		sitka::Ref<sitka::Text>				nameText;
		sitka::Ref<sitka::Text>				subtitleText;
		sitka::Ref<sitka::ProgressBar>		moodBar;
		/// What pulls his mood down most, under the bar; hidden while nothing does.
		sitka::Ref<sitka::Text> moodCauseText;
		sitka::Ref<sitka::Component>			taskRow;
		sitka::Ref<sitka::Text>				taskText;
		sitka::Ref<sitka::Text>				taskPercent;
		sitka::Ref<sitka::ProgressBar>		taskBar;
		sitka::Ref<sitka::Button>				eyeButton;
		sitka::Ref<sitka::TabBar>				tabBar;
		sitka::Ref<sitka::Component>			needsBody;
		sitka::Ref<sitka::Component>			bioBody;
		sitka::Ref<sitka::Component>			gearBody;
		sitka::Ref<sitka::Component>			logBody;
		sitka::Ref<ThoughtLogList>			logList;
		sitka::Ref<sitka::Component>			actionRow;
		sitka::Ref<sitka::Button>				draftButton;
		sitka::Ref<sitka::Component>			slotsBody;
		std::vector<sitka::Ref<NeedBar>>	needBars; // one per slot of a creature's need list (ecs::kNeedCapacity)
		sitka::Ref<sitka::Text>				bioAge;
		sitka::Ref<sitka::Text>				bioMood;
		sitka::Ref<sitka::Text>				gearHands;
		sitka::Ref<sitka::Text>				gearBelt;
		sitka::Ref<sitka::ProgressBar>		carryBar;
		sitka::Ref<sitka::Text>				gearPack;
	};

} // namespace world_sim
