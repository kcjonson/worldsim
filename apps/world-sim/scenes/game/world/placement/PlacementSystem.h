#pragma once

// PlacementSystem - Manages entity placement in the world.
//
// Coordinates placement mode, ghost rendering, and entity spawning.
// Handles both new entity placement (via the Production menu) and furniture
// relocation (via Place button on packaged items).

#include "GhostRenderer.h"
#include "PlacementMode.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ItemClearance.h>
#include <ecs/EntityID.h>
#include <ecs/Goods.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/PlacedItemIndex.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/World.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets {
	class PlacementExecutor;
}

namespace construction {
	class ConstructionWorld;
	class DrawnAreas;
}

namespace ecs {
	class NavigationSystem;
	class PlayerVisibilitySystem;
}

namespace worldview {
	class InstancedEntityRenderer;
}

namespace world_sim {

/// PlacementSystem - Coordinates entity placement workflow.
///
/// Responsibilities:
/// - New items (Production menu, then a click to place)
/// - Furniture relocation (Place button → select position → place)
/// - Turning a parts item while placing it: Q/E, and press-drag to face the pointer, with the turn and flush
///   snaps (rotatable-placed-items 14.3)
/// - Ghost preview rendering
/// - Entity spawning with proper components
class PlacementSystem {
  public:
	struct Callbacks {
		/// Called when selection should be cleared (after placing)
		std::function<void()> onSelectionCleared;
	};

	struct Args {
		ecs::World*						 world;
		world::WorldCamera*		 camera;
		assets::PlacementExecutor* placementExecutor; // owns harvestable resource pools
		ecs::NavigationSystem*			 navigation;		  // where furniture may go (isAreaBuildableNow)
		uint64_t						 worldSeed;		  // for the traits of a spawned entity (assets::globe::plantTraits)
		Callbacks						 callbacks;
		/// The construction sites as they stand now (ecs::constructionSiteFootprints). Empty = there are none.
		std::function<std::vector<ecs::FootprintBounds>()> constructionSites{};
		/// The built doors' doorways (ecs::builtDoorways), which a ground drop keeps off too. Empty = there are none.
		std::function<std::vector<ecs::FootprintBounds>()> doorways{};
		/// Those of the sites that loose goods may lie on (ecs::sitesBeingCleared). Empty = none.
		std::function<std::vector<ecs::FootprintBounds>()> sitesBeingCleared{};
		/// Those that only what a colonist lets go of may lie on (ecs::partsBeingCleared). Empty = none.
		std::function<std::vector<ecs::FootprintBounds>()> partsBeingCleared{};
		/// The fields (ecs::fieldFootprints), which a ground drop from outside one keeps off. Empty = there are none.
		std::function<std::vector<ecs::FootprintBounds>()> fields{};
	};

	PlacementSystem() = default;
	explicit PlacementSystem(const Args& args);

	/// The walls and foundations a turned item squares to and slides flush against. Null = none.
	void setConstructionWorld(const construction::ConstructionWorld* world) {
		constructionWorld = world;
		wallRingsVersion = UINT64_MAX;
		roomsVersion = UINT64_MAX;
	}

	/// Every area drawn, of which nothing new is set up on a field. Null = no fields.
	void setDrawnAreas(const construction::DrawnAreas* areas) { drawnAreas = areas; }

	// --- New Item Flow ---

	/// Begin placing a new `defName` in place of whatever was being placed, its ghost at the turn last used for it this
	/// game. It stays on the pointer after each click, to place another, until cancelled.
	void selectBuildItem(const std::string& defName);

	// --- Furniture Relocation Flow ---

	/// Begin relocating an existing packaged entity, its ghost at the turn chosen for the spot it waits for, or its own when
	/// it has none. Placement ends with the click that gives it a spot, or by itself once the entity is installed or gone.
	void beginRelocation(ecs::EntityID entityId, const std::string& defName);

	/// Takes back the spot a packaged `entity` was to be installed at, and ends picking one for it: it stays a crate, to be
	/// placed again. A colonist carrying it sets it down (AIDecisionSystem).
	void cancelInstall(ecs::EntityID entity);

