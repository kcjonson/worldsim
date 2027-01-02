#pragma once

// SelectionSystem - Manages entity selection in the world.
//
// Handles click-to-select with priority ordering:
// - Priority 1.0: Colonists (highest)
// - Priority 1.5: Crafting stations
// - Priority 1.6: Storage containers
// - Priority 1.8: Loose ground piles (ResourceStack)
// - Priority 2.0: World entities (placed assets)
// - Priority 2.3: Openings (above the wall they sit on, below entities/furniture)
// - Priority 2.5: Wall segments (above foundations, below entities/furniture)
// - Priority 3.0: Foundations (below everything that can stand on them)
// - Priority 3.1: Fields (lowest; one touches a foundation only along an edge, which is the foundation's)
//
// Also renders selection indicators in world-space.

#include "SelectionTypes.h"

#include <assets/placement/SpatialIndex.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <fields/FieldStore.h>
#include <cedar/math/Types.h>
#include <polygon/Polygon.h> // geometry::Ring
#include <world/camera/WorldCamera.h>
#include <world/rendering/DrawnMovers.h>
#include <world/rendering/ViewFrame.h>
#include <world/rendering/SelectionOutline.h>		 // entity outline injected into the depth-sort pass

#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace assets {
class PlacementExecutor;
}

namespace construction {
class ConstructionWorld;
}

namespace ecs {
class SpawnedHarvestables;
}

namespace worldview {
class DynamicEntityRenderSystem;
}

namespace world_sim {

/// A thing a click lands on: where it stands, and it as placement holds it.
struct ThingUnder {
	world::WorldPoint	 point;
	assets::PlacedEntity placed;
};

/// SelectionSystem - Manages entity selection and rendering.
///
/// Responsibilities:
/// - Click-to-select with priority-based entity selection
/// - Selection state ownership
/// - Selection indicator rendering
class SelectionSystem {
  public:
	struct Callbacks {
		/// Called when selection changes
		std::function<void(const Selection&)> onSelectionChanged;
	};

	struct Args {
		ecs::World*								 world;
		world::WorldCamera*				 camera;
		assets::PlacementExecutor*		 placementExecutor;
		construction::ConstructionWorld* constructionWorld;
		const fields::FieldStore*		 fields = nullptr;
		/// Where colonists and animals are drawn, which is where they are clicked and outlined.
		const worldview::DrawnMovers* movers;
		/// What draws the entities, whose figures are clicked and outlined as it last drew them; none draws no figure.
		worldview::DynamicEntityRenderSystem* renderSystem = nullptr;
		Callbacks							  callbacks;
	};

	SelectionSystem() = default;
	explicit SelectionSystem(const Args& args);

	// --- Selection Operations ---

	/// Handle click to select entity
	/// @param screenPos Mouse position in screen coordinates
	/// @param viewportW Viewport width
	/// @param viewportH Viewport height
	void handleClick(float screenX, float screenY, int viewportW, int viewportH);

	/// Clear current selection
	void clearSelection();

	/// Select a specific colonist (from UI)
	void selectColonist(ecs::EntityID entityId);

	/// Set selection to an arbitrary state and fire onSelectionChanged. The room
	/// overlay routes its hit-test result through here so the room's selection
	/// flows through the same single sink (current()) every consumer already reads.
	void setSelection(const Selection& newSelection);

	// --- Rendering ---

	/// Render selection indicator (call during render phase). Draws only the flat
	/// construction outlines (foundation/wall/opening/room); entity-backed outlines
	/// are built by buildEntityOutline and drawn inside the entity depth-sort pass.
	void renderIndicator(int viewportW, int viewportH);

	/// Build the selected entity's silhouette outline in the view's meters for injection
	/// into the entity depth-sort render pass (so a nearer entity occludes it).
	/// An item (ItemSelection) has the outline of the storage container it is in or the pile it lies in, and none while
	/// someone has it on them. Returns an invalid outline (valid=false) for construction/room/no selection.
	[[nodiscard]] worldview::SelectionOutline buildEntityOutline() const;

	// --- State Queries ---

	[[nodiscard]] const Selection& current() const { return selection; }
	[[nodiscard]] bool hasSelection() const { return world_sim::hasSelection(selection); }

	/// The placed things a click at `point` lands on, by their silhouettes, frontmost first: those with a
	/// capability, where the player has seen. Selection picks from them, and so does an order tool's click.
	[[nodiscard]] std::vector<ThingUnder> placedUnder(world::WorldPoint point) const;

	/// The wild animals a click at `point` lands on, by their silhouettes, while each is in sight, nearest first. Selection
	/// picks the first, and an order tool's click looks through them before the things under them.
	[[nodiscard]] std::vector<ecs::EntityID> animalsUnder(world::WorldPoint point) const;

