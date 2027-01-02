#pragma once

// NavigationSystem - the game's one nav mesh and the queries over it
// (docs/technical/world-coordinates.md sections 6 and 9, nav-mesh-variable-resolution.md 4.1 and 4.4).
//
// One persistent geometry::globe::PatchableMesh, grown by movers alone (the camera has no bearing
// on it): ground and water, built walls and doors, and placed obstacles. Routes,
// connectivity (connected), and every position check (validity, buildability, stand points, the
// landing) read it. What goes in and when is nav::globe::NavFeed's; this hands it the movers, the
// walls, and the things that stand on the ground, and runs its patches.
//
// A mover never walks to where he would see past meshed ground (stepWithinSight): one whose next
// ground cannot go in yet stands at that edge, his route and task kept, and walks on once it lands.
// endTick() hands the tick's patch to the patch worker after every system has run, then one width
// refresh. The next update() or the first query waits for it, so a query always sees exactly the
// patch gathered through the previous tick, however long the worker took, and nothing reads the
// mesh while it is patched. Points on meshed ground route to each other wherever they are.
//
// Route requests (requestRoute) are searched by a second worker, one slice of nav::globe::RouteQueue
// a tick, reading the mesh while the main thread goes on with its frame. A tick:
//  1. update() waits for the patch job, which itself waited for the last slice, and for that slice
//     when no job followed it. The mesh's reports since that slice go to the queue, which delivers
//     the answers and takes in the requests made since, then the next slice starts.
//  2. The rest of update(), the other systems, and every query read the mesh alongside the slice;
//     all of it is const reads (the mesh keeps no lazily built state).
//  3. endTick() starts the patch job, which waits for the slice before it writes.
//
// A placed obstacle in the mesh blocks routes. It keeps its interior triangles, so a mover standing
// in one reads on a placed-obstacle face (isOnMesh), which the forward snap moves it out of.
// Placement, spawning, drops and construction treat a placed obstacle in the mesh as blocked
// (isValidPosition and the walkers built on it). Position checks read the mesh alone, never the
// placement data: the mesh keeps what a mover meshed after its chunk unloads, and the placement data
// does not.
//
// Staleness (spec 4.6): generation() moves once for each joined patch that can change any route; of
// the routes current before it, those that what it closed crosses go stale. Leaving, a placed
// obstacle only opens ground and marks nobody.
//
// Door settings (docs/technical/doors.md 5): a locked door is closed to every person, and any door
// not always open to every animal. That changes nothing in the mesh; it is a list the searches and
// the position queries are given (nav::ClosedDoors), taken up once a tick while time runs. Whether a
// door stands open or shut is never read.

#include "../ColliderEntityIndex.h"
#include "../EntityID.h"
#include "../ISystem.h"
#include "StandPoints.h"

#include <assets/placement/RemovalCursor.h>
#include <globe/GroundExtent.h>
#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <globe/SpaceGrid.h>
#include <nav/NavMesh.h>
#include <nav/PathQuery.h>

#include <nav/ClosedDoors.h>
#include <nav/globe/GroundNear.h>
#include <nav/globe/NavFeed.h>
#include <nav/globe/RouteQueue.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <glm/vec2.hpp>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets {
	class PlacementExecutor;
	struct CollisionShape;
	struct PlacedEntity;
}

namespace world::globe {
	class GroundChanges;
	class GroundKeeper;
}

namespace ecs {

// The built walls' collision bands, resolved once per ConstructionWorld version (NavigationSystem.cpp).
struct BuiltWallBands;
// What patches have changed since a WayLook last asked (NavigationSystem.cpp).
struct LandedPatches;

// Whether something can be built on an area. NotMeshed is an area with nothing against it on the ground that is
// meshed, and some of it, or all, where no mover has been near: nobody can say what is there.
enum class Buildability { Buildable, Unbuildable, NotMeshed };

/// Holds the nav mesh, patched from live world data, and serves path and placement queries.
///
/// Priority 51: below the AI/goal band (those sit at 50-60), so the patches the previous tick
/// gathered are joined before the goal systems query, and above any system that might mutate
/// the world mid-frame.
class NavigationSystem : public ISystem {
  public:
	NavigationSystem();
	~NavigationSystem() override;

	NavigationSystem(const NavigationSystem&) = delete;
	NavigationSystem& operator=(const NavigationSystem&) = delete;

	void update(float deltaTime) override;
	void endTick() override;

	[[nodiscard]] int		  priority() const override { return 51; }
	[[nodiscard]] const char* name() const override { return "NavigationSystem"; }

	// --- Resource injection (setter style; no heavy ctor deps) ----------------

	// Nav meshes the ground `keeper` keeps, held by the movers.
	void setGround(world::globe::GroundKeeper* keeper);