	// --- Input Handling ---

	/// The pointer moved, in the window's logical px. With a press held on the world the item stays where the
	/// press was and, once the pointer is past the click distance, turns to face it; otherwise the ghost follows
	/// the pointer. `freeform` (Alt) drops the turn snaps. Ends the placement of a crate that is one no longer.
	void handleMouseMove(float screenX, float screenY, int viewportW, int viewportH, bool freeform);

	/// A left press on the world while placing: fixes the ghost's position for a drag. True when it was taken.
	bool handlePress(float screenX, float screenY, int viewportW, int viewportH);

	/// A left release while placing, at the pointer's release position (window logical px): a click places at the ghost's position and turn. The release of a press that
	/// turned the item (the drag passed the click distance) places nothing: the turn stays and placement carries on.
	/// True when it placed.
	bool handleRelease(float screenX, float screenY, int viewportW, int viewportH, bool freeform);

	/// Q (`direction` -1) or E (+1) while placing a parts item: the next turn stop that way. True when taken.
	bool handleTurnKey(int direction, bool freeform);

	/// Forgets a held press without placing: its release went outside the window.
	void dropPress();

	/// The left button is up this frame: a press whose release never reached the world (the interface took it, or
	/// the window lost focus) is dropped, and so is the record of a press placement was cancelled under. Ends the
	/// placement of a crate that is one no longer too, since no move comes while the pointer is over the interface.
	void leftButtonUp();

	/// Whether this left release belongs to a press held when placement was cancelled (a right release or Escape
	/// mid-drag): true once, so the release selects nothing.
	bool takeReleaseOfCancelledPress();

	/// Cancel placement mode (Escape key)
	void cancel();

	// --- Rendering ---

	/// Render ghost preview (call during render phase, after the world's entities)
	/// Renders both the active placement ghost AND ghosts for all packaged
	/// items awaiting colonist delivery (those with targetPosition set), and beside a refused ghost the reason.
	/// @param itemViews The renderer whose item view cache the ghosts draw from (rotatable-placed-items 14.4)
	/// @param uiScale The interface size, which the overlays' lines and labels follow
	void render(worldview::InstancedEntityRenderer& itemViews, int viewportW, int viewportH, float uiScale);

	// --- State Queries ---

	[[nodiscard]] bool isActive() const { return placementMode.isActive(); }
	[[nodiscard]] PlacementState state() const { return placementMode.state(); }
	[[nodiscard]] bool ghostValid() const { return placementMode.isValidPlacement(); }
	/// Why the ghost can't go where it stands (rotatable-placed-items 14.2); nothing while it can.
	[[nodiscard]] std::optional<construction::PlacementRefusal> ghostRefusal() const {
		return refusal ? std::optional(refusal->reason) : std::nullopt;
	}
	/// The same in the player's words; empty while it can.
	[[nodiscard]] std::string ghostRefusalLabel() const { return refusal ? refusal->label() : std::string(); }
	[[nodiscard]] const std::string& selectedDefName() const { return placementMode.selectedDefName(); }
	[[nodiscard]] world::WorldPoint ghostPosition() const { return placementMode.ghostPosition(); }
	[[nodiscard]] uint32_t ghostTurnQuanta() const { return placementMode.ghostTurnQuanta(); }

	// --- Entity Spawning (public for ActionSystem callback) ---

	/// Spawn a placed entity with appropriate components, turned `turnQuanta` (rotatable-placed-items 3).
	/// Used by setUp and spawnCrate
	ecs::EntityID spawnEntity(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta);

	/// Spawns `defName` as spawnEntity does and holds its place, so nothing else is set up there before the placed item
	/// index next looks. A site comes with its order, which everybody in the colony knows of.
	ecs::EntityID setUp(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta);

	/// What the player's click puts down: `defName`, or its site when it has to be worked for where it is to stand.
	ecs::EntityID place(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta);

