#pragma once

// WorkPrioritiesDialog - the work table, a modal sitka::Dialog over the running game: a row for each kind of work, as a
// tree that folds, and a column for each colonist, Everyone first. Between the two are the row's numbers: what is open,
// what was done, who may do it, and why it isn't moving. The labels, the numbers and the heads stay in place while the
// cells scroll both ways, so a row's status is always beside the cells that would change it. It takes the room its rows
// and columns need as it opens, up to most of the window, and keeps that size until it closes: folding, or a colonist
// joining, scrolls inside it.
//
// The rules are WorkPrioritiesModel's; this draws them. The cells are drawn again only when a setting, who is in the
// colony, the rows listed or the mode changes, and of the numbers only those that differ from the reading before.

#include "WorkPrioritiesModel.h"

#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <sitka/components/ContextMenu.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/Tooltip.h>
#include <sitka/shapes/Text.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	class WorkCell;
	class WorkLevelStrip;

	class WorkPrioritiesDialog {
	  public:
		struct Args {
			const assets::EntryLibrary& entries; // the rows and the work under them; outlives the dialog
			// The player closed it: its close button, cancel, P or a press on the scrim. Not called by close().
			std::function<void()>			   onClose;
			std::function<void(ecs::EntityID)> onOpenColonist; // a colonist's head was pressed
		};

		explicit WorkPrioritiesDialog(const Args& args);

		// Its controls' callbacks hold it.
		WorkPrioritiesDialog(const WorkPrioritiesDialog&) = delete;
		WorkPrioritiesDialog& operator=(const WorkPrioritiesDialog&) = delete;
		WorkPrioritiesDialog(WorkPrioritiesDialog&&) = delete;
		WorkPrioritiesDialog& operator=(WorkPrioritiesDialog&&) = delete;
		~WorkPrioritiesDialog();

		// Opens it from `opener`; with a colonist, scrolled to his column, which is marked. Already open, only that.
		void open(sitka::Component& opener, std::optional<ecs::EntityID> colonist, int player = 0);
		void close();

		[[nodiscard]] bool isOpen() const { return dialog.get() != nullptr; }

		// Each frame while open.
		void update(ecs::World& world);

	  private:
		void build(sitka::Dialog& shown);
		void showColumns();
		void showLabels();
		void showNumbers();
		void showIdle();
		void showCells();

		// What a hover is of: a row's status, or who is idle, of those allowed a row or in the colony.
		struct HoverOf {
			std::optional<WorkPrioritiesModel::RowHandle> row;
			bool										  status = false;
		};
		struct HoverText {
			std::string								 title;
			std::vector<WorkPrioritiesModel::HeldUp> lines; // with no reason, a name alone

			friend bool operator==(const HoverText&, const HoverText&) = default;
		};
		[[nodiscard]] sitka::Component::TooltipOpener hoverOf(HoverOf what);
		[[nodiscard]] HoverText						  hoverText(HoverOf what) const;
		static void									  fillHover(sitka::Tooltip& tip, const HoverText& text);
		// The one open says what the numbers beside it now do.
		void refillHover();

		void sizeToContent();
		void scrollToColonist();
		void showWhatIsFocused();
		void keepHeadsOverCells();
		void pressCell(WorkCell& cell, ecs::EntityID column, WorkPrioritiesModel::RowHandle row, int player);
		void closeStrip();
		// A menu stays where it opened, so the strip closes once its cell is somewhere else, or gone.
		void closeStripIfItsCellMoved();
		// The sides with colonists scrolled out past them fade.
		void showMoreBeyond();
		void openColumnMenu(sitka::Component& opener, cedar::Vec2 at, ecs::EntityID from);
		// Who it offers was read as it opened, so it closes once a colonist comes or goes.
		void closeColumnMenuIfColumnsChanged();
		void closed();

		std::function<void()>			   onClose;
		std::function<void(ecs::EntityID)> onOpenColonist;

		WorkPrioritiesModel			 model;
		ecs::World*					 world = nullptr; // from update, for the controls' handlers
		bool						 sized = false;	  // this opening's size is worked out
		std::optional<ecs::EntityID> scrollTo;		  // the column to bring into view at the next update
		std::optional<ecs::EntityID> openedFor;		  // the colonist whose column is marked
		float						 headsAcross = 0.0F; // how far the heads were last put, sideways
		sitka::Ref<sitka::Component> focusShown;		  // what showWhatIsFocused last looked at

		uint32_t					 readingShown = 0;	  // which of the model's readings the numbers are of
		sitka::Ref<sitka::Tooltip>	 hover;				  // the last opened, and what it is of and says
		HoverOf						 hoverIsOf;
		HoverText					 hoverSays;

		sitka::Ref<sitka::Dialog>	 dialog;
		sitka::Ref<sitka::Component> idleBox; // the colony's idle, in the dialog's own header
		sitka::Ref<sitka::Text>		 idleCount;
		sitka::Ref<sitka::Component> heads;	 // scrolls sideways with `across`
		sitka::Ref<sitka::Component> headRow;
		sitka::Ref<sitka::Component> down;	 // scrolls the labels and the cells up and down
		sitka::Ref<sitka::Component> labels;
		sitka::Ref<sitka::Component> across; // scrolls the cells sideways
		sitka::Ref<sitka::Component> cells;
		sitka::Ref<WorkLevelStrip>	 strip; // Detailed's numbers, while they're open
		sitka::Ref<sitka::Component> stripCell; // the WorkCell it is for
		cedar::Vec2					 stripCellAt{0.0F, 0.0F};
		sitka::Ref<sitka::Component> moreLeft; // the fades
		sitka::Ref<sitka::Component> moreRight;
		sitka::Ref<sitka::ContextMenu>			 columnMenu;
		std::vector<WorkPrioritiesModel::Column> columnMenuFor; // the columns there were as it opened
	};

} // namespace world_sim