	/// What an order tool's click at `point` lands on: the placed things (placedUnder) and the `spawned` harvestables
	/// (ecs/SpawnedThings.h) under it by their silhouettes, where the player has seen, frontmost first as one list.
	[[nodiscard]] std::vector<ThingUnder> thingsUnder(world::WorldPoint point, const ecs::SpawnedHarvestables& spawned) const;

  private:
	/// Metres from a point as the view lies there, which is how things on the ground are drawn and hit.
	[[nodiscard]] worldview::ViewFrame viewAt(world::WorldPoint point) const;

	/// `entity` as it is drawn: a mover as `movers` shows it, anything else where it stands, which way it faces. None for a
	/// mover not drawn, and for what stands nowhere.
	[[nodiscard]] std::optional<worldview::DrawnMover> drawn(ecs::EntityID entity) const;

	/// Stable identity for a candidate: (variant type index, entity/structure id).
	/// Used to detect "the same stack is under the cursor" between clicks so repeated
	/// same-spot clicks cycle through it. NoSelection has no key (never a candidate).
	using CandidateKey = std::pair<int, std::uint64_t>;

	/// Gather every entity under the world position, one per priority level, ordered
	/// highest-priority-first. Runs the same hit-tests as a single-pick click but
	/// appends each level's best hit instead of returning on the first. Re-gathered
	/// every click; never caches entity pointers across clicks.
	[[nodiscard]] std::vector<Selection> gatherCandidates(world::WorldPoint point);

	ecs::World*								 ecsWorld = nullptr;
	world::WorldCamera*				 camera = nullptr;
	assets::PlacementExecutor*		 placementExecutor = nullptr;
	construction::ConstructionWorld* constructionWorld = nullptr;
	const fields::FieldStore*		 fieldStore = nullptr;
	const worldview::DrawnMovers*		  movers = nullptr;
	worldview::DynamicEntityRenderSystem* renderSystem = nullptr;
	Callbacks							  callbacks;

	Selection selection = NoSelection{};

	// --- Click-cycling state ---
	// Repeated clicks at (approximately) the same screen spot cycle the selection
	// through every candidate under the cursor. A click elsewhere, or a changed
	// candidate set, resets to the top-priority hit. Reset on any non-click
	// selection path so a programmatic select doesn't leave stale cycle state.
	bool					  hasLastClick = false;
	glm::vec2				  lastClickScreen{0.0F, 0.0F};
	std::vector<CandidateKey> lastCandidateKeys;
	std::size_t				  cycleIndex = 0;

	/// Forget any in-progress click cycle. Call from every selection path that is
	/// not handleClick so the next same-spot click starts fresh.
	void resetCycleState();

	// A composite outline (a pile's sprites) unions its parts' world rings
	// into one. buildEntityOutline runs every frame, so the last input and result are kept and the
	// boolean only reruns when the parts change.
	mutable std::vector<geometry::Ring> compositeOutlineInput;
	mutable std::vector<geometry::Ring> compositeOutlineRings;

	// ecs::findItem walks every stack in the world, so the holder it last found is looked in first.
	mutable ecs::EntityID lastItemHolder = ecs::kInvalidEntity;

	/// ecs::findItem, cheap while the item stays with the same holder.
	[[nodiscard]] std::optional<ecs::ItemWhere> whereItemIs(ecs::EntityID item) const;

	/// One outline for several overlapping sprites: fold `ringsMm` (the view's millimeters) pairwise
	/// through geometry::unionRegions until no pair merges. A pair it rejects (disjoint or touching at
	/// a point), or that encloses a hole, stays two rings and both are stroked.
	[[nodiscard]] const std::vector<geometry::Ring>& unionCompositeRings(std::vector<geometry::Ring> ringsMm) const;

	// Broad-phase pick radius only (centroid pre-cull); the precise silhouette test
	// decides the actual hit. Dynamic ECS types scan globally and pre-cull to it. World
	// entities, and ground things and furniture out of their crates, go out to AssetRegistry::maxReachMeters instead, so a large canopy far
	// from its trunk anchor is still caught before the silhouette test.
	static constexpr float kSelectionRadius = 2.0F; // meters
	static constexpr float kPixelsPerMeter = 8.0F;

	// Thickness of the gold selection outline, in logical pixels.
	static constexpr float kOutlineWidthPx = 4.0F;

	// Pick slop for thin wall segments: a thin wall's half-thickness is a small
	// target, so a click within this radius of the centerline still hits. mm,
	// max'd against the segment's half-thickness so a thick wall uses its own face.
	static constexpr std::int64_t kWallPickSlopMm = 300; // 0.3 m, matches edge-snap slop

	// Pick slop for loose ground piles and ground things: a click within this many meters of the
	// center hits even off the sprites, so a lone small item stays clickable.
	static constexpr float kPilePickSlop = 0.3F;

	// Two clicks within this screen-space distance (logical px) count as the "same
	// spot" and advance the cycle rather than starting a fresh selection.
	static constexpr float kClickCycleTolerancePx = 6.0F;
};

} // namespace world_sim