	/// Whether `point` lies inside a construction site: a foundation that is not built yet (a blueprint
	/// being cleared, awaiting materials, or under construction), or a part of a floor being removed.
	/// Furniture is never set up there: the structure would be built around it, or the floor taken from
	/// under it. A built foundation's floor is fine.
	[[nodiscard]] bool insideConstructionSite(world::WorldPoint point) const;

	/// What a drop at `at` keeps off: the construction sites, the doorways, and every field but the one `at` is on, where
	/// what is let go of is carried off or hauled later. What `isTakenOff`, on its way off some ground,
	/// keeps off that one too near its edge, where a carrier may stop.
	[[nodiscard]] std::vector<ecs::FootprintBounds> groundKeptClear(world::WorldPoint at, bool isTakenOff) const;

	/// The floors that stay where a part is being taken up, for somebody at `at` taking a thing off the part: on it or beside
	/// it. None for somebody on what stays, as at a bench there.
	[[nodiscard]] std::vector<ecs::FootprintBounds> floorsLeftBeside(world::WorldPoint at) const;

	/// Whether `defName` may be set up at `point` turned `turnQuanta`: not on a construction site
	/// (insideConstructionSite), and its footprint, taken in by the flush tolerance (construction::takenIn) so it may stand
	/// flush against an obstacle or a wall, is clear ground out of any ford (NavigationSystem::isAreaBuildableNow).
	/// The footprint is every footprint the item covers: its collider rings and its flat parts'. False with no nav system.
	/// The ground rule of refusalAt.
	[[nodiscard]] bool footprintBuildableNow(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta) const;

	/// Which of the placement rules a check applies: all of them, as the player's ghost does, or all but the explored
	/// rule, as the dev verbs do (they put things on meshed ground no one has seen).
	enum class PlacementRules : uint8_t { Player, Dev };

	/// Why `defName` can't be set up at `point` turned `turnQuanta` (rotatable-placed-items 14.2), the checks in order:
	/// its body against other items' bodies, installed and pending, then against the walls (construction::bodyRefusal);
	/// its height indoors (construction::indoorHeightRefusal: an item taller than a wall stands in no room, walls-with-height
	/// 12); the part of a floor being removed (construction::bodyMeetsRemoval); a field its body would stand on
	/// (construction::fieldUnder); its ground (footprintBuildableNow); its
	/// footprint seen, when player visibility is on and `rules` is Player; its clearance (construction::clearanceRefusal);
	/// room to use it, and room left for the items beside it (useRefusal). `ignore` (the crate being moved) is left out.
	/// Nothing when it can. The ghost's and the dev spawn's.
	[[nodiscard]] std::optional<construction::PlacementRefusal>
	refusalAt(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta, ecs::EntityID ignore, PlacementRules rules) const;

	/// A refusal, with what is in the way where the player is shown it.
	struct Refusal {
		construction::PlacementRefusal reason = construction::PlacementRefusal::OverlapsItem;
		ecs::EntityID				   blocks = ecs::kInvalidEntity; // BlocksAnotherItem's
		std::string					   field;						 // OnField's, by name

		/// The short label the ghost shows: placementRefusalLabel, with a field by its name.
		[[nodiscard]] std::string label() const;
	};

	/// refusalAt with what is in the way.
	[[nodiscard]] std::optional<Refusal>
	refusedAt(const std::string& defName, world::WorldPoint point, uint32_t turnQuanta, ecs::EntityID ignore, PlacementRules rules) const;

	/// Rules 8 and 9 of rotatable-placed-items 14.2 for an item whose outlines are `held` (metres in `frame`), at `position`
	/// and `turnRadians`: NoRoomToUse when no use area of its own has room with its collider and the walls counted,
	/// UseAreaUnexplored when it would have some were the unseen and unmeshed ground open, and BlocksAnotherItem when an
	/// item, installed or pending, that has room now would have none with `held`'s collider standing here
	/// (ecs::judgeUse). The ground under `ignore` (an item being moved) reads open. `visibility` null takes all ground as
	/// explored, as the dev verbs do.
	[[nodiscard]] std::optional<Refusal> useRefusal(
		const ecs::PlacedItemIndex& items, const world::Frame& frame, const ecs::ItemOutlines& held, world::WorldPoint position,
		float turnRadians, ecs::EntityID ignore, const ecs::PlayerVisibilitySystem* visibility
	) const;

