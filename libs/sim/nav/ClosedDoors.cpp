#include "ClosedDoors.h"

#include <construction/OpeningGeometry.h>

#include <algorithm>
#include <utility>

namespace nav {

	namespace cons = construction;

	namespace {
		bool closes(cons::DoorSetting setting, RouteMover mover) {
			return mover == RouteMover::Animal ? setting != cons::DoorSetting::AlwaysOpen : setting == cons::DoorSetting::LockedClosed;
		}
	} // namespace

	bool holds(const ClosedDoorList& closed, cons::OpeningId door) {
		return closed != nullptr && std::ranges::binary_search(*closed, door);
	}

	bool isCrossed(const geometry::nav::NavTriangle& face, const ClosedDoorList& closed) {
		return geometry::nav::truthTraversable(face) &&
			   (face.faceOpening == geometry::nav::kNoOpening || !holds(closed, static_cast<cons::OpeningId>(face.faceOpening)));
	}

	bool ClosedDoors::isCurrent(const cons::ConstructionWorld* world, Held held) const {
		return readFrom == world && (world == nullptr || (wallsVersion == world->version() && settingVersion == world->doorSettingVersion() &&
														  std::ranges::equal(heldWhenRead, held)));
	}

	void ClosedDoors::forgetWorld() {
		readFrom = nullptr;
		doors.clear();
		if (std::ranges::any_of(lists, [](const ClosedDoorList& list) { return list != nullptr; })) {
			lists = {};
			areListsForgotten = true;
			++listChanges;
		}
	}

	ClosedDoors::Changes ClosedDoors::takeUp(const cons::ConstructionWorld* world, Held held) {
		std::vector<Door> found;
		if (world != nullptr) {
			for (const cons::Opening& opening : world->openings()) {
				if (opening.state == cons::FoundationState::Built && cons::isDoor(opening)) {
					const bool isHeldOpen = opening.setting == cons::DoorSetting::LockedClosed && std::ranges::binary_search(held, opening.id);
					found.push_back({.id = opening.id, .setting = isHeldOpen ? cons::DoorSetting::Ordinary : opening.setting});
				}
			}
			wallsVersion = world->version();
			settingVersion = world->doorSettingVersion();
			heldWhenRead.assign(held.begin(), held.end());
		}
		readFrom = world;

		Changes changes;
		for (const RouteMover mover : kRouteMovers) {
			Change&					   change = changes[static_cast<std::size_t>(mover)];
			std::vector<std::uint64_t> closed;
			for (const Door& door : found) {
				const bool isClosed = closes(door.setting, mover);
				if (isClosed) {
					closed.push_back(door.id);
				}
				const auto before = std::ranges::lower_bound(doors, door.id, {}, &Door::id);
				if (before != doors.end() && before->id == door.id && closes(before->setting, mover) != isClosed) {
					(isClosed ? change.closed : change.opened).push_back(door.id);
				}
			}
			ClosedDoorList& list = lists[static_cast<std::size_t>(mover)];
			change.isListNew = areListsForgotten || (list != nullptr ? *list != closed : !closed.empty());
			if (change.isListNew) {
				list = closed.empty() ? nullptr : std::make_shared<const std::vector<std::uint64_t>>(std::move(closed));
			}
		}
		listChanges += std::ranges::any_of(changes, &Change::isListNew) ? 1 : 0;
		doors = std::move(found);
		areListsForgotten = false;
		return changes;
	}

} // namespace nav
