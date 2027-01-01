#pragma once

// The order of one update of a whole game, written once: the game scene and a game with no window
// (headless/HeadlessGame.h) both run theirs through it.

#include <functional>

namespace world_sim {

	class DrawingSystem;
	class GameSimulation;
	class OrderRecorder;

	class GameTicks {
	  public:
		/// The functions are called in the order they stand here, and none of them while the game is paused.
		struct Args {
			GameSimulation& simulation;
			DrawingSystem&	drawing;
			OrderRecorder*	recorder = nullptr;

			std::function<void()> placeHerds = [] {};
			std::function<void()> giveHeldOrders = [] {};
			std::function<void()> letGoOfLanding = [] {};
			std::function<void()> followWalks = [] {};
			std::function<void(double secondsOfPlay)> recordMovers = [](double) {};
		};
		/// All that `args` refers to must outlive this.
		explicit GameTicks(Args args);

		/// One frame `seconds` long, after the player's orders of the frame: one update, or none while the game is paused.
		/// Whether there was one.
		bool frame(float seconds);

	  private:
		void update(float seconds);

		Args with;
	};

} // namespace world_sim