	/// Where a drop looks: within `reach` of either point (ecs::dropSearchReach).
	struct DropReach {
		world::WorldPoint at;
		world::WorldPoint fallback;
		float			  reach;
	};

	/// Whether a point `within` is past a built wall from `at`: the straight line to it crosses one. A wall `at` stands in
	/// (a doorway, whose band runs whole across the opening) is none to it. The answer holds the walls as they stand now.
	[[nodiscard]] std::function<bool(world::WorldPoint)> acrossBuiltWalls(world::WorldPoint at, const DropReach& within) const;

	/// Whether no placed thing's collider reaches `point`: what stood there is gone, though the nav mesh may still hold it.
	[[nodiscard]] bool nothingPlacedBlocks(world::WorldPoint point) const;

	/// Lays `goods` on the ground at `at` as loose, haulable piles (not Packaged): same-def piles near the
	/// spot are topped up to the item's stackSize first, then the rest spawns as new stack-capped piles, searched outward
	/// from `at`, then from `fallback` (ecs::resourcePileDrops). A pile lies on walkable ground on the side of every built
	/// wall that `at` or `fallback` is on, off every doorway, every field but one `at` is on (a load carried off keeps off that too near its edge: groundKeptClear), and every construction site but one `at` is on that is still being cleared (gear laid by and a load carried off keep off that too, and
	/// with `keepsOffParts`, for what comes off a structure, so do goods on a part of a floor being taken up), and clear of what already lies there (groundSurvey),
	/// and while there is such ground, the whole rectangle it is drawn in is clear as a crate's is (offWalls, offThings);
	/// it lies on top of something before that rectangle crosses a wall. A def with no
	/// itemProperties is one unbounded pile. `order` CloseFirst is for gear laid by to sleep and a load carried
	/// off a site, a doorway, or a field, which go as near as they can. The
	/// single loose-drop path: every sim drop callback, a cancelled site's salvage, and the dev `give where=loose`.
	/// A drop that would reach into a ford is laid on the bank instead, when dry ground joined to `fallback` holds all
	/// of it with nothing lain on and at most two ring steps farther off; a pile already in the ford then gets no more.
	void dropPiles(
		ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback, ecs::DropOrder order = ecs::DropOrder::WideFirst,
		bool keepsOffParts = false
	);

	/// Where a crate set down at `at` (a colonist's feet, the spot a crafter worked from) goes, by the loose-drop rule
	/// (ecs::resourcePileDrops): its drawn box on ground buildable now (off water and fords) on the colonist's side
	/// (connected to `at` over the mesh, and in a straight line from it that crosses no built wall but one `at` stands in,
	/// a doorway), off every field but one `at` is well inside (groundKeptClear) and every construction site but one `at` is well inside that is still being cleared, where it is carried off
	/// again, and while there is other such ground within a few metres off the floor that stays where a part beside `at` is being taken up
	/// (floorsLeftBeside), clear of the piles, crates, and sleepers already down, of every wall, planned or built, and of every placed
	/// item's reserved region, flat footprint, and use areas, installed or pending, so it never sits in a stream, against a wall, beyond one, or in a station's work spot. With no such ground in
	/// reach, reachable ground clear at its centre (isValidPosition): on top of something, a sleeper last, then over a
	/// wall's edge. Only then any clear ground on that side of the walls, whose last resort is clearance alone, so a
	/// set-down never fails.
	[[nodiscard]] world::WorldPoint crateSetDownSpot(world::WorldPoint at) const;

	/// A freshly crafted `defName` in its crate, set down from `station` (crateSetDownSpot) with no target: it stays a
	/// crate until the player places it.
	ecs::EntityID spawnCrate(const std::string& defName, world::WorldPoint station);

