#include "DoorSystem.h"

#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/WildAnimal.h"
#include "MovementSystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include <assets/ConstructionRegistry.h>
#include <construction/OpeningGeometry.h>
#include <globe/Place.h>
#include <world/coordinates/WorldGrid.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace ecs {

namespace cons = construction;
using cons::DoorSetting;

namespace {
	// Collision leaves a body against a wall by up to a place's rounding inside it: he is beside the doorway, not in it.
	constexpr double kTouchMeters = 0.002;

	// The neededTick of a door first seen, until it is known whether a body is in it.
	constexpr std::uint64_t kFirstSeen = std::numeric_limits<std::uint64_t>::max();
} // namespace

bool DoorSystem::Doorway::holdsPartOf(const world::WorldPoint& body, double radiusMeters) const {
	if (!frame.reaches(body)) {
		return false;
	}
	const glm::dvec2 at = frame.metersExact(body);
	const glm::dvec2 off = glm::max(glm::abs(glm::dvec2(glm::dot(at, along), glm::dot(at, across))) - halfMeters, glm::dvec2(0.0));
	return glm::length(off) < radiusMeters - kTouchMeters;
}

std::optional<DoorSystem::Doorway::Span> DoorSystem::Doorway::spanOf(const world::WorldPoint& from, const world::WorldPoint& to) const {
	if (!frame.reaches(from) || !frame.reaches(to)) {
		return std::nullopt;
	}
	const glm::dvec2 start = frame.metersExact(from);
	const glm::dvec2 run = frame.metersExact(to) - start;
	Span			 span{.enters = 0.0, .leaves = 1.0};
	for (const auto& [axis, half] : {std::pair{along, halfMeters.x}, std::pair{across, halfMeters.y}}) {
		const double at = glm::dot(start, axis);
		const double step = glm::dot(run, axis);
		if (step == 0.0) {
			if (std::abs(at) >= half) {
				return std::nullopt;
			}
			continue;
		}
		const double one = (-half - at) / step;
		const double other = (half - at) / step;
		span.enters = std::max(span.enters, std::min(one, other));
		span.leaves = std::min(span.leaves, std::max(one, other));
	}
	return span.enters < span.leaves ? std::optional(span) : std::nullopt;
}

std::optional<DoorSystem::Doorway> DoorSystem::doorwayOf(const cons::ConstructionWorld& world, const cons::Opening& opening) {
	const cons::WallSegment* wall = world.getSegment(opening.segment);
	if (wall == nullptr || opening.state != cons::FoundationState::Built || !cons::isDoor(opening)) {
		return std::nullopt;
	}
	const world::Frame&	 structure = world.structureFrame(wall->structure);
	const geometry::Ring footprint = cons::openingFootprint(world, structure, opening);
	if (footprint.size() != 4) {
		return std::nullopt;
	}
	Doorway doorway;
	doorway.corners = structure.ring(footprint);
	doorway.frame = world::Frame::at(world::lerp(doorway.corners[0], doorway.corners[2], 0.5));
	const glm::dvec2 corner = doorway.frame.metersExact(doorway.corners[1]);
	const glm::dvec2 along = corner - doorway.frame.metersExact(doorway.corners[0]);
	const glm::dvec2 across = doorway.frame.metersExact(doorway.corners[2]) - corner;
	doorway.halfMeters = {glm::length(along) * 0.5, glm::length(across) * 0.5};
	doorway.along = glm::normalize(along);
	doorway.across = glm::normalize(across);
	return doorway;
}

void DoorSystem::setConstructionWorld(const cons::ConstructionWorld* world) {
	constructionWorld = world;
	constructionVersion.reset();
	settingVersion = 0;
	stateChanges += doors.empty() ? 0 : 1;
	doors.clear();
	openDoors.clear();
	doorways = {};
	routes.clear();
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
		std::optional<Doorway> doorway = doorwayOf(*constructionWorld, opening);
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
	stateChanges += cameOrWent ? 1 : 0;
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
	if (settingVersion == constructionWorld->doorSettingVersion()) {
		return;
	}
	settingVersion = constructionWorld->doorSettingVersion();
	auto opening = constructionWorld->openings().begin();
	for (Door& door : doors) {
		while (opening->id < door.id) {
			++opening;
		}
		if (door.setting == opening->setting) {
			continue;
		}
		if (door.setting == DoorSetting::AlwaysOpen) {
			door.neededAt = clock; // it was needed until now
			door.neededAtGameTime = gameTime;
		}
		door.setting = opening->setting;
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
	++stateChanges;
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
