#include "LockedInWarning.h"

#include <ecs/ColonyMembership.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Location.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

namespace world_sim {

	namespace {

		// "Ada", "Ada and Bob", "Ada, Bob, and Cid".
		std::string namesOf(const ecs::World& world, const std::vector<ecs::EntityID>& people) {
			std::string names;
			for (std::size_t index = 0; index < people.size(); ++index) {
				if (index > 0) {
					names += people.size() > 2 ? ", " : " ";
					names += index + 1 == people.size() ? "and " : "";
				}
				const auto* person = world.getComponent<ecs::Colonist>(people[index]);
				names += person != nullptr && !person->name.empty() ? person->name : "a colonist";
			}
			return names;
		}

	} // namespace

	LockedInWarning::LockedInWarning(Args args)
		: callbacks(std::move(args)) {}

	void LockedInWarning::update(ecs::World& world, const construction::ConstructionWorld& constructionWorld) {
		if (lockedDoors.ids().empty() && !isAnybodyWarnedOf() && lockedDoors.isCurrent(constructionWorld)) {
			return;
		}
		if (const auto* time = world.tryGetSystem<ecs::TimeSystem>(); time != nullptr && time->isPaused()) {
			return;
		}
		lockedDoors.refresh(constructionWorld);
		if (lockedDoors.ids().empty() && !isAnybodyWarnedOf()) {
			return;
		}
		const auto* detection = world.tryGetSystem<ecs::RoomDetectionSystem>();
		if (detection != nullptr && detection->detectedVersion() != constructionWorld.version()) {
			return; // the rooms are of the walls as they were: wait for them
		}
		refreshRooms(world, constructionWorld);
		warnOf(world, peopleLockedIn(world));
	}

	void LockedInWarning::refreshRooms(const ecs::World& world, const construction::ConstructionWorld& constructionWorld) {
		// By the state too, as a lock with somebody in the doorway keeps nobody in until it shuts.
		const auto*							 doors = world.tryGetSystem<ecs::DoorSystem>();
		std::vector<construction::OpeningId> shut;
		for (const construction::OpeningId door : lockedDoors.ids()) {
			const std::optional<ecs::DoorSystem::Passage> passage = doors != nullptr ? doors->passageOf(door) : std::nullopt;
			if (passage.has_value() && !passage->people) {
				shut.push_back(door);
			}
		}
		if (roomsVersion == constructionWorld.version() && shut == impassable) {
			return;
		}
		roomsVersion = constructionWorld.version();
		impassable = std::move(shut);
		rooms.clear();
		if (const auto* detection = world.tryGetSystem<ecs::RoomDetectionSystem>(); detection != nullptr) {
			for (const ecs::RoomDetectionSystem::RoomRecord& record : detection->rooms()) {
				rooms.push_back({.frame = record.frame, .ring = &record.ring, .holes = &record.holes, .areaDoubled = record.areaDoubled});
			}
		}
		waysOut = construction::waysOut(constructionWorld, rooms, impassable);
	}

	std::vector<ecs::EntityID> LockedInWarning::peopleLockedIn(ecs::World& world) const {
		std::vector<ecs::EntityID> people;
		if (std::ranges::all_of(waysOut, [](construction::WayOut way) { return way == construction::WayOut::Open; })) {
			return people;
		}
		for (auto [entity, colonist, member, location] : world.view<ecs::Colonist, ecs::ColonyMember, ecs::Location>()) {
			const std::optional<std::size_t> room = construction::smallestRoomAt(rooms, location.point);
			if (!room.has_value() || waysOut[*room] == construction::WayOut::Open) {
				continue;
			}
			// With the locked door taken down and its wall solid, no lock holds him, and he is no less shut in.
			if (waysOut[*room] == construction::WayOut::Locked || std::ranges::binary_search(named, entity) || dismissed.contains(entity)) {
				people.push_back(entity);
			}
		}
		std::ranges::sort(people);
		return people;
	}

	void LockedInWarning::warnOf(const ecs::World& world, const std::vector<ecs::EntityID>& lockedIn) {
		std::erase_if(dismissed, [&lockedIn](ecs::EntityID person) { return !std::ranges::binary_search(lockedIn, person); });
		std::vector<ecs::EntityID> toName;
		std::ranges::copy_if(lockedIn, std::back_inserter(toName), [this](ecs::EntityID person) { return !dismissed.contains(person); });
		if (toName == named) {
			return;
		}
		named = std::move(toName);
		if (named.empty()) {
			callbacks.takeDown();
			return;
		}
		callbacks.show(named.front(), namesOf(world, named), [this] {
			dismissed.insert(named.begin(), named.end());
			named.clear();
		});
	}

} // namespace world_sim
