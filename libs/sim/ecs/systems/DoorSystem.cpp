#include "DoorSystem.h"

#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Packaged.h"
#include "../components/WildAnimal.h"
#include "MovementSystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ItemClearance.h>
#include <globe/Place.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace ecs {

namespace cons = construction;
using cons::DoorSetting;

namespace {
	// The neededTick of a door first seen, until it is known whether a body is in it.
	constexpr std::uint64_t kFirstSeen = std::numeric_limits<std::uint64_t>::max();

	// Many more than open and close between two of vision's passes.
	constexpr std::size_t kChangesKept = 1024;

	// More than any pile or crate reaches from its point.
	constexpr float kThingReachMeters = 3.0F;

	// Ground set down flush with a doorway, which a drop takes for clear of it, is not in it.
	constexpr float kFlushMeters = static_cast<float>(construction::kFlushToleranceMm) * 1e-3F + 1e-3F;
} // namespace

void DoorSystem::setConstructionWorld(const cons::ConstructionWorld* world) {
	constructionWorld = world;
	constructionVersion.reset();
	settingVersion = 0;
	if (!doors.empty()) {
		forgetChanges();
	}
	doors.clear();
	openDoors.clear();
	doorways = {};
	routes.clear();
	reaching.clear();
	doorsHeld.clear();
	++doorsRevision;
}

const DoorSystem::Door* DoorSystem::find(cons::OpeningId door) const {
	const auto found = std::ranges::lower_bound(doors, door, {}, &Door::id);
	return found != doors.end() && found->id == door ? &*found : nullptr;
}

std::optional<DoorSystem::DoorState> DoorSystem::stateOf(cons::OpeningId door) const {
	const Door* found = find(door);
	return found != nullptr ? std::optional(found->state) : std::nullopt;
}

std::unordered_set<cons::OpeningId> DoorSystem::openOnes() const {
	std::unordered_set<cons::OpeningId> open;
	for (const Door& door : doors) {
		if (door.state.isOpen) {
			open.insert(door.id);
		}
	}
	return open;
}

std::optional<cons::OpeningId> DoorSystem::doorwayReachedBy(EntityID thing) const {
	const auto found = std::ranges::find(reaching, thing, &InDoorway::thing);
	return found != reaching.end() ? std::optional(found->door) : std::nullopt;
}

std::optional<DoorSystem::Passage> DoorSystem::passageOf(cons::OpeningId door) const {
	const Door* found = find(door);
	if (found == nullptr) {
		return std::nullopt;
	}
	return Passage{.people = found->state.isOpen || found->setting != DoorSetting::LockedClosed, .animals = found->isClearForAnimals};
}

std::span<const DoorSystem::RouteDoor> DoorSystem::doorsOnRoute(EntityID mover) const {
	const auto found = routes.find(mover);
	return found != routes.end() ? std::span<const RouteDoor>(found->second.doors) : std::span<const RouteDoor>();
}

void DoorSystem::update(float deltaTime) {
	if (constructionWorld == nullptr) {
		return;
	}
	const TimeSystem* time = world->tryGetSystem<TimeSystem>();
	gameTime = time != nullptr ? time->simulationSeconds() : 0.0;
	refreshDoors();

	const float scaledDeltaTime = time != nullptr ? deltaTime * time->speedScale() : deltaTime;
	if (scaledDeltaTime <= 0.0F) {
		return; // paused: no door moves, and a setting waits
	}
	++tick;
	clock += static_cast<double>(scaledDeltaTime);
	needWhereBodiesStand(); // by the settings as they were, so that a lock never shuts on somebody who got in before it
	lookAtThings();
	takeUpSettings();
	if (doors.empty()) {
		routes.clear();
		return;
	}
	needWhereRoutesGo(scaledDeltaTime);
	closeUnneeded();
}

template <typename Visit>
void DoorSystem::visitDoorwaysHolding(const world::WorldPoint& body, float radiusMeters, const Visit& visit) const {
	const geometry::globe::SpaceBox box =
		geometry::globe::boxAt(world::WorldGrid::active().planet(), geometry::globe::directionOf(body.place()))
			.grown(static_cast<std::int64_t>(std::ceil(radiusMeters * 1000.0F)));
	doorways.any(box, [&](std::int32_t slot) {
		if (doors[static_cast<std::size_t>(slot)].doorway.holdsPartOf(body, static_cast<double>(radiusMeters))) {
			visit(static_cast<std::size_t>(slot));
		}
		return false;
	});
}