	// The radius of ground the landing meshes round the drop: the crew saw it as they came down.
	static constexpr float kLandingSightMeters = 150.0F;
	// How far round the drop the ground has to be held and placed before the landing: all that meshing it reads.
	[[nodiscard]] static double landingGroundMeters();
	// The farthest point along `from` -> `to` that `mover` may walk to with what he sees (his sight
	// distance round him) still inside the last limit of his in the mesh: `to` when all of it is,
	// the point where the step leaves it, or, already past it, `to` only when that comes no farther
	// out. `from` for a mover with no limit in the mesh yet: he stands until his first one lands. A wild animal, which
	// has no disc and meshes nothing, gets `to` only inside another mover's served limit: the limit bounds where it may
	// step, it does not make the ground there walkable; the off-mesh recovery handles the rest.
	// Movement takes each stride through it.
	[[nodiscard]] world::WorldPoint stepWithinSight(EntityID mover, world::WorldPoint from, world::WorldPoint to) const;

	// Detail comes from `executor`'s chunk indices, and only for chunks whose things are placed
	// (GroundKeeper::isPlaced). Removals the executor made before this call are discarded. Required once the ground is set.
	void setPlacementData(assets::PlacementExecutor* executor);

	// Walls are diffed against this world from the next update on.
	void setConstructionWorld(const construction::ConstructionWorld* world);

	// --- Queries (each waits for the patches in flight first) -------------------

	// Routes under the time budget, asked for by ticket and answered on a later tick.
	//
	// requestRoute asks for the shortest walk from `start` to whichever of `goals` is
	// nearest on foot, for a disc of `agentRadiusMeters` under `belief` (a default BeliefFilter routes
	// over truth, one built from a colonist's known walls and openings over what he remembers). The
	// belief's sets are copied at the call. The doors closed to `mover` block it, and with no mover those closed to a
	// person; its closedOpenings are filled in here. Somebody in a closed doorway may leave it on either side. A placed
	// obstacle blocks a route. Answered at once, with no search, when the start is off meshed ground or no goal stands on meshed ground
	// connected to the start's (component labels, read where the search stands each end: a point on
	// the edge of a placed obstacle or a wall stands on the free triangle beside it): AwaitingMesh when
	// the start, or a goal, is off meshed ground inside a limit still on its way in (queued, or gathered
	// and not yet joined), else no known way. A search that finds no goal while another goal waits so is
	// AwaitingMesh too. Otherwise the search runs in the route slices,
	// a fixed count of expansions a tick shared by every request, and nothing limits it: it ends
	// by finding a goal or by exploring all the mover can reach.
	//
	// When an answer is takeable, in ticks: answered at once, from the call on; otherwise a request
	// made during tick t (or between ticks t and t + 1) is searched from tick t + 1's slice, and an
	// answer found in slice s is takeable from tick s + 1's update on, unless a patch that landed
	// after slice s changed a triangle the search read, which sends it back to search. So a short
	// search made during tick t is takeable from tick t + 2's update. Which tick depends only on
	// the requests, cancels, and world changes, never on thread timing. When other doors are closed to
	// the mover's kind than when he asked, his ticket is dropped, answered or not (routeTicketLive).
	//
	// "No known way" means the goals are not connected to the start by meshed ground, or there is
	// no way for this mover and belief on meshed ground. It is never a statement about the world:
	// unmeshed ground, or ground the mover has not seen, may hold a way.
	struct RouteAnswer {
		nav::RouteOutcome	   outcome	 = nav::RouteOutcome::NoKnownWay;
		std::int32_t		   goalIndex = -1; // into the request's goals; -1 unless Routed
		std::vector<world::WorldPoint> waypoints; // start to goal; empty unless Routed
		float				   lengthMeters = 0.0F;
		// The mesh the answer holds for: its component labels' epoch and its patch epoch when the
		// search last read it (at the call, for an answer given at once).
		std::uint64_t labelEpoch = 0;
		std::uint64_t patchEpoch = 0;
		std::uint32_t restarts	 = 0; // patches that changed what the search had read
		std::int64_t  expansions = 0; // of the search that answered, since its last restart
	};
	[[nodiscard]] nav::RouteTicket requestRoute(world::WorldPoint start, std::span<const world::WorldPoint> goals, float agentRadiusMeters,
												const geometry::nav::BeliefFilter& belief = {}, EntityID mover = kInvalidEntity);
	// A ticket whose answer, takeable at once, is no known way: for a mover who has tried the way nav knows and can't
	// follow it (MovementSystem), so whoever holds his ticket gives the route up as any other that failed.
	[[nodiscard]] nav::RouteTicket refusedRoute() { return routes.refuse(); }
	// The answer once takeable, removed by the take; nothing before then, or for a ticket that is not
	// live.
	[[nodiscard]] std::optional<RouteAnswer> takeRouteAnswer(nav::RouteTicket ticket);
	// Nav still holds the ticket: it is being searched, or its answer waits to be taken. False for a
	// ticket taken, cancelled, dropped (kUntakenAnswerTicks, a door setting changed, or the snap moved the
	// mover), or never issued: it will never answer, so whoever holds it asks again or gives up. Two lookups.
	[[nodiscard]] bool routeTicketLive(nav::RouteTicket ticket) const;
	// Whether a route of `mover`'s can start at `point`, as he believes the ground: with false, no known way from there says
	// nothing of the goals. No search.
	[[nodiscard]] bool canStartFrom(world::WorldPoint point, const geometry::nav::BeliefFilter& belief, EntityID mover) const;
	// Drops the request, its search, and its answer.
	void cancelRoute(nav::RouteTicket ticket);
	// An answer not taken this many ticks after it became takeable means the asker is gone (a mover
	// destroyed with a ticket out): the request and its answer are dropped, as cancelRoute would.
	static constexpr std::uint64_t kUntakenAnswerTicks = nav::globe::RouteQueue::kUntakenTicks;
	using RouteStats = nav::globe::RouteStats;
	[[nodiscard]] const RouteStats& routeStats() const { return routes.stats(); }

