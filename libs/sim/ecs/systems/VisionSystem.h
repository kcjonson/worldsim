#pragma once

// Vision System for Colonist Observation
// Updates colonist Memory components by observing nearby world entities.
// Also discovers shore points (land beside water) that can fulfill needs.
// See /docs/design/game-systems/colonists/memory.md for design details.

#include "../ISystem.h"
#include "../PlaceKey.h"
#include "../SightCounts.h"
#include "../EntityID.h"
#include "../spatial/PointIndex.h"
#include "../KeptPlaces.h"
#include "LookList.h"
#include "NavigationSystem.h"

#include <assets/placement/RemovalCursor.h>
#include <construction/ConstructionWorld.h>
#include <vision/SeenRules.h>
#include <vision/SightBody.h>
#include <vision/SightTunables.h>
#include <vision/globe/PlacedSight.h>
#include <vision/globe/WallSight.h>

#include <globe/Frame.h>
#include <globe/Place.h>
#include <globe/SightBodies.h>
#include <polygon/Polygon.h>
#include <visibility/ForestDepth.h>
#include <visibility/ForestShape.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace world::globe {
	class GroundKeeper;
}

namespace ecs {

class MovementSystem;
struct Appearance;
struct Knowledge;
struct Memory;

/// Updates colonist Memory by observing nearby world entities and terrain features.
/// Queries PlacementExecutor for PlacedEntities within each colonist's sight radius.
/// Also scans chunks for shore points (land beside water) with the Drinkable and Washable capabilities.
/// Priority: 45 (runs early, before needs decay and AI decisions)
///
/// Needs a TimeSystem in the same world: a mover's sighting is stamped with the game clock, and a forest ring's
/// arrival is read against the walking clock.
///
/// Each looks every third update (vision::kSightPassUpdates), since colonists don't move fast enough to need one in
/// each, and they take turns, about as many in each update. One who comes, or wakes, looks at once, and from then on in
/// the turn that had the fewest. A pass, below, is an observer's own turn.
///
/// Sight reads bodies (sight-softening.md 2), its own: the walls, from the construction world, and the placed things that
/// NavigationSystem's mesh holds, as it says they come and go. It never reads the mesh. Opaque bodies occlude; soft ones
/// (a tree, a wall stub) do not, and a mover, water, a ford, or the mesh's edge never do. Every placed ring in sight, opaque
/// or soft, shortens his range as forest depth (sight-softening.md 4).
///
/// Doors are read from the world's DoorSystem at each update; without one all are shut. One that opens or shuts asks a new
/// look only of those whose last look met it, and when those are many they are spread over the updates that follow
/// (docs/technical/doors.md section 4).
///
/// A look is worked out in whole millimetres of the frame at its eye, with the eye at zero.
class VisionSystem : public ISystem {
  public:
	/// How far an observer may move from where his sight shape was built before it is rebuilt.
	/// The shape is built to `reach`, sight plus `lead`, so it holds his sight from anywhere he can be
	/// before the next pass (sight-softening.md 2.4); what vision decides with it is held to his sight.
	static constexpr std::int64_t kSightRebuildStepMm = 500;
	/// A colonist's walk until the next pass is taken up to whole steps of this in `lead`.
	static constexpr std::int64_t kLeadWalkStepMm = 100;
	/// The most looks that only a door asks for in one update.
	static constexpr std::size_t kDoorLooksPerUpdate = 6;
	/// How far an observer walks before the plants and shore points near him are gathered again: a longer way gathers more
	/// at once and less often.
	static constexpr float kGatherStepMeters = 4.0F;

	VisionSystem();
	VisionSystem(const VisionSystem&) = delete;
	VisionSystem& operator=(const VisionSystem&) = delete;

	void update(float deltaTime) override;

