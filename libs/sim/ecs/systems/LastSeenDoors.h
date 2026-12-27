#pragma once

// The player's memory of each door: open or shut as a player colonist last saw it (player-visibility.md rule 13, 3.6).

#include <construction/ConstructionWorld.h>

#include <cstdint>
#include <unordered_set>

namespace ecs {

	class DoorSystem;

	class LastSeenDoors {
	  public:
		/// False for a door last seen shut, one never seen, and one that is gone.
		[[nodiscard]] bool isOpen(construction::OpeningId door) const { return open.contains(door); }
		[[nodiscard]] const std::unordered_set<construction::OpeningId>& openDoors() const { return open; }
		/// Moves when an answer of isOpen changes, and only then.
		[[nodiscard]] std::uint64_t revision() const { return changes; }

		void see(construction::OpeningId door, bool isOpenNow);
		void forgetGone(const DoorSystem& doors);

	  private:
		// Those last seen open: every other door reads shut, so a shut one takes no room.
		std::unordered_set<construction::OpeningId> open;
		std::uint64_t								changes = 0;
	};

} // namespace ecs