	/// Whether `defName` is a parts def: the only kind the player places, turns, and moves, and that the dev verbs spawn by
	/// the placement rules. Every other def (a tree, a rock, a loose item) is put down at turn 0, and a station, storage,
	/// or furniture def that isn't one (a rule 14 error) is never placed.
	[[nodiscard]] static bool isPartsDef(const std::string& defName);

	/// The ground a loose pile or a crate covers, about its point: what groundSurvey spaces a drop by.
	[[nodiscard]] ecs::GroundBox groundCoveredBy(ecs::EntityID thing) const;

  private:
	ecs::World*						   ecsWorld = nullptr;
	world::WorldCamera*		   camera = nullptr;
	assets::PlacementExecutor* placementExecutor = nullptr;
	ecs::NavigationSystem*			   navigation = nullptr;
	uint64_t						   worldSeed = 0;
	Callbacks						   callbacks;
	std::function<std::vector<ecs::FootprintBounds>()> constructionSites{};
	std::function<std::vector<ecs::FootprintBounds>()> doorways{};
	std::function<std::vector<ecs::FootprintBounds>()> sitesBeingCleared{};
	std::function<std::vector<ecs::FootprintBounds>()> partsBeingCleared{};
	std::function<std::vector<ecs::FootprintBounds>()> fields{};
	const construction::ConstructionWorld* constructionWorld = nullptr;
	const construction::DrawnAreas*		   drawnAreas = nullptr;

	PlacementMode placementMode;
	GhostRenderer ghostRenderer;

	/// Entity being relocated (0 = spawning new, non-zero = relocating)
	ecs::EntityID relocatingEntityId{0};

	/// Marks the site `defName` at `point` for its work.
	void orderWork(const std::string& defName, world::WorldPoint point);

	/// Ends placement when the entity being relocated has been installed or is gone.
	void cancelIfCrateGone();

	/// A left press held on the world: where the item stays while a drag turns it, and the press in screen px.
	struct Press {
		world::WorldPoint pivot;
		glm::vec2		  screen{0.0F, 0.0F};
		bool			  turning = false;
	};
	std::optional<Press> press;
	/// Placement was cancelled with a press held; its release is not a click on the world.
	bool cancelledPress = false;

	/// What the last pointer move settled the ghost with, the world's revisions among it; a move that changes none
	/// of it settles nothing.
	struct PointerState {
		world::WorldPoint pointer;
		bool		  freeform = false;
		bool		  pressed = false;
		float		  zoom = 0.0F;				   // the flush slide's edge catch is screen pixels
		std::uint64_t constructionVersion = 0; // walls and foundations
		std::uint64_t areasVersion = 0;		   // fields
		std::uint64_t navigationGeneration = 0; // ground, water, and placed obstacles in the mesh
		std::uint64_t seenEpoch = 0;			// ground the player has seen
		bool		  revealed = false;
		std::uint64_t placedItemsRevision = 0;	// items installed, moved, turned, targeted, or removed

		bool operator==(const PointerState&) const = default;
	};
	std::optional<PointerState> lastMove;
	/// Why the ghost can't go where it was last settled. The use areas of an item it would block are drawn refused.
	std::optional<Refusal> refusal;

	/// The pointer state now, with the world's revisions.
	[[nodiscard]] PointerState pointerState(world::WorldPoint pointer, bool freeform) const;

	/// Where the item stands before the flush slide: the pointer, or the press during a drag.
	world::WorldPoint rawPoint;

	/// The last turn used for each def this game, the ghost's starting turn (rotatable-placed-items 14.1).
	std::unordered_map<std::string, uint32_t> lastTurns;

	/// Sets the ghost at `rawPoint` turned `turnQuanta`: slid flush when a parts item, its validity read there.
	void settleGhost(uint32_t turnQuanta);

