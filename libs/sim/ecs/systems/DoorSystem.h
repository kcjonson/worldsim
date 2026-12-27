#pragma once

// DoorSystem - whether each built door is open or closed (docs/technical/doors.md 3).
//
// An ordinary door is open while somebody needs it, and until holdOpenSeconds after: a body stands in the doorway, or a
// walking mover's route goes through it and he has come up to it. An always-open one is open.
// Any body in a locked door holds it while it is still open; once shut, no body opens it.
// While a pile or a crate reaches into a doorway, its door is an always-open one, whatever its setting.
// An animal opens no door, and holds an open one only by standing in it. Only an always-open door lets one in.
//
// The state moves nothing else: not ConstructionWorld::version(), not the nav mesh, not a route.

#include "../EntityID.h"
#include "../ISystem.h"
#include "../components/ResourceStack.h"
#include "Doorway.h"

#include <construction/ConstructionWorld.h>
#include <globe/SpaceGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecs {

struct Location;
struct MovementTarget;
struct NavPath;

/// Priority: 44, before VisionSystem (45), on where bodies stood at the end of the tick before.
class DoorSystem : public ISystem {
  public:
	struct DoorState {
		bool		  isOpen = false;
		std::uint64_t revision = 0; // moves each time this door opens or closes
	};

	/// Whose bodies the doorway is clear for (WallCollisionSystem); to the rest it is wall.
	struct Passage {
		bool people = false;  // unless locked and shut
		bool animals = false; // while always open and, after that, until no animal is left in it
	};

	/// A door a mover's route goes through. Leg n of a route ends at its waypoint n. A doorway with a waypoint in it is
	/// entered on one leg and left on a later one.
	struct RouteDoor {
		construction::OpeningId door = construction::kInvalidOpening;
		std::size_t				firstLeg = 0;
		std::size_t				lastLeg = 0;
		world::WorldPoint		enters; // at the doorway's near face
		world::WorldPoint		leaves;
		std::size_t				slot = 0; // into `doors`
	};

	void update(float deltaTime) override;

	[[nodiscard]] int		  priority() const override { return 44; }
	[[nodiscard]] const char* name() const override { return "Doors"; }

	/// The world whose doors open and close. Null: none. Does not take ownership.
	void setConstructionWorld(const construction::ConstructionWorld* world);

	/// The ground a pile or a crate covers as it is drawn, about its point. Unset: its point alone.
	using ThingGround = std::function<GroundBox(EntityID thing)>;
	void setThingGround(ThingGround ground) { thingGround = std::move(ground); }

	/// None for an opening that is no built door, and for one built since the last update.
	[[nodiscard]] std::optional<DoorState> stateOf(construction::OpeningId door) const;

	[[nodiscard]] std::unordered_set<construction::OpeningId> openOnes() const;

	/// The door whose doorway a pile or a crate reaches into, as of the last update. A crate in somebody's arms is still where
	/// he lifted it.
	[[nodiscard]] std::optional<construction::OpeningId> doorwayReachedBy(EntityID thing) const;

	/// The doors kept open by things in them, ascending.
	[[nodiscard]] const std::vector<construction::OpeningId>& heldByThings() const { return doorsHeld; }

	/// None as for stateOf. By the setting as last taken up, so one changed in a pause waits it out.
	[[nodiscard]] std::optional<Passage> passageOf(construction::OpeningId door) const;

	/// Moves when any door opens or closes, or one comes or goes, and at nothing else. In a pause only the last two happen.
	[[nodiscard]] std::uint64_t stateVersion() const { return stateChanges; }

	/// The doors that opened or closed since stateVersion was `version`, oldest first, one for each time. None when any came or
	/// went since, or it was too long ago: then every door may be another than it was. Good until the next update.
	[[nodiscard]] std::optional<std::span<const construction::OpeningId>> changedSince(std::uint64_t version) const;

	/// The doors the mover's route goes through, in the order he comes to them, from where he was when the list was made: at the
	/// first update after the route landed, and again when a door is built, taken out, or moved. Those he has passed since stay in it.
	/// An animal's are listed too, though it opens none of them.
	[[nodiscard]] std::span<const RouteDoor> doorsOnRoute(EntityID mover) const;