	/// The sight tunables (sight-softening.md 9). The setter clamps every field to its range; a change
	/// re-decides every body's kind where a threshold moved and rebuilds every observer's shape at the
	/// next pass.
	[[nodiscard]] const vision::SightTunables& sightTunables() const { return tunables; }
	void									   setSightTunables(const vision::SightTunables& next);

	/// The bodies within `reach` of an observer's last build (sight-softening.md 2.4), in millimetres of the frame at its eye:
	/// the walls and the opaque placed rings in `bodies`, each with its outline, kind, serial or wall body, and arrival fraction,
	/// and the soft placed ones in `softRings`, in the order they came, whose outlines outlineOf makes; the build's
	/// shadow edges, indexing into `bodies`; the `lead` that pass computed, the step and the pass's walk, which the
	/// drawing widens by; and the reach lead the shape was built to, that walk up to whole kLeadWalkStepMm and
	/// one more, with `reach`. Valid until vision's next update. Empty for an entity vision has not observed.
	struct SightBodies {
		const std::vector<vision::SightBody>*  bodies	   = nullptr;
		const std::vector<vision::SoftRing>*   softRings   = nullptr;
		const std::vector<vision::ShadowEdge>* shadowEdges = nullptr;
		std::int64_t						   leadMm	   = 0;
		std::int64_t						   reachLeadMm = 0;
		std::int64_t						   reachMm	   = 0;
		const world::Frame*					   eye		   = nullptr;
		const vision::globe::PlacedSight*	   placed	   = nullptr;

		/// One of `softRings` as a body, into `out`, whose storage it uses again.
		void outlineOf(const vision::SoftRing& ring, vision::SightBody& out) const { placed->outlineOf(ring, eye->globe(), out); }
		/// `bodies`, then the soft rings with their outlines, for the dev views.
		[[nodiscard]] std::vector<vision::SightBody> all() const;
	};
	[[nodiscard]] std::optional<SightBodies> sightBodies(EntityID observer) const;

	/// The visibility polygon round the frame's origin out to `reachMm` that the opaque bodies there leave: the walls, the
	/// shut doors but for `openDoors`, and the opaque placed rings in reach. What the sweep builds.
	[[nodiscard]] geometry::Ring
	hardPolygon(const geometry::globe::Frame& eye, std::int64_t reachMm, std::span<const construction::OpeningId> openDoors = {}) const;

	/// The 64 ranges of the forest shape of a sight of `sightMm` round the frame's origin from the placed rings
	/// standing now, as a build there would take them (sight-softening.md 4); every one `sightMm` for a
	/// sight too long for forest depth. What a sweep point's own forest depth is read from (6.4).
	[[nodiscard]] geometry::SightSideValues forestRangesAt(const geometry::globe::Frame& eye, std::int64_t sightMm) const;

	[[nodiscard]] int priority() const override { return 45; }
	[[nodiscard]] const char* name() const override { return "Vision"; }

	/// Sets how many updates there are from one turn of an observer to his next, kSightPassUpdates unless told.
	void setUpdateInterval(uint32_t updates) { m_updateInterval = updates; }

	/// The game time (TimeSystem::simulationSeconds) by which everybody awake has looked since: the earliest of their last
	/// looks, each of which saw the doors as they stood then or later. One waiting to look again at a door counts by the look
	/// he had before it moved, until his new sight has been taken in. A sleeper doesn't count, and one who wakes or comes looks
	/// in that same update, so this never goes back and never tells of a look nobody made. With nobody awake it is the last
	/// update. A mover seen in a look is stamped with its time, so a sighting stamped no earlier than this is one an
	/// observer's sight holds now, or held a few looks ago while a crowd looks again at a door. None before the first update.
	[[nodiscard]] std::optional<double> lastPassAt() const { return m_lastPassAt; }

	/// The game time of an observer's last look. None for one who is asleep or hasn't been seen to.
	[[nodiscard]] std::optional<double> lastLookAt(EntityID observer) const;

	/// Set the placement executor for entity queries, read only in chunks whose things are placed
	/// (GroundKeeper::isPlaced). Must be called, with the ground, before update() can function
	void setPlacementData(assets::PlacementExecutor* executor);