	// Is there a known way between two points, without a search: both stand on meshed ground and
	// their triangles carry the same component label. Same label means connected by meshed ground for
	// a mover of zero width with every wall read open; water and placed obstacles block.
	//   false: no known way. The points are not connected by meshed ground, or one is off it. Never a
	//   statement about the world: ground no mover has meshed may join them.
	//   true: necessary, not sufficient. Whether a given mover can get there, with its width and the
	//   walls it believes in, only a route request (requestRoute) answers.
	// A point inside a placed obstacle in the mesh stands on no label, so connected is false for it.
	// To ask about a target that is a placed obstacle (or stands in one), ask from where a mover would
	// stand to reach it: standPointsBeside, or nearestPathablePoint.
	// Two locates and a compare; reads the nav mesh's labels as of the last joined patch job.
	[[nodiscard]] bool connected(world::WorldPoint first, world::WorldPoint second) const;
	// The component label of the ground at `point`, as connected compares them: geometry::nav::kNoComponent
	// off meshed ground, in water, or inside a placed obstacle in the mesh. One locate. Two points with the
	// same label other than kNoComponent are connected.
	[[nodiscard]] geometry::nav::ComponentLabel componentAt(world::WorldPoint point) const;
	// Moves whenever ground that componentAt tells of is joined up otherwise. Doors are open to it, so no setting of one does.
	// Values never repeat.
	[[nodiscard]] std::uint64_t labelsEpoch() const;
	// The nav mesh's label epoch, or that of the last door setting to open a way when it is the later. It moves whenever
	// a way may have opened (ground arriving, a placed obstacle leaving, a wall or door removed or added, a door unlocked
	// or set always open, water re-derived) and when labels split or merge; a placed obstacle landing in open ground
	// leaves it. A "no known way" (from connected or a route answer's labelEpoch) holds while it has not moved. Values
	// never repeat.
	[[nodiscard]] std::uint64_t connectivityEpoch() const;
	// Moves whenever a door's setting closes it to anybody or opens it to them, as nav takes the setting up. The stand
	// points, wallBlocksReach, and wallBlocksWalking go by it, and neither ConstructionWorld::version() nor the mesh's
	// epoch moves with it.
	[[nodiscard]] std::uint64_t closedDoorsRevision() const { return closedDoors.revision(); }

	// A route's builtNavVersion once marked stale (the snap found no clear point ahead, or the mover strayed): a
	// value generation() never takes, so no re-stamp reads it as current.
	static constexpr std::uint64_t kStaleRoute = std::numeric_limits<std::uint64_t>::max();

	// True when `point` is on meshed ground (inside the union of the limits that went in), water
	// and walls included.
	[[nodiscard]] bool inSimArea(world::WorldPoint point) const;

	// Ground a mover may stand on: a face of the nav mesh a route can cross, which is anything but
	// water, placed obstacles included (a mover inside one stands on its face); any wall face reads open
	// (terrain-optimistic). False off meshed ground. Lets a path failure tell a stranded colonist
	// (recover by snapping back onto land) from one merely walled off.
	[[nodiscard]] bool isOnMesh(world::WorldPoint point) const;

	// Canonical world-position validity for spawn/placement/teleport/drops: a face of the nav mesh that
	// is neither water nor a placed obstacle (as meshed); any wall face reads open. False off meshed
	// ground. A placed obstacle no mover has meshed does not block it. Validity is owned by the runtime
	// nav mesh; neither the 3D world source nor the placement data is consulted. This is the ONE
	// predicate every world-positioning path goes through; do not reintroduce ad-hoc terrain
	// checks elsewhere.
	[[nodiscard]] bool isValidPosition(world::WorldPoint point) const;

	// The BuildableNow family (furniture) takes ground as it stands, so a placed obstacle refuses it;
	// the BuildableOnceCleared family (foundations, and the walls that stand on them) reads a placed
	// obstacle as the ground beneath it, because a foundation's site is cleared before anything is
	// built on it. Both refuse water, a fordable channel, and ground that isn't meshed.
	//
	// Ground something can be set up on as it stands, with nothing cleared first, at every part of the
	// closed polygon, vertices, edges, and interior: clear ground as isValidPosition reads it (water and
	// placed obstacles block, any wall face reads open) outside every fordable channel, since nothing
	// is built in a stream a mover could wade. Read exactly: every mesh triangle it meets is checked,
	// one it only touches included, and a polygon that reaches the mesh's edge is off it. A ring of
	// fewer than 3 points validates it as a line, one point as that point. The gate for furniture's
	// footprint (the placement tool and the /api/dev/spawn verb). An item packed up since the last update, which a pause
	// puts off, is gone from the ground already, here and for groundNear.
	[[nodiscard]] bool isAreaBuildableNow(const std::vector<world::WorldPoint>& polygon) const;