  private:
	struct Door {
		construction::OpeningId	  id = construction::kInvalidOpening;
		Doorway					  doorway;
		construction::DoorSetting setting = construction::DoorSetting::Ordinary; // as last taken up, which waits out a pause; AlwaysOpen while held by a thing
		DoorState				  state;
		bool					  isClearForAnimals = false;
		std::uint64_t			  animalTick = 0; // when an animal was last in it
		std::uint64_t			  neededTick = 0;
		double					  neededAt = 0.0;		  // on `clock`
		double					  neededAtGameTime = 0.0; // TimeSystem::simulationSeconds
	};

	struct Route {
		std::uint64_t		   number = 0;
		std::uint64_t		   doorsRevision = 0; // 0 until its doors are listed
		std::uint64_t		   lastTick = 0;
		std::size_t			   next = 0; // the first of `doors` he may not have passed
		std::vector<RouteDoor> doors;
	};

	[[nodiscard]] const Door* find(construction::OpeningId door) const;

	/// Takes up the doors built, taken out, or moved since the last update.
	void refreshDoors();
	void takeUpSettings();
	/// Finds the things that reach into doorways again, when any by one, or a doorway, has changed.
	void lookAtThings();
	void need(Door& door);
	void set(Door& door, bool isOpen);
	void forgetChanges();
	void needWhereBodiesStand();
	void needWhereRoutesGo(float scaledDeltaTime);
	void needAhead(const world::WorldPoint& at, double reachMeters, const NavPath& path, const Route& route);
	void listDoors(const world::WorldPoint& at, const NavPath& path, Route& route) const;
	void closeUnneeded();
	/// Calls `visit(slot)` for every doorway some part of the body is in.
	template <typename Visit> void visitDoorwaysHolding(const world::WorldPoint& body, float radiusMeters, const Visit& visit) const;
	void listOpenDoors();

	const construction::ConstructionWorld* constructionWorld = nullptr;
	std::optional<std::uint64_t>		   constructionVersion;
	std::uint64_t						   settingVersion = 0;

	std::vector<Door>			doors;	   // ascending id
	std::vector<Door>			doorsRead; // refreshDoors' scratch
	std::vector<std::size_t>	openDoors; // the slots of those that may close: open, and not always open
	geometry::globe::SpaceGrid	doorways;  // by slot
	std::uint64_t				doorsRevision = 1; // moves when a doorway comes, goes, or moves
	std::uint64_t				stateChanges = 0;

	std::vector<construction::OpeningId> lastChanged; // the last of stateChanges, one door each

	struct Lying {
		EntityID		  thing = kInvalidEntity;
		world::WorldPoint at;
		uint32_t		  quantity = 0; // a pile's
		bool			  isCarried = false;

		friend bool operator==(const Lying&, const Lying&) = default;
	};
	struct InDoorway {
		EntityID				thing = kInvalidEntity;
		construction::OpeningId door = construction::kInvalidOpening;
	};
	/// Which piles lie by a doorway changes when one comes or goes, or a doorway does: none moves.
	struct PilesBy {
		std::uint64_t doors = 0;
		std::uint64_t stacks = 0;
		std::uint64_t locations = 0;

		friend bool operator==(const PilesBy&, const PilesBy&) = default;
	};
	ThingGround							 thingGround;
	std::vector<EntityID>				 pilesNear;
	PilesBy								 pilesReadAt;
	std::vector<Lying>					 lying; // the piles by a doorway and every crate, as last looked at
	std::vector<Lying>					 lyingNow; // lookAtThings' scratch
	std::vector<InDoorway>				 reaching;
	std::vector<construction::OpeningId> doorsHeld;
	bool								 isHeldNew = false; // since the settings were last taken up

	std::unordered_map<EntityID, Route> routes; // of those walking one

	std::uint64_t tick = 0;
	double		  clock = 0.0; // seconds of the ticks run, at the player's speed
	double		  gameTime = 0.0;
};

} // namespace ecs