	/// Set the ground for shore discovery and for which chunks are placed
	void setGround(const world::globe::GroundKeeper* chunkGround);

	enum class DiscoveryKind : uint8_t { NewKind, Recipe };

	/// A colonist saw a kind of thing for the first time, or learned a recipe by it ("Aha!").
	struct Discovery {
		EntityID	  colonist = kInvalidEntity;
		DiscoveryKind kind = DiscoveryKind::NewKind;
		/// NewKind: the AssetRegistry id of the kind seen. Recipe: of the recipe's first output.
		uint32_t definition = 0;
		/// Recipe: its label.
		std::string recipeLabel;
	};
	using DiscoveryObserver = std::function<void(const Discovery& discovery)>;

	/// Hears the discoveries each pass of update() makes, once the pass is over. rememberArea's look is silent.
	void addDiscoveryObserver(DiscoveryObserver observer) { m_discoveryObservers.push_back(std::move(observer)); }

	/// The world whose built walls block sight. Null: none. Does not take ownership.
	void setConstructionWorld(const construction::ConstructionWorld* world);

	/// For tests and benches: how many visibility polygons were actually rebuilt so far. A
	/// stationary indoor observer should not bump this every tick (cache reuse).
	[[nodiscard]] uint64_t polygonBuildCount() const { return m_polygonBuildCount; }
	/// For tests and benches: how many sight builds, plain disc or polygon, were made so far.
	[[nodiscard]] uint64_t buildCount() const { return builds; }

	/// The three paths a build takes (sight-softening.md 5.1): the plain sight polygon with no placed
	/// ring in sight and no body in reach; the forest shape of his sight with placed rings in sight, all
	/// soft, and no wall in reach; and the polygon path with an opaque body or any wall in reach.
	enum class SightPath : std::uint8_t { Open, Leg, Polygon };

	/// An observer's sight as vision last built it (sight-softening.md 5.2). On the open path it is the
	/// sight polygon of `radius` round where he stands, the forest shape of equal ranges. On a leg it is
	/// the forest shape of `ranges` placed where he stands. On the polygon path it is `polygon`, the
	/// star-shaped shape round zero in the frame `eye` out to his reach that the opaque bodies leave cut by the forest
	/// shape of his reach, within `radius` of where he stands and inside the forest shape of `ranges`
	/// placed there. The ranges' sides are told by the axes of `eye`. polygonRevision changes whenever
	/// the observer's polygon is rebuilt or dropped, so a consumer can tell a new polygon from the one
	/// it already used. The pointers are valid until the next update().
	struct SightShape {
		const world::Frame*	  eye = nullptr;	   // at the place the shape was built
		world::WorldPoint	  center;			   // that place, or on the other paths where he last stood
		float				  radius = 0.0F;	   // meters
		SightPath			  path	 = SightPath::Open;
		// The pace his lead was taken for on his last pass walking; 0 until he has walked.
		float				  walkMetersPerSecond = 0.0F;
		const geometry::Ring* polygon = nullptr;  // set on the polygon path
		// The part of the polygon within `ranges`: what is in sight, and not only in reach. Null without a polygon.
		const geometry::Ring* inSight = nullptr;
		// The forest shape of his reach the polygon was cut to; null when nothing cut it.
		const geometry::Ring* polygonRim = nullptr;
		std::uint64_t		  polygonRevision = 0;
		std::uint64_t		  buildRevision	  = 0; // changes at every build, on every path
		// The 64 ranges of the build's forest shape of `radius`, in mm from where it is placed; every one
		// `radius` on the open path.
		const geometry::SightSideValues* ranges = nullptr;
		// Their half-planes; null only for a sight too long for forest depth (none a colonist has), whose
		// shape is then the circle of `radius` cut by the polygon.
		const geometry::ForestHalfPlanes* forest = nullptr;
		// The built walls and openings the polygon bounds or crosses within `radius` of the eye, as the
		// structure pass found them when it was built (vision-architecture D4). Empty without a polygon.
		const std::vector<construction::SegmentId>* segmentsSeen = nullptr;
		const std::vector<construction::OpeningId>* openingsSeen = nullptr;
		// The outlines of the opaque placed bodies the polygon sees by the same test, whose insides are
		// never in sight. Empty without a polygon.
		const std::vector<std::vector<geometry::globe::Place>>* placedSeen = nullptr;
		// Of the doors that stop sight shut, those the look met standing open, and those it met shut, out to his reach. One
		// that stood open out of his sight is in neither: nothing would tell him that it has shut. Ascending, and empty
		// without a polygon.
		const std::vector<construction::OpeningId>* openDoors = nullptr;
		const std::vector<construction::OpeningId>* shutDoors = nullptr;

