#pragma once

// Writes what the player does to a file as he does it (RecordedGame.h). It watches: nothing that gives an order tells it
// of one. It compares what he has set just before an update with what he had set after the last, and writes the orders that
// lead from one to the other.
//
// What it can't put as an order it writes as `unrecorded`, with what changed. The simulation's checksum catches what it
// doesn't look at, such as a need the dev tools set. The game's speed it doesn't write: no update knows of it. Two gaps:
// - an order hides any other change in the same gap to the parts it reaches: a goal the dev tools make in the frame of a
//   mark, or the rules of a storage container set in the frame it was placed
// - what the checksum leaves out (SimulationChecksum.h) can change unseen, but for the player's outfits

#include "PlayerState.h"
#include "RecordedGame.h"

#include <assets/Entries.h>
#include <ecs/SimulationChecksum.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <utility>

namespace construction {
	class ConstructionWorld;
}

namespace ecs {
	class World;
}

namespace fields {
	class FieldStore;
	class WorkedGround;
}

namespace world_sim {

	class OrderRecorder {
	  public:
		struct Args {
			const RecordedStart&				   start;
			const ecs::World&					   world;
			const construction::ConstructionWorld& construction;
			const fields::FieldStore&			   fields;
			const fields::WorkedGround&			   worked;
			const assets::EntryLibrary&			   entries;
		};
		/// Writes the start to `file`, which it begins anew; null when it can't. The world, landed and not yet updated, must
		/// outlive this.
		[[nodiscard]] static std::unique_ptr<OrderRecorder> begin(const std::filesystem::path& file, const Args& args);

		/// Around each of the simulation's updates, with nothing between the update and `afterUpdate` that the player does.
		void beforeUpdate();
		void afterUpdate();

	  private:
		OrderRecorder(std::ofstream file, const Args& args);
		void write(RecordedLine line);

		const ecs::World&					   world;
		const construction::ConstructionWorld& construction;
		const fields::FieldStore&			   fields;
		const fields::WorkedGround&			   worked;
		const assets::EntryLibrary&			   entries;
		std::ofstream						   out;
		bool								   toldOfUnrecorded = false;
		PlayerState							   before;
		ecs::SimulationChecksum				   sumBefore;
	};

	/// A file for each game of one run. The first is `file`, written over if it is there; each later one takes the first of
	/// `orders-2.txt`, `orders-3.txt` and so on that no file has.
	class OrderRecordings {
	  public:
		explicit OrderRecordings(std::filesystem::path file)
			: first(std::move(file)) {}

		/// Null when its file can't be written.
		[[nodiscard]] std::unique_ptr<OrderRecorder> next(const OrderRecorder::Args& args);

	  private:
		std::filesystem::path first;
		bool				  begun = false;
	};

} // namespace world_sim
