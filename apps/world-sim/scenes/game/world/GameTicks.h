#pragma once

// Runs a whole game's updates: how many of them a frame has, and the order of one, written once. The game scene and a game
// with no window (headless/HeadlessGame.h) both run theirs through it. Every update is ticks::kSeconds of play; the speed the
// player chose and the length of the frame only decide how many there are (docs/technical/simulation-threading.md).

#include <functional>
#include <limits>

namespace world_sim {

	class DrawingSystem;
	class GameSimulation;
	class OrderRecorder;

	class GameTicks {
	  public:
		/// The functions are called in the order they stand here, at every update and never while the game is paused.
		struct Args {
			GameSimulation& simulation;
			DrawingSystem&	drawing;
			OrderRecorder*	recorder = nullptr;
			/// The real milliseconds a frame's updates may take: once they are over it runs no more of them, and the play they
			/// would have had is dropped, so that the game slows down and the picture doesn't.
			double mostMilliseconds = std::numeric_limits<double>::infinity();

			std::function<void()> placeHerds = [] {};
			std::function<void()> giveHeldOrders = [] {};
			std::function<void()> letGoOfLanding = [] {};
			std::function<void()> followWalks = [] {};
			std::function<void()> recordMovers = [] {};
		};
		/// All that `args` refers to must outlive this.
		explicit GameTicks(Args args);

		/// One frame of so many real seconds, after the player's orders of the frame: the updates that are due at the game's
		/// speed, which are none in most frames at 1x. How many there were.
		int frame(double realSeconds);

		/// One update, whatever is due; none while the game is paused.
		void tick();

		/// The play that is due and not yet a whole update, in seconds. It stands still in a pause.
		[[nodiscard]] double owed() const { return owedSeconds; }

		/// How fast the game really ran over about the last second, where 1 is the normal speed: less than the speed chosen when
		/// the machine can't keep up.
		[[nodiscard]] double timesNormalReached() const { return reached; }

	  private:
		[[nodiscard]] double timesNormal() const;
		void				 update();
		void				 lookAtOrders();
		void				 measure(double realSeconds, int updates);

		Args   with;
		double owedSeconds = 0.0;
		double measuredReal = 0.0;
		double measuredPlay = 0.0;
		double reached = 0.0;
	};

} // namespace world_sim