void DoorSystem::refreshDoors() {
	if (constructionVersion == constructionWorld->version()) {
		return;
	}
	constructionVersion = constructionWorld->version();

	doorsRead.clear();
	bool changed = false;
	bool isNew = false;
	auto known = doors.begin();
	for (const cons::Opening& opening : constructionWorld->openings()) {
		std::optional<Doorway> doorway = Doorway::of(*constructionWorld, opening);
		if (!doorway.has_value()) {
			continue;
		}
		while (known != doors.end() && known->id < opening.id) {
			++known;
		}
		Door& door = doorsRead.emplace_back();
		if (known != doors.end() && known->id == opening.id) {
			door = *known;
			changed = changed || door.doorway.corners != doorway->corners;
		} else {
			door = {.id = opening.id, .setting = opening.setting};
			door.state.isOpen = opening.setting == DoorSetting::AlwaysOpen;
			door.isClearForAnimals = door.state.isOpen;
			door.neededTick = kFirstSeen;
			isNew = true;
		}
		door.doorway = *std::move(doorway);
	}
	const bool cameOrWent = isNew || doorsRead.size() != doors.size();
	if (!changed && !cameOrWent) {
		return;
	}
	if (cameOrWent) {
		forgetChanges();
	}
	doors.swap(doorsRead);
	doorways = {};
	const geometry::globe::Planet&	   planet = world::WorldGrid::active().planet();
	std::vector<geometry::globe::Place> corners;
	for (std::size_t slot = 0; slot < doors.size(); ++slot) {
		corners.clear();
		for (const world::WorldPoint& corner : doors[slot].doorway.corners) {
			corners.push_back(corner.place());
		}
		doorways.insert(static_cast<std::int32_t>(slot), geometry::globe::boxRound(planet, corners));
	}
	++doorsRevision;
	if (std::ranges::any_of(doors, [](const Door& door) { return door.neededTick == kFirstSeen; })) {
		for (auto [entity, location, body] : world->view<Location, AgentRadius>()) {
			visitDoorwaysHolding(location.point, body.radiusMeters, [this](std::size_t slot) {
				Door& door = doors[slot];
				if (door.neededTick == kFirstSeen) {
					door.state.isOpen = true;
					door.isClearForAnimals = true; // while one is in it
					door.neededAt = clock;
					door.neededAtGameTime = gameTime;
				}
			});
		}
		for (Door& door : doors) {
			door.neededTick = door.neededTick == kFirstSeen ? 0 : door.neededTick;
		}
	}
	listOpenDoors();
}

void DoorSystem::listOpenDoors() {
	openDoors.clear();
	openDoors.reserve(doors.size());
	for (std::size_t slot = 0; slot < doors.size(); ++slot) {
		if (doors[slot].state.isOpen && doors[slot].setting != DoorSetting::AlwaysOpen) {
			openDoors.push_back(slot);
		}
	}
}

void DoorSystem::takeUpSettings() {
	if (settingVersion == constructionWorld->doorSettingVersion() && !isHeldNew) {
		return;
	}
	settingVersion = constructionWorld->doorSettingVersion();
	isHeldNew = false;
	auto opening = constructionWorld->openings().begin();
	for (Door& door : doors) {
		while (opening->id < door.id) {
			++opening;
		}
		const DoorSetting setting = std::ranges::binary_search(doorsHeld, door.id) ? DoorSetting::AlwaysOpen : opening->setting;
		if (door.setting == setting) {
			continue;
		}
		if (door.setting == DoorSetting::AlwaysOpen) {
			door.neededAt = clock; // it was needed until now
			door.neededAtGameTime = gameTime;
		}
		door.setting = setting;
		if (door.setting == DoorSetting::AlwaysOpen) {
			door.isClearForAnimals = true;
			if (!door.state.isOpen) {
				set(door, true);
			}
		}
	}
	listOpenDoors();
}

void DoorSystem::set(Door& door, bool isOpen) {
	door.state.isOpen = isOpen;
	++door.state.revision;
	if (lastChanged.size() == kChangesKept) {
		lastChanged.erase(lastChanged.begin(), lastChanged.begin() + kChangesKept / 2);
	}
	lastChanged.push_back(door.id);
	++stateChanges;
}

void DoorSystem::forgetChanges() {
	lastChanged.clear();
	++stateChanges;
}

std::optional<std::span<const cons::OpeningId>> DoorSystem::changedSince(std::uint64_t version) const {
	if (version > stateChanges || stateChanges - version > lastChanged.size()) {
		return std::nullopt;
	}
	return std::span(lastChanged).last(static_cast<std::size_t>(stateChanges - version));
}

void DoorSystem::need(Door& door) {
	door.neededTick = tick;
	door.neededAt = clock;
	door.neededAtGameTime = gameTime;
	if (!door.state.isOpen) {
		set(door, true);
		openDoors.push_back(static_cast<std::size_t>(&door - doors.data()));
	}
}