		/// Whether `point` is in his sight while he stands at `standing`: within `radius` of it, inside
		/// the polygon on the polygon path, and inside the forest shape of `ranges` placed there.
		[[nodiscard]] bool holds(const world::WorldPoint& standing, const world::WorldPoint& point) const;
	};

	/// The sight shape vision used for `observer` on its last pass. Empty for one who was asleep at it, and
	/// for an entity vision has not observed.
	[[nodiscard]] std::optional<SightShape> sightShape(EntityID observer) const;

	/// Takes what has come in the way of sight, or gone, `arrivedMs` on the walking clock.
	void takeSolids(std::span<const NavigationSystem::SolidChange> solids, std::int64_t arrivedMs);

	/// The walls as sight reads them, for the overlay.
	[[nodiscard]] const vision::globe::WallSight& walls() const { return wallSight; }

	/// Where the updates' time went since resetSightCounts, counted only while World::timesMovers.
	[[nodiscard]] const SightCounts& sightCounts() const { return counts; }
	void							 resetSightCounts() { counts = {}; }

	/// Give `observer` the things in the plain disc of `radiusMeters` round `center`, silently: what he
	/// learns there is told to no discovery observer. The landing crew's memory of the landing area
	/// (player-visibility.md 3.8): no occluder is read and no shape built, so it agrees with the plain
	/// disc the seen record commits (sight-softening.md 5.3). Leaves his sight shape alone.
	void rememberArea(EntityID observer, world::WorldPoint center, float radiusMeters);

  private:
	/// The shore's id and capabilities, read from the registry once.
	void findShoreDefinition();

	struct VisibilityCache;

	/// What every look of an update is worked out from.
	struct PassTerms {
		std::int64_t			 clockMs = 0; // the walking clock arrivals are read against
		double					 intervalSeconds = 0.0; // walking time until the next pass
		geometry::ForestTunables forest;
		const MovementSystem*	 movementSystem = nullptr;
	};

	/// How far an observer can be from where his shape is built before the next pass, and what it is built to for that.
	struct Stride {
		std::int64_t radiusMm = 0;
		std::int64_t leadMm = 0;		  // as this pass's walk is, which the drawing widens by
		std::int64_t passReachLeadMm = 0; // the walk up to whole kLeadWalkStepMm
		std::int64_t reachLeadMm = 0;	  // and one more
		std::int64_t reachMm = 0;
	};
	[[nodiscard]] Stride
	strideOf(EntityID observer, const world::WorldPoint& standing, float sightRadius, const PassTerms& terms, VisibilityCache& entry) const;

	/// Whether his shape has to be built again, but for a door.
	[[nodiscard]] bool
	isDue(const world::WorldPoint& standing, float sightRadius, const Stride& stride, const PassTerms& terms, VisibilityCache& entry);
	void buildSight(const world::WorldPoint& standing, const Stride& stride, const PassTerms& terms, Memory& memory, VisibilityCache& entry);