	// Whole-footprint buildability once the site is cleared: isAreaBuildableNow's exact check with
	// the mesh's placed obstacles read as the ground beneath them (ConstructionSystem turns them into
	// clear tasks). Water, a fordable channel a mover could wade included, is Unbuildable wherever the walk
	// over the meshed part finds it; wall conflicts are ConstructionValidator's job. `polygon` has 3 points or
	// more. The ground gate for a drawn area (construction::groundRefusal).
	[[nodiscard]] Buildability areaOnceCleared(const std::vector<world::WorldPoint>& polygon) const;

	// Single-point buildability, the per-vertex / live-cursor counterpart of areaOnceCleared.
	[[nodiscard]] Buildability pointOnceCleared(world::WorldPoint point) const;
	[[nodiscard]] bool isPointBuildableOnceCleared(world::WorldPoint point) const {
		return pointOnceCleared(point) == Buildability::Buildable;
	}

	// isPointBuildableOnceCleared for every point of the open polyline, its vertices and every segment
	// between them, read as areaOnceCleared reads a polygon. One point validates just it;
	// empty is trivially true. The ground gate for a wall chain (the wall tool and the /api/dev/walls
	// verb): a wall's band lies on its host foundation, which clears what stands there first.
	[[nodiscard]] bool isLineBuildableOnceCleared(const std::vector<world::WorldPoint>& points) const;

	// `point` itself when it is walkable in truth on the nav mesh with its placed obstacles read as
	// the ground beneath them (water and built walls block, placed obstacles don't), else the nearest
	// point that is, searched outward over the mesh from `point`. nullopt when `point` is off
	// meshed ground.
	[[nodiscard]] std::optional<world::WorldPoint> nearestTerrainWalkablePoint(world::WorldPoint point) const;

	// Where a landing party of `count` stands, judged like nearestTerrainWalkablePoint.
	struct GroupSpawn {
		world::WorldPoint			   center; // the group's anchor (the clearing's center)
		std::vector<world::WorldPoint> points; // one per member, in order
	};
	// First brings walls and the landing limit (kLandingSightMeters round `drop`, with its water and
	// placed obstacles) into the mesh, when its chunks and their placement are ready, and waits for
	// it (the landing runs before the first update); a landing limit not ready yet goes in on the
	// first tick it is. The center is the nearest
	// point to `drop` (searched outward in rings) whose whole member ring -- `count` points spaced
	// evenly on a circle of `ringRadiusMeters`, or the center alone for one member -- is clear
	// ground, so the ring never straddles a shore. Clear means walkable at the point and at
	// `clearanceMeters` around it. Every member then stands on its ring point when that point is
	// clear and at least `minSeparationMeters` from the members already placed, else on the
	// nearest spot around it that is. Then `clearLanding`, when given, takes placed entities out of
	// the world round the points, and their removal is applied and waited for, so the crew stands on
	// open ground before the first tick. With no chunks wired, the center is `drop` and the points
	// are the raw ring.
	[[nodiscard]] GroupSpawn groupSpawnPoints(world::WorldPoint drop, std::size_t count, float ringRadiusMeters, float minSeparationMeters,
											  float clearanceMeters, const std::function<void(const GroupSpawn&)>& clearLanding = {});

	// Nearest clear ground (isValidPosition) to `point`, searched outward over the mesh from it,
	// or nullopt when it is off meshed ground or no face is clear. Moves a work target off a collider
	// to the ground beside it, and places things.
	[[nodiscard]] std::optional<world::WorldPoint> nearestPathablePoint(world::WorldPoint point) const;

	// Where a colonist at `from` stands to work a target at `target` (a placed entity, a structure),
	// read from the nav mesh, nearest `from` first:
	//  - a placed obstacle in the mesh stands at the target (its entity's position) or holds it: the spot
	//    nearest `from`, on a circle the disc's radius out from the obstacle, where the disc stands clear
	//    (nearestPathablePoint's clearance) or within a disc's width of there, on the target's side of every
	//    built wall as the next form reads it. With none (a long obstacle in a narrow room), the nearest point
	//    to the target on its side of the walls where the disc stands clear against the obstacle's outline, and
	//    the nearest such point across the obstacle from it, which may part the room. Both are asked of one route.
	//  - the target is ground walkable in truth: the nearest point where the disc stands clear
	//    (nearestPathablePoint's clearance), the target itself when it does, within a disc's width of it and
	//    reached from it in a straight line that meets no built wall's body (its full thickness, round past a
	//    free end, open across a built door). A floor target against a wall face is
	//    worked from where the disc can stand on its side of the wall, never through the wall.
	//  - the target is inside a built wall's band (a wall's centreline, an opening not yet built in it):
	//    a spot on each side of the band, straight out from the target to where the disc stands clear of
	//    every built band and blocked edge (nearestPathablePoint's clearance), each kept only while that
	//    clears it within a disc's width of the straight-out spot. Both are asked of one route, whose
	//    answer is the side he can get to.
	//  - anything else on the mesh (water): the nearest point where the disc stands clear, within a disc's width of
	//    the nearest ground walkable in truth, on the target's side of every built wall.
	// Empty off meshed ground, and when no such spot stands clear. Never a point where the disc overlaps water, a placed
	// obstacle, or a built wall.
	[[nodiscard]] WorldStandPoints standPointsBeside(world::WorldPoint target, world::WorldPoint from, float agentRadiusMeters) const;

