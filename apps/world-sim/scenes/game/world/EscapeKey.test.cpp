#include "scenes/game/world/EscapeKey.h"

#include <gtest/gtest.h>

using world_sim::escapeAction;
using world_sim::EscapeAction;
using world_sim::EscapeState;

// With everything open at once, each press takes back the topmost thing, and the pause menu comes last.
TEST(EscapeKeyTest, EachPressTakesBackOneThingAndTheMenuComesLast) {
	EscapeState state{
		.overlayOpen = true,
		.orderToolActive = true,
		.drawingToolActive = true,
		.placementActive = true,
		.taskListOpen = true,
		.colonistControlled = true,
		.somethingSelected = true,
		.tasksPanelOpen = true,
		.storagePanelOpen = true,
	};
	EXPECT_EQ(escapeAction(state), EscapeAction::CloseOverlay);
	state.overlayOpen = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::OrderTool);
	state.orderToolActive = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::DrawingTool);
	state.drawingToolActive = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::Placement);
	state.placementActive = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::CloseTaskList);
	state.taskListOpen = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::ReleaseControl);
	state.colonistControlled = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::ClearSelection);
	state.somethingSelected = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::CloseTasksPanel);
	state.tasksPanelOpen = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::CloseStoragePanel);
	state.storagePanelOpen = false;
	EXPECT_EQ(escapeAction(state), EscapeAction::OpenPauseMenu);
}