void DoorSystem::needWhereBodiesStand() {
	for (auto [entity, location, body] : world->view<Location, AgentRadius>()) {
		visitDoorwaysHolding(location.point, body.radiusMeters, [this, entity](std::size_t slot) {
			Door&	   door = doors[slot];
			const bool isAnimal = world->hasComponent<WildAnimal>(entity);
			if (isAnimal) {
				door.animalTick = tick;
			}
			if (door.state.isOpen || (door.setting != DoorSetting::LockedClosed && !isAnimal)) {
				need(door);
			}
		});
	}
}

void DoorSystem::lookAtThings() {
	const bool sameDoors = doorsLookedAt == doorsRevision;
	if (!sameDoors) {
		doorsLookedAt = doorsRevision;
		piles.clear();
		crates.clear();
		reaching.clear();
	}

	// Every thing is compared with what it was, and only those that differ are looked up against the doorways: what comes
	// goes last in its view, and what goes has the last put in its place, so few move.
	thingsNew.clear();
	bool	   isChanged = !sameDoors;
	const auto forget = [&](EntityID thing) { std::erase_if(reaching, [thing](const InDoorway& each) { return each.thing == thing; }); };
	const auto see = [&](std::vector<Lying>& known, std::size_t index, const Lying& now) {
		if (index == known.size()) {
			known.emplace_back();
		} else if (known[index] == now) {
			return;
		}
		forget(known[index].thing);
		known[index] = now;
		thingsNew.push_back(now);
	};
	const auto endAt = [&](std::vector<Lying>& known, std::size_t count) {
		for (std::size_t index = count; index < known.size(); ++index) {
			forget(known[index].thing);
			isChanged = true;
		}
		known.resize(count);
	};
	std::size_t count = 0;
	for (auto [pile, stack, location] : world->view<ResourceStack, Location>()) {
		see(piles, count++, {.thing = pile, .at = location.point, .quantity = stack.quantity});
	}
	endAt(piles, count);
	count = 0;
	for (auto [crate, packaged, location] : world->view<Packaged, Location>()) {
		see(crates, count++, {.thing = crate, .at = location.point, .isCarried = packaged.beingCarried});
	}
	endAt(crates, count);
	if (!isChanged && thingsNew.empty()) {
		return;
	}

	for (const Lying& each : thingsNew) {
		visitDoorwaysHolding(each.at, kThingReachMeters, [&](std::size_t slot) {
			const Doorway&	doorway = doors[slot].doorway;
			const GroundBox door{.half = glm::vec2(doorway.halfMeters), .along = glm::vec2(doorway.along)};
			const GroundBox covered = thingGround ? thingGround(each.thing) : GroundBox{};
			if (groundBoxesMeet({0.0F, 0.0F}, door, doorway.frame.meters(each.at), covered, -kFlushMeters)) {
				reaching.push_back({.thing = each.thing, .door = doors[slot].id, .isCarried = each.isCarried});
			}
		});
	}
	std::vector<cons::OpeningId> held;
	for (const InDoorway& each : reaching) {
		if (!each.isCarried) {
			held.push_back(each.door);
		}
	}
	std::ranges::sort(held);
	const auto repeated = std::ranges::unique(held);
	held.erase(repeated.begin(), repeated.end());
	if (!sameDoors || held != doorsHeld) {
		doorsHeld = std::move(held);
		isHeldNew = true;
	}
}

void DoorSystem::needWhereRoutesGo(float scaledDeltaTime) {
	const MovementSystem* movement = world->tryGetSystem<MovementSystem>();
	const double		  openAhead = static_cast<double>(assets::ConstructionRegistry::Get().constraints().openAheadMeters);
	std::size_t			  walking = 0;
	for (auto [entity, location, target, path] : world->view<Location, MovementTarget, NavPath>()) {
		if (!target.active || path.done()) {
			continue;
		}
		Route& route = routes[entity];
		route.lastTick = tick;
		++walking;
		if (route.number != path.routeNumber || route.doorsRevision != doorsRevision) {
			listDoors(location.point, path, route);
		}
		while (route.next < route.doors.size() && route.doors[route.next].lastLeg < path.current) {
			++route.next;
		}
		if (route.next == route.doors.size() || world->hasComponent<WildAnimal>(entity)) {
			continue;
		}
		// However fast he goes, a door he walks straight at opens before any of him is in it. On a slant his side can be in it first.
		const AgentRadius* body = world->getComponent<AgentRadius>(entity);
		const float		   radius = body != nullptr ? body->radiusMeters : 0.0F;
		const float		   ground = movement != nullptr ? movement->groundSpeedScale(location.point) : 1.0F;
		needAhead(location.point, std::max(openAhead, static_cast<double>(radius + (target.speed * ground * scaledDeltaTime))), path, route);
	}
	if (routes.size() != walking) {
		std::erase_if(routes, [this](const auto& entry) { return entry.second.lastTick != tick; });
	}
}