	// Whether a colonist on the ground labelled `label` (componentAt) has a spot to work `target` from, wherever on that
	// ground he is: a spot standPointsBeside finds that is on it. False for kNoComponent, and for a target on other ground.
	// Read from the mesh, the placed obstacles in it, and the built walls alone, so an answer is kept until one of them
	// changes (KeptStands).
	[[nodiscard]] bool hasStandPointOn(geometry::nav::ComponentLabel label, world::WorldPoint target, float agentRadiusMeters) const;

	// Whether a built wall's body stops an arm reaching straight from one point to another a few metres off: its full
	// thickness, round past a joined end, open across a built window and a built door that isn't locked.
	[[nodiscard]] bool wallBlocksReach(world::WorldPoint first, world::WorldPoint second) const;

	// As wallBlocksReach, for walking the straight line, by the walls `belief` knows alone. A door it doesn't know is wall, as to
	// a route. One it knows is read as people pass it, open unless locked, whoever asks: for an animal too, though its routes
	// pass only one that is always open or held open.
	[[nodiscard]] bool wallBlocksWalking(world::WorldPoint first, world::WorldPoint second, const geometry::nav::BeliefFilter& belief) const;

	// Whether somebody may be moved straight from one point to another a few metres off: every point between is clear ground as
	// isValidPosition reads it, and no built wall, a locked door being one, is in the way, whoever knows of it.
	[[nodiscard]] bool isStraightWayClear(world::WorldPoint first, world::WorldPoint second) const;

	// Answers, for a point no more than `reachMeters` from `from`, how many metres a disc of `agentRadiusMeters` walks straight at
	// it from `from` before it is against the first built wall in the way, the whole way when none is. Walls and doors are read
	// as wallBlocksWalking reads them, and once, here: ask it at once, and keep it for no later tick.
	[[nodiscard]] std::function<float(world::WorldPoint)> clearWalkFrom(world::WorldPoint from, float reachMeters, float agentRadiusMeters,
																		const geometry::nav::BeliefFilter& belief) const;

	// The meshed faces that meet the box from `lowMeters` to `highMeters` in `frame`, reached from those under `seeds`
	// (nav::globe::groundNear). The faces only the rings of `openUnder` cover read as the ground beneath them, as if those
	// were gone.
	[[nodiscard]] nav::globe::GroundNear groundNear(const world::Frame& frame, glm::vec2 lowMeters, glm::vec2 highMeters,
													const std::vector<world::WorldPoint>& seeds, const std::vector<EntityID>& openUnder) const;

	// How far a standing disc keeps clear of what it stands beside, past its radius.
	static constexpr float kStandMarginMeters = 0.02F;

	// The boxes of the mesh patches that landed since the last call, and of the doors locked or unlocked, emptied by it:
	// where ground, water, walls, or placed obstacles changed, or who may cross them. Its one reader takes them each tick.
	[[nodiscard]] std::vector<geometry::globe::SpaceBox> takeLandedPatchBoxes();

	// The nearest point where a mover of radius `agentRadiusMeters` stands: his whole disc on ground a
	// route crosses, clear of water, placed obstacles and the mesh's edge, and of the BUILT-wall
	// collision bands (the halfThickness + radius clearance WallCollisionSystem enforces, so the two
	// systems never push a snapped colonist back and forth). `point` itself when it is such a point.
	// nullopt off meshed ground, or when nowhere on the mesh holds the disc. Snaps a stranded colonist.
	[[nodiscard]] std::optional<world::WorldPoint> nearestPathablePoint(world::WorldPoint point, float agentRadiusMeters) const;

	// Where a mover of radius `agentRadiusMeters` at `from` is sent by an order to walk to `clicked`: `clicked` itself when
	// isValidPosition takes it and he has a way to it (to a spot standPointsBeside finds for it). Else the point nearest it in
	// a straight line where his disc stands clear and that he has a way to; for a click in a placed obstacle, one beside it on
	// its side of every built wall before any other. Only a point `mayGo` takes, when given (one the player has seen). A way
	// is one requestRoute would find under `belief` for `mover`, told here at once (geometry::globe::ReachFrom). nullopt off
	// meshed ground, or when there is no such point nearer than he is.
	[[nodiscard]] std::optional<world::WorldPoint> moveOrderPoint(world::WorldPoint clicked, world::WorldPoint from, float agentRadiusMeters,
																  const geometry::nav::BeliefFilter& belief = {}, EntityID mover = kInvalidEntity,
																  const std::function<bool(world::WorldPoint)>& mayGo = {}) const;

