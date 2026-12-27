#include "LockedRooms.h"

#include "OpeningGeometry.h"
#include "RoomDetection.h"
#include "WallSides.h"

#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <numeric>

namespace construction {

	namespace {

		// Which regions are joined.
		class JoinedRegions {
		  public:
			explicit JoinedRegions(std::size_t count)
				: parent(count) {
				std::iota(parent.begin(), parent.end(), std::size_t{0});
			}

			void join(std::size_t one, std::size_t other) { parent[rootOf(one)] = rootOf(other); }

			[[nodiscard]] bool areJoined(std::size_t one, std::size_t other) { return rootOf(one) == rootOf(other); }

		  private:
			std::size_t rootOf(std::size_t region) {
				while (parent[region] != region) {
					parent[region] = parent[parent[region]];
					region = parent[region];
				}
				return region;
			}

			std::vector<std::size_t> parent;
		};

	} // namespace

	void LockedDoors::refresh(const ConstructionWorld& world) {
		if (isCurrent(world)) {
			return;
		}
		version = world.version();
		settingVersion = world.doorSettingVersion();
		doors.clear();
		for (const Opening& opening : world.openings()) {
			if (opening.setting == DoorSetting::LockedClosed && opening.state == FoundationState::Built && isDoor(opening)) {
				doors.push_back(opening.id);
			}
		}
		std::ranges::sort(doors);
	}

	std::optional<std::size_t> smallestRoomAt(std::span<const WalledRoom> rooms, const world::WorldPoint& point) {
		std::optional<std::size_t> smallest;
		for (std::size_t index = 0; index < rooms.size(); ++index) {
			const WalledRoom& room = rooms[index];
			if (smallest.has_value() && !(room.areaDoubled < rooms[*smallest].areaDoubled)) {
				continue;
			}
			if (room.frame.reaches(point) &&
				pointInRoom(room.frame.millimeters(point), *room.ring, *room.holes) != geometry::PointInPolygon::Outside) {
				smallest = index;
			}
		}
		return smallest;
	}

	std::vector<WayOut>
	waysOut(const ConstructionWorld& world, std::span<const WalledRoom> rooms, std::span<const OpeningId> impassable) {
		std::vector<WayOut> ways(rooms.size(), WayOut::Open);
		if (rooms.empty()) {
			return ways;
		}
		const std::size_t openGround = rooms.size();
		JoinedRegions	  withDoorsNow(rooms.size() + 1);
		JoinedRegions	  withEveryDoor(rooms.size() + 1);
		for (const Opening& opening : world.openings()) {
			const WallSegment* wall = world.getSegment(opening.segment);
			if (opening.state != FoundationState::Built || !isDoor(opening) || wall == nullptr) {
				continue;
			}
			const world::Frame&									  frame = world.structureFrame(wall->structure);
			const std::optional<std::array<geometry::Vec2i64, 2>> beside = pointsBesideOpening(world, frame, opening);
			if (!beside.has_value()) {
				continue;
			}
			const std::size_t one = smallestRoomAt(rooms, frame.point((*beside)[0])).value_or(openGround);
			const std::size_t other = smallestRoomAt(rooms, frame.point((*beside)[1])).value_or(openGround);
			withEveryDoor.join(one, other);
			if (!std::ranges::binary_search(impassable, opening.id)) {
				withDoorsNow.join(one, other);
			}
		}
		for (std::size_t room = 0; room < rooms.size(); ++room) {
			if (!withDoorsNow.areJoined(room, openGround)) {
				ways[room] = withEveryDoor.areJoined(room, openGround) ? WayOut::Locked : WayOut::None;
			}
		}
		return ways;
	}

} // namespace construction
