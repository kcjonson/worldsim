#pragma once

// What Escape does in the game (main-game-ui-design.md, Appendix B): each press takes one thing back, the topmost first,
// and with nothing left to take back it opens the pause menu.

namespace world_sim {

	enum class EscapeAction {
		CloseOverlay,	   // the topmost entry of the ui's overlay stack: a menu, a dialog, the dossier
		CloseTaskList,	   // the selected colonist's
		CloseTasksPanel,   // the colony's, on the right
		CloseStoragePanel, // under the minimap
		OrderTool,		   // OrderTool::escape
		DrawingTool,	   // DrawingSystem::cancel
		Placement,		   // PlacementSystem::cancel
		ReleaseControl,	   // the controlled colonist goes back to his own decisions, still selected
		ClearSelection,
		OpenPauseMenu,
	};

	struct EscapeState {
		bool overlayOpen = false;
		bool taskListOpen = false;
		bool tasksPanelOpen = false;
		bool storagePanelOpen = false;
		bool orderToolActive = false;
		bool drawingToolActive = false;
		bool placementActive = false;
		bool colonistControlled = false;
		bool somethingSelected = false;
	};

	[[nodiscard]] constexpr EscapeAction escapeAction(const EscapeState& state) {
		if (state.overlayOpen) {
			return EscapeAction::CloseOverlay;
		}
		if (state.taskListOpen) {
			return EscapeAction::CloseTaskList;
		}
		if (state.tasksPanelOpen) {
			return EscapeAction::CloseTasksPanel;
		}
		if (state.storagePanelOpen) {
			return EscapeAction::CloseStoragePanel;
		}
		if (state.orderToolActive) {
			return EscapeAction::OrderTool;
		}
		if (state.drawingToolActive) {
			return EscapeAction::DrawingTool;
		}
		if (state.placementActive) {
			return EscapeAction::Placement;
		}
		if (state.colonistControlled) {
			return EscapeAction::ReleaseControl;
		}
		return state.somethingSelected ? EscapeAction::ClearSelection : EscapeAction::OpenPauseMenu;
	}

} // namespace world_sim