	// How far all the ground reaches that `mover` can walk to from `from` under `belief`, worked out at once
	// (geometry::globe::ReachFrom::extent, in 2000 steps at the most): ground past it he has no way to.
	[[nodiscard]] std::optional<geometry::globe::GroundExtent>
	extentWalkedFrom(world::WorldPoint from, float agentRadiusMeters, const geometry::nav::BeliefFilter& belief, EntityID mover) const;

	// Whether `mover` can walk from `from` under `belief` to a place to stand beside `target`, worked out at once
	// (geometry::globe::ReachFrom). The steps it takes come off `steps`; false when there are too few to tell.
	[[nodiscard]] bool hasWalkTo(world::WorldPoint target, world::WorldPoint from, float agentRadiusMeters, const geometry::nav::BeliefFilter& belief,
								 EntityID mover, std::size_t& steps) const;

	// Whether a mover of radius `agentRadiusMeters` stands at `point` as it is: nearestPathablePoint would answer
	// `point` itself. No search; reads only the walls near it.
	[[nodiscard]] bool discFitsAt(world::WorldPoint point, float agentRadiusMeters) const;

	// Where a person steps to, straight across the wall, to be out of the locked doorway some part of him is in: the nearer
	// side, or the other when he fits there alone. nullopt for anybody not in one.
	[[nodiscard]] std::optional<world::WorldPoint> stepOutOfLockedDoorway(EntityID mover) const;

	// True when `entity`, standing at `at`, is a detail ring in the nav mesh queries see. Collision
	// pushes out of a placed obstacle only then, so the forward snap has had its turn first and the
	// push and the mesh never disagree about it. Read between update() and endTick().
	[[nodiscard]] bool placedObstacleInNavMesh(world::WorldPoint at, const assets::PlacedEntity& entity) const;
	// The same for an ECS entity with a collider, as the collider entity index holds it now.
	[[nodiscard]] bool placedObstacleInNavMesh(EntityID entity) const;
	// Something solid that has come into the mesh or gone from it. The outlines are in millimetres of the frame at its place.
	struct SolidChange {
		nav::globe::ObstacleKey		key;
		bool						isIn = false;
		std::string					defName;
		std::vector<geometry::Ring> outlines;
	};
	// Those since the last call, as of the last joined patch job: this waits for none. An entity of several outlines comes
	// once, under the first one's key. For sight, its one reader.
	[[nodiscard]] std::vector<SolidChange> takeSolidChanges();
	// The ECS entities with a collider, as of this tick's update: the obstacles that are not the
	// placement executor's.
	[[nodiscard]] const ColliderEntityIndex& colliderEntities() const { return colliderEntityIndex; }
	// The forward snap found `mover` standing in a placed obstacle in the mesh this tick and left it
	// there (nothing clear ahead): it is the snap's, and collision does not push it. Read between
	// update() and endTick().
	[[nodiscard]] bool snapHolds(EntityID mover) const;

	// True once any ground is meshed.
	[[nodiscard]] bool hasMesh() const;

	// True while anything that can go in now is queued, or gathered and not yet joined: a limit
	// whose chunks are ready, detail removals, patches waiting for endTick.
	[[nodiscard]] bool isBuilding() const;

	// Gathers every queue with no budget, applies it and waits, repeating until nothing is left:
	// the same patches update() would apply over several ticks. It reads only chunks that are
	// ready now, so a caller settles chunk generation and placement first. For tests and the
	// headless sim, never the game.
	void finishPendingBuilds();

	// Monotonic count of joined patch jobs that brought ground in, re-derived a chunk's water, changed
	// walls or doors, or added a placed obstacle over meshed ground, and of the ticks that took up a
	// changed door setting: the changes that can move any route. A stored NavPath stamps it at plan time
	// so the replan loop sees "the mesh changed under me", and a deferred route waits on it. Placed
	// obstacles leaving don't move it (see the file comment).
	[[nodiscard]] std::uint64_t generation() const;
	// Moves when ground an AwaitingMesh answer waits for may have changed: generation() moved, or a
	// queued limit was dropped and will never go in. An answer that waited asks again only once this
	// moves, so a waiter is never held for ground that is not coming. Values never repeat.
	[[nodiscard]] std::uint64_t awaitedGroundEpoch() const;

	// The mesh, for the debug overlay and tests. Dead triangle slots must be skipped
	// (PatchableMesh::triangleLive). A reference is good until the next update() or endTick().
	[[nodiscard]] const geometry::globe::PatchableMesh& navMesh() const;