	/// Takes the doors as they stand into the walls.
	void						refreshDoors();
	[[nodiscard]] std::uint64_t doorRevision(construction::OpeningId door) const;
	/// The doors that `hard` meets, before forest thins it, and those that stand open in reach, into the entry.
	void meetDoors(const geometry::Ring& hard, std::int64_t reachMm, VisibilityCache& entry) const;
	/// How far the nearest door that has opened or shut since his shape met it was from its eye. None when none has.
	[[nodiscard]] std::optional<std::int64_t> nearestMovedDoorMm(const VisibilityCache& entry) const;
	/// This update's share of the looks a door asked for. Whoever waits takes in what is in sight in his own turn, whether
	/// his new look has come or not: going through all there is to see costs too much for the updates between.
	void takeWaitingLooks(const PassTerms& terms, double now, SightClock& clock);

	/// The walls and openings that bound or cross the part of the entry's polygon within its rim, the forest shape of its
	/// ranges that the seen record cuts it to (`radiusMm` the sight the structures are culled to), into memory
	/// (vision-architecture D4) and into the entry. `backsHidden` is what SightBodies::facing said of the edges
	/// the polygon was built from. Those of `opaqueNear`, the last of the entry's bodies in their order, that it
	/// sees by the same test, one of their outline edges, go into the entry as their outlines.
	void rememberStructures(
		std::int64_t											 radiusMm,
		bool													 backsHidden,
		std::span<const vision::globe::RingInReach>				 opaqueNear,
		Memory&													 memory,
		VisibilityCache&										 entry
	) const;

	/// His look in a pass, by the shape he has, and whether it could have found anything new since the last.
	void takeLook(EntityID observer, const world::WorldPoint& standing, Memory& memory, VisibilityCache& entry, SightClock& clock);

	/// Tells every observer's list what has left the placement index since the last pass.
	void takeRemovals();
	/// The placement or the ground is another: what every observer's list says is of the one before.
	void dropLists();

	/// A sum over the things in the last lookOver's reach, movers left out: another once one comes, goes, moves, or changes kind.
	[[nodiscard]] std::uint64_t thingsInReach(EntityID observer, const world::WorldPoint& center, float radiusMeters) const;

	/// What the disc of `radiusMeters` round `center` shows, inside `shape` held from `center` (null for
	/// the plain disc), into memory: reconciliation, then placed entities, ECS entities (movers among
	/// them, stamped with the game time), and shore. `list` is his, which is gathered for looks from up to `gatherStepMeters`
	/// away when it has to be.
	void lookOver(
		EntityID		  observer,
		world::WorldPoint center,
		float			  radiusMeters,
		const SightShape* shape,
		LookList&		  list,
		float			  gatherStepMeters,
		Memory&			  memory,
		Knowledge*		  knowledge,
		SightClock&		  clock
	);

	assets::PlacementExecutor*							  m_placementExecutor = nullptr;
	assets::RemovalCursor								  removals; // what takeRemovals has read
	const world::globe::GroundKeeper*					  ground = nullptr;

	// AssetRegistry::shoreDefNameId
	uint32_t m_shoreDefNameId = 0;
	uint16_t m_shoreCapabilityMask = 0;

	/// The observer learns `defNameId`; when it is new, it and the recipe it unlocks join m_learnedScratch.
	void learn(EntityID observer, Knowledge& knowledge, uint32_t defNameId);

	std::vector<DiscoveryObserver> m_discoveryObservers;
	// What lookOver learned, until update() tells the observers or rememberArea drops it.
	std::vector<Discovery> m_learnedScratch;

	// --- Occlusion gate ---

	// Both sets stand in `occluders`, which is made before them and answers for all at once.
	geometry::globe::SightBodies occluders;
	vision::globe::WallSight	 wallSight;
	vision::globe::PlacedSight	 placedSight;

	const construction::ConstructionWorld* constructionWorld = nullptr;
	std::uint64_t						   wallsVersion = ~std::uint64_t{0};
	// Each structure with a wall built, and its walls' outlines as last worked out.
	std::map<construction::StructureId, vision::globe::WallGraphOutlines> structuresStanding;

