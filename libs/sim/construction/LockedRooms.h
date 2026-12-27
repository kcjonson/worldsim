#pragma once

#include "ConstructionWorld.h"

#include <core/Int128.h>
#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Which rooms a locked door shuts people in (docs/technical/doors.md, section 5.1). Geometry over the topology store and
// rooms already detected: no ECS, no nav.

namespace construction {

	// The built doors set to LockedClosed, ascending by id.
	class LockedDoors {
	  public:
		// Whether no piece and no door's setting has changed since they were read.
		[[nodiscard]] bool isCurrent(const ConstructionWorld& world) const {
			return version == world.version() && settingVersion == world.doorSettingVersion();
		}
		// Reads them again unless they are current.
		void										refresh(const ConstructionWorld& world);
		[[nodiscard]] const std::vector<OpeningId>& ids() const { return doors; }

	  private:
		std::optional<std::uint64_t> version;
		std::uint64_t				 settingVersion = 0;
		std::vector<OpeningId>		 doors;
	};

	// A detected room. The ring and holes are borrowed, in `frame`'s millimetres.
	struct WalledRoom {
		world::Frame					   frame;
		const geometry::Ring*			   ring = nullptr;
		const std::vector<geometry::Ring>* holes = nullptr;
		geometry::Int128				   areaDoubled;
	};

	// The smallest room that holds the point, its boundary included; none on open ground.
	[[nodiscard]] std::optional<std::size_t> smallestRoomAt(std::span<const WalledRoom> rooms, const world::WorldPoint& point);

	// Per room, whether locks alone keep people in it: it has no way to open ground, room to room, through the built
	// doors not in `impassable` (sorted), and has one through all of them.
	[[nodiscard]] std::vector<bool>
	lockedInRooms(const ConstructionWorld& world, std::span<const WalledRoom> rooms, std::span<const OpeningId> impassable);

} // namespace construction
