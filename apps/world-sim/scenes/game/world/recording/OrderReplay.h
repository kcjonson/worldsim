#pragma once

// Gives a recorded game's orders again (RecordedGame.h), each before the first update that begins no earlier than it was
// given.

#include "RecordedGame.h"

#include <assets/Entries.h>

#include <cstddef>
#include <string>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	class DrawingSystem;
	class GameSimulation;
	class PlacementSystem;

	class OrderReplay {
	  public:
		struct Args {
			std::vector<RecordedOrder>	orders;
			GameSimulation&				simulation;
			DrawingSystem&				drawing;
			PlacementSystem&			placement;
			const assets::EntryLibrary& entries;
		};
		/// All that `args` refers to must outlive this.
		explicit OrderReplay(Args args)
			: with(std::move(args)) {}

		/// Before the update that begins with the game `seconds` old.
		void giveUntil(double seconds);

		[[nodiscard]] bool isOver() const { return next == with.orders.size(); }

		/// The orders that couldn't be given, with why: the game went another way than the recorded one.
		[[nodiscard]] const std::vector<std::string>& refusals() const { return refused; }

	  private:
		Args					 with;
		std::size_t				 next = 0;
		std::vector<std::string> refused;
	};

} // namespace world_sim