	// Brings the walls to what is built.
	void refreshWalls();

	// DoorSystem::stateVersion and the walls' generation that the leaves were last put in and taken out for.
	std::optional<std::pair<std::uint64_t, std::uint64_t>>	   doorsTaken;
	std::unordered_map<construction::OpeningId, std::uint64_t> doorRevisions; // as of then

	// The observers with nothing but a door to look again for, until they have: those who found it at an earlier update
	// first, and of one update the nearest to their door.
	struct WaitingLook {
		EntityID			  observer = kInvalidEntity;
		std::int64_t		  doorMm = 0;
		double				  askedAt = 0.0; // the game time of the look that found it
	};
	std::vector<WaitingLook> waitingLooks;
	std::vector<EntityID>	 waitersLooking; // those waiting whose turn it is in this update

	// Reused across observers.
	std::vector<vision::globe::RingInReach>			placedScratch;
	std::vector<vision::globe::RingInReach>			opaqueRingScratch;
	std::vector<std::uint64_t>						serialScratch;
	std::vector<geometry::ForestBody>				forestScratch;
	std::vector<geometry::globe::SightBodies::Flat> opaqueScratch;

	vision::SightTunables tunables;
	// Bumped by every change of the tunables: a shape built before it is rebuilt.
	std::uint64_t tunablesVersion = 0;

	// Per-observer sight cache, one entry per observer. A stationary colonist indoors builds
	// its star-shaped sight polygon once, then reuses it every tick. The polygon and the bodies are
	// in millimetres of `eye`, the frame where the observer stood when the shape was built.
	struct VisibilityCache {
		world::Frame	  eye;
		world::WorldPoint center;				// where it was built, or off the polygon path where he stands now
		float			  radius = 0.0F;		// meters, the sight radius of the last pass or build
		float			  walkMetersPerSecond = 0.0F; // on the last pass he was walking
		std::int64_t	  leadMm = 0;			// how far he can be from the eye before the next pass: the step and the pass's walk
		std::int64_t	  reachLeadMm = 0;	// the lead the shape was built to: that walk up to whole kLeadWalkStepMm, and one more
		std::uint64_t	  buildRevision = 0;	// bumps at every build
		std::int64_t	  reachMm = 0;			// sight plus that lead
		std::uint64_t	  polygonRevision = 0; // bumps when the polygon is rebuilt or dropped
		std::uint64_t	  builtVersion = 0; // the walls' generation the shape was built against
		std::uint64_t	  tunablesVersion = 0;
		// The sorted serials of the placed rings within reach of the build.
		std::vector<std::uint64_t> placedSerials;
		// The placed things as they were when last found to be the build's, how far round its eye they were searched, and the
		// opaque among them.
		std::uint64_t			  placedVersion = 0;
		std::int64_t			  placedSearchedMm = 0;
		std::vector<std::int32_t> opaqueSlots;
		SightPath				   path = SightPath::Open;
		geometry::SightSideValues  ranges{};	// the forest shape of his sight round the build
		geometry::ForestHalfPlanes forest;		// its half-planes, off the open path
		geometry::Ring	  polygon;			 // empty when hasPolygon == false (outdoors)
		geometry::Ring	  inSight;			 // the polygon cut to `ranges`
		geometry::Ring	  polygonRim;		 // the forest shape of his reach that cut it; empty when none did
		std::vector<construction::SegmentId> segmentsSeen; // what the structure pass found for the polygon
		std::vector<construction::OpeningId> openingsSeen;
		std::vector<std::vector<geometry::globe::Place>> placedSeen; // opaque placed bodies the polygon sees, as outlines
		// A door the hard polygon meets: shut, a face he sees, and open, a gap he sees into.
		struct DoorMet {
			construction::OpeningId id = construction::kInvalidOpening;
			std::uint64_t			revision = 0;
			std::int64_t			distanceMm = 0;
		};
		std::vector<DoorMet>				 doorsMet;
		std::vector<construction::OpeningId> openDoors; // of those met
		std::vector<construction::OpeningId> shutDoors;
		std::vector<vision::SightBody>		 bodies;	  // within reach of the build: the walls', then the opaque placed rings'
		std::vector<vision::SoftRing>		 softRings;
		bool								 isArriving = false; // a ring in sight of the build hadn't come in whole
		std::vector<vision::ShadowEdge>		 shadowEdges; // of the polygon, into bodies
		std::optional<std::uint32_t> turn; // which of the updates he looks in, while he is awake
		double						 lookedAt = 0.0;
		double						 shapeAt = 0.0; // his shape met every door as it stood then
		double						 sawAllAt = 0.0; // `shapeAt` at his last look: what he saw is as the world stood then or later
		bool		   built = false;
		bool		   hasPolygon = false;
		bool		   hasForest = false; // `forest` holds the half-planes of `ranges`
		bool		   seenThisTick = false; // mark-and-sweep prune flag
		bool		   isInTurns = false;	 // a far animal: he looks at his own turns (FarAnimalSystem)
		// What his last look read, movers left out; none while looks aren't counted.
		struct LookRead {
			world::WorldPoint standing;
			float			  radius = 0.0F;
			std::uint64_t	  buildRevision = 0;
			std::uint64_t	  memoryVersion = 0; // Memory::worldEntityChanges, once the look was over
			std::uint64_t	  listChanges = 0; // LookList::changes, for the plants and the shore
			std::uint64_t	  things = 0;