	/// `defName`'s outlines at `point` turned `turnQuanta`, in `frame`'s metres: its collider, reserved region, and use areas;
	/// empty for a def that is not a parts def.
	[[nodiscard]] ecs::ItemOutlines
	outlinesAt(const std::string& defName, const world::Frame& frame, world::WorldPoint point, uint32_t turnQuanta) const;

	/// `defName`'s footprints at `point` turned `turnQuanta`, in `frame`'s metres: outlinesAt's collider rings and flat
	/// footprints.
	[[nodiscard]] std::vector<std::vector<glm::vec2>>
	footprintAt(const std::string& defName, const world::Frame& frame, world::WorldPoint point, uint32_t turnQuanta) const;

	/// The placed item index, from the world's PlacedItemSystem; null when it has none.
	[[nodiscard]] const ecs::PlacedItemIndex* placedItems() const;

	/// What lies on the ground, for a drop to space around: every pile and set-down crate, the ground each covers from the
	/// shared layouts so spacing matches what's drawn, and every sleeper where he is drawn. Only a pile of `dropDef` off `sites`
	/// and out of every doorway can take a top-up; an empty `dropDef` tops up nothing.
	struct GroundSurvey {
		std::vector<ecs::GroundOccupant> occupants;
		std::vector<ecs::ResourceStack*> stacks;			///< the piles' stacks, in occupants' order
		ecs::DroppedGround				 dropped;	///< `dropDef`'s at scale 1
	};
	[[nodiscard]] GroundSurvey groundSurvey(const std::string& dropDef, const std::vector<ecs::FootprintBounds>& sites) const;

	/// Whether the ground a thing covers, set down at a point `within`, is off every wall, planned or built, and every
	/// doorway: on another thing before it reaches into one, or it would be carried off again. `frame` is the drop's.
	[[nodiscard]] ecs::DropGround::AtBox offWallsAndDoorways(const world::Frame& frame, const DropReach& within) const;

	/// Whether it is off every construction site and every placed item's reserved region (its body among it), flat
	/// footprint, and use area.
	[[nodiscard]] ecs::DropGround::AtBox
	offThings(const world::Frame& frame, const std::vector<ecs::FootprintBounds>& sites, const DropReach& within) const;

	/// The walls' outlines in `frame`'s metres, of those it reaches. The walls are laid out once for each version of the
	/// construction world, and measured again when another frame asks: a ghost asks in a new one wherever it moves.
	[[nodiscard]] const std::vector<std::vector<glm::vec2>>& wallRings(const world::Frame& frame) const;
	struct StructureWalls {
		world::Frame						frame;
		std::vector<std::vector<glm::vec2>> rings;
	};
	mutable std::vector<StructureWalls>			standingWalls;
	mutable std::vector<std::vector<glm::vec2>> wallRingsCache;
	mutable std::uint64_t						wallRingsVersion = UINT64_MAX;
	mutable std::optional<world::Frame>			wallRingsFrame;

	/// The rooms the built walls enclose (construction::detectRooms), kept until the construction world's version moves,
	/// so the ghost reads the rooms of the walls it reads. Found only when an item over the wall height asks.
	[[nodiscard]] const std::vector<construction::RoomFace>& rooms() const;
	mutable std::vector<construction::RoomFace>				 roomsCache;
	mutable std::uint64_t									 roomsVersion = UINT64_MAX;

	/// The indoor height rule for `defName` standing at `held`, metres in `frame` (construction::indoorHeightRefusal), its height the
	/// greatest top of its parts (assets::partsHeightMeters) against the wall height (construction::isOverWallHeight).
	[[nodiscard]] std::optional<construction::PlacementRefusal>
	indoorRefusal(const std::string& defName, const world::Frame& frame, const ecs::ItemOutlines& held) const;

	/// The snapping config at the camera's zoom (assets::snappingAtScale): the flush slide's edge catch and the turn's
	/// alignment range are screen pixels, the same on screen at every zoom.
	[[nodiscard]] assets::SnappingConfig snappingAtZoom() const;
	static constexpr float kPixelsPerMeter = 8.0F;
};

} // namespace world_sim