void DoorSystem::needAhead(const world::WorldPoint& at, double reachMeters, const NavPath& path, const Route& route) {
	const std::vector<world::WorldPoint>& waypoints = path.waypoints;
	const double						  toCorner = world::distanceMeters(at, waypoints[path.current]);
	std::size_t							  leg = path.current;
	double								  toLegEnd = toCorner; // along the route
	for (std::size_t index = route.next; index < route.doors.size(); ++index) {
		const RouteDoor& door = route.doors[index];
		double			 ahead = 0.0; // to the near face, along the route
		if (door.firstLeg <= path.current) {
			if (door.lastLeg == path.current && toCorner <= world::distanceMeters(door.leaves, waypoints[path.current])) {
				continue; // passed
			}
			if (door.firstLeg == path.current) {
				ahead = toCorner - world::distanceMeters(door.enters, waypoints[path.current]);
			}
		} else {
			for (; leg + 1 < door.firstLeg && toLegEnd <= reachMeters; ++leg) {
				toLegEnd += world::distanceMeters(waypoints[leg], waypoints[leg + 1]);
			}
			ahead = toLegEnd + world::distanceMeters(waypoints[leg], door.enters);
		}
		if (ahead > reachMeters) {
			return;
		}
		if (doors[door.slot].setting != DoorSetting::LockedClosed) {
			need(doors[door.slot]);
		}
	}
}

void DoorSystem::listDoors(const world::WorldPoint& at, const NavPath& path, Route& route) const {
	route.number = path.routeNumber;
	route.doorsRevision = doorsRevision;
	route.next = 0;
	route.doors.clear();
	const geometry::globe::Planet&				   planet = world::WorldGrid::active().planet();
	std::vector<std::pair<Doorway::Span, std::size_t>> crossed; // on one leg, each with its slot
	world::WorldPoint							   from = at;
	bool										   endsInDoorway = false; // the leg before
	for (std::size_t leg = path.current; leg < path.waypoints.size(); ++leg) {
		const world::WorldPoint& to = path.waypoints[leg];
		crossed.clear();
		doorways.any(geometry::globe::boxRound(planet, std::array{from.place(), to.place()}), [&](std::int32_t visited) {
			const auto slot = static_cast<std::size_t>(visited);
			if (const std::optional<Doorway::Span> span = doors[slot].doorway.spanOf(from, to);
				span.has_value() && std::ranges::find(crossed, slot, &std::pair<Doorway::Span, std::size_t>::second) == crossed.end()) {
				crossed.emplace_back(*span, slot);
			}
			return false;
		});
		std::ranges::sort(crossed, {}, [](const auto& crossing) { return crossing.first.enters; });
		for (const auto& [span, slot] : crossed) {
			const world::WorldPoint leaves = world::lerp(from, to, span.leaves);
			if (endsInDoorway && span.enters == 0.0 && route.doors.back().slot == slot) {
				route.doors.back().lastLeg = leg;
				route.doors.back().leaves = leaves;
				continue;
			}
			route.doors.push_back({
				.door = doors[slot].id,
				.firstLeg = leg,
				.lastLeg = leg,
				.enters = world::lerp(from, to, span.enters),
				.leaves = leaves,
				.slot = slot,
			});
		}
		endsInDoorway = !crossed.empty() && crossed.back().first.leaves == 1.0;
		from = to;
	}
}

void DoorSystem::closeUnneeded() {
	if (openDoors.empty()) {
		return;
	}
	const double		holdOpen = static_cast<double>(assets::ConstructionRegistry::Get().constraints().holdOpenSeconds);
	const VisionSystem* vision = world->tryGetSystem<VisionSystem>();
	std::erase_if(openDoors, [&](std::size_t slot) {
		Door& door = doors[slot];
		door.isClearForAnimals = door.isClearForAnimals && door.animalTick == tick;
		if (door.neededTick == tick) {
			return false;
		}
		// The look after it was last needed is the one that takes in the end of the walk through it.
		const bool seen = vision == nullptr || vision->lastPassAt().value_or(door.neededAtGameTime) > door.neededAtGameTime;
		if (door.setting != DoorSetting::LockedClosed && (clock - door.neededAt < holdOpen || !seen)) {
			return false;
		}
		set(door, false);
		return true;
	});
}

} // namespace ecs
