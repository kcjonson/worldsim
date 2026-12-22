#pragma once

// What Escape does in the game (main-game-ui-design.md, Appendix B): each press takes one thing back, in the order of
// EscapeAction, and with nothing left to take back it opens the pause menu.

namespace world_sim {

	enum class EscapeAction {
		CloseOverlay,	   // the topmost entry of the ui's overlay stack: a menu, a dialog, the dossier
		OrderTool,		   // OrderTool::escape
		DrawingTool,	   // DrawingSystem::cancel
		Placement,		   // PlacementSystem::cancel
		CloseTaskList,	   // the selected colonist's
		ReleaseControl,	   // the controlled colonist goes back to his own decisions, still selected
		ClearSelection,
		CloseTasksPanel, // the player leaves this and Storage open while he plays, so they outlast the rest
		CloseStoragePanel,
		OpenPauseMenu,
	};

	struct EscapeState {
		bool overlayOpen = false;
		bool orderToolActive = false;
		bool drawingToolActive = false;
		bool placementActive = false;
		bool taskListOpen = false;
		bool colonistControlled = false;
		bool somethingSelected = false;
		bool tasksPanelOpen = false;
		bool storagePanelOpen = false;
	};

	[[nodiscard]] constexpr EscapeAction escapeAction(const EscapeState& state) {
		if (state.overlayOpen) {
			return EscapeAction::CloseOverlay;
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
		if (state.taskListOpen) {
			return EscapeAction::CloseTaskList;
		}
		if (state.colonistControlled) {
			return EscapeAction::ReleaseControl;
		}
		if (state.somethingSelected) {
			return EscapeAction::ClearSelection;
		}
		if (state.tasksPanelOpen) {
			return EscapeAction::CloseTasksPanel;
		}
		if (state.storagePanelOpen) {
			return EscapeAction::CloseStoragePanel;
		}
		return EscapeAction::OpenPauseMenu;
	}

} // namespace world_sim
