#pragma once

// WorkPrioritiesDialog - the work table, a modal sitka::Dialog over the running game: a row for each kind of work, as a
// tree that folds, and a column for each colonist, Everyone first. Between the two are the row's numbers: what is open,
// what was done, who may do it, and why it isn't moving. The labels, the numbers and the heads stay in place while the
// cells scroll both ways, so a row's status is always beside the cells that would change it. It takes the room its rows
// and columns need as it opens, up to most of the window, and keeps that size until it closes: folding, or a colonist
// joining, scrolls inside it. A search and a filter narrow the rows and the columns, and each cell and head has a hover.
//
// The rules are WorkPrioritiesModel's; this draws them. The cells are drawn again only when a setting, who is in the
// colony, the rows listed or the mode changes, and of the numbers only those that differ from the reading before.

#include "WorkPrioritiesModel.h"

#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <sitka/components/ContextMenu.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/TextInput.h>
#include <sitka/components/Tooltip.h>
#include <sitka/shapes/Text.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	class WorkCell;
	class WorkFilterButton;
	class WorkFilterMenu;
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
		void addTools(sitka::Component& corner);
		void handleKey(sitka::KeyEvent& event);
		void showColumns();
		void showLabels();
		void showNumbers();
		void showIdle();
		void showCells();

		// What a hover is of: a row's status; who is idle, of those allowed a row or in the colony; a column's cell in a
		// row; a colonist's head; or the filter, with more in force than its button has room for.
		struct HoverOf {
			enum class Kind : uint8_t { Status, Idle, Cell, Head, Filter };
			Kind										  kind = Kind::Status;
			std::optional<WorkPrioritiesModel::RowHandle> row;
			ecs::EntityID								  colonist = 0; // or ecs::kEveryone, for a cell
		};
		[[nodiscard]] sitka::Component::TooltipOpener hoverOf(HoverOf what);
		[[nodiscard]] WorkPrioritiesModel::Hover	  hoverText(HoverOf what) const;
		static void									  fillHover(sitka::Tooltip& tip, const WorkPrioritiesModel::Hover& text);
		// The one open says what the table now does, once the numbers have been read or the mode changed since it was filled.
		void refillHover();

		void sizeToContent();
		void scrollToColonist();
		// Marks the row under the pointer, across its label, its numbers and its cells.
		void showRowUnderPointer();
		// What is filtered for, on the closed button, and that nothing is found.
		void showWhatIsInForce();
		void openFilter(int player);
		// Of the cells, the row the player is at: the open strip's, or the one under the pointer. Null with the pointer off them.
		[[nodiscard]] sitka::Component* lineHeIsAt() const;
		// Empty room under the rows, for the one he is at to be scrolled back to where it was when there are too few to scroll.
		void setRoomBelow(float height);
		void giveUpRoomBelow();
		// The pointer is anywhere in the table's box, whatever it is on or lies over it there.
		[[nodiscard]] bool isPointerInTable() const;
		// The strip, or a menu.
		[[nodiscard]] bool isMenuOpen() const;
		void showWhatIsFocused();
		void keepHeadsOverCells();
		void pressCell(WorkCell& cell, ecs::EntityID column, WorkPrioritiesModel::RowHandle row, int player);
		void closeStrip();
		// A menu stays where it opened, so the strip closes once its cell is somewhere else, or gone.
		void closeStripIfItsCellMoved();
		// The sides with colonists scrolled out past them fade.
		void showMoreBeyond();
		void openColumnMenu(sitka::Component& opener, cedar::Vec2 at, ecs::EntityID from);
		// As one comes or goes the copy menu, whose places were read as it opened, closes, and the filter's follows.
		void keepMenusToTheColony();
		void closed();

		std::function<void()>			   onClose;
		std::function<void(ecs::EntityID)> onOpenColonist;

		WorkPrioritiesModel			 model;
		ecs::World*					 world = nullptr; // from update, for the controls' handlers
		bool						 sized = false;	  // this opening's size is worked out
		std::optional<ecs::EntityID> scrollTo;		  // the column to bring into view at the next update
		std::optional<ecs::EntityID> openedFor;		  // the colonist whose column is marked
		float						 headsAcross = 0.0F; // how far the heads were last put, sideways
		std::optional<cedar::Vec2>	 pointerAt;			 // on the screen, while it is the dialog's
		sitka::Ref<sitka::Component> focusShown;		  // what showWhatIsFocused last looked at

		uint32_t					 readingShown = 0;	  // which of the model's readings the numbers are of
		sitka::Ref<sitka::Tooltip>	 hover;				  // the last opened, and what it is of and says
		HoverOf						 hoverIsOf;
		WorkPrioritiesModel::Hover	 hoverSays;
		uint32_t					 hoverReading = 0;	  // the reading it was filled from
		WorkPrioritiesModel::Mode	 hoverMode = WorkPrioritiesModel::Mode::Simple; // and the mode

		sitka::Ref<sitka::Dialog>	 dialog;
		sitka::Ref<sitka::Component> idleBox; // the colony's idle, in the dialog's own header
		sitka::Ref<sitka::Text>		 idleCount;
		sitka::Ref<sitka::TextInput> search;
		sitka::Ref<WorkFilterButton> filterButton;
		sitka::Ref<WorkFilterMenu>	 filterMenu;
		sitka::Ref<sitka::Text>		 nothingFound;
		sitka::Ref<sitka::Component> heads;	 // scrolls sideways with `across`
		sitka::Ref<sitka::Component> headRow;
		sitka::Ref<sitka::Component> down;	 // scrolls the labels and the cells up and down
		sitka::Ref<sitka::Component> rowsBody; // in it, the labels and the cells side by side
		sitka::Ref<sitka::Component> labels;
		sitka::Ref<sitka::Component> across; // scrolls the cells sideways
		sitka::Ref<sitka::Component> cells;
		sitka::Ref<WorkLevelStrip>	 strip; // Detailed's numbers, while they're open
		sitka::Ref<sitka::Component> stripCell; // the WorkCell it is for
		cedar::Vec2					 stripCellAt{0.0F, 0.0F};
		sitka::Ref<sitka::Component> moreLeft; // the fades
		sitka::Ref<sitka::Component> moreRight;
		sitka::Ref<sitka::ContextMenu>			 columnMenu;
		std::vector<WorkPrioritiesModel::Column> columnMenuFor; // the colonists there were as it opened
	};

} // namespace world_sim