			bool operator==(const LookRead&) const = default;
		};
		std::optional<LookRead> lastLook;
		LookList				list;
	};

	[[nodiscard]] static SightShape shapeOf(const VisibilityCache& entry);
	std::unordered_map<EntityID, VisibilityCache> m_visibilityCache;

	// A remembered entity in view that the placement index doesn't hold: forgotten unless pass 2
	// sees it in the ECS. Sorted by key for pass 2's lookup; reused across observers.
	struct StaleCandidate {
			PlaceKey		  key;
		world::WorldPoint position;
		uint32_t  defNameId = 0;
		bool	  seen = false;
	};
	std::vector<StaleCandidate> m_staleScratch;

	// The ECS entities with an Appearance, in the view's order, and where they stand, taken once before a pass's looks
	// (nothing a look does moves or adds one), with an index of them by place, so a look's pass 2 reads only those near
	// it rather than every one in the world.
	struct Seeable {
		EntityID		  entity = 0;
		world::WorldPoint point;
		const Appearance* appearance = nullptr;
	};
	void				  gatherSeeables();
	// What every look of an update reads, once in it.
	void				  readyForLooks(SightClock& clock);
	bool				  isReadyForLooks = false;
	// The turn with the fewest observers awake, this update's first and then the soonest.
	[[nodiscard]] std::uint32_t emptiestTurn();
	std::vector<std::size_t>	turnScratch;
	std::vector<Seeable>  seeables;
	PointIndex			  seeableIndex{*world::CellSize::fromMillimeters(32'000)};
	std::vector<std::uint64_t> nearSeeables;

	// The game time movers seen this pass are stamped with, read from the clock at the first such sighting.
	std::optional<double> m_sightingTime;
	std::optional<PlacesInUse> placesInUse; // of the looks of one update
	// What lastPassAt gives.
	std::optional<double> m_lastPassAt;

	// The forest clip's failure is logged once.
	bool clipFailureLogged = false;

	SightCounts counts;

	// Incremented on each actual polygon (re)build.
	uint64_t m_polygonBuildCount = 0;
	uint64_t builds = 0;

	uint32_t m_updateInterval = vision::kSightPassUpdates;
	uint32_t turnNow = vision::kSightPassUpdates - 1; // so that the first update is turn 0
};

} // namespace ecs
