#pragma once

// The warning naming the colonists a locked door keeps in (docs/design/game-systems/world/doors.md, Locked doors). It
// stays up until everybody it names has a way out or the player dismisses it, whatever becomes of the door meanwhile.
// Somebody he dismissed it for is named again only once let out and locked in again.

#include <construction/ConstructionWorld.h>
#include <construction/LockedRooms.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace world_sim {

	class LockedInWarning {
	  public:
		struct Args {
			/// Puts the warning up in place of the one before it. `first` is the first colonist named; `onDismissed` is to
			/// be called when the player dismisses it, and at nothing else.
			std::function<void(ecs::EntityID first, const std::string& names, std::function<void()> onDismissed)> show;
			std::function<void()>																				  takeDown;
		};

		explicit LockedInWarning(Args args);
		~LockedInWarning() = default;
		LockedInWarning(const LockedInWarning&) = delete; // the warning up calls back into it
		LockedInWarning& operator=(const LockedInWarning&) = delete;
		LockedInWarning(LockedInWarning&&) = delete;
		LockedInWarning& operator=(LockedInWarning&&) = delete;

		/// Each frame, after the world's systems. Nothing changes while the game is paused, as no door does.
		void update(ecs::World& world, const construction::ConstructionWorld& constructionWorld);

	  private:
		/// Works out each room's way out again, if what that hangs on has changed.
		void refreshRooms(const ecs::World& world, const construction::ConstructionWorld& constructionWorld);
		/// The colonists locked in, ascending: those a lock keeps in now, and those already warned of with no way out yet.
		[[nodiscard]] std::vector<ecs::EntityID> peopleLockedIn(ecs::World& world) const;
		/// Whether the warning has named somebody who has had no way out since, dismissed or not.
		[[nodiscard]] bool						 isAnybodyWarnedOf() const { return !named.empty() || !dismissed.empty(); }
		void									 warnOf(const ecs::World& world, const std::vector<ecs::EntityID>& lockedIn);

		Args								 callbacks;
		construction::LockedDoors			 lockedDoors;
		std::vector<construction::OpeningId> impassable; // the locked doors but for those still standing open
		/// The rooms, borrowed from RoomDetectionSystem's records as of `roomsVersion`, and each one's way out.
		std::vector<construction::WalledRoom> rooms;
		std::vector<construction::WayOut>	  waysOut;
		std::optional<std::uint64_t>		  roomsVersion;
		std::vector<ecs::EntityID>			  named; // on the warning now up; none with none up
		std::set<ecs::EntityID>				  dismissed;
	};

} // namespace world_sim
