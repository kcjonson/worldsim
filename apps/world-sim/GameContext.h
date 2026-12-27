#pragma once

// The game's App context (App::setContext): what main knows that the scenes read, set once
// before the first scene.

#include <filesystem>

namespace world_sim {

	class WorldSaver;

	struct GameContext {
		// Launched with --background: the window opens behind the others, unfocused, and is driven
		// by injected input, so nothing may wait on the window's focus.
		bool backgroundLaunch = false;
		// Keeps the worlds landed on. Null when they aren't kept: a --no-settings launch, whose worlds would push
		// out the player's, or no user data folder.
		WorldSaver* worldSaver = nullptr;
		// Where the player's orders are written as he gives them (--record-orders); empty to write none.
		std::filesystem::path recordOrders;
	};

} // namespace world_sim
