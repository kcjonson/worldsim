#pragma once

// Writes what the player does to a file as he does it (RecordedGame.h). It watches: nothing that gives an order tells it
// of one. It compares what he has set just before an update with what he had set after the last, and writes the orders that
// lead from one to the other.
//
// What it can't put as an order it writes as `unrecorded`, with what changed. The simulation's checksum catches what it
// doesn't look at, such as a need the dev tools set.

#include "PlayerState.h"
#include "RecordedGame.h"

#include <assets/Entries.h>
#include <ecs/SimulationChecksum.h>

#include <filesystem>
#include <fstream>

namespace construction {
	class ConstructionWorld;
}

namespace ecs {
	class World;
}

namespace world_sim {

	class OrderRecorder {
	  public:
		struct Args {
			const std::filesystem::path&		   file;
			const RecordedStart&				   start;
			const ecs::World&					   world;
			const construction::ConstructionWorld& construction;
			const assets::EntryLibrary&			   entries;
		};
		/// Begins the file anew. The world, landed and not yet updated, must outlive this.
		explicit OrderRecorder(const Args& args);

		/// Around each of the simulation's updates, with nothing between the update and `afterUpdate` that the player does.
		void beforeUpdate();
		void afterUpdate(double seconds);

	  private:
		void write(RecordedLine line);

		const ecs::World&					   world;
		const construction::ConstructionWorld& construction;
		const assets::EntryLibrary&			   entries;
		std::ofstream						   out;
		double								   secondsRun = 0.0;
		PlayerState							   before;
		ecs::SimulationChecksum				   sumBefore;
	};

} // namespace world_sim