	// A stranded mover is moved forward along its route to the first point this far apart that is
	// walkable with its clearance.
	static constexpr std::int64_t kSnapStepMm = 100;
	// A mover farther than this from the leg of its route it is on (moved by something other than
	// walking it: a teleport, a long shove) has its route marked stale, so it is replanned from
	// where it stands rather than steered straight back at a waypoint through whatever lies between.
	static constexpr std::int64_t kOffRouteMm = 2000;

  private:
	friend class WayLook;

	// A mover's sight, and the pass that last saw him.
	struct TrackedMover {
		float		  sightMeters = 0.0F;
		std::uint64_t seen		  = 0;
	};

	class Worker;

	// The mesh's reports since the last slice to the route queue, its answers out, and the next slice
	// on the route worker.
	void startRouteSlice();
	// The door settings the player has changed since the last slice. Between slices only.
	void takeUpDoorSettings();
	// The routes current before those changes are stamped current, but for the ones through a door that closed: whoever walks
	// one stands where he is until he has another. Somebody in the doorway as it closes walks on.
	void restampForDoors(const nav::ClosedDoors::Changes& changes);
	// Those who have left the doorway they were in. One who turned back for it finds it closed.
	void dropLeavers();
	// Everybody some part of whom is in the doorway of `door`, closed to movers of `kind`, who isn't one already.
	void addLeavers(construction::OpeningId door, nav::RouteMover kind);
	[[nodiscard]] nav::RouteMover kindOf(EntityID mover) const;
	// But for the doorways he is leaving.
	[[nodiscard]] nav::ClosedDoorList doorsClosedTo(EntityID mover) const;
	// `belief` with the doors closed to `mover`, but for a closed doorway he stands in at `start` and may leave, which
	// `leaves` names: shoved into it, he is as one it closed on.
	struct BeliefAtStart {
		geometry::nav::BeliefFilter belief;
		construction::OpeningId		leaves = construction::kInvalidOpening;
	};
	[[nodiscard]] BeliefAtStart beliefFrom(world::WorldPoint start, const geometry::nav::BeliefFilter& belief, EntityID mover) const;
	enum class DoorAhead : std::uint8_t { None, Closed, Unknown };
	// Whether his route has still to go through one of `closed`, which DoorSystem knows of somebody walking.
	[[nodiscard]] DoorAhead closedDoorAhead(EntityID mover, const std::vector<construction::OpeningId>& closed) const;
	void					stopRoute(EntityID mover);
	// One tick's changes to the mesh into `gathered`.
	void gather(const nav::globe::NavFeedBudget& budget);
	// Hand `gathered` to the patch worker. No-op with none.
	void submit();
	// Wait for the patch worker and, once per job, publish what it changed. Every query and every mesh accessor goes
	// through it.
	void join() const;
	// Everything gathered so far applied and published.
	void settle();

	// Tells the feed where every mover is, and holds his chunks for him. A wild animal brings no ground of its own in and
	// holds none.
	void trackMovers();
	// The placed things taken out of the world, and those with a collider that came, went, or changed.
	void gatherRemovedObstacles();
	void gatherColliderEntities();
	void gatherWalls();
	// The water of each chunk whose ground was made again and isn't what it was.
	void gatherChangedWater();

	void obstaclesNear(const geometry::globe::Place& middle, double meters, std::vector<nav::globe::ObstacleKey>& out) const;
	// For the feed, as it takes the thing into the mesh: noted here for sight in the same moment.
	[[nodiscard]] geometry::globe::NavOutline takeOutlineOf(const nav::globe::ObstacleKey& key);
	void noteSolid(const nav::globe::ObstacleKey& key, const assets::PlacedEntity& entity, std::span<const assets::CollisionShape> colliders);
	// The placement executor's entity of that name, or none.
	[[nodiscard]] const assets::PlacedEntity* placedEntityOf(const nav::globe::ObstacleKey& key) const;
	[[nodiscard]] bool						  isPlaced(world::ChunkCoordinate chunk) const;

	// The routes current before the last generation that nothing it closed crosses are stamped current.
	void restampRoutes() const;
	// A placed obstacle in the nav mesh: its outline's centre, in metres from the point it was asked at,
	// and the distance from there to its farthest corner.
	struct PlacedObstacle {
		geometry::nav::RingId ring = geometry::nav::kNoRing;
		glm::vec2			  centre{0.0F, 0.0F};
		float				  extent = 0.0F;
	};
	// The placed obstacle in the nav mesh whose entity stands exactly at `point`, else the one whose outline holds it (the
	// nearest centre when several do), else none. Read from the mesh, so it holds after the chunk's placement data unloads.
	[[nodiscard]] std::optional<PlacedObstacle> placedObstacleAt(world::WorldPoint point) const;
	// standPointsBeside in metres of the frame at `target`. With `on`, the spot beside a placed obstacle is the nearest on
	// ground labelled so.
	[[nodiscard]] BasicStandPoints<glm::vec2> standPointsNear(world::WorldPoint target, glm::vec2 from, float agentRadiusMeters,
															  std::optional<geometry::nav::ComponentLabel> on = std::nullopt) const;
	// Marks stale the routes whose movers stand more than kOffRouteMm off the leg they are on.
	void markStrayedRoutes();
	// Every mover (Location + AgentRadius) standing on a placed obstacle in the mesh moves forward
	// along its route to the first point walkable in truth, never past a wall or water on the way;
	// with none, it stays, its route goes stale, and the snap holds it (snapHolds), so collision
	// leaves it be and the next route starts where it stands. Without a route, or with one still stale
	// from an earlier tick (no new route came), it steps out to the nearest spot within 4 m, ring by
	// ring, where its disc is clear, the straight step there crosses no wall or water, and the spot is
	// not behind its heading (the leg it steers along, else its velocity); with none, the snap holds
	// it, and walking on (collision does not push it back) takes it out ahead. The tickets of one it
	// moves are dropped, as they were asked from inside the obstacle.
	void snapMovers();

