#pragma once

#include <construction/ConstructionWorld.h>
#include <nav/NavMesh.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

// Which built doors are closed to whom, by the player's settings (docs/technical/doors.md 5). Never by whether one stands
// open or shut: that is no matter of a route's. A locked door that a thing lying in it keeps open is closed to nobody it wouldn't
// be closed to unlocked, until the thing is gone.

namespace nav {

	// Who a route is for. A person opens every door that isn't locked, an animal none.
	enum class RouteMover : std::uint8_t { Person, Animal };
	constexpr std::array<RouteMover, 2> kRouteMovers{RouteMover::Person, RouteMover::Animal};

	// Opening ids, ascending; null for none. Shared with the searches on the worker, so nobody changes one once it is made.
	using ClosedDoorList = std::shared_ptr<const std::vector<std::uint64_t>>;

	[[nodiscard]] bool holds(const ClosedDoorList& closed, construction::OpeningId door);

	// Whether a route on the truth crosses the face for somebody these doors are closed to.
	[[nodiscard]] bool isCrossed(const geometry::nav::NavTriangle& face, const ClosedDoorList& closed);

	class ClosedDoors {
	  public:
		// `closed` and `opened` are doors that were there before; one that comes or goes changes the mesh, which tells of it.
		struct Change {
			bool								 isListNew = false;
			std::vector<construction::OpeningId> closed;
			std::vector<construction::OpeningId> opened;
		};
		using Changes = std::array<Change, kRouteMovers.size()>; // by RouteMover

		// Doors that things lying in them keep open, ascending.
		using Held = std::span<const construction::OpeningId>;

		// Whether nothing has moved since the last takeUp.
		[[nodiscard]] bool isCurrent(const construction::ConstructionWorld* world, Held held) const;
		Changes			   takeUp(const construction::ConstructionWorld* world, Held held);
		// The doors are another world's from now on. Nobody has a door closed to him until the next takeUp, which calls every list
		// new if any was closed.
		void forgetWorld();

		[[nodiscard]] const ClosedDoorList& closedTo(RouteMover mover) const { return lists[static_cast<std::size_t>(mover)]; }
		// Moves when either list does.
		[[nodiscard]] std::uint64_t revision() const { return listChanges; }

	  private:
		struct Door {
			construction::OpeningId	  id = construction::kInvalidOpening;
			construction::DoorSetting setting = construction::DoorSetting::Ordinary; // a held one's is Ordinary when it is locked
		};

		std::vector<Door>							doors; // ascending id
		std::array<ClosedDoorList, kRouteMovers.size()> lists;
		std::uint64_t								listChanges = 0;
		bool										areListsForgotten = false; // since the last takeUp

		const construction::ConstructionWorld* readFrom = nullptr;
		std::uint64_t						   wallsVersion = 0;
		std::uint64_t						   settingVersion = 0;
		std::vector<construction::OpeningId>   heldWhenRead;
	};

} // namespace nav