	world::globe::GroundKeeper*					  ground = nullptr;
	std::shared_ptr<world::globe::GroundChanges> groundChanges;
	assets::PlacementExecutor*					  placement = nullptr;
	assets::RemovalCursor						  removalCursor; // what gatherRemovedObstacles has read
	const construction::ConstructionWorld*		  constructionWorld = nullptr;

	nav::ClosedDoors closedDoors; // by the settings as last taken up
	// Somebody some part of whom was in a doorway when it closed to him, until he is out of it.
	struct Leaver {
		EntityID				mover = kInvalidEntity;
		construction::OpeningId door = construction::kInvalidOpening;
	};
	std::vector<Leaver>					   leavers;
	std::uint64_t						   doorChanges = 0;		 // the part of generation() that is theirs
	std::uint64_t						   doorsOpenedEpoch = 0; // the part of connectivityEpoch()
	std::vector<geometry::globe::SpaceBox> changedDoorways;		 // for takeLandedPatchBoxes

	geometry::globe::PatchableMesh		  mesh;
	std::unique_ptr<nav::globe::NavFeed> feed; // none until there is ground

	std::uint64_t wallsVersion	   = UINT64_MAX;
	std::size_t	  structuresInFeed = 0; // by their places in ConstructionWorld::structures()
	// Read by the stand-point and clearance queries; resolved again when the construction world, its version, or the closed
	// doors move.
	mutable std::unique_ptr<BuiltWallBands> builtWallBands;

	// hasStandPointOn's answers, and what they were read from: all are dropped when any of it has moved.
	struct StandAsked {
		world::WorldPoint			  target;
		geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
		float						  radiusMeters = 0.0F;

		bool operator==(const StandAsked&) const = default;
	};
	struct StandAskedHash {
		std::size_t operator()(const StandAsked& asked) const noexcept;
	};
	struct StandsReadFrom {
		std::uint64_t						   meshEpoch = 0;
		const construction::ConstructionWorld* walls = nullptr;
		std::uint64_t						   wallsVersion = 0;
		std::uint64_t						   closedDoors = 0; // ClosedDoors::revision

		bool operator==(const StandsReadFrom&) const = default;
	};
	struct KeptStands {
		StandsReadFrom									   readFrom;
		std::unordered_map<StandAsked, bool, StandAskedHash> answers;
	};
	mutable KeptStands keptStands;

	ColliderEntityIndex colliderEntityIndex;
	// The feed's name for each ring of an ECS entity with a collider. Their kinds are below zero and used once; the
	// placement executor's are the ids of their defs.
	std::unordered_map<EntityID, std::vector<nav::globe::ObstacleKey>> colliderKeys;
	// Adds those of `entity` in the mesh to `rings`.
	void appendRingsOf(EntityID entity, std::vector<geometry::nav::RingId>& rings) const;
	// Those of the items packed up since the last update, which takes them out.
	[[nodiscard]] std::vector<geometry::nav::RingId> packedUpRings() const;
	std::int64_t														nextColliderKind = -1;
	// What takeSolidChanges has yet to tell. Kept from when each was gathered, since its chunk's placement data may be gone, or
	// on its way back, by the time it is asked for.
	std::map<nav::globe::ObstacleKey, SolidChange> comingSolids;

	std::unordered_map<EntityID, TrackedMover> movers;
	std::uint64_t							   moverPass = 0;
	// The movers snapMovers left standing in a placed obstacle this tick, sorted.
	std::vector<EntityID> snapHeld;

	// The changes gathered and not yet handed to the patch worker, and what its last job reported: the patch, then the
	// widths.
	std::optional<geometry::globe::PatchEdits>		  gathered;
	mutable std::array<geometry::globe::PatchReport, 2> jobReports;
	mutable bool										  running = false;

	nav::globe::RouteQueue							   routes;
	mutable std::vector<geometry::globe::PatchReport> routeReports; // since the last slice
	mutable std::vector<std::weak_ptr<LandedPatches>>  landedFor;	 // each WayLook there is

	std::unique_ptr<Worker> patchWorker;
	// Declared after the mesh and the queue, so they stop before what they read is destroyed.
	std::unique_ptr<Worker> routeWorker;
};

} // namespace ecs
